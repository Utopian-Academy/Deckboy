// SPDX-License-Identifier: MIT
#include "core/region_masks.hpp"
#if defined(DECKBOY_EXPERIMENTAL_REGION_MASKS)
#include "core/masks.hpp"
#endif
#include <iostream>
#include <vector>
#include <random>
#include <chrono>
#include <numeric>
#include <cstdlib>
using namespace deckboy::regions;
unsigned long long checks=0;
void ck(bool ok,const char* why){++checks;if(!ok){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
int main(){
 constexpr int W=200,H=100;
 std::vector<std::uint8_t> a(W*H),b(W*H),rgba(W*H*4),sentinel(W*H,77);
 Region rect{{.25,.25,.75,.75},{}};
 std::array<Region,1> one{rect};
 Settings s;
 auto render=[&](auto& out){ck(rasterize(one,s,W,H,out)==Result::Ok,"render");};
 render(a);ck(a[50*W+100]==255&&a[0]==0,"rectangle interior/exterior");
 ck(std::accumulate(a.begin(),a.end(),0ull)==100ull*50*255,"rectangle area");
 s.shape=Shape::Rounded;s.cornerPx=18;render(b);
 ck(b[25*W+50]==0&&b[50*W+100]==255,"rounded corner and centre");
 s.shape=Shape::Ellipse;render(b);ck(b[25*W+50]==0&&b[50*W+100]==255,"ellipse corner and centre");
 double area=std::accumulate(b.begin(),b.end(),0ull)/255.;
 ck(std::abs(area-3.141592653589793*50*25)<10,"ellipse area");
 s.shape=Shape::Rectangle;s.featherPx=10;render(a);
 ck(a[50*W+45]>0&&a[50*W+45]<64&&a[50*W+54]>190,"centered feather");
 s.invert=true;render(b);for(std::size_t i=0;i<a.size();++i)ck(unsigned(a[i])+b[i]==255,"exact inversion");
 s={};std::array<Region,3> many{Region{{NAN,0,1,1},{}},rect,Region{{0,0,.4,.4},{}}};
 s.limit=1;ck(rasterize(many,s,W,H,a)==Result::Ok,"first valid one");
 ck(a[0]==0,"limit excludes next valid");s.limit=0;
 ck(rasterize(many,s,W,H,b)==Result::Ok&&b[0]==255,"max union");
 std::array<std::uint8_t,2> bits{0b00110011,0b11111111};
 // 4x4 shape with top-right quadrant absent.
 one[0].outline={4,4,bits};s.shape=Shape::Object;render(a);
 ck(a[32*W+60]>200&&a[32*W+135]<30&&a[65*W+135]>200,"actual outline silhouette");
 one[0].outline={65,4,bits};render(a);s.shape=Shape::Rectangle;render(b);
 ck(a==b,"invalid/missing outline rectangle fallback");
 one[0].outline={4,4,bits};s.shape=Shape::Object;s.featherPx=50;render(a);
 ck(a[32*W+60]<255&&a[50*W+100]>0,"object soft feather");
 s={};ck(rasterize({},s,W,H,a)==Result::Ok&&std::accumulate(a.begin(),a.end(),0ull)==0,"empty black");
 s.invert=true;ck(rasterize({},s,W,H,a)==Result::Ok&&a[0]==255&&a.back()==255,"empty inverted white");
 s.featherPx=INFINITY;a=sentinel;ck(rasterize(one,s,W,H,a)==Result::InvalidSettings&&a==sentinel,"invalid transaction");
 s={};ck(rasterize(one,s,0,H,a)==Result::InvalidSize&&a==sentinel,"size transaction");
 std::vector<Region> flood(maxInputs+1,rect);
 ck(rasterize(flood,s,W,H,a)==Result::BudgetExceeded&&a==sentinel,"input cap transaction");
 std::array<Region,maxRegions> big;big.fill(Region{{0,0,1,1},{}});
 std::vector<std::uint8_t> full(1920*1080,77);
 ck(rasterize(big,s,1920,1080,full)==Result::BudgetExceeded&&full.front()==77&&full.back()==77,"visit cap transaction");
 // Full-frame independent slow reference checks bounds for random geometry,
 // especially thin ellipse whose approximate SDF can extend outside a naive box.
 std::mt19937 rng(137);std::uniform_real_distribution<double> u(-.3,1.3);
 for(int trial=0;trial<120;++trial){
   constexpr int w=83,h=59;std::vector<std::uint8_t> out(w*h);
   Region r{{u(rng),u(rng),u(rng),u(rng)},{}};
   if(r.box[0]>r.box[2])std::swap(r.box[0],r.box[2]);
   if(r.box[1]>r.box[3])std::swap(r.box[1],r.box[3]);
   if(trial%5==0)r.box[3]=r.box[1]+.0001;
   Settings st;st.shape=static_cast<Shape>(trial%3);st.featherPx=trial%21;st.cornerPx=trial%30;
   ck(rasterize(std::span(&r,1),st,w,h,out)==Result::Ok,"random raster");
   double cx=(r.box[0]+r.box[2])*w*.5,cy=(r.box[1]+r.box[3])*h*.5;
   double hx=(r.box[2]-r.box[0])*w*.5,hy=(r.box[3]-r.box[1])*h*.5;
   auto box=[](double x,double y,double ax,double ay){double qx=std::abs(x)-ax,qy=std::abs(y)-ay;return std::sqrt(std::pow(std::max(qx,0.),2)+std::pow(std::max(qy,0.),2))+std::min(std::max(qx,qy),0.);};
   for(int y=0;y<h;++y)for(int x=0;x<w;++x){
     const auto px=x+.5-cx,py=y+.5-cy;double d=0;
     if(st.shape==Shape::Ellipse){
       const auto rx=std::max(hx,.5),ry=std::max(hy,.5);
       const auto k0=std::sqrt(px*px/(rx*rx)+py*py/(ry*ry));
       const auto k1=std::sqrt(px*px/std::pow(rx,4)+py*py/std::pow(ry,4));
       d=k1<1e-6?-std::min(rx,ry):k0*(k0-1)/k1;
     }else{
       const auto rr=st.shape==Shape::Rounded?std::min({st.cornerPx,hx,hy}):0.;
       d=box(px,py,hx-rr,hy-rr)-rr;
     }
     int expected=static_cast<int>(std::lround(255*std::clamp(.5-d/std::max(1.,st.featherPx),0.,1.)));
     ck(std::abs(int(out[std::size_t(y)*w+x])-expected)<=1,"random brute coverage");
   }
 }
 // The actual existing Deckboy matte equation, all byte alpha/1001 opacity steps.
 std::array<std::uint8_t,256> ramp{};std::array<std::uint8_t,1024> out{};
 for(unsigned i=0;i<256;++i)ramp[i]=static_cast<std::uint8_t>(i);
 for(unsigned p=0;p<=1000;++p){
   double v=p/1000.;
   ck(planeToRgba(ramp,out,true,v),"matte adapter");
   for(unsigned i=0;i<256;++i){
     auto old=static_cast<std::uint8_t>(std::lround(255.0*(1.0-v*(1.0-ramp[i]/255.0))));
     ck(out[i*4]==255&&out[i*4+1]==255&&out[i*4+2]==255&&out[i*4+3]==old,"matte exact old equation");
   }
 }
 ck(planeToRgba(ramp,out,false,1),"cut adapter");for(unsigned i=0;i<256;++i)ck(out[i*4+3]==ramp[i],"cut exact");
#if defined(DECKBOY_EXPERIMENTAL_REGION_MASKS)
 // Actual Deckboy authored path raster at the same pixel-aligned box.
 // Native region mask inhabits precisely the same R8 keep/cut contract.
 deckboy::masks::Mask authored;
 deckboy::masks::MaskPath path;
 path.points={{.25f,.25f},{.75f,.25f},{.75f,.75f},{.25f,.75f}};
 authored.paths.push_back(path);
 one[0]=rect;s={};
 render(a);auto old=deckboy::masks::rasterizeMask(authored,W,H);
 ck(a==old,"actual old path raster vs rectangle region exact");
 authored.invert=true;s.invert=true;render(a);
 old=deckboy::masks::rasterizeMask(authored,W,H);
 ck(a==old,"actual old invert vs region invert exact");
 std::vector<std::uint8_t> routed(a.size()*4),authoredRgba(a.size()*4);
 ck(planeToRgba(a,routed,true,.61)&&planeToRgba(old,authoredRgba,true,.61)&&
    routed==authoredRgba,"shared actual matte input byte exact");
#endif
 // A modest 1080p example, not a GPU/show-critical performance claim.
 s={};s.shape=Shape::Rounded;s.featherPx=16;one[0]=rect;
 auto start=std::chrono::steady_clock::now();
 for(unsigned i=0;i<10;++i)ck(rasterize(one,s,1920,1080,full)==Result::Ok,"bench");
 auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/10;
 std::cout<<"PASS "<<checks<<" assertions | 1080p one rounded box mean "<<ms<<"ms | caller alpha "<<full.size()<<" bytes\n";
}
