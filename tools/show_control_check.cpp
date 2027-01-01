// SPDX-License-Identifier: GPL-3.0-or-later
// The Linux MIDI receiver's queued representation and the shared parser,
// without an ALSA or RtMidi device, the desk, or any media.
#include "core/show_control.hpp"

#include <cmath>
#include <cstdio>
#include <string_view>
#include <vector>

using namespace deckboy::showcontrol;

namespace {
int failures = 0;
using Bytes = std::vector<std::uint8_t>;
void expect(bool ok, const char* what) {
  std::printf("%-72s %s\n", what, ok ? "ok" : "FAIL");
  if (!ok) {
    ++failures;
  }
}
Message throughQueue(const Bytes& bytes, int device) {
  auto cmd = queuedSysExCommand(bytes.data(), bytes.size());
  if (!cmd) {
    return {};
  }
  constexpr std::string_view prefix = "MIDIIN SYSEX ";
  if (cmd->compare(0, prefix.size(), prefix) != 0) {
    ++failures;
    return {};
  }
  auto queued = decodeSysExToken(std::string_view(*cmd).substr(prefix.size()));
  if (!queued || *queued != bytes) {
    ++failures;
    return {};
  }
  return parse(*queued, device);
}
}  // namespace

int main() {
  const Bytes go{0xF0,0x7F,3,2,0x30,1,'1','2','.','4',0xF7};
  auto m = throughQueue(go, 3);
  expect(m.action == Action::Go && m.cue == "12.4", "A real video GO retains the full text cue number");
  expect(!throughQueue(go, 9).ok(), "Device matching uses the current desk at dispatch, not receipt");
  expect(!throughQueue({0xF0,0x7F,3,2,1,1,'7',0xF7},3).ok(),
         "A lighting-only GO does not take the video");
  expect(!throughQueue({0xF0,0x7F,9,6,1,0xF7},3).ok(),
         "MMC STOP for another device cannot stop the video");
  expect(throughQueue({0xF0,0x7F,3,6,1,0xF7},3).action == Action::MmcStop,
         "Explicitly addressed MMC STOP still works");
  expect(throughQueue({0xF0,0x7F,127,2,0x7F,1,'7',0xF7},3).cue == "7",
         "All-device/all-format GO still works");
  expect(throughQueue({0xF0,0x7F,3,2,0x30,1,0xF7},3).cue.empty(),
         "Numberless GO remains a numberless GO, not a spurious cue number");
  m = throughQueue({0xF0,0x7F,3,2,0x30,5,'A',0,'B',0,'3',0xF7},3);
  expect(m.action == Action::Load && m.cue == "A" && m.cueList == "B" && m.cuePath == "3",
         "LOAD and separate text fields are preserved byte-for-byte");
  m = throughQueue({0xF0,0x7F,3,6,0x44,6,1,0x20,1,30,0,0xF7},3);
  expect(m.action == Action::MmcLocate && std::abs(m.locateSeconds-90.0)<1e-8,
         "25 fps LOCATE 00:01:30:00 is 90 seconds, not 32 hours");
  m = throughQueue({0xF0,0x7F,3,6,0x44,6,1,0x20,0,1,12,0xF7},3);
  expect(m.action == Action::MmcLocate && std::abs(m.locateSeconds-1.48)<1e-8,
         "LOCATE uses the frame rate contained in the hours byte");
  expect(!throughQueue({0xF0,0x7F,3,6,0x44,6,0,0x20,1,30,0,0xF7},3).ok(),
         "An information-field LOCATE is not a timecode seek");
  expect(!throughQueue({0xF0,0x7F,3,6,0x44,6,1,0x20,1,30,0xF7},3).ok(),
         "Truncated MMC LOCATE is refused");
  expect(!throughQueue({0xF0,0x7F,3,6,1,0xF6},3).ok(),
         "A missing F7 terminator is not a transport command");
  expect(!throughQueue({0xF0,0x7F,3,2,0x30,1,0x90,0xF7},3).ok() &&
         !parse({0xF0,0x7F,3,2,0x30,1,0x90,0xF7},3).ok(),
         "Embedded status bytes are invalid on either input backend");
  expect(!queuedSysExCommand(nullptr,8) &&
         !queuedSysExCommand(go.data(),0) &&
         !queuedSysExCommand(go.data(),kMaxQueuedSysEx+1),
         "Empty/null/oversized inputs cannot enter the queue");
  expect(!decodeSysExToken("F07F0302300137F") &&
         !decodeSysExToken("F07F030230013xF7") &&
         !decodeSysExToken("F07F03 02300137F7") &&
         !decodeSysExToken("F07F0302300137F700"),
         "Partial hexadecimal tokens, injection text and trailing data rejected");
  auto lower = decodeSysExToken("f07f0302300137f7");
  expect(lower && parse(*lower,3).cue == "7", "Local test command accepts either hex case");
  constexpr std::size_t size = kMaxQueuedSysEx;
  Bytes large(size,'A');
  large[0]=0xF0;
  large[1]=0x7F;
  large[2]=3;
  large[3]=2;
  large[4]=0x30;
  large[5]=1;
  large.back()=0xF7;
  expect(throughQueue(large,3).cue.size() == size-7,
         "Maximum valid packet is bounded and byte-exact");
  std::printf("%d failures\n",failures);
  return failures ? 1 : 0;
}
