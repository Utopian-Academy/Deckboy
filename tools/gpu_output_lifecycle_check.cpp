// SPDX-License-Identifier: GPL-3.0-or-later
// Opt-in device regression. Build with engine/gpu_effects.cpp, engine/isf.cpp,
// core/utils.cpp and SDL >=3.4, not a required headless CI test.
#include "engine/gpu_effects.hpp"
#include "engine/optical_lab_gpu.hpp"
#include <chrono>
#include <thread>
#include <SDL3/SDL.h>
#include <iostream>
#include <stdexcept>
#include <vector>
using namespace deckboy;
static void require(bool ok,const char* message){if(!ok)throw std::runtime_error(std::string(message)+": "+SDL_GetError());}
int main(){
 try{
  require(SDL_Init(SDL_INIT_VIDEO),"SDL init");
  auto* window=SDL_CreateWindow("GPU slot lifecycle",64,64,SDL_WINDOW_HIDDEN);require(window,"window");
  auto* renderer=SDL_CreateRenderer(window,"gpu");require(renderer,"GPU renderer");
  auto* device=SDL_GetGPURendererDevice(renderer);require(device,"device");
  auto* g=gpu::createGpuEffects(renderer);require(g,"effects");
  constexpr int lane=16,tail=1<<19,transition=1<<20,w=3840,h=2160;
  auto submit=[&](int slot,int rgb){
    gpu::SourcePlan p;p.kind=gpu::SourcePlan::Illusion;p.width=p.srcW=w;p.height=p.srcH=h;p.moment=1;p.i[0]=1;
    for(int k=0;k<4;++k)p.tab[3*k+rgb]=255.f;
    p.tab[12]=p.tab[13]=p.tab[14]=p.tab[15]=p.tab[16]=.5f;
    require(gpu::runGpuSource(g,slot,p),"native source render");
  };
  auto read=[&](int slot){std::vector<std::uint8_t> pixels;int rw=0,rh=0;require(gpu::readGpuEffectsResult(g,slot,pixels,rw,rh)&&rw==w&&rh==h,"slot read");return pixels;};
  auto absent=[&](int slot){std::vector<std::uint8_t> pixels;int rw=0,rh=0;return !gpu::readGpuEffectsResult(g,slot,pixels,rw,rh);};
  submit(0,0);submit(1,1);submit(lane,2);submit(tail,0);submit(transition,1);
  require(SDL_WaitForGPUIdle(device),"render completion");auto red=read(0),green=read(1);
  require(red!=green,"distinct pictures");
  require(!gpu::remapGpuEffectsSlots(g,{{0,1}}),"reject occupied unmapped destination");
  require(read(0)==red&&read(1)==green,"collision atomic");
  require(gpu::remapGpuEffectsSlots(g,{{0,1},{1,0},{lane,-1},{tail,tail+1},{transition,transition+1}}),"swap and retire");
  require(read(1)==red&&read(0)==green,"kept pictures exact");
  require(read(tail+1)==red&&read(transition+1)==green,"derivatives exact");
  require(absent(lane)&&absent(tail)&&absent(transition),"old slots absent");
  require(gpu::remapGpuEffectsSlots(g,{{0,-1},{1,-1},{tail+1,-1},{transition+1,-1}}),"retire all");
  require(absent(0)&&absent(1)&&absent(tail+1)&&absent(transition+1),"all gone");
  // An in-flight desk readback and its generation belong to the actual owner.
  optical::warmGpuShader();
  gpu::SourcePlan opticalPlan; opticalPlan.kind=gpu::SourcePlan::Isf;
  opticalPlan.width=opticalPlan.srcW=480;opticalPlan.height=opticalPlan.srcH=270;
  opticalPlan.deskW=240;opticalPlan.deskH=135;
  opticalPlan.shader=optical::readyGpuShader();
  optical::Settings settings;
  opticalPlan.isfValues=optical::gpuValues(optical::Moment(settings,1.25));
  opticalPlan.moment=optical::gpuMomentBase+1;opticalPlan.opticalGeneration=opticalPlan.moment;
  require(gpu::runGpuSource(g,0,opticalPlan),"optical owner with pending desk readback");
  require(gpu::remapGpuEffectsSlots(g,{{0,1},{1,0}}),"pure swap pending optical owner");
  std::vector<std::uint8_t> preview;int pw=0,ph=0;std::uint64_t moment=0;
  require(!gpu::readGpuSourceDesk(g,0,preview,pw,ph,moment),"old owner cannot read pending optical preview");
  const auto maxWait=std::chrono::steady_clock::now()+std::chrono::seconds(5);
  while(std::chrono::steady_clock::now()<maxWait&&!gpu::readGpuSourceDesk(g,1,preview,pw,ph,moment)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  require(moment==opticalPlan.moment&&pw==240&&ph==135,"new owner preserves pending preview and moment");
  require(gpu::remapGpuEffectsSlots(g,{{1,-1}}),"retire optical owner");
  require(absent(1)&&!gpu::readGpuSourceDesk(g,1,preview,pw,ph,moment)&&
    !gpu::gpuOpticalSourceCanRetry(g,1,opticalPlan),"retired optical owner cannot return pixels or retry");
  opticalPlan.moment+=2;opticalPlan.opticalGeneration=opticalPlan.moment;
  opticalPlan.isfValues=optical::gpuValues(optical::Moment(settings,3.25));
  require(gpu::runGpuSource(g,1,opticalPlan),"new optical generation after slot reuse");
  require(SDL_WaitForGPUIdle(device),"new generation completed");
  std::vector<std::uint8_t> newPixels;int nw=0,nh=0;
  require(gpu::readGpuEffectsResult(g,1,newPixels,nw,nh)&&nw==480&&nh==270,"new owner readback");
  optical::Moment expected(settings,3.25);
  for(int y=0;y<nh;y+=13)for(int x=0;x<nw;x+=11){
    const auto pixel=expected.pixel(x,y,nw,nh);
    for(int c=0;c<4;++c)require(std::abs(int(pixel[c])-int(newPixels[(y*nw+x)*4+c]))<=1,"new generation pixels exact");
  }
  require(gpu::remapGpuEffectsSlots(g,{{1,-1}}),"retire reused slot");
  require(gpu::gpuOpticalSourceStats(g).inFlight==0,"retired queue drained");
  std::cout<<"Native GPU 4K lifecycle: collision atomic, exact swap, derivative identity, pending optical preview move, generation reuse and retirement passed\n";
  gpu::destroyGpuEffects(g);SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);SDL_Quit();return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
