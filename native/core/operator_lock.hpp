#pragma once
#include <algorithm>
#include <utility>
#include <string>
#include <string_view>
#include <vector>

namespace deckboy::operator_lock {
// This is a positive list of operator actions, not a list of edit verbs.
// New protocol verbs and new argument shapes must opt in explicitly.
inline bool digits(std::string_view s) {
  return !s.empty() && s.size() <= 9 &&
         std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }) &&
         s.find_first_not_of('0') != std::string_view::npos;
}
inline bool number(std::string_view s, bool suffix = false) {
  if (suffix && !s.empty() && (s.back() == '%' || s.back() == 'X')) s.remove_suffix(1);
  if (!s.empty() && (s.front() == '+' || s.front() == '-')) s.remove_prefix(1);
  if (s.empty() || s.size() > 20) return false;
  bool dot = false, digit = false;
  for (char c : s) {
    if (c == '.' && !dot) dot = true;
    else if (c >= '0' && c <= '9') digit = true;
    else return false;
  }
  return digit;
}
inline bool allowedWords(const std::vector<std::string>& w, std::size_t at, unsigned depth) {
  if (at >= w.size() || depth > 8) return false;
  const auto& v = w[at];
  const auto n = w.size() - at;
  const auto arg = n > 1 ? std::string_view(w[at+1]) : std::string_view{};
  if (v == "DECK")
    return n >= 2 && digits(arg) && (n == 2 || allowedWords(w, at+2, depth+1));
  if (v == "SHOWLOCK")
    return n == 1 || (n == 2 && arg == "STATUS");
  // The configured leader's followers must still reconnect and leave while
  // the desk is locked. FOLLOW registers only the calling socket; SYNC
  // configuration, drills and rewiring are deliberately not allowed.
  if (v == "FOLLOW")
    return n == 4 && !arg.empty() && (w[at+2] == "DESK" || w[at+2] == "POCKET" || w[at+2] == "MINI") &&
           (w[at+3] == "BACKUP" || w[at+3] == "FLEET");
  if (v == "UNFOLLOW") return n == 1;
  if (v == "SYNC") return n == 1 || (n == 2 && arg == "STATUS");
  if (v == "GO" || v == "PLAY" || v == "PAUSE" || v == "STOP" ||
      v == "TOGGLE" || v == "RERACK" || v == "NEXT" || v == "PREV" ||
      v == "PREVIOUS" || v == "SKIP" || v == "SKIPBACK" || v == "PANIC" ||
      v == "DECKNEXT" || v == "DECKPREV" || v == "DECKPREVIOUS" ||
      v == "ALLTAKE" || v == "STOPALL" || v == "PAUSEALL" || v == "RESUMEALL")
    return n == 1;
  if (v == "STANDBY")
    return n == 1 || (n == 2 && (digits(arg) || arg == "NEXT" || arg == "PREV" ||
                                  arg == "PREVIOUS" || arg == "CLEAR" || arg == "NONE" || arg == "OFF"));
  if (v == "TRACKER" || v == "SEQUENCE")
    return n == 1 || (n == 2 && (arg == "STATUS" || arg == "GO" || arg == "NEXT" ||
                                  arg == "BACK" || arg == "PREV" || arg == "PLAY" || arg == "STOP")) ||
           (n == 3 && arg == "STEP" && digits(w[at+2]));
  if (v == "SELECT" || v == "GOTO" || v == "TAKEID")
    return n >= 2;
  if (v == "TAKE") return true; // optional cue name and AUTO
  if (v == "BLACKOUT" || v == "RECORD" || v == "REC") {
    return n == 1 || (n == 2 && (arg == "ON" || arg == "OFF" || arg == "TOGGLE" ||
                                 (v != "BLACKOUT" && (arg == "START" || arg == "STOP"))));
  }
  if (v == "VOLUME" || v == "DIMMER" || v == "SEEK" || v == "SEEKPOS" ||
      v == "CROSSFADE" || v == "MASTERVOL" || v == "MASTERVOLUME")
    return n == 2 && number(arg, v == "MASTERVOL" || v == "MASTERVOLUME");
  return false;
}
inline bool allowed(std::string_view raw) {
  if (raw.empty() || raw.size() > 65536) return false;
  std::vector<std::string> words;
  std::string word;
  for (unsigned char c : raw) {
    if (c == ' ' || c == '\t') {
      if (!word.empty()) { words.push_back(std::move(word)); word.clear(); }
    } else {
      // Never accept a batch, secondary command delimiter, or control char.
      if (c < 32 || c == 127 || c == ';' || c == '|') return false;
      word.push_back(c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : static_cast<char>(c));
    }
  }
  if (!word.empty()) words.push_back(std::move(word));
  return allowedWords(words, 0, 0);
}
// Learning is an explicit local editing operation. Network samples may
// characterize a learned control as before when unlocked; when locked,
// neither the first sample nor subsequent samples may come from a peer.
// This does not disable the local MIDI devices or ordinary mapped actions.
inline bool learnSampleAllowed(bool enabled, bool peer) {
  return !enabled || !peer;
}
inline bool denied(bool enabled, bool peer, std::string_view command) {
  return enabled && peer && !allowed(command);
}
} // namespace deckboy::operator_lock
