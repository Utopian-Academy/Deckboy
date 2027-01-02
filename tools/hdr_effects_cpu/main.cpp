// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// The plan an output would run (makePlan, included whole with its file), run by
// the processor on the shaders check_hdr_effects_cpu.py turned into C++.
#include "engine/gpu_effects.cpp"
#include "engine/hdr_effects_check.hpp"
#include "hlsl_on_cpu.hpp"
namespace hl {
#include "kernels.inc"
}
using namespace deckboy::gpu; namespace fx=deckboy::effects;
struct Dev { hl::Buf b[BUF_COUNT]; bool deep; bool keptValid=false; int keptCur=K0; std::uint32_t keptKey=0,keptFrame=0; std::uint64_t moshOwner=0; bool moshPrimed=false; hl::Buf table; hl::Buf hist[8]; rg::HistoryCursor cursor{}; hl::Buf scratch[2]; pg::Slot<hl::Buf*> pick; pg::BudgetLedger ledger; };
template<class A,class B> void go(bool deep,const std::string& n,const void* p,size_t by,const hl::Buf* s,const hl::Buf* a,const hl::Buf* t,hl::Buf* d,int gx,int gy,bool lin=false){ if(deep) hl::dispatch<B>(n,p,by,s,a,t,d,gx,gy,lin); else hl::dispatch<A>(n,p,by,s,a,t,d,gx,gy,lin); }
struct PickB { Dev& d; hl::Buf* allocate(pg::Extent e,pg::TextureFormat){auto* b=new hl::Buf; b->make(e.w,e.h,false); return b;} bool retire(hl::Buf*,std::size_t){return true;}
 bool encode(pg::Stage st,hl::Buf* s,hl::Buf* a,hl::Buf* t,pg::Extent e,const pg::Uniforms& u){ const int i=(int)st; const char* n[]={"pickupUpdateMain","pickupCorrectionMain","pickupCompositeMain"}; if(i<2) go<hl::SdrPickUp,hl::DeepPickUp>(d.deep,n[i],&u,sizeof u,s,a,nullptr,t,(e.w+7)/8,(e.h+7)/8,true); else go<hl::SdrPickComp,hl::DeepPickComp>(d.deep,n[i],&u,sizeof u,s,a,nullptr,t,(e.w+7)/8,(e.h+7)/8,true); return true; } };
// src: linear light picture if deep, else bytes picture
bool run(Dev& d,const hl::Buf& in,int w,int h,const std::vector<fx::CueEffect>& st,const fx::CueEffectContext& ctx,bool toSdr,const HdrLook& look,hl::Buf& out){
  bool ok=false; auto plan=makePlan(st,w,h,ctx,ok,true,true,true,true,d.deep); if(st.empty()) ok=true; if(!ok){fprintf(stderr,"no plan\n");return false;}
  for(int b=0;b<BUF_COUNT;++b){int bw,bh;bufSize(b,w,h,bw,bh);d.b[b].make(bw,bh,!d.deep);}
  using A=hl::SdrCore;using B=hl::DeepCore; Params io; io.width=io.srcW=w;io.height=io.srcH=h;io.i0=toSdr;
  if(d.deep) hl::dispatch<B>("inMain",&io,sizeof io,&in,&in,nullptr,&d.b[CUR],(w+7)/8,(h+7)/8); else d.b[CUR]=in;
  bool sw=false; if(d.deep&&look.active()){ Params q=io; gradeParams(look,q); hl::dispatch<B>("gradeMain",&q,sizeof q,&d.b[CUR],&d.b[CUR],nullptr,&d.b[ALT],(w+7)/8,(h+7)/8); sw=true; } for(auto& p:plan) if(p.table){ d.table.make(p.tableW,p.tableH,false); memcpy(d.table.px.data(),p.table->data(),p.table->size()*4); break; }
  auto disp=[&](Entry e,const Params& p,int s,int a,int t,int gx,int gy){ go<A,B>(d.deep,kEntryNames[e],&p,sizeof p,&d.b[s],&d.b[a],&d.table,&d.b[t],gx,gy); return true; };
  for(auto& pass:plan){ const int gx=pass.groupsX>0?pass.groupsX:(pass.w+7)/8,gy=pass.groupsY>0?pass.groupsY:(pass.h+7)/8; const int cur=physical(CUR,sw),alt=physical(ALT,sw);
    if(pass.pickup.owner){ PickB b{d}; auto r=pass.pickup; r.generation=1; if(!pg::encode(d.pick,d.ledger,b,r,{true,true,true},&d.b[cur],&d.b[alt])) return false; pg::finish(d.pick,d.ledger,b,true); sw=!sw; continue; }
    if(pass.tapePhysical.active){ auto pl=tg::makePlan(w,h,pass.tapePhysical,true); if(!pl.admitted) return false; for(auto& s:d.scratch) s.make(pl.work.w,pl.work.h,!d.deep); auto res=[&](tg::Resource x)->hl::Buf*{switch(x){case tg::Resource::Current:return &d.b[cur];case tg::Resource::Alternate:return &d.b[alt];case tg::Resource::Small1:return &d.scratch[0];default:return &d.scratch[1];}};
      const char* n[]={"tapePhysicalDownMain","tapePhysicalModelMain","tapePhysicalMixMain"}; for(unsigned i=0;i<pl.count;++i){auto& q=pl.passes[i]; go<hl::SdrTape,hl::DeepTape>(d.deep,n[(int)q.stage],&q.params,sizeof(Params),res(q.source),res(q.aux),nullptr,res(q.destination),q.gx,q.gy);} sw=!sw; continue; }
    if(pass.rsmps.mode!=rg::RuntimeRequest::Mode::None){ auto& r=pass.rsmps; size_t want=0; if(r.mode==rg::RuntimeRequest::Mode::Droste){ want=rg::reservation(w,h,rg::RuntimeHistoryBudget,r.droste.delay); auto s=rg::stepHistory(d.cursor,r.owner,w,h,r.frame,false,r.droste.delay,want); if(s.write) d.hist[s.slot]=d.b[cur]; }
      auto pl=rg::livePlan(w,h,r,&d.cursor,true); if(!pl.admitted||pl.passes.empty()) return false; auto res=[&](rg::Ref ref)->hl::Buf*{auto b=rg::bind(ref);switch(b.resource){case rg::Physical::Current:return &d.b[cur];case rg::Physical::Alternate:return &d.b[alt];case rg::Physical::Full1:return &d.b[F1];case rg::Physical::Full2:return &d.b[F2];case rg::Physical::Small1:return &d.b[S1];case rg::Physical::Small2:return &d.b[S2];case rg::Physical::OwnedHistory:return &d.hist[b.slot];default:return nullptr;}};
      const char* n[]={"rsmpsKuwaharaMain","rsmpsAlphaReduceMain","rsmpsDrosteMain","rsmpsDrosteMixMain"}; for(auto& q:pl.passes) go<hl::SdrRsmps,hl::DeepRsmps>(d.deep,n[(int)q.stage],&q.params,sizeof(Params),res(q.source),res(q.aux),nullptr,res(q.destination),q.groupsX,q.groupsY); sw=!sw; continue; }
    if(pass.kept==1){ const auto f=pass.params.frame; const bool mosh=pass.moshOwner!=0; const bool fresh=!d.keptValid||d.keptKey!=pass.keptKey||f<d.keptFrame||f>d.keptFrame+120||(mosh&&(d.moshOwner!=pass.moshOwner||pass.moshReset));
      if(fresh){ disp(pass.init,pass.params,cur,cur,d.keptCur,gx,gy); d.keptValid=true;d.keptKey=pass.keptKey; if(mosh){d.moshOwner=pass.moshOwner;d.moshPrimed=false;} if(!pass.stepAfterInit){d.keptFrame=f;continue;} } else if(f==d.keptFrame) continue;
      const int nx=d.keptCur==K0?K1:K0; disp(pass.entry,pass.params,cur,d.keptCur,nx,gx,gy); d.keptCur=nx;d.keptFrame=f; if(mosh)d.moshPrimed=true; continue; }
    const int aux=pass.kept==2?d.keptCur:physical(pass.aux,sw); Params q=pass.params; if(pass.entry==E_MOSH_SHOW) q.f14=d.moshPrimed?1:0;
    disp(pass.entry,q,physical(pass.src,sw),aux,physical(pass.dst,sw),gx,gy); if(pass.dst==ALT) sw=!sw; }
  if(d.deep){ out.make(w,h,false); hl::dispatch<B>("outMain",&io,sizeof io,&d.b[physical(CUR,sw)],&d.b[ALT],nullptr,&out,(w+7)/8,(h+7)/8); } else out=d.b[physical(CUR,sw)];
  return true; }

struct Emu final : deckboy::hdreffects::Runner { std::unique_ptr<Dev> a=std::make_unique<Dev>(),b=std::make_unique<Dev>(); bool gradeOn=false;
  void fresh() override { a=std::make_unique<Dev>();b=std::make_unique<Dev>(); }
  bool sdr(const deckboy::hdreffects::Bytes& in,int w,int h,const std::vector<fx::CueEffect>& st,const fx::CueEffectContext& ctx,deckboy::hdreffects::Bytes& out) override { a->deep=false; hl::Buf p,o; p.make(w,h,true); for(size_t i=0;i<in.size();++i) p.px[i/4][i%4]=in[i]/255.f; if(!run(*a,p,w,h,st,ctx,false,{},o)) return false; out.resize(in.size()); for(size_t i=0;i<in.size();++i) out[i]=(std::uint8_t)std::lround(o.px[i/4][i%4]*255); return true; }
  bool hdr(const deckboy::hdreffects::Light& in,int w,int h,const std::vector<fx::CueEffect>& st,const fx::CueEffectContext& ctx,bool toSdr,const HdrLook& look,deckboy::hdreffects::Light& out,std::string& why) override { b->deep=true; hl::Buf p,o; p.make(w,h,false); for(size_t i=0;i<in.size();++i) p.px[i/4][i%4]=in[i]; if(!run(*b,p,w,h,st,ctx,toSdr,look,o)){why="no plan";return false;} out.resize(in.size()); for(size_t i=0;i<in.size();++i) out[i]=o.px[i/4][i%4]; return true; } };
int main(int argc,char** argv){ Emu e; return deckboy::hdreffects::checkAll(&e,std::vector<std::string>(argv+1,argv+argc)); }
