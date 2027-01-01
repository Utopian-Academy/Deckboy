// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// scratch_copy.hpp -- a copy of a clip's PICTURE in which every frame stands
// alone, so a hand on the record can have any of them, in any order, at once.
//
// Most files keep a whole picture only every few seconds and store the rest as
// changes from their neighbours: one picture out of the middle can cost
// hundreds. The copy is JPEG frames in a .mov, at the times the clip has them.
// No sound: the deck reads that from the clip itself (engine/scratch_deck).
//
// ProRes, HAP, DNxHR, MJPEG and the like are already such files and need none.
// ============================================================================

#pragma once

#include <atomic>
#include <string>

namespace deckboy::engine {

enum class ScratchNeed {
  None,        // every frame already stands alone: play the file itself
  Copy,        // a copy is needed
  NoPicture,   // sound only: nothing to copy
  Refused,     // cannot be scratched; `why` says it in the operator's words
};

enum class ScratchCopyResult { Done, Failed, Cancelled };

#if defined(DECKBOY_INPROC_DECODE)
ScratchNeed scratchNeed(const std::string& source, std::string* why);
// maxSide: the copy's longer side at most (0 = the clip's own size).
ScratchCopyResult makeScratchCopy(const std::string& source, const std::string& dest, int maxSide,
                                  std::atomic<double>* progress, std::atomic<bool>* cancel, std::string* why);
#else
inline ScratchNeed scratchNeed(const std::string&, std::string* why) {
  if (why) *why = "this build cannot scratch";
  return ScratchNeed::Refused;
}
inline ScratchCopyResult makeScratchCopy(const std::string&, const std::string&, int, std::atomic<double>*,
                                         std::atomic<bool>*, std::string* why) {
  if (why) *why = "this build cannot scratch";
  return ScratchCopyResult::Failed;
}
#endif

}  // namespace deckboy::engine
