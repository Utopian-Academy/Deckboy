// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// mini_hud.hpp — Deckboy Mini's terminal face.
//
// In a real terminal: a small LCD-green status panel redrawn in place, a strip
// of text symbols that shimmers with the sound, and a short event log. Piped,
// run as a service, NO_COLOR, TERM=dumb, too narrow, or --plain: one plain
// line per event, nothing else, which is what a log file wants.
//
// Every non-ASCII character is written as UTF-8 byte escapes with its name
// beside it. Literal arrows once went into this codebase double-encoded and
// drew as mojibake, and nothing but a screenshot caught it.
// ============================================================================

#pragma once

#include <functional>
#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include "core/fs.hpp"
#include <fstream>
#include <future>
#include <limits>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace mini {

// ── Glyphs ─────────────────────────────────────────────────────────────────
namespace glyph {
constexpr const char* kTopLeft = "\xE2\x95\xAD";      // U+256D rounded corner
constexpr const char* kTopRight = "\xE2\x95\xAE";     // U+256E
constexpr const char* kBottomLeft = "\xE2\x95\xB0";   // U+2570
constexpr const char* kBottomRight = "\xE2\x95\xAF";  // U+256F
constexpr const char* kHorizontal = "\xE2\x94\x80";   // U+2500 box horizontal
constexpr const char* kVertical = "\xE2\x94\x82";     // U+2502 box vertical
constexpr const char* kFull = "\xE2\x96\x93";         // U+2593 dark shade
constexpr const char* kEmpty = "\xE2\x96\x91";        // U+2591 light shade
constexpr const char* kPip = "\xE2\x96\xA0";          // U+25A0 black square
constexpr const char* kPipOff = "\xE2\x96\xA1";       // U+25A1 white square
constexpr const char* kPlay = "\xE2\x96\xBA";         // U+25BA black right-pointing pointer
constexpr const char* kPause = "\xE2\x80\x96";        // U+2016 double vertical line
constexpr const char* kStop = "\xE2\x96\xA0";         // U+25A0 black square
constexpr const char* kNext = "\xE2\x80\xBA";         // U+203A single right angle quotation mark
constexpr const char* kLog = "\xC2\xBB";              // U+00BB right guillemet
constexpr const char* kSpark = "\xE2\x9C\xA6";        // U+2726 four-pointed star
constexpr const char* kDot = "\xC2\xB7";              // U+00B7 middle dot
constexpr const char* kRing = "\xCB\x9A";             // U+02DA ring above
constexpr const char* kLogo = "\xE2\x96\x90\xE2\x96\x80\xE2\x96\x8C";  // U+2590 U+2580 U+258C tiny cartridge
}  // namespace glyph

// Game Boy LCD greens, darkest to lightest.
namespace ink {
constexpr const char* kDeep = "\x1b[38;2;15;56;15m";
constexpr const char* kDim = "\x1b[38;2;48;98;48m";
constexpr const char* kMid = "\x1b[38;2;139;172;15m";
constexpr const char* kBright = "\x1b[38;2;155;188;15m";
constexpr const char* kWarn = "\x1b[38;2;230;180;60m";
constexpr const char* kBold = "\x1b[1m";
constexpr const char* kReset = "\x1b[0m";
}  // namespace ink

struct HudState {
  std::string version;
  std::string status = "Stopped";  // Playing / Paused / Stopped
  int cue = 0;                     // 1-based; 0 = nothing live
  int cueCount = 0;
  std::string cueName;
  int next = 0;
  std::string nextName;
  double position = 0.0;
  double duration = 0.0;
  int volume = 100;
  bool loop = false;
  bool blackout = false;
  int display = 1;
  int width = 0;
  int height = 0;
  bool fullscreen = true;
  int port = 0;
  bool listening = false;
  bool network = false;
  int controllers = 0;
  double audioLevel = 0.0;  // 0..1
  struct Row {
    int number = 0;
    std::string name;
    double duration = 0.0;
    bool live = false;
    bool selected = false;
    bool loop = false;      // this cue loops on its own
    bool queued = false;    // N: queued to play next
  };
  std::vector<Row> rows;    // the list around the selection
  bool keysLive = false;    // the terminal is taking keys
  bool help = false;        // show the key reference instead of the list
  int helpPage = 0;         // which page of it: 0 show, 1 editing, 2 output, 3 playing, 4 running order
  std::string listName;     // the playlist file, or empty for an unsaved list
  bool listDirty = false;   // the list has changed since it was saved/opened
  bool outputOn = true;     // the output window is showing
  std::string soundName;    // the sound device in use
  std::string prompt;       // the command line, a cue number being typed, a quit to confirm
  bool remaining = false;   // C: the clock counts down
  bool shuffle = false;     // Z
  bool endAfter = false;    // E: stops when this cue ends
  double glide = 0.0;       // G: crossfade seconds; 0 is a cut
  bool phone = false;       // Shift+I: phone control is on
  // A: the media browser (core/media_browser.hpp) in place of the list.
  bool browsing = false;
  struct BrowseRow {
    enum Kind { Up, Folder, File } kind = File;
    std::string name;
    bool selected = false;
  };
  std::vector<BrowseRow> browseRows;  // the six around the pick
};

// Terminal-only containment. Own clock/RNG/state, with no reference to a cue,
// renderer, audio device, or the player's shuffle RNG. Explicit inputs also
// let the regression check fast-forward months without waiting for an escape.
class Containment {
 public:
  static constexpr unsigned kOdds = 10000000;
  static constexpr double kDuration = 6.0;

  static unsigned odds(const char* value) {
    if (!value) return kOdds;
    const std::string text(value);
    unsigned parsed = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed);
    return result.ec == std::errc() && result.ptr == text.data() + text.size() && parsed > 0
      ? parsed : kOdds;
  }

  void begin(std::uint64_t count, unsigned seed, unsigned denominator = kOdds) {
    count_ = count;
    random_.seed(seed);
    odds_ = std::max(1u, denominator);
    lastSecond_ = 0.0;
    escapedAt_ = -1.0;
    active_ = false;
    girl_ = false;
  }

  // One draw per visible HUD second, never per video frame. A suspended
  // terminal does not replay a backlog of animations when it wakes up.
  bool advance(double uptime) {
    if (!std::isfinite(uptime) || uptime < 0.0) return false;
    if (active_ && uptime - escapedAt_ >= kDuration) active_ = false;
    const double second = std::floor(uptime);
    if (second <= lastSecond_) return false;
    lastSecond_ = second;
    if (active_ || (escapedAt_ >= 0.0 && uptime - escapedAt_ < kDuration + 1.0)) return false;
    if (std::uniform_int_distribution<unsigned>(1, odds_)(random_) != 1) return false;
    if (count_ != std::numeric_limits<std::uint64_t>::max()) ++count_;
    girl_ = std::uniform_int_distribution<unsigned>(0, 1)(random_) != 0;
    escapedAt_ = uptime;
    active_ = true;
    return true;
  }

  std::uint64_t count() const { return count_; }
  bool active() const { return active_; }
  const char* catcher() const { return girl_ ? "Deckgirl" : "Deckboy"; }

  std::string status() const {
    if (active_) return "gremlin containment: BREACHED";
    if (!count_) return "gremlin containment: nominal";
    return std::string("gremlin containment: re-contained") +
      (escapedAt_ >= 0.0 ? std::string(" by ") + catcher() : std::string());
  }

  std::string ribbon(double uptime, int width) const {
    if (width <= 0) return {};
    std::string cells(static_cast<std::size_t>(width), ' ');
    const auto put = [&cells, width](int column, const std::string& text) {
      for (std::size_t i = 0; i < text.size(); ++i) {
        const int x = column + static_cast<int>(i);
        if (x >= 0 && x < width) cells[static_cast<std::size_t>(x)] = text[i];
      }
    };
    if (!active_) {
      if (count_) put(0, "(" + std::to_string(count_) + " escapes on record)");
      return cells;
    }
    const double age = std::clamp(uptime - escapedAt_, 0.0, kDuration);
    const bool step = static_cast<int>(age * 10.0) % 2 != 0;
    const int catchAt = std::max(0, width - 8);
    const int gremlin = static_cast<int>(std::round(catchAt * std::min(1.0, age / 4.0)));
    const std::string mascot = std::string(catcher()) + (step ? " \\o/->" : " /o\\->");
    if (age < 4.0) {
      // The mascot enters from the left after two seconds and catches up.
      if (age >= 2.0) {
        const int target = catchAt - static_cast<int>(mascot.size());
        const int x = static_cast<int>(std::round(-static_cast<double>(mascot.size()) +
          (target + static_cast<double>(mascot.size())) * (age - 2.0) / 2.0));
        put(x, mascot);
      }
      put(gremlin, step ? "<o_o>" : "<o^o>");
    } else {
      const std::string caught = std::string(catcher()) + " \\o/->[o_o]";
      const int x = catchAt - static_cast<int>(mascot.size()) +
        static_cast<int>(std::round((age - 4.0) * width / 2.0));
      put(x, caught);
    }
    return cells;
  }

  static std::uint64_t load(const dbfs::path& file) {
    // Bounded input: a corrupt state file must not allocate an arbitrary line.
    std::ifstream input(file, std::ios::binary);
    char text[32] {};
    input.read(text, sizeof(text));
    const auto size = static_cast<std::size_t>(input.gcount());
    if (size < 2 || size == sizeof(text) || text[size - 1] != '\n') return 0;
    std::uint64_t count = 0;
    const auto parsed = std::from_chars(text, text + size - 1, count);
    return parsed.ec == std::errc() && parsed.ptr == text + size - 1 ? count : 0;
  }

  static bool save(const dbfs::path& file, std::uint64_t count) {
    // Runs on the HUD's worker, never the playback thread. Keep the previous
    // complete record if replacement fails; never unlink it to make room.
    std::error_code ec;
    dbfs::create_directories(file.parent_path(), ec);
    if (ec) return false;
    auto temporary = file;
    temporary += ".saving";
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    output << count << '\n';
    output.close();
    if (!output) return false;
#ifdef _WIN32
    return MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
#else
    dbfs::rename(temporary, file, ec);
    return !ec;
#endif
  }

 private:
  std::uint64_t count_ = 0;
  std::mt19937 random_;
  unsigned odds_ = kOdds;
  double lastSecond_ = 0.0;
  double escapedAt_ = -1.0;
  bool active_ = false;
  bool girl_ = false;
};

class Hud {
 public:
  // Decides once, at start, whether this terminal gets the panel.
  void begin(bool forcePlain, const dbfs::path& stateDirectory = {}) {
    fancy_ = !forcePlain && wantsPanel();
    if (fancy_) std::fputs("\x1b[?25l", stdout);  // hide the cursor while we own it
    start_ = std::chrono::steady_clock::now();
    if (fancy_) {
      if (!stateDirectory.empty()) containmentFile_ = stateDirectory / "mini-containment";
      containment_.begin(containmentFile_.empty() ? 0 : Containment::load(containmentFile_),
        static_cast<unsigned>(start_.time_since_epoch().count()) ^
          static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(this)),
        Containment::odds(std::getenv("DECKBOY_MINI_GREMLIN_ODDS")));
      savedCount_ = containment_.count();
    }
  }

  bool fancy() const { return fancy_; }

  // THE LANGUAGE (James 2026-12-02): every word the panel prints goes through
  // here. Mini sets it (Mini::say): the chosen language, or English in a
  // right-to-left one, which most terminals cannot join or order.
  std::function<std::string(const char*)> tr = [](const char* s) { return std::string(s); };

  // A boot sequence in the desk's voice: real values, a little nonsense, gone
  // in under a second. Plain mode prints the real values only.
  void boot(const std::vector<std::pair<std::string, std::string>>& facts) {
    if (!fancy_) {
      for (const auto& f : facts) line(tr(f.first.c_str()) + ": " + f.second);
      return;
    }
    std::printf("\n  %s%s%s %sDECKBOY MINI%s %s%s %s%s\n", ink::kBright, glyph::kLogo, ink::kReset,
                kTitleInk, ink::kReset, ink::kDim, glyph::kNext, tr("booting").c_str(), ink::kReset);
    std::vector<std::pair<std::string, std::string>> lines = facts;
    lines.insert(lines.begin() + std::min<std::size_t>(lines.size(), 2), {"flux capacitor", tr("charged")});
    lines.push_back({"gremlin containment", tr(containment_.count() ? "re-contained" : "nominal")});
    for (auto [label, value] : lines) {
      label = tr(label.c_str());
      std::string dots(static_cast<std::size_t>(std::max(3, 22 - columns(label))), '.');
      std::printf("  %s%s%s %s %s%s%s %s%s%s\n", ink::kDim, glyph::kLog, ink::kReset, label.c_str(), ink::kDeep,
                  dots.c_str(), ink::kReset, ink::kMid, value.c_str(), ink::kReset);
      std::fflush(stdout);
      std::this_thread::sleep_for(std::chrono::milliseconds(70));
    }
    std::printf("  %s%s ready.%s\n\n", ink::kBright, glyph::kSpark, ink::kReset);
    std::fflush(stdout);
  }

  // An event: the log feed in the panel, or one plain line.
  void log(const std::string& text) {
    if (!fancy_) { line(text); return; }
    log_.push_back(text);
    while (log_.size() > kLogLines) log_.pop_front();
    dirty_ = true;
  }

  // Called every frame; redraws about ten times a second, or at once after a
  // log line, so it never costs the picture anything.
  void frame(const HudState& s) {
    if (!fancy_) return;
    const auto now = std::chrono::steady_clock::now();
    if (s.prompt != lastPrompt_) dirty_ = true;
    lastPrompt_ = s.prompt;
    if (!dirty_ && now - lastDraw_ < std::chrono::milliseconds(100)) return;
    lastDraw_ = now;
    dirty_ = false;
    const double uptime = std::chrono::duration<double>(now - start_).count();
    containment_.advance(uptime);
    serviceContainmentSave(uptime);
    draw(s, uptime);
  }

  void end() {
    if (onScreen_) {
      // Back to the terminal's own screen, with wrapping on again, and the
      // last of the log printed there so the session leaves a record.
      std::fputs("\x1b[?7h\x1b[?1049l", stdout);
      onScreen_ = false;
      for (const auto& entry : log_) {
        std::printf("  %s%s%s %s%s\n", ink::kDim, glyph::kLog, ink::kMid, entry.c_str(), ink::kReset);
      }
    }
    if (fancy_) std::printf("%s\x1b[?25h\n", ink::kReset);  // give the cursor back
    std::fflush(stdout);
  }

 private:
  void serviceContainmentSave(double uptime) {
    if (containmentSave_.valid()) {
      if (containmentSave_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
      try { if (containmentSave_.get()) savedCount_ = savingCount_; }
      catch (...) {}  // cosmetic state cannot stop a show
    }
    if (containmentFile_.empty() || savedCount_ == containment_.count() || uptime < nextSave_) return;
    nextSave_ = uptime + 5.0;
    savingCount_ = containment_.count();
    try {
      containmentSave_ = std::async(std::launch::async,
        [file = containmentFile_, count = savingCount_] { return Containment::save(file, count); });
    } catch (...) {}  // retry later if a worker cannot be created
  }

  // Bold WITH a colour: bold on its own takes whatever the terminal's theme
  // gives bold text, which on one operator's theme was magenta.
  static constexpr const char* kTitleInk = "\x1b[1;38;2;155;188;15m";
  static constexpr std::size_t kLogLines = 4;
  static constexpr int kListRows = 6;
  static constexpr int kInner = 58;  // characters between the box sides

  static void line(const std::string& text) {
    std::fputs(text.c_str(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
  }

  static int terminalColumns() {
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
      return info.srWindow.Right - info.srWindow.Left + 1;
    }
    return 0;
#else
    winsize ws {};
    return ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 ? ws.ws_col : 0;
#endif
  }

  // 0 when there is no terminal to ask (DECKBOY_MINI_PANEL=1 into a file).
  static int terminalRows() {
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
      return info.srWindow.Bottom - info.srWindow.Top + 1;
    }
    return 0;
#else
    winsize ws {};
    return ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 ? ws.ws_row : 0;
#endif
  }

  static bool wantsPanel() {
    // DECKBOY_MINI_PANEL=1 draws the panel even into a pipe or a file, as if
    // to an 80-column terminal: the way to see, test and record exactly what
    // an operator sees without a console attached.
    if (const char* force = std::getenv("DECKBOY_MINI_PANEL"); force && std::string(force) == "1") return true;
    if (std::getenv("NO_COLOR")) return false;
    if (const char* term = std::getenv("TERM"); term && std::string(term) == "dumb") return false;
#ifdef _WIN32
    if (!_isatty(_fileno(stdout))) return false;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (!GetConsoleMode(out, &mode)) return false;
    if (!SetConsoleMode(out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return false;
    SetConsoleOutputCP(CP_UTF8);
#else
    if (!isatty(STDOUT_FILENO)) return false;
#endif
    return terminalColumns() >= kInner + 6;
  }

  // Visible width of a UTF-8 string: count every byte that does not continue a
  // character. Every glyph here is one column wide.
  // HOW WIDE A CHARACTER IS IN A TERMINAL: Chinese, Japanese and Korean
  // take two columns, a combining mark none, everything else one. Counted as
  // one each, a translated row pushed the box's right edge out.
  static int charColumns(std::uint32_t cp) {
    if ((cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x1AB0 && cp <= 0x1AFF) || (cp >= 0x20D0 && cp <= 0x20FF) ||
        (cp >= 0xFE20 && cp <= 0xFE2F) || cp == 0x200B || cp == 0x200C || cp == 0x200D) return 0;
    if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) || (cp >= 0xAC00 && cp <= 0xD7A3) ||
        (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
        (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1FAFF) || (cp >= 0x20000 && cp <= 0x3FFFD)) return 2;
    return 1;
  }
  // The next character of s from byte i: its code point, and i moved past it.
  static std::uint32_t nextChar(const std::string& s, std::size_t& i) {
    const unsigned char c = static_cast<unsigned char>(s[i++]);
    if (c < 0x80) return c;
    const int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    std::uint32_t cp = c & (more == 3 ? 0x07 : more == 2 ? 0x0F : 0x1F);
    for (int k = 0; k < more && i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80; ++k)
      cp = (cp << 6) | (static_cast<unsigned char>(s[i++]) & 0x3F);
    return cp;
  }
  static int columns(const std::string& s) {
    int n = 0;
    for (std::size_t i = 0; i < s.size();) n += charColumns(nextChar(s, i));
    return n;
  }

  static std::string fit(const std::string& s, int width) {
    const int have = columns(s);
    if (have <= width) return s + std::string(static_cast<std::size_t>(width - have), ' ');
    std::string out;
    int n = 0;
    for (std::size_t i = 0; i < s.size();) {
      const std::size_t start = i;
      const int w = charColumns(nextChar(s, i));
      if (n + w > width - 1) break;
      out.append(s, start, i - start);
      n += w;
    }
    return out + "~" + std::string(static_cast<std::size_t>(std::max(0, width - 1 - n)), ' ');
  }

  static std::string clock(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0) return "--:--.-";
    const int tenths = static_cast<int>(std::floor(seconds * 10.0));
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%02d:%02d.%d", tenths / 600, (tenths / 10) % 60, tenths % 10);
    return buf;
  }

  static std::string repeat(const char* g, int n) {
    std::string out;
    for (int i = 0; i < n; ++i) out += g;
    return out;
  }

  // One row of the box: the coloured content is passed with its visible width
  // so the right edge stays put however many escape codes it carries.
  void row(const std::string& content, int visible) {
    emit("\x1b[2K  %s%s%s %s%s %s%s%s\n", ink::kDim, glyph::kVertical, ink::kReset, content.c_str(),
                std::string(static_cast<std::size_t>(std::max(0, kInner - 2 - visible)), ' ').c_str(),
                ink::kDim, glyph::kVertical, ink::kReset);
  }

  void draw(const HudState& s, double t) {
    frame_.clear();

    // Header
    std::string title = std::string("DECKBOY MINI ");
    std::string tail = " " + (s.listName.empty() ? tr("(unsaved list)") : fit(s.listName, 24)) +
                       (s.listDirty ? "*" : "") + "  v" + s.version;
    int dots = kInner + 2 - columns(title) - columns(tail) - 4;
    emit("\x1b[2K  %s%s%s %s%s%s%s%s%s%s%s\n", ink::kBright, glyph::kLogo, ink::kReset, kTitleInk,
                title.c_str(), ink::kReset, ink::kDeep, repeat(glyph::kDot, std::max(3, dots)).c_str(), ink::kReset,
                ink::kDim, tail.c_str());
    emit("%s", ink::kReset);

    emit("\x1b[2K  %s%s%s%s%s\n", ink::kDim, glyph::kTopLeft, repeat(glyph::kHorizontal, kInner).c_str(),
                glyph::kTopRight, ink::kReset);

    // Transport
    const char* icon = s.status == "Playing" ? glyph::kPlay : s.status == "Paused" ? glyph::kPause : glyph::kStop;
    const char* tone = s.status == "Playing" ? ink::kBright : s.status == "Paused" ? ink::kMid : ink::kDim;
    std::string state = tr(s.blackout ? "BLACKOUT" : s.status == "Playing" ? "PLAYING" : s.status == "Paused" ? "PAUSED" : "STOPPED");
    std::string cue = tr("CUE") + " " + (s.cue > 0 ? std::to_string(s.cue) : std::string("-")) + "/" + std::to_string(s.cueCount);
    std::string name = fit(s.cue > 0 ? s.cueName : tr("(nothing live)"), kInner - 28);
    std::string a = std::string(s.blackout ? ink::kWarn : tone) + icon + " " + fit(state, 9) + ink::kReset + " " +
                    fit(cue, 11) + " " + kTitleInk + name + ink::kReset;
    row(a, 2 + 9 + 1 + 11 + 1 + columns(name));

    // Progress
    const int barWidth = 26;
    const double frac = s.duration > 0.0 ? std::clamp(s.position / s.duration, 0.0, 1.0) : 0.0;
    const int filled = s.cue > 0 ? static_cast<int>(std::round(frac * barWidth)) : 0;
    // C: counting down, marked with a minus, the way Winamp's click did it.
    const bool down = s.remaining && s.cue > 0 && s.duration > 0.0;
    std::string times = (down ? "-" + clock(std::max(0.0, s.duration - s.position))
                              : clock(s.cue > 0 ? s.position : -1)) +
                        " / " + (s.duration > 0.0 ? clock(s.duration) : std::string("--:--.-"));
    std::string b = std::string(ink::kMid) + repeat(glyph::kFull, filled) + ink::kDeep + repeat(glyph::kEmpty, barWidth - filled) +
                    ink::kReset + "  " + times;
    row(b, barWidth + 2 + columns(times));

    // WHAT PLAYS NEXT, always on its own line: the queue, the shuffle and E
    // all change it, and an operator has to see that before the cue ends, not
    // after. A numbered cue, or what the running order will do instead.
    {
      const std::string what = s.next > 0 ? std::to_string(s.next) + "  " + s.nextName
                               : !s.nextName.empty() ? s.nextName : tr("end of the list");
      const std::string label = tr("NEXT") + " ";
      const std::string shown = fit(what, kInner - 2 - columns(label));
      row(std::string(ink::kDim) + label + ink::kReset + shown, columns(label) + columns(shown));
    }

    // The cue list around the selection, or the key reference. Always six
    // rows, so the panel never changes height under the operator's eyes.
    // Five pages, because the keys no longer fit on one: ? steps through
    // them and closes after the last.
    static const char* kHelp[5][6] = {
      {"SHOW  1/5                              ? next page",
       "SPACE go/pause   ENTER take selected or typed no.",
       "UP/DOWN pick   LEFT/RIGHT prev/next   0-9 cue no.",
       "[ ] seek 10s   - + volume   S stop   B blackout",
       "L loop the list   H output bar   : command line",
       "Q Q quit   Esc closes this"},
      {"EDITING THE LIST  2/5                  ? next page",
       "A add files   O open a list   W save the list",
       "< > move the selected cue up / down",
       "X X remove it   R rename it   T its still time",
       "Shift+L loop this cue   Shift+W watch folder",
       "Tab completes paths after A, O, W, Shift+W"},
      {"OUTPUT AND SOUND  3/5                  ? next page",
       "D next display   F fullscreen / window",
       "V output on / off (the sound carries on)",
       "P next sound device   :displays  :audio list",
       ":display 2   :audio <name>   pick by number/name",
       "Shift+I phone control on / off   I pair a phone"},
      {"PLAYING A FILE  4/5                    ? next page",
       ", . one frame back / on (pauses)",
       "{ } one second back / on   [ ] ten seconds",
       "( ) slower / faster   M mute   # sound track",
       "K A-B loop: A, then B, then off",
       "J subtitles beside the file: cycle, then off"},
      {"RUNNING ORDER  5/5                     ? closes",
       "/ find a cue by name: ENTER takes it, Esc not",
       "N play the picked cue next (again: unqueue)",
       "E stop when this cue ends   C time left/gone",
       "Z shuffle: every cue once before a repeat",
       "G crossfade between cues: off .5 1 2 seconds"},
    };
    for (int i = 0; i < kListRows; ++i) {
      if (s.browsing) {
        // The browser: ".." up, folders with a separator after them, files.
        if (i < static_cast<int>(s.browseRows.size())) {
          const HudState::BrowseRow& r = s.browseRows[static_cast<std::size_t>(i)];
          const std::string mark = r.selected ? glyph::kNext : " ";
          const std::string label = r.kind == HudState::BrowseRow::Up ? ".. " + r.name
                                    : r.kind == HudState::BrowseRow::Folder ? r.name + "/" : r.name;
          const std::string shown = fit(label, kInner - 2 - 2);
          const char* browseInk = r.selected ? kTitleInk : r.kind == HudState::BrowseRow::File ? ink::kMid : ink::kDim;
          row(std::string(browseInk) + mark + " " + shown + ink::kReset, 2 + columns(shown));
        } else {
          row("", 0);
        }
      } else if (s.help) {
        const std::string text = fit(tr(kHelp[std::clamp(s.helpPage, 0, 4)][i]), kInner - 2);
        row(std::string(ink::kMid) + text + ink::kReset, columns(text));
      } else if (i < static_cast<int>(s.rows.size())) {
        const HudState::Row& r = s.rows[static_cast<std::size_t>(i)];
        const std::string mark = r.live ? glyph::kPlay : r.selected ? glyph::kNext : " ";
        const std::string num = fit(std::to_string(r.number), 3);
        const std::string len = r.duration > 0.0 ? clock(r.duration).substr(0, 5) : std::string("     ");
        // One column says the most important thing about the cue's future:
        // queued to play next, else looping on its own.
        const std::string looped = r.queued ? std::string("N") : r.loop ? std::string("L") : std::string(" ");
        const std::string rowName = fit(r.name, kInner - 2 - 2 - 3 - 1 - 6 - 2);
        const char* rowTone = r.live ? ink::kBright : r.selected ? kTitleInk : ink::kDim;
        const std::string text = std::string(rowTone) + mark + " " + num + " " + rowName + ink::kDim + " " + looped +
                                 " " + len + ink::kReset;
        row(text, 2 + 3 + 1 + columns(rowName) + 1 + 1 + 1 + 5);
      } else {
        row("", 0);
      }
    }

    // Volume, loop, output
    const int pips = static_cast<int>(std::round(s.volume / 10.0));
    std::string out = "OUT " + std::to_string(s.display) + (s.width > 0 ? " " + std::to_string(s.width) + "x" + std::to_string(s.height) : std::string()) +
                      (s.fullscreen ? "" : " window") + (s.outputOn ? "" : " OFF");
    std::string volText = " " + std::to_string(s.volume);
    // The running order's switches, only when they are on: SHUF (Z), LAST
    // (E, this is the last cue) and XF (G, crossfading between cues); and
    // PHONE (Shift+I), phone control.
    const std::string flags = std::string(s.shuffle ? " SHUF" : "") + (s.endAfter ? " LAST" : "") +
                              (s.glide > 0.0 ? " XF" : "") + (s.phone ? " PHONE" : "");
    out = fit(out, std::max(8, kInner - 2 - (4 + 10 + 5 + 5 + 3 + columns(flags) + 2)));
    std::string d = std::string(ink::kDim) + "VOL " + ink::kMid + repeat(glyph::kPip, pips) + ink::kDeep + repeat(glyph::kPipOff, 10 - pips) +
                    ink::kReset + fit(volText, 5) + ink::kDim + "LOOP " + ink::kReset + (s.loop ? "on " : "off") +
                    kTitleInk + flags + ink::kReset + "  " + ink::kDim + out + ink::kReset;
    row(d, 4 + 10 + 5 + 5 + 3 + columns(flags) + 2 + columns(out));

    // Link
    std::string link = s.listening
      ? ":" + std::to_string(s.port) + (s.network ? " network" : " this machine") + " " + glyph::kDot + " " +
        std::to_string(s.controllers) + (s.controllers == 1 ? " controller" : " controllers")
      : std::string("off (port ") + std::to_string(s.port) + " busy)";
    // In whatever room the link leaves, so the box edge never moves.
    const int soundRoom = std::max(4, kInner - 2 - 5 - columns(link) - 2 - 4);
    const std::string sound = fit(s.soundName.empty() ? std::string("none") : s.soundName, soundRoom);
    std::string e = std::string(ink::kDim) + "LINK " + ink::kReset + link + "  " + ink::kDim + "SND " + ink::kReset + sound;
    row(e, 5 + columns(link) + 2 + 4 + columns(sound));

    emit("\x1b[2K  %s%s%s%s%s\n", ink::kDim, glyph::kBottomLeft, repeat(glyph::kHorizontal, kInner).c_str(),
                glyph::kBottomRight, ink::kReset);

    // Under the panel: whatever is being typed, or the keys. They work in this
    // terminal and in the output window alike.
    if (!s.prompt.empty()) {
      emit("\x1b[2K   %s%s%s%s\n", kTitleInk, fit(s.prompt, kInner).c_str(),
                  (static_cast<int>(t * 2) % 2) ? "_" : " ", ink::kReset);
    } else {
      emit("\x1b[2K   %sSPC%s go  %s^v%s pick  %sENT%s take  %s<>%s skip  %s:%s cmd  %s?%s keys  %sQQ%s quit%s\n",
                  ink::kMid, ink::kDim, ink::kMid, ink::kDim, ink::kMid, ink::kDim, ink::kMid, ink::kDim,
                  ink::kMid, ink::kDim, ink::kMid, ink::kDim, ink::kMid, ink::kDim, ink::kReset);
    }

    const std::string containmentStatus = containment_.status();
    emit("\x1b[2K   %s%s%s\n", containment_.active() ? ink::kWarn : ink::kDim,
                containmentStatus.c_str(), ink::kReset);
    // Reserve this row even before the first escape: no jump in panel height,
    // no covering commands/logs, and the audio ribbon keeps working below it.
    emit("\x1b[2K   %s%s%s\n", ink::kMid, containment_.ribbon(t, kInner - 2).c_str(), ink::kReset);

    // The shimmer: a ribbon of symbols whose height follows the sound, with a
    // slow idle drift so a silent picture still looks alive.
    static const char kRamp[] = " .:-=+*#%@";
    const int width = 40;
    std::string ribbon;
    const double level = std::clamp(s.audioLevel * 1.6, 0.0, 1.0);
    for (int i = 0; i < width; ++i) {
      const double centre = 1.0 - std::abs(i - width / 2.0) / (width / 2.0);
      const double wave = 0.5 + 0.5 * std::sin(t * 5.0 + i * 0.55) * std::cos(t * 1.7 - i * 0.21);
      const double idle = s.status == "Playing" ? 0.18 : 0.08;
      const double v = std::clamp((idle + level * centre) * wave + idle * 0.5 * centre, 0.0, 0.999);
      ribbon += kRamp[static_cast<int>(v * 10)];
    }
    const bool twinkle = std::fmod(t, 1.4) < 0.7;
    emit("\x1b[2K   %s%s %s  %s%s%s%s  %s %s%s\n", ink::kDim, twinkle ? glyph::kRing : glyph::kDot,
                twinkle ? glyph::kDot : glyph::kSpark, ink::kMid, ribbon.c_str(), ink::kReset, ink::kDim,
                twinkle ? glyph::kSpark : glyph::kDot, twinkle ? glyph::kDot : glyph::kRing, ink::kReset);

    // The log feed, newest last, padded so the panel never changes height.
    for (std::size_t i = 0; i < kLogLines; ++i) {
      const std::size_t pad = kLogLines - log_.size();
      if (i < pad) { emit("\x1b[2K\n"); continue; }
      const std::string& entry = log_[i - pad];
      const bool latest = i == kLogLines - 1;
      emit("\x1b[2K  %s%s%s %s%s\n", ink::kDim, glyph::kLog, latest ? ink::kBright : ink::kMid,
                  fit(entry, kInner).c_str(), ink::kReset);
    }
    present();
  }

  // Append to the frame being built.
  void emit(const char* format, ...) {
    va_list args;
    va_start(args, format);
    va_list again;
    va_copy(again, args);
    const int n = std::vsnprintf(nullptr, 0, format, args);
    va_end(args);
    if (n > 0) {
      const std::size_t at = frame_.size();
      frame_.resize(at + static_cast<std::size_t>(n) + 1);
      std::vsnprintf(&frame_[at], static_cast<std::size_t>(n) + 1, format, again);
      frame_.resize(at + static_cast<std::size_t>(n));
    }
    va_end(again);
  }

  // Paint the frame from the top-left corner of a screen of its own, the way
  // a full-screen terminal program does. Moving the cursor back up over the
  // last frame went wrong the moment the window was resized: the terminal
  // re-wraps what is already there, the panel no longer spans the rows it
  // did, and every repaint left a copy behind. Here wrapping is off (a narrow
  // window cuts a line short), the frame stops at the last row (a short
  // window never scrolls), and a new size clears the screen once.
  void present() {
    std::string out;
    if (!onScreen_) {
      out += "\x1b[?1049h\x1b[?7l\x1b[2J";
      onScreen_ = true;
    }
    const int cols = terminalColumns();
    const int rowsHere = terminalRows();
    if (cols != shownCols_ || rowsHere != shownRows_) {
      out += "\x1b[2J";
      shownCols_ = cols;
      shownRows_ = rowsHere;
    }
    out += "\x1b[H";
    int drawn = 0;
    std::size_t from = 0;
    while (from < frame_.size() && (rowsHere <= 0 || drawn < rowsHere)) {
      std::size_t to = frame_.find('\n', from);
      if (to == std::string::npos) to = frame_.size();
      if (drawn > 0) out += '\n';  // as everywhere else here: the C runtime adds the \r on Windows
      out.append(frame_, from, to - from);
      ++drawn;
      from = to + 1;
    }
    out += ink::kReset;
    out += "\x1b[J";
    std::fwrite(out.data(), 1, out.size(), stdout);
    std::fflush(stdout);
  }



  bool fancy_ = false;
  bool dirty_ = true;
  bool onScreen_ = false;  // on the panel's own screen (the terminal's alternate one)
  int shownCols_ = -1;
  int shownRows_ = -1;
  std::string frame_;
  std::deque<std::string> log_;
  std::string lastPrompt_;
  std::chrono::steady_clock::time_point start_;
  std::chrono::steady_clock::time_point lastDraw_;
  Containment containment_;
  dbfs::path containmentFile_;
  std::future<bool> containmentSave_;
  std::uint64_t savedCount_ = 0;
  std::uint64_t savingCount_ = 0;
  double nextSave_ = 0.0;
};

}  // namespace mini
