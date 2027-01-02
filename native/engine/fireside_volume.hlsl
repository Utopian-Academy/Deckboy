// SPDX-License-Identifier: MIT
// Private experimental Fireside raymarch. See THIRD_PARTY_RSMPS_MIT.txt.
// Independent native implementation; CPU oracle: fireside_volume.hpp.
// Both normalized RG8 3D textures are complete, immutable preflight frames.
// 24 fixed samples, no simulation, no readback. RGB radiance, A extinction.
cbuffer VolumeParams : register(b0) { uint Width; uint Height; float Blend; float Intensity; };
Texture3D<float2> FieldA : register(t0);
Texture3D<float2> FieldB : register(t1);
SamplerState LinearClamp : register(s0);
RWTexture2D<float4> Output : register(u0);
float3 fireColour(float t) {
    const float3 a=float3(.32,.045,.025), b=float3(1,.22,.045), c=float3(1,.72,.17), e=float3(1,.94,.66);
    if(t<.28) return lerp(a,b,t/.28);
    if(t<.68) return lerp(b,c,(t-.28)/.40);
    return lerp(c,e,saturate((t-.68)/.32));
}
[numthreads(8,8,1)]
void firesideVolumeMain(uint3 id : SV_DispatchThreadID) {
    if(id.x>=Width||id.y>=Height)return;
    const float u=float(id.x)/float(max(1u,Width-1u));
    const float v=1-float(id.y)/float(max(1u,Height-1u));
    const float intensity=isfinite(Intensity)?clamp(Intensity,.2,2):1;
    const float blend=isfinite(Blend)?saturate(Blend):0;
    float trans=1;
    float3 radiance=0;
    [loop] for(uint k=0;k<24;k++) {
        const float z=(float(k)+.5)/24.0;
        const float3 uvw=float3(u,v,z);
        const float2 f=lerp(FieldA.SampleLevel(LinearClamp,uvw,0),FieldB.SampleLevel(LinearClamp,uvw,0),blend);
        const float t=saturate(f.y*sqrt(intensity)), d=saturate(f.x*intensity);
        const float hot=saturate((t-.07)/.93);
        const float sigma=d*4.2+t*.4;
        const float opacity=1-exp(-sigma/24.0);
        const float integral=sigma>1e-5?opacity/sigma:1.0/24.0;
        const float3 source=fireColour(t)*(7*pow(hot,1.45))+float3(.08,.045,.035)*(d*3.5);
        radiance+=source*trans*integral;
        trans*=1-opacity;
    }
    Output[id.xy]=float4(1-exp(-1.35*radiance),1-trans);
}
