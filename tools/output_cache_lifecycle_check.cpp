// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/output_runtime.hpp"
#include "core/output_cache_lifecycle.hpp"
#include <iostream>
#include <stdexcept>
namespace cache=deckboy::core::outputcache;
static void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
int main(){
 try{
  constexpr int lane=16,tail=1<<19,transition=1<<20;
  auto slots=cache::deckPermutation({1,0,-1},16,16,16*48,tail,transition);
  require(cache::destination(slots,tail)==tail+1,"tail identity");
  require(cache::destination(slots,transition+lane)==-1,"retired lane transition");
  require(cache::destination(slots,2*transition)==2*transition+1&&cache::destination(slots,4*transition+2)==-1,"matte kernel and field owner identity");
  OutputRuntime r;int destroyed=0,backings=0;
  auto tex=[&](SDL_Texture* p){if(p)++destroyed;};
  auto back=[&](void* p){if(p)++backings;};
  auto pointer=[](int n){return reinterpret_cast<SDL_Texture*>(std::uintptr_t(n));};
  for(int n:{0,1,2,lane,tail,tail+1,transition,transition+1}){
    r.layerBridgeTextures[n]=pointer(n+1);r.layerHdrTextures[n]=pointer(n+1);
    r.heldGpuLookTextures[n]=pointer(n+1);r.layerGpuFxTextures[n]=pointer(n+1);
    r.transitionGpuWraps[n].texture=pointer(n+1);r.transitionGpuWraps[n].texture2D=pointer(n+1);
    r.layerBridgeCueKeys[n]=std::to_string(n);r.layerBridgePixelPointers[n]=n+1;
    r.layerWasVisibleForDiagnostics[n]=true;r.liveUpscaleOff[n]={};r.layerGpuLooks[n].key=std::to_string(n);
    r.heldLookFrames[n].first=std::to_string(n);r.gpuTransitionSlots[n].generation=n+1;
    r.matteSlots[n].generation=n+1;
    r.streamAudioReadSamplesByDeck[n]=n+1;r.ndiAudioReadSamplesByDeck[n]=n+1;
    r.deckLinkAudioReadSamplesByDeck[n]=n+1;r.st2110AudioReadSamplesByDeck[n]=n+1;
#if DECKBOY_INPROC_DECODE
    r.layerPixelBufferTextures[n]=pointer(n+1);r.layerGpuTextures[n]=pointer(n+1);
    r.layerGpuTexture2Ds[n]=pointer(n+1);r.layerGpuFrameIndices[n]=n+1;
#endif
  }
  r.streamAudioDecks={0,1,2,lane};r.webClockDeck=0;
  r.overlayBridgeTextures["transition:0"]=pointer(100);r.overlayBridgeTextures["portal:1"]=pointer(101);
  r.overlayBridgeTextures["clouds:2"]=pointer(102);r.overlayBridgeTextures["0:3"]=pointer(103);
  r.overlayBridgeTextures["1:3"]=pointer(104);r.overlayBridgeTextures["2:3"]=pointer(105);
  r.overlayBridgeTextures["scope:2"]=pointer(106);r.overlayBridgeTextures["transition:2:4"]=pointer(107);
  r.transitionUploadStamps["transition:0"]=55;r.transitionCpuFrames["out:0"].first=77;
  r.transitionCpuFrames["out:2"].first=88;
  cache::remapOutput(r,slots,tex,back);
  require(r.layerBridgeTextures.at(1)==pointer(1)&&r.layerBridgeTextures.at(0)==pointer(2),"swap pictures");
  require(r.layerBridgeTextures.at(tail+1)==pointer(tail+1)&&r.layerBridgeTextures.at(transition+1)==pointer(transition+1),"tail and transition");
  require(!r.layerBridgeTextures.count(2)&&!r.layerBridgeTextures.count(lane),"retired slots");
  require(!r.layerGpuFxTextures.count(2)&&!r.heldGpuLookTextures.count(2),"retired aliases");
  require(r.matteSlots.at(1).generation==1&&r.matteSlots.at(0).generation==2&&!r.matteSlots.count(2)&&!r.matteSlots.count(lane),"matte state swap and retire");
  require(r.heldLookFrames.at(1).first=="0"&&r.layerGpuLooks.at(0).key=="1","held cue identity");
  require(r.layerBridgePixelPointers.at(1)==1&&r.layerBridgeCueKeys.at(0)=="1","stamps");
  require(!r.layerWasVisibleForDiagnostics.count(lane)&&!r.liveUpscaleOff.count(lane),"telemetry gone");
  require(r.streamAudioDecks==std::vector<int>({1,0})&&r.webClockDeck==1,"audio clock");
  require(r.deckLinkAudioReadSamplesByDeck.at(1)==1&&r.st2110AudioReadSamplesByDeck.at(0)==2,"audio cursors");
  require(r.overlayBridgeTextures.at("transition:1")==pointer(100),"transition overlay");
  require(r.overlayBridgeTextures.at("1:3")==pointer(103)&&r.overlayBridgeTextures.at("0:3")==pointer(104),"PiP swap");
  require(!r.overlayBridgeTextures.count("2:3")&&!r.overlayBridgeTextures.count("clouds:2"),"retired overlays");
  require(r.overlayBridgeTextures.at("scope:2")==pointer(106)&&r.overlayBridgeTextures.at("transition:2:4")==pointer(107),"unrelated overlays");
  require(r.transitionUploadStamps.at("transition:1")==55&&r.transitionCpuFrames.at("out:1").first==77&&!r.transitionCpuFrames.count("out:2"),"transition stamps");
#if DECKBOY_INPROC_DECODE
  require(destroyed==14&&backings==4,"owned resources only inc decoder wrappers");
  require(r.layerGpuFrameIndices.at(1)==1&&!r.layerGpuTexture2Ds.count(lane),"decoder identity");
#else
  require(destroyed==10&&backings==2,"owned resources only");
#endif
  std::map<std::pair<int,int>,int> times{{{0,5},10},{{1,5},20},{{2,5},30}};
  cache::remapPairs(times,slots);require(times.at({1,5})==10&&times.at({0,5})==20&&!times.count({2,5}),"overlay timings");
  cache::SlotMap retire;cache::addOwner(retire,1,-1,tail,transition);cache::remapOutput(r,retire,tex,back);
  require(!r.layerBridgeTextures.count(1)&&!r.layerBridgeTextures.count(tail+1)&&!r.layerBridgeTextures.count(transition+1)&&r.layerBridgeTextures.at(0)==pointer(2),"single retire");
  std::cout<<"output lifecycle: swap, tail, transition, lane retire, held identity, PiP and unrelated overlays passed\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
