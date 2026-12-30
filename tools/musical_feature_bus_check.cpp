#include "engine/musical_feature_bus.hpp"
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <fstream>
#include <iostream>
#include <limits>
#include <random>
#include <string>
using namespace deckboy::experimental::musical;
static unsigned checks=0;
static void require(bool b,const char* msg){++checks;if(!b){std::fprintf(stderr,"FAIL %s\n",msg);std::exit(1);}}
struct Pcm{std::vector<float> l,r;};
template<class Fn>static Pcm make(unsigned sr,double sec,Fn fn){Pcm a;const auto n=std::size_t(std::llround(sr*sec));a.l.resize(n);a.r.resize(n);for(std::size_t i=0;i<n;++i){auto v=fn(double(i)/sr);a.l[i]=float(v.first);a.r[i]=float(v.second);}return a;}
static std::pair<double,double> mono(double v){return {v,v};}
static double tone(double t,double hz,double amp=.3){return amp*std::sin(2*pi*hz*t);}
static double kick(double t){return .6*std::exp(-t/.12)*std::sin(2*pi*(45*t+4.2*(1-std::exp(-t/.04))));}
static double pad(double t){return .06*(std::sin(2*pi*220*t)+std::sin(2*pi*277.2*t+1)+std::sin(2*pi*329.6*t+2)+std::sin(2*pi*440*t+3));}
static auto analyze(const Pcm& p,unsigned sr,std::size_t block){Bus a;require(a.start(sr),"start");std::vector<Frame> out;out.reserve(p.l.size()*featureRate/sr+1);for(std::size_t i=0;i<p.l.size();i+=block){auto n=std::min(block,p.l.size()-i);require(a.process(p.l.data()+i,p.r.data()+i,n,i,[&](const Frame& x){out.push_back(x);}),"process");}require(out.size()==p.l.size()*featureRate/sr,"exact frame count");for(std::size_t i=0;i<out.size();++i)require(out[i].sampleEnd==((i+1)*sr+featureRate-1)/featureRate,"timestamp exact");return out;}
static double time(const Frame& f){return double(f.sampleEnd)/f.sampleRate;}
static bool equal(const Frame& a,const Frame& b){return a.sampleEnd==b.sampleEnd&&a.sampleRate==b.sampleRate&&a.db==b.db&&a.levels==b.levels&&a.level==b.level&&a.bass==b.bass&&a.mid==b.mid&&a.treble==b.treble&&a.beat==b.beat&&a.hit==b.hit&&a.drop==b.drop&&a.energy==b.energy&&a.centroid==b.centroid&&a.width==b.width&&a.silence==b.silence&&a.flux==b.flux&&a.sinceBeat==b.sinceBeat&&a.beats==b.beats&&a.hits==b.hits&&a.drops==b.drops;}
static const Frame& at(const std::vector<Frame>& v,double t){auto i=std::lower_bound(v.begin(),v.end(),t,[](const Frame& f,double tt){return time(f)<tt;});return i==v.end()?v.back():*i;}
template<class Fn>static double mean(const std::vector<Frame>& v,double a,double b,Fn fn){double sum=0;unsigned n=0;for(auto& f:v)if(time(f)>=a&&time(f)<b){sum+=double(fn(f));++n;}return sum/n;}
static void writeCompare(const Pcm& p,const std::vector<Frame>& frames){std::ofstream pcm("synthetic-reference.f32",std::ios::binary),trace("native-reference.tsv");for(std::size_t i=0;i<p.l.size();++i){pcm.write(reinterpret_cast<const char*>(&p.l[i]),4);pcm.write(reinterpret_cast<const char*>(&p.r[i]),4);}trace.precision(10);for(auto& f:frames){trace<<f.sampleEnd;for(float d:f.db)trace<<'\t'<<d;for(float d:f.levels)trace<<'\t'<<d;for(float d:{f.level,f.bass,f.mid,f.treble,f.beat,f.hit,f.centroid,f.flux,f.energy,f.drop,f.silence,f.width})trace<<'\t'<<d;trace<<'\t'<<f.beats<<'\n';}}
int main(){
 Bus disabled;unsigned emitted=0;float one=0;require(!disabled.enabled()&&!disabled.process(&one,nullptr,1,0,[&](auto&){++emitted;})&&emitted==0,"default off");require(disabled.latest().db[0]==-100.f&&disabled.latest().silence==1,"default snapshot is silent");require(!disabled.start(0)&&!disabled.start(384000),"unsupported rates rejected");
 for(unsigned sr:{8000u,44100u,48000u,96000u,192000u}){
  auto pcm=make(sr,.8,[](double t){return mono(tone(t,1000));});
  auto a=analyze(pcm,sr,pcm.l.size()),b=analyze(pcm,sr,127),c=analyze(pcm,sr,1);
  require(a.size()==b.size()&&a.size()==c.size(),"chunk count");for(std::size_t i=0;i<a.size();++i)require(equal(a[i],b[i])&&equal(a[i],c[i]),"chunk invariant exact frame fields");
  const auto& f=a.back();const auto k=std::size_t(std::max_element(f.db.begin(),f.db.begin()+bands)-f.db.begin());const double actual=50*std::pow(320.,double(k)/63.);require(std::abs(std::log(actual/1000.))<.12,"tone frequency band");require(f.width<1e-6f,"mono width zero");for(auto& x:a)for(auto d:x.db)require(std::isfinite(d)&&d>=-100.01f,"dB finite floor");std::printf("PASS rate=%u %zu frames peak %.2fHz\n",sr,a.size(),actual);
 }
 constexpr unsigned sr=48000;
 auto steady=analyze(make(sr,5.,[](double t){return mono(tone(t,440));}),sr,257);
 require(at(steady,5.).beats==at(steady,1.).beats,"steady tone no settled false beats");
 require(mean(steady,1,5,[](auto& f){return f.hit;})<.05,"steady tone hit settles");require(mean(steady,1,5,[](auto& f){return f.flux;})<.05,"steady tone flux settles");require(mean(steady,1,5,[](auto& f){return f.level;})>.9,"steady level high");
 auto pulses=make(sr,8.,[](double t){return mono(kick(std::fmod(t,.5))+pad(t));});auto v=analyze(pulses,sr,333);const auto beats=at(v,8.).beats-at(v,2.0001).beats;std::printf("Kicks settled beats=%llu\n",(unsigned long long)beats);
 require(beats>=11&&beats<=13,"one beat each settled kick");
 for(double t:{3.,4.5,6.}){float mx=0;for(auto& f:v)if(time(f)>=t&&time(f)<t+.06)mx=std::max(mx,f.beat);require(mx>=.6f,"prompt kick pulse");require(at(v,t+.45).beat<.15f,"kick decays");}
 require(v.back().drops==0,"steady kick pattern no drop");
 // Display sampling never runs the detector or changes its counts. Its mean
 // feature values should remain close across plausible GUI refresh rates.
 for(unsigned fps:{30u,60u,144u}){double m=0;unsigned n=0;for(unsigned i=0;i<8*fps;++i){double t=double(i)/fps;if(t<2)continue;m+=at(v,t).energy;++n;}std::printf("display %u Hz energy mean %.5f count %llu\n",fps,m/n,(unsigned long long)at(v,8.).beats);}
 auto silence=analyze(make(sr,5,[](double t){return mono(t<2?kick(std::fmod(t,.5))+pad(t):0);}),sr,190);require(at(silence,4).silence>.999f&&at(silence,4).level<.02f&&at(silence,4).energy<.02f&&at(silence,4).hit<.02f&&at(silence,4).beat<.02f,"silence clears activity");
 auto panned=analyze(make(sr,3,[](double t){return std::pair<double,double>{tone(t,440),.05*tone(t,440)};}),sr,512);require(at(panned,3).width>.5f,"panning width");
 double prev=-1;for(double hz:{100.,1000.,8000.}){auto a=analyze(make(sr,2,[=](double t){return mono(tone(t,hz));}),sr,251);require(a.back().centroid>prev,"brightness ordered");if(hz==100)require(a.back().centroid<.25,"low centroid");if(hz==8000)require(a.back().centroid>.75,"high centroid");prev=a.back().centroid;}
 std::mt19937 noise(2);auto white=analyze(make(sr,8,[&](double){return mono(.2*(double(noise())/UINT32_MAX*2.-1.));}),sr,256);require(at(white,8).beats-at(white,2).beats<3,"steady noise not beats");
 std::mt19937 hnoise(5);double h1=0,h2=0;auto hats=analyze(make(sr,6,[&](double t){double s=double(hnoise())/UINT32_MAX*2.-1.;double h=s-2*h1+h2;h2=h1;h1=s;return mono(.15*std::exp(-std::fmod(t,.125)/.02)*h+pad(t));}),sr,256);
 std::printf("Hats settled beats %llu hits %llu flux %.3f\n",(unsigned long long)(at(hats,6).beats-at(hats,2).beats),(unsigned long long)(at(hats,6).hits-at(hats,2).hits),mean(hats,2,6,[](auto& f){return f.flux;}));
 require(at(hats,6).beats-at(hats,2).beats==0,"hats not bass beats");require(at(hats,6).hits-at(hats,2).hits>16,"hats accented hits");
 auto drop=analyze(make(sr,24,[](double t){double amp=t<12?.008:.25;return mono(tone(t,60,amp)+.5*pad(t));}),sr,251);
 std::printf("Drop count %llu first %llu\n",(unsigned long long)drop.back().drops,(unsigned long long)at(drop,11).drops);
 require(at(drop,11).drops==0&&drop.back().drops==1&&at(drop,12.25).drops==1,"one bass return drop");
 Bus recovery;require(recovery.start(sr,1000),"nonzero origin");auto clean=make(sr,1,[](double t){return mono(tone(t,440));});clean.l[10]=std::numeric_limits<float>::quiet_NaN();clean.r[20]=std::numeric_limits<float>::infinity();require(recovery.process(clean.l.data(),clean.r.data(),clean.l.size(),1000,[](const Frame&){}),"bad PCM handled");require(recovery.invalidSamples()==2&&std::isfinite(recovery.latest().level)&&recovery.latest().level>.9f,"NaN/Inf recover");
 require(recovery.process(clean.l.data(),clean.r.data(),clean.l.size(),900000,[](const Frame&){}),"seek accepted");require(recovery.discontinuities()==1&&recovery.latest().sampleEnd==900000+sr,"seek resets epoch/timestamp");require(recovery.process(nullptr,nullptr,0,123,[](const Frame&){}),"empty chunk no-op");require(recovery.discontinuities()==1&&recovery.latest().sampleEnd==900000+sr,"empty chunk preserves state");require(!recovery.process(clean.l.data(),clean.r.data(),2,UINT64_MAX,[](const Frame&){}),"invalid sample-range overflow rejected");recovery.stop();require(!recovery.enabled()&&recovery.latest().silence==1,"stop clears stale frame");
 writeCompare(pulses,v);
 for(unsigned rate:{48000u,96000u,192000u}){auto p=make(rate,2.,[](double t){return mono(tone(t,1200));});Bus b;b.start(rate);auto begin=std::chrono::steady_clock::now();b.process(p.l.data(),p.r.data(),p.l.size(),0,[](const Frame&){});double sec=std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count();std::printf("worker perf rate=%u audio2s wall %.4fs RT ratio %.3f sizeof Bus %zu\n",rate,sec,sec/2,sizeof(Bus));require(sec<2.,"worker faster than realtime host");}
 require(sizeof(Bus)<32768,"bounded state under32KiB");
 std::printf("PASS %u checks\n",checks);
}
