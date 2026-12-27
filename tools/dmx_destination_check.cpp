// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/dmx_destination.hpp"
#include <iostream>

namespace dmx = deckboy::platform;
int main() {
  unsigned checks=0,failed=0;
  auto expect=[&](bool ok,const char* name) {
    ++checks;failed+=!ok;std::cout<<(ok?"ok    ":"FAIL  ")<<name<<'\n';
  };
  // The setter accepts literal syntax, including multicast/broadcast, but
  // does not claim the host is connected. A blank setter is still refused.
  for(const char* s:{"127.0.0.1","192.0.2.9","0.0.0.0","255.255.255.255","239.255.1.1"}) {
    expect(dmx::isDmxIpv4Address(s),s);
  }
  for(const char* s:{"","invalid-host","192.0.2.999","192.0.2","192.0.2.9:6454",
                     "192.0.2.9/24","::1","192.0.2.9junk","192.0.2.9 ","-1.0.0.0"}) {
    expect(!dmx::isDmxIpv4Address(s),*s?s:"blank explicit setter refused");
  }
  const std::string nul=std::string("192.0.2.9")+std::string(1,'\0')+"hidden";
  expect(!dmx::isDmxIpv4Address(nul),"embedded NUL cannot hide a suffix");
  auto out=dmx::dmxDestinationForCue("192.0.2.9",false,5);
  expect(out.ok()&&out.host=="192.0.2.9"&&!out.followFixtureUniverse&&out.forUniverse(20)=="192.0.2.9","Art-Net explicit unicast preserved");
  out=dmx::dmxDestinationForCue("",false,0);
  expect(out.ok()&&out.host=="255.255.255.255"&&!out.followFixtureUniverse&&out.forUniverse(500)=="255.255.255.255","Art-Net empty fallback remains broadcast");
  out=dmx::dmxDestinationForCue("255.255.255.255",false,32767);
  expect(out.ok()&&out.host=="255.255.255.255"&&out.forUniverse(0)==out.host,"Art-Net explicit broadcast preserved");
  out=dmx::dmxDestinationForCue("",true,257);
  expect(out.ok()&&out.host=="239.255.1.1"&&out.followFixtureUniverse&&out.forUniverse(258)=="239.255.1.2","sACN empty falls back to each fixture universe");
  out=dmx::dmxDestinationForCue("255.255.255.255",true,257);
  expect(out.ok()&&out.host=="239.255.1.1"&&!out.followFixtureUniverse&&out.forUniverse(258)=="239.255.1.1","explicit sACN broadcast retains cue-universe multicast");
  out=dmx::dmxDestinationForCue("192.0.2.9",true,257);
  expect(out.ok()&&out.host=="192.0.2.9"&&out.forUniverse(258)==out.host,"sACN explicit unicast preserved");
  out=dmx::dmxDestinationForCue("239.255.8.9",true,257);
  expect(out.ok()&&out.host=="239.255.8.9"&&out.forUniverse(258)==out.host,"sACN explicit multicast preserved");
  out=dmx::dmxDestinationForCue("",true,0);
  expect(out.ok()&&out.host=="239.255.0.1"&&out.forUniverse(-5)==out.host,"sACN invalid low universe uses existing clamp");
  out=dmx::dmxDestinationForCue("",true,64000);
  expect(out.ok()&&out.host=="239.255.249.255"&&out.forUniverse(70000)==out.host,"sACN invalid high universe uses existing clamp");
  for(bool sacn:{false,true}) {
    out=dmx::dmxDestinationForCue("invalid-host",sacn,257);
    expect(!out.ok()&&out.host=="invalid-host",sacn?"sACN malformed persisted host fails":"Art-Net malformed persisted host fails");
    out=dmx::dmxDestinationForCue(nul,sacn,257);
    expect(!out.ok(),sacn?"sACN hidden suffix fails":"Art-Net hidden suffix fails");
  }
  std::cout<<checks-failed<<'/'<<checks<<" DMX destination checks passed; no sockets or packets\n";
  return failed?1:0;
}
