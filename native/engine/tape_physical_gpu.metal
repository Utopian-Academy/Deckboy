// SPDX-License-Identifier: GPL-3.0-or-later
// Separate optional independent TapePhysical Metal family.
#include <metal_stdlib>
using namespace metal;
struct Params {
 uint kind,width,height,frame;uint srcW,srcH,auxW,auxH;
 int i0,i1,i2,i3;float amt,pA,pB,pC;float pD,f0,f1,f2;
 float f3,f4,f5,f6;float f7,f8,f9,f10;float f11,f12,f13,f14;
 uint4 lut[48];float4 tab[64];
};
#define SRC texture2d<float,access::sample>
#define DST texture2d<float,access::write>
static uint4 bytesAt(SRC src,sampler sm,int2 xy,uint w,uint h){
 xy=clamp(xy,int2(0),int2(w-1,h-1));return uint4(clamp(src.sample(sm,(float2(xy)+.5f)/float2(w,h),level(0.f)),0.f,1.f)*255.f+.5f);
}
static uint hashTape(uint n){n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;n^=n>>16;return n;}
static float tapeNoise(uint n){return float(hashTape(n)>>8)*(1.f/16777216.f);}
static float ramp(float x){x=clamp(x,0.f,1.f);return x*x*(3.f-2.f*x);}
static float3 encodeSignal(float3 c){float y=dot(c,float3(.299f,.587f,.114f));return float3(y,(c.b-y)*.564f,(c.r-y)*.713f);}
static float3 decodeSignal(float3 s){return float3(s.x+1.403f*s.z,s.x-.344f*s.y-.714f*s.z,s.x+1.773f*s.y);}
static float3 signalAt(SRC src,sampler sm,constant Params& p,float x,int y){
 x=clamp(x,0.f,float(p.srcW-1));int a=int(x),b=min(a+1,int(p.srcW)-1);
 const float3 p0=float3(bytesAt(src,sm,int2(a,y),p.srcW,p.srcH).rgb)/255.f;
 const float3 p1=float3(bytesAt(src,sm,int2(b,y),p.srcW,p.srcH).rgb)/255.f;
 return encodeSignal(mix(p0,p1,x-a));
}
#define ONE_ARGS SRC src [[texture(0)]],sampler sm [[sampler(0)]],DST dst [[texture(1)]],constant Params& p [[buffer(0)]],uint2 id [[thread_position_in_grid]]
#define TWO_ARGS SRC src [[texture(0)]],sampler sm [[sampler(0)]],SRC aux [[texture(1)]],sampler am [[sampler(1)]],DST dst [[texture(2)]],constant Params& p [[buffer(0)]],uint2 id [[thread_position_in_grid]]
kernel void tapePhysicalDownMain(ONE_ARGS){
 if(id.x>=p.width||id.y>=p.height)return;
 uint3 sum=uint3(0);
 for(uint j=0;j<2;j++)for(uint k=0;k<2;k++){
  uint x=(4u*id.x+2u*k+1u)*p.srcW/(4u*p.width),y=(4u*id.y+2u*j+1u)*p.srcH/(4u*p.height);
  sum+=bytesAt(src,sm,int2(x,y),p.srcW,p.srcH).rgb;
 }
 dst.write(float4(float3((sum+2u)/4u)/255.f,1.f),id);
}
kernel void tapePhysicalModelMain(ONE_ARGS){
 if(id.x>=p.width||id.y>=uint(p.i1))return;
 const uint y=id.y+uint(p.i0);if(y>=p.height)return;
 const float4 a=p.tab[id.y*3u],b=p.tab[id.y*3u+1u],c=p.tab[id.y*3u+2u];const uint scanline=uint(c.x);
 const float scale=float(p.width)/640.f,sx=float(id.x)-a.x*scale;
 const float3 raw=signalAt(src,sm,p,sx,int(y));
 const float w5[5]={1.f/16,4.f/16,6.f/16,4.f/16,1.f/16};float lowY=0.f;
 for(int k=-2;k<=2;k++)lowY+=signalAt(src,sm,p,sx+float(k)*p.f1*scale,int(y)).x*w5[k+2];
 float yy=lowY+(raw.x-lowY)*p.f0;
 const float w7[7]={1.f/16,2.f/16,3.f/16,4.f/16,3.f/16,2.f/16,1.f/16};
 float2 uv=float2(0);const float cx=sx-p.f4*scale;
 for(int k=-3;k<=3;k++)uv+=signalAt(src,sm,p,cx+float(k)*p.f2*scale,int(y)).yz*w7[k+3];
 const float cg=p.f3*(1.f-.53f*a.w);const float2 rotated=float2(uv.x*a.y-uv.y*a.z,uv.x*a.z+uv.y*a.y)*cg;
 const float3 prev=signalAt(src,sm,p,sx,int(y)-p.i2);
 uv=mix(rotated,prev.yz,.28f*a.w);
 const float normx=(float(id.x)+.5f)/float(p.width);const uint cell=min(639u,uint(normx*640.f));
 const uint ns=p.frame*0x9e3779b9u+scanline*0x85ebca6bu;
 const float coarse=tapeNoise(ns+(cell/12u)*7877u)-.5f,fine=tapeNoise(ns+cell*104729u)-.5f;
 yy+=b.x*(1.2f*coarse+.8f*fine);
 const float cn=b.x*(tapeNoise(ns+cell*733u+99u)-.5f)*.42f;
 uv+=float2(cn,-.5f*cn);
 if(b.w>0.f&&normx>=b.y&&normx<b.z){
  const float edge=ramp((normx-b.y)*320.f)*ramp((b.z-normx)*320.f);
  yy=mix(yy,prev.x,b.w*edge);uv=mix(uv,prev.yz,b.w*edge);
  const float burst=max(0.f,1.f-(normx-b.y)*320.f);yy=mix(yy,.92f,burst*b.w*.7f);
 }
 dst.write(float4(clamp(decodeSignal(float3(yy,uv)),0.f,1.f),1.f),uint2(id.x,y));
}
static int3 axisMap(uint x,uint s,uint d){
 const int den=int(2u*d),n=clamp(int((2u*x+1u)*s)-int(d),0,int(s-1u)*den);
 const int a=n/den,f=((n-a*den)*256+den/2)/den;return int3(a,min(a+1,int(s)-1),f);
}
kernel void tapePhysicalMixMain(TWO_ARGS){
 if(id.x>=p.width||id.y>=p.height)return;
 const uint4 o=bytesAt(src,sm,int2(id),p.srcW,p.srcH);
 if(o.a==0u||p.i0==0){dst.write(float4(o)/255.f,id);return;}
 const int3 ax=axisMap(id.x,p.auxW,p.width),ay=axisMap(id.y,p.auxH,p.height);
 uint3 t=bytesAt(aux,am,int2(ax.x,ay.x),p.auxW,p.auxH).rgb*uint(256-ax.z)+bytesAt(aux,am,int2(ax.y,ay.x),p.auxW,p.auxH).rgb*uint(ax.z);
 uint3 b=bytesAt(aux,am,int2(ax.x,ay.y),p.auxW,p.auxH).rgb*uint(256-ax.z)+bytesAt(aux,am,int2(ax.y,ay.y),p.auxW,p.auxH).rgb*uint(ax.z);
 uint3 v;
 if(p.i1!=0){t=(t+128u)>>8;b=(b+128u)>>8;v=(t*uint(256-ay.z)+b*uint(ay.z)+128u)>>8;}
 else v=(t*uint(256-ay.z)+b*uint(ay.z)+32768u)>>16;
 const uint3 color=(o.rgb*uint(256-p.i0)+v*uint(p.i0)+128u)>>8;
 dst.write(float4(float3(color),float(o.a))/255.f,id);
}
