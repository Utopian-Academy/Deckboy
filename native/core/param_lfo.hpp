// param_lfo.hpp — the per-parameter oscillator, and the live signals it can follow.
//
// LfoShape, ParamLfo and what drives them: the show clock, the programme's
// sound, MIDI, a phone's motion and a camera's motion. Moved out of
// cue_effects.hpp unchanged; cue_effects.hpp includes it where the section
// stood, so every file that included cue_effects.hpp sees the same names.
#ifndef DECKBOY_CORE_PARAM_LFO_HPP
#define DECKBOY_CORE_PARAM_LFO_HPP

#include <array>
#include <atomic>
#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <ctime>
#include <limits>
#include <unordered_map>
#include <cmath>
#include <cstdint>
#include <climits>
#include <cstring>
#include <functional>
#include <string>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <memory>
#include <vector>
#include "../engine/motion_field.hpp"
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
#include "../engine/musical_runtime.hpp"
#endif

namespace deckboy::effects {
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
// Internal typed modulation input; not a persisted LfoShape or UI control.
inline float lfoMusicalUnit(deckboy::experimental::musical::Signal signal) noexcept {
  return deckboy::experimental::musical::signalHub().request(signal);
}
#endif

// ---------------------------------------------------------------------------
// A low-frequency oscillator, per parameter.
// ---------------------------------------------------------------------------

enum class LfoShape : std::uint8_t {
  Sine,      // the default: moves fastest through the middle, eases at the ends
  Triangle,  // constant speed, hard turn
  Saw,       // ramp up, snap back
  Ramp,      // ramp down, snap up
  Square,    // two values, nothing between
  Sample,    // a new random value each cycle, HELD -- steps, not noise
  Drawn,     // whatever the operator sketched; see ParamLfo::curve
  // Not an oscillator: the deck's own SOUND, 0-1, after its audio effects.
  // Appended, never inserted -- shows store the shape as its index. This is
  // the picture half of the loop the Ouroboros audio effect is the other half of.
  Audio,
  // Not oscillators either: a camera's MOTION (core/motion.hpp). How much is
  // moving, one-sided upward like Audio; and where it is, across and down,
  // centred on the value that was set like an oscillator, so a hand at the
  // middle leaves the control where it is. ParamLfo::motionZone says which
  // zone (0 the whole picture). Appended, never inserted.
  Motion,
  MotionX,
  MotionY,
  // MIDI (James, 2026-11-05: the MIDI map board, "MIDI on the ~ chip"). The
  // last key's PITCH, across C2-C6, held after it is let go so a figure stays
  // put; how hard it was played, back to nothing on release; any CC; and
  // aftertouch. ParamLfo::midiChannel / midiNumber say which. Appended.
  MidiNote,
  MidiVelocity,
  MidiCc,
  MidiPressure,
  // The PITCH of the sound, the focused playlist's, across C2-C6 like
  // MidiNote (James, 2026-11-06: "Chladni that listens"). Held through
  // silence. Appended.
  AudioPitch,
  // THE SOUND IN THREE BANDS (James, 2026-11-15, from Ponderosa: "i love 1 2
  // and 3"): LOW up to 250 Hz (the kick, the bass), MID 250 Hz to 4 kHz
  // (voices, the snare), HIGH above 4 kHz (hi-hats, cymbals). One-sided like
  // Audio, and each measured against its own loudest moment of the last few
  // seconds, so a quiet hi-hat moves its control as far as a loud kick moves
  // its own. Appended.
  AudioLow,
  AudioMid,
  AudioHigh,
  // Phone inputs are appended so saved shape indices keep their meaning.
  Tilt,
  Turn,
  Shake,
  Mic,
  // MORE OSCILLATORS (James 2026-12-04 picked all twelve from the board).
  // Appended, so every saved shape number keeps its meaning. Five of them
  // read ParamLfo::amount (lfoShapeUsesAmount).
  Wander,     // glides between random values: a drift, no steps
  Pulse,      // a square whose ON part is short or long (amount)
  Bounce,     // a ball's hop: quick at the bottom, slow at the top
  Spring,     // jumps, overshoots and settles (amount: how springy)
  Heartbeat,  // two quick beats and a rest
  Breathe,    // in, hold, out, hold
  Stairs,     // a ramp in even steps (amount: how many)
  Rise,       // slow then fast up, snap back: a charge-up
  Fall,       // snap up, then decay like a plucked string
  Stutter,    // random on and off in bursts (amount: how often)
  Chaos,      // never repeats: calm stretches and wild bursts
  Once,       // rises and falls once at the start of each cycle, then rests
  Clock,      // the time of day, like a clock hand (amount: seconds, minutes, hours)
  Count
};

// The shapes that read ParamLfo::amount, and what it means on each (the
// oscillator row's label for it).
inline bool lfoShapeUsesAmount(LfoShape shape) {
  return shape == LfoShape::Pulse || shape == LfoShape::Spring || shape == LfoShape::Stairs ||
         shape == LfoShape::Stutter || shape == LfoShape::Clock;
}
// Clock's three hands, from the amount.
inline int lfoClockHand(float amount) { return amount < 0.34f ? 0 : amount < 0.67f ? 1 : 2; }
// Stairs' step count, from the amount: 2-16, 9 at the middle.
inline int lfoStairSteps(float amount) { return 2 + static_cast<int>(std::lround(std::clamp(amount, 0.0f, 1.0f) * 14.0f)); }

// Pocket publishes these once per frame. Other hosts keep neutral readings.
// Future XY pad sources belong here too, with their own appended shape indices.
inline bool lfoShapeIsPhone(LfoShape shape) {
  return shape >= LfoShape::Tilt && shape <= LfoShape::Mic;
}
struct LfoPhoneSignals {
  std::atomic<float> tilt {0.5f}, turn {0.5f}, shake {0.0f}, mic {0.0f};
};
inline LfoPhoneSignals& lfoPhoneSignals() { static LfoPhoneSignals signals; return signals; }
inline void publishPhoneLfo(float tilt, float turn, float shake, float mic) {
  auto clean = [](float v, float neutral) { return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : neutral; };
  auto& s = lfoPhoneSignals();
  s.tilt.store(clean(tilt, 0.5f), std::memory_order_relaxed);
  s.turn.store(clean(turn, 0.5f), std::memory_order_relaxed);
  s.shake.store(clean(shake, 0.0f), std::memory_order_relaxed);
  s.mic.store(clean(mic, 0.0f), std::memory_order_relaxed);
}

inline bool lfoShapeIsMidi(LfoShape shape) {
  return shape == LfoShape::MidiNote || shape == LfoShape::MidiVelocity ||
         shape == LfoShape::MidiCc || shape == LfoShape::MidiPressure;
}

inline bool lfoShapeIsMotion(LfoShape shape) {
  return shape == LfoShape::Motion || shape == LfoShape::MotionX || shape == LfoShape::MotionY;
}

inline bool lfoShapeIsAudioBand(LfoShape shape) {
  return shape == LfoShape::AudioLow || shape == LfoShape::AudioMid || shape == LfoShape::AudioHigh;
}

// Shapes that follow a sound, and so have a sound to listen to
// (ParamLfo::listen) where the others have a rate.
inline bool lfoShapeIsAudio(LfoShape shape) {
  return shape == LfoShape::Audio || shape == LfoShape::AudioPitch || lfoShapeIsAudioBand(shape);
}

// Shapes that only ever push UP from the value that was set: stillness and
// silence leave the control alone.
inline bool lfoShapeIsOneSided(LfoShape shape) {
  return shape == LfoShape::Audio || shape == LfoShape::Motion ||
         shape == LfoShape::Shake || shape == LfoShape::Mic ||
         shape == LfoShape::MidiVelocity || shape == LfoShape::MidiPressure ||
         lfoShapeIsAudioBand(shape);
}

// THE MIDI READINGS, written by the MIDI thread as each message arrives and
// read by any oscillator: per channel 1-16, and slot 0 for "any channel"
// (whatever arrived last). Atomics, for the same reason as Motion's.
struct LfoMidiChannel {
  std::atomic<float> note {0.5f};      // 0-1 across C2..C6
  std::atomic<int> noteHeld {-1};      // the key whose velocity is showing
  std::atomic<float> velocity {0.0f};
  std::atomic<float> pressure {0.0f};
  std::array<std::atomic<float>, 128> cc {};
};
inline std::array<LfoMidiChannel, 17>& lfoMidiSignals() {
  static std::array<LfoMidiChannel, 17> signals {};
  return signals;
}
// THE SOUND'S PITCH, published by the app (serviceAudioPitch) while anything
// reads it: the reader stamps lfoAudioPitchWanted, and the app only runs the
// detector when that stamp is fresh, so a show with no audio-pitch ~ pays
// nothing for it.
//
// WHAT THE SOUND IS DOING, per source: [1] the focused playlist's sound, [2]
// the live input ([0] is unused: AUTO resolves to one of the two). Published
// by the app (serviceLfoAudio, serviceAudioPitch) and read by any oscillator.
// Each reader stamps what it read, so the app analyses only what is in use.
struct LfoAudioReading {
  std::atomic<float> level {0.0f};             // 0-1, as the audio shape reads it
  std::array<std::atomic<float>, 3> band {};   // low, mid, high; 0-1 of each one's recent loudest
  std::atomic<float> pitch {0.5f};             // 0-1 across C2-C6, held through silence
  std::atomic<bool> levelWanted {false};
  std::atomic<bool> bandsWanted {false};
  std::atomic<bool> pitchWanted {false};
};
inline std::array<LfoAudioReading, 3>& lfoAudioReadings() {
  static std::array<LfoAudioReading, 3> readings {};
  return readings;
}
// True while Settings > AUDIO INPUT has an input open: where AUTO listens.
inline std::atomic<bool>& lfoAudioAutoHearsInput() {
  static std::atomic<bool> input {false};
  return input;
}
inline std::atomic<float>& lfoAudioPitchSignal() { return lfoAudioReadings()[1].pitch; }
inline std::atomic<bool>& lfoAudioPitchWanted() { return lfoAudioReadings()[1].pitchWanted; }

// The fundamental of a short mono signal, in Hz, by normalised
// autocorrelation; 0 when there is no clear pitch (silence, noise). The
// first lag that comes within 90% of the best one is taken, which is what
// keeps a note from being read an octave low.
inline double detectPitchHz(const float* x, std::size_t n, double rate, double lowHz = 60.0,
                            double highHz = 1200.0) {
  if (!x || n < 64 || rate <= 0.0) return 0.0;
  double energy = 0.0;
  for (std::size_t i = 0; i < n; ++i) energy += static_cast<double>(x[i]) * x[i];
  if (energy / static_cast<double>(n) < 1e-5) return 0.0;  // silence
  const int minLag = std::max(2, static_cast<int>(rate / highHz));
  const int maxLag = std::min(static_cast<int>(n / 2), static_cast<int>(rate / lowHz));
  if (maxLag <= minLag) return 0.0;
  std::vector<double> r(static_cast<std::size_t>(maxLag + 2), 0.0);
  double best = 0.0;
  for (int lag = minLag; lag <= maxLag + 1; ++lag) {
    double xy = 0.0, xx = 0.0, yy = 0.0;
    const std::size_t m = n - static_cast<std::size_t>(lag);
    for (std::size_t i = 0; i < m; ++i) {
      const double a = x[i], b = x[i + static_cast<std::size_t>(lag)];
      xy += a * b;
      xx += a * a;
      yy += b * b;
    }
    const double v = (xx > 0.0 && yy > 0.0) ? xy / std::sqrt(xx * yy) : 0.0;
    r[static_cast<std::size_t>(lag)] = v;
    if (lag <= maxLag && v > best) best = v;
  }
  if (best < 0.5) return 0.0;  // no clear period: noise, or a chord too thick to read
  for (int lag = minLag + 1; lag <= maxLag; ++lag) {
    const double v = r[static_cast<std::size_t>(lag)];
    if (v >= 0.9 * best && v >= r[static_cast<std::size_t>(lag - 1)] && v >= r[static_cast<std::size_t>(lag + 1)]) {
      // A parabola through the peak and its neighbours, for a pitch between lags.
      const double a = r[static_cast<std::size_t>(lag - 1)], c = r[static_cast<std::size_t>(lag + 1)];
      const double den = a - 2.0 * v + c;
      const double shift = std::abs(den) > 1e-12 ? 0.5 * (a - c) / den : 0.0;
      return rate / (lag + std::clamp(shift, -0.5, 0.5));
    }
  }
  return 0.0;
}

// A pitch in Hz as the same 0-1 span the MIDI note shape uses.
inline float pitchToLfoUnit(double hz);

constexpr int kLfoMidiLowNote = 36;   // C2
constexpr int kLfoMidiHighNote = 84;  // C6
inline float pitchToLfoUnit(double hz) {
  if (hz <= 0.0) return -1.0f;
  const double note = 69.0 + 12.0 * std::log2(hz / 440.0);
  return static_cast<float>(std::clamp((note - kLfoMidiLowNote) / (kLfoMidiHighNote - kLfoMidiLowNote), 0.0, 1.0));
}

inline void publishMidiToLfo(int status, int channel, int data1, int data2) {
  channel = std::clamp(channel, 1, 16);
  for (int slot : {0, channel}) {
    LfoMidiChannel& c = lfoMidiSignals()[static_cast<std::size_t>(slot)];
    switch (status) {
      case 0x90:
        if (data2 > 0) {
          const float span = static_cast<float>(kLfoMidiHighNote - kLfoMidiLowNote);
          c.note.store(std::clamp((data1 - kLfoMidiLowNote) / span, 0.0f, 1.0f), std::memory_order_relaxed);
          c.noteHeld.store(data1, std::memory_order_relaxed);
          c.velocity.store(std::clamp(data2, 0, 127) / 127.0f, std::memory_order_relaxed);
          break;
        }
        [[fallthrough]];
      case 0x80:
        // Only the key that set the velocity takes it away: a chord's other
        // notes letting go must not drop it while the last one is still down.
        if (c.noteHeld.load(std::memory_order_relaxed) == data1) {
          c.velocity.store(0.0f, std::memory_order_relaxed);
          c.noteHeld.store(-1, std::memory_order_relaxed);
        }
        break;
      case 0xB0:
        c.cc[static_cast<std::size_t>(std::clamp(data1, 0, 127))].store(std::clamp(data2, 0, 127) / 127.0f,
                                                                         std::memory_order_relaxed);
        break;
      case 0xD0:
        c.pressure.store(std::clamp(data1, 0, 127) / 127.0f, std::memory_order_relaxed);
        break;
      case 0xA0:
        c.pressure.store(std::clamp(data2, 0, 127) / 127.0f, std::memory_order_relaxed);
        break;
      default:
        break;
    }
  }
}

// THE MOTION READINGS, published by the app once per frame: [zone][amount,
// x, y], zone 0 the whole picture. Atomics, because a generator on an engine
// thread reads oscillators too (see lfoClockSlot).
inline std::array<std::array<std::atomic<float>, 3>, 9>& lfoMotionSignals() {
  static std::array<std::array<std::atomic<float>, 3>, 9> signals {};
  return signals;
}

inline void publishMotionReading(int zone, float amount, float x, float y) {
  if (zone < 0 || zone >= 9) return;
  auto& slot = lfoMotionSignals()[static_cast<std::size_t>(zone)];
  slot[0].store(amount, std::memory_order_relaxed);
  slot[1].store(x, std::memory_order_relaxed);
  slot[2].store(y, std::memory_order_relaxed);
}

inline const char* lfoShapeToken(LfoShape shape) {
  switch (shape) {
    case LfoShape::Sine:     return "sine";
    case LfoShape::Triangle: return "triangle";
    case LfoShape::Saw:      return "saw";
    case LfoShape::Ramp:     return "ramp";
    case LfoShape::Square:   return "square";
    case LfoShape::Sample:   return "sample";
    case LfoShape::Drawn:    return "drawn";
    case LfoShape::Audio:    return "audio";
    case LfoShape::Motion:   return "motion";
    case LfoShape::MotionX:  return "motion-x";
    case LfoShape::MotionY:  return "motion-y";
    case LfoShape::MidiNote:     return "midi-note";
    case LfoShape::MidiVelocity: return "midi-velocity";
    case LfoShape::MidiCc:       return "midi-cc";
    case LfoShape::MidiPressure: return "aftertouch";
    case LfoShape::AudioPitch:   return "audio-pitch";
    case LfoShape::AudioLow:     return "audio-low";
    case LfoShape::AudioMid:     return "audio-mid";
    case LfoShape::AudioHigh:    return "audio-high";
    case LfoShape::Tilt: return "phone-tilt";
    case LfoShape::Turn: return "phone-turn";
    case LfoShape::Shake: return "phone-shake";
    case LfoShape::Mic: return "phone-mic";
    case LfoShape::Wander: return "wander";
    case LfoShape::Pulse: return "pulse";
    case LfoShape::Bounce: return "bounce";
    case LfoShape::Spring: return "spring";
    case LfoShape::Heartbeat: return "heartbeat";
    case LfoShape::Breathe: return "breathe";
    case LfoShape::Stairs: return "stairs";
    case LfoShape::Rise: return "rise";
    case LfoShape::Fall: return "fall";
    case LfoShape::Stutter: return "stutter";
    case LfoShape::Chaos: return "chaos";
    case LfoShape::Once: return "once";
    case LfoShape::Clock: return "clock";
    default:                 return "sine";
  }
}

struct ParamLfo {
  bool on = false;
  LfoShape shape = LfoShape::Sine;
  // Free-running rate. Slow by default: an LFO you notice is usually too fast,
  // and a quarter of a hertz is a four-second breath.
  float rateHz = 0.25f;
  // How far it swings, as a fraction of the whole 0-1 parameter range. The
  // centre is the value the operator SET, so turning an LFO on never jumps the
  // picture -- it starts moving from where it already was.
  float depth = 0.5f;
  float phase = 0.0f;      // 0-1, for running two parameters out of step
  // LIMITS (James, 2026-11-20: "a min and max threshold for lfos"). The wave
  // travels only between these, as fractions of its own swing: 0 and 1 is
  // the whole swing, 0.5 and 1 only the half above the set value. Squeezed,
  // not clipped, so the motion stays smooth to its ends. At 0 and 1 nothing
  // changes, which is every LFO saved before they existed.
  float lo = 0.0f;
  float hi = 1.0f;
  // The one extra setting five shapes have (lfoShapeUsesAmount): a pulse's
  // width, a spring's springiness, how many stairs, how often a stutter
  // cuts, which clock hand. 0-1; the middle is each shape's usual look.
  float amount = 0.5f;
  // Follow the tempo instead of the clock. The tap tempo already exists for VJ
  // mode, so an LFO that ignored it would be the second, disagreeing clock in a
  // machine that already knows what the music is doing.
  bool beatSync = false;
  float beats = 4.0f;      // cycle length in beats when synced
  // For the Motion shapes: which zone it follows, 0 the whole picture,
  // 1-8 the zones drawn in Settings > Control > Motion.
  int motionZone = 0;
  // For the MIDI shapes: the channel (0 any, 1-16) and, for MidiCc, the CC.
  int midiChannel = 0;
  int midiNumber = 1;
  // What an audio shape (lfoShapeIsAudio) listens to (James, 2026-11-15,
  // Ponderosa 2): 0 AUTO, the live input while Settings > AUDIO INPUT has one
  // open and the playlist's sound otherwise, which is what the audio shape
  // always did; 1 the PLAYLIST, even with an input open; 2 the LIVE INPUT,
  // opened to listen only when Settings has none open.
  int listen = 0;

  // ── THE SHAPE YOU DREW ──────────────────────────────────────────────────
  //
  // A cycle sampled at kLfoCurvePoints evenly spaced positions, each 0-1, read
  // back with linear interpolation. Used only when shape == Drawn.
  //
  // A FIXED-SIZE TABLE, not a list of control points, because this is read per
  // parameter per frame on the render path: a table is a lookup and two
  // multiplies, where a spline would be a search. The operator is drawing a
  // curve, not authoring one -- they can see exactly what they get.
  //
  // Thirty-two is enough to draw a recognisable swell, a double bounce or a
  // sharp attack with a long tail, and few enough that the whole thing fits in
  // a show file line without being a blob. It defaults to a ramp so a curve
  // that has never been drawn still oscillates rather than sitting flat.
  static constexpr int kLfoCurvePoints = 32;
  std::array<float, kLfoCurvePoints> curve = [] {
    std::array<float, kLfoCurvePoints> c {};
    for (int i = 0; i < kLfoCurvePoints; ++i) {
      c[i] = static_cast<float>(i) / static_cast<float>(kLfoCurvePoints - 1);
    }
    return c;
  }();
  bool operator==(const ParamLfo&) const = default;
};

// The oscillator itself, 0-1 out.
//
// `seconds` is a shared clock and `beatPhase` is where we are inside the
// current beat (0-1). Both come from the caller so that the preview and the
// output evaluate the SAME oscillator at the same moment -- two clocks would
// mean the operator's monitor and the audience's screen disagreed.
// WHERE IN ITS CYCLE this oscillator currently is, 0-1.
//
// Split out of lfoUnitValue so a UI can draw a playhead at the same position
// the value is being read from. Two separate phase calculations would drift
// apart, and a playhead that disagrees with the picture is worse than none.
inline double lfoPhase01(const ParamLfo& lfo, double seconds, double beats01) {
  double phase = 0.0;
  if (lfo.beatSync) {
    const double cycle = std::max(0.25, static_cast<double>(lfo.beats));
    phase = beats01 / cycle;
  } else {
    phase = seconds * std::max(0.001, static_cast<double>(lfo.rateHz));
  }
  phase += lfo.phase;
  return phase - std::floor(phase);
}

// Which source an audio shape hears: 1 the playlist, 2 the live input.
inline int lfoAudioSource(const ParamLfo& lfo) {
  if (lfo.listen == 1 || lfo.listen == 2) return lfo.listen;
  return lfoAudioAutoHearsInput().load(std::memory_order_relaxed) ? 2 : 1;
}

// WHEN THE CUE WAS TAKEN, on the show's LFO clock, for ONCE (James
// 2026-12-04: "Once, yes?" -- one swell from the take). Oscillators are pure
// functions of the show clock and know nothing of cues, so the engine notes
// each cue's take time by id (noteLfoCueTaken, in MediaEngine::loadCue and
// play) and the code that evaluates a cue's oscillators opens an
// LfoTakeScope for that cue around them. With no scope -- or on the tempo
// lock -- Once swells at the start of every cycle instead.
inline std::mutex& lfoTakeMutex() { static std::mutex m; return m; }
inline std::unordered_map<std::string, double>& lfoTakeTimes() { static std::unordered_map<std::string, double> t; return t; }
inline double& lfoTakeSecondsHere() { thread_local double s = std::numeric_limits<double>::quiet_NaN(); return s; }
inline void noteLfoCueTaken(const std::string& cueId, double showSeconds) {
  if (cueId.empty()) return;
  std::lock_guard<std::mutex> lock(lfoTakeMutex());
  lfoTakeTimes()[cueId] = showSeconds;
}
inline double lfoCueTakenAt(const std::string& cueId) {
  std::lock_guard<std::mutex> lock(lfoTakeMutex());
  const auto it = lfoTakeTimes().find(cueId);
  return it == lfoTakeTimes().end() ? std::numeric_limits<double>::quiet_NaN() : it->second;
}
struct LfoTakeScope {
  double previous;
  explicit LfoTakeScope(const std::string& cueId) : previous(lfoTakeSecondsHere()) {
    lfoTakeSecondsHere() = lfoCueTakenAt(cueId);
  }
  ~LfoTakeScope() { lfoTakeSecondsHere() = previous; }
  LfoTakeScope(const LfoTakeScope&) = delete;
  LfoTakeScope& operator=(const LfoTakeScope&) = delete;
};

// A PICTURE'S WIGGLE (Cue::geometryWiggle): the Lower Third's -- a slow bob
// and a small tilt, a 1.2 s cycle, eased in over 0.3 s from the take. The
// tilt in degrees, the lift 0-1 (the placement lifts by up to 2% of the
// target's height). Both the desk's placement and the engine's call this.
struct GeometryWiggle { float degrees = 0.0f; float lift = 0.0f; };
inline GeometryWiggle geometryWiggleAt(const std::string& cueId, double showSeconds) {
  const double taken = lfoCueTakenAt(cueId);
  const double idle = std::max(0.0, std::isfinite(taken) ? showSeconds - taken : showSeconds);
  const double w = 2.0 * 3.14159265358979 * idle / 1.2;
  const double ramp = std::clamp(idle / 0.3, 0.0, 1.0);
  return {static_cast<float>(ramp * (-1.5 + std::sin(w))), static_cast<float>(ramp * (0.5 - 0.5 * std::cos(w)))};
}

// A random 0-1 from a whole number: the same number always gives the same
// value (Steps, Wander, Stutter, Chaos), so a show repeats in rehearsal.
inline double lfoHash01(std::uint64_t n) {
  std::uint64_t h = n * 6364136223846793005ull + 1442695040888963407ull;
  h ^= h >> 33; h *= 0xff51afd7ed558ccdull; h ^= h >> 33;
  return static_cast<double>(h >> 11) / static_cast<double>(1ull << 53);
}

inline double lfoUnitValueRaw(const ParamLfo& lfo, double seconds, double beats01,
                              double audio01 = 0.0) {
  if (lfoShapeIsPhone(lfo.shape)) {
    const auto& s = lfoPhoneSignals();
    const auto& signal = lfo.shape == LfoShape::Tilt ? s.tilt : lfo.shape == LfoShape::Turn ? s.turn
                       : lfo.shape == LfoShape::Shake ? s.shake : s.mic;
    return signal.load(std::memory_order_relaxed);
  }
  if (lfo.shape == LfoShape::Audio) {
    // Rate, phase and tempo mean nothing here: the value is the sound. AUTO
    // takes the level it was handed (the reactive level, which has always
    // followed an open input); a chosen source reads its own.
    if (lfo.listen != 1 && lfo.listen != 2) return std::clamp(audio01, 0.0, 1.0);
    auto& heard = lfoAudioReadings()[static_cast<std::size_t>(lfo.listen)];
    heard.levelWanted.store(true, std::memory_order_relaxed);
    return std::clamp(static_cast<double>(heard.level.load(std::memory_order_relaxed)), 0.0, 1.0);
  }
  if (lfoShapeIsAudioBand(lfo.shape)) {
    auto& heard = lfoAudioReadings()[static_cast<std::size_t>(lfoAudioSource(lfo))];
    heard.bandsWanted.store(true, std::memory_order_relaxed);
    const std::size_t band = lfo.shape == LfoShape::AudioLow ? 0 : lfo.shape == LfoShape::AudioMid ? 1 : 2;
    return std::clamp(static_cast<double>(heard.band[band].load(std::memory_order_relaxed)), 0.0, 1.0);
  }
  if (lfoShapeIsMotion(lfo.shape)) {
    // Nor here: the value is what the camera saw.
    const int which = lfo.shape == LfoShape::Motion ? 0 : lfo.shape == LfoShape::MotionX ? 1 : 2;
    const auto& zone = lfoMotionSignals()[static_cast<std::size_t>(std::clamp(lfo.motionZone, 0, 8))];
    return std::clamp(static_cast<double>(zone[static_cast<std::size_t>(which)].load(std::memory_order_relaxed)),
                      0.0, 1.0);
  }
  if (lfo.shape == LfoShape::AudioPitch) {
    auto& heard = lfoAudioReadings()[static_cast<std::size_t>(lfoAudioSource(lfo))];
    heard.pitchWanted.store(true, std::memory_order_relaxed);
    return static_cast<double>(heard.pitch.load(std::memory_order_relaxed));
  }
  if (lfoShapeIsMidi(lfo.shape)) {
    // And here: the value is what the controller sent.
    const LfoMidiChannel& c = lfoMidiSignals()[static_cast<std::size_t>(std::clamp(lfo.midiChannel, 0, 16))];
    switch (lfo.shape) {
      case LfoShape::MidiNote: return static_cast<double>(c.note.load(std::memory_order_relaxed));
      case LfoShape::MidiVelocity: return static_cast<double>(c.velocity.load(std::memory_order_relaxed));
      case LfoShape::MidiPressure: return static_cast<double>(c.pressure.load(std::memory_order_relaxed));
      default:
        return static_cast<double>(
          c.cc[static_cast<std::size_t>(std::clamp(lfo.midiNumber, 0, 127))].load(std::memory_order_relaxed));
    }
  }
  double phase = 0.0;
  if (lfo.beatSync) {
    const double cycle = std::max(0.25, static_cast<double>(lfo.beats));
    phase = beats01 / cycle;
  } else {
    phase = seconds * std::max(0.001, static_cast<double>(lfo.rateHz));
  }
  phase += lfo.phase;
  phase -= std::floor(phase);
  switch (lfo.shape) {
    case LfoShape::Triangle:
      return phase < 0.5 ? phase * 2.0 : 2.0 - phase * 2.0;
    case LfoShape::Saw:
      return phase;
    case LfoShape::Ramp:
      return 1.0 - phase;
    case LfoShape::Square:
      return phase < 0.5 ? 0.0 : 1.0;
    case LfoShape::Sample: {
      // One value per cycle, held. Hashed from the cycle NUMBER rather than
      // drawn from a generator, so it is the same every time the show reaches
      // the same moment -- a random that changes between rehearsal and
      // performance is not usable.
      const std::uint64_t cycle = static_cast<std::uint64_t>(
        std::floor(lfo.beatSync ? beats01 / std::max(0.25, static_cast<double>(lfo.beats))
                                : seconds * std::max(0.001, static_cast<double>(lfo.rateHz))));
      std::uint64_t h = cycle * 6364136223846793005ull + 1442695040888963407ull;
      h ^= h >> 33; h *= 0xff51afd7ed558ccdull; h ^= h >> 33;
      return static_cast<double>(h >> 11) / static_cast<double>(1ull << 53);
    }
    case LfoShape::Drawn: {
      // Linear between the two nearest samples, and the last point wraps to
      // the first -- a drawn cycle has to JOIN, or every repeat is a step.
      const double pos = phase * ParamLfo::kLfoCurvePoints;
      const int i0 = static_cast<int>(pos) % ParamLfo::kLfoCurvePoints;
      const int i1 = (i0 + 1) % ParamLfo::kLfoCurvePoints;
      const double frac = pos - std::floor(pos);
      const double a = static_cast<double>(lfo.curve[static_cast<std::size_t>(i0)]);
      const double b = static_cast<double>(lfo.curve[static_cast<std::size_t>(i1)]);
      return std::clamp(a + (b - a) * frac, 0.0, 1.0);
    }
    case LfoShape::Wander: {
      // Glides from one held random value to the next: Steps, smoothed.
      const double k = std::floor(lfo.beatSync ? beats01 / std::max(0.25, static_cast<double>(lfo.beats))
                                               : seconds * std::max(0.001, static_cast<double>(lfo.rateHz)));
      const double a = lfoHash01(static_cast<std::uint64_t>(static_cast<std::int64_t>(k)));
      const double b = lfoHash01(static_cast<std::uint64_t>(static_cast<std::int64_t>(k) + 1));
      const double e = phase * phase * (3.0 - 2.0 * phase);
      return a + (b - a) * e;
    }
    case LfoShape::Pulse: {
      const double a = std::clamp(static_cast<double>(lfo.amount), 0.0, 1.0);
      const double width = 0.02 + 0.96 * a * a;   // the middle: on a quarter of the cycle
      return phase < width ? 1.0 : 0.0;
    }
    case LfoShape::Bounce:
      return std::sin(phase * 3.141592653589793);
    case LfoShape::Spring: {
      // Jumps to 1 and rings round it, then jumps again next cycle. Scaled so
      // the first overshoot just reaches the top.
      const double a = std::clamp(static_cast<double>(lfo.amount), 0.0, 1.0);
      const double w = 10.0 + 30.0 * a, damp = 9.0 - 6.0 * a;
      const double v = 1.0 - std::exp(-damp * phase) * std::cos(w * phase);
      const double peak = 1.0 + std::exp(-damp * 3.141592653589793 / w);
      return std::clamp(v / peak, 0.0, 1.0);
    }
    case LfoShape::Heartbeat: {
      auto beat = [&](double at, double width) { const double d = phase - at; return std::exp(-(d * d) / width); };
      return std::min(1.0, beat(0.12, 0.0018) + 0.7 * beat(0.30, 0.0025));
    }
    case LfoShape::Breathe: {
      auto ease = [](double x) { return x * x * (3.0 - 2.0 * x); };
      return phase < 0.35 ? ease(phase / 0.35) : phase < 0.5 ? 1.0
           : phase < 0.85 ? 1.0 - ease((phase - 0.5) / 0.35) : 0.0;
    }
    case LfoShape::Stairs: {
      const int n = lfoStairSteps(lfo.amount);
      return std::floor(phase * n) / static_cast<double>(n - 1);
    }
    case LfoShape::Rise:
      return (std::exp(3.0 * phase) - 1.0) / (std::exp(3.0) - 1.0);
    case LfoShape::Fall:
      return (std::exp(-4.0 * phase) - std::exp(-4.0)) / (1.0 - std::exp(-4.0));
    case LfoShape::Stutter: {
      // Sixteen slots a cycle, each on or off by a hash: amount is how many are on.
      const double k = std::floor((lfo.beatSync ? beats01 / std::max(0.25, static_cast<double>(lfo.beats))
                                                : seconds * std::max(0.001, static_cast<double>(lfo.rateHz))) * 16.0);
      const double on = 0.1 + 0.8 * std::clamp(static_cast<double>(lfo.amount), 0.0, 1.0);
      return lfoHash01(static_cast<std::uint64_t>(static_cast<std::int64_t>(k)) ^ 0x9e3779b97f4a7c15ull) < on ? 1.0 : 0.0;
    }
    case LfoShape::Chaos: {
      // The logistic map at the edge of order (r = 3.8285: long calm
      // stretches broken by wild bursts), one step a cycle, glided between.
      // Restarted from a hashed seed every 64 steps, so a value never takes
      // more than 64 iterations to find and the same moment always gives
      // the same number.
      const double c = lfo.beatSync ? beats01 / std::max(0.25, static_cast<double>(lfo.beats))
                                    : seconds * std::max(0.001, static_cast<double>(lfo.rateHz));
      const std::int64_t k = static_cast<std::int64_t>(std::floor(c));
      auto at = [](std::int64_t step) {
        const std::int64_t block = step >= 0 ? step / 64 : (step - 63) / 64;
        double x = 0.2 + 0.6 * lfoHash01(static_cast<std::uint64_t>(block) * 2654435761ull + 17ull);
        for (std::int64_t i = block * 64; i < step; ++i) x = 3.8285 * x * (1.0 - x);
        return x;
      };
      const double a = at(k), b = at(k + 1);
      const double e = phase * phase * (3.0 - 2.0 * phase);
      return std::clamp(a + (b - a) * e, 0.0, 1.0);
    }
    case LfoShape::Once: {
      // From the TAKE: one swell lasting one cycle, then still until the
      // cue is taken again.
      const double taken = lfoTakeSecondsHere();
      if (!lfo.beatSync && std::isfinite(taken)) {
        const double e = (seconds - taken) * std::max(0.001, static_cast<double>(lfo.rateHz));
        return e >= 0.0 && e < 1.0 ? std::sin(e * 3.141592653589793) : 0.0;
      }
      // On the tempo lock (or where no cue is known): one swell in the first
      // 40% of each cycle, then still -- once a bar.
      return phase < 0.4 ? std::sin(phase / 0.4 * 3.141592653589793) : 0.0;
    }
    case LfoShape::Clock: {
      // The time of day on this computer: a second hand, a minute hand or
      // an hour hand (a 12-hour face). Rate and tempo do not apply.
      const auto now = std::chrono::system_clock::now();
      const std::time_t tt = std::chrono::system_clock::to_time_t(now);
      std::tm local {};
#ifdef _WIN32
      localtime_s(&local, &tt);
#else
      localtime_r(&tt, &local);
#endif
      const double ms = static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(
                          now.time_since_epoch()).count() % 1000) / 1000.0;
      const double sec = local.tm_sec + ms;
      switch (lfoClockHand(lfo.amount)) {
        case 0: return sec / 60.0;
        case 1: return (local.tm_min + sec / 60.0) / 60.0;
        default: return ((local.tm_hour % 12) + local.tm_min / 60.0 + sec / 3600.0) / 12.0;
      }
    }
    case LfoShape::Sine:
    default:
      return 0.5 - 0.5 * std::cos(phase * 6.283185307179586);
  }
}

// The wave this frame, 0-1, within the LFO's limits (ParamLfo::lo / hi).
// Every LFO in the program is read through here, so the limits hold for
// effect parameters, geometry, colour turns and lighting alike.
inline double lfoUnitValue(const ParamLfo& lfo, double seconds, double beats01,
                           double audio01 = 0.0) {
  const double unit = lfoUnitValueRaw(lfo, seconds, beats01, audio01);
  if (lfo.lo <= 0.0005f && lfo.hi >= 0.9995f) return unit;   // no limits: exactly as before
  const double lo = std::clamp(static_cast<double>(std::min(lfo.lo, lfo.hi)), 0.0, 1.0);
  const double hi = std::clamp(static_cast<double>(std::max(lfo.lo, lfo.hi)), 0.0, 1.0);
  return lo + unit * (hi - lo);
}

// The value a parameter actually takes this frame.
//
// Centred on what the operator set, so switching an LFO on does not jump the
// picture, and clamped because every parameter here is 0-1. Near the ends of
// the range the swing is necessarily lopsided; that is better than either
// moving the centre or refusing to oscillate.
inline float lfoApply(const ParamLfo& lfo, float base, double seconds,
                      double beats01, double audio01 = 0.0) {
  if (!lfo.on) {
    return base;
  }
  const double unit = lfoUnitValue(lfo, seconds, beats01, audio01);
  if (lfoShapeIsOneSided(lfo.shape)) {
    // ONE-SIDED, UPWARD. Silence must leave the parameter exactly where the
    // operator set it -- a centred swing would push it DOWN in every quiet
    // moment, so the look they built would only ever be seen during a loud
    // one. Sound pushes it up by as much as the depth, and no further.
    const double out = static_cast<double>(base) + unit * static_cast<double>(lfo.depth);
    return static_cast<float>(out < 0.0 ? 0.0 : (out > 1.0 ? 1.0 : out));
  }
  const double swing = (unit - 0.5) * 2.0 * static_cast<double>(lfo.depth);
  const double out = static_cast<double>(base) + swing * 0.5;
  return static_cast<float>(out < 0.0 ? 0.0 : (out > 1.0 ? 1.0 : out));
}

// lfoApply for an angle (cueEffectParamIsTurn): the same swing, wrapped round
// into 0-1 instead of held at the ends, so it can turn for ever.
inline float lfoApplyTurn(const ParamLfo& lfo, float base, double seconds,
                          double beats01, double audio01 = 0.0) {
  if (!lfo.on) {
    return base;
  }
  const double unit = lfoUnitValue(lfo, seconds, beats01, audio01);
  const double out = lfoShapeIsOneSided(lfo.shape)
    ? static_cast<double>(base) + unit * static_cast<double>(lfo.depth)
    : static_cast<double>(base) + (unit - 0.5) * static_cast<double>(lfo.depth);
  return static_cast<float>(out - std::floor(out));
}

// THE SHOW'S LFO CLOCK, for the oscillators evaluated off the main thread.
//
// The app samples one clock per frame (sampleLfoClock) so the preview and the
// output read the same moment. A generator drawn on an engine thread -- the
// Moire source -- reads the same sample from here rather than taking a second
// clock of its own, which would let its oscillators disagree with the effect
// LFOs on the same cue.
struct LfoClockSample {
  double seconds = 0.0;
  double beats = 0.0;
  double audio01 = 0.0;
};
// One lock round the three values, so a reader on an engine thread never
// takes the seconds of one sample with the beats of the next (Codex audit #8).
// Taken once per frame by the writer and once per generated frame by each
// reader: nothing here is contended enough to matter.
inline std::mutex& lfoClockMutex() { static std::mutex m; return m; }
inline LfoClockSample& lfoClockSlot() { static LfoClockSample s; return s; }
inline bool& lfoClockPublished() { static bool published = false; return published; }
inline void publishLfoClock(double seconds, double beats, double audio01) {
  std::lock_guard<std::mutex> lock(lfoClockMutex());
  lfoClockSlot() = {seconds, beats, audio01};
  lfoClockPublished() = true;
}
// THE PROGRAMME'S WAVEFORM, for a generator that draws the sound itself (the
// Sutekh Time Tunneller's scopes). The latest chunk the focused playlist
// played, mono, -1..1; published once a frame beside the clock.
inline std::mutex& programWaveMutex() { static std::mutex m; return m; }
inline std::vector<float>& programWaveSlot() { static std::vector<float> w; return w; }
inline void publishProgramWave(const std::int16_t* interleaved, std::size_t frames, int channels) {
  std::lock_guard<std::mutex> lock(programWaveMutex());
  std::vector<float>& w = programWaveSlot();
  w.resize(frames);
  const int ch = std::max(1, channels);
  for (std::size_t i = 0; i < frames; ++i) {
    float acc = 0.0f;
    for (int c = 0; c < ch; ++c) acc += interleaved[i * static_cast<std::size_t>(ch) + static_cast<std::size_t>(c)];
    w[i] = acc / (32768.0f * static_cast<float>(ch));
  }
}
inline void readProgramWave(std::vector<float>& out) {
  std::lock_guard<std::mutex> lock(programWaveMutex());
  out = programWaveSlot();
}
// A thread can take the clock for itself. RENDER TO FILE steps the show's time
// by exact frames on its own worker thread, and the live loop keeps publishing
// wall time on every tick: without a clock of its own the render would read
// whichever of the two wrote last. Null on every thread but a render worker.
inline const LfoClockSample*& lfoClockThreadOverride() {
  static thread_local const LfoClockSample* clock = nullptr;
  return clock;
}
// An app that never publishes (a tool, or Pocket and Mini before they did)
// gets wall time at a steady 120 beats a minute rather than a clock stuck at
// zero, which froze every oscillator that read it.
inline LfoClockSample readLfoClock() {
  if (const LfoClockSample* own = lfoClockThreadOverride()) return *own;
  {
    std::lock_guard<std::mutex> lock(lfoClockMutex());
    if (lfoClockPublished()) return lfoClockSlot();
  }
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  return {seconds, seconds * 2.0, 0.0};
}

}  // namespace deckboy::effects

#endif  // DECKBOY_CORE_PARAM_LFO_HPP
