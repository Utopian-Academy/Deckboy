// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// mini_phone.hpp — Deckboy Mini's phone control: pairing, and the gate every
// phone request goes through.
//
// Mini usually runs on a Raspberry Pi whose only screen is the TV it plays
// on, with no keyboard. So a phone pairs the way it does with the desk, from
// a code the screen shows:
//
//   - The PAIRING CARD (Mini draws it) shows a QR code, a 6-character code and
//     the address. The QR opens the phone page with the code already in it.
//   - The code works ONLY while the card is on screen, and ONCE. A wrong try
//     burns it and the card shows a new one, so a guess has one chance in
//     about 240 million per card (25^6), and five wrong tries from one address
//     lock that address out for 2 s, doubling to a minute (as the desk does).
//   - The phone trades the code for a key of its own, 128 random bits, and
//     sends that with every request from then on. A paired phone can list the
//     paired phones and forget any of them; Mini's keyboard or a file on the
//     SD card forgets them all.
//
// No passphrase, unlike the desk: there is nowhere on a Pi to type one.
//
// Everything here is plain C++ with no sockets and no SDL, so the whole gate
// (parsing, same-origin rules, pairing, keys, what a phone may send) is
// tested by tools/mini_phone_check.cpp without a network or a window. Mini
// does the socket work around it (mini_main.cpp, "Phone control").
// ============================================================================

#pragma once

#include "core/fs.hpp"
#include "core/atomic_file.hpp"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <system_error>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace mini::phone {

using Clock = std::chrono::steady_clock;

// ── Random ──────────────────────────────────────────────────────────────────

inline std::string randomHex(int bytes) {
  std::random_device device;
  static const char* digits = "0123456789abcdef";
  std::string out;
  for (int i = 0; i < bytes; ++i) {
    const unsigned v = device() & 0xffu;
    out += digits[v >> 4];
    out += digits[v & 15u];
  }
  return out;
}

// The letters a person reads off a TV across a room and types on a phone:
// no 0/O, 1/I/L, 5/S, 8/B, 2/Z. 6 of them from 25 is about 2^28.
constexpr const char* kCodeLetters = "ACDEFGHJKMNPQRTUVWXY34679";
constexpr int kCodeLength = 6;

inline std::string randomCode() {
  std::random_device device;
  const std::string letters = kCodeLetters;
  std::string out;
  // Rejection sampling, so every letter is equally likely.
  const unsigned n = static_cast<unsigned>(letters.size());
  const unsigned limit = 256u - 256u % n;
  while (static_cast<int>(out.size()) < kCodeLength) {
    const unsigned v = device() & 0xffu;
    if (v < limit) out += letters[v % n];
  }
  return out;
}

// What a person typed, made comparable: upper case, spaces and dashes gone.
inline std::string normaliseCode(const std::string& typed) {
  std::string out;
  for (char c : typed) {
    if (c == ' ' || c == '-' || c == '\t') continue;
    out += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  }
  return out;
}

// Same length and same bytes, without stopping at the first difference.
inline bool sameSecret(const std::string& a, const std::string& b) {
  if (a.size() != b.size() || a.empty()) return false;
  unsigned char diff = 0;
  for (std::size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
  return diff == 0;
}

inline bool isHex(const std::string& s, std::size_t length) {
  return s.size() == length && s.find_first_not_of("0123456789abcdef") == std::string::npos;
}

// ── Who may connect ────────────────────────────────────────────────────────

// A private LAN (10/8, 172.16/12, 192.168/16), this machine, or Tailscale
// (100.64/10) -- the desk's rule. Host byte order.
inline bool privatePeer(std::uint32_t ip) {
  return (ip >> 24) == 127 || (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8 ||
         (ip & 0xFFC00000u) == 0x64400000u;
}

// ── HTTP, the small part a phone page needs ─────────────────────────────────

struct Request {
  std::string method;
  std::string path;
  std::map<std::string, std::string> headers;  // lower-case names
  std::string body;
};

struct Response {
  int status = 200;
  std::string type = "text/plain; charset=utf-8";
  std::string body;
};

constexpr std::size_t kMaxHead = 8192;
constexpr std::size_t kMaxBody = 256;

enum class Parse { NeedMore, Ready, Bad };

inline std::string trimmed(const std::string& s) {
  const std::size_t a = s.find_first_not_of(" \t");
  if (a == std::string::npos) return {};
  const std::size_t b = s.find_last_not_of(" \t");
  return s.substr(a, b - a + 1);
}

inline std::string lowered(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// One request from what has arrived so far. A header named twice, a folded
// header, chunked bodies and bodies past kMaxBody are refused, as the desk's
// phone server refuses them.
inline Parse parseRequest(const std::string& buffer, Request& out, std::string& why) {
  const std::size_t headEnd = buffer.find("\r\n\r\n");
  if (headEnd == std::string::npos) {
    if (buffer.size() > kMaxHead) { why = "headers too long"; return Parse::Bad; }
    return Parse::NeedMore;
  }
  if (headEnd > kMaxHead) { why = "headers too long"; return Parse::Bad; }
  Request r;
  const std::size_t lineEnd = buffer.find("\r\n");
  const std::string first = buffer.substr(0, lineEnd);
  const std::size_t sp1 = first.find(' ');
  const std::size_t sp2 = sp1 == std::string::npos ? std::string::npos : first.find(' ', sp1 + 1);
  if (sp1 == std::string::npos || sp2 == std::string::npos || first.compare(sp2 + 1, 5, "HTTP/") != 0) {
    why = "bad request line";
    return Parse::Bad;
  }
  r.method = first.substr(0, sp1);
  r.path = first.substr(sp1 + 1, sp2 - sp1 - 1);
  if (const std::size_t q = r.path.find('?'); q != std::string::npos) r.path.erase(q);
  if (r.path.empty() || r.path[0] != '/') { why = "bad path"; return Parse::Bad; }
  for (std::size_t at = lineEnd + 2; at < headEnd;) {
    const std::size_t end = buffer.find("\r\n", at);
    const std::size_t colon = buffer.find(':', at);
    if (colon >= end || buffer[at] == ' ' || buffer[at] == '\t') { why = "invalid header"; return Parse::Bad; }
    const std::string key = lowered(buffer.substr(at, colon - at));
    if (!r.headers.emplace(key, trimmed(buffer.substr(colon + 1, end - colon - 1))).second) {
      why = "duplicate header";
      return Parse::Bad;
    }
    at = end + 2;
  }
  if (r.headers.count("transfer-encoding")) { why = "chunked bodies are not accepted"; return Parse::Bad; }
  std::size_t length = 0;
  if (const auto it = r.headers.find("content-length"); it != r.headers.end()) {
    const std::string& v = it->second;
    if (v.empty() || v.size() > 4 || v.find_first_not_of("0123456789") != std::string::npos) {
      why = "bad Content-Length";
      return Parse::Bad;
    }
    length = static_cast<std::size_t>(std::atoi(v.c_str()));
    if (length > kMaxBody) { why = "body too long"; return Parse::Bad; }
  }
  if (buffer.size() < headEnd + 4 + length) return Parse::NeedMore;
  if (buffer.size() > headEnd + 4 + length) { why = "more than one request"; return Parse::Bad; }
  r.body = buffer.substr(headEnd + 4, length);
  out = std::move(r);
  return Parse::Ready;
}

inline const char* statusText(int status) {
  switch (status) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 413: return "Payload Too Large";
    case 429: return "Too Many Requests";
    default: return "Error";
  }
}

inline std::string httpBytes(const Response& r) {
  std::string out = "HTTP/1.1 " + std::to_string(r.status) + " " + statusText(r.status) + "\r\n";
  out += "Content-Type: " + r.type + "\r\n";
  out += "Content-Length: " + std::to_string(r.body.size()) + "\r\n";
  out += "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n";
  out += "X-Frame-Options: DENY\r\nConnection: close\r\n";
  if (r.type.rfind("text/html", 0) == 0) {
    out += "Content-Security-Policy: default-src 'self'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; "
           "img-src 'self' data:; frame-ancestors 'none'\r\n";
  }
  out += "\r\n";
  return out + r.body;
}

// THE PAGE MUST BE THIS MACHINE'S OWN. Literal addresses prevent DNS
// rebinding: the Host a request names has to be the address it actually
// arrived on (or this computer's .local name, or localhost), on this port,
// and a browser's Origin and Sec-Fetch-Site, when sent, have to agree. The
// custom key header means a cross-site page cannot send a request without a
// preflight, and the server answers no preflight (OPTIONS is refused).
inline bool sameOrigin(const Request& r, const std::string& localAddress, int port, const std::string& ownLocalName) {
  const std::string p = ":" + std::to_string(port);
  const auto get = [&](const char* k) {
    const auto it = r.headers.find(k);
    return it == r.headers.end() ? std::string() : it->second;
  };
  const std::string host = lowered(get("host"));
  const bool ok = (!localAddress.empty() && (host == localAddress + p || (port == 80 && host == localAddress))) ||
                  (!ownLocalName.empty() && host == lowered(ownLocalName) + p) ||
                  (localAddress == "127.0.0.1" && host == "localhost" + p);
  if (!ok) return false;
  if (r.headers.count("origin") && lowered(get("origin")) != "http://" + host) return false;
  if (r.headers.count("sec-fetch-site") && get("sec-fetch-site") != "same-origin") return false;
  return true;
}

// ── What a phone may send ───────────────────────────────────────────────────

enum class Ask { Refused, Transport, PairAnother, Forget };

// An exact list, as the desk keeps one for its phones. Transport commands go
// to Mini's own remote dispatcher unchanged; the others are the phone's own.
//   GO | PLAY | PAUSE | STOP | SKIP | SKIPBACK | NEXT | PREV | TAKE n
//   VOLUME 0-100 | BLACKOUT ON|OFF|TOGGLE
//   PAIR ANOTHER | PHONES FORGET <id>
inline Ask commandAllowed(const std::string& command, std::string* forgetId = nullptr) {
  if (command.empty() || command.size() > 64 || command.find_first_of("\r\n\t", 0) != std::string::npos ||
      command.find('\0') != std::string::npos) {
    return Ask::Refused;
  }
  std::vector<std::string> words;
  for (std::size_t at = 0; at < command.size();) {
    const std::size_t sp = command.find(' ', at);
    const std::string w = command.substr(at, sp == std::string::npos ? std::string::npos : sp - at);
    if (w.empty()) return Ask::Refused;  // one space between words, none at the ends
    words.push_back(w);
    if (sp == std::string::npos) break;
    at = sp + 1;
    if (at == command.size()) return Ask::Refused;
  }
  const auto number = [](const std::string& w, int lo, int hi) {
    if (w.empty() || w.size() > 5 || w.find_first_not_of("0123456789") != std::string::npos) return false;
    if (w.size() > 1 && w[0] == '0') return false;
    const int v = std::atoi(w.c_str());
    return v >= lo && v <= hi;
  };
  if (words.size() == 1) {
    static const char* kBare[] = {"GO", "PLAY", "PAUSE", "STOP", "SKIP", "SKIPBACK", "NEXT", "PREV"};
    for (const char* v : kBare) if (words[0] == v) return Ask::Transport;
    return Ask::Refused;
  }
  if (words.size() == 2) {
    const std::string& w = words[0];
    if (w == "TAKE" || w == "SELECT" || w == "QUEUE") return number(words[1], 1, 99999) ? Ask::Transport : Ask::Refused;
    if (w == "VOLUME") return number(words[1], 0, 100) ? Ask::Transport : Ask::Refused;
    // SEEK -10 / SEEK 10: whole seconds, at most ten minutes either way.
    if (w == "SEEK") {
      const std::string& s = words[1];
      return number(s[0] == '-' ? s.substr(1) : s, 1, 600) ? Ask::Transport : Ask::Refused;
    }
    if (w == "BLACKOUT" || w == "LOOP" || w == "MUTE" || w == "SHUFFLE" || w == "ENDAFTER") {
      return words[1] == "ON" || words[1] == "OFF" || words[1] == "TOGGLE" ? Ask::Transport : Ask::Refused;
    }
    if (w == "CROSSFADE") return words[1] == "NEXT" ? Ask::Transport : Ask::Refused;
    if (words[0] == "PAIR" && words[1] == "ANOTHER") return Ask::PairAnother;
    return Ask::Refused;
  }
  if (words.size() == 3 && words[0] == "PHONES" && words[1] == "FORGET" && isHex(words[2], 8)) {
    if (forgetId) *forgetId = words[2];
    return Ask::Forget;
  }
  return Ask::Refused;
}

// ── Pairing and the paired phones ───────────────────────────────────────────

struct Phone {
  std::string key;   // 32 hex: what the phone sends; never shown
  std::string id;    // 8 hex: how a phone names another to forget it
  std::string name;  // "iPhone 1"
};

inline std::string phoneKind(const std::string& userAgent) {
  if (userAgent.find("iPhone") != std::string::npos) return "iPhone";
  if (userAgent.find("iPad") != std::string::npos) return "iPad";
  if (userAgent.find("Android") != std::string::npos) return "Android";
  return "Phone";
}

class Pairing {
 public:
  explicit Pairing(dbfs::path file = {}) : file_(std::move(file)) { load(); }

  // ── The card's code ──
  // A fresh code, good while the card is up. Opening again replaces it.
  const std::string& open() {
    code_ = randomCode();
    open_ = true;
    return code_;
  }
  void close() {
    open_ = false;
    code_.clear();
  }
  bool isOpen() const { return open_; }
  const std::string& code() const { return code_; }

  enum class Redeem { Paired, Wrong, NotOpen, Locked };

  // Trades the card's code for a phone key. One try per code: a wrong one
  // burns it and the card gets a new one (the card stays up, so a typing
  // mistake costs only a second look at the screen).
  Redeem redeem(const std::string& typed, const std::string& userAgent, std::uint32_t peer, Clock::time_point now,
                Phone* paired = nullptr) {
    if (locked(peer, now)) return Redeem::Locked;
    if (!open_) {
      noteResult(peer, false, now);
      return Redeem::NotOpen;
    }
    const bool good = sameSecret(normaliseCode(typed), code_);
    noteResult(peer, good, now);
    if (!good) {
      open();  // burn it
      return Redeem::Wrong;
    }
    close();
    Phone p;
    p.key = randomHex(16);
    do p.id = randomHex(4); while (findById(p.id));
    const std::string kind = phoneKind(userAgent);
    int number = 1;
    for (bool taken = true; taken; ++number) {
      taken = false;
      for (const Phone& q : phones_) taken = taken || q.name == kind + " " + std::to_string(number);
      if (!taken) break;
    }
    p.name = kind + " " + std::to_string(number);
    phones_.push_back(p);
    save();
    if (paired) *paired = p;
    return Redeem::Paired;
  }

  // ── Keys ──
  const Phone* byKey(const std::string& key) const {
    if (!isHex(key, 32)) return nullptr;
    const Phone* found = nullptr;
    for (const Phone& p : phones_) if (sameSecret(p.key, key)) found = &p;   // no early exit
    return found;
  }
  const Phone* findById(const std::string& id) const {
    for (const Phone& p : phones_) if (p.id == id) return &p;
    return nullptr;
  }
  const std::vector<Phone>& phones() const { return phones_; }
  int count() const { return static_cast<int>(phones_.size()); }

  bool forget(const std::string& id) {
    const auto it = std::find_if(phones_.begin(), phones_.end(), [&](const Phone& p) { return p.id == id; });
    if (it == phones_.end()) return false;
    phones_.erase(it);
    save();
    return true;
  }
  int forgetAll() {
    const int n = count();
    phones_.clear();
    save();
    return n;
  }

  // ── Wrong tries, by the address that made them ──
  bool locked(std::uint32_t peer, Clock::time_point now) const {
    const auto it = failures_.find(peer);
    return it != failures_.end() && now < it->second.retryAt;
  }
  void noteResult(std::uint32_t peer, bool good, Clock::time_point now) {
    if (good) { failures_.erase(peer); return; }
    if (failures_.size() >= 1024 && !failures_.count(peer)) {
      for (auto it = failures_.begin(); it != failures_.end();)
        it = now >= it->second.retryAt ? failures_.erase(it) : std::next(it);
    }
    Failures& f = failures_[peer];
    if (++f.fails >= 5) {
      f.fails = 0;
      const int seconds = std::min(60, 2 << std::min(f.lockouts++, 5));
      f.retryAt = now + std::chrono::seconds(seconds);
    }
  }

  const dbfs::path& file() const { return file_; }

  // Reads the file again (the forget-file check uses it after deleting).
  void load() {
    phones_.clear();
    if (file_.empty()) return;
    std::ifstream in(file_);
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      const std::size_t a = line.find('\t');
      const std::size_t b = a == std::string::npos ? a : line.find('\t', a + 1);
      if (b == std::string::npos) continue;
      Phone p {line.substr(0, a), line.substr(a + 1, b - a - 1), line.substr(b + 1)};
      if (!isHex(p.key, 32) || !isHex(p.id, 8) || findById(p.id)) continue;
      if (p.name.empty() || p.name.size() > 40) p.name = "Phone";
      phones_.push_back(p);
    }
  }

 private:
  void save() {
    if (file_.empty()) return;
    // The keys are credentials: replaced whole (a crash mid-write used to
    // leave an empty file and every phone unpaired), and owner-only before a
    // key is written (the file was briefly readable at the default umask).
    std::string text;
    for (const Phone& p : phones_) text += p.key + '\t' + p.id + '\t' + p.name + '\n';
    deckboy::core::replaceFileAtomically(file_, text, 1, true);
  }

  struct Failures {
    int fails = 0;
    int lockouts = 0;
    Clock::time_point retryAt {};
  };

  dbfs::path file_;
  std::vector<Phone> phones_;
  std::map<std::uint32_t, Failures> failures_;
  std::string code_;
  bool open_ = false;
};

// ── Forgetting every phone from the SD card ─────────────────────────────────
//
// A file named deckboy-forget-phones on the card's boot partition (the part a
// Windows or Mac computer can open) forgets every paired phone at Mini's next
// start. Mini may not be allowed to delete it there, so the file's own
// timestamp and size are remembered instead: the same file does not forget
// the phones again at every start; a new one does.
inline std::string forgetFileStamp(const dbfs::path& file) {
  std::error_code ec;
  if (!dbfs::is_regular_file(file, ec)) return {};
  const auto size = dbfs::file_size(file, ec);
  if (ec) return {};
  const auto when = dbfs::last_write_time(file, ec);
  if (ec) return {};
  return std::to_string(static_cast<long long>(when.time_since_epoch().count())) + ":" +
         std::to_string(static_cast<unsigned long long>(size));
}

}  // namespace mini::phone
