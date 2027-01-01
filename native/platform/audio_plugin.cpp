// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// audio_plugin.cpp — Finding and loading third-party audio plugins.
//
// Two halves that are deliberately separable:
//
//   THE SCAN is filesystem work and needs no SDK. It walks the folders each
//   platform keeps plugins in and reports what is there. A build without VST3
//   support still scans, so the inspector can say "you have 50 plugins and this
//   build cannot load them" rather than showing an empty list that reads as
//   "you own none".
//
//   THE HOST needs the SDK and lives behind DECKBOY_HAS_VST3.
//
// Header: audio_plugin.hpp, which carries the licensing note on formats and the
// reasoning about the audio thread.
// ============================================================================

#include "platform/audio_plugin.hpp"
#include "platform/audio_plugin_paths.hpp"

#include <algorithm>
#include <atomic>
#include <csetjmp>
#include <csignal>
#include <cstdlib>
#include "core/fs.hpp"
#include <memory>
#include <chrono>
#include <map>
#include <mutex>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>

#if defined(_WIN32)
// For the structured-exception guard around a plugin's code. Included HERE
// rather than relied upon: the VST3 backend also includes it, so a build WITH
// the SDK compiled fine and a build WITHOUT it -- which is what CI builds, and
// what anyone without the SDK builds -- did not. The guard is in the file
// whatever the SDK situation is, so its header has to be too.
#include <windows.h>
#include <objbase.h>   // CoInitializeEx, for PluginOpener's threads
#endif

namespace deckboy::platform::audioplugin {
namespace {

namespace fs = dbfs;

// Where VST2s live, which is a different set of folders from VST3 and much
// less standardised -- there was never a spec for it, only a habit. Only ever
// consulted in a build that turned VST2 on; see the ENABLE_VST2 block in
// CMakeLists.txt for why that is not the build you are running.
std::vector<fs::path> vst2SearchPaths() {
  std::vector<fs::path> paths;
#if defined(DECKBOY_HAS_VST2)
  auto env = [](const char* name) -> std::string {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
  };
#if defined(_WIN32)
  // VSTPluginsPath is what installers have set for twenty years; the two
  // Program Files spellings are where they put things when it is unset.
  const std::string configured = env("VST_PATH");
  if (!configured.empty()) {
    paths.emplace_back(configured);
  }
  const std::string programFiles = env("ProgramFiles");
  if (!programFiles.empty()) {
    paths.emplace_back(fs::path(programFiles) / "VSTPlugins");
    paths.emplace_back(fs::path(programFiles) / "Steinberg" / "VSTPlugins");
  }
  const std::string commonFiles = env("CommonProgramFiles");
  if (!commonFiles.empty()) {
    paths.emplace_back(fs::path(commonFiles) / "VST2");
  }
#elif defined(__APPLE__)
  const std::string home = env("HOME");
  if (!home.empty()) {
    paths.emplace_back(fs::path(home) / "Library" / "Audio" / "Plug-Ins" / "VST");
  }
  paths.emplace_back("/Library/Audio/Plug-Ins/VST");
#else
  const std::string home = env("HOME");
  if (!home.empty()) {
    paths.emplace_back(fs::path(home) / ".vst");
  }
  paths.emplace_back("/usr/lib/vst");
  paths.emplace_back("/usr/local/lib/vst");
#endif
#endif  // DECKBOY_HAS_VST2
  return paths;
}

// Where each platform keeps its VST3s. The user folder comes FIRST: a plugin
// installed for one user shadows a system copy of the same thing, which is what
// every other host does and what an operator expects when they install a demo
// over a licensed build.
std::vector<fs::path> vst3SearchPaths() {
  std::vector<fs::path> paths;
  auto env = [](const char* name) -> std::string {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
  };
  // A folder of the operator's own, before the format's: plugins kept on the
  // show drive, or the ones a check brings with it (tools/test_vst3). Several
  // are parted as PATH is.
#if defined(_WIN32)
  constexpr char kParting = ';';
#else
  constexpr char kParting = ':';
#endif
  const std::string own = env("DECKBOY_VST3_PATH");
  for (std::size_t at = 0; at < own.size();) {
    const std::size_t end = std::min(own.find(kParting, at), own.size());
    if (end > at) paths.emplace_back(own.substr(at, end - at));
    at = end + 1;
  }
#if defined(_WIN32)
  const std::string localAppData = env("LOCALAPPDATA");
  if (!localAppData.empty()) {
    paths.emplace_back(fs::path(localAppData) / "Programs" / "Common" / "VST3");
  }
  const std::string commonFiles = env("CommonProgramFiles");
  if (!commonFiles.empty()) {
    paths.emplace_back(fs::path(commonFiles) / "VST3");
  } else {
    paths.emplace_back("C:/Program Files/Common Files/VST3");
  }
#elif defined(__APPLE__)
  const std::string home = env("HOME");
  if (!home.empty()) {
    paths.emplace_back(fs::path(home) / "Library" / "Audio" / "Plug-Ins" / "VST3");
  }
  paths.emplace_back("/Library/Audio/Plug-Ins/VST3");
#else
  const std::string home = env("HOME");
  if (!home.empty()) {
    paths.emplace_back(fs::path(home) / ".vst3");
  }
  // The locations the Linux VST3 spec names, in its order.
  paths.emplace_back("/usr/lib/vst3");
  paths.emplace_back("/usr/local/lib/vst3");
#endif
  return paths;
}

// A .vst3 is EITHER a single module file or a bundle directory, depending on
// the platform and on how old the plugin is. Both spellings are in the wild on
// Windows -- the Neutron plugins on this machine ship plain .dll files beside
// bundle directories -- so the scan accepts a directory or a file and lets the
// loader work out which.
bool looksLikePlugin(const fs::directory_entry& entry) {
  std::error_code ec;
  const fs::path& p = entry.path();
  std::string ext = p.extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (ext == ".vst3") {
    return entry.is_directory(ec) || entry.is_regular_file(ec);
  }
#if defined(_WIN32)
  // A .dll INSIDE a VST3 folder is a VST3 module that kept the old extension --
  // iZotope ship every Neutron component that way, 35 of them on the machine
  // this was written on, and a scan that only accepted ".vst3" reported a
  // library a third smaller than the operator knows they have. Whether it is
  // really a VST3 is settled by asking the module for its factory, not by its
  // name, so the loader has the last word and a VST2 left in the wrong folder
  // simply fails to open.
  if (ext == ".dll") {
    return entry.is_regular_file(ec);
  }
#endif
  return false;
}

void scanFolder(const fs::path& root, std::vector<PluginDescriptor>& out, int depth) {
  std::error_code ec;
  if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) {
    return;
  }
  for (const auto& entry : fs::directory_iterator(root, ec)) {
    if (ec) {
      break;
    }
    if (looksLikePlugin(entry)) {
      PluginDescriptor d;
      d.format = "vst3";
      d.path = entry.path().string();
      d.name = entry.path().stem().string();
      // The vendor is the folder a plugin sits in when the installer made one
      // ("VST3/FabFilter/Pro-Q 4.vst3"), which is how every vendor ships.
      // Left empty at the top level rather than guessed.
      if (depth > 0) {
        d.vendor = root.filename().string();
      }
      // Until the module is opened, the plugin's real class id is unknown, so
      // the id is its path. openAudioPlugin accepts both spellings and the
      // descriptor is upgraded to the class id once the SDK has read it.
      d.id = "vst3:" + d.path;
      out.push_back(std::move(d));
      continue;
    }
    std::error_code dirEc;
    if (entry.is_directory(dirEc) && depth < 2) {
      // Vendors nest one level ("VST3/Arturia/..."), and a couple nest twice.
      // Deeper than that is somebody's sample library and not worth the stat
      // calls on a machine with a slow drive.
      scanFolder(entry.path(), out, depth + 1);
    }
  }
}

// A VST2 is a bare shared library with the platform's own extension -- there
// is no bundle, no manifest and nothing in the name that says what it is. So
// this accepts the extension and lets the LOADER decide: a library with no
// VSTPluginMain is not a plugin, and that question is answered by asking,
// not by guessing from a file name.
void scanVst2Folder(const fs::path& root, std::vector<PluginDescriptor>& out,
                    int depth) {
#if defined(DECKBOY_HAS_VST2)
  std::error_code ec;
  if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) {
    return;
  }
#if defined(_WIN32)
  const char* kExt = ".dll";
#elif defined(__APPLE__)
  const char* kExt = ".vst";
#else
  const char* kExt = ".so";
#endif
  for (const auto& entry : fs::directory_iterator(root, ec)) {
    if (ec) {
      break;
    }
    std::string ext = entry.path().extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext == kExt) {
      PluginDescriptor d;
      d.format = "vst2";
      d.path = entry.path().string();
      d.name = entry.path().stem().string();
      if (depth > 0) {
        d.vendor = root.filename().string();
      }
      d.id = "vst2:" + d.path;
      out.push_back(std::move(d));
      continue;
    }
    std::error_code dirEc;
    if (entry.is_directory(dirEc) && depth < 2) {
      scanVst2Folder(entry.path(), out, depth + 1);
    }
  }
#else
  (void)root; (void)out; (void)depth;
#endif
}

}  // namespace
}  // namespace deckboy::platform::audioplugin

// The SDK's headers have to be included at global scope, so the VST3 half opens
// the namespace again for itself rather than being pulled inside this one.
#if defined(DECKBOY_HAS_VST3)
#include "platform/audio_plugin_vst3.inc"
#endif

// OFF unless a builder with their own licence turned it on. See the file's
// own header, and the ENABLE_VST2 block in CMakeLists.txt.
#if defined(DECKBOY_HAS_VST2)
#include "platform/audio_plugin_vst2.inc"
#endif

namespace deckboy::platform::audioplugin {

std::vector<std::string> audioPluginSearchPaths() {
  std::vector<std::string> out;
  for (const auto& p : vst3SearchPaths()) {
    out.push_back(p.string());
  }
  for (const auto& p : vst2SearchPaths()) {
    out.push_back(p.string());
  }
  return out;
}

std::vector<PluginDescriptor> scanAudioPlugins() {
  std::vector<PluginDescriptor> found;
  for (const auto& root : vst3SearchPaths()) {
    scanFolder(root, found, 0);
  }
  for (const auto& root : vst2SearchPaths()) {
    scanVst2Folder(root, found, 0);
  }
  // Stable order, so the picker does not reshuffle itself between runs and an
  // operator can learn where their reverb sits in the list.
  std::sort(found.begin(), found.end(), [](const PluginDescriptor& a, const PluginDescriptor& b) {
    if (a.vendor != b.vendor) {
      return a.vendor < b.vendor;
    }
    return a.name < b.name;
  });
  return found;
}

#if defined(DECKBOY_HAS_VST3)
// Defined in audio_plugin_vst3.inc.
std::unique_ptr<AudioPluginInstance> openVst3Plugin(const std::string& path,
                                                    double sampleRate,
                                                    int maxBlockFrames);
#endif
#if defined(DECKBOY_HAS_VST2)
// Defined in audio_plugin_vst2.inc.
std::unique_ptr<AudioPluginInstance> openVst2Plugin(const std::string& path,
                                                    double sampleRate,
                                                    int maxBlockFrames);
#endif

bool audioPluginsSupported() {
#if defined(DECKBOY_HAS_VST3)
  return true;
#else
  return false;
#endif
}

namespace {

#if defined(DECKBOY_HAS_VST3)
// ── A PLUGIN THAT CRASHES MUST NOT TAKE THE SHOW WITH IT ────────────────────
//
// Loading a plugin runs somebody else's initialisation: it reads files, talks
// to licence servers, spins up threads and, on the evidence, sometimes falls
// over. It did here -- opening every plugin on one machine in turn died on the
// forty-first, while that same plugin and the one before it both load
// perfectly on their own. Whatever the interaction is, the host cannot be the
// thing that disappears over it.
//
// So the open runs inside a guard (guardedThunk below), and an access violation
// in a plugin's own code becomes "that plugin would not load" -- the same
// answer as any other refusal, reported the same way. On Windows the guard is
// its own function with no C++ objects in the frame, because __try cannot
// coexist with unwinding.
//
// This is not a substitute for scanning out of process, which is what a DAW
// does and what this should become. It is the difference between one plugin
// being unavailable and the operator's deck vanishing mid-show.
//
// ── AND NOT WHILE IT PLAYS EITHER ───────────────────────────────────────────
//
// The same promise for every later call. A fault in a plugin's own code while
// it processes a block (or is handed a knob, or asked for its settings) is
// caught on the thread it happened on, that plugin is out of the chain, and
// the block goes on as it came in.
//
// Windows: a structured-exception frame round the call. Everywhere else: our
// own signal handler, put in front of the desk's crash handler the first time
// a plugin is opened. It jumps back only for a thread that is inside a guarded
// call; any other fault gets the handler that was there before, and with it
// the crash log, as if this were not here.
//
// What it cannot do: a plugin that has written over somebody else's memory, or
// run off the end of the stack, can still take the desk with it. Only a
// process of its own would stop that.
#if defined(_WIN32)
int guardedThunk(void (*call)(void*), void* context) {
  __try {
    call(context);
    return 1;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0;
  }
}
#else
constexpr int kGuardedSignals[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT};
struct sigaction gPreviousActions[5] {};
thread_local sigjmp_buf* tGuard = nullptr;

void onGuardedSignal(int sig, siginfo_t*, void*) {
  if (tGuard) {
    siglongjmp(*tGuard, 1);
  }
  for (int i = 0; i < 5; ++i) {
    if (kGuardedSignals[i] == sig) {
      sigaction(sig, &gPreviousActions[i], nullptr);
    }
  }
  raise(sig);   // blocked until we return, then it is the old handler's
}

void installGuard() {
  static std::once_flag once;
  std::call_once(once, [] {
    for (int i = 0; i < 5; ++i) {
      struct sigaction sa {};
      sa.sa_sigaction = onGuardedSignal;
      sigemptyset(&sa.sa_mask);
      sa.sa_flags = SA_SIGINFO;
      sigaction(kGuardedSignals[i], &sa, &gPreviousActions[i]);
    }
  });
}

int guardedThunk(void (*call)(void*), void* context) {
  sigjmp_buf here;
  sigjmp_buf* const outer = tGuard;
  if (sigsetjmp(here, 1) != 0) {
    tGuard = outer;
    return 0;
  }
  tGuard = &here;
  call(context);
  tGuard = outer;
  return 1;
}
#endif

// A callable through the guard. Exceptions are the plugin's failure too.
template <typename Call>
bool guarded(Call&& call) {
  struct Box {
    std::remove_reference_t<Call>* call;
    bool threw = false;
  } box {&call};
  const int returned = guardedThunk(
    [](void* raw) {
      Box* b = static_cast<Box*>(raw);
      try {
        (*b->call)();
      } catch (...) {
        b->threw = true;
      }
    },
    &box);
  return returned != 0 && !box.threw;
}

// Any format's instance, with every call that runs its code guarded.
class GuardedInstance final : public AudioPluginInstance {
 public:
  explicit GuardedInstance(std::unique_ptr<AudioPluginInstance> inner) : inner_(std::move(inner)) {}
  ~GuardedInstance() override {
    if (crashed_.load(std::memory_order_acquire)) {
      (void) inner_.release();
      return;
    }
    AudioPluginInstance* raw = inner_.release();
    guarded([raw] { delete raw; });
  }
  bool process(float* interleavedStereo, int frames) override {
    bool ran = false;
    run([&] { ran = inner_->process(interleavedStereo, frames); });
    return ran && !crashed();
  }
  const std::vector<PluginParameter>& parameters() const override { return inner_->parameters(); }
  void setParameter(std::uint32_t id, double normalised) override {
    run([&] { inner_->setParameter(id, normalised); });
  }
  double parameter(std::uint32_t id) const override {
    double value = 0.0;
    run([&] { value = inner_->parameter(id); });
    return value;
  }
  void noteOn(int channel, int key, double velocity) override { inner_->noteOn(channel, key, velocity); }
  void noteOff(int channel, int key) override { inner_->noteOff(channel, key); }
  void noteAt(bool on, int key, double velocity, double cents, int offset, int id) override {
    inner_->noteAt(on, key, velocity, cents, offset, id);
  }
  std::string saveState() const override {
    std::string state;
    run([&] { state = inner_->saveState(); });
    return crashed() ? std::string() : state;
  }
  bool loadState(const std::string& state) override {
    bool loaded = false;
    run([&] { loaded = inner_->loadState(state); });
    return loaded && !crashed();
  }
  bool overran() const override { return inner_->overran(); }
  bool crashed() const override { return crashed_.load(std::memory_order_acquire); }
  int latencyFrames() const override { return inner_->latencyFrames(); }
  void settle() override { run([&] { inner_->settle(); }); }
  bool latencyMoved() override {
    bool moved = false;
    run([&] { moved = inner_->latencyMoved(); });
    return moved && !crashed();
  }
  bool setOffline() override {
    bool configured = false;
    run([&] { configured = inner_->setOffline(); });
    return configured && !crashed();
  }
  void setBudgeted(bool on) override { inner_->setBudgeted(on); }
  const PluginDescriptor& descriptor() const override { return inner_->descriptor(); }

 private:
  template <typename Call>
  void run(Call&& call) const {
    if (!crashed() && !guarded(call)) {
      crashed_.store(true, std::memory_order_release);
    }
  }
  std::unique_ptr<AudioPluginInstance> inner_;
  mutable std::atomic<bool> crashed_ {false};
};
#endif  // DECKBOY_HAS_VST3

}  // namespace

std::unique_ptr<AudioPluginInstance> openAudioPlugin(const std::string& id,
                                                     double sampleRate,
                                                     int maxBlockFrames) {
  (void)sampleRate;
  (void)maxBlockFrames;
#if defined(DECKBOY_HAS_VST3)
  // Ids are "<format>:<reference>". Only vst3 exists today; the split is here
  // so a second format is a branch rather than a rewrite.
  const std::string::size_type colon = id.find(':');
  if (colon == std::string::npos) {
    return nullptr;
  }
  const std::string format = id.substr(0, colon);
  const std::string reference = id.substr(colon + 1);
  std::unique_ptr<AudioPluginInstance> (*opener)(const std::string&, double, int) =
    nullptr;
  std::vector<fs::path> roots;
  if (format == "vst3") {
    opener = &openVst3Plugin;
    roots = vst3SearchPaths();
  }
#if defined(DECKBOY_HAS_VST2)
  if (format == "vst2") {
    opener = &openVst2Plugin;
    roots = vst2SearchPaths();
  }
#endif
  // The id comes from a show, and a show can come from anybody.
  if (!opener || !pluginPathAllowed(reference, roots)) {
    return nullptr;
  }
  std::unique_ptr<AudioPluginInstance> instance;
#if !defined(_WIN32)
  installGuard();
#endif
  // Abandoned rather than deleted when it crashes on the way up: whatever
  // state the plugin left behind, running more of its code is not the way out.
  if (!guarded([&] { instance = opener(reference, sampleRate, maxBlockFrames); })) {
    (void) instance.release();
    return nullptr;
  }
  if (!instance) {
    return nullptr;
  }
  return std::make_unique<GuardedInstance>(std::move(instance));
#else
  (void)id;
  return nullptr;
#endif
}

// ── PluginOpener ─────────────────────────────────────────────────────────────
struct PluginOpener::Impl {
  struct Job {
    PluginOpener::Status status = PluginOpener::Status::Idle;
    // A probe can give a ready instance back while another caller is opening
    // the same key. Keep the in-flight job until its own worker completes.
    bool opening = false;
    std::unique_ptr<AudioPluginInstance> ready;
    std::chrono::steady_clock::time_point started {};
    std::chrono::steady_clock::time_point readySince {};
    bool told = false;
    std::string id;
  };
  mutable std::mutex mutex;
  std::map<std::string, Job> jobs;
  std::atomic<std::uint64_t> finished {0};

  static std::string key(const std::string& id, double rate, int block) {
    return id + "|" + std::to_string(static_cast<long long>(rate)) + "|" + std::to_string(block);
  }
};

PluginOpener& PluginOpener::get() {
  static PluginOpener opener;
  return opener;
}

PluginOpener::Impl& PluginOpener::impl() const {
  // Never destroyed: a thread still inside a plugin that will not finish
  // writes here when it does, possibly after the app has begun to exit.
  static Impl* const shared = new Impl();
  return *shared;
}

PluginOpener::Status PluginOpener::request(const std::string& id, double rate, int block) {
  Impl& m = impl();
  const std::string k = Impl::key(id, rate, block);
  {
    std::lock_guard<std::mutex> lock(m.mutex);
    Impl::Job& job = m.jobs[k];
    if (job.status != Status::Idle) return job.status;
    job.status = Status::Opening;
    job.opening = true;
    job.started = std::chrono::steady_clock::now();
    job.id = id;
    job.told = false;
  }
  std::thread([&m, k, id, rate, block] {
#if defined(_WIN32)
    // Some plugins use COM while they start, and expect an apartment of their
    // own, as a host's main thread has; a licence window runs its own loop.
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
#endif
    std::unique_ptr<AudioPluginInstance> opened;
    try {
      opened = openAudioPlugin(id, rate, block);
    } catch (...) {
      opened.reset();
    }
    {
      std::lock_guard<std::mutex> lock(m.mutex);
      const auto it = m.jobs.find(k);
      if (it != m.jobs.end() && it->second.opening) {
        Impl::Job& job = it->second;
        job.opening = false;
        // If the probe has returned another good instance, keep it. A spare
        // from this open is destroyed only after we have left the mutex.
        if (!job.ready) {
          job.status = opened ? Status::Ready : Status::Failed;
          job.ready = std::move(opened);
          job.readySince = std::chrono::steady_clock::now();
        }
      }
    }
    m.finished.fetch_add(1);
#if defined(_WIN32)
    // Left initialised while an instance made here may still be in use on
    // another thread: the apartment ends with this thread either way.
    (void)com;
#endif
  }).detach();
  return Status::Opening;
}

PluginOpener::Status PluginOpener::status(const std::string& id, double rate, int block) const {
  Impl& m = impl();
  std::lock_guard<std::mutex> lock(m.mutex);
  const auto it = m.jobs.find(Impl::key(id, rate, block));
  return it == m.jobs.end() ? Status::Idle : it->second.status;
}

std::unique_ptr<AudioPluginInstance> PluginOpener::take(const std::string& id, double rate, int block) {
  Impl& m = impl();
  std::lock_guard<std::mutex> lock(m.mutex);
  const auto it = m.jobs.find(Impl::key(id, rate, block));
  if (it == m.jobs.end() || it->second.status != Status::Ready) return nullptr;
  std::unique_ptr<AudioPluginInstance> out = std::move(it->second.ready);
  if (it->second.opening) {
    it->second.status = Status::Opening;
  } else {
    m.jobs.erase(it);   // taken: the next one asked for is opened afresh
  }
  return out;
}

void PluginOpener::giveBack(const std::string& id, double rate, int block, std::unique_ptr<AudioPluginInstance> instance) {
  if (!instance) return;
  Impl& m = impl();
  std::unique_ptr<AudioPluginInstance> spare;
  {
    std::lock_guard<std::mutex> lock(m.mutex);
    Impl::Job& job = m.jobs[Impl::key(id, rate, block)];
    if (job.ready) {
      spare = std::move(instance);   // one is kept; this one closes, outside the lock
    } else {
      job.status = Status::Ready;
      job.ready = std::move(instance);
      job.readySince = std::chrono::steady_clock::now();
    }
  }
}

void PluginOpener::forget(const std::string& id, double rate, int block) {
  Impl& m = impl();
  std::lock_guard<std::mutex> lock(m.mutex);
  const auto it = m.jobs.find(Impl::key(id, rate, block));
  if (it != m.jobs.end() && it->second.status == Status::Failed) m.jobs.erase(it);
}

double PluginOpener::openingSeconds(const std::string& id, double rate, int block) const {
  Impl& m = impl();
  std::lock_guard<std::mutex> lock(m.mutex);
  const auto it = m.jobs.find(Impl::key(id, rate, block));
  if (it == m.jobs.end() || it->second.status != Status::Opening) return 0.0;
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - it->second.started).count();
}

std::vector<std::string> PluginOpener::slowerThan(double seconds) {
  Impl& m = impl();
  std::vector<std::string> out;
  std::lock_guard<std::mutex> lock(m.mutex);
  for (auto& [k, job] : m.jobs) {
    if (job.status != Status::Opening || job.told) continue;
    if (std::chrono::duration<double>(std::chrono::steady_clock::now() - job.started).count() <= seconds) continue;
    job.told = true;
    out.push_back(job.id);
  }
  return out;
}

void PluginOpener::closeUnclaimed(double seconds) {
  Impl& m = impl();
  std::vector<std::unique_ptr<AudioPluginInstance>> closing;   // outside the lock: closing one can take a while too
  {
    std::lock_guard<std::mutex> lock(m.mutex);
    for (auto it = m.jobs.begin(); it != m.jobs.end();) {
      Impl::Job& job = it->second;
      if (job.status == Status::Ready && std::chrono::duration<double>(std::chrono::steady_clock::now() - job.readySince).count() > seconds) {
        closing.push_back(std::move(job.ready));
        if (job.opening) {
          job.status = Status::Opening;
          ++it;
        } else {
          it = m.jobs.erase(it);
        }
      } else {
        ++it;
      }
    }
  }
}

std::uint64_t PluginOpener::finished() const {
  return impl().finished.load();
}

}  // namespace deckboy::platform::audioplugin
