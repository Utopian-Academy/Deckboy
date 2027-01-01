/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Deckboy — Cross-platform subprocess management
 * Copyright (C) 2026 Deckboy Contributors
 */

// ============================================================================
// subprocess.hpp — Cross-platform subprocess spawning and pipe management.
//
// This is the foundation for all external process interaction in Deckboy:
//   - ffmpeg video decode (piped raw RGBA frames to stdout)
//   - ffmpeg audio decode (piped raw PCM samples to stdout)
//   - ffprobe metadata extraction (capture stdout text output)
//   - ffmpeg stream egress (detached, no pipe needed)
//
// Architecture:
//   ChildProcess  — RAII handle to a running subprocess + its pipe fd.
//                   Move-only (no copy). Destructor calls stop() to kill
//                   the child and close the pipe.
//   SpawnOptions  — Configuration for stdio redirection (pipe/null/inherit/merge).
//   spawnProcess  — The core spawn function (CreateProcessW on Windows, fork+exec on POSIX).
//   readAllText   — Convenience: spawn, capture all output, wait for exit.
//
// Threading model:
//   MediaEngine spawns ffmpeg as a ChildProcess with piped stdout.
//   A dedicated decode thread reads from readFd using readExact()/readSome()
//   (from io_utils.hpp). When playback stops, killProcessOnly() is called
//   first to unblock the reader thread (EOF on pipe), then stop() is called
//   after the thread joins to clean up the handle.
//
// Implementation: subprocess.cpp
// ============================================================================

#pragma once

#include <mutex>

#include <atomic>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

// ---------------------------------------------------------------------------
// ChildProcess — RAII wrapper for a running subprocess and its pipe.
//
// Owns the process handle (HANDLE on Windows, pid_t on POSIX) and an
// optional CRT file descriptor for reading the child's stdout.
// Move-only: moving transfers ownership; the source is left in a
// "not running" state. Destructor calls stop() to kill the child.
// ---------------------------------------------------------------------------
struct ChildProcess {
#ifdef _WIN32
  HANDLE hProcess = INVALID_HANDLE_VALUE;  // Win32 process handle
  int readFd = -1;   // CRT fd from _open_osfhandle (for _read); -1 if no pipe
  int writeFd = -1;  // CRT fd for writing to child's stdin; -1 if no pipe
#else
  pid_t pid = -1;          // POSIX child process ID (-1 = not running)
  int readFd = -1;         // pipe read end fd (-1 = no pipe)
  int writeFd = -1;        // pipe write end fd for stdin (-1 = no pipe)
  bool processGroup = false; // true if child is in its own process group (for group kill)
#endif

  /// Returns true if the process handle is valid (child was spawned and not yet stopped).
  bool running() const;

  /// Kill the child process, close the pipe, and reset all handles.
  /// Safe to call multiple times (idempotent). Called by destructor.
  void stop();

  // Close stdin and wait (up to timeoutMs) for a clean exit, then stop.
  bool finish(int timeoutMs);

  /// HALF THE PROCESSOR FOR THE SHOW, while a show is on. Priority alone does
  /// not keep a heavy encoder off a picture due in 16 ms: its threads hold every
  /// core at the moment one is wanted, and the memory with them, and a laptop's
  /// output lost 15 frames in 38 s to one x264. So while `room` is true the child
  /// has the second half of the processors (the slow ones, on a chip with two
  /// kinds), and all of them again after. Cheap enough to call twice a second:
  /// threads that started since the last call are moved too.
  void makeRoom(bool room);

  /// One step ahead of this program for the processor, or level with it again. For a
  /// recording's encoder on a computer whose processor also draws the picture
  /// (core/record_room.hpp). Windows only: elsewhere a program may not ask.
  void goFirst(bool first);

  /// LET THE CHILD GO ON WITHOUT US.
  ///
  /// Forget the process without killing it: close our pipe ends, drop our
  /// handle, and leave it running. The opposite of stop(), and the thing every
  /// fire-and-forget spawn actually wants.
  ///
  /// It exists because "detached" was only half true. spawnProcess records the
  /// pid for a detached child exactly as for any other, so a caller that let
  /// its ChildProcess go out of scope -- which is what a fire-and-forget spawn
  /// looks like -- ran the destructor, and the destructor kills. The update
  /// installer, the relauncher, "show in explorer" and every external link
  /// were all launching a helper and then SIGKILLing it a line later.
  ///
  /// Deliberately NOT the default for detached spawns: the browser runtime
  /// spawns Xvfb and the browser detached and keeps the handles precisely so
  /// it can stop them when the cue stops. Detached says how the child is
  /// started; this says who owns it afterwards.
  void release();

  /// Kill the child process only (does NOT close readFd).
  /// This is specifically designed for the decode thread shutdown sequence:
  ///   1. Call killProcessOnly() — kills ffmpeg, closing its pipe write end
  ///   2. The reader thread's _read()/read() returns 0 (EOF) and exits
  ///   3. Join the reader thread
  ///   4. Call stop() to close readFd and clean up handles
  /// Without this two-phase approach, closing readFd while a thread is
  /// blocked on _read() causes EBADF on Windows instead of a clean EOF.
  void killProcessOnly();

  /// THE PROCESS'S ID OR HANDLE IS TAKEN UNDER THIS LOCK by killProcessOnly,
  /// the kill-reap-close part of stop() and a move-assign. killProcessOnly is
  /// called from another thread than stop() (the timeline strip: the main
  /// thread kills while the strip's thread stops), and unlocked it could
  /// kill a pid stop() had just reaped -- one the system may already have
  /// given to an unrelated program -- or terminate a closed handle
  /// (ThreadSanitizer, 12-17). Each object has its own; moves do not carry it.
  std::mutex handleMutex_;

  /// Destructor — calls stop() to ensure the child is killed and handles are closed.
  ~ChildProcess();

  ChildProcess() = default;
  ChildProcess(const ChildProcess&) = delete;
  ChildProcess& operator=(const ChildProcess&) = delete;
  ChildProcess(ChildProcess&& other) noexcept
#ifdef _WIN32
    : hProcess(other.hProcess), readFd(other.readFd), writeFd(other.writeFd)
#else
    : pid(other.pid), readFd(other.readFd), writeFd(other.writeFd), processGroup(other.processGroup)
#endif
  {
#ifdef _WIN32
    other.hProcess = INVALID_HANDLE_VALUE;
    other.readFd = -1;
    other.writeFd = -1;
#else
    other.pid = -1;
    other.readFd = -1;
    other.writeFd = -1;
    other.processGroup = false;
#endif
  }
  ChildProcess& operator=(ChildProcess&& other) noexcept {
    stop();
    std::lock_guard<std::mutex> lock(handleMutex_);
#ifdef _WIN32
    hProcess = other.hProcess;
    readFd = other.readFd;
    writeFd = other.writeFd;
    other.hProcess = INVALID_HANDLE_VALUE;
    other.readFd = -1;
    other.writeFd = -1;
#else
    pid = other.pid;
    readFd = other.readFd;
    writeFd = other.writeFd;
    processGroup = other.processGroup;
    other.pid = -1;
    other.readFd = -1;
    other.writeFd = -1;
    other.processGroup = false;
#endif
    return *this;
  }
};

// ---------------------------------------------------------------------------
// StdioMode — what to do with each standard file descriptor in the child
// ---------------------------------------------------------------------------
enum class StdioMode {
  Inherit,    // child inherits parent fd (default for stdin)
  Null,       // redirect to /dev/null (NUL on Windows)
  Pipe,       // create a pipe; parent gets the read end (stdout only)
  Merge,      // merge stderr into stdout (stderr only)
  File,       // write to SpawnOptions::stderrPath, emptied at start (stderr only)
};

// ---------------------------------------------------------------------------
// SpawnOptions — portable configuration for subprocess launch
// ---------------------------------------------------------------------------
struct SpawnOptions {
  StdioMode stdinMode  = StdioMode::Null;
  StdioMode stdoutMode = StdioMode::Pipe;
  StdioMode stderrMode = StdioMode::Null;
  // StdioMode::File: where stderr goes (a stream encoder's own log, so the
  // reason it stopped can be read and shown).
  std::string stderrPath;

  // How much its stdin holds before a write waits; 0: the system's own, which on
  // Windows is 4 KB. (A Windows pipe; elsewhere it is set by the writer.)
  std::size_t stdinBufferBytes = 0;

  // If true, child is placed in its own process group / session so it
  // survives if the parent dies (and can be killed as a group).
  bool detached = false;
  // Captured tools on POSIX can own a process group without becoming
  // detached from our session. A timeout then stops their helpers too.
  bool ownProcessGroup = false;
  // Let the child show its own windows. CREATE_NO_WINDOW is right for a
  // helper nobody should see, and wrong for anything the OPERATOR has to
  // interact with -- an installer spawned that way runs where nobody can
  // click it, which is exactly how "INSTALL & RESTART" appeared to do
  // nothing at all on Windows.
  bool showWindow = false;
  // For work nobody waits for in real time, such as writing a file: the child
  // takes only the processor time that the show leaves over. An encoder uses
  // every core it finds, and at the desk's own priority it took more than half
  // the frames of a live output (45 to 18 a second on 4 cores, 2026-12-23).
  bool background = false;

  // ---------------------------------------------------------------------------
  // Convenience factory helpers — named presets matching old call patterns
  // ---------------------------------------------------------------------------

  // stdout piped to parent, stderr silenced (old spawnPipeProcess)
  static SpawnOptions pipedStdout() {
    SpawnOptions o;
    o.stdinMode  = StdioMode::Null;
    o.stdoutMode = StdioMode::Pipe;
    o.stderrMode = StdioMode::Null;
    return o;
  }

  // stdin piped from parent, stdout+stderr silenced (for stream egress)
  static SpawnOptions pipedStdin() {
    SpawnOptions o;
    o.stdinMode  = StdioMode::Pipe;
    o.stdoutMode = StdioMode::Null;
    o.stderrMode = StdioMode::Null;
    return o;
  }

  // The same, for a file that is written while a show may be running.
  static SpawnOptions pipedStdinInBackground() {
    SpawnOptions o = pipedStdin();
    o.background = true;
    return o;
  }

  // Fully detached, all stdio silenced (old spawnDetachedProcess)
  // Detached AND visible: for a child with a user interface, such as an
  // installer. Same lifetime rules as detachedSilent, but it is allowed to
  // put a window on screen.
  static SpawnOptions detachedVisible() {
    SpawnOptions o = detachedSilent();
    o.showWindow = true;
    return o;
  }

  static SpawnOptions detachedSilent() {
    SpawnOptions o;
    o.stdinMode  = StdioMode::Null;
    o.stdoutMode = StdioMode::Null;
    o.stderrMode = StdioMode::Null;
    o.detached   = true;
    return o;
  }

  // Capture both stdout+stderr merged (old readAllText behavior)
  static SpawnOptions captureAll() {
    SpawnOptions o;
    o.stdinMode  = StdioMode::Null;
    o.stdoutMode = StdioMode::Pipe;
    o.stderrMode = StdioMode::Merge;
    return o;
  }
};

// ---------------------------------------------------------------------------
// Core subprocess API
// ---------------------------------------------------------------------------

// Spawn a subprocess with the given options.
// On success the ChildProcess is populated (pid, readFd if piped).
// Returns false on failure or on platforms where not yet implemented.
bool spawnProcess(ChildProcess& process,
                  const std::vector<std::string>& args,
                  const SpawnOptions& options = SpawnOptions::pipedStdout());

// What a subprocess said AND how it ended.
//
// readAllText below answers only "did it work", which throws away the one
// thing a failing tool reliably provides: its reason. Use this wherever the
// failure is going to be shown to somebody.
struct ProcessCapture {
  std::string output;      // stdout and stderr, merged, however it ended
  int exitCode = -1;       // -1 when it could not be run, or died by signal
  bool ran = false;        // false means the process never started
  bool timedOut = false;   // stopped by runCaptured's time limit
  bool ok() const { return ran && exitCode == 0 && !timedOut; }
};

// Execute command, capture all stdout+stderr, wait for exit.
//
// timeoutMs > 0 stops the child once it has run that long, and says so in
// timedOut. A converter that waits on a prompt nobody can see (PowerPoint
// asking about Protected View, under COM, with no window) otherwise holds its
// caller for ever -- which is what a slide import stuck on loading was.
//
// `cancel`, when given and set, stops the child the same way, within a tenth
// of a second: the operator's CANCEL on a slide import reaches the converter.
ProcessCapture runCaptured(const std::vector<std::string>& args, int timeoutMs = 0,
                           const std::atomic<bool>* cancel = nullptr);

// Execute command, capture all stdout+stderr, wait for exit.
// Returns std::nullopt on failure or non-zero exit code -- so a caller that
// wants to report WHY should use runCaptured instead. timeoutMs as for
// runCaptured: a run stopped by it is a failure.
std::optional<std::string> readAllText(const std::vector<std::string>& args, int timeoutMs = 0);

// THE TIME LIMIT ON A QUESTION TO A TOOL. "What can you do?" (-version,
// -encoders, -filters, a one-frame test encode) takes ffmpeg well under a
// second; one that has not answered in 15 has hung, and whoever asked must get
// on without it. MEASURED 2026-12-13: an ffmpeg that never answered, asked
// "-encoders" from the frame, froze the desk at launch for good.
inline constexpr int kToolQuestionTimeoutMs = 15000;

// The encoders this ffmpeg has, from "ffmpeg -hide_banner -encoders".
//
// ASKED ON A WORKER, NEVER WAITED FOR. The first call starts the question and
// returns Checking at once; later calls return the answer when there is one.
// A failed answer (no ffmpeg, a crash, no answer within the limit above) is
// asked again 30 s later by the next call, so a tool fixed or installed
// mid-session is found, and one bad moment is not remembered for the session.
struct FfmpegEncoderList {
  enum class State { Checking, Ready, Failed };
  State state = State::Checking;
  // When Failed, why. Kept as a reason, not a sentence, so the desk can say
  // it in the operator's language.
  enum class Why { None, NotStarted, NoAnswer, Refused };
  Why why = Why::None;
  int exitCode = 0;              // Refused: ffmpeg's exit code
  std::set<std::string> names;   // video and audio encoders, by name
};
std::shared_ptr<const FfmpegEncoderList> ffmpegEncoderList();

// THE GRAPHICS CARD'S ENCODER, for a recording or an HDR take: NVENC, then
// QuickSync, then AMF (VideoToolbox on a Mac), the first that ENCODES one
// small frame. Being listed by
// "-encoders" is not enough: ffmpeg builds list NVENC on machines with no
// NVIDIA card at all.
//
// Tested on a worker, never waited for, like ffmpegEncoderList: the first call
// starts the test. ready=false while it runs; name empty when there is none
// (the caller encodes on the CPU). Each test has the tool-question limit.
//   H264    an 8-bit 4:2:0 picture (nv12), what an SDR recording sends
//   Hevc10  HEVC Main10 (p010le), what an HDR take sends; an encoder that
//           passes it also makes 8-bit HEVC
// DECKBOY_RECORD_ENCODER (H264) and DECKBOY_HDR_ENCODER (Hevc10) choose
// instead of testing: an encoder name, or libx264 / libx265 for the CPU.
enum class HardwareCodec { H264, Hevc10 };
struct HardwareEncoderAnswer {
  bool ready = false;
  std::string name;   // empty: no hardware encoder; use the CPU
};
HardwareEncoderAnswer ffmpegHardwareEncoder(HardwareCodec codec);

// Does the ffmpeg on PATH have this filter (zscale, ...)? Asked once a name
// and remembered; false when there is no ffmpeg at all.
bool ffmpegHasFilter(const std::string& name);

// Does the ffmpeg on PATH take -thread_queue_size on an INPUT? Up to 9.0 it
// sized the queue from the demuxer; 9.1 made it a muxer option and refuses it
// before an -i (the input queue is bounded by its own scheduler there). Asked
// once by trying it, and remembered; true when there is no ffmpeg to ask.
bool ffmpegTakesInputThreadQueue();

// Takes "-thread_queue_size <n>" out of an ffmpeg command line where it sits
// before the first "-i" (an input option), when this ffmpeg refuses that.
inline void dropInputThreadQueueIfRefused(std::vector<std::string>& args) {
  if (ffmpegTakesInputThreadQueue()) return;
  for (std::size_t i = 0; i + 1 < args.size(); ++i) {
    if (args[i] == "-i") return;
    if (args[i] == "-thread_queue_size") {
      args.erase(args.begin() + static_cast<std::ptrdiff_t>(i), args.begin() + static_cast<std::ptrdiff_t>(i) + 2);
      return;
    }
  }
}

// ---------------------------------------------------------------------------
// Legacy convenience wrappers — thin forwards to spawnProcess()
// ---------------------------------------------------------------------------

// Spawn with stdout piped (equivalent to SpawnOptions::pipedStdout()).
bool spawnPipeProcess(ChildProcess& process,
                      const std::vector<std::string>& args);

// Spawn fully detached with all stdio silenced
// (equivalent to SpawnOptions::detachedSilent()).
bool spawnDetachedProcess(ChildProcess& process,
                          const std::vector<std::string>& args);
