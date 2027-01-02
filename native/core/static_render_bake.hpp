#pragma once
// Offline job-local, decoded still -> stateless CPU effect output only.
// No live/program access, no persistent project/cache path and no reuse between jobs.
#include "shot_bake_cache.hpp"
#include "sha256.hpp"
#include "cue_effects.hpp"
#include <bit>
namespace deckboy::core::shotbake {
constexpr std::size_t staticRenderBakeBudget = 64u * 1024u * 1024u;
inline bool staticRenderStackEligible(const std::vector<effects::CueEffect>& stack) {
  bool active = false;
  if (stack.size() > 12) return false;
  for (const auto& fx: stack) {
    if (fx.bypassed) continue;
    for (const auto& l: fx.lfo) if (l.on) return false;
    // audited pure RGB LUT/per-pixel operations, no time, history, motion or external assets
    switch(fx.kind) {
      case effects::CueEffectKind::None: continue;
      case effects::CueEffectKind::Invert:
      case effects::CueEffectKind::Posterise:
      case effects::CueEffectKind::Solarise:
      case effects::CueEffectKind::Threshold: break;
      default: return false;
    }
    for(float p:{fx.amount,fx.paramA,fx.paramB,fx.paramC,fx.paramD,fx.paramE,fx.paramF})
      if (!std::isfinite(p) || p < 0 || p > 1) return false;
    active = active || fx.amount > 0.0005f;
  }
  return active;
}
inline void hashWord(Sha256& hash, std::uint32_t n) {
  const std::uint8_t bytes[4]{static_cast<uint8_t>(n>>24),static_cast<uint8_t>(n>>16),static_cast<uint8_t>(n>>8),static_cast<uint8_t>(n)};
  hash.update(bytes,4);
}
inline std::optional<Key> staticRenderKey(const std::string& jobOwner, const std::string& cueUuid,
  int width,int height,int fps,std::span<const uint8_t> frozenDecoded,
  const std::vector<effects::CueEffect>& stack) {
  if(!staticRenderStackEligible(stack) || width<=0 || height<=0 ||
    width>8192 || height>8192 || fps<=0 || fps>60 ||
    frozenDecoded.size()!=4ull*width*height ||
    frozenDecoded.size() > staticRenderBakeBudget - metadataCharge - 1) return std::nullopt;
  Key k; k.projectId=jobOwner; k.cueUuid=cueUuid;
  k.inputs=Inputs::Deterministic; k.width=width;k.height=height;k.frameCount=1;
  k.fpsNumerator=fps;k.fpsDenominator=1;
  Sha256 source; source.update(frozenDecoded.data(),frozenDecoded.size()); k.sourceContent=source.digest();
  Sha256 order,params;
  hashWord(order,static_cast<uint32_t>(stack.size()));
  for(const auto& fx:stack){
    hashWord(order,static_cast<uint32_t>(fx.kind));hashWord(order,fx.bypassed?1u:0u);
    // bypassed effects have no pixel dependency; their order and state are still fingerprinted
    if(fx.bypassed || fx.kind==effects::CueEffectKind::None)continue;
    for(float p:{fx.amount,fx.paramA,fx.paramB,fx.paramC,fx.paramD,fx.paramE,fx.paramF})
      hashWord(params,std::bit_cast<uint32_t>(p));
    hashWord(params,static_cast<uint32_t>(fx.choiceA));hashWord(params,static_cast<uint32_t>(fx.choiceB));
    hashWord(params,fx.colour);
  }
  k.orderedEffects=order.digest();k.parameterValues=params.digest();
  k.masksAndAssets=Sha256::of("none:pre-placement/no-grade/static-whitelist/v1");
  k.inputSequence=k.sourceContent;
  // No cross-job use; this schema identifies the actual CPU pre-placement stage.
  k.renderer=Sha256::of("deckboy-static-render-rgba8-cpu-lut-v1");
  if(!payloadBytes(k))return std::nullopt;
  return k;
}
class StaticRenderBake {
  Cache cache_{staticRenderBakeBudget};
  std::optional<Key> key_;
 public:
  bool bake(const std::string& owner,const std::string& cueUuid,int w,int h,int fps,
            std::span<const uint8_t> pixels,const std::vector<effects::CueEffect>& stack){
    cache_.discard();key_.reset();
    auto k=staticRenderKey(owner,cueUuid,w,h,fps,pixels,stack);
    if(!k)return false;
    auto stage=cache_.begin(*k,Quality::ExactPixels);if(!stage)return false;
    try {
      std::vector<uint8_t> result(pixels.begin(),pixels.end());
      effects::CueEffectContext ctx;ctx.width=w;ctx.height=h;ctx.frameIndex=0;ctx.seconds=0;
      effects::applyCueEffectStack(result,stack,ctx);
      if(!stage->put(0,result) || !cache_.publish(std::move(*stage)))return false;
      key_=std::move(k);
      return true;
    } catch(...) {cache_.discard();return false;}
  }
  // only called from the owning offline worker; no public/program/stale read
  bool copy(std::vector<uint8_t>& dst) const {
    if(!key_)return false;
    auto r=cache_.read(*key_,Use::PreferFresh,Purpose::Export);
    if(r.result!=Result::Fresh || !r.clip)return false;
    auto frame=r.clip->frame(0);if(frame.empty())return false;
    dst.assign(frame.begin(),frame.end());return true;
  }
};
}
