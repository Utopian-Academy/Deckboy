// cue_effects.hpp — the per-cue effect stack.
//
// pixel_effects.hpp already carried chroma key and the colour controls, which
// are per-cue effects in everything but name. This adds the ORDERED, operator
// -built stack on top of them: a list of {kind, amount, params} on the Cue,
// applied in the order the operator arranged it.
//
// WHERE THIS RUNS, and why it is allowed to run at full raster:
//
// The video synth's CRT stage cost 23ms a frame at 4K until it was moved to
// the internal raster, and that lesson has to be respected here. The rule that
// came out of it is per-EFFECT, not per-stack:
//
//   - A single-pass per-pixel operation (invert, posterise, threshold, grain,
//     vignette, scanlines, dither) reads one pixel and writes one pixel. At 4K
//     that is 8.3M iterations of a few arithmetic ops -- real, but linear and
//     unavoidable, and downscaling first would soften a colour grade for no
//     reason. These run at full raster.
//   - Anything with a WINDOW or an ITERATION (blur, bloom, sort, seam carve,
//     flow) must compute its field or its kernel on a small buffer and apply
//     the result at full resolution. Those are the ones that killed the CRT.
//
// Only the first group is implemented here. The second gets its own file when
// it arrives, so the distinction stays visible rather than becoming a comment
// nobody reads.
#ifndef DECKBOY_CORE_CUE_EFFECTS_HPP
#define DECKBOY_CORE_CUE_EFFECTS_HPP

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
#include <cstdio>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <memory>
#include <optional>
#include <vector>

#include "../engine/motion_field.hpp"
#if defined(DECKBOY_EXPERIMENTAL_PICKUP_TUBE)
#include "pickup_tube.hpp"
#endif
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL
#include "tape_physical.hpp"
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS
#include "rsmps_kuwahara.hpp"
#include "rsmps_droste.hpp"
#endif

namespace deckboy::effects {

enum class CueEffectKind : int {
  None = 0,
  Invert,
  Posterise,
  Solarise,
  Threshold,
  Vignette,
  Grain,
  Scanlines,
  ChannelOffset,
  TemporalDither,
  MotionPuppet,
  Datamosh,
  PixelSort,
  BlockGlitch,
  PolarWarp,
  LumaDisplace,
  Ripple,
  Kaleidoscope,
  DyeAdvect,
  ReactionBloom,
  Relativistic,
  Caustics,
  Feedback,
  Schlieren,
  Chladni,
  Wavefront,
  Crystallise,
  Scotopic,
  GrainFlow,
  TextMode,
  // Six added 2026-09-05.
  SlitScan,
  Ferrofluid,
  Shatter,
  EdgeIgnite,
  Relight,
  DepthSplit,
  // Added 2026-09-10. NOT the Datamosh above, which is the codec trick: that
  // one withholds keyframes so the DECODER smears, which needs a transcode
  // first and only ever works on a file. This computes the same look per
  // frame — estimate where the picture moved, drag the held picture along
  // that motion instead of drawing the new one — so it runs live on a camera,
  // an NDI feed, a browser page or the video synth, and sits on a knob.
  MotionMosh,
  // Added 2026-09-17. The two halves of one idea: a picture is a stream of
  // bytes and so is a sound, so each can be run through the other's machinery.
  // Databend plays the frame INTO an audio chain -- delay, feedback, filter,
  // wavefolder -- and paints what comes back. Audioprint does the reverse and
  // draws the deck's own played audio through the picture. Put one of each in a
  // chain, with an audio effect whose picture-reading is turned on, and the
  // loop closes: sound bends the picture, picture bends the sound.
  Databend,
  Audioprint,
  // Added 2026-09-24. Time as a third dimension: the last few seconds kept
  // as a block of pictures -- width, height, time -- and drawn as a solid
  // turning in space. The face towards you is now; the sides are the same
  // moments seen edge-on, so everything that moved is a streak through time.
  TimeCube,
  // Added 2026-09-26. The loop that changes colour and melts: video feedback
  // with a hue turn and a warp applied on every pass, rather than the plain
  // affine step Feedback takes. Separate from Feedback because Feedback's
  // four parameters are all spoken for and re-meaning one would restage every
  // show that uses it.
  FeedbackBloom,
  // Added 2026-09-30. The grading basics, asked for as "we have effects
  // totally unheard of, but not the basics like levels and curves". Both
  // ARRIVE NEUTRAL (A=0.5, B=C=D=0 is the identity), so adding one changes
  // nothing until a slider moves -- which is what a grading tool should do.
  Levels,
  Curves,
  // Added 2026-10-28, asked for as "basic colour change effect": turn every
  // colour round the wheel, tint the picture toward one colour, or wash it
  // out to black and white. Arrives neutral like the two above.
  Colour,
  // Added 2026-10-29: the basics other video software has and this did not
  // ("are there any other basic video effects ... deckboy is missing besides
  // colour replace?"). Unlike the grading three they arrive DOING something
  // at A=0.5, B=C=D=0, as an effect picked from a list should.
  ColourReplace,
  Blur,
  Sharpen,
  Glow,
  Mirror,
  Mosaic,
  Edges,
  LumaKey,
  Strobe,
  // Added 2026-11-04, James's "melter" from his Max patch: where the picture
  // moves it is drawn fresh, and where it is still the picture HOLDS what
  // was there, so whatever moves leaves itself behind. The motion is read on
  // a grid that runs from fine to the patch's chunky 40 x 30.
  MotionTrails,
  // Added 2026-11-13 (James: "custom animated stereograms or turn things into
  // them"). The picture's brightness as DEPTH, drawn as a random-dot
  // stereogram: look through the screen and the picture floats out in 3D.
  // An effect rather than a source, so any cue -- a video, a camera, a Text
  // cue, a drawing -- becomes one.
  Stereogram,
  // Added 2026-11-13 (James: "love all", board 4P4zHNp7AP1K5FJMnetFdk).
  // The picture holds and drips run out of it: a few channels, pinched into
  // necks with glossy heads.
  Melt,
  // VHS from its causes: tape age, head wear, tracking, deck age, colour-
  // under, copies, tape speed, interference. Our own model.
  Tape,
  // Added 2026-11-14, after a circuit-bent video enhancer James sent (Lullaby
  // Machines): brightness as a few loud false colours that drift, colour held
  // on a coarse grid so it floods past edges, a bent filter's ringing as fine
  // stripes after every edge, and sync tears. Also a SOURCE: the shipped
  // shader deckboy_circuit_bend.fs bends a picture of its own.
  CircuitBend,
  // Added 2026-11-23 (James: "a bit like ripple but just subtle slow sexy
  // motion, sometimes barely perceptible"; on a checkerboard "you cant tell
  // if its your eyes or not"). The picture swells and settles on a slow,
  // uneven breath, with a soft swell drifting through it.
  Breath,
  // MEGA RIPPLE (board BBfda3Tf, James 2026-11-25: "i'm more interested in the
  // ripple"; the name came off a simulated die). Real ripples on the picture:
  // rain, taps from Companion or MIDI (RIPPLE DROP), rings that spread and
  // cross; the picture seen through them, bent and glinting, flowing and
  // melting underneath if asked.
  MegaRipple,
  // SUPER RIPPLE (James 2026-11-27 "one big fluidy/smoky ripple like" in the
  // video he sent, not raindrops; 2026-12-10: "the molten", "more gaseous and
  // nebulous like smoke", "faster with speed control"). The picture goes
  // molten: pulled along a billowing flow (a warp of a warp, so it rolls like
  // smoke), lit as a liquid surface, with a slow wave rolling through.
  SuperRipple,
  // LIGHT SWEEP (James 2026-12-20: "Is there a cc light sweep like effect as
  // well? If not, why not?"). A band of light crossing the picture at an
  // angle, over and over or once from the take, lighting only what is there:
  // on a title it runs along the letters and leaves the clear parts clear.
  LightSweep,
  // GPU-only motion-driven feedback; old MotionMosh is untouched.
  FlowMosh,
  Kuwahara,
  Droste,
  PickupTube = 65,
  TapePhysical = 66,
  Count,
};

inline bool cueEffectSelectable(CueEffectKind kind) {
#if !defined(DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL)
  if(kind==CueEffectKind::TapePhysical)return false;
#endif
#if !defined(DECKBOY_EXPERIMENTAL_PICKUP_TUBE)
  if(kind==CueEffectKind::PickupTube)return false;
#endif
#if !defined(DECKBOY_EXPERIMENTAL_RSMPS_GPU)
  if(kind==CueEffectKind::Kuwahara||kind==CueEffectKind::Droste)return false;
#else
  (void)kind;
#endif
  return true;
}
inline const char* cueEffectLabel(CueEffectKind kind) {
  switch (kind) {
    case CueEffectKind::Invert:         return "invert";
    case CueEffectKind::Posterise:      return "posterise";
    case CueEffectKind::Solarise:       return "solarise";
    case CueEffectKind::Threshold:      return "threshold";
    case CueEffectKind::Vignette:       return "vignette";
    case CueEffectKind::Grain:          return "grain";
    case CueEffectKind::Scanlines:      return "scanlines";
    case CueEffectKind::ChannelOffset:  return "rgb split";
    case CueEffectKind::TemporalDither: return "temporal dither";
    case CueEffectKind::MotionPuppet:   return "motion puppet";
    case CueEffectKind::Datamosh:       return "datamosh";
    case CueEffectKind::PixelSort:      return "pixel sort";
    case CueEffectKind::BlockGlitch:    return "block glitch";
    case CueEffectKind::PolarWarp:      return "polar warp";
    case CueEffectKind::LumaDisplace:   return "luma displace";
    case CueEffectKind::Ripple:         return "ripple";
    case CueEffectKind::Kaleidoscope:   return "kaleidoscope";
    case CueEffectKind::DyeAdvect:      return "dye advect";
    case CueEffectKind::ReactionBloom:  return "reaction bloom";
    case CueEffectKind::Relativistic:   return "lightspeed";
    case CueEffectKind::Caustics:       return "caustics";
    case CueEffectKind::Feedback:       return "feedback";
    case CueEffectKind::FeedbackBloom:  return "feedback bloom";
    case CueEffectKind::Schlieren:      return "schlieren";
    case CueEffectKind::Chladni:        return "chladni";
    case CueEffectKind::Wavefront:      return "wavefront";
    case CueEffectKind::Crystallise:    return "crystallise";
    case CueEffectKind::Scotopic:       return "night eyes";
    case CueEffectKind::GrainFlow:      return "grain flow";
    case CueEffectKind::TextMode:       return "text mode";
    case CueEffectKind::SlitScan:       return "slit scan";
    case CueEffectKind::Ferrofluid:     return "ferrofluid";
    case CueEffectKind::Shatter:        return "shatter";
    case CueEffectKind::EdgeIgnite:     return "edge ignite";
    case CueEffectKind::Relight:        return "relight";
    case CueEffectKind::DepthSplit:     return "depth split";
    case CueEffectKind::MotionMosh:     return "motion mosh";
    case CueEffectKind::FlowMosh:      return "flow mosh";
    case CueEffectKind::Databend:       return "databend";
    case CueEffectKind::Audioprint:     return "audioprint";
    case CueEffectKind::TimeCube:       return "time cube";
    case CueEffectKind::Levels:         return "levels";
    case CueEffectKind::Curves:         return "curves";
    case CueEffectKind::Colour:         return "colour";
    case CueEffectKind::ColourReplace:  return "colour replace";
    case CueEffectKind::Blur:           return "blur";
    case CueEffectKind::Sharpen:        return "sharpen";
    case CueEffectKind::Glow:           return "glow";
    case CueEffectKind::Mirror:         return "mirror";
    case CueEffectKind::Mosaic:         return "mosaic";
    case CueEffectKind::Edges:          return "edges";
    case CueEffectKind::LumaKey:        return "luma key";
    case CueEffectKind::Strobe:         return "strobe";
    case CueEffectKind::MotionTrails:   return "motion trails";
    case CueEffectKind::Stereogram:     return "stereogram";
    case CueEffectKind::Melt:           return "melt";
    case CueEffectKind::Tape:           return "tape";
    case CueEffectKind::TapePhysical:   return "tape physical";
    case CueEffectKind::CircuitBend:    return "circuit bend";
    case CueEffectKind::Breath:         return "breath";
    case CueEffectKind::MegaRipple:     return "mega ripple";
    case CueEffectKind::SuperRipple:    return "super ripple";
    case CueEffectKind::LightSweep:     return "light sweep";
    case CueEffectKind::Kuwahara:       return "kuwahara";
    case CueEffectKind::Droste:         return "infinite zoom";
    case CueEffectKind::PickupTube:     return "pickup tube";
    default:                            return "none";
  }
}

// Serialised token. NOT the label: labels are for operators and may be
// reworded, tokens are in saved shows and may not.
inline const char* cueEffectToken(CueEffectKind kind) {
  switch (kind) {
    case CueEffectKind::Invert:         return "invert";
    case CueEffectKind::Posterise:      return "posterise";
    case CueEffectKind::Solarise:       return "solarise";
    case CueEffectKind::Threshold:      return "threshold";
    case CueEffectKind::Vignette:       return "vignette";
    case CueEffectKind::Grain:          return "grain";
    case CueEffectKind::Scanlines:      return "scanlines";
    case CueEffectKind::ChannelOffset:  return "channel_offset";
    case CueEffectKind::TemporalDither: return "temporal_dither";
    case CueEffectKind::MotionPuppet:   return "motion_puppet";
    case CueEffectKind::Datamosh:       return "datamosh";
    case CueEffectKind::PixelSort:      return "pixel_sort";
    case CueEffectKind::BlockGlitch:    return "block_glitch";
    case CueEffectKind::PolarWarp:      return "polar_warp";
    case CueEffectKind::LumaDisplace:   return "luma_displace";
    case CueEffectKind::Ripple:         return "ripple";
    case CueEffectKind::Kaleidoscope:   return "kaleidoscope";
    case CueEffectKind::DyeAdvect:      return "dye_advect";
    case CueEffectKind::ReactionBloom:  return "reaction_bloom";
    case CueEffectKind::Relativistic:   return "relativistic";
    case CueEffectKind::Caustics:       return "caustics";
    case CueEffectKind::Feedback:       return "feedback";
    case CueEffectKind::FeedbackBloom:  return "feedback_bloom";
    case CueEffectKind::Schlieren:      return "schlieren";
    case CueEffectKind::Chladni:        return "chladni";
    case CueEffectKind::Wavefront:      return "wavefront";
    case CueEffectKind::Crystallise:    return "crystallise";
    case CueEffectKind::Scotopic:       return "scotopic";
    case CueEffectKind::GrainFlow:      return "grain_flow";
    case CueEffectKind::TextMode:       return "text_mode";
    case CueEffectKind::SlitScan:       return "slit_scan";
    case CueEffectKind::Ferrofluid:     return "ferrofluid";
    case CueEffectKind::Shatter:        return "shatter";
    case CueEffectKind::EdgeIgnite:     return "edge_ignite";
    case CueEffectKind::Relight:        return "relight";
    case CueEffectKind::DepthSplit:     return "depth_split";
    case CueEffectKind::MotionMosh:     return "motion_mosh";
    case CueEffectKind::FlowMosh:      return "flow_mosh";
    case CueEffectKind::Databend:       return "databend";
    case CueEffectKind::Audioprint:     return "audioprint";
    case CueEffectKind::TimeCube:       return "time_cube";
    case CueEffectKind::Levels:         return "levels";
    case CueEffectKind::Curves:         return "curves";
    case CueEffectKind::Colour:         return "colour";
    case CueEffectKind::ColourReplace:  return "colour_replace";
    case CueEffectKind::Blur:           return "blur";
    case CueEffectKind::Sharpen:        return "sharpen";
    case CueEffectKind::Glow:           return "glow";
    case CueEffectKind::Mirror:         return "mirror";
    case CueEffectKind::Mosaic:         return "mosaic";
    case CueEffectKind::Edges:          return "edges";
    case CueEffectKind::LumaKey:        return "luma_key";
    case CueEffectKind::Strobe:         return "strobe";
    case CueEffectKind::MotionTrails:   return "motion_trails";
    case CueEffectKind::Stereogram:     return "stereogram";
    case CueEffectKind::Melt:           return "melt";
    case CueEffectKind::Tape:           return "tape";
    case CueEffectKind::TapePhysical:   return "tape_physical";
    case CueEffectKind::CircuitBend:    return "circuit_bend";
    case CueEffectKind::Breath:         return "breath";
    case CueEffectKind::MegaRipple:     return "mega_ripple";
    case CueEffectKind::SuperRipple:    return "super_ripple";
    case CueEffectKind::LightSweep:     return "light_sweep";
    case CueEffectKind::Kuwahara:       return "kuwahara";
    case CueEffectKind::Droste:         return "droste";
    case CueEffectKind::PickupTube:     return "pickup_tube";
    default:                            return "none";
  }
}

// Whether this effect looks DIFFERENT from one frame to the next on an
// unchanging picture.
//
// This matters because a still cue decodes exactly one frame, and both render
// paths skip re-applying the stack when the source frame has not changed. An
// effect that advances with time therefore ran once on a still and froze --
// grain that does not move, a ripple standing perfectly still, and caustics and
// feedback, whose entire subject is motion, reduced to one arbitrary frame of
// themselves. The gate is right for the effects it was written for; it just
// cannot know about these.
//
// Two ways an effect can move: it reads ctx.frameIndex, or it carries state
// between calls. Both are listed here, and tools/check_effects_offline.py
// --animation renders each effect at nine frame indices and fails if this list
// disagrees with what the pixels do -- so a new effect cannot be misfiled here
// without something saying so.
inline bool cueEffectKindAnimates(CueEffectKind kind) {
  switch (kind) {
    // Advance with the frame index.
    case CueEffectKind::Grain:
    case CueEffectKind::TemporalDither:
    case CueEffectKind::BlockGlitch:
    case CueEffectKind::Ripple:
    case CueEffectKind::Caustics:
    // Carry state between calls, so they move without reading the index.
    case CueEffectKind::Feedback:
    case CueEffectKind::FeedbackBloom:
    case CueEffectKind::Scotopic:
    case CueEffectKind::MotionPuppet:
    // Phrases move on their own clock and the cell corruption re-rolls every
    // frame, so a still cue must keep re-rendering or the screen freezes.
    case CueEffectKind::TextMode:
    // Slit scan and shatter carry a frame between calls; the other four are
    // driven by the frame index, so a still cue must keep re-rendering or they
    // freeze in place.
    case CueEffectKind::SlitScan:
    case CueEffectKind::Ferrofluid:
    case CueEffectKind::Shatter:
    case CueEffectKind::EdgeIgnite:
    case CueEffectKind::Relight:
    case CueEffectKind::DepthSplit:
    // Motion mosh holds both the previous input and the smeared picture
    // between calls, so it keeps evolving on a still cue — which is most of
    // the point: a held frame smears into itself rather than sitting there.
    case CueEffectKind::MotionMosh:
    case CueEffectKind::FlowMosh:
#if defined(DECKBOY_EXPERIMENTAL_RSMPS_GPU) || defined(DECKBOY_EXPERIMENTAL_RSMPS_CPU_ORACLE)
    case CueEffectKind::Droste:
#endif
#if defined(DECKBOY_EXPERIMENTAL_PICKUP_TUBE)
    case CueEffectKind::PickupTube:
#endif
    // Databend re-bends every frame from the frame index, so a held still
    // keeps moving; audioprint follows the sound, which moves whatever the
    // picture is doing.
    case CueEffectKind::Databend:
    case CueEffectKind::Audioprint:
    // The time cube holds the recent frames, so it keeps changing while the
    // picture does and must re-run on every frame.
    case CueEffectKind::TimeCube:
    // A strobe on a still is still a strobe: it flashes on the clock.
    case CueEffectKind::Strobe:
    // Holds the picture it has built and the last frame's motion grid.
    case CueEffectKind::MotionTrails:
    // Its dots re-roll with the frame when "dots move" is up.
    case CueEffectKind::Stereogram:
    // Holds what has dripped, and keeps dripping on a still.
    case CueEffectKind::Melt:
    // The tape's wobble, noise and dropouts move with the frame.
    case CueEffectKind::Tape:
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL
    case CueEffectKind::TapePhysical:
#endif
    // Its colours drift and its tears move with the frame.
    case CueEffectKind::CircuitBend:
    // It breathes on the clock.
    case CueEffectKind::Breath:
    // Its water keeps moving between frames.
    case CueEffectKind::MegaRipple:
    // It flows on the clock.
    case CueEffectKind::SuperRipple:
    // Its band crosses on the clock.
    case CueEffectKind::LightSweep:
      return true;
    default:
      return false;
  }
}

// What an effect's shaping parameters MEAN, or null when it has no such slot.
//
// `which` is 0-3 for paramA-paramD. Naming them here rather than in the
// inspector keeps the meaning next to the code that reads it, so a parameter
// cannot be repurposed without the label moving with it.
//
// Read the neutral-value note on CueEffect before adding one: A=0.5, B=0, C=0,
// D=0 must reproduce what the effect did before the parameter existed.
// THE COLOUR CHIPS. Two kinds of slot take a colour from the picker:
//
// A HUE slot is an ordinary 0-1 parameter that means a place round the colour
// wheel from red. The chip shows that hue fully saturated and the picker sets
// the slot to the hue of whatever it picks, so the slider and its LFO keep
// working and a picked navy and a picked sky blue land on the same blue --
// which is right for these, because they keep the picture's own shading.
inline bool cueEffectParamIsHue(CueEffectKind kind, int which) {
  switch (kind) {
    case CueEffectKind::Colour:        return which == 2;
    case CueEffectKind::ColourReplace: return which == 0 || which == 2;
    default:                           return false;
  }
}

// The WHOLE-colour slot: the effect's CueEffect::colour, whose chip sits on
// this parameter's row because that slider shades it. -1 for an effect with
// none.
inline int cueEffectColourSlot(CueEffectKind kind) {
  switch (kind) {
    case CueEffectKind::Strobe: return 1;   // flash to: the colour, toward black
    case CueEffectKind::LightSweep: return 5;   // tint: the light's colour, from white
    case CueEffectKind::Edges:  return 2;   // line colour: the colour, toward the picture's
    default:                    return -1;
  }
}

// The hue (0-1 from red) of an 0xRRGGBB colour, or -1 for a grey, which has
// none. The inverse of the fully saturated wheel the hue effects draw from.
inline double colourHue01(std::uint32_t rgb) {
  const double r = ((rgb >> 16) & 0xFF) / 255.0;
  const double g = ((rgb >> 8) & 0xFF) / 255.0;
  const double b = (rgb & 0xFF) / 255.0;
  const double mx = std::max({r, g, b});
  const double mn = std::min({r, g, b});
  const double d = mx - mn;
  if (d <= 1e-6) return -1.0;
  double h = mx == r ? std::fmod((g - b) / d, 6.0) : mx == g ? (b - r) / d + 2.0 : (r - g) / d + 4.0;
  h /= 6.0;
  return h < 0.0 ? h + 1.0 : h;
}

// The fully saturated colour at a hue (0-1 from red), as the hue effects use it.
inline std::uint32_t hueColour(double hue01) {
  const double sector = (hue01 - std::floor(hue01)) * 6.0;
  const double f = sector - std::floor(sector);
  double r = 1.0, g = 0.0, b = 0.0;
  switch (static_cast<int>(std::floor(sector)) % 6) {
    case 0: r = 1.0; g = f; b = 0.0; break;
    case 1: r = 1.0 - f; g = 1.0; b = 0.0; break;
    case 2: r = 0.0; g = 1.0; b = f; break;
    case 3: r = 0.0; g = 1.0 - f; b = 1.0; break;
    case 4: r = f; g = 0.0; b = 1.0; break;
    default: r = 1.0; g = 0.0; b = 1.0 - f; break;
  }
  const auto byte = [](double v) { return static_cast<std::uint32_t>(std::lround(v * 255.0)); };
  return (byte(r) << 16) | (byte(g) << 8) | byte(b);
}

// A parameter that is an ANGLE over a whole turn: 0 and 1 are the same
// direction, so an oscillator on it wraps round instead of stopping at the
// ends, and a saw at full depth turns it round and round without a jump
// (James 2026-12-04: "a parameter like rotation to loop seamlessly"). Only
// the ones measured to span exactly one turn (or, for a streak's direction,
// half a turn, whose two ends draw the same line) are listed.
inline bool cueEffectParamIsTurn(CueEffectKind kind, int which) {
  switch (kind) {
    case CueEffectKind::ChannelOffset: return which == 0;   // (A-0.5) * 2 pi
    case CueEffectKind::LightSweep:    return which == 2;   // C * 2 pi
    case CueEffectKind::Kaleidoscope:  return which == 1;   // B * 2 pi
    case CueEffectKind::Colour:        return which == 0;   // hue turn, (A-0.5) * 2 pi
    case CueEffectKind::Blur:          return which == 2;   // streak angle, C * pi
    case CueEffectKind::Schlieren:     return which == 0;   // knife, A * 2 pi
    case CueEffectKind::Relight:       return which == 1;   // light angle, B * 2 pi
    case CueEffectKind::TimeCube:      return which == 0;   // yaw, (A-0.5) * 2 pi
    default:                           return false;
  }
}

inline const char* cueEffectParamLabel(CueEffectKind kind, int which) {
  if(kind==CueEffectKind::PickupTube){switch(which){case 0:return "tube lag";case 1:return "tube exposure";case 2:return "beam bloom";case 3:return "tube temperature";default:return nullptr;}}
  if (kind == CueEffectKind::TapePhysical) {
    switch (which) {
      case 0: return "oxide loss"; case 1: return "head spacing"; case 2: return "timebase error";
      case 3: return "chroma drift"; case 4: return "tracking error"; case 5: return "copy generations";
      default: return nullptr;
    }
  }
  if (kind == CueEffectKind::Kuwahara) return which == 0 ? "brush size" : nullptr;
  if (kind == CueEffectKind::Droste) {
    switch (which) {
      case 0: return "copy scale"; case 1: return "zoom speed";
      case 2: return "centre x"; case 3: return "centre y";
      case 4: return "turn per level"; case 5: return "delay per level";
      default: return nullptr;
    }
  }
  // The fifth and sixth sliders exist only where an effect names them; the
  // chains below were written for four and some end in a catch-all.
  if (which >= 4 && kind != CueEffectKind::Chladni && kind != CueEffectKind::FlowMosh) return nullptr;
  switch (kind) {
    case CueEffectKind::Invert:
      return which == 0 ? "pivot" : which == 1 ? "channel spread" : nullptr;
    case CueEffectKind::Posterise:
      return which == 0 ? "band curve" : which == 1 ? "channel skew" : nullptr;
    case CueEffectKind::Solarise:
      return which == 0 ? "fold point" : which == 1 ? "knee" : nullptr;
    case CueEffectKind::Threshold:
      return which == 0 ? "pivot" : which == 1 ? "softness" : nullptr;
    case CueEffectKind::Vignette:
      return which == 0 ? "size" : which == 1 ? "falloff" : nullptr;
    case CueEffectKind::Grain:
      return which == 0 ? "grain size" : which == 1 ? "colour" : nullptr;
    case CueEffectKind::Scanlines:
      return which == 0 ? "pitch" : which == 1 ? "darkness" : nullptr;
    case CueEffectKind::ChannelOffset:
      return which == 0 ? "angle" : which == 1 ? "green split" : nullptr;
    case CueEffectKind::TemporalDither:
      return which == 0 ? "palette" : which == 1 ? "hold" : nullptr;
    case CueEffectKind::PixelSort:
      return which == 0 ? "threshold" : which == 1 ? "reverse" : nullptr;
    case CueEffectKind::BlockGlitch:
      return which == 0 ? "bands" : which == 1 ? "tear width" : nullptr;
    case CueEffectKind::PolarWarp:
      return which == 0 ? "twist" : which == 1 ? "radial zoom" : nullptr;
    case CueEffectKind::LumaDisplace:
      return which == 0 ? "vertical bias" : which == 1 ? "pivot" : nullptr;
    case CueEffectKind::Ripple:
      return which == 0 ? "frequency" : which == 1 ? "speed" : nullptr;
    case CueEffectKind::Kaleidoscope:
      return which == 0 ? "wedges" : which == 1 ? "rotation" : nullptr;
    case CueEffectKind::MotionPuppet:
      return which == 0 ? "spring" : which == 1 ? "memory" : nullptr;
    case CueEffectKind::DyeAdvect:
      return which == 0 ? "bleed" : which == 1 ? "curl detail"
           : which == 2 ? "swirl" : nullptr;
    case CueEffectKind::ReactionBloom:
      return which == 0 ? "feed rate" : which == 1 ? "growth"
           : which == 2 ? "seed density" : which == 3 ? "glow" : nullptr;
    case CueEffectKind::Relativistic:
      return which == 0 ? "field of view" : which == 1 ? "doppler"
           : which == 2 ? "off-axis" : nullptr;
    case CueEffectKind::Caustics:
      return which == 0 ? "chop" : which == 1 ? "swell speed"
           : which == 2 ? "focus" : nullptr;
    case CueEffectKind::Feedback:
      return which == 0 ? "zoom" : which == 1 ? "spin"
           : which == 2 ? "drift" : which == 3 ? "colour bleed" : nullptr;
    case CueEffectKind::FeedbackBloom:
      return which == 0 ? "hue turn" : which == 1 ? "melt"
           : which == 2 ? "zoom" : which == 3 ? "swirl" : nullptr;
    case CueEffectKind::Levels:
      return which == 0 ? "midtones" : which == 1 ? "black point"
           : which == 2 ? "white point" : which == 3 ? "lift" : nullptr;
    case CueEffectKind::Curves:
      return which == 0 ? "s-curve" : which == 1 ? "channel"
           : which == 2 ? "shadow lift" : which == 3 ? "highlight roll" : nullptr;
    case CueEffectKind::Colour:
      return which == 0 ? "hue turn" : which == 1 ? "tint"
           : which == 2 ? "tint colour" : which == 3 ? "wash out" : nullptr;
    case CueEffectKind::ColourReplace:
      return which == 0 ? "from" : which == 1 ? "range"
           : which == 2 ? "to" : which == 3 ? "softness" : nullptr;
    case CueEffectKind::Blur:
      return which == 0 ? "size" : which == 1 ? "stretch"
           : which == 2 ? "angle" : nullptr;
    case CueEffectKind::Sharpen:
      return which == 0 ? "strength" : which == 1 ? "radius"
           : which == 2 ? "threshold" : nullptr;
    case CueEffectKind::Glow:
      return which == 0 ? "reach" : which == 1 ? "size" : nullptr;
    case CueEffectKind::Mirror:
      return which == 0 ? "way" : which == 1 ? "fold" : nullptr;
    case CueEffectKind::Mosaic:
      return which == 0 ? "tile size" : which == 1 ? "gap"
           : which == 2 ? "round" : nullptr;
    case CueEffectKind::Edges:
      return which == 0 ? "strength" : which == 1 ? "picture"
           : which == 2 ? "line colour" : nullptr;
    case CueEffectKind::LumaKey:
      return which == 0 ? "cut dark" : which == 1 ? "softness"
           : which == 2 ? "cut bright" : nullptr;
    case CueEffectKind::Strobe:
      return which == 0 ? "rate" : which == 1 ? "flash to"
           : which == 2 ? "flash length" : nullptr;
    case CueEffectKind::MotionTrails:
      return which == 0 ? "sensitivity" : which == 1 ? "let go"
           : which == 2 ? "blocks" : which == 3 ? "trail" : nullptr;
    case CueEffectKind::Stereogram:
      return which == 0 ? "depth" : which == 1 ? "repeat width"
           : which == 2 ? "colour" : which == 3 ? "dots move" : nullptr;
    case CueEffectKind::Melt:
      return which == 0 ? "drip" : which == 1 ? "drips"
           : which == 2 ? "pinch" : which == 3 ? "set" : nullptr;
    case CueEffectKind::Tape:
      return which == 0 ? "tape age" : which == 1 ? "head wear"
           : which == 2 ? "tracking" : which == 3 ? "deck age" : nullptr;
    case CueEffectKind::CircuitBend:
      return which == 0 ? "bands" : which == 1 ? "drift"
           : which == 2 ? "bleed" : which == 3 ? "ringing" : nullptr;
    case CueEffectKind::Breath:
      return which == 0 ? "pace" : which == 1 ? "flow" : nullptr;
    case CueEffectKind::MegaRipple:
      return which == 0 ? "rain" : which == 1 ? "calm"
           : which == 2 ? "drop size" : which == 3 ? "flow" : nullptr;
    case CueEffectKind::SuperRipple:
      return which == 0 ? "speed" : which == 1 ? "size"
           : which == 2 ? "smoke" : which == 3 ? "gloss" : nullptr;
    case CueEffectKind::LightSweep:
      return which == 0 ? "speed" : which == 1 ? "width"
           : which == 2 ? "angle" : which == 3 ? "softness" : nullptr;
    case CueEffectKind::Schlieren:
      return which == 0 ? "knife angle" : which == 1 ? "sensitivity"
           : which == 2 ? "colour" : nullptr;
    case CueEffectKind::Chladni:
      // As Original draws it; cueEffectParamLabelFor names them per style.
      return which == 0 ? "mode" : which == 1 ? "second mode"
           : which == 2 ? "gather" : which == 3 ? "line glow" : which == 4 ? "style" : nullptr;
    case CueEffectKind::Wavefront:
      return which == 0 ? "stiffness" : which == 1 ? "steps"
           : which == 2 ? "damping" : which == 3 ? "relief" : nullptr;
    case CueEffectKind::Crystallise:
      return which == 0 ? "grain size" : which == 1 ? "facet light"
           : which == 2 ? "irregularity" : which == 3 ? "edges" : nullptr;
    case CueEffectKind::Scotopic:
      return which == 0 ? "colour lag" : which == 1 ? "rod bias"
           : which == 2 ? "purkinje" : nullptr;
    case CueEffectKind::GrainFlow:
      return which == 0 ? "stroke" : which == 1 ? "across the grain"
           : which == 2 ? "coherence" : nullptr;
    case CueEffectKind::TextMode:
      return which == 0 ? "columns" : which == 1 ? "corruption"
           : which == 2 ? "glyph set" : which == 3 ? "ink" : nullptr;
    case CueEffectKind::SlitScan:
      return which == 0 ? "sweep speed" : which == 1 ? "slit width"
           : which == 2 ? "direction" : nullptr;
    case CueEffectKind::Ferrofluid:
      return which == 0 ? "spike length" : which == 1 ? "spike count"
           : which == 2 ? "threshold" : nullptr;
    case CueEffectKind::Shatter:
      return which == 0 ? "shard size" : which == 1 ? "drift"
           : which == 2 ? "rotation" : nullptr;
    case CueEffectKind::EdgeIgnite:
      return which == 0 ? "catch" : which == 1 ? "heat"
           : which == 2 ? "flicker" : nullptr;
    case CueEffectKind::Relight:
      return which == 0 ? "relief" : which == 1 ? "light angle"
           : which == 2 ? "orbit speed" : nullptr;
    case CueEffectKind::DepthSplit:
      return which == 0 ? "parallax" : which == 1 ? "convergence"
           : which == 2 ? "sway" : nullptr;
    case CueEffectKind::MotionMosh:
      return which == 0 ? "hold" : which == 1 ? "block size"
           : which == 2 ? "refresh" : nullptr;
    case CueEffectKind::FlowMosh:
      return which == 0 ? "hold" : which == 1 ? "block size"
           : which == 2 ? "refresh" : which == 3 ? "colour drift"
           : which == 4 ? "falloff" : which == 5 ? "threshold" : nullptr;
    case CueEffectKind::Databend:
      return which == 0 ? "smear" : which == 1 ? "feedback"
           : which == 2 ? "tone" : which == 3 ? "fold" : nullptr;
    case CueEffectKind::Audioprint:
      return which == 0 ? "throw" : which == 1 ? "span"
           : which == 2 ? "ink" : nullptr;
    case CueEffectKind::TimeCube:
      return which == 0 ? "turn" : which == 1 ? "depth"
           : which == 2 ? "see through" : which == 3 ? "zoom" : nullptr;
    default:
      return nullptr;
  }
}

// The one-line explanation the inspector shows for that parameter.
inline const char* cueEffectParamTip(CueEffectKind kind, int which) {
  if(kind==CueEffectKind::PickupTube){switch(which){case 0:return "How long bright charge remains after the scene moves.";case 1:return "How easily light saturates the pickup tube's charge well.";case 2:return "Soft beam spill from overexposed parts of the picture.";case 3:return "Shifts the relative decay time of the red and blue tubes.";default:return nullptr;}}
  if (kind == CueEffectKind::TapePhysical) {
    switch (which) {
      case 0: return "Missing magnetic material causes clustered horizontal dropouts and previous-line concealment.";
      case 1: return "A gap between the tape and head reduces short-wavelength detail and adds playback noise.";
      case 2: return "Correlated timing errors bend lines, including the head-switch region near the bottom.";
      case 3: return "Low-bandwidth colour arrives late and its phase drifts independently from brightness.";
      case 4: return "Misaligned tracks cause a moving noise band and neighbouring-line leakage.";
      case 5: return "Additional analogue generations reduce detail and colour fidelity.";
      default: return nullptr;
    }
  }
  if (kind == CueEffectKind::Kuwahara)
    return which == 0 ? "Radius of four painterly smoothing quadrants, up to twelve pixels on the experimental GPU." : nullptr;
  if (kind == CueEffectKind::Droste) {
    switch (which) {
      case 0: return "Size of each nested copy.";
      case 1: return "Signed levels per second; centre holds the zoom.";
      case 2: return "Horizontal centre of each nested copy.";
      case 3: return "Vertical centre of each nested copy.";
      case 4: return "Rotation per level; centre is no rotation.";
      case 5: return "Up to two earlier frames per level, bounded by the device memory budget.";
      default: return nullptr;
    }
  }
  if (which >= 4 && kind != CueEffectKind::Chladni) return nullptr;
  switch (kind) {
    case CueEffectKind::Invert:
      return which == 0
        ? "What the picture folds around. Centre is a straight negative; move "
          "it and the highlights or the shadows survive."
        : "Inverts the channels by different amounts, so the negative comes "
          "back coloured instead of grey.";
    case CueEffectKind::Posterise:
      return which == 0
        ? "Where the bands bunch up. Centre spaces them evenly; either side "
          "crowds them into the shadows or the highlights."
        : "Gives each channel a different number of bands, which is what turns "
          "posterising into false colour.";
    case CueEffectKind::SlitScan:
      return which == 0 ? "How fast the open slit crosses the picture. Slow "
                          "smears a long moment across the frame."
           : which == 1 ? "How much of the picture is live at once. Narrow is "
                          "a scanner; wide is barely an effect."
                        : "Which way the slit travels, and whether it runs "
                          "down the frame instead of across it.";
    case CueEffectKind::Ferrofluid:
      return which == 0 ? "How far the bright parts pull away from the "
                          "surface."
           : which == 1 ? "How many spikes the field breaks into."
                        : "How bright a pixel has to be before it lifts at "
                          "all, so only the highlights spike.";
    case CueEffectKind::Shatter:
      return which == 0 ? "How big the shards are. Small is frosted glass, "
                          "large is a dropped plate."
           : which == 1 ? "How far each shard slides from where it belongs."
                        : "How much each shard turns on its own centre.";
    case CueEffectKind::EdgeIgnite:
      return which == 0 ? "How readily an edge catches. Low sets the whole "
                          "picture alight, high only the hardest lines."
           : which == 1 ? "How far the burn spreads off the edge, and how hot "
                          "its colour runs."
                        : "How much the flame gutters frame to frame.";
    case CueEffectKind::Relight:
      return which == 0 ? "How deep the picture is treated as being. The "
                          "brightness becomes height and is lit from the side."
           : which == 1 ? "Where the light stands, in degrees around the frame."
                        : "How fast the light walks around it. Zero holds it "
                          "still.";
    case CueEffectKind::DepthSplit:
      return which == 0 ? "How far the two eyes disagree. Brightness is read "
                          "as nearness."
           : which == 1 ? "The distance that sits ON the screen. Either side "
                          "of it comes forward or falls behind."
                        : "A slow rocking of the viewpoint, which is what "
                          "makes the depth read without glasses.";
    case CueEffectKind::MotionMosh:
      return which == 0
        ? "How long the picture refuses to be replaced. Low lets the new "
          "picture through; high drags the old one along the new one's "
          "motion, which is the smear."
        : which == 1
        ? "How coarse the motion is measured. Large blocks give the hard "
          "square edges people picture when they say datamosh; small ones "
          "flow."
        : "How often the real picture is allowed back in. At zero it never "
          "recovers, which is a mosh that keeps going.";
    case CueEffectKind::Databend:
      return which == 0
        ? "How far back the chain listens. The picture is played through a "
          "delay, so this is the distance the damage is dragged across."
        : which == 1
        ? "How much of the bent picture goes round again. High is where it "
          "stops being an echo and starts eating itself."
        : which == 2
        ? "Dark end to bright end. Low keeps the slow, heavy damage; high "
          "keeps the edges and the grain."
        : "Folds the picture back on itself when it goes past full scale, "
          "the way a hot signal folds instead of clipping.";
    case CueEffectKind::TimeCube:
      return which == 0
        ? "Which way the block faces. Centre is a three-quarter view; put an "
          "LFO on it and the block turns."
        : which == 1
        ? "How much time the block holds: 12 to 96 frames, about three "
          "seconds at the top at 30fps. More time, longer streaks."
        : which == 2
        ? "Solid to see-through. Solid shows the faces; see-through shows the "
          "whole block as a glowing volume, every moment at once."
        : "How close the camera is to the block.";
    case CueEffectKind::Audioprint:
      return which == 0
        ? "How far the sound throws each line sideways."
        : which == 1
        ? "How much of the recent sound is drawn down the frame. Short reads "
          "one syllable across the whole picture; long draws bars of it."
        : "How much the sound colours what it moves, on top of moving it.";
    case CueEffectKind::Solarise:
      return which == 0
        ? "Where highlights fold back through black. Low folds most of the "
          "picture, high folds only the brightest."
        : "Softens the fold so it ramps instead of creasing.";
    case CueEffectKind::Threshold:
      return which == 0 ? "The brightness that decides black from white."
                        : "Widens the decision into a ramp, so edges keep "
                          "their shape instead of jagging.";
    case CueEffectKind::Vignette:
      return which == 0 ? "How far out the darkening starts."
                        : "How abruptly it arrives. Low is a soft cloud, high "
                          "is a hard porthole.";
    case CueEffectKind::Grain:
      return which == 0
        ? "Fine sensor noise at the bottom, chunky film at the top."
        : "Zero is one noise value across all three channels, which reads as "
          "film. Higher gives each channel its own, which reads as video.";
    case CueEffectKind::Scanlines:
      return which == 0
        ? "Line pitch in pixels, so this reads at 4K as well as at 720."
        : "How dark the dark lines go. All the way up is black between lines.";
    case CueEffectKind::ChannelOffset:
      return which == 0
        ? "Which way red and blue pull apart. Centre is horizontal, the "
          "classic; turn it for a diagonal or vertical fringe."
        : "Drags green the other way, which turns a two-colour fringe into a "
          "full prism.";
    case CueEffectKind::TemporalDither:
      return which == 0
        ? "How many shades survive the quantise."
        : "Holds the dither pattern for more than one frame. At zero it "
          "advances every frame and the eye integrates it; wind it up and the "
          "checkerboard stops moving and becomes visible.";
    case CueEffectKind::PixelSort:
      return which == 0
        ? "How bright a pixel has to be to join a run. Lower catches more of "
          "the picture and the runs grow longer."
        : "Sorts the runs the other way, so they pour from light to dark.";
    case CueEffectKind::BlockGlitch:
      return which == 0 ? "How many torn bands per frame."
                        : "How far a band can slide.";
    case CueEffectKind::PolarWarp:
      return which == 0 ? "Rotates the reading, so straight lines wind into "
                          "spirals rather than rings."
                        : "Pushes the rings in or out of the centre.";
    case CueEffectKind::LumaDisplace:
      return which == 0
        ? "How much of the push goes downward rather than sideways."
        : "The brightness that stays put. Everything above it reaches one way "
          "and everything below it the other.";
    case CueEffectKind::Ripple:
      return which == 0 ? "How closely spaced the rings are."
                        : "How fast they travel outward.";
    case CueEffectKind::MotionPuppet:
      return which == 0
        ? "How quickly the picture springs back to rest once the driver stops "
          "pushing it. Only does anything when memory is up."
        : "How much of the driver's movement the picture KEEPS. At zero it "
          "follows the driver frame by frame, which is a twitch. Wind it up "
          "and the motion accumulates, so the driver sculpts the picture over "
          "time and it holds the pose -- which is what puppetry means.";
    case CueEffectKind::Kaleidoscope:
      return which == 0
        ? "Two is a mirror, twelve is a snowflake, and they are completely "
          "different pictures."
        : "Turns the whole arrangement, so the fold lines do not sit on the "
          "same part of the picture all night.";
    case CueEffectKind::DyeAdvect:
      return which == 0
        ? "0 flows ALONG the edges, so colour orbits the shapes. 1 flows "
          "across them, which bleeds the picture into itself."
        : which == 1
        ? "How many steps each pixel walks. More steps curve further around "
          "the shapes; the total distance does not change."
        : "Rotates the whole flow field, which turns orbiting into spiralling "
          "inward or outward.";
    case CueEffectKind::ReactionBloom:
      return which == 0
        ? "The character of the growth: low is waves, then labyrinth, coral, "
          "worms, and holes at the top."
        : which == 1
        ? "How long the reaction runs each frame. Short is a stain, long is an "
          "organism."
        : which == 2
        ? "How much of the picture is seeded. Sparse grows a few large "
          "colonies; dense grows a crowded one."
        : "Draws the growth as light instead of as a negative.";
    case CueEffectKind::Relativistic:
      return which == 0
        ? "How wide a view is being compressed. Narrow is a punch down the "
          "middle, wide folds the whole frame into the centre."
        : which == 1
        ? "Blueshift toward the direction of travel and redshift at the rim. "
          "Zero leaves the colour alone and it reads as a lens instead."
        : "Moves the direction of travel off the centre of frame, so the "
          "picture rushes past rather than straight at you.";
    case CueEffectKind::Levels:
      return which == 0
        ? "Gamma. Centre leaves the picture alone; up opens the midtones, down "
          "sinks them. Black and white stay where they are."
        : which == 1
        ? "Everything this dark or darker becomes black. Up crushes the "
          "shadows and adds punch."
        : which == 2
        ? "Everything this bright or brighter becomes white. Up clips the "
          "highlights and brightens the whole picture."
        : "Raises black to grey: the faded, matte look. Applied last.";
    case CueEffectKind::Curves:
      return which == 0
        ? "Centre is a straight line. Up bends it into an S -- darker shadows, "
          "brighter highlights, more contrast. Down flattens it."
        : which == 1
        ? "Which channel the curve acts on: all three, then red, green or blue "
          "on its own -- the way a colourist warms or cools one end of the "
          "picture."
        : which == 2
        ? "Lifts the dark tones without moving pure black."
        : "Pulls the bright tones down without moving pure white, so a hot "
          "highlight rolls off instead of clipping.";
    case CueEffectKind::Colour:
      return which == 0
        ? "Turns every colour round the wheel. Centre leaves them alone; the "
          "ends are half a turn either way. Give it an LFO and the picture "
          "cycles through the colours."
        : which == 1
        ? "How far the picture goes toward the tint colour. Black stays black "
          "and white stays white; the midtones take the colour."
        : which == 2
        ? "Which colour the tint is, round the wheel from red."
        : "Drains the colour toward black and white. Up is grey all the way.";
    case CueEffectKind::ColourReplace:
      return which == 0
        ? "The colour to change, round the wheel from red."
        : which == 1
        ? "How wide a band of colours either side of it changes too."
        : which == 2
        ? "The colour it becomes. Shading and brightness stay as they were, so "
          "a red shirt turns blue and keeps its folds."
        : "How gently the change fades out at the edges of the band.";
    case CueEffectKind::Blur:
      return which == 0
        ? "How far it smears: up to a few percent of the picture."
        : which == 1
        ? "From an even blur to a streak along the angle, like movement."
        : "Which way the streak runs: across at the left, upright in the "
          "middle, across again at the right.";
    case CueEffectKind::Sharpen:
      return which == 0
        ? "How much the edges are lifted."
        : which == 1
        ? "Fine detail at the left; broader edges, with a halo, to the right."
        : "Leaves small differences alone, so grain and noise are not "
          "sharpened along with the picture.";
    case CueEffectKind::Glow:
      return which == 0
        ? "How much of the picture glows: only the brightest at the left, "
          "nearly everything at the right."
        : "How far the glow spreads.";
    case CueEffectKind::Mirror:
      return which == 0
        ? "Flip across, upside down or both, or fold one half onto the other: "
          "right onto left, left onto right, bottom onto top, top onto bottom, "
          "or one corner into all four."
        : "Where the fold sits: the middle at the left, toward the far edge to "
          "the right. Flips have no fold.";
    case CueEffectKind::Mosaic:
      return which == 0
        ? "How big each tile is."
        : which == 1
        ? "A dark line between the tiles, like grout or an LED wall."
        : "Rounds the tiles off, all the way to dots.";
    case CueEffectKind::Edges:
      return which == 0
        ? "How strongly the outlines are drawn."
        : which == 1
        ? "How much of the picture shows behind the lines. None at the left: "
          "lines on black."
        : "Lines in the chip's colour at the left; the picture's own colours "
          "to the right. Click the chip to pick the colour.";
    case CueEffectKind::LumaKey:
      return which == 0
        ? "Takes out everything darker than this, so what lies beneath shows "
          "through. Left takes out nothing."
        : which == 1
        ? "How gradually the key cuts in. Hard at the left."
        : "Takes out everything brighter than this as well. Left takes out "
          "nothing.";
    case CueEffectKind::Stereogram:
      return which == 0
        ? "How far the picture stands out. Bright parts come forward, dark "
          "parts stay back. At the left it is flat."
        : which == 1
        ? "How wide each repeat of the dots is. Wider is easier to see from "
          "far away; narrower suits a small screen up close."
        : which == 2
        ? "Black and white dots at the left, full colour at the right."
        : "How often the dots change. At the left they stay put and only the "
          "hidden picture moves; at the right they shimmer, about eight times "
          "a second at most.";
    case CueEffectKind::Melt:
      return which == 0
        ? "How fast the drips run. At the left the picture only sags."
        : which == 1
        ? "How many places drip: a few big drips at the left, many thin ones "
          "at the right."
        : which == 2
        ? "How much the material draws in towards each drip, so it runs as a "
          "thin neck with a heavier head."
        : "How fast what has dripped hardens away. At the left the drips "
          "stay until the cue changes.";
    case CueEffectKind::LightSweep:
      return which == 0
        ? "How fast the band crosses: four seconds at the left, under half a second at the right."
        : which == 1
        ? "How wide the band of light is: a thin glint at the left, half the picture at the right."
        : which == 2
        ? "Which way it travels, round a whole turn: 0 left to right, 25 top to bottom."
        : "How soft its edges are: a hard bar at the left, a gentle glow at the right.";
    case CueEffectKind::SuperRipple:
      return which == 0
        ? "How fast it flows: slow lava at the left, quick smoke at the right."
        : which == 1
        ? "How big the swirls are: fine curls at the left, the whole picture as one swirl at the right."
        : which == 2
        ? "How much the flow curls into itself, like smoke: a smooth liquid at the left, "
          "billowing at the right."
        : "Light on the molten surface: none at the left, white highlights at the right.";
    case CueEffectKind::MegaRipple:
      return which == 0
        ? "Raindrops on the water: none at the left, about twenty a second at the right. "
          "RIPPLE DROP (Companion, a MIDI map, a script cue) drops a bigger one on cue."
        : which == 1
        ? "How quickly the rings die away. At the left they cross the picture and bounce "
          "off its edges; at the right they settle almost at once."
        : which == 2
        ? "How big each drop is."
        : "The picture under the water drifts on a slow current and the ripples' own slope.";
    case CueEffectKind::Breath:
      return which == 0
        ? "How slowly it breathes: one breath in about twelve seconds at the left, "
          "two and a half at the right."
        : "A soft swell that drifts through the picture as it breathes. At the "
          "left it only swells and settles.";
    case CueEffectKind::CircuitBend:
      return which == 0
        ? "How many brightness bands become colours: two loud slabs at the left, "
          "a busy rainbow at the right."
        : which == 1
        ? "How fast the colours drift round the wheel. At the left they hold still."
        : which == 2
        ? "How coarse the colour is: at the left it follows every edge, at the right "
          "it floods past them in blocks."
        : "Fine stripes after every edge, the ring of a bent filter. They shift the "
          "colour too.";
    case CueEffectKind::Tape:
      return which == 0
        ? "An old tape loses bits of its oxide: dropouts flick white and "
          "repeat the line above, and the colour fizzes."
        : which == 1
        ? "A worn or dirty head: softer, with noise that streaks along the "
          "lines."
        : which == 2
        ? "The head drifting off the track: a band of noise rolls through "
          "the picture."
        : "An old deck: the picture wobbles, bends at the top of the frame and "
          "carries hum bars.";
    case CueEffectKind::MotionTrails:
      return which == 0
        ? "How much a part of the picture must change to count as moving. "
          "Right catches a finger; left only an arm."
        : which == 1
        ? "How fast the still parts catch up with the live picture. At the "
          "left they never do, and the trails stay until something moves "
          "over them."
        : which == 2
        ? "How coarse the grid that notices movement is: fine at the left, "
          "big melting blocks at the right."
        : "What a moving thing leaves behind. Left: the light, so bright things "
          "paint trails. Middle: the melt, the Max patch's own, where moving "
          "parts redraw and still ones freeze. Right: the dark.";
    case CueEffectKind::Strobe:
      return which == 0
        ? "Flashes a second, from half to ten; it arrives at about two. Faster "
          "than three a second can bring on seizures in people with "
          "photosensitive epilepsy, so warn the audience before using it."
        : which == 1
        ? "The chip's colour at the left, black at the right, darker between. "
          "Click the chip to pick what it flashes to; white is a white flash."
        : "How long each flash lasts, as a share of the time between them.";
    case CueEffectKind::FeedbackBloom:
      return which == 0
        ? "How far the colour turns on each trip round the loop. This is the "
          "oil-slick: the trail walks through the spectrum instead of fading."
        : which == 1
        ? "How much the echo is distorted each pass. It compounds, so a little "
          "ripples and a lot melts the picture into itself."
        : which == 2
        ? "Grows or shrinks the echo each pass. Centre holds still."
        : "Turns the echo each pass, which winds the melt into a spiral.";
    case CueEffectKind::Feedback:
      return which == 0
        ? "How much the echo grows or shrinks each pass. Centre holds still; "
          "up pulls a tunnel toward you, down sucks it away."
        : which == 1
        ? "How far the echo turns each pass. A little makes a spiral."
        : which == 2
        ? "Slides the echo sideways, which turns the tunnel into a comet."
        : "Lets the channels decay at different rates, so the trail changes "
          "colour as it fades instead of just going dim.";
    case CueEffectKind::Caustics:
      return which == 0
        ? "How fine the water is. Long ocean swell at one end, rain on a "
          "puddle at the other."
        : which == 1
        ? "How fast the surface moves."
        : "How hard the light gathers where the rays converge. This is the "
          "part that makes it read as water rather than as a wobble.";
    case CueEffectKind::Schlieren:
      return which == 0
        ? "Which way the knife edge lies. Only gradients ACROSS the edge show, "
          "so turning it swaps which features appear and which vanish."
        : which == 1
        ? "How faint a gradient still registers. High turns the quietest "
          "shading into visible structure."
        : "Tints the two directions apart, so light bending one way and the "
          "other are different colours instead of both being grey.";
    case CueEffectKind::Chladni:
      return which == 0
        ? "The plate's first vibration mode. Whole numbers give clean figures; "
          "between them the pattern is unresolved, as a real plate would be."
        : which == 1
        ? "The second mode it is beating against. Equal to the first gives "
          "nothing; far apart gives a dense lattice."
        : which == 2
        ? "How hard the picture is pulled onto the still lines."
        : which == 3
        ? "Lights the nodal lines themselves, the way sand piled on a plate "
          "catches the light."
        : which == 4
        ? "Original, Sand or Fluid."
        : nullptr;
    case CueEffectKind::Wavefront:
      return which == 0
        ? "How fast the wave travels. Faster spreads further in the same time "
          "and interferes more."
        : which == 1
        ? "How long it is allowed to run. More steps means the ripples have "
          "crossed and reflected more times."
        : which == 2
        ? "How quickly it dies away. None rings forever; a lot leaves only "
          "the first wave."
        : "Lights the wave as a surface instead of only displacing the "
          "picture, so you can see the shape of it.";
    case CueEffectKind::Crystallise:
      return which == 0
        ? "How big the crystals grow before they meet."
        : which == 1
        ? "How much each facet catches the light, which is what makes them "
          "read as faceted rather than as flat blobs."
        : which == 2
        ? "How irregular the growth is. Low gives an even honeycomb, high "
          "gives long shards."
        : "Darkens the boundaries where crystals meet.";
    case CueEffectKind::TextMode:
      return which == 0
        ? "Characters across. Fewer means bigger cells and less of the "
          "picture surviving, which is usually the point."
        : which == 1
        ? "Rows lose sync and repeat one character, the way a real text "
          "screen breaks up. At 0 the grid is clean."
        : which == 2
        ? "Blocks and dithers read as density; the ASCII ramp reads as text; "
          "symbols read as wreckage."
        : "Picture takes its colour from the image. The rest are terminal "
          "phosphors.";
    case CueEffectKind::Scotopic:
      return which == 0
        ? "How far behind the colour runs. The rods are fast and see no "
          "colour; the cones are slow, so movement goes grey and colour "
          "catches up afterwards."
        : which == 1
        ? "How dark it has to be before the rods take over."
        : "The Purkinje shift: as the rods take over, sensitivity slides "
          "toward the blue end, which is why night looks blue.";
    case CueEffectKind::GrainFlow:
      return which == 0
        ? "How far each stroke is dragged along the grain."
        : which == 1
        ? "Turns the strokes across the grain instead of along it, which "
          "combs the picture apart rather than smoothing it."
        : "How strongly the direction has to agree before it is followed. Low "
          "smears everything; high leaves flat areas alone and only strokes "
          "where there is real structure.";
    default:
      return "";
  }
}

inline CueEffectKind cueEffectFromToken(const std::string& token) {
  if (token == "none") return CueEffectKind::None;
  for (int i = 1; i < static_cast<int>(CueEffectKind::Count); ++i) {
    const auto kind = static_cast<CueEffectKind>(i);
    if (token == cueEffectToken(kind)) {
      return kind;
    }
  }
  return CueEffectKind::None;
}

}  // namespace deckboy::effects

// The per-parameter oscillator and its live signals.
#include "param_lfo.hpp"
#include "mosh_rack.hpp"

namespace deckboy::effects {

// Optional live Flow Mosh kernel; independent of the six legacy knobs.
enum class FlowMoshOperatorMode : int { Reference = 0, ConfidenceFracture = 1, ChromaticSlip = 2, Rack = 3 };
struct FlowMoshOperator {
  FlowMoshOperatorMode mode = FlowMoshOperatorMode::Reference;
  float strength = 0.0f, shape = 0.5f;
  ParamLfo strengthLfo, shapeLfo;
  deckboy::moshrack::Settings rack;
  bool operator==(const FlowMoshOperator&) const = default;
};
inline bool flowMoshOperatorActive(FlowMoshOperatorMode mode) noexcept {
  return mode == FlowMoshOperatorMode::ConfidenceFracture || mode == FlowMoshOperatorMode::ChromaticSlip || mode == FlowMoshOperatorMode::Rack;
}
struct FlowMoshOperatorDispatch {
  int mode = 0;
  float strength = 0.0f, shape = 0.5f;
  bool unsupported = false;
};
inline FlowMoshOperatorDispatch selectFlowMoshOperator(const FlowMoshOperator& op,
                                                      bool available, float amount) noexcept {
  if (op.mode == FlowMoshOperatorMode::Rack && std::isfinite(amount) && amount > 0.0f &&
      std::isfinite(op.strength)) {
    if(!available) return {0,0.0f,0.5f,true};
    return {3,std::clamp(op.strength,0.0f,1.0f),0.5f,false};
  }
  if (!flowMoshOperatorActive(op.mode) || !std::isfinite(amount) || amount <= 0.0f ||
      !std::isfinite(op.strength) || op.strength <= 0.0f || !std::isfinite(op.shape)) return {};
  if (!available) return {0, 0.0f, 0.5f, true};
  return {static_cast<int>(op.mode), std::clamp(op.strength, 0.0f, 1.0f), std::clamp(op.shape, 0.0f, 1.0f), false};
}

struct CueEffect {
  CueEffectKind kind = CueEffectKind::None;
  float amount = 1.0f;    // 0 = inactive; every effect is skipped entirely at 0
  // Four shaping parameters, all 0-1.
  //
  // THE NEUTRAL VALUES ARE LOAD-BEARING. A show saved before an effect grew a
  // parameter carries paramA = 0.5 (what the UI wrote when the effect was
  // added), paramB = 0, and no C or D at all. So every parameter is defined so
  // that A=0.5, B=0, C=0, D=0 reproduces exactly what that effect did before it
  // had them -- otherwise adding a control would silently restage every show
  // that already used the effect.
  float paramA = 0.0f;
  float paramB = 0.0f;
  float paramC = 0.0f;
  float paramD = 0.0f;
  // Two more, for an effect with more to say than four sliders (Chladni's
  // styles, 2026-11-13). Saved after everything else, so an older show reads
  // them as 0 and an older build ignores them.
  float paramE = 0.0f;
  float paramF = 0.0f;
  // Two CHOICES (cueEffectChoiceLabel), saved after E and F.
  int choiceA = 0;
  int choiceB = 0;
  // BYPASS is not the same as amount 0. Turning an effect down to nothing
  // loses the setting you spent time on; bypass takes it out of the chain and
  // gives it back. Every serious tool has both and they are not
  // interchangeable.
  bool bypassed = false;
  // A WHOLE colour, 0xRRGGBB, for the effects that draw one: what a strobe
  // flashes to and what an edge line is drawn in (cueEffectColourSlot says
  // which row carries its chip). White, because both drew white before they
  // had it, so a show saved before it looks the same.
  std::uint32_t colour = 0xFFFFFF;

  // One LFO per parameter, off by default.
  //
  // An effect stack you have to hold with your hands is a stack that does one
  // thing while you are touching it and nothing while you are not. A parameter
  // handed to an oscillator moves on its own, which is the difference between a
  // look and a performance -- and it is what Resolume operators reach for
  // first.
  //
  // Index 0-3 is paramA-paramD, and index 4 is the AMOUNT, because "how much of
  // this effect" is the parameter people want breathing most of all. 5 and 6
  // are paramE and paramF: added after the amount, which keeps index 4 where
  // every saved show put it (cueEffectLfoIndex).
  ParamLfo lfo[7];
  FlowMoshOperator flowMoshOperator;
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
  // Owner-assigned runtime identity, follows reorder/resolved copies. It is
  // deliberately not persisted or part of visual equality. Explicit stack
  // copy/replacement paths clear this token.
  std::uint64_t musicalRouteToken=0;
  bool operator==(const CueEffect& o) const {
    return kind==o.kind&&amount==o.amount&&paramA==o.paramA&&paramB==o.paramB&&
      paramC==o.paramC&&paramD==o.paramD&&paramE==o.paramE&&paramF==o.paramF&&
      choiceA==o.choiceA&&choiceB==o.choiceB&&bypassed==o.bypassed&&colour==o.colour&&
      std::equal(std::begin(lfo),std::end(lfo),std::begin(o.lfo))&&flowMoshOperator==o.flowMoshOperator;
  }
#else
  bool operator==(const CueEffect&) const = default;
#endif
};

// The six parameter slots by number (0-5 = A-F), and the LFO each one uses.
constexpr int kCueEffectParamSlots = 6;
inline int cueEffectLfoIndex(int which) { return which < 4 ? which : which + 1; }
inline float& cueEffectParam(CueEffect& fx, int which) {
  switch (which) {
    case 0: return fx.paramA;
    case 1: return fx.paramB;
    case 2: return fx.paramC;
    case 3: return fx.paramD;
    case 4: return fx.paramE;
    default: return fx.paramF;
  }
}
inline float cueEffectParam(const CueEffect& fx, int which) {
  return cueEffectParam(const_cast<CueEffect&>(fx), which);
}

// CHLADNI'S STYLE, in its fifth slider (James, 2026-11-13: "the original,
// this, and one that looks more like proper fluid simulation"). A show saved
// before the styles reads 0 there, which is Original: what it always drew.
inline int chladniStyle(const CueEffect& fx) {
  return fx.paramE < 1.0f / 3.0f ? 0 : fx.paramE < 2.0f / 3.0f ? 1 : 2;
}

// The label for slider `which` of THIS effect, which can depend on its
// settings: Chladni's sliders mean different things in each style. Use this
// wherever an effect's values are to hand; cueEffectParamLabel(kind) is for
// asking what a kind has at all.
// An effect's CHOICES: a setting that is one of a list, not a slider (Melt's
// direction, Tape's speed and interference). Drawn as a dropdown row; no
// oscillator, because an LFO through "SP, LP, EP" is not a performance.
inline const char* cueEffectChoiceLabel(CueEffectKind kind, int which) {
  switch (kind) {
    case CueEffectKind::Melt: return which == 0 ? "direction" : which == 1 ? "material" : nullptr;
    case CueEffectKind::Tape: return which == 0 ? "speed" : which == 1 ? "interference" : nullptr;
    case CueEffectKind::TapePhysical: return which == 0 ? "speed" : which == 1 ? "video standard" : nullptr;
    case CueEffectKind::MegaRipple: return which == 0 ? "colour" : nullptr;
    case CueEffectKind::SuperRipple: return which == 0 ? "colour" : nullptr;
    case CueEffectKind::LightSweep: return which == 0 ? "repeat" : nullptr;
    default: return nullptr;
  }
}

inline std::vector<const char*> cueEffectChoiceOptions(CueEffectKind kind, int which) {
  switch (kind) {
    case CueEffectKind::Melt:
      if (which == 0) return {"down", "up", "sideways"};
      if (which == 1) return {"bright", "whole picture", "liquid"};
      break;
    case CueEffectKind::TapePhysical:
      if (which == 0) return {"SP", "LP", "EP"};
      if (which == 1) return {"NTSC", "PAL"};
      break;
    case CueEffectKind::Tape:
      if (which == 0) return {"SP", "LP", "EP"};
      if (which == 1) return {"none", "phone", "dimmer", "radio"};
      break;
    case CueEffectKind::MegaRipple:
    case CueEffectKind::SuperRipple:
      if (which == 0) return {"the picture's own", "chrome", "gold"};
      break;
    case CueEffectKind::LightSweep:
      if (which == 0) return {"over and over", "once, from the take"};
      break;
    default: break;
  }
  return {};
}

inline const char* cueEffectChoiceTip(CueEffectKind kind, int which) {
  if (kind == CueEffectKind::Melt && which == 0) return "Which way it drips.";
  if (kind == CueEffectKind::Melt && which == 1) {
    return "Bright: bright things drip over the dark, as text and logos do. Whole picture: everything "
           "is wax, and the picture itself runs down in its own colours. Liquid: the picture turns to "
           "glossy molten plastic, sagging in lumps with rainbow highlights, and what moves leaves "
           "melting ghosts.";
  }
  if (kind == CueEffectKind::MegaRipple && which == 0) {
    return "The picture keeps its own colours, or turns to chrome or liquid gold.";
  }
  if (kind == CueEffectKind::Tape && which == 0) {
    return "Tape speed: SP is the best picture, LP and EP fit more on a tape and lose detail and colour.";
  }
  if (kind == CueEffectKind::Tape && which == 1) {
    return "Something near the deck: a phone's buzz, a light dimmer's herringbone, a radio's slow bars.";
  }
  return nullptr;
}

// What a NEW effect arrives set to. The struct's values exist so an old show
// means what it meant; these are what looks right the moment it is added.
// (The same split as audioEffectDefaults.)
inline void applyCueEffectArrivalDefaults(CueEffect& fx) {
  fx.paramA = 0.5f;
  switch (fx.kind) {
    case CueEffectKind::PickupTube: fx.amount=.70f;fx.paramA=.55f;fx.paramB=.50f;fx.paramC=.25f;fx.paramD=.50f;break;
    case CueEffectKind::Kuwahara:
      fx.paramA = 0.25f;
      break;
    case CueEffectKind::Droste:
      fx.paramA = 0.51f; fx.paramB = 0.625f; fx.paramC = 0.5f;
      fx.paramD = 0.5f; fx.paramE = 0.5f; fx.paramF = 0.f;
      break;
    case CueEffectKind::FlowMosh:
      // Distinct opt-in effect, never reinterprets an older MotionMosh cue.
      // Leave the caller's explicit amount intact.
      fx.paramA = 0.96f; fx.paramB = 0.3f; fx.paramC = 0.035f;
      fx.paramD = 0.55f; fx.paramE = 0.08f; fx.paramF = 0.0f;
      break;
    case CueEffectKind::Melt:
      // Liquid first (James 2026-11-14, a melt plugin's promo as THE reference).
      fx.choiceB = 2;
      fx.paramA = 0.5f; fx.paramB = 0.4f; fx.paramC = 0.5f; fx.paramD = 0.3f; fx.paramE = 0.7f;
      break;
    case CueEffectKind::TapePhysical:
      fx.paramA = .22f; fx.paramB = .22f; fx.paramC = .22f; fx.paramD = .25f; fx.paramE = .12f; fx.paramF = 0.f; fx.choiceA = 0; fx.choiceB = 0;
      break;
    case CueEffectKind::Tape:
      fx.paramA = 0.3f; fx.paramB = 0.3f; fx.paramC = 0.2f; fx.paramD = 0.3f; fx.paramE = 0.4f; fx.paramF = 0.0f;
      break;
    case CueEffectKind::CircuitBend:
      fx.paramA = 0.4f; fx.paramB = 0.35f; fx.paramC = 0.4f; fx.paramD = 0.45f; fx.paramE = 0.25f;
      break;
    case CueEffectKind::Breath:
      // It arrives barely there: about two pixels of swell on a 1080p picture.
      fx.amount = 0.35f;
      fx.paramA = 0.5f; fx.paramB = 0.5f;
      break;
    case CueEffectKind::MegaRipple:
      // As the board's prototype arrived: steady light rain, a little flow, some shine.
      fx.amount = 0.7f;
      fx.paramA = 0.35f; fx.paramB = 0.3f; fx.paramC = 0.4f; fx.paramD = 0.25f; fx.paramE = 0.35f; fx.paramF = 0.55f;
      fx.choiceA = 0;
      break;
    case CueEffectKind::SuperRipple:
      // As the draft James liked, a little faster and smokier ("could be
      // faster ... and more smoke like").
      fx.amount = 0.6f;
      fx.paramA = 0.55f; fx.paramB = 0.5f; fx.paramC = 0.65f; fx.paramD = 0.55f; fx.paramE = 0.4f; fx.paramF = 0.0f;
      fx.choiceA = 0;
      break;
    case CueEffectKind::LightSweep:
      // A white glint every couple of seconds, leaning like a reflection.
      fx.amount = 0.8f;
      fx.paramA = 0.45f; fx.paramB = 0.22f; fx.paramC = 0.08f; fx.paramD = 0.6f; fx.paramE = 0.25f; fx.paramF = 0.0f;
      fx.choiceA = 0;
      fx.colour = 0xFFFFFF;
      break;
    default:
      break;
  }
}

inline const char* cueEffectParamLabelFor(const CueEffect& fx, int which) {
  if (fx.kind == CueEffectKind::Chladni) {
    const int st = chladniStyle(fx);
    switch (which) {
      case 0: return "mode";
      case 1: return "second mode";
      case 2: return st == 0 ? "gather" : st == 1 ? "flow" : "wave height";
      case 3: return st == 0 ? "line glow" : st == 1 ? "shake" : "light";
      case 4: return "style";
      case 5: return st == 0 ? nullptr : st == 1 ? "grain" : "settle";
      default: return nullptr;
    }
  }
  if (fx.kind == CueEffectKind::Melt && fx.choiceB == 2) {
    switch (which) {
      case 0: return "flow";
      case 1: return "lumps";
      case 2: return "refraction";
      case 3: return "reform";
      case 4: return "gloss";
      default: return nullptr;
    }
  }
  if (fx.kind == CueEffectKind::Melt) {
    if (which == 4) return "sheen";
    if (which == 5) return nullptr;
  }
  if (fx.kind == CueEffectKind::Tape) {
    if (which == 4) return "colour drift";
    if (which == 5) return "copies";
  }
  if (fx.kind == CueEffectKind::CircuitBend) {
    if (which == 4) return "tears";
    if (which == 5) return nullptr;
  }
  if (fx.kind == CueEffectKind::MegaRipple) {
    if (which == 4) return "melt";
    if (which == 5) return "shine";
  }
  if (fx.kind == CueEffectKind::SuperRipple) {
    if (which == 4) return "wave";
    if (which == 5) return nullptr;
  }
  if (fx.kind == CueEffectKind::LightSweep) {
    if (which == 4) return "pause";
    if (which == 5) return "tint";
  }
  return cueEffectParamLabel(fx.kind, which);
}

inline const char* cueEffectParamTipFor(const CueEffect& fx, int which) {
  if (fx.kind == CueEffectKind::FlowMosh) {
    if (which >= 0 && which <= 2) return cueEffectParamTip(CueEffectKind::MotionMosh, which);
    if (which == 3) return "Separates colour channels across motion.";
    if (which == 4) return "Darkens the retained image over time.";
    if (which == 5) return "Suppresses low-luminance areas.";
  }
  if (fx.kind == CueEffectKind::Melt && fx.choiceB == 2) {
    switch (which) {
      case 0: return "How fast the picture sags. At the left it barely moves.";
      case 1: return "How big the lumps in the surface are: fine ripples at the left, fat blobs at the right.";
      case 2: return "How much the picture bends through the lumps, as through thick glass.";
      case 3: return "How fast the melt reforms into the live picture. At the left what has melted stays.";
      case 4: return "The gloss: white highlights and rainbow oil-slick colour on the lumps and rims.";
      default: break;
    }
  }
  if (fx.kind == CueEffectKind::Melt && which == 4) {
    return "Light on the drips, as on something wet: a gloss where it faces the light, "
           "darker where it curls away.";
  }
  if (fx.kind == CueEffectKind::Tape && which == 4) {
    return "Colour is recorded at a fraction of the detail: it smears sideways, lands late "
           "and its hue wanders.";
  }
  if (fx.kind == CueEffectKind::Tape && which == 5) {
    return "Copies of copies: none at the left, four at the right. Each one loses more.";
  }
  if (fx.kind == CueEffectKind::CircuitBend && which == 4) {
    return "The sync slips: bands of lines jump sideways for a moment.";
  }
  if (fx.kind == CueEffectKind::SuperRipple && which == 4) {
    return "A slow wave rolling through: none at the left, a big swell at the right.";
  }
  if (fx.kind == CueEffectKind::LightSweep && which == 4) {
    return "The wait between one sweep and the next: none at the left, six seconds at the right.";
  }
  if (fx.kind == CueEffectKind::LightSweep && which == 5) {
    return "The light's colour: white at the left, all the colour on the chip at the right.";
  }
  if (fx.kind == CueEffectKind::MegaRipple && which == 4) {
    return "How long the picture under the water keeps what it was: at the right it melts and "
           "smears as it flows; at the left there is only the ripple.";
  }
  if (fx.kind == CueEffectKind::MegaRipple && which == 5) {
    return "Glints where the water faces the light, and bright lines where the rings focus it.";
  }
  if (fx.kind == CueEffectKind::Chladni) {
    const int st = chladniStyle(fx);
    if (which == 4) {
      return "Original: the picture pulled onto the figure. Sand: the picture as grains that are thrown off "
             "the moving parts and pour into each new figure. Fluid: the picture under water on the plate, "
             "bent and lit by its standing waves.";
    }
    if (st == 1) {
      switch (which) {
        case 2: return "How fast the sand travels to the still lines.";
        case 3: return "How hard the moving parts throw sand. More shake clears the plate faster and makes "
                       "the lines thinner.";
        case 5: return "Grain size: one pixel at the left, big blocky grains at the right.";
        default: break;
      }
    } else if (st == 2) {
      switch (which) {
        case 2: return "How strongly the water bends the picture.";
        case 3: return "The bright net the waves focus onto the picture.";
        case 5: return "How long the old waves linger when the note changes. Left: they die at once. Right: "
                       "they slosh for a while.";
        default: break;
      }
    }
  }
  return cueEffectParamTip(fx.kind, which);
}


// What an effect needs beyond the pixels. Kept in one struct so adding a
// context-dependent effect does not change every call site.
struct CueEffectContext {
  int width = 0;
  int height = 0;
  std::uint64_t frameIndex = 0;   // for anything that advances per frame
  // The show's clock in seconds: the sample the LFOs read (sampleLfoClock), so
  // the preview and the output agree on it. Negative where there is no show
  // clock (a dump, a bench); an effect that keeps time then counts frames at
  // thirty a second.
  double seconds = -1.0;
  // THIS FRAME'S PIXELS PER PIXEL OF THE PICTURE IT STANDS FOR. 1 normally;
  // 0.5 when a layer's effects run on a copy reduced by two to the size the
  // output draws it (layerFxShrinkFor). An effect whose constants are in
  // pixels -- a 24-pixel ripple, a 50-pixel crystal -- multiplies them by
  // this, so it looks the same at either size. tools/check_fx_scale.py finds
  // the ones that do not.
  double pixelScale = 1.0;
  // The driver clip's motion for THIS frame, when one is armed. Null the rest
  // of the time, which is almost always -- so MotionPuppet costs nothing on a
  // cue that has not been given a driver.
  const deckboy::motion::MotionField* motion = nullptr;
  // Scratch for the effects that remember things, ONE SLOT PER STACK POSITION.
  //
  // Owned by the caller, because the stack itself is deliberately stateless: an
  // effect that remembered things internally could not be run twice, could not
  // be dumped headlessly, and would have to guess which cue it belonged to.
  //
  // Per position rather than one shared buffer, because there is now more than
  // one effect that needs memory -- feedback keeps the last frame, scotopic
  // keeps a lagging colour signal -- and a single buffer would have had them
  // overwriting each other the moment both were in one chain. Null everywhere
  // that has no scratch to offer, and those effects then do nothing rather than
  // pretend.
  std::vector<std::vector<std::uint8_t>>* effectState = nullptr;
  // Draws a picture as a grid of character cells, in place.
  //
  // TEXT MODE IS A LOOK, NOT A CUE KIND. It began as part of the video synth,
  // which meant the one thing people most want to do to a camera or a capture
  // card was the one thing they could only do to an oscillator. The renderer
  // never cared -- it samples its source with `cx * width / cols`, so any
  // picture has always worked.
  //
  // It arrives as a callback rather than as a call into the engine, because
  // the stack must stay a pure function of its inputs: that is what lets every
  // effect be dumped headlessly, benched, and run by the output and the
  // preview independently without either knowing about the other. Null when
  // nobody supplied one, and the effect then passes the picture through
  // unchanged rather than pretending.
  std::function<void(std::uint8_t*, int, int)> textMode;
  // The same for an HDR picture, in deep bytes (cue_effects_sampled.hpp).
  std::function<void(float*, int, int)> textModeDeep;

  // Set when this is NOT the first consumer of the deck this frame -- a second
  // output showing the same deck, say. Every stateful effect then reads what
  // the first consumer read and does not step, so all the outputs get the
  // identical picture instead of each one advancing the state again and the
  // screens drifting apart. The same fault the motion driver had, and the same
  // shape of answer.
  bool stateHold = false;
  // Whose picture this is, where its source is, and whether it is going out
  // live (true) or into a file: the pickup tube keeps charge per owner, and
  // what is too slow live is still drawn in a file.
  std::uint64_t pickupOwner = 0;
  double pickupSourceSeconds = -1.0;
  bool pickupLive = false;
  // Set on the inner runs of a see-through picture's Blur or Glow (below):
  // the picture is already premultiplied and its alpha is being dealt with,
  // so the effect works on the colour alone, as it does on an opaque one.
  bool colourOnly = false;

  // The deck's recent PLAYED audio, mono, newest last, at the audio rate.
  // Audioprint draws with it. Null wherever the caller has none to offer -- the
  // headless effect dump, a deck with no sound -- and the effect then passes
  // the picture through rather than inventing a signal, which is the same rule
  // the deck-aware audio effects follow in the other direction.
  const float* audioSamples = nullptr;
  std::size_t audioSampleCount = 0;
};
namespace detail {
// Kuwahara and infinite zoom on the processor: a file has the time for any
// size, a live picture only for the desk's small previews.
inline bool rsmpsOnProcessor([[maybe_unused]] const CueEffectContext& ctx) {
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_CPU_ORACLE
  return true;
#else
  return !ctx.pickupLive || static_cast<std::int64_t>(ctx.width) * ctx.height <= 640 * 360;
#endif
}
}  // namespace detail


namespace detail {
// RIPPLE DROP: one more each time Companion, a MIDI map or a cue asks for a
// drop. Every Mega Ripple drops a ring for each it has not seen yet.
inline std::atomic<std::uint32_t> gMegaRippleDrops {0};

inline std::uint8_t clamp8(double v) {
  return static_cast<std::uint8_t>(std::clamp(v, 0.0, 255.0));
}

// MELT's LIQUID surface at one point, from the height's slope across (hx) and
// down (hy) and the height itself (h): out = nx, ny (the bend), spec, irW (how
// much rainbow), iri r g b. gpu_effects.hlsl meltLiquidSurface is the same.
inline void meltLiquidSurface(double hx, double hy, double h, double t, double gloss, double out[7]) {
  const double nx = std::clamp(hx * 10.0, -1.5, 1.5), ny = std::clamp(hy * 10.0, -1.5, 1.5);
  const double len = std::sqrt(nx * nx + ny * ny + 1.0);
  const double nnx = -nx / len, nny = -ny / len, nz = 1.0 / len;
  const double lx = -0.3499, ly = -0.5997, lz = 0.7197;   // the light, from the upper left, normalised
  const double ndl = nnx * lx + nny * ly + nz * lz;
  const double rz = 2.0 * ndl * nz - lz;
  const double spec = std::pow(std::max(0.0, rz), 24.0) * gloss;
  const double fres = 1.0 - nz;
  const double film = h * 1.6 + (nx + ny) * 0.12 + t * 0.05;
  out[0] = nx;
  out[1] = ny;
  out[2] = spec;
  out[3] = std::clamp(std::max(0.0, fres - 0.25) * 0.8 * gloss + spec * 0.6, 0.0, 0.35);
  out[4] = 0.5 + 0.5 * std::cos(6.283185307179586 * (film + 0.0));
  out[5] = 0.5 + 0.5 * std::cos(6.283185307179586 * (film + 0.33));
  out[6] = 0.5 + 0.5 * std::cos(6.283185307179586 * (film + 0.67));
}

// CIRCUIT BEND's per-frame numbers, shared with the GPU plan
// (gpu_effects.cpp) so both draw the same picture.
constexpr int kBendTaps = 16;
struct CircuitBendSetup {
  int steps = 2;          // brightness bands
  double phase = 0.0;     // where the hue wheel has drifted to
  int block = 1;          // the colour grid, in pixels
  double ringAmt = 0.0;
  int stride = 1;         // the ringing's tap spacing, in pixels
  double taps[kBendTaps] = {};
  double ringHue = 0.0;   // how far the ringing turns the hue
  double tearP = 0.0;     // the chance a band of lines is torn this moment
  double tearPx = 0.0;    // how far a torn band slips, at most
  int bandH = 2;
  std::uint32_t tearFrame = 0;
};

inline double bendHash(std::uint32_t n) {
  n = (n ^ 61u) ^ (n >> 16); n = n + (n << 3); n = n ^ (n >> 4); n *= 0x27d4eb2du; n = n ^ (n >> 15);
  return static_cast<double>(n) / 4294967296.0;
}

inline CircuitBendSetup circuitBendSetup(int w, int h, std::int64_t frameIndex, double bands, double drift,
                                         double bleed, double ringing, double tears) {
  CircuitBendSetup cb;
  const double s = w / 480.0;
  const double t = static_cast<double>(frameIndex) / 60.0;
  cb.steps = 2 + static_cast<int>(std::lround(bands * 10.0));
  const double ph = t * drift * drift * 0.6 + 0.2 * std::sin(t * 0.23) * drift;
  cb.phase = ph - std::floor(ph);
  cb.block = std::max(1, static_cast<int>(std::lround(std::min(w, h) * bleed * bleed * 0.06)));
  cb.ringAmt = ringing * 1.6;
  cb.ringHue = ringing * 0.8;
  cb.stride = std::max(1, static_cast<int>(std::lround(s * 0.6)));
  for (int k = 1; k <= kBendTaps; ++k) {
    cb.taps[k - 1] = std::pow(0.8, k) * std::cos(2.0 * 3.141592653589793 * k / 6.0);
  }
  cb.tearP = tears * 0.3;
  cb.tearPx = w * 0.3 * tears;
  cb.bandH = std::max(2, static_cast<int>(std::lround(5.0 * s)));
  cb.tearFrame = static_cast<std::uint32_t>(frameIndex) / 4u;
  return cb;
}

// How far line y slips sideways this moment (0 for most lines).
inline int circuitBendShift(const CircuitBendSetup& cb, int w, int y) {
  (void) w;
  const std::uint32_t band = static_cast<std::uint32_t>(y / cb.bandH);
  if (bendHash(cb.tearFrame * 7919u + band * 31u) >= cb.tearP) return 0;
  return static_cast<int>(std::lround((bendHash(cb.tearFrame * 104729u + band * 17u + 1u) - 0.5) * cb.tearPx));
}

// The bent colour: the block's band picks a hue on the drifting wheel, the
// fine brightness (with its ringing) lights it, the brightest go pastel.
inline void circuitBendColour(const CircuitBendSetup& cb, double yBlock, double yFine, double ring, double out[3]) {
  const int band = std::min(cb.steps - 1, static_cast<int>(std::floor(yBlock * cb.steps)));
  // Each band a golden-ratio step round the wheel, so neighbours always
  // differ and no count of bands lands on red, green and blue alone.
  double hue = band * 0.618034 + cb.phase + ring * cb.ringHue;
  hue -= std::floor(hue);
  const double h6 = hue * 6.0;
  const int sector = std::min(5, static_cast<int>(std::floor(h6)));
  const double f = h6 - sector;
  const double sat = 0.9;
  const double p = 1.0 - sat, qq = 1.0 - sat * f, tt = 1.0 - sat * (1.0 - f);
  double r = 1, g = 1, b = 1;
  switch (sector) {
    case 0: r = 1; g = tt; b = p; break;
    case 1: r = qq; g = 1; b = p; break;
    case 2: r = p; g = 1; b = tt; break;
    case 3: r = p; g = qq; b = 1; break;
    case 4: r = tt; g = p; b = 1; break;
    default: r = 1; g = p; b = qq; break;
  }
  const double bright = 0.6 + 0.5 * yFine;   // the reference is never dark: neon on every band
  const double white = 0.35 * yFine * yFine;
  out[0] = r * bright * (1.0 - white) + white;
  out[1] = g * bright * (1.0 - white) + white;
  out[2] = b * bright * (1.0 - white) + white;
}

// The classic 4x4 Bayer matrix, scaled to 0..15.
inline int bayer4(int x, int y) {
  static const int kMatrix[4][4] = {
    { 0,  8,  2, 10},
    {12,  4, 14,  6},
    { 3, 11,  1,  9},
    {15,  7, 13,  5},
  };
  return kMatrix[y & 3][x & 3];
}

// Motion mosh works on a quarter-scale luma plane rather than the full raster.
// Block matching is the expensive half of the effect and it is measuring where
// large regions went, not resolving detail — the same reasoning that puts grain
// flow on a third-resolution buffer. A quarter scale cuts the matcher's work
// sixteenfold and the smear it drives is indistinguishable, because a smear's
// whole job is to destroy detail along one axis.
//
// The search radius is in DOWNSAMPLED pixels, so ±6 here reaches 24 pixels of
// real motion per frame — well past anything that reads as movement at 60fps,
// and past the point where a codec's own estimator gives up.
inline constexpr int kMoshScale = 4;
inline constexpr int kMoshSearch = 6;

// How many workers to split a frame across.
//
// Capped rather than "all of them": a show is not only compositing, and taking
// every core for an effect stack starves the decoder threads that are feeding
// it. Sixteen is well past the point where memory bandwidth, not arithmetic,
// is the limit for this kind of work.
inline unsigned effectWorkers() {
  static const unsigned workers = [] {
    unsigned hw = std::thread::hardware_concurrency();
    if (hw == 0) hw = 4;              // the standard is allowed to say "no idea"
    return std::min(hw, 16u);
  }();
  return workers;
}

// THE WORKERS, KEPT. parallelRows used to start its threads on every call and
// join them at the end. One effect on one frame is fine that way; a show is
// not one effect. Fifteen layers with two effects each (and blur and glow
// split each pass) started several hundred threads a frame, and with fifteen
// decoders also wanting the cores, starting them cost more than the work:
// blur took 2.2 ms on a 480x270 frame and 5.8 ms on one sixteen times the
// size (measured 2026-11-11). These threads are made once and wait.
//
// Correctness rules, because a race here would be in every picture:
//  - One job at a time (callerLock). A second caller waits its turn.
//  - Bands are handed out under the lock, with the job's own task pointer,
//    and the job is cleared only when every band has FINISHED -- so a worker
//    that wakes late cannot run a band of a job that has already returned.
//  - A call from inside a job (a worker, or the caller while it helps) runs
//    inline: waiting for the pool from inside the pool would never end.
//  - The pool is never destroyed. Its threads sleep on a condition variable
//    and the process ends around them, with no static-destruction order to
//    get wrong.
class RowPool {
 public:
  static RowPool& instance() {
    static RowPool* pool = new RowPool(effectWorkers() > 1 ? effectWorkers() - 1 : 0);
    return *pool;
  }

  static bool& insideJob() {
    static thread_local bool inside = false;
    return inside;
  }

  // task(i) for every i in [0, count), on the pool and the calling thread.
  void run(int count, const std::function<void(int)>& task) {
    if (count <= 0) return;
    if (threads_.empty() || count == 1 || insideJob()) {
      for (int i = 0; i < count; ++i) task(i);
      return;
    }
    std::lock_guard<std::mutex> turn(callerLock_);
    insideJob() = true;
    std::unique_lock<std::mutex> lock(mutex_);
    task_ = &task;
    count_ = count;
    next_ = 0;
    remaining_ = count;
    wake_.notify_all();
    while (next_ < count_) {
      const int i = next_++;
      lock.unlock();
      task(i);
      lock.lock();
      --remaining_;
    }
    done_.wait(lock, [this] { return remaining_ == 0; });
    task_ = nullptr;
    count_ = 0;
    lock.unlock();
    insideJob() = false;
  }

 private:
  explicit RowPool(unsigned workers) {
    threads_.reserve(workers);
    for (unsigned k = 0; k < workers; ++k) {
      threads_.emplace_back([this] { work(); });
    }
  }

  void work() {
    insideJob() = true;
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
      wake_.wait(lock, [this] { return task_ != nullptr && next_ < count_; });
      const int i = next_++;
      const std::function<void(int)>* task = task_;
      lock.unlock();
      (*task)(i);
      lock.lock();
      if (--remaining_ == 0) done_.notify_all();
    }
  }

  std::mutex callerLock_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::condition_variable done_;
  const std::function<void(int)>* task_ = nullptr;
  int count_ = 0;
  int next_ = 0;
  int remaining_ = 0;
  std::vector<std::thread> threads_;
};

// Run `fn(firstRow, lastRow)` over the frame, split into bands.
//
// Every effect here writes each output row from inputs that are either in that
// same row or in an untouched COPY of the frame, so the bands cannot see each
// other's work and the result is identical to running it serially. The two that
// are not row-independent (block glitch, which shifts overlapping random bands
// in a fixed RNG order) simply do not use this.
//
// The bands run on RowPool's kept threads. The size gate keeps the hand-off
// from dominating tiny frames; with no threads to start it is far cheaper
// than it was, so the gate is lower than the 120000 pixels it used to be.
// A COPY OF THE PICTURE an effect reads while it writes over it, in a buffer
// this thread keeps and lends out: a fresh 8 MB (33 MB at 4K) allocation a
// frame paid its page faults every time, in fourteen effects. Borrowed from a
// small per-thread pool and given back when it goes out of scope, so two
// copies alive at once (an effect inside another) never share a buffer. Read
// it through data() or [] -- including from the effect workers, which see the
// lending thread's buffer through the pointer.
template <typename S>
class PictureCopy {
 public:
  PictureCopy(const std::vector<S>& from, std::size_t values) : buf_(take()) {
    buf_->assign(from.begin(), from.begin() + static_cast<std::ptrdiff_t>(std::min(values, from.size())));
  }
  explicit PictureCopy(const std::vector<S>& from) : PictureCopy(from, from.size()) {}
  PictureCopy(const PictureCopy&) = delete;
  PictureCopy& operator=(const PictureCopy&) = delete;
  ~PictureCopy() { pool().push_back(std::move(buf_)); }
  const S* data() const { return buf_->data(); }
  std::size_t size() const { return buf_->size(); }
  const S& operator[](std::size_t i) const { return (*buf_)[i]; }

 private:
  using Buf = std::unique_ptr<std::vector<S>>;
  static std::vector<Buf>& pool() {
    static thread_local std::vector<Buf> free;
    return free;
  }
  static Buf take() {
    auto& free = pool();
    if (free.empty()) return std::make_unique<std::vector<S>>();
    Buf b = std::move(free.back());
    free.pop_back();
    return b;
  }
  Buf buf_;
};
using FrameCopy = PictureCopy<std::uint8_t>;

// std::lround, exactly (half away from zero), without the library call MSVC
// makes for it -- two a pixel in the warps. Truncate, then step by the part
// left over: v - trunc(v) is exact for any |v| an int can hold, which the
// clamp keeps it to (a position that far off the picture clamps to an edge
// either way).
inline int roundHalfAway(double v) {
  v = v < -1.0e9 ? -1.0e9 : (v > 1.0e9 ? 1.0e9 : v);
  const int i = static_cast<int>(v);
  const double rest = v - i;
  return rest >= 0.5 ? i + 1 : (rest <= -0.5 ? i - 1 : i);
}

template <typename Fn>
inline void parallelRows(int height, int width, Fn fn) {
  const unsigned workers = effectWorkers();
  if (workers < 2 || height < 2 ||
      static_cast<long long>(height) * width < 40000) {
    fn(0, height);
    return;
  }
  const int bands = static_cast<int>(std::min<unsigned>(
    workers, static_cast<unsigned>(height)));
  const int rowsPerBand = (height + bands - 1) / bands;
  const std::function<void(int)> band = [&fn, height, rowsPerBand](int b) {
    const int first = b * rowsPerBand;
    const int last = std::min(height, first + rowsPerBand);
    if (first < last) fn(first, last);
  };
  RowPool::instance().run(bands, band);
}

// A 256-entry table for any effect whose output channel depends only on its
// input channel.
//
// Invert, posterise, solarise and the rest were evaluating the same handful of
// double expressions two million times a frame to produce, at most, 256
// distinct answers. Building the table with the SAME expression keeps the
// result identical to the arithmetic it replaces -- this is a lookup of the old
// answer, not a new approximation of it.
template <typename Fn>
inline void buildChannelLut(std::uint8_t (&lut)[256], Fn f) {
  for (int v = 0; v < 256; ++v) {
    lut[v] = f(v);
  }
}

// Apply a channel table across the frame. Alpha is left alone.
inline void applyChannelLut(std::uint8_t* pixels, int width, int height,
                            const std::uint8_t (&lut)[256]) {
  parallelRows(height, width, [&](int firstRow, int lastRow) {
    for (int y = firstRow; y < lastRow; ++y) {
      std::uint8_t* p = pixels + static_cast<std::size_t>(y) * width * 4;
      for (int x = 0; x < width; ++x, p += 4) {
        p[0] = lut[p[0]];
        p[1] = lut[p[1]];
        p[2] = lut[p[2]];
      }
    }
  });
}

// ── The basics' shared machinery (2026-10-29) ──────────────────────────────

// ── SEE-THROUGH PICTURES (2026-12-20) ──────────────────────────────────────
//
// Blur and Glow worked on the colour alone, so on a picture with see-through
// parts (a keyed clip, a PNG, a timer with no backdrop, a text cue) the blur
// stopped dead at the edge and the glow's halo had nowhere to go: the clear
// pixels round the letters stayed clear. On such a picture both now run on
// the premultiplied colour and carry the alpha with them. An opaque picture
// takes the old path untouched, so it looks exactly as it always did.
// DECKBOY_OLD_ALPHA_LOOK=1 puts back the looks of before 2026-12-20: Blur and
// Glow on the colour alone, the layer styles round the box, words drawn
// straight onto the output. A way back for a show built on the old look.
inline bool oldAlphaLook() {
  static const bool old = [] {
#if defined(_MSC_VER)
    char* buf = nullptr;
    std::size_t len = 0;
    const bool on = _dupenv_s(&buf, &len, "DECKBOY_OLD_ALPHA_LOOK") == 0 && buf && *buf && *buf != '0';
    std::free(buf);
    return on;
#else
    const char* v = std::getenv("DECKBOY_OLD_ALPHA_LOOK");
    return v && *v && *v != '0';
#endif
  }();
  return old;
}
inline bool hasSeeThrough(const std::uint8_t* px, std::size_t count) {
  if (oldAlphaLook()) return false;
  for (std::size_t i = 0; i < count; ++i) {
    if (px[i * 4 + 3] != 255) return true;
  }
  return false;
}
inline void premultiplyRgba(std::uint8_t* px, int w, int h) {
  parallelRows(h, w, [&](int firstRow, int lastRow) {
    for (int y = firstRow; y < lastRow; ++y) {
      std::uint8_t* p = px + static_cast<std::size_t>(y) * w * 4;
      for (int x = 0; x < w; ++x, p += 4) {
        const unsigned a = p[3];
        for (int k = 0; k < 3; ++k) p[k] = static_cast<std::uint8_t>((p[k] * a + 127) / 255);
      }
    }
  });
}
inline void unpremultiplyRgba(std::uint8_t* px, int w, int h) {
  parallelRows(h, w, [&](int firstRow, int lastRow) {
    for (int y = firstRow; y < lastRow; ++y) {
      std::uint8_t* p = px + static_cast<std::size_t>(y) * w * 4;
      for (int x = 0; x < w; ++x, p += 4) {
        const unsigned a = p[3];
        if (a == 0) {
          p[0] = p[1] = p[2] = 0;
        } else if (a < 255) {
          for (int k = 0; k < 3; ++k) p[k] = static_cast<std::uint8_t>(std::min(255u, (p[k] * 255u + a / 2) / a));
        }
      }
    }
  });
}

inline double smoothstep01(double edge0, double edge1, double x) {
  const double t = std::clamp((x - edge0) / (edge1 - edge0), 0.0, 1.0);
  return t * t * (3.0 - 2.0 * t);
}

// THE BLUR that blur, sharpen and glow share: box passes, of which three are
// within a few percent of a gaussian. Each pass is a running sum, so the cost
// per pixel does not grow with the radius. RGB only; alpha is left alone.
//
// The horizontal pass slides along each row in place. The vertical one keeps a
// running sum per column for a band of columns and walks it down the rows, so
// the reads still go along memory rather than down it.
inline void boxBlurRgb(std::uint8_t* px, int w, int h, int rx, int ry, int passes) {
  if (w <= 0 || h <= 0) {
    return;
  }
  rx = std::clamp(rx, 0, w);
  ry = std::clamp(ry, 0, h);
  const std::size_t rowBytes = static_cast<std::size_t>(w) * 4;
  for (int pass = 0; pass < passes; ++pass) {
    if (rx > 0) {
      // sum / span as a multiply and a shift, rounded: an integer division per
      // channel per pixel per pass was most of what this cost.
      const std::uint64_t inv = ((std::uint64_t {1} << 32) + static_cast<std::uint64_t>(rx)) /
                                static_cast<std::uint64_t>(2 * rx + 1);
      parallelRows(h, w, [&](int firstRow, int lastRow) {
        std::vector<std::uint8_t> line(rowBytes);
        for (int y = firstRow; y < lastRow; ++y) {
          std::uint8_t* row = px + static_cast<std::size_t>(y) * rowBytes;
          std::memcpy(line.data(), row, rowBytes);
          std::uint32_t sum[3] = {0, 0, 0};
          for (int k = -rx; k <= rx; ++k) {
            const std::uint8_t* src = line.data() + static_cast<std::size_t>(std::clamp(k, 0, w - 1)) * 4;
            sum[0] += src[0];
            sum[1] += src[1];
            sum[2] += src[2];
          }
          for (int x = 0; x < w; ++x) {
            std::uint8_t* dst = row + static_cast<std::size_t>(x) * 4;
            dst[0] = static_cast<std::uint8_t>((sum[0] * inv + (std::uint64_t {1} << 31)) >> 32);
            dst[1] = static_cast<std::uint8_t>((sum[1] * inv + (std::uint64_t {1} << 31)) >> 32);
            dst[2] = static_cast<std::uint8_t>((sum[2] * inv + (std::uint64_t {1} << 31)) >> 32);
            const std::uint8_t* in = line.data() + static_cast<std::size_t>(std::min(x + rx + 1, w - 1)) * 4;
            const std::uint8_t* out = line.data() + static_cast<std::size_t>(std::max(x - rx, 0)) * 4;
            sum[0] += in[0] - out[0];
            sum[1] += in[1] - out[1];
            sum[2] += in[2] - out[2];
          }
        }
      });
    }
    if (ry > 0) {
      const std::uint64_t inv = ((std::uint64_t {1} << 32) + static_cast<std::uint64_t>(ry)) /
                                static_cast<std::uint64_t>(2 * ry + 1);
      // Bands of COLUMNS here: each worker walks its band down the whole height.
      // The row a step subtracts has already been written, so each band keeps
      // the last ry + 1 ORIGINAL rows of its own columns in a ring, rather than
      // the whole frame being copied for every pass.
      parallelRows(w, h, [&](int firstCol, int lastCol) {
        const int cols = lastCol - firstCol;
        const std::size_t first = static_cast<std::size_t>(firstCol) * 4;
        const std::size_t bandBytes = static_cast<std::size_t>(cols) * 4;
        const int keep = ry + 1;
        std::vector<std::uint8_t> ring(static_cast<std::size_t>(keep) * bandBytes);
        std::vector<std::uint32_t> sum(static_cast<std::size_t>(cols) * 3, 0);
        for (int k = -ry; k <= ry; ++k) {
          const std::uint8_t* row = px + static_cast<std::size_t>(std::clamp(k, 0, h - 1)) * rowBytes + first;
          for (int c = 0; c < cols; ++c) {
            sum[c * 3] += row[c * 4];
            sum[c * 3 + 1] += row[c * 4 + 1];
            sum[c * 3 + 2] += row[c * 4 + 2];
          }
        }
        for (int y = 0; y < h; ++y) {
          std::uint8_t* row = px + static_cast<std::size_t>(y) * rowBytes + first;
          std::memcpy(ring.data() + static_cast<std::size_t>(y % keep) * bandBytes, row, bandBytes);
          // Ahead of y, so not yet written (the clamp only repeats the last row
          // on the final step, whose sum is not used).
          const std::uint8_t* in = px + static_cast<std::size_t>(std::min(y + ry + 1, h - 1)) * rowBytes + first;
          const std::uint8_t* out = ring.data() + static_cast<std::size_t>(std::max(y - ry, 0) % keep) * bandBytes;
          for (int c = 0; c < cols; ++c) {
            const int o = c * 4;
            row[o] = static_cast<std::uint8_t>((sum[c * 3] * inv + (std::uint64_t {1} << 31)) >> 32);
            row[o + 1] = static_cast<std::uint8_t>((sum[c * 3 + 1] * inv + (std::uint64_t {1} << 31)) >> 32);
            row[o + 2] = static_cast<std::uint8_t>((sum[c * 3 + 2] * inv + (std::uint64_t {1} << 31)) >> 32);
            sum[c * 3] += in[o] - out[o];
            sum[c * 3 + 1] += in[o + 1] - out[o + 1];
            sum[c * 3 + 2] += in[o + 2] - out[o + 2];
          }
        }
      });
    }
  }
}

// A box-averaged copy at 1/factor of the size, for the effects whose job is to
// remove detail (the blur, the glow): there is none to keep at full size.
inline void downsampleRgba(const std::uint8_t* src, int w, int h, int factor,
                           std::vector<std::uint8_t>& out, int& ow, int& oh) {
  ow = std::max(1, (w + factor - 1) / factor);
  oh = std::max(1, (h + factor - 1) / factor);
  out.assign(static_cast<std::size_t>(ow) * oh * 4, 0);
  const int smallW = ow;
  parallelRows(oh, w * factor, [&](int firstRow, int lastRow) {
    for (int sy = firstRow; sy < lastRow; ++sy) {
      const int y0 = sy * factor;
      const int y1 = std::min(h, y0 + factor);
      for (int sx = 0; sx < smallW; ++sx) {
        const int x0 = sx * factor;
        const int x1 = std::min(w, x0 + factor);
        unsigned sum[4] = {0, 0, 0, 0};
        for (int y = y0; y < y1; ++y) {
          const std::uint8_t* q = src + (static_cast<std::size_t>(y) * w + x0) * 4;
          for (int x = x0; x < x1; ++x, q += 4) {
            sum[0] += q[0];
            sum[1] += q[1];
            sum[2] += q[2];
            sum[3] += q[3];
          }
        }
        const unsigned n = static_cast<unsigned>((y1 - y0) * (x1 - x0));
        std::uint8_t* d = out.data() + (static_cast<std::size_t>(sy) * smallW + sx) * 4;
        for (int c = 0; c < 4; ++c) {
          d[c] = static_cast<std::uint8_t>(sum[c] / n);
        }
      }
    }
  });
}

// The small buffer read back at full size, BILINEARLY: read back per cell, a
// blur shows its cells (wavefront did). fn(pixel, rgb) for every pixel.
template <typename Fn>
inline void upsampleRgb(const std::vector<std::uint8_t>& small, int sw, int sh,
                        std::uint8_t* pixels, int w, int h, Fn fn) {
  std::vector<int> x0s(static_cast<std::size_t>(w)), x1s(static_cast<std::size_t>(w));
  std::vector<double> txs(static_cast<std::size_t>(w));
  const double scaleX = static_cast<double>(sw) / w;
  for (int x = 0; x < w; ++x) {
    const double fx = std::clamp((x + 0.5) * scaleX - 0.5, 0.0, sw - 1.0);
    x0s[x] = static_cast<int>(fx) * 4;
    x1s[x] = std::min(sw - 1, static_cast<int>(fx) + 1) * 4;
    txs[x] = fx - std::floor(fx);
  }
  const double scaleY = static_cast<double>(sh) / h;
  parallelRows(h, w, [&](int firstRow, int lastRow) {
    for (int y = firstRow; y < lastRow; ++y) {
      const double fy = std::clamp((y + 0.5) * scaleY - 0.5, 0.0, sh - 1.0);
      const int y0 = static_cast<int>(fy);
      const int y1 = std::min(sh - 1, y0 + 1);
      const double ty = fy - y0;
      const std::uint8_t* top = small.data() + static_cast<std::size_t>(y0) * sw * 4;
      const std::uint8_t* bottom = small.data() + static_cast<std::size_t>(y1) * sw * 4;
      std::uint8_t* row = pixels + static_cast<std::size_t>(y) * w * 4;
      for (int x = 0; x < w; ++x) {
        const int a = x0s[x];
        const int b = x1s[x];
        const double tx = txs[x];
        double rgb[3];
        for (int c = 0; c < 3; ++c) {
          const double t = top[a + c] + (top[b + c] - top[a + c]) * tx;
          const double u = bottom[a + c] + (bottom[b + c] - bottom[a + c]) * tx;
          rgb[c] = t + (u - t) * ty;
        }
        fn(row + static_cast<std::size_t>(x) * 4, rgb);
      }
    }
  });
}

// A reusable barrier, for work that is many small DEPENDENT steps.
//
// parallelRows above creates its threads per call, which is right for one pass
// over a frame and wrong for reaction-diffusion: that is hundreds of steps on a
// small grid, and paying the hand-off once per step made the effect 1.8x
// SLOWER than running it on one core. Measured, not guessed.
//
// So the threads are created once and parked here between steps instead.
class Barrier {
 public:
  explicit Barrier(int parties) : parties_(parties) {}

  void arriveAndWait() {
    std::unique_lock<std::mutex> lock(mutex_);
    const unsigned long long myGeneration = generation_;
    if (++waiting_ == parties_) {
      waiting_ = 0;
      ++generation_;          // releases everyone parked on this generation
      condition_.notify_all();
    } else {
      condition_.wait(lock, [&] { return generation_ != myGeneration; });
    }
  }

 private:
  std::mutex mutex_;
  std::condition_variable condition_;
  int parties_;
  int waiting_ = 0;
  unsigned long long generation_ = 0;
};

// Run `step(round, firstRow, lastRow)` for every round, split into bands, with
// every band finished before `between(round)` runs and `between` finished
// before the next round starts.
//
// The two barriers are the whole contract: the first says every band has
// written its output, the second says the coordinator's swap has happened. A
// band that raced past either would read a half-updated grid.
template <typename Step, typename Between>
inline void iteratedBands(int rounds, int rows, int minRowsPerBand,
                          Step step, Between between) {
  const unsigned workers = effectWorkers();
  const int bands = static_cast<int>(std::min<long long>(
    workers, std::max(1, rows / std::max(1, minRowsPerBand))));
  if (rounds <= 0) {
    return;
  }
  if (bands < 2) {
    for (int round = 0; round < rounds; ++round) {
      step(round, 0, rows);
      between(round);
    }
    return;
  }
  const int rowsPerBand = (rows + bands - 1) / bands;
  Barrier barrier(bands);
  std::vector<std::thread> helpers;
  helpers.reserve(static_cast<std::size_t>(bands - 1));
  for (int band = 1; band < bands; ++band) {
    const int first = std::min(rows, band * rowsPerBand);
    const int last = std::min(rows, first + rowsPerBand);
    helpers.emplace_back([&, first, last] {
      for (int round = 0; round < rounds; ++round) {
        if (first < last) {
          step(round, first, last);
        }
        barrier.arriveAndWait();   // everyone has written
        barrier.arriveAndWait();   // the coordinator has swapped
      }
    });
  }
  for (int round = 0; round < rounds; ++round) {
    step(round, 0, std::min(rows, rowsPerBand));
    barrier.arriveAndWait();
    between(round);
    barrier.arriveAndWait();
  }
  for (std::thread& helper : helpers) {
    helper.join();
  }
}

}  // namespace detail


// ---------------------------------------------------------------------------
// Stages shared with the video synth.
//
// These began life inside rebuildVideoSynthFrame and were only ever available
// to a synth cue, which is a waste: a pixel sort is at least as interesting on
// a face as on an oscillator. They live here now and the synth calls them, so
// there is ONE implementation rather than two that drift.
//
// All of them take a raw buffer plus its dimensions, because the synth runs
// them on its small internal raster while a cue runs them on the frame.
// ---------------------------------------------------------------------------

// Runs of bright pixels within a row, sorted by brightness. The dragged,
// melted look: bright material slides along the row and pools against whatever
// stops it.
//
// S: std::uint8_t, or float for an HDR picture (cue_effects_sampled.hpp).
template <typename S>
inline void applyPixelSort(S* pixels, int w, int h, double amount,
                           double bias = 0.5, bool reverse = false) {
  if (!pixels || w <= 2 || h <= 0 || amount <= 0.01) {
    return;
  }
  // The threshold FALLS as the amount rises, so more of each row qualifies and
  // the runs grow longer. Driving run length directly instead would cut spans
  // at arbitrary points and read as banding rather than flow.
  // bias moves the qualifying brightness up or down. At 0.5 it contributes
  // nothing and the threshold is what amount alone decided.
  const int threshold = std::clamp(static_cast<int>(
    200.0 - std::clamp(amount, 0.0, 1.0) * 170.0 +
    (std::clamp(bias, 0.0, 1.0) - 0.5) * 2.0 * 60.0), 2, 253);
  constexpr bool kBytes = std::is_same_v<S, std::uint8_t>;
  auto luma = [&](std::size_t o) {
    if constexpr (kBytes) {
      return (pixels[o + 2] * 77 + pixels[o + 1] * 151 + pixels[o + 0] * 28) >> 8;
    } else {
      return (pixels[o + 2] * 77.0f + pixels[o + 1] * 151.0f + pixels[o + 0] * 28.0f) / 256.0f;
    }
  };
  // Rows are independent -- each one only ever reads and writes itself -- so
  // this splits across cores. The run buffer moves INSIDE the band: one shared
  // scratch vector across threads would be a race, and it is the only mutable
  // state here.
  detail::parallelRows(h, w, [&](int firstRow, int lastRow) {
  // Bytes: the brightness and the pixel in one whole number (below). Floats:
  // the brightness, then the pixel.
  std::vector<std::conditional_t<kBytes, std::uint64_t, std::array<S, 5>>> run;
  for (int y = firstRow; y < lastRow; ++y) {
    const std::size_t rowOff = static_cast<std::size_t>(y) * w * 4;
    int x = 0;
    while (x < w) {
      if (luma(rowOff + static_cast<std::size_t>(x) * 4) < threshold) {
        ++x;
        continue;
      }
      const int begin = x;
      while (x < w &&
             luma(rowOff + static_cast<std::size_t>(x) * 4) >= threshold) {
        ++x;
      }
      const int len = x - begin;
      if (len < 3) {
        continue;
      }
      run.clear();
      run.reserve(static_cast<std::size_t>(len));
      for (int i = 0; i < len; ++i) {
        if constexpr (!kBytes) {
          const std::size_t at = rowOff + static_cast<std::size_t>(begin + i) * 4;
          const S l = luma(at);
          run.push_back({reverse ? -l : l, pixels[at], pixels[at + 1], pixels[at + 2], pixels[at + 3]});
        } else {
        std::uint32_t px = 0;
        std::memcpy(&px, pixels + rowOff + static_cast<std::size_t>(begin + i) * 4, 4);
        // THE KEY IS BUILT ONCE PER PIXEL, NOT ONCE PER COMPARISON.
        //
        // The comparator below used to recompute both pixels' luma every time
        // it was called -- six multiplies per comparison, and a sort makes
        // about n log n of them, so a long run paid for its own luma dozens of
        // times over. At a 4K output pixel sort measured 50.7ms a frame, the
        // most expensive effect in the set.
        //
        // Luma is 16 bits (255 * 256 at most), so the whole ordering fits in
        // one 64-bit key: luma in the high half, the pixel itself in the low
        // half as the tiebreak that keeps the result identical on every
        // platform. Sorting plain integers is then all the comparator has to
        // do. Reversing flips the luma half only -- ties still break upward on
        // the pixel, exactly as before.
        const std::uint32_t lumaKey = static_cast<std::uint32_t>(
          ((px >> 16) & 0xFF) * 77 + ((px >> 8) & 0xFF) * 151 + (px & 0xFF) * 28);
        const std::uint64_t ordered = reverse ? (65535u - lumaKey) : lumaKey;
        run.push_back((ordered << 32) | px);
        }
      }
      // A TOTAL ORDER, not just a luma comparison. std::sort says nothing about
      // how it orders elements it considers equal, and two standard libraries
      // do not have to agree -- sorting by luma alone left every equal-luma
      // pixel free to land anywhere, so the same cue rendered visibly
      // differently on macOS than on Windows. Caught by diffing the two byte
      // for byte, and invisible any other way. The pixel in the key's low half
      // is that tiebreak, so this is a plain integer sort with the same result
      // everywhere.
      std::sort(run.begin(), run.end());
      for (int i = 0; i < len; ++i) {
        S* const to = pixels + rowOff + static_cast<std::size_t>(begin + i) * 4;
        if constexpr (kBytes) {
          const std::uint32_t px =
            static_cast<std::uint32_t>(run[static_cast<std::size_t>(i)] & 0xFFFFFFFFu);
          std::memcpy(to, &px, 4);
        } else {
          std::copy_n(run[static_cast<std::size_t>(i)].begin() + 1, 4, to);
        }
      }
    }
  }
  });
}

// Displaced scanline bands plus red/blue separation: the corrupted-frame look.
// Bands are whole rows because that is how real decode corruption presents --
// a block row loses sync and the rest of the line arrives shifted.
// pixelScale: as CueEffectContext::pixelScale. The tears are drawn in the
// full picture's pixels and scaled, so a reduced copy tears in the same places.
template <typename S>
inline void applyBlockGlitch(S* pixels, int w, int h, double amount,
                             std::uint32_t seed, double bandScale = 0.5,
                             double tearScale = 0.0, double pixelScale = 1.0) {
  if (!pixels || w <= 2 || h <= 0 || amount <= 0.01) {
    return;
  }
  amount = std::clamp(amount, 0.0, 1.0);
  std::uint32_t state = seed | 1u;
  auto rnd = [&state]() {
    state ^= state << 13; state ^= state >> 17; state ^= state << 5;
    return state;
  };
  // bands scales how many tears there are, tear width how far one can slide.
  // At 0.5 and 0 respectively both are what they were before they existed.
  const int bands = std::max(1, static_cast<int>(
    (1.0 + amount * 14.0) * (0.5 + std::clamp(bandScale, 0.0, 1.0))));
  const double tearWidth = 1.0 + std::clamp(tearScale, 0.0, 1.0) * 2.0;
  const double ps = std::clamp(pixelScale, 0.01, 1.0);
  const int fullW = static_cast<int>(std::lround(w / ps));
  const int fullH = static_cast<int>(std::lround(h / ps));
  std::vector<S> rowCopy(static_cast<std::size_t>(w) * 4);
  const std::size_t rowBytes = rowCopy.size() * sizeof(S);
  for (int b = 0; b < bands; ++b) {
    const int fy0 = static_cast<int>(rnd() % static_cast<std::uint32_t>(std::max(1, fullH)));
    const int fhgt = 1 + static_cast<int>(rnd() % static_cast<std::uint32_t>(
      std::max(1, static_cast<int>(fullH * amount / 8) + 1)));
    const int fshift = static_cast<int>(
      (static_cast<int>(rnd() % static_cast<std::uint32_t>(std::max(1, fullW / 3))) -
       (fullW / 6)) * tearWidth);
    const int y0 = static_cast<int>(fy0 * ps);
    const int hgt = std::max(1, static_cast<int>(std::lround(fhgt * ps)));
    const int shift = static_cast<int>(std::lround(fshift * ps));
    for (int y = y0; y < std::min(h, y0 + hgt); ++y) {
      S* row = pixels + static_cast<std::size_t>(y) * w * 4;
      std::memcpy(rowCopy.data(), row, rowBytes);
      // WRAPPED, not clamped: a clamped shift smears its edge pixel across the
      // gap, which reads as a stretch. Wrapping reads as torn, which is what
      // corruption actually looks like.
      //
      // A wrapped shift is a ROTATION, so it is two bulk copies rather than a
      // four-byte memcpy per pixel. The per-pixel version moved the same bytes
      // and cost 27ms on a 4K frame doing it.
      const int rot = ((shift % w) + w) % w;   // dst[x] = src[(x - rot) mod w]
      if (rot == 0) {
        std::memcpy(row, rowCopy.data(), rowBytes);
      } else {
        const std::size_t head = static_cast<std::size_t>(rot) * 4;
        const std::size_t tail = static_cast<std::size_t>(w - rot) * 4;
        std::memcpy(row, rowCopy.data() + tail, head * sizeof(S));
        std::memcpy(row + head, rowCopy.data(), tail * sizeof(S));
      }
    }
  }
  const int sep = static_cast<int>(std::lround((static_cast<int>(amount * (fullW / 60.0)) + 1) * ps));
  for (int y = 0; y < h; ++y) {
    S* row = pixels + static_cast<std::size_t>(y) * w * 4;
    std::memcpy(rowCopy.data(), row, rowBytes);
    for (int x = 0; x < w; ++x) {
      const int xr = std::clamp(x + sep, 0, w - 1);
      const int xb = std::clamp(x - sep, 0, w - 1);
      row[static_cast<std::size_t>(x) * 4 + 2] = rowCopy[static_cast<std::size_t>(xr) * 4 + 2];
      row[static_cast<std::size_t>(x) * 4 + 0] = rowCopy[static_cast<std::size_t>(xb) * 4 + 0];
    }
  }
}

// ---------------------------------------------------------------------------
// applyCueEffectStack — run the operator's stack over a BGRA/RGBA buffer.
//
// Pixels are 4 bytes; the first three are colour in whatever order the caller
// uses. Every effect here is channel-symmetric except ChannelOffset, which
// says in its own comment what it assumes.
// ---------------------------------------------------------------------------
// AN RGBA PICTURE MADE `factor` TIMES SMALLER, each pixel the average of the
// factor x factor block it covers. Colour is weighted by alpha, so the clear
// part of a keyed or alpha clip does not bleed its (meaningless) colour into
// the edge. Edge columns and rows that do not fill a block are dropped: less
// than one output pixel.
inline void shrinkRgbaBox(const std::uint8_t* src, int width, int height, int factor,
                          std::vector<std::uint8_t>& out, int& outW, int& outH) {
  outW = std::max(1, width / factor);
  outH = std::max(1, height / factor);
  out.resize(static_cast<std::size_t>(outW) * outH * 4);
  const std::size_t stride = static_cast<std::size_t>(width) * 4;
  const std::uint32_t area = static_cast<std::uint32_t>(factor * factor);
  detail::parallelRows(outH, outW * factor, [&](int firstRow, int lastRow) {
    for (int y = firstRow; y < lastRow; ++y) {
      std::uint8_t* row = out.data() + static_cast<std::size_t>(y) * outW * 4;
      for (int x = 0; x < outW; ++x) {
        std::uint32_t r = 0, g = 0, b = 0, a = 0;
        for (int j = 0; j < factor; ++j) {
          const std::uint8_t* p = src + (static_cast<std::size_t>(y) * factor + j) * stride +
                                  static_cast<std::size_t>(x) * factor * 4;
          for (int i = 0; i < factor; ++i, p += 4) {
            r += p[0] * p[3];
            g += p[1] * p[3];
            b += p[2] * p[3];
            a += p[3];
          }
        }
        std::uint8_t* d = row + static_cast<std::size_t>(x) * 4;
        if (a == 0) {
          d[0] = d[1] = d[2] = d[3] = 0;
        } else {
          d[0] = static_cast<std::uint8_t>((r + a / 2) / a);
          d[1] = static_cast<std::uint8_t>((g + a / 2) / a);
          d[2] = static_cast<std::uint8_t>((b + a / 2) / a);
          d[3] = static_cast<std::uint8_t>((a + area / 2) / area);
        }
      }
    }
  });
}

// MEGA RIPPLE, out of applyCueEffectStack: MSVC allows a function only so many
// block-scope statics (C2603), and this effect keeps six scratch buffers.
// MEGA RIPPLE'S WATER, shared by the CPU effect and the GPU plan
// (gpu_effects.cpp), so the two can never disagree about the surface: the
// state (heights, sizes, the drops seen) is advanced here once a frame unless
// ctx.stateHold, and the grid's slope and light are worked out from it. The
// four grids are RW x RH; false when there is no state or the picture is too
// small. The pool (FLOW and MELT) stays the CPU effect's own.
struct MegaRippleWater {
  int RW = 0, RH = 0, PW = 0, PH = 0;
  std::vector<float> gx, gy, lit, glow;
};
inline bool megaRippleWater(std::vector<std::uint8_t>* state, const CueEffectContext& ctx, double amt, double pA,
                            double pB, double pC, double pF, MegaRippleWater& water) {
  if (!state) return false;
  const int W = ctx.width, H = ctx.height;
  if (W < 8 || H < 8) return false;
  const int RW = std::max(16, W / 4), RH = std::max(9, H / 4);
  const int PW = std::max(2, W / 2), PH = std::max(2, H / 2);
  const std::size_t rcount = static_cast<std::size_t>(RW) * RH;
  const std::size_t pcount = static_cast<std::size_t>(PW) * PH;
  const std::size_t kHead = 32;
  const std::size_t bytes = kHead + rcount * 2 * sizeof(float) + pcount * 3 * sizeof(std::uint16_t);
  std::vector<std::uint8_t>& store = *state;
  auto headerAt = [&](int i) { std::int32_t v; std::memcpy(&v, store.data() + i * 4, 4); return v; };
  auto setHeader = [&](int i, std::int32_t v) { std::memcpy(store.data() + i * 4, &v, 4); };
  if (store.size() != bytes || headerAt(0) != RW || headerAt(1) != RH || headerAt(2) != PW || headerAt(3) != PH) {
    store.assign(bytes, 0);
    setHeader(0, RW); setHeader(1, RH); setHeader(2, PW); setHeader(3, PH);
    setHeader(4, static_cast<std::int32_t>(detail::gMegaRippleDrops.load()));
  }
  float* hA = reinterpret_cast<float*>(store.data() + kHead);
  float* hB = hA + rcount;
  // header 5: which height buffer is "now"; 6: whether the pool holds a picture yet
  float* now = headerAt(5) ? hB : hA;
  float* before = headerAt(5) ? hA : hB;
  if (!ctx.stateHold) {
    std::uint64_t rng = (ctx.frameIndex + 1) * 0x9E3779B97F4A7C15ull ^ static_cast<std::uint64_t>(RW) * 0xBF58476D1CE4E5B9ull;
    auto next01 = [&]() {
      rng ^= rng >> 30; rng *= 0xBF58476D1CE4E5B9ull; rng ^= rng >> 27; rng *= 0x94D049BB133111EBull; rng ^= rng >> 31;
      return static_cast<double>(rng >> 11) / 9007199254740992.0;
    };
    const double radius = 1.5 + pC * 6.0;   // grid cells
    auto drop = [&](double fx01, double fy01, double r, double amp) {
      const int cx = static_cast<int>(fx01 * RW), cy = static_cast<int>(fy01 * RH), ri = static_cast<int>(std::ceil(r));
      for (int j = -ri; j <= ri; ++j) {
        for (int i = -ri; i <= ri; ++i) {
          const int x = cx + i, y = cy + j;
          if (x < 1 || y < 1 || x >= RW - 1 || y >= RH - 1) continue;
          const double d = std::sqrt(static_cast<double>(i * i + j * j)) / r;
          if (d > 1.0) continue;
          now[static_cast<std::size_t>(y) * RW + x] += static_cast<float>(amp * 0.5 * (std::cos(d * 3.14159265358979) + 1.0));
        }
      }
    };
    // RAIN: up to twenty drops a second, counted at thirty frames a second
    const double perFrame = pA * pA * 20.0 / 30.0;
    int drops = static_cast<int>(perFrame);
    if (next01() < perFrame - drops) ++drops;
    for (int i = 0; i < drops; ++i) drop(next01(), next01(), radius * (0.6 + 0.8 * next01()), 0.8 + 0.8 * next01());
    // RIPPLE DROP: a bigger ring for each one asked for since the last frame
    const std::uint32_t asked = detail::gMegaRippleDrops.load();
    const std::uint32_t seen = static_cast<std::uint32_t>(headerAt(4));
    for (std::uint32_t i = 0; i < std::min<std::uint32_t>(8u, asked - seen); ++i) drop(0.15 + 0.7 * next01(), 0.15 + 0.7 * next01(), radius * 1.8, 2.2);
    setHeader(4, static_cast<std::int32_t>(asked));
    // CALM: how quickly the rings die away
    const float damp = static_cast<float>(0.90 + (1.0 - pB) * 0.097);   // calm 1: rings gone in a few frames; 0: they linger
    for (int step = 0; step < 2; ++step) {
      for (int y = 1; y < RH - 1; ++y) {
        for (int x = 1; x < RW - 1; ++x) {
          const std::size_t k = static_cast<std::size_t>(y) * RW + x;
          before[k] = ((now[k - 1] + now[k + 1] + now[k - RW] + now[k + RW]) * 0.5f - before[k]) * damp;
        }
      }
      std::swap(now, before);
    }
    setHeader(5, now == hB ? 1 : 0);
  }
  // the water's slope and light, per grid cell
  water.RW = RW; water.RH = RH; water.PW = PW; water.PH = PH;
  std::vector<float>& gx = water.gx;
  std::vector<float>& gy = water.gy;
  std::vector<float>& lit = water.lit;
  std::vector<float>& glow = water.glow;
  gx.resize(rcount); gy.resize(rcount); lit.resize(rcount); glow.resize(rcount);
  const double shine = pF;
  const double lx = -0.4, ly = 0.5, lz = 0.75, ll = std::sqrt(lx * lx + ly * ly + lz * lz);
  for (int y = 0; y < RH; ++y) {
    for (int x = 0; x < RW; ++x) {
      const std::size_t k = static_cast<std::size_t>(y) * RW + x;
      const float dx = now[static_cast<std::size_t>(y) * RW + std::min(RW - 1, x + 1)] - now[static_cast<std::size_t>(y) * RW + std::max(0, x - 1)];
      const float dy = now[static_cast<std::size_t>(std::min(RH - 1, y + 1)) * RW + x] - now[static_cast<std::size_t>(std::max(0, y - 1)) * RW + x];
      gx[k] = dx; gy[k] = dy;
      // the surface's normal against a light up and to the left
      const double nxs = -dx * 4.0 * amt, nys = -dy * 4.0 * amt, nzs = 1.0, nl = std::sqrt(nxs * nxs + nys * nys + nzs * nzs);
      const double nd = (nxs * lx + nys * ly + nzs * lz) / (nl * ll);
      // reflection of the light about the normal, seen from straight on
      const double rz = 2.0 * nd * (nzs / nl) - lz / ll;
      double spec = rz > 0.0 ? rz : 0.0;
      spec = spec * spec; spec = spec * spec; spec = spec * spec; spec = spec * spec;   // ^16
      const double caustic = std::min(0.45, (static_cast<double>(dx) * dx + static_cast<double>(dy) * dy) * 6.0 * amt);
      lit[k] = static_cast<float>(0.88 + 0.18 * nd);
      glow[k] = static_cast<float>(255.0 * shine * (spec * 1.2 + caustic));
    }
  }
  return true;
}

// THE RIPPLES' SHOW STEP, shared by Mega Ripple and Super Ripple: the picture
// read bilinearly at x + gx * bend (the grid's slope, a share of `bend`
// pixels), the pool mixed in where Mega Ripple keeps one, the colour mode
// (0 the picture's own, 1 chrome, 2 gold), then times the grid's light plus
// its glow. The GPU's mripShowMain does this line for line, so a grid made
// on the CPU draws the same picture on either.
inline void rippleShow(std::vector<std::uint8_t>& pixels, const CueEffectContext& ctx, const std::uint8_t* src,
                       const MegaRippleWater& water, double bend, int mode, const std::uint16_t* pool, bool usePool,
                       double poolMix) {
  const float* GX = water.gx.data(); const float* GY = water.gy.data(); const float* LIT = water.lit.data(); const float* GLOW = water.glow.data();
  const std::uint8_t* from = src;
  const std::uint16_t* P = pool;
  const int RW = water.RW, RH = water.RH, PW = water.PW, PH = water.PH;
  const int W = ctx.width, H = ctx.height;
  std::uint8_t* to = pixels.data();
  detail::parallelRows(H, W * 6, [=](int firstRow, int lastRow) {
    for (int y = firstRow; y < lastRow; ++y) {
      const double gyf = std::clamp((y + 0.5) * RH / H - 0.5, 0.0, RH - 1.001);
      const int ry0 = static_cast<int>(gyf);
      const double rty = gyf - ry0;
      const int ry1 = std::min(RH - 1, ry0 + 1);
      for (int x = 0; x < W; ++x) {
        const double gxf = std::clamp((x + 0.5) * RW / W - 0.5, 0.0, RW - 1.001);
        const int rx0 = static_cast<int>(gxf);
        const double rtx = gxf - rx0;
        const int rx1 = std::min(RW - 1, rx0 + 1);
        const std::size_t k00 = static_cast<std::size_t>(ry0) * RW + rx0, k10 = static_cast<std::size_t>(ry0) * RW + rx1;
        const std::size_t k01 = static_cast<std::size_t>(ry1) * RW + rx0, k11 = static_cast<std::size_t>(ry1) * RW + rx1;
        auto mix4 = [&](const float* a) {
          return (a[k00] * (1 - rtx) + a[k10] * rtx) * (1 - rty) + (a[k01] * (1 - rtx) + a[k11] * rtx) * rty;
        };
        const double sx = std::clamp(x + mix4(GX) * bend, 0.0, W - 1.001);
        const double sy = std::clamp(y + mix4(GY) * bend, 0.0, H - 1.001);
        const int x0 = static_cast<int>(sx), y0 = static_cast<int>(sy);
        const double tx = sx - x0, ty = sy - y0;
        const std::uint8_t* p00 = from + (static_cast<std::size_t>(y0) * W + x0) * 4;
        const std::uint8_t* p10 = p00 + 4;
        const std::uint8_t* p01 = p00 + static_cast<std::size_t>(W) * 4;
        const std::uint8_t* p11 = p01 + 4;
        double c3[3];
        for (int c = 0; c < 3; ++c) {
          c3[c] = (p00[c] * (1 - tx) + p10[c] * tx) * (1 - ty) + (p01[c] * (1 - tx) + p11[c] * tx) * ty;
        }
        if (usePool) {
          const double px = std::clamp(sx * 0.5 - 0.25, 0.0, PW - 1.001), py = std::clamp(sy * 0.5 - 0.25, 0.0, PH - 1.001);
          const int qx = static_cast<int>(px), qy = static_cast<int>(py);
          const double qtx = px - qx, qty = py - qy;
          const int qx1 = std::min(PW - 1, qx + 1), qy1 = std::min(PH - 1, qy + 1);
          for (int c = 0; c < 3; ++c) {
            const double v = ((P[(static_cast<std::size_t>(qy) * PW + qx) * 3 + c] * (1 - qtx) + P[(static_cast<std::size_t>(qy) * PW + qx1) * 3 + c] * qtx) * (1 - qty) +
                              (P[(static_cast<std::size_t>(qy1) * PW + qx) * 3 + c] * (1 - qtx) + P[(static_cast<std::size_t>(qy1) * PW + qx1) * 3 + c] * qtx) * qty) / 256.0;
            c3[c] = c3[c] * (1.0 - poolMix) + v * poolMix;
          }
        }
        if (mode != 0) {
          const double lum = (0.3 * c3[0] + 0.55 * c3[1] + 0.15 * c3[2]) / 255.0;
          if (mode == 1) {
            const double v = lum * lum * (3.0 - 2.0 * lum) * 255.0;
            c3[0] = v * 0.82; c3[1] = v * 0.88; c3[2] = v;
          } else {
            const double a = std::clamp(lum / 0.6, 0.0, 1.0), b = std::clamp((lum - 0.6) / 0.4, 0.0, 1.0);
            c3[0] = (0.12 + (0.95 - 0.12) * a + (1.0 - 0.95) * b) * 255.0;
            c3[1] = (0.04 + (0.62 - 0.04) * a + (0.93 - 0.62) * b) * 255.0;
            c3[2] = (0.0 + 0.08 * a + (0.6 - 0.08) * b) * 255.0;
          }
        }
        const double l = mix4(LIT), gl = mix4(GLOW);
        std::uint8_t* dp = to + (static_cast<std::size_t>(y) * W + x) * 4;
        for (int c = 0; c < 3; ++c) dp[c] = static_cast<std::uint8_t>(std::clamp(c3[c] * l + gl, 0.0, 255.0));
        dp[3] = static_cast<std::uint8_t>((p00[3] * (1 - tx) + p10[3] * tx) * (1 - ty) + (p01[3] * (1 - tx) + p11[3] * tx) * ty);
      }
    }
  });
}

inline void applyMegaRipple(std::vector<std::uint8_t>& pixels, const CueEffect& fx, const CueEffectContext& ctx,
                            std::vector<std::uint8_t>* state, double amt, double pA, double pB, double pC,
                            double pD, double pE, double pF) {
  // MEGA RIPPLE (board BBfda3Tf, James 2026-11-25; the name came off a
  // physically simulated die, 6: even = MEGA). Real ripples: a wave
  // equation on a grid a quarter of the picture's size, with rain, and
  // RIPPLE DROP from Companion, MIDI or a cue, dropping rings into it.
  // The rings spread, cross and bounce off the edges. The picture is seen
  // through the water: bent by the slope of the surface, glinting where
  // it faces the light, brighter where the rings focus it. Under the
  // water the picture can FLOW and MELT: a kept pool at half size,
  // pushed along a slow current and the ripples' own slope, as Melt
  // keeps its drips. Everything is read bilinearly: the bend is a
  // fraction of a pixel at the edge of a ring, and a whole-pixel step is
  // what the eye catches.
  if (!state) return;
  const int W = ctx.width, H = ctx.height;
  static thread_local MegaRippleWater water;
  if (!megaRippleWater(state, ctx, amt, pA, pB, pC, pF, water)) return;
  const int RW = water.RW, RH = water.RH, PW = water.PW, PH = water.PH;
  const std::size_t pcount = static_cast<std::size_t>(PW) * PH;
  const std::size_t kHead = 32;
  const std::size_t rcount = static_cast<std::size_t>(RW) * RH;
  std::vector<std::uint8_t>& store = *state;
  auto headerAt = [&](int i) { std::int32_t v; std::memcpy(&v, store.data() + i * 4, 4); return v; };
  auto setHeader = [&](int i, std::int32_t v) { std::memcpy(store.data() + i * 4, &v, 4); };
  std::uint16_t* pool = reinterpret_cast<std::uint16_t*>(store.data() + kHead + rcount * 2 * sizeof(float));
  const double t = ctx.seconds >= 0.0 ? ctx.seconds : static_cast<double>(ctx.frameIndex) / 30.0;
  const std::vector<float>& gx = water.gx;
  const std::vector<float>& gy = water.gy;
  const std::size_t total = static_cast<std::size_t>(W) * H;
  static thread_local std::vector<std::uint8_t> src;
  src.assign(pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(total * 4));
  // FLOW and MELT: the kept pool, at half size, 8.8 fixed point
  const bool pooled = pD > 0.001 || pE > 0.001;
  if (pooled && !ctx.stateHold) {
    const bool fresh = headerAt(6) == 0;
    const double keep = pE * 0.965;
    const double push = pD * 0.012 * PW;   // pool pixels a frame, at most about one percent of the width
    static thread_local std::vector<std::uint16_t> next;
    next.resize(pcount * 3);
    const std::uint8_t* from = src.data();
    for (int y = 0; y < PH; ++y) {
      for (int x = 0; x < PW; ++x) {
        const double qx = static_cast<double>(x) / PW, qy = static_cast<double>(y) / PH;
        // a slow current, plus the slope of the water above it
        const std::size_t rk = static_cast<std::size_t>(std::min(RH - 1, y * RH / PH)) * RW + std::min(RW - 1, x * RW / PW);
        const double fxv = push * (std::sin(qy * 5.0 + t * 0.7) + std::sin((qx + qy) * 3.5 - t * 0.9)) * 0.5 + gx[rk] * 2.0 * pD;
        const double fyv = push * (std::cos(qx * 5.0 - t * 0.6) + std::cos((qx - qy) * 4.0 + t * 0.8)) * 0.5 + gy[rk] * 2.0 * pD;
        const double sx = std::clamp(x - fxv, 0.0, PW - 1.001), sy = std::clamp(y - fyv, 0.0, PH - 1.001);
        const int x0 = static_cast<int>(sx), y0 = static_cast<int>(sy);
        const double tx = sx - x0, ty = sy - y0;
        const int ix = std::min(W - 1, x * 2), iy = std::min(H - 1, y * 2);
        const std::uint8_t* here = from + (static_cast<std::size_t>(iy) * W + ix) * 4;
        for (int c = 0; c < 3; ++c) {
          auto at = [&](int xx, int yy) { return static_cast<double>(pool[(static_cast<std::size_t>(yy) * PW + xx) * 3 + c]); };
          const double old = fresh ? here[c] * 256.0
            : (at(x0, y0) * (1 - tx) + at(std::min(PW - 1, x0 + 1), y0) * tx) * (1 - ty) +
              (at(x0, std::min(PH - 1, y0 + 1)) * (1 - tx) + at(std::min(PW - 1, x0 + 1), std::min(PH - 1, y0 + 1)) * tx) * ty;
          const double v = here[c] * 256.0 * (1.0 - keep) + old * keep;
          next[(static_cast<std::size_t>(y) * PW + x) * 3 + c] = static_cast<std::uint16_t>(std::clamp(v, 0.0, 65535.0));
        }
      }
    }
    std::memcpy(pool, next.data(), pcount * 3 * sizeof(std::uint16_t));
    setHeader(6, 1);
  }
  const bool usePool = pooled && headerAt(6) != 0;
  const double poolMix = std::min(1.0, pD * 0.6 + pE);
  // RIPPLE (the amount): how far the water bends the picture, a share of the short side
  const double bend = amt * 0.05 * std::min(W, H);
  const int mode = std::clamp(fx.choiceA, 0, 2);   // 0 the picture's own, 1 chrome, 2 gold
  rippleShow(pixels, ctx, src.data(), water, bend, mode, pool, usePool, poolMix);
}

// SUPER RIPPLE'S FIELD, shared by the CPU effect and the GPU plan
// (gpu_effects.cpp), as Mega Ripple's water is: the flow, its light and its
// shine on a grid about 135 cells across the short side, drawn by rippleShow
// (the GPU's mripShowMain). Stateless: everything is the time on the clock.
//
// The flow is a warp of a warp (a field read at a point that a second field
// has moved), of seven crossed waves turning at their own rates, so it rolls
// and billows like smoke instead of rippling like water; a slow wave rolls
// through on top. The flow is also a height: its slope shades the surface and
// catches a highlight, so the picture reads as molten. The light MULTIPLIES
// the picture, so black stays black and only the picture shines.
inline bool superRippleField(const CueEffectContext& ctx, double pA, double pB, double pC, double pD, double pE,
                             MegaRippleWater& field) {
  const int W = ctx.width, H = ctx.height;
  if (W < 8 || H < 8) return false;
  const double shortSide = static_cast<double>(std::min(W, H));
  const double cell = shortSide / 135.0;
  const int RW = std::max(8, static_cast<int>(std::lround(W / cell)));
  const int RH = std::max(8, static_cast<int>(std::lround(H / cell)));
  field.RW = RW; field.RH = RH; field.PW = 1; field.PH = 1;
  const std::size_t n = static_cast<std::size_t>(RW) * RH;
  field.gx.assign(n, 0.0f); field.gy.assign(n, 0.0f); field.lit.assign(n, 1.0f); field.glow.assign(n, 0.0f);
  static thread_local std::vector<float> height;
  height.assign(n, 0.0f);
  const double t = ctx.seconds >= 0.0 ? ctx.seconds : static_cast<double>(ctx.frameIndex) / 30.0;
  const double speed = 0.12 * std::pow(40.0, pA);       // SPEED: 0.12 .. 4.8
  const double scale = 3.5 * std::pow(0.2, pB);         // SIZE: fine curls .. one swirl
  const double warp = 0.6 + 5.4 * pC;                   // SMOKE: how far the second field moves the first
  const double wave = 1.2 * pE;                         // WAVE
  constexpr int kOct = 7;
  static const double kFreq[kOct] = {1.0, 1.7, 2.9, 4.3, 6.1, 8.7, 12.3};
  double dirX[kOct], dirY[kOct], phase[kOct], amp[kOct], rate[kOct], ampSum = 0.0;
  for (int k = 0; k < kOct; ++k) {
    const double a = 0.4 + k * 2.399963229728653;       // the golden angle: no two waves line up
    dirX[k] = std::cos(a) * kFreq[k];
    dirY[k] = std::sin(a) * kFreq[k];
    phase[k] = 0.3 + k * 1.7;
    amp[k] = std::pow(0.62, k);
    rate[k] = 0.3 + 0.13 * k;
    ampSum += amp[k];
  }
  const double tt = t * speed;
  auto fbm = [&](double x, double y, double time, double seed) {
    double acc = 0.0;
    for (int k = 0; k < kOct; ++k) {
      acc += amp[k] * std::sin(x * dirX[k] + y * dirY[k] + phase[k] + seed * (k + 1) + time * rate[k]);
    }
    return acc / ampSum;
  };
  const double wavePhase = std::fmod(t * speed * 6.3, 6.283185307179586);
  float* GX = field.gx.data(); float* GY = field.gy.data(); float* HT = height.data();
  detail::parallelRows(RH, RW * 40, [&](int firstRow, int lastRow) {
    for (int y = firstRow; y < lastRow; ++y) {
      const double v = ((y + 0.5) * H / RH - H * 0.5) / shortSide;
      for (int x = 0; x < RW; ++x) {
        const double u = ((x + 0.5) * W / RW - W * 0.5) / shortSide;
        const double sx = u * scale, sy = v * scale;
        const double qx = fbm(sx, sy, tt, 0.0), qy = fbm(sx + 5.2, sy + 1.3, tt, 1.7);
        const double rx = fbm(sx + warp * qx, sy + warp * qy, tt * 1.3, 3.1);
        const double ry = fbm(sx + warp * qx + 1.7, sy + warp * qy + 9.2, tt * 1.3, 4.4);
        const double w = wave * std::sin((u * 0.9 - v * 0.4) * 4.0 - wavePhase);
        const std::size_t k = static_cast<std::size_t>(y) * RW + x;
        GX[k] = static_cast<float>(rx + 0.6 * w);
        GY[k] = static_cast<float>(ry + 0.3 * w);
        HT[k] = static_cast<float>(rx * 0.6 + ry * 0.4 + 0.3 * w);
      }
    }
  });
  // the light: the slope of the height, in short-side units
  const double step = 1.0 / 135.0;
  const double lx0 = -0.45, ly0 = -0.55, lz0 = 0.7;
  const double ln = std::sqrt(lx0 * lx0 + ly0 * ly0 + lz0 * lz0);
  const double lx = lx0 / ln, ly = ly0 / ln, lz = lz0 / ln;
  const double hz0 = lz + 1.0, hn = std::sqrt(lx * lx + ly * ly + hz0 * hz0);
  const double hx = lx / hn, hy = ly / hn, hz = hz0 / hn;
  const double gloss = pD;
  for (int y = 0; y < RH; ++y) {
    const int y0 = std::max(0, y - 1), y1 = std::min(RH - 1, y + 1);
    for (int x = 0; x < RW; ++x) {
      const int x0 = std::max(0, x - 1), x1 = std::min(RW - 1, x + 1);
      const double du = (HT[static_cast<std::size_t>(y) * RW + x1] - HT[static_cast<std::size_t>(y) * RW + x0]) / ((x1 - x0) * step);
      const double dv = (HT[static_cast<std::size_t>(y1) * RW + x] - HT[static_cast<std::size_t>(y0) * RW + x]) / ((y1 - y0) * step);
      double nx = -du * 0.148, ny = -dv * 0.148, nz = 1.0;
      const double nn = std::sqrt(nx * nx + ny * ny + nz * nz);
      nx /= nn; ny /= nn; nz /= nn;
      const double diff = std::clamp(nx * lx + ny * ly + nz * lz, 0.0, 1.0);
      const double spec = std::pow(std::clamp(nx * hx + ny * hy + nz * hz, 0.0, 1.0), 60.0);
      const double shade = 0.55 + 0.6 * diff;
      field.lit[static_cast<std::size_t>(y) * RW + x] =
        static_cast<float>(shade * (1.0 - 0.3 * gloss) + 0.3 * gloss + gloss * spec * 2.5);
    }
  }
  return true;
}

inline void applySuperRipple(std::vector<std::uint8_t>& pixels, const CueEffect& fx, const CueEffectContext& ctx,
                             double amt, double pA, double pB, double pC, double pD, double pE) {
  static thread_local MegaRippleWater field;
  if (!superRippleField(ctx, pA, pB, pC, pD, pE, field)) return;
  const std::size_t total = static_cast<std::size_t>(ctx.width) * ctx.height;
  static thread_local std::vector<std::uint8_t> src;
  src.assign(pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(total * 4));
  // MELT (the amount): how far the flow carries the picture, a share of the short side
  const double bend = amt * 0.3 * std::min(ctx.width, ctx.height);
  rippleShow(pixels, ctx, src.data(), field, bend, std::clamp(fx.choiceA, 0, 2), nullptr, false, 0.0);
}

#include "cue_effects_sampled.hpp"

inline void applyCueEffectStack(std::vector<std::uint8_t>& pixels,
                                const std::vector<CueEffect>& stack,
                                const CueEffectContext& ctx) {
  if (pixels.empty() || stack.empty() || ctx.width <= 0 || ctx.height <= 0) {
    return;
  }
  const std::size_t count = static_cast<std::size_t>(ctx.width) * ctx.height;
  if (pixels.size() < count * 4) {
    return;
  }

  for (std::size_t stackIndex = 0; stackIndex < stack.size(); ++stackIndex) {
    const CueEffect& fx = stack[stackIndex];
    // The scratch this effect is allowed to remember things in, or null. Keyed
    // by POSITION in the stack, so two effects that both need memory get one
    // each and neither can tread on the other -- which is what a single shared
    // buffer would have meant the moment a second stateful effect existed.
    std::vector<std::uint8_t>* state =
      (ctx.effectState && stackIndex < ctx.effectState->size())
        ? &(*ctx.effectState)[stackIndex] : nullptr;
    (void) state;
    const double amt = std::clamp(static_cast<double>(fx.amount), 0.0, 1.0);
    // Named once. See the note on CueEffect: A=0.5, B=0, C=0, D=0 is the
    // "as it was before this parameter existed" position for every effect.
    const double pA = std::clamp(static_cast<double>(fx.paramA), 0.0, 1.0);
    const double pB = std::clamp(static_cast<double>(fx.paramB), 0.0, 1.0);
    const double pC = std::clamp(static_cast<double>(fx.paramC), 0.0, 1.0);
    const double pD = std::clamp(static_cast<double>(fx.paramD), 0.0, 1.0);
    const double pE = std::clamp(static_cast<double>(fx.paramE), 0.0, 1.0);
    const double pF = std::clamp(static_cast<double>(fx.paramF), 0.0, 1.0);
    (void) pC; (void) pD; (void) pE; (void) pF;
#if defined(DECKBOY_EXPERIMENTAL_PICKUP_TUBE)
    if(fx.kind==CueEffectKind::PickupTube&&!ctx.stateHold&&(fx.bypassed||!std::isfinite(amt)||amt<=.0005))pickup::release(state);
#endif
    if (fx.kind == CueEffectKind::None || fx.bypassed || amt <= 0.0005) {
      continue;   // zero and bypass both cost nothing
    }
    // A SEE-THROUGH PICTURE'S BLUR AND GLOW spread into the clear parts (see
    // hasSeeThrough). Blur: the premultiplied colour and the alpha are each
    // blurred by the same blur, so a soft edge fades out rather than going
    // dark. Glow: the halo of the premultiplied colour, its alpha at least as
    // strong as its light, so it shows over whatever is behind the layer.
    if (!ctx.colourOnly && (fx.kind == CueEffectKind::Blur || fx.kind == CueEffectKind::Glow) &&
        detail::hasSeeThrough(pixels.data(), count)) {
      CueEffectContext inner = ctx;
      inner.colourOnly = true;
      inner.effectState = nullptr;
      const std::vector<CueEffect> one {fx};
      // A pixel the effect left as it was keeps its own colour exactly: the
      // trip through premultiplied 8 bits and back is not exact on its own
      // (a flat picture at alpha 90 came back one level brighter).
      const std::vector<std::uint8_t> original(pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(count * 4));
      detail::premultiplyRgba(pixels.data(), ctx.width, ctx.height);
      const std::vector<std::uint8_t> before(pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(count * 4));
      if (fx.kind == CueEffectKind::Blur) {
        std::vector<std::uint8_t> alpha(count * 4);
        for (std::size_t i = 0; i < count; ++i) {
          const std::uint8_t a = pixels[i * 4 + 3];
          alpha[i * 4] = alpha[i * 4 + 1] = alpha[i * 4 + 2] = a;
          alpha[i * 4 + 3] = 255;
        }
        applyCueEffectStack(pixels, one, inner);
        applyCueEffectStack(alpha, one, inner);
        for (std::size_t i = 0; i < count; ++i) {
          std::uint8_t* p = &pixels[i * 4];
          const std::uint8_t a = alpha[i * 4];
          p[3] = std::max({a, p[0], p[1], p[2]});
        }
      } else {
        applyCueEffectStack(pixels, one, inner);
        for (std::size_t i = 0; i < count; ++i) {
          std::uint8_t* p = &pixels[i * 4];
          p[3] = std::max({p[3], p[0], p[1], p[2]});
        }
      }
      std::vector<std::uint8_t> same(count, 0);
      for (std::size_t i = 0; i < count; ++i) same[i] = std::memcmp(&before[i * 4], &pixels[i * 4], 4) == 0;
      detail::unpremultiplyRgba(pixels.data(), ctx.width, ctx.height);
      for (std::size_t i = 0; i < count; ++i) {
        if (same[i]) std::memcpy(&pixels[i * 4], &original[i * 4], 4);
      }
      continue;
    }
    switch (fx.kind) {
      case CueEffectKind::Invert: {
        // pivot: the picture folds around pA rather than always around mid
        // grey. At 0.5 that is 255-v, which is what this always did.
        // spread: each channel inverts by a different amount, so the negative
        // comes back coloured. At 0 all three match and nothing changes.
        const double pivot = pA * 255.0;
        std::uint8_t lut[3][256];
        for (int c = 0; c < 3; ++c) {
          const double channelAmt = amt * (1.0 - pB * (c * 0.5));
          for (int v = 0; v < 256; ++v) {
            const double folded = 2.0 * pivot - v;
            lut[c][v] = detail::clamp8(v * (1.0 - channelAmt) + folded * channelAmt);
          }
        }
        detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            std::uint8_t* p = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
            for (int x = 0; x < ctx.width; ++x, p += 4) {
              p[0] = lut[0][p[0]];
              p[1] = lut[1][p[1]];
              p[2] = lut[2][p[2]];
            }
          }
        });
        break;
      }
      case CueEffectKind::Posterise: {
        // Amount picks the level count: 1.0 is brutal (2 levels), low amounts
        // barely touch it. Inverted deliberately -- "more effect" should mean
        // "fewer levels", which is not what a naive mapping gives.
        const int levels = std::max(2, static_cast<int>(std::lround(2 + (1.0 - amt) * 30)));
        // band curve: quantise through a gamma so the bands bunch into the
        // shadows or the highlights. At 0.5 the exponent is 1 and the spacing
        // is even, which is what this always did.
        // channel skew: a different level count per channel, which is what
        // turns posterising into false colour. At 0 all three match.
        const double curve = std::pow(2.0, (pA - 0.5) * 2.0);
        std::uint8_t lut[3][256];
        for (int c = 0; c < 3; ++c) {
          const int channelLevels = std::max(2, levels - static_cast<int>(
            std::lround(pB * c * (levels - 2) * 0.5)));
          const double channelStep = 255.0 / (channelLevels - 1);
          for (int v = 0; v < 256; ++v) {
            if (curve == 1.0) {
              lut[c][v] = detail::clamp8(std::round(v / channelStep) * channelStep);
            } else {
              const double shaped = std::pow(v / 255.0, curve) * 255.0;
              const double banded = std::round(shaped / channelStep) * channelStep;
              lut[c][v] = detail::clamp8(
                std::pow(std::clamp(banded / 255.0, 0.0, 1.0), 1.0 / curve) * 255.0);
            }
          }
        }
        detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            std::uint8_t* p = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
            for (int x = 0; x < ctx.width; ++x, p += 4) {
              p[0] = lut[0][p[0]];
              p[1] = lut[1][p[1]];
              p[2] = lut[2][p[2]];
            }
          }
        });
        break;
      }
      case CueEffectKind::Colour: {
        // ASSUMES R, G, B IN THAT ORDER: the engine's CPU frames are RGBA
        // (libav_decoder). Unlike the channel-symmetric effects round it, a
        // hue turn and a tint have a direction -- on BGRA a red tint would
        // come out blue -- so this one says so, as ChannelOffset does.
        //
        // Hue turn: the luminance-keeping rotation about the grey axis (the
        // matrix CSS hue-rotate uses). Wash out: toward Rec 709 luma. Tint:
        // the tint colour's chroma, its own luma taken out, laid on in
        // proportion to how far a pixel is from black and from white, so
        // black and white never move and the midtones take the colour.
        const double angle = (pA - 0.5) * 2.0 * 3.14159265358979;   // half a turn either way
        const double cosA = std::cos(angle);
        const double sinA = std::sin(angle);
        const double m[9] = {
          0.2126 + cosA * 0.7874 - sinA * 0.2126, 0.7152 - cosA * 0.7152 - sinA * 0.7152,
          0.0722 - cosA * 0.0722 + sinA * 0.9278,
          0.2126 - cosA * 0.2126 + sinA * 0.1430, 0.7152 + cosA * 0.2848 + sinA * 0.1400,
          0.0722 - cosA * 0.0722 - sinA * 0.2830,
          0.2126 - cosA * 0.2126 - sinA * 0.7874, 0.7152 - cosA * 0.7152 + sinA * 0.7152,
          0.0722 + cosA * 0.9278 + sinA * 0.0722,
        };
        // The tint colour, fully saturated, round the wheel from red.
        const double sector = std::clamp(pC, 0.0, 1.0) * 6.0;
        const double f = sector - std::floor(sector);
        double tr = 1.0, tg = 0.0, tb = 0.0;
        switch (static_cast<int>(std::floor(sector)) % 6) {
          case 0: tr = 1.0; tg = f; tb = 0.0; break;
          case 1: tr = 1.0 - f; tg = 1.0; tb = 0.0; break;
          case 2: tr = 0.0; tg = 1.0; tb = f; break;
          case 3: tr = 0.0; tg = 1.0 - f; tb = 1.0; break;
          case 4: tr = f; tg = 0.0; tb = 1.0; break;
          default: tr = 1.0; tg = 0.0; tb = 1.0 - f; break;
        }
        const double tintLuma = 0.2126 * tr + 0.7152 * tg + 0.0722 * tb;
        const double dr = tr - tintLuma, dg = tg - tintLuma, db = tb - tintLuma;
        const double keep = 1.0 - std::clamp(static_cast<double>(pD), 0.0, 1.0);
        const double tint = std::clamp(static_cast<double>(pB), 0.0, 1.0);
        detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            std::uint8_t* p = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
            for (int x = 0; x < ctx.width; ++x, p += 4) {
              const double r0 = p[0] / 255.0, g0 = p[1] / 255.0, b0 = p[2] / 255.0;
              double r = m[0] * r0 + m[1] * g0 + m[2] * b0;
              double g = m[3] * r0 + m[4] * g0 + m[5] * b0;
              double b = m[6] * r0 + m[7] * g0 + m[8] * b0;
              const double luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;
              r = luma + (r - luma) * keep;
              g = luma + (g - luma) * keep;
              b = luma + (b - luma) * keep;
              if (tint > 0.0) {
                const double reach = std::clamp(std::min(luma, 1.0 - luma) * 2.0, 0.0, 1.0);
                r += (luma + dr * reach - r) * tint;
                g += (luma + dg * reach - g) * tint;
                b += (luma + db * reach - b) * tint;
              }
              p[0] = detail::clamp8((r0 + (r - r0) * amt) * 255.0 + 0.5);
              p[1] = detail::clamp8((g0 + (g - g0) * amt) * 255.0 + 0.5);
              p[2] = detail::clamp8((b0 + (b - b0) * amt) * 255.0 + 0.5);
            }
          }
        });
        break;
      }
      case CueEffectKind::ColourReplace: {
        // AFTER EFFECTS' "CHANGE TO COLOR", hue mode. Every colour within the
        // range of `from` turns by the distance from `from` to `to`, so the
        // band keeps its own variation and each pixel keeps its brightness and
        // chroma: the shading survives the change. Greys have no hue to
        // change, and the near-greys fade out of it, or noise on a white wall
        // would flicker through the new colour.
        //
        // R, G, B in that order, as the Colour effect assumes.
        //
        // In float, with the divisions and the grey gate looked up by chroma
        // (max - min, 0-255), and a colour outside the band leaves after its
        // hue: in double with every step worked out it cost 46 ms at 4K.
        const float from = static_cast<float>(pA);
        const float turn = static_cast<float>(pC - pA);
        const float halfWidth = static_cast<float>(0.03 + pB * 0.22);   // +-11 deg, up to +-90
        const float soft = static_cast<float>(0.02 + pD * 0.2);
        const float edge = halfWidth + soft;
        const float invSoft = 1.0f / soft;
        float gate[256];
        float inverse[256];
        for (int c = 0; c < 256; ++c) {
          gate[c] = static_cast<float>(detail::smoothstep01(6.0, 40.0, c) * amt);
          inverse[c] = c > 0 ? 1.0f / static_cast<float>(c) : 0.0f;
        }
        detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            std::uint8_t* p = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
            for (int x = 0; x < ctx.width; ++x, p += 4) {
              const int r = p[0], g = p[1], b = p[2];
              const int mx = std::max(r, std::max(g, b));
              const int mn = std::min(r, std::min(g, b));
              const int c = mx - mn;
              if (c < 6) {
                continue;
              }
              float h = mx == r ? static_cast<float>(g - b) * inverse[c]
                      : mx == g ? 2.0f + static_cast<float>(b - r) * inverse[c]
                                : 4.0f + static_cast<float>(r - g) * inverse[c];
              h *= 1.0f / 6.0f;
              if (h < 0.0f) {
                h += 1.0f;
              }
              float d = std::fabs(h - from);
              if (d > 0.5f) {
                d = 1.0f - d;
              }
              if (d >= edge) {
                continue;
              }
              float weight = gate[c];
              if (d > halfWidth) {
                const float t = (d - halfWidth) * invSoft;
                weight *= 1.0f - t * t * (3.0f - 2.0f * t);
              }
              // The same brightest and darkest channel at the turned hue, so
              // brightness and chroma stay as they were.
              float turned = h + turn;
              turned -= std::floor(turned);
              const float sector = turned * 6.0f;
              const int i = std::min(5, static_cast<int>(sector));
              const float rise = static_cast<float>(mn) + static_cast<float>(c) * (sector - static_cast<float>(i));
              const float fall = static_cast<float>(mx) + static_cast<float>(mn) - rise;
              const float hi = static_cast<float>(mx);
              const float lo = static_cast<float>(mn);
              const float nr = i == 0 || i == 5 ? hi : i == 1 ? fall : i == 4 ? rise : lo;
              const float ng = i == 1 || i == 2 ? hi : i == 0 ? rise : i == 3 ? fall : lo;
              const float nb = i == 3 || i == 4 ? hi : i == 2 ? rise : i == 5 ? fall : lo;
              // Between this channel and the turned one, both inside 0-255, so
              // no clamp is needed.
              p[0] = static_cast<std::uint8_t>(static_cast<float>(r) + (nr - static_cast<float>(r)) * weight + 0.5f);
              p[1] = static_cast<std::uint8_t>(static_cast<float>(g) + (ng - static_cast<float>(g)) * weight + 0.5f);
              p[2] = static_cast<std::uint8_t>(static_cast<float>(b) + (nb - static_cast<float>(b)) * weight + 0.5f);
            }
          }
        });
        break;
      }
      case CueEffectKind::Blur: {
        // Box passes (a gaussian, near enough) on a buffer small enough that
        // each box is a few pixels across, then back up bilinearly. A blur's
        // whole job is to remove detail, so there is none to keep by working
        // at full size.
        //
        // Stretch trades the even blur for a streak along the angle, the look
        // of something moving past: the round part shrinks as the streak
        // grows, so all the way up is a streak alone.
        const double shortSide = std::min(ctx.width, ctx.height);
        const double radius = std::max(0.6, pA * pA * 0.06 * shortSide);   // A=0.5: 1.5% of it
        const int factor = std::clamp(static_cast<int>(radius / 3.0), 1, 16);
        // Small, even and at full amount: blur the picture where it lies, with
        // no copy to make and none to mix back.
        if (factor == 1 && pB <= 0.0 && amt >= 0.9995) {
          if (radius >= 0.25) {
            const int box = std::max(1, static_cast<int>(std::lround(radius * 0.5)));
            detail::boxBlurRgb(pixels.data(), ctx.width, ctx.height, box, box, 3);
          }
          break;
        }
        std::vector<std::uint8_t> small;
        int sw = ctx.width;
        int sh = ctx.height;
        if (factor > 1) {
          detail::downsampleRgba(pixels.data(), ctx.width, ctx.height, factor, small, sw, sh);
        } else {
          small = pixels;
        }
        const double r = radius / factor;
        const double even = r * (1.0 - pB);
        if (even >= 0.25) {
          const int box = std::max(1, static_cast<int>(std::lround(even * 0.5)));
          detail::boxBlurRgb(small.data(), sw, sh, box, box, 3);
        }
        if (pB > 0.0) {
          const double length = r * pB * 3.0;
          const double angle = pC * 3.14159265358979;
          // Anticlockwise, as an angle on paper turns: rows count downward.
          const double stepX = std::cos(angle) * length;
          const double stepY = -std::sin(angle) * length;
          const int taps = std::clamp(static_cast<int>(std::ceil(length * 2.0)), 2, 64);
          std::vector<std::uint8_t> streak(small.size());
          detail::parallelRows(sh, sw * taps, [&](int firstRow, int lastRow) {
            for (int y = firstRow; y < lastRow; ++y) {
              for (int x = 0; x < sw; ++x) {
                double acc[3] = {0.0, 0.0, 0.0};
                for (int t = 0; t < taps; ++t) {
                  const double u = -1.0 + 2.0 * (t + 0.5) / taps;
                  const double atX = std::clamp(x + stepX * u, 0.0, sw - 1.0);
                  const double atY = std::clamp(y + stepY * u, 0.0, sh - 1.0);
                  const int x0 = static_cast<int>(atX);
                  const int y0 = static_cast<int>(atY);
                  const int x1 = std::min(sw - 1, x0 + 1);
                  const int y1 = std::min(sh - 1, y0 + 1);
                  const double tx = atX - x0;
                  const double ty = atY - y0;
                  const std::uint8_t* a = small.data() + (static_cast<std::size_t>(y0) * sw + x0) * 4;
                  const std::uint8_t* b = small.data() + (static_cast<std::size_t>(y0) * sw + x1) * 4;
                  const std::uint8_t* c = small.data() + (static_cast<std::size_t>(y1) * sw + x0) * 4;
                  const std::uint8_t* d = small.data() + (static_cast<std::size_t>(y1) * sw + x1) * 4;
                  for (int k = 0; k < 3; ++k) {
                    const double top = a[k] + (b[k] - a[k]) * tx;
                    const double bottom = c[k] + (d[k] - c[k]) * tx;
                    acc[k] += top + (bottom - top) * ty;
                  }
                }
                std::uint8_t* dst = streak.data() + (static_cast<std::size_t>(y) * sw + x) * 4;
                const std::uint8_t* here = small.data() + (static_cast<std::size_t>(y) * sw + x) * 4;
                for (int k = 0; k < 3; ++k) {
                  dst[k] = detail::clamp8(acc[k] / taps + 0.5);
                }
                dst[3] = here[3];
              }
            }
          });
          small.swap(streak);
        }
        if (factor == 1) {
          detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
            for (int y = firstRow; y < lastRow; ++y) {
              const std::size_t at = static_cast<std::size_t>(y) * ctx.width * 4;
              std::uint8_t* p = pixels.data() + at;
              const std::uint8_t* q = small.data() + at;
              for (int x = 0; x < ctx.width; ++x, p += 4, q += 4) {
                for (int k = 0; k < 3; ++k) {
                  p[k] = detail::clamp8(p[k] + (q[k] - p[k]) * amt + 0.5);
                }
              }
            }
          });
        } else {
          detail::upsampleRgb(small, sw, sh, pixels.data(), ctx.width, ctx.height,
                              [&](std::uint8_t* p, const double* rgb) {
            for (int k = 0; k < 3; ++k) {
              p[k] = detail::clamp8(p[k] + (rgb[k] - p[k]) * amt + 0.5);
            }
          });
        }
        break;
      }
      case CueEffectKind::Sharpen: {
        // UNSHARP MASK: the picture plus the difference between it and a
        // softened copy, which lifts every edge by how much it already stands
        // out. Full size, because sharpening IS the fine detail the small
        // buffer would throw away; the radius is a few pixels, and two
        // running-sum passes cost the same whatever it is.
        const double gain = pA * 2.0 * amt;   // A=0.5 at full amount: a mask of 1
        const int radius = 1 + static_cast<int>(std::lround(pB * 5.0));
        const double threshold = pC * 40.0;
        std::vector<std::uint8_t> soft(pixels);
        detail::boxBlurRgb(soft.data(), ctx.width, ctx.height, radius, radius, 2);
        // Indexed by the difference + 255. Below the threshold nothing is
        // lifted, so flat areas and their grain stay as they were.
        double lift[511];
        for (int i = 0; i < 511; ++i) {
          const double diff = i - 255.0;
          const double over = std::fabs(diff) - threshold;
          lift[i] = over <= 0.0 ? 0.0 : (diff > 0.0 ? over : -over) * gain;
        }
        detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            const std::size_t at = static_cast<std::size_t>(y) * ctx.width * 4;
            std::uint8_t* p = pixels.data() + at;
            const std::uint8_t* q = soft.data() + at;
            for (int x = 0; x < ctx.width; ++x, p += 4, q += 4) {
              for (int k = 0; k < 3; ++k) {
                p[k] = detail::clamp8(p[k] + lift[p[k] - q[k] + 255] + 0.5);
              }
            }
          }
        });
        break;
      }
      case CueEffectKind::Glow: {
        // The bright parts, blurred and laid back over the picture with a
        // screen, so it brightens toward white and never past it. Worked out
        // small, like the blur: a glow has no detail to keep.
        const double shortSide = std::min(ctx.width, ctx.height);
        const double radius = (0.012 + pB * 0.07) * shortSide;   // B=0: 1.2% of it
        const int factor = std::clamp(static_cast<int>(radius / 3.0), 2, 16);
        std::vector<std::uint8_t> small;
        int sw = 0;
        int sh = 0;
        detail::downsampleRgba(pixels.data(), ctx.width, ctx.height, factor, small, sw, sh);
        // Only what is brighter than the knee, eased in, keeps its colour.
        const double knee = 0.95 - pA * 0.7;   // A=0.5: brighter than 60%
        double keep[256];
        for (int v = 0; v < 256; ++v) {
          keep[v] = detail::smoothstep01(knee - 0.08, knee + 0.08, v / 255.0);
        }
        for (std::size_t i = 0; i < small.size(); i += 4) {
          const int luma = (54 * small[i] + 183 * small[i + 1] + 19 * small[i + 2]) >> 8;
          const double k = keep[luma];
          small[i] = static_cast<std::uint8_t>(small[i] * k);
          small[i + 1] = static_cast<std::uint8_t>(small[i + 1] * k);
          small[i + 2] = static_cast<std::uint8_t>(small[i + 2] * k);
        }
        const int box = std::max(1, static_cast<int>(std::lround(radius / factor * 0.5)));
        detail::boxBlurRgb(small.data(), sw, sh, box, box, 3);
        const double strength = 1.2 * amt;
        detail::upsampleRgb(small, sw, sh, pixels.data(), ctx.width, ctx.height,
                            [&](std::uint8_t* p, const double* rgb) {
          for (int k = 0; k < 3; ++k) {
            const double light = std::min(255.0, rgb[k] * strength);
            p[k] = detail::clamp8(255.0 - (255.0 - p[k]) * (255.0 - light) / 255.0 + 0.5);
          }
        });
        break;
      }
      case CueEffectKind::Mirror: {
        // Flips, and folds: a fold keeps one side and shows its reflection on
        // the other. `fold` moves the line from the middle toward the far
        // edge, so more of the kept side shows. Alpha comes along with the
        // colour, so a keyed picture folds with its key.
        static constexpr int kWays = 8;
        const int way = std::min(kWays - 1, static_cast<int>(pA * kWays));
        const int w = ctx.width;
        const int h = ctx.height;
        const double keep = 0.5 + pB * 0.45;
        std::vector<int> colFrom(static_cast<std::size_t>(w));
        std::vector<int> rowFrom(static_cast<std::size_t>(h));
        for (int x = 0; x < w; ++x) {
          colFrom[x] = x;
        }
        for (int y = 0; y < h; ++y) {
          rowFrom[y] = y;
        }
        // Keep the start of the line and reflect it over the end, or the other
        // way about. Pixel centres sit at i + 0.5.
        const auto foldOntoEnd = [keep](std::vector<int>& from, int n) {
          const double line = n * keep;
          for (int i = 0; i < n; ++i) {
            if (i + 0.5 > line) {
              from[i] = std::clamp(static_cast<int>(std::floor(2.0 * line - i - 0.5)), 0, n - 1);
            }
          }
        };
        const auto foldOntoStart = [keep](std::vector<int>& from, int n) {
          const double line = n * (1.0 - keep);
          for (int i = 0; i < n; ++i) {
            if (i + 0.5 < line) {
              from[i] = std::clamp(static_cast<int>(std::floor(2.0 * line - i - 0.5)), 0, n - 1);
            }
          }
        };
        switch (way) {
          case 0: for (int x = 0; x < w; ++x) colFrom[x] = w - 1 - x; break;   // flip across
          case 1: for (int y = 0; y < h; ++y) rowFrom[y] = h - 1 - y; break;   // upside down
          case 2:                                                               // both
            for (int x = 0; x < w; ++x) colFrom[x] = w - 1 - x;
            for (int y = 0; y < h; ++y) rowFrom[y] = h - 1 - y;
            break;
          case 3: foldOntoStart(colFrom, w); break;   // right onto left
          case 4: foldOntoEnd(colFrom, w); break;     // left onto right
          case 5: foldOntoStart(rowFrom, h); break;   // bottom onto top
          case 6: foldOntoEnd(rowFrom, h); break;     // top onto bottom
          default:                                    // one corner into all four
            foldOntoEnd(colFrom, w);
            foldOntoEnd(rowFrom, h);
            break;
        }
        const detail::FrameCopy source(pixels);
        // The blend of a byte with its reflection depends on the two bytes
        // alone: a table of every pair, built once a frame, the same sums.
        static thread_local std::vector<std::uint8_t> blendTable;
        blendTable.resize(65536);
        for (int a = 0; a < 256; ++a)
          for (int b = 0; b < 256; ++b) blendTable[(static_cast<std::size_t>(a) << 8) | b] = detail::clamp8(a + (b - a) * amt + 0.5);
        const std::uint8_t* blend = blendTable.data();
        detail::parallelRows(h, w, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            std::uint8_t* p = pixels.data() + static_cast<std::size_t>(y) * w * 4;
            const std::uint8_t* row = source.data() + static_cast<std::size_t>(rowFrom[y]) * w * 4;
            for (int x = 0; x < w; ++x, p += 4) {
              const std::uint8_t* q = row + static_cast<std::size_t>(colFrom[x]) * 4;
              for (int k = 0; k < 4; ++k) {
                p[k] = blend[(static_cast<std::size_t>(p[k]) << 8) | q[k]];
              }
            }
          }
        });
        break;
      }
      case CueEffectKind::Mosaic: {
        // Each tile filled with its own average. The gap and the rounding are
        // one mask, the same for every tile: inside it the tile's colour,
        // outside it black, edged by its coverage so a dot is round rather
        // than stepped.
        const double shortSide = std::min(ctx.width, ctx.height);
        const int tile = std::max(2, static_cast<int>(std::lround(shortSide * (0.004 + pA * pA * 0.08))));
        const int w = ctx.width;
        const int h = ctx.height;
        const int tilesX = (w + tile - 1) / tile;
        const int tilesY = (h + tile - 1) / tile;
        std::vector<std::uint8_t> average(static_cast<std::size_t>(tilesX) * tilesY * 4);
        detail::parallelRows(tilesY, w * tile, [&](int firstTile, int lastTile) {
          for (int ty = firstTile; ty < lastTile; ++ty) {
            const int y0 = ty * tile;
            const int y1 = std::min(h, y0 + tile);
            for (int tx = 0; tx < tilesX; ++tx) {
              const int x0 = tx * tile;
              const int x1 = std::min(w, x0 + tile);
              unsigned sum[4] = {0, 0, 0, 0};
              for (int y = y0; y < y1; ++y) {
                const std::uint8_t* q = pixels.data() + (static_cast<std::size_t>(y) * w + x0) * 4;
                for (int x = x0; x < x1; ++x, q += 4) {
                  sum[0] += q[0];
                  sum[1] += q[1];
                  sum[2] += q[2];
                  sum[3] += q[3];
                }
              }
              const unsigned n = static_cast<unsigned>((y1 - y0) * (x1 - x0));
              std::uint8_t* a = average.data() + (static_cast<std::size_t>(ty) * tilesX + tx) * 4;
              for (int k = 0; k < 4; ++k) {
                a[k] = static_cast<std::uint8_t>(sum[k] / n);
              }
            }
          }
        });
        const double inset = pB * 0.18 * tile;
        const double half = tile * 0.5 - inset;
        const double corner = pC * half;
        std::vector<double> cover(static_cast<std::size_t>(tile) * tile, 1.0);
        if (pB > 0.0 || pC > 0.0) {
          for (int v = 0; v < tile; ++v) {
            for (int u = 0; u < tile; ++u) {
              // Signed distance to a rounded square centred in the tile.
              const double qx = std::fabs(u + 0.5 - tile * 0.5) - (half - corner);
              const double qy = std::fabs(v + 0.5 - tile * 0.5) - (half - corner);
              const double outside = std::hypot(std::max(qx, 0.0), std::max(qy, 0.0));
              const double sd = outside + std::min(std::max(qx, qy), 0.0) - corner;
              cover[static_cast<std::size_t>(v) * tile + u] = std::clamp(0.5 - sd, 0.0, 1.0);
            }
          }
        }
        detail::parallelRows(h, w, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            const int ty = y / tile;
            const double* coverRow = cover.data() + static_cast<std::size_t>(y - ty * tile) * tile;
            const std::uint8_t* averageRow = average.data() + static_cast<std::size_t>(ty) * tilesX * 4;
            std::uint8_t* p = pixels.data() + static_cast<std::size_t>(y) * w * 4;
            for (int x = 0; x < w; ++x, p += 4) {
              const int tx = x / tile;
              const std::uint8_t* a = averageRow + static_cast<std::size_t>(tx) * 4;
              const double c = coverRow[x - tx * tile];
              for (int k = 0; k < 3; ++k) {
                p[k] = detail::clamp8(p[k] + (a[k] * c - p[k]) * amt + 0.5);
              }
              p[3] = detail::clamp8(p[3] + (a[3] - p[3]) * amt + 0.5);
            }
          }
        });
        break;
      }
      case CueEffectKind::Edges: {
        // SOBEL on the brightness: the outline every edge filter starts from.
        // The lines are drawn over as much of the picture as `picture` keeps
        // (none: lines on black), in the line colour (white unless picked) or
        // in the picture's own colours.
        const double lineColour[3] = {
          static_cast<double>((fx.colour >> 16) & 0xFF),
          static_cast<double>((fx.colour >> 8) & 0xFF),
          static_cast<double>(fx.colour & 0xFF),
        };
        const int w = ctx.width;
        const int h = ctx.height;
        std::vector<std::uint8_t> luma(static_cast<std::size_t>(w) * h);
        detail::parallelRows(h, w, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            const std::uint8_t* p = pixels.data() + static_cast<std::size_t>(y) * w * 4;
            std::uint8_t* l = luma.data() + static_cast<std::size_t>(y) * w;
            for (int x = 0; x < w; ++x, p += 4) {
              l[x] = static_cast<std::uint8_t>((54 * p[0] + 183 * p[1] + 19 * p[2]) >> 8);
            }
          }
        });
        const double gain = (0.5 + pA * 3.0) / 4.0;   // A=0.5: a 128-level step draws full white
        detail::parallelRows(h, w, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            const std::uint8_t* up = luma.data() + static_cast<std::size_t>(std::max(0, y - 1)) * w;
            const std::uint8_t* mid = luma.data() + static_cast<std::size_t>(y) * w;
            const std::uint8_t* down = luma.data() + static_cast<std::size_t>(std::min(h - 1, y + 1)) * w;
            std::uint8_t* p = pixels.data() + static_cast<std::size_t>(y) * w * 4;
            for (int x = 0; x < w; ++x, p += 4) {
              const int l = std::max(0, x - 1);
              const int r = std::min(w - 1, x + 1);
              const int gx = (up[r] + 2 * mid[r] + down[r]) - (up[l] + 2 * mid[l] + down[l]);
              const int gy = (down[l] + 2 * down[x] + down[r]) - (up[l] + 2 * up[x] + up[r]);
              const double e = std::min(1.0, std::sqrt(static_cast<double>(gx * gx + gy * gy)) * gain / 255.0);
              const double brightest = std::max({p[0], p[1], p[2], std::uint8_t {1}});
              for (int k = 0; k < 3; ++k) {
                const double own = p[k] * 255.0 / brightest;
                const double line = lineColour[k] + (own - lineColour[k]) * pC;
                const double behind = p[k] * pB;
                const double out = behind + (line - behind) * e;
                p[k] = detail::clamp8(p[k] + (out - p[k]) * amt + 0.5);
              }
            }
          }
        });
        break;
      }
      case CueEffectKind::LumaKey: {
        // Brightness decides how much of each pixel stays: the dark, and with
        // `cut bright` the bright, are taken out, so whatever the deck is over
        // shows through -- graphics made on black, a flame on black, the white
        // round a page. Written into alpha, as the chroma key does, so the two
        // compose.
        const double lowCut = pA * 0.5;   // A=0.5: everything darker than a quarter
        const double highCut = 1.0 - pC * 0.5;
        const double soft = 0.01 + pB * 0.25;
        std::uint8_t keep[256];
        for (int v = 0; v < 256; ++v) {
          const double l = v / 255.0;
          double k = 1.0;
          if (lowCut > 0.0) {
            k *= detail::smoothstep01(lowCut, lowCut + soft, l);
          }
          if (pC > 0.0) {
            k *= 1.0 - detail::smoothstep01(highCut - soft, highCut, l);
          }
          keep[v] = detail::clamp8((1.0 - amt * (1.0 - k)) * 255.0 + 0.5);
        }
        detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            std::uint8_t* p = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
            for (int x = 0; x < ctx.width; ++x, p += 4) {
              const int l = (54 * p[0] + 183 * p[1] + 19 * p[2]) >> 8;
              p[3] = static_cast<std::uint8_t>((p[3] * keep[l] + 127) / 255);
            }
          }
        });
        break;
      }
      case CueEffectKind::Strobe: {
        // On the show's clock, the one the LFOs read, so the preview and the
        // output flash together and the rate does not move with the frame
        // rate. Half a flash to ten a second on a curve, so the slow end has
        // room and it ARRIVES at about two: faster than three a second is the
        // band that brings on photosensitive seizures, and the tip says so.
        // (Capped at three at first; James: "Raise the strobe too".)
        const double rate = 0.5 * std::pow(20.0, pA);
        const double t = ctx.seconds >= 0.0 ? ctx.seconds
                                            : static_cast<double>(ctx.frameIndex) / 30.0;
        const double phase = t * rate - std::floor(t * rate);
        if (phase >= 0.2 + pC * 0.6) {
          break;
        }
        // The flash colour, darkened toward black by `flash to`: white with
        // the slider anywhere is the grey it always was.
        std::uint8_t lut[3][256];
        for (int k = 0; k < 3; ++k) {
          const double level = ((fx.colour >> (16 - 8 * k)) & 0xFF) * (1.0 - pB);
          detail::buildChannelLut(lut[k], [&](int v) {
            return detail::clamp8(v + (level - v) * amt + 0.5);
          });
        }
        detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            std::uint8_t* p = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
            for (int x = 0; x < ctx.width; ++x, p += 4) {
              p[0] = lut[0][p[0]];
              p[1] = lut[1][p[1]];
              p[2] = lut[2][p[2]];
            }
          }
        });
        break;
      }
      case CueEffectKind::Levels: {
        // Input black/white, then gamma, then the lift: the order every
        // levels tool uses, so the controls behave the way an operator who
        // has used one expects.
        const double inBlack = pB * 128.0;
        const double inWhite = 255.0 - pC * 128.0;
        const double span = std::max(1.0, inWhite - inBlack);
        const double gamma = std::pow(3.0, (0.5 - pA) * 2.0);   // 0.5 -> 1.0
        const double outBlack = pD * 128.0;
        std::uint8_t lut[256];
        detail::buildChannelLut(lut, [&](int v) {
          const double x = std::clamp((v - inBlack) / span, 0.0, 1.0);
          const double y = outBlack + std::pow(x, gamma) * (255.0 - outBlack);
          return detail::clamp8(v * (1.0 - amt) + y * amt);
        });
        detail::applyChannelLut(pixels.data(), ctx.width, ctx.height, lut);
        break;
      }
      case CueEffectKind::Curves: {
        const double s = (pA - 0.5) * 2.0;   // -1 flat .. 0 straight .. +1 full S
        std::uint8_t curve[256];
        detail::buildChannelLut(curve, [&](int v) {
          const double x = v / 255.0;
          const double smooth = x * x * (3.0 - 2.0 * x);
          double y = x + s * (smooth - x);
          // Bumps that are zero at both ends, so black and white never move.
          y += pC * 0.25 * 6.75 * x * (1.0 - x) * (1.0 - x);
          y -= pD * 0.25 * 6.75 * x * x * (1.0 - x);
          return detail::clamp8(v * (1.0 - amt) + std::clamp(y, 0.0, 1.0) * 255.0 * amt);
        });
        // 0 = all three, then R, G, B in quarters of the slider.
        const int channel = pB < 0.125 ? -1 : pB < 0.375 ? 0 : pB < 0.625 ? 1 : 2;
        std::uint8_t lut[3][256];
        for (int c = 0; c < 3; ++c) {
          for (int v = 0; v < 256; ++v) {
            lut[c][v] = (channel < 0 || channel == c) ? curve[v]
                                                      : static_cast<std::uint8_t>(v);
          }
        }
        detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            std::uint8_t* p = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
            for (int x = 0; x < ctx.width; ++x, p += 4) {
              p[0] = lut[0][p[0]];
              p[1] = lut[1][p[1]];
              p[2] = lut[2][p[2]];
            }
          }
        });
        break;
      }
      case CueEffectKind::Solarise: {
        // Everything above the threshold inverts, which is the darkroom
        // effect: highlights fold back through black.
        const double pivot = 255.0 * std::clamp(pA, 0.05, 0.95);
        // knee: how wide a ramp the fold takes. At 0 it is the hard crease
        // this always had.
        const double knee = pB * 96.0;
        std::uint8_t lut[256];
        detail::buildChannelLut(lut, [&](int v) {
          double folded;
          if (knee <= 0.5) {
            folded = v > pivot ? (255.0 - v) : v;
          } else {
            const double t = std::clamp((v - (pivot - knee)) / (2.0 * knee), 0.0, 1.0);
            const double eased = t * t * (3.0 - 2.0 * t);
            folded = v * (1.0 - eased) + (255.0 - v) * eased;
          }
          return detail::clamp8(v * (1.0 - amt) + folded * amt);
        });
        detail::applyChannelLut(pixels.data(), ctx.width, ctx.height, lut);
        break;
      }
      case CueEffectKind::Threshold: {
        const double pivot = 255.0 * std::clamp(pA, 0.02, 0.98);
        std::uint8_t lutLit[256], lutDark[256];
        detail::buildChannelLut(lutLit, [&](int v) {
          return detail::clamp8(v * (1.0 - amt) + 255.0 * amt);
        });
        detail::buildChannelLut(lutDark, [&](int v) {
          return detail::clamp8(v * (1.0 - amt) + 0.0 * amt);
        });
        // softness: widens the decision into a ramp. At 0 it is the hard
        // comparison this always made, and the two tables are used directly.
        const double soft = pB * 110.0;
        detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            std::uint8_t* p = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
            for (int x = 0; x < ctx.width; ++x, p += 4) {
              const double luma = p[0] * 0.299 + p[1] * 0.587 + p[2] * 0.114;
              if (soft <= 0.5) {
                const std::uint8_t* lut = luma >= pivot ? lutLit : lutDark;
                p[0] = lut[p[0]];
                p[1] = lut[p[1]];
                p[2] = lut[p[2]];
              } else {
                const double t = std::clamp((luma - (pivot - soft)) / (2.0 * soft), 0.0, 1.0);
                const double eased = t * t * (3.0 - 2.0 * t);
                for (int c = 0; c < 3; ++c) {
                  p[c] = detail::clamp8(lutDark[p[c]] * (1.0 - eased) +
                                        lutLit[p[c]] * eased);
                }
              }
            }
          }
        });
        break;
      }
      case CueEffectKind::Vignette: {
        const double cx = ctx.width * 0.5;
        const double cy = ctx.height * 0.5;
        const double maxR = std::sqrt(cx * cx + cy * cy);
        const double vignetteSize = std::max(0.05, pA * 2.0);
        const double vignetteFalloff = 2.0 + pB * 6.0;
        // The gain depends only on the distance from the centre, and rows y
        // and H - y, columns x and W - x, are the same distance from it to the
        // last bit (dx and -dx square alike). So each pair of rows shares one
        // row of gains, and each row's right half mirrors its left: a quarter
        // of the square roots and powers, the same bytes.
        const int W = ctx.width, H = ctx.height;
        const int pairs = H / 2 + 1;   // row p and its mirror H - p
        detail::parallelRows(pairs, W, [&](int firstPair, int lastPair) {
          std::vector<double> gains(static_cast<std::size_t>(W));
          for (int pr = firstPair; pr < lastPair; ++pr) {
            const int y = pr;
            const int mirror = H - pr;   // a row only when 0 < mirror < H and not y itself
            if (y >= H) continue;
            const double dy = y - cy;
            auto gainAt = [&](int x) {
              const double dx = x - cx;
              // size: how far out the darkening starts. At 0.5 the divisor is
              // 1 and it begins at the centre, as it always did.
              // falloff: the exponent. At 0 it is the square this always used,
              // which keeps the centre clean and takes the corners.
              const double r = std::sqrt(dx * dx + dy * dy) / maxR / vignetteSize;
              const double shaped = vignetteFalloff == 2.0
                ? r * r : std::pow(std::clamp(r, 0.0, 4.0), vignetteFalloff);
              return 1.0 - amt * std::clamp(shaped, 0.0, 1.0);
            };
            for (int x = 0; x < W; ++x) {
              const int mx = W - x;   // the column the same distance the other side
              gains[x] = (mx < W && mx < x) ? gains[mx] : gainAt(x);
            }
            // Row y, then its mirror -- unless that is y itself (the middle
            // row) or off the picture.
            const int rowsHere = (mirror > y && mirror < H) ? 2 : 1;
            for (int k = 0; k < rowsHere; ++k) {
              const int row = k == 0 ? y : mirror;
              std::uint8_t* p = pixels.data() + static_cast<std::size_t>(row) * W * 4;
              for (int x = 0; x < W; ++x, p += 4) {
                const double gain = gains[x];
                p[0] = detail::clamp8(p[0] * gain);
                p[1] = detail::clamp8(p[1] * gain);
                p[2] = detail::clamp8(p[2] * gain);
              }
            }
          }
        });
        break;
      }
      case CueEffectKind::Grain: {
        // Hashed from position AND frame, not a running generator: the same
        // frame must look the same however many frames have been drawn before
        // it, or scrubbing the deck changes the grain.
        const std::uint32_t seed =
          static_cast<std::uint32_t>(ctx.frameIndex * 2654435761u) | 1u;
        const double strength = amt * 64.0;
        // grain size: hash a coarser cell so the noise clumps into film grain
        // rather than sensor noise. At 0.5 the cell is one pixel, as before.
        // colour: at 0 one value goes to all three channels, which is what
        // film does and what this always did; higher gives each its own.
        const int grainCell = 1 + static_cast<int>(std::max(0.0, pA - 0.5) * 2.0 * 7.0);
        detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            std::size_t i = static_cast<std::size_t>(y) * ctx.width;
            std::uint8_t* p = pixels.data() + i * 4;
            for (int x = 0; x < ctx.width; ++x, ++i, p += 4) {
              const std::size_t cell = grainCell == 1
                ? i
                : static_cast<std::size_t>(y / grainCell) *
                    static_cast<std::size_t>(ctx.width) + (x / grainCell);
              std::uint32_t h = static_cast<std::uint32_t>(cell) ^ seed;
              h ^= h << 13; h ^= h >> 17; h ^= h << 5;
              const double n = (static_cast<double>(h & 0xFFFF) / 32768.0 - 1.0) * strength;
              if (pB <= 0.0005) {
                p[0] = detail::clamp8(p[0] + n);
                p[1] = detail::clamp8(p[1] + n);
                p[2] = detail::clamp8(p[2] + n);
              } else {
                for (int c = 0; c < 3; ++c) {
                  std::uint32_t hc = h ^ static_cast<std::uint32_t>(c * 0x9E3779B9u);
                  hc ^= hc << 13; hc ^= hc >> 17; hc ^= hc << 5;
                  const double nc =
                    (static_cast<double>(hc & 0xFFFF) / 32768.0 - 1.0) * strength;
                  p[c] = detail::clamp8(p[c] + n * (1.0 - pB) + nc * pB);
                }
              }
            }
          }
        });
        break;
      }
      case CueEffectKind::Scanlines: {
        // Every other line darkened. paramA sets the line pitch in pixels so
        // this reads at 4K as well as at 720 -- a one-pixel line on a 2160-line
        // raster is invisible, which is the mistake the synth's CRT made.
        const int pitch = std::max(2, static_cast<int>(std::lround(2.0 + pA * 10.0)));
        // darkness: how far the dark lines go. At 0 it is the 0.7 this was
        // fixed at; all the way up is black between the lines.
        const double lineDark = 0.7 + pB * 0.3;
        std::uint8_t lut[256];
        detail::buildChannelLut(lut, [&](int v) {
          return detail::clamp8(v * (1.0 - amt * lineDark));
        });
        detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            if (((y / (pitch / 2)) & 1) == 0) {
              continue;
            }
            std::uint8_t* p = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
            for (int x = 0; x < ctx.width; ++x, p += 4) {
              p[0] = lut[p[0]];
              p[1] = lut[p[1]];
              p[2] = lut[p[2]];
            }
          }
        });
        break;
      }
      case CueEffectKind::ChannelOffset: {
        // Red and blue slide apart horizontally. Assumes byte 0 and byte 2 are
        // the outer colour channels, which holds for both BGRA and RGBA -- the
        // direction of the fringe flips between them and neither is wrong.
        const int shift = std::max(1, static_cast<int>(std::lround(amt * ctx.width * 0.02)));
        // angle: which way the channels pull apart. At 0.5 the offset is
        // purely horizontal, which is what this always did -- and the row-copy
        // path is kept for exactly that case, because it is much faster than
        // a two-dimensional gather.
        // green split: drags green the opposite way, turning a two-colour
        // fringe into a prism. At 0 green does not move, as before.
        const double angle = (pA - 0.5) * 2.0 * 3.14159265358979323846;
        const bool horizontal = std::fabs(angle) < 1e-6;
        const int greenShift = static_cast<int>(std::lround(shift * pB));
        if (horizontal && greenShift == 0) {
          detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
          std::vector<std::uint8_t> row(static_cast<std::size_t>(ctx.width) * 4);
          for (int y = firstRow; y < lastRow; ++y) {
            std::uint8_t* dst = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
            std::memcpy(row.data(), dst, row.size());
            for (int x = 0; x < ctx.width; ++x) {
              const int xr = std::clamp(x + shift, 0, ctx.width - 1);
              const int xb = std::clamp(x - shift, 0, ctx.width - 1);
              dst[static_cast<std::size_t>(x) * 4 + 2] = row[static_cast<std::size_t>(xr) * 4 + 2];
              dst[static_cast<std::size_t>(x) * 4 + 0] = row[static_cast<std::size_t>(xb) * 4 + 0];
            }
          }
          });
        } else {
          const double ox = std::cos(angle) * shift;
          const double oy = std::sin(angle) * shift;
          // The offsets are the same for every pixel: rounded once, not four
          // to six times a pixel.
          const int rox = static_cast<int>(std::lround(ox)), roy = static_cast<int>(std::lround(oy));
          const int gox = static_cast<int>(std::lround(oy * pB)), goy = static_cast<int>(std::lround(ox * pB));
          const detail::FrameCopy source(pixels, count * 4);
          detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
            auto tap = [&](int x, int y, int channel) {
              const int sx = std::clamp(x, 0, ctx.width - 1);
              const int sy = std::clamp(y, 0, ctx.height - 1);
              return source[(static_cast<std::size_t>(sy) * ctx.width + sx) * 4 + channel];
            };
            for (int y = firstRow; y < lastRow; ++y) {
              std::uint8_t* dst = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
              for (int x = 0; x < ctx.width; ++x) {
                dst[static_cast<std::size_t>(x) * 4 + 2] = tap(x + rox, y + roy, 2);
                dst[static_cast<std::size_t>(x) * 4 + 0] = tap(x - rox, y - roy, 0);
                if (greenShift != 0) {
                  dst[static_cast<std::size_t>(x) * 4 + 1] = tap(x + gox, y - goy, 1);
                }
              }
            }
          });
        }
        break;
      }
      case CueEffectKind::PolarWarp:
      case CueEffectKind::LumaDisplace:
      case CueEffectKind::Ripple:
      case CueEffectKind::Relativistic:
      case CueEffectKind::Kaleidoscope: {
        // KALEIDOSCOPE'S MAP DOES NOT CHANGE BETWEEN FRAMES.
        //
        // Where each output pixel reads from depends only on the raster and on
        // this effect's own parameters -- not on the picture, and not on the
        // frame index. So the whole fold is a fixed table of source offsets,
        // and building it once turns four million atan2/cos/sin calls a frame
        // into a gather. MEASURED at 3840x2160: 47.5ms a frame before.
        //
        // The table lives in the caller's scratch slot, like every other thing
        // an effect remembers, and carries the parameters it was built for so a
        // knob (or an LFO on one) rebuilds it. When a parameter IS being
        // modulated every frame the rebuild costs what the old code cost, so
        // this is never worse, and it is a different effect entirely when the
        // knobs are still -- which is most of the time.
        //
        // Only Kaleidoscope: the other kinds in this block move with the frame
        // index and have no fixed map to cache.
        const std::int32_t* foldMap = nullptr;
        if (fx.kind == CueEffectKind::Kaleidoscope && state) {
          struct FoldHeader {
            std::int32_t magic, width, height, wedges;
            float rotation, amount;
          };
          const int wedgesNow = 2 + static_cast<int>(pA * 10.0);
          const FoldHeader want {0x4B464C44, ctx.width, ctx.height, wedgesNow,
                                 static_cast<float>(pB), static_cast<float>(amt)};
          const std::size_t need = sizeof(FoldHeader) + count * sizeof(std::int32_t);
          bool rebuild = state->size() != need;
          if (!rebuild) {
            FoldHeader have {};
            std::memcpy(&have, state->data(), sizeof(FoldHeader));
            rebuild = std::memcmp(&have, &want, sizeof(FoldHeader)) != 0;
          }
          if (rebuild) {
            state->assign(need, 0);
            std::memcpy(state->data(), &want, sizeof(FoldHeader));
            auto* map = reinterpret_cast<std::int32_t*>(state->data() + sizeof(FoldHeader));
            const double cxm = ctx.width * 0.5;
            const double cym = ctx.height * 0.5;
            const double seg = 6.283185307179586 / wedgesNow;
            detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
              for (int y = firstRow; y < lastRow; ++y) {
                for (int x = 0; x < ctx.width; ++x) {
                  const double nx = x - cxm;
                  const double ny = y - cym;
                  const double r = std::sqrt(nx * nx + ny * ny);
                  double a = std::atan2(ny, nx) + pB * 6.283185307179586;
                  a = std::fabs(std::fmod(a + seg * 0.5, seg) - seg * 0.5);
                  const double fx2 = cxm + std::cos(a) * r;
                  const double fy2 = cym + std::sin(a) * r;
                  const int sx = std::clamp(
                    static_cast<int>(std::lround(x * (1.0 - amt) + fx2 * amt)), 0, ctx.width - 1);
                  const int sy = std::clamp(
                    static_cast<int>(std::lround(y * (1.0 - amt) + fy2 * amt)), 0, ctx.height - 1);
                  map[static_cast<std::size_t>(y) * ctx.width + x] =
                    static_cast<std::int32_t>(sy * ctx.width + sx);
                }
              }
            });
          }
          foldMap = reinterpret_cast<const std::int32_t*>(state->data() + sizeof(FoldHeader));
        }
        // These all RESAMPLE: every output pixel is fetched from somewhere else
        // in the source, so they need an untouched copy to read from. Written
        // as one block because the only thing that differs is where each pixel
        // looks, and near-identical loops would drift apart. The copy goes in
        // a buffer kept by this thread: a fresh 8 MB allocation a frame paid
        // its page faults every time.
        static thread_local std::vector<std::uint8_t> warpSource;
        warpSource.assign(pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(count * 4));
        const std::vector<std::uint8_t>& source = warpSource;
        const double cx = ctx.width * 0.5;
        const double cy = ctx.height * 0.5;
        const double maxR = std::sqrt(cx * cx + cy * cy);
        const double t = static_cast<double>(ctx.frameIndex) * 0.08;
        // Lightspeed's constants, hoisted: they do not vary per pixel, and a
        // sqrt for gamma would otherwise be paid four million times at 4K.
        const double beta = std::clamp(amt, 0.0, 1.0) * 0.995;
        const double gamma = 1.0 / std::sqrt(std::max(1e-6, 1.0 - beta * beta));
        const double halfFov = (12.0 + pA * 68.0) * 0.017453292519943295;
        const double dopplerAmt = pB;
        const double boostOffsetX = (fx.kind == CueEffectKind::Relativistic)
          ? pC * cx * 0.8 : 0.0;
        // Both halves of lightspeed depend on ONE thing: distance from the
        // centre. So they are a radial lookup built once, not an acos and two
        // cosines per pixel -- which is the difference between 11ms and under
        // 2ms on a small frame, and between unusable and fine at 4K.
        constexpr int kBoostTableSize = 1024;
        std::vector<float> boostRadius, boostGain;
        if (fx.kind == CueEffectKind::Relativistic) {
          boostRadius.resize(kBoostTableSize);
          boostGain.resize(kBoostTableSize);
          for (int i = 0; i < kBoostTableSize; ++i) {
            const double frac = static_cast<double>(i) / (kBoostTableSize - 1);
            const double cosSeen = std::cos(frac * halfFov);
            const double denom = 1.0 - beta * cosSeen;
            const double cosRest = std::clamp(
              (cosSeen - beta) / (std::fabs(denom) < 1e-6 ? 1e-6 : denom), -1.0, 1.0);
            boostRadius[i] = static_cast<float>((std::acos(cosRest) / halfFov) * maxR);
            const double doppler = 1.0 / std::max(1e-6, gamma * denom);
            boostGain[i] = static_cast<float>(
              std::tanh((doppler - 1.0) * 1.2) * dopplerAmt);
          }
        }
        // The cached fold: a gather and nothing else.
        if (foldMap != nullptr) {
          detail::parallelRows(ctx.height, ctx.width * 4, [&](int firstRow, int lastRow) {
            for (int y = firstRow; y < lastRow; ++y) {
              std::uint8_t* dp = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
              const std::int32_t* row = foldMap + static_cast<std::size_t>(y) * ctx.width;
              for (int x = 0; x < ctx.width; ++x, dp += 4) {
                const std::uint8_t* sp = source.data() +
                                         static_cast<std::size_t>(row[x]) * 4;
                dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2];
              }
            }
          });
          break;
        }
        // Split across cores: every pixel reads the untouched source copy.
        detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            std::uint8_t* dstRow = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
            for (int x = 0; x < ctx.width; ++x) {
              double sxf = x;
              double syf = y;
              switch (fx.kind) {
                case CueEffectKind::PolarWarp: {
                  // Read the picture as if its rows were rings and its columns
                  // were angles. Straight lines become spirals; a face becomes a
                  // weather system.
                  const double nx = (x - cx) / std::max(1.0, cx);
                  const double ny = (y - cy) / std::max(1.0, cy);
                  const double r = std::sqrt(nx * nx + ny * ny);
                  double a = std::atan2(ny, nx);
                  if (a < 0.0) a += 6.283185307179586;
                  // twist: winds the angle with the radius, so straight lines
                  // become spirals rather than rings. At 0.5 there is no wind.
                  // radial zoom: pushes the rings in or out. At 0 it is 1:1.
                  a += (pA - 0.5) * 2.0 * r * 6.283185307179586;
                  const double u = (a / 6.283185307179586) * ctx.width;
                  const double v = r * ctx.height * (1.0 + pB * 2.0);
                  sxf = x * (1.0 - amt) + u * amt;
                  syf = y * (1.0 - amt) + v * amt;
                  break;
                }
                case CueEffectKind::LumaDisplace: {
                  // The picture bends by its OWN brightness -- bright regions
                  // reach further for their colour than dark ones, so an image
                  // distorts along its own structure rather than along a grid.
                  const std::uint8_t* p =
                    source.data() + (static_cast<std::size_t>(y) * ctx.width + x) * 4;
                  const double luma = (p[0] * 0.299 + p[1] * 0.587 + p[2] * 0.114) / 255.0;
                  // pivot: the brightness that stays put. At 0 it is mid grey,
                  // which is what this always used.
                  // vertical bias: how much of the push goes downward. At 0.5
                  // that is 0.35, the ratio this was fixed at.
                  const double pivotLuma = 0.5 + pB * 0.5;
                  const double push = (luma - pivotLuma) * amt * ctx.width * 0.25;
                  sxf = x + push;
                  syf = y + push * (0.35 + (pA - 0.5) * 2.0 * 0.65);
                  break;
                }
                case CueEffectKind::Relativistic: {
                  // What the frame looks like from something travelling into it
                  // at a fraction of c. Relativistic aberration folds the forward
                  // hemisphere toward the direction of travel, so the centre
                  // opens out and the rim smears away -- which is why the view
                  // from a near-light ship is a bright compressed disc and not a
                  // zoom.
                  //
                  // The aberration formula is inverted here, because the loop
                  // walks OUTPUT pixels and has to find where each came from:
                  //   cos t' = (cos t + B) / (1 + B cos t)   is the forward map,
                  //   cos t  = (cos t' - B) / (1 - B cos t') is the one wanted.
                  // off-axis: moves the direction of travel away from the
                  // centre of frame, so the picture rushes past rather than
                  // straight at you. At 0 it is dead centre, as before.
                  const double ax = x - (cx + boostOffsetX);
                  const double ay = y - cy;
                  const double ar = std::sqrt(ax * ax + ay * ay);
                  if (ar < 0.5 || maxR < 1.0) {
                    break;                        // the centre maps to itself
                  }
                  const double slot = std::clamp(ar / maxR, 0.0, 1.0) * (kBoostTableSize - 1);
                  const int i0 = static_cast<int>(slot);
                  const int i1 = std::min(kBoostTableSize - 1, i0 + 1);
                  const double frac = slot - i0;
                  const double srcR = boostRadius[i0] * (1.0 - frac) + boostRadius[i1] * frac;
                  sxf = cx + ax / ar * srcR;
                  syf = cy + ay / ar * srcR;
                  break;
                }
                case CueEffectKind::Ripple: {
                  const double dx = x - cx;
                  const double dy = y - cy;
                  const double r = std::sqrt(dx * dx + dy * dy);
                  // frequency and speed. At paramA 0.5 the spacing is the 0.06
                // this had, and at paramB 0 the rings travel at the 3.0 it had.
                const double wave =
                  std::sin(r / ctx.pixelScale * (0.06 * pA * 2.0) - t * (3.0 + pB * 9.0)) *
                  amt * 24.0 * ctx.pixelScale;
                  const double inv = r > 0.001 ? 1.0 / r : 0.0;
                  sxf = x + dx * inv * wave;
                  syf = y + dy * inv * wave;
                  break;
                }
                default: {   // Kaleidoscope
                  // Fold the frame into wedges about its centre. paramA picks how
                  // many, because two is a mirror and twelve is a snowflake and
                  // they are completely different pictures.
                  const int wedges = 2 + static_cast<int>(pA * 10.0);
                  const double nx = x - cx;
                  const double ny = y - cy;
                  const double r = std::sqrt(nx * nx + ny * ny);
                  const double seg = 6.283185307179586 / wedges;
                  // rotation: turns the whole arrangement so the fold lines do
                  // not sit on the same part of the picture all night. At 0 it
                  // is where it always was.
                  double a = std::atan2(ny, nx) + pB * 6.283185307179586;
                  a = std::fabs(std::fmod(a + seg * 0.5, seg) - seg * 0.5);
                  const double fx2 = cx + std::cos(a) * r;
                  const double fy2 = cy + std::sin(a) * r;
                  sxf = x * (1.0 - amt) + fx2 * amt;
                  syf = y * (1.0 - amt) + fy2 * amt;
                  break;
                }
              }
              const int sx = std::clamp(detail::roundHalfAway(sxf), 0, ctx.width - 1);
              const int sy = std::clamp(detail::roundHalfAway(syf), 0, ctx.height - 1);
              const std::uint8_t* sp =
                source.data() + (static_cast<std::size_t>(sy) * ctx.width + sx) * 4;
              std::uint8_t* dp = dstRow + static_cast<std::size_t>(x) * 4;
              if (fx.kind == CueEffectKind::Relativistic && dopplerAmt > 0.0005) {
                // The other half of the physics: light from ahead arrives
                // blueshifted and brighter, light from the sides redshifted and
                // dimmer. Without it the warp reads as a lens; with it, as speed.
                const double bx = x - cx;
                const double by = y - cy;
                const double br = std::clamp(
                  std::sqrt(bx * bx + by * by) / std::max(1.0, maxR), 0.0, 1.0);
                // Already squashed through tanh when the table was built, so a
                // high beta tints the picture instead of clipping it to blue.
                const double shift =
                  boostGain[static_cast<int>(br * (kBoostTableSize - 1))];
                const double gain = 1.0 + shift * 0.6;      // the headlight effect
                dp[0] = detail::clamp8(sp[0] * gain * (1.0 - shift * 0.55));   // R
                dp[1] = detail::clamp8(sp[1] * gain);                          // G
                dp[2] = detail::clamp8(sp[2] * gain * (1.0 + shift * 0.55));   // B
              } else {
                dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2];
              }
            }
          }
        });
        break;
      }
      case CueEffectKind::Datamosh:
        // Deliberately nothing here. Datamosh is not a pixel operation: it
        // works by withholding keyframes from the DECODER, so by the time a
        // frame reaches this function the effect has already happened or it
        // has not. It sits in this list because from where the operator
        // stands it is an effect like any other, and having one effect
        // permanently present while the rest had to be added was incoherent.
        break;

      case CueEffectKind::PickupTube: {
#if defined(DECKBOY_EXPERIMENTAL_PICKUP_TUBE)
#if defined(DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU)
        // A failed/unavailable native GPU must not silently put a full CPU
        // frame on the show-critical path. Small preview is bounded; offline
        // file renders keep the independent CPU reference at all sizes.
        if(ctx.pickupLive&&(static_cast<std::int64_t>(ctx.width)*ctx.height>640*360)){
          static thread_local bool warned=false;if(!warned){std::fputs("Pickup Tube: GPU unavailable above bounded live CPU preview; effect stays dry.\n",stderr);warned=true;}
          if(!ctx.stateHold)pickup::release(state);
          break;
        }
#endif
        (void)pickup::apply(pixels,ctx.width,ctx.height,{static_cast<float>(amt),static_cast<float>(pA),static_cast<float>(pB),static_cast<float>(pC),static_cast<float>(pD)}, {ctx.frameIndex,ctx.seconds,ctx.stateHold,ctx.pickupOwner,ctx.pickupSourceSeconds},state,[](int h,int w,auto&& fn){detail::parallelRows(h,w,fn);});
#endif
        break;
      }
      case CueEffectKind::Kuwahara: {
#if defined(DECKBOY_EXPERIMENTAL_RSMPS_CPU_ORACLE) || defined(DECKBOY_EXPERIMENTAL_RSMPS_CPU_FILE)
        // Files and small previews are drawn on the processor. A live output
        // is not: it is dry without the graphics card, and the desk says so.
        if (detail::rsmpsOnProcessor(ctx) && std::isfinite(pA) && std::isfinite(ctx.pixelScale)) {
          const int radius = std::min(12,static_cast<int>(std::lround(16.0 * pA * std::clamp(ctx.pixelScale, 0.0, 1.0))));
          (void) deckboy::rsmps::kuwahara(pixels,ctx.width,ctx.height,radius,amt);
        }
#else
        static std::atomic<bool> warned{false};
        if (!warned.exchange(true))
          std::fputs("kuwahara: experimental GPU effect not admitted; dry picture\n", stderr);
#endif
        break;
      }
      case CueEffectKind::Droste: {
#if defined(DECKBOY_EXPERIMENTAL_RSMPS_CPU_ORACLE) || defined(DECKBOY_EXPERIMENTAL_RSMPS_CPU_FILE)
        if (!detail::rsmpsOnProcessor(ctx)) {
          if (state && !ctx.stateHold) std::vector<std::uint8_t>().swap(*state);
        } else if (std::isfinite(pA)&&std::isfinite(pB)&&std::isfinite(pC)&&std::isfinite(pD)&&std::isfinite(pE)&&std::isfinite(pF)) {
          deckboy::rsmps::DrosteParams p;
          p.scale = 0.15 + 0.53 * pA;
          p.centerX = pC; p.centerY = pD;
          p.rotation = (pE - 0.5) * 3.14159265358979323846;
          p.delay = static_cast<int>(std::lround(2.0 * pF));
          p.mix = amt;
          const double clock = std::isfinite(ctx.seconds)&&ctx.seconds>=0.0 ? ctx.seconds : static_cast<double>(ctx.frameIndex)/30.0;
          p.phase = clock * (pB - 0.5) * 2.0; // whole level cycles close by re-indexing
          (void) deckboy::rsmps::droste(pixels,ctx.width,ctx.height,p,state,ctx.frameIndex,ctx.stateHold);
        }
#else
        if (state && !ctx.stateHold) std::vector<std::uint8_t>().swap(*state);
        static std::atomic<bool> warned{false};
        if (!warned.exchange(true))
          std::fputs("droste: experimental GPU effect not admitted; dry picture\n", stderr);
#endif
        break;
      }
      case CueEffectKind::FlowMosh: {
        if (fx.flowMoshOperator.mode == FlowMoshOperatorMode::Rack) {
          (void)deckboy::moshrack::apply(pixels,ctx.width,ctx.height,ctx.frameIndex,ctx.stateHold,
            state,fx.flowMoshOperator.rack,float(amt),float(pA),float(pB),float(pC),float(pD),
            float(pE),float(pF),fx.flowMoshOperator.strength);
          break;
        }
        // No CPU emulation or forced readback for the legacy modes. On unsupported/mixed chains
        // the dry picture is safer than a blackout; invalidate the feedback
        // owner so a subsequent admitted GPU chain starts clean.
        if (state) state->clear();
        static std::atomic<bool> warned{false};
        if (!warned.exchange(true))
          std::fputs("flow_mosh: GPU-only effect not applied on processor path\n", stderr);
        break;
      }
      case CueEffectKind::Melt: {
        // MELT (board 4P4zHNp7, James 2026-11-13: "melt is sik").
        //
        // The picture holds, and drips run out of it. A few narrow channels
        // run fast ("drips" says how many) and most of the picture barely
        // moves; the material is drawn in towards each channel ("pinch"), so
        // a drip is a thin neck with a heavier head; drips run in surges,
        // which beads them; "set" is how fast they harden away. The first
        // prototype moved everything at one speed and read as wavy trails.
        //
        // What has run is KEPT, at half size -- a drip is smooth, so nothing
        // visible is lost, and it costs a quarter. 16 bits a channel, because
        // a slow fade in 8 bits rounds back to where it started.
        if (!state) break;
        const int W = ctx.width, H = ctx.height;
        const int KW = std::max(2, W / 2), KH = std::max(2, H / 2);
        const int dir = std::clamp(fx.choiceA, 0, 2);   // 0 down, 1 up, 2 sideways
        const std::size_t kcount = static_cast<std::size_t>(KW) * KH;
        const std::size_t bytes = 16 + kcount * 3 * sizeof(std::uint16_t);
        std::vector<std::uint8_t>& store = *state;
        auto header = [&](int i) { std::int32_t v; std::memcpy(&v, store.data() + i * 4, 4); return v; };
        auto shrunk = [&](int kx, int ky, int c) {   // the picture now, at the kept size
          const int x = std::min(W - 1, kx * 2), y = std::min(H - 1, ky * 2);
          const int x1 = std::min(W - 1, x + 1), y1 = std::min(H - 1, y + 1);
          const std::uint8_t* p = pixels.data();
          return (p[(static_cast<std::size_t>(y) * W + x) * 4 + c] + p[(static_cast<std::size_t>(y) * W + x1) * 4 + c] +
                  p[(static_cast<std::size_t>(y1) * W + x) * 4 + c] + p[(static_cast<std::size_t>(y1) * W + x1) * 4 + c]) * 64;
        };
        if (store.size() != bytes || header(0) != KW || header(1) != KH || header(2) != dir) {
          store.assign(bytes, 0);
          const std::int32_t h[4] = {KW, KH, dir, 0};
          std::memcpy(store.data(), h, 16);
          std::uint16_t* k0 = reinterpret_cast<std::uint16_t*>(store.data() + 16);
          for (int ky = 0; ky < KH; ++ky)
            for (int kx = 0; kx < KW; ++kx)
              for (int c = 0; c < 3; ++c) k0[(static_cast<std::size_t>(ky) * KW + kx) * 3 + c] = static_cast<std::uint16_t>(shrunk(kx, ky, c));
        }
        std::uint16_t* kept = reinterpret_cast<std::uint16_t*>(store.data() + 16);
        // Along the fall (a) and across it (b), in kept pixels.
        const int along = dir == 2 ? KW : KH, across = dir == 2 ? KH : KW;
        auto toXY = [&](int a, int b, int& kx, int& ky) {
          if (dir == 0) { kx = b; ky = a; }
          else if (dir == 1) { kx = b; ky = KH - 1 - a; }
          else { kx = a; ky = b; }
        };
        // The board's numbers are for a 480-wide picture; scale them.
        const double unitAlong = along / (dir == 2 ? 480.0 : 270.0);   // kept px per board px
        const double t = static_cast<double>(ctx.frameIndex) / 60.0;
        static thread_local std::vector<float> speed, slope;
        speed.assign(static_cast<std::size_t>(across), 0.0f);
        slope.assign(static_cast<std::size_t>(across), 0.0f);
        const double freq = (0.05 + pB * 0.22) * 480.0 / across;   // radians per kept pixel
        for (int b = 0; b < across; ++b) {
          const double n = 0.5 + 0.5 * (std::sin(b * freq + t * 0.03) * 0.5 + std::sin(b * freq * 2.31 + 1.7 - t * 0.02) * 0.3 +
                                        std::sin(b * freq * 5.17 + 4.2 + t * 0.01) * 0.2);
          // Whole picture: wider channels, or a uniform area slides into
          // itself and only the thinnest edges show any melt.
          const double floorN = fx.choiceB == 1 ? 0.35 : 0.5;
          const double ch = std::pow(std::max(0.0, (n - floorN) / (1.0 - floorN)), 2.0);
          const double surge = 0.45 + 0.55 * std::max(0.0, std::sin(t * 1.7 + b * 0.37 * 480.0 / across));
          speed[static_cast<std::size_t>(b)] = static_cast<float>(pA * (0.03 + ch * 4.0 * surge));
        }
        for (int b = 0; b < across; ++b) {
          slope[static_cast<std::size_t>(b)] = (speed[static_cast<std::size_t>(std::min(across - 1, b + 1))] -
                                                speed[static_cast<std::size_t>(std::max(0, b - 1))]) * 0.5f;
        }
        const double hold = 1.0 - pD * 0.08;
        const double pinch = pC * 6.0 * across / 480.0;
        const bool wholePicture = fx.choiceB == 1;
        // LIQUID (James 2026-11-14, with a melt plugin's promo as the
        // reference): the whole picture sags under a SMOOTH flow field --
        // nothing is per column, so nothing can tear into vertical walls --
        // and reforms slowly into the live picture, so what moves leaves
        // melting ghosts. The look is in the show pass below.
        const bool liquid = fx.choiceB == 2;
        const double reform = 0.02 + pD * 0.2;
        static thread_local std::vector<std::uint16_t> nextBuf;
        nextBuf.resize(kcount * 3);
        // RAW POINTERS into the worker threads: a thread_local named inside
        // the band is that worker's own, empty copy (caustics crashed that way).
        std::uint16_t* next = nextBuf.data();
        const float* speedP = speed.data();
        const float* slopeP = slope.data();
        const std::uint16_t* keptC = kept;
        detail::parallelRows(along, across * 12, [&](int a0, int a1) {
          for (int a = a0; a < a1; ++a) {
            for (int b = 0; b < across; ++b) {
              int kx, ky;
              toXY(a, b, kx, ky);
              const std::size_t o = (static_cast<std::size_t>(ky) * KW + kx) * 3;
              // Material that is there moves; empty space barely does.
              int ax, ay;
              toXY(std::max(0, a - 1), b, ax, ay);
              const std::size_t up = (static_cast<std::size_t>(ay) * KW + ax) * 3;
              const double m = (keptC[up] + keptC[up + 1] + keptC[up + 2]) / (3.0 * 65535.0);
              if (liquid) {
                const double fa = a, fb = b;
                const double flowN = 0.5 + 0.5 * (std::sin(fb * freq * 0.35 + fa * freq * 0.2 + t * 0.4) * 0.6 +
                                                  std::sin(fb * freq * 0.9 - fa * freq * 0.15 - t * 0.3) * 0.4);
                const double lv = pA * (0.12 + 0.8 * flowN) * (0.4 + 0.6 * std::min(1.0, m * 2.0));
                const double side = pA * 0.35 * std::sin(fa * freq * 0.5 + fb * freq * 0.27 + t * 0.7);
                const double sa = std::clamp(a - lv * unitAlong, 0.0, along - 1.001);
                const double sb = std::clamp(b - side, 0.0, across - 1.001);
                const int ia = static_cast<int>(sa), ib = static_cast<int>(sb);
                const double wa = sa - ia, wb = sb - ib;
                int t00x, t00y, t01x, t01y, t10x, t10y, t11x, t11y;
                toXY(ia, ib, t00x, t00y);
                toXY(ia, ib + 1, t01x, t01y);
                toXY(ia + 1, ib, t10x, t10y);
                toXY(ia + 1, ib + 1, t11x, t11y);
                for (int c = 0; c < 3; ++c) {
                  auto at = [&](int xx, int yy) { return static_cast<double>(keptC[(static_cast<std::size_t>(yy) * KW + xx) * 3 + c]); };
                  const double moved = (at(t00x, t00y) * (1 - wb) + at(t01x, t01y) * wb) * (1 - wa) +
                                       (at(t10x, t10y) * (1 - wb) + at(t11x, t11y) * wb) * wa;
                  const double now = shrunk(kx, ky, c);
                  next[o + c] = static_cast<std::uint16_t>(std::clamp(moved + (now - moved) * reform, 0.0, 65535.0));
                }
                continue;
              }
              const double v = speedP[b] * (0.35 + 0.65 * std::min(1.0, m * 2.0));
              // THE PINCH, PER FRAME AND ONLY WHERE IT FALLS (James 2026-11-14:
              // "melt isnt melting properly and creating weird solid vertical
              // lines"). It drew every row sideways towards each drip by the
              // whole pinch, every frame, moving or not; summed over frames the
              // picture folded into hard vertical walls between drips. Now a
              // fraction of a pixel a frame, scaled by how fast the material
              // here is falling: it still narrows a running drip into a neck.
              const double bs = b - std::clamp(slopeP[b] * pinch * 0.12 * std::min(1.0, v), -0.3, 0.3);
              // Where the moved material comes from: the four taps and their
              // weights, worked out once for the three channels (keptAt's
              // arithmetic, in its order).
              std::size_t tapAt[4];
              double tapWa[4], tapWb[4];
              {
                const double sa = std::clamp(a - v * unitAlong, 0.0, along - 1.001);
                const double sb = std::clamp(bs, 0.0, across - 1.001);
                const int ia = static_cast<int>(sa), ib = static_cast<int>(sb);
                const double fa = sa - ia, fb = sb - ib;
                int k = 0;
                for (int da = 0; da < 2; ++da)
                  for (int db = 0; db < 2; ++db, ++k) {
                    int tx, ty;
                    toXY(ia + da, ib + db, tx, ty);
                    tapAt[k] = (static_cast<std::size_t>(ty) * KW + tx) * 3;
                    tapWa[k] = da ? fa : 1 - fa;
                    tapWb[k] = db ? fb : 1 - fb;
                  }
              }
              auto movedAt = [&](int c) {
                double sum = 0.0;
                for (int k = 0; k < 4; ++k) sum += keptC[tapAt[k] + c] * tapWa[k] * tapWb[k];
                return sum;
              };
              if (wholePicture) {
                // WHOLE PICTURE: everything is wax. In a channel the picture
                // flows down in its own colours; "set" pulls it back to the
                // picture. Max (below) poured a bright sky over the hill as
                // grey stripes -- a curtain, not a melt.
                const double w = std::min(1.0, v * 1.5);
                for (int c = 0; c < 3; ++c) {
                  const double now = shrunk(kx, ky, c);
                  const double moved = movedAt(c);
                  const double settled = moved + (now - moved) * (1.0 - hold);
                  next[o + c] = static_cast<std::uint16_t>(std::clamp(now + (settled - now) * w, 0.0, 65535.0));
                }
              } else {
                // BRIGHT: bright things drip over the dark (text, logos, the
                // board's green code). The brighter of what is here and what
                // has run down onto it.
                const double dim = 1.0 - std::min(1.0, v * 0.25);
                for (int c = 0; c < 3; ++c) {
                  const double moved = movedAt(c) * hold;
                  const double now = shrunk(kx, ky, c) * dim;
                  next[o + c] = static_cast<std::uint16_t>(std::min(65535.0, std::max(now, moved)));
                }
              }
            }
          }
        });
        if (!ctx.stateHold) std::memcpy(kept, next, kcount * 3 * sizeof(std::uint16_t));
        const std::uint16_t* show = ctx.stateHold ? kept : next;
        // Lit like a liquid: a gloss where the surface faces the light (from
        // above), darker where it curls away, so the heads look round.
        const double sheen = pE;
        const int a256 = static_cast<int>(std::lround(amt * 256.0));
        // The gloss and the shade depend only on the kept pixel, which four
        // output pixels share: worked out once each, in a pass over the kept
        // picture (the same arithmetic, so the same bytes).
        if (liquid) {
          // THE LIQUID SURFACE: height from the melted picture's brightness,
          // blurred into lumps ("lumps"); its slope bends the picture
          // ("refraction") and lights it -- a white highlight and thin-film
          // rainbow colour on the slopes and rims ("gloss"). Per kept pixel
          // (nearest), as bendMain-style shaders do it per output pixel.
          const int R = std::max(1, static_cast<int>(std::lround((0.008 + pB * 0.04) * KW)));
          const int hs = R;
          const double refr = pC * KW * 0.012;
          auto KL = [&](int xx, int yy) {
            xx = std::clamp(xx, 0, KW - 1); yy = std::clamp(yy, 0, KH - 1);
            const std::uint16_t* q = show + (static_cast<std::size_t>(yy) * KW + xx) * 3;
            return (static_cast<double>(q[0]) + q[1] + q[2]) / (3.0 * 65535.0);
          };
          auto Lb = [&](int xx, int yy) {
            return (KL(xx, yy) + KL(xx - hs, yy) + KL(xx + hs, yy) + KL(xx, yy - hs) + KL(xx, yy + hs)) / 5.0;
          };
          static thread_local std::vector<double> surf;   // nx, ny, spec, irW, iri r g b per kept pixel
          surf.resize(kcount * 7);
          double* surfP = surf.data();
          detail::parallelRows(KH, KW * 30, [&](int k0, int k1) {
            for (int ky = k0; ky < k1; ++ky) {
              for (int kx = 0; kx < KW; ++kx) {
                double s[7];
                detail::meltLiquidSurface(Lb(kx + R, ky) - Lb(kx - R, ky), Lb(kx, ky + R) - Lb(kx, ky - R),
                                          Lb(kx, ky), t, sheen, s);
                std::copy(s, s + 7, surfP + (static_cast<std::size_t>(ky) * KW + kx) * 7);
              }
            }
          });
          detail::parallelRows(H, W * 6, [&](int r0, int r1) {
            for (int y = r0; y < r1; ++y) {
              std::uint8_t* row = pixels.data() + static_cast<std::size_t>(y) * W * 4;
              const double gyk = std::min(KH - 1.001, y * 0.5);
              for (int x = 0; x < W; ++x) {
                const double gxk = std::min(KW - 1.001, x * 0.5);
                const int kx = static_cast<int>(gxk), ky = static_cast<int>(gyk);
                const double* s = surfP + (static_cast<std::size_t>(ky) * KW + kx) * 7;
                const double sx = std::clamp(gxk + s[0] * refr, 0.0, KW - 1.001);
                const double sy = std::clamp(gyk + s[1] * refr, 0.0, KH - 1.001);
                const int ix = static_cast<int>(sx), iy = static_cast<int>(sy);
                const double fx3 = sx - ix, fy3 = sy - iy;
                std::uint8_t* p = row + static_cast<std::size_t>(x) * 4;
                for (int c = 0; c < 3; ++c) {
                  auto K = [&](int xx, int yy) {
                    xx = std::min(xx, KW - 1); yy = std::min(yy, KH - 1);
                    return static_cast<double>(show[(static_cast<std::size_t>(yy) * KW + xx) * 3 + c]) / 257.0;
                  };
                  const double refracted = (K(ix, iy) * (1 - fx3) + K(ix + 1, iy) * fx3) * (1 - fy3) +
                                           (K(ix, iy + 1) * (1 - fx3) + K(ix + 1, iy + 1) * fx3) * fy3;
                  const double col = refracted * (1.0 - s[3]) + s[4 + c] * 255.0 * s[3] * 0.95 + s[2] * 255.0 * 0.9;
                  const int out = detail::clamp8(col);
                  p[c] = static_cast<std::uint8_t>(p[c] + (((out - p[c]) * a256) >> 8));
                }
              }
            }
          });
          break;
        }
        static thread_local std::vector<double> specBuf, shadeBuf;
        specBuf.resize(kcount);
        shadeBuf.resize(kcount);
        double* specP = specBuf.data();
        double* shadeP = shadeBuf.data();
        detail::parallelRows(KH, KW * 8, [&](int k0, int k1) {
          auto K = [&](int xx, int yy, int c) {
            xx = std::clamp(xx, 0, KW - 1); yy = std::clamp(yy, 0, KH - 1);
            return static_cast<double>(show[(static_cast<std::size_t>(yy) * KW + xx) * 3 + c]);
          };
          auto L = [&](int xx, int yy) { return (K(xx, yy, 0) + K(xx, yy, 1) + K(xx, yy, 2)) / (3.0 * 65535.0); };
          for (int ky = k0; ky < k1; ++ky) {
            for (int kx = 0; kx < KW; ++kx) {
              const double gy = (L(kx, ky + 1) - L(kx, ky - 1)) * 3.0, gx = (L(kx + 1, ky) - L(kx - 1, ky)) * 3.0;
              const double face = std::max(0.0, -gy * 0.8 - gx * 0.3);
              const std::size_t i = static_cast<std::size_t>(ky) * KW + kx;
              specP[i] = std::pow(std::min(1.0, face * 1.4), 3.0) * sheen * 255.0;
              shadeP[i] = 1.0 - std::min(0.5, std::fabs(gx) * 0.35 * sheen);
            }
          }
        });
        detail::parallelRows(H, W * 4, [&](int r0, int r1) {
          for (int y = r0; y < r1; ++y) {
            std::uint8_t* row = pixels.data() + static_cast<std::size_t>(y) * W * 4;
            const double gyk = std::min(KH - 1.001, y * 0.5);
            const int ky = static_cast<int>(gyk);
            const double fy = gyk - ky;
            for (int x = 0; x < W; ++x) {
              const double gxk = std::min(KW - 1.001, x * 0.5);
              const int kx = static_cast<int>(gxk);
              const double fx2 = gxk - kx;
              auto K = [&](int xx, int yy, int c) {
                xx = std::clamp(xx, 0, KW - 1); yy = std::clamp(yy, 0, KH - 1);
                return static_cast<double>(show[(static_cast<std::size_t>(yy) * KW + xx) * 3 + c]);
              };
              double kv[3];
              for (int c = 0; c < 3; ++c) {
                kv[c] = ((K(kx, ky, c) * (1 - fx2) + K(kx + 1, ky, c) * fx2) * (1 - fy) +
                         (K(kx, ky + 1, c) * (1 - fx2) + K(kx + 1, ky + 1, c) * fx2) * fy) / 257.0;
              }
              const std::size_t ki = static_cast<std::size_t>(ky) * KW + kx;
              const double spec = specP[ki];
              const double shade = shadeP[ki];
              std::uint8_t* p = row + static_cast<std::size_t>(x) * 4;
              for (int c = 0; c < 3; ++c) {
                const int out = detail::clamp8(kv[c] * shade + spec * (0.55 + kv[c] / 255.0 * 0.45));
                p[c] = static_cast<std::uint8_t>(p[c] + (((out - p[c]) * a256) >> 8));
              }
            }
          }
        });
        break;
      }

      case CueEffectKind::Breath: {
        // BREATH (see the enum). The motion is a fraction of a pixel a frame,
        // so the picture is read BILINEARLY: a nearest read (as Ripple's) would
        // move in whole-pixel steps, and a step is exactly what the eye catches.
        // Sizes are shares of the short side, so the effect is the same at the
        // size the output draws it.
        const int W = ctx.width, H = ctx.height;
        if (W < 2 || H < 2) break;
        const double t = ctx.seconds >= 0.0 ? ctx.seconds : static_cast<double>(ctx.frameIndex) / 30.0;
        const double kTau = 6.283185307179586;
        // pace: a breath every 12 s at the left, every 2.5 s at the right
        const double period = 12.0 * std::pow(2.5 / 12.0, static_cast<double>(pA));
        const double a = kTau * t / period;
        // A breath is not a sine: in, a little hold, out, a longer rest. A
        // second harmonic gives that shape, and a slow wander keeps one
        // breath from being exactly the last.
        double breath = 0.5 - 0.5 * std::cos(a) + 0.12 * std::sin(2.0 * a);
        breath *= 0.85 + 0.15 * std::sin(t * 0.21 + 1.3);
        const double shortSide = static_cast<double>(std::min(W, H));
        const double swell = amt * 0.006 * breath;                                  // a share of the frame
        const double flow = amt * static_cast<double>(pB) * 0.0035 * shortSide;   // pixels
        // the swell's centre wanders a little, so it never pins to the middle
        const double cxp = (W - 1) * 0.5 + 0.08 * W * std::sin(t * 0.05);
        const double cyp = (H - 1) * 0.5 + 0.06 * H * std::cos(t * 0.043);
        // the drifting swell, as separable tables: a column part and a row part
        const double kx = kTau * 1.3 / W, ky = kTau * 1.1 / H;
        const double d1 = t * 0.23, d2 = t * 0.17 + 2.0;
        static thread_local std::vector<double> colA, colB, rowA, rowB;
        colA.resize(static_cast<std::size_t>(W));
        colB.resize(static_cast<std::size_t>(W));
        rowA.resize(static_cast<std::size_t>(H));
        rowB.resize(static_cast<std::size_t>(H));
        for (int x = 0; x < W; ++x) {
          colA[static_cast<std::size_t>(x)] = std::sin(kx * x + d1);
          colB[static_cast<std::size_t>(x)] = std::cos(kx * 0.7 * x - d2);
        }
        for (int y = 0; y < H; ++y) {
          rowA[static_cast<std::size_t>(y)] = std::sin(ky * y - d2);
          rowB[static_cast<std::size_t>(y)] = std::cos(ky * 0.8 * y + d1);
        }
        static thread_local std::vector<std::uint8_t> src;
        src.assign(pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(count * 4));
        const double* cA = colA.data();
        const double* cB = colB.data();
        const double* rA = rowA.data();
        const double* rB = rowB.data();
        const std::uint8_t* from = src.data();
        std::uint8_t* to = pixels.data();
        detail::parallelRows(H, W, [=](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            std::uint8_t* row = to + static_cast<std::size_t>(y) * static_cast<std::size_t>(W) * 4;
            const double baseY = cyp + (y - cyp) * (1.0 - swell);
            for (int x = 0; x < W; ++x) {
              const double sxf = std::clamp(cxp + (x - cxp) * (1.0 - swell) + flow * rA[y] * cB[x], 0.0, W - 1.001);
              const double syf = std::clamp(baseY + flow * cA[x] * rB[y], 0.0, H - 1.001);
              const int x0 = static_cast<int>(sxf), y0 = static_cast<int>(syf);
              const int fx256 = static_cast<int>((sxf - x0) * 256.0), fy256 = static_cast<int>((syf - y0) * 256.0);
              const std::uint8_t* p00 = from + (static_cast<std::size_t>(y0) * static_cast<std::size_t>(W) + static_cast<std::size_t>(x0)) * 4;
              const std::uint8_t* p10 = p00 + 4;
              const std::uint8_t* p01 = p00 + static_cast<std::size_t>(W) * 4;
              const std::uint8_t* p11 = p01 + 4;
              std::uint8_t* dp = row + static_cast<std::size_t>(x) * 4;
              for (int c = 0; c < 4; ++c) {
                const int top = p00[c] * (256 - fx256) + p10[c] * fx256;
                const int bot = p01[c] * (256 - fx256) + p11[c] * fx256;
                dp[c] = static_cast<std::uint8_t>((top * (256 - fy256) + bot * fy256 + 32768) >> 16);
              }
            }
          }
        });
        break;
      }

      case CueEffectKind::MegaRipple:
        applyMegaRipple(pixels, fx, ctx, state, amt, pA, pB, pC, pD, pE, pF);
        break;

      case CueEffectKind::SuperRipple:
        applySuperRipple(pixels, fx, ctx, amt, pA, pB, pC, pD, pE);
        break;

      case CueEffectKind::CircuitBend: {
        // CIRCUIT BEND (see the enum). The GPU's bendMain does this line for
        // line; the shared numbers come from detail::circuitBendSetup.
        const int W = ctx.width, H = ctx.height;
        const detail::CircuitBendSetup cb = detail::circuitBendSetup(W, H, ctx.frameIndex, pA, pB, pC, pD, pE);
        static thread_local std::vector<std::uint8_t> clean;
        clean.assign(pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(count * 4));
        const std::uint8_t* src = clean.data();
        auto shiftOf = [&](int y) { return detail::circuitBendShift(cb, W, y); };
        auto luma = [&](int x, int y, int sh) {
          const int sx = std::clamp(x - sh, 0, W - 1);
          const std::uint8_t* q = src + (static_cast<std::size_t>(y) * W + sx) * 4;
          return (0.299 * q[0] + 0.587 * q[1] + 0.114 * q[2]) / 255.0;
        };
        const int a256 = static_cast<int>(std::lround(amt * 256.0));
        detail::parallelRows(H, W * 24, [&](int r0, int r1) {
          std::vector<double> lum(static_cast<std::size_t>(W));
          for (int y = r0; y < r1; ++y) {
            const int sh = shiftOf(y);
            for (int x = 0; x < W; ++x) lum[static_cast<std::size_t>(x)] = luma(x, y, sh);
            const int by = std::min(H - 1, (y / cb.block) * cb.block + cb.block / 2);
            const int shB = shiftOf(by);
            std::uint8_t* row = pixels.data() + static_cast<std::size_t>(y) * W * 4;
            for (int x = 0; x < W; ++x) {
              double ring = 0.0;
              for (int k = 1; k <= detail::kBendTaps; ++k) {
                const int xa = std::clamp(x - k * cb.stride, 0, W - 1);
                const int xb = std::clamp(x - (k + 1) * cb.stride, 0, W - 1);
                ring += (lum[static_cast<std::size_t>(xa)] - lum[static_cast<std::size_t>(xb)]) * cb.taps[k - 1];
              }
              const int bx = std::min(W - 1, (x / cb.block) * cb.block + cb.block / 2);
              const double yb = luma(bx, by, shB);
              const double yf = std::clamp(lum[static_cast<std::size_t>(x)] + cb.ringAmt * ring, 0.0, 1.0);
              double rgb[3];
              detail::circuitBendColour(cb, yb, yf, ring, rgb);
              std::uint8_t* p = row + static_cast<std::size_t>(x) * 4;
              for (int c = 0; c < 3; ++c) {
                const int v = static_cast<int>(detail::clamp8(rgb[c] * 255.0));
                p[c] = static_cast<std::uint8_t>(p[c] + (((v - p[c]) * a256) >> 8));
              }
            }
          }
        });
        break;
      }

      case CueEffectKind::TapePhysical: {
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
        // The unqualified full-resolution CPU fallback is intentionally dry
        // above the 1080p pixel budget, rather than silently stalling playback.
        if (static_cast<std::uint64_t>(ctx.width) * static_cast<std::uint64_t>(ctx.height) > 1920ull * 1080ull) {
          static thread_local bool warned = false;
          if (!warned) {
            std::fputs("Tape Physical: GPU unavailable above 1080p CPU budget; effect bypassed.\n", stderr);
            warned = true;
          }
          break;
        }
#endif
        static thread_local deckboy::tape_physical::Scratch work;
        const double time = std::isfinite(ctx.seconds) && ctx.seconds >= 0 ? ctx.seconds : static_cast<double>(ctx.frameIndex)/60.0;
        deckboy::tape_physical::apply(pixels,ctx.width,ctx.height,{pA,pB,pC,pD,pE,pF,fx.choiceA,fx.choiceB},time,amt,work,
            [](int h,int cost,auto fn){ detail::parallelRows(h,cost,fn); });
#endif
        break;
      }
      case CueEffectKind::Tape: {
        // TAPE: VHS from its causes (board 4P4zHNp7, James 2026-11-13: "write
        // our own" -- vhs-phys's licence forbids using its code, and none of
        // it is here). Each control is a condition and the faults follow:
        // brightness rides an FM carrier (soft, rings at edges, noisy as the
        // head wears), colour is recorded "under" at a fraction of the detail
        // (smeared, late, drifting in hue), two heads on a drum (wobble, the
        // bend at the top, the tear at the head switch), the tape itself
        // (dropouts patched from the line above), tracking (a rolling band),
        // the supply (hum bars). A function of the frame index: the same tape
        // plays the same way twice.
        //
        // FROM 2560 WIDE IT IS MADE SMALL (James, 2026-11-16: "if tape cant hit
        // 60 at 4k, back to the dam drawing board" -- it took 28 ms a frame at
        // 3840x2160). Tape throws horizontal detail away on purpose: at 4K the
        // brightness alone is smeared 17 pixels and the colour about 90. So a
        // picture that wide runs at half size, exactly as Tape runs at 1080p,
        // and is drawn back up bilinearly and mixed in by the amount.
        const int fullW = ctx.width, fullH = ctx.height;
        const bool halfSize = fullW >= 2560 && fullH >= 4;
        const int W = halfSize ? fullW / 2 : fullW, H = halfSize ? fullH / 2 : fullH;
        const double s = W / 480.0;                       // the board's numbers are for 480 wide
        const double t = static_cast<double>(ctx.frameIndex) / 60.0;
        const std::uint32_t frame = static_cast<std::uint32_t>(ctx.frameIndex);
        const double age = pA, wear = pB, track = pC, deck = pD, colour = pE;
        const int gens = static_cast<int>(std::lround(pF * 4.0));
        const int speedMode = std::clamp(fx.choiceA, 0, 2);   // SP, LP, EP
        const int interference = std::clamp(fx.choiceB, 0, 3);   // none, phone, dimmer, radio
        const double speedK = speedMode == 0 ? 1.0 : speedMode == 1 ? 1.35 : 1.75;
        const double gen = 1.0 + gens * 0.45;
        auto hash = [](std::uint32_t n) {
          n = (n ^ 61u) ^ (n >> 16); n = n + (n << 3); n = n ^ (n >> 4); n *= 0x27d4eb2du; n = n ^ (n >> 15);
          return static_cast<double>(n) / 4294967296.0;
        };
        const int blurY = static_cast<int>(std::lround((1 + (wear * 2 + (speedK - 1) * 2) * gen * 0.8) * s));
        const double ring = 0.35 + wear * 0.2;
        const int ringOff = std::max(1, static_cast<int>(std::lround(3 * s)));
        const double noiseY = (0.008 + wear * 0.05 + age * 0.03) * speedK * gen;
        const int blurC = static_cast<int>(std::lround((4 + (speedK * 3 + gens * 3) * (0.6 + colour)) * s));
        const int lag = static_cast<int>(std::lround((2 + colour * 4 + gens) * s));
        const double hue = colour * 0.25 * std::sin(t * 0.37) + gens * 0.05;
        const double chh = std::cos(hue), shh = std::sin(hue);
        // Starts on screen: from the top edge it showed nothing for two seconds.
        const double bandY = (std::fmod(t * 0.08 + 0.45, 1.3) - 0.15) * H;
        const double bandH = H * (0.03 + track * 0.05);
        const double hum = deck * 0.08;
        const int noiseCell = std::max(1, static_cast<int>(std::lround(8 * s)));
        const int noiseCell2 = std::max(1, static_cast<int>(std::lround(2 * s)));
        // A byte's share of brightness and of the two colour signals, as the
        // line loop computed them per pixel with six divisions: the same
        // products, added in the same order, so the result is the same.
        struct TapeTables {
          double yr[256], yg[256], yb[256], ir[256], ig[256], ib[256], qr[256], qg[256], qb[256];
        };
        static const TapeTables tab = [] {
          TapeTables k {};
          for (int v = 0; v < 256; ++v) {
            const double f = v / 255.0;
            k.yr[v] = 0.299 * f; k.yg[v] = 0.587 * f; k.yb[v] = 0.114 * f;
            k.ir[v] = 0.596 * f; k.ig[v] = 0.274 * f; k.ib[v] = 0.322 * f;
            k.qr[v] = 0.211 * f; k.qg[v] = 0.523 * f; k.qb[v] = 0.312 * f;
          }
          return k;
        }();
        static thread_local std::vector<std::uint8_t> clean, made;
        const std::uint8_t* src = nullptr;
        std::uint8_t* dst = nullptr;
        int a256 = static_cast<int>(std::lround(amt * 256.0));
        if (halfSize) {
          // Each small pixel the mean of a 2x2 block of the picture.
          // Plain pointers for the row threads: inside them, the names of these
          // thread_local buffers would mean each thread's own empty ones.
          clean.resize(static_cast<std::size_t>(W) * static_cast<std::size_t>(H) * 4);
          made.resize(clean.size());
          std::uint8_t* smallPicture = clean.data();
          detail::parallelRows(H, W * 8, [&](int r0, int r1) {
            for (int y = r0; y < r1; ++y) {
              const std::uint8_t* a = pixels.data() + static_cast<std::size_t>(2 * y) * fullW * 4;
              const std::uint8_t* b = a + static_cast<std::size_t>(fullW) * 4;
              std::uint8_t* o = smallPicture + static_cast<std::size_t>(y) * W * 4;
              for (int x = 0; x < W; ++x) {
                for (int c = 0; c < 3; ++c) {
                  o[x * 4 + c] = static_cast<std::uint8_t>(
                    (a[x * 8 + c] + a[x * 8 + 4 + c] + b[x * 8 + c] + b[x * 8 + 4 + c] + 2) >> 2);
                }
              }
            }
          });
          src = clean.data();
          dst = made.data();
          a256 = 256;   // the amount mixes it in on the way back up
        } else {
          // The untouched picture, copied by the row threads.
          clean.resize(static_cast<std::size_t>(count) * 4);
          std::uint8_t* copy = clean.data();
          const std::uint8_t* from = pixels.data();
          detail::parallelRows(H, W * 4, [&](int r0, int r1) {
            std::memcpy(copy + static_cast<std::size_t>(r0) * W * 4, from + static_cast<std::size_t>(r0) * W * 4,
                        static_cast<std::size_t>(r1 - r0) * W * 4);
          });
          src = clean.data();
          dst = pixels.data();
        }
        detail::parallelRows(H, W * 12, [&](int r0, int r1) {
          std::vector<double> lY(static_cast<std::size_t>(W)), lI(static_cast<std::size_t>(W)), lQ(static_cast<std::size_t>(W));
          std::vector<double> sY(static_cast<std::size_t>(W) + 1), sI(static_cast<std::size_t>(W) + 1), sQ(static_cast<std::size_t>(W) + 1);
          std::vector<double> yb(static_cast<std::size_t>(W));
          for (int y = r0; y < r1; ++y) {
            // Timebase: this line lands early or late.
            const double wobble = std::sin(t * 2.1 + y * 0.03 / s) * 0.6 + std::sin(t * 0.7 + y * 0.011 / s) * 0.8;
            double sh = wobble * (0.3 + deck * 2.5) * speedK;
            const double top = std::max(0.0, 1.0 - y / (H * 0.12));
            sh += top * top * (2 + deck * 14) * std::sin(t * 0.9);
            if (y > H - 7 * s) sh += (6 + wear * 18) * (0.5 + 0.5 * hash(frame * 31u + static_cast<std::uint32_t>(y)));
            sh *= s;
            // The line as brightness and two colour signals, read with its error.
            const std::uint8_t* line = src + static_cast<std::size_t>(y) * W * 4;
            sY[0] = sI[0] = sQ[0] = 0.0;
            // The line's shift in whole pixels, once: x is whole, so rounding
            // x - sh is x plus the rounded -sh (lround per pixel was a call).
            const int shiftY = static_cast<int>(std::lround(-sh));
            for (int x = 0; x < W; ++x) {
              const int sx = std::clamp(x + shiftY, 0, W - 1);
              const std::uint8_t* q = line + sx * 4;
              const double Y = tab.yr[q[0]] + tab.yg[q[1]] + tab.yb[q[2]];
              sY[static_cast<std::size_t>(x) + 1] = sY[static_cast<std::size_t>(x)] + Y;
              // Colour is read from the UNshifted line and shifted later with its lag.
              const std::uint8_t* u = line + x * 4;
              sI[static_cast<std::size_t>(x) + 1] = sI[static_cast<std::size_t>(x)] + (tab.ir[u[0]] - tab.ig[u[1]] - tab.ib[u[2]]);
              sQ[static_cast<std::size_t>(x) + 1] = sQ[static_cast<std::size_t>(x)] + (tab.qr[u[0]] - tab.qg[u[1]] + tab.qb[u[2]]);
            }
            auto boxSum = [&](const std::vector<double>& sum, int x0, int x1) {
              x0 = std::clamp(x0, 0, W - 1); x1 = std::clamp(x1, 0, W - 1);
              return (sum[static_cast<std::size_t>(x1) + 1] - sum[static_cast<std::size_t>(x0)]) / (x1 - x0 + 1);
            };
            for (int x = 0; x < W; ++x) yb[static_cast<std::size_t>(x)] = boxSum(sY, x - blurY, x + blurY);
            const int shiftC = static_cast<int>(std::lround(-sh - lag));
            for (int x = 0; x < W; ++x) {
              const double l = yb[static_cast<std::size_t>(std::max(0, x - ringOff))];
              const double r = yb[static_cast<std::size_t>(std::min(W - 1, x + ringOff))];
              lY[static_cast<std::size_t>(x)] = yb[static_cast<std::size_t>(x)] + (yb[static_cast<std::size_t>(x)] - (l + r) * 0.5) * ring * 2.0;
              const int cx = x + shiftC;
              const double a = boxSum(sI, cx - blurC, cx + blurC), b = boxSum(sQ, cx - blurC, cx + blurC);
              lI[static_cast<std::size_t>(x)] = a * chh - b * shh;
              lQ[static_cast<std::size_t>(x)] = a * shh + b * chh;
            }
            const double inBand = std::max(0.0, 1.0 - std::fabs(y - bandY) / bandH) * track;
            const double humK = 1.0 - hum * (0.5 + 0.5 * std::sin(static_cast<double>(y) / H * 6.2831853 * 1.5 - t * 1.2));
            const bool drop = hash(frame * 977u + static_cast<std::uint32_t>(y) * 131u) < age * age * 0.25 * speedK;
            const int dStart = static_cast<int>(hash(frame * 13u + static_cast<std::uint32_t>(y) * 7u) * W);
            const int dLen = static_cast<int>((6 + hash(frame * 3u + static_cast<std::uint32_t>(y)) * 60 * (0.3 + age)) * s);
            const std::uint8_t* above = src + static_cast<std::size_t>(std::max(0, y - 1)) * W * 4;
            std::uint8_t* out = dst + static_cast<std::size_t>(y) * W * 4;
            const double keep = (1.0 - inBand * 0.8) * (1.0 - gens * 0.08);
            // The streaks' two noises change once a cell and the colour noise
            // once every four pixels: hashed when they change, not per pixel.
            const std::uint32_t rowSeed = frame * 7919u + static_cast<std::uint32_t>(y) * 1009u;
            int cellA = -1, cellB = -1;
            double nA = 0.0, nB = 0.0, hq = 0.0;
            std::uint32_t quad = 0xffffffffu;
            for (int x = 0; x < W; ++x) {
              const std::uint32_t p = static_cast<std::uint32_t>(y) * static_cast<std::uint32_t>(W) + static_cast<std::uint32_t>(x);
              double yy = lY[static_cast<std::size_t>(x)];
              double ii = lI[static_cast<std::size_t>(x)] * keep, qq = lQ[static_cast<std::size_t>(x)] * keep;
              // Tape noise streaks along the line, with a little fine snow.
              if (x / noiseCell != cellA) {
                cellA = x / noiseCell;
                nA = (hash(rowSeed + static_cast<std::uint32_t>(cellA)) - 0.5) * 0.55;
              }
              if (x / noiseCell2 != cellB) {
                cellB = x / noiseCell2;
                nB = (hash(rowSeed + static_cast<std::uint32_t>(cellB) + 50000u) - 0.5) * 0.3;
              }
              const double n1 = nA + nB + (hash(frame * 131u + p * 3u) - 0.5) * 0.15;
              yy += n1 * noiseY * 2.0 + n1 * inBand * 0.9;
              if ((p >> 2) != quad) {
                quad = p >> 2;
                hq = hash(frame * 104729u + quad);
              }
              const double cn = (hq - 0.5) * (0.02 + age * 0.06) * speedK * gen;
              ii += cn; qq -= cn * 0.7;
              if (drop && x >= dStart && x < dStart + dLen) {
                yy = (0.299 * above[x * 4] + 0.587 * above[x * 4 + 1] + 0.114 * above[x * 4 + 2]) / 255.0;
                if (x < dStart + 3 * s) yy = 1.0;
              }
              if (interference == 1) {
                const double burst = std::sin(t * 3.0) > 0.6 ? 1.0 : 0.0;
                yy += burst * 0.12 * std::sin(x * 0.9 / s + y * 2.3 / s + t * 90) * (hash(static_cast<std::uint32_t>(y / std::max(1.0, 2 * s)) + frame) > 0.4 ? 1.0 : 0.0);
              } else if (interference == 2) {
                yy += 0.05 * std::sin((x + y * 1.7) * 0.55 / s + t * 40) * std::sin(y * 0.2 / s);
              } else if (interference == 3) {
                yy += 0.07 * std::sin(x * 0.3 / s + t * 8 + std::sin(y * 0.05 / s + t) * 4);
              }
              yy *= humK;
              const double r = yy + 0.956 * ii + 0.621 * qq, g = yy - 0.272 * ii - 0.647 * qq, b = yy - 1.106 * ii + 1.703 * qq;
              std::uint8_t* d = out + static_cast<std::size_t>(x) * 4;
              const std::uint8_t* o = src + (static_cast<std::size_t>(y) * W + x) * 4;
              const int rv = detail::clamp8(r * 255.0), gv = detail::clamp8(g * 255.0), bv = detail::clamp8(b * 255.0);
              d[0] = static_cast<std::uint8_t>(o[0] + (((rv - o[0]) * a256) >> 8));
              d[1] = static_cast<std::uint8_t>(o[1] + (((gv - o[1]) * a256) >> 8));
              d[2] = static_cast<std::uint8_t>(o[2] + (((bv - o[2]) * a256) >> 8));
            }
          }
        });
        if (halfSize) {
          // Back up to full size: each pixel from the four nearest small ones,
          // weighted 9:3:3:1, mixed into the picture by the amount.
          const int mix = static_cast<int>(std::lround(amt * 256.0));
          const std::uint8_t* taped = dst;   // made.data(), as a plain pointer (see above)
          detail::parallelRows(fullH, fullW * 8, [&](int r0, int r1) {
            std::vector<int> column(static_cast<std::size_t>(W) * 3);
            for (int y = r0; y < r1; ++y) {
              const int yi = std::min(y / 2, H - 1);
              const int yj = std::clamp((y & 1) ? yi + 1 : yi - 1, 0, H - 1);
              const std::uint8_t* rowA = taped + static_cast<std::size_t>(yi) * W * 4;   // the nearer row
              const std::uint8_t* rowB = taped + static_cast<std::size_t>(yj) * W * 4;
              // Down first (3 parts the nearer row, 1 the other), then across:
              // the same 9:3:3:1 sum in half the arithmetic.
              for (int i = 0; i < W; ++i) {
                for (int c = 0; c < 3; ++c) {
                  column[static_cast<std::size_t>(i) * 3 + c] = 3 * rowA[i * 4 + c] + rowB[i * 4 + c];
                }
              }
              std::uint8_t* out = pixels.data() + static_cast<std::size_t>(y) * fullW * 4;
              for (int x = 0; x < fullW; ++x) {
                const int xi = std::min(x / 2, W - 1);
                const int xj = std::clamp((x & 1) ? xi + 1 : xi - 1, 0, W - 1);
                const int* a = column.data() + static_cast<std::size_t>(xi) * 3;
                const int* b = column.data() + static_cast<std::size_t>(xj) * 3;
                std::uint8_t* d = out + static_cast<std::size_t>(x) * 4;
                for (int c = 0; c < 3; ++c) {
                  const int v = (3 * a[c] + b[c] + 8) >> 4;
                  d[c] = mix >= 256 ? static_cast<std::uint8_t>(v)
                                    : static_cast<std::uint8_t>(d[c] + (((v - d[c]) * mix) >> 8));
                }
              }
            }
          });
        }
        break;
      }

      case CueEffectKind::Stereogram: {
        // A RANDOM-DOT STEREOGRAM of the picture. Each pixel is LINKED to the
        // one a separation away that the two eyes see as the same point; the
        // separation is shorter where the picture is bright, so eyes looking
        // through the screen (parallel viewing) see those parts nearer. The
        // depth is the picture's own brightness, so anything on a cue --
        // footage, a camera, text, a drawing -- comes out of the dots in 3D.
        //
        // LINKED ABOUT THE MIDPOINT (Thimbleby, Inglis and Witten, 1994), not
        // copied from a strip to the left: the copy duplicates a run of dots
        // wherever the depth jumps, and those runs draw the hidden shape's
        // outline for anyone, 3D viewing or not (seen in the first version).
        // And WITH HIDDEN-SURFACE REMOVAL: a point one eye cannot see past a
        // nearer edge is left unlinked. Without it the edges of a raised
        // shape still streaked into a visible band (text, 2026-11-13); the
        // usual remedy, softening the depth, made the band WORSE (measured on
        // a reference implementation), so the depth is used as it is.
        //
        // THE DOTS STAY PUT unless asked (dots move, paramD): each is a fixed
        // hash of where it is, so a moving picture reads as moving depth
        // rather than as noise. Re-rolled at most about eight times a second.
        const int W = ctx.width;
        const int H = ctx.height;
        const double strips = 12.0 - 6.0 * pB;                       // 12 narrow .. 6 wide
        const double farSeparation = std::max(16.0, W / strips);      // the far plane ("far" is a Windows macro)
        const double eye = farSeparation * 2.0;
        const double mu = pA / 3.0;                                   // depth of field, at most a third
        // Dots about a 480th of the picture across: 8 px at 4K, 4 at 1080p.
        const int dot = std::max(1, static_cast<int>(std::lround(W / 480.0)));
        const std::uint64_t interval = static_cast<std::uint64_t>(
          std::max(8L, std::lround(64.0 - 56.0 * pD)));             // frames per re-roll (>= 8)
        // Moving dots run their own sequence from 1, so turning it up changes
        // the dots at once rather than only at the first re-roll.
        const std::uint32_t roll = pD > 0.001
          ? 1u + static_cast<std::uint32_t>(ctx.frameIndex / interval) : 0u;
        const double colourful = pC;
        // Separation for each depth level, once per frame.
        // How far apart a point's two dots are, and how fast (in levels per
        // pixel) the eyes' lines to it climb away from it, per depth level.
        int separation[256];
        double climb[256];
        for (int v = 0; v < 256; ++v) {
          const double z = v / 255.0;
          separation[v] = static_cast<int>(std::lround((1.0 - mu * z) * eye / (2.0 - mu * z)));
          climb[v] = mu > 0.0 ? 255.0 * 2.0 * (2.0 - mu * z) / (mu * eye) : 255.0;
        }
        detail::parallelRows(H, W, [&](int firstRow, int lastRow) {
          // Per band, reused for every row in it.
          std::vector<int> level(static_cast<std::size_t>(W));
          std::vector<int> same(static_cast<std::size_t>(W));
          std::vector<std::uint8_t> out(static_cast<std::size_t>(W) * 3);
          for (int y = firstRow; y < lastRow; ++y) {
            std::uint8_t* row = pixels.data() + static_cast<std::size_t>(y) * W * 4;
            const std::uint8_t* q = row;
            int rowTop = 0;
            for (int x = 0; x < W; ++x, q += 4) {
              const int v = (54 * q[0] + 183 * q[1] + 19 * q[2]) >> 8;
              level[static_cast<std::size_t>(x)] = v;
              rowTop = std::max(rowTop, v);
            }
            for (int x = 0; x < W; ++x) same[static_cast<std::size_t>(x)] = x;
            for (int x = 0; x < W; ++x) {
              const int v = level[static_cast<std::size_t>(x)];
              const int sep = separation[v];
              int left = x - sep / 2;
              int right = left + sep;
              if (left < 0 || right >= W) continue;
              // Hidden surface: is anything within reach tall enough to stand
              // in one eye's line to this point? The line climbs `climb[v]`
              // levels per pixel out from it; nothing in this row reaching
              // its first step means nothing can block it, which is every
              // pixel of a flat row and every pixel at the row's top.
              if (rowTop > v && mu > 0.0) {
                const double rise = climb[v];
                bool visible = true;
                double zt = v + rise;
                for (int t = 1; visible && zt < 255.0; ++t, zt += rise) {
                  visible = (x - t < 0 || level[static_cast<std::size_t>(x - t)] < zt) &&
                            (x + t >= W || level[static_cast<std::size_t>(x + t)] < zt);
                }
                if (!visible) continue;
              }
              // Join the two chains these pixels already belong to.
              int k = same[static_cast<std::size_t>(left)];
              while (k != left && k != right) {
                if (k < right) {
                  left = k;
                } else {
                  same[static_cast<std::size_t>(left)] = right;
                  left = right;
                  right = k;
                }
                k = same[static_cast<std::size_t>(left)];
              }
              same[static_cast<std::size_t>(left)] = right;
            }
            const std::uint32_t cy = static_cast<std::uint32_t>(y / dot);
            for (int x = W - 1; x >= 0; --x) {
              std::uint8_t* o = out.data() + static_cast<std::size_t>(x) * 3;
              const int link = same[static_cast<std::size_t>(x)];
              if (link != x) {
                const std::uint8_t* f = out.data() + static_cast<std::size_t>(link) * 3;
                o[0] = f[0];
                o[1] = f[1];
                o[2] = f[2];
                continue;
              }
              // A free pixel: a dot per cell, fixed by where it is.
              std::uint32_t h = static_cast<std::uint32_t>(x / dot) * 0x9E3779B1u ^ cy * 0x85EBCA77u ^
                                roll * 0xC2B2AE3Du;
              h ^= h >> 15;
              h *= 0x2C1B3C6Du;
              h ^= h >> 12;
              h *= 0x297A2D39u;
              h ^= h >> 15;
              const std::uint8_t grey = (h & 1u) ? 235 : 20;
              o[0] = detail::clamp8(grey + (static_cast<int>((h >> 8) & 0xFF) - grey) * colourful);
              o[1] = detail::clamp8(grey + (static_cast<int>((h >> 16) & 0xFF) - grey) * colourful);
              o[2] = detail::clamp8(grey + (static_cast<int>((h >> 24) & 0xFF) - grey) * colourful);
            }
            std::uint8_t* d = row;
            const std::uint8_t* o = out.data();
            if (amt >= 0.9995) {
              for (int x = 0; x < W; ++x, d += 4, o += 3) {
                d[0] = o[0];
                d[1] = o[1];
                d[2] = o[2];
              }
            } else {
              const int a = static_cast<int>(std::lround(amt * 256.0));
              for (int x = 0; x < W; ++x, d += 4, o += 3) {
                d[0] = static_cast<std::uint8_t>(d[0] + (((o[0] - d[0]) * a) >> 8));
                d[1] = static_cast<std::uint8_t>(d[1] + (((o[1] - d[1]) * a) >> 8));
                d[2] = static_cast<std::uint8_t>(d[2] + (((o[2] - d[2]) * a) >> 8));
              }
            }
          }
        });
        break;
      }

      // Worked out on S pixels, bytes here and floats for an HDR picture
      // (cue_effects_sampled.hpp).
      case CueEffectKind::TemporalDither:
      case CueEffectKind::MotionPuppet:
      case CueEffectKind::PixelSort:
      case CueEffectKind::BlockGlitch:
      case CueEffectKind::DyeAdvect:
      case CueEffectKind::ReactionBloom:
      case CueEffectKind::Caustics:
      case CueEffectKind::Feedback:
      case CueEffectKind::FeedbackBloom:
      case CueEffectKind::Schlieren:
      case CueEffectKind::Chladni:
      case CueEffectKind::Wavefront:
      case CueEffectKind::Crystallise:
      case CueEffectKind::Scotopic:
      case CueEffectKind::GrainFlow:
      case CueEffectKind::SlitScan:
      case CueEffectKind::Ferrofluid:
      case CueEffectKind::Shatter:
      case CueEffectKind::EdgeIgnite:
      case CueEffectKind::Relight:
      case CueEffectKind::DepthSplit:
      case CueEffectKind::MotionMosh:
      case CueEffectKind::Databend:
      case CueEffectKind::TimeCube:
      case CueEffectKind::Audioprint:
      case CueEffectKind::TextMode:
      case CueEffectKind::LightSweep:
      case CueEffectKind::MotionTrails:
        applySampledEffect<std::uint8_t>(pixels, fx, ctx, state);
        break;
      default:
        break;
    }
  }
}

// Does this effect need a driver clip to do anything?
//
// Only motion puppet, today. Asked as a question about the KIND rather than
// tested against it at the call sites, so a second driver-fed effect cannot be
// added without this answering for it too.
inline bool cueEffectNeedsDriver(CueEffectKind kind) {
  return kind == CueEffectKind::MotionPuppet;
}

// A BYPASSED puppet still counts. Bypass is a temporary "not right now" and
// throwing the operator's driver away because they muted an effect for a
// moment would be losing their work to a toggle.
inline bool cueEffectStackNeedsDriver(const std::vector<CueEffect>& stack) {
  for (const CueEffect& fx : stack) {
    if (cueEffectNeedsDriver(fx.kind)) {
      return true;
    }
  }
  return false;
}

inline bool cueEffectStackAnimates(const std::vector<CueEffect>& stack) {
  for (const CueEffect& fx : stack) {
    if (!fx.bypassed && cueEffectKindAnimates(fx.kind) && ((fx.kind!=CueEffectKind::PickupTube&&fx.kind!=CueEffectKind::TapePhysical)||fx.amount>.0005f)) {
      return true;
    }
    // Chladni's Sand and Fluid move on their own (they carry the plate from
    // frame to frame); Original is a function of its sliders alone.
    if (!fx.bypassed && fx.kind == CueEffectKind::Chladni && chladniStyle(fx) != 0) {
      return true;
    }
  }
  return false;
}

// Is anything in this stack moving on its own?
//
// Used to decide whether a STILL has to re-render every frame, the same way
// cueEffectStackAnimates does for the effects that advance with the frame
// index: an LFO on a still with no LFO-aware gate would set the parameter once
// and then sit there.
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
// Session route is one selected effect kind/parameter, never a mutable stack
// index. The stored cue remains unchanged; manual LFOs remain authoritative.
inline bool experimentalMusicalChladniEnabled() noexcept {
  return deckboy::experimental::musical::chladniSessionEnabled();
}
inline int experimentalMusicalSlot(const CueEffect& fx,deckboy::experimental::musical::RouteConfig c) noexcept {
  using T=deckboy::experimental::musical::RouteTarget;
  if(!experimentalMusicalChladniEnabled()||deckboy::experimental::musical::multiRouteMode()||fx.bypassed||!std::isfinite(fx.amount)||fx.amount<=.0005f)return -1;
  switch(c.target){
    case T::ChladniGlow:return fx.kind==CueEffectKind::Chladni&&chladniStyle(fx)==0&&!fx.lfo[3].on&&!fx.lfo[5].on&&std::isfinite(fx.paramD)&&fx.paramD>=0&&fx.paramD<=1 ? 3:-1;
    case T::VignetteAmount:if(fx.kind!=CueEffectKind::Vignette) return -1;break;
    case T::RippleAmount:if(fx.kind!=CueEffectKind::Ripple) return -1;break;
    case T::SolariseAmount:if(fx.kind!=CueEffectKind::Solarise) return -1;break;
    default:return -1;
  }
  return !fx.lfo[4].on&&fx.amount<=1?4:-1;
}
// Audited continuous visible controls only. Bit indexes are existing LFO
// slots A-D, amount, E-F. Discrete/structural/strobe/history/kernel-size
// controls are not exposed merely because a numeric slider exists.
inline unsigned musicalContinuousSlots(const CueEffect& fx) noexcept {
  switch(fx.kind){
    case CueEffectKind::Invert:case CueEffectKind::Solarise:case CueEffectKind::Threshold:
    case CueEffectKind::Vignette:return 0x13; // A B amount
    case CueEffectKind::Posterise:return 0x11; // A band curve, amount (not channel skew)
    case CueEffectKind::ChannelOffset:return 0x12; // green split + amount, not angle
    case CueEffectKind::PolarWarp:return 0x13;
    case CueEffectKind::LumaDisplace:return 0x13;
    case CueEffectKind::Ripple:return 0x11; // frequency + amount, not speed
    case CueEffectKind::Kaleidoscope:return 0x10; // not wedge count or angle
    case CueEffectKind::Levels:return 0x1f;
    case CueEffectKind::Curves:return 0x1d; // channel choice excluded
    case CueEffectKind::Colour:return 0x1a; // tint, wash out; not cyclic hues
    case CueEffectKind::ColourReplace:return 0x1a; // range, softness; not from/to hues
    case CueEffectKind::Glow:return 0x11; // reach + amount, not size
    case CueEffectKind::Edges:return 0x13;
    case CueEffectKind::LumaKey:return 0x17;
    case CueEffectKind::Chladni:return chladniStyle(fx)==0&&!fx.lfo[5].on?0x1f:0;
    default:return 0;
  }
}
inline float musicalSlotBase(const CueEffect& fx,unsigned slot) noexcept {
  if(slot==4)return fx.amount;
  return slot<7?cueEffectParam(fx,static_cast<int>(slot<4?slot:slot-1)):0;
}
inline bool musicalSlotEligible(const CueEffect& fx,unsigned slot) noexcept {
  if(slot>=7||!(musicalContinuousSlots(fx)&(1u<<slot))||fx.bypassed||
     !std::isfinite(fx.amount)||fx.amount<=.0005f||fx.lfo[slot].on)return false;
  if(slot!=4){const int which=static_cast<int>(slot<4?slot:slot-1);
    if(!cueEffectParamLabelFor(fx,which)||cueEffectParamIsTurn(fx.kind,which)||
       cueEffectParamIsHue(fx.kind,which)||cueEffectColourSlot(fx.kind)==which)return false;}
  const float base=musicalSlotBase(fx,slot);return std::isfinite(base)&&base>=0&&base<=1;
}
inline bool uniqueMusicalToken(const std::vector<CueEffect>& stack,std::uint64_t token) noexcept {
  if(!token)return false;
  unsigned n=0;for(const auto& fx:stack)if(fx.musicalRouteToken==token)++n;return n==1;
}
inline void clearMusicalEffectTokens(std::vector<CueEffect>& stack) noexcept {for(auto& fx:stack)fx.musicalRouteToken=0;}
// Explicit owner binding. Never binds by mutable index alone: assign token
// to the actual effect, then use cue UUID, token, kind and normalized slot.
inline bool bindMusicalRoute(std::string cueUuid,std::vector<CueEffect>& stack,std::size_t index,unsigned slot,
                            deckboy::experimental::musical::RouteConfig c){
  namespace music=deckboy::experimental::musical;
  if(index>=stack.size()||!musicalSlotEligible(stack[index],slot))return false;
  auto& fx=stack[index];if(!fx.musicalRouteToken)fx.musicalRouteToken=music::nextEffectRouteToken();
  if(!uniqueMusicalToken(stack,fx.musicalRouteToken))return false;
  return music::multiRouteHub().bind({std::move(cueUuid),fx.musicalRouteToken,static_cast<unsigned>(fx.kind),slot},c);
}
inline bool musicalRouteMatches(const deckboy::experimental::musical::MultiRouteEntry& entry,
                                std::string_view cueUuid,const CueEffect& fx,const std::vector<CueEffect>& stack) noexcept {
  return !cueUuid.empty()&&entry.key.cueUuid==cueUuid&&entry.key.effectToken==fx.musicalRouteToken&&
    entry.key.effectKind==static_cast<unsigned>(fx.kind)&&uniqueMusicalToken(stack,fx.musicalRouteToken)&&musicalSlotEligible(fx,entry.key.slot);
}
struct MusicalBaseLive {std::uint64_t effectToken;unsigned slot;float base,live;deckboy::experimental::musical::RouteConfig config;};
// Fixed-capacity display readout; no demand, no effect mutation.
inline unsigned musicalRouteReadout(std::string_view cueUuid,const std::vector<CueEffect>& stack,
  std::array<MusicalBaseLive,deckboy::experimental::musical::maxMultiRoutes>& out) noexcept {
  namespace music=deckboy::experimental::musical;if(!experimentalMusicalChladniEnabled()||!music::multiRouteMode())return 0;
  const auto defs=music::multiRouteHub().snapshot();unsigned n=0;
  for(unsigned i=0;i<defs->count;++i)for(const auto& fx:stack)if(musicalRouteMatches(defs->entries[i],cueUuid,fx,stack)){
    const auto& e=defs->entries[i];const float base=musicalSlotBase(fx,e.key.slot);
    out[n++]={e.key.effectToken,e.key.slot,base,music::routeValue(base,music::multiRouteHub().value(*defs,i),e.config),e.config};
  }return n;
}
inline bool experimentalMusicalChladniEligible(const CueEffect& fx) noexcept {
  return experimentalMusicalSlot(fx,deckboy::experimental::musical::routeConfig())>=0;
}
inline std::optional<std::array<float,2>> experimentalMusicalBaseLive(const std::vector<CueEffect>& stack) noexcept {
  namespace music=deckboy::experimental::musical;const auto c=music::routeConfig();
  for(const auto& fx:stack){
    const int slot=experimentalMusicalSlot(fx,c);
    if(slot<0)continue;
    const float base=slot==3?fx.paramD:fx.amount;
    return std::array<float,2>{base,music::routeValue(base,music::routePreview(),c)};
  }
  return std::nullopt;
}
#endif
inline bool cueEffectStackHasLfo(const std::vector<CueEffect>& stack,
                                 bool liveMusical = false,std::string_view cueUuid={}) {
  (void)liveMusical;(void)cueUuid;
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
  const auto multi=liveMusical&&experimentalMusicalChladniEnabled()&&deckboy::experimental::musical::multiRouteMode()&&!cueUuid.empty()?deckboy::experimental::musical::multiRouteHub().snapshot():nullptr;
#endif
  for (const CueEffect& fx : stack) {
#if !defined(DECKBOY_EXPERIMENTAL_PICKUP_TUBE)
    if(fx.kind==CueEffectKind::PickupTube)continue;
#endif
#if !defined(DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL)
    if(fx.kind==CueEffectKind::TapePhysical)continue;
#endif
    if (fx.bypassed) continue;
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
    if (liveMusical && experimentalMusicalChladniEligible(fx)) return true;
    if(multi)for(unsigned i=0;i<multi->count;++i)if(musicalRouteMatches(multi->entries[i],cueUuid,fx,stack))return true;
#endif
    if (fx.kind == CueEffectKind::FlowMosh && flowMoshOperatorActive(fx.flowMoshOperator.mode) &&
        (fx.flowMoshOperator.strengthLfo.on || fx.flowMoshOperator.shapeLfo.on)) return true;
    for (const ParamLfo& lfo : fx.lfo) {
      if (lfo.on) return true;
    }
  }
  return false;
}

// The stack as it stands THIS FRAME, with every armed LFO evaluated.
//
// Done here rather than inside the effects because the stack is a pure function
// of its inputs and must stay one: it is dumped headlessly, benched, run twice,
// and applied by both the output and the preview. An effect that read a clock
// itself could not be any of those things. So the caller asks for a modulated
// copy and everything downstream is unchanged.
//
// Returns false when nothing is modulated, so the ordinary case does not pay
// for a copy of the stack every frame.
inline bool modulateCueEffectStack(const std::vector<CueEffect>& stack,
                                   double seconds, double beats01,
                                   std::vector<CueEffect>& out,
                                   double audio01 = 0.0, bool liveMusical = false,std::string_view cueUuid={}) {
  if (!cueEffectStackHasLfo(stack, liveMusical,cueUuid)) {
    return false;
  }
  out = stack;
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
  const auto multi=liveMusical&&experimentalMusicalChladniEnabled()&&deckboy::experimental::musical::multiRouteMode()&&!cueUuid.empty()?deckboy::experimental::musical::multiRouteHub().snapshot():nullptr;
#endif
  for (CueEffect& fx : out) {
    if (fx.bypassed) continue;
    if (fx.kind == CueEffectKind::FlowMosh && flowMoshOperatorActive(fx.flowMoshOperator.mode)) {
      auto& op = fx.flowMoshOperator;
      op.strength = lfoApply(op.strengthLfo, op.strength, seconds, beats01, audio01);
      op.shape = lfoApply(op.shapeLfo, op.shape, seconds, beats01, audio01);
    }
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
    const auto musicalRoute=deckboy::experimental::musical::routeConfig();
    const int musicalSlot=liveMusical?experimentalMusicalSlot(fx,musicalRoute):-1;
#endif
    // In LFO order: A-D, the amount, then E and F.
    float* slots[7] = {&fx.paramA, &fx.paramB, &fx.paramC, &fx.paramD, &fx.amount, &fx.paramE, &fx.paramF};
    for (int i = 0; i < 7; ++i) {
      *slots[i] = i < 4 && cueEffectParamIsTurn(fx.kind, i)
        ? lfoApplyTurn(fx.lfo[i], *slots[i], seconds, beats01, audio01)
        : lfoApply(fx.lfo[i], *slots[i], seconds, beats01, audio01);
    }
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
    bool pilotOverridden=false;
    if(multi){
      namespace music=deckboy::experimental::musical;
      for(unsigned i=0;i<multi->count;++i){const auto& e=multi->entries[i];
        // The original stack is used for uniqueness; never trust an index
        // after reorder or a copied duplicate.
        if(!musicalRouteMatches(e,cueUuid,stack[static_cast<std::size_t>(&fx-out.data())],stack))continue;
        *slots[e.key.slot]=music::routeValue(*slots[e.key.slot],music::multiRouteHub().request(*multi,i),e.config);
        if(static_cast<int>(e.key.slot)==musicalSlot)pilotOverridden=true;
      }
    }
    if(musicalSlot>=0&&!pilotOverridden){
      namespace music=deckboy::experimental::musical;
      *slots[musicalSlot]=music::routeValue(*slots[musicalSlot],music::requestRoute(musicalRoute),musicalRoute);
    }
#endif
  }
  return true;
}

// Does this chain contain an effect that DRAWS with the deck's audio? The
// caller only fetches the audio trace when this is true -- same rule as the
// audio chain's picture reading in the other direction, so a cue that is not
// using the loop pays nothing for it.
inline bool cueEffectStackDrawsWithAudio(const std::vector<CueEffect>& stack) {
  for (const CueEffect& fx : stack) {
    if (fx.bypassed || fx.kind != CueEffectKind::Audioprint) {
      continue;
    }
    if (fx.amount > 0.0005f || fx.lfo[4].on) {
      return true;
    }
  }
  return false;
}

inline bool cueEffectStackRequiresGpu(const std::vector<CueEffect>& stack) {
  for (const auto& fx : stack)
    if (fx.kind == CueEffectKind::FlowMosh && fx.flowMoshOperator.mode != FlowMoshOperatorMode::Rack &&
        !fx.bypassed && (fx.amount > 0.0005f || fx.lfo[4].on)) return true;
  return false;
}

#if defined(DECKBOY_EXPERIMENTAL_PICKUP_TUBE)
inline void prunePickupTubeSlots(std::vector<std::vector<std::uint8_t>>& slots,const std::vector<CueEffect>* stack){for(std::size_t i=0;i<slots.size();++i)if(pickup::owns(slots[i])&&(!stack||i>=stack->size()||(*stack)[i].kind!=CueEffectKind::PickupTube||(*stack)[i].bypassed||(!((*stack)[i].amount>.0005f)&&!(*stack)[i].lfo[4].on)))pickup::release(&slots[i]);}
#endif
inline bool cueEffectStackActive(const std::vector<CueEffect>& stack) {
  for (const CueEffect& fx : stack) {
#if !defined(DECKBOY_EXPERIMENTAL_PICKUP_TUBE)
    if(fx.kind==CueEffectKind::PickupTube)continue;
#endif
#if !defined(DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL)
    if(fx.kind==CueEffectKind::TapePhysical)continue;
#endif
    if (fx.kind == CueEffectKind::None || fx.bypassed) {
      continue;
    }
    // AN AMOUNT AT ZERO WITH AN LFO ON IT IS NOT OFF. Index 4 is the amount's
    // oscillator, and it can lift the effect in from nothing -- which is the
    // obvious way to set up "appears with the beat" or "appears with the
    // sound". Counting only the resting amount meant such an effect never ran
    // at all: the compositor skipped the stack, and the decoder was told no
    // CPU frames were needed, so there was no picture for it to act on.
    if (fx.amount > 0.0005f || fx.lfo[4].on) {
      return true;
    }
  }
  return false;
}

}  // namespace deckboy::effects

#endif  // DECKBOY_CORE_CUE_EFFECTS_HPP
