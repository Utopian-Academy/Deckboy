// SPDX-License-Identifier: MIT
// Actual source adapter and internal parameter entry point: no SDL/GPU required.
#include "../native/core/param_lfo.hpp"
#include <iostream>
#include <mutex>
using namespace deckboy::experimental::musical;
using deckboy::effects::lfoMusicalUnit;
void check(bool b,const char* why){if(!b){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
int main(){
  Runtime rt;
  constexpr Source live{Feed::Live,1,48000},p1{Feed::Playlist,2,48000},p2{Feed::Playlist,3,96000};
  std::array<std::int16_t,4096*2> pcm{};
  for(std::size_t i=0;i<4096;++i)pcm[2*i]=pcm[2*i+1]=static_cast<std::int16_t>(16000*std::sin(i*.1));
  rt.select(0,live);check(!rt.wanted(Feed::Live),"default no demand");
  rt.push(Feed::Live,1,pcm.data(),4096,0);check(rt.droppedFrames(Feed::Live)==0,"off tap no accounting");
  check(lfoMusicalUnit(Signal::Silence)==1,"initial neutral");
  rt.select(1,live);check(rt.wanted(Feed::Live)&&!rt.wanted(Feed::Playlist),"live selects");
  rt.push(Feed::Live,1,pcm.data(),4096,1);
  check(rt.droppedFrames(Feed::Live)>=2048,"bounded oversize");
  auto wait=[&](Source s,std::uint64_t t){
    for(unsigned i=0;i<35;++i){
      rt.push(s.feed,s.identity,pcm.data(),256,t+i*5);
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
      rt.poll(t+i*5);
    }
    check(lfoMusicalUnit(Signal::Level)>.01f,"typed LFO consumer receives signal");
  };
  wait(live,10);
  rt.poll(400);check(lfoMusicalUnit(Signal::Silence)==1,"idle age neutral");
  rt.select(401,p1);
  check(!rt.wanted(Feed::Live)&&rt.wanted(Feed::Playlist),"source isolation");
  check(lfoMusicalUnit(Signal::Silence)==1,"source switch cleared");
  rt.push(Feed::Playlist,3,pcm.data(),4096,402);
  check(rt.droppedFrames(Feed::Playlist)==0,"wrong identity refused");
  wait(p1,403);
  rt.invalidate(Feed::Playlist,3);check(rt.wanted(Feed::Playlist),"unrelated device ignored");
  rt.invalidate(Feed::Playlist,2);check(!rt.wanted(Feed::Playlist),"selected device invalidated");
  rt.select(700,p2);wait(p2,700);
  std::mutex existingVu;
  auto producer=[&](std::uintptr_t id){
    for(int i=0;i<3000;++i){std::lock_guard lock(existingVu);rt.push(Feed::Playlist,id,pcm.data(),256,900);}
  };
  std::thread a(producer,2),b(producer,3);
  rt.stop();a.join();b.join();
  check(!rt.wanted(Feed::Playlist),"stop joins and closes demand");
  check(lfoMusicalUnit(Signal::Silence)==1,"stop clears");
  rt.select(901,live);wait(live,902);
  rt.select(1080,live);rt.select(2200,live);check(!rt.wanted(Feed::Live),"expired demand closes worker");
  std::cout<<"PASS source/epoch/rate/demand/overflow/neutral/freshness/serialized producers/shutdown; internal lfoMusicalUnit actual header; Runtime bytes="<<sizeof(rt)<<"\n";
}
