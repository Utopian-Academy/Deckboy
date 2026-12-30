// SPDX-License-Identifier: GPL-3.0-or-later
// Source counterpart of liquid_sources.hlsl. Native Metal compile/run is unverified.
#include <metal_stdlib>
using namespace metal;
struct Params {
  uint mode; uint width; uint height; uint seed;
  float4 timeHueScaleIntensity;
  float4 densityTurbulence;
  float4 blobs[12];
  float4 gates[12];
  float4 gateParams[12];
  float4 gateColours[12];
};
#define TIME (U.timeHueScaleIntensity.x)
#define HUE (U.timeHueScaleIntensity.y)
#define SCALE (U.timeHueScaleIntensity.z)
#define INTENSITY (U.timeHueScaleIntensity.w)
#define DENSITY (U.densityTurbulence.x)
#define TURBULENCE (U.densityTurbulence.y)
float hash01(uint n){n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;n^=n>>16;return float(n>>8)*(1.0f/16777216.0f);}
float3 spectral(float a,float hue){float p=6.283185307179586f*(a+hue);return .5f+.5f*cos(float3(p,p-2.0943951f,p+2.0943951f));}
float3 ferro(constant Params& U,float2 uv){
 float metal=0,light=0,rim=0;int count=4+int(DENSITY*3);
 for(int i=0;i<count;i++){
  float4 b=U.blobs[i];float2 d=uv-b.xy*float2(.83f,.84f);float r=length(d)+1e-5f;
  float a=atan2(d.y,d.x),spikes=7.0f+float(i%4)*2;
  float ridge=.70f+.30f*cos(a*spikes+b.w+TIME*.45f+TURBULENCE*sin(r*8+TIME*.31f));
  float rad=b.z*(1.10f+.25f*SCALE);
  float envelope=1-smoothstep(rad*.63f,rad*1.52f,r);
  float z=max(0.f,ridge),Ros=z*z*z*z;
  float h=(1-smoothstep(rad*(.63f+.45f*Ros),rad*(1.12f+.35f*Ros),r))*(.67f+.33f*Ros);
  metal=max(metal,h);float arc=.5f+.5f*cos(a+.67f);float v=sin(5.8f*r+b.w);
  light=max(light,h*(.24f+.76f*Ros)*arc*(.45f+.55f*v*v));
  rim=max(rim,(1-min(1.f,abs(r-rad*(.76f+.28f*ridge))/.045f))*envelope*arc);
 }
 float3 bg=mix(float3(.055f,.095f,.12f),float3(.13f,.19f,.21f),smoothstep(-1.f,1.f,uv.y));
 float3 dark=mix(float3(.012f,.022f,.03f),float3(.045f,.07f,.085f),metal);
 float3 shine=mix(float3(.33f,.72f,.79f),spectral(HUE+.1f,.17f),.24f);
 return bg*(1-metal*.93f)+dark*metal+shine*(light*.84f+rim*.61f)*(.5f+INTENSITY*.75f);
}
float3 ink(constant Params& U,float2 uv){
 float sway=.32f+.48f*TURBULENCE;
 float u=uv.x+.08f*(hash01(U.seed)-.5f),v=uv.y+.08f*(hash01(U.seed+1u)-.5f);
 for(int k=0;k<3;k++){
  float f=(2+1.5f*k)*(.75f+.5f*DENSITY),ox=u,oy=v;
  u=ox+sway/(k+1)*sin(oy*f+TIME*(.35f+.1f*k)+1.1f*k);
  v=oy+sway/(k+1)*cos(ox*f*.84f-TIME*.27f+2.3f*k);
 }
 float cloud=.46f*sin(u*3.6f+v*1.2f+TIME*.23f)+.34f*cos(v*4.4f-u*.9f)+.20f*sin(u*9.1f+v*4.2f-TIME*.13f);
 float f=cloud+.22f*sin(u*14.4f-v*10.8f),core=smoothstep(-.21f,.42f,f),edge=exp(-abs(f-.08f)*18);
 float3 paper=float3(.83f,.79f,.70f);
 float3 c1=mix(float3(.06f,.055f,.15f),spectral(.65f,HUE),.4f),c2=mix(float3(.34f,.08f,.14f),spectral(.16f,HUE),.35f);
 float dye=smoothstep(-.8f,.5f,sin(v*2.1f+u*.8f+TIME*.22f));
 float grain=.012f*sin(uv.x*137.1f+uv.y*233.7f+sin(uv.x*121.3f-uv.y*182.2f));
 return mix(paper,mix(c1,c2,dye),core*.96f)*(.9f+.1f*INTENSITY)+float3(grain)+float3(.13f,.08f,.03f)*edge*.48f;
}
float3 lens(constant Params& U,int i,float2 xy){
 float4 b=U.blobs[i];float2 d=xy-b.xy;float rad=dot(d,d)/(b.z*b.z*1.7f);
 float h=sqrt(max(0.f,1.f-min(1.f,rad)));
 float thickness=1.9f*h+.13f*sin(d.x*11+d.y*6+b.w+TIME*.31f)+.13f*sin(TIME*.28f+b.w);
 float3 film=spectral(thickness*.62f+hash01(U.seed+uint(i)*11u)*.73f,HUE);
 float2 p=d+b.z*float2(.42f,.52f);
 float spec=exp(-dot(p,p)/(b.z*b.z*.095f+.0001f));
 return mix(float3(.045f,.026f,.12f),film,.73f)+float3(.92f,.92f,.80f)*spec*.56f;
}
float3 liquidLight(constant Params& U,float2 uv){
 float field=0,second=0;int winner=0,runner=0,count=6+int(DENSITY*5);
 float2 xy=uv+float2(.17f*TURBULENCE*sin(uv.y*5+TIME*.32f),.13f*TURBULENCE*cos(uv.x*4-TIME*.27f));
 for(int i=0;i<count;i++){
  float4 b=U.blobs[i];float2 d=xy-b.xy;float q=dot(d,d)/(b.z*b.z+.001f),f=1/(1+q*q*1.1f);
  if(f>field){second=field;runner=winner;field=f;winner=i;}else if(f>second){second=f;runner=i;}
 }
 float blended=field+second*.32f,fill=smoothstep(.18f,.32f,blended);
 float rim=smoothstep(.16f,.24f,blended)-smoothstep(.30f,.42f,blended);
 float blend=smoothstep(.55f,1.f,second/max(field,.00001f))*.5f;
 float3 base=mix(lens(U,winner,xy),lens(U,runner,xy),blend);
 float pool=.5f+.5f*sin(2.7f*xy.x+3.2f*xy.y+TIME*.22f);
 float3 bg=mix(float3(.055f,.027f,.14f),float3(.33f,.07f,.26f),pool);
 return (mix(bg,base,fill*.92f)+spectral(.32f*blended+.18f,HUE)*rim*.57f)*(.78f+.31f*INTENSITY);
}
float3 endlessGates(constant Params& U,float2 uv){
 float3 color=float3(.012f,.011f,.038f);
 uv-=float2(.11f*sin(TIME*.28f),.085f*cos(TIME*.24f));
 for(int i=0;i<12;i++){
  float4 g=U.gates[i],p=U.gateParams[i];if(p.z<=0)continue;float2 u=float2(uv.x*g.x-uv.y*g.y,uv.x*g.y+uv.y*g.x);
  float2 q=abs(u)-g.zw,rq=q+p.x;float2 v=max(float2(0.f),rq);
  float edge=abs(length(v)+min(0.f,max(rq.x,rq.y))-p.x);
  float a=1+(22+34*p.y)*edge,b=1+(4+9*p.y)*edge;
  color+=U.gateColours[i].xyz*(.73f/(a*a)+.14f/(b*b))*p.z*(.5f+.75f*INTENSITY);
 }
 return color;
}

kernel void liquidSourcesMain(texture2d<float,access::write> dst [[texture(0)]],
                             constant Params& U [[buffer(0)]],
                             uint3 id [[thread_position_in_grid]]){
 if(id.x>=U.width||id.y>=U.height)return;
 float2 uv=(2.f*(float2(id.xy)+.5f)-float2(U.width,U.height))/float(U.height)*(.76f+.48f*SCALE);
 float3 col=float3(0.f);
 if(U.mode==0)col=ferro(U,uv);
 else if(U.mode==1)col=ink(U,uv);
 else if(U.mode==2)col=liquidLight(U,uv);
 else if(U.mode==4)col=endlessGates(U,uv);
 dst.write(float4(clamp(col,0.f,1.f),1.f),id.xy);
}
