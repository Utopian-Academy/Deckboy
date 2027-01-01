// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// media_engine.hpp — Core playback engine for all cue types.
//
// MediaEngine is the heart of Deckboy. It manages:
//   - Video decode:    in-process libav (d3d11va zero-copy or CPU frames);
//                      ffmpeg subprocess pipe as fallback (live streams,
//                      rotated files, --no-inproc-decode)
//   - Audio decode:    in-process libav → s16/48k stereo → SDL stream;
//                      ffmpeg subprocess fallback as above
//   - Still images:    decodes a single frame via ffmpeg, holds on screen
//   - Pattern cues:    generates procedural test patterns (CPU-rendered)
//   - Browser cues:    receives frames from the browser backend (CEF/WebKit)
//   - Source capture:  receives frames from capture backend (camera/window)
//   - Transitions:     crossfade/dip-to-black between outgoing and incoming cues
//   - Transport:       play, pause, stop, seek, speed control, pause points
//   - Fade in/out:     per-cue visual and audio fading at start/end
//
// Threading model:
//   - Video decode thread: reads raw frames from ffmpeg stdout via readExact()
//     and pushes them into frameQueue_ (protected by frameMutex_)
//   - Audio decode thread: reads PCM from ffmpeg stdout via readSome() and
//     queues to SDL audio device
//   - Image thread:  decodes a single still frame asynchronously
//   - Main thread:   calls update() to pop frames from queue, render() to blit
//
// One MediaEngine instance exists per deck (created in main.cpp).
// The activeCue_ pointer is non-owning — it points into the Deck::cues vector.
//
// Implementation: media_engine.cpp
// ============================================================================

#pragma once

#include "core/sdl_compat.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "core/cadence_correction.hpp"
#include "core/constants.hpp"
#include "core/dj_mix.hpp"
#include "core/loop_seam_commit.hpp"
#include "platform/audio_plugin.hpp"     // AudioPluginInstance (plugin chain slots)
#include "platform/capture_backend.hpp"  // SourceCapturePlan (window/camera capture)
#include "platform/decklink.hpp"
#include "platform/ndi_input.hpp"
#include "platform/spout_input.hpp"
#if defined(DECKBOY_HAS_SYPHON_INPUT)
#include "platform/syphon_input.hpp"
#endif
#include "core/row_workers.hpp"
#include "core/subprocess.hpp"
#include "core/code_source.hpp"
#include "core/types.hpp"
#include "engine/scratch_deck.hpp"
#include "engine/isf.hpp"

namespace deckboy::gpu { struct TransitionPlan; struct SourcePlan; }
#if DECKBOY_INPROC_DECODE
#include "engine/libav_decoder.hpp"
#endif

// Compute the outgoing cue's fade gain at the moment a transition begins.
// When transport is paused/stopped (e.g. TAKE from standby), returns 1.0
// so the outgoing frame is fully visible during the transition — prevents
// an ugly flash to black when crossfading from a paused cue.
inline float transitionSourceGainForLoadCue(const Cue* activeCue, TransportState state, double fadeGainAtPosition) {
  if (activeCue && state == TransportState::Playing) {
    return static_cast<float>(std::clamp(fadeGainAtPosition, 0.0, 1.0));
  }
  return 1.0f;
}

// ============================================================================
// MediaEngine — Playback engine for a single deck.
//
// Lifecycle:
//   1. Construct with an SDL renderer and audio device
//   2. loadCue() to start playing a cue (with optional transition)
//   3. update() each frame to advance the decode pipeline
//   4. render() to blit the current frame to the output
//   5. Destructor stops all decode threads and frees textures
// ============================================================================
#if defined(__linux__) && DECKBOY_INPROC_DECODE
namespace deckboy::engine {
class DrmPrimeImporter;
// Defined beside the importer (media_engine.cpp), so this header -- and every
// file that includes it -- never needs the importer's full definition.
struct DrmPrimeImporterDeleter { void operator()(DrmPrimeImporter* importer) const; };
}
#endif

// One rendered line of speech, shared between the engine and the process-wide
// cache. A worker thread fills `samples` and then sets `ready`; nothing
// touches `samples` before that.
struct VoiceRender {
  std::atomic<bool> ready{false};
  std::vector<float> samples;   // mono, kAudioRate, peak normalised to 1
  std::vector<float> tract;     // the tract's shape, 60 a second (voice::Spoken::tract)
  int tractSections = 0;
};

class MediaEngine {
 public:
  void setForcePixelFrames(bool on) { forcePixelFrames_ = on; }
  // The visual tracker reads the picture too, for as long as it is armed. Its
  // own flag, so letting go of it leaves VJ mode's answer alone.
  void setTrackerPixelFrames(bool on) { trackerPixelFrames_ = on; }
  // EFFECTS CAN RUN ON THE GPU, FROM THE DECODED PICTURE: the app says so per
  // playlist when every live output runs GPU effects from NV12. Then a cue
  // whose every effect has a GPU version no longer asks for RGBA: its decode
  // stays NV12 -- zero-copy on Windows -- and the effects take that picture
  // as it is. Without this a 4K frame came back from the card and was
  // converted on one core, ~30 ms a frame (measured 2026-11-12). Decided per
  // CUE, from its own stack, so a cue is opened right at its TAKE.
  void setEffectsOnGpu(bool on);
  // An HDR output is open: an HDR clip decoded on the CPU carries its
  // linear-light copy (DecodedFrame::hdrLinear) for it. Told every tick.
  void setHdrLinearWanted(bool on);
  // And no other kind is.
  void setEveryOutputHdr(bool on) { everyOutputHdr_ = on; }
  // The fastest rate any output shows this at; 0 when it is not known. Told
  // every tick, before update().
  void setShownRate(double hz) { shownRateHz_ = hz; }
  bool effectsOnGpu() const { return effectsOnGpu_; }
  // Generated sources that can be made on the card (patternMadeOnGpu) are,
  // when every live output can draw them (the app asks each tick, as for the
  // effects): rebuildPatternFrame then makes a small picture for the desk and
  // a plan the outputs draw at full size (DecodedFrame::gpuSource).
  void setSourcesOnGpu(bool on, bool sourceFxAllowed = false) {
    if (sourcesOnGpu_ && !on) isfClock_.reset();
    sourcesOnGpu_ = on;
    sourceFxAllowed_ = on && sourceFxAllowed;
  }
  bool sourcesOnGpu() const { return sourcesOnGpu_; }
  static bool patternMadeOnGpu(const std::string& patternPath);
  // The same for one cue, which also knows its settings: a Swirl is made on
  // the card in its Echo mode only (the other modes stay on the CPU).
  static bool cueMadeOnGpu(const Cue& cue);
  // SDR/D3D11 generated Lumia followed by stateless Ripple/Glow.
  static bool cueGpuSourceFxEligible(const Cue& cue);
  // One frame's small inputs for runGpuSource, from the code the CPU builder
  // runs, for a picture `width` x `height`. False for a source with no GPU
  // version.
  static bool planGpuSource(const Cue& cue, double animTime, int width, int height,
                            deckboy::gpu::SourcePlan& plan, deckboy::isf::FrameClock* isfClock = nullptr, bool liquidIntegratedPhase = false, const deckboy::liquid::Settings* liveLiquid = nullptr);
  // A Neon Drift cue's own files (its picture, logo and models) start loading
  // in the background the first time they are drawn; this waits, up to
  // timeoutMs, until every one has loaded or failed (a dump and a test, which
  // must not draw the moment before they arrive). True when all are in.
  static bool awaitNeonDriftAssets(const Cue& cue, int timeoutMs);
  // Neon Drift's CPU picture lowers its raster while frames come slowly (a
  // processor with no usable card). Off for reference dumps, which must draw
  // at the detail's own raster.
  static void setNeonDriftAdaptive(bool on);
  // The desk's small picture of a source made on the card, at frame's size
  // (set by the caller), traced on the CPU at a quarter of the rays.
  static void buildGpuSourceDeskPicture(DecodedFrame& frame, const Cue& cue, double animTime);
  // The desk's copy an output drew on the card and read back (any thread).
  // While one is recent, rebuildPatternFrame shows it instead of tracing a
  // picture on the CPU.
  void offerGpuSourceDesk(const std::vector<std::uint8_t>& rgba, int w, int h, std::uint64_t moment);
  // Callback to tap decoded audio samples (for waveform display / VU meter).
  using AudioTapCallback = std::function<void(const std::vector<std::int16_t>&)>;
  // Optional resolver to transform cue paths before decode (e.g. relative→absolute).
  using CuePathResolver = std::function<std::string(const Cue&)>;
  // Optional provider of the D3D11 device to decode onto (the program output
  // renderer's), queried at decode start. Engines without one (preview, PiP)
  // decode in-process to CPU frames; with one, NV12 video stays GPU-resident
  // end-to-end (zero-copy). Only meaningful when DECKBOY_INPROC_DECODE.
  using DecodeDeviceProvider = std::function<void*()>;
  // Optional provider of the CURRENT program-output mode: raster in pixels
  // and refresh rate in Hz. Patterns build at this size every rebuild (so
  // they stay pixel-mapped to the selected display even when it changes
  // mid-show) and animate at this refresh rate (unless the project's
  // explicit refresh override supplies it instead — the app decides).
  // Zeroes / no provider fall back to the engine's own renderer size and
  // 60 Hz.
  struct OutputModeHint {
    int width = 0;
    int height = 0;
    double refreshHz = 0.0;
  };
  using OutputSizeProvider = std::function<OutputModeHint()>;

  explicit MediaEngine(SDL_Renderer* outputRenderer,
                       SDL_AudioStream* audioStream,
                       AudioTapCallback audioTap = {},
                       CuePathResolver cuePathResolver = {},
                       DecodeDeviceProvider decodeDeviceProvider = {},
                       OutputSizeProvider outputSizeProvider = {})
    : outputRenderer_(outputRenderer),
      audioStream_(audioStream),
      audioTap_(std::move(audioTap)),
      cuePathResolver_(std::move(cuePathResolver)),
      decodeDeviceProvider_(std::move(decodeDeviceProvider)),
      outputSizeProvider_(std::move(outputSizeProvider)) {
    // Gaps in the sound are counted on the device's pull (onAudioStreamGet),
    // for the stream given here as for one handed over by setAudioDevice.
    if (audioStream_) SDL_SetAudioStreamGetCallback(audioStream_, &MediaEngine::onAudioStreamGet, this);
  }

  ~MediaEngine();  // calls stopAll() to clean up threads and processes
  // Let decoded frames be shown straight from the decoder's buffers where the
  // platform allows (today: Linux V4L2 decoders into an OpenGL ES renderer).
  // Mini turns it on; the desk composites differently and does not.
  void setZeroCopyImport(bool on) { zeroCopyImport_ = on; }

  MediaEngine(const MediaEngine&) = delete;
  MediaEngine& operator=(const MediaEngine&) = delete;

  // ── The two ends of the picture/sound loop ──
  // The FINISHED picture (after its effects), from the output compositor.
  // RGBA, any size; sampled on a coarse grid. Main thread.
  void publishPostEffectStats(const std::uint8_t* rgba, int width, int height);
  // This deck's sound after its effects, 0-1, meter-smoothed. Any thread.
  // The recent played audio in time order, oldest first, mono, decimated.
  // Returns how many samples were written; zero while nothing has played.
  std::size_t copyRecentProgramAudio(std::vector<float>& out) const;

  // Publish what the PICTURE follows: the waveform audioprint draws with and
  // the level an Audio LFO rides. Called with the finished stereo by every
  // producer -- decoded audio AND generated audio -- because a generator that
  // skips it leaves both halves of the loop dead on that cue kind.
  void noteProgrammeAudio(const std::int16_t* stereo, std::size_t frames);

  double programAudioLevel01() const {
    return static_cast<double>(programLevel_.load(std::memory_order_relaxed));
  }

  // -- Transport controls (called from app_cue_transport.ipp) -----------------
  void stopAll();                         // kill all decode, clear everything
  void loadCue(const Cue* cue, bool autoplay,  // load a cue for playback
               double transitionSeconds = 0.0,
               TransitionStyle transitionStyle = TransitionStyle::Cut,
               bool suppressFadeIn = false);
  // Start the NEXT loadCue this far past the cue's in point (file seconds),
  // once: a beat-aligned take (DJ decks, app_dj_tempo.ipp) starts a track on
  // its beat rather than at its in point. Ignored by every cue that is not
  // decoded from a file, and cleared by that loadCue either way.
  void setNextStartOffset(double fileSeconds) { nextStartOffset_ = std::max(0.0, fileSeconds); }
  double lastCloseMs() const { return lastCloseMs_; }   // what the last loadCue spent stopping the clip before
  // Re-read runtime params (speed, in/out, pause points) and restart decode.
  // Pass the app's current cue so the engine's owned snapshot is refreshed
  // first — the engine never keeps pointers into Deck::cues (see below).
  void refreshActiveCueRuntime(const Cue* updatedCue = nullptr);
  // Pro Player preview edits belong to the next take, not this snapshot.
  bool setPlayerSpeed(double speed, bool tape);
  double playerSpeed() const { return playerSpeed_ > 0 ? playerSpeed_ : playbackSpeed_; }
  bool playerTapeMode() const { return playerTapeMode_; }
  void stagePreviewEdits() { previewEditsStaged_ = true; }
  void setPlayerFade(bool fadeOut, double seconds) {
    if (!activeCueSnapshot_) return;
    (fadeOut ? activeCueSnapshot_->fadeOutSeconds : activeCueSnapshot_->fadeInSeconds) = seconds;
    syncAudioFadeParams();
  }
  // Replace the owned active-cue snapshot with fresh content (no decode
  // restart). Called by the app after any edit that may touch the active cue
  // so live-editable fields (fade in/out, etc.) stay current. No-op when
  // nothing is loaded.
  void syncActiveCueSnapshot(const Cue& cue);
  // A look edit on the cue ON AIR (an effect, a grade, a key) that may change
  // whether it needs CPU pixels. Takes the new look WITHOUT reopening the
  // decoder when the running decode can serve it, converting frames on the
  // decode thread until the next take picks the right format up front.
  // Returns false when only a restart will do (datamosh, a non-file cue);
  // the caller then falls back to refreshActiveCueRuntime.
  bool adoptLookWithoutRestart(const Cue& cue);
  // A last step on a CPU frame's pixels before they are uploaded. Mini and
  // Pocket run the cue's effect stack here (the desk runs it in its output
  // compositor instead). The pixels are a copy; the frame stays as decoded.
  // The hook may make the picture smaller (width and height are in/out): the
  // smaller picture is what is uploaded, and draws in the same place, so
  // effects can run at the size the picture is drawn (as the desk's
  // layerFxShrinkFor does).
  using PixelHook = std::function<void(std::vector<std::uint8_t>& rgba, int& width, int& height, std::uint64_t frameIndex)>;
  void setPixelHook(PixelHook hook) { pixelHook_ = std::move(hook); }
  // Runs the hook again on the frame on screen: an effect that moves on a
  // still, or a frame between a video's frames. Skipped when a frame was
  // uploaded within the last few milliseconds.
  void refreshPixelHook();
  // A frame made elsewhere, look and all (Pocket builds animated generators
  // on a worker thread): shown as it is, without the pixel hook. Swaps
  // buffers, so `frame` comes back holding the previous one for reuse.
  void showBuiltFrame(DecodedFrame& frame);
  // A PLAYER THAT BUILDS ITS ANIMATED PATTERNS ITSELF (Mini, on a worker:
  // mini_main.cpp serviceAnimatedPattern) does not want the engine to build
  // one on the take as well. That build ran on the caller's thread, and for
  // Neon Drift on a Pi 3 it held the loop, the picture and the remote about
  // 0.7 s on every take, every five seconds under --loop. With this on, a
  // take of such a pattern shows the outgoing picture (or black, on the
  // first take) until the player's first frame replaces it.
  void setAnimatedPatternTakesHeld(bool on) { animatedPatternTakesHeld_ = on; }
  // The patterns such a player builds: animated, and not a drawing (whose
  // clock and change detection live in rebuildPatternFrame).
  static bool patternBuiltOnWorker(const Cue& cue);
  // Sound from outside the engine for the cue on air (Pocket: the phone's
  // microphone under a camera cue): interleaved stereo 16-bit at
  // audioRate(), through the same level, fades, effects, limiter, meters and
  // devices as decoded sound. One caller thread; never while the cue's own
  // decode is running (the desk does not call it).
  void queueExternalAudio(std::vector<std::int16_t>& stereo);
  // A texture to draw in place of the uploaded frame: the frame with its
  // look already applied on the GPU (Pocket: runGpuEffects). Owned by the
  // caller and kept valid until replaced; null draws the frame as uploaded.
  // Portal, Shatter, Clouds and Ghastly, made by whoever can (Pocket: the
  // desk's GPU kernel, runGpuTransition): given the outgoing picture as a
  // texture, returns the outgoing LAYER (its alpha open where the incoming
  // shows), drawn with the outgoing cue's geometry. Null: a crossfade.
  using TransitionLayerHook = std::function<SDL_Texture*(SDL_Texture* outgoing, int width, int height, TransitionStyle style,
                                                         double progress, double elapsedSeconds, std::uint64_t seed)>;
  void setTransitionLayerHook(TransitionLayerHook hook) { transitionLayerHook_ = std::move(hook); }
  void setLookTexture(SDL_Texture* texture, int width, int height) {
    lookTexture_ = texture;
    lookWidth_ = width;
    lookHeight_ = height;
  }
  // Whether a cue's look needs RGBA frames rather than the NV12 fast path.
  bool cueDecodesAsRgba(const Cue& cue) const;

  // The operator moved an in/out point on a cue that is ON AIR.
  //
  // Cheap and idempotent: it compares against the trim the engine is actually
  // running on and returns immediately when nothing moved, so it is safe to
  // call from the per-tick snapshot sync.
  void applyActiveCueTrimEdit(const Cue& cue);
  void play();                            // resume playback
  // Hot-swap the SDL output device (the engine never owns it) without
  // disturbing the loaded cue, decode, or transport — used when the operator
  // changes the deck's audio output while a cue is playing. `channels`, when
  // given, is what the new stream was opened with, installed in the same lock
  // so no block is written to the new stream at the old width.
  void setAudioDevice(SDL_AudioStream* stream, int channels = 0);

  // Redirect finished audio somewhere other than SDL. Set by the app when an
  // ASIO device is armed; cleared to fall back to SDL. Deliberately a
  // std::function of plain interleaved s16 so the engine keeps knowing nothing
  // about ASIO, Windows, or COM.
  //
  //   write   accepts FRAMES, returns how many it took. A short return is
  //           backpressure, not an error -- the caller retries.
  //   queued  frames still to play, so the decode threads can pace themselves
  //           exactly as they do against SDL's queue.
  //   clear   drop what is queued, now -- SDL_ClearAudioStream's job.
  //   pause   hold it out of the output without losing its place -- what
  //           pausing an SDL stream does. Backpressure is what stops the
  //           decoder when a cue pauses, so a sink that drained regardless
  //           kept a paused cue sounding.
  struct ExternalAudioSink {
    std::function<std::size_t(const std::int16_t*, std::size_t)> write;
    std::function<std::size_t()> queued;
    std::function<void()> clear;
    std::function<void(bool)> pause;
    std::function<void(double)> ratio;   // a tape speed (setTapeSpeed); may be empty
    int channels = 0;
  };
  void setExternalAudioSink(ExternalAudioSink sink);
  // Give the output device back before the owner destroys it. Stops decode
  // (which joins the audio thread) and forgets the stream, so nothing in the
  // engine — including the destructor's own stopAll() — can touch a stream
  // that is about to be, or has already been, freed. Every owner must call
  // this before SDL_DestroyAudioStream.
  void detachAudioDevice();
  void pause();                           // pause playback (hold current frame)
  void toggle();                          // play ↔ pause toggle
  // Stop playback and rerack to the start. clearVisual=true additionally
  // darkens the deck (visual cleared, decode pipes released) — the operator-
  // facing STOP verb; RERACK uses seek(0)+pause to hold the first frame.
  void stop(bool clearVisual = false);
  void clear();                           // stop + release the active cue + black output
  void seek(double seconds, bool clearVisualFrame = false); // jump to time position
  void setVolume(float value);            // set playback volume (0.0–1.0)
  // TAPE SPEED, a fade cue's SPEED: 0.25x to 4x with the pitch following, as a
  // tape machine does. Main thread. Back to 1x for every new cue.
  void setTapeSpeed(double speed);
  double tapeSpeed() const { return userTapeSpeed_; }

  // ── ON THE PLATTER (media_engine_vinyl.ipp) ───────────────────────────────
  // The live cue under a hand: grabbed, moved either way, let go, nudged.
  // Main thread. setVinylClip gives the engine what the app made ready.
  enum class VinylReady { No, Loading, Yes, Failed };
  void setVinylClip(const deckboy::engine::ScratchDeck::Clip& clip);
  void clearVinylClip();
  VinylReady vinylReady() const;
  std::string vinylProblem() const;
  bool vinylGrab();
  void vinylMove(double seconds, double interval);   // seconds of clip; the time since the last move
  void vinylRelease();
  void vinylNudge(double turns);
  bool vinylEngaged() const { return vinylEngaged_; }
  // A control record leads this deck, or (null) its own motor does. With one,
  // the cue goes onto the platter by itself as soon as it can. Every frame.
  void vinylFollow(const std::shared_ptr<deckboy::vinyl::Platter::Lead>& lead);
  // The file the live cue's picture and sound are read from: its reversed or
  // bounced copy when that is what plays, else `resolved`, the cue's own.
  std::string vinylFileFor(const Cue& cue, const std::string& resolved) const {
    const std::string copy = directionCopyFor(cue);
    return copy.empty() ? resolved : copy;
  }
  void vinylRange(double& in, double& out) const { in = cueInPointSeconds_; out = cueOutPointSeconds_; }
  bool vinylLoops() const;                           // is it going round at its end?
  bool vinylHeld() const;
  double vinylSpeed() const;                         // clip seconds a second, backwards below 0
  double vinylSlowestPictureMs() { return scratch_ ? scratch_->takeSlowestFetchMs() : 0.0; }
  // How many seconds of the file play in one second of the room: the cue's
  // speed (Cue::playbackSpeed) times the tape speed (with lock-to-screen's
  // trim). position() and duration() are FILE seconds; divide by this for
  // the time left that a person hears (the spoken countdown).
  double playbackRate() const { return playbackSpeed_ * tapeSpeed_; }
  // Room seconds from `filePosition` to the file second `fileEnd`. Every
  // "time left" a person reads or hears goes through this, so a cue at 2x
  // counts down at the speed of the clock on the wall.
  double roomSecondsLeft(double fileEnd, double filePosition) const {
    const double rate = playbackRate() > 0.0 ? playbackRate() : 1.0;
    return std::max(0.0, fileEnd - filePosition) / rate;
  }
  double roomSecondsLeft() const { return roomSecondsLeft(duration(), position()); }
  // LOCK TO THE SCREEN (Cue::lockToScreen): the speed trim in use, 1.0 when
  // the cue is not locked or the screen is not within reach; and how many
  // frames the scheduler has skipped (a missed refresh, or a clip faster than
  // the screen) or held (a clip slower than the screen) to stay on the clock.
  // Locked, only the missed refreshes are left.
  double screenLockTrim() const { return screenLockTrim_; }
  // Why it is or is not acting: off (the cue is not locked), waiting (for
  // a steady cadence at 1x), holding (while the sound card is caught up
  // with), locked, or out_of_reach (the screen is more than 0.2% off).
  const char* screenLockState() const {
    if (!activeCue_ || !activeCue_->lockToScreen) return "off";
    if (screenLockOutOfReach_) return "out_of_reach";
    if (!screenLockEngaged_) {
      return screenLockBaseValid_ && std::abs(screenLockBase_ - 1.0) > 0.002 ? "out_of_reach" : "waiting";
    }
    return std::abs(clockTrim_ - 1.0) > 0.0005 ? "holding" : "locked";
  }
  std::uint64_t cadenceSkips() const { return cadenceSkips_; }
  std::uint64_t cadenceHolds() const { return cadenceHolds_; }
  // Master (show-level) gain multiplied on top of the per-cue volume in the
  // audio thread. Synced from Project::masterVolume every app tick so the
  // header fader affects all decks no matter which path changed it.
  void setMasterGain(float value) { masterGain_.store(std::clamp(value, 0.0f, 2.0f)); }
  float masterGain() const { return masterGain_.load(std::memory_order_relaxed); }
  // THE DECK'S ISOLATOR EQ, for the DJ decks (core/dj_mix.hpp): bass, mid and
  // treble in dB, -40 being KILL. Published from the main thread every tick,
  // read by the audio thread at the end of the gain stage.
  void setDeckEq(float lowDb, float midDb, float highDb) {
    deckEqLowDb_.store(lowDb, std::memory_order_relaxed);
    deckEqMidDb_.store(midDb, std::memory_order_relaxed);
    deckEqHighDb_.store(highDb, std::memory_order_relaxed);
  }
  // What the audio thread is told, for checks to read back (band 0 bass,
  // 1 mid, 2 treble).
  float deckEqDb(int band) const {
    return (band == 0 ? deckEqLowDb_ : band == 1 ? deckEqMidDb_ : deckEqHighDb_).load(std::memory_order_relaxed);
  }
  // Chain A/V offset: all queued audio is held back this long before it
  // reaches the SDL stream (0–1000 ms). Synced from Project::audioDelayMs
  // per tick like the master gain; applied in the audio-thread tail.
  void setAudioDelayMs(int ms) { audioDelayMs_.store(std::clamp(ms, 0, 1000)); }
  // Channel count the deck's SDL stream was opened with (2/4/6/8). Must match
  // the open spec or every byte↔frame conversion in the engine goes wrong.
  // UP TO kMaxAudioOutputs (128) NOW, not 8. A Dante Virtual Soundcard or an ASIO interface
  // offers far more than eight, and the crosspoint matrix only means anything
  // if the device can be opened wide enough to reach them.
  void setAudioDeviceChannels(int channels) {
    audioDeviceChannels_.store(std::clamp(channels, 2, kMaxAudioMatrixOuts));
  }

  // ── THE AUDIO MATRIX, MIRRORED INTO ATOMICS ───────────────────────────
  //
  // The audio thread must never touch activeCue_ or any vector -- the same
  // rule the per-cue fades already follow. So the matrix is published here as
  // a flat array of atomic gains that the mixer reads relaxed, and the "is
  // there a matrix at all" question is one more atomic so the common case
  // (no matrix, use the pair) costs a single load.
  static constexpr int kMaxAudioMatrixOuts = kMaxAudioOutputs;
  static constexpr int kAudioMatrixSources = kMaxCueAudioSources;

  // Install the extra destinations. UNDER THE AUDIO LOCK, like the primary:
  // the audio thread holds it for a whole write, so once this returns it can
  // no longer be holding one of the streams being replaced, and the caller may
  // free them. Without the lock a reopen during playback could free a stream
  // the audio thread had just loaded.
  void setExtraAudioStreams(const std::vector<SDL_AudioStream*>& streams) {
    std::lock_guard<std::mutex> lock(audioStreamMutex_);
    for (int i = 0; i < kMaxExtraAudioOuts; ++i) {
      SDL_AudioStream* s = (i < static_cast<int>(streams.size())) ? streams[i] : nullptr;
      extraAudioStreams_[static_cast<std::size_t>(i)].store(s, std::memory_order_release);
      if (s && streamRatio() != 1.0) {
        SDL_SetAudioStreamFrequencyRatio(s, static_cast<float>(streamRatio()));
      }
    }
  }

  // ── THE PATCH: A PLAYLIST ROUTED BY NAME ─────────────────────────────
  //
  // Set by the app while this deck's playlist is in the patch, cleared when
  // it is not. Destination 0 is the main stream (or the ASIO sink), 1.. the
  // extras, each opened at its device's own channel count. Every named output
  // says which destination it is on and where, and whether this playlist has
  // a crosspoint into it. syncAudioFadeParams turns that and the cue's own
  // matrix into a gain per destination channel, so the audio thread still
  // reads nothing but atomics.
  static constexpr int kMaxAudioDestinations = 8;   // the main stream and seven extras
  struct PatchRouting {
    struct Output {
      std::string name;
      int dest = -1;          // -1: unreachable now (interface missing, or too few channels)
      int firstChannel = 0;   // 0-based, on that destination
      int width = 2;
      bool on = false;        // this playlist's crosspoint
      float gainDb = 0.0f;
      // Where its speakers stand, for a cue with object audio on: one point
      // per channel. Not placed, it is left out of the room.
      bool placed = false;
      std::array<float, 2> speakerX {0.0f, 0.0f};
      std::array<float, 2> speakerY {0.0f, 0.0f};
    };
    bool active = false;
    float roomWidthM = 10.0f;        // the room the speakers stand in (object audio)
    float roomDepthM = 10.0f;
    bool speakerDelays = true;       // each speaker held back by its extra distance
    std::vector<Output> outputs;
    std::vector<int> destChannels;   // what each destination was opened with
  };
  // Main thread. Takes the audio lock: the channel counts it installs must
  // change between two writes, never during one.
  void setPatchRouting(PatchRouting routing);
  // Main thread. The playing cue's place in the room, moved without a new
  // snapshot of the whole cue: a glide calls this every frame. Does nothing
  // out of the patch, where there is no room.
  void moveAudioObject(const Cue::AudioObject& object);
  bool patchRoutingActive() const {
    return patchRoutingActive_.load(std::memory_order_relaxed);
  }
  // One destination's gain from one side of the cue, in the patch. For tests
  // and the remote PATCH report: what the audio thread is actually using.
  float patchGain(int dest, int source, int channel) const;
  // TESTS ONLY (DECKBOY_PATCH_CAPTURE): every buffer the patch hands a
  // destination, appended to "<prefix>-dest<n>.raw" after "DBPC", its width
  // and its rate. A device's own feed cannot show this on a test machine: SDL
  // keeps a device at the width of whoever opened it first.
  void setPatchCapture(const std::string& prefix);

  // -- THE MONITOR --------------------------------------------------------
  //
  // Its own slot rather than one of the extras, because the extras are the
  // operator's own fan-out and every one of them is unconditional. The
  // monitor is the one destination that is switched, and it has to be
  // switchable without reopening a device: see the note at the top of the
  // patch that added this.
  //
  // Installed under the same rule as every other stream -- decoder threads
  // stopped -- but MUTED from the audio thread at any time, which is safe
  // because a bool is not a pointer.
  void setMonitorStream(SDL_AudioStream* stream) {
    monitorStream_.store(stream, std::memory_order_release);
    if (stream && streamRatio() != 1.0) {
      SDL_SetAudioStreamFrequencyRatio(stream, static_cast<float>(streamRatio()));
    }
  }
  void setMonitorMuted(bool muted) {
    monitorMuted_.store(muted, std::memory_order_relaxed);
  }
  // Whether this deck reaches its OWN device -- the room. A deck feeding a
  // second screen can be taken out of the PA without being taken off the
  // monitor, which is the whole point of having the two separately.
  void setMainDeviceMuted(bool muted) {
    mainDeviceMuted_.store(muted, std::memory_order_relaxed);
  }
  bool mainDeviceMuted() const {
    return mainDeviceMuted_.load(std::memory_order_relaxed);
  }
  bool monitorMuted() const {
    return monitorMuted_.load(std::memory_order_relaxed);
  }
  bool hasMonitorStream() const {
    return monitorStream_.load(std::memory_order_relaxed) != nullptr;
  }

  void setAudioMatrix(const std::vector<AudioCrosspoint>& points) {
    for (auto& g : audioMatrixGain_) {
      g.store(0.0f, std::memory_order_relaxed);
    }
    int live = 0;
    for (const AudioCrosspoint& p : points) {
      if (p.source < 0 || p.source >= kAudioMatrixSources ||
          p.dest < 0 || p.dest >= kMaxAudioMatrixOuts) {
        continue;
      }
      if (!p.output.empty()) {
        continue;   // by name: only a playlist in the patch can reach it (publishPatchGains)
      }
      const float gain = p.gain < 0.0f ? 0.0f : (p.gain > 4.0f ? 4.0f : p.gain);
      audioMatrixGain_[static_cast<std::size_t>(p.source) * kMaxAudioMatrixOuts +
                       static_cast<std::size_t>(p.dest)]
        .store(gain, std::memory_order_relaxed);
      if (gain > 0.0f) {
        ++live;
      }
    }
    // PUBLISHED LAST, with release, so the audio thread cannot see "a matrix
    // is active" before it can see the gains that make it up.
    audioMatrixActive_.store(live > 0, std::memory_order_release);
  }

  // ONE CROSSPOINT SUM, pulled out so it can be tested.
  //
  // Two sources landing on one output is the POINT of a matrix -- a mono
  // fold-down is L and R onto the same channel -- so they must add. Adding can
  // exceed full scale, and the difference between clamping and wrapping there
  // is the difference between a loud moment and a bang out of the PA.
  static std::int16_t mixCrosspointSample(float left, float right,
                                          float gainL, float gainR) {
    const float mixed = left * gainL + right * gainR;
    if (mixed > 32767.0f) return 32767;
    if (mixed < -32768.0f) return -32768;
    return static_cast<std::int16_t>(mixed);
  }

  void clearAudioMatrix() {
    audioMatrixActive_.store(false, std::memory_order_release);
  }
  void setPausePoints(std::vector<double> points); // set auto-pause timecodes

  // -- Frame update and rendering (called from main loop) ----------------------
  void update();                          // pop frames from decode queue, advance position
  void render(SDL_Rect target);           // blit current frame + transition overlay to renderer
  void rebuildPatternFrame(const Cue& cue, double wallSeconds, bool liveSourceRoutes = false, unsigned sourceManualMask = 0); // regenerate a pattern cue's pixels
  // Regenerate a Timer cue. Elapsed comes from the TRANSPORT rather than a
  // separate clock: taking the cue starts it, pause holds it, rerack resets it,
  // so the timer inherits the transport the operator already knows instead of
  // inventing a parallel set of controls.
  void rebuildTimerFrame(const Cue& cue, double elapsedSeconds, bool running);
  // ---- Tone generator ------------------------------------------------------
  // Procedural audio, the counterpart of the pattern generator. Called from the
  // update loop while a Tone cue is live: it tops the output up rather than
  // rendering a fixed block, so the tone is continuous no matter how the frame
  // rate wanders.
  void pumpToneAudio(const Cue& cue, double aheadSeconds = 0.2);   // how far ahead to fill

  // The VOICE waveform. A Voice cue ends by itself, when the speech does.
  // The speech is rendered once per (text, speaker, mode, voice) on a worker
  // thread and cached for the whole process, so a retake is instant. Until
  // it is ready the cue is silent and has no length; when it is, the cue
  // starts from its beginning and takes the speech's length as its duration.
  // voiceReady() is for tests and the STATUS reply.
  bool voiceReady() const { return voiceAttached_; }
  double voiceSeconds() const;
  double voiceSaidSeconds() const;   // how far the speech has been made (a loop takes it back)

  // ── MIC CUE ────────────────────────────────────────────────────────────
  // A live input read on a thread of its own, straight from the device in
  // small blocks, and fed through the same gain, fade, effect, limiter and
  // routing path a decoded file takes (applyGainAndQueueAudio). Main thread:
  // pumpMic once a tick publishes whether the transport is playing.
  void pumpMic();
  void setMicDefaultDevice(const std::string& name);
  // The input level AFTER the channel choice and the cue's gain, before the
  // fades: what an operator asks of a mic ("is it live, is it hot").
  float micPeak() const { return micPeak_.load(std::memory_order_relaxed); }
  bool micClipped() const { return micClipped_.load(std::memory_order_relaxed); }
  void clearMicClip() { micClipped_.store(false, std::memory_order_relaxed); }
  bool micRunning() const { return micRun_.load(std::memory_order_relaxed); }
  // Input to speaker, estimated from the two device buffers and what is
  // queued between them; 0 until the first block has played.
  int micLatencyMs() const { return micLatencyMs_.load(std::memory_order_relaxed); }
  // How far the input's clock is from the output's, as the correction being
  // applied (parts per million), and what the correction did not catch: times
  // the output ran dry, and blocks let go because the queue ran away.
  int micDriftPpm() const { return micDriftPpm_.load(std::memory_order_relaxed); }
  int micUnderruns() const { return micUnderruns_.load(std::memory_order_relaxed); }
  // GAPS IN THE SOUND (2026-12-10): how many times, while this engine was
  // playing with sound going to its device, the device asked for more than
  // was queued and played silence for the rest. Counted on the device's own
  // thread by onAudioStreamGet; INFO shows the last minute's, STATUS the total.
  std::uint64_t audioUnderruns() const { return audioUnderruns_.load(std::memory_order_relaxed); }
  int micDropped() const { return micDropped_.load(std::memory_order_relaxed); }
  std::string micDeviceInUse() const;
  std::string micError() const;
  // STOP on a Mic cue: fade over `seconds`, then micReleaseFinished() turns
  // true and the app stops the deck. A live mic cut mid-word clicks.
  void releaseMic(double seconds);
  bool micReleasing() const { return micReleaseSeconds_.load(std::memory_order_relaxed) > 0.0; }
  bool micReleaseFinished() const { return micReleaseDone_.load(std::memory_order_relaxed); }
  // STOP on a cue with a fade-out: its picture and its sound go down over their
  // own fade-out times, from the level they are at, while it plays on. The app
  // stops the deck once stopFadeFinished() is true. A fade of 0 holds that half
  // where it is until the other is done, as at the cue's own end. stop(), a new
  // cue and clear() end it.
  void beginStopFade(double pictureSeconds, double soundSeconds);
  void endStopFade() { stopFadeStartNs_.store(0, std::memory_order_release); }
  bool stopFading() const { return stopFadeStartNs_.load(std::memory_order_acquire) != 0; }
  bool stopFadeFinished() const;
  // The name that means "a generated test signal, not a device": 1 kHz on the
  // left at -18 dBFS, 500 Hz on the right at -24. Proves the cue's processing
  // without a microphone (and in CI, where there is none).
  static constexpr const char* kMicTestSignal = "deckboy:test-signal";
  // The cue's on-screen card: what is playing, at what level, on which output.
  void rebuildToneFrame(const Cue& cue);

  // The last ~40ms of what this deck actually PUT OUT, left and right, for a
  // live visualiser to draw. Returns false when nothing has been emitted yet.
  //
  // Written by two different threads -- the tone generator on the main thread
  // and the decode path on the audio thread -- so it is copied under a lock
  // rather than handed out by reference. It is 40ms of int16 either way, which
  // is a 2KB copy per drawn frame and not worth being clever about.
  bool copyScopeSamples(std::vector<std::int16_t>& left,
                        std::vector<std::int16_t>& right,
                        std::size_t& writePos) const;

  // Drop the ring, so a new cue cannot be drawn with the last one's audio.
  void clearScopeSamples();
  // Oscillator video with feedback. `audioLevel` is 0..1 and may be 0 -- the
  // synth free-runs when nothing is playing, because a visualiser that shows
  // nothing without audio is useless during setup.
  void rebuildVideoSynthFrame(const Cue& cue, double wallSeconds, double audioLevel);
  // Row-aware copy into a locked STREAMING texture. See the definition for
  // why this is not SDL_UpdateTexture.
  // Tell the engine its renderer is a PRIVATE, HIDDEN upload target that
  // nothing else will ever present. Every deck has one: a hidden window whose
  // only job is to be somewhere frames can be uploaded to. See uploadFrame for
  // why that is a memory leak unless somebody presents it.
  void setHiddenUploadTarget(bool hidden) { hiddenUploadTarget_ = hidden; }
  // Keep texture_ as a copy of every frame, for render(). Only Deckboy Mini
  // draws with render(); the desk and its outputs read currentFrame() and
  // upload it themselves. Kept for them, it was a full-frame upload a frame
  // per playing deck that nothing drew -- and on the D3D11 renderer each one
  // makes and frees a staging texture, which the NVIDIA driver frees under a
  // lock that a Direct3D 12 output's present also takes: 50-70 missed frames
  // a minute at 1080p60. Off unless asked for.
  void setDrawsOwnTexture(bool draws) { drawsOwnTexture_ = draws; }
  // THE DISPLAY'S OWN VIDEO LAYER (Mini on a Raspberry Pi, engine/kms_layers.hpp).
  // While on, a decoder's DRM-PRIME frame is NOT imported into the renderer:
  // the caller hands currentFrame() to the display instead. Turning it off
  // imports the frame on display, so render() has it at once.
  void setScanoutDrmFrames(bool on);
  // The frame on display can go straight to the display's video layer: a
  // DRM-PRIME frame drawn whole -- no transition, no fade, no flip, turn,
  // moving geometry or layer style -- and where: `src` the part of the frame
  // (its crop), `dst` where in `target` it lands (scale mode, scale, offset),
  // by drawTextureFitted's own arithmetic.
  bool scanoutPlacement(SDL_Rect target, SDL_Rect& src, SDL_Rect& dst);
  // Draw one picture as a grid of character cells. Public because text mode
  // is no longer a property of the video synth: it is a look that can be put
  // on ANY picture -- a clip, a capture card, a camera -- through the effect
  // stack. Any source size in, any destination size out.
  void renderTextMode(const std::uint8_t* src, int srcW, int srcH,
                      std::uint8_t* dst, int dstW, int dstH,
                      const VideoSynthSettings& vs, std::uint64_t serial,
                      double seconds);

  static void writeStreamingTexture(SDL_Texture* texture,
                                    const std::uint8_t* rgba,
                                    int width, int height);
  // Rebuilt at DISPLAY rate, not render-loop rate. The render loop has a
  // 240 Hz floor, so without this the synth generated four frames for every
  // one anybody saw -- and each of those built a thread pool. Patterns
  // already worked this way; the synth never did.
  std::atomic<double> vsKeyScale_ {1.0};
  std::atomic<double> vsKeyBloom_ {0.0};
  std::atomic<int> vsKeyHeld_ {-1};
  double lastVsynthRebuildSeconds_ = -1.0;
  // One sample of the FDS voice. Advances the carrier, modulator and
  // envelope by dt seconds.
  double fdsNextSample(const ToneSettings& tone, double dt);
  // One sample of the 2A03 voice: pulse, triangle or noise.
  double nesNextSample(const ToneSettings& tone, double dt);
  // Attack/hold/release shared by every chip.
  double chipEnvelope(const ToneSettings& tone, double dt);

  // ---- Played notes --------------------------------------------------------
  // A note from a MIDI keyboard or the computer keyboard. Until one arrives the
  // voice free-runs on the cue's own pitch and retrigger settings, which is
  // what a drone or a test signal wants; the first note switches it to GATED,
  // where the envelope follows key down and key up instead.
  //
  // Monophonic with last-note priority, which is what the hardware was: a
  // single 2A03 pulse channel plays one note, and pretending otherwise would
  // be a synth wearing a chip's clothes.
  void synthNoteOn(double hz, int velocity);
  // THE SYNTH, OFFLINE (--synth-render): one voice of a Tone cue's chip synth
  // playing a list of notes, rendered sample-exact at kAudioRate into mono
  // floats. The same oscillators, envelope and output stage as a Tone cue on
  // air; only the clock is the sample count instead of the audio device. A
  // note may glide from hz to hzEnd over its length (a kick's pitch drop).
  struct OfflineNote {
    double start = 0.0;    // seconds
    double length = 0.0;   // seconds the key is held; the release follows
    double hz = 440.0;
    double hzEnd = 0.0;    // 0 = no glide
    int velocity = 100;
  };
  std::vector<float> renderSynthOffline(const ToneSettings& tone, std::vector<OfflineNote> notes, double seconds);
  // THE VIDEO SYNTH, PLAYED (James, 2026-11-05: "obviously the synths should
  // be MIDI keyboard playable too"). A key's pitch sets the pattern's spatial
  // frequency -- an octave up doubles it, middle C is the scale as set -- and
  // its velocity blooms the feedback. Letting go returns to the settings as
  // set. Runtime only: nothing here is saved, and the cue is not touched.
  void videoSynthKeyOn(int note, int velocity);
  void videoSynthKeyOff(int note);
  // Play a note on every instrument plugin in the live cue's chain. Main
  // thread; each instance queues it for its own audio thread.
  void sendNoteToPlugins(bool on, double hz, int velocity);
  // True when the live cue carries a plugin that MAKES sound rather than
  // treats it. What makes a cue playable from the keyboard, MIDI or the wire:
  // before this, only the built-in FDS chip counted, so an instrument plugin
  // loaded fine and could never be played. Main thread.
  bool hasInstrumentPlugin() const;
  // Run the live cue's audio chain over GENERATED device-width audio, in
  // place. The decode path gets the chain inside applyGainAndQueueAudio; a
  // tone or chip synth never went through that function, so its rack was
  // drawn, set, and silent.
  void applyAudioEffectsToGeneratedAudio(std::vector<std::int16_t>& out,
                                         std::size_t frames, int channels);
  void synthNoteOff(double hz);
  void synthAllNotesOff();
  double chipNoteNow() const { return chipGateOpen_ ? chipNoteHz_ : 0.0; }   // 0 when no key is down

  // Sprite sheet slicing. Public because --sheet-probe drives it
  // directly: a sheet that yields no tiles needs diagnosing without
  // opening the app.
  // EXPENSIVE: decodes the whole sheet or folder, spawning a subprocess per
  // file. Call it when a set is selected, never from a render path.
  bool ensureSpriteSheet(const std::string& path, int tileW, int tileH);
  // Diagnostics for --sheet-probe: how the sheet sliced, and how many
  // tiles survived the coverage filter.
  int spriteSheetWidth() const { return spriteSheetW_; }
  int spriteSheetHeight() const { return spriteSheetH_; }
  int spriteSheetCols() const { return spriteSheetCols_; }
  int spriteSheetRows() const { return spriteSheetRows_; }
  int spriteUsableTiles() const {
    return static_cast<int>(spriteTilesByLuma_.size());
  }
 



  // -- Browser cue interface (called from platform/browser.*) ------------------
  bool startBrowserCapture(const std::string& displayId, int w, int h,
                           double fadeInSeconds, double fadeOutSeconds,
                           double transSecs, TransitionStyle transStyle);
  void stopBrowserCapture();
  bool startBrowserFrameMode(int w, int h, double transSecs, TransitionStyle transStyle);
  void pushBrowserFrame(const uint8_t* rgba, int w, int h); // receive a frame from browser backend
  // Start capturing from a Blackmagic input. Native SDK rather than an ffmpeg
  // pipe: the bundled ffmpeg has no decklink demuxer, and the SDK is already
  // linked here for playout.
  bool startDeckLinkCapture(const Cue& cue);
  void stopDeckLinkCapture();

  // NDI input, received natively for the same reason DeckLink is captured
  // natively: no ffmpeg build has carried the libndi_newtek device since 2021.
  bool startNdiCapture(const Cue& cue);
  void stopNdiCapture();

  // Spout input, received natively for the same reason NDI is: no ffmpeg can
  // do it, and the platform capture backend has only ever been a scaffold.
  // A Syphon/Spout source cue: Spout on Windows, Syphon on macOS.
  bool startSpoutCapture(const Cue& cue);
  void stopSpoutCapture();
  // One received BGRA frame (either receiver's thread) into the queue as RGBA.
  void pushAppTextureFrame(const std::uint8_t* bgra, int w, int h, int stride);

  // -- Source capture interface (called from platform/capture_backend.*) --------
  bool startSourceCapture(const Cue& cue);

  // -- End-of-playback handling ------------------------------------------------
  void finalizeReachedEnd(bool keepVisibleFrame); // called by transport when cue ends

  // -- Read-only accessors (thread-safe where marked) --------------------------
  float volume() const { return volume_.load(); }  // atomic
  const Cue* activeCue() const { return activeCue_; }
  TransportState state() const { return state_; }
  double duration() const { return duration_; }
  double position() const;
  // The sample rate this deck's audio runs at. Set before the device opens.
  void setAudioRate(int rate) { audioRate_ = rate > 0 ? rate : 48000; }
  int audioRate() const { return audioRate_; }
  // The playhead discontinuity counters. See the members for what they mean.
  std::uint64_t avJumpCount() const { return avJumpCount_; }
  double avJumpWorstSeconds() const { return avJumpWorstSeconds_; }
  double avJumpLastSeconds() const { return avJumpLastSeconds_; }
  std::uint64_t stallCount() const { return stallCount_; }
  int queueLowWater() const { return queueLowWater_; }
  double stallWorstSeconds() const { return stallWorstSeconds_; }
  double stallLastSeconds() const { return stallLastSeconds_; }
  // Arm the video prime. Called where playback of a file-backed video cue
  // begins; a live source has no queue to fill and is never primed.
  void armVideoPrime() {
    videoPrimePending_ = true;
    videoPrimeStartedAt_ = std::chrono::steady_clock::now();
  }
  void resetStalls() {
    queueLowWater_ = 9999;
    stallCount_ = 0;
    stallWorstSeconds_ = 0.0;
    stallLastSeconds_ = 0.0;
    stallTimingValid_ = false;
  }
  void resetAvJumps() {
    avJumpCount_ = 0;
    avJumpWorstSeconds_ = 0.0;
    avJumpLastSeconds_ = 0.0;
    avJumpPrevPosition_ = -1.0;
    avJumpExpected_ = true;
  }                // current playback position in seconds
  double mediaFpsMeasured() const { return mediaFpsMeasured_; } // actual decode fps
  // The audio-master steering, as the engine sees it: the smoothed error
  // between picture and sound (seconds, + = picture ahead) and the rate trim
  // it is applying. Read beside an external A/V measurement, they say whether
  // a residual drift is the engine's or the measuring path's.
  double avSyncErrorSeconds() const { return clockDriftFiltered_; }
  double clockTrimRatio() const { return clockTrim_; }
  // Times the picture was re-anchored to the sound after a step (a pause in
  // the sound) since this engine started: 0 in steady playback.
  std::uint64_t avStepCount() const { return avStepCount_; }
  // How far off the picture was (smoothed, ms) when the last step fired: a
  // real pause steps by about its own length; a misreading would sit just
  // over the 30 ms line.
  double avLastStepMs() const { return avLastStepMs_; }
  // Times the picture was re-anchored at once because it was more than
  // 150 ms off the sound (a break: a long pause, a device dropout, the start
  // of playback), and how far off it was the last time (raw, ms).
  std::uint64_t avBreakCount() const { return avBreakCount_; }
  double avLastBreakMs() const { return avLastBreakMs_; }
  bool reachedEnd();                      // true once playback reached the end
  // The cue is in a SEQUENCE group: a hold at its end still signals the end,
  // so the group goes on to its next cue. Cleared by every loadCue.
  void setSignalEndOnHold(bool on) { signalEndOnHold_ = on; }
  // The same question without CONSUMING the answer: reachedEnd() clears the
  // latch, and the transport handler is the one caller that may do that.
  bool reachedEndPending() const { return reachedEnd_; }
  // True once this cue has played through to its end -- holding its last
  // frame or stopped there -- and false again after a load or a seek. Unlike
  // reachedEnd() it is not consumed, and it is raised for a hold too, so the
  // tracker can ask "has the cue I fired finished?" without stealing the
  // transport's end signal.
  bool playedToEnd() const { return playedToEnd_; }
  // Let a looping cue out: it finishes the pass it is on and then ends as if
  // it had not looped. Cleared by the next cue load.
  bool devamp();  // true when an already committed pass defers the exit
  std::uint64_t loopDisplayPass() const { return static_cast<std::uint64_t>(loopPassesPlayed_) + 1; }
  std::uint64_t loopBufferedPass() const {
    const auto committed = inprocDecodeActive_ ? loopSeamCommit_.committedPass() : 0;
    return loopDisplayPass() + (committed > passesWrapped_ ? committed - passesWrapped_ : 0);
  }
  std::uint64_t devampExitPass() const { return devampRequested_ ? devampExitAfterPass_ + 1 : 0; }
  bool isBrowserCapturing() const { return isBrowserCapturing_; }
  bool isSourceCapturing() const { return isSourceCapturing_; }
  const DecodedFrame* currentFrame() const; // pointer to the currently displayed frame
  // Which picture that is: changes with every new one. 0 while there is none.
  std::uint64_t displayedPicture() const {
    return displayFrame_ ? static_cast<std::uint64_t>(displayFrame_->index) + 1 : 0;
  }
#if defined(DECKBOY_EXPERIMENTAL_REGION_MASKS)
  const DecodedFrame* visualRegionFrame() const {
    return visualRegionReady_ && displayFrame_ ? &*displayFrame_ : nullptr;
  }
  std::uint64_t visualRegionSource() const { return visualRegionSource_; }
  std::uint64_t visualRegionSerial() const { return visualRegionSerial_; }
#endif

  // -- FPS telemetry (for performance monitoring) ------------------------------
  void resetMediaFpsTelemetry();
  void restartMediaFpsWindow();   // same stream, moved: keeps the last rate on show
  bool shouldMeasureMediaFps() const;
  void recordMediaFrameAdvance(std::uint64_t frameIndex);

  // -- In-process decode introspection ------------------------------------------
  // True while the active cue decodes in-process (libav) rather than via the
  // ffmpeg CLI pipe. activeDecodeDevice() is the ID3D11Device* zero-copy
  // frames are bound to (null in CPU/software mode) — the app compares it
  // against the current program output to restart decode after output
  // topology changes. consumeDecodeStall() returns true once when the decode
  // watchdog trips (playing, no EOF, no frame produced for several seconds):
  // the transport handler should rerack the deck and toast the operator.
  bool inprocDecodeActive() const { return inprocDecodeActive_; }
#if DECKBOY_INPROC_DECODE
  // A cue whose decoders are still being opened by their worker.
  bool decodeOpening() const { return inprocOpen_ != nullptr; }
  // Every open says how long it took, not only a slow one (--soak).
  static inline std::atomic<bool> logEveryOpen {false};
  // MOVE A PLAYING CLIP'S DECODER TO ANOTHER DEVICE WITHOUT STOPPING IT.
  //
  // An output that opens, or is rebuilt on another screen, brings a new
  // graphics device, and a clip already playing wants to decode on it. Closing
  // its decoder and opening another held the picture and cut the sound for as
  // long as the open took: a third of a second on a fast machine, seconds on
  // a laptop with a 4K HDR clip. Now the second decoder is opened by a worker,
  // a second ahead of the clip, while the first plays on; the decode thread
  // goes over to it at exactly the frame it starts with. Sound is not touched.
  //
  // Refused: nothing to move this way (paused, a hand on the platter, a look
  // that needs its pixels on the CPU) -- the caller restarts the decode as
  // before. Later: too close to the end or to another change; ask again.
  enum class Handover { Started, Later, Refused, NotNeeded };
  Handover handOverVideoDecode();
  // The clip's pictures can be drawn from that device as they are.
  bool decodeReaches(void* d3dDevice) const {
    std::lock_guard<std::mutex> hold(videoPipelineMutex_);
    return videoPipeline_ && videoPipeline_->reaches(d3dDevice);
  }
  bool videoHandoverActive() const { return handover_ != nullptr; }
  unsigned videoHandovers() const { return handoversDone_; }   // since the app started
#endif
  // A CLIP WHOSE DECODER STOPPED ANSWERING (consumeDecodeStall), started again
  // where the clip should be by now. The first try decodes on another device,
  // the second in software: a card or a driver that lost the decoder must
  // not take the show with it. False once both are used up. A take begins
  // afresh, and so does a clip that has played ten seconds since.
  bool recoverDecode(bool cardWasReset = false);
  // Windows reset the graphics card under the decoder: no picture comes, the
  // last one stays up, and the clip waits for recoverDecode(true).
  bool decoderCardLost() const { return decodeCardLost_.load(); }
  // Another renderer in place of the one this engine draws with, once the old
  // one's textures are let go: after a card reset (App::serviceCardReset).
  void useRenderer(SDL_Renderer* renderer);
  // It did not come back: the cue is over, as if it had reached its end, so the
  // playlist's own end handling goes on to the next one.
  void endCueAfterStall();
  // Why the last cue ended, as the engine saw it at that moment (position,
  // length, end of file, frames queued, the decode path): for a log line.
  const std::string& lastEndDetail() const { return lastEndDetail_; }
  void* activeDecodeDevice() const { return activeDecodeDevice_; }
  // Which decoder actually ran. "cpu" answers a different question from
  // "software": on macOS and Linux the decode is on hardware and only the
  // frames come down, so reporting the copy alone hid the whole thing.
  const char* activeDecodeName() const { return activeDecodeName_; }
  // WHETHER THE FRAME AVOIDED A COPY, asked directly rather than inferred from
  // a device pointer. That inference was a Windows detail: on macOS zero-copy
  // there IS no device to hand back (an IOSurface needs no matching), so a
  // caller testing activeDecodeDevice() would call a zero-copy frame a CPU
  // one -- and the bench would have reported the new path as the old one.
  bool activeDecodeZeroCopy() const { return activeDecodeZeroCopy_; }
  // Whether the running decode is the moshed one (keyframes withheld). A cue
  // taken before its copy was ready plays the clean file until it is taken
  // again; the Datamosh lesson asks this so it waits for the real thing.
  bool decodingDatamosh() const { return activeDecodeDatamosh_; }
  bool consumeDecodeStall();

  // A cue that should have had sound and got none. Returns the reason ONCE,
  // then empties -- same shape as consumeDecodeStall, polled by the transport.
  // Silence is the one fault an operator cannot see, so it has to be said.
  std::string consumeAudioStartFailure();
  // Latches true once when a still-image cue failed to decode (unsupported
  // format or corrupt file). The app polls this and tells the operator, instead
  // of the cue silently showing nothing. Cleared on read.
  bool consumeStillDecodeFailure();
  // The plugin instance sitting in a chain position, or null when that slot
  // holds one of Deckboy's own effects, has no plugin chosen, or names one this
  // machine has not got. The inspector asks so it can draw the plugin's OWN
  // parameter names on the rows; nothing else may hold on to the pointer.
  // Main thread only.
  std::shared_ptr<deckboy::platform::audioplugin::AudioPluginInstance>
  audioPluginForSlot(int index) const;
  // Latches true once when a plugin overran its time budget often enough to be
  // taken out of the chain. The operator is told WHICH one, because a plugin
  // that cannot keep up is a plugin to take out of the show. Cleared on read.
  bool consumeAudioPluginOverrun();
  // The plugin a cue's chain asked for and this machine has not got, if any.
  // A touring show keeps the id and the settings; it just cannot make the
  // sound, and saying so is better than a slot that silently passes through.
  std::string consumeMissingAudioPlugin();
  // Latches true once when a window capture had to drop back to the older
  // backend (see serviceWindowCaptureWatchdog). The operator is told, because
  // the fallback's picture can be wrong on a scaled display and that is worth
  // knowing before the show, not during it. Cleared on read.
  bool consumeSourceCaptureFallback();
  // WHY A SOURCE SHOWS NO PICTURE, said once per take for the render log: a
  // capture that could not start, or that has delivered nothing for 5 s,
  // with the last lines its ffmpeg wrote. Before, a camera that never sent
  // a frame left no trace anywhere (Discussion #15). Empty when there is
  // nothing new; cleared on read.
  std::string consumeSourceCaptureNote();
  // Process-wide break-glass switch (--no-inproc-decode, decode bench): when
  // disabled, every new decode uses the ffmpeg CLI pipe path even in builds
  // compiled with DECKBOY_INPROC_DECODE. Affects the next TAKE, not running decodes.
  static void setInprocDecodeDisabled(bool disabled);
  static bool inprocDecodeDisabled();

  // Latched by App::shutdown() immediately before SDL_Quit(). SDL_Quit frees
  // every audio stream and texture SDL still owns, so a MediaEngine torn down
  // after that point must not call into SDL — the handles it holds are already
  // freed and touching one is a segfault, not a leak.
  //
  // This is a backstop, not the plan: engines are shut down inside shutdown()
  // while SDL is alive. It exists because a field crash proved an engine can
  // reach ~App (the stack was ~MediaEngine -> stopAll -> SDL_ClearAudioStream
  // called from runDeckboyMain, i.e. after shutdown() had already returned),
  // and a crash on quit is worth making structurally impossible rather than
  // merely unlikely.
  static void setSdlTornDown(bool tornDown);
  static bool sdlTornDown();
  // TESTAUDIOSTALL: the next write to a sound device waits `ms`, once (a test aid).
  static void testStallNextAudioWrite(int ms);
  static void testStallIfAsked();   // on the audio thread, at each write to the device
  void putRoomSilence(int bytes);   // out of the room: silence, so the decoders keep pace

  // IS THERE ANYTHING TO PUT ON SCREEN RIGHT NOW?
  //
  // True while the engine holds either the current frame or the outgoing one it
  // is still showing during a transition. False means the output draws black.
  //
  // Exposed because "does a cut flash black" is otherwise only answerable by
  // filming the screen: a cut used to drop the outgoing frame and then wait for
  // the incoming still to decode, and this is the predicate that was false in
  // between.
  // IS A TRANSITION RUNNING, and how far through is it?
  //
  // Exposed so "does a crossfade actually happen" is answerable over the wire
  // rather than by photographing a screen. The engine's own transition state
  // lives on the texture path, which the output does not use -- so a caller
  // needs to be able to see this to know whether the two agree.
  bool transitionRunning() const { return transitionActive_; }

  // ── THE T-BAR (Pocket: hold LEFT or RIGHT on the pad) ──────────────────
  //
  // A running transition can be HELD: its time then moves only when
  // moveTransition moves it, so the two pictures stay mixed where it was
  // stopped. letTransitionRun hands it back to the clock from where it
  // stands (GO finishes it at its own speed). Moved to its end, it lets go
  // by itself; a new take or clear() lets go too. Both clocks follow it:
  // the engine's own drawing (transitionElapsed) and the held outgoing
  // frame (heldElapsed), so the outgoing picture is never dropped while held.
  bool transitionInProgress() const { return transitionActive_ && transitionProgress01() < 1.0; }
  bool transitionHeld() const { return tbarHeld_; }
  double transitionProgress01() const {
    if (!transitionActive_ || transitionDurationSeconds_ <= 0.0001) return 1.0;
    return std::clamp(transitionElapsed() / transitionDurationSeconds_, 0.0, 1.0);
  }
  double transitionSeconds() const { return transitionDurationSeconds_; }
  void holdTransition() {
    if (!transitionActive_ || tbarHeld_) return;
    tbarElapsed_ = transitionElapsed();
    tbarHeld_ = true;
  }
  // Seconds of the transition's own time, forward or back; the progress after.
  double moveTransition(double seconds) {
    if (!tbarHeld_) return transitionProgress01();
    tbarElapsed_ = std::clamp(tbarElapsed_ + seconds, 0.0, transitionDurationSeconds_);
    const double p = transitionProgress01();
    if (p >= 1.0) letTransitionRun();   // at the end: nothing left to hold
    return p;
  }
  // THE DESK'S HOLD / RUN / CUT. The output blends from the OUTGOING picture
  // (heldFrame_, outgoingProgress01) -- a frozen hold, or the frames a live
  // tail feeds -- and on the desk a take out of a playing clip never starts
  // the engine's own transition above, so these work on that blend. The
  // same tbarElapsed_ holds both clocks, and letTransitionRun lets both go.
  bool outgoingInProgress() const {
    return outgoingSeconds_ > 0.0001 && heldFrame_.has_value() && outgoingProgress01() < 1.0;
  }
  void holdOutgoing() {
    if (tbarHeld_ || !outgoingInProgress()) return;
    tbarElapsed_ = heldElapsed();
    tbarHeld_ = true;
  }
  void cutOutgoing() {
    if (!tbarHeld_ && !outgoingInProgress()) return;
    tbarElapsed_ = std::max(outgoingSeconds_, transitionDurationSeconds_);   // both blends at their end
    tbarHeld_ = true;
    letTransitionRun();
  }
  void letTransitionRun() {
    if (!tbarHeld_) return;
    const auto now = std::chrono::steady_clock::now();
    const auto back = std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(tbarElapsed_));
    transitionStartedAt_ = now - back;
    heldFrameSince_ = now - back;
    tbarHeld_ = false;
  }

  // ── THE TRANSITION THE OUTPUT CAN ACTUALLY USE ──────────────────────────
  //
  // The state above belongs to render(), which nothing calls: the output
  // composites from currentFrame(). So a crossfade was tracked by the engine
  // and never appeared on screen -- every transition in the program was a cut.
  //
  // These three give the compositor what it needs to do the blend itself: the
  // outgoing picture, how far through we are, and which style was asked for.
  // The outgoing frame is the one heldFrame_ already keeps to stop the black
  // flash between cues; a transition is that same hold, drawn on top.
  // The Portal TRANSITION: the outgoing picture with the portal's melting
  // blobs eaten out of it and the neon rim on every edge, written to `dst` as
  // RGBA to draw OVER the incoming one. Empty `dst` means it could not (the
  // held frame is neither RGBA nor NV12) and the caller should dissolve instead.
  static void buildPortalTransition(const DecodedFrame& outgoing,
                                    std::vector<std::uint8_t>& dst,
                                    double progress, double elapsedSeconds,
                                    std::uint64_t seed);

  // Three more of the same shape, and the same contract: one pass over the
  // OUTGOING frame into RGBA whose alpha says how much of the old cue still
  // shows, empty `dst` meaning "dissolve instead". All three are deterministic
  // in (progress, elapsedSeconds, seed) so two outputs on one deck agree, and
  // all three are fully transparent by the end so a transition can never
  // finish on an island of the outgoing picture. tools/check_transitions.py
  // holds them to both.
  //
  //   Shatter  the picture as a dropped pane: shards fly off and take their
  //            alpha with them, in waves rather than as one sheet
  //   Clouds   a noise field rises through the frame and eats the picture
  //            where it is thickest, with a bright fringe at the edge
  //   Ghastly  the colour drains, the picture smears upward, and wisps eat it
  //            from the bottom
  static void buildShatterTransition(const DecodedFrame& outgoing,
                                     std::vector<std::uint8_t>& dst,
                                     double progress, double elapsedSeconds,
                                     std::uint64_t seed);
  static void buildCloudsTransition(const DecodedFrame& outgoing,
                                    std::vector<std::uint8_t>& dst,
                                    double progress, double elapsedSeconds,
                                    std::uint64_t seed);
  static void buildGhastlyTransition(const DecodedFrame& outgoing,
                                     std::vector<std::uint8_t>& dst,
                                     double progress, double elapsedSeconds,
                                     std::uint64_t seed);
  // The same four for the GPU kernel (engine/gpu_effects, runGpuTransition):
  // each frame's small inputs, from the code the builders above run, for an
  // outgoing picture `width` x `height`. False for any other style.
  static bool planGpuTransition(TransitionStyle style, int width, int height,
                                double progress, double elapsedSeconds,
                                std::uint64_t seed, deckboy::gpu::TransitionPlan& plan);
  // A held NV12 or P010 frame as RGBA, converted once per frame and kept
  // (the builders' own conversion). Null for any other frame.
  static std::shared_ptr<const std::vector<std::uint8_t>> outgoingRgbaPixels(const DecodedFrame& frame);

  // The outgoing cue's geometry (captured at beginTransition), as a Cue the
  // output's placement code can read. The OUTPUT draws transitions itself, and
  // drew the outgoing picture stretched to the whole raster -- so a cue fitted
  // with letterbox bars snapped to full frame the moment a transition began.
  // The picture held until a decoder is running again is this cue's own.
  bool holdsItsOwnPicture() const { return heldForRestart_; }
  Cue outgoingGeometryCue() const {
    // Live edits update the owned cue even when the legacy texture-render
    // geometry fields have not been used. The compositor must hold that look.
    if (outgoingCueSnapshot_) return *outgoingCueSnapshot_;
    Cue c;
    c.scaleMode = transitionScaleMode_;
    c.outputScaleX = transitionScaleX_;
    c.outputScaleY = transitionScaleY_;
    c.outputOffsetX = transitionOffsetX_;
    c.outputOffsetY = transitionOffsetY_;
    c.outputRotationDegrees = transitionRotationDegrees_;
    c.flipHorizontal = transitionFlipHorizontal_;
    c.flipVertical = transitionFlipVertical_;
    c.cropLeft = transitionCropLeft_;
    c.cropRight = transitionCropRight_;
    c.cropTop = transitionCropTop_;
    c.cropBottom = transitionCropBottom_;
    return c;
  }
  const DecodedFrame* outgoingFrame() const {
    return heldFrame_.has_value() ? &(*heldFrame_) : nullptr;
  }
  float outgoingSourceGain() const { return transitionSourceGain_; }

  // 0 at the take, 1 when the transition is over. Returns 1 when nothing is
  // running, so a caller can treat "finished" and "never started" alike.
  double outgoingProgress01() const {
    if (!heldFrame_.has_value() || outgoingSeconds_ <= 0.0001) {
      return 1.0;
    }
    return std::clamp(heldElapsed() / outgoingSeconds_, 0.0, 1.0);
  }

  // Let the outgoing frame go once it has nothing left to contribute. For a
  // cut that is the moment the new picture arrives; for a crossfade it is when
  // the blend reaches the end, because until then it IS the transition.
  void releaseHeldFrameIfTransitionDone() {
    if (!heldFrame_.has_value()) return;
    const double keep = outgoingKeepSeconds();
    if (keep <= 0.0001) {
      heldFrame_.reset();
      return;
    }
    if (heldElapsed() >= keep) {
      heldFrame_.reset();
    }
  }

  // EVERY OUTPUT IS ITS OWN PROGRAMME (James 2026-12-09, "Own"): an output
  // can draw the change in its own style and time, so the outgoing picture
  // must stay as long as the slowest output showing this playlist needs it,
  // not only for the cue's transition. The app sets the floor every tick
  // (App::syncOutputTransitionFloors); the cue's own transition, its progress
  // and the sound are unchanged.
  void setOutgoingKeepFloor(double seconds) { outgoingKeepFloor_ = std::clamp(seconds, 0.0, 10.0); }
  double outgoingKeepSeconds() const { return std::max(outgoingSeconds_, outgoingKeepFloor_); }
  // Seconds since the take, while the outgoing picture is held (follows the
  // T-bar's hold like outgoingProgress01).
  const deckboy::matte_wipe::Settings& matteTakeSettings() const { return matteTakeSettings_; }
  const std::shared_ptr<const deckboy::matte_wipe::Asset>& matteTakeAsset() const { return matteTakeAsset_; }
  std::uint64_t matteTakeGeneration() const { return matteTakeGeneration_; }
  // Sample once per logical frame, including across separate output cards.
  double matteElapsed(std::uint64_t frame) {
    if (frame != matteSampleFrame_) {
      matteSampleFrame_=frame; const double now=std::clamp(outgoingElapsed(),0.0,86400.0);
      matteDelta_=std::max(0.0,(std::floor(now*60.0)-std::floor(matteElapsed_*60.0))/60.0);
      matteElapsed_=now;
    }
    return matteElapsed_;
  }
  double matteDelta() const {return matteDelta_;}
  deckboy::isf::Date matteDate() const {return matteDate_;}
  double outgoingElapsed() const { return heldFrame_.has_value() ? heldElapsed() : 0.0; }
  bool outgoingKept() const {
    return heldFrame_.has_value() && outgoingKeepSeconds() > 0.0001 && heldElapsed() < outgoingKeepSeconds();
  }

  TransitionStyle outgoingStyle() const { return outgoingStyle_; }
  double outgoingSeconds() const { return outgoingSeconds_; }

  // ── A CUE THAT IS PLAYING KEEPS PLAYING THROUGH THE TRANSITION ─────────
  //
  // The held frame above is the outgoing cue's LAST picture, frozen: the take
  // stopped its decoder. That is right for a cue that has already ended or was
  // paused, and wrong for one still playing -- a video froze for the length
  // of every crossfade out of it, and its sound cut dead at GO.
  //
  // So a take that would freeze a PLAYING cue hands that cue's whole engine
  // to the deck as its outgoing tail instead (App::handOffToOutgoingTail),
  // and the deck carries on with a fresh engine for the incoming cue. The
  // tail keeps decoding, its sound fades out over the transition, and these
  // feed its newest picture into the held frame -- so the compositor, which
  // draws outgoingFrame() and nothing else, blends a moving picture in every
  // transition style without knowing anything changed.
  //
  // On the INCOMING engine, after loadCue(): take over `outgoing`'s current
  // picture, look and fade level as the held frame, exactly as loadCue()
  // would have taken its own.
  void beginLiveOutgoing(const MediaEngine& outgoing, double seconds, TransitionStyle style);
  // Replace the held picture with the tail's newest frame. Ignored once the
  // transition is over or something else has replaced the held frame.
  void feedLiveOutgoingFrame(const DecodedFrame& frame);
  // Start this engine's transition from a picture that is already composited
  // -- geometry, look and the old blend baked in -- and drawn back 1:1: the
  // deck's on-screen mix when a take interrupted a transition. Never live.
  void beginFrozenOutgoing(DecodedFrame picture, double seconds, TransitionStyle style);
  bool liveOutgoingActive() const {
    return liveOutgoing_ && outgoingKept();
  }
  // On the OUTGOING engine: fade its sound to silence over `seconds` (equal
  // power, from now), and stop feeding the deck's audio tap -- the incoming
  // engine owns the deck's VU meter and stream/recording feed now, and a
  // second writer into either would interleave two programmes.
  void beginTailFade(double seconds);
  // No fade any more, and the tap open again: every loadCue and clear()
  // calls it, so the playlist's OWN engine can fade a cue out (a group taken
  // over it, app_groups.ipp) and still play the next cue at full.
  void endTailFade();
  // The deck's transition can be HELD, RUN on or CUT (the desk's T-bar), and
  // the tail's sound follows it, not the clock it was given at the take.
  // holdTailFade freezes the fade where it is; releaseTailFade goes on from
  // there at the same rate; cutTailFade finishes it in `seconds` from the
  // gain it has now. None of them steps the gain: the audio thread draws
  // each chunk from its start gain, so a jump would click between chunks.
  void holdTailFade();
  void releaseTailFade();
  void cutTailFade(double seconds);
  // What a fresh engine for the SAME deck must start with: the settings the
  // app pushes into an engine on events rather than every tick (deck volume,
  // mutes, the pixel-frame request, the rate), and the frame serial, so the
  // compositor's per-deck caches -- keyed on it -- never see an index again.
  void inheritDeckSettingsFrom(const MediaEngine& other);

  // A HARDWARE-DECODED FRAME NEVER BECOMES texture_: uploadFrame returns early
  // for zero-copy frames, which the output composites from their D3D11 surface.
  // Asking texture_ alone said "nothing live" for every d3d11va H.264/HEVC cue,
  // and the idle face stayed up over a playing show. displayFrame_ is what the
  // output reads, and STOP clears it alongside texture_.
  bool hasPictureToShow() const {
    return texture_ != nullptr || displayFrame_.has_value() ||
           (transitionActive_ && transitionTexture_ != nullptr);
  }

  // HOW MANY TIMES THIS DECK HAD NOTHING TO SHOW.
  //
  // Counted per rendered frame while a cue is racked. A cut that drops the
  // outgoing picture before the incoming one has decoded shows as a run of
  // these, and on a slide deck that run is the black flash between pages.
  // Reported by STATUS so it can be measured over the wire instead of filmed.
  std::uint64_t blankFrameCount() const { return blankFrames_; }

  // -- Single-frame decode (for thumbnail generation) --------------------------
  std::optional<DecodedFrame> decodeSingleFrame(ChildProcess& process, const std::string& path,
                                                 int width, int height, double seconds);

  // -- Static pattern frame generator -----------------------------------------
  // Stage/speaker countdown. Seven-segment geometry, never text: a stage clock
  // has to render the same on every machine whatever fonts are installed.
  // Public alongside the pattern builders so the smoke suite can render it
  // headlessly without a deck.
  static void buildTimerFrame(DecodedFrame& frame, const TimerSettings& cfg,
                              double elapsedSeconds, bool running);
  // The timer's logo at a height, RGBA, from the same cache the clock draws
  // from -- for the inspector's thumbnail. False when it cannot be read.
  static bool timerLogoPixels(const std::string& path, int height, int& width,
                              std::vector<std::uint8_t>& rgba);

  // Where a Sutekh Time Tunneller cue is NOW, in machines from 0 (it may be
  // travelling, or gliding to where it was set): from its biggest picture
  // drawn in the last two seconds. -1 when none was.
  static double sutekhPositionNow(const std::string& cueId);
  // The same moment as the two machines it is between and how far from the
  // first (a route can go between any two). False when no picture was drawn.
  static bool sutekhLegNow(const std::string& cueId, int& a, int& b, double& w);

  static std::optional<DecodedFrame> buildPatternFrame(const Cue& cue, double animTime = 0.0,
                                                       int fallbackWidth = kOutputWidth,
                                                       int fallbackHeight = kOutputHeight);
  // Fill a caller-owned frame, reusing its pixel buffer. The per-frame path
  // MUST use this: constructing a DecodedFrame per rebuild allocated a full
  // raster every frame (33 MB at 4K, ~2 GB/s), which exhausted the system
  // commit limit and slowed the entire machine. Resets all GPU/format state,
  // since a reused frame may previously have held a zero-copy video frame.
  static void buildPatternFrameInto(DecodedFrame& frame, const Cue& cue, double animTime,
                                    int fallbackWidth, int fallbackHeight, bool liquidIntegratedPhase = false, const deckboy::liquid::Settings* liveLiquid = nullptr);

  // Current visual fade gain (0–1) factoring in fade-in and fade-out curves.
  // When the cue on this playlist was taken: a new value at every take, the
  // same through loops and repeats (what "until the next take" is judged by).
  std::chrono::steady_clock::time_point cueTakenAt() const { return cueTakenAt_; }
  double currentVisualFadeGain() const {
    return visualFadeGainAt(fadeRidePositionSeconds());
  }

  // ── WHAT A FADE-IN RIDES ───────────────────────────────────────────────
  //
  // Normally the cue's own position, which is what a fade belongs to.
  //
  // But a HELD still -- any still-type cue whose duration is 0, which is what
  // "hold" means and what every pattern cue is by default -- has no timeline
  // at all. It sits at position 0 for as long as it is up. So a fade-in
  // evaluated against position was pinned at gain 0 and the cue was drawn at
  // alpha 0 FOREVER: a test pattern taken to a live output showed nothing,
  // and nothing in the app said why, because the frame was present and
  // correct and simply invisible.
  //
  // A held still therefore rides the wall clock from the moment it was taken:
  // the fade-in plays once, at the length asked for, and then sits at 1.
  double fadeRidePositionSeconds() const;

  // ── Font-drawn glyphs ──────────────────────────────────────────────────────
  //
  // The character grid is otherwise built from 5x7 bitmaps compiled into
  // media_engine.cpp, so a character exists only if somebody drew it -- which
  // caps the alphabet at the hundred-odd that were. Rendering through a FONT
  // lifts that cap entirely: anything an operator can type or paste can be
  // drawn, including emoji where the platform has a colour font for them.
  //
  // Rasterised ONCE per character per cell size and cached, because the cell
  // loop is threaded and runs for every cell of every frame. The key carries
  // the glyph string and the cell size, so a change to either rebuilds it and
  // nothing else does.
  struct FontCellGlyph {
    std::vector<std::uint8_t> rgba;   // cellW * cellH * 4
    bool colour = false;              // a colour emoji: ink must not tint it
  };
  std::vector<FontCellGlyph> fontGlyphs_;
  std::string fontGlyphsKey_;
  int fontGlyphW_ = 0;
  int fontGlyphH_ = 0;
  void rebuildFontGlyphs(const std::string& glyphs, int cellW, int cellH,
                         const std::string& fontPath);

 private:
  // -- Internal helpers -------------------------------------------------------
  double visualFadeGainAt(double positionSeconds) const;  // fade gain for visual (may suppress fade-out for auto-advance)
  double fadeGainAt(double positionSeconds) const;         // raw fade gain (in+out curve) at position
  double audioFadeGainAt(double positionSeconds) const;    // fade gain from atomic mirrors — the ONLY variant safe on the audio thread
  void syncAudioFadeParams();                              // publish fade params to the atomic mirrors (main thread)
  void refreshAudioEffectStack();                          // pull a changed effect stack across (audio thread)
  // Open, re-point and retire the plugin instances a cue's chain asks for.
  // Main thread, from the same sync that publishes the stack.
  std::vector<std::shared_ptr<deckboy::platform::audioplugin::AudioPluginInstance>>
  reconcileAudioPlugins(const Cue* cue);
  std::set<std::string> audioPluginsToldMissing_;   // reconcileAudioPlugins: said once each
  bool processAudioPluginSlot(std::size_t index,
                              const deckboy::audiofx::AudioEffect& fx,
                              double* samples, std::size_t frames);
  void publishPictureStats(const DecodedFrame& frame);      // frame brightness/motion for the audio effects (main thread)
  void initStillTimer(const Cue& cue, bool autoplay);     // set up duration timer for still/pattern/browser cues
  void beginTransition(double seconds, TransitionStyle style, float sourceGain = 1.0f); // start a visual transition
  void clearTransitionTexture();                           // release the outgoing-cue snapshot texture
  bool drawGeometricTransition(const SDL_Rect& target);     // push / wipe / iris, drawing the incoming picture itself
  double geometryLfoSwing(const deckboy::effects::ParamLfo& lfo) const;   // the live cue's position/size/turn LFOs (own drawing)
  bool drawTextureFitted(SDL_Texture* texture, int width, int height, const SDL_Rect& target, Uint8 alphaValue, bool useOutgoingGeometry = false); // draw texture with scale mode; outgoing=true reads the transition* snapshot instead of the live cue's
  void drawTransitionOverlay(const SDL_Rect& target, bool drewCurrent); // render the transition blend
  void handlePlaybackEnd();                                // called when playback naturally reaches the end
  void clearTexture();                                     // release the main frame texture
  // Linux: show a decoder's DRM-PRIME frame by importing its buffer.
  void showImportedFrame(const DecodedFrame& frame);
  void countUpload(std::chrono::steady_clock::time_point started);
  void uploadFrame(const DecodedFrame& frame);             // push decoded frame pixels to GPU texture
  PixelHook pixelHook_;
  Uint64 pixelHookRanAt_ = 0;
  bool skipPixelHook_ = false;   // showBuiltFrame: the look is already on it
  bool animatedPatternTakesHeld_ = false;   // setAnimatedPatternTakesHeld
  SDL_Texture* lookTexture_ = nullptr;
  TransitionLayerHook transitionLayerHook_;
  std::uint64_t transitionSeed_ = 0;
  int lookWidth_ = 0, lookHeight_ = 0;
  SDL_Texture* shownTexture() const { return lookTexture_ ? lookTexture_ : texture_; }
  int shownWidth() const { return lookTexture_ ? lookWidth_ : textureWidth_; }
  int shownHeight() const { return lookTexture_ ? lookHeight_ : textureHeight_; }
  void stopImageThread();                                  // join and clean up the still-image decode thread
  std::pair<int, int> currentOutputSizeHint() const;       // get output dimensions for ffmpeg -s flag
  std::string mediaPathForCue(const Cue& cue) const;       // resolve cue path (may use CuePathResolver callback)
  // True only for a file-backed video cue that has a prepared mosh copy on
  // disk. Everything else reports false so the toggle can say why.
  bool datamoshActiveForCue(const Cue& cue) const;
  // The reversed or bounced copy this cue plays, or empty to play the file
  // forwards (see Cue::playDirection).
  std::string directionCopyFor(const Cue& cue) const;
  // The range that plays, in the file that plays: the cue's own trim, or
  // the whole of its direction copy (which already IS the trimmed range).
  void playedRangeFor(const Cue& cue, double& in, double& out) const;
  void loadStillFrame(const Cue& cue);                     // async-decode a single frame for still cues
  void loadPatternFrame(const Cue& cue);                   // generate a pattern frame and upload
  void loadSourceFrame(const Cue& cue, bool noPicture = false);   // a source's card until its first frame
  void clearAudio();                                       // flush the SDL audio queue
  // Pause or resume this deck's output: its SDL stream and, when one is
  // armed, its external sink. Every transport pause goes through here, so
  // the two cannot disagree.
  void setOutputPaused(bool paused);
  void queuePocketSyncAudio();                             // synthesize the pocket-test A/V sync pop
  void queueAvSyncAudio();                                 // the av-sync card's burst and channel idents
  void queueSurfMusic(const Cue& cue);                     // a Surf cue's song (MUSIC ON), the take chosen by its sky
  void queueTrackerMusic();                                // the tracker's song (core/music_live.hpp) on this deck
  size_t queuedFrames();                                   // number of frames waiting in frameQueue_
  void stopDecoderThreads();                               // kill ffmpeg processes and join threads
  bool buildSourceCaptureArgs(const Cue& cue, int w, int h, std::vector<std::string>& args) const; // build ffmpeg args for source capture
  bool buildSourceCapturePlan(const Cue& cue, int w, int h,
                              deckboy::platform::SourceCapturePlan& plan) const; // the whole plan: args, fallback line, repaint title
  void serviceWindowCaptureWatchdog();                     // nudge a silent window cue, fall back if the capture never starts
  void startDecoderThreads(const Cue& cue, double mediaStartSeconds, double cueStartSeconds);       // launch decode (in-process libav, or ffmpeg subprocess fallback)
#if DECKBOY_INPROC_DECODE
  // In-process decode path. Returns false when this cue must use the CLI
  // pipe path instead (rotated file, no decodable frame, pipeline failure) —
  // startDecoderThreads falls through to the subprocess code.
  // An SRT feed: ONE ffmpeg, one connection, picture and sound together as
  // NUT on its stdout, split again in-process. False = not available (the
  // caller falls back to picture only).
  bool startSrtDecoder(const Cue& cue, const std::string& mediaPath, int decodeW,
                       int decodeH, FramePixelFormat decodeFormat, const char* pixFmt,
                       const std::string& scaleFilter);
  //
  // THE FILE IS OPENED OFF THE MAIN THREAD. Opening a video -- the container,
  // the stream probe, the hardware decoder, and the same again for its sound
  // -- took 20-45 ms at every TAKE (measured 2026-11-11), and it ran inside
  // the frame, so every take held the desk and the outputs for that long.
  // startInprocDecoders now starts the opens on a helper thread and returns;
  // serviceInprocOpen (update(), every tick) runs finishInprocDecoders once
  // they are done. The picture waits as it always did for its first frame:
  // the video prime holds the clock until frames are queued.
  bool startInprocDecoders(const Cue& cue, const std::string& mediaPath,
                           double mediaStartSeconds, double cueStartSeconds,
                           int decodeW, int decodeH, FramePixelFormat decodeFormat,
                           double speed);
  bool finishInprocDecoders(const Cue& cue, const std::string& mediaPath,
                            std::uint64_t videoStartIndex, double cueStartSeconds,
                            int decodeW, int decodeH, FramePixelFormat decodeFormat,
                            double speed,
                            std::unique_ptr<deckboy::libav::VideoPipeline> openedVideo,
                            std::unique_ptr<deckboy::libav::AudioPipeline> openedAudio);
  void serviceInprocOpen();
  void cancelInprocOpen();
#endif
  // Shared audio-thread tail: per-sample fade/volume/master gain, waveform
  // tap, queue to the SDL stream, advance the audio clock counters. Used by
  // both the CLI pipe thread and the in-process thread so the audio-master
  // clock semantics stay identical.
  void applyGainAndQueueAudio(std::vector<std::int16_t>& samples, double& audioTime, int channels = 2);
  // The cue's AUDIO FX over limiterScratch_ (see the .cpp).
  void runCueAudioChain(std::size_t frames, int channels, double positionSeconds, bool ownClock = false);
  // Peak limiter, applied in place to the gained float scratch between the
  // gain stage and int16 quantisation. See media_engine.cpp for the design.
  void applyPeakLimiter(int channels = 2);
  // Final stage: delay FIFO (chain A/V offset) → tap → SDL stream. Shared by
  // decode audio and the pocket-test sync pop.
  void queueDelayedAudio(std::vector<std::int16_t>& samples, int channels = 2);
  // Park samples handed to the device and release to audioTap_ only what the
  // device has actually played. See tapFifo_ for why.
  void tapPlayedAudio(const std::vector<std::int16_t>& sentToDevice);
  // Release whatever is still parked. Called when playback ends, so a take
  // does not lose its final buffer's worth of sound.
  void flushTappedAudio();
  // Last write: expand processed stereo onto the cue's output pair when the
  // stream is open with >2 channels, then SDL_PutAudioStreamData.
  void putAudioToStream(const std::vector<std::int16_t>& stereo, int sourceChannels = 2);
  // Every write to a device goes through here, so a destination cannot be
  // added to one code path and missed by the other three.
  void queueToDevices(const void* data, int bytes);
  // Already at DEVICE width. putAudioToStream takes STEREO and widens it onto
  // a pair, which is wrong for a generator that addresses channels
  // individually -- a 1kHz tone sent to output 6 must not be folded into a
  // stereo pair on the way out.
  void putWideAudioToStream(const std::vector<std::int16_t>& wide, int channels);
  // Bytes per sample FRAME as the SDL stream sees them (channels × s16).
  // Every queued-bytes → seconds/backpressure conversion must use this.
  int audioStreamBytesPerFrame() const {
    return std::max(2, audioDeviceChannels_.load(std::memory_order_relaxed))
           * static_cast<int>(sizeof(std::int16_t));
  }

  // Bytes the output device still has to play, read from the decode threads.
  // Guarded like every other audio-thread touch of the stream; reads 0 once the
  // device has been detached, which unblocks the backpressure wait so the
  // thread can see decoderStop_ and exit.
  // ── PRIMING ───────────────────────────────────────────────────────────
  //
  // Set when a file cue starts playing, cleared the moment the device is
  // actually released. While it is set the device stays paused, so the first
  // sound heard is the first sample decoded rather than whatever the device
  // makes of an empty stream.
  //
  // THE DEADLINE IS NOT OPTIONAL. A cue whose audio track is silent, whose
  // decoder failed, or which simply has no audio at all would otherwise wait
  // for a sample that is never coming -- so after this long the device is
  // released regardless and playback proceeds exactly as it did before.
  // 400ms is longer than a warm start needs by an order of magnitude and
  // shorter than an operator can attribute to anything.
  static constexpr int kAudioPrimeDeadlineMs = 400;
  // Roughly 20ms at 48k stereo: enough that the device has a run-up, small
  // enough that a warm file clears it on the first read.
  // THE RATE THIS ENGINE RUNS AT. Set from the project when the deck's
  // device is opened; 48000 until then, which is what it always was. Every
  // sum below that turns frames into seconds reads it, so a stale value here
  // is not a glitch -- it is the video clock running at the wrong speed.
  int audioRate_ = 48000;
  double externalAudioTime_ = 0.0;   // queueExternalAudio's clock, from the take

  // Twenty milliseconds of audio before the device is released, at whatever
  // rate is running. It was 960 frames, which is 20ms only at 48k -- at 96k
  // it would have been ten.
  int audioPrimeFrames() const { return audioRate_ / 50; }
  static constexpr int kAudioPrimeFrames = 960;

  // Where the Pocket Test sync pop's next chunk starts (wall seconds), so the
  // chunks join up; -1 until the first, and after the audio is cleared.
  double syncPopNextSeconds_ = -1.0;
  // How far the generated sound's timeline has slid off the wall clock,
  // averaged over about half a second (syncedChunkStart).
  double syncPopErrorEma_ = 0.0;
  // The next chunk's start on a sync generator's timeline (the A/V Sync card,
  // the pocket-test pop), kept on the WALL CLOCK the picture rides.
  // silentBetween(a, b) says whether the sound is silent over [a, b).
  double syncedChunkStart(double wantedSeconds, double chunkSeconds,
                          const std::function<bool(double, double)>& silentBetween);
  // Surf's song (queueSurfMusic): the take playing (-1: not started), where
  // each take has got to, and the take fading out under it with the frames
  // left of that crossfade. Main thread only, like the sync pop.
  int surfMusicTake_ = -1;
  int surfMusicFadeFrom_ = -1;
  int surfMusicFadeLeft_ = 0;
  std::size_t surfMusicPos_[3] = {0, 0, 0};
  bool audioPrimePending_ = false;
  std::chrono::steady_clock::time_point audioPrimeStartedAt_ {};

  int queuedAudioBytes() {
    std::lock_guard<std::mutex> lock(audioStreamMutex_);
    // With an external sink the SDL stream is not the thing playing, so its
    // queue is meaningless -- reading it would report 0 forever and the decode
    // threads would race ahead until memory ran out.
    if (externalSink_.queued) {
      // What the sink holds AND what it could not take yet: both are still
      // to play. Counting the sink alone let the decoders run on into the
      // overflow whenever the sink was shallower than their lead.
      const int chans = std::max(2, externalSink_.channels);
      const std::size_t held = pendingSinkAudio_.size() / static_cast<std::size_t>(chans);
      return static_cast<int>(externalSink_.queued() + held) * chans *
             static_cast<int>(sizeof(std::int16_t));
    }
    return audioStream_ ? std::max(0, SDL_GetAudioStreamQueued(audioStream_)) : 0;
  }

  // -- Pattern rendering helpers (static, pure) --------------------------------
  static void writePixel(DecodedFrame& frame, int x, int y, SDL_Color color);
  static void fillPixelRect(DecodedFrame& frame, int x, int y, int w, int h, SDL_Color color);
  static void buildSmpte75Bars(DecodedFrame& frame);       // SMPTE 75% color bars
  static void buildCrosshatch(DecodedFrame& frame, int phaseX = 0, int phaseY = 0);   // crosshatch grid
  static void buildCheckerboard(DecodedFrame& frame, int phaseX = 0, int phaseY = 0); // checkerboard
  static void buildPocketTest(DecodedFrame& frame, double t, int forcedScene = -1);    // animated pixel art scene
  static void buildPocketTestCard(DecodedFrame& frame, double t);                      // PM5544-style card: bouncing scene porthole
  static void buildTestBars(DecodedFrame& frame, double t);                            // testsrc2-style motion-diagnostics bars
  static void buildTestClock(DecodedFrame& frame, double t);
  // A/V SYNC (av-sync): the broadcast flash-and-beep card. Once a wall-clock
  // second the whole picture is white for one frame (three at every tenth
  // second) while queueAvSyncAudio plays a 1 kHz burst on every channel for
  // the same time; L and R then each play an ident tone of their own. Around
  // it: timecode, a frame counter, a row of one cell per frame, a sweep, and
  // the EBU R37 / ITU-R BT.1359 tolerance scale the A/V SYNC analyser reads
  // against. `fps` is the rate the frames are made at (the output's).
  static void buildAvSync(DecodedFrame& frame, double t, double fps);
  // The A/V SYNC card's timing, shared by the picture and the sound so the
  // two cannot disagree: how many frames the flash (and burst) lasts at
  // second `second`, and the ident windows within a second.
  static int avSyncFlashFrames(long long second) { return second % 10 == 0 ? 3 : 1; }
  static constexpr double kAvSyncIdentL0 = 0.40, kAvSyncIdentL1 = 0.55;
  static constexpr double kAvSyncIdentR0 = 0.65, kAvSyncIdentR1 = 0.80;
  static constexpr double kAvSyncBurstHz = 1000.0, kAvSyncIdentLHz = 500.0, kAvSyncIdentRHz = 2000.0;
  // The rate patterns are being made at (rebuildPatternFrame's refresh), for
  // a card that counts frames; 60 until an output says otherwise.
  static std::atomic<double> patternFrameRate_;
  // How long the last pattern frame actually took to come round: a 4K card
  // on a busy desk is made slower than the output's rate, and a flash one
  // output frame long would then fall between two made frames and be lost.
  static std::atomic<double> patternFrameInterval_;
  // Pocket's Magic 8 Ball: `since` = seconds since the shake, `pick` = the answer (core/magic_8_ball.hpp).
  static void buildMagic8Ball(DecodedFrame& frame, double since, std::uint32_t pick);
  // Pure function of the clock: the hearth replays a fixed window of its own
  // history each frame rather than carrying state, so any frame renders alone
  // and identically -- see the note in the builder.
  static void buildFiresideWindow(DecodedFrame& frame, double t, int view);
  static void buildPortal(DecodedFrame& frame, double t, const PortalSettings& settings);
  static void buildFireside(DecodedFrame& frame, double t,
                            double intensity = 1.0, int sparks = 34, int view = 0);

  // -- Engineering patterns ----------------------------------------------------
  //
  // The set Deckboy's own LED page generates in a browser. It drew twelve
  // charts the app could not, which is the wrong way round: the site is the
  // advert and the app is the product. Every one is a pure function of the
  // raster, so they dump, diff and bench like any other pattern.
  //
  // A shared 3x5 glyph routine, because the same font was already a lambda
  // inside buildTestClock AND buildFrameCount and a third copy is how two
  // definitions of one function start.
  static int patternGlyphWidth(std::size_t chars, int scale);
  static void drawPatternGlyphs(DecodedFrame& frame, int x, int y,
                                const std::string& text, int scale, SDL_Color color);
  // panelW/panelH are the LED tile size in pixels -- 128x128 is the common
  // one, but a wall that is not made of those is exactly the wall that needs
  // the map.
  // `t` < 0 is the plain map; t >= 0 the animated one (panel-map-motion).
  static void buildPanelMap(DecodedFrame& frame, int panelW, int panelH, double t = -1.0);
  static void buildMoire(DecodedFrame& frame);
  static void buildDarkDetail(DecodedFrame& frame);
  static void buildUniformity(DecodedFrame& frame);
  static void buildBandingRamps(DecodedFrame& frame);
  static void buildSafeAreas(DecodedFrame& frame);
  static void buildBoresight(DecodedFrame& frame);
  static void buildPluge(DecodedFrame& frame);
  static void buildGreyscaleSteps(DecodedFrame& frame);
  static void buildConvergence(DecodedFrame& frame);
  static void buildMultiburst(DecodedFrame& frame);
  static void buildWindowPattern(DecodedFrame& frame, int percent);
  void syncPixelEffectsFromCue();   // colour/key edits reach EVERY view, not just the preview
  static void buildFrameCount(DecodedFrame& frame, double t, bool emojiBackdrop = false);                           // drop/duplicate + latency counter
  static void drawPocketTestCardStatic(DecodedFrame& frame);                           // cacheable layer: grid, bands, patches, border, crosshair
  static void drawPocketTestCard(DecodedFrame& frame, const DecodedFrame& sceneFrame,
                                 double t, int scene);                                 // dynamic layer: sweep, ball, shimmer, beacon, ID

  // -- State: core references --------------------------------------------------
  SDL_Renderer* outputRenderer_ = nullptr;  // SDL renderer for texture upload and blit
  // Device-bound SDL3 stream for PCM output. NOT owned — the app opens and
  // destroys it. The audio decode thread writes to it while the main thread can
  // swap or detach it (device change, deck teardown), so those two operations
  // are serialized by audioStreamMutex_; see detachAudioDevice().
  // Tone generator state. Lives across pump calls so the waveform is
  // continuous -- restarting the phase every block would click audibly.
  double tonePhase_ = 0.0;
  void startMicCapture(const Cue& cue);
  void stopMicCapture();
  void micThreadMain(std::string device, bool testSignal);
  SDL_AudioStream* micStream_ = nullptr;
  std::thread micThread_;
  std::atomic<bool> micRun_ {false};
  std::atomic<bool> micLive_ {false};          // the transport is playing
  std::atomic<float> micPeak_ {0.0f};
  std::atomic<bool> micClipped_ {false};
  std::atomic<int> micLatencyMs_ {0};
  std::atomic<int> micDriftPpm_ {0};
  std::atomic<int> micUnderruns_ {0};
  // Gaps in the sound (audioUnderruns). watch: set each tick while a gap
  // would be one (playing, primed, not at the end, the device not muted);
  // starved: the last request came up short, so a long gap counts once.
  std::atomic<std::uint64_t> audioUnderruns_ {0};
  std::atomic<bool> audioUnderrunWatch_ {false};
  std::atomic<bool> audioUnderrunStarved_ {false};
  static void SDLCALL onAudioStreamGet(void* userdata, SDL_AudioStream* stream, int additional, int total);
  std::atomic<int> micDropped_ {0};
  std::atomic<int> micChannel_ {0};
  std::atomic<double> micReleaseSeconds_ {0.0};
  std::atomic<bool> micReleaseDone_ {false};
  mutable std::mutex micInfoMutex_;
  std::string micDefaultDevice_;               // micInfoMutex_
  std::string micDeviceInUse_;                 // micInfoMutex_
  std::string micError_;                       // micInfoMutex_
  // The drift last learned, and on which input: the next take of the same
  // mic starts corrected instead of spending twenty seconds finding it.
  std::string micDriftDevice_;                 // micInfoMutex_
  double micDriftLearned_ = 0.0;               // micInfoMutex_
  // The sting's own clock and phase. Advanced on the audio thread, reset when
  // the cue is taken -- see loadCue.
  double stingElapsed_ = 0.0;
  // The Voice cue's speech: the shared render (the cache owns it too), the key
  // it was made for, whether this engine has taken it up yet, and where in it
  // the audio feed is. Main thread only.
  std::shared_ptr<VoiceRender> voiceJob_;
  std::string voiceKey_;
  bool voiceAttached_ = false;
  std::size_t voicePos_ = 0;
  void beginVoice(const Cue& cue);
  void attachVoice();
  double stingPhase_ = 0.0;
  double toneSweepSeconds_ = 0.0;
  int toneIdentifyChannel_ = 0;
  std::uint32_t toneSeed_ = 0x1234567u;
  // Voss-McCartney pink rows, kept as plain members: the algorithm needs no
  // type of its own and a pimpl here would buy nothing.
  double tonePinkRows_[16] = {};
  double tonePinkRunning_ = 0.0;
  std::uint32_t tonePinkCounter_ = 0;
  // The last fraction of a second of generated audio, kept so the card can
  // draw what was ACTUALLY emitted rather than re-deriving it and possibly
  // drawing something the operator is not hearing.
  // Fed by BOTH the tone generator and the decode path (see pushScopeSamples),
  // so an audio cue's visualiser draws the same signal a tone card does.
  std::vector<std::int16_t> toneScopeL_;
  std::vector<std::int16_t> toneScopeR_;
  std::size_t toneScopePos_ = 0;
  mutable std::mutex scopeMutex_;
  void pushScopeSamples(const std::int16_t* interleaved, std::size_t frames,
                        int channels);
  // FDS voice state. Phases are kept in the 0..64 and 0..32 table domains
  // rather than radians, because that is how the hardware addresses them and
  // it keeps the wrap arithmetic exact.
  double fdsCarrierPhase_ = 0.0;
  double fdsModPhase_ = 0.0;
  double fdsModAccum_ = 0.0;
  double fdsEnvSeconds_ = 0.0;
  // Wavetables, rebuilt only when the operator changes carrier or modulator.
  double fdsCarrierTable_[64] = {};
  double fdsModTable_[32] = {};
  int fdsCachedCarrier_ = -1;
  int fdsCachedModulator_ = -1;
  bool fdsTablesValid_ = false;
  // 2A03 state. The LFSR seeds to 1 because a zero register never leaves zero
  // -- the hardware powers up with bit 0 set for the same reason.
  double nesPhase_ = 0.0;
  // One-pole DC blocker on the chip voice's output; see nesNextSample.
  double chipDcPrevIn_ = 0.0;
  double chipDcPrevOut_ = 0.0;
  double nesNoiseAccum_ = 0.0;
  unsigned nesLfsr_ = 1u;
  bool chipGated_ = false;      // a keyboard has taken over from the cue's own pitch
  bool chipGateOpen_ = false;   // a key is currently down
  double chipNoteHz_ = 0.0;     // the note being held
  double chipVelocity_ = 1.0;
  double chipReleaseLevel_ = 0.0;   // level at the moment the key was released
  // Previous video-synth frame, for the feedback path. Kept as RGBA at the
  // output raster; reallocated only when the raster changes.
  std::vector<std::uint8_t> vsynthPrev_;
  // Persistent working buffers. These were allocated fresh every frame -- the
  // low-res raster, and an 8MB copy of the whole output for the CRT pass.
  // Reused now, so a steady-state frame allocates nothing.
  std::vector<std::uint8_t> vsynthSmall_;
  std::vector<std::uint8_t> vsynthCrtSrc_;
  // Imported sprite sheet, decoded once and sliced into tiles. Cached by path
  // and tile size: decoding is a synchronous ffmpeg call, fine as a one-off
  // when the operator picks a sheet and unacceptable per frame.
  std::string spriteSheetLoaded_;
  int spriteSheetTileW_ = 0;
  int spriteSheetTileH_ = 0;
  int spriteSheetCols_ = 0;
  int spriteSheetRows_ = 0;
  int spriteSheetW_ = 0;
  int spriteSheetH_ = 0;
  std::vector<std::uint8_t> spriteSheetRgba_;
  // Mean brightness per tile, so a tile can be chosen by density the same way
  // a glyph is. Blank tiles are excluded -- a sheet is mostly empty space and
  // picking those would just punch holes in the picture.
  std::vector<std::pair<int, int>> spriteTilesByLuma_;   // {luma, tileIndex}
 int vsynthPrevW_ = 0;
  int vsynthPrevH_ = 0;
  double vsynthRotation_ = 0.0;
  double vsynthLastSeconds_ = 0.0;   // for a real dt, not a per-frame step
  double vsynthTime_ = 0.0;          // its pattern's clock, speed x elapsed time added up (not wall x speed)
  double lastVideoSynthSeconds_ = 0.0;   // display-rate limiter
  ExternalAudioSink externalSink_;   // guarded by audioStreamMutex_
  // Audio the sink could not take yet. Carried rather than dropped or waited
  // on; see putAudioToStream for why waiting here is not an option. Cleared
  // with the rest of the queue (clearAudio), or a stop left it to play at the
  // start of the next cue.
  std::vector<std::int16_t> pendingSinkAudio_;
  // The pause last asked of the output, so a sink armed mid-cue starts in
  // step with the transport. Under audioStreamMutex_.
  bool outputPaused_ = true;
  SDL_AudioStream* audioStream_ = nullptr;
  // ── EXTRA DESTINATIONS ────────────────────────────────────────────────
  //
  // The same finished audio, written to more devices. Atomic pointers because
  // the audio thread reads them and the main thread installs them; a fixed
  // array because the audio thread must not touch a vector that can
  // reallocate underneath it.
  //
  // Seven, so a deck can reach eight devices in total. Past that the limit is
  // the machine's, not ours, and nobody has eight interfaces and one cue.
  static constexpr int kMaxExtraAudioOuts = 7;
  static_assert(kMaxAudioDestinations == kMaxExtraAudioOuts + 1, "destinations are the main and the extras");
  std::array<std::atomic<SDL_AudioStream*>, kMaxExtraAudioOuts> extraAudioStreams_ {};
  // In the patch, each extra has a width and gains of its own (an SDL stream
  // is eight channels at most). Zero channels is the old way: the same buffer
  // the main stream gets.
  static constexpr int kMaxExtraMatrixChannels = 8;
  std::array<std::atomic<int>, kMaxExtraAudioOuts> extraChannels_ {};
  std::array<std::array<std::atomic<float>, kAudioMatrixSources * kMaxExtraMatrixChannels>, kMaxExtraAudioOuts>
    extraMatrixGain_ {};
  std::atomic<bool> patchRoutingActive_ {false};
  PatchRouting patchRouting_;                // main thread only; see setPatchRouting
  std::string patchCapturePrefix_;           // tests only, under audioStreamMutex_
  std::array<std::FILE*, 9> patchCaptureFiles_ {};
  void capturePatchBuffer(int dest, const std::int16_t* data, std::size_t frames, int channels);
  void publishPatchGains(const Cue* cue);    // main thread: routing + cue matrix -> the atomics
  void queuePatched(const std::vector<std::int16_t>& stereo, int sourceChannels = 2);   // audio thread, under the lock
  // `applied`, when given, is what the last buffer ended on (the same layout
  // as the gains): each gain glides from there to its new value across this
  // buffer and is left there, so a moving sound or a changed crosspoint never
  // steps -- a step in a gain is a click.
  static void mixThroughGains(const std::int16_t* stereo, std::size_t frames, int channels,
                              const std::atomic<float>* gainL, const std::atomic<float>* gainR,
                              std::int16_t* out, int sourceChannels = 2, float* applied = nullptr);
  // PER-SPEAKER DELAY, for object audio: each destination channel held back
  // by how much further its speaker is from the sound than the nearest one,
  // so the nearest is heard first and the ear places the sound there (the
  // precedence effect). The main thread publishes a target in samples per
  // channel; the audio thread, under the lock, crossfades from the old delay
  // to the new one over kSpeakerDelayFadeSeconds rather than sliding it, so a
  // moving sound never clicks and never bends in pitch.
  static constexpr double kSpeakerDelayMaxSeconds = 0.1;     // 34 metres of extra path
  static constexpr double kSpeakerDelayFadeSeconds = 0.03;
  static constexpr double kSpeedOfSound = 343.0;             // metres a second, at 20 C
  struct SpeakerDelayLine {
    std::vector<float> ring;
    std::size_t write = 0;
    int current = 0;      // samples
    int from = 0;         // the delay being faded out
    int fadeLeft = 0;     // samples of the crossfade still to go
    int silentRun = 0;    // samples of silence in a row just written
  };
  std::array<std::array<std::atomic<int>, kMaxAudioMatrixOuts>, kMaxAudioDestinations> speakerDelayTarget_ {};
  std::array<std::vector<SpeakerDelayLine>, kMaxAudioDestinations> speakerDelayLines_;   // audio thread
  std::atomic<bool> speakerDelayOn_ {false};
  void applySpeakerDelays(int dest, std::int16_t* data, std::size_t frames, int channels);
public:
  // The delay a destination channel is set to now, in samples (tests, reports).
  int speakerDelaySamples(int dest, int channel) const {
    if (dest < 0 || dest >= kMaxAudioDestinations || channel < 0 || channel >= kMaxAudioMatrixOuts) return 0;
    return speakerDelayTarget_[static_cast<std::size_t>(dest)][static_cast<std::size_t>(channel)].load(
      std::memory_order_relaxed);
  }
private:
  // The gains each buffer last ended on: the audio thread's own, under the lock.
  std::array<float, kAudioMatrixSources * kMaxAudioMatrixOuts> appliedMatrixGain_ {};
  std::array<std::array<float, kAudioMatrixSources * kMaxExtraMatrixChannels>, kMaxExtraAudioOuts>
    appliedExtraGain_ {};
  // The monitor, and the two gates. Muted by default both ways round: a deck
  // that has never been told it is monitored must not arrive in somebody's
  // headphones, and a deck that has never been muted must still reach the
  // room exactly as it always did.
  std::atomic<SDL_AudioStream*> monitorStream_ {nullptr};
  std::atomic<bool> monitorMuted_ {true};
  std::atomic<bool> mainDeviceMuted_ {false};
  std::mutex audioStreamMutex_;
  CuePathResolver cuePathResolver_;          // optional path transform callback
  // The engine OWNS a snapshot of the loaded cue. activeCue_ points at
  // activeCueSnapshot_ (or nullptr) — never into Deck::cues, whose vector
  // reallocates on import and shifts on delete while decode threads and the
  // render path are still reading. The app refreshes the snapshot via
  // syncActiveCueSnapshot() / refreshActiveCueRuntime() after edits.
  std::optional<Cue> activeCueSnapshot_;
  std::optional<Cue> outgoingCueSnapshot_;
  const Cue* activeCue_ = nullptr;           // points at activeCueSnapshot_, or nullptr

  // -- State: video frame texture ----------------------------------------------
  SDL_Texture* texture_ = nullptr;           // GPU texture for the current frame
  mutable std::uint64_t blankFrames_ = 0;    // asks answered with no picture at all
  // THE OUTGOING PICTURE, HELD.
  //
  // loadCue drops displayFrame_ the moment a new cue is racked, and the
  // compositor reads exactly that -- so between the drop and the incoming
  // cue's first decoded frame there is nothing to draw. On video you rarely
  // catch it; on a slide deck, where every page is decoded fresh, it is a
  // black frame between every slide.
  //
  // The old frame moves here instead and currentFrame() keeps handing it out
  // until the new one lands. Bounded, because a cue that never produces a
  // frame must not leave the previous slide up for the rest of the show.
  std::optional<DecodedFrame> heldFrame_;
  std::chrono::steady_clock::time_point heldFrameSince_;
  // When the current cue was taken. A held still has no position to read, so
  // this is the only clock its fade-in can ride -- see fadeRidePositionSeconds.
  std::chrono::steady_clock::time_point cueTakenAt_{};
  // What the operator asked for when this cue was taken, kept alongside the
  // held frame so the compositor can honour it.
  double outgoingSeconds_ = 0.0;
  double outgoingKeepFloor_ = 0.0;   // the slowest output's own transition (setOutgoingKeepFloor)
  deckboy::matte_wipe::Settings matteTakeSettings_;
  std::shared_ptr<const deckboy::matte_wipe::Asset> matteTakeAsset_;
  std::uint64_t matteTakeGeneration_=0,matteSampleFrame_=~std::uint64_t(0);
  double matteElapsed_=0,matteDelta_=0;
  deckboy::isf::Date matteDate_{};
  TransitionStyle outgoingStyle_ = TransitionStyle::Cut;
  // True while heldFrame_ is fed from an outgoing tail (beginLiveOutgoing);
  // cleared by every take, which starts the held frame afresh.
  bool liveOutgoing_ = false;
  // STOP's fade (beginStopFade): when it began, 0 for none, and how long the
  // picture and the sound take. The audio thread reads the sound's.
  std::atomic<std::int64_t> stopFadeStartNs_ {0};
  std::atomic<std::int64_t> stopFadePictureNs_ {0};
  std::atomic<std::int64_t> stopFadeSoundNs_ {0};
  double stopFadeGain(const std::atomic<std::int64_t>& lengthNs) const;
  // The tail's sound fade (beginTailFade), read by the audio thread. Steady-
  // clock nanoseconds; a length of 0 means no fade, which is every engine
  // that is not a tail.
  std::atomic<std::int64_t> tailFadeStartNs_ {0};
  std::atomic<std::int64_t> tailFadeLengthNs_ {0};
  // Where a held tail's fade stands (0..1 of it), or -1 when it runs.
  std::atomic<double> tailFadeHeldAt_ {-1.0};
  double tailFadeProgressAtNs(std::int64_t ns) const;
  std::atomic<bool> audioTapMuted_ {false};
  double tailFadeGainAtNs(std::int64_t ns) const;
  int textureWidth_ = 0;                     // texture dimensions (match decoded frame)
  int textureHeight_ = 0;
  Uint32 textureFormat_ = 0;                 // SDL pixel format of the live texture (0 if none)

  // -- State: transition (crossfade / dip-to-black) ----------------------------
  SDL_Texture* transitionTexture_ = nullptr; // snapshot of the outgoing cue's last frame
  // The incoming picture drawn once into a layer the size of the target, for
  // a transition that reveals it through a shape (Iris). Own-texture path only.
  SDL_Texture* transitionLayer_ = nullptr;
  int transitionLayerW_ = 0, transitionLayerH_ = 0;
  int transitionTextureWidth_ = 0;
  int transitionTextureHeight_ = 0;
  bool transitionActive_ = false;            // true while a transition is in progress
  bool transitionWaitingForFirstFrame_ = false; // wait for incoming cue's first frame before starting blend
  double transitionDurationSeconds_ = 0.0;
  TransitionStyle transitionStyle_ = TransitionStyle::Cut;
  float transitionSourceGain_ = 1.0f;       // outgoing cue's opacity at transition start

  // The OUTGOING cue's geometry, captured in beginTransition() alongside
  // transitionTexture_. loadCue() overwrites scaleMode_/outputScaleX_/etc.
  // (below) with the INCOMING cue's values immediately after beginTransition()
  // returns, so drawTransitionOverlay must not read those live fields for the
  // snapshot it is fading out — that was the bug: an outgoing cue letterboxed
  // to fit would snap to the incoming cue's scale/crop the instant the
  // transition started, not when it finished. drawTextureFitted's
  // useOutgoingGeometry flag selects this block instead.
  float transitionScaleX_ = 1.0f;
  float transitionScaleY_ = 1.0f;
  ScaleMode transitionScaleMode_ = ScaleMode::Fit;
  float transitionOffsetX_ = 0.0f;
  float transitionOffsetY_ = 0.0f;
  float transitionRotationDegrees_ = 0.0f;
  float transitionCropLeft_ = 0.0f;
  float transitionCropRight_ = 0.0f;
  float transitionCropTop_ = 0.0f;
  float transitionCropBottom_ = 0.0f;

  // -- State: per-cue geometry (copied from Cue on load) -----------------------
  float outputScaleX_ = 1.0f;
  float outputScaleY_ = 1.0f;
  ScaleMode scaleMode_ = ScaleMode::Fit;
  float outputOffsetX_ = 0.0f;
  float outputOffsetY_ = 0.0f;
  float outputRotationDegrees_ = 0.0f;
  bool flipHorizontal_ = false, flipVertical_ = false;              // the live cue's flip
  bool transitionFlipHorizontal_ = false, transitionFlipVertical_ = false;   // the outgoing cue's
  decltype(Cue::geometryLfo) transitionGeoLfo_ {};   // the outgoing cue's geometry LFOs, kept running
  bool transitionHasGeoLfo_ = false;
  // The outgoing cue's layer styles, at the moment the transition began, so
  // a styled picture keeps its border and shadow while it fades out.
  deckboy::style::LayerStyle transitionLayerStyle_ {};
  float cropLeft_ = 0.0f;
  float cropRight_ = 0.0f;
  float cropTop_ = 0.0f;
  float cropBottom_ = 0.0f;

  // -- State: per-cue pixel effects (copied from Cue on load) ------------------
  bool chromaKeyEnabled_ = false;
  SDL_Color chromaKeyColor_ {0, 255, 0, 255};
  float chromaKeyTolerance_ = 60.0f;
  float chromaKeySoftness_ = 20.0f;
  float brightness_ = 1.0f;
  float contrast_ = 1.0f;
  float saturation_ = 1.0f;
  float hueShift_ = 0.0f;
  std::vector<std::uint8_t> keyedPixelsScratch_; // scratch buffer for chroma key processing

  // -- State: pause points (auto-pause at specific timecodes) ------------------
  std::vector<double> pausePoints_;          // sorted list of pause timecodes
  size_t nextPausePointIdx_ = 0;             // index of the next pause point to check

  // -- State: transition timing ------------------------------------------------
  std::chrono::steady_clock::time_point transitionStartedAt_ = std::chrono::steady_clock::now();
  // The T-bar: held, and how far into the transition it was held (seconds).
  bool tbarHeld_ = false;
  double tbarElapsed_ = 0.0;
  // Seconds into the engine's own transition (0 while it waits for the
  // incoming picture), or where the T-bar holds it.
  double transitionElapsed() const {
    if (tbarHeld_) return tbarElapsed_;
    if (transitionWaitingForFirstFrame_) return 0.0;
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - transitionStartedAt_).count();
  }
  // Seconds since the outgoing frame was held, or where the T-bar holds it.
  bool sourceAwaiting_ = false;   // a source taken on air, before its first frame (update)
  std::chrono::steady_clock::time_point sourceAwaitSince_ {};
  double heldElapsed() const {
    if (tbarHeld_) return tbarElapsed_;
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - heldFrameSince_).count();
  }

  // -- State: audio ------------------------------------------------------------
  std::atomic<float> volume_ {1.0f};         // playback volume (0–1, thread-safe)
  std::atomic<float> masterGain_ {1.0f};     // show master volume (0–2, thread-safe)
  std::atomic<float> deckEqLowDb_ {0.0f};    // the deck's isolator (setDeckEq)
  std::atomic<float> deckEqMidDb_ {0.0f};
  std::atomic<float> deckEqHighDb_ {0.0f};
  // On whichever thread makes this deck's sound: the decoder's, or the tick for
  // the tracker's song, which has no decoder.
  deckboy::core::djmix::Isolator deckEq_;
  static_assert(deckboy::core::djmix::kMaxChannels >= kMaxCueAudioSources, "the deck EQ must reach every channel a cue can have");
  bool deckEqWanted();
  void runDeckEq(std::size_t frames, int channels);

  // -- State: transport --------------------------------------------------------
  TransportState state_ = TransportState::Stopped;
  double currentPosition_ = 0.0;            // current playback position (seconds)
  double pausedPosition_ = 0.0;             // position at last pause (for resume)
  double playbackStartPosition_ = 0.0;      // position when play() was called
  double nextStartOffset_ = 0.0;            // setNextStartOffset, consumed by loadCue
  bool halfRateIsAllAnyoneSees() const;
  double lastCloseMs_ = 0.0;                // lastCloseMs()
  double duration_ = 0.0;                   // effective duration (outPoint - inPoint)
  double cueInPointSeconds_ = 0.0;          // trim start (from Cue::inPointSeconds)
  double cueOutPointSeconds_ = 0.0;         // trim end (from Cue::outPointSeconds)
  double frameRate_ = 30.0;                 // decode frame rate (from Cue::fps)
  double playbackSpeed_ = 1.0;              // speed multiplier (from Cue::playbackSpeed)
  // TAPE SPEED (setTapeSpeed), on top of playbackSpeed_, which keeps the pitch
  // (atempo) and restarts decode. This one changes nothing upstream: every
  // stream the deck writes plays at it (SDL's frequency ratio), the picture
  // clock runs at it, and the tap resamples by it so a recording hears what
  // the room hears. The audio clock needs nothing: it counts frames the
  // device has taken, and a frame means the same moment at any ratio.
  double playerSpeed_ = 0.0; // runtime player control, reset on TAKE
  bool playerTapeMode_ = true;
  bool previewEditsStaged_ = false;
  double tapeSpeed_ = 1.0;
  // What the streams are told: on the platter the speed is already in the samples.
  double streamRatio() const { return vinylEngaged_ ? 1.0 : tapeSpeed_; }
  std::unique_ptr<deckboy::engine::ScratchDeck> scratch_;
  bool vinylEngaged_ = false;
  std::shared_ptr<deckboy::vinyl::Platter::Lead> vinylLead_;
  std::uint64_t vinylLapsSeen_ = 0;
  std::uint64_t vinylFrames_ = 0;
  static constexpr std::uint64_t kVinylFrameBase = std::uint64_t {1} << 48;   // never a decoder's number
  bool putOnVinyl();
  void putVinylAway();
  void dropQueuedAudio();
  void vinylAudioThread();
  void updateVinyl();
  std::atomic<double> tapeSpeedAudio_ {1.0};   // the same, for the tap on the audio thread
  // tapeSpeed_ is the product of these two: the operator's (setTapeSpeed) and
  // lock-to-screen's trim (set by the cadence scheduler), which never shows as a speed.
  double userTapeSpeed_ = 1.0;
  double screenLockTrim_ = 1.0;
  // Lock-to-screen's loop (update()): the clock error, smoothed; the integral,
  // which becomes the trim the screen needs; the measured ratio's trim, which
  // only says where the integral starts; how long the integral has sat at its
  // limit; and a screen found out of reach, let go until the rate changes.
  double screenLockError_ = 0.0;
  double screenLockIntegral_ = 0.0;
  double screenLockBase_ = 1.0;
  bool screenLockBaseValid_ = false;
  int screenLockPinned_ = 0;
  bool screenLockEngaged_ = false;
  bool screenLockOutOfReach_ = false;
  void resetScreenLock();
  std::uint64_t cadenceSkips_ = 0;
  std::uint64_t cadenceHolds_ = 0;
  void applyEffectiveTapeSpeed(double speed);
  // The tap's resampler (tapAtTapeSpeed): audio threads only, one at a time.
  SDL_AudioStream* tapConverter_ = nullptr;
  int tapConverterRate_ = 0;
  bool tapConverterLive_ = false;
  void applyTapeRatio();
  std::vector<std::int16_t> tapAtTapeSpeed(std::vector<std::int16_t> block);
  std::chrono::steady_clock::time_point playbackClockStart_ = std::chrono::steady_clock::now(); // wall-clock reference for position()

  // -- State: frame pipeline (decode thread → main thread) ---------------------
#if defined(DECKBOY_EXPERIMENTAL_REGION_MASKS)
  void resetVisualRegionSource() {
    static std::atomic<std::uint64_t> next{1};
    visualRegionSource_ = next.fetch_add(1, std::memory_order_relaxed);
    visualRegionReady_ = false;
    visualRegionSerial_ = 0;
  }
  std::uint64_t visualRegionSource_ = 0, visualRegionSerial_ = 0;
  bool visualRegionReady_ = false;
#endif
  std::optional<DecodedFrame> displayFrame_; // the frame currently being rendered
  std::uint64_t lastRenderedFrameIndex_ = static_cast<std::uint64_t>(-1); // dedup detection
  // The cadence scheduler (see "WHICH FRAME THIS TICK"): how often update()
  // runs, and where the picture is in clip frames, advanced per tick.
  std::chrono::steady_clock::time_point frameTickPrevAt_ {};
  bool frameTickValid_ = false;
  double tickIntervalAvg_ = 0.0;
  static constexpr int kTickIntervals = 128;
  std::array<double, kTickIntervals> tickIntervals_ {};
  int tickIntervalNext_ = 0;
  int tickSamples_ = 0;
  bool cadenceActive_ = false;
  bool cadenceSnapped_ = false;
  double cadenceRatio_ = 0.0;
  double cadencePhase_ = 0.0;
  deckboy::core::CadenceCorrection cadenceCorrection_;
  std::mutex frameMutex_;                    // protects frameQueue_ (shared between decode and main threads)
  std::deque<DecodedFrame> frameQueue_;      // decoded frames waiting to be displayed (max kMaxVideoFrames)

  // -- State: subprocess handles -----------------------------------------------
  ChildProcess videoProcess_;                // ffmpeg video decode subprocess
  ChildProcess audioProcess_;                // ffmpeg audio decode subprocess
  ChildProcess imageProcess_;                // ffmpeg single-frame decode subprocess (stills)

  // -- State: decode threads ---------------------------------------------------
  std::thread videoThread_;                  // reads raw frames from videoProcess_.readFd
  std::thread audioThread_;                  // reads PCM samples from audioProcess_.readFd
  std::thread imageThread_;                  // decodes a single still frame asynchronously
  std::mutex imageMutex_;                    // protects pendingImageFrame_
  std::optional<DecodedFrame> pendingImageFrame_; // still frame waiting to be consumed by main thread
  std::atomic<bool> imageFramePending_ {false};   // flag: pendingImageFrame_ is ready
  // A still decode that produces no frame (unsupported format — e.g. HEIC on an
  // ffmpeg without HEIF demux — or a corrupt/truncated file) used to fail
  // SILENTLY: the cue loaded and simply showed nothing, forever. imageDecodeFailed_
  // latches a genuine failure so the app can tell the operator. imageCancelRequested_
  // suppresses the latch when the decode was killed on purpose by a cue switch
  // (which also makes the pipe read fail), so a normal retake never false-alarms.
  std::atomic<bool> imageDecodeFailed_ {false};
  std::atomic<bool> imageCancelRequested_ {false};

  // -- State: audio tap --------------------------------------------------------
  AudioTapCallback audioTap_;                // callback for waveform/VU meter display

  // -- State: audio playback clock ----------------------------------------------
  // Video position runs on the wall clock; audio free-runs from the ffmpeg
  // pipe into the SDL queue. Their clocks drift (audio device clock !=
  // steady_clock, VFR sources, scheduler stalls). The audio thread counts
  // sample frames it queues; update() derives the audio playback clock
  // (queued − still-buffered) and re-anchors video position when drift
  // exceeds a threshold — audio is the master, as in any playout engine.
  std::atomic<std::uint64_t> audioFramesQueued_ {0};  // stereo frames queued to SDL this decode run
  double audioClockStartSeconds_ = 0.0;               // cue position where the audio pipe started
  bool audioClockValid_ = false;                      // audio pipe live for this cue (not a live stream)
  double lastAudioClockSeconds_ = -1.0;               // last observed audio clock (stall detection)
  // The picture clock's rate trim and the smoothed picture-minus-sound error
  // it steers by (see the audio-master correction in update()). Main thread.
  // ZERO-COPY DISPLAY ON LINUX (Deckboy Mini on a Raspberry Pi): the decoder
  // hands over its own buffers and the renderer imports them instead of the
  // frame being read out. Off unless the owner turns it on AND the renderer
  // can import (asked once, on the thread that owns the GL context).
  bool zeroCopyImport_ = false;
  int zeroCopyImportCapable_ = -1;     // -1 not asked yet
  bool textureImported_ = false;       // texture_ belongs to the importer
#if defined(__linux__) && DECKBOY_INPROC_DECODE
  std::unique_ptr<deckboy::engine::DrmPrimeImporter, deckboy::engine::DrmPrimeImporterDeleter> drmImporter_;
#endif
  double clockTrim_ = 1.0;
  double clockDriftFiltered_ = 0.0;
  bool clockDriftPrimed_ = false;
  // When the picture went more than kAvStepDriftSeconds off the sound clock,
  // the same side all along (0 = it is not); see the step in update().
  Uint64 clockDriftOverSinceMs_ = 0;
  std::uint64_t avStepCount_ = 0;
  double avLastStepMs_ = 0.0;
  std::uint64_t avBreakCount_ = 0;
  double avLastBreakMs_ = 0.0;
  double clockDriftFast_ = 0.0;   // the error smoothed over 0.1 s, for the step
  bool clockDriftFastPrimed_ = false;
  std::chrono::steady_clock::time_point clockDriftFastTick_{};
  int clockDriftOverSign_ = 0;
  std::chrono::steady_clock::time_point clockDriftLastTick_ {};
  // Frames sitting in the operator's audio delay line: counted by
  // audioFramesQueued_ but not yet handed to the device, so the video clock
  // has to subtract them as well as the device's own queue. An atomic mirror
  // because the FIFO belongs to the decode thread and the clock is read on
  // the main one.
  std::atomic<std::uint64_t> audioDelayHeldFrames_{0};

  // ── PLAYHEAD DISCONTINUITY DETECTOR ───────────────────────────────────────
  //
  // Freeze-then-rush is the playhead jumping, not the decoder stalling: the
  // frame loop dumps everything up to the new target in one tick and then
  // waits. These count the jumps so the fault can be measured instead of
  // watched for.
  //
  // Only DELIBERATE moves are excused -- a take, a seek, a loop wrap -- and
  // those set avJumpExpected_ so the next tick is not counted.
  std::uint64_t avJumpCount_ = 0;             // jumps since the last reset
  double avJumpWorstSeconds_ = 0.0;           // largest, signed by magnitude
  double avJumpLastSeconds_ = 0.0;            // the most recent one
  double avJumpPrevPosition_ = -1.0;          // playhead at the previous tick
  std::chrono::steady_clock::time_point avJumpPrevAt_{};   // when that was
  bool avJumpExpected_ = false;               // a deliberate move just happened

  // ── STALL DETECTOR ────────────────────────────────────────────────────────
  //
  // A jump is the playhead moving when it should not; a STALL is the picture
  // not moving when it should. The reported fault is the second one, and it
  // gets worse with repeated transport changes -- which is what a COUNT that
  // survives across takes is for: if the worst gap grows cycle by cycle,
  // something is accumulating.
  std::uint64_t stallCount_ = 0;              // gaps past the threshold
  double stallWorstSeconds_ = 0.0;            // the longest one
  double stallLastSeconds_ = 0.0;             // the most recent
  std::chrono::steady_clock::time_point stallLastAdvanceAt_{};
  bool stallTimingValid_ = false;             // a frame has been shown since play
  // How close to empty the frame queue ran while playing. A stall with a FULL
  // queue is a presentation fault; a stall with an empty one is the decoder
  // not keeping up. Those need opposite fixes, so the reading decides.
  int queueLowWater_ = 9999;

  // ── VIDEO PRIME ───────────────────────────────────────────────────────────
  //
  // The frame queue runs down to one frame in the moment after a take, while
  // the decoder is still opening and seeking; the clock meanwhile started at
  // the take. So the clock is held until there is a cushion, exactly as
  // audioPrimePending_ holds the audio device until there is sound to play.
  //
  // Three of six frames: half the queue, about 125ms at 23.976. Enough to
  // absorb the jitter that was showing as a hold, and small enough that the
  // wait is not itself perceptible.
  static constexpr std::size_t kVideoPrimeFrames = 3;
  static constexpr int kVideoPrimeDeadlineMs = 250;
  bool videoPrimePending_ = false;
  std::chrono::steady_clock::time_point videoPrimeStartedAt_{};
  Uint64 lastAudioClockAdvanceMs_ = 0;                // when the audio clock last moved forward

  // -- State: audio-thread fade mirrors -----------------------------------------
  // The audio thread computes per-sample fade gain. It must not read
  // activeCue_/duration_/suppress flags (plain members mutated by the main
  // thread). These atomics mirror them; syncAudioFadeParams() publishes on
  // load/refresh and once per update() tick as a catch-all.
  std::atomic<double> audioFadeInSeconds_ {0.0};
  std::atomic<double> audioFadeOutSeconds_ {0.0};
  std::atomic<double> audioFadeDuration_ {0.0};
  std::atomic<bool> audioSuppressFadeIn_ {false};
  std::atomic<bool> audioSuppressFadeOut_ {false};
  std::atomic<double> audioCueGain_ {1.0};   // per-cue trim, linear (from Cue::audioGainDb)
  std::atomic<float> audioCuePan_ {0.0f};    // per-cue balance -1..+1
  std::atomic<bool> audioCueMono_ {false};   // per-cue mono downmix
  std::atomic<int> audioDelayMs_ {0};        // chain A/V offset (project-level)
  // Multichannel routing: the SDL stream was opened with this many channels
  // (deck setting); the cue's processed stereo lands on this pair of them.
  // The whole engine pipeline stays stereo — expansion happens only at the
  // final SDL_PutAudioStreamData (putAudioToStream).
  std::atomic<int> audioDeviceChannels_ {2}; // channels the SDL stream expects
  std::atomic<bool> audioMatrixActive_ {false};
  std::array<std::atomic<float>, kAudioMatrixSources * kMaxAudioMatrixOuts>
    audioMatrixGain_ {};
  std::atomic<int> audioCuePairOffset_ {0};  // 0 = outs 1-2, 1 = outs 3-4, ...
  std::deque<std::int16_t> audioDelayFifo_;  // holds processed samples for the delay

  // ── THE TAP RUNS ON PLAYED TIME, NOT QUEUE TIME ──────────────────────────
  //
  // audioTap_ feeds the recorder, the stream writers and NDI. It used to be
  // called the instant samples were handed to the device, while the PICTURE is
  // slaved to the audio clock computed as "queued minus still-buffered" -- what
  // has actually played. So every captured file carried audio ahead of its own
  // picture by the device buffer depth.
  //
  // MEASURED on 2026-09-14, two independent harnesses, sound early by 190-330ms
  // depending on rate -- about seven frames at 25fps. The live output was
  // measured clean in the same session (20ms better than ffplay through an
  // identical capture rig), which is the whole reason this is the right place
  // to fix it: the room hears played audio against the played-audio clock and
  // already agrees. Only the tap was reading from the wrong end of the buffer.
  //
  // So samples are parked here and released only once the device has actually
  // consumed them. Self-correcting: it releases against the device's own
  // reported queue rather than any assumed latency, so it needs no constant.
  std::mutex tapMutex_;
  std::vector<std::int16_t> tapFifo_;         // queued but not yet played
  std::uint64_t tapEmittedFrames_ = 0;        // stereo frames handed to the tap
                                             // (owned by whichever thread queues audio;
                                             // cleared only after threads are joined)
  // -- State: peak limiter (v0.81.5) -------------------------------------------
  // Touched only by the audio thread that is currently queueing (one decode
  // path is live at a time), so these need no synchronisation. limiterGain_
  // persists across chunks to keep the release continuous; reset on load/stop
  // so a new cue never starts ducked by the previous one's transient.
  double limiterGain_ = 1.0;                 // current gain reduction, 1.0 = open
  deckboy::audiofx::TruePeak4x limiterTruePeak_;
  // One per source pair after the first, for a cue that brings in more than
  // two channels (up to kMaxCueAudioSources: eleven more pairs).
  static constexpr int kDiscretePairs = (kMaxCueAudioSources + 1) / 2 - 1;
  std::array<deckboy::audiofx::TruePeak4x, kDiscretePairs> discreteTruePeak_;
  std::array<deckboy::audiofx::AudioEffectState, kDiscretePairs> discreteEffectState_;
  std::vector<double> limiterScratch_;       // gained interleaved stereo, pre-quantise
  std::vector<double> limiterFramePeak_;     // max(|L|,|R|) per frame
  std::deque<std::size_t> limiterWindow_;    // monotonic deque → look-ahead window min

  // -- State: audio effect stack (v0.100) ---------------------------------------
  // The chain is a VECTOR, so it cannot ride an atomic the way gain and pan do.
  // The main thread writes the pending copy under the mutex and bumps the
  // generation; the audio thread compares generations and only takes the lock
  // when the operator has actually changed something -- which is almost never,
  // measured against 48,000 samples a second. It then works from its own copy
  // and touches no shared memory for the rest of the chunk.
  std::mutex audioEffectsMutex_;
  std::vector<deckboy::audiofx::AudioEffect> audioEffectsPending_;  // main thread writes
  std::atomic<std::uint32_t> audioEffectsGeneration_ {0};
  std::vector<deckboy::audiofx::AudioEffect> audioEffectsActive_;   // audio thread only
  std::uint32_t audioEffectsSeen_ = 0;                              // audio thread only
  deckboy::audiofx::AudioEffectState audioEffectState_;             // audio thread only

  // -- State: third-party plugin slots -----------------------------------------
  // A Plugin slot in the chain is somebody else's code, and everything about
  // owning it is about WHICH THREAD does what:
  //
  //   OPENED on the main thread. Loading a module is a LoadLibrary, a factory
  //   walk and the plugin's own initialise; some of them check a licence server.
  //   None of that can happen between two audio buffers.
  //
  //   PROCESSED on the audio thread, through audioPluginsActive_, which is
  //   index-parallel to audioEffectsActive_ so a slot's instance is found
  //   without a lookup.
  //
  //   DESTROYED on the main thread. The audio thread hands an instance it is
  //   done with back through audioPluginRetired_ rather than dropping the last
  //   reference itself -- a plugin's destructor stops threads, frees megabytes
  //   and occasionally closes a window, and a show does not need that happening
  //   between two buffers either.
  // The biggest block a plugin is set up for, and therefore the size the audio
  // is handed to it in. A chunk longer than this is split rather than grown:
  // a plugin refuses a block bigger than it was prepared for, and growing its
  // buffers mid-show is the allocation on the audio thread this whole design
  // is arranged to avoid. 2048 frames is 43ms at 48k -- comfortably more than
  // this engine queues in one go.
  static constexpr int kMaxAudioPluginBlockFrames = 2048;
  using AudioPluginRef =
    std::shared_ptr<deckboy::platform::audioplugin::AudioPluginInstance>;
  std::vector<AudioPluginRef> audioPluginsPending_;   // main writes, under the mutex
  std::vector<std::string> audioPluginPendingIds_;    // main thread only
  std::vector<AudioPluginRef> audioPluginsActive_;    // audio thread only
  std::vector<AudioPluginRef> audioPluginRetired_;    // audio hands back, main frees
  std::vector<float> audioPluginScratch_;             // audio thread only
  bool audioPluginLatencyMoved_ = false;             // main thread: one of them holds the sound back by another amount
  std::atomic<int> audioChainLatencyFrames_ {0};      // what the chain's plugins hold back (audio writes, clock reads)
  std::atomic<bool> audioPluginOverran_ {false};      // a plugin took itself out
  std::string missingAudioPlugin_;                    // main thread only

  // The chain calls back out here for a Plugin slot; see audio_effects.hpp.
  struct AudioPluginHost final : deckboy::audiofx::AudioEffectHost {
    MediaEngine* engine = nullptr;
    bool processPluginSlot(std::size_t index,
                           const deckboy::audiofx::AudioEffect& fx,
                           double* samples, std::size_t frames) override;
  };
  AudioPluginHost audioPluginHost_;

  // -- State: what the deck-aware audio effects read ----------------------------
  // Picture, Placement, Seam, Frame lock and Suspend are the five effects that
  // use something only a cue deck knows. Same contract as the fade mirrors
  // directly above: the audio thread must never touch activeCue_, state_ or a
  // DecodedFrame, so the answers come across as atomics and are assembled into
  // an AudioEffectContext once per chunk.
  std::atomic<float> audioCtxLuma_ {0.5f};        // frame brightness, 0-1
  std::atomic<float> audioCtxMotion_ {0.0f};      // change since the last frame
  std::atomic<bool> audioCtxHasPicture_ {false};  // false = the two above are
                                                  // defaults, do not follow them
  std::atomic<float> audioCtxCenterX_ {0.5f};     // where the picture sits, 0-1
  std::atomic<float> audioCtxCenterY_ {0.5f};
  std::atomic<float> audioCtxCoverage_ {1.0f};    // fraction of the output filled
  std::atomic<double> audioCtxFramePeriod_ {0.0}; // seconds per video frame
  std::atomic<bool> audioCtxHeld_ {false};        // the cue is held
  // The picture AFTER its effects, published from the output compositor by
  // publishPostEffectStats. Ouroboros reads these; see AudioEffectContext.
  std::atomic<float> audioCtxPostLuma_ {0.5f};
  std::atomic<float> audioCtxPostMotion_ {0.0f};
  std::atomic<std::uint64_t> audioCtxPostAtMs_ {0};      // when it was last published
  float postLumaPrev_ = -1.0f;                    // main thread only
  // The deck's sound AFTER its effects, 0-1, with meter ballistics. Read by
  // the picture side's Audio LFO shape, which is the other half of the loop.
  std::atomic<float> programLevel_ {0.0f};
  double programLevelState_ = 0.0;                // audio thread only
  // A decimated mono copy of the played programme audio, for the picture
  // effects that draw with the SOUND rather than with its level. Written by the
  // audio thread and read by whoever is compositing, so it sits behind a mutex
  // and the reader takes a copy rather than holding the lock while it paints.
  static constexpr std::size_t kRecentAudioSamples = 4096;  // ~0.68s at 48k/8
  mutable std::mutex recentAudioMutex_;
  std::vector<float> recentAudio_;
  std::size_t recentAudioWrite_ = 0;
  int recentAudioPhase_ = 0;                      // audio thread only
  // The previous frame's luma, so motion is a difference. Main thread only.
  double pictureStatsPrevLuma_ = -1.0;

  // -- State: decoder lifecycle flags ------------------------------------------
  std::atomic<bool> decoderStop_ {false};    // signal decode threads to exit
  std::atomic<bool> decoderEof_ {false};     // decode threads have reached EOF
  bool reachedEnd_ = false;                  // cue playback has finished
  bool playedToEnd_ = false;                 // see playedToEnd()
  bool devampRequested_ = false;             // let the active loop finish
  std::uint64_t devampExitAfterPass_ = 0;     // absolute pass since TAKE, includes committed lookahead
  deckboy::core::loop_seam::CommitFence loopSeamCommit_;
  bool decodersRunning_ = false;             // decode running for the active cue (main thread)

  // -- State: seamless loops (see "THE LOOP SEAM" in update()) -----------------
  // The in-process decoders go round by themselves at the end of a pass while
  // the engine plays out what they have queued, and the engine wraps its
  // clock at the exact end of the pass. Fixed when the decode starts:
  double loopPassSeconds_ = 0.0;             // one pass, in position space (0 = no seamless loop)
  std::uint64_t loopPassFrames_ = 0;         // video frames in one pass (index space)
  std::uint64_t loopPassAudioFrames_ = 0;    // audio frames in one pass, at the output rate
  // Live:
  std::atomic<bool> loopAtPassEnd_ {false};  // decoders: rewind at the pass end instead of stopping
  std::atomic<std::uint64_t> videoPassesStarted_ {0};  // passes begun after the first, per decode
  std::atomic<std::uint64_t> audioPassesStarted_ {0};
  std::atomic<bool> audioDecodeEnded_ {true};          // the audio thread has stopped producing
  std::uint64_t passesWrapped_ = 0;          // passes the clock has wrapped, per decode
  std::uint64_t indexBase_ = 0;              // frame index of the current pass's first frame
  int loopPassesPlayed_ = 0;                 // passes finished since the cue was taken (Cue::loopCount)
  bool seamlessLoopWanted() const;
  bool seamlessLoopInFlight();
  bool wrapLoopSeamlessly(double rawPosition);
  void restartLoopFromTop();
  void serviceLoopSeam();
  double rawPlayingPosition() const;

  // A 60 fps HDR clip shown at half its rate, because it was behind or because
  // no output shows more (update()).
  std::atomic<bool> hdrHalfRate_ {false};
  bool hdrFellBehind_ = false;            // the first of those, until there is time for them again
  std::atomic<std::uint64_t> decodeIdleUs_ {0};   // the decode thread's wait for room in the queue
  std::uint64_t idleSeenUs_ = 0;
  std::chrono::steady_clock::time_point idleSince_ {}, climbedAt_ {};
  double climbAfter_ = 2.0;               // longer each time the whole rate did not hold
  double shownRateHz_ = 0.0;              // setShownRate
  std::atomic<bool> hdrOnPipe_ {false};   // the clip is converted on the ffmpeg pipe
  double hdrBehindFor_ = 0.0;
  std::chrono::steady_clock::time_point hdrBehindAt_ {};

  // -- State: in-process decode (libav) ----------------------------------------
#if DECKBOY_INPROC_DECODE
  std::unique_ptr<deckboy::libav::VideoPipeline> videoPipeline_;
  std::unique_ptr<deckboy::libav::AudioPipeline> audioPipeline_;
  // An open in progress (see startInprocDecoders). The pipelines are made on
  // the main thread and opened on `thread`, so a stop can trip their
  // interrupt and join it.
  struct PendingInprocOpen {
    Cue cue;
    std::string mediaPath;
    double mediaStartSeconds = 0.0;
    double cueStartSeconds = 0.0;
    std::uint64_t videoStartIndex = 0;
    int decodeW = 0;
    int decodeH = 0;
    FramePixelFormat decodeFormat = FramePixelFormat::RGBA32;
    double speed = 1.0;
    bool wantVideo = true;
    std::unique_ptr<deckboy::libav::VideoPipeline> video;
    std::unique_ptr<deckboy::libav::AudioPipeline> audio;
    deckboy::libav::VideoOpenParams videoParams;
    deckboy::libav::AudioOpenParams audioParams;
    bool videoOk = false;
    bool audioOk = false;
    std::atomic<bool> done {false};
    std::shared_ptr<void> device;   // the output's, held until the open is over
    std::thread thread;
  };
  std::unique_ptr<PendingInprocOpen> inprocOpen_;
  // Opens nobody wants any more. Stopping one trips its interrupt, but a driver
  // creating a decoder cannot be interrupted, and joining it here stood the
  // whole app still for the rest of the open. They finish by themselves and are
  // put away afterwards (reapRetiredOpens).
  struct RetiredOpen {
    std::shared_ptr<void> keep;
    std::thread* thread = nullptr;
    const std::atomic<bool>* done = nullptr;
  };
  std::vector<RetiredOpen> retiredOpens_;
  void reapRetiredOpens(bool wait);
  // The open parameters of the decode that is running (handOverVideoDecode).
  deckboy::libav::VideoOpenParams activeVideoParams_;
  // The second decoder of handOverVideoDecode. Shared with the decode thread,
  // which takes `video` over; the pointer itself is guarded by
  // videoPipelineMutex_, and so is a swap of videoPipeline_.
  struct VideoHandover {
    enum State { Opening, Ready, Failed, Taken };
    deckboy::libav::VideoOpenParams params;
    std::unique_ptr<deckboy::libav::VideoPipeline> video;   // the new one; after the swap, the old
    DecodedFrame first;                       // the frame it starts with
    std::atomic<int> state {Opening};
    std::atomic<double> playedTo {-1.0};      // the last frame time the old one gave
    double leadSeconds = 0.15;                // how far past that the new one must be
    std::atomic<std::uint64_t> firstIndex {0};   // the clip's frame it began at, and the one before it
    std::atomic<std::uint64_t> lastIndex {0};
    std::atomic<bool> threadDone {false};
    bool swapped = false;                     // guarded by videoPipelineMutex_
    std::shared_ptr<void> device;
    std::chrono::steady_clock::time_point asked;
    std::thread thread;
  };
  std::shared_ptr<VideoHandover> handover_;
  std::shared_ptr<VideoHandover> handoverForDecode();
  void serviceVideoHandover();
  void dropVideoHandover();
  mutable std::mutex videoPipelineMutex_;
  unsigned handoversDone_ = 0;
  // Set while the fallback runs: the open failed, so this one decode goes
  // through the ffmpeg pipe instead.
  bool forceCliDecodeOnce_ = false;
#endif
  DecodeDeviceProvider decodeDeviceProvider_;
  OutputSizeProvider outputSizeProvider_;
  bool inprocDecodeActive_ = false;          // active cue decodes in-process
  std::string lastEndDetail_;                // lastEndDetail()
  const char* activeDecodeName_ = "software";  // d3d11va / videotoolbox / vaapi
  bool activeDecodeZeroCopy_ = false;        // frames never touched the CPU
  // Whether the running decode withholds keyframes (fixed at its start), and
  // whether its frames are being converted to RGBA on the way into the queue
  // because a live look edit needs CPU pixels the decode was not opened for.
  // Both are reset at every decode start.
  bool activeDecodeDatamosh_ = false;
  std::string activeDecodeDirection_;   // the copy the decoder opened, empty = the file
  bool liveSourceNoEnd_ = false;             // SRT/NDI: the cue never reaches an end
  std::atomic<bool> liveRgbaBridge_ {false};
  static void bridgeFrameToRgba(DecodedFrame& frame);
  void bridgeLook(DecodedFrame& frame) const;
  bool gradeOnCardForHdr(const Cue& cue, bool live) const;
  bool everyOutputHdr_ = false;
  std::atomic<bool> hdrGradeOnCard_ {false};   // for the decode thread; see bridgeLook
  void* activeDecodeDevice_ = nullptr;       // device zero-copy frames live on (null = CPU)
  std::atomic<Uint64> lastFramePushMs_ {0};  // decode watchdog: last frame produced
  bool decodeStallLatched_ = false;          // watchdog tripped (consumed by transport)
  // The watchdog's own clock. It counts only time this engine was being run:
  // a main loop held up for five seconds plays out the queue in one step when
  // it comes back, and the decoder, which had been waiting for room all along,
  // looked dead (Lil-King-II, 2026-12-30).
  Uint64 decodeWatchFromMs_ = 0;
  Uint64 lastUpdateMs_ = 0;
  std::atomic<bool> decodeCardLost_ {false};   // decoderCardLost()
  int cardResets_ = 0;                       // recoverDecode(true), since the take
  int decodeRecoveries_ = 0;                 // recoverDecode, since the take or the last good spell
  Uint64 decodeRecoveredMs_ = 0;
  bool heldForRestart_ = false;              // heldFrame_ is this cue's own picture, across a decoder restart
  double stallWatchPosition_ = -1.0;   // the sound made so far, last seen growing (a file that ends early)
  Uint64 stallWatchMovedMs_ = 0;
  std::mutex audioStartFailureMutex_;
  std::string audioStartFailure_;            // why this cue has no sound
  void latchAudioStartFailure(std::string reason);
  std::uint64_t lastUploadedFrameIndex_ = static_cast<std::uint64_t>(-1); // skip redundant re-uploads in update()
  bool hiddenUploadTarget_ = false;   // see setHiddenUploadTarget
  bool drawsOwnTexture_ = false;      // see setDrawsOwnTexture
  bool scanoutDrmFrames_ = false;     // see setScanoutDrmFrames
  // A Draw cue's last built state: which cue, revision, frame, strokes,
  // points, raster. The same again means the same pixels, so nothing is
  // rebuilt or uploaded.
  std::array<std::uint64_t, 8> lastDrawKey_ {};
  // A Draw cue's own clock: seconds since it was loaded. The transport's
  // position does not move for a held generator, so the flipbook and replay
  // keep time here.
  double drawClock_ = 0.0;
  double drawClockWall_ = -1.0;
  double lastOpticalCpuPreviewSeconds_ = -1.0;
  std::uint64_t lastOpticalCpuPreviewMoment_ = 0;
  double lastOpticalDeskRequestSeconds_ = -1.0;
  std::uint64_t lastOpticalDeskShownMoment_ = 0;
  std::uint64_t lastOpticalDeskRequestedMoment_ = 0;
  std::uint64_t firstOpticalGpuMoment_ = 0;
  deckboy::liquid::PhaseClock liquidClock_; // bounded per-engine, new TAKE resets
  deckboy::isf::FrameClock isfClock_;  // owned by this cue activation
  double lastPatternRebuildSeconds_ = -1.0;  // animated-pattern rebuild throttle (30 fps; a slow source 9)
  // Persistent workers for the synth's row loops. Creating a pool per frame
  // is what ran the machine out of committed memory: 31 threads a rebuild on
  // a 32-core box, thousands a second, each committing a stack the OS could
  // not reclaim fast enough.
  deckboy::RowWorkers vsynthWorkers_;
  // Set while VJ mode is on: decode to CPU pixels so the control window can
  // build A and B previews from them. Takes effect on the next take.
  bool forcePixelFrames_ = false;
  bool trackerPixelFrames_ = false;
  bool effectsOnGpu_ = false;
  bool sourcesOnGpu_ = false;
  bool sourceFxAllowed_ = false;
  std::atomic<bool> hdrLinearWanted_ {false};   // setHdrLinearWanted; read by the stream thread too
  std::mutex gpuDeskMutex_;
  std::vector<std::uint8_t> gpuDeskPixels_;
  int gpuDeskW_ = 0, gpuDeskH_ = 0;
  std::uint64_t gpuDeskMoment_ = 0;
  // Optical moments have a reserved counter namespace: keep their GPU
  // readback separate so a late optical frame cannot block other sources.
  std::vector<std::uint8_t> opticalDeskPixels_;
  int opticalDeskW_ = 0, opticalDeskH_ = 0;
  std::uint64_t opticalDeskMoment_ = 0;
  int gpuDeskFromCard_ = -1;   // last frame's source of the desk picture, logged when it changes

  // -- State: browser capture --------------------------------------------------
  bool isBrowserCapturing_ = false;          // browser backend is sending frames
  int browserCaptureW_ = 1280;               // browser frame width
  int browserCaptureH_ = 720;                // browser frame height
  std::uint64_t browserFrameIdx_ = 0;        // sequential browser frame counter
  std::unique_ptr<deckboy::platform::video::DeckLinkInput> deckLinkInput_;
  bool deckLinkCapturing_ = false;
  std::uint64_t deckLinkFrameIdx_ = 0;
  std::vector<std::uint8_t> deckLinkRgba_;   // BGRA -> RGBA scratch, reused
  std::unique_ptr<deckboy::platform::video::NdiInput> ndiInput_;
  bool ndiCapturing_ = false;
  std::uint64_t ndiFrameIdx_ = 0;
  std::vector<std::uint8_t> ndiRgba_;        // BGRA -> RGBA scratch, reused
  std::unique_ptr<deckboy::platform::video::SpoutInput> spoutInput_;
#if defined(DECKBOY_HAS_SYPHON_INPUT)
  std::unique_ptr<deckboy::platform::video::SyphonInput> syphonInput_;
#endif
  bool spoutCapturing_ = false;
  std::uint64_t spoutFrameIdx_ = 0;

  // -- State: source capture ---------------------------------------------------
  bool isSourceCapturing_ = false;           // source capture is active
  // Window capture through Windows.Graphics.Capture only produces a frame when
  // the window paints, and a machine with an older ffmpeg has no WGC at all, so
  // the capture is watched for its first frame rather than assumed live.
  // serviceWindowCaptureWatchdog() owns all of these; the capture thread only
  // ever increments the counter.
  std::atomic<std::uint64_t> sourceFramesSeen_{0};   // frames the capture thread has pushed
  std::mutex sourceNoteMutex_;
  std::string sourceCaptureNote_;        // consumeSourceCaptureNote, under sourceNoteMutex_
  bool sourceNoPictureNoted_ = false;    // said once per take
  std::string sourceCaptureLabel_;       // what the operator calls the source
  std::string sourceCaptureLogPath_;     // where the capture's ffmpeg writes its errors
  std::string sourceRepaintTitle_;                   // window to poke while waiting (empty = nothing to poke)
  std::vector<std::string> sourceFallbackArgs_;      // capture line to try if this one never delivers
  std::string sourceFallbackBackendId_;
  std::chrono::steady_clock::time_point sourceCaptureStartedAt_{};
  std::chrono::steady_clock::time_point sourceNudgedAt_{};
  int sourceNudgeCount_ = 0;
  int sourceCaptureWidth_ = 0;
  int sourceCaptureHeight_ = 0;
  std::atomic<bool> sourceCaptureFellBack_{false};  // read once by the app, then cleared

  // -- State: fade control -----------------------------------------------------
  bool clearVisualOnReachedEnd_ = false;     // go to black when cue ends (vs hold last frame)
  bool signalEndOnHold_ = false;             // a sequence group's cue: a hold still ends it
  bool suppressFadeInForCurrentCue_ = false; // skip fade-in (e.g. mid-transition load)
  bool suppressVisualFadeOutForCurrentCue_ = false; // skip visual fade-out (auto-advance handles it)

  // -- State: FPS telemetry ----------------------------------------------------
  Uint64 mediaFpsSampleStartedAtMs_ = 0;    // start time of current measurement window
  Uint32 mediaFpsFrameCount_ = 0;           // frames counted in current window
  double mediaFpsMeasured_ = 0.0;           // computed actual decode FPS
  std::uint64_t lastMeasuredMediaFrameIndex_ = static_cast<std::uint64_t>(-1);
  std::uint64_t displayFrameSerial_ = 0;    // monotonic frame counter for display
};
