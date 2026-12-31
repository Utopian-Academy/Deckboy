// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/loop_seam_commit.hpp"
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <thread>
using namespace deckboy::core::loop_seam;
static void require(bool ok,const char* what){if(!ok){std::cerr<<what<<'\n';std::exit(1);}}
// Three threads let go at once. std::barrier would do, but the Intel Mac build
// runs on 10.13 and Apple only has it from 11.
struct StartLine {
  explicit StartLine(int n):left(n) {}
  void arrive_and_wait() {left.fetch_sub(1);while(left.load()>0) std::this_thread::yield();}
  std::atomic<int> left;
};
int main(){
  CommitFence fence;
  require(fence.armExit(0)==0&&fence.armed(),"uncommitted exit is this pass");
  require(!fence.claim(Stream::Video,1)&&!fence.claim(Stream::Audio,1),"both stop at the agreed early seam");
  fence.reset();
  require(fence.claim(Stream::Video,1),"picture claims before I/O");
  require(fence.armExit(0)==1,"late exit respects in-flight picture");
  require(fence.claim(Stream::Audio,1),"sound can reach the same claimed pass");
  require(!fence.claim(Stream::Video,2)&&!fence.claim(Stream::Audio,2),"neither goes beyond deferred seam");
  require(fence.armExit(0)==1,"repeated DEVAMP cannot move the chosen boundary");
  fence.reset();
  require(fence.claim(Stream::Audio,1)&&fence.claim(Stream::Audio,2),"sound reserves two passes first");
  require(fence.armExit(1)==2,"operator exits at furthest committed pass");
  require(fence.claim(Stream::Video,1)&&fence.claim(Stream::Video,2),"picture catches both audio reservations");
  require(!fence.claim(Stream::Audio,3)&&!fence.claim(Stream::Video,3),"both stop at same final seam");
  fence.reset(1);
  require(fence.armed()&&fence.claim(Stream::Video,1)&&!fence.claim(Stream::Video,2),"restarted local numbering preserves deferred exit");
  require(!fence.claim(Stream::Audio,2),"out-of-order reservation refused");
  fence.reset();
  require(!fence.armed()&&fence.claim(Stream::Audio,1),"new TAKE clears committed/armed state");
  fence.reset();fence.setLimit(1);
  require(fence.claim(Stream::Video,1)&&!fence.claim(Stream::Video,2),"finite repeat count caps video lookahead");
  require(fence.claim(Stream::Audio,1)&&!fence.claim(Stream::Audio,2),"finite repeat count caps sound lookahead");
  require(fence.armExit(0)==1,"finite DEVAMP can defer only to committed allowed pass");
  fence.setLimit(0);require(!fence.claim(Stream::Audio,2),"repeat edit cannot undo armed exit");
  fence.reset();fence.setLimit(0);
  require(!fence.claim(Stream::Video,1),"once-only cue cannot preclaim a second pass");
  fence.setLimit(2);require(fence.claim(Stream::Video,1),"extending repeat count permits future claim");
  fence.fail();require(fence.failed()&&!fence.claim(Stream::Audio,1)&&!fence.claim(Stream::Video,2),"failed rewind blocks both new claims");
  require(fence.armExit(0)==1,"failed reservation cannot be silently retracted");
  fence.reset();require(!fence.failed()&&fence.claim(Stream::Audio,1),"reopen restores fresh pass reservations");
  // A decoder may be parked between checking the loop flag and seeking. Race
  // the reservation against the operator request, without relying on sleeps.
  for(int i=0;i<200;++i){
    fence.reset();StartLine ready(3); std::atomic<bool> video{false},audio{false};
    std::thread v([&]{ready.arrive_and_wait();video=fence.claim(Stream::Video,1);});
    std::thread a([&]{ready.arrive_and_wait();audio=fence.claim(Stream::Audio,1);});
    ready.arrive_and_wait();const auto last=fence.armExit(0);v.join();a.join();
    require((last==0&&!video&&!audio)||(last==1&&(video||audio)),"operator and worker claims linearize");
    if(last==1){if(!video)require(fence.claim(Stream::Video,1),"late picture catches audio");if(!audio)require(fence.claim(Stream::Audio,1),"late sound catches picture");}
    require(!fence.claim(Stream::Video,last+1)&&!fence.claim(Stream::Audio,last+1),"no new pass past chosen seam");
  }
  std::cout<<"whole-cue DEVAMP commit fence: early/late, symmetric reservation, restart, 200 concurrent races pass\n";
  return 0;
}
