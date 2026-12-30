// SPDX-License-Identifier: GPL-3.0-or-later
#if defined(__spirv__)
#define BIND(slot,set) [[vk::binding(slot,set)]]
#define SPACE(n)
#define RGBA8 [[vk::image_format("rgba8")]]
#else
#define BIND(slot,set)
#define RGBA8
#if defined(SDL_GPU_D3D12)
#define SPACE(n) , space##n
#else
#define SPACE(n)
#endif
#endif
RGBA8 BIND(0,1) RWTexture2D<unorm float4> dst : register(u0 SPACE(1));
BIND(1,1) RWStructuredBuffer<uint> accum : register(u1 SPACE(1));
BIND(2,1) RWStructuredBuffer<float4> segments : register(u2 SPACE(1));
BIND(0,2) cbuffer Uniform : register(b0 SPACE(2)){uint width,height,count,stage;};
void splat(int2 px,float3 c,float a){
 if(px.x<0||px.y<0||px.x>=int(width)||px.y>=int(height))return;
 uint i=(uint(px.y)*width+uint(px.x))*3;
 uint3 fixedRgb=uint3(saturate(c*a)*4096+.5);
 InterlockedAdd(accum[i],fixedRgb.r);
 InterlockedAdd(accum[i+1],fixedRgb.g);
 InterlockedAdd(accum[i+2],fixedRgb.b);
}
[numthreads(8,8,1)]
void filamentMain(uint3 id:SV_DispatchThreadID){
 if(stage==1){
   uint i=id.y*8+id.x;
   if(id.x>=8||i>=count)return;
   float4 s=segments[i*2],c=segments[i*2+1];
   float2 a=s.xy*float2(width,height),b=s.zw*float2(width,height);
   int n=clamp(int(ceil(max(abs(a.x-b.x),abs(a.y-b.y)))),1,8);
   for(int k=0;k<=n;k++){
      float2 p=lerp(a,b,float(k)/n);int2 q=int2(floor(p));float2 d=frac(p);
      splat(q+int2(-1,0),c.rgb,c.a*.12);splat(q+int2(2,0),c.rgb,c.a*.12);
      splat(q+int2(0,-1),c.rgb,c.a*.10);splat(q+int2(0,2),c.rgb,c.a*.10);
      splat(q,c.rgb,c.a*(1-d.x)*(1-d.y));splat(q+int2(1,0),c.rgb,c.a*d.x*(1-d.y));
      splat(q+int2(0,1),c.rgb,c.a*(1-d.x)*d.y);splat(q+int2(1,1),c.rgb,c.a*d.x*d.y);
   }
   return;
 }
 if(id.x>=width||id.y>=height)return;
 uint i=(id.y*width+id.x)*3;
 if(stage==0){accum[i]=0;accum[i+1]=0;accum[i+2]=0;return;}
 if(stage==2){
   float3 col=min(float3(accum[i],accum[i+1],accum[i+2])/4096+float3(4,3,9)/255,float3(1,1,1));
   dst[id.xy]=float4(col,1);
 }
}
