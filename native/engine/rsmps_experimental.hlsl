// Experimental source only: not in frozen Deckboy shaderpack or release.
// RSMPS adaptation, MIT copyright (c) 2026 RSMPS contributors; see ../core/rsmps_LICENSE.txt.
// Pinned source 06db7beb39cfdf6ba681ab3812fd95abf3711032.
// Resource order matches Deckboy's pass model, but these are separate entries.
#if defined(__spirv__)
#define BINDING(slot,set) [[vk::binding(slot,set)]]
#define SPACE(n)
#if defined(RSMPS_SHADERC_ORACLE)
#define COMBINED
#define RGBA8
#else
#define COMBINED [[vk::combinedImageSampler]]
#define RGBA8 [[vk::image_format("rgba8")]]
#endif
#else
#define BINDING(slot,set)
#define COMBINED
#define RGBA8
#if defined(SDL_GPU_D3D12)
#define SPACE(n) , space##n
#else
#define SPACE(n)
#endif
#endif
COMBINED BINDING(0,0) Texture2D<float4> src : register(t0 SPACE(0));
COMBINED BINDING(0,0) SamplerState srcSampler : register(s0 SPACE(0));
COMBINED BINDING(1,0) Texture2D<float4> aux : register(t1 SPACE(0));
COMBINED BINDING(1,0) SamplerState auxSampler : register(s1 SPACE(0));
RGBA8 BINDING(0,1) RWTexture2D<unorm float4> dst : register(u0 SPACE(1));
BINDING(0,2) cbuffer Params : register(b0 SPACE(2)) {
 uint kind; uint width; uint height; uint frame;
 uint srcW; uint srcH; uint auxW; uint auxH;
 int i0; int i1; int i2; int i3;
 float amt; float pA; float pB; float pC;
 float pD; float f0; float f1; float f2;
 float f3; float f4; float f5; float f6;
 float f7; float f8; float f9; float f10;
 float f11; float f12; float f13; float f14;
 uint4 lut[48];
 float4 tab[64];
};
float4 sampleSrc(int2 p){uint w,h;src.GetDimensions(w,h);return src.SampleLevel(srcSampler,(float2(p)+.5)/float2(w,h),0.);}
float4 sampleAux(int2 p){uint w,h;aux.GetDimensions(w,h);return aux.SampleLevel(auxSampler,(float2(p)+.5)/float2(w,h),0.);}
uint4 bytesAt(int2 p){return uint4(saturate(sampleSrc(p))*255.0+0.5);}
// 36x36 max tile, 20,736 bytes, under D3D11 32KiB group-shared cap.
// 64 lanes: output 8x8 at radius<=12, 4x4 at radius13..16.
// Reuse the same exact-int SAT for color then luminance moments.
groupshared uint4 sat[1296];
uint4 madd(uint4 a,uint4 b){
 uint lo=a.y+b.y;return uint4(a.x+b.x,lo,a.z+b.z+(lo<a.y?1:0),0);
}
uint4 msub(uint4 a,uint4 b){
 return uint4(a.x-b.x,a.y-b.y,a.z-b.z-(a.y<b.y?1:0),0);
}
uint4 getSat(int x,int y,int pitch){if(x<0||y<0)return uint4(0,0,0,0);return sat[y*pitch+x];}
uint4 rectColor(int2 lo,int2 hi,int pitch){
 return (getSat(hi.x,hi.y,pitch)-getSat(lo.x-1,hi.y,pitch))-
 (getSat(hi.x,lo.y-1,pitch)-getSat(lo.x-1,lo.y-1,pitch));
}
uint4 rectMoment(int2 lo,int2 hi,int pitch){
 return msub(msub(getSat(hi.x,hi.y,pitch),getSat(lo.x-1,hi.y,pitch)),
 msub(getSat(hi.x,lo.y-1,pitch),getSat(lo.x-1,lo.y-1,pitch)));
}
void rectBounds(int2 c,int r,int q,out int2 lo,out int2 hi){
 int2 shift=int2((q&1)!=0?r:-r,(q&2)!=0?r:-r);
 lo=min(c,c+shift);hi=max(c,c+shift);
}
[numthreads(8,8,1)]
void rsmpsKuwaharaMain(uint3 gid:SV_GroupID,uint lane:SV_GroupIndex){
 const int r=clamp(i0,0,16),tile=r<=12?8:4,pitch=tile+2*r,total=pitch*pitch;
 const int2 origin=int2(gid.xy)*tile;
 const int2 off=int2(int(lane)%tile,int(lane)/tile),xy=origin+off,c=off+r;
 const bool active=lane<uint(tile*tile)&&xy.x<int(width)&&xy.y<int(height);
 // All lanes participate in both barriers, including clipped edge groups.
 for(uint j=lane;j<uint(total);j+=64){
  int2 ij=int2(int(j)%pitch,int(j)/pitch);
  uint4 p=bytesAt(clamp(origin+ij-r,int2(0,0),int2(width-1,height-1)));
  sat[j]=uint4(p.rgb*p.a,p.a);
 }
 GroupMemoryBarrierWithGroupSync();
 if(lane<uint(pitch)){
  uint4 run=0;int y=int(lane);
  for(int x=0;x<pitch;x++){run+=sat[y*pitch+x];sat[y*pitch+x]=run;}
 }
 GroupMemoryBarrierWithGroupSync();
 if(lane<uint(pitch)){
  uint4 run=0;int x=int(lane);
  for(int y=0;y<pitch;y++){run+=sat[y*pitch+x];sat[y*pitch+x]=run;}
 }
 GroupMemoryBarrierWithGroupSync();
 uint4 sums[4];
 [unroll] for(int q=0;q<4;q++){
  sums[q]=0;
  if(active){int2 lo,hi;rectBounds(c,r,q,lo,hi);sums[q]=rectColor(lo,hi,pitch);}
 }
 GroupMemoryBarrierWithGroupSync();
 // Luma sum fits uint32. Square sum requires up to 35 bits in max tile;
 // use low/high limbs and exact unsigned carry, no optional uint64 feature.
 for(uint j=lane;j<uint(total);j+=64){
  int2 ij=int2(int(j)%pitch,int(j)/pitch);
  uint4 p=bytesAt(clamp(origin+ij-r,int2(0,0),int2(width-1,height-1)));
  uint l=(54*p.r+183*p.g+19*p.b+128)>>8;
  sat[j]=uint4(p.a*l,p.a*l*l,0,0);
 }
 GroupMemoryBarrierWithGroupSync();
 if(lane<uint(pitch)){
  uint4 run=0;int y=int(lane);
  for(int x=0;x<pitch;x++){run=madd(run,sat[y*pitch+x]);sat[y*pitch+x]=run;}
 }
 GroupMemoryBarrierWithGroupSync();
 if(lane<uint(pitch)){
  uint4 run=0;int x=int(lane);
  for(int y=0;y<pitch;y++){run=madd(run,sat[y*pitch+x]);sat[y*pitch+x]=run;}
 }
 GroupMemoryBarrierWithGroupSync();
 if(!active)return;
 uint4 center=bytesAt(xy);
 if(r==0||amt<=0||center.a==0){dst[xy]=float4(center)/255.;return;}
 float vars[4];float best=1e30;
 [unroll] for(int q=0;q<4;q++){
  int2 lo,hi;rectBounds(c,r,q,lo,hi);uint4 m=rectMoment(lo,hi,pitch);
  float a=float(sums[q].a),mean=float(m.x)/max(a,1.);
  float l2=(float(m.y)+4294967296.0*float(m.z))/max(a,1.);
  vars[q]=a>0?max(0.,l2-mean*mean):1e30;best=min(best,vars[q]);
 }
 float totalWt=0;float3 rgb=0;
 [unroll] for(int q=0;q<4;q++)if(sums[q].a>0&&vars[q]<=best+1.){
  float wt=max(0.,1.-(vars[q]-best));totalWt+=wt;
  rgb+=wt*float3(sums[q].rgb)/float(sums[q].a);
 }
 float3 col=totalWt>0?floor(clamp(float3(center.rgb)+amt*(rgb/totalWt-float3(center.rgb)),0.,255.)+.5):float3(center.rgb);
 dst[xy]=float4(col,float(center.a))/255.;
}
// Reduce alpha on GPU only. The first pass is 16x16 input texels per output;
// repeat until 1x1, so Droste need not read back to detect opaque input.
// Width/height output; srcW/srcH current input dimensions.
[numthreads(8,8,1)]
void rsmpsAlphaReduceMain(uint3 id:SV_DispatchThreadID){
 if(id.x>=width||id.y>=height)return;
 uint2 base=id.xy*16;float a=1.;
 [loop] for(uint y=0;y<16;y++)[loop] for(uint x=0;x<16;x++){
  uint2 p=base+uint2(x,y);
  if(p.x<srcW&&p.y<srcH)a=min(a,sampleSrc(int2(p)).a);
 }
 dst[id.xy]=a.xxxx;
}
float4 pm(float4 x){return float4(x.rgb*x.a,x.a);}
float4 straight8(float4 x){
 float a=saturate(x.a);if(floor(a*255.+.5)<=0)return 0;
 return floor(saturate(float4(x.rgb/a,a))*255.+.5)/255.;
}
float4 samplePM(float2 xy){
 float2 p=clamp(xy-.5,0.,float2(srcW-1,srcH-1));int2 a=int2(p),b=min(a+1,int2(srcW-1,srcH-1));
 float2 d=p-float2(a);
 return lerp(lerp(pm(sampleSrc(a)),pm(sampleSrc(int2(b.x,a.y))),d.x),
             lerp(pm(sampleSrc(int2(a.x,b.y))),pm(sampleSrc(b)),d.x),d.y);
}
// A pass handles consecutive layers using one picture (current or one age).
// i1=count, i2=start index in tab; i3=0 init,1 previous accumulator in aux.
// i0=0 transparent base,1 known opaque,2 opacity from aux 1x1 reduction.
// tab[k]=(scale, cos/s, sin/s, weight), f0/f1 fixed point.
// Chronological groups render outer-to-inner; RGBA8 round each layer just
// like CPU reference and preserve alpha-aware bilinear source sampling.
[numthreads(8,8,1)]
void rsmpsDrosteMain(uint3 id:SV_DispatchThreadID){
 if(id.x>=width||id.y>=height)return;
 float4 acc=0;
 if(i3!=0)acc=sampleAux(int2(id.xy));
 else if(i0==1||(i0==2&&sampleAux(int2(0,0)).a>=1.0))acc=sampleSrc(int2(id.xy));
 float2 delta=float2(id.xy)+.5-float2(f0,f1);
 [loop] for(int k=0;k<i1&&k<12;k++){
  float4 p=tab[i2+k];
  float2 uv=float2(f0,f1)+float2(p.y*delta.x+p.z*delta.y,-p.z*delta.x+p.y*delta.y);
  float cov=saturate(.5+p.x*min(uv.x,float(srcW)-uv.x))*saturate(.5+p.x*min(uv.y,float(srcH)-uv.y))*p.w;
  if(cov<=0.)continue;
  float4 lay=samplePM(uv)*cov;
  acc=straight8(lay+pm(acc)*(1.-lay.a));
 }
 dst[id.xy]=acc;
}
[numthreads(8,8,1)]
void rsmpsDrosteMixMain(uint3 id:SV_DispatchThreadID){
 if(id.x>=width||id.y>=height)return;
 float4 x=sampleSrc(int2(id.xy)),y=sampleAux(int2(id.xy));
 dst[id.xy]=amt<=0.?x:amt>=1.?y:straight8(lerp(pm(x),pm(y),amt));
}
