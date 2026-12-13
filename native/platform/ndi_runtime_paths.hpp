// ndi_runtime_paths.hpp -- where to look for the NDI runtime, for every loader.
//
// ONE LIST. Three loaders (sending: ndi_api.hpp; tally and discovery:
// ndi_trigger_api.hpp; receiving pictures: ndi_input.cpp) each kept their own
// copy of this list, and they drifted. On a machine with only NDI Tools
// installed NDI would not turn on (James's friend, 2026-12-12): no copy knew
// NDI Tools' own Runtime folder. 0.99.434 fixed two of the copies; the third,
// the one an NDI SOURCE cue uses, was found by an audit the same night. So the
// list lives here once.
//
// Order: an explicit override, the normal library search (next to the app,
// PATH), where NDI's own installers say they put it (NDI_RUNTIME_DIR_V6/V5),
// the SDK, then the default install folders.
#pragma once

#include <cstdlib>
#include <string>
#include <vector>

namespace deckboy::platform {

inline std::vector<std::string> ndiRuntimeCandidates() {
  std::vector<std::string> candidates;
  if (const char* env = std::getenv("DECKBOY_NDI_LIB"); env && *env) {
    candidates.emplace_back(env);
  }
#ifdef _WIN32
  candidates.emplace_back("Processing.NDI.Lib.x64.dll");
  for (const char* var : {"NDI_RUNTIME_DIR_V6", "NDI_RUNTIME_DIR_V5"}) {
    if (const char* dir = std::getenv(var); dir && *dir) {
      candidates.emplace_back(std::string(dir) + "\\Processing.NDI.Lib.x64.dll");
    }
  }
  if (const char* dir = std::getenv("NDI_SDK_DIR"); dir && *dir) {
    candidates.emplace_back(std::string(dir) + "\\Bin\\x64\\Processing.NDI.Lib.x64.dll");
  }
  candidates.emplace_back("C:\\Program Files\\NDI\\NDI 6 Runtime\\v6\\Processing.NDI.Lib.x64.dll");
  candidates.emplace_back("C:\\Program Files\\NDI\\NDI 6 Tools\\Runtime\\Processing.NDI.Lib.x64.dll");
  candidates.emplace_back("C:\\Program Files\\NDI\\NDI 5 Runtime\\Processing.NDI.Lib.x64.dll");
#elif defined(__APPLE__)
  // A hardened app's bare dlopen does not search /usr/local/lib, where NDI
  // Tools puts it.
  candidates.emplace_back("libndi.dylib");
  candidates.emplace_back("/usr/local/lib/libndi.dylib");
  candidates.emplace_back("/Library/NDI SDK for Apple/lib/macOS/libndi.dylib");
#else
  if (const char* dir = std::getenv("NDI_RUNTIME_DIR_V6"); dir && *dir) {
    candidates.emplace_back(std::string(dir) + "/libndi.so.6");
  }
  candidates.emplace_back("libndi.so.6");
  candidates.emplace_back("libndi.so");
  candidates.emplace_back("/usr/local/lib/libndi.so.6");
  candidates.emplace_back("/usr/lib/libndi.so.6");
  candidates.emplace_back("/usr/lib/x86_64-linux-gnu/libndi.so.6");
#endif
  return candidates;
}

}  // namespace deckboy::platform
