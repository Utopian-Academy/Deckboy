// SPDX-License-Identifier: GPL-3.0-or-later
// Diagnostic only: tests actual compiled Deckboy GPU Flow Mosh entries. The
// host uploads synthetic frames, then reads back only for assertions.
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

struct alignas(16) Params {
  uint32_t kind=0,width=0,height=0,frame=0,srcW=0,srcH=0,auxW=0,auxH=0;
  int32_t i0=0,i1=0,i2=0,i3=0;
  float amt=0,pA=0,pB=0,pC=0,pD=0,f0=0,f1=0,f2=0,f3=0,f4=0,f5=0,f6=0,
        f7=0,f8=0,f9=0,f10=0,f11=0,f12=0,f13=0,f14=0;
  uint8_t lut[768]{};
  float tab[256]{};
};
static_assert(sizeof(Params)==1920);
using Bytes=std::vector<uint8_t>;
static void require(bool ok,const char* msg){if(!ok)throw std::runtime_error(std::string(msg)+": "+SDL_GetError());}
class Harness {
  SDL_GPUDevice* dev=nullptr;
  SDL_GPUComputePipeline* pipe[3]{};
  SDL_GPUSampler* sampler=nullptr;
  SDL_GPUTexture *current=nullptr,*history[2]{},*output=nullptr;
  SDL_GPUTransferBuffer *up=nullptr,*down=nullptr;
  int which=0;
public:
 const int w,h,hw,hh;
 Harness(const std::string& dir,int width,int height):w(width),h(height),hw((w+1)/2),hh((h+1)/2){
  require(SDL_Init(SDL_INIT_VIDEO),"SDL_Init");
  dev=SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV,false,"vulkan"); require(dev,"GPU device");
  std::cout<<"actual backend "<<SDL_GetGPUDeviceDriver(dev)<<" "<<w<<"x"<<h<<"\n";
  const char* entries[]={"flowMoshInitMain","flowMoshStepMain","flowMoshShowMain"};
  for(int i=0;i<3;++i){
    std::ifstream in(dir+"/"+entries[i]+".spv",std::ios::binary);
    Bytes code((std::istreambuf_iterator<char>(in)),{}); require(!code.empty(),"shader bytes");
    SDL_GPUComputePipelineCreateInfo info{};
    info.code=code.data();info.code_size=code.size();info.entrypoint=entries[i];info.format=SDL_GPU_SHADERFORMAT_SPIRV;
    info.num_samplers=2;info.num_readwrite_storage_textures=1;info.num_uniform_buffers=1;
    info.threadcount_x=8;info.threadcount_y=8;info.threadcount_z=1;
    pipe[i]=SDL_CreateGPUComputePipeline(dev,&info);require(pipe[i],"compute pipeline");
  }
  SDL_GPUSamplerCreateInfo si{};
  si.min_filter=si.mag_filter=SDL_GPU_FILTER_NEAREST;si.mipmap_mode=SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
  si.address_mode_u=si.address_mode_v=si.address_mode_w=SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  sampler=SDL_CreateGPUSampler(dev,&si);require(sampler,"sampler");
  auto make=[&](int x,int y){
    SDL_GPUTextureCreateInfo t{};t.type=SDL_GPU_TEXTURETYPE_2D;t.format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    t.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER|SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    t.width=x;t.height=y;t.layer_count_or_depth=1;t.num_levels=1;t.sample_count=SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture* tex=SDL_CreateGPUTexture(dev,&t);require(tex,"texture");return tex;
  };
  current=make(w,h);output=make(w,h);history[0]=make(hw,hh);history[1]=make(hw,hh);
  SDL_GPUTransferBufferCreateInfo ti{};ti.size=w*h*4;
  ti.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;up=SDL_CreateGPUTransferBuffer(dev,&ti);require(up,"upload");
  ti.usage=SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;down=SDL_CreateGPUTransferBuffer(dev,&ti);require(down,"download");
 }
 ~Harness(){
  if(dev){SDL_WaitForGPUIdle(dev);for(auto* p:pipe) if(p)SDL_ReleaseGPUComputePipeline(dev,p);
    for(auto* t:{current,output,history[0],history[1]})if(t)SDL_ReleaseGPUTexture(dev,t);
    if(up)SDL_ReleaseGPUTransferBuffer(dev,up);
    if(down)SDL_ReleaseGPUTransferBuffer(dev,down);
    if(sampler)SDL_ReleaseGPUSampler(dev,sampler);
    SDL_DestroyGPUDevice(dev);}
  SDL_Quit();
 }
 Params settings() const {
  Params p; p.width=hw;p.height=hh;p.srcW=w;p.srcH=h;p.auxW=hw;p.auxH=hh;
  p.i0=8;p.i1=4;p.pA=1;p.amt=1;p.pC=0;return p;
 }
 Bytes run(const Bytes& input,Params p,bool reset=false,bool step=true){
   require(input.size()==size_t(w*h*4),"input dimensions");
   void* mapped=SDL_MapGPUTransferBuffer(dev,up,false);require(mapped,"map upload");
   std::memcpy(mapped,input.data(),input.size());SDL_UnmapGPUTransferBuffer(dev,up);
   auto* cmd=SDL_AcquireGPUCommandBuffer(dev);require(cmd,"command");
   auto* cp=SDL_BeginGPUCopyPass(cmd);
   SDL_GPUTextureTransferInfo from{up,0,uint32_t(w),uint32_t(h)};
   SDL_GPUTextureRegion region{};region.texture=current;region.w=w;region.h=h;region.d=1;
   SDL_UploadToGPUTexture(cp,&from,&region,false);SDL_EndGPUCopyPass(cp);
   auto dispatch=[&](int entry,SDL_GPUTexture* a,SDL_GPUTexture* dst,const Params& param){
     SDL_GPUStorageTextureReadWriteBinding out{};out.texture=dst;
     SDL_GPUComputePass* pass=SDL_BeginGPUComputePass(cmd,&out,1,nullptr,0);
     require(pass,"compute pass");SDL_BindGPUComputePipeline(pass,pipe[entry]);
     SDL_GPUTextureSamplerBinding src[2]={{current,sampler},{a,sampler}};
     SDL_BindGPUComputeSamplers(pass,0,src,2);SDL_PushGPUComputeUniformData(cmd,0,&param,sizeof(param));
     SDL_DispatchGPUCompute(pass,(param.width+7)/8,(param.height+7)/8,1);SDL_EndGPUComputePass(pass);
   };
   if(reset) dispatch(0,current,history[which],p);
   else if(step){dispatch(1,history[which],history[1-which],p);which=1-which;}
   p.width=w;p.height=h;p.f14=reset?0:1;
   dispatch(2,history[which],output,p);
   cp=SDL_BeginGPUCopyPass(cmd);region.texture=output;SDL_GPUTextureTransferInfo to{down,0,uint32_t(w),uint32_t(h)};
   SDL_DownloadFromGPUTexture(cp,&region,&to);SDL_EndGPUCopyPass(cp);
   auto* fence=SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);require(fence,"submit");
   require(SDL_WaitForGPUFences(dev,true,&fence,1),"wait");SDL_ReleaseGPUFence(dev,fence);
   mapped=SDL_MapGPUTransferBuffer(dev,down,false);require(mapped,"map output");
   Bytes result(input.size());std::memcpy(result.data(),mapped,result.size());SDL_UnmapGPUTransferBuffer(dev,down);return result;
 }
};
static Bytes frame(int w,int h,int shift,bool gray,bool transparent=false) {
  Bytes b(size_t(w*h*4),0);
  for(int y=0;y<h;++y)for(int x=0;x<w;++x){
    auto i=size_t(y*w+x)*4; b[i+3]=transparent?uint8_t((x*5+y*3)%256):255;
    int xx=x-shift;
    if(xx<12||xx>=w-12||y<12||y>=h-12)continue;
    // Shifting distinct nonperiodic source luminance; old source chroma
    // differs from new one, which proves actual retained colour is dragged.
    int value=30+((xx*19+y*13+((xx/9)*(y/11))*27)&127);
    if(gray)b[i]=b[i+1]=b[i+2]=uint8_t(value);
    else {
      b[i]=uint8_t(std::min(255,value+50));
      b[i+1]=uint8_t(value-15);
      b[i+2]=uint8_t(std::max(0,value-2));
    }
  }
  return b;
}
static void ppm(const std::string& path,int w,int h,const Bytes& b){
  std::ofstream o(path,std::ios::binary);o<<"P6\n"<<w<<" "<<h<<"\n255\n";
  for(size_t i=0;i<b.size();i+=4)o.write(reinterpret_cast<const char*>(b.data()+i),3);
}
int main(int argc,char**argv){
  if(argc!=3){std::cerr<<"usage: flow_mosh_gpu_check <shader-dir> <preview-dir>\n";return 2;}
  int fails=0;
  auto check=[&](bool ok,const char* text){std::cout<<(ok?"ok ":"FAIL ")<<text<<"\n";fails+=!ok;};
  try {
    Harness g(argv[1],160,96);
    auto p=g.settings(); auto a=frame(g.w,g.h,0,false),b=frame(g.w,g.h,8,true);
    check(g.run(a,p,true)==a,"fresh history passes exact picture");
    ++p.frame; auto wet=g.run(b,p);
    check(wet!=b&&wet!=a,"moving source produces persistent dragged picture");
    long oldColour=0;
    for(int y=24;y<72;++y)for(int x=28;x<132;++x){size_t i=size_t(y*g.w+x)*4;oldColour+=int(wet[i])-int(wet[i+1]);}
    check(oldColour>50000,"held source chroma survives grayscale replacement");
    // The matching vector must move retained detail to the translated source
    // location, not just crossfade or randomly split its RGB.
    long aligned=0,stationary=0;
    for(int y=24;y<72;++y)for(int x=32;x<128;++x){
      size_t at=size_t(y*g.w+x)*4, shifted=at-8*4;
      aligned+=std::abs(int(wet[at])-int(a[shifted]));
      stationary+=std::abs(int(wet[at])-int(a[at]));
    }
    std::cout<<"retained red SAD shifted "<<aligned<<" vs unshifted "<<stationary<<"\n";
    check(aligned*100<stationary*95,"backward motion gather shifts held detail in the correct direction");
    check(g.run(b,p,false,false)==wet,"same frame reads same history without advancing");
    p.amt=0;check(g.run(b,p,false,false)==b,"zero amount exact");
    p.amt=1; check(g.run(b,p,true)==b,"explicit refresh/reset exact new source");
    auto c=frame(g.w,g.h,16,true,true);++p.frame;
    auto alpha=g.run(c,p);bool alphaOk=true;for(size_t i=3;i<c.size();i+=4)alphaOk&=alpha[i]==c[i];
    check(alphaOk,"output alpha preserved, feedback alpha reserved for luma");
    Bytes invisible(size_t(g.w*g.h*4),0),black(invisible),translucent(invisible),partialBlack(invisible);
    for(size_t i=0;i<invisible.size();i+=4){
      invisible[i]=200;black[i+3]=255;translucent[i]=200;translucent[i+3]=128;partialBlack[i+3]=128;
    }
    p=g.settings();g.run(invisible,p,true);++p.frame;
    check(g.run(black,p)==black,"fully transparent source RGB never seeds visible feedback");
    p=g.settings();g.run(translucent,p,true);++p.frame;
    auto partialRed=g.run(partialBlack,p);
    check(partialRed[0]>=195 && partialRed[3]==128,"straight chroma in partial-alpha feedback is not darkened twice");
    // Repeating identical frames from reset produces identical state.
    p=g.settings();g.run(a,p,true);++p.frame; auto plain=g.run(b,p);
    check(plain==wet,"same reset and input sequence deterministic");
    p=g.settings();p.pD=1;g.run(a,p,true);++p.frame;auto torn=g.run(b,p);
    check(torn!=plain,"measured-motion chromatic tearing changes result");
    p=g.settings();p.f1=0.7f;g.run(a,p,true);++p.frame;auto iso=g.run(b,p);
    size_t dark=0,plainDark=0;for(size_t i=0;i<iso.size();i+=4){dark+=iso[i]==0&&iso[i+1]==0&&iso[i+2]==0;plainDark+=plain[i]==0&&plain[i+1]==0&&plain[i+2]==0;}
    check(dark>plainDark,"optional luma isolation creates actual black regions");
    p=g.settings();p.pC=1;g.run(a,p,true);++p.frame;auto refreshed=g.run(b,p);
    long diff=0,raw=0;for(size_t i=0;i<b.size();i+=4)for(int j=0;j<3;++j){diff+=std::abs(int(refreshed[i+j])-int(b[i+j]));raw+=std::abs(int(plain[i+j])-int(b[i+j]));}
    check(diff<raw,"continuous refresh reduces held colour error");
    ppm(std::string(argv[2])+"/source.ppm",g.w,g.h,b);ppm(std::string(argv[2])+"/torn.ppm",g.w,g.h,torn);ppm(std::string(argv[2])+"/isolated.ppm",g.w,g.h,iso);
  } catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 3;}
  try {Harness odd(argv[1],37,25);auto p=odd.settings();auto a=frame(37,25,0,false);auto b=frame(37,25,3,true);
       check(odd.run(a,p,true)==a,"odd raster init exact");++p.frame;auto out=odd.run(b,p);check(out.size()==b.size(),"incomplete workgroups finish without deadlock");}
  catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 3;}
  return fails?1:0;
}
