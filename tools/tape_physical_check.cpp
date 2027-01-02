// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/cue_effects.hpp"
#include <iostream>
#include <chrono>
#include <fstream>
#include <cstdlib>
using namespace deckboy::effects;
unsigned checks=0;
void ck(bool ok,const char* why){++checks;if(!ok){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
std::vector<std::uint8_t> picture(int w,int h){
 std::vector<std::uint8_t> p(std::size_t(w)*h*4);
 constexpr std::uint8_t colors[8][3]={{255,255,255},{240,240,0},{0,235,235},{0,230,0},{240,0,240},{245,0,0},{0,0,230},{12,12,12}};
 for(int y=0;y<h;++y)for(int x=0;x<w;++x){auto* q=p.data()+(std::size_t(y)*w+x)*4;
  for(int c=0;c<3;++c){auto v=colors[std::min(7,x*8/w)][c];if(y>=h/2&&y<3*h/4)v=std::uint8_t((x%8)<4?220:32);if(y>=3*h/4)v=std::uint8_t((x+y)%2?215:40);q[c]=v;}
  q[3]=(x<4&&y<4)?0:((x+y)%7?255:193);}
 return p;
}
std::uint64_t hash(const std::vector<std::uint8_t>& p){std::uint64_t v=1469598103934665603ull;for(auto c:p){v^=c;v*=1099511628211ull;}return v;}
void apply(std::vector<std::uint8_t>& p,int w,int h,CueEffect fx,double time,std::uint64_t frame){
 CueEffectContext ctx;ctx.width=w;ctx.height=h;ctx.seconds=time;ctx.frameIndex=frame;applyCueEffectStack(p,std::vector<CueEffect>{fx},ctx);
}
int main(int argc,char** argv){
 auto original=picture(192,108),old=original;
 CueEffect legacy;legacy.kind=CueEffectKind::Tape;applyCueEffectArrivalDefaults(legacy);legacy.amount=.87f;legacy.choiceA=2;legacy.choiceB=1;apply(old,192,108,legacy,1.3,71);
 std::cout<<"LEGACY "<<std::hex<<hash(old)<<std::dec<<"\n";
#ifndef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL
 (void)argc;(void)argv;return old==original?1:0;
#else
 namespace phys=deckboy::tape_physical;
 static_assert(static_cast<int>(CueEffectKind::TapePhysical)==66);
 ck(hash(old)==0x84bcb70724f8ce23ull,"exact upstream baseline Tape hash");
 ck(cueEffectFromToken("tape_physical")==CueEffectKind::TapePhysical,"new token");
 ck(cueEffectFromToken("none")==CueEffectKind::None&&cueEffectFromToken("tape")==CueEffectKind::Tape,"legacy tokens");
 ck(cueEffectKindAnimates(CueEffectKind::TapePhysical),"time-aware cue");
 CueEffect fx;fx.kind=CueEffectKind::TapePhysical;applyCueEffectArrivalDefaults(fx);
 for(int i=0;i<6;++i)ck(cueEffectParamLabelFor(fx,i)&&*cueEffectParamLabelFor(fx,i)&&cueEffectParamTipFor(fx,i)&&*cueEffectParamTipFor(fx,i),"six physical controls");
 ck(cueEffectChoiceOptions(fx.kind,0).size()==3&&cueEffectChoiceOptions(fx.kind,1).size()==2,"speed/standard options");
 auto dry=original;fx.amount=0;apply(dry,192,108,fx,3,72);ck(dry==original,"exact dry identity");
 fx.amount=1;fx.bypassed=true;apply(dry,192,108,fx,3,72);ck(dry==original,"exact bypass identity");fx.bypassed=false;
 auto a=original,b=original,c=original;
 apply(a,192,108,fx,2.25,54);apply(b,192,108,fx,2.25,324);apply(c,192,108,fx,2.28,55);
 ck(a!=original&&a==b&&a!=c,"absolute time independent of display FPS, animated");
 for(std::size_t i=0;i<a.size();i+=4){ck(a[i+3]==original[i+3],"preserves alpha");if(!a[i+3])ck(std::equal(a.begin()+i,a.begin()+i+4,original.begin()+i),"transparent pixels unchanged");}
 ck(phys::spacingGain(0)==1&&std::abs(phys::spacingGain(.1)-std::exp(-2*phys::pi*.1))<1e-6&&phys::spacingGain(.2)<phys::spacingGain(.1),"independent spacing attenuation");
 phys::Settings clean{};clean.oxide=0;clean.spacing=0;clean.timebase=0;clean.chroma=0;clean.tracking=0;clean.copies=0;
 auto p=phys::plan(clean,1.23);auto worn=clean;worn.spacing=1;worn.speed=2;worn.copies=1;
 auto p2=phys::plan(worn,1.23);ck(p2.lumaGain<p.lumaGain&&p2.chromaStep>p.chromaStep&&p2.noiseGain>p.noiseGain&&p2.chromaGain<p.chromaGain,"spacing/speed/copy physical response");
 auto phase=clean;phase.chroma=1;ck(phys::plan(phase,1.23).delay>p.delay,"independent chroma delay");
 auto pal=clean;pal.standard=1;auto pp=phys::plan(pal,1.23);ck(pp.lines==576&&pp.fieldRate==50&&p.lines==480&&p.fieldRate>59.9,"NTSC/PAL timing");
 unsigned drops0=0,drops1=0,drops2=0;
 for(unsigned f=0;f<120;++f){auto z=clean;z.oxide=.5;auto zz=clean;zz.oxide=1;auto q0=phys::plan(clean,f/59.94),q1=phys::plan(z,f/59.94),q2=phys::plan(zz,f/59.94);
  for(unsigned y=0;y<480;++y){float yn=(y+.5f)/480;const auto r0=phys::rowPlan(q0,yn),r1=phys::rowPlan(q1,yn),r2=phys::rowPlan(q2,yn);
   drops0+=r0.dropoutStrength>0;drops1+=r1.dropoutStrength>0;drops2+=r2.dropoutStrength>0;ck(std::isfinite(r2.shift)&&r2.dropoutStart>=0&&r2.dropoutEnd<=1,"bounded deterministic patch");}}
 ck(drops0==0&&drops1>0&&drops2>drops1,"oxide density increases");
 auto jitter=clean;jitter.timebase=1;jitter.tracking=.7;auto jp=phys::plan(jitter,2.5);const auto top=phys::rowPlan(jp,.1f),bottom=phys::rowPlan(jp,.99f);
 ck(top.head==0&&bottom.head>.5f&&std::abs(phys::rowPlan(jp,.44f).shift-phys::rowPlan(jp,.441f).shift)<.5f,"line coherence and head switch location");
 auto w=phys::workSize(3840,2160);ck(w.w==640&&w.h==360,"4K cap");auto v=phys::workSize(1080,1920);ck(v.w<=640&&v.h==480,"portrait cap");ck(phys::workSize(0,10).w==0,"invalid dimensions");
 auto gray=picture(320,180);for(int y=0;y<180;++y)for(int x=0;x<320;++x){auto* q=gray.data()+(y*320+x)*4;q[0]=q[1]=q[2]=(x&1)?220:30;q[3]=255;}
 CueEffect good=fx;good.paramA=good.paramB=good.paramC=good.paramD=good.paramE=good.paramF=0;CueEffect bad=good;bad.paramB=1;bad.choiceA=2;bad.paramF=1;
 auto g=gray,h=gray;apply(g,320,180,good,2,48);apply(h,320,180,bad,2,48);
 auto contrast=[](const auto& img){double s=0;for(int y=4;y<170;++y)for(int x=10;x<309;++x)s+=std::abs(int(img[(y*320+x)*4])-int(img[(y*320+x+1)*4]));return s;};
 ck(contrast(h)<contrast(g),"higher spacing/generation reduces actual luma contrast");
 auto invalid=fx;invalid.paramA=std::numeric_limits<float>::quiet_NaN();invalid.paramB=1;invalid.choiceA=99;invalid.choiceB=-3;auto hostile=original;apply(hostile,192,108,invalid,2.25,54);ck(hostile.size()==original.size(),"sanitized hostile choices");
 for(int width:{1920,3840}){int height=width*9/16;auto source=picture(width,height),im=source;
  auto begin=std::chrono::steady_clock::now();apply(im,width,height,fx,2.25,54);auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();ck(im!=source,"HD actual stack");
  std::array<double,5> warm{};for(unsigned i=0;i<warm.size();++i){im=source;begin=std::chrono::steady_clock::now();apply(im,width,height,fx,2.25+i/60.,54+i);warm[i]=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();}std::sort(warm.begin(),warm.end());
  std::cout<<width<<"x"<<height<<" first frame ms "<<ms<<" warm median "<<warm[2]<<" max "<<warm.back()<<"\n";}
 if(argc>1){int w0=640,h0=360;auto source=picture(w0,h0),effect=source;auto f=fx;f.paramA=.9f;f.paramB=.55f;f.paramC=.75f;f.paramD=.6f;f.paramE=.5f;f.paramF=.5f;f.choiceA=2;apply(effect,w0,h0,f,2.25,54);std::ofstream out(argv[1],std::ios::binary);out<<"P6\n"<<w0<<" "<<h0*2<<"\n255\n";for(const auto* im:{&source,&effect})for(std::size_t i=0;i<im->size();i+=4)out.write(reinterpret_cast<const char*>(im->data()+i),3);}
 std::cout<<"PASS "<<checks<<" assertions; dropout lines "<<drops0<<","<<drops1<<","<<drops2<<"\n";
#endif
}
