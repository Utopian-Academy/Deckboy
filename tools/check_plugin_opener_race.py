"""Deterministic regression for PluginOpener using its production methods.

Individual fake plugin opens and destruction are gated by condition variables,
not sleeps. No real plug-in, graphics or audio devices are needed.
"""
import pathlib, subprocess, tempfile, sys, os, shlex
p = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else 'native/platform/audio_plugin.cpp')
s = p.read_text(encoding='utf-8')
h = p.with_suffix('.hpp').read_text(encoding='utf-8')
a = h.index('class PluginOpener {')
decl = h[a:h.index('\n};', a) + 3]
a = s.index('struct PluginOpener::Impl {')
defs = s[a:s.index('}  // namespace deckboy::platform::audioplugin', a)]
cpp = r'''
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstdint>
#include <functional>
#include <future>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
using namespace std::chrono_literals;
struct Gate {
  std::mutex mu; std::condition_variable cv;
  int starts=0, allow=0, fail=0, closing=0, reentered=0;
  bool blockClose=false, releaseClose=false;
  std::function<void()> onClose;
};
std::map<std::string,std::shared_ptr<Gate>> gates;
struct AudioPluginInstance {
  std::shared_ptr<Gate> g;
  int serial;
  AudioPluginInstance(std::shared_ptr<Gate> p,int n):g(std::move(p)),serial(n){}
  ~AudioPluginInstance() {
    std::function<void()> callback;
    {
      std::unique_lock<std::mutex> lk(g->mu);
      if(g->blockClose) {
        ++g->closing;g->cv.notify_all();g->cv.wait(lk,[&]{return g->releaseClose;});
      }
      callback=g->onClose;
    }
    if(callback) { callback(); }
  }
};
std::unique_ptr<AudioPluginInstance> openAudioPlugin(const std::string& id,double,int) {
  auto g=gates.at(id); std::unique_lock<std::mutex> lk(g->mu);
  int n=++g->starts; g->cv.notify_all();
  g->cv.wait(lk,[&]{return g->allow>=n;});
  if(n==g->fail) { return nullptr; }
  return std::make_unique<AudioPluginInstance>(g,n);
}
''' + decl + '\n' + defs + r'''
using Status=PluginOpener::Status;
constexpr double rate=48000; constexpr int block=2048;
template<class Predicate> void waitGate(Gate& g,Predicate pred) {
  std::unique_lock<std::mutex> lk(g.mu);
  if(!g.cv.wait_for(lk,5s,pred)){std::cerr<<"gate timeout\n";std::_Exit(2);}
}
void waitStarts(Gate& g,int n){waitGate(g,[&]{return g.starts>=n;});}
void releaseOpen(Gate& g,int n){std::lock_guard<std::mutex> lk(g.mu);g.allow=n;g.cv.notify_all();}
void waitFinished(PluginOpener& o,std::uint64_t n) {
  auto end=std::chrono::steady_clock::now()+5s;
  while(o.finished()<n && std::chrono::steady_clock::now()<end) { std::this_thread::sleep_for(1ms); }
  if(o.finished()<n){std::cerr<<"completion timeout\n";std::_Exit(2);}
}
int errors=0;
void check(bool ok,const char* msg){std::cout<<(ok?"PASS ":"FAIL ")<<msg<<std::endl;if(!ok) {++errors;}}
std::unique_ptr<AudioPluginInstance> begin(PluginOpener& o,const std::string& id,Gate& g,std::uint64_t done){
  check(o.request(id,rate,block)==Status::Opening,"first request opens");
  waitStarts(g,1);releaseOpen(g,1);waitFinished(o,done+1);
  auto p=o.take(id,rate,block);check(p&&p->serial==1,"probe takes first instance");
  o.request(id,rate,block);waitStarts(g,2);return p;
}
int main(int argc,char**) {
  for(const auto* id:{"take","expire","success","fail","reenter","forget"}) {gates[id]=std::make_shared<Gate>();}
  auto& o=PluginOpener::get();
  if(argc>1) {
    auto& g=*gates.at("reenter");auto done=o.finished();auto p=begin(o,"reenter",g,done);
    o.giveBack("reenter",rate,block,std::move(p));
    {std::lock_guard<std::mutex> lk(g.mu);g.onClose=[&]{
      (void)o.status("independent",rate,block);
      std::lock_guard<std::mutex> lock(g.mu);++g.reentered;g.cv.notify_all();
    };}
    releaseOpen(g,2);waitGate(g,[&]{return g.reentered>0;});waitFinished(o,done+2);
    {std::lock_guard<std::mutex> lk(g.mu);g.onClose={};}
    auto q=o.take("reenter",rate,block);
    check(q&&q->serial==1,"spare destructor re-enters opener, good cached instance survives");
    return errors?1:0;
  }
  {
    auto& g=*gates.at("take");auto done=o.finished();auto p=begin(o,"take",g,done);
    o.giveBack("take",rate,block,std::move(p));
    o.forget("take",rate,block);
    check(o.status("take",rate,block)==Status::Ready,"returned copy immediately ready while second opens");
    auto q=o.take("take",rate,block);check(q&&q->serial==1,"take returned copy");
    bool extra=o.status("take",rate,block)==Status::Idle;
    o.forget("take",rate,block);
    check(o.status("take",rate,block)==Status::Opening,"taking Ready preserves in-flight worker");
    check(o.openingSeconds("take",rate,block)>0,"original open timing preserved");
    o.request("take",rate,block);
    if(extra){waitStarts(g,3);}
    releaseOpen(g,2);waitFinished(o,done+2);
    auto second=o.take("take",rate,block);check(second&&second->serial==2,"second worker supplies next instance");
    if(extra) {
      releaseOpen(g,3);waitFinished(o,done+3);auto stale=o.take("take",rate,block);
      check(!stale,"no stale completion may recreate a removed job");
    }
    {std::lock_guard<std::mutex> lk(g.mu);check(g.starts==2,"at most two total opens");}
  }
  {
    auto& g=*gates.at("expire");auto done=o.finished();auto p=begin(o,"expire",g,done);
    o.giveBack("expire",rate,block,std::move(p));o.closeUnclaimed(-1.0);o.forget("expire",rate,block);
    check(o.status("expire",rate,block)==Status::Opening,"expiry preserves original open");
    releaseOpen(g,2);waitFinished(o,done+2);
    auto q=o.take("expire",rate,block);check(q&&q->serial==2,"expiry does not drop worker result");
  }
  {
    auto& g=*gates.at("success");auto done=o.finished();auto p=begin(o,"success",g,done);
    o.giveBack("success",rate,block,std::move(p));
    {std::lock_guard<std::mutex> lk(g.mu);g.blockClose=true;}
    releaseOpen(g,2);waitGate(g,[&]{return g.closing>0;});
    std::promise<void> started;auto announced=started.get_future();
    auto status=std::async(std::launch::async,[&]{started.set_value();return o.status("independent",rate,block);});
    announced.wait();check(status.wait_for(500ms)==std::future_status::ready,"foreign plugin destructor never holds global mutex");
    {std::lock_guard<std::mutex> lk(g.mu);g.releaseClose=true;g.cv.notify_all();}
    status.get();waitFinished(o,done+2);
    auto q=o.take("success",rate,block);check(q&&q->serial==1,"redundant successful opener preserves returned ready instance");
  }
  {
    auto& g=*gates.at("fail");auto done=o.finished();auto p=begin(o,"fail",g,done);
    o.giveBack("fail",rate,block,std::move(p));
    {std::lock_guard<std::mutex> lk(g.mu);g.fail=2;}
    releaseOpen(g,2);waitFinished(o,done+2);
    auto q=o.take("fail",rate,block);check(q&&q->serial==1,"failed worker cannot discard returned good instance");
    o.forget("fail",rate,block);
  }
  {
    auto& g=*gates.at("forget");auto done=o.finished();{std::lock_guard<std::mutex> lk(g.mu);g.fail=1;}
    o.request("forget",rate,block);waitStarts(g,1);releaseOpen(g,1);waitFinished(o,done+1);
    check(o.status("forget",rate,block)==Status::Failed && o.request("forget",rate,block)==Status::Failed,
         "failed job remains failed until explicitly forgotten");
    o.forget("forget",rate,block);check(o.status("forget",rate,block)==Status::Idle,"only Failed is forgotten");
    o.request("forget",rate,block);waitStarts(g,2);releaseOpen(g,2);waitFinished(o,done+2);
    auto q=o.take("forget",rate,block);check(q&&q->serial==2,"forgotten failure opens afresh exactly once");
  }
  return errors?1:0;
}
'''
with tempfile.TemporaryDirectory() as t:
    src = pathlib.Path(t) / 'test.cpp'
    src.write_text(cpp, encoding='utf-8')
    exe = pathlib.Path(t) / 'test'
    subprocess.run(shlex.split(os.getenv('CXX', 'c++')) + ['-std=c++17', '-pthread', '-Wall', '-Wextra', str(src), '-o', str(exe)], check=True)
    a = subprocess.run([str(exe)], timeout=20).returncode
    b = subprocess.run([str(exe), 'reenter'], timeout=20).returncode
    sys.exit(a or b)
