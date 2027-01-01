// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// Produce exact reference pixels/uniform values for the isolated GPU fixture.
#include "core/matte_wipe.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace mw = deckboy::matte_wipe;
int main(int argc,char** argv) {
  if (argc != 9) return 2;
  constexpr unsigned W=7,H=5,MW=3,MH=2;
  std::ifstream oldInput(argv[1],std::ios::binary), maskInput(argv[2],std::ios::binary);
  const std::vector<std::uint8_t> old((std::istreambuf_iterator<char>(oldInput)),{}),
      mask((std::istreambuf_iterator<char>(maskInput)),{});
  if (old.size()!=W*H*4 || mask.size()!=MW*MH*4) return 2;
  const int seed=std::stoi(argv[7]), channel=std::stoi(argv[8]);
  const auto p=mw::makePlan(W,H,MW,MH,std::stod(argv[4]),std::stod(argv[5]),std::stoi(argv[6])!=0);
  if (!p || seed < -1 || seed > 8 || channel < 0 || channel > 1) return 2;
  std::ofstream out(argv[3],std::ios::binary);
  out<<"P6\n"<<W<<' '<<H<<"\n255\n";
  for (unsigned y=0;y<H;++y) for (unsigned x=0;x<W;++x) {
    const auto mx=mw::centreSample(x,W,MW),my=mw::centreSample(y,H,MH);
    const auto oi=(y*W+x)*4, mi=(my*MW+mx)*4;
    mw::Rgba oldRgba{old[oi],old[oi+1],old[oi+2],old[oi+3]};
    mw::Rgba matte{mask[mi],mask[mi+1],mask[mi+2],mask[mi+3]};
    if(seed>=0) {
      const auto s=static_cast<unsigned>(seed);
      matte={static_cast<std::uint8_t>((mx*87+my*47+s*31)%256),
             static_cast<std::uint8_t>((mx*27+my*111+s*53)%256),
             static_cast<std::uint8_t>((mx*83+my*23+s*19)%256),
             static_cast<std::uint8_t>((mx+my+s)%3==0?64:255)};
    }
    const auto pixel=mw::outgoingLayer(oldRgba,matte,*p);
    const auto k=mw::key(matte,p->invert);
    const std::array<std::uint8_t,3> proof = channel==0 ?
      std::array<std::uint8_t,3>{pixel[3],static_cast<std::uint8_t>(k>>8),static_cast<std::uint8_t>(k&255)} :
      std::array<std::uint8_t,3>{pixel[0],pixel[1],pixel[2]};
    out.write(reinterpret_cast<const char*>(proof.data()),3);
  }
  std::cout<<p->cutoff<<' '<<p->halfFeather<<' '<<static_cast<int>(p->phase)<<'\n';
  return out?0:1;
}
