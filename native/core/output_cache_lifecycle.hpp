// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <charconv>
#include <map>
#include <string>
#include <string_view>
#include <vector>
namespace deckboy::core::outputcache {
using SlotMap = std::map<int,int>;
inline int destination(const SlotMap& slots, int key) {
  auto i = slots.find(key); return i == slots.end() ? key : i->second;
}
inline void addOwner(SlotMap& slots,int old,int next,int tail,int transition) {
  slots[old]=next;
  for (int offset : {tail,transition,tail+transition,2*transition,4*transition})
    slots[old+offset] = next<0 ? -1 : next+offset;
}
inline SlotMap deckPermutation(const std::vector<int>& oldToNew,int maxDecks,int laneBase,int laneCount,int tail,int transition) {
  SlotMap slots;
  for(int d=0;d<maxDecks;++d) addOwner(slots,d,d<static_cast<int>(oldToNew.size())?oldToNew[d]:-1,tail,transition);
  for(int l=laneBase;l<laneBase+laneCount;++l) addOwner(slots,l,-1,tail,transition);
  return slots;
}
// Extract nodes into a fresh map so a swap cannot overwrite either owner.
template<class Map,class Drop> void remap(Map& values,const SlotMap& slots,Drop drop) {
  Map next;
  while(!values.empty()) {
    auto node=values.extract(values.begin()); int key=destination(slots,node.key());
    if(key<0) drop(node.mapped()); else {node.key()=key;next.insert(std::move(node));}
  }
  values.swap(next);
}
template<class Map> void remap(Map& values,const SlotMap& slots) {remap(values,slots,[](auto&){});}
template<class Map> void remapPairs(Map& values,const SlotMap& slots) {
  Map next;
  while(!values.empty()) {
    auto node=values.extract(values.begin());int key=destination(slots,node.key().first);
    if(key>=0){node.key().first=key;next.insert(std::move(node));}
  }
  values.swap(next);
}
inline bool integer(std::string_view value,int& n) {
  auto result=std::from_chars(value.data(),value.data()+value.size(),n);
  return result.ec==std::errc{}&&result.ptr==value.data()+value.size()&&n>=0;
}
// Only exact transition and PiP namespaces; unrelated overlays stay untouched.
inline bool stringDestination(std::string& key,const SlotMap& slots) {
  auto split=key.find(':'); if(split==std::string::npos)return true;
  std::string_view first(key.data(),split),second(key.data()+split+1,key.size()-split-1);
  int old=0,cue=0;
  if(integer(first,old)&&integer(second,cue)) {
    int next=destination(slots,old);if(next<0)return false;
    key=std::to_string(next)+":"+std::to_string(cue);
  } else if((first=="out"||first=="in"||first=="transition"||first=="portal"||
             first=="shatter"||first=="clouds"||first=="ghastly")&&integer(second,old)) {
    int next=destination(slots,old);if(next<0)return false;
    key=std::string(first)+":"+std::to_string(next);
  }
  return true;
}
template<class Map,class Drop> void remapStrings(Map& values,const SlotMap& slots,Drop drop) {
  Map next;
  while(!values.empty()){
    auto node=values.extract(values.begin());
    if(!stringDestination(node.key(),slots))drop(node.mapped());else next.insert(std::move(node));
  }
  values.swap(next);
}
template<class Map> void remapStrings(Map& values,const SlotMap& slots){remapStrings(values,slots,[](auto&){});}
template<class Runtime,class DestroyTexture,class DestroyBacking>
void remapOutput(Runtime& r,const SlotMap& slots,DestroyTexture texture,DestroyBacking backing){
  remap(r.layerBridgeTextures,slots,texture);
  remap(r.layerHdrTextures,slots,texture);
  remap(r.layerSdrTextures,slots,texture);
  remap(r.heldGpuLookTextures,slots,texture);
  remap(r.transitionGpuWraps,slots,[&](auto& v){texture(v.texture);backing(v.texture2D);});
  // GPU FX textures are borrowed from the backend; never destroy here.
  remap(r.layerHdrBuffers,slots);
  remap(r.liveUpscaleOff,slots);
  remap(r.layerBridgeTextureWidths,slots);
  remap(r.layerBridgeTextureHeights,slots);
  remap(r.layerBridgeTextureFormats,slots);
  remap(r.layerBridgeFrameIndices,slots);
  remap(r.layerBridgePixelPointers,slots);
  remap(r.layerBridgeCueKeys,slots);
  remap(r.layerWasVisibleForDiagnostics,slots);
  remap(r.layerLookFrames,slots);
  remap(r.heldLookFrames,slots);
  remap(r.layerFxShrinkUsed,slots);
  remap(r.layerGpuFxTextures,slots);
  remap(r.layerGpuLooks,slots);
  remap(r.layerGpuFxRan,slots);
  remap(r.gpuTransitionSlots,slots);
  if constexpr(requires {r.matteSlots;}) remap(r.matteSlots,slots);
  remap(r.streamAudioReadSamplesByDeck,slots);
  remap(r.ndiAudioReadSamplesByDeck,slots);
  remap(r.deckLinkAudioReadSamplesByDeck,slots);
  remap(r.st2110AudioReadSamplesByDeck,slots);
  remapStrings(r.overlayBridgeTextures,slots,texture);
  remapStrings(r.overlayBridgeTextureWidths,slots);
  remapStrings(r.overlayBridgeTextureHeights,slots);
  remapStrings(r.overlayBridgeTextureFormats,slots);
  remapStrings(r.overlayBridgeFrameIndices,slots);
  remapStrings(r.overlayBridgeCueKeys,slots);
  remapStrings(r.transitionUploadStamps,slots);
  remapStrings(r.transitionCpuFrames,slots);
#if DECKBOY_INPROC_DECODE
  remap(r.layerPixelBufferTextures,slots,texture);
  remap(r.layerPixelBufferFrameIndices,slots);
  remap(r.layerGpuTextures,slots,texture);
  remap(r.layerGpuTexture2Ds,slots,backing);
  remap(r.layerGpuTextureSizes,slots);
  remap(r.layerGpuTextureFormats,slots);
  remap(r.layerGpuFrameIndices,slots);
  r.gpuDownloadScratchDeck=destination(slots,r.gpuDownloadScratchDeck);
  if(r.gpuDownloadScratchDeck<0)r.gpuDownloadScratch={};
#endif
  std::vector<int> decks;
  for(int old:r.streamAudioDecks){int next=destination(slots,old);if(next>=0)decks.push_back(next);}
  r.streamAudioDecks.swap(decks);
  r.webClockDeck=destination(slots,r.webClockDeck);
}
}
