// SPDX-License-Identifier: GPL-3.0-or-later
// Actual native Deckboy GPU effect dispatcher test. No shader-only stand-ins.
#include "engine/gpu_effects.hpp"
#include <SDL3/SDL.h>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

using namespace deckboy;
using Bytes=std::vector<std::uint8_t>;
using State=std::vector<Bytes>;
static void require(bool ok,const char* message){if(!ok)throw std::runtime_error(std::string(message)+": "+SDL_GetError());}
static Bytes picture(int w,int h,int shift,bool gray,bool alpha=false){
  Bytes b(static_cast<std::size_t>(w*h*4),0);
  for(int y=0;y<h;++y)for(int x=0;x<w;++x){
    auto i=static_cast<std::size_t>(y*w+x)*4;
    b[i+3]=alpha?static_cast<uint8_t>((x*5+y*3)%256):255;
    int xx=x-shift;
    if(xx<12||xx>=w-12||y<12||y>=h-12)continue;
    int v=30+((xx*19+y*13+((xx/9)*(y/11))*27)&127);
    if(gray)b[i]=b[i+1]=b[i+2]=static_cast<uint8_t>(v);
    else{b[i]=static_cast<uint8_t>(std::min(255,v+50));b[i+1]=static_cast<uint8_t>(v-15);b[i+2]=static_cast<uint8_t>(std::max(0,v-2));}
  }
  return b;
}
int main(){
  try{
    require(SDL_Init(SDL_INIT_VIDEO),"SDL init");
    auto* window=SDL_CreateWindow("Flow Mosh device test",160,96,SDL_WINDOW_HIDDEN);require(window,"window");
    auto* renderer=SDL_CreateRenderer(window,"gpu");require(renderer,"GPU renderer");
    auto* g=gpu::createGpuEffects(renderer);require(g,"native GPU effects create");
    std::cout<<"native backend "<<gpu::gpuEffectsBackend(g)<<"\n";
    using effects::CueEffectKind;
    effects::CueEffect fx; fx.kind=CueEffectKind::FlowMosh;fx.amount=1;
    fx.paramA=1;fx.paramB=0;fx.paramC=0;fx.paramD=0;fx.paramE=0;fx.paramF=0;
    effects::CueEffect old;old.kind=CueEffectKind::MotionMosh;old.amount=1;
    effects::CueEffect melt;melt.kind=CueEffectKind::Melt;melt.amount=1;
    require(effects::cueEffectFromToken("flow_mosh")==fx.kind,"registered cue token");
    require(effects::cueEffectFromToken("motion_mosh")==old.kind,"legacy token unchanged");
    for(int i=0;i<6;++i)require(effects::cueEffectParamLabel(fx.kind,i),"all six inspector parameters");
    require(gpu::gpuEffectsSupportStack({fx}),"new GPU effect admitted");
    require(!gpu::gpuEffectsSupportStack({fx,old})&&!gpu::gpuEffectsSupportStack({fx,fx})&&!gpu::gpuEffectsSupportStack({fx,melt}),
            "unsupported CPU or two kept effects not falsely admitted");
    std::cout<<"ok registration, six controls, stack admission\n";
    constexpr int w=160,h=96;
    auto a=picture(w,h,0,false),b=picture(w,h,8,true),c=picture(w,h,16,true,true);
    State s(1), other(1);
    auto run=[&](int slot,const Bytes& input,effects::CueEffect effect,State& state,uint64_t moment,int rw=160,int rh=96){
      effects::CueEffectContext ctx;ctx.width=rw;ctx.height=rh;ctx.frameIndex=moment;ctx.effectState=&state;
      require(gpu::runGpuEffects(g,slot,input.data(),rw,rh,{effect},ctx),"native effect draw");
      Bytes out;int ow=0,oh=0;
      require(gpu::readGpuEffectsResult(g,slot,out,ow,oh)&&ow==rw&&oh==rh,"native effect read");
      return out;
    };
    require(run(0,a,fx,s,0)==a,"fresh cue exact dry");
    auto wet=run(0,b,fx,s,1);
    require(wet!=a&&wet!=b,"live motion changes retained picture");
    require(run(0,b,fx,s,1)==wet,"same frame does not advance");
    long aligned=0,stationary=0;for(int y=24;y<72;++y)for(int x=32;x<128;++x){
       auto i=static_cast<size_t>(y*w+x)*4;
       aligned+=std::abs(int(wet[i])-int(a[i-32]));stationary+=std::abs(int(wet[i])-int(a[i]));
    }
    require(aligned*100<stationary*95,"motion vector correct direction");
    std::cout<<"ok actual native planner, feedback and shifted SAD "<<aligned<<" vs "<<stationary<<"\n";
    auto alpha=run(0,c,fx,s,2);
    for(size_t k=3;k<c.size();k+=4)require(alpha[k]==c[k],"preserve live alpha");
    require(run(1,b,fx,other,2)==b,"other owner starts clean");
    require(run(1,a,fx,other,3)!=a,"other owner independently accumulates");
    require(run(0,c,fx,s,2)==alpha,"other owner does not mutate first");
    // Explicit refresh at the same paused frame must seed immediately.
    auto refresh=fx;refresh.paramC=1;
    require(run(0,c,refresh,s,2)==c,"explicit paused refresh exact dry");
    require(run(0,c,fx,s,2)==c,"refresh leaves paused history freshly seeded");
    require(run(0,b,fx,s,3)!=b,"new motion resumes");
    s.clear();s.resize(1);
    require(run(0,a,fx,s,3)==a,"same numeric frame on new cue owner cannot leak old picture");
    require(run(0,b,fx,s,2)==b,"backward seek reseeds");
    require(run(0,a,fx,s,500)==a,"large discontinuity reseeds");
    std::cout<<"ok alpha, two independent owners, paused refresh, retake, seek and discontinuity\n";
    constexpr int ow=37,oh=25;
    auto odd=picture(ow,oh,0,false);
    require(run(0,odd,fx,s,501,ow,oh)==odd,"resize reseeds odd raster");
    auto partial=run(0,picture(ow,oh,3,true),fx,s,502,ow,oh);
    require(partial.size()==odd.size(),"partial edge groups");
    require(gpu::remapGpuEffectsSlots(g,{{0,4}}),"owner slot remap");
    auto moved=run(4,picture(ow,oh,3,true),fx,s,502,ow,oh);
    require(moved==partial,"remapped held owner preserves exact picture and moment");
    require(gpu::remapGpuEffectsSlots(g,{{4,-1},{1,-1}}),"retire owners");
    require(run(4,odd,fx,s,502,ow,oh)==odd,"retired slot reused fresh even at same frame");
    std::cout<<"ok resize, odd edges, slot remap, retirement and reuse\n";
    // Processor path is a documented refusal, not a slow hidden effect.
    auto cpu=a; effects::CueEffectContext ctx;ctx.width=w;ctx.height=h;ctx.effectState=&s;
    effects::applyCueEffectStack(cpu,{fx},ctx);
    require(cpu==a&&s.front().empty(),"CPU-only path does not simulate or retain feedback");
    std::cout<<"ok unsupported processor path remains dry and clears history\n";
    State alphaState(1);
    Bytes invisible(size_t(w*h*4),0),black(invisible),translucent(invisible),partialBlack(invisible);
    for(size_t i=0;i<invisible.size();i+=4){
      invisible[i]=200;black[i+3]=255;translucent[i]=200;translucent[i+3]=128;partialBlack[i+3]=128;
    }
    require(run(5,invisible,fx,alphaState,0)==invisible,"transparent seed exact dry");
    require(run(5,black,fx,alphaState,1)==black,"hidden RGB never enters feedback");
    alphaState.front().clear();
    require(run(5,translucent,fx,alphaState,2)==translucent,"translucent seed dry");
    auto partialAlpha=run(5,partialBlack,fx,alphaState,3);
    require(partialAlpha[0]>=195&&partialAlpha[3]==128,"straight alpha chroma must not darken twice");
    std::cout<<"ok transparent/partial-alpha feedback isolation\n";
    gpu::destroyGpuEffects(g);SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);SDL_Quit();
  }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
