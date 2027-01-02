// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "platform/artnet_bridge.hpp"

namespace deckboy::platform {

// Literal numeric IPv4 syntax ONLY. This is the same local parser used on
// FIRE and edit; no sockets, DNS, discovery or destination probe. Refuse a
// hidden suffix instead of letting a C string silently truncate a show field.
inline bool isDmxIpv4Address(const std::string& host) {
  if (host.find('\0') != std::string::npos) return false;
  sockaddr_in probe {};
  return inet_pton(AF_INET, host.c_str(), &probe.sin_addr) == 1;
}

struct DmxDestination {
  std::string host;
  bool followFixtureUniverse = false;
  bool ok() const { return isDmxIpv4Address(host); }

  // With no explicit sACN destination, each fixture's own universe selects
  // its multicast group. Preserve the existing explicit-broadcast behaviour
  // (the cue's universe), as well as every explicit unicast/multicast literal.
  std::string forUniverse(int universe) const {
    return followFixtureUniverse ? sacnMulticastAddress(universe) : host;
  }
};

// Caller supplies the same trimmed field used by the fire path. Empty Art-Net
// host means broadcast; sACN uses its multicast group in place of broadcast.
inline DmxDestination dmxDestinationForCue(const std::string& trimmedHost, bool sacn,
                                           int cueUniverse) {
  DmxDestination result;
  result.followFixtureUniverse = sacn && trimmedHost.empty();
  result.host = trimmedHost.empty() ? "255.255.255.255" : trimmedHost;
  if (sacn && result.host == "255.255.255.255") {
    result.host = sacnMulticastAddress(cueUniverse);
  }
  return result;
}

} // namespace deckboy::platform
