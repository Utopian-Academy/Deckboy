// SPDX-License-Identifier: GPL-3.0-or-later
// Optional independent TapePhysical family; never embedded into the frozen core pack.
#if defined(__spirv__)
#define BINDING(slot,set) [[vk::binding(slot,set)]]
#define SPACE(n)
#define COMBINED [[vk::combinedImageSampler]]
#define RGBA8 [[vk::image_format("rgba8")]]
#else
#define BINDING(slot,set)
#define COMBINED
#define RGBA8
#if defined(SDL_GPU_D3D12)
#define SPACE(n) ,space##n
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
 uint4 lut[48]; float4 tab[64];
};
uint4 bytesSrc(int2 p){p=clamp(p,int2(0,0),int2(srcW-1,srcH-1));return uint4(saturate(src.SampleLevel(srcSampler,(float2(p)+.5)/float2(srcW,srcH),0))*255.+.5);}
uint4 bytesAux(int2 p){p=clamp(p,int2(0,0),int2(auxW-1,auxH-1));return uint4(saturate(aux.SampleLevel(auxSampler,(float2(p)+.5)/float2(auxW,auxH),0))*255.+.5);}
uint hashTape(uint n){n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;n^=n>>16;return n;}
float tapeNoise(uint n){return float(hashTape(n)>>8)*(1./16777216.);}
float ramp(float x){x=saturate(x);return x*x*(3.-2.*x);}
float3 encodeSignal(float3 c){float y=dot(c,float3(.299,.587,.114));return float3(y,(c.b-y)*.564,(c.r-y)*.713);}
float3 decodeSignal(float3 s){return float3(s.x+1.403*s.z,s.x-.344*s.y-.714*s.z,s.x+1.773*s.y);}
float3 signalAt(float x,int y){
 x=clamp(x,0.,float(srcW-1));int a=int(x),b=min(a+1,int(srcW)-1);
 float3 p0=float3(bytesSrc(int2(a,y)).rgb)/255.,p1=float3(bytesSrc(int2(b,y)).rgb)/255.;
 return encodeSignal(lerp(p0,p1,x-a));
}
[numthreads(8,8,1)]
void tapePhysicalDownMain(uint3 id:SV_DispatchThreadID){
 if(id.x>=width||id.y>=height)return;
 uint3 sum=0;
 [unroll] for(uint j=0;j<2;j++) [unroll] for(uint k=0;k<2;k++){
  uint x=(4u*id.x+2u*k+1u)*srcW/(4u*width);
  uint y=(4u*id.y+2u*j+1u)*srcH/(4u*height);
  sum+=bytesSrc(int2(x,y)).rgb;
 }
 // Quantization of this RGBA8 intermediate is at most half a byte.
 dst[id.xy]=float4(float3((sum+2u)/4u)/255.,1.);
}
[numthreads(8,8,1)]
void tapePhysicalModelMain(uint3 id:SV_DispatchThreadID){
 if(id.x>=width||id.y>=uint(i1))return;
 uint y=id.y+uint(i0);if(y>=height)return;
 float4 a=tab[id.y*3u],b=tab[id.y*3u+1u],c=tab[id.y*3u+2u];
 const uint scanline=uint(c.x);
 float scale=float(width)/640.,sx=float(id.x)-a.x*scale;
 float3 raw=signalAt(sx,int(y));
 const float w5[5]={1./16.,4./16.,6./16.,4./16.,1./16.};
 float lowY=0.;
 [unroll] for(int k=-2;k<=2;k++)lowY+=signalAt(sx+float(k)*f1*scale,int(y)).x*w5[k+2];
 float yy=lowY+(raw.x-lowY)*f0;
 const float w7[7]={1./16.,2./16.,3./16.,4./16.,3./16.,2./16.,1./16.};
 float2 uv=0.;float cx=sx-f4*scale;
 [unroll] for(int k=-3;k<=3;k++)uv+=signalAt(cx+float(k)*f2*scale,int(y)).yz*w7[k+3];
 float cg=f3*(1.-.53*a.w);
 float2 rotated=float2(uv.x*a.y-uv.y*a.z,uv.x*a.z+uv.y*a.y)*cg;
 float3 prev=signalAt(sx,int(y)-i2);
 uv=lerp(rotated,prev.yz,.28*a.w);
 float normx=(float(id.x)+.5)/float(width);uint cell=min(639u,uint(normx*640.));
 uint ns=frame*0x9e3779b9u+scanline*0x85ebca6bu;
 float coarse=tapeNoise(ns+(cell/12u)*7877u)-.5,fine=tapeNoise(ns+cell*104729u)-.5;
 yy+=b.x*(1.2*coarse+.8*fine);
 float cn=b.x*(tapeNoise(ns+cell*733u+99u)-.5)*.42;
 uv+=float2(cn,-.5*cn);
 if(b.w>0.&&normx>=b.y&&normx<b.z){
  float edge=ramp((normx-b.y)*320.)*ramp((b.z-normx)*320.);
  yy=lerp(yy,prev.x,b.w*edge);uv=lerp(uv,prev.yz,b.w*edge);
  float burst=max(0.,1.-(normx-b.y)*320.);yy=lerp(yy,.92,burst*b.w*.7);
 }
 dst[uint2(id.x,y)]=float4(saturate(decodeSignal(float3(yy,uv))),1.);
}
// Exact bounded pixel-centre fixed-point coordinates; no division by zero
// because host admits only positive source/dest dimensions.
int3 axisMap(uint x,uint s,uint d){
 int den=int(2u*d);int n=clamp(int((2u*x+1u)*s)-int(d),0,int(s-1u)*den);
 int a=n/den;int f=((n-a*den)*256+den/2)/den;return int3(a,min(a+1,int(s)-1),f);
}
[numthreads(8,8,1)]
void tapePhysicalMixMain(uint3 id:SV_DispatchThreadID){
 if(id.x>=width||id.y>=height)return;
 uint4 o=bytesSrc(int2(id.xy));
 if(o.a==0u||i0==0){dst[id.xy]=float4(o)/255.;return;}
 int3 ax=axisMap(id.x,auxW,width),ay=axisMap(id.y,auxH,height);
 uint3 t=bytesAux(int2(ax.x,ay.x)).rgb*uint(256-ax.z)+bytesAux(int2(ax.y,ay.x)).rgb*uint(ax.z);
 uint3 b=bytesAux(int2(ax.x,ay.y)).rgb*uint(256-ax.z)+bytesAux(int2(ax.y,ay.y)).rgb*uint(ax.z);
 uint3 v;
 if(i1!=0){t=(t+128u)>>8;b=(b+128u)>>8;v=(t*uint(256-ay.z)+b*uint(ay.z)+128u)>>8;}
 else v=(t*uint(256-ay.z)+b*uint(ay.z)+32768u)>>16;
 uint3 color=(o.rgb*uint(256-i0)+v*uint(i0)+128u)>>8;
 dst[id.xy]=float4(float3(color),float(o.a))/255.;
}
