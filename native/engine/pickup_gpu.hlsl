// SPDX-License-Identifier: GPL-3.0-or-later
// Independent physical pickup tube: bounded GPU charge storage/beam correction.
#if defined(__spirv__)
#define BINDING(slot,set) [[vk::binding(slot,set)]]
#define SPACE(n)
#define COMBINED [[vk::combinedImageSampler]]
#define HALF [[vk::image_format("rgba16f")]]
#define BYTE [[vk::image_format("rgba8")]]
#else
#define BINDING(slot,set)
#define COMBINED
#define HALF
#define BYTE
#if defined(SDL_GPU_D3D12)
#define SPACE(n) , space##n
#else
#define SPACE(n)
#endif
#endif
COMBINED BINDING(0,0) Texture2D<float4> source : register(t0 SPACE(0));
COMBINED BINDING(0,0) SamplerState sourceSampler : register(s0 SPACE(0));
COMBINED BINDING(1,0) Texture2D<float4> auxiliary : register(t1 SPACE(0));
COMBINED BINDING(1,0) SamplerState auxiliarySampler : register(s1 SPACE(0));
#if defined(PICKUP_COMPOSITE)
BYTE BINDING(0,1) RWTexture2D<unorm float4> result : register(u0 SPACE(1));
#else
HALF BINDING(0,1) RWTexture2D<float4> result : register(u0 SPACE(1));
#endif
BINDING(0,2) cbuffer Params : register(b0 SPACE(2)) {uint width,height,gridW,gridH;uint seed,padding0,padding1,padding2;float amount,lag,exposure,bloom;float temperature,dt,padding3,padding4;};
float4 sourceAt(uint2 xy){return source.SampleLevel(sourceSampler,(float2(xy)+.5)/float2(width,height),0);}
float3 chargeAt(uint2 xy){float4 p=sourceAt(xy);float3 e=p.rgb*p.a;return saturate(e*e*(.55+1.45*exposure));}
float3 targetAt(uint2 q){uint2 dims=uint2(width,height),grid=uint2(gridW,gridH);uint2 lo=((q*4+1)*dims)/(grid*4),hi=((q*4+3)*dims)/(grid*4);float3 a=chargeAt(lo),b=chargeAt(uint2(hi.x,lo.y)),c=chargeAt(uint2(lo.x,hi.y)),d=chargeAt(hi);return .18*(a+b+c+d)+.28*max(max(a,b),max(c,d));}
float3 historyAt(int2 xy){int2 c=clamp(xy,int2(0,0),int2(gridW,gridH)-1);return auxiliary.SampleLevel(auxiliarySampler,(float2(c)+.5)/float2(gridW,gridH),0).rgb;}
#ifndef PICKUP_COMPOSITE
[numthreads(8,8,1)] void pickupUpdateMain(uint3 id:SV_DispatchThreadID){if(id.x>=gridW||id.y>=gridH)return;float3 target=targetAt(id.xy);if(seed!=0){result[id.xy]=float4(target,1);return;}float3 old=historyAt(int2(id.xy));float base=.025+1.10*lag*lag;float3 mult=clamp(1.+1.35*(temperature-.5)*float3(1,-.1,-1),.32,1.68);float3 fall=max(.012,base*(.24+1.22*old)*mult),rise=max(.009,base*.17*mult);float3 tau=float3(target.r>=old.r?rise.r:fall.r,target.g>=old.g?rise.g:fall.g,target.b>=old.b?rise.b:fall.b);float3 q=saturate(target+(old-target)*exp(-dt/tau));result[id.xy]=float4(q,1);}
[numthreads(8,8,1)] void pickupCorrectionMain(uint3 id:SV_DispatchThreadID){if(id.x>=gridW||id.y>=gridH)return;int2 p=int2(id.xy);float3 q=historyAt(p),target=targetAt(id.xy);float3 a=historyAt(p+int2(-1,0)),b=historyAt(p+int2(1,0)),c=historyAt(p+int2(0,-1)),d=historyAt(p+int2(0,1));float3 edge=.65*max(max(a,b),max(c,d))+.35*(a+b+c+d)*.25;float3 spill=saturate((max(q,edge)-.58)/.42);float3 lagSignal=sqrt(saturate(q))-sqrt(saturate(target));float3 beam=bloom*.18*spill*spill*(1.-sqrt(saturate(target)));result[id.xy]=float4(lagSignal+beam,0);}
#else
[numthreads(8,8,1)] void pickupCompositeMain(uint3 id:SV_DispatchThreadID){if(id.x>=width||id.y>=height)return;float4 p=sourceAt(id.xy);float3 correction=auxiliary.SampleLevel(auxiliarySampler,(float2(id.xy)+.5)/float2(width,height),0).rgb;result[id.xy]=float4(saturate(p.rgb+amount*p.a*correction),p.a);}
#endif
