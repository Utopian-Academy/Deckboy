// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// Optical Laboratory: independent, deterministic CPU reference renderer.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>

namespace deckboy::optical {
constexpr double pi = 3.14159265358979323846;
// Short operator-facing choices: the serialized integer values stay stable.
inline const char* modeName(int mode) {
  switch (mode) {
    case 1: return "Two beams";
    case 2: return "Polarizer";
    default: return "Thin film";
  }
}
inline const char* motionName(int motion) {
  switch (motion) {
    case 1: return "reverse";
    case 2: return "ping-pong";
    default: return "forward";
  }
}
struct Settings {
  int mode = 0; // soap film, two-beam interference, birefringent polarizer
  int motion = 0; // forward, reverse, ping-pong
  unsigned seed = 1;
  double period = 12.0, density = 35.0, thickness = 550.0,
         wavelength = 540.0, angle = 90.0, brightness = 80.0;
};
inline double finiteClamp(double x, double lo, double hi, double fallback) {
  return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
}
inline Settings normalized(Settings s) {
  s.mode = std::clamp(s.mode, 0, 2); s.motion = std::clamp(s.motion, 0, 2);
  s.seed = std::min(s.seed, 65535u);
  s.period = finiteClamp(s.period, 1, 120, 12);
  s.density = finiteClamp(s.density, 0, 100, 35);
  s.thickness = finiteClamp(s.thickness, 0, 1500, 550);
  s.wavelength = finiteClamp(s.wavelength, 400, 700, 540);
  s.angle = finiteClamp(s.angle, 0, 180, 90);
  s.brightness = finiteClamp(s.brightness, 0, 100, 80);
  return s;
}
inline double phase(double seconds, const Settings& s) {
  if (!std::isfinite(seconds)) return 0.0;
  double p = std::fmod(seconds, s.period) / s.period;
  if (p < 0) p += 1;
  p = std::round(p * 1e9) / 1e9;
  if (p >= 1) p = 0;
  if (s.motion == 1) return p == 0 ? 0 : 1 - p;
  if (s.motion == 2) return 1 - std::abs(2 * p - 1);
  return p;
}
inline double film(double path, double lambda) {
  const double a = std::sin(pi * path / lambda); return a*a;
}
inline double interference(double path, double lambda) {
  const double a = std::cos(pi * path / lambda); return a*a;
}
inline double polarizer(double retardance, double lambda, double axis, double analyser) {
  const double a=std::cos(axis)*std::cos(analyser-axis);
  const double b=std::sin(axis)*std::sin(analyser-axis);
  const double c=std::cos(analyser);
  return std::clamp(c*c+4*a*b*film(retardance,lambda),0.0,1.0);
}
inline double seededAngle(unsigned seed) {
  std::uint32_t h=seed+0x9e3779b9u;
  h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
  return 2*pi*static_cast<double>(h)/4294967296.0;
}
inline std::pair<int,int> boundedRaster(int w,int h) {
  w=std::max(w,1); h=std::max(h,1);
  const double scale=std::min({1.0,480.0/std::max(w,h),
    std::sqrt(129600.0/(static_cast<double>(w)*h))});
  return {std::max(1,static_cast<int>(w*scale)),std::max(1,static_cast<int>(h*scale))};
}
// Broad representative RGB bands, not calibrated spectrometry or a CIE model.
using RGB = std::array<double,3>;
inline RGB spectralFilm(double path) {
  constexpr std::array<double,3> wave{620,535,460};
  RGB result{};
  for (unsigned i=0;i<3;++i)
    result[i]=(film(path,wave[i]-18)+2*film(path,wave[i])+film(path,wave[i]+18))/4;
  return result;
}
inline const auto& spectrumLut() {
  static const auto lut=[] {
    std::array<RGB,2049> result{};
    for (unsigned i=0;i<result.size();++i) result[i]=spectralFilm(i*8192.0/2048.0);
    return result;
  }();
  return lut;
}
inline RGB spectrum(double path) {
  const double index=std::clamp(std::abs(path)/4,0.0,2048.0);
  const auto lo=static_cast<unsigned>(index), hi=std::min(lo+1,2048u);
  const double f=index-lo; RGB c{};
  const auto& lut=spectrumLut();
  for(unsigned i=0;i<3;++i)c[i]=lut[lo][i]+(lut[hi][i]-lut[lo][i])*f;
  return c;
}
inline std::uint8_t encodeSrgb(double linear) {
  static const auto lut=[] {
    std::array<std::uint8_t,4097> result{};
    for(unsigned i=0;i<result.size();++i){
      const double v=i/4096.0;
      result[i]=static_cast<std::uint8_t>(std::lround(255*(v<=0.0031308?12.92*v:1.055*std::pow(v,1/2.4)-0.055)));
    }
    return result;
  }();
  return lut[static_cast<unsigned>(std::lround(std::clamp(linear,0.0,1.0)*4096))];
}
struct Moment {
  Settings s;
  double a,b,analyser;
  RGB monochrome;
  explicit Moment(Settings settings,double seconds):s(normalized(settings)),
    a(2*pi*phase(seconds,s)+seededAngle(s.seed)),
    b(seededAngle(s.seed+7)),analyser(s.angle*pi/180) {
    constexpr RGB centers{620,535,460};
    for(unsigned k=0;k<3;++k) {
      const double d=(s.wavelength-centers[k])/36;
      monochrome[k]=std::exp(-0.5*d*d);
    }
  }
  std::array<std::uint8_t,4> pixel(int px,int py,int w,int h)const {
    const double m=std::min(w,h),x=(px+0.5-w*0.5)/m,y=(py+0.5-h*0.5)/m;
    const double f=3+0.12*s.density;
    const double bend=std::sin(f*x+b+0.7*std::sin(a))+std::cos(f*y+a);
    RGB c{};
    if(s.mode==0) {
      const double thickness=s.thickness*(0.95+0.35*std::tanh(2*y)+0.28*bend);
      const double incidence=1/std::sqrt(1+0.25*(x*x+y*y));
      c=spectrum(2*1.33*thickness*incidence);
    } else if(s.mode==1) {
      const double path=s.wavelength*(f*(x*std::cos(analyser)+y*std::sin(analyser))+0.25*bend+
          0.35*std::sin(a));
      const double v=interference(path,s.wavelength);
      for(unsigned k=0;k<3;++k)c[k]=v*monochrome[k];
    } else {
      const double path=s.thickness*(0.5+0.25*bend+0.3*(x*x+y*y));
      const double axis=0.5*bend+b;
      const double u=std::cos(axis)*std::cos(analyser-axis);
      const double v=std::sin(axis)*std::sin(analyser-axis);
      const double base=std::cos(analyser)*std::cos(analyser);
      c=spectrum(path);
      for(double& k:c)k=std::clamp(base+4*u*v*k,0.0,1.0);
    }
    return {encodeSrgb(c[0]*s.brightness/100),encodeSrgb(c[1]*s.brightness/100),
            encodeSrgb(c[2]*s.brightness/100),255};
  }
};
} // namespace deckboy::optical
