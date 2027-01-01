// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// media_probe.hpp — what kind of file is this, and what is in it.
//
// The extension tests and the ffprobe read that turn a file into a Cue. Shared
// by the desk's import and by Deckboy Mini, so both classify a file the same
// way: there is one definition of each, on purpose.
// ============================================================================

#pragma once

#include "fs.hpp"
#include <optional>
#include <string>
#include <vector>

#include "core/types.hpp"

namespace deckboy::core::media {

// Audio stream order is the source-channel order when mono tracks are combined.
// These describe the file, not a saved routing choice.
struct AudioStreamInfo {
  int index = -1;
  int channels = 0;
  int sampleRate = 0;
  double startSeconds = 0.0;
  double durationSeconds = 0.0;
  std::string layout;
  std::string name;
};
std::optional<std::vector<AudioStreamInfo>> probeAudioStreams(const dbfs::path& path);
// The same for the main thread: gives up after `seconds`, so a drive that went
// silent cannot hold the desk. The question carries on by itself and is dropped.
std::optional<std::vector<AudioStreamInfo>> probeAudioStreamsWithin(const dbfs::path& path, double seconds);

bool isImagePath(const dbfs::path& path);
bool isMidiFilePath(const dbfs::path& path);
bool isAudioPath(const dbfs::path& path);
// True for files a folder import accepts: video, stills, audio, PDF decks.
bool isAcceptableMediaPath(const dbfs::path& path);
// What the DESK imports from a folder: media, plus the files that become cues
// another way -- MIDI files (a MIDI cue) and presentations (one still per
// slide). Importing one of those alone worked; inside a dropped folder, or a
// watch folder, they were skipped without a word (audit, 2026-12-12). Mini
// and Pocket keep isAcceptableMediaPath: they cannot play either.
bool isDeskImportablePath(const dbfs::path& path);
std::optional<double> parseFps(const std::string& rate);
// ffprobe a media file into a Cue: kind, size, rate, length, audio. nullopt
// when the file cannot be read or has no picture size.
std::optional<Cue> probeCue(const dbfs::path& mediaPath);

// One subtitle stream of a media file, as SRT text (empty when there is none or
// ffmpeg cannot convert it -- image subtitles such as PGS cannot be). streamId
// is ffmpeg's map form, "0:s:0" for the first. Shared by the desk and Mini.
std::string extractEmbeddedSubtitleSrt(const std::string& mediaPath, const std::string& streamId);

}  // namespace deckboy::core::media
