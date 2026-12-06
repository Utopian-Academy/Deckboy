// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#include "platform/system_voice.hpp"
#include "platform/system_voice_detail.hpp"
#import <AVFoundation/AVFoundation.h>
#import <dispatch/dispatch.h>
#include <cmath>
#include <memory>
#include <mutex>

namespace deckboy::platform {
namespace {
struct RenderState {
  std::mutex mutex;
  std::vector<float> mono;
  double rate = 0;
  std::string error;
  bool finished = false;
};
NSString* string(const std::string& value) {
  return [[NSString alloc] initWithBytes:value.data() length:value.size() encoding:NSUTF8StringEncoding];
}
}
std::vector<SystemVoice> systemVoices() {
  // Only where a voice can also be rendered (writeUtterance, 10.15): the Intel
  // bundle still opens on 10.13, and a voice listed there could never speak.
  if (@available(macOS 10.15, *)) {
    @autoreleasepool {
      std::vector<SystemVoice> result;
      for (AVSpeechSynthesisVoice* voice in [AVSpeechSynthesisVoice speechVoices]) {
        result.push_back({voice.identifier.UTF8String ?: "", voice.name.UTF8String ?: "",
                          voice.language.UTF8String ?: ""});
      }
      return result;
    }
  }
  return {};
}
bool renderSystemVoice(const std::string& id, const std::string& text, int rate,
                       std::vector<float>& samples, std::string& why) {
  if (!system_voice_detail::validRequest(id, text, rate, samples, why)) return false;
  // writeUtterance:toBufferCallback: is macOS 10.15+. The Apple Silicon build
  // targets 12.0, but the Intel bundle still opens on 10.13 (CI's
  // macos-15-intel bundle), so it is asked for, not assumed.
  if (@available(macOS 10.15, *)) {
  @autoreleasepool {
    {
      NSString* identifier = string(id);
      NSString* speech = string(text);
      if (!identifier || !speech) { why = "speech text or voice id is not valid utf-8"; return false; }
      AVSpeechSynthesisVoice* voice = [AVSpeechSynthesisVoice voiceWithIdentifier:identifier];
      if (!voice) { why = "that voice is not on this computer"; return false; }
      AVSpeechUtterance* utterance = [[AVSpeechUtterance alloc] initWithString:speech];
      utterance.voice = voice;
      AVSpeechSynthesizer* synth = [[AVSpeechSynthesizer alloc] init];
      const auto state = std::make_shared<RenderState>();
      dispatch_semaphore_t done = dispatch_semaphore_create(0);
      // The block owns its state and semaphore, including after timeout. It
      // never captures the caller's output references or a stack semaphore.
      [synth writeUtterance:utterance toBufferCallback:^(AVAudioBuffer* buffer) {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (state->finished) return;
        AVAudioPCMBuffer* pcm = [buffer isKindOfClass:[AVAudioPCMBuffer class]] ? (AVAudioPCMBuffer*)buffer : nil;
        if (!pcm) {
          state->error = "the voice returned unsupported audio";
        } else if (pcm.frameLength == 0) {
          state->finished = true;
          dispatch_semaphore_signal(done);
          return;
        } else {
          const auto channels = pcm.format.channelCount;
          const double sourceRate = pcm.format.sampleRate;
          const auto format = pcm.format.commonFormat;
          if (!channels || !std::isfinite(sourceRate) || sourceRate <= 0 ||
              (state->rate != 0 && state->rate != sourceRate) ||
              (format != AVAudioPCMFormatFloat32 && format != AVAudioPCMFormatFloat64 &&
               format != AVAudioPCMFormatInt16 && format != AVAudioPCMFormatInt32)) {
            state->error = "the voice returned unsupported audio";
          } else if (state->mono.size() + pcm.frameLength > sourceRate * 60) {
            state->error = "speech audio is too long or too short";
          } else {
            state->rate = sourceRate;
            const bool interleaved = pcm.format.interleaved;
            for (AVAudioFrameCount frame = 0; frame < pcm.frameLength; ++frame) {
              double sum = 0;
              for (AVAudioChannelCount channel = 0; channel < channels; ++channel) {
                const auto plane = interleaved ? 0 : channel;
                const size_t index = interleaved ? static_cast<size_t>(frame) * channels + channel : frame;
                switch (format) {
                  case AVAudioPCMFormatFloat32: sum += pcm.floatChannelData[plane][index]; break;
                  case AVAudioPCMFormatFloat64: {
                    const auto* data = static_cast<const double*>(pcm.audioBufferList->mBuffers[plane].mData);
                    sum += data[index]; break;
                  }
                  case AVAudioPCMFormatInt16: sum += pcm.int16ChannelData[plane][index] / 32768.0; break;
                  case AVAudioPCMFormatInt32: sum += pcm.int32ChannelData[plane][index] / 2147483648.0; break;
                  default: break;
                }
              }
              state->mono.push_back(static_cast<float>(sum / channels));
            }
          }
        }
        if (!state->error.empty()) {
          state->finished = true;
          dispatch_semaphore_signal(done);
        }
      }];
      const bool timedOut = dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 30LL * NSEC_PER_SEC)) != 0;
      std::vector<float> mono; double sourceRate = 0;
      {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->finished = true;
        why = timedOut ? "speech rendering timed out" : state->error;
        mono = std::move(state->mono); sourceRate = state->rate;
      }
      if (!why.empty()) { [synth stopSpeakingAtBoundary:AVSpeechBoundaryImmediate]; return false; }
      return system_voice_detail::resample(mono, sourceRate, rate, samples, why);
    }
  }
  }
  why = "the computer's own voices need macOS 10.15 or newer";
  return false;
}
} // namespace deckboy::platform
