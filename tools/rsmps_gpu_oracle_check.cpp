// Host simulation of isolated SPIR-V kernel arithmetic and native pass plan.
// NOT execution on a GPU. Build strict C++20, no SDL / shaderpack required.
#include "core/rsmps_kuwahara.hpp"
#include "core/rsmps_droste.hpp"
#include "engine/rsmps_gpu_experimental.hpp"
#include <array>
#include <cmath>
#include <iostream>
#include <map>
#include <random>
#include <stdexcept>
#include <vector>
namespace gp=deckboy::rsmps::gpu;
using Byte=std::uint8_t;
using Pict=std::vector<Byte>;
using U=std::array<std::uint32_t,4>;
using F=std::array<float,4>;
static int ncheck=0;
static void check(bool b,const char* msg){if(!b)throw std::runtime_error(msg);++ncheck;}
static U plus(U a,U b,bool moment){if(!moment){for(int j=0;j<4;++j)a[j]+=b[j];return a;}auto lo=a[1]+b[1];return {a[0]+b[0],lo,a[2]+b[2]+(lo<a[1]?1u:0u),0};}
static U minus(U a,U b,bool moment){if(!moment){for(int j=0;j<4;++j)a[j]-=b[j];return a;}return {a[0]-b[0],a[1]-b[1],a[2]-b[2]-(a[1]<b[1]?1u:0u),0};}
static Byte byte(float x){return static_cast<Byte>(std::clamp(std::floor(x+.5f),0.f,255.f));}
static Pict tiled(const Pict& src,int w,int h,int r,float amount){
 Pict out=src;const int tile=r<=12?8:4,pitch=tile+2*r;
 for(int gy=0;gy<h;gy+=tile)for(int gx=0;gx<w;gx+=tile){
  std::vector<U> sat[2];for(auto& a:sat)a.resize(static_cast<std::size_t>(pitch)*pitch);
  for(int y=0;y<pitch;++y)for(int x=0;x<pitch;++x){
   auto z=(static_cast<std::size_t>(std::clamp(gy+y-r,0,h-1))*w+std::clamp(gx+x-r,0,w-1))*4;
   const std::uint32_t a=src[z+3],l=(19*src[z]+183*src[z+1]+54*src[z+2]+128)>>8;
   sat[0][y*pitch+x]={a*src[z],a*src[z+1],a*src[z+2],a};
   sat[1][y*pitch+x]={a*l,a*l*l,0,0};
  }
  for(int phase=0;phase<2;++phase){
   auto& v=sat[phase];
   for(int y=0;y<pitch;++y){U s{};for(int x=0;x<pitch;++x){s=plus(s,v[y*pitch+x],phase!=0);v[y*pitch+x]=s;}}
   for(int x=0;x<pitch;++x){U s{};for(int y=0;y<pitch;++y){s=plus(s,v[y*pitch+x],phase!=0);v[y*pitch+x]=s;}}
  }
  for(int yy=0;yy<tile&&gy+yy<h;++yy)for(int xx=0;xx<tile&&gx+xx<w;++xx){
   auto at=(static_cast<std::size_t>(gy+yy)*w+gx+xx)*4;if(!src[at+3]||r==0)continue;
   U color[4]{};float var[4]{},best=1e30f;
   for(int q=0;q<4;++q){
    int x=xx+r,y=yy+r,x2=x+((q&1)?r:-r),y2=y+((q&2)?r:-r);
    int l=std::min(x,x2),t=std::min(y,y2),rr=std::max(x,x2),b=std::max(y,y2);
    auto rect=[&](int phase){auto get=[&](int u,int v)->U{return u<0||v<0?U{}:sat[phase][v*pitch+u];};return minus(minus(get(rr,b),get(l-1,b),phase!=0),minus(get(rr,t-1),get(l-1,t-1),phase!=0),phase!=0);};
    color[q]=rect(0);auto m=rect(1);
    // Independent exact brute sums verify two-limb carry/borrow for every rectangle.
    std::uint64_t asum=0,lsum=0,l2sum=0;
    for(int v=t;v<=b;++v)for(int u=l;u<=rr;++u){
     auto z=(static_cast<std::size_t>(std::clamp(gy+v-r,0,h-1))*w+std::clamp(gx+u-r,0,w-1))*4;
     std::uint64_t a=src[z+3],lum=(19*src[z]+183*src[z+1]+54*src[z+2]+128)>>8;
     asum+=a;lsum+=a*lum;l2sum+=a*lum*lum;
    }
    if(asum!=color[q][3]||lsum!=m[0]||l2sum!=(static_cast<std::uint64_t>(m[2])<<32)+m[1])throw std::runtime_error("SAT carry/borrow mismatch");
    const float a=static_cast<float>(color[q][3]),mean=static_cast<float>(m[0])/std::max(a,1.f);
    const float l2=(static_cast<float>(m[1])+4294967296.f*static_cast<float>(m[2]))/std::max(a,1.f);
    var[q]=a>0?std::max(0.f,l2-mean*mean):1e30f;best=std::min(best,var[q]);
   }
   float sum=0,vals[3]{};
   for(int q=0;q<4;++q)if(color[q][3]&&var[q]<=best+1.f){
    const float wt=std::max(0.f,1.f-(var[q]-best));sum+=wt;
    for(int j=0;j<3;++j)vals[j]+=wt*static_cast<float>(color[q][j])/static_cast<float>(color[q][3]);
   }
   if(sum>0)for(int j=0;j<3;++j)out[at+j]=byte(src[at+j]+amount*(vals[j]/sum-src[at+j]));
  }
 }
 return out;
}
struct Image{int w=0,h=0;Pict pix{};};
static Image pattern(int w,int h,int mode,int frame=0){
 Image o{w,h,Pict(static_cast<std::size_t>(w)*h*4)};
 std::mt19937 rng(205+frame);
 for(int y=0;y<h;++y)for(int x=0;x<w;++x){
  auto i=(static_cast<std::size_t>(y)*w+x)*4;
  if(mode==3){o.pix[i]=static_cast<Byte>(95+rng()%3);o.pix[i+1]=static_cast<Byte>(130+rng()%3);o.pix[i+2]=static_cast<Byte>(178+rng()%3);}
  else if(mode==4){o.pix[i]=static_cast<Byte>(x<w/2?15:240);o.pix[i+1]=static_cast<Byte>(x<w/2?90:220);o.pix[i+2]=static_cast<Byte>(x<w/2?165:200);}
  else{o.pix[i]=static_cast<Byte>((x*19+y*5+frame*11)%256);o.pix[i+1]=static_cast<Byte>((x*4+y*11+frame*23)%256);o.pix[i+2]=static_cast<Byte>((x*9+y*7+frame*7)%256);}
  o.pix[i+3]=mode==1?static_cast<Byte>((x+y)%5?160:0):mode==2?static_cast<Byte>(1+rng()%7):255;
 }
 return o;
}
static F pm(const Byte* p){const float a=p[3]/255.f;return {p[0]*a/255.f,p[1]*a/255.f,p[2]*a/255.f,a};}
static F lerp(F a,F b,float t){for(int i=0;i<4;++i)a[i]+=(b[i]-a[i])*t;return a;}
static F sampled(const Image& o,float x,float y){
 x=std::clamp(x-.5f,0.f,float(o.w-1));y=std::clamp(y-.5f,0.f,float(o.h-1));
 int a=static_cast<int>(x),b=static_cast<int>(y),c=std::min(a+1,o.w-1),d=std::min(b+1,o.h-1);
 auto get=[&](int u,int v){return pm(o.pix.data()+4*(static_cast<std::size_t>(v)*o.w+u));};
 return lerp(lerp(get(a,b),get(c,b),x-a),lerp(get(a,d),get(c,d),x-a),y-b);
}
static void straight(Byte* dst,F a){if(byte(255.f*std::clamp(a[3],0.f,1.f))==0){std::fill(dst,dst+4,Byte(0));return;}for(int i=0;i<3;++i)dst[i]=byte(255.f*std::clamp(a[i]/a[3],0.f,1.f));dst[3]=byte(255.f*std::clamp(a[3],0.f,1.f));}
static int key(gp::Ref r){return 16*static_cast<int>(r.resource)+r.slot+1;}
static Image simulate(const gp::Plan& plan,const Image& input,const std::vector<Image>& history={}){
 std::map<int,Image> res;res.emplace(key({gp::Resource::Current}),input);
 for(std::size_t i=0;i<history.size();++i)if(history[i].w>0)res.emplace(key({gp::Resource::History,static_cast<int>(i)}),history[i]);
 for(auto& pass:plan.passes){
  check(!(pass.destination==pass.source)&&!(pass.destination==pass.aux),"read/write resource alias");
  const auto& s=res.at(key(pass.source));const auto& p=pass.params;
  Image out{static_cast<int>(p.width),static_cast<int>(p.height),Pict(static_cast<std::size_t>(p.width)*p.height*4)};
  const Image* aux=nullptr;if(pass.aux.resource!=gp::Resource::Unbound)aux=&res.at(key(pass.aux));
  for(int y=0;y<out.h;++y)for(int x=0;x<out.w;++x){
   auto i=(static_cast<std::size_t>(y)*out.w+x)*4;auto* dst=out.pix.data()+i;
   if(pass.stage==gp::Stage::AlphaReduce){
    Byte a=255;for(int v=y*16;v<std::min(y*16+16,s.h);++v)for(int u=x*16;u<std::min(x*16+16,s.w);++u)a=std::min(a,s.pix[(static_cast<std::size_t>(v)*s.w+u)*4+3]);std::fill(dst,dst+4,a);
   }else if(pass.stage==gp::Stage::DrosteMix){
    straight(dst,lerp(pm(s.pix.data()+i),pm(aux->pix.data()+i),p.amt));
   }else if(pass.stage==gp::Stage::DrosteLayers){
    if(p.i3)std::copy_n(aux->pix.data()+i,4,dst);
    else if(p.i0==1||(p.i0==2&&aux&&aux->pix[3]==255))std::copy_n(s.pix.data()+i,4,dst);
    for(int j=0;j<p.i1&&j<12;++j){
     const auto* tab=p.tab+4*(p.i2+j);
     const float dx=x+.5f-p.f0,dy=y+.5f-p.f1,u=p.f0+tab[1]*dx+tab[2]*dy,v=p.f1-tab[2]*dx+tab[1]*dy;
     const float cov=std::clamp(.5f+tab[0]*std::min(u,float(s.w)-u),0.f,1.f)*std::clamp(.5f+tab[0]*std::min(v,float(s.h)-v),0.f,1.f)*tab[3];
     if(cov<=0)continue;
     auto f=sampled(s,u,v);for(auto& a:f)a*=cov;const auto prev=pm(dst);
     for(int k=0;k<4;++k)f[k]+=prev[k]*(1.f-f[3]);
     straight(dst,f);
    }
   }else throw std::runtime_error("unexpected simulator stage");
  }
  res[key(pass.destination)]=std::move(out);
 }
 return plan.passes.empty()?input:res.at(key({gp::Resource::Result}));
}
static std::pair<int,double> difference(const Pict& a,const Pict& b){
 int max=0;double sum=0;for(std::size_t i=0;i<a.size();++i){const int d=std::abs(int(a[i])-int(b[i]));max=std::max(max,d);sum+=d;}return {max,sum/a.size()};
}
static std::pair<int,double> premultDifference(const Pict& a,const Pict& b){
 int max=0;double sum=0;
 for(std::size_t i=0;i<a.size();i+=4){
  const int ad=std::abs(int(a[i+3])-int(b[i+3]));max=std::max(max,ad);sum+=ad;
  for(int k=0;k<3;++k){int ap=(a[i+k]*a[i+3]+127)/255,bp=(b[i+k]*b[i+3]+127)/255;int d=std::abs(ap-bp);max=std::max(max,d);sum+=d;}
 }
 return {max,sum/a.size()};
}
int main(){
 try{
 check(gp::SharedTileBytes==20736,"shared memory bound");
 check(!gp::kuwaharaPlan(1920,1080,8,1,false).admitted,"dry when GPU not admitted");
 auto k12=gp::kuwaharaPlan(1921,1081,12,1,true),k16=gp::kuwaharaPlan(1921,1081,16,1,true);
 check(k12.passes[0].groupsX==241&&k16.passes[0].groupsX==481,"tile dispatch geometry");
 check(gp::kuwaharaPlan(1920,1080,0,1,true).passes.empty(),"no pass at zero radius");
 int worst=0;double avg=0;int cases=0;
 for(int mode=0;mode<5;++mode)for(int r:{1,4,12,13,16}){
  auto p=pattern(43,37,mode);auto q=p.pix;
  deckboy::rsmps::kuwahara(q,p.w,p.h,r,.75);auto sim=tiled(p.pix,p.w,p.h,r,.75f);auto d=difference(sim,q);worst=std::max(worst,d.first);avg=std::max(avg,d.second);++cases;
  for(std::size_t i=3;i<q.size();i+=4)check(q[i]==sim[i],"alpha parity");
 }
 std::cout<<"Kuwahara host shader arithmetic cases="<<cases<<" maximum_code_difference="<<worst<<" worst_MAE="<<avg<<"\n";
 // FP32 variance ties may deviate by a code; exact alpha/weighted SAT checked.
 check(worst<=1&&avg<.05,"Kuwahara FP32 parity bound");
 deckboy::rsmps::DrosteParams p;p.centerX=.45;p.centerY=.57;p.rotation=.31;p.scale=.43;p.levels=7;
 check(!gp::drostePlan(1920,1080,p,gp::Opacity::Unknown,nullptr,7,0,false).admitted,"Droste dry until qualified");
 auto big=gp::drostePlan(3840,2160,p,gp::Opacity::Unknown,nullptr,7,0,true);
 int reductions=0;for(auto& pass:big.passes)if(pass.stage==gp::Stage::AlphaReduce)++reductions;
 check(reductions==3,"4K alpha reduction three passes, no readback");
 check(gp::historyCapacity(1920,1080)*1920ull*1080ull*4<=gp::MaxHistoryBytes,"1080p bounded history");
 check(gp::historyCapacity(3840,2160)==1,"4K history cuts to current without allocating history");
 check(gp::historyCapacity(1920,1080,16u*1024u*1024u)==2,"shared renderer budget limits a second owner");
 gp::HistoryCursor budgetCursor{};check(!gp::stepHistory(budgetCursor,7,1920,1080,0,false,1,4u*1024u*1024u).write,"no history copy if budget below two frames");
 worst=0;avg=0;cases=0;int vw=0;double va=0;
 for(int mode:{0,1,2})for(double phase:{0.,.31,.76,.999999,-.24,1.})for(double mix:{1.,.7}){
  p.phase=phase;p.mix=mix;p.delay=0;
  auto src=pattern(49,35,mode);auto cpu=src.pix;
  deckboy::rsmps::droste(cpu,src.w,src.h,p,nullptr,0,false);
  auto plan=gp::drostePlan(src.w,src.h,p,gp::Opacity::Unknown,nullptr,9,0,true);
  auto sim=simulate(plan,src);auto d=difference(cpu,sim.pix);auto v=premultDifference(cpu,sim.pix);worst=std::max(worst,d.first);avg=std::max(avg,d.second);vw=std::max(vw,v.first);va=std::max(va,v.second);++cases;
 }
 std::cout<<"Droste host shader arithmetic cases="<<cases<<" maximum_code_difference="<<worst<<" worst_MAE="<<avg<<" visible_premult_max="<<vw<<" visible_premult_MAE="<<va<<"\n";
 check(worst<=1&&vw<=1&&va<.05,"Droste FP32 static visible parity bound");
 for(int mode:{0,1}){
  auto src=pattern(49,35,mode);p.phase=.48;p.mix=.75;p.delay=0;
  auto unknown=gp::drostePlan(src.w,src.h,p,gp::Opacity::Unknown,nullptr,9,0,true);
  auto known=gp::drostePlan(src.w,src.h,p,mode==0?gp::Opacity::Opaque:gp::Opacity::HasTransparency,nullptr,9,0,true);
  check(known.passes.size()<unknown.passes.size(),"known opacity skips reduction");
  check(simulate(known,src).pix==simulate(unknown,src).pix,"known opacity equals GPU reduced flag");
  check(gp::samplerCount(gp::Stage::Kuwahara)==1&&gp::samplerCount(gp::Stage::DrosteLayers)==2,"native sampler count contract");
 }
 // Real chronology and source-age binding. Match CPU ordinal history with GPU cursor.
 gp::HistoryCursor hc{};std::vector<Image> ring;std::vector<Byte> cpuState;p.delay=1;p.mix=1;p.phase=.24;
 worst=0;avg=0;vw=0;va=0;
 for(std::uint64_t frame=0;frame<12;++frame){
  auto src=pattern(49,35,1,static_cast<int>(frame));auto cpu=src.pix;
  auto step=gp::stepHistory(hc,7,49,35,frame,false,p.delay);
  check(step.write,"new source GPU copy request");if(step.reset)ring.assign(hc.cap,{});
  ring[step.slot]=src;
  deckboy::rsmps::droste(cpu,src.w,src.h,p,&cpuState,frame,false);
  auto plan=gp::drostePlan(src.w,src.h,p,gp::Opacity::Unknown,&hc,7,frame,true);
  auto sim=simulate(plan,src,ring);auto d=difference(cpu,sim.pix);auto v=premultDifference(cpu,sim.pix);worst=std::max(worst,d.first);avg=std::max(avg,d.second);vw=std::max(vw,v.first);va=std::max(va,v.second);
  auto prev=hc;check(!gp::stepHistory(hc,7,49,35,frame,true,p.delay).write&&hc.next==prev.next,"held consumer never copies");
  check(!gp::stepHistory(hc,7,49,35,frame,false,p.delay).write&&hc.next==prev.next,"same frame never copies twice");
 }
 std::cout<<"Droste chronological host simulation maximum_code_difference="<<worst<<" worst_MAE="<<avg<<" visible_premult_max="<<vw<<" visible_premult_MAE="<<va<<"\n";
 check(worst<=1&&vw<=1&&va<.05,"Droste chronological visible parity");
 check(gp::stepHistory(hc,7,49,35,2,false,p.delay).reset,"seek invalidates owner history");
 check(gp::stepHistory(hc,8,49,35,3,false,p.delay).reset,"cue owner invalidates history");
 check(gp::stepHistory(hc,8,50,35,4,false,p.delay).reset,"size change invalidates history");
 std::cout<<"PASS "<<ncheck<<" invariant checks, no GPU hardware claim\n";
 }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}
}
