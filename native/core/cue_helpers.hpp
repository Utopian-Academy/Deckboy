// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// cue_helpers.hpp — Utility functions for cue kind classification and behavior.
//
// These helpers answer questions about a cue's type and end-of-playback
// behavior. They are used throughout the codebase:
//   - MediaEngine:   decides decode pipeline based on cue kind
//   - Transport:     decides what happens when a cue finishes playing
//   - Inspector UI:  shows source-specific editing fields
//   - Serialization: resolves "Inherit" end actions for actual behavior
//
// All functions are inline (header-only) because they are small and
// frequently called in hot paths (render loop, transport tick).
// ============================================================================

#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>
#include <vector>
#include <string>
#include "types.hpp"

inline int cueAudioSourceCount(const Cue& cue) {
  if (cue.audioChannelMode == 0) return 2;
  if (cue.audioChannelMode == 1) return std::clamp(cue.audioTrackCount, 1, kMaxCueAudioSources);
  if (cue.audioTrack >= 0 && cue.audioTrack < static_cast<int>(cue.audioStreamChannels.size()))
    return std::clamp(cue.audioStreamChannels[cue.audioTrack], 1, kMaxCueAudioSources);
  return std::clamp(cue.audioChannels, 1, kMaxCueAudioSources);
}

#include "utils.hpp"
#include "pattern_helpers.hpp"   // normalizePatternTypeId / stripPatternMotionSuffix

// What this cue calls itself in the UI.
//
// cueKindLabel answers from the KIND alone, which is right for every cue but
// one. The live-coded source is stored as a Pattern carrying "pattern://code",
// because that is genuinely how it renders — a procedural picture rebuilt at
// the output raster — and keeping that storage is what lets every show already
// written keep loading. But it is not a test pattern and calling it one in the
// playlist is wrong: a pattern is a diagnostic reference, and this is a source
// the operator writes. The SOURCE menu already offers it as one; this makes the
// cue row, the tooltip and the inspector agree with the menu.
//
// Kept next to the other cue predicates rather than inside cueKindLabel so the
// kind→label mapping stays a pure switch that the compiler can still check for
// a missed CueKind.
inline std::string cueDisplayKindLabel(const Cue& cue) {
  if (cue.kind == CueKind::Pattern &&
      stripPatternMotionSuffix(normalizePatternTypeId(cue.path)) == "code") {
    return "Code Source";
  }
  return deckboy::core::utils::cueKindLabel(cue.kind);
}

// Has this cue announced an intention to leave?
//
// A cue named "I Believe I Can Fly", however the operator chose to punctuate
// it, grows wings and goes. It is not a mode, a setting or a preference: the
// NAME is the whole state, which is why nothing about it is persisted. Rename
// the cue or delete it and the desk is a desk again.
//
// Compared on letters alone, so spacing, capitals, apostrophes and any
// enthusiastic punctuation all reach the same answer.
inline bool cueBelievesItCanFly(const Cue& cue) {
  std::string letters;
  letters.reserve(cue.name.size());
  for (unsigned char c : cue.name) {
    if (std::isalpha(c)) {
      letters.push_back(static_cast<char>(std::tolower(c)));
    }
  }
  return letters == "ibelieveicanfly" || letters == "believeicanfly";
}

// Is this a live source capture cue kind? (WindowSource, Camera, Syphon)
// These cue kinds use the capture backend (platform/capture_backend.*) rather
// than the ffmpeg decode pipeline, and have a "source://" path format.
inline bool isSourceCueKind(CueKind kind) {
  return kind == CueKind::WindowSource
    || kind == CueKind::Camera
    || kind == CueKind::Syphon;
}

// Is this cue kind ALWAYS audio, whatever its file says?
//
// `Cue::hasAudio` is discovered by probing a file, which is right for media and
// meaningless for a cue that generates its own sound. A Tone cue is nothing but
// audio, and it was created with hasAudio false -- so every audio edit, which
// gates on that flag, refused it: "no cue with audio selected", on a cue that
// was audibly playing. The per-cue effect rack, the gain and the pan were all
// unreachable on the one kind that is pure sound.
//
// Asked as a KIND question rather than fixed only at creation, so shows saved
// before the fix behave correctly when they are opened again.
inline bool cueKindIsAlwaysAudio(CueKind kind) {
  return kind == CueKind::Tone || kind == CueKind::Audio || kind == CueKind::Mic;
}

// True when this cue carries audio the operator can work on -- a probed file,
// a live source that brought sound with it, or a kind that generates its own.
inline bool cueCarriesAudio(const Cue& cue) {
  return cue.hasAudio || cueKindIsAlwaysAudio(cue.kind);
}

// Does the inspector show this cue the plain live-picture layout?
//
// SEPARATE FROM isSourceCueKind, which is about the capture BACKEND -- the
// source:// path format and the ffmpeg-free capture pipeline. A DeckLink input
// is a live picture and is not that: it arrives through the SDK on a
// decklink:// path, so widening the backend predicate to cover it would route
// it into a pipeline it does not use. It is the same question only for the
// inspector, which cares what a cue LOOKS like, not where the pixels came from.
//
// Streams are live pictures too and are deliberately absent: they are addressed
// by URL, so they have a layout of their own with a field for it.
inline bool cueUsesLivePictureInspector(CueKind kind) {
  return isSourceCueKind(kind) || kind == CueKind::DeckLinkSource;
}

// Return a human-readable default source reference for a given capture kind.
// Used when creating a new source cue to populate the initial path field.
inline std::string defaultSourceRefForKind(CueKind kind) {
  switch (kind) {
    case CueKind::WindowSource: return "active-window";   // capture the focused window
    case CueKind::Camera:       return "default-camera";   // first available camera
    case CueKind::Syphon:       return "default-bus";      // default Syphon/Spout bus
    default:                    return "source";
  }
}

// Extract the source reference name from a source cue's path.
// Source cue paths follow the format "source://<kind>/<reference>".
// Returns the <reference> portion, or "" if the cue is not a source kind
// or the path doesn't match the expected format.
inline std::string sourceCueRefFromCue(const Cue& cue) {
  if (!isSourceCueKind(cue.kind)) {
    return "";
  }
  std::string path = deckboy::core::utils::trim(cue.path);
  if (path.rfind("source://", 0) == 0) {
    size_t kindStart = std::string("source://").size();
    size_t slash = path.find('/', kindStart);
    if (slash != std::string::npos && slash + 1 < path.size()) {
      return deckboy::core::utils::trim(path.substr(slash + 1));
    }
  }
  return "";
}

// Name the DeckLink card a capture cue is watching, for display.
//
// The path is "decklink://<device index>" and the cue's name is the device
// name it was added with, so the pair reads as "DeckLink Duo (2) [1]". Falls
// back to the raw path if either half is missing, which is better than an
// empty row.
inline std::string deckLinkCueDeviceLabel(const Cue& cue) {
  std::string path = deckboy::core::utils::trim(cue.path);
  const std::string prefix = "decklink://";
  if (path.rfind(prefix, 0) != 0) {
    return path.empty() ? "(no device)" : path;
  }
  std::string index = deckboy::core::utils::trim(path.substr(prefix.size()));
  std::string name = deckboy::core::utils::trim(cue.name);
  if (name.empty()) {
    return index.empty() ? "(no device)" : ("device " + index);
  }
  return index.empty() ? name : (name + " [" + index + "]");
}

// Can this cue be trimmed to an in and an out point?
//
// File-backed media with a real duration: a clip and a sound file. The engine
// applies the trim to BOTH -- loadCue() returns early only for Browser, Lower
// Third and Composite -- so an audio cue reaches the same clamp, the same
// duration_ and the same seek to the in-point as a clip does. The adjusters
// tested for Video alone, which made the trim on an audio cue reachable by
// editing the show file and by no other means.
//
// Deliberately not the live kinds: a stream, an NDI feed or a capture input has
// no duration to trim against, and the clamp would let an operator dial an
// in-point of up to an hour into something that has none.
inline bool cueSupportsTrimPoints(CueKind kind) {
  return kind == CueKind::Video || kind == CueKind::Audio;
}

// CURATED GLYPH SETS.
//
// Once text mode could draw any character through a font, a "set" stopped
// needing artwork and became a STRING -- so instead of the one hand-drawn marks
// set there can be as many as are worth having. Picking one fills the custom
// glyph field, which stays editable: these are starting points, not modes.
//
// Ordered LIGHT TO HEAVY within each set, because that is the order text mode
// maps brightness onto. A set that starts with a space keeps its darkest cells
// empty, which is usually what makes a picture read.
struct GlyphPreset {
  const char* name;
  const char* glyphs;
};

inline const std::vector<GlyphPreset>& glyphPresets() {
  static const std::vector<GlyphPreset> sets = {
  {"dots", "\x20\xC2\xB7\xE2\x88\x99\xE2\x80\xA2\xE2\x97\x8F\xE2\x97\x8B\xE2\x97\x8C\xE2\x97\x8D\xE2\x97\x8E\xE2\x97\x89\xE2\xAC\xA4"},
  {"stars", "\x20\xCB\x99\xC2\xB7\xE2\x8B\x86\xE2\x9C\xA6\xE2\x9C\xA7\xE2\x98\x85\xE2\x98\x86\xE2\x9C\xA9\xE2\x9C\xAA\xE2\x9C\xAB\xE2\x9C\xAC\xE2\x9C\xAD\xE2\x9C\xAE\xE2\x9C\xAF\xE2\x9C\xB0"},
  {"sparkles", "\x20\xC2\xB7\xCB\x99\xE2\x9C\xA2\xE2\x9C\xA3\xE2\x9C\xA4\xE2\x9C\xA5\xE2\x9C\xA6\xE2\x9C\xA7\xE2\x9D\x8B\xE2\x9D\x8A\xE2\x9D\x89\xE2\x9D\x88\xE2\x9D\x87\xE2\x9D\x86"},
  {"music", "\x20\xC2\xB7\xCB\x99\xE2\x99\xA9\xE2\x99\xAA\xE2\x99\xAB\xE2\x99\xAC\xE2\x99\xAD\xE2\x99\xAE\xE2\x99\xAF"},
  {"hearts", "\x20\xC2\xB7\xE2\x99\xA1\xE2\x99\xA5\xE2\x9D\xA4\xE2\x9D\xA5\xE2\x9D\xA6\xE2\x9D\xA7"},
  {"flowers", "\x20\xC2\xB7\xE2\x9D\x80\xE2\x9C\xBF\xE2\x9D\x81\xE2\x9C\xBE\xE2\x9D\x83\xE2\x9D\x8B\xE2\x9C\xBD\xE2\x9C\xBC\xE2\x9C\xBB\xE2\x9C\xBA"},
  {"arrows", "\x20\xC2\xB7\xE2\x86\x90\xE2\x86\x91\xE2\x86\x92\xE2\x86\x93\xE2\x86\x94\xE2\x86\x95\xE2\x86\x96\xE2\x86\x97\xE2\x86\x98\xE2\x86\x99\xE2\x87\x90\xE2\x87\x91\xE2\x87\x92\xE2\x87\x93"},
  {"geometry", "\x20\xC2\xB7\xE2\x96\xAA\xE2\x96\xAB\xE2\x97\xA6\xE2\x97\x98\xE2\x97\x99\xE2\x96\xA1\xE2\x96\xA0\xE2\x97\x87\xE2\x97\x86\xE2\x96\xB3\xE2\x96\xB2\xE2\x96\xBD\xE2\x96\xBC"},
  {"blocks", "\x20\xE2\x96\x91\xE2\x96\x92\xE2\x96\x93\xE2\x96\x88\xE2\x96\x81\xE2\x96\x82\xE2\x96\x83\xE2\x96\x84\xE2\x96\x85\xE2\x96\x86\xE2\x96\x87"},
  {"box drawing", "\x20\xE2\x94\x80\xE2\x94\x82\xE2\x94\x8C\xE2\x94\x90\xE2\x94\x94\xE2\x94\x98\xE2\x94\x9C\xE2\x94\xA4\xE2\x94\xAC\xE2\x94\xB4\xE2\x94\xBC\xE2\x95\x94\xE2\x95\x97\xE2\x95\x9A\xE2\x95\x9D\xE2\x95\x90\xE2\x95\x91"},
  {"circles", "\x20\xC2\xB7\xCB\x99\xE2\x97\x9C\xE2\x97\x9D\xE2\x97\x9E\xE2\x97\x9F\xE2\x97\xA0\xE2\x97\xA1\xE2\x97\x8B\xE2\x97\x8D\xE2\x97\x90\xE2\x97\x91\xE2\x97\x92\xE2\x97\x93\xE2\x97\x8F"},
  {"weather", "\x20\xC2\xB7\xE2\x98\x80\xE2\x98\x81\xE2\x98\x82\xE2\x98\x83\xE2\x98\x84\xE2\x98\x85\xE2\x98\xBE\xE2\x98\xBD\xE2\x9D\x84\xE2\x9D\x85\xE2\x9D\x86"},
  {"zodiac", "\x20\xC2\xB7\xE2\x99\x88\xE2\x99\x89\xE2\x99\x8A\xE2\x99\x8B\xE2\x99\x8C\xE2\x99\x8D\xE2\x99\x8E\xE2\x99\x8F\xE2\x99\x90\xE2\x99\x91\xE2\x99\x92\xE2\x99\x93"},
  {"chess & cards", "\x20\xC2\xB7\xE2\x99\x9F\xE2\x99\x9C\xE2\x99\x9E\xE2\x99\x9D\xE2\x99\x9B\xE2\x99\x9A\xE2\x99\xA0\xE2\x99\xA3\xE2\x99\xA5\xE2\x99\xA6"},
  {"runes", "\x20\xC2\xB7\xE1\x9A\xA0\xE1\x9A\xA2\xE1\x9A\xA6\xE1\x9A\xA8\xE1\x9A\xB1\xE1\x9A\xB2\xE1\x9A\xB7\xE1\x9A\xB9\xE1\x9A\xBA\xE1\x9A\xBE\xE1\x9B\x81\xE1\x9B\x83\xE1\x9B\x87\xE1\x9B\x88"},
  {"greek", "\x20\xC2\xB7\xCE\xB1\xCE\xB2\xCE\xB3\xCE\xB4\xCE\xB5\xCE\xB6\xCE\xB7\xCE\xB8\xCE\xB9\xCE\xBA\xCE\xBB\xCE\xBC\xCE\xBD\xCE\xBE\xCF\x80\xCF\x81\xCF\x83\xCF\x84\xCF\x85\xCF\x86\xCF\x87\xCF\x88\xCF\x89"},
  {"braille", "\x20\xE2\xA0\x81\xE2\xA0\x83\xE2\xA0\x87\xE2\xA0\x8F\xE2\xA0\x9F\xE2\xA0\xBF\xE2\xA1\xBF\xE2\xA3\xBF"},
  {"currency", "\x20\xC2\xB7\xC2\xA2\x24\xE2\x82\xAC\xC2\xA3\xC2\xA5\xE2\x82\xA9\xE2\x82\xAA\xE2\x82\xAB\xE2\x82\xB4\xE2\x82\xBD\xE2\x82\xBF"},
  {"maths", "\x20\xC2\xB7\x2B\xE2\x88\x92\xC3\x97\xC3\xB7\xC2\xB1\xE2\x88\x93\xE2\x88\x9E\xE2\x89\x88\xE2\x89\xA0\xE2\x89\xA4\xE2\x89\xA5\xE2\x88\x91\xE2\x88\x8F\xE2\x88\xAB\xE2\x88\x9A\xE2\x88\x82\xE2\x88\x87"},
  {"dice", "\x20\xC2\xB7\xE2\x9A\x80\xE2\x9A\x81\xE2\x9A\x82\xE2\x9A\x83\xE2\x9A\x84\xE2\x9A\x85"},
  {"faces", "\x20\xC2\xB7\xE2\x98\xBA\xE2\x98\xBB\xE2\x98\xB9\xE2\x98\xA0\xE2\x9C\x8C\xE2\x9C\x8B"},
  {"emoji faces", "\x20\xF0\x9F\x98\x90\xF0\x9F\x99\x82\xF0\x9F\x98\x80\xF0\x9F\x98\x83\xF0\x9F\x98\x84\xF0\x9F\x98\x81\xF0\x9F\x98\x86\xF0\x9F\x98\x82\xF0\x9F\xA4\xA3"},
  {"emoji nature", "\x20\xF0\x9F\x8C\xB1\xF0\x9F\x8C\xBF\xF0\x9F\x8D\x80\xF0\x9F\x8C\xB3\xF0\x9F\x8C\xB2\xF0\x9F\x8C\xB8\xF0\x9F\x8C\xBA\xF0\x9F\x8C\xBB\xF0\x9F\x8C\x9E\xF0\x9F\x8C\x88"},
  {"emoji night", "\x20\xF0\x9F\x8C\x91\xF0\x9F\x8C\x92\xF0\x9F\x8C\x93\xF0\x9F\x8C\x94\xF0\x9F\x8C\x95\xE2\xAD\x90\xF0\x9F\x8C\x9F\xE2\x9C\xA8\xF0\x9F\x92\xAB"},
  {"emoji elements", "\x20\xE2\x9D\x84\xF0\x9F\xA7\x8A\xF0\x9F\x92\xA7\xF0\x9F\x8C\x8A\xF0\x9F\x94\xA5\xF0\x9F\x92\xA5\xE2\x98\x84"},
  {"emoji show", "\x20\xF0\x9F\x8E\xAC\xF0\x9F\x93\xBA\xF0\x9F\x8E\x9E\xF0\x9F\x8E\xA5\xF0\x9F\x8E\xA4\xF0\x9F\x8E\xA7\xF0\x9F\x8E\xB5\xF0\x9F\x8E\xB6\xF0\x9F\x8E\xB9\xF0\x9F\xA5\x81"},
  {"emoji party", "\x20\xF0\x9F\x8E\x88\xF0\x9F\x8E\x89\xF0\x9F\x8E\x8A\xF0\x9F\xA5\x82\xF0\x9F\x8D\xBA\xF0\x9F\x8D\xBB\xF0\x9F\x8E\x82\xF0\x9F\x8D\xB0"},
  {"emoji hearts", "\x20\xF0\x9F\x96\xA4\xF0\x9F\x92\x9C\xF0\x9F\x92\x99\xF0\x9F\x92\x9A\xF0\x9F\x92\x9B\xF0\x9F\xA7\xA1\xE2\x9D\xA4\xF0\x9F\x92\x96\xF0\x9F\x92\x97\xF0\x9F\x92\x93"},
  {"emoji creatures", "\x20\xF0\x9F\x90\x8C\xF0\x9F\x90\x9B\xF0\x9F\xA6\x8B\xF0\x9F\x90\x9D\xF0\x9F\x90\x9E\xF0\x9F\x90\x9C\xF0\x9F\xA6\x97\xF0\x9F\x95\xB7\xF0\x9F\x90\x99\xF0\x9F\xA6\x91"},
  {"emoji space", "\x20\xF0\x9F\x9B\xB0\xF0\x9F\x9A\x80\xF0\x9F\x9B\xB8\xF0\x9F\x8C\x8D\xF0\x9F\x8C\x8E\xF0\x9F\x8C\x8F\xF0\x9F\xAA\x90\xE2\x98\x84\xF0\x9F\x8C\x8C"},
  {"emoji weather", "\x20\xE2\x98\x81\xF0\x9F\x8C\xA4\xE2\x9B\x85\xF0\x9F\x8C\xA5\xF0\x9F\x8C\xA6\xF0\x9F\x8C\xA7\xE2\x9B\x88\xF0\x9F\x8C\xA9\xF0\x9F\x8C\xA8"},
  {"emoji fruit", "\x20\xF0\x9F\x8D\x87\xF0\x9F\x8D\x89\xF0\x9F\x8D\x8A\xF0\x9F\x8D\x8B\xF0\x9F\x8D\x8C\xF0\x9F\x8D\x8D\xF0\x9F\xA5\xAD\xF0\x9F\x8D\x8E\xF0\x9F\x8D\x91\xF0\x9F\x8D\x92"},
  };
  return sets;
}

// Resolve the actual end action for a cue, handling the "Inherit" case.
// When a cue's endAction is Inherit, the behavior is derived from its
// boolean flags: loop → Loop, pauseOnLastFrame → PauseOnLast, else → AutoNext.
// Used by MediaEngine and transport to decide post-playback behavior.
inline CueEndAction resolvedCueEndAction(const Cue& cue) {
  if (cue.endAction != CueEndAction::Inherit) {
    return cue.endAction;  // explicit override — use as-is
  }
  // Inherit: derive from legacy boolean flags for backwards compatibility
  if (cue.loop) {
    return CueEndAction::Loop;
  }
  if (cue.pauseOnLastFrame) {
    return CueEndAction::PauseOnLast;
  }
  return CueEndAction::AutoNext;  // default: advance to next cue
}

// A SEPARATOR heading in the running order (Cue::separator): never played,
// stepped over by everything that moves to the next cue.
inline bool cueIsSeparator(const Cue& cue) {
  return cue.kind == CueKind::Memo && cue.separator;
}

// Cue kinds that act and are done, never becoming the deck's cue on air
// (takeSelected hands none of them to an engine): what is on air stays.
inline bool cueKindNeverOnAir(CueKind kind) {
  switch (kind) {
    case CueKind::Master: case CueKind::Target: case CueKind::Dmx: case CueKind::Script:
    case CueKind::Timecode: case CueKind::Network: case CueKind::Midi: case CueKind::Memo:
    case CueKind::Fade:
      return true;
    default:
      return false;
  }
}

// Quick check: does another cue play by itself when this one finishes -- the
// next one (AutoNext) or the one it names (Goto)?
inline bool cueAdvancesWhenFinished(const Cue& cue) {
  const CueEndAction act = resolvedCueEndAction(cue);
  return act == CueEndAction::AutoNext || act == CueEndAction::Goto;
}

// A LOOP THAT HAS ENDED: its repeats are played, or it was devamped. It then
// does what the cue does with no loop on it -- holds, or, with hold off, goes
// on to the next cue. The engine only reports the end of a loop in those cases.
inline bool cueAdvancesWhenLoopEnds(const Cue& cue) {
  return resolvedCueEndAction(cue) == CueEndAction::Loop && !cue.pauseOnLastFrame;
}

// End action GOTO: only the cue it names may follow. Where that cue cannot be
// found the caller holds the picture and says so, never the next cue instead.
inline bool cueGoesToTargetAtEnd(const Cue& cue) {
  return resolvedCueEndAction(cue) == CueEndAction::Goto;
}

// The end action for a list: goto carries its target ("goto: 12").
inline std::string cueEndActionText(const Cue& cue) {
  std::string text = deckboy::core::utils::cueEndActionLabel(cue.endAction);
  if (cue.endAction == CueEndAction::Goto) {
    const std::string target = deckboy::core::utils::trim(cue.gotoTarget);
    text += ": " + (target.empty() ? std::string("?") : target);
  }
  return text;
}

// The cue kinds with an "end action" row in the inspector: what plays for a
// length, a clip, a sound or a picture with a duration.
inline bool cueKindHasEndAction(CueKind kind) {
  return kind == CueKind::Video || kind == CueKind::Audio || kind == CueKind::Image ||
         kind == CueKind::Pattern || kind == CueKind::Browser || kind == CueKind::Composite ||
         cueUsesLivePictureInspector(kind);
}

// The cue a typed token names: its number in the list, its id, its short id or
// number (whole, then the start of it), then part of its name. The desk and
// Pocket both find a goto target with this.
inline std::optional<int> cueIndexForToken(const std::vector<Cue>& cues, const std::string& token) {
  const std::string trimmed = deckboy::core::utils::trim(token);
  if (trimmed.empty()) return std::nullopt;
  const int count = static_cast<int>(cues.size());
  try {
    const int index = std::stoi(trimmed);
    if (index >= 1 && index <= count) {
      return index - 1;
    }
  } catch (...) {
  }
  const std::string needle = deckboy::core::utils::toUpper(trimmed);
  auto first = [&](auto matches) -> std::optional<int> {
    for (int i = 0; i < count; ++i) {
      if (matches(cues[static_cast<std::size_t>(i)])) return i;
    }
    return std::nullopt;
  };
  auto starts = [&](const std::string& text) {
    return !text.empty() && deckboy::core::utils::toUpper(text).rfind(needle, 0) == 0;
  };
  if (auto byId = first([&](const Cue& c) { return deckboy::core::utils::toUpper(c.id) == needle; })) return byId;
  if (auto exact = first([&](const Cue& c) {
        return deckboy::core::utils::toUpper(c.cueId) == needle || deckboy::core::utils::toUpper(c.cueNumber) == needle;
      })) return exact;
  if (auto prefix = first([&](const Cue& c) { return starts(c.cueId) || starts(c.cueNumber); })) return prefix;
  return first([&](const Cue& c) { return deckboy::core::utils::toUpper(c.name).find(needle) != std::string::npos; });
}

// WHAT THE LOOP AND HOLD SWITCHES MEAN: what the cue will do, not the raw
// flags. An explicit end action overrides both flags, so switches drawn from
// the flags could contradict it -- Loop off on a cue whose end action is
// Loop, Hold on under Auto next (first-time walkthrough, 2026-10-26). Hold
// is also what a LOOPING cue does once it is devamped (handlePlaybackEnd),
// so a loop with hold set is both, and says so.
inline bool cueLoopsAtEnd(const Cue& cue) {
  return resolvedCueEndAction(cue) == CueEndAction::Loop;
}

inline bool cueHoldsAtEnd(const Cue& cue) {
  const CueEndAction act = resolvedCueEndAction(cue);
  return act == CueEndAction::PauseOnLast || (act == CueEndAction::Loop && cue.pauseOnLastFrame);
}

// Turning Loop or Hold on or off moves an explicit end action with it, so the
// three can no longer disagree. A loop switched off falls back to the flags
// (hold, or the next cue); a hold switched on under a loop is the loop's
// devamp tail, and the loop stays.
inline void setCueLoopsAtEnd(Cue& cue, bool on) {
  cue.loop = on;
  if (cue.endAction == CueEndAction::Inherit) return;
  if (on) {
    cue.endAction = CueEndAction::Loop;
  } else if (cue.endAction == CueEndAction::Loop) {
    cue.endAction = CueEndAction::Inherit;
  }
}

// REPEATS counts the passes of a loop, 0 for ever. A number asks for a loop, so
// it turns the loop on: with it off the number was shown and never read.
inline void setCueRepeats(Cue& cue, int count) {
  cue.loopCount = std::max(0, count);
  if (cue.loopCount > 0 && !cueLoopsAtEnd(cue)) setCueLoopsAtEnd(cue, true);
}

// The repeats row: "once" with no loop, "inf" for a loop with no count, else "3x".
inline std::string cueRepeatsText(const Cue& cue) {
  if (!cueLoopsAtEnd(cue)) return "once";
  return cue.loopCount == 0 ? "inf" : std::to_string(cue.loopCount) + "x";
}

inline void setCueHoldsAtEnd(Cue& cue, bool on) {
  cue.pauseOnLastFrame = on;
  if (cue.endAction == CueEndAction::Inherit || cue.endAction == CueEndAction::Loop) return;
  if (on) {
    cue.endAction = CueEndAction::PauseOnLast;
  } else if (cue.endAction == CueEndAction::PauseOnLast) {
    cue.endAction = CueEndAction::Inherit;
  }
}

// And the other way: an end action chosen outright sets the loop switch to
// match. Hold is left alone for STOP and NEXT -- an overlay keeps its last
// frame by it whatever the end action -- and simply shows off there.
inline void setCueEndActionKeepingSwitches(Cue& cue, CueEndAction action) {
  cue.endAction = action;
  if (action == CueEndAction::Inherit) return;
  cue.loop = action == CueEndAction::Loop;
  if (action == CueEndAction::PauseOnLast) cue.pauseOnLastFrame = true;
}

// ── The four TEXT MODE effect parameters, and what they mean ────────────────
//
// ONE DEFINITION, because there are three callers -- the renderer, the
// inspector's controls, and the loader that migrates an older show -- and when
// this mapping was written out twice before, the two drifted and every control
// in the TEXT MODE section went dead against a picture that ignored them.
//
// A=0.5, B=0, C=0, D=0 is the "as it was before this parameter existed"
// position a freshly added effect carries.

// paramC <-> character set. THE ORIGINAL SIX STEPS, unchanged.
//
// This was widened to eleven steps so that sprite sheet and "font (type
// anything)" -- which had no representation at all -- became reachable. The
// six original values still decoded to the six original sets, which is what I
// checked, and it was not enough: a saved show holds whatever paramC a fader
// or an older quantisation left in it, and 0.333333 meant SYMBOLS under six
// steps and FONT under eleven. James's own show carried exactly that value, so
// its character grid went from symbols to blocks. He described it as gutted,
// and it was.
//
// The lesson is in the verification, not the arithmetic: a mapping is not
// preserved by checking the points you designed for. The CONTINUUM has to
// agree, because that is what saved files contain.
//
// So paramC keeps its exact original meaning and the two sets it cannot
// express are reached another way -- see applyTextModeParams, where a cue that
// explicitly holds sprite sheet or font keeps it rather than being overwritten
// by a parameter that has no way to say so.
inline int textModeCharSetForParam(float paramC) {
  const int step = std::clamp(
    static_cast<int>(std::lround(static_cast<double>(paramC) * 5.0)), 0, 5);
  return (step == 5) ? 6 : step;
}

// The inverse. Sets 5 and 7 are not expressible in paramC at all; they return
// the neutral value and rely on the cue field holding the real choice.
inline float textModeParamForCharSet(int set) {
  switch (set) {
    case 1:  return 0.2f;
    case 2:  return 0.4f;
    case 3:  return 0.6f;
    case 4:  return 0.8f;
    case 6:  return 1.0f;
    default: return 0.0f;   // blocks, and the two paramC cannot carry
  }
}

inline int textModeColsForParam(float paramA) {
  return std::clamp(
    static_cast<int>(std::lround(20.0 + static_cast<double>(paramA) * 180.0)),
    20, 200);
}

inline float textModeParamForCols(int cols) {
  return static_cast<float>(std::clamp((cols - 20) / 180.0, 0.0, 1.0));
}

inline int textModeInkForParam(float paramD) {
  return std::clamp(
    static_cast<int>(std::lround(static_cast<double>(paramD) * 5.0)), 0, 5);
}

inline float textModeParamForInk(int ink) {
  return static_cast<float>(std::clamp(ink, 0, 5) / 5.0);
}

// ── VJ blend modes ─────────────────────────────────────────────────────────
//
// ONE list. The cycle, the remote verb, the label and the renderer all read it,
// because a mode that the cycle can reach and the renderer does not know is
// invisible, and a mode the renderer has that the cycle cannot reach may as
// well not exist. Both had happened.
inline const std::vector<std::string>& vjBlendModes() {
  static const std::vector<std::string> kModes = {
    "dissolve",    // the only one that fades A out as B comes in
    "add",         // light piles up; the classic VJ additive mix
    "screen",      // add that cannot clip -- brightens without blowing out
    "multiply",    // true multiply, and it responds to the fader
    "lighten",     // per channel, whichever deck is brighter wins
    "darken",      // per channel, whichever deck is darker wins
    "subtract",    // B eats light out of A
    "undercut",    // the reverse: A eats light out of B
    "infiltrate",  // B appears only where A is dark, growing from the shadows
    "ember",       // B appears only where A is bright, burning in through it
    // PER-PIXEL MODES (isPixelBlendMode): fixed blend factors cannot express
    // them, so the layer is drawn on its own and combined with what is under
    // it pixel by pixel (cpuPixelBlendLayer, app_masks.ipp). The formulas are the usual
    // ones (W3C Compositing and Blending Level 1 where it defines them).
    "difference",  // |A - B|
    "exclusion",   // like difference, softer in the mids
    "overlay",     // multiply the darks, screen the lights, by A
    "soft-light",  // a gentle overlay, by B
    "hard-light",  // overlay decided by B instead of A
    "vivid-light", // burn or dodge, by B
    "linear-light",// A + 2B - 1
    "pin-light",   // darken or lighten, by B
    "hard-mix",    // every channel to 0 or 1: posterised contrast
    "dodge",       // A brightened by B (colour dodge)
    "burn",        // A darkened by B (colour burn)
    "linear-burn", // A + B - 1
    "divide",      // A / B
    "average",     // (A + B) / 2
    "hue",         // B's hue, A's saturation and luminosity
    "saturation",  // B's saturation, A's hue and luminosity
    "colour",      // B's hue and saturation, A's luminosity
    "luminosity",  // B's luminosity, A's hue and saturation
    "luma-key",    // B over A, with B's dark parts keyed out
    "luma-key-inv",// B over A, with B's bright parts keyed out
    "stencil",     // A shows only where B is bright
    "take-red",    // B's red channel, A's green and blue
    "take-green",  // B's green channel, A's red and blue
    "take-blue",   // B's blue channel, A's red and green
    // EXPERIMENTAL. Not in any paint program, on purpose.
    "xor",         // the bits of A and B exclusive-ored: digital noise from two pictures
    "wraparound",  // A + B, wrapping past white back to black
    "solarise",    // A turned negative wherever B is bright, channel by channel
    "hue-spin",    // A's hue turned round the colour wheel by B's brightness
    "thermal",     // the difference between A and B, on a heat camera's palette
    "crush",       // A posterised, to fewer levels where B is dark
  };
  return kModes;
}

inline bool isVjBlendMode(const std::string& name);

// The modes a premultiplied layer is laid on with by blend factors on the
// GPU. Only the three measured to follow the fader there exactly
// (tools/check_layer_blend.py): on Direct3D 11, add, undercut and ember came
// out at full strength at a half fader, and lighten and darken cannot fade
// as factors at all. Every other mode is combined on the processor.
inline bool isFactorBlendMode(const std::string& name) {
  return name == "screen" || name == "multiply" || name == "infiltrate";
}

// The modes combined pixel by pixel rather than by blend factors.
inline bool isPixelBlendMode(const std::string& name) {
  return name != "dissolve" && !isFactorBlendMode(name) && isVjBlendMode(name);
}

// The heading a mode sits under in the blend menu.
inline const char* blendModeGroup(const std::string& name) {
  static const std::pair<const char*, const char*> kGroups[] = {
    {"dissolve", "MIX"}, {"average", "MIX"},
    {"add", "LIGHTEN"}, {"screen", "LIGHTEN"}, {"lighten", "LIGHTEN"}, {"dodge", "LIGHTEN"},
    {"ember", "LIGHTEN"},
    {"multiply", "DARKEN"}, {"darken", "DARKEN"}, {"burn", "DARKEN"}, {"linear-burn", "DARKEN"},
    {"infiltrate", "DARKEN"},
    {"overlay", "CONTRAST"}, {"soft-light", "CONTRAST"}, {"hard-light", "CONTRAST"},
    {"vivid-light", "CONTRAST"}, {"linear-light", "CONTRAST"}, {"pin-light", "CONTRAST"},
    {"hard-mix", "CONTRAST"},
    {"difference", "COMPARE"}, {"exclusion", "COMPARE"}, {"subtract", "COMPARE"},
    {"undercut", "COMPARE"}, {"divide", "COMPARE"},
    {"hue", "COLOUR"}, {"saturation", "COLOUR"}, {"colour", "COLOUR"}, {"luminosity", "COLOUR"},
    {"luma-key", "KEY"}, {"luma-key-inv", "KEY"}, {"stencil", "KEY"},
    {"take-red", "CHANNEL"}, {"take-green", "CHANNEL"}, {"take-blue", "CHANNEL"},
    {"xor", "WACKY"}, {"wraparound", "WACKY"}, {"solarise", "WACKY"}, {"hue-spin", "WACKY"},
    {"thermal", "WACKY"}, {"crush", "WACKY"},
  };
  for (const auto& g : kGroups) {
    if (name == g.first) return g.second;
  }
  return "MIX";
}

// The next mode in the cycle, wrapping. An unknown name starts from the top.
inline std::string vjBlendModeAfter(const std::string& current) {
  const auto& modes = vjBlendModes();
  for (std::size_t i = 0; i < modes.size(); ++i) {
    if (modes[i] == current) {
      return modes[(i + 1) % modes.size()];
    }
  }
  return modes.front();
}

// Is this a mode the renderer knows? Used to refuse a typo rather than
// silently fall back to dissolve.
inline bool isVjBlendMode(const std::string& name) {
  const auto& modes = vjBlendModes();
  return std::find(modes.begin(), modes.end(), name) != modes.end();
}

// ---- Direction (Cue::playDirection) -----------------------------------------
enum CueDirection { kCueForward = 0, kCueReverse = 1, kCueBounce = 2 };

inline const char* cueDirectionLabel(int direction) {
  return direction == kCueReverse ? "REVERSE" : direction == kCueBounce ? "BOUNCE" : "FORWARD";
}

// A codec whose every frame is a whole picture, so a reversed copy is the
// same frames in another order: seconds, and lossless. Only the heads-up asks
// this; the copy itself asks libav and checks every frame (direction_remux).
inline bool codecFramesStandAlone(std::string codec) {
  for (char& c : codec) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  static const char* const kWhole[] = {"prores", "hap", "dnxhd", "mjpeg", "png", "cfhd", "utvideo",
                                       "magicyuv", "huffyuv", "v210", "rawvideo", "jpeg2000", "dpx", "tiff"};
  for (const char* w : kWhole) {
    if (codec == w) return true;
  }
  return false;
}

inline bool cueDirectionApplies(const Cue& cue) {
  return cue.kind == CueKind::Video && !cue.path.empty();
}

// The trimmed range a copy is made from, in seconds. An out point of 0 means
// the end of the file.
inline double cueDirectionIn(const Cue& cue) {
  return std::clamp(cue.inPointSeconds, 0.0, std::max(0.0, cue.duration));
}
inline double cueDirectionOut(const Cue& cue) {
  const double out = cue.outPointSeconds > 0.0 ? cue.outPointSeconds : cue.duration;
  return std::clamp(out, cueDirectionIn(cue), std::max(cueDirectionIn(cue), cue.duration));
}

// What a copy for this cue, as it stands, would be made for. Milliseconds, so
// a trim nudged by less than a frame does not throw a copy away.
inline std::string cueDirectionKey(const Cue& cue) {
  const long long in = std::llround(cueDirectionIn(cue) * 1000.0);
  const long long out = std::llround(cueDirectionOut(cue) * 1000.0);
  return std::to_string(cue.playDirection) + "|" + std::to_string(in) + "|" + std::to_string(out);
}

// The made copy still fits the cue: same direction, same trim. Whether the
// file is still on disk is the caller's to check (core does no I/O).
inline bool cueDirectionCopyFits(const Cue& cue) {
  return cue.playDirection != kCueForward && cueDirectionApplies(cue) && !cue.directionPath.empty() &&
         cue.directionSeconds > 0.0 && cue.directionKey == cueDirectionKey(cue);
}
