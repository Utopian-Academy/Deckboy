// SPDX-License-Identifier: GPL-3.0-or-later
// Actual existing GPU source runner; opt-in because it requires a device.
#include <SDL3/SDL.h>
#include "engine/gpu_effects.hpp"
#include "engine/optical_lab_gpu.hpp"
#include <iostream>
#include <stdexcept>
#include <vector>
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <chrono>
#include <thread>
using namespace deckboy;
static void req(bool ok,const char* what) { if(!ok)throw std::runtime_error(std::string(what)+": "+SDL_GetError()); }
static std::uint64_t moment=optical::gpuMomentBase;
static std::vector<std::uint8_t> draw(gpu::GpuEffects* g,const optical::Settings& s,int w,int h,double t) {
  gpu::SourcePlan p; p.kind=gpu::SourcePlan::Isf; p.width=p.srcW=w;p.height=p.srcH=h;p.moment=++moment;
  p.shader=optical::readyGpuShader();p.isfValues=optical::gpuValues(optical::Moment(s,t));
  req(gpu::runGpuSource(g,0,p)!=nullptr,"real runGpuSource");
  std::vector<std::uint8_t> result;int rw=0,rh=0;
  req(gpu::readGpuEffectsResult(g,0,result,rw,rh)&&rw==w&&rh==h,"real readGpuEffectsResult");
  return result;
}
int main() {
  try {
    req(SDL_Init(SDL_INIT_VIDEO),"SDL init");
    auto* window=SDL_CreateWindow("Optical GPU fixture",64,64,SDL_WINDOW_HIDDEN);req(window,"window");
    const char* forced=std::getenv("DECKBOY_OUTPUT_RENDERER");
    auto* renderer=SDL_CreateRenderer(window,forced&&*forced?forced:"gpu");req(renderer,"SDL GPU renderer");
    auto* g=gpu::createGpuEffects(renderer);req(g,"GPU effects");
    optical::warmGpuShader();
    req(gpu::gpuEffectsRunPrecompiledShader(g,*optical::readyGpuShader(),nullptr),"native shader format");
    std::cout<<"backend="<<gpu::gpuEffectsBackend(g)<<"\n";
    optical::Settings s;unsigned checks=0;
    for(int mode=0;mode<3;++mode)for(const auto raster:{std::pair<int,int>{480,270},{270,480},{360,360}}) {
      s.mode=mode;s.motion=0;s.seed=54321;s.thickness=875;s.wavelength=620;s.angle=35;
      const auto [w,h]=raster;double t=1.25;
      auto pixels=draw(g,s,w,h,t);optical::Moment cpu(s,t);
      std::uint64_t sum=0;unsigned peak=0;
      for(int y=0;y<h;++y)for(int x=0;x<w;++x){auto v=cpu.pixel(x,y,w,h);for(unsigned c=0;c<4;++c){
        unsigned e=static_cast<unsigned>(std::abs(int(v[c])-int(pixels[(y*w+x)*4+c])));
        sum+=e;peak=std::max(peak,e);
      }}
      double mean=double(sum)/(w*h*4);
      std::cout<<"mode "<<mode<<" "<<w<<"x"<<h<<": mean "<<mean<<" peak "<<peak<<"\n";
      req(mean<=0.5&&peak<=3,"CPU/GPU parity");++checks;
      req(draw(g,s,w,h,t+12)==pixels,"exact closed loop");++checks;
      s.motion=1;req(draw(g,s,w,h,12-t)==pixels,"exact reverse");++checks;
      s.motion=2;req(draw(g,s,w,h,t)==draw(g,s,w,h,12-t),"exact bounce");++checks;
    }
    s.motion=0;
    for(int mode=0;mode<3;++mode)for(auto [w,h]:{std::pair<int,int>{1920,1080},{3840,2160}}){
      s.mode=mode;
      auto result=draw(g,s,w,h,1.25);req(result.size()==static_cast<std::size_t>(w)*h*4,"native raster");
      req(std::any_of(result.begin(),result.end(),[](auto v){return v!=0&&v!=255;}),"native raster content");++checks;
    }
    // The program stays on the same cached native output texture. A small
    // asynchronous desk copy is separate and only requested explicitly.
    gpu::SourcePlan p;p.kind=gpu::SourcePlan::Isf;p.width=p.srcW=1920;p.height=p.srcH=1080;
    p.shader=optical::readyGpuShader();p.isfValues=optical::gpuValues(optical::Moment(s,2.5));
    p.moment=++moment;p.deskW=480;p.deskH=270;
    auto* first=gpu::runGpuSource(g,0,p);req(first,"program with desk request");
    std::vector<std::uint8_t> desk;int dw=0,dh=0;std::uint64_t got=0;
    const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(std::chrono::steady_clock::now()<until && !gpu::readGpuSourceDesk(g,0,desk,dw,dh,got))
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    req(got==p.moment&&dw==480&&dh==270&&desk.size()==480u*270u*4u,"asynchronous desk copy identity");++checks;
    p.moment=++moment;p.deskW=p.deskH=0;
    req(gpu::runGpuSource(g,0,p)==first,"native program result texture reused");++checks;
    req(!gpu::readGpuSourceDesk(g,0,desk,dw,dh,got),"no desk readback without request");++checks;
    // A preview can change aspect before its last transfer completed. Test
    // both runners; the old implementation mapped a released/null buffer.
    for(const bool nativeSource : {false,true}) {
      auto resizePlan=p;
      if(nativeSource) {
        resizePlan.kind=gpu::SourcePlan::Illusion;
        resizePlan.shader.reset();resizePlan.srcW=resizePlan.srcH=2;
        resizePlan.i[0]=0;
        resizePlan.tab[12]=resizePlan.tab[13]=resizePlan.tab[14]=resizePlan.tab[15]=resizePlan.tab[16]=0.5f;
      }
      resizePlan.width=640;resizePlan.height=360;
      resizePlan.deskW=480;resizePlan.deskH=270;
      resizePlan.moment=++moment;
      const auto oldMoment=resizePlan.moment;
      req(gpu::runGpuSource(g,1,resizePlan),"old preview queued");
      resizePlan.deskW=270;resizePlan.deskH=480;resizePlan.moment=++moment;
      req(gpu::runGpuSource(g,1,resizePlan),"new preview queued before old readback");
      SDL_ClearError();
      const auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(5);
      bool latest=false;
      while(std::chrono::steady_clock::now()<limit&&!latest){
        if(gpu::readGpuSourceDesk(g,1,desk,dw,dh,got)){
          if(got==oldMoment)req(dw==480&&dh==270,"old preview retains original dimensions");
          if(got==resizePlan.moment)latest=dw==270&&dh==480&&desk.size()==270u*480u*4u;
        }
        if(!latest)std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
      req(latest,"latest resized preview identity");
      req(std::string(SDL_GetError()).empty(),"no invalid stale transfer map");++checks;
      gpu::releaseGpuEffectsSlot(g,1);
    }
    gpu::destroyGpuEffects(g);SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);SDL_Quit();
    std::cout<<checks<<" actual GPU source checks passed (no sustained-output timing claim)\n";
  }catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}
}
