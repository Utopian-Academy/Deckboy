// SPDX-License-Identifier: GPL-3.0-or-later
// Actual native Deckboy GPU effect dispatcher test. No shader-only stand-ins.
#include "engine/gpu_effects.hpp"
#include "engine/deep_effects.hpp"
#ifdef _WIN32
#include <d3d11.h>
#endif
#include <SDL3/SDL.h>
#include <cmath>
#include <chrono>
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
#ifdef _WIN32
// Exercise the actual D3D11 half-float HDR dispatcher, not the SDR GPU kernel.
static void hdrRackTest() {
  constexpr int w=96,h=64;
  auto* window=SDL_CreateWindow("Mosh Rack HDR check",w,h,SDL_WINDOW_HIDDEN);
  require(window,"HDR window");
  auto props=SDL_CreateProperties();
  SDL_SetPointerProperty(props,SDL_PROP_RENDERER_CREATE_WINDOW_POINTER,window);
  SDL_SetStringProperty(props,SDL_PROP_RENDERER_CREATE_NAME_STRING,"direct3d11");
  SDL_SetNumberProperty(props,SDL_PROP_RENDERER_CREATE_OUTPUT_COLORSPACE_NUMBER,SDL_COLORSPACE_SRGB_LINEAR);
  auto* renderer=SDL_CreateRendererWithProperties(props);SDL_DestroyProperties(props);
  require(renderer,"HDR D3D11 renderer");
  auto* device=static_cast<ID3D11Device*>(SDL_GetPointerProperty(SDL_GetRendererProperties(renderer),
    SDL_PROP_RENDERER_D3D11_DEVICE_POINTER,nullptr));
  require(device,"HDR device");ID3D11DeviceContext* context=nullptr;device->GetImmediateContext(&context);
  props=SDL_CreateProperties();
  SDL_SetNumberProperty(props,SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER,SDL_PIXELFORMAT_RGBA64_FLOAT);
  SDL_SetNumberProperty(props,SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER,SDL_TEXTUREACCESS_TARGET);
  SDL_SetNumberProperty(props,SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER,w);
  SDL_SetNumberProperty(props,SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER,h);
  SDL_SetNumberProperty(props,SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER,SDL_COLORSPACE_SRGB_LINEAR);
  auto* texture=SDL_CreateTextureWithProperties(renderer,props);SDL_DestroyProperties(props);
  require(texture,"HDR input texture");
  auto texOf=[](SDL_Texture* t){return static_cast<ID3D11Texture2D*>(SDL_GetPointerProperty(
    SDL_GetTextureProperties(t),SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER,nullptr));};
  auto* input=texOf(texture);require(input,"HDR input resource");
  auto* g=gpu::createGpuEffects(renderer);require(g,"HDR GPU dispatcher");
  double worst=0;float maxLight=0;
  for(int mode=0;mode<5;++mode) {
    effects::CueEffect rack;rack.kind=effects::CueEffectKind::FlowMosh;rack.amount=1;
    rack.flowMoshOperator.mode=effects::FlowMoshOperatorMode::Rack;rack.flowMoshOperator.strength=1;
    rack.flowMoshOperator.rack.refresh=mode;rack.flowMoshOperator.rack.cut=0;
    rack.paramA=.83f;rack.paramB=.38f;rack.paramC=0;rack.paramD=.4f;rack.paramE=.2f;rack.paramF=0;
    State gs(1),cs(1);
    effects::CueEffectContext gc;gc.width=w;gc.height=h;gc.effectState=&gs;
    effects::CueEffectContext cc=gc;cc.effectState=&cs;
    std::vector<effects::CueEffect> stack{rack};
    for(int frame=0;frame<3;++frame) {
      std::vector<std::uint16_t> half(size_t(w*h*4));
      for(int y=0;y<h;++y)for(int x=0;x<w;++x) {
        size_t at=size_t(y*w+x)*4;int xx=(x+frame*3)%w;
        float v=.03f+float((xx*13+y*17+((xx/7)*(y/9))*27)&127)/36.f;
        half[at]=deepfx::halfOf(v);half[at+1]=deepfx::halfOf(v*.55f);
        half[at+2]=deepfx::halfOf(v*.23f);half[at+3]=deepfx::halfOf(1);
      }
      SDL_FlushRenderer(renderer);context->UpdateSubresource(input,0,nullptr,half.data(),w*8,0);
      gc.frameIndex=cc.frameIndex=frame;
      std::string why;SDL_Texture* result=nullptr;
      auto until=std::chrono::steady_clock::now()+std::chrono::seconds(60);
      do {
        result=gpu::runGpuEffectsHdr(g,0,texture,w,h,false,stack,gc,{},&why);
        if(result || why.find("still being made")==std::string::npos)break;
        SDL_Delay(50);
      } while(std::chrono::steady_clock::now()<until);
      if(!result)throw std::runtime_error("HDR rack dispatch: "+why);
      auto* out=texOf(result);require(out,"HDR output resource");
      D3D11_TEXTURE2D_DESC desc{};out->GetDesc(&desc);
      require(desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT,"HDR remains half-float");
      desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.MiscFlags=0;
      ID3D11Texture2D* staging=nullptr;require(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&staging)),"HDR staging");
      context->CopyResource(staging,out);D3D11_MAPPED_SUBRESOURCE map{};
      require(SUCCEEDED(context->Map(staging,0,D3D11_MAP_READ,0,&map)),"HDR readback");
      std::vector<float> cpu;deepfx::fromLight(half.data(),w,h,size_t(w)*4,cpu);
      deepfx::apply(cpu,rack,cc,&cs[0]);std::vector<std::uint16_t> expected;deepfx::toLight(cpu,expected);
      double error=0;
      for(int y=0;y<h;++y) {
        auto* row=reinterpret_cast<const std::uint16_t*>(static_cast<const unsigned char*>(map.pData)+size_t(y)*map.RowPitch);
        for(int x=0;x<w*4;++x) {
          float actual=deepfx::floatOf(row[x]),ref=deepfx::floatOf(expected[size_t(y*w*4+x)]);
          error+=std::abs(actual-ref);maxLight=std::max(maxLight,actual);
        }
      }
      context->Unmap(staging,0);staging->Release();
      worst=std::max(worst,error/(w*h*4));
    }
  }
  std::cout<<"HDR rack: worst mean linear error "<<worst<<", peak light "<<maxLight<<"\n";
  require(maxLight>1.5f,"HDR highlights preserved");
  require(worst<0.04,"HDR CPU/GPU reference agreement");
  gpu::destroyGpuEffects(g);SDL_DestroyTexture(texture);context->Release();
  SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);
}
#endif
int main(int argc,char** argv){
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
#ifdef _WIN32
    if(argc>1 && std::string(argv[1])=="--hdr") {
      gpu::destroyGpuEffects(g);SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);
      hdrRackTest();SDL_Quit();return 0;
    }
#endif
    if(argc>1 && std::string(argv[1])=="--bench") {
      auto rack=fx; rack.flowMoshOperator.mode=effects::FlowMoshOperatorMode::Rack;
      rack.flowMoshOperator.strength=1; rack.paramA=.83f; rack.paramB=.38f;
      rack.paramD=.4f; rack.paramE=.2f; rack.paramF=.15f;
      using Clock=std::chrono::steady_clock;
      for(auto size: {std::pair<int,int>{1920,1080},std::pair<int,int>{3840,2160}}) {
        const int bw=size.first,bh=size.second;
        auto f0=picture(bw,bh,0,false), f1=picture(bw,bh,8,true);
        State gs(1),cs(1);
        auto gpu0=run(8,f0,rack,gs,0,bw,bh);
        effects::CueEffectContext cc;cc.width=bw;cc.height=bh;cc.effectState=&cs;
        auto cpu0=f0; effects::applyCueEffectStack(cpu0,{rack},cc);
        auto start=Clock::now();
        for(int i=1;i<=6;++i) { auto out=run(8,(i&1)?f1:f0,rack,gs,i,bw,bh); }
        double gpuMs=std::chrono::duration<double,std::milli>(Clock::now()-start).count()/6;
        start=Clock::now();
        for(int i=1;i<=3;++i) { auto out=(i&1)?f1:f0;cc.frameIndex=i;effects::applyCueEffectStack(out,{rack},cc); }
        double cpuMs=std::chrono::duration<double,std::milli>(Clock::now()-start).count()/3;
        std::cout<<"BENCH "<<bw<<"x"<<bh<<" GPU upload+dispatch+readback ms="<<gpuMs<<" CPU copy+apply ms="<<cpuMs<<"\n";
      }
      gpu::destroyGpuEffects(g);SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);SDL_Quit();return 0;
    }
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
    // The rack uses the actual native dispatcher, not a shader-only stand-in.
    auto rack=fx;
    rack.flowMoshOperator.mode=effects::FlowMoshOperatorMode::Rack;
    rack.flowMoshOperator.strength=1.0f;
    rack.paramA=1; rack.paramC=0; rack.paramD=.4f;
    std::vector<Bytes> rackResults;
    for(int mode=0;mode<5;++mode) {
      State rs(1);
      rack.flowMoshOperator.rack=deckboy::moshrack::Settings{};
      rack.flowMoshOperator.rack.refresh=mode;
      rack.flowMoshOperator.rack.cut=0;
      require(run(2,a,rack,rs,10)==a,"rack seed exact");
      auto result=run(2,b,rack,rs,11);
      require(result!=a&&result!=b,"rack applies live");
      require(run(2,b,rack,rs,11)==result,"rack second consumer holds");
      rackResults.push_back(result);
    }
    int different=0;
    for(size_t i=0;i<rackResults.size();++i)for(size_t j=0;j<i;++j)
      different+=rackResults[i]!=rackResults[j];
    require(different==10,"all five refresh policies differ");
    Bytes blackRack(size_t(w*h*4),0),whiteRack(blackRack);
    for(size_t i=3;i<blackRack.size();i+=4)blackRack[i]=whiteRack[i]=255;
    for(size_t i=0;i<whiteRack.size();i+=4)whiteRack[i]=whiteRack[i+1]=whiteRack[i+2]=255;
    rack.paramD=0;rack.flowMoshOperator.rack.cut=1;rack.flowMoshOperator.rack.threshold=.1f;
    State cutHold(1);run(3,blackRack,rack,cutHold,20);auto heldCut=run(3,whiteRack,rack,cutHold,21);
    rack.flowMoshOperator.rack.cut=2;
    State cutRefresh(1);run(3,blackRack,rack,cutRefresh,20);auto refreshedCut=run(3,whiteRack,rack,cutRefresh,21);
    require(heldCut[0]<20&&refreshedCut[0]>235,"rack global cut hold / refresh");
    // Compare the actual native GPU dispatcher with the CPU reference on the
    // same source frames. Quantisation and half-float feedback can differ.
    double maxMean=0;
    for(int op=0;op<deckboy::moshrack::operators;++op) {
      for(int mode=0;mode<5;++mode) {
        rack.flowMoshOperator.rack=deckboy::moshrack::Settings{};
        rack.flowMoshOperator.rack.op={{op,(op+43)%143,(op+91)%143}};
        rack.flowMoshOperator.rack.refresh=mode;
        rack.flowMoshOperator.rack.cut=0;
        rack.paramA=.83f;rack.paramB=.38f;rack.paramC=0;rack.paramD=.4f;
        rack.paramE=.2f;rack.paramF=.15f;
        State gs(1),cs(1);
        auto gpu0=run(6,a,rack,gs,30);
        effects::CueEffectContext cc;cc.width=w;cc.height=h;cc.frameIndex=30;cc.effectState=&cs;
        auto cpu0=a;effects::applyCueEffectStack(cpu0,{rack},cc);
        require(gpu0==a&&cpu0==a,"CPU/GPU first frame exact");
        auto gout=run(6,b,rack,gs,31);
        auto cout=b;cc.frameIndex=31;effects::applyCueEffectStack(cout,{rack},cc);
        double diff=0;int peak=0;
        for(size_t i=0;i<gout.size();++i) {
          int d=std::abs(int(gout[i])-int(cout[i]));diff+=d;peak=std::max(peak,d);
        }
        double mean=diff/gout.size();maxMean=std::max(maxMean,mean);
        require(peak<=8,"CPU/GPU reference peak error under 8 levels");
      }
    }
    std::cout<<"rack parity 715 cases, worst mean "<<maxMean<<"\n";
    require(maxMean<1.0,"CPU/GPU reference mean error under 1 level");
    std::cout<<"ok rack native dispatch, five refreshes, cut detection and independent histories\n";
    gpu::destroyGpuEffects(g);SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);SDL_Quit();
  }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
