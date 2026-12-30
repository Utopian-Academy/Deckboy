// Compile with -DDECKBOY_EXPERIMENTAL_RSMPS, NOT CPU_ORACLE.
#include "core/cue_effects.hpp"
#include <iostream>
#include <vector>
int main(){
#if !defined(DECKBOY_EXPERIMENTAL_RSMPS) || defined(DECKBOY_EXPERIMENTAL_RSMPS_CPU_ORACLE)
#error This fixture verifies experimental tokens with CPU fallback forbidden.
#endif
 using namespace deckboy::effects;
 std::vector<std::uint8_t> src(64*48*4);
 for(std::size_t i=0;i<src.size();++i)src[i]=static_cast<std::uint8_t>((i*53)%256);
 CueEffectContext c;c.width=64;c.height=48;c.frameIndex=4;
 std::vector<std::vector<std::uint8_t>> state(2,std::vector<std::uint8_t>(64,42));c.effectState=&state;
 CueEffect k,d;k.kind=CueEffectKind::Kuwahara;d.kind=CueEffectKind::Droste;
 applyCueEffectArrivalDefaults(k);applyCueEffectArrivalDefaults(d);k.amount=1;d.amount=1;
 auto frame=src;c.stateHold=true;applyCueEffectStack(frame,{k,d},c);
 if(frame!=src||state[1].size()!=64){std::cerr<<"FAIL hold changed picture/state\n";return 1;}
 frame=src;c.stateHold=false;applyCueEffectStack(frame,{k,d},c);
 if(frame!=src||!state[1].empty()){std::cerr<<"FAIL slow CPU path applied or history retained\n";return 1;}
 std::cout<<"PASS experimental Kuwahara+Droste remain dry on non-GPU path; held second consumer state untouched; stale delayed state released when owner advances\n";
}
