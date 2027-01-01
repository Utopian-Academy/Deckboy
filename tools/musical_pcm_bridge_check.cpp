#include "engine/musical_pcm_bridge.hpp"
#include <thread>
#include <atomic>
#include <cstdlib>
#include <cstdio>
#include <vector>
using namespace deckboy::experimental::musical;
static void check(bool b,const char* s){if(!b){std::fprintf(stderr,"FAIL %s\n",s);std::exit(1);}}
int main(){
 PcmQueue q;std::array<std::int16_t,packetFrames*channels> a{};PcmPacket p;
 check(!q.wanted()&&!q.tryPush(a.data(),packetFrames,48000,0,1)&&!q.pop(p),"default off");
 q.setWanted(true);for(std::size_t i=0;i<packetSlots;++i)check(q.tryPush(a.data(),packetFrames,48000,i*packetFrames,1),"fill");
 check(!q.tryPush(a.data(),packetFrames,48000,packetSlots*packetFrames,1)&&q.dropped()==1,"overflow nonblocking");
 PacketConsumer c;c.select(1);std::uint64_t count=0,last=0;
 auto emit=[&](const Frame& f){++count;last=f.sampleEnd;};
 for(std::size_t i=0;i<packetSlots;++i){check(q.pop(p)&&p.first==i*packetFrames,"FIFO exact");check(c.consume(p,emit),"worker consume");}
 check(!q.pop(p)&&count==packetSlots*packetFrames*featureRate/48000,"frame count");
 check(q.tryPush(a.data(),packetFrames,48000,(packetSlots+1)*packetFrames,1)&&q.pop(p)&&c.consume(p,emit),"after drop");
 check(c.bus().discontinuities()==1&&last>(packetSlots+1)*packetFrames,"gap resets analysis");
 c.select(2);check(!c.consume(p,emit)&&!c.bus().enabled(),"stale epoch refused");
 check(q.tryPush(a.data(),packetFrames,44100,40000,2)&&q.pop(p)&&c.consume(p,emit),"new epoch");
 check(c.bus().latest().sampleRate==44100,"new rate");c.stop();check(!c.bus().enabled(),"worker stopped");
 // Independent concurrent handoff stress. Retry/yield only in test producer,
 // never production callback: proves order/content rather than timing.
 PcmQueue stress;stress.setWanted(true);constexpr std::uint32_t n=40000;
 std::atomic<bool> failed{false};
 std::thread writer([&]{for(std::uint32_t i=0;i<n;++i){std::array<std::int16_t,8> s{};for(unsigned k=0;k<8;++k)s[k]=std::int16_t((i+k)%30000);while(!stress.tryPush(s.data(),4,48000,std::uint64_t(i)*4,77))std::this_thread::yield();}});
 std::thread reader([&]{for(std::uint32_t i=0;i<n;++i){PcmPacket pp;while(!stress.pop(pp))std::this_thread::yield();if(pp.first!=std::uint64_t(i)*4||pp.count!=4||pp.sourceEpoch!=77)failed=true;for(unsigned k=0;k<8;++k)if(pp.stereo[k]!=std::int16_t((i+k)%30000))failed=true;}});
 writer.join();reader.join();check(!failed.load(),"concurrent FIFO content");
 check(sizeof(PcmQueue)<20000,"bounded queue <20KiB");
 std::printf("PASS SPSC default-off, overflow, gap/restart, stale epoch, rate switch, FIFO and %u concurrent packets, %zu byte queue\n",n,sizeof(PcmQueue));
}
