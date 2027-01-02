// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// cue_effects_text.hpp -- a chain of picture effects, and one oscillator, as
// text: what the show file, the saved chains and the tracker's song write.
// Moved out of show_helpers.ipp unchanged (2026-12-22), when the tracker's
// channels got picture effects of their own and its song text had to spell them.
#ifndef DECKBOY_CORE_CUE_EFFECTS_TEXT_HPP
#define DECKBOY_CORE_CUE_EFFECTS_TEXT_HPP

#include "core/cue_effects.hpp"
#include "core/finite_number.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

namespace deckboy::effects {

// ONE OSCILLATOR, as the show file spells it: commas inside, and the caller
// chooses what separates one from the next. Shared by the effect parameters
// and the geometry, so the two cannot drift into two spellings of one thing.
inline void writeParamLfo(std::ostream& one, const ParamLfo& lfo) {
  one << (lfo.on ? 1 : 0) << ',' << static_cast<int>(lfo.shape) << ','
      << lfo.rateHz << ',' << lfo.depth << ',' << lfo.phase << ','
      << (lfo.beatSync ? 1 : 0) << ',' << lfo.beats;
  // The drawn curve rides along ONLY when it is the shape in use, and
  // only when it is not still the default ramp. Thirty-two numbers on
  // every LFO of every effect of every cue would be most of a show file
  // spent on curves nobody drew.
  //
  // Appended after `beats`, so a build that predates it reads the seven
  // fields it knows and stops -- and a curve written by a newer build
  // degrades to the shape token, which is the honest fallback.
  if (lfo.shape == LfoShape::Drawn) {
    for (int c = 0; c < ParamLfo::kLfoCurvePoints; ++c) {
      one << ',' << lfo.curve[static_cast<std::size_t>(c)];
    }
  }
  // A Motion shape's zone, in the place the curve would take: the two are
  // never both in use. A build without Motion reads the shape as Audio and
  // stops at the seventh field.
  if (lfoShapeIsMotion(lfo.shape)) {
    one << ',' << lfo.motionZone;
  }
  // A MIDI shape's channel and CC, in the same place, for the same reason.
  if (lfoShapeIsMidi(lfo.shape)) {
    one << ',' << lfo.midiChannel << ',' << lfo.midiNumber;
  }
  // An audio shape's source, in the same place, only when it is not AUTO:
  // a build without it reads the shape and stops.
  if (lfoShapeIsAudio(lfo.shape) && lfo.listen != 0) {
    one << ',' << lfo.listen;
  }
  // The limits, last and TAGGED ("L<lo>~<hi>"), only when set: the fields
  // before them vary with the shape, so a position could not say what they
  // are. An older build reads the fields it knows and skips this one.
  // "~", NOT ":" (12-17 audit, Codex B2-2): an effect's record is split on
  // ":", so "L0.2:0.8" inside one cut its oscillators in two -- the limits
  // lost, the next oscillator switched off, the effect's later settings
  // moved up a place. readParamLfo takes both; parseCueEffects mends old ones.
  if (lfo.lo > 0.0005f || lfo.hi < 0.9995f) {
    one << ",L" << lfo.lo << '~' << lfo.hi;
  }
  // The shape's own setting (a pulse's width...), tagged "K", only on a
  // shape that has one and only when it is not the middle.
  if (lfoShapeUsesAmount(lfo.shape) && std::fabs(lfo.amount - 0.5f) > 0.0005f) {
    one << ",K" << lfo.amount;
  }
}

inline void readParamLfo(const std::string& one, ParamLfo& lfo) {
  std::vector<std::string> f;
  std::size_t c0 = 0;
  for (;;) {
    const std::size_t comma = one.find(',', c0);
    f.push_back(one.substr(c0, comma == std::string::npos
                                 ? std::string::npos : comma - c0));
    if (comma == std::string::npos) break;
    c0 = comma + 1;
  }
  // the shape's own setting, tagged, taken out the same way
  for (std::size_t i = 1; i < f.size(); ++i) {
    if (f[i].empty() || f[i][0] != 'K') continue;
    lfo.amount = std::clamp(deckboy::core::utils::finiteAtof(f[i].c_str() + 1), 0.0f, 1.0f);
    f.erase(f.begin() + static_cast<std::ptrdiff_t>(i));
    break;
  }
  // the limits, tagged, taken out before the positional fields are read
  for (std::size_t i = 1; i < f.size(); ++i) {
    if (f[i].empty() || f[i][0] != 'L') continue;
    // "~" since 12-17; ":" before (and still in geometry and other records).
    const std::size_t colon = f[i].find_first_of(":~");
    if (colon != std::string::npos) {
      lfo.lo = std::clamp(deckboy::core::utils::finiteAtof(f[i].substr(1, colon - 1).c_str()), 0.0f, 1.0f);
      lfo.hi = std::clamp(deckboy::core::utils::finiteAtof(f[i].substr(colon + 1).c_str()), 0.0f, 1.0f);
    }
    f.erase(f.begin() + static_cast<std::ptrdiff_t>(i));
    break;
  }
  if (f.size() > 0) lfo.on = std::atoi(f[0].c_str()) != 0;
  if (f.size() > 1) {
    const int shape = std::atoi(f[1].c_str());
    lfo.shape = static_cast<LfoShape>(
      std::clamp(shape, 0,
                 static_cast<int>(LfoShape::Count) - 1));
  }
  if (f.size() > 2) lfo.rateHz = deckboy::core::utils::finiteAtof(f[2].c_str());
  if (f.size() > 3) lfo.depth = deckboy::core::utils::finiteAtof(f[3].c_str());
  if (f.size() > 4) lfo.phase = deckboy::core::utils::finiteAtof(f[4].c_str());
  if (f.size() > 5) lfo.beatSync = std::atoi(f[5].c_str()) != 0;
  if (f.size() > 6) lfo.beats = deckboy::core::utils::finiteAtof(f[6].c_str());
  if (lfoShapeIsMotion(lfo.shape)) {
    lfo.motionZone = f.size() > 7 ? std::clamp(std::atoi(f[7].c_str()), 0, 8) : 0;
    return;
  }
  if (lfoShapeIsMidi(lfo.shape)) {
    lfo.midiChannel = f.size() > 7 ? std::clamp(std::atoi(f[7].c_str()), 0, 16) : 0;
    lfo.midiNumber = f.size() > 8 ? std::clamp(std::atoi(f[8].c_str()), 0, 127) : 1;
    return;
  }
  if (lfoShapeIsAudio(lfo.shape)) {
    lfo.listen = f.size() > 7 ? std::clamp(std::atoi(f[7].c_str()), 0, 2) : 0;
    return;
  }
  // The drawn curve, if this show carries one. A partial curve is
  // read as far as it goes and the rest keeps the default ramp,
  // rather than being rejected: half a curve still oscillates.
  for (int c = 0; c < ParamLfo::kLfoCurvePoints; ++c) {
    const std::size_t curveAt = static_cast<std::size_t>(7 + c);
    if (f.size() <= curveAt) break;
    lfo.curve[static_cast<std::size_t>(c)] =
      std::clamp(deckboy::core::utils::finiteAtof(f[curveAt].c_str()), 0.0f, 1.0f);
  }
}

inline std::string serializeCueEffects(const std::vector<CueEffect>& stack) {
  std::string out;
  for (const auto& fx : stack) {
    if (fx.kind == CueEffectKind::None) continue;
    if (!out.empty()) out += '|';
    std::ostringstream one;
    // C and D go AFTER bypassed, not between B and it. Appending keeps every
    // show ever saved readable, and keeps a show saved here readable by a build
    // that predates them -- it just ignores the two extra fields.
    one << cueEffectToken(fx.kind) << ':' << fx.amount
        << ':' << fx.paramA << ':' << fx.paramB << ':' << (fx.bypassed ? 1 : 0)
        << ':' << fx.paramC << ':' << fx.paramD;
    // The LFOs go on the END, and only when at least one is armed.
    //
    // Appending keeps every show ever saved readable and keeps a show saved
    // here readable by a build that predates them -- it stops at paramD and
    // ignores the rest, which is exactly right, because an older build has no
    // oscillators to run. Written only when armed so the format does not grow
    // by seven numbers per parameter on every cue that never touched one.
    //
    // Semicolons between the LFOs and commas inside them: the colon and the
    // pipe are already spoken for one and two levels up.
    // ITS OWN LFOs, bypassed or not. This asked cueEffectStackHasLfo, which
    // skips a bypassed effect (right for running the stack, wrong here), so a
    // bypassed effect lost its LFOs at every save -- while BYPASS promises to
    // keep the settings. Found by the round-trip smoke test, 2026-11-13.
    const bool hasLfo = std::any_of(std::begin(fx.lfo), std::end(fx.lfo),
                                    [](const ParamLfo& l) { return l.on; });
    const bool hasColour = (fx.colour & 0xFFFFFF) != 0xFFFFFF;
    // E and F (and their LFOs) after the colour, when either is in use. A
    // build that predates them stops at the colour; one that predates the
    // colour ignores an empty field there.
    // The choices after E and F, so a choice also writes E and F.
    const bool hasOperator = fx.kind == CueEffectKind::FlowMosh && !(fx.flowMoshOperator == FlowMoshOperator{});
    const bool hasChoice = fx.choiceA != 0 || fx.choiceB != 0 || hasOperator;
    const bool hasEF = fx.paramE != 0.0f || fx.paramF != 0.0f || fx.lfo[5].on || fx.lfo[6].on || hasChoice;
    if (hasLfo || hasColour || hasEF) {
      one << ':';
      if (hasLfo) {
        // Seven when E or F carries one, five otherwise (as every show before them).
        const int count = fx.lfo[5].on || fx.lfo[6].on ? 7 : 5;
        for (int i = 0; i < count; ++i) {
          if (i) one << ';';
          writeParamLfo(one, fx.lfo[i]);
        }
      }
    }
    // The picked colour after the LFOs, and only when it is not the white
    // every effect had before it. An empty LFO field before it reads as "no
    // oscillators" here and in every build that predates the colour.
    if (hasColour || hasEF) {
      one << ':';
      if (hasColour) {
        char hex[8];
        std::snprintf(hex, sizeof(hex), "%06x", static_cast<unsigned>(fx.colour & 0xFFFFFF));
        one << hex;
      }
    }
    if (hasEF) one << ':' << fx.paramE << ':' << fx.paramF;
    if (hasChoice) one << ':' << fx.choiceA << ':' << fx.choiceB;
    // FM1 follows the two legacy choice slots. Older readers ignore it.
    if (hasOperator) {
      const auto& op = fx.flowMoshOperator;
      one << ":FM1," << static_cast<int>(op.mode) << ',' << op.strength << ',' << op.shape << ':';
      writeParamLfo(one, op.strengthLfo);
      one << ':';
      writeParamLfo(one, op.shapeLfo);
      if(op.mode==FlowMoshOperatorMode::Rack || !(op.rack==deckboy::moshrack::Settings{})) one<<':'<<deckboy::moshrack::serialize(op.rack);
    }
    out += one.str();
  }
  return out;
}

inline bool parseFlowMoshOperatorHeader(const std::string& text, FlowMoshOperator& out) {
  const auto a = text.find(',');
  const auto b = a == std::string::npos ? a : text.find(',', a + 1);
  const auto c = b == std::string::npos ? b : text.find(',', b + 1);
  if (a == std::string::npos || b == std::string::npos || c == std::string::npos ||
      text.substr(0, a) != "FM1" || text.find(',', c + 1) != std::string::npos) return false;
  const auto mode = text.substr(a + 1, b - a - 1);
  if (mode != "0" && mode != "1" && mode != "2" && mode != "3") return false;
  const auto number = [](const std::string& v, float& result) {
    char* end = nullptr;
    const float n = std::strtof(v.c_str(), &end);
    if (end == v.c_str() || end != v.c_str() + v.size() || !std::isfinite(n)) return false;
    result = std::clamp(n, 0.0f, 1.0f);
    return true;
  };
  FlowMoshOperator candidate;
  candidate.mode = static_cast<FlowMoshOperatorMode>(mode[0] - '0');
  if (!number(text.substr(b + 1, c - b - 1), candidate.strength) ||
      !number(text.substr(c + 1), candidate.shape)) return false;
  out = candidate;
  return true;
}

inline std::vector<CueEffect> parseCueEffects(const std::string& text) {
  std::vector<CueEffect> stack;
  if (text.empty()) return stack;
  std::size_t start = 0;
  for (;;) {
    const std::size_t bar = text.find('|', start);
    const std::string item =
      text.substr(start, bar == std::string::npos ? std::string::npos : bar - start);
    if (!item.empty()) {
      // MEND A RECORD SAVED BEFORE 12-17: an oscillator's limits were written
      // "L<lo>:<hi>" inside this ":"-split record (Codex B2-2). ",L" opens only
      // a limits tag (never another field), so its ":" becomes "~" here.
      std::string mended = item;
      for (std::size_t at = mended.find(",L"); at != std::string::npos; at = mended.find(",L", at + 2)) {
        std::size_t k = at + 2;
        while (k < mended.size() && (std::isdigit(static_cast<unsigned char>(mended[k])) || mended[k] == '.' ||
                                     mended[k] == '-' || mended[k] == 'e' || mended[k] == '+')) ++k;
        if (k > at + 2 && k < mended.size() && mended[k] == ':') mended[k] = '~';
      }
      const std::string& record = mended;
      std::vector<std::string> parts;
      std::size_t p0 = 0;
      for (;;) {
        const std::size_t colon = record.find(':', p0);
        parts.push_back(
          record.substr(p0, colon == std::string::npos ? std::string::npos : colon - p0));
        if (colon == std::string::npos) break;
        p0 = colon + 1;
      }
      CueEffect fx;
      fx.kind = cueEffectFromToken(parts[0]);
      // An unknown token means a show saved by a NEWER build. Skipping it
      // keeps the rest of the stack rather than refusing the whole cue.
      if (fx.kind != CueEffectKind::None) {
        if (parts.size() > 1) fx.amount = deckboy::core::utils::finiteAtof(parts[1].c_str());
        if (parts.size() > 2) fx.paramA = deckboy::core::utils::finiteAtof(parts[2].c_str());
        if (parts.size() > 3) fx.paramB = deckboy::core::utils::finiteAtof(parts[3].c_str());
        if (parts.size() > 4) fx.bypassed = std::atoi(parts[4].c_str()) != 0;
        if (parts.size() > 5) fx.paramC = deckboy::core::utils::finiteAtof(parts[5].c_str());
        if (parts.size() > 6) fx.paramD = deckboy::core::utils::finiteAtof(parts[6].c_str());
        // The LFO block, when the show that wrote this had one. Absent on every
        // older save, which leaves every oscillator off -- which is what those
        // shows meant.
        if (parts.size() > 7 && !parts[7].empty()) {
          std::size_t at = 0;
          for (int i = 0; i < 7 && at != std::string::npos; ++i) {
            const std::size_t semi = parts[7].find(';', at);
            readParamLfo(parts[7].substr(
                           at, semi == std::string::npos ? std::string::npos : semi - at),
                         fx.lfo[i]);
            at = semi == std::string::npos ? std::string::npos : semi + 1;
          }
        }
        if (parts.size() > 8 && parts[8].size() == 6) {
          fx.colour = static_cast<std::uint32_t>(std::strtoul(parts[8].c_str(), nullptr, 16)) & 0xFFFFFF;
        }
        if (parts.size() > 9) fx.paramE = deckboy::core::utils::finiteAtof(parts[9].c_str());
        if (parts.size() > 10) fx.paramF = deckboy::core::utils::finiteAtof(parts[10].c_str());
        if (parts.size() > 11) fx.choiceA = std::max(0, std::atoi(parts[11].c_str()));
        if (parts.size() > 12) fx.choiceB = std::max(0, std::atoi(parts[12].c_str()));
        if (fx.kind == CueEffectKind::FlowMosh && parts.size() > 15 &&
            parseFlowMoshOperatorHeader(parts[13], fx.flowMoshOperator)) {
          readParamLfo(parts[14], fx.flowMoshOperator.strengthLfo);
          readParamLfo(parts[15], fx.flowMoshOperator.shapeLfo);
          const bool rackValid=parts.size()>16 && deckboy::moshrack::parse(parts[16],fx.flowMoshOperator.rack);
          if(fx.flowMoshOperator.mode==FlowMoshOperatorMode::Rack && !rackValid)
            fx.flowMoshOperator=FlowMoshOperator{};
        }
        stack.push_back(fx);
      }
    }
    if (bar == std::string::npos) break;
    start = bar + 1;
  }
  return stack;
}

}  // namespace deckboy::effects

#endif  // DECKBOY_CORE_CUE_EFFECTS_TEXT_HPP
