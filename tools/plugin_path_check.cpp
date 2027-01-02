// SPDX-License-Identifier: GPL-3.0-or-later
// Which plugin files a show may name (platform/audio_plugin_paths.hpp).
#include "platform/audio_plugin_paths.hpp"

#include <cstdio>
#include <string>
#include <vector>

int main() {
  using deckboy::platform::audioplugin::pluginPathAllowed;
  int failures = 0, checks = 0;
#if defined(_WIN32)
  const std::string at = "C:";
#else
  const std::string at;
#endif
  const std::vector<dbfs::path> roots {at + "/Plugins/VST3", at + "/Users/op/My VST3/", at + "/shared/./vst3"};
  const auto expect = [&](const std::string& path, bool allowed) {
    ++checks;
    if (pluginPathAllowed(path, roots) == allowed) return;
    ++failures;
    std::printf("FAIL: \"%s\" should be %s\n", path.c_str(), allowed ? "allowed" : "refused");
  };
  expect(at + "/Plugins/VST3/Reverb.vst3", true);
  expect(at + "/Plugins/VST3/FabFilter/Pro-Q 4.vst3", true);
  expect(at + "/Plugins//VST3/./Reverb.vst3", true);
  expect(at + "/Users/op/My VST3/Echo.vst3", true);   // a root given with its last slash
  expect(at + "/shared/vst3/Echo.vst3", true);
  expect("", false);
  expect("Reverb.vst3", false);                        // beside the show
  expect("./Reverb.vst3", false);
  expect("Plugins/VST3/Reverb.vst3", false);
  expect(at + "/Plugins/VST3", false);                 // the folder itself
  expect(at + "/Plugins/VST3/", false);
  expect(at + "/Plugins/VST3x/Reverb.vst3", false);    // a name that only starts the same
  expect(at + "/Downloads/show/Reverb.vst3", false);
  expect(at + "/Plugins/VST3/../../Downloads/Reverb.vst3", false);
  expect(at + "/Plugins/VST3/a/../Reverb.vst3", false);
  expect(at + "/Plugins/VST3/a" + std::string(1, '\0') + "b.vst3", false);
  expect("//server/share/Reverb.vst3", false);         // another computer
#if defined(_WIN32)
  expect("c:\\plugins\\vst3\\Reverb.vst3", true);      // Windows reads either case and either slash
  expect("\\\\server\\share\\Reverb.vst3", false);
  expect("\\\\?\\C:\\Downloads\\Reverb.vst3", false);
  expect("D:\\Plugins\\VST3\\Reverb.vst3", false);
  expect("C:Reverb.vst3", false);
#endif
  expect(at + "/Plugins/VST3/Reverb.vst3", true);
  ++checks;
  if (pluginPathAllowed(at + "/Plugins/VST3/Reverb.vst3", {})) { ++failures; std::puts("FAIL: no folders, nothing allowed"); }
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
