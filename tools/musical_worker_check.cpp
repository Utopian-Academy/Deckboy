#include "engine/musical_worker.hpp"
#include <cstdlib>
#include <cstdio>
#include <new>
using namespace deckboy::experimental::musical;
thread_local bool inTap=false;thread_local unsigned tapAlloc=0;
void* operator new(std::size_t n){if(inTap)++tapAlloc;if(auto p=std::malloc(n?n:1))return p;throw std::bad_alloc();}
void* operator new[](std::size_t n){return ::operator new(n);}
void operator delete(void* p) noexcept {std::free(p);}void operator delete[](void* p) noexcept {std::free(p);}
void operator delete(void* p,std::size_t) noexcept {std::free(p);}void operator delete[](void* p,std::size_t) noexcept {std::free(p);}
static void check(bool b,const char* msg){if(!b){std::fprintf(stderr,"FAIL %s\n",msg);std::exit(1);}}
static bool push(Worker& w,Feed f,const std::int16_t* p,std::uint64_t i,std::uint64_t epoch,std::uint32_t rate){
 inTap=true;bool ok=w.push(f,p,packetFrames,rate,i,epoch);inTap=false;return ok;
}
static Snapshot await(Worker& w,std::uint64_t e){
 Snapshot s;for(int i=0;i<500;++i){if(w.poll(s)&&s.epoch==e)return s;std::this_thread::sleep_for(std::chrono::milliseconds(1));}
 check(false,"worker emits snapshot within bounded test wait");return s;
}
int main(){
 Worker w;std::array<std::int16_t,packetFrames*channels> pcm{};
 for(std::size_t i=0;i<packetFrames;++i){pcm[2*i]=std::int16_t(i*10);pcm[2*i+1]=pcm[2*i];}
 Snapshot s;check(!w.wanted(Feed::Live)&&!w.wanted(Feed::Playlist)&&!w.poll(s),"default off no worker snapshot");
 check(!push(w,Feed::Live,pcm.data(),0,1,48000),"disabled tap no copy");
 for(unsigned rep=0;rep<40;++rep){
  const auto f=rep%2?Feed::Playlist:Feed::Live,other=rep%2?Feed::Live:Feed::Playlist;
  const std::uint64_t e=100+rep;const std::uint32_t rate=rep%2?44100:48000;
  check(w.start(f,e)&&w.wanted(f)&&!w.wanted(other),"select independent producer");
  check(!push(w,other,pcm.data(),0,e,rate),"unselected producer discarded");
  check(push(w,f,pcm.data(),0,e-1,rate),"late stale packet can be transported but must not publish");
  check(push(w,f,pcm.data(),packetFrames,e,rate),"selected current epoch accepted");
  s=await(w,e);check(s.frame.sampleRate==rate&&s.frame.sampleEnd>packetFrames,"only current epoch and rate emitted");
  check(Worker::fresh(s,e,rate,s.frame.sampleEnd,rate*15/100),"fresh sample-clock snapshot");check(!Worker::fresh(s,e,rate,s.frame.sampleEnd+rate,rate*15/100)&&!Worker::fresh(s,e-1,rate,s.frame.sampleEnd,rate*15/100)&&!Worker::fresh(s,e,rate,s.frame.sampleEnd-1,rate*15/100),"stale/future/wrong epoch snapshot rejected");
  check(!w.start(f,e)&&w.wanted(f),"epoch reuse refused without stopping current worker");
  // Epoch change/restart is synchronous on owner: stop joins worker and
  // drains snapshots; no callback, stale/old frame or active flag remains.
  const auto begin=std::chrono::steady_clock::now();w.stop();
  check(!w.wanted(f)&&!w.wanted(other)&&!w.poll(s),"stop/join/reset no stale frame");
  check(std::chrono::steady_clock::now()-begin<std::chrono::seconds(2),"bounded stop");
 }
 // An in-flight source tap can race owner stop; no producer access to worker state.
 check(w.start(Feed::Live,200),"start concurrent stop");std::atomic<bool> go{true},produced{false};std::atomic<unsigned> allocations{0};
 std::thread producer([&]{std::uint64_t first=0;while(go.load()){push(w,Feed::Live,pcm.data(),first,200,48000);first+=packetFrames;produced=true;std::this_thread::yield();}allocations=tapAlloc;});
 while(!produced.load()){std::this_thread::yield();}
 w.stop();go=false;producer.join();
 check(!w.wanted(Feed::Live)&&!w.poll(s)&&allocations.load()==0,"stop with concurrent tap and zero producer allocations");
 check(tapAlloc==0,"zero C++ allocations on producer path");
 check(sizeof(Worker)<65000,"fixed bounded whole transport <65KiB");
 std::printf("PASS worker 40 start/source/rate-switch/stop-join cycles; source isolation, stale packet refusal, default off and zero C++ allocations on tap; sizeof Worker=%zu\n",sizeof(Worker));
}
