// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cctype>
#include <string>

namespace deckboy::core {

// Is this the first line a web browser sends? Any page open on the same
// machine can POST to a port on it, and a line-based control port would run
// the lines of the body as commands. A browser speaks only HTTP to a port (a
// WebSocket starts with a GET line too), so a client whose first line is one
// is a page, not a controller. The desk's Companion port has the same rule
// (looksLikeHttpRequestLine in app/app_network.ipp).
inline bool isHttpRequestLine(const std::string& line) {
  std::string upper;
  for (const char c : line) upper.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
  for (const char* method : {"GET ", "POST ", "PUT ", "HEAD ", "DELETE ", "OPTIONS ", "PATCH ", "TRACE ", "CONNECT "}) {
    if (upper.rfind(method, 0) == 0) return upper.find(" HTTP/") != std::string::npos;
  }
  return false;
}

}  // namespace deckboy::core
