// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// Candidate source kernel (no runtime binding). Four independent per-pixel modes.
#if defined(__spirv__)
#define BINDING(slot,set) [[vk::binding(slot,set)]]
#define SPACE(n)
#define RGBA8 [[vk::image_format("rgba8")]]
#else
#define BINDING(slot,set)
#define RGBA8
#if defined(SDL_GPU_D3D12)
#define SPACE(n) , space##n
#else
#define SPACE(n)
#endif
#endif
RGBA8 BINDING(0,1) RWTexture2D<unorm float4> dst : register(u0 SPACE(1));
BINDING(0,2) cbuffer Params : register(b0 SPACE(2)) {
  uint mode; uint width; uint height; uint seed;
  float4 timeHueScaleIntensity;
  float4 densityTurbulence;
  float4 blobs[12];
  float4 gates[12];
  float4 gateParams[12];
  float4 gateColours[12];
};
#define TIME (timeHueScaleIntensity.x)
#define HUE (timeHueScaleIntensity.y)
#define SCALE (timeHueScaleIntensity.z)
#define INTENSITY (timeHueScaleIntensity.w)
#define DENSITY (densityTurbulence.x)
#define TURBULENCE (densityTurbulence.y)
float hash01(uint n){n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;n^=n>>16;return float(n>>8)*(1.0/16777216.0);}
float3 spectral(float a,float hue){float p=6.283185307179586*(a+hue);return .5+.5*cos(float3(p,p-2.0943951,p+2.0943951));}
float3 ferro(float2 uv){
 float metal=0,light=0,rim=0;int count=4+int(DENSITY*3);
 for(int i=0;i<count;i++){
  float4 b=blobs[i];float2 d=uv-b.xy*float2(.83,.84);float r=length(d)+1e-5;
  float a=atan2(d.y,d.x),spikes=7.0+float(i%4)*2;
  float ridge=.70+.30*cos(a*spikes+b.w+TIME*.45+TURBULENCE*sin(r*8+TIME*.31));
  float rad=b.z*(1.10+.25*SCALE);
  float envelope=1-smoothstep(rad*.63,rad*1.52,r);
  float z=max(0,ridge),Ros=z*z*z*z;
  float h=(1-smoothstep(rad*(.63+.45*Ros),rad*(1.12+.35*Ros),r))*(.67+.33*Ros);
  metal=max(metal,h);float arc=.5+.5*cos(a+.67);float v=sin(5.8*r+b.w);
  light=max(light,h*(.24+.76*Ros)*arc*(.45+.55*v*v));
  rim=max(rim,(1-min(1,abs(r-rad*(.76+.28*ridge))/.045))*envelope*arc);
 }
 float3 bg=lerp(float3(.055,.095,.12),float3(.13,.19,.21),smoothstep(-1,1,uv.y));
 float3 dark=lerp(float3(.012,.022,.03),float3(.045,.07,.085),metal);
 float3 shine=lerp(float3(.33,.72,.79),spectral(HUE+.1,.17),.24);
 return bg*(1-metal*.93)+dark*metal+shine*(light*.84+rim*.61)*(.5+INTENSITY*.75);
}
float3 ink(float2 uv){
 float sway=.32+.48*TURBULENCE;
 float u=uv.x+.08*(hash01(seed)-.5),v=uv.y+.08*(hash01(seed+1u)-.5);
 for(int k=0;k<3;k++){
  float f=(2+1.5*k)*(.75+.5*DENSITY),ox=u,oy=v;
  u=ox+sway/(k+1)*sin(oy*f+TIME*(.35+.1*k)+1.1*k);
  v=oy+sway/(k+1)*cos(ox*f*.84-TIME*.27+2.3*k);
 }
 float cloud=.46*sin(u*3.6+v*1.2+TIME*.23)+.34*cos(v*4.4-u*.9)+.20*sin(u*9.1+v*4.2-TIME*.13);
 float f=cloud+.22*sin(u*14.4-v*10.8),core=smoothstep(-.21,.42,f),edge=exp(-abs(f-.08)*18);
 float3 paper=float3(.83,.79,.70);
 float3 c1=lerp(float3(.06,.055,.15),spectral(.65,HUE),.4),c2=lerp(float3(.34,.08,.14),spectral(.16,HUE),.35);
 float dye=smoothstep(-.8,.5,sin(v*2.1+u*.8+TIME*.22));
 float grain=.012*sin(uv.x*137.1+uv.y*233.7+sin(uv.x*121.3-uv.y*182.2));
 return lerp(paper,lerp(c1,c2,dye),core*.96)*(.9+.1*INTENSITY)+grain.xxx+float3(.13,.08,.03)*edge*.48;
}
float3 lens(int i,float2 xy){
 float4 b=blobs[i];float2 d=xy-b.xy;float rad=dot(d,d)/(b.z*b.z*1.7);
 float h=sqrt(max(0,1-min(1,rad)));
 float thickness=1.9*h+.13*sin(d.x*11+d.y*6+b.w+TIME*.31)+.13*sin(TIME*.28+b.w);
 float3 film=spectral(thickness*.62+hash01(seed+uint(i)*11u)*.73,HUE);
 float2 p=d+b.z*float2(.42,.52);
 float spec=exp(-dot(p,p)/(b.z*b.z*.095+.0001));
 return lerp(float3(.045,.026,.12),film,.73)+float3(.92,.92,.80)*spec*.56;
}
float3 liquidLight(float2 uv){
 float field=0,second=0;int winner=0,runner=0,count=6+int(DENSITY*5);
 float2 xy=uv+float2(.17*TURBULENCE*sin(uv.y*5+TIME*.32),.13*TURBULENCE*cos(uv.x*4-TIME*.27));
 for(int i=0;i<count;i++){
  float4 b=blobs[i];float2 d=xy-b.xy;float q=dot(d,d)/(b.z*b.z+.001),f=1/(1+q*q*1.1);
  if(f>field){second=field;runner=winner;field=f;winner=i;}else if(f>second){second=f;runner=i;}
 }
 float blended=field+second*.32,fill=smoothstep(.18,.32,blended);
 float rim=smoothstep(.16,.24,blended)-smoothstep(.30,.42,blended);
 float blend=smoothstep(.55,1,second/max(field,.00001))*.5;
 float3 base=lerp(lens(winner,xy),lens(runner,xy),blend);
 float pool=.5+.5*sin(2.7*xy.x+3.2*xy.y+TIME*.22);
 float3 bg=lerp(float3(.055,.027,.14),float3(.33,.07,.26),pool);
 return (lerp(bg,base,fill*.92)+spectral(.32*blended+.18,HUE)*rim*.57)*(.78+.31*INTENSITY);
}
float3 endlessGates(float2 uv){
 float3 color=float3(.012,.011,.038);
 uv-=float2(.11*sin(TIME*.28),.085*cos(TIME*.24));
 for(int i=0;i<12;i++){
  float4 g=gates[i],p=gateParams[i];if(p.z<=0)continue;float2 u=float2(uv.x*g.x-uv.y*g.y,uv.x*g.y+uv.y*g.x);
  float2 q=abs(u)-g.zw,rq=q+p.x;float2 v=max(0,rq);
  float edge=abs(length(v)+min(0,max(rq.x,rq.y))-p.x);
  float a=1+(22+34*p.y)*edge,b=1+(4+9*p.y)*edge;
  color+=gateColours[i].xyz*(.73/(a*a)+.14/(b*b))*p.z*(.5+.75*INTENSITY);
 }
 return color;
}
[numthreads(8,8,1)]
void liquidSourcesMain(uint3 id:SV_DispatchThreadID){
 if(id.x>=width||id.y>=height)return;
 float2 uv=(2*(float2(id.xy)+.5)-float2(width,height))/float(height)*(.76+.48*SCALE);
 float3 col=float3(0,0,0);
 if(mode==0)col=ferro(uv);
 else if(mode==1)col=ink(uv);
 else if(mode==2)col=liquidLight(uv);
 else if(mode==4)col=endlessGates(uv);
 dst[id.xy]=float4(saturate(col),1);
}
