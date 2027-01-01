// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#include "core/matte_wipe.hpp"
#include <iostream>
#include <limits>
#include <vector>

namespace mw = deckboy::matte_wipe;
int main() {
  int checks = 0, failures = 0;
  auto expect = [&](bool ok, const char* label) {
    ++checks; failures += !ok;
    std::cout << (ok ? "ok    " : "FAIL  ") << label << '\n';
  };
  const auto nan = std::numeric_limits<double>::quiet_NaN();
  expect(!mw::makePlan(0,5,3,2,.5,0) && !mw::makePlan(7,5,0,2,.5,0) &&
         !mw::makePlan(7,5,16385,2,.5,0) && !mw::makePlan(7,16385,3,2,.5,0),
         "invalid raster, empty matte, over-budget dimensions refused");
  expect(!mw::makePlan(7,5,3,2,nan,0) && !mw::makePlan(7,5,3,2,.5,nan) &&
         !mw::makePlan(7,5,3,2,-.1,0) && !mw::makePlan(7,5,3,2,.5,.51),
         "nonfinite and out-of-domain progress/feather refused");
  expect(mw::key({0,0,0,255}) == 0 && mw::key({255,255,255,255}) == 65535 &&
         mw::key({255,255,255,0}) == 0 && mw::key({255,255,255,128}) == 32896,
         "black/white and straight transparency map to exact endpoints");
  expect(mw::key({255,0,0,255}) == 13933 && mw::key({0,255,0,255}) == 46871 &&
         mw::key({0,0,255,255}) == 4731, "display-code Rec.709 weighted primaries");
  bool complement = true;
  for (unsigned i = 0; i < 256; ++i) {
    mw::Rgba m {static_cast<std::uint8_t>(i), static_cast<std::uint8_t>(255-i),
                static_cast<std::uint8_t>(i/2), static_cast<std::uint8_t>(i)};
    complement &= mw::key(m,true) + mw::key(m,false) == 65535;
  }
  expect(complement, "inversion is exact complement even for partial matte alpha");
  bool endpoint = true, monotone = true, alphaBound = true, rgbExact = true;
  for (double feather : {0.0, 0.001, 0.03, 0.15, 0.5}) {
    const auto start = *mw::makePlan(7,5,3,2,0,feather);
    const auto end = *mw::makePlan(7,5,3,2,1,feather);
    for (unsigned alpha : {0u,1u,63u,128u,254u,255u}) {
      for (unsigned k = 0; k <= 65535; k += 257) {
        endpoint &= mw::retainedAlpha(alpha,k,start)==alpha && mw::retainedAlpha(alpha,k,end)==0;
        unsigned last = alpha;
        for (int step=1; step<=256; ++step) {
          const auto p = *mw::makePlan(7,5,3,2,step/256.0,feather);
          const auto now = mw::retainedAlpha(alpha,k,p);
          monotone &= now <= last;
          alphaBound &= now <= alpha;
          const mw::Rgba o {5,71,213,static_cast<std::uint8_t>(alpha)};
          const auto masked = mw::outgoingLayer(o,{128,23,213,63},p);
          rgbExact &= masked[0]==o[0] && masked[1]==o[1] && masked[2]==o[2];
          last=now;
        }
      }
    }
  }
  expect(endpoint, "all 256 sampled keys and 6 source alphas: exact starts and complete end");
  expect(monotone, "fixed matte coverage never grows outgoing alpha as progress advances");
  expect(alphaBound && rgbExact, "preserve straight RGB and never increase source alpha");
  const auto hard = *mw::makePlan(7,5,3,2,.5,0);
  expect(mw::retainedAlpha(128,hard.cutoff-1,hard)==0 &&
         mw::retainedAlpha(128,hard.cutoff,hard)==128 &&
         mw::retainedAlpha(128,hard.cutoff+1,hard)==128, "hard threshold tie is deterministic");
  const auto soft = *mw::makePlan(7,5,3,2,.5,.15);
  expect(mw::retainedAlpha(255,soft.cutoff-soft.halfFeather,soft)==0 &&
         mw::retainedAlpha(255,soft.cutoff,soft)==128 &&
         mw::retainedAlpha(255,soft.cutoff+soft.halfFeather,soft)==255 &&
         mw::retainedAlpha(63,soft.cutoff,soft)==32, "linear feather edges and source alpha rounding exact");
  bool identity=true, bounded=true, ties=true;
  for (unsigned n : {1u,2u,3u,7u,1920u,2160u,16384u}) {
    for (unsigned x=0; x<n; ++x) {
      identity &= mw::centreSample(x,n,n)==x;
      for (unsigned m : {1u,2u,3u,5u,16384u}) {
        const auto got=mw::centreSample(x,n,m);
        bounded &= got<m;
        ties &= got==static_cast<unsigned>((static_cast<std::uint64_t>(2*x+1)*m)/(2*n));
      }
    }
  }
  expect(identity && bounded && ties, "pixel-centre sampling identical at same raster, bounded and exact through 16384");
  expect(mw::centreSample(0,5,2)==0 && mw::centreSample(1,5,2)==0 &&
         mw::centreSample(2,5,2)==1 && mw::centreSample(4,5,2)==1,
         "odd raster centre tie chooses the higher texel; no off-by-one");
  const mw::Rgba old {255,67,119,91}, dark {0,0,0,255}, bright {255,255,255,255};
  const auto normal=*mw::makePlan(7,5,3,2,.4,0,false);
  const auto reverse=*mw::makePlan(7,5,3,2,.4,0,true);
  expect(mw::outgoingLayer(old,dark,normal)[3]==0 && mw::outgoingLayer(old,bright,normal)[3]==91 &&
         mw::outgoingLayer(old,dark,reverse)[3]==91 && mw::outgoingLayer(old,bright,reverse)[3]==0,
         "polarity controls dark-first versus light-first without moving pixels");
  // A live matte may intentionally change between moments. A repeated sample
  // of the same moment is deterministic; there is no accumulated feedback.
  expect(mw::outgoingLayer(old,dark,normal)==mw::outgoingLayer(old,dark,normal) &&
         mw::outgoingLayer(old,dark,normal)!=mw::outgoingLayer(old,bright,normal),
         "dynamic mask changes coverage, same sample never advances hidden state");
  const auto fit=*mw::makePlan(7,5,2,3,.5,.1,false,mw::Layout::Fit);
  const auto fill=*mw::makePlan(7,5,2,3,.5,.1,false,mw::Layout::Fill);
  expect(!mw::mapSample(0,2,fit).inside && !mw::mapSample(6,2,fit).inside &&
         mw::mapSample(2,2,fit).inside && mw::mapSample(4,2,fit).inside,
         "output fit keeps matte aspect and explicit transparent-black bars");
  expect(mw::mapSample(0,0,fill).inside && mw::mapSample(6,4,fill).inside &&
         mw::mapSample(0,0,fill).y==0 && mw::mapSample(6,4,fill).y==2,
         "output fill covers entire target with a rational centred crop");
  // At very wide, tall and odd rasters every reported sample stays inside.
  bool mapped=true;
  for(auto layout:{mw::Layout::Fit,mw::Layout::Fill,mw::Layout::Stretch})
    for(auto sizes:{std::array<int,4>{16384,1,1,16384},std::array<int,4>{1,16384,16384,1},
                   std::array<int,4>{7,5,3,2},std::array<int,4>{11,3,1,1}}) {
      const auto p=*mw::makePlan(sizes[0],sizes[1],sizes[2],sizes[3],.5,.1,false,layout);
      for(int y: {0,p.height/2,p.height-1}) for(int x:{0,p.width/2,p.width-1}) {
        const auto a=mw::mapSample(x,y,p);
        mapped &= !a.inside || (a.x>=0 && a.y>=0 && a.x<p.matteWidth && a.y<p.matteHeight);
        mapped &= layout==mw::Layout::Fit || a.inside;
      }
    }
  expect(mapped,"all mapped output-space aspect samples bounded even at extreme sizes");
  expect(mw::generated(1,2,7,5,20)==mw::generated(1,2,7,5,20) &&
         mw::generated(1,2,7,5,20)!=mw::generated(1,2,7,5,21),
         "built-in generated field is deterministic at repeated logical tick and animates on advance");
  std::cout << checks-failures << '/' << checks << " matte reference checks passed\n";
  return failures?1:0;
}
