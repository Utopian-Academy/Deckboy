#include "../native/core/cue_effects.hpp"
#include <iostream>
using namespace deckboy::effects;
using namespace deckboy::experimental::musical;
void ck(bool b,const char* s){if(!b){std::cerr<<"FAIL "<<s<<"\n";std::exit(1);}}
int main(){
  RouteConfig c;ck(validRoute(c)&&routeDepths[c.depth]==45,"default route settings");
  for(unsigned t=0;t<4;t++)for(unsigned s=0;s<4;s++)for(unsigned d=0;d<5;d++)for(unsigned a=0;a<4;a++)for(unsigned r=0;r<4;r++){
    RouteConfig v{static_cast<RouteTarget>(t),static_cast<RouteSource>(s),d,a,r};ck(unpackRoute(packRoute(v))==v,"complete bounded config roundtrip");
  }
  c.attack=2;c.release=3;const float rise=shapeRoute(0,1,20,c),fall=shapeRoute(1,0,20,c);
  ck(rise>0&&rise<.4f&&fall>.9f&&fall<1,"distinct smooth attack release");
  ck(shapeRoute(rise,1,20,c)>rise&&shapeRoute(fall,0,20,c)<fall,"monotonic smoothing");
  ck(routeValue(.3f,0,c)==.3f&&routeValue(.3f,1,c)>.3f&&routeValue(.3f,1,c)<1,"depth and neutral");
  Frame f;f.bass=.2f;f.beat=.4f;f.mid=.6f;f.treble=.8f;
  ck(routeRaw(f,RouteSource::Bass)==.2f&&routeRaw(f,RouteSource::KickOnset)==.4f&&routeSignal(RouteSource::KickOnset)==Signal::Beat&&routeRaw(f,RouteSource::Mids)==.6f&&routeRaw(f,RouteSource::Highs)==.8f,"signal disambiguation");
  Runtime rt;constexpr Source src{Feed::Live,44,48000};rt.setChladniSessionEnabled(true);
  c={};ck(rt.setRouteConfig(c),"route configure");
  CueEffect fx;fx.kind=CueEffectKind::Chladni;fx.amount=.7f;fx.paramA=.25f;fx.paramB=.7f;fx.paramC=.5f;fx.paramD=.15f;
  std::vector<CueEffect> in{fx},out;
  ck(modulateCueEffectStack(in,0,0,out,0,true),"demand exact live resolver");rt.selectChladni(1,src);
  ck(rt.wanted(Feed::Live),"source selected");
  std::array<int16_t,512> pcm{};std::uint64_t now=2;
  auto tone=[&](double hz){
    for(unsigned j=0;j<48;++j){
      for(unsigned k=0;k<256;++k)pcm[k*2]=pcm[k*2+1]=static_cast<int16_t>(21000*std::sin((j*256+k)*2*3.14159265358979*hz/48000));
      rt.push(src.feed,src.identity,pcm.data(),256,now);std::this_thread::sleep_for(std::chrono::milliseconds(2));rt.poll(now);now+=5;
    }
  };
  tone(80);ck(rt.freshSignal(now)&&routePreview()>.05f,"real bass PCM");
  constexpr CueEffectKind kinds[]{CueEffectKind::Chladni,CueEffectKind::Vignette,CueEffectKind::Ripple,CueEffectKind::Solarise};
  for(unsigned t=0;t<4;++t){
    c.target=static_cast<RouteTarget>(t);ck(rt.setRouteConfig(c),"configure target");rt.poll(now++);
    in[0]=fx;in[0].kind=kinds[t];in[0].amount=.45f;in[0].paramA=.4f;
    ck(modulateCueEffectStack(in,0,0,out,0,true),"eligible target");auto v=experimentalMusicalBaseLive(in);
    ck(v&&(*v)[1]>(*v)[0],"actual base/live display");
    ck((t==0?out[0].paramD:out[0].amount)==(*v)[1],"UI same native resolved parameter");
    ck(in[0].amount==.45f&&in[0].paramD==.15f,"stored cue immutable");
    CueEffectContext ctx;ctx.width=64;ctx.height=48;std::vector<uint8_t>a(64*48*4),b;
    for(size_t i=0;i<a.size();i++)a[i]=static_cast<uint8_t>(i*39+11);
    b=a;
    applyCueEffectStack(a,in,ctx);applyCueEffectStack(b,out,ctx);
    ck(a!=b,"native rendered target pixels changed");
    in[0].lfo[t==0?3:4].on=true;ck(experimentalMusicalSlot(in[0],c)<0,"manual LFO priority");
    in[0].lfo[t==0?3:4].on=false;in[0].amount=0;ck(experimentalMusicalSlot(in[0],c)<0,"zero amount not armed");
    in[0].amount=.45f;in[0].bypassed=true;ck(experimentalMusicalSlot(in[0],c)<0,"bypass");
    in[0].bypassed=false;ck(!modulateCueEffectStack(in,0,0,out),"offline unaffected");
  }
  c.source=RouteSource::Mids;ck(rt.setRouteConfig(c)&&routePreview()==0,"source choice clears envelope");tone(1200);ck(routePreview()>.02f,"real mids PCM");
  c.source=RouteSource::Highs;ck(rt.setRouteConfig(c)&&routePreview()==0,"source choice clears envelope");tone(6500);ck(routePreview()>.02f,"real highs PCM");
  // Real coherent low-band attack sequence, not an alleged instrument separator.
  c.source=RouteSource::KickOnset;ck(rt.setRouteConfig(c),"kick route");float kickMax=0;
  for(unsigned j=0;j<600;++j){
    for(unsigned k=0;k<256;++k){
      const double time=double(j*256+k)/48000.;const double t=std::fmod(time,.48);
      const double e=t<.14?std::exp(-t*22.):0.;
      const double phase=2*3.14159265358979*(45*t+12*(1-std::exp(-t/.027)));
      pcm[k*2]=pcm[k*2+1]=static_cast<std::int16_t>(23000*e*std::sin(phase));
    }
    rt.push(src.feed,src.identity,pcm.data(),256,now);std::this_thread::sleep_for(std::chrono::milliseconds(2));rt.poll(now);now+=5;
    kickMax=std::max(kickMax,routePreview());
  }
  ck(kickMax>.05f,"actual low-onset PCM route");
  rt.poll(now+300);ck(routePreview()==0&&!rt.freshSignal(now+300),"stale fail-neutral");
  rt.setChladniSessionEnabled(false);ck(routePreview()==0&&!rt.wanted(Feed::Live),"disabled no worker");
  std::cout<<"PASS 1280 packed settings; source mapper; smoothing; real bass/mids/highs/low-onset PCM; four native effect parameters/pixels; base-live, manual/stale/off/offline\n";
}
