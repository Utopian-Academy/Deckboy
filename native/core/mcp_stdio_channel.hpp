// SPDX-License-Identifier: GPL-3.0-or-later
// A dedicated inherited anonymous stdio pipe. Worker owns its own buffers only;
// App polls one bounded request and replies without ever waiting on a client.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <signal.h>
#include <pthread.h>
#include <cerrno>
#endif
namespace deckboy::mcp_look {
class StdioChannel {
 struct State{
  std::atomic<bool> stop{false},alive{false};
  std::mutex mu;std::optional<std::string> request,response;
  int input=-1,output=-1;
  ~State(){if(input>=0)closeFd(input);if(output>=0)closeFd(output);}
 };
 std::shared_ptr<State> st_;
 static void closeFd(int fd){
#ifdef _WIN32
  _close(fd);
#else
  ::close(fd);
#endif
 }
 static int duplicate(int fd){
#ifdef _WIN32
  return _dup(fd);
#else
  return ::dup(fd);
#endif
 }
 static bool pipe(int fd){
#ifdef _WIN32
  auto h=reinterpret_cast<HANDLE>(_get_osfhandle(fd));
  return h!=INVALID_HANDLE_VALUE&&GetFileType(h)==FILE_TYPE_PIPE;
#else
  struct stat st{};return ::fstat(fd,&st)==0&&S_ISFIFO(st.st_mode);
#endif
 }
 static int tryRead(int fd,char* out,int cap){
#ifdef _WIN32
  DWORD n=0;auto h=reinterpret_cast<HANDLE>(_get_osfhandle(fd));
  if(!PeekNamedPipe(h,nullptr,0,nullptr,&n,nullptr))return -1;
  if(n==0)return 0;
  int want=static_cast<int>(n>static_cast<DWORD>(cap)?cap:n);
  int got=_read(fd,out,want);return got>0?got:-1;
#else
  const auto n=::read(fd,out,static_cast<std::size_t>(cap));
  if(n>0)return static_cast<int>(n);
  if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR))return 0;
  return -1;
#endif
 }
 static bool writeAll(int fd,const std::string& s,const std::atomic<bool>& stop){
  std::size_t at=0;
  while(at<s.size()&&!stop.load()){
#ifdef _WIN32
   int n=_write(fd,s.data()+at,static_cast<unsigned>(s.size()-at));
#else
   const auto n=::write(fd,s.data()+at,s.size()-at);
   if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR)){
    std::this_thread::sleep_for(std::chrono::milliseconds(2));continue;
   }
#endif
   if(n<=0)return false;
   at+=static_cast<std::size_t>(n);
  }
  return at==s.size();
 }
 static void worker(std::shared_ptr<State> s){
#ifndef _WIN32
  sigset_t set;sigemptyset(&set);sigaddset(&set,SIGPIPE);pthread_sigmask(SIG_BLOCK,&set,nullptr);
#endif
  s->alive.store(true);std::string line;bool awaiting=false;
  while(!s->stop.load()){
   if(awaiting){
    std::optional<std::string> reply;{std::lock_guard<std::mutex> lock(s->mu);reply.swap(s->response);}
    if(reply){reply->push_back('\n');if(!writeAll(s->output,*reply,s->stop))break;awaiting=false;}
   }else{
    char b[256];const int n=tryRead(s->input,b,sizeof b);if(n<0)break;
    for(int i=0;i<n;++i){
     if(b[i]=='\n'){
      // No pipelining or hidden second command; one request/response at a time.
      if(i!=n-1||line.empty()){s->stop.store(true);break;}
      {std::lock_guard<std::mutex> lock(s->mu);s->request=std::move(line);}
      line.clear();awaiting=true;break;
     }
     if(line.size()>=1023||b[i]=='\r'||b[i]=='\0'){s->stop.store(true);break;}
     line.push_back(b[i]);
    }
   }
   std::this_thread::sleep_for(std::chrono::milliseconds(3));
  }
  s->alive.store(false);
 }
 public:
 // Before App init/logging. Only inherited pipes allowed. stdout is redirected
 // to stderr, so normal application logs cannot enter the MCP protocol.
 bool start(){
  if(st_||!pipe(0)||!pipe(1))return false;
  auto s=std::make_shared<State>();s->input=duplicate(0);s->output=duplicate(1);
  if(s->input<0||s->output<0)return false;
#ifndef _WIN32
  if(fcntl(s->input,F_SETFL,fcntl(s->input,F_GETFL)|O_NONBLOCK)<0||
     fcntl(s->output,F_SETFL,fcntl(s->output,F_GETFL)|O_NONBLOCK)<0)return false;
#endif
  std::fflush(stdout);
#ifdef _WIN32
  if(_dup2(2,1)!=0)return false;
#else
  if(::dup2(2,1)<0)return false;
#endif
  st_=s;s->alive.store(true);
  try{std::thread(worker,std::move(s)).detach();}catch(...){st_->alive.store(false);st_.reset();return false;}
  return true;
 }
 bool available()const{return st_&&st_->alive.load()&&!st_->stop.load();}
 bool started()const{return bool(st_);}
 std::optional<std::string> take(){
  if(!available())return {};
  std::lock_guard<std::mutex> lock(st_->mu);std::optional<std::string> r;r.swap(st_->request);return r;
 }
 void respond(std::string s){
  if(!available())return;
  if(s.size()>192*108*6+80||s.find_first_of("\r\n")!=std::string::npos){stop();return;}
  std::lock_guard<std::mutex> lock(st_->mu);if(!st_->response)st_->response=std::move(s);
 }
 void stop(){if(st_)st_->stop.store(true);st_.reset();}
 ~StdioChannel(){stop();}
};
}
