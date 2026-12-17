// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// The gate in front of Mini's phone control (native/mini/mini_phone.hpp):
// requests, same-origin rules, what a phone may send, the pairing code, keys,
// lockouts and the paired-phones file. No sockets and no window; Mini's own
// serving of it is tools/check_mini_phone.py.
#include "mini/mini_phone.hpp"
#include "mini/mini_phone_page.hpp"

#include <cstring>
#include <iostream>
#include <set>
#include <stdexcept>

namespace {
int checks = 0;
void check(bool value, const char* name) {
  ++checks;
  if (!value) throw std::runtime_error(name);
}

using namespace mini::phone;

Request request(const std::string& host, const std::string& extra = {}) {
  Request r;
  std::string why;
  const std::string raw = "POST /mini/state HTTP/1.1\r\nHost: " + host + "\r\n" + extra + "\r\n";
  check(parseRequest(raw, r, why) == Parse::Ready, "request helper parses");
  return r;
}
}  // namespace

int main(int argc, char** argv) {
  try {
    // ── Codes ──
    std::set<std::string> codes;
    for (int i = 0; i < 200; ++i) {
      const std::string c = randomCode();
      check(c.size() == 6, "codes are six letters");
      check(c.find_first_not_of(kCodeLetters) == std::string::npos, "codes use the readable letters only");
      codes.insert(c);
    }
    check(codes.size() > 190, "codes differ");
    check(normaliseCode(" abc-def ") == "ABCDEF", "typed codes are forgiven case, spaces and dashes");
    check(sameSecret("abc", "abc") && !sameSecret("abc", "abd") && !sameSecret("", "") && !sameSecret("ab", "abc"),
          "secret comparison");
    check(isHex(randomHex(16), 32), "keys are 32 hex");

    // ── Peers ──
    check(privatePeer(0x7F000001u), "localhost");
    check(privatePeer(0x0A000005u) && privatePeer(0xC0A80114u) && privatePeer(0xAC100001u) && privatePeer(0xAC1F0001u),
          "private LANs");
    check(privatePeer(0x64400001u) && privatePeer(0x647FFFFFu), "Tailscale");
    check(!privatePeer(0xAC200001u) && !privatePeer(0x08080808u) && !privatePeer(0x64800001u) && !privatePeer(0xA9FE0001u),
          "public, link-local and outside 100.64/10 refused");

    // ── Requests ──
    {
      Request r;
      std::string why;
      check(parseRequest("GET / HTTP/1.1\r\nHost: x", r, why) == Parse::NeedMore, "waits for the head");
      check(parseRequest("POST /mini/command?x=1 HTTP/1.1\r\nHost: a\r\nContent-Length: 4\r\n\r\nPL", r, why) == Parse::NeedMore,
            "waits for the body");
      check(parseRequest("POST /mini/command?x=1 HTTP/1.1\r\nHost: a\r\nContent-Length: 4\r\n\r\nPLAY", r, why) == Parse::Ready,
            "whole request");
      check(r.method == "POST" && r.path == "/mini/command" && r.body == "PLAY" && r.headers.at("host") == "a",
            "method, path without query, body, lower-case header names");
      check(parseRequest("GET / HTTP/1.1\r\nHost: a\r\nhost: b\r\n\r\n", r, why) == Parse::Bad, "duplicate header refused");
      check(parseRequest("GET / HTTP/1.1\r\nHost: a\r\n folded\r\n\r\n", r, why) == Parse::Bad, "folded header refused");
      check(parseRequest("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n", r, why) == Parse::Bad, "chunked refused");
      check(parseRequest("POST / HTTP/1.1\r\nContent-Length: 999\r\n\r\n", r, why) == Parse::Bad, "big body refused");
      check(parseRequest("POST / HTTP/1.1\r\nContent-Length: -1\r\n\r\n", r, why) == Parse::Bad, "bad length refused");
      check(parseRequest("GET / HTTP/1.1\r\n\r\nGET / HTTP/1.1\r\n\r\n", r, why) == Parse::Bad, "pipelining refused");
      check(parseRequest("GET nothing HTTP/1.1\r\n\r\n", r, why) == Parse::Bad, "path must start with /");
      check(parseRequest("hello\r\n\r\n", r, why) == Parse::Bad, "bad request line");
      check(parseRequest(std::string(kMaxHead + 10, 'a'), r, why) == Parse::Bad, "endless head refused");
    }
    {
      const std::string bytes = httpBytes({200, "text/html; charset=utf-8", "hi"});
      check(bytes.rfind("HTTP/1.1 200 OK\r\n", 0) == 0, "status line");
      check(bytes.find("Content-Length: 2\r\n") != std::string::npos, "length");
      check(bytes.find("Content-Security-Policy") != std::string::npos, "the page gets a CSP");
      check(bytes.find("Cache-Control: no-store") != std::string::npos, "nothing cached");
      check(bytes.substr(bytes.size() - 6) == "\r\n\r\nhi", "body after the head");
    }

    // ── Same origin ──
    check(sameOrigin(request("192.168.1.20:8090"), "192.168.1.20", 8090, "pi.local"), "own address and port");
    check(sameOrigin(request("Pi.Local:8090"), "192.168.1.20", 8090, "pi.local"), "own .local name");
    check(sameOrigin(request("localhost:8090"), "127.0.0.1", 8090, ""), "localhost on loopback");
    check(!sameOrigin(request("localhost:8090"), "192.168.1.20", 8090, ""), "localhost only on loopback");
    check(!sameOrigin(request("evil.example:8090"), "192.168.1.20", 8090, "pi.local"), "a rebound name refused");
    check(!sameOrigin(request("192.168.1.21:8090"), "192.168.1.20", 8090, ""), "another address refused");
    check(!sameOrigin(request("192.168.1.20:8091"), "192.168.1.20", 8090, ""), "another port refused");
    check(!sameOrigin(request("192.168.1.20:8090", "Origin: http://evil.example\r\n"), "192.168.1.20", 8090, ""),
          "a foreign Origin refused");
    check(sameOrigin(request("192.168.1.20:8090", "Origin: http://192.168.1.20:8090\r\n"), "192.168.1.20", 8090, ""),
          "own Origin");
    check(!sameOrigin(request("192.168.1.20:8090", "Sec-Fetch-Site: cross-site\r\n"), "192.168.1.20", 8090, ""),
          "cross-site fetch refused");

    // ── What a phone may send ──
    for (const char* ok : {"GO", "PLAY", "PAUSE", "STOP", "SKIP", "SKIPBACK", "NEXT", "PREV", "TAKE 1", "TAKE 12",
                           "VOLUME 0", "VOLUME 100", "BLACKOUT ON", "BLACKOUT OFF", "BLACKOUT TOGGLE",
                           "SELECT 3", "QUEUE 4", "SEEK 10", "SEEK -10", "SEEK 600", "SEEK -600", "LOOP TOGGLE",
                           "MUTE ON", "SHUFFLE OFF", "ENDAFTER TOGGLE", "CROSSFADE NEXT"})
      check(commandAllowed(ok) == Ask::Transport, "transport allowed");
    for (const char* no : {"", "QUIT", "play", "TAKE", "TAKE 0", "TAKE 01", "TAKE -1", "TAKE 1 2", "VOLUME 101",
                           "VOLUME 50.5", "BLACKOUT", "BLACKOUT MAYBE", "OUTSNAP /tmp/x.bmp", "WATCH /", "PAIR SHOW",
                           "PHONES FORGET ALL", "PHONES FORGET 12345678x", "GO ", " GO", "GO  STOP", "GO\nQUIT",
                           "SYNC FOLLOW 1.2.3.4", "PHONES LIST", "PHONES OFF", "PHONES ON", "SEEK 0", "SEEK 601",
                           "SEEK +10", "SEEK --10", "SEEK -", "SEEK 1.5", "SELECT 0", "QUEUE CLEAR", "LOOP", "MUTE MAYBE",
                           "CROSSFADE 2", "SEEKPOS 10", "CUELOOP 1 ON", "PANIC", "SPEED 2"})
      check(commandAllowed(no) == Ask::Refused, "everything else refused");
    std::string id;
    check(commandAllowed("PAIR ANOTHER") == Ask::PairAnother, "pair another");
    check(commandAllowed("PHONES FORGET 0a1b2c3d", &id) == Ask::Forget && id == "0a1b2c3d", "forget one");
    check(commandAllowed("PHONES FORGET 0A1B2C3D") == Ask::Refused, "ids are lower-case hex");

    // ── Pairing ──
    const auto t0 = Clock::now();
    const dbfs::path dir = argc > 1 ? dbfs::path(argv[1]) : dbfs::temp_directory_path() / "deckboy-mini-phone-check";
    std::error_code ec;
    dbfs::remove_all(dir, ec);
    const dbfs::path file = dir / "mini-paired-phones.txt";
    {
      Pairing p(file);
      Phone got;
      check(p.count() == 0 && !p.isOpen(), "starts empty and closed");
      check(p.redeem("ABCDEF", "", 0x0A000001u, t0, &got) == Pairing::Redeem::NotOpen, "no card, no pairing");
      const std::string first = p.open();
      check(p.isOpen() && first.size() == 6, "card opens with a code");
      std::string wrong = first;
      wrong[0] = wrong[0] == 'A' ? 'C' : 'A';
      check(p.redeem(wrong, "", 0x0A000001u, t0, &got) == Pairing::Redeem::Wrong, "wrong code");
      check(p.isOpen() && p.code() != first, "a wrong try burns the code and shows another");
      check(p.redeem(first, "", 0x0A000001u, t0, &got) == Pairing::Redeem::Wrong, "the burnt code no longer works");
      const std::string second = p.code();
      std::string typed = second.substr(0, 3) + " " + second.substr(3);
      for (char& c : typed) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      check(p.redeem(typed, "Mozilla/5.0 (iPhone; CPU iPhone OS 18_0)", 0x0A000001u, t0, &got) == Pairing::Redeem::Paired,
            "the shown code pairs, typed loosely");
      check(!p.isOpen() && p.code().empty(), "pairing closes the code");
      check(p.redeem(second, "", 0x0A000002u, t0) == Pairing::Redeem::NotOpen, "a code works once");
      check(isHex(got.key, 32) && isHex(got.id, 8) && got.name == "iPhone 1", "a key of its own, an id, a name");
      check(p.byKey(got.key) && p.byKey(got.key)->id == got.id, "the key is known");
      check(!p.byKey(randomHex(16)) && !p.byKey("") && !p.byKey(std::string(32, 'g')), "other keys are not");
      p.open();
      Phone second2;
      check(p.redeem(p.code(), "iPhone", 0x0A000003u, t0, &second2) == Pairing::Redeem::Paired && second2.name == "iPhone 2",
            "names count up");
      p.open();
      Phone third;
      check(p.redeem(p.code(), "Linux; Android 15", 0x0A000003u, t0, &third) == Pairing::Redeem::Paired &&
              third.name == "Android 1",
            "Android named");
      check(p.count() == 3, "three phones");
#ifndef _WIN32
      struct stat st {};
      check(::stat(file.string().c_str(), &st) == 0 && (st.st_mode & 0077) == 0, "the keys file is the owner's alone");
#endif
      // Kept across a restart.
      Pairing again(file);
      check(again.count() == 3 && again.byKey(got.key) && again.byKey(third.key), "paired phones survive a restart");
      check(again.forget(second2.id) && !again.forget(second2.id) && again.count() == 2, "forget one");
      check(!again.byKey(second2.key), "a forgotten phone's key stops working");
      Pairing third2(file);
      check(third2.count() == 2, "forgetting is saved");
      check(third2.forgetAll() == 2 && third2.count() == 0 && Pairing(file).count() == 0, "forget all, saved");
    }
    {
      // A damaged file keeps its good lines.
      std::ofstream(file, std::ios::trunc) << "nonsense\n"
                                           << std::string(32, 'a') << "\t0000000a\tiPhone 1\r\n"
                                           << std::string(31, 'a') << "\t0000000b\tshort key\n"
                                           << std::string(32, 'b') << "\t0000000a\tsame id\n";
      check(Pairing(file).count() == 1, "only well-formed lines load");
    }

    // ── Lockouts ──
    {
      Pairing p;
      const std::uint32_t who = 0xC0A80105u;
      for (int i = 0; i < 4; ++i) {
        p.open();
        check(p.redeem("AAAAAA", "", who, t0) == Pairing::Redeem::Wrong || p.code() == "AAAAAA", "four wrong tries");
      }
      p.open();
      p.redeem("ZZZZZZ", "", who, t0);  // Z is not a code letter: always wrong
      check(p.locked(who, t0) && p.redeem(p.code(), "", who, t0) == Pairing::Redeem::Locked, "five lock the address out");
      check(!p.locked(0xC0A80106u, t0), "another address is not locked");
      check(!p.locked(who, t0 + std::chrono::seconds(2)), "two seconds at first");
      for (int i = 0; i < 5; ++i) p.redeem("ZZZZZZ", "", who, t0 + std::chrono::seconds(3));
      check(p.locked(who, t0 + std::chrono::seconds(6)) && !p.locked(who, t0 + std::chrono::seconds(7)), "then four");
      for (int round = 0; round < 8; ++round)
        for (int i = 0; i < 5; ++i) p.redeem("ZZZZZZ", "", who, t0 + std::chrono::seconds(100 + round * 100));
      check(p.locked(who, t0 + std::chrono::seconds(800 + 59)) && !p.locked(who, t0 + std::chrono::seconds(800 + 61)),
            "at most a minute");
      p.open();
      check(p.redeem(p.code(), "", who, t0 + std::chrono::seconds(2000)) == Pairing::Redeem::Paired, "the right code still pairs");
    }

    // ── Forget file ──
    {
      const dbfs::path f = dir / "deckboy-forget-phones";
      check(forgetFileStamp(f).empty(), "no file, no stamp");
      std::ofstream(f) << "x";
      const std::string a = forgetFileStamp(f);
      check(!a.empty() && a == forgetFileStamp(f), "a file has a steady stamp");
      std::ofstream(f, std::ios::app) << "yz";
      check(forgetFileStamp(f) != a, "a changed file a new one");
    }

    // ── The page ──
    {
      const std::string page = mini::phone::page();
      check(page.rfind("<!doctype html>", 0) == 0 || page.rfind("<!DOCTYPE html>", 0) == 0, "the page is a page");
      for (const char* needed : {"/mini/pair", "/mini/state", "/mini/command", "X-Deckboy-Key", "X-Deckboy-Pair",
                                 "PAIR ANOTHER", "PHONES FORGET", "BLACKOUT TOGGLE", "TAKE ", "VOLUME ", "'GO'",
                                 "SELECT ", "QUEUE ", "SEEK -10", "SEEK 10", "LOOP TOGGLE", "MUTE TOGGLE",
                                 "SHUFFLE TOGGLE", "ENDAFTER TOGGLE", "CROSSFADE NEXT"})
        check(page.find(needed) != std::string::npos, "the page uses the endpoints and commands the server knows");
      // Every command the page sends is one a phone may send.
      for (std::size_t at = page.find("send('"); at != std::string::npos; at = page.find("send('", at + 1)) {
        const std::size_t end = page.find('\'', at + 6);
        std::string cmd = page.substr(at + 6, end - at - 6);
        if (!cmd.empty() && cmd.back() == ' ') cmd += cmd == "PHONES FORGET " ? "0123abcd" : "1";
        if (commandAllowed(cmd) == Ask::Refused) std::cerr << "  the page sends " << cmd << "\n";
        check(commandAllowed(cmd) != Ask::Refused, "the page sends only what a phone may");
      }
      for (std::size_t at = page.find("data-cmd=\""); at != std::string::npos; at = page.find("data-cmd=\"", at + 1)) {
        const std::size_t end = page.find('"', at + 10);
        check(commandAllowed(page.substr(at + 10, end - at - 10)) == Ask::Transport, "the page's buttons send what a phone may");
      }
      check(page.find("http://") == std::string::npos && page.find("https://") == std::string::npos,
            "the page loads nothing from elsewhere");
    }

    dbfs::remove_all(dir, ec);
    std::cout << "mini phone check: " << checks << " checks passed\n";
    return 0;
  } catch (const std::exception& e) {
    std::cerr << "mini phone check FAILED after " << checks << " checks: " << e.what() << "\n";
    return 1;
  }
}
