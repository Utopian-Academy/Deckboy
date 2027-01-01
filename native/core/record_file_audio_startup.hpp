// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cstddef>
#include <chrono>
namespace deckboy::core::record_file_audio {
// Existing writer audio backlog bound / POSIX connector timeout. No new
// timing tolerance; the descriptor may be published asynchronously.
inline constexpr std::size_t pendingLimit = 48000 * 2 * 2;
// A recording's sound waits beside its pictures while the encoder starts, three
// seconds of them at most (core/record_start_room.hpp), and a second to spare:
// with less, sound was thrown away that its pictures still had to go with.
inline constexpr std::size_t filePendingLimit = 48000 * 2 * 4;
inline constexpr auto connectTimeout = std::chrono::seconds(15);
constexpr bool configured(bool file, bool realPipe) {return file && realPipe;}
constexpr bool collect(bool connected, bool web, bool realFile) {return connected || web || realFile;}
constexpr bool waiting(bool realFile, bool connected) {return realFile && !connected;}
constexpr bool connectFailure(bool realFile, bool connected, bool stopping) {
  return waiting(realFile, connected) && !stopping;
}
constexpr bool exceedsPending(std::size_t pending, std::size_t extra) {
  return pending > filePendingLimit || extra > filePendingLimit - pending;
}
constexpr int reserveStartupSlots(int wanted, std::size_t queued, std::size_t limit) {
  if (wanted <= 0 || queued >= limit) return 0;
  return static_cast<int>(std::min(static_cast<std::size_t>(wanted), limit - queued));
}
enum class Action { Wait, Write, Finish, Abandon, Fail };
// For configured FILE only. Stop must wake a disconnected writer without
// pretending buffered PCM was written. Connected shutdown follows old drain.
constexpr Action next(bool connected, bool stopping, bool expired, std::size_t pending) {
  if (connected) return pending ? Action::Write : stopping ? Action::Finish : Action::Wait;
  if (stopping) return pending ? Action::Abandon : Action::Finish;
  return expired ? Action::Fail : Action::Wait;
}
}
