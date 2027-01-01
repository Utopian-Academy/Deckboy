// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/cue_effects.hpp"
#include <cstdlib>
#include <iostream>
using namespace deckboy::effects;
void ck(bool b,const char* why){if(!b){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
void apply(std::vector<std::uint8_t>& p,int w,int h,CueEffect e){
 CueEffectContext c;c.width=w;c.height=h;c.seconds=2.25;c.frameIndex=54;applyCueEffectStack(p,{e},c);
}
int main(){
 CueEffect f;f.kind=CueEffectKind::TapePhysical;applyCueEffectArrivalDefaults(f);f.amount=1;
 std::vector<std::uint8_t> uhd(3840*2160*4,120),src=uhd;
 apply(uhd,3840,2160,f);ck(uhd==src,"GPU-enabled UHD unavailable processor path exact dry");
 std::vector<std::uint8_t> small(192*108*4,120),prior=small;
 apply(small,192,108,f);ck(small!=prior,"small CPU fallback still actual");
 f.kind=CueEffectKind::Tape;applyCueEffectArrivalDefaults(f);f.amount=1;
 small=prior;apply(small,192,108,f);ck(small!=prior,"legacy Tape still active");
 std::cout<<"PASS three actual cue stack fallback checks\n";
}
