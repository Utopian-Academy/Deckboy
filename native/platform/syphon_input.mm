// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.
//
// syphon_input.mm — see syphon_input.hpp. Objective-C++, compiled with ARC,
// on macOS only (DECKBOY_HAS_SYPHON_INPUT).

#include "syphon_input.hpp"

#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>

#include <mutex>

#if defined(DECKBOY_SYPHON_FRAMEWORK)
#import <Syphon/Syphon.h>
#else
#import "SyphonClientBase.h"
#import "SyphonServerDirectory.h"
#endif

// The frame's surface. Syphon declares it for subclasses (SyphonSubclassing.h,
// which wants the framework's include layout); declared here instead, it is
// the same method. It returns a retained surface: the caller releases it.
@interface SyphonClientBase (DeckboySurface)
- (IOSurfaceRef)newSurface;
@end

namespace deckboy::platform::video {

namespace {

std::string toStd(NSString* s) {
  return s ? std::string([s UTF8String] ?: "") : std::string();
}

// "App - Server", or the app alone when the server has no name of its own.
std::string displayName(NSDictionary* description) {
  const std::string app = toStd(description[SyphonServerDescriptionAppNameKey]);
  const std::string name = toStd(description[SyphonServerDescriptionNameKey]);
  if (name.empty()) return app;
  if (app.empty()) return name;
  return app + " - " + name;
}

// The server `wanted` names: exactly "App - Server", then the server's own
// name, then the app's. Empty: the first one.
NSDictionary* findServer(const std::string& wanted) {
  NSArray* servers = [[SyphonServerDirectory sharedDirectory] servers];
  if (servers.count == 0) return nil;
  if (wanted.empty()) return servers.firstObject;
  for (NSDictionary* d in servers) {
    if (displayName(d) == wanted) return d;
  }
  for (NSDictionary* d in servers) {
    if (toStd(d[SyphonServerDescriptionNameKey]) == wanted) return d;
  }
  for (NSDictionary* d in servers) {
    if (toStd(d[SyphonServerDescriptionAppNameKey]) == wanted) return d;
  }
  return nil;
}

}  // namespace

// What the blocks share with the receiver. Held by shared_ptr so a frame
// handler still in flight after stop() never touches freed memory.
struct SyphonInputState {
  std::mutex mutex;
  SyphonInput::FrameCallback callback;
  std::string wanted;
  std::string error;
  std::atomic<bool> stopping{false};
};

struct SyphonInput::Impl {
  std::shared_ptr<SyphonInputState> state = std::make_shared<SyphonInputState>();
  dispatch_queue_t queue = nil;
  dispatch_source_t timer = nil;
  SyphonClientBase* client = nil;   // only touched on `queue`
};

SyphonInput::SyphonInput() : impl_(std::make_unique<Impl>()) {}

SyphonInput::~SyphonInput() { stop(); }

void SyphonInput::onFrame(FrameCallback cb) {
  std::lock_guard<std::mutex> lock(impl_->state->mutex);
  impl_->state->callback = std::move(cb);
}

bool SyphonInput::available(std::string* whyNot) {
  (void) whyNot;
  return true;
}

std::vector<std::string> SyphonInput::discoverServers() {
  std::vector<std::string> names;
  @autoreleasepool {
    for (NSDictionary* d in [[SyphonServerDirectory sharedDirectory] servers]) {
      names.push_back(displayName(d));
    }
  }
  return names;
}

std::string SyphonInput::lastError() const {
  std::lock_guard<std::mutex> lock(impl_->state->mutex);
  return impl_->state->error;
}

bool SyphonInput::start(const std::string& serverName) {
  stop();
  // A fresh state for this session (a handler of the last one may still be
  // finishing), with the callback set before start() carried over.
  auto fresh = std::make_shared<SyphonInputState>();
  {
    std::lock_guard<std::mutex> lock(impl_->state->mutex);
    fresh->callback = impl_->state->callback;
  }
  impl_->state = fresh;
  std::shared_ptr<SyphonInputState> state = impl_->state;
  state->wanted = serverName;
  // The directory hears servers on the run loop of the thread that made it:
  // make it here, on the main thread, before anything asks from elsewhere.
  @autoreleasepool {
    (void) [SyphonServerDirectory sharedDirectory];
  }
  impl_->queue = dispatch_queue_create("deckboy.syphon-input", DISPATCH_QUEUE_SERIAL);
  impl_->timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, impl_->queue);
  Impl* impl = impl_.get();
  // Twice a second: connect when the server is there, again when it went
  // away. A connected, valid client costs this nothing.
  dispatch_source_set_timer(impl_->timer, dispatch_time(DISPATCH_TIME_NOW, 0), 500 * NSEC_PER_MSEC,
                            50 * NSEC_PER_MSEC);
  dispatch_source_set_event_handler(impl_->timer, ^{
    if (state->stopping.load()) return;
    @autoreleasepool {
      if (impl->client && impl->client.isValid) return;
      if (impl->client) {
        [impl->client stop];
        impl->client = nil;
      }
      NSDictionary* description = findServer(state->wanted);
      if (!description) {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->error = state->wanted.empty() ? "no Syphon server is running"
                                             : "no Syphon server named \"" + state->wanted + "\" is running";
        return;
      }
      impl->client = [[SyphonClientBase alloc]
        initWithServerDescription:description
                          options:nil
                  newFrameHandler:^(id client) {
                    if (state->stopping.load()) return;
                    IOSurfaceRef surface = [(SyphonClientBase*) client newSurface];
                    if (!surface) return;
                    if (IOSurfaceLock(surface, kIOSurfaceLockReadOnly, nullptr) == kIOReturnSuccess) {
                      const OSType format = IOSurfaceGetPixelFormat(surface);
                      const auto* base = static_cast<const std::uint8_t*>(IOSurfaceGetBaseAddress(surface));
                      const int w = static_cast<int>(IOSurfaceGetWidth(surface));
                      const int h = static_cast<int>(IOSurfaceGetHeight(surface));
                      const int stride = static_cast<int>(IOSurfaceGetBytesPerRow(surface));
                      std::lock_guard<std::mutex> lock(state->mutex);
                      // Syphon serves BGRA (the four-character code 'BGRA'; 0 from
                      // servers that never set one).
                      constexpr OSType kBgra = 0x42475241;
                      if (format == kBgra || format == 0) {
                        state->error.clear();
                        if (state->callback && base && w > 0 && h > 0) state->callback(base, w, h, stride);
                      } else {
                        state->error = "the Syphon server sends a pixel format Deckboy cannot read";
                      }
                      IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, nullptr);
                    }
                    CFRelease(surface);
                  }];
      std::lock_guard<std::mutex> lock(state->mutex);
      state->error = impl->client ? std::string() : "the Syphon server could not be opened";
    }
  });
  dispatch_resume(impl_->timer);
  running_.store(true, std::memory_order_release);
  return true;
}

void SyphonInput::stop() {
  if (!impl_->queue) {
    running_.store(false, std::memory_order_release);
    return;
  }
  impl_->state->stopping.store(true);
  dispatch_source_cancel(impl_->timer);
  Impl* impl = impl_.get();
  // On the queue, so it cannot race the timer's own use of the client.
  dispatch_sync(impl_->queue, ^{
    @autoreleasepool {
      if (impl->client) {
        [impl->client stop];
        impl->client = nil;
      }
    }
  });
  impl_->timer = nil;
  impl_->queue = nil;
  running_.store(false, std::memory_order_release);
}

}  // namespace deckboy::platform::video
