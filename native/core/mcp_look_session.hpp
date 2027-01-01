// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// New independent default-deny look-proposal core; no sockets or filesystem.
#pragma once
#include "cue_effects.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
namespace deckboy::mcp_look {
using deckboy::effects::CueEffect;
using deckboy::effects::CueEffectKind;
using Stack=std::vector<CueEffect>;
struct Policy {bool read=false,build=false,previewImage=false,proposeSave=false;};
struct Result {bool ok; const char* code;};
constexpr Result yes{true,"ok"};
inline Result no(const char* why){return {false,why};}
constexpr std::size_t maxEffects=8;
constexpr int imageW=192,imageH=108;
struct NamedEffect {std::string_view token;CueEffectKind kind;};
inline constexpr std::array<NamedEffect,8> allowed{{
 {"vignette",CueEffectKind::Vignette},{"posterise",CueEffectKind::Posterise},
 {"solarise",CueEffectKind::Solarise},{"levels",CueEffectKind::Levels},
 {"blur",CueEffectKind::Blur},{"glow",CueEffectKind::Glow},
 {"scanlines",CueEffectKind::Scanlines},{"channel_offset",CueEffectKind::ChannelOffset}
}};
inline std::optional<CueEffectKind> effect(std::string_view t){for(auto k:allowed)if(k.token==t)return k.kind;return {};}
inline bool validName(std::string_view n){
 if(n.empty()||n.size()>40)return false;
 for(char c:n)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'))return false;
 return true;
}
struct Proposal {std::uint64_t draftRevision=0,ownerRevision=0;std::string name;Stack stack;};
class Session {
 Policy policy_{};
 std::uint64_t revision_=0;
 Stack draft_;
 std::optional<Proposal> pending_;
 // Only the application owner bridge may call these methods on its main thread.
 // No RPC exposes the owner methods.
 public:
 void ownerPolicy(Policy p){policy_=p; ++revision_;draft_.clear();pending_.reset();}
 const Policy& policy()const{return policy_;}
 std::uint64_t revision()const{return revision_;}
 const Stack& draft()const{return draft_;}
 const std::optional<Proposal>& pending()const{return pending_;}
 Result inspect()const{return policy_.read?yes:no("disabled");}
 Result append(std::uint64_t rev,std::string_view token,double amount){
  if(!policy_.read||!policy_.build)return no("build_disabled");
  if(rev!=revision_)return no("stale_revision");
  if(draft_.size()>=maxEffects)return no("stack_limit");
  auto k=effect(token);if(!k)return no("effect_not_allowed");
  if(!std::isfinite(amount)||amount<0||amount>0.80)return no("amount_out_of_range");
  CueEffect fx;fx.kind=*k;deckboy::effects::applyCueEffectArrivalDefaults(fx);
  fx.amount=float(amount);draft_.push_back(fx);++revision_;pending_.reset();return yes;
 }
 Result begin(std::uint64_t rev){
  if(!policy_.read||!policy_.build)return no("build_disabled");
  if(rev!=revision_)return no("stale_revision");
  draft_.clear();pending_.reset();++revision_;return yes; // clears scratch only, never project
 }
 Result preview(std::uint64_t rev,std::vector<std::uint8_t>& rgb)const{
  rgb.clear();if(!policy_.read||!policy_.previewImage)return no("preview_disabled");
  if(rev!=revision_)return no("stale_revision");
  // Built-in synthetic color test pattern only. No input from desktop, files, URL,
  // stream, camera or program; no capture callback and no device readback.
  std::vector<std::uint8_t> p(imageW*imageH*4);
  for(int y=0;y<imageH;++y)for(int x=0;x<imageW;++x){
   const int j=(y*imageW+x)*4;const int b=x*6/imageW;
   const int t=(y*255)/(imageH-1);
   const std::array<std::array<int,3>,6> colors{{{{255,55,80}},{{245,170,20}},{{50,220,110}},{{30,180,230}},{{105,80,240}},{{215,80,210}}}};
   for(int c=0;c<3;++c)p[j+c]=std::uint8_t((colors[b][c]*(110+t/2))/255);
   p[j+3]=255;
  }
  deckboy::effects::CueEffectContext ctx;ctx.width=imageW;ctx.height=imageH;ctx.seconds=0;ctx.frameIndex=0;
  deckboy::effects::applyCueEffectStack(p,draft_,ctx);
  rgb.resize(imageW*imageH*3);for(std::size_t i=0;i<rgb.size()/3;++i)for(int c=0;c<3;++c)rgb[i*3+c]=p[i*4+c];
  return yes;
 }
 Result propose(std::uint64_t rev,std::string_view name,std::uint64_t ownerRev){
  if(!policy_.read||!policy_.build||!policy_.proposeSave)return no("save_proposal_disabled");
  if(rev!=revision_)return no("stale_revision");
  if(!validName(name))return no("invalid_name");
  if(draft_.empty())return no("empty_draft");
  pending_=Proposal{rev,ownerRev,std::string(name),draft_};return yes;
 }
 // Local owner only. Callback must be the real App's validated create-only preset
 // transaction: same revision, fresh preset name, one undo snapshot; no generic
 // command/path. On failure no confirmation is consumed, project unchanged.
 template<class Commit>
 Result ownerAccept(std::uint64_t draftRev,std::uint64_t ownerRev,Commit commit){
  if(!policy_.read||!policy_.build||!policy_.proposeSave)return no("save_proposal_disabled");
  if(!pending_||pending_->draftRevision!=draftRev||draftRev!=revision_||pending_->ownerRevision!=ownerRev)return no("stale_proposal");
  if(!commit(*pending_))return no("owner_commit_refused");
  pending_.reset();++revision_;return yes;
 }
 void ownerCancel(){pending_.reset();++revision_;}
};
} // namespace deckboy::mcp_look
