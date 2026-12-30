// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/tape_physical_gpu.hpp"
#include <iostream>
#include <random>
#include <cstdlib>
#include <cstring>
namespace tp=deckboy::tape_physical;
namespace tg=deckboy::tape_physical::gpu;
unsigned checks=0;
void ck(bool b,const char* why){++checks;if(!b){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
tp::Axis shaderAxis(unsigned x,unsigned s,unsigned d){
 int den=int(2*d),n=std::clamp(int((2*x+1)*s)-int(d),0,int(s-1)*den);
 int a=n/den,f=((n-a*den)*256+den/2)/den;return {a,std::min(a+1,int(s)-1),f};
}
std::vector<std::uint8_t> oracle(const std::vector<std::uint8_t>& original,int w,int h,const tg::Request& req){
 auto plan=tg::makePlan(w,h,req,true);ck(plan.admitted,"oracle admitted");
 const auto s=plan.work;std::vector<tp::Signal> down(std::size_t(s.w)*s.h);
 std::vector<std::uint8_t> processed(std::size_t(s.w)*s.h*4);
 // RGBA8 texture quantization is explicit; shader float arithmetic itself is
 // not executed by this host witness. Native device parity remains separate.
 for(int y=0;y<s.h;++y)for(int x=0;x<s.w;++x){
  unsigned sum[3]{};
  for(int j=0;j<2;++j)for(int k=0;k<2;++k){
   int sx=int(std::uint64_t(4*x+2*k+1)*w/(4*s.w)),sy=int(std::uint64_t(4*y+2*j+1)*h/(4*s.h));
   const auto* a=original.data()+(std::size_t(sy)*w+sx)*4;for(int c=0;c<3;++c)sum[c]+=a[c];
  }
  down[std::size_t(y)*s.w+x]=tp::encode({((sum[0]+2)/4)/255.f,((sum[1]+2)/4)/255.f,((sum[2]+2)/4)/255.f});
 }
 const tp::SignalPicture image{down.data(),s.w,s.h};auto fp=tp::plan(req.settings,req.time);
 for(unsigned j=1;j+1<plan.count;++j){
  auto& q=plan.passes[j].params;
  ck(plan.passes[j].stage==tg::Stage::Model,"model stage");
  for(int row=0;row<q.i1;++row){
   const float* a=q.tab+12*row;tp::RowPlan rp;
   rp.shift=a[0];rp.phaseCos=a[1];rp.phaseSin=a[2];rp.tracking=a[3];rp.noise=a[4];
   rp.dropoutStart=a[5];rp.dropoutEnd=a[6];rp.dropoutStrength=a[7];rp.line=unsigned(a[8]);rp.field=q.frame;
   int y=q.i0+row;
   for(int x=0;x<s.w;++x){auto rgb=tp::pixel(image,x,y,fp,rp);auto* o=processed.data()+(std::size_t(y)*s.w+x)*4;o[0]=tp::byte(rgb.r);o[1]=tp::byte(rgb.g);o[2]=tp::byte(rgb.b);o[3]=255;}
  }
 }
 auto out=original;auto q=plan.passes[plan.count-1].params;
 for(int y=0;y<h;++y){auto ay=shaderAxis(y,s.h,h);for(int x=0;x<w;++x){
  auto ax=shaderAxis(x,s.w,w);auto* o=out.data()+(std::size_t(y)*w+x)*4;if(o[3]==0)continue;
  auto* p00=processed.data()+(std::size_t(ay.a)*s.w+ax.a)*4;auto* p01=processed.data()+(std::size_t(ay.a)*s.w+ax.b)*4;
  auto* p10=processed.data()+(std::size_t(ay.b)*s.w+ax.a)*4;auto* p11=processed.data()+(std::size_t(ay.b)*s.w+ax.b)*4;
  for(int c=0;c<3;++c){int t=p00[c]*(256-ax.f)+p01[c]*ax.f,b=p10[c]*(256-ax.f)+p11[c]*ax.f;
   int v=q.i1?(((t+128)/256*(256-ay.f)+(b+128)/256*ay.f+128)/256):((t*(256-ay.f)+b*ay.f+32768)>>16);
   o[c]=std::uint8_t((o[c]*(256-q.i0)+v*q.i0+128)>>8);
  }
 }}
 return out;
}
int main(){
 tg::Request req;req.active=true;req.amount=.91;req.time=2.25;req.settings={.9,.5,.8,.6,.5,.5,2,1};
 ck(!tg::makePlan(1920,1080,req,false).admitted,"unavailable dry");
 ck(!tg::makePlan(0,1080,req,true).admitted,"invalid dry");
 auto dry=req;dry.amount=0;ck(!tg::makePlan(1920,1080,dry,true).admitted,"zero dry");
 dry.amount=std::numeric_limits<double>::quiet_NaN();ck(!tg::makePlan(1920,1080,dry,true).admitted,"NaN mix fail closed");
 ck(!tg::makePlan(8193,1,req,true).admitted,"output cap");
 ck(tg::canReserve(0,0,640*480*8)&&!tg::canReserve(tg::ScratchBudget,0,1)&&tg::canReserve(tg::ScratchBudget,100,100),"global compact budget");
 for(auto size:std::array<tp::Size,8>{{{1,1},{2,3},{640,480},{1920,1080},{3840,2160},{8192,8192},{1080,1920},{511,479}}}){
  const auto p=tg::makePlan(size.w,size.h,req,true);ck(p.admitted&&p.count<=26&&p.work.w<=640&&p.work.h<=480,"bounded pass plan");
  ck(p.passes[0].stage==tg::Stage::Down&&p.passes[p.count-1].stage==tg::Stage::Mix,"ordered down and mix");
  unsigned n=0;auto fp=tp::plan(req.settings,req.time);
  for(unsigned j=1;j+1<p.count;++j){
   const auto& pass=p.passes[j];const auto& q=pass.params;ck(q.i0==int(n)&&q.i1>0&&q.i1<=20,"disjoint complete row tiles");
   ck(pass.gy==(q.i1+7)/8&&pass.source!=pass.destination,"bounded disjoint dispatch");
   for(int k=0;k<q.i1;++k){
    auto r=tp::rowPlan(fp,(q.i0+k+.5f)/p.work.h);const float* t=q.tab+k*12;
    ck(t[0]==r.shift&&t[1]==r.phaseCos&&t[2]==r.phaseSin&&t[3]==r.tracking&&t[4]==r.noise&&t[5]==r.dropoutStart&&t[6]==r.dropoutEnd&&t[7]==r.dropoutStrength&&t[8]==float(r.line)&&q.frame==r.field,"exact host row data");
   }
   n+=q.i1;
  }
  ck(n==unsigned(p.work.h),"all rows covered");
 }
 unsigned axisDifferences=0;
 for(unsigned d:std::array<unsigned,9>{1,2,3,127,481,640,1920,3840,8192})
 for(unsigned s:std::array<unsigned,7>{1,2,3,63,127,479,640})
 for(unsigned x=0;x<d;++x){
  auto a=tp::axis(x,s,d),b=shaderAxis(x,s,d);ck(a.a==b.a&&a.b==b.b&&std::abs(a.f-b.f)<=1,"axis rational parity");
  axisDifferences+=a.f!=b.f;
 }
 std::mt19937 rng(123);
 auto rows=[](int h,int,auto f){f(0,h);};
 for(auto size:std::array<tp::Size,4>{{{192,108},{640,360},{1920,1080},{108,1920}}}){
  std::vector<std::uint8_t> source(std::size_t(size.w)*size.h*4);
  for(std::size_t i=0;i<source.size();i+=4){source[i]=std::uint8_t(rng());source[i+1]=std::uint8_t(rng());source[i+2]=std::uint8_t(rng());source[i+3]=std::uint8_t(rng());}
  auto cpu=source;tp::Scratch scratch;tp::apply(cpu,size.w,size.h,req.settings,req.time,req.amount,scratch,rows);
  auto gpu=oracle(source,size.w,size.h,req);unsigned max=0;double sum=0;
  for(std::size_t i=0;i<source.size();++i){unsigned d=unsigned(std::abs(int(cpu[i])-int(gpu[i])));max=std::max(max,d);sum+=d;if(i%4==3)ck(gpu[i]==source[i],"alpha exact");}
  ck(max<=4&&sum/source.size()<1,"RGBA8 shader-input oracle within 4 bytes");
  std::cout<<size.w<<"x"<<size.h<<" host shader-input max "<<max<<" mean "<<sum/source.size()<<"\n";
 }
 std::cout<<"PASS "<<checks<<" checks; axis rounding tie differences "<<axisDifferences<<" (at most one 1/256 step)\n";
}
