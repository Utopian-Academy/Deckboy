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
  p.opticalGeneration=p.moment;
  p.shader=optical::readyGpuShader();p.isfValues=optical::gpuValues(optical::Moment(s,t));
  req(gpu::runGpuSource(g,0,p)!=nullptr,"real runGpuSource");
  std::vector<std::uint8_t> result;int rw=0,rh=0;
  req(gpu::readGpuEffectsResult(g,0,result,rw,rh)&&rw==w&&rh==h,"real readGpuEffectsResult");
  return result;
}
int main(int argc,char** argv) {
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
    if(argc==2 && std::string(argv[1])=="--stress") {
#if SDL_VERSION_ATLEAST(3,4,0)
      auto* device=SDL_GetGPURendererDevice(renderer);
      req(device!=nullptr,"stress requires SDL GPU backend");
      req(SDL_WaitForGPUIdle(device),"initial test synchronization");
      const std::uint64_t generationA=++moment,generationB=++moment;
      const auto make=[&](int w,int h,std::uint64_t gen,int mode,double t){
        gpu::SourcePlan q;q.kind=gpu::SourcePlan::Isf;q.width=q.srcW=w;q.height=q.srcH=h;
        q.moment=++moment;q.opticalGeneration=gen;q.shader=optical::readyGpuShader();
        auto state=s;state.mode=mode;state.motion=0;
        q.isfValues=optical::gpuValues(optical::Moment(state,t));return q;
      };
      auto old=make(480,270,generationA,0,1.25);
      auto* oldTexture=gpu::runGpuSource(g,0,old);req(oldTexture,"prime preceding generation");
      req(SDL_WaitForGPUIdle(device),"prime test synchronization");
      // Feed expensive native-size work faster than the device can retire it.
      // If the queue fills, a same-generation request may reuse its image;
      // a different generation must never be given that old texture.
      bool sawSame=false,sawNew=false;
      gpu::SourcePlan pending;
      for(int n=0;n<512 && !sawNew;++n) {
        auto fill=make(1920,1080,generationA,2,n/60.0);
        (void)gpu::runGpuSource(g,2,fill);
        auto stats=gpu::gpuOpticalSourceStats(g);
        req(stats.inFlight<=8&&stats.peakInFlight<=8,"strict optical submission budget");
        if(stats.inFlight!=8)continue;
        auto same=make(480,270,generationA,0,2.0);
        auto* reused=gpu::runGpuSource(g,0,same);
        auto next=gpu::gpuOpticalSourceStats(g);
        if(next.dropped==stats.dropped)continue;
        req(reused==oldTexture,"overload can reuse same-generation prior image");sawSame=true;
        pending=make(480,270,generationB,1,3.0);
        const auto before=gpu::gpuOpticalSourceStats(g);
        auto* wrong=gpu::runGpuSource(g,0,pending);
        const auto after=gpu::gpuOpticalSourceStats(g);
        if(after.dropped!=before.dropped) {
          req(wrong==nullptr,"overload must not display old TAKE or seek");sawNew=true;
        }
      }
      req(sawSame&&sawNew,"software/device stress must exercise both overload outcomes");++checks;
      req(SDL_WaitForGPUIdle(device),"drain test only");
      req(gpu::gpuOpticalSourceCanRetry(g,0,pending),"same pending plan retries after recovery");++checks;
      req(gpu::runGpuSource(g,0,pending)!=nullptr,"retry new generation");
      req(!gpu::gpuOpticalSourceCanRetry(g,0,pending),"successful retry clears pending");
      std::vector<std::uint8_t> result;int rw=0,rh=0;
      req(gpu::readGpuEffectsResult(g,0,result,rw,rh)&&rw==480&&rh==270,"retried picture");
      auto expected=s;expected.mode=1;expected.motion=0;optical::Moment ref(expected,3.0);
      for(int y=0;y<rh;y+=13)for(int x=0;x<rw;x+=11){
        auto px=ref.pixel(x,y,rw,rh);for(int c=0;c<4;++c)
          req(std::abs(int(px[c])-int(result[(y*rw+x)*4+c]))<=1,"retry picture is new generation");
      }
      ++checks;
      const auto stats=gpu::gpuOpticalSourceStats(g);
      std::cout<<"optical stress counters: submitted "<<stats.submitted<<" dropped "<<stats.dropped
               <<" peak-in-flight "<<stats.peakInFlight<<"\n";
#else
      req(false,"stress requires SDL 3.4 GPU backend");
#endif
    } else if(argc==2 && (std::string(argv[1])=="--soak" || std::string(argv[1])=="--burst")) {
#if SDL_VERSION_ATLEAST(3,4,0)
      auto* device=SDL_GetGPURendererDevice(renderer);req(device,"soak requires SDL GPU backend");
      const bool paced=std::string(argv[1])=="--soak";
      const auto initial=gpu::gpuOpticalSourceStats(g);
      unsigned attempted=0;
      auto batch=[&](int count,int w,int h) {
        for(int i=0;i<count;++i) {
          const int slot=i%2;
          gpu::SourcePlan q;q.kind=gpu::SourcePlan::Isf;q.width=q.srcW=w;q.height=q.srcH=h;
          q.moment=++moment;q.opticalGeneration=optical::gpuMomentBase+100+static_cast<unsigned>(slot);
          q.shader=optical::readyGpuShader();
          auto state=s;state.mode=i%3;state.motion=0;
          q.isfValues=optical::gpuValues(optical::Moment(state,i/60.0));
          if(i%7==0){q.deskW=480;q.deskH=270;}
          const auto before=gpu::gpuOpticalSourceStats(g);
          auto* image=gpu::runGpuSource(g,slot,q);
          const auto after=gpu::gpuOpticalSourceStats(g);
          req(image||after.dropped>before.dropped,"submit or explicit overload fallback");
          req(after.inFlight<=8&&after.peakInFlight<=8,"queue bounded throughout soak");
          ++attempted;
          if(gpu::readGpuSourceDesk(g,slot,desk,dw,dh,got))
            req(desk.size()==static_cast<std::size_t>(dw)*dh*4,"valid desk bytes");
          if(paced)std::this_thread::sleep_for(std::chrono::milliseconds(17));
        }
        req(SDL_WaitForGPUIdle(device),"batch drain, test only");
        req(gpu::gpuOpticalSourceStats(g).inFlight==0,"queue fully recovers");
      };
      batch(120,640,360);
      batch(paced?300:1200,640,360);batch(paced?300:1200,640,360);
      batch(paced?120:240,1920,1080);batch(paced?30:60,3840,2160);
      gpu::releaseGpuEffectsSlot(g,0);gpu::releaseGpuEffectsSlot(g,1);
      batch(120,640,360);
      const auto end=gpu::gpuOpticalSourceStats(g);
      req(end.submitted>initial.submitted,"soak submitted real work");
      req(end.submitted+end.dropped-initial.submitted-initial.dropped==attempted,"every attempt accounted for");
      std::cout<<"no-present optical "<<(paced?"paced":"burst")<<" soak: "<<attempted<<" attempted, "
               <<end.submitted-initial.submitted<<" submitted, "<<end.dropped-initial.dropped
               <<" bounded drops, peak "<<end.peakInFlight<<"\n";++checks;
#else
      req(false,"soak requires SDL 3.4 GPU backend");
#endif
    } else req(argc==1,"usage: optical_lab_device_check [--stress|--soak|--burst]");
    gpu::destroyGpuEffects(g);SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);SDL_Quit();
    std::cout<<checks<<" actual GPU source checks passed (no sustained-output timing claim)\n";
  }catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}
}
