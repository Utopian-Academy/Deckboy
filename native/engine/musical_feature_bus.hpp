// SPDX-License-Identifier: MIT
// Adapted from Pulsrweb public/audio/filter-bank.js, level-mapper.js and
// src/looks/signals.js at 2d5383f525d6e61707d1af381d8dedc6151ac829.
// Copyright (c) 2026 1337raspberry; see THIRD_PARTY_PULSR_MIT.txt.
// Standalone experimental analyser. Worker-owned, NOT an audio callback API.
// No dependency on, or replacement for, Deckboy's FFT or modulation sources.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace deckboy::experimental::musical {
inline constexpr std::size_t bands = 64, channels = 2, spectra = bands * channels;
inline constexpr std::uint32_t featureRate = 240;
inline constexpr double pi = 3.1415926535897932384626433832795;

struct Frame {
  // Exclusive end sample in the caller's source clock, not wall/display time.
  std::uint64_t sampleEnd = 0;
  std::uint32_t sampleRate = 0;
  std::array<float, spectra> db{}, levels{};
  float level=0, bass=0, mid=0, treble=0, beat=0, hit=0, drop=0, energy=0;
  float centroid=.5f, width=0, silence=1, flux=0, sinceBeat=99;
  // Counts survive a display polling interval that skips pulses.
  std::uint64_t beats=0,hits=0,drops=0;
};
namespace detail {
inline double clamp01(double x) noexcept { return std::clamp(x,0.,1.); }
inline double share(double dt,double tau) noexcept { return 1.-std::exp(-dt/tau); }
inline double smooth(double a,double b,double x) noexcept {const double t=clamp01((x-a)/(b-a));return t*t*(3.-2.*t);}
inline double clean(float x) noexcept { return std::isfinite(x)?std::clamp(double(x),-8.,8.):0.; }
inline double power(float x) noexcept { return x>0?std::pow(10.,5.5*(std::pow(double(x),1./.6)-1.)):std::pow(10.,-5.5); }
struct Det {
  double floor, margin, refractory, cap, decay;
  double mean=0, spread=0, strictness=1, rate=0, last=0, lastThreshold=std::numeric_limits<double>::infinity();
  double armed=0,since=99,pulse=0;
  bool advance(double v,double dt,bool gate) noexcept {
    const double threshold=mean+margin*strictness*spread+floor;
    armed=(v>threshold&&last<=lastThreshold)?.05:std::max(0.,armed-dt);
    const bool fire=armed>0&&gate&&dt>0&&dt<=.1&&since>=refractory*strictness;
    pulse*=std::exp(-dt/decay);since=std::min(99.,since+dt);
    if(fire){pulse=std::max(pulse,.6+.4*clamp01((v-threshold)/(threshold-mean+.1)));since=0;armed=0;}
    const double a=share(dt,1.5);
    mean+=a*(v-mean);spread+=a*(std::abs(v-mean)-spread);
    if(dt>0)rate+=share(dt,2.)*((fire?1./dt:0.)-rate);
    strictness=std::clamp(strictness*std::exp(1.5*dt*(rate/cap-1.)),1.,3.);
    last=v;lastThreshold=threshold;return fire;
  }
};
}
class Bus {
  struct Coeff { double b=0,a1=0,a2=0; };
  struct State { double s1=0,s2=0,t1=0,t2=0,e=0; };
  std::array<Coeff,bands> coeff_{};
  std::array<State,spectra> state_{};
  std::array<double,bands> tilt_{};
  std::array<std::size_t,bands> group_{};
  std::array<unsigned,4> counts_{};
  double lb0_=0,lb1_=0,lb2_=0,la1_=0,la2_=0,peak_=-20;
  std::uint64_t expected_=0,lastFrame_=0,invalid_=0,discontinuities_=0;
  std::uint32_t rate_=0,phase_=0;
  bool enabled_=false;
  Frame latest_{};
  static constexpr double fp=3.1622776601683793319988935444327e-6;
  std::array<double,4> loud_{},loudest_{};
  std::array<std::array<double,bands>,16> history_{};
  std::array<double,16> at_{};
  std::size_t head_=0;
  double now_=0,quietFor_=1,activity_=0,busiest_=.35,change_=0;
  double bassEven_=fp,wholeEven_=fp,heardFor_=0,sinceDrop_=8,slotFor_=0;
  std::array<double,18> slots_{};
  std::size_t slot_=0;
  detail::Det beat_{3,2,.15,3,.15},hit_{.5,1.6,.08,8,.1};

  void clearAt(std::uint64_t first) noexcept {
    state_={};phase_=0;expected_=lastFrame_=first;peak_=-20;
    latest_={};latest_.sampleRate=rate_;latest_.sampleEnd=first;
    latest_.db.fill(-100.f);
    loud_.fill(-55);loudest_.fill(-37);for(auto& h:history_)h.fill(-50);
    at_.fill(-std::numeric_limits<double>::infinity());head_=0;now_=0;quietFor_=1;
    activity_=change_=0;busiest_=.35;bassEven_=wholeEven_=fp;heardFor_=0;sinceDrop_=8;
    slots_.fill(fp);slot_=0;slotFor_=0;beat_={3,2,.15,3,.15};hit_={.5,1.6,.08,8,.1};
  }
  void run(double l,double r) noexcept {
    for(std::size_t ch=0;ch<channels;++ch){
      const double v=ch?r:l;
      for(std::size_t k=0;k<bands;++k){
        const auto& c=coeff_[k];auto& s=state_[ch*bands+k];
        const double y=c.b*v+s.s1;
        s.s1=s.s2-c.a1*y;s.s2=-c.b*v-c.a2*y;
        const double p=y*y;s.e=lb0_*p+s.t1;
        s.t1=lb1_*p-la1_*s.e+s.t2;s.t2=lb2_*p-la2_*s.e;
      }
    }
  }
  void update(double dt) noexcept {
    // Frame boundary cleanup, never caller chunk boundary: chunk-invariant.
    std::array<double,spectra> tilted{};
    double frameMax=-90;
    for(std::size_t i=0;i<spectra;++i){
      auto& s=state_[i];
      if(!std::isfinite(s.s1+s.s2+s.t1+s.t2+s.e))s={};
      if(std::abs(s.s1)<1e-30&&std::abs(s.s2)<1e-30)s.s1=s.s2=0;
      if(std::abs(s.t1)<1e-30&&std::abs(s.t2)<1e-30)s.t1=s.t2=0;
      latest_.db[i]=float(10.*std::log10(std::max(s.e,1e-10)));
      double d=std::max(double(latest_.db[i]),-90.);
      if(d>-90)d=std::max(d+tilt_[i%bands],-90.);
      tilted[i]=d;frameMax=std::max(frameMax,d);
    }
    peak_=frameMax>peak_?frameMax:std::max({peak_-6.*dt,frameMax,-40.});
    const double ceiling=peak_+2.,floor=std::max(ceiling-55.,-90.);
    double top=0;
    for(std::size_t i=0;i<spectra;++i){
      const auto d=tilted[i];
      latest_.levels[i]=d<=floor?0.f:float(std::pow((std::min(d,ceiling)-floor)/(ceiling-floor),.6));
      top=std::max(top,double(latest_.levels[i]));
    }
    const bool quiet=top<.02;
    std::array<double,bands> db{},floored{},before{};
    std::array<double,4> sums{};
    double apart=0,together=0;
    for(std::size_t k=0;k<bands;++k){
      const double left=quiet?fp:detail::power(latest_.levels[k]);
      const double right=quiet?fp:detail::power(latest_.levels[bands+k]);
      const double p=(left+right)*.5;db[k]=10.*std::log10(p);
      sums[0]+=p;sums[group_[k]]+=p;
      apart+=std::abs(left-right);together+=left+right;
      floored[k]=std::max(db[k],-50.);
    }
    std::array<float,4> loudValue{};
    for(std::size_t g=0;g<4;++g){
      const double x=10.*std::log10(sums[g]/double(counts_[g]));
      loud_[g]+=detail::share(dt,x>loud_[g]?.01:.12)*(x-loud_[g]);
      const double f=g==0?-37.:std::max(-37.,loudest_[0]-12.);
      loudest_[g]=std::max({loud_[g],loudest_[g]-3.*dt,f});
      loudValue[g]=float(detail::clamp01(1.+(loud_[g]-loudest_[g])/18.));
    }
    latest_.level=loudValue[0];latest_.bass=loudValue[1];latest_.mid=loudValue[2];latest_.treble=loudValue[3];
    now_+=dt;
    // Interpolate the actual 25ms lag, including 44.1k's varying sample cuts.
    const double lag=now_-.025;int newer=-1;bool found=false;
    for(std::size_t i=1;i<=history_.size();++i){
      const auto j=(head_+history_.size()-i)%history_.size();
      if(!std::isfinite(at_[j]))break;
      if(at_[j]<=lag){
        const double later=newer<0?now_:at_[std::size_t(newer)];
        const double w=later>at_[j]?detail::clamp01((lag-at_[j])/(later-at_[j])):0.;
        for(std::size_t k=0;k<bands;++k){const double a=history_[j][k],b=newer<0?floored[k]:history_[std::size_t(newer)][k];before[k]=a+(b-a)*w;}
        found=true;break;
      }
      newer=int(j);
    }
    if(!found)before=newer<0?floored:history_[std::size_t(newer)];
    double riseAll=0,lowNow=0,lowThen=0;unsigned lifted=0;
    for(std::size_t k=0;k<bands;++k){
      const double then=std::max({before[k],before[k?k-1:0],before[std::min(k+1,bands-1)]});
      riseAll+=std::max(0.,floored[k]-then);
      if(group_[k]==1){
        lowNow+=std::pow(10.,floored[k]/10.);lowThen+=std::pow(10.,before[k]/10.);
        if(floored[k]-before[k]>=3)++lifted;
      }
    }
    riseAll/=double(bands);
    history_[head_]=floored;at_[head_]=now_;head_=(head_+1)%history_.size();
    const double riseLow=std::max(0.,10.*std::log10(lowNow/lowThen));
    const bool coherent=double(lifted)>=.3*counts_[1];
    if(beat_.advance(riseLow,dt,!quiet&&coherent&&latest_.bass>=.4f))++latest_.beats;
    if(hit_.advance(riseAll,dt,!quiet&&latest_.level>=.3f))++latest_.hits;
    latest_.beat=float(beat_.pulse);latest_.hit=float(hit_.pulse);latest_.sinceBeat=float(beat_.since);
    double weight=0,moment=0;
    for(std::size_t k=0;k<bands;++k){const double w=std::max(0.,db[k]+40.);weight+=w;moment+=double(k)*w;}
    if(weight>0)latest_.centroid=float(latest_.centroid+detail::share(dt,.3)*(moment/(weight*double(bands-1))-latest_.centroid));
    change_+=detail::share(dt,.25)*(riseAll-change_);latest_.flux=float(1.-std::exp(-change_/2.));
    quietFor_=quiet?std::min(99.,quietFor_+dt):0.;latest_.silence=float(detail::smooth(.3,1.,quietFor_));
    const double busy=.5*latest_.flux+.3*std::min(beat_.rate/2.,1.)+.2*latest_.level;
    activity_+=detail::share(dt,busy>activity_?2.:3.)*(busy-activity_);
    busiest_=quietFor_>=2?.35:std::max({activity_,busiest_-.01*dt,.35});
    latest_.energy=float(detail::clamp01(activity_/busiest_)*(1.-latest_.silence));
    heardFor_=quietFor_>=2?0.:std::min(99.,heardFor_+dt);
    bassEven_+=detail::share(dt,.08)*(sums[1]/counts_[1]-bassEven_);
    wholeEven_+=detail::share(dt,1.)*(sums[0]/counts_[0]-wholeEven_);
    slotFor_+=dt;
    if(slotFor_>=.25){slotFor_-=.25;slot_=(slot_+1)%slots_.size();slots_[slot_]=0;}
    slots_[slot_]=std::max(slots_[slot_],bassEven_);
    double most=fp;for(std::size_t i=2;i<slots_.size();++i)most=std::max(most,slots_[(slot_+slots_.size()-i)%slots_.size()]);
    sinceDrop_=std::min(99.,sinceDrop_+dt);latest_.drop=float(latest_.drop*std::exp(-dt/1.2));
    if(!quiet&&10.*std::log10(bassEven_/most)>3.&&bassEven_>wholeEven_&&heardFor_>=2.&&sinceDrop_>=8.){
      latest_.drop=1;sinceDrop_=0;++latest_.drops;
    }
    if(together>0)latest_.width=float(latest_.width+detail::share(dt,.5)*(apart/together-latest_.width));
  }
public:
  Bus() noexcept { clearAt(0); }
  // Owner explicitly opts in. Consumer snapshots belong to this worker only.
  // Never call start/process/latest cross-thread without an existing safe handoff.
  bool start(std::uint32_t rate,std::uint64_t first=0) noexcept {
    if(rate<8000||rate>192000){stop();return false;}
    rate_=rate;const double width=std::log2(16000./50.)/double(bands-1);
    counts_={unsigned(bands),0,0,0};
    for(std::size_t k=0;k<bands;++k){
      const double nominal=50.*std::pow(2.,double(k)*width);
      const double f=std::min(nominal,double(rate)*.45),w=2.*pi*f/rate;
      const double a=std::sin(w)*std::sinh((std::log(2.)*.5)*width*w/std::sin(w));
      coeff_[k]={a/(1.+a),-2.*std::cos(w)/(1.+a),(1.-a)/(1.+a)};
      tilt_[k]=std::log2(16000./50.)*(double(k)/double(bands-1)-.5);
      group_[k]=nominal<205?1:nominal<2050?2:3;++counts_[group_[k]];
    }
    const double w=2.*pi*20./rate,a=std::sin(w)/(2.*.707),den=1.+a;
    lb0_=(1.-std::cos(w))*.5/den;lb1_=2.*lb0_;lb2_=lb0_;la1_=-2.*std::cos(w)/den;la2_=(1.-a)/den;
    invalid_=discontinuities_=0;enabled_=true;clearAt(first);return true;
  }
  void stop() noexcept { enabled_=false;rate_=0;invalid_=discontinuities_=0;clearAt(0); }
  bool enabled() const noexcept { return enabled_; }
  const Frame& latest() const noexcept { return latest_; }
  std::uint64_t invalidSamples() const noexcept { return invalid_; }
  std::uint64_t discontinuities() const noexcept { return discontinuities_; }
  // Worker-only PCM. Caller supplies noninterleaved L/R; right==nullptr means mono.
  // callback receives each immutable-to-caller frame synchronously and must copy
  // it if retained. No allocation by Bus. A seek/gap resets filters/counters and
  // restarts phase; consumers distinguish epochs by discontinuities().
  template<class Emit> bool process(const float* left,const float* right,std::size_t n,std::uint64_t first,Emit&& emit) {
    if(!enabled_||(!left&&n)||n>std::numeric_limits<std::uint64_t>::max()-first)return false;
    if(!n)return true;
    if(first!=expected_){++discontinuities_;clearAt(first);}
    for(std::size_t i=0;i<n;++i){
      const float a=left[i],b=right?right[i]:a;
      invalid_+=std::uint64_t(!std::isfinite(a))+std::uint64_t(!std::isfinite(b));
      run(detail::clean(a),detail::clean(b));
      ++expected_;phase_+=featureRate;
      if(phase_>=rate_){phase_-=rate_;
        const double dt=double(expected_-lastFrame_)/rate_;lastFrame_=expected_;
        latest_.sampleEnd=expected_;update(dt);emit(static_cast<const Frame&>(latest_));
      }
    }
    return true;
  }
};
}
