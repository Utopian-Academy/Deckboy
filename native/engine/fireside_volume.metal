// SPDX-License-Identifier: MIT
// Private experimental Fireside raymarch, see THIRD_PARTY_RSMPS_MIT.txt.
// Same normalized RG8 preflight snapshots and fixed 24-step CPU oracle.
#include <metal_stdlib>
using namespace metal;
struct VolumeParams { uint width; uint height; float blend; float intensity; };
static float3 fireColour(float t) {
    const float3 a=float3(.32,.045,.025), b=float3(1,.22,.045), c=float3(1,.72,.17), e=float3(1,.94,.66);
    if(t<.28f) return mix(a,b,t/.28f);
    if(t<.68f) return mix(b,c,(t-.28f)/.40f);
    return mix(c,e,clamp((t-.68f)/.32f,0.f,1.f));
}
kernel void firesideVolumeMain(constant VolumeParams& p [[buffer(0)]],
    texture3d<float,access::sample> fieldA [[texture(0)]],
    texture3d<float,access::sample> fieldB [[texture(1)]],
    texture2d<float,access::write> output [[texture(2)]],
    uint2 id [[thread_position_in_grid]]) {
    if(id.x>=p.width||id.y>=p.height)return;
    constexpr sampler linearClamp(coord::normalized,address::clamp_to_edge,filter::linear);
    const float u=float(id.x)/float(max(1u,p.width-1u));
    const float v=1.f-float(id.y)/float(max(1u,p.height-1u));
    const float intensity=isfinite(p.intensity)?clamp(p.intensity,.2f,2.f):1.f;
    const float blend=isfinite(p.blend)?clamp(p.blend,0.f,1.f):0.f;
    float trans=1.f;
    float3 radiance=float3(0.f);
    for(uint k=0;k<24;k++) {
        const float z=(float(k)+.5f)/24.f;
        const float3 uvw=float3(u,v,z);
        const float2 f=mix(fieldA.sample(linearClamp,uvw,level(0)).rg,fieldB.sample(linearClamp,uvw,level(0)).rg,blend);
        const float t=clamp(f.y*sqrt(intensity),0.f,1.f),d=clamp(f.x*intensity,0.f,1.f);
        const float hot=clamp((t-.07f)/.93f,0.f,1.f);
        const float sigma=d*4.2f+t*.4f;
        const float opacity=1.f-exp(-sigma/24.f);
        const float integral=sigma>1e-5f?opacity/sigma:1.f/24.f;
        const float3 source=fireColour(t)*(7.f*pow(hot,1.45f))+float3(.08,.045,.035)*(d*3.5f);
        radiance+=source*trans*integral;
        trans*=1.f-opacity;
    }
    output.write(float4(1.f-exp(-1.35f*radiance),1.f-trans),id);
}
