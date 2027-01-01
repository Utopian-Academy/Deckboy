// SPDX-License-Identifier: GPL-3.0-or-later
#include <metal_stdlib>
using namespace metal;
struct Uniform{uint width,height,count,stage;};
void splat(device atomic_uint* accum,constant Uniform& u,int2 px,float3 c,float a){
 if(px.x<0||px.y<0||px.x>=int(u.width)||px.y>=int(u.height))return;
 uint i=(uint(px.y)*u.width+uint(px.x))*3;
 uint3 rgb=uint3(clamp(c*a,0.f,1.f)*4096.f+.5f);
 atomic_fetch_add_explicit(accum+i,rgb.r,memory_order_relaxed);
 atomic_fetch_add_explicit(accum+i+1,rgb.g,memory_order_relaxed);
 atomic_fetch_add_explicit(accum+i+2,rgb.b,memory_order_relaxed);
}
kernel void filamentMain(texture2d<float,access::write> dst [[texture(0)]],
 device atomic_uint* accum [[buffer(1)]],device const float4* segments [[buffer(2)]],
 constant Uniform& u [[buffer(0)]],uint3 id [[thread_position_in_grid]]){
 if(u.stage==1){
   uint i=id.y*8+id.x;
   if(id.x>=8||i>=u.count)return;
   float4 s=segments[i*2],c=segments[i*2+1];
   float2 a=s.xy*float2(u.width,u.height),b=s.zw*float2(u.width,u.height);
   int n=clamp(int(ceil(max(abs(a.x-b.x),abs(a.y-b.y)))),1,8);
   for(int k=0;k<=n;k++){
     float2 p=mix(a,b,float(k)/n);int2 q=int2(floor(p));float2 d=fract(p);
     splat(accum,u,q+int2(-1,0),c.rgb,c.a*.12f);splat(accum,u,q+int2(2,0),c.rgb,c.a*.12f);
     splat(accum,u,q+int2(0,-1),c.rgb,c.a*.10f);splat(accum,u,q+int2(0,2),c.rgb,c.a*.10f);
     splat(accum,u,q,c.rgb,c.a*(1-d.x)*(1-d.y));splat(accum,u,q+int2(1,0),c.rgb,c.a*d.x*(1-d.y));
     splat(accum,u,q+int2(0,1),c.rgb,c.a*(1-d.x)*d.y);splat(accum,u,q+int2(1,1),c.rgb,c.a*d.x*d.y);
   }
   return;
 }
 if(id.x>=u.width||id.y>=u.height)return;
 uint i=(id.y*u.width+id.x)*3;
 if(u.stage==0){for(uint k=0;k<3;k++)atomic_store_explicit(accum+i+k,0,memory_order_relaxed);return;}
 if(u.stage==2){
   float3 c;for(uint k=0;k<3;k++)c[k]=float(atomic_load_explicit(accum+i+k,memory_order_relaxed))/4096.f;
   dst.write(float4(clamp(c+float3(4.f,3.f,9.f)/255.f,0.f,1.f),1.f),id.xy);
 }
}
