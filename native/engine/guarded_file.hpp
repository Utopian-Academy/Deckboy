// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// guarded_file.hpp -- reading a clip off a network drive that may go away.
//
// WHY THIS EXISTS. A read from a share that dropped out does not fail: it waits
// in the system, for a minute or for good, and nothing in this program can end
// it. The in-process decoders made that call on their own threads, and STOP or
// the next TAKE joins those threads: the operator took another clip off the dead
// drive's one, and the whole desk stood still with every output on it.
//
// So for a file on a network drive the calls are made on one more thread, which
// owns everything it touches and is never joined. The decoder waits for its
// answer and looks every few milliseconds whether it has been told to stop; if
// so it leaves, and the thread ends by itself whenever the drive lets it.
// A file on this computer's own disks is opened as before, with none of this.
// ============================================================================

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <share.h>   // _SH_DENYNO
#endif

#include "core/fs.hpp"
#include "core/mounts.hpp"

extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/mem.h>
}

namespace deckboy::libav {

class GuardedFile {
 public:
  // `stop` must outlive this object. Null when the file could not be opened or
  // the wait for it was called off.
  static std::unique_ptr<GuardedFile> open(const std::string& path, const std::atomic<bool>& stop) {
    std::unique_ptr<GuardedFile> file(new GuardedFile(stop));
    const auto shared = file->shared_;
    shared->path = path;
    shared->job = Job::Open;
    try {
      std::thread([shared] { work(shared); }).detach();
    } catch (const std::system_error&) {
      return nullptr;
    }
    if (file->wait() < 0) return nullptr;
    auto* buffer = static_cast<unsigned char*>(av_malloc(kBuffer));
    file->io_ = buffer ? avio_alloc_context(buffer, kBuffer, 0, file.get(), &readCb, nullptr, &seekCb) : nullptr;
    if (!file->io_) {
      av_free(buffer);
      return nullptr;
    }
    return file;
  }

  ~GuardedFile() {
    if (io_) {
      av_freep(&io_->buffer);
      avio_context_free(&io_);
    }
    std::lock_guard<std::mutex> hold(shared_->lock);
    shared_->quit = true;
    shared_->wake.notify_all();
  }
  GuardedFile(const GuardedFile&) = delete;
  GuardedFile& operator=(const GuardedFile&) = delete;

  AVIOContext* io() const { return io_; }

 private:
  static constexpr int kBuffer = 256 * 1024;   // a round trip to a server is worth a big bite
  enum class Job { None, Open, Read, Seek, Size };
  struct Shared {
    std::string path;
    std::mutex lock;
    std::condition_variable wake, answered;
    Job job = Job::None;
    bool quit = false;
    std::int64_t argument = 0, result = 0;
    std::vector<unsigned char> data;
  };

  explicit GuardedFile(const std::atomic<bool>& stop) : stop_(stop), shared_(std::make_shared<Shared>()) {}

  static std::FILE* openFile(const std::string& path) {
    const dbfs::path at = dbfs::u8path(path);
#ifdef _WIN32
    return _wfsopen(at.c_str(), L"rb", _SH_DENYNO);   // shared, as ffmpeg opens it: a file still being written plays
#else
    return std::fopen(at.c_str(), "rb");
#endif
  }
  static bool seekTo(std::FILE* f, std::int64_t to, int from) {
#ifdef _WIN32
    return _fseeki64(f, to, from) == 0;
#else
    return fseeko(f, static_cast<off_t>(to), from) == 0;
#endif
  }
  static std::int64_t tell(std::FILE* f) {
#ifdef _WIN32
    return _ftelli64(f);
#else
    return static_cast<std::int64_t>(ftello(f));
#endif
  }

  // The thread that asks the drive. Holds the lock only between two answers.
  static void work(const std::shared_ptr<Shared>& s) {
    std::FILE* file = nullptr;
    std::unique_lock<std::mutex> hold(s->lock);
    for (;;) {
      s->wake.wait(hold, [&] { return s->quit || s->job != Job::None; });
      if (s->quit) break;
      const Job job = s->job;
      const std::int64_t argument = s->argument;
      hold.unlock();
      std::int64_t result = -1;
      if (job == Job::Open) {
        file = openFile(s->path);
        if (file) std::setvbuf(file, nullptr, _IONBF, 0);
        result = file ? 0 : -1;
      } else if (job == Job::Read) {
        s->data.resize(static_cast<std::size_t>(argument));
        const std::size_t got = std::fread(s->data.data(), 1, s->data.size(), file);
        result = got == 0 && std::ferror(file) ? -1 : static_cast<std::int64_t>(got);
        std::clearerr(file);   // the end of a file still growing is not the end for good
      } else if (job == Job::Seek) {
        result = seekTo(file, argument, SEEK_SET) ? argument : -1;
      } else if (job == Job::Size) {
        const std::int64_t here = tell(file);
        if (here >= 0 && seekTo(file, 0, SEEK_END)) result = tell(file);
        if (here < 0 || !seekTo(file, here, SEEK_SET)) result = -1;
      }
      hold.lock();
      s->result = result;
      s->job = Job::None;
      s->answered.notify_all();
    }
    hold.unlock();
    if (file) std::fclose(file);
  }

  // -1 when it failed, or when the caller was told to stop: then this file is
  // given up for good, since its thread may still be in the call.
  std::int64_t wait() {
    std::unique_lock<std::mutex> hold(shared_->lock);
    while (shared_->job != Job::None) {
      if (stop_.load()) {
        gone_ = true;
        return -1;
      }
      shared_->answered.wait_for(hold, std::chrono::milliseconds(10));
    }
    return shared_->result;
  }
  std::int64_t ask(Job job, std::int64_t argument) {
    if (gone_ || stop_.load()) return -1;
    {
      std::lock_guard<std::mutex> hold(shared_->lock);
      shared_->job = job;
      shared_->argument = argument;
      shared_->wake.notify_all();
    }
    return wait();
  }
  int failure() const { return gone_ || stop_.load() ? AVERROR_EXIT : AVERROR(EIO); }

  static int readCb(void* self, std::uint8_t* out, int size) {
    auto* f = static_cast<GuardedFile*>(self);
    const std::int64_t got = f->ask(Job::Read, size);
    if (got < 0) return f->failure();
    if (got == 0) return AVERROR_EOF;
    std::memcpy(out, f->shared_->data.data(), static_cast<std::size_t>(got));
    f->at_ += got;
    return static_cast<int>(got);
  }
  static std::int64_t seekCb(void* self, std::int64_t offset, int whence) {
    auto* f = static_cast<GuardedFile*>(self);
    whence &= ~AVSEEK_FORCE;
    if (whence == SEEK_CUR) offset += f->at_;
    if (whence == AVSEEK_SIZE || whence == SEEK_END) {
      const std::int64_t size = f->ask(Job::Size, 0);
      if (size < 0) return f->failure();
      if (whence == AVSEEK_SIZE) return size;
      offset += size;
    }
    if (offset < 0) return AVERROR(EINVAL);
    if (f->ask(Job::Seek, offset) < 0) return f->failure();
    f->at_ = offset;
    return offset;
  }

  const std::atomic<bool>& stop_;
  std::shared_ptr<Shared> shared_;
  AVIOContext* io_ = nullptr;
  std::int64_t at_ = 0;
  bool gone_ = false;
};

// avformat_open_input for a decoder that must be able to leave: through a
// GuardedFile when the clip is on a network drive. `guard` has to outlive the
// format context (close that first).
inline int openMedia(AVFormatContext** fmt, const std::string& path, const std::atomic<bool>& stop,
                     std::unique_ptr<GuardedFile>& guard) {
  guard.reset();
  if (deckboy::core::isOnNetworkDrive(path)) {
    guard = GuardedFile::open(path, stop);
    if (!guard) {
      avformat_free_context(*fmt);
      *fmt = nullptr;
      return stop.load() ? AVERROR_EXIT : AVERROR(EIO);
    }
    (*fmt)->pb = guard->io();
  }
  return avformat_open_input(fmt, path.c_str(), nullptr, nullptr);
}

}  // namespace deckboy::libav
