// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Original, local Karasoka UI audio. These are not mixed into programme output.
#include "dmg_chip.hpp"
#include "karasoka.hpp"
namespace deckboy::karasoka {
// Soft wave-RAM bells, short pulse attacks and quiet echoes give the chip
// the sound of a cut jewel without changing the desk's audio format.
// Hand-written four-note miniatures. Each portrait has its own contour,
// register, rhythm and wave colour; the short actions quote its opening.
// Times are milliseconds, pitches MIDI notes. No samples or network needed.
struct CardVoice { int pitch[4]; int at[4]; int wave; };
inline constexpr CardVoice cardVoices[]={
  {{74,78,81,86},{0,48,187,263},0}, // Deckboy: bright rising fifth
  {{78,81,85,83},{0,146,203,397},2}, // Pixel: glass microscope
  {{62,69,74,78},{0,238,319,571},1}, // Professor: warm upward arpeggio
  {{69,72,71,66},{0,112,154,405},0}, // Rat Dad: loping fall
  {{74,81,76,74},{0,70,252,327},2}, // Frame: open rectangle
  {{76,79,83,81},{0,205,262,441},0}, // Polly
  {{67,71,74,71},{0,58,101,319},1}, // Salty
  {{78,76,81,85},{0,131,312,370},2}, // Caroline
  {{69,73,76,81},{0,103,241,346},1}, // Coach
  {{71,74,78,74},{0,43,217,460},0}, // Hollis
  {{73,78,80,76},{0,181,233,402},2}, // Brandt
  {{66,73,78,73},{0,250,331,604},1}, // Rook
  {{76,81,79,76},{0,61,121,336},0}, // Donna
  {{74,76,79,85},{0,167,292,520},2}, // June
  {{68,71,75,78},{0,89,182,409},1}, // Wallis
  {{71,78,75,71},{0,44,89,265},0}, // Grommet
  {{65,69,72,76},{0,210,410,560},1}, // Turnip
  {{72,76,73,79},{0,132,176,390},2}, // Bork
  {{78,83,81,85},{0,57,220,277},2}, // Edda
  {{71,76,83,78},{0,90,315,390},1}, // Optimus
  {{67,71,74,79},{0,147,229,487},0}, // Deft Silver
  {{69,73,76,83},{0,73,127,349},2}, // Deft Gold
  {{75,78,82,87},{0,222,278,530},2}, // Hex
  {{64,71,76,79},{0,60,236,315},1}, // Mixer
  {{70,74,77,82},{0,135,274,422},1}, // Tomasina
  {{76,75,79,83},{0,35,70,302},2}, // Null: stutter
  {{72,79,76,81},{0,183,235,420},0}, // Haila
  {{74,79,83,81},{0,67,204,276},2}, // Jinkley
  {{67,74,78,76},{0,116,334,460},1}, // Carmine
  {{77,81,84,79},{0,76,151,382},0}, // Hanna
  {{73,76,80,85},{0,48,188,230},2}, // Max
  {{68,72,76,73},{0,207,257,475},1}, // Piggles
  {{75,79,82,86},{0,245,427,632},2}, // Countess
  {{81,83,86,90},{0,36,110,163},2}, // Pocket Wisp
  {{70,73,77,80},{0,184,362,431},1}, // Rakia
  {{76,83,80,76},{0,98,147,364},0}, // Signal Keeper
  {{66,70,73,77},{0,263,370,688},1}, // Sealed Spectre
  {{69,76,81,85},{0,126,317,511},0}, // Plinth
  {{73,77,80,87},{0,54,246,462},2}, // Vat
  {{79,76,83,86},{0,155,206,388},0}, // Nook
  {{78,81,88,85},{0,41,92,211},2}, // Kiln Moth
  {{74,78,81,88},{0,115,304,593},0}, // Ascendant
  {{86,90,93,97},{0,34,112,286},2}, // Baby Neo
  {{62,69,73,76},{0,272,481,740},1}, // Playboy: low afterimage
};
static_assert(sizeof(cardVoices)/sizeof(cardVoices[0])==cardCount);
// The same authored onsets drive the card's tilt, glints and sound.
// The shorter placement/capture gestures use the same opening at 2/3 speed.
// Four rare portraits have an extra, original creature-like vocal gesture.
// These are synthesized glides, not recordings of any existing game character.
inline bool hasCreatureCall(int id) { return id==21 || id==32 || id==41 || id==42; }
inline float creatureAt(int id,bool reveal) {
  if(!hasCreatureCall(id)) return -1;
  const auto& v=cardVoices[id];
  return float(reveal ? v.at[3]+110 : v.at[2]*2/3+90);
}
struct CardMotion { float tiltX=0, tiltY=0, flash=0, lift=0; };
inline CardMotion cardMotionAt(int id,float elapsedMs,bool reveal,bool capture) {
  CardMotion out;
  if(elapsedMs<0) return out;
  const auto& v=cardVoices[std::clamp(id,0,cardCount-1)];
  const int count=reveal?4:(capture?3:2);
  for(int i=0;i<count;++i) {
    const float onset=float(reveal?v.at[i]:v.at[i]*2/3);
    const float t=elapsedMs-onset;
    if(t<0 || t>420) continue;
    const float pulse=(1.0f-std::exp(-t/13.0f))*std::exp(-t/(72.0f+12.0f*v.wave));
    const int direction=i==0 ? 1 : (v.pitch[i]>=v.pitch[i-1] ? 1 : -1);
    out.flash=std::max(out.flash,pulse);
    out.lift+=pulse*(i%2 ? 0.65f : 1.0f);
    out.tiltX+=pulse*(i%2 ? -0.13f : 0.15f);
    out.tiltY+=pulse*float(direction)*(v.wave==1 ? -0.17f : 0.17f);
  }
  if((reveal || capture) && hasCreatureCall(id)) {
    const float t=elapsedMs-creatureAt(id,reveal);
    if(t>=0 && t<460) {
      const float breath=(1.0f-std::exp(-t/30.0f))*std::exp(-t/165.0f);
      out.flash=std::max(out.flash,breath);
      out.lift+=breath;
      out.tiltX+=breath*0.16f;
      out.tiltY+=breath*(id==32 ? -0.18f : 0.18f);
    }
  }
  out.lift=std::min(1.0f,out.lift);
  out.tiltX=std::clamp(out.tiltX,-0.20f,0.20f);
  out.tiltY=std::clamp(out.tiltY,-0.22f,0.22f);
  return out;
}
inline std::vector<dmg::Note> cardSound(int id,bool reveal,bool capture) {
  const auto& voice=cardVoices[std::clamp(id,0,cardCount-1)];
  auto hz=[](int midi) { return 440.0*std::pow(2.0,double(midi-69)/12.0); };
  const int count=reveal?4:(capture?3:2);
  std::vector<dmg::Note> notes;
  for(int i=0;i<count;++i) {
    const int at=reveal?voice.at[i]:voice.at[i]*2/3;
    notes.push_back({3,hz(voice.pitch[i]),at,reveal?105:60,0.25,6-i/2,voice.wave});
    if(reveal || capture) notes.push_back({3,hz(voice.pitch[i]),at+69,80,0.25,2,0});
  }
  if(capture) notes.push_back({2,9500,0,17,0.50,2});
  if((reveal || capture) && hasCreatureCall(id)) {
    const int start=int(creatureAt(id,reveal));
    switch(id) {
      case 21: // Gold: a little brassy trill, then a low croak.
        notes.push_back({3,hz(57),start,170,0.25,7,1,5});
        notes.push_back({3,hz(64),start+85,175,0.25,5,2,-7});
        notes.push_back({2,6700,start,45,0.50,2}); break;
      case 32: // Countess: long rising, then falling feline mew.
        notes.push_back({3,hz(65),start,185,0.25,7,2,7});
        notes.push_back({3,hz(71),start+150,160,0.25,5,0,-8}); break;
      case 41: // Ascendant: broad low roar with a bright crest.
        notes.push_back({3,hz(45),start,265,0.25,8,1,9});
        notes.push_back({3,hz(57),start+65,235,0.25,5,2,-5});
        notes.push_back({2,4900,start+20,85,0.50,3}); break;
      case 42: // Baby Neo: two small upward chirps.
        notes.push_back({3,hz(79),start,95,0.25,6,0,6});
        notes.push_back({3,hz(83),start+112,110,0.25,5,2,4}); break;
    }
  }
  return notes;
}
// A tiny faceted D-major-nine music-box figure: bright upper glints over
// a round pulse bass, with staggered quiet echoes rather than hard doubling.
inline std::vector<dmg::Note> titleJingle(bool victory=false) {
  if(victory) return {
    {3,739.99,0,110,0.25,6,0},{3,1108.73,117,160,0.25,5,2},
    {3,880.00,243,260,0.25,6,0},{3,1479.98,311,140,0.25,2,2},
    {1,220.00,0,340,0.50,4},{3,880.00,370,160,0.25,2,0}
  };
  return {
    // Interlocking bells in open fifths; their echoes do not share a pulse.
    {3,587.33,0,165,0.25,6,0},{3,880.00,137,190,0.25,6,2},
    {3,739.99,331,185,0.25,6,0},{3,1108.73,509,205,0.25,5,2},
    {3,659.25,693,190,0.25,5,0},{3,987.77,843,220,0.25,5,2},
    {3,880.00,1038,340,0.25,6,0},{3,1174.66,1081,275,0.25,4,2},
    // Small, progressively dimmer reflections.
    {3,587.33,231,112,0.25,2,0},{3,880.00,398,122,0.25,2,2},
    {3,739.99,575,130,0.25,2,0},{3,1108.73,761,130,0.25,2,2},
    {3,659.25,942,135,0.25,2,0},{3,987.77,1118,150,0.25,2,2},
    {3,880.00,1332,185,0.25,2,0},{3,1174.66,1409,100,0.25,1,2},
    {1,146.83,0,420,0.50,3},{1,220.00,339,380,0.50,3},
    {1,196.00,690,340,0.50,3},{1,146.83,1038,380,0.50,3},
    {0,1174.66,1040,80,0.125,2}
  };
}
}
