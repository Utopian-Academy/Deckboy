// SPDX-License-Identifier: GPL-3.0-or-later
// Compare the actual production transition kernel, not the earlier ISF diagnostic.
#include "core/matte_wipe.hpp"
#include "engine/gpu_effects.hpp"
#include <SDL3/SDL.h>
#include <iostream>
#include <vector>
#include <stdexcept>
namespace mw=deckboy::matte_wipe;
namespace gpu=deckboy::gpu;
static void require(bool a,const char* why){if(!a) throw std::runtime_error(why);}
int main(){
 try {
  require(SDL_Init(SDL_INIT_VIDEO),"SDL_Init");
  SDL_Window* win=SDL_CreateWindow("Matte test",64,48,SDL_WINDOW_HIDDEN);
  require(win,"window");
  SDL_Renderer* r=SDL_CreateRenderer(win,"gpu");
  require(r,"renderer");
  auto* g=gpu::createGpuEffects(r);require(g,"GPU effects");
  constexpr int W=7,H=5,MW=3,MH=2;
  std::vector<std::uint8_t> old(W*H*4),mask(MW*MH*4);
  const std::uint8_t alpha[]={0,1,63,128,254,255};
  const mw::Rgba colours[]={{0,0,0,255},{255,0,0,255},{0,255,0,128},{255,255,255,0},{0,0,255,255},{255,255,255,255}};
  for(int y=0;y<H;++y)for(int x=0;x<W;++x) {
    const int i=(y*W+x)*4;
    old[i]=(x*37+y*53)%256;old[i+1]=(x*17+y*71)%256;old[i+2]=(x*91+y*13)%256;old[i+3]=alpha[(x+y*2)%6];
  }
  for(int i=0;i<MW*MH;++i)std::copy(colours[i].begin(),colours[i].end(),mask.begin()+i*4);
  // Inputs are genuine existing CPU RGBA8, uploaded directly by the
  // production GPU backend. No SDL-renderer target/readback before dispatch.
  int checks=0;
  for(auto layout:{mw::Layout::Stretch,mw::Layout::Fit,mw::Layout::Fill})
    for(bool builtin:{false,true}) for(bool invert:{false,true})
      for(auto progress:{0.0,.37,.5,1.0}) for(auto feather:{0.0,.15,.5}){
    const auto plan=*mw::makePlan(W,H,builtin?W:MW,builtin?H:MH,progress,feather,invert,layout);
    gpu::TransitionPlan p;p.style=gpu::TransitionPlan::Matte;p.width=W;p.height=H;
    p.matteWidth=plan.matteWidth;p.matteHeight=plan.matteHeight;p.matteTick=137;
    p.matteSourceWidth=W;p.matteSourceHeight=H;
    p.matteGeometry[2]=W;p.matteGeometry[3]=H;p.matteGeometry[6]=W;p.matteGeometry[7]=H;p.matteGeometry[8]=1;
    p.i[0]=plan.cutoff;p.i[1]=plan.halfFeather;p.i[2]=static_cast<int>(plan.phase);
    p.i[3]=(invert?1:0)|(static_cast<int>(layout)<<1)|(builtin?8:0);
    gpu::TransitionSource src;src.rgba=old.data();src.matteRgba=mask.data();src.stamp=1;src.matteStamp=2;src.matteGeneration=100+checks;
    require(gpu::gpuMatteCanSubmit(g),"queue ready");
    require(gpu::runGpuTransition(g,5,src,p),"actual GPU matte dispatch");
    std::vector<std::uint8_t> got;int w=0,h=0;
    require(gpu::readGpuEffectsResult(g,5,got,w,h)&&w==W&&h==H&&got.size()==old.size(),"diagnostic readback");
    for(int y=0;y<H;++y)for(int x=0;x<W;++x) {
      const int i=(y*W+x)*4;
      mw::Rgba o{old[i],old[i+1],old[i+2],old[i+3]},m{};
      if(builtin)m=mw::generated(x,y,W,H,p.matteTick);
      else {
        const auto a=mw::mapSample(x,y,plan);
        if(a.inside) {
          const int mi=(a.y*MW+a.x)*4;
          m={mask[mi],mask[mi+1],mask[mi+2],mask[mi+3]};
        }
      }
      const auto expected=mw::outgoingLayer(o,m,plan);
      if(!std::equal(expected.begin(),expected.end(),got.begin()+i)) {
        std::cerr<<"mismatch "<<checks<<" xy "<<x<<','<<y<<" expected "<<int(expected[0])<<','<<int(expected[3])
                 <<" got "<<int(got[i])<<','<<int(got[i+3])<<'\n';
        throw std::runtime_error("GPU/reference divergence");
      }
    }
    require(gpu::lastGpuMatte(g,5,src.matteGeneration,W,H)!=nullptr &&
            gpu::lastGpuMatte(g,5,src.matteGeneration+1,W,H)==nullptr &&
            gpu::lastGpuMatte(g,5,src.matteGeneration,W+1,H)==nullptr,"generation/raster scope");
    ++checks;
  }
  std::cout<<checks<<'/'<<checks<<" actual production GPU matte cases pixel-exact (RGBA)\n";
  // An output-space mask at 13x9 from a cropped/placed 7x5 source,
  // including flips, nonzero rotation, both sampling modes and opaque bars.
  constexpr int OW=13,OH=9;
  int projected=0;
  for(int mode=0;mode<5;++mode) for(auto layout:{mw::Layout::Fit,mw::Layout::Fill,mw::Layout::Stretch}) {
    mw::Projection projection{1,1,5,3,2,1,9,7,1,0,false,false,false,false};
    if(mode==1) projection.opaqueBars=true;
    if(mode==2){projection.flipX=true;projection.flipY=true;projection.nearest=true;}
    if(mode==3){projection.cosAngle=0;projection.sinAngle=1;projection.nearest=true;}
    if(mode==4){projection.cosAngle=0.8f;projection.sinAngle=0.6f;}
    const auto plan=*mw::makePlan(OW,OH,MW,MH,.4,.15,false,layout);
    gpu::TransitionPlan p;p.style=gpu::TransitionPlan::Matte;p.width=OW;p.height=OH;
    p.matteWidth=MW;p.matteHeight=MH;p.matteSourceWidth=W;p.matteSourceHeight=H;
    const float geometry[]={projection.cropX,projection.cropY,projection.cropW,projection.cropH,
      projection.x,projection.y,projection.w,projection.h,projection.cosAngle,projection.sinAngle};
    std::copy(std::begin(geometry),std::end(geometry),p.matteGeometry);
    p.i[0]=plan.cutoff;p.i[1]=plan.halfFeather;p.i[2]=1;
    p.i[3]=(static_cast<int>(layout)<<1)|(projection.opaqueBars?16:0)|(projection.flipX?32:0)|
        (projection.flipY?64:0)|(projection.nearest?128:0);
    gpu::TransitionSource src;src.rgba=old.data();src.matteRgba=mask.data();
    src.stamp=1;src.matteStamp=2;src.matteGeneration=2000+projected;
    require(gpu::runGpuTransition(g,5,src,p),"projected actual GPU dispatch");
    std::vector<std::uint8_t> got;int w=0,h=0;
    require(gpu::readGpuEffectsResult(g,5,got,w,h)&&w==OW&&h==OH,"projected diagnostic");
    for(int y=0;y<OH;++y)for(int x=0;x<OW;++x) {
      auto o=mw::projectPixel(old.data(),W,H,x,y,projection);mw::Rgba m{};
      const auto a=mw::mapSample(x,y,plan);
      if(a.inside){int at=(a.y*MW+a.x)*4;m={mask[at],mask[at+1],mask[at+2],mask[at+3]};}
      const auto e=mw::outgoingLayer(o,m,plan);
      for(int c=0;c<4;++c)if(std::abs(int(e[c])-int(got[(y*OW+x)*4+c]))> (projection.nearest?0:1)) {
        std::cerr<<"projected mismatch "<<mode<<' '<<x<<','<<y<<" channel "<<c<<" expected "<<int(e[c])<<" got "<<int(got[(y*OW+x)*4+c])<<'\n';
        throw std::runtime_error("output-space projection divergence");
      }
    }
    ++projected;
  }
  std::cout<<projected<<'/'<<projected<<" projected output-space actual cases (nearest exact, linear <=1 channel rounding)\n";
  gpu::TransitionPlan p;p.style=gpu::TransitionPlan::Matte;p.width=W;p.height=H;p.matteWidth=MW;p.matteHeight=MH;
  p.matteSourceWidth=W;p.matteSourceHeight=H;p.matteGeometry[2]=W;p.matteGeometry[3]=H;
  p.matteGeometry[6]=W;p.matteGeometry[7]=H;p.matteGeometry[8]=1;
  gpu::TransitionSource bad;bad.rgba=old.data();bad.matteGeneration=1;
  require(!gpu::runGpuTransition(g,6,bad,p),"missing external matte accepted");
  bad.matteRgba=mask.data();bad.matteGeneration=0;
  require(!gpu::runGpuTransition(g,6,bad,p),"zero generation accepted");
  std::uint64_t last=0; unsigned submitted=0,busy=0;
  p.i[3]=8;p.matteWidth=W;p.matteHeight=H;p.i[2]=1;p.i[0]=32768;
  for(unsigned n=0;n<128;++n) {
    if(!gpu::gpuMatteCanSubmit(g)){++busy;continue;}
    gpu::TransitionSource src;src.rgba=old.data();src.stamp=1;src.matteGeneration=12345;
    if(gpu::runGpuTransition(g,7,src,p)){++submitted;last=src.matteGeneration;}
  }
  require(last&&submitted>0,"unpaced dispatch");
  require(gpu::lastGpuMatte(g,7,last,W,H)&&!gpu::lastGpuMatte(g,7,last+1,W,H),"reuse scope");
  gpu::releaseGpuMatteSlot(g,7);
  require(!gpu::lastGpuMatte(g,7,last,W,H),"retired result reused");
  std::cout<<"unpaced submissions "<<submitted<<" busy "<<busy<<"; invalid resources refused and retire/reuse scoped\n";
  gpu::destroyGpuEffects(g);
  SDL_DestroyRenderer(r);SDL_DestroyWindow(win);SDL_Quit();
  return 0;
 } catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<" SDL: "<<SDL_GetError()<<'\n';return 1;}
}
