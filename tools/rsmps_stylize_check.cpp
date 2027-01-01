// Exact native effect stack test of optional RSMPS stylize lane.
// Build: g++ -std=c++20 -O2 -pthread -DDECKBOY_EXPERIMENTAL_RSMPS -DDECKBOY_EXPERIMENTAL_RSMPS_CPU_ORACLE -I native tools/rsmps_stylize_check.cpp -o rsmps_stylize_check
#include "core/cue_effects.hpp"
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <random>
#include <vector>
using deckboy::effects::CueEffect;
using deckboy::effects::CueEffectKind;
using deckboy::effects::CueEffectContext;
using deckboy::effects::applyCueEffectStack;
using Pict=std::vector<std::uint8_t>;
static int passed=0;
void check(bool b,const char* msg){if(!b){std::cerr<<"FAIL "<<msg<<"\n";std::exit(1);}++passed;std::cout<<"PASS "<<msg<<"\n";}
static Pict pattern(int w,int h,bool alpha=false){
 Pict p(static_cast<std::size_t>(w)*h*4);
 for(int y=0;y<h;++y)for(int x=0;x<w;++x){auto i=4*(static_cast<std::size_t>(y)*w+x);p[i]=(x*19+y*5)%256;p[i+1]=(x*4+y*11)%256;p[i+2]=(x*9+y*7)%256;p[i+3]=alpha?((x+y)%5?160:0):255;}
 return p;
}
[[maybe_unused]] static Pict solid(int w,int h,std::array<std::uint8_t,4> c){
 Pict p(static_cast<std::size_t>(w)*h*4);for(std::size_t i=0;i<p.size();i+=4)std::copy(c.begin(),c.end(),p.begin()+static_cast<std::ptrdiff_t>(i));return p;
}
#ifdef DECKBOY_EXPERIMENTAL_RSMPS
// independent scalar four-quadrant reference, brute-force edge clamp, same
// near-tie specification but no shared implementation or rolling state.
Pict naive(const Pict& src,int w,int h,int r,double amt){
 Pict p=src;
 for(int y=0;y<h;++y)for(int x=0;x<w;++x){
  auto at=(static_cast<std::size_t>(y)*w+x)*4;if(!src[at+3])continue;
  struct Q{double c[3]={0,0,0};double a=0,l=0,ll=0,v=0;};Q q[4];
  double minv=1e30;
  for(int n=0;n<4;n++){
   int sx=(n&1)?1:-1,sy=(n&2)?1:-1;
   for(int j=0;j<=r;j++)for(int i=0;i<=r;i++){
    auto z=(static_cast<std::size_t>(std::clamp(y+j*sy,0,h-1))*w+std::clamp(x+i*sx,0,w-1))*4;
    double a=src[z+3],l=(19*src[z]+183*src[z+1]+54*src[z+2]+128)>>8;
    q[n].a+=a;q[n].l+=a*l;q[n].ll+=a*l*l;
    for(int k=0;k<3;k++)q[n].c[k]+=a*src[z+k];
   }
   q[n].v=q[n].a>0?std::max(0.,q[n].ll/q[n].a-std::pow(q[n].l/q[n].a,2)):1e30;minv=std::min(minv,q[n].v);
  }
  double c[3]={0,0,0},sum=0;
  for(auto& v:q)if(v.a&&v.v<=minv+1.){double wt=std::max(0.,1.-(v.v-minv));sum+=wt;for(int k=0;k<3;k++)c[k]+=wt*v.c[k]/v.a;}
  if(sum>0)for(int k=0;k<3;k++)p[at+k]=static_cast<std::uint8_t>(std::clamp(std::lround(src[at+k]+amt*(c[k]/sum-src[at+k])),0L,255L));
 }
 return p;
}
static int maxdiff(const Pict& a,const Pict& b){int m=0;for(std::size_t i=0;i<a.size();++i)m=std::max(m,std::abs(int(a[i])-int(b[i])));return m;}
#endif
int main(){
 using namespace deckboy::effects;
 check(cueEffectFromToken("flow_mosh")==CueEffectKind::FlowMosh,"unchanged existing token");
 std::cout<<"FLOW_MOSH_ENUM "<<static_cast<int>(CueEffectKind::FlowMosh)<<" COUNT "<<static_cast<int>(CueEffectKind::Count)<<"\n";
 CueEffectContext ctx;ctx.width=32;ctx.height=24;
 auto base=pattern(ctx.width,ctx.height),old=base;
 CueEffect inv;inv.kind=CueEffectKind::Invert;inv.amount=0.7f;inv.paramA=.5f;
 applyCueEffectStack(old,{inv},ctx);
 std::uint64_t hash=1469598103934665603ULL;for(auto i:old)hash=(hash^i)*1099511628211ULL;
 std::cout<<"OLD_INVERT_HASH "<<hash<<"\n";
#ifndef DECKBOY_EXPERIMENTAL_RSMPS
 check(cueEffectFromToken("kuwahara")==CueEffectKind::Kuwahara&&!cueEffectSelectable(CueEffectKind::Kuwahara),"stable Kuwahara token, not selectable by default");
 check(cueEffectFromToken("droste")==CueEffectKind::Droste&&!cueEffectSelectable(CueEffectKind::Droste),"stable Droste token, not selectable by default");
#else
 using namespace deckboy::rsmps;
 check(cueEffectFromToken("kuwahara")==CueEffectKind::Kuwahara&&cueEffectFromToken("droste")==CueEffectKind::Droste,"experimental tokens explicit only");
 check(!cueEffectKindAnimates(CueEffectKind::Kuwahara)&&cueEffectKindAnimates(CueEffectKind::Droste),"still/animated classification");
 for(auto wh:{std::pair{1,1},std::pair{1,7},std::pair{13,1},std::pair{17,14},std::pair{32,24}}){
  auto p=pattern(wh.first,wh.second,true);auto original=p;
  for(int r:{0,1,4,16}){
   p=original;check(kuwahara(p,wh.first,wh.second,r,.75),"Kuwahara valid geometry/radius");
   const auto expected=naive(original,wh.first,wh.second,r,.75);
   check(maxdiff(p,expected)<=1,"rolling four-quadrant matches independent brute force (<=1 code)");
  }
 }
 auto alpha=pattern(32,24,true),a=alpha;
 check(kuwahara(a,32,24,4,1),"alpha filter valid");
 bool exact=true,hidden=true;for(std::size_t i=0;i<a.size();i+=4){exact&=a[i+3]==alpha[i+3];if(!alpha[i+3])for(int k=0;k<3;k++)hidden&=a[i+k]==alpha[i+k];}
 check(exact&&hidden,"center alpha and hidden transparent color exact");
 auto flat=solid(32,24,{11,72,198,123}),f=flat;kuwahara(f,32,24,16,1);check(f==flat,"flat translucent color exact");
 Pict edge=solid(64,32,{0,0,8,255});for(int y=0;y<32;y++)for(int x=32;x<64;x++){auto i=(static_cast<std::size_t>(y)*64+x)*4;edge[i]=edge[i+1]=edge[i+2]=240;}
 auto e=edge;kuwahara(e,64,32,8,1);check(e==edge,"solid high-contrast edge preserved exactly");
 auto p=base,q=base;kuwahara(p,32,24,5,1);kuwahara(q,32,24,5,1);check(p==q&&p!=base,"deterministic repeat and real filtering");
 CueEffect kw;kw.kind=CueEffectKind::Kuwahara;kw.paramA=.25f;kw.amount=.75f;
 p=base;q=base;applyCueEffectStack(p,{kw},ctx);kuwahara(q,32,24,4,.75);check(p==q,"actual Deckboy CPU effect stack invokes Kuwahara");
 kw.amount=0;p=base;applyCueEffectStack(p,{kw},ctx);check(p==base,"actual stack zero amount no-op");
 kw.amount=1;kw.bypassed=true;p=base;applyCueEffectStack(p,{kw},ctx);check(p==base,"actual stack bypass no-op");
 DrosteParams dp;dp.scale=.42;dp.rotation=.23;dp.centerX=.48;dp.centerY=.56;
 p=base;q=base;dp.phase=0;droste(p,32,24,dp,nullptr,0,false);dp.phase=1;droste(q,32,24,dp,nullptr,0,false);check(p==q&&p!=base,"exact whole-level loop, actual nested opaque picture");
 auto neg=base;dp.phase=-1;droste(neg,32,24,dp,nullptr,0,false);check(neg==p,"exact negative whole-level loop");
 auto near=base;dp.phase=1.-1e-6;droste(near,32,24,dp,nullptr,0,false);check(maxdiff(p,near)<=2,"near-wrap pixel convergence");
 auto op=solid(64,32,{17,113,200,255});for(double phase:{0.,.25,.57,.99,-.2}){auto v=op;dp.phase=phase;droste(v,64,32,dp,nullptr,0,false);check(v==op,"opaque uniform stays opaque and uniform through dissolve");}
 auto transparent=solid(32,24,{255,0,255,0});dp.phase=.4;droste(transparent,32,24,dp,nullptr,0,false);check(std::all_of(transparent.begin(),transparent.end(),[](auto value){return value==0;}),"fully transparent source has no fringe");
 p=base;q=base;dp.phase=.25;dp.mix=0;droste(p,32,24,dp,nullptr,0,false);check(p==base,"Droste zero mix exact");
 dp.mix=1;dp.delay=3;std::vector<std::uint8_t> state;
 for(std::uint64_t i=0;i<20;i++){p=solid(32,24,{std::uint8_t(i*9),42,133,255});droste(p,32,24,dp,&state,i,false);}
 check(state.size()<=droste_detail::MaxHistoryBytes+sizeof(droste_detail::HistoryHeader),"history hard byte bound");
 q=solid(32,24,{171,42,133,255});auto frozen=state;droste(q,32,24,dp,&state,19,true);check(q==p&&state==frozen,"second consumer reads same state, no advance");
 auto direct=solid(32,24,{221,21,30,255}),seek=direct;
 droste(seek,32,24,dp,&state,5,false);droste(direct,32,24,dp,nullptr,5,false);check(seek==direct,"seek resets stale history");
 auto dims=pattern(20,13),now=dims;droste(dims,20,13,dp,&state,6,false);droste(now,20,13,dp,nullptr,6,false);check(dims==now,"resolution change resets stale history");
 CueEffect ds;ds.kind=CueEffectKind::Droste;applyCueEffectArrivalDefaults(ds);
 p=base;q=base;ctx.seconds=0;applyCueEffectStack(p,{ds},ctx);ctx.seconds=4;applyCueEffectStack(q,{ds},ctx);check(p==q&&p!=base,"actual stack Droste clock closes one whole level");
 auto mixed=base;ctx.seconds=1;kw.bypassed=false;kw.amount=1;applyCueEffectStack(mixed,{kw,ds},ctx);check(mixed!=base,"actual stack composes both effects");
 // local performance diagnostic, not live-app real-time qualification
 auto big=pattern(1280,720);auto t=std::chrono::steady_clock::now();kuwahara(big,1280,720,8,1);auto t1=std::chrono::steady_clock::now();dp.delay=0;droste(big,1280,720,dp,nullptr,0,false);auto t2=std::chrono::steady_clock::now();
 std::cout<<"720p_REFERENCE_MS kuwahara="<<std::chrono::duration<double,std::milli>(t1-t).count()<<" droste="<<std::chrono::duration<double,std::milli>(t2-t1).count()<<"\n";
#endif
 std::cout<<"TOTAL "<<passed<<"\n";
}
