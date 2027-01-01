// Experimental source-only MSL counterpart of rsmps_experimental.hlsl.
// Not in frozen shaderpack, no live admission. RSMPS MIT attribution: ../core/rsmps_LICENSE.txt.
// Requires native Metal compiler/runtime validation (not available in this environment).
#include <metal_stdlib>
using namespace metal;
struct Params {
 uint kind,width,height,frame;
 uint srcW,srcH,auxW,auxH;
 int i0,i1,i2,i3;
 float amt,pA,pB,pC;
 float pD,f0,f1,f2;
 float f3,f4,f5,f6;
 float f7,f8,f9,f10;
 float f11,f12,f13,f14;
 uint4 lut[48];
 float4 tab[64];
};
#define SRC texture2d<float,access::sample>
#define DST texture2d<float,access::write>
static float4 pxAt(SRC src,sampler sm,int2 p,uint w,uint h){
 (void)w;(void)h;return src.sample(sm,(float2(p)+.5f)/float2(src.get_width(),src.get_height()),level(0.f));
}
static uint4 bytesAt(SRC src,sampler sm,int2 p,uint w,uint h){
 return uint4(clamp(pxAt(src,sm,p,w,h),0.f,1.f)*255.f+.5f);
}
static uint4 madd(uint4 a,uint4 b){
 uint lo=a.y+b.y;return uint4(a.x+b.x,lo,a.z+b.z+uint(lo<a.y),0);
}
static uint4 msub(uint4 a,uint4 b){return uint4(a.x-b.x,a.y-b.y,a.z-b.z-uint(a.y<b.y),0);}
static uint4 getSat(threadgroup uint4* sat,int x,int y,int pitch){
 if(x<0||y<0)return uint4(0);return sat[y*pitch+x];
}
static uint4 rectColor(threadgroup uint4* sat,int2 lo,int2 hi,int pitch){
 return (getSat(sat,hi.x,hi.y,pitch)-getSat(sat,lo.x-1,hi.y,pitch))-
 (getSat(sat,hi.x,lo.y-1,pitch)-getSat(sat,lo.x-1,lo.y-1,pitch));
}
static uint4 rectMoment(threadgroup uint4* sat,int2 lo,int2 hi,int pitch){
 return msub(msub(getSat(sat,hi.x,hi.y,pitch),getSat(sat,lo.x-1,hi.y,pitch)),
 msub(getSat(sat,hi.x,lo.y-1,pitch),getSat(sat,lo.x-1,lo.y-1,pitch)));
}
static void rectBounds(int2 c,int r,int q,thread int2& lo,thread int2& hi){
 const int2 shift=int2((q&1)!=0?r:-r,(q&2)!=0?r:-r);lo=min(c,c+shift);hi=max(c,c+shift);
}
// Bind one sampled texture+sampler, one write texture and one uniform buffer.
// Workgroup 8x8; groups dispatch calculated from 8- or 4-pixel output tile.
kernel void rsmpsKuwaharaMain(SRC src [[texture(0)]],sampler sm [[sampler(0)]],
 DST dst [[texture(1)]],constant Params& p [[buffer(0)]],
 uint2 gid [[threadgroup_position_in_grid]],uint lane [[thread_index_in_threadgroup]]){
 threadgroup uint4 sat[1296];
 const int r=clamp(p.i0,0,16),tile=r<=12?8:4,pitch=tile+2*r,total=pitch*pitch;
 const int2 origin=int2(gid)*tile,off=int2(int(lane)%tile,int(lane)/tile),xy=origin+off,c=off+r;
 const bool active=lane<uint(tile*tile)&&xy.x<int(p.width)&&xy.y<int(p.height);
 for(uint j=lane;j<uint(total);j+=64){
  int2 ij=int2(int(j)%pitch,int(j)/pitch);
  const uint4 x=bytesAt(src,sm,clamp(origin+ij-r,int2(0),int2(p.width-1,p.height-1)),p.srcW,p.srcH);
  sat[j]=uint4(x.rgb*x.a,x.a);
 }
 threadgroup_barrier(mem_flags::mem_threadgroup);
 if(lane<uint(pitch)){
  uint4 run=0;int y=int(lane);
  for(int x=0;x<pitch;x++){run+=sat[y*pitch+x];sat[y*pitch+x]=run;}
 }
 threadgroup_barrier(mem_flags::mem_threadgroup);
 if(lane<uint(pitch)){
  uint4 run=0;int x=int(lane);
  for(int y=0;y<pitch;y++){run+=sat[y*pitch+x];sat[y*pitch+x]=run;}
 }
 threadgroup_barrier(mem_flags::mem_threadgroup);
 uint4 sums[4];
 for(int q=0;q<4;q++){sums[q]=0;if(active){int2 lo,hi;rectBounds(c,r,q,lo,hi);sums[q]=rectColor(sat,lo,hi,pitch);}}
 threadgroup_barrier(mem_flags::mem_threadgroup);
 for(uint j=lane;j<uint(total);j+=64){
  int2 ij=int2(int(j)%pitch,int(j)/pitch);
  const uint4 x=bytesAt(src,sm,clamp(origin+ij-r,int2(0),int2(p.width-1,p.height-1)),p.srcW,p.srcH);
  const uint l=(54*x.r+183*x.g+19*x.b+128)>>8;
  sat[j]=uint4(x.a*l,x.a*l*l,0,0);
 }
 threadgroup_barrier(mem_flags::mem_threadgroup);
 if(lane<uint(pitch)){
  uint4 run=0;int y=int(lane);
  for(int x=0;x<pitch;x++){run=madd(run,sat[y*pitch+x]);sat[y*pitch+x]=run;}
 }
 threadgroup_barrier(mem_flags::mem_threadgroup);
 if(lane<uint(pitch)){
  uint4 run=0;int x=int(lane);
  for(int y=0;y<pitch;y++){run=madd(run,sat[y*pitch+x]);sat[y*pitch+x]=run;}
 }
 threadgroup_barrier(mem_flags::mem_threadgroup);
 if(!active)return;
 const uint4 center=bytesAt(src,sm,xy,p.srcW,p.srcH);
 if(r==0||p.amt<=0.f||center.a==0){dst.write(float4(center)/255.f,uint2(xy));return;}
 float vars[4];float best=1e30f;
 for(int q=0;q<4;q++){
  int2 lo,hi;rectBounds(c,r,q,lo,hi);const uint4 m=rectMoment(sat,lo,hi,pitch);
  const float a=float(sums[q].a),mean=float(m.x)/max(a,1.f);
  const float l2=(float(m.y)+4294967296.f*float(m.z))/max(a,1.f);
  vars[q]=a>0.f?max(0.f,l2-mean*mean):1e30f;best=min(best,vars[q]);
 }
 float totalWt=0.f;float3 rgb=0.f;
 for(int q=0;q<4;q++)if(sums[q].a>0&&vars[q]<=best+1.f){
  const float wt=max(0.f,1.f-(vars[q]-best));totalWt+=wt;rgb+=wt*float3(sums[q].rgb)/float(sums[q].a);
 }
 const float3 col=totalWt>0.f?floor(clamp(float3(center.rgb)+p.amt*(rgb/totalWt-float3(center.rgb)),0.f,255.f)+.5f):float3(center.rgb);
 dst.write(float4(col,float(center.a))/255.f,uint2(xy));
}
kernel void rsmpsAlphaReduceMain(SRC src [[texture(0)]],sampler sm [[sampler(0)]],
 DST dst [[texture(1)]],constant Params& p [[buffer(0)]],uint2 id [[thread_position_in_grid]]){
 if(id.x>=p.width||id.y>=p.height)return;
 const uint2 base=id*16;float a=1.f;
 for(uint y=0;y<16;y++)for(uint x=0;x<16;x++){
  const uint2 q=base+uint2(x,y);
  if(q.x<p.srcW&&q.y<p.srcH)a=min(a,pxAt(src,sm,int2(q),p.srcW,p.srcH).a);
 }
 dst.write(float4(a),id);
}
static float4 pm(float4 x){return float4(x.rgb*x.a,x.a);}
static float4 straight8(float4 x){
 const float a=clamp(x.a,0.f,1.f);if(floor(a*255.f+.5f)<=0.f)return float4(0.f);
 return floor(clamp(float4(x.rgb/a,a),0.f,1.f)*255.f+.5f)/255.f;
}
static float4 samplePM(SRC src,sampler sm,constant Params& p,float2 xy){
 const float2 q=clamp(xy-.5f,0.f,float2(p.srcW-1,p.srcH-1));const int2 a=int2(q),b=min(a+1,int2(p.srcW-1,p.srcH-1));
 const float2 d=q-float2(a);
 return mix(mix(pm(pxAt(src,sm,a,p.srcW,p.srcH)),pm(pxAt(src,sm,int2(b.x,a.y),p.srcW,p.srcH)),d.x),
            mix(pm(pxAt(src,sm,int2(a.x,b.y),p.srcW,p.srcH)),pm(pxAt(src,sm,b,p.srcW,p.srcH)),d.x),d.y);
}
#define TWO_ARGS SRC src [[texture(0)]],sampler sm [[sampler(0)]],SRC aux [[texture(1)]],sampler am [[sampler(1)]],DST dst [[texture(2)]],constant Params& p [[buffer(0)]],uint2 id [[thread_position_in_grid]]
kernel void rsmpsDrosteMain(TWO_ARGS){
 if(id.x>=p.width||id.y>=p.height)return;
 float4 acc=0.f;
 if(p.i3!=0)acc=pxAt(aux,am,int2(id),p.auxW,p.auxH);
 else if(p.i0==1||(p.i0==2&&pxAt(aux,am,int2(0),p.auxW,p.auxH).a>=1.f))acc=pxAt(src,sm,int2(id),p.srcW,p.srcH);
 const float2 delta=float2(id)+.5f-float2(p.f0,p.f1);
 for(int k=0;k<p.i1&&k<12;k++){
  const float4 l=p.tab[p.i2+k];
  const float2 uv=float2(p.f0,p.f1)+float2(l.y*delta.x+l.z*delta.y,-l.z*delta.x+l.y*delta.y);
  const float cov=clamp(.5f+l.x*min(uv.x,float(p.srcW)-uv.x),0.f,1.f)*clamp(.5f+l.x*min(uv.y,float(p.srcH)-uv.y),0.f,1.f)*l.w;
  if(cov<=0.f)continue;
  const float4 lay=samplePM(src,sm,p,uv)*cov;
  acc=straight8(lay+pm(acc)*(1.f-lay.a));
 }
 dst.write(acc,id);
}
kernel void rsmpsDrosteMixMain(TWO_ARGS){
 if(id.x>=p.width||id.y>=p.height)return;
 const float4 a=pxAt(src,sm,int2(id),p.srcW,p.srcH),b=pxAt(aux,am,int2(id),p.auxW,p.auxH);
 dst.write(p.amt<=0.f?a:p.amt>=1.f?b:straight8(mix(pm(a),pm(b),p.amt)),id);
}
