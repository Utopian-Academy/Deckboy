// SPDX-License-Identifier: GPL-3.0-or-later
// What an ATEM or NDI trigger may run (core/integration_command.hpp), and what
// counts as a web request on a control port (core/http_request_line.hpp).
#include "core/http_request_line.hpp"
#include "core/integration_command.hpp"

#include <cstdio>
#include <string>

int main() {
  int failures = 0, checks = 0;
  const auto expect = [&](const std::string& command, bool allowed) {
    ++checks;
    if (deckboy::integration::commandAllowed(command) == allowed) return;
    ++failures;
    std::printf("FAIL: \"%s\" should be %s\n", command.c_str(), allowed ? "allowed" : "refused");
  };
  for (const char* ok : {"TAKE", "TAKE 3", "GO", "NEXT", "STOP", "GOTO 12", "SELECT OPENING", "FIND LOGO", "DECK 2",
                         "DECK 2 TAKE 3", "DECK 1 GO", "DECK 1 STOP", "DECK 1 VOLUME 50", "DECK 2 STANDBY 4",
                         "  DECK  2   TAKE  3 ", "DECK 1 CLEAR", "STATUS"}) {
    expect(ok, true);
  }
  for (const char* no : {"", " ", "TRUST 10.0.0.0/8", "SET THEME X", "PANICPROFILE X", "DECK", "DECK X TAKE", "DECK 0 TAKE",
                         "DECK 1 TRUST 10.0.0.0/8", "DECK\t1\tTRUST 10.0.0.0/8", "DECK 1 DECK 1 TRUST 10.0.0.0/8",
                         "DECK 1 DECK 1 TAKE", "DECK 1 COMPANIONPASS OFF", "DECK 1 SET ALLOW_REMOTE_NETWORK 1",
                         "DECK 1 UISNAP X.BMP", "DECK 1 DASH SET 1 A | STOP", "DECK 1 SEQ WAIT 1 ; STOP",
                         "DECK 1 PLUGIN X", "DECK 1 WATCH 1 /", "DECK 1 TAKEOVER", "DECK 1 TAKE 1\nTRUST 1.2.3.4",
                         "TAKE 1\rTRUST 1.2.3.4", "DECK 1 MIDIMAP ADD X"}) {
    expect(no, false);
  }
  // A web page's first line, for the control ports of Mini and Pocket.
  const auto page = [&](const std::string& line, bool http) {
    ++checks;
    if (deckboy::core::isHttpRequestLine(line) == http) return;
    ++failures;
    std::printf("FAIL: \"%s\" should %sbe a web request\n", line.c_str(), http ? "" : "not ");
  };
  for (const char* yes : {"GET / HTTP/1.1", "POST / HTTP/1.1", "options * http/1.0", "PUT /x HTTP/2"}) page(yes, true);
  for (const char* no : {"", "PING", "STATUS", "GO", "GET theme", "PATCH 1", "TAKE 2", "RENAME 1 GET HTTP/1.1"}) page(no, false);
  std::printf("integration command: %d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
