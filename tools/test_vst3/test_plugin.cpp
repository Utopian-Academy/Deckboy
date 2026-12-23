// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// DECKBOY'S OWN TEST PLUGINS: two small VST3s whose every sample is known, so
// a check can say what a hosted plugin did to the sound to the sample, on a
// CI runner that has no plugins of its own. Never packaged, never installed.
//
//   DECKBOY_TEST_VST3_SYNTH=0  "Deckboy Test Delay", an effect. It holds the
//     sound back by kLatency frames, says so (getLatencySamples), and
//     multiplies it by Level. Two more controls misbehave on purpose:
//     Crash (past half: reads through a null pointer inside process) and
//     Stall (past half: takes 40 ms over every block). Ahead (past half: twice
//     the delay) is a look-ahead as the format has it: the host is told that
//     it moved, and it moves when the host stops and starts the plugin.
//   DECKBOY_TEST_VST3_SYNTH=1  "Deckboy Test Synth", an instrument: one sine
//     a note at its own pitch, as loud as its velocity, starting and stopping
//     on the exact sample it was told, with no envelope at all.
//
// Either takes as long to open as DECKBOY_TEST_DELAY_OPENS_MS or
// DECKBOY_TEST_SYNTH_OPENS_MS says, for the desk that must not wait for it.
//
// Built from the interface headers in native/extras/vst3-sdk (MIT) alone, the
// same ones the host is built against.

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/vsttypes.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#ifndef DECKBOY_TEST_VST3_SYNTH
#define DECKBOY_TEST_VST3_SYNTH 0
#endif

namespace Steinberg {
DEF_CLASS_IID(FUnknown)
DEF_CLASS_IID(IPluginBase)
DEF_CLASS_IID(IPluginFactory)
DEF_CLASS_IID(IPluginFactory2)
namespace Vst {
DEF_CLASS_IID(IComponent)
DEF_CLASS_IID(IAudioProcessor)
DEF_CLASS_IID(IEditController)
}  // namespace Vst
}  // namespace Steinberg

using namespace Steinberg;

namespace {

constexpr bool kSynth = DECKBOY_TEST_VST3_SYNTH != 0;
constexpr int kLatency = 2400;   // 50 ms at 48 kHz: half a frame would hide
constexpr int kParams = kSynth ? 2 : 4;
const char* const kEffectNames[4] = {"Level", "Crash", "Stall", "Ahead"};
const char* const kSynthNames[2] = {"Level", "Octave"};
// A class id each: the first byte is the only difference.
const TUID kClassId = INLINE_UID(0xDEC4B001u + DECKBOY_TEST_VST3_SYNTH, 0x7E57A001, 0x90A1B2C3, 0xD4E5F607);

void copy16(const char* from, Vst::TChar* to, int room) {
  int i = 0;
  for (; from[i] && i < room - 1; ++i) to[i] = static_cast<Vst::TChar>(from[i]);
  to[i] = 0;
}

class TestPlugin final : public Vst::IComponent, public Vst::IAudioProcessor, public Vst::IEditController {
 public:
  TestPlugin() {
    for (int p = 0; p < kParams; ++p) values_[static_cast<std::size_t>(p)] = defaultOf(p);
  }
  static double defaultOf(int p) { return p == 0 ? 1.0 : 0.0; }

  // ---- FUnknown ----
  tresult PLUGIN_API queryInterface(const TUID wanted, void** obj) override {
    const auto is = [&](const TUID id) { return FUnknownPrivate::iidEqual(wanted, id); };
    if (is(FUnknown::iid) || is(IPluginBase::iid) || is(Vst::IComponent::iid)) *obj = static_cast<Vst::IComponent*>(this);
    else if (is(Vst::IAudioProcessor::iid)) *obj = static_cast<Vst::IAudioProcessor*>(this);
    else if (is(Vst::IEditController::iid)) *obj = static_cast<Vst::IEditController*>(this);
    else {
      *obj = nullptr;
      return kNoInterface;
    }
    addRef();
    return kResultOk;
  }
  uint32 PLUGIN_API addRef() override { return static_cast<uint32>(++refs_); }
  uint32 PLUGIN_API release() override {
    const int left = --refs_;
    if (left <= 0) delete this;
    return static_cast<uint32>(std::max(0, left));
  }

  // ---- IPluginBase ----
  tresult PLUGIN_API initialize(FUnknown*) override {
    const char* const ms = std::getenv(kSynth ? "DECKBOY_TEST_SYNTH_OPENS_MS" : "DECKBOY_TEST_DELAY_OPENS_MS");
    if (ms) std::this_thread::sleep_for(std::chrono::milliseconds(std::atoi(ms)));
    return kResultOk;
  }
  tresult PLUGIN_API terminate() override { return kResultOk; }

  // ---- IComponent ----
  tresult PLUGIN_API getControllerClassId(TUID) override { return kNotImplemented; }
  tresult PLUGIN_API setIoMode(Vst::IoMode) override { return kResultOk; }
  int32 PLUGIN_API getBusCount(Vst::MediaType type, Vst::BusDirection dir) override {
    if (type == Vst::kAudio) return dir == Vst::kOutput ? 1 : (kSynth ? 0 : 1);
    return dir == Vst::kInput && kSynth ? 1 : 0;
  }
  tresult PLUGIN_API getBusInfo(Vst::MediaType type, Vst::BusDirection dir, int32 index, Vst::BusInfo& bus) override {
    if (index != 0 || getBusCount(type, dir) == 0) return kInvalidArgument;
    bus.mediaType = type;
    bus.direction = dir;
    bus.channelCount = type == Vst::kAudio ? 2 : 1;
    copy16("Main", bus.name, 128);
    bus.busType = Vst::kMain;
    bus.flags = Vst::BusInfo::kDefaultActive;
    return kResultOk;
  }
  tresult PLUGIN_API getRoutingInfo(Vst::RoutingInfo&, Vst::RoutingInfo&) override { return kNotImplemented; }
  tresult PLUGIN_API activateBus(Vst::MediaType, Vst::BusDirection, int32, TBool) override { return kResultOk; }
  tresult PLUGIN_API setActive(TBool) override {
    late_ = !kSynth && values_[3] > 0.5 ? kLatency * 2 : kLatency;
    line_.assign(static_cast<std::size_t>(late_) * 2, 0.0f);
    at_ = 0;
    for (Note& n : notes_) n = Note {};
    return kResultOk;
  }
  // The state is the values as text: "DBT1 1.000000 0.000000 ..."
  tresult PLUGIN_API setState(IBStream* stream) override {
    char text[256] {};
    int32 got = 0;
    if (!stream || stream->read(text, sizeof(text) - 1, &got) != kResultOk || std::strncmp(text, "DBT1", 4) != 0) return kResultFalse;
    const char* p = text + 4;
    for (int i = 0; i < kParams; ++i) {
      double v = 0.0;
      int used = 0;
      if (std::sscanf(p, " %lf%n", &v, &used) != 1) break;
      p += used;
      values_[static_cast<std::size_t>(i)] = v;
    }
    return kResultOk;
  }
  tresult PLUGIN_API getState(IBStream* stream) override {
    std::string text = "DBT1";
    for (int i = 0; i < kParams; ++i) {
      char b[32];
      std::snprintf(b, sizeof(b), " %.6f", values_[static_cast<std::size_t>(i)].load());
      text += b;
    }
    return stream->write(text.data(), static_cast<int32>(text.size()), nullptr);
  }

  // ---- IAudioProcessor ----
  tresult PLUGIN_API setBusArrangements(Vst::SpeakerArrangement*, int32, Vst::SpeakerArrangement*, int32) override { return kResultOk; }
  tresult PLUGIN_API getBusArrangement(Vst::BusDirection, int32, Vst::SpeakerArrangement& arr) override {
    arr = Vst::SpeakerArr::kStereo;
    return kResultOk;
  }
  tresult PLUGIN_API canProcessSampleSize(int32 size) override { return size == Vst::kSample32 ? kResultTrue : kResultFalse; }
  uint32 PLUGIN_API getLatencySamples() override { return kSynth ? 0 : static_cast<uint32>(late_); }
  tresult PLUGIN_API setupProcessing(Vst::ProcessSetup& setup) override {
    rate_ = setup.sampleRate;
    return kResultOk;
  }
  tresult PLUGIN_API setProcessing(TBool) override { return kResultOk; }
  uint32 PLUGIN_API getTailSamples() override { return 0; }

  tresult PLUGIN_API process(Vst::ProcessData& data) override {
    if (data.numSamples <= 0 || data.numOutputs < 1) return kResultOk;
    const int n = data.numSamples;
    // Each control as a ramp over the block: the value it had, then the
    // points it was sent, held from each point on.
    std::vector<float> level(static_cast<std::size_t>(n), static_cast<float>(values_[0].load()));
    if (data.inputParameterChanges) {
      for (int32 q = 0; q < data.inputParameterChanges->getParameterCount(); ++q) {
        Vst::IParamValueQueue* queue = data.inputParameterChanges->getParameterData(q);
        if (!queue) continue;
        const Vst::ParamID id = queue->getParameterId();
        for (int32 k = 0; k < queue->getPointCount(); ++k) {
          int32 offset = 0;
          Vst::ParamValue v = 0;
          if (queue->getPoint(k, offset, v) != kResultOk || id >= static_cast<Vst::ParamID>(kParams)) continue;
          values_[id] = v;
          tellAhead(id, v);
          if (id == 0) std::fill(level.begin() + std::clamp<int32>(offset, 0, n), level.end(), static_cast<float>(v));
        }
      }
    }
    float* L = data.outputs[0].channelBuffers32[0];
    float* R = data.outputs[0].channelBuffers32[1];
    if (kSynth) {
      std::fill(L, L + n, 0.0f);
      std::fill(R, R + n, 0.0f);
      int at = 0;
      const int32 events = data.inputEvents ? data.inputEvents->getEventCount() : 0;
      for (int32 k = 0; k < events; ++k) {
        Vst::Event e {};
        if (data.inputEvents->getEvent(k, e) != kResultOk) continue;
        const int to = std::clamp<int>(e.sampleOffset, at, n);
        sing(L, R, level, at, to);
        at = to;
        if (e.type == Vst::Event::kNoteOnEvent) start(e.noteOn);
        else if (e.type == Vst::Event::kNoteOffEvent) stopNote(e.noteOff);
      }
      sing(L, R, level, at, n);
      return kResultOk;
    }
    if (values_[1] > 0.5) {
      volatile int* nowhere = nullptr;
      *nowhere = 1;   // the crash this plugin is here to have
    }
    if (values_[2] > 0.5) std::this_thread::sleep_for(std::chrono::milliseconds(40));
    const float* inL = data.numInputs > 0 ? data.inputs[0].channelBuffers32[0] : nullptr;
    const float* inR = data.numInputs > 0 ? data.inputs[0].channelBuffers32[1] : nullptr;
    for (int i = 0; i < n; ++i) {
      const float outL = line_[at_ * 2], outR = line_[at_ * 2 + 1];
      line_[at_ * 2] = inL ? inL[i] : 0.0f;
      line_[at_ * 2 + 1] = inR ? inR[i] : 0.0f;
      if (++at_ >= static_cast<std::size_t>(late_)) at_ = 0;
      L[i] = outL * level[static_cast<std::size_t>(i)];
      R[i] = outR * level[static_cast<std::size_t>(i)];
    }
    return kResultOk;
  }

  // ---- IEditController ----
  tresult PLUGIN_API setComponentState(IBStream* stream) override { return setState(stream); }
  int32 PLUGIN_API getParameterCount() override { return kParams; }
  tresult PLUGIN_API getParameterInfo(int32 index, Vst::ParameterInfo& info) override {
    if (index < 0 || index >= kParams) return kInvalidArgument;
    info = Vst::ParameterInfo {};
    info.id = static_cast<Vst::ParamID>(index);
    copy16(kSynth ? kSynthNames[index] : kEffectNames[index], info.title, 128);
    copy16(kSynth ? kSynthNames[index] : kEffectNames[index], info.shortTitle, 128);
    info.defaultNormalizedValue = defaultOf(index);
    info.unitId = 0;
    info.flags = Vst::ParameterInfo::kCanAutomate;
    return kResultOk;
  }
  tresult PLUGIN_API getParamStringByValue(Vst::ParamID, Vst::ParamValue v, Vst::String128 out) override {
    char b[32];
    std::snprintf(b, sizeof(b), "%.2f", v);
    copy16(b, out, 128);
    return kResultOk;
  }
  tresult PLUGIN_API getParamValueByString(Vst::ParamID, Vst::TChar*, Vst::ParamValue&) override { return kNotImplemented; }
  Vst::ParamValue PLUGIN_API normalizedParamToPlain(Vst::ParamID, Vst::ParamValue v) override { return v; }
  Vst::ParamValue PLUGIN_API plainParamToNormalized(Vst::ParamID, Vst::ParamValue v) override { return v; }
  Vst::ParamValue PLUGIN_API getParamNormalized(Vst::ParamID id) override {
    return id < static_cast<Vst::ParamID>(kParams) ? shown_[id].load() < 0.0 ? values_[id].load() : shown_[id].load() : 0.0;
  }
  // The editor's own copy: a host that only sets this has changed nothing
  // that can be heard, and the check must be able to tell.
  tresult PLUGIN_API setParamNormalized(Vst::ParamID id, Vst::ParamValue v) override {
    if (id >= static_cast<Vst::ParamID>(kParams)) return kInvalidArgument;
    shown_[id] = v;
    return kResultOk;
  }
  tresult PLUGIN_API setComponentHandler(Vst::IComponentHandler* handler) override {
    handler_ = handler;
    return kResultOk;
  }
  IPlugView* PLUGIN_API createView(FIDString) override { return nullptr; }

 private:
  virtual ~TestPlugin() = default;

  void tellAhead(Vst::ParamID id, double v) {
    if (kSynth || id != 3 || (v > 0.5 ? kLatency * 2 : kLatency) == late_) return;
    if (Vst::IComponentHandler* const host = handler_) host->restartComponent(Vst::kLatencyChanged);
  }

  struct Note {
    bool on = false;
    int pitch = 0;
    int32 id = -1;
    float velocity = 0.0f;
    double phase = 0.0;
  };
  void start(const Vst::NoteOnEvent& e) {
    for (Note& n : notes_) {
      if (n.on) continue;
      n = Note {true, e.pitch, e.noteId, e.velocity, 0.0};
      return;
    }
  }
  void stopNote(const Vst::NoteOffEvent& e) {
    for (Note& n : notes_) {
      if (n.on && (e.noteId >= 0 ? n.id == e.noteId : n.pitch == e.pitch)) {
        n.on = false;
        return;
      }
    }
  }
  void sing(float* L, float* R, const std::vector<float>& level, int from, int to) {
    const double shift = values_[1] > 0.5 ? 12.0 : 0.0;
    for (Note& n : notes_) {
      if (!n.on) continue;
      const double step = 440.0 * std::pow(2.0, (n.pitch + shift - 69.0) / 12.0) / rate_;
      for (int i = from; i < to; ++i) {
        const float v = static_cast<float>(std::sin(n.phase * 2.0 * 3.14159265358979323846)) * n.velocity * 0.25f *
                        level[static_cast<std::size_t>(i)];
        L[i] += v;
        R[i] += v;
        n.phase += step;
        n.phase -= std::floor(n.phase);
      }
    }
  }

  std::atomic<int> refs_ {1};
  std::array<std::atomic<double>, 4> values_ {};
  std::array<std::atomic<double>, 4> shown_ {-1.0, -1.0, -1.0, -1.0};
  std::atomic<Vst::IComponentHandler*> handler_ {nullptr};
  std::atomic<int> late_ {kLatency};
  std::array<Note, 32> notes_ {};
  std::vector<float> line_ = std::vector<float>(static_cast<std::size_t>(kLatency) * 2, 0.0f);
  std::size_t at_ = 0;
  double rate_ = 48000.0;
};

class TestFactory final : public IPluginFactory2 {
 public:
  tresult PLUGIN_API queryInterface(const TUID wanted, void** obj) override {
    if (FUnknownPrivate::iidEqual(wanted, FUnknown::iid) || FUnknownPrivate::iidEqual(wanted, IPluginFactory::iid) ||
        FUnknownPrivate::iidEqual(wanted, IPluginFactory2::iid)) {
      *obj = this;
      return kResultOk;
    }
    *obj = nullptr;
    return kNoInterface;
  }
  uint32 PLUGIN_API addRef() override { return 1; }
  uint32 PLUGIN_API release() override { return 1; }
  tresult PLUGIN_API getFactoryInfo(PFactoryInfo* info) override {
    *info = PFactoryInfo {};
    std::snprintf(info->vendor, sizeof(info->vendor), "Deckboy");
    return kResultOk;
  }
  int32 PLUGIN_API countClasses() override { return 1; }
  tresult PLUGIN_API getClassInfo(int32 index, PClassInfo* info) override {
    if (index != 0) return kInvalidArgument;
    *info = PClassInfo {};
    std::memcpy(info->cid, kClassId, sizeof(TUID));
    info->cardinality = PClassInfo::kManyInstances;
    std::snprintf(info->category, sizeof(info->category), "%s", kVstAudioEffectClass);
    std::snprintf(info->name, sizeof(info->name), "%s", kSynth ? "Deckboy Test Synth" : "Deckboy Test Delay");
    return kResultOk;
  }
  tresult PLUGIN_API getClassInfo2(int32 index, PClassInfo2* info) override {
    if (index != 0) return kInvalidArgument;
    *info = PClassInfo2 {};
    std::memcpy(info->cid, kClassId, sizeof(TUID));
    info->cardinality = PClassInfo::kManyInstances;
    std::snprintf(info->category, sizeof(info->category), "%s", kVstAudioEffectClass);
    std::snprintf(info->name, sizeof(info->name), "%s", kSynth ? "Deckboy Test Synth" : "Deckboy Test Delay");
    std::snprintf(info->subCategories, sizeof(info->subCategories), "%s", kSynth ? "Instrument|Synth" : "Fx|Delay");
    std::snprintf(info->vendor, sizeof(info->vendor), "Deckboy");
    return kResultOk;
  }
  tresult PLUGIN_API createInstance(FIDString cid, FIDString iid, void** obj) override {
    if (std::memcmp(cid, kClassId, sizeof(TUID)) != 0) return kNoInterface;
    auto* plugin = new TestPlugin();
    const tresult found = plugin->queryInterface(iid, obj);
    plugin->release();
    return found;
  }
};

}  // namespace

#if defined(_WIN32)
#define DECKBOY_TEST_EXPORT extern "C" __declspec(dllexport)
#else
#define DECKBOY_TEST_EXPORT extern "C" __attribute__((visibility("default")))
#endif

DECKBOY_TEST_EXPORT IPluginFactory* GetPluginFactory() {
  static TestFactory factory;
  return &factory;
}
#if defined(_WIN32)
DECKBOY_TEST_EXPORT bool InitDll() { return true; }
DECKBOY_TEST_EXPORT bool ExitDll() { return true; }
#elif defined(__APPLE__)
DECKBOY_TEST_EXPORT bool bundleEntry(void*) { return true; }
DECKBOY_TEST_EXPORT bool bundleExit() { return true; }
#else
DECKBOY_TEST_EXPORT bool ModuleEntry(void*) { return true; }
DECKBOY_TEST_EXPORT bool ModuleExit() { return true; }
#endif
