#pragma once
// Native backend-neutral dispatch/admission policy for actual optional RSMPS.
#include "rsmps_gpu_experimental.hpp"
#include <cstddef>
#include <cstdint>
namespace deckboy::rsmps::gpu {
constexpr std::size_t RuntimeHistoryBudget=64u*1024u*1024u;
constexpr int RuntimeMaxAge=2;
inline bool runtimeSize(int w,int h){return validSize(w,h)&&w<=1920&&h<=1080;}
struct RuntimeRequest {
 enum class Mode { None, Kuwahara, Droste };
 Mode mode=Mode::None;
 int radius=0;
 double amount=0.;
 DrosteParams droste{};
 std::uint64_t owner=0,frame=0;
};
inline std::size_t reservation(int w,int h,std::size_t remaining,int delay){
 if(!runtimeSize(w,h)||delay<=0)return 0;
 const std::size_t bytes=static_cast<std::size_t>(w)*h*4;
 const auto cap=std::min<std::size_t>(RuntimeMaxAge+1,remaining/bytes);
 return cap>=2?cap*bytes:0;
}
inline Plan livePlan(int w,int h,const RuntimeRequest& r,const HistoryCursor* history,bool ready){
 if(!ready||!runtimeSize(w,h))return {false,"RSMPS device unavailable or above 1080p",{}};
 if(r.mode==RuntimeRequest::Mode::Kuwahara)return kuwaharaPlan(w,h,std::min(r.radius,12),r.amount,ready);
 if(r.mode==RuntimeRequest::Mode::Droste){
  auto p=r.droste;p.delay=std::min(p.delay,RuntimeMaxAge);
  return drostePlan(w,h,p,Opacity::Unknown,history,r.owner,r.frame,ready);
 }
 return {false,"not RSMPS",{}};
}
// Existing slot's half-size S1/S2 textures are used for logical corner
// reductions, full F1/F2 for accumulation. Shader samples physical size.
enum class Physical { Current, Alternate, Full1, Full2, Small1, Small2, OwnedHistory, None };
struct Binding {Physical resource=Physical::None;int slot=-1;};
inline Binding bind(Ref ref){
 switch(ref.resource){
  case Resource::Current:return {Physical::Current};
  case Resource::Result:return {Physical::Alternate};
  case Resource::AccumA:return {Physical::Full1};
  case Resource::AccumB:return {Physical::Full2};
  case Resource::OpacityA:return {Physical::Small1};
  case Resource::OpacityB:return {Physical::Small2};
  case Resource::History:return {Physical::OwnedHistory,ref.slot};
  default:return {};
 }
}
}
