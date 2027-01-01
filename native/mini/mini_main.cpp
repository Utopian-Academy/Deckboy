// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// mini_main.cpp — Deckboy Mini: one deck, one output, no desk.
//
// The same MediaEngine the desk plays through, driven from the command line,
// the keyboard and Deckboy's plain-text remote protocol. Everything the desk
// has around the engine -- the cue list, inspector, settings, integrations --
// is left out on purpose. If Mini needs it, the desk is the program to run.
//
//   deckboy-mini [options] <file|folder>...
//
// Remote control speaks the desk's protocol on the desk's port, so the
// Companion module and any script written for Deckboy drive Mini as deck 1.
// ============================================================================

#include "core/http_request_line.hpp"
#include "core/sdl_compat.hpp"
#include "platform/window_icon.hpp"
#include "platform/mac_vblank.hpp"
#include <SDL3_ttf/SDL_ttf.h>
#include "render/font_fallbacks.hpp"
#include "render/text_shaper.hpp"

#include "core/constants.hpp"
#include "core/i18n.hpp"
#include "core/follow_sync.hpp"
#include "core/utils.hpp"
#include <iomanip>
#include "core/types.hpp"
#include "deckboy_version.hpp"
#include "core/media_probe.hpp"
#include "core/numeric_params.hpp"
#include "core/pattern_helpers.hpp"
#include "core/caption_formats.hpp"
#include "core/paths.hpp"
#include "core/subtitle_parser.hpp"
#include "core/watch_folder.hpp"
#include "core/media_browser.hpp"
#include "core/atomic_file.hpp"
#include "engine/media_engine.hpp"
#include "engine/stage_timings.hpp"
#if defined(__linux__) && DECKBOY_INPROC_DECODE
#include "engine/kms_layers.hpp"
#endif
#if defined(DECKBOY_HAS_KMS_LAYERS)
#define DECKBOY_MINI_VIDEO_LAYER 1
#else
#define DECKBOY_MINI_VIDEO_LAYER 0
#endif
#include "mini/mini_hud.hpp"
#include "mini/mini_keys.hpp"
#include "mini/mini_phone.hpp"
#include "mini/mini_phone_page.hpp"
#include "extras/upstream/qrcodegen/qrcodegen.hpp"
#include "platform/network.hpp"
#include "platform/pdf_import.hpp"

#include <algorithm>
#include <map>
#include <random>
#include <chrono>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <cctype>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "core/fs.hpp"
#include <fstream>
#include <future>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace fs = dbfs;
using namespace deckboy::platform;

namespace {

std::atomic<bool> gQuit {false};

// The desk defines this in main.cpp; the engine queues s16 stereo at 48k.
constexpr SDL_AudioFormat kAudioFormat = SDL_AUDIO_S16;

const char* kUsage =
  "Deckboy Mini - one deck, one output, no desk.\n"
  "\n"
  "  deckboy-mini [options] <file|folder|playlist.m3u8>...\n"
  "\n"
  "Options:\n"
  "  --display N    output on display N (1 = first). Default 1.\n"
  "  --window       a window instead of fullscreen\n"
  "  --loop         start again after the last cue\n"
  "  --hold         hold the last frame after the last cue (default: black)\n"
  "  --paused       load the first cue but do not play it\n"
  "  --still S      seconds each image stays up. Default 5.\n"
  "  --volume P     volume, 0-100. Default 100.\n"
  "  --port N       remote control port. Default 5510 (the desk's).\n"
  "  --follow HOST  follow a desk at IPv4 address[:port]. Default port 5510.\n"
  "  --remote       accept remote control from the network, not only this machine\n"
  "  --phone-port N phone control port. Default 8090 (the desk's phone port).\n"
  "  --phone        phone control on. Otherwise it is as Shift+I last left it\n"
  "                 (off at first)\n"
  "  --no-phone     no phone control, and I and Shift+I cannot turn it on\n"
  "  --pair-card W  the pairing code at start: never (the default), first\n"
  "                 (fullscreen, until a phone is paired) or always\n"
  "  --plain        plain log lines instead of the status panel\n"
  "  --overlay      start with the status bar shown on the output (H toggles it)\n"
  "  --watch DIR    add new files that arrive in DIR, once each has finished copying\n"
  "  --language L   the language, e.g. es, de, ja. Default: the computer's own\n"
  "  --version      print the version and exit\n"
  "\n"
  "Keys, in this terminal or the output window:\n"
  "  Space go (play/pause, or take)   Enter take the selected or typed cue\n"
  "  Up/Down pick a cue   Left/Right take previous/next   0-9 type a cue number\n"
  "  [ ] seek 10s   - + volume   S stop   B blackout   L loop   F fullscreen\n"
  "  H status bar on the output   A browse and add files   : command line   ? help   Q Q quit\n"
  "  I pair a phone: the code on the output (only when nothing is playing)\n"
  "  Shift+I phone control on / off (Mini remembers)\n"
  "Editing the list, in this terminal:\n"
  "  < > move the selected cue   X X remove it   R rename   T still time\n"
  "  Shift+L loop this cue   W save the list   O open a list\n"
  "  Shift+W watch a folder: on / off\n"
  "Output and sound:\n"
  "  D next display   V output on/off   P next sound device\n"
  "Playing a file (as in mpv):\n"
  "  , . a frame back / on   { } a second back / on   ( ) slower / faster\n"
  "  M mute   K A-B loop (A, B, off)   J subtitles beside the file (cycle, off)\n"
  "  # next sound track of the file\n"
  "Drop files on the output to add them.\n"
  "Remote: send HELP for the commands.\n";

const char* kRemoteHelp =
  "GO | TAKE [n] | SELECT n | NEXT | PREV | SKIP | SKIPBACK | PLAY | PAUSE | STOP | CLEAR | PANIC | "
  "SEEK +-s | SEEKPOS s | VOLUME 0-100 | LOOP ON|OFF|TOGGLE | BLACKOUT ON|OFF|TOGGLE | "
  "OVERLAY ON|OFF|TOGGLE | ADD <file or folder> | DECK 1 <command> | STATUS | PING | QUIT | "
  "MOVE n to | REMOVE n | RENAME n name | STILL n s | CUELOOP n ON|OFF|TOGGLE | SAVE [file] | OPEN file | "
  "DISPLAYS | DISPLAY n|NEXT | OUTPUT ON|OFF|TOGGLE | AUDIO LIST|NEXT|DEFAULT|<name> | "
  "SPEED 0.25-4 | MUTE ON|OFF|TOGGLE | FRAME [BACK] | ABLOOP [a b|OFF] | SUBS [ON|OFF] | AUDIOTRACK n|NEXT | "
  "FIND words | QUEUE [n|CLEAR] | ENDAFTER ON|OFF|TOGGLE | SHUFFLE ON|OFF|TOGGLE | "
  "SYNC FOLLOW <desk>|STOP|STATUS | BACK | CLOCK REMAINING|ELAPSED|TOGGLE | CROSSFADE seconds|NEXT | WATCH [folder|ON|OFF|TOGGLE] | "
  "PADS [VIRTUAL ADD [GAMEPAD]|BUTTON i v|HAT i v|REMOVE] | PAIR [SHOW|HIDE|STATUS] | PHONES [LIST|ON|OFF|TOGGLE|FORGET id|FORGET ALL]\n";

std::string upper(std::string s) {
  for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

// What Mini can play: anything the desk imports as a video, still or sound.
// PDF decks and MIDI files are the desk's business.
bool playable(const fs::path& p) {
  return deckboy::core::media::isAcceptableMediaPath(p) && !deckboy::platform::isPdfDocumentPath(p);
}

std::string clock(double seconds) {
  if (!std::isfinite(seconds) || seconds < 0.0) seconds = 0.0;
  const int tenths = static_cast<int>(std::floor(seconds * 10.0));
  char out[32];
  std::snprintf(out, sizeof(out), "%02d:%02d.%d", tenths / 600, (tenths / 10) % 60, tenths % 10);
  return out;
}

struct Options {
  int display = 1;
  bool windowed = false;
  bool loop = false;
  bool hold = false;
  bool paused = false;
  double stillSeconds = 5.0;
  int volume = 100;
  int port = 5510;
  bool remote = false;
  int phonePort = 8090;
  std::string phone;  // "" as Shift+I last left it | "on" --phone | "off" --no-phone
  std::string pairCard = "never";  // never | first | always
  bool plain = false;
  bool overlay = false;
  std::string follow;
  std::string language;           // --language: empty = the computer's own
  fs::path watch;                 // --watch: empty is off
  std::vector<fs::path> inputs;
};

// Exits with a message on anything it does not understand: a typo in a kiosk's
// start script should stop the script, not run something else quietly.
Options parseArgs(int argc, char** argv) {
  Options o;
  auto need = [&](int& i, const char* flag) -> std::string {
    if (i + 1 >= argc) {
      std::cerr << "deckboy-mini: " << flag << " needs a value\n";
      std::exit(2);
    }
    return argv[++i];
  };
  auto number = [&](const std::string& text, const char* flag) {
    try {
      size_t used = 0;
      double v = std::stod(text, &used);
      if (used == text.size() && std::isfinite(v)) return v;
    } catch (...) {}
    std::cerr << "deckboy-mini: " << flag << " expects a number, got '" << text << "'\n";
    std::exit(2);
  };
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--help" || a == "-h") { std::cout << kUsage; std::exit(0); }
    else if (a == "--version") { std::cout << "deckboy-mini " << deckboy::core::version::kVersion << "\n"; std::exit(0); }
    else if (a == "--display") o.display = static_cast<int>(number(need(i, "--display"), "--display"));
    else if (a == "--window") o.windowed = true;
    else if (a == "--loop") o.loop = true;
    else if (a == "--hold") o.hold = true;
    else if (a == "--paused") o.paused = true;
    else if (a == "--still") o.stillSeconds = number(need(i, "--still"), "--still");
    else if (a == "--volume") o.volume = static_cast<int>(number(need(i, "--volume"), "--volume"));
    else if (a == "--follow") o.follow = need(i, "--follow");
    else if (a == "--port") o.port = static_cast<int>(number(need(i, "--port"), "--port"));
    else if (a == "--remote") o.remote = true;
    else if (a == "--phone-port") o.phonePort = static_cast<int>(number(need(i, "--phone-port"), "--phone-port"));
    else if (a == "--phone") o.phone = "on";
    else if (a == "--no-phone") o.phone = "off";
    else if (a == "--pair-card") {
      o.pairCard = need(i, "--pair-card");
      if (o.pairCard != "first" && o.pairCard != "always" && o.pairCard != "never") {
        std::cerr << "deckboy-mini: --pair-card is first, always or never, got '" << o.pairCard << "'\n";
        std::exit(2);
      }
    }
    else if (a == "--plain") o.plain = true;
    else if (a == "--overlay") o.overlay = true;
    else if (a == "--language") o.language = need(i, "--language");
    else if (a == "--watch") {
      // Checked here, like every other option: a kiosk whose drop folder is
      // misspelt should stop, not sit watching nothing.
      std::error_code ec;
      o.watch = fs::absolute(need(i, "--watch"), ec);
      if (ec || !fs::is_directory(o.watch, ec)) {
        std::cerr << "deckboy-mini: --watch needs a folder, got '" << argv[i] << "'\n";
        std::exit(2);
      }
    }
    else if (a.rfind("--", 0) == 0) { std::cerr << "deckboy-mini: unknown option " << a << "\n\n" << kUsage; std::exit(2); }
    else o.inputs.emplace_back(a);
  }
  // NOTHING NAMED IS NOT A REASON TO QUIT. A double-click in Explorer or
  // Finder starts Mini with no arguments at all, and quitting there printed
  // the usage into a console window that closed in the same instant: Mini
  // "would not open". It opens with an empty list instead, says how to give
  // it something (drawEmptyHint), and plays the first thing it is given. In a
  // WINDOW when nothing at all was given: a black full screen with nothing in
  // it looks like a crash, and takes over the only screen a laptop has.
  if (argc <= 1) o.windowed = true;
  o.volume = std::clamp(o.volume, 0, 100);
  o.stillSeconds = std::max(0.1, o.stillSeconds);
  if (o.display < 1) o.display = 1;
  return o;
}

// Files in the order given; a folder contributes its media files, sorted by
// name, which is how a kiosk folder of 01_, 02_, 03_ plays in order. Each is
// probed the way the desk's import probes it -- size, rate, length, sound --
// because the engine plays from those, not from the file name.
using Report = std::function<void(const std::string&)>;

void toStderr(const std::string& text) { std::cerr << "deckboy-mini: " << text << "\n"; }

std::vector<Cue> cuesFor(const std::vector<fs::path>& inputs, double stillSeconds, std::size_t firstId,
                         const Report& report = toStderr) {
  std::vector<fs::path> files;
  for (const fs::path& in : inputs) {
    if (in.string().rfind("pattern://", 0) == 0) { files.push_back(in); continue; }
    std::error_code ec;
    if (fs::is_directory(in, ec)) {
      std::vector<fs::path> found;
      for (const auto& entry : fs::directory_iterator(in, ec)) {
        if (entry.is_regular_file(ec) && playable(entry.path())) found.push_back(entry.path());
      }
      std::sort(found.begin(), found.end());
      files.insert(files.end(), found.begin(), found.end());
    } else if (fs::is_regular_file(in, ec)) {
      if (playable(in)) files.push_back(in);
      else report("skipping " + in.string() + " (not a media file)");
    } else {
      report(in.string() + " not found");
    }
  }
  std::vector<Cue> cues;
  for (const fs::path& f : files) {
    if (f.string().rfind("pattern://", 0) == 0) {
      Cue cue;
      cue.id = "mini-" + std::to_string(firstId + cues.size());
      cue.kind = CueKind::Pattern;
      cue.path = f.string();
      cue.name = cue.path.substr(10);
      cue.width = 1280; cue.height = 720; cue.fps = 30.0;
      cue.stillDurationSeconds = stillSeconds;
      cues.push_back(std::move(cue));
      continue;
    }
    std::optional<Cue> probed = deckboy::core::media::probeCue(fs::absolute(f));
    if (!probed) {
      report("skipping " + f.string() + " (could not read it)");
      continue;
    }
    Cue cue = std::move(*probed);
    cue.id = "mini-" + std::to_string(firstId + cues.size());
    if (cue.kind == CueKind::Image) cue.stillDurationSeconds = stillSeconds;
    cues.push_back(std::move(cue));
  }
  return cues;
}

// ── PLAYLIST FILES ──
//
// An extended M3U8, so any player that reads a playlist reads this one, and a
// person can read it too. Deckboy's own settings ride in a comment line other
// players skip:
//
//   #EXTM3U
//   #EXTINF:12.5,Opening titles
//   #DECKBOY:loop=1;still=8
//   media/opening.mp4
//
// Paths are written relative to the playlist when the file sits under its
// folder, so a show folder can be copied to another machine whole.
// UTF-8 both ways, explicitly: a playlist is UTF-8 on every platform, and
// C++20's u8string is char8_t, which a stream will not take as text.
std::string utf8Of(const fs::path& p) {
  const std::u8string u = p.generic_u8string();
  return std::string(u.begin(), u.end());
}

fs::path pathFromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string lowerExtension(const fs::path& p) {
  std::string ext = p.extension().string();
  for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return ext;
}

// .pls is read as well (Winamp's own format, and what many players still
// export) but never written: Mini saves M3U8, so a list opened from a .pls is
// saved beside it as .m3u8 rather than over it in another format.
bool isPlsPath(const fs::path& p) { return lowerExtension(p) == ".pls"; }

bool isPlaylistPath(const fs::path& p) {
  const std::string ext = lowerExtension(p);
  return ext == ".m3u8" || ext == ".m3u" || ext == ".pls";
}

struct PlaylistEntry {
  fs::path path;
  std::string name;
  bool loop = false;
  double still = -1.0;
};

// PLS: an INI-style list of FileN= and TitleN= lines, numbered from 1, in
// any order. Entries play in number order.
std::vector<PlaylistEntry> readPls(std::ifstream& in, const fs::path& file) {
  std::map<int, PlaylistEntry> byNumber;
  std::string line;
  bool first = true;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (first && line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF) line.erase(0, 3);  // BOM
    first = false;
    const std::size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string key = line.substr(0, eq);
    for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const std::string value = line.substr(eq + 1);
    const bool isFile = key.rfind("file", 0) == 0, isTitle = key.rfind("title", 0) == 0;
    if (!isFile && !isTitle) continue;
    const std::string digits = key.substr(isFile ? 4 : 5);
    if (digits.empty() || digits.find_first_not_of("0123456789") != std::string::npos) continue;
    PlaylistEntry& e = byNumber[std::atoi(digits.c_str())];
    if (isTitle) {
      e.name = value;
    } else {
      fs::path path = pathFromUtf8(value);
      if (value.rfind("pattern://", 0) == 0) e.path = path;
      else {
        if (path.is_relative()) path = file.parent_path() / path;
        e.path = path.lexically_normal();
      }
    }
  }
  std::vector<PlaylistEntry> out;
  for (auto& [number, e] : byNumber) {
    if (!e.path.empty()) out.push_back(std::move(e));
  }
  return out;
}

std::vector<PlaylistEntry> readPlaylist(const fs::path& file, const Report& report) {
  std::vector<PlaylistEntry> out;
  std::ifstream in(file, std::ios::binary);
  if (!in) {
    report("cannot open " + file.string());
    return out;
  }
  if (isPlsPath(file)) return readPls(in, file);
  PlaylistEntry pending;
  std::string line;
  bool first = true;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (first && line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF) line.erase(0, 3);  // BOM
    first = false;
    if (line.empty()) continue;
    if (line.rfind("#EXTINF:", 0) == 0) {
      const std::size_t comma = line.find(',');
      if (comma != std::string::npos) pending.name = line.substr(comma + 1);
      continue;
    }
    if (line.rfind("#DECKBOY:", 0) == 0) {
      std::istringstream fields(line.substr(9));
      for (std::string kv; std::getline(fields, kv, ';');) {
        const std::size_t eq = kv.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = kv.substr(0, eq), value = kv.substr(eq + 1);
        if (key == "loop") pending.loop = value == "1";
        else if (key == "still") pending.still = std::atof(value.c_str());
      }
      continue;
    }
    if (line[0] == '#') continue;
    fs::path p = pathFromUtf8(line);
    if (line.rfind("pattern://", 0) != 0 && p.is_relative()) p = file.parent_path() / p;
    pending.path = line.rfind("pattern://", 0) == 0 ? p : p.lexically_normal();
    out.push_back(pending);
    pending = PlaylistEntry {};
  }
  return out;
}

bool writePlaylist(const fs::path& file, const std::vector<Cue>& cues) {
  const fs::path dir = fs::absolute(file).parent_path();
  std::ostringstream out;
  out << "#EXTM3U\n";
  for (const Cue& c : cues) {
    out << "#EXTINF:" << (c.duration > 0.0 ? c.duration : -1.0) << "," << c.name << "\n";
    if (c.loop || c.kind == CueKind::Image) {
      out << "#DECKBOY:loop=" << (c.loop ? 1 : 0);
      if (c.kind == CueKind::Image) out << ";still=" << c.stillDurationSeconds;
      out << "\n";
    }
    if (c.path.rfind("pattern://", 0) == 0) { out << c.path << "\n"; continue; }
    fs::path p = fs::path(c.path);
    const fs::path rel = p.lexically_relative(dir);
    const bool inside = !rel.empty() && rel.native().find(fs::path("..").native()) != 0;
    out << utf8Of(inside ? rel : p) << "\n";
  }
  // The old playlist stays whole if this cannot replace it (core/atomic_file.hpp).
  return deckboy::core::replaceFileAtomically(file, out.str());
}

// Inputs with any playlists opened up into their entries, and the playlist
// settings kept with each, so cuesFor treats the lot alike.
std::vector<Cue> cuesForWithPlaylists(const std::vector<fs::path>& inputs, double stillSeconds,
                                      std::size_t firstId, const Report& report = toStderr) {
  std::vector<Cue> all;
  for (const fs::path& in : inputs) {
    if (isPlaylistPath(in)) {
      for (const PlaylistEntry& e : readPlaylist(in, report)) {
        std::vector<Cue> one = cuesFor({e.path}, e.still > 0.0 ? e.still : stillSeconds,
                                       firstId + all.size(), report);
        for (Cue& c : one) {
          if (!e.name.empty()) c.name = e.name;
          c.loop = e.loop;
          all.push_back(std::move(c));
        }
      }
    } else {
      std::vector<Cue> more = cuesFor({in}, stillSeconds, firstId + all.size(), report);
      for (Cue& c : more) all.push_back(std::move(c));
    }
  }
  return all;
}

std::vector<Cue> buildPlaylist(const Options& o) { return cuesForWithPlaylists(o.inputs, o.stillSeconds, 1); }

// ── The player ──────────────────────────────────────────────────────────────

class Mini {
 public:
  Mini(Options options, std::vector<Cue> cues) : opt_(std::move(options)), cues_(std::move(cues)) {}

  int run() {
    if (!open()) return 1;
    overlay_ = opt_.overlay;
    nextId_ = cues_.size() + 1;
    // ONE PLAYLIST AT LAUNCH IS THE LIST'S FILE, exactly as if O had opened
    // it: W saves back to it. Without this W wrote a new show.m3u8 in the
    // current folder and the playlist that was opened never changed.
    if (opt_.inputs.size() == 1 && isPlaylistPath(opt_.inputs.front())) {
      listFile_ = fs::absolute(opt_.inputs.front());
      if (isPlsPath(listFile_)) {
        listFile_.replace_extension(".m3u8");   // beside the .pls, never over it
        listDirty_ = true;
      }
    }
    hud_.begin(opt_.plain, deckboy::core::Paths::stateDir());
    hud_.boot(bootFacts());
    if (keys_.begin()) hud_.log(say("keys live in this terminal  (? for help)"));
    if (cues_.empty() && opt_.watch.empty()) {
      hud_.log(say("nothing to play yet: drop files on the output window, or press A and type a path"));
    }
    if (!opt_.watch.empty()) setWatch(opt_.watch.string());
    startPhone();
    // THE PAIRING CARD AT START, before the show: a Pi with only a TV for a
    // screen has nowhere else to show its code. The first cue is loaded under
    // it and starts when the card goes (30 s, a phone pairing, I or Esc).
    const bool bootCard = wantsBootCard();
    take(0, !opt_.paused && !bootCard);
    if (bootCard) openCard(kStartCardSeconds, true);
    if (!opt_.follow.empty()) { followHost_ = opt_.follow; startFollowing(); }
    while (!gQuit.load()) {
      // A FRAME OVER HALF A SECOND is said, with where it went: on a machine
      // drawing in software a first picture can stall the whole loop, and the
      // loop is what starts a cue's decoders (the Pi runner, 12-17).
      const auto loopStarted = std::chrono::steady_clock::now();
      pumpEvents();
      servicePads();
      while (auto key = keys_.poll()) onKey(*key, true);
      pollRemote();
      pollPhone();
      serviceCard();
      pollFollow();
      serviceWatch();
      {
        // update() is where a new frame is uploaded to the GPU, so it is
        // counted with drawing as the cost of putting a frame on screen.
        const auto updateStarted = std::chrono::steady_clock::now();
        engine_->update();
        deckboy::libav::stageTimings().drawNs += static_cast<std::uint64_t>(
          std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - updateStarted).count());
      }
      serviceAnimatedPattern();
      collectEmbeddedSubtitles();
      // A-B LOOP: at B, back to A. Checked before the end, so a B at the very
      // end of the clip still loops rather than advancing.
      if (!followWanted_ && abA_ >= 0.0 && abB_ > abA_ && active_ >= 0 && engine_->position() >= abB_) {
        engine_->seek(abA_);
      } else if (!followWanted_ && engine_->reachedEnd()) {
        cueEnded();
      } else if (engine_->consumeDecodeStall()) {
        // NO PICTURE FOR FOUR SECONDS (the engine's stall watchdog): the file
        // went away under it -- a drive pulled, a share dropped, a file cut
        // short. Mini never asked, so it sat on the last frame calling itself
        // Playing (12-17 audit). Say so and move on as at a cue's end: on a
        // loop that tries it again, so a drive put back recovers by itself.
        const Cue* stalled = engine_->activeCue();
        std::fprintf(stderr, "mini: no picture from %s for 4 s -- the file is gone, damaged, or on a drive that went away; moving on\n",
                     stalled ? stalled->name.c_str() : "the cue");
        engine_->stop(true);
        if (!followWanted_) cueEnded();
      }
      const auto drawStarted = std::chrono::steady_clock::now();
      draw();
      {
        const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        const auto now = std::chrono::steady_clock::now();
        if (ms(loopStarted, now) > 500.0) {
          std::fprintf(stderr, "mini: a frame took %.0f ms (before drawing %.0f, drawing %.0f)\n", ms(loopStarted, now),
                       ms(loopStarted, drawStarted), ms(drawStarted, now));
        }
      }
      hud_.frame(hudState());
    }
    keys_.end();
    hud_.log(say("goodbye"));
    hud_.frame(hudState());
    hud_.end();
    shutdown();
    return 0;
  }

 private:
  // ── Language (James 2026-12-02) ──
  //
  // The computer's own language unless --language (or LANGUAGE on the remote)
  // says another. Mini ships only the catalogue lines it draws (cut when the
  // package is built), in data/lang beside its fonts. A language Mini has no
  // catalogue for stays English, and says so.
  // A RIGHT-TO-LEFT language keeps the TERMINAL in English: most terminals
  // cannot join or order Arabic letters, so they come out broken. The
  // picture output draws it properly (say() vs translated()).
  std::string languageCode_ = "en";
  bool terminalEnglish_ = false;

  bool applyLanguage(const std::string& wanted) {
    const std::string code = wanted.empty() ? deckboyPreferredLanguageCode() : wanted;
    std::string error;
    if (code == "en" || !deckboy::core::i18n::setLanguage(code, deckboy::core::Paths::dataDir(), error)) {
      deckboy::core::i18n::setLanguage("en", deckboy::core::Paths::dataDir(), error);
      languageCode_ = "en";
      terminalEnglish_ = false;
      return code == "en";
    }
    languageCode_ = code;
    terminalEnglish_ = deckboy::core::i18n::activeIsRtl();
    return true;
  }

  // A line for the TERMINAL: the template translated (English in a
  // right-to-left language), then its values put in.
  std::string say(const char* tmpl, const std::vector<std::string>& args = {}) const {
    if (terminalEnglish_) {
      std::string out = tmpl;
      for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string slot = "{" + std::to_string(i + 1) + "}";
        for (std::size_t at = out.find(slot); at != std::string::npos; at = out.find(slot, at + args[i].size())) {
          out.replace(at, slot.size(), args[i]);
        }
      }
      return out;
    }
    return deckboy::core::i18n::format(tmpl, args);
  }

  bool open() {
    // The desk's two load-bearing hints. Without the first a fullscreen output
    // minimises when focus moves; without the second the in-process decoder
    // shares a single-threaded D3D11 device and crashes at random.
    SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
    SDL_SetHint(SDL_HINT_RENDER_DIRECT3D_THREADSAFE, "1");
    SDL_SetHint(SDL_HINT_APP_ID, "io.github.utopian_academy.Deckboy.Mini");
    // A gamepad keeps working while the terminal, not the output, has the focus.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_EVENTS | SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK)) {
      std::cerr << "deckboy-mini: SDL failed to start: " << SDL_GetError() << "\n";
      return false;
    }
    TTF_Init();
    applyLanguage(opt_.language);
    hud_.tr = [this](const char* text) { return say(text); };
    // Subtitles in any script: the faces this machine has for what Liberation
    // cannot draw, CJK ordered by the computer's own languages.
    deckboy::render::shaping::setFallbackChain(deckboy::render::scriptFallbacks(languageCode_));

    int count = 0;
    SDL_DisplayID* displays = SDL_GetDisplays(&count);
    SDL_DisplayID display = (displays && count > 0) ? displays[std::min(opt_.display, count) - 1] : 0;
    if (opt_.display > count) {
      std::cerr << "deckboy-mini: there is no display " << opt_.display << " (" << count
                << " found), using display " << count << "\n";
    }
    SDL_free(displays);

    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "Deckboy Mini");
    // A fullscreen output is CREATED at the display's own size and position.
    // Made at 1280x720 and switched afterwards, it went fullscreen at 1920x1080
    // on a second display while the renderer kept drawing 1280x720 in the
    // corner: SDL changes fullscreen asynchronously.
    SDL_Rect bounds {0, 0, 1280, 720};
    const bool startFullscreen = !opt_.windowed && display != 0 && SDL_GetDisplayBounds(display, &bounds);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER,
                          startFullscreen ? bounds.x : SDL_WINDOWPOS_CENTERED_DISPLAY(display));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER,
                          startFullscreen ? bounds.y : SDL_WINDOWPOS_CENTERED_DISPLAY(display));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, startFullscreen ? bounds.w : 1280);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, startFullscreen ? bounds.h : 720);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, startFullscreen);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
    window_ = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    if (!window_) {
      std::cerr << "deckboy-mini: no window: " << SDL_GetError() << "\n";
      return false;
    }
    deckboy::platform::applyPortableWindowIcon(window_);
#if defined(__linux__)
    // ZERO-COPY NEEDS OpenGL ES. On a Raspberry Pi's KMS display SDL picks its
    // desktop OpenGL renderer, which cannot sample a decoder's YUV buffer as an
    // external image; the ES renderer can. Asked for first when zero-copy is
    // wanted, with SDL's own choice as the fallback.
    if (zeroCopyRequested()) {
      renderer_ = SDL_CreateRenderer(window_, "opengles2");
    }
    if (!renderer_)
#endif
    renderer_ = SDL_CreateRenderer(window_, nullptr);
    if (!renderer_) {
      std::cerr << "deckboy-mini: no renderer: " << SDL_GetError() << "\n";
      return false;
    }
    SDL_SetRenderVSync(renderer_, 1);
    setFullscreen(!opt_.windowed);

    SDL_AudioSpec spec {};
    spec.freq = kAudioRate;
    spec.format = kAudioFormat;
    spec.channels = kAudioChannels;
    audio_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!audio_) std::cerr << "deckboy-mini: no audio device (" << SDL_GetError() << "); picture only\n";
    soundName_ = audio_ ? "default" : "";

    engine_ = std::make_unique<MediaEngine>(renderer_, audio_);
    // Mini draws only what its engine renders, so it can show a decoder's
    // frames straight from the decoder's buffers where the platform allows --
    // the difference between keeping up and not on a Raspberry Pi. OPT-IN
    // (DECKBOY_ZERO_COPY=1) until proven on a real display: the first real-
    // display run on a Pi 3 coincided with the Pi locking up, cause not yet known.
    engine_->setZeroCopyImport(zeroCopyRequested());
    engine_->setDrawsOwnTexture(true);   // Mini draws with render()
    engine_->setAnimatedPatternTakesHeld(true);   // serviceAnimatedPattern builds them
    engine_->setVolume(static_cast<float>(opt_.volume) / 100.0f);

    listen_ = createBoundSocket(SOCK_STREAM, opt_.port, true, !opt_.remote);
    if (listen_ == kInvalidSocket) {
      std::cerr << "deckboy-mini: port " << opt_.port
                << " is taken (is the desk running?). Remote control is off; use --port to pick another.\n";
    }
    return true;
  }

  void shutdown() {
#if DECKBOY_MINI_VIDEO_LAYER
    layers_.close();   // while the renderer and the decoder still exist
#endif
    dropFollowSocket();
    if (subTex_) SDL_DestroyTexture(subTex_);
    if (subFont_) {
      deckboy::render::shaping::forgetFace(subFont_);
      TTF_CloseFont(subFont_);
    }
    dropBarTexts();
    if (barFont_) {
      deckboy::render::shaping::forgetFace(barFont_);
      TTF_CloseFont(barFont_);
      barFont_ = nullptr;
    }
    for (Client& c : clients_) closeSocket(c.socket);
    if (listen_ != kInvalidSocket) closeSocket(listen_);
    for (PhoneClient& c : phoneClients_) closeSocket(c.socket);
    if (phoneListen_ != kInvalidSocket) closeSocket(phoneListen_);
    stopGenerator();
    engine_.reset();
    if (audio_) SDL_DestroyAudioStream(audio_);
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
    for (auto& [id, pad] : pads_) {
      (void) id;
      if (pad.pad) SDL_CloseGamepad(pad.pad);
      if (pad.joy) SDL_CloseJoystick(pad.joy);
    }
    pads_.clear();
    if (virtualPad_) SDL_DetachVirtualJoystick(virtualPad_);
    TTF_Quit();
    SDL_Quit();
  }

  void setFullscreen(bool on) {
    fullscreen_ = on;
    SDL_SetWindowFullscreen(window_, on);
    SDL_SyncWindow(window_);  // wait for the change, so the next frame is drawn at the new size
    if (on) SDL_HideCursor(); else SDL_ShowCursor();
  }

  // ── Transport ──

  bool validIndex(int i) const { return i >= 0 && i < static_cast<int>(cues_.size()); }

  // followSelection false is for the list running itself (auto-advance): the
  // selection stays where the operator put it unless they were sitting on the
  // cue that just ended -- picking cue 7 to edit must not jump to cue 4 under
  // the next keypress because cue 3 finished.
  void take(int index, bool autoplay = true, bool followSelection = true) {
    if (followLocked()) return;
    if (!validIndex(index)) return;
    if (followSelection || selected_ == active_ || active_ < 0) selected_ = index;
    active_ = index;
    atEnd_ = false;
    stopped_ = false;
    abA_ = abB_ = -1.0;                // A-B belongs to the cue it was set on
    cues_[static_cast<std::size_t>(index)].playbackSpeed = speed_;
    loadSubtitlesFor(cues_[static_cast<std::size_t>(index)]);
    // A cue that has played is out of the shuffle until the bag refills,
    // however it was taken.
    shuffleBag_.erase(std::remove(shuffleBag_.begin(), shuffleBag_.end(), index), shuffleBag_.end());
    // G: the engine's own crossfade, the same one the desk uses.
    engine_->loadCue(&cues_[index], autoplay, glideSeconds_,
                     glideSeconds_ > 0.0 ? TransitionStyle::Crossfade : TransitionStyle::Cut);
    hud_.log(say("take {1}/{2}  {3}", {std::to_string(index + 1), std::to_string(cues_.size()), cues_[index].name}));
  }

  // ── ANIMATED PATTERNS ──
  //
  // The engine draws a pattern once, at the take. Swirl, Neon Drift and every
  // other animated pattern have to be built again for each frame by whoever
  // shows them: the desk, PiP and Pocket did, Mini did not, so in Mini each
  // one sat still for the length of its take (12-23, the TV Pi). They are
  // built here on a worker, as Pocket builds them (pocket_main.cpp,
  // builtOnWorker): on a Pi 3 a frame of Neon Drift on the CPU takes longer
  // than a frame lasts, and on this thread that stopped the remote, the keys
  // and QUIT with it. The loop only shows the newest finished frame and never
  // waits for one; a pattern the machine cannot keep up with changes less
  // often. A drawing and a still pattern with a moving number (a parameter
  // LFO) keep the engine's own rebuild, which has their change detection.
  static bool builtOnWorker(const Cue& c) { return MediaEngine::patternBuiltOnWorker(c); }

  void serviceAnimatedPattern() {
    const Cue* c = engine_->activeCue();
    if (!c || c->kind != CueKind::Pattern || !engine_->hasPictureToShow()) return;
    if (builtOnWorker(*c)) {
      serviceGenerator(*c);
    } else if (patternTypeIsAnimated(c->path) || deckboy::params::paramLfosOn(*c)) {
      engine_->rebuildPatternFrame(*c, static_cast<double>(SDL_GetTicks()) / 1000.0);
    }
  }

  void serviceGenerator(const Cue& c) {
    if (!genThread_.joinable()) genThread_ = std::thread([this] { generatorLoop(); });
    std::lock_guard<std::mutex> hold(genLock_);
    if (c.id != genCueId_) {
      // Another cue: a frame still being built for the last one is dropped.
      genCueId_ = c.id;
      ++genTake_;
      genReady_ = false;
    }
    if (genReady_) {
      engine_->showBuiltFrame(genOut_);   // genOut_ now holds the old buffer
      genReady_ = false;
      if (genSpare_.pixels.empty()) std::swap(genSpare_, genOut_);
    }
    if (!genBusy_) {
      // The size the take drew it at: the output's own raster.
      int w = 0, h = 0;
      if (!SDL_GetCurrentRenderOutputSize(renderer_, &w, &h) || w < 2 || h < 2) {
        w = kOutputWidth;
        h = kOutputHeight;
      }
      genCue_ = c;
      genTime_ = static_cast<double>(SDL_GetTicksNS()) / 1e9;
      genW_ = w & ~1;
      genH_ = h & ~1;
      genHaveJob_ = true;
      genBusy_ = true;
      genCv_.notify_one();
    }
  }

  void generatorLoop() {
    for (;;) {
      std::unique_lock<std::mutex> lk(genLock_);
      genCv_.wait(lk, [this] { return genQuit_ || genHaveJob_; });
      if (genQuit_) return;
      const Cue cue = genCue_;
      const double t = genTime_;
      const int w = genW_, h = genH_;
      const std::uint64_t take = genTake_;
      genHaveJob_ = false;
      DecodedFrame f = std::move(genSpare_);
      genSpare_ = DecodedFrame {};
      lk.unlock();

      MediaEngine::buildPatternFrameInto(f, cue, t, w, h);

      lk.lock();
      if (take == genTake_ && !f.pixels.empty()) {
        std::swap(genOut_, f);
        genReady_ = true;
      }
      if (genSpare_.pixels.empty()) genSpare_ = std::move(f);
      genBusy_ = false;
    }
  }

  void stopGenerator() {
    {
      std::lock_guard<std::mutex> hold(genLock_);
      genQuit_ = true;
    }
    genCv_.notify_all();
    if (genThread_.joinable()) genThread_.join();
  }

  void stop() {
    engine_->clear();
    active_ = -1;
    stopped_ = true;
  }

  // What plays when the cue on air ends, or -1 for the end of the list:
  // anything queued first, then the shuffle, then simply the next cue. Read
  // by cueEnded and by the panel's NEXT line, so the two cannot disagree.
  int upcoming() const {
    for (int q : queue_) {
      if (validIndex(q)) return q;
    }
    if (shuffle_) {
      if (!shuffleBag_.empty()) return -2;            // drawn at the moment it is needed
      return opt_.loop && cues_.size() > 1 ? -2 : -1;
    }
    const int next = (active_ < 0 ? selected_ - 1 : active_) + 1;
    if (validIndex(next)) return next;
    return opt_.loop && !cues_.empty() ? 0 : -1;
  }

  void refillShuffle() {
    shuffleBag_.clear();
    for (int i = 0; i < static_cast<int>(cues_.size()); ++i) {
      if (i != active_) shuffleBag_.push_back(i);
    }
  }

  void cueEnded() {
    // Why, for the log (CI: a Pi runner where a clip "ended" before a frame).
    std::fprintf(stderr, "mini: cue ended %s\n", engine_->lastEndDetail().c_str());
    // E: this was the last one, as asked.
    if (endAfter_) {
      endAfter_ = false;
      engine_->finalizeReachedEnd(opt_.hold);
      atEnd_ = opt_.hold;
      if (!opt_.hold) stop();
      hud_.log(say(opt_.hold ? "ended after that cue, as asked: holding the last frame"
                             : "ended after that cue, as asked"));
      return;
    }
    // N: the queue, in the order it was made.
    while (!queue_.empty()) {
      const int q = queue_.front();
      queue_.erase(queue_.begin());
      if (validIndex(q)) { take(q, true, false); return; }
    }
    // Z: the next one out of the bag; an empty bag refills only on a loop.
    if (shuffle_) {
      if (shuffleBag_.empty() && opt_.loop) refillShuffle();
      if (!shuffleBag_.empty()) {
        std::uniform_int_distribution<std::size_t> pick(0, shuffleBag_.size() - 1);
        take(shuffleBag_[pick(rng_)], true, false);
        return;
      }
    } else {
      const int next = active_ + 1;
      if (validIndex(next)) { take(next, true, false); return; }
      if (opt_.loop && !cues_.empty()) { take(0, true, false); return; }
    }
    // End of the list: hold the frame or go to black, and stay put.
    engine_->finalizeReachedEnd(opt_.hold);
    atEnd_ = opt_.hold;
    if (!opt_.hold) stop();
    hud_.log(say(opt_.hold ? "end of list, holding the last frame" : "end of list"));
  }

  // Indices into the list held anywhere else follow the cues when the list
  // changes, the way the selection does.
  void followIndex(std::vector<int>& list, int from, int to) {
    for (int& i : list) {
      if (i == from) i = to;
      else if (from < to && i > from && i <= to) --i;
      else if (from > to && i >= to && i < from) ++i;
    }
  }
  void dropIndex(std::vector<int>& list, int removed) {
    list.erase(std::remove(list.begin(), list.end(), removed), list.end());
    for (int& i : list) if (i > removed) --i;
  }

  void toggleQueued(int i) {
    if (!validIndex(i)) return;
    auto at = std::find(queue_.begin(), queue_.end(), i);
    if (at != queue_.end()) {
      queue_.erase(at);
      hud_.log(say("cue {1} off the queue", {std::to_string(i + 1)}));
    } else {
      queue_.push_back(i);
      hud_.log(queue_.size() > 1 ? say("cue {1} plays next ({2} queued)", {std::to_string(i + 1), std::to_string(queue_.size())})
                                 : say("cue {1} plays next", {std::to_string(i + 1)}));
    }
  }

  void setShuffle(bool on) {
    shuffle_ = on;
    if (on) refillShuffle(); else shuffleBag_.clear();
    hud_.log(say(on ? "shuffle on: every cue once before any repeats" : "shuffle off"));
  }

  void setEndAfter(bool on) {
    endAfter_ = on;
    hud_.log(say(on ? "stops when this cue ends" : "carries on after this cue"));
  }

  void cycleGlide() {
    static const double kSteps[] = {0.0, 0.5, 1.0, 2.0};
    std::size_t i = 0;
    while (i < 4 && kSteps[i] <= glideSeconds_ + 1e-6) ++i;
    glideSeconds_ = kSteps[i % 4];
    char secs[16];
    std::snprintf(secs, sizeof(secs), "%.1f", glideSeconds_);
    hud_.log(glideSeconds_ > 0.0 ? say("crossfade {1} s between cues", {secs}) : say("cut between cues"));
  }

  void go() {
    if (followLocked()) return;
    // At the end of a held list the cue on screen has finished: GO takes the
    // picked cue rather than "playing" one with nothing left to play.
    if (active_ < 0 || atEnd_) { take(selected_); return; }
    if ((engine_->state() == TransportState::Playing)) engine_->pause(); else engine_->play();
  }

  // ── Editing the list ──
  //
  // Every edit keeps the cue on air on air: indices move with the cues, and
  // the engine plays its own copy of the cue, so nothing reloads.

  void markDirty() { listDirty_ = true; }

  bool moveCue(int from, int to) {
    if (!validIndex(from) || !validIndex(to) || from == to) return false;
    Cue moving = std::move(cues_[static_cast<std::size_t>(from)]);
    cues_.erase(cues_.begin() + from);
    cues_.insert(cues_.begin() + to, std::move(moving));
    auto follow = [&](int& i) {
      if (i == from) i = to;
      else if (from < to && i > from && i <= to) --i;
      else if (from > to && i >= to && i < from) ++i;
    };
    follow(active_);
    follow(selected_);
    followIndex(queue_, from, to);
    followIndex(shuffleBag_, from, to);
    markDirty();
    return true;
  }

  bool removeCue(int i) {
    if (!validIndex(i)) return false;
    const std::string name = cues_[static_cast<std::size_t>(i)].name;
    if (i == active_) stop();
    cues_.erase(cues_.begin() + i);
    if (active_ > i) --active_;
    dropIndex(queue_, i);
    dropIndex(shuffleBag_, i);
    if (selected_ >= static_cast<int>(cues_.size())) selected_ = std::max(0, static_cast<int>(cues_.size()) - 1);
    hud_.log(say("removed {1}", {name}));
    markDirty();
    return true;
  }

  void setCueLoop(int i, bool on) {
    if (!validIndex(i)) return;
    cues_[static_cast<std::size_t>(i)].loop = on;
    // The cue on air plays a copy; give it the change now, not at the next take.
    if (i == active_) engine_->syncActiveCueSnapshot(cues_[static_cast<std::size_t>(i)]);
    hud_.log(say(on ? "cue {1} loops" : "cue {1} plays once", {std::to_string(i + 1)}));
    markDirty();
  }

  // Where a first save goes: beside the media, which is where a show folder
  // is -- not Mini's working folder, which for an installed copy is the
  // program's own and not writable.
  fs::path defaultSavePath() const {
    if (!listFile_.empty()) return listFile_;
    if (!cues_.empty()) return fs::path(cues_.front().path).parent_path() / "show.m3u8";
    return fs::current_path() / "show.m3u8";
  }

  bool savePlaylist(fs::path file) {
    if (file.extension().empty()) file += ".m3u8";
    if (isPlsPath(file)) file.replace_extension(".m3u8");   // never M3U content in a .pls
    if (!writePlaylist(file, cues_)) {
      hud_.log(say("could not save {1}", {file.string()}));
      return false;
    }
    listFile_ = fs::absolute(file);
    listDirty_ = false;
    hud_.log(say("saved {1} cues to {2}", {std::to_string(cues_.size()), file.filename().string()}));
    return true;
  }

  bool openPlaylist(const fs::path& file) {
    std::vector<Cue> fresh = cuesForWithPlaylists({file}, opt_.stillSeconds, nextId_,
                                                  [this](const std::string& t) { hud_.log(t); });
    if (fresh.empty()) {
      hud_.log(say("nothing playable in {1}", {file.string()}));
      return false;
    }
    stop();
    nextId_ += fresh.size();
    cues_ = std::move(fresh);
    selected_ = 0;
    queue_.clear();                    // a new list: nothing from the old one is queued
    if (shuffle_) refillShuffle();
    listFile_ = isPlaylistPath(file) ? fs::absolute(file) : fs::path();
    listDirty_ = !isPlaylistPath(file);
    if (isPlsPath(file)) {
      listFile_.replace_extension(".m3u8");   // W saves beside the .pls, never over it
      listDirty_ = true;
    }
    hud_.log(say("opened {1}, {2} cues", {file.filename().string(), std::to_string(cues_.size())}));
    return true;
  }

  // ── The things mpv does to a playing file ──

  void applyVolume() { engine_->setVolume(muted_ ? 0.0f : static_cast<float>(opt_.volume) / 100.0f); }

  void setMuted(bool on) {
    muted_ = on;
    applyVolume();
    hud_.log(say(on ? "muted" : "sound on"));
  }

  // Speed carries to every cue, as in mpv. The engine sets a cue's speed when
  // it loads it, so a change reloads the live cue where it stands.
  void setSpeed(double v) {
    speed_ = std::clamp(std::round(v * 100.0) / 100.0, 0.25, 4.0);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.2f", speed_);
    hud_.log(say("speed x{1}", {buf}));
    if (active_ < 0) return;
    Cue& c = cues_[static_cast<std::size_t>(active_)];
    if (std::abs(c.playbackSpeed - speed_) < 1e-6) return;
    const double at = engine_->position();
    const bool playing = engine_->state() == TransportState::Playing;
    c.playbackSpeed = speed_;
    engine_->loadCue(&c, playing);
    if (at > 0.0) engine_->seek(at);
  }

  // One frame, paused -- the way mpv's , and . step.
  void frameStep(int direction) {
    if (active_ < 0) return;
    engine_->pause();
    const Cue& c = cues_[static_cast<std::size_t>(active_)];
    const double fps = c.fps > 1.0 ? c.fps : 25.0;
    engine_->seek(std::max(0.0, engine_->position() + direction / fps));
  }

  // K: A, then B, then off -- mpv's l.
  void abStep() {
    if (active_ < 0) return;
    const double now = engine_->position();
    if (abA_ < 0.0) {
      abA_ = now;
      hud_.log(say("A-B: A at {1}  (K again sets B)", {clock(abA_)}));
    } else if (abB_ < 0.0 && now > abA_) {
      abB_ = now;
      hud_.log(say("A-B loop {1} - {2}  (K clears)", {clock(abA_), clock(abB_)}));
      engine_->seek(abA_);
    } else {
      abA_ = abB_ = -1.0;
      hud_.log(say("A-B loop off"));
    }
  }

  // Subtitles beside the file: same name, any caption format Deckboy reads
  // (and name.en.srt style language suffixes), the way mpv finds them.
  void loadSubtitlesFor(const Cue& cue) {
    subTracks_.clear();
    subIndex_ = -1;
    const fs::path media(cue.path);
    std::error_code ec;
    if (cue.path.empty() || !fs::exists(media, ec)) return;
    const std::string stem = media.stem().string();
    std::vector<fs::path> found;
    for (const auto& entry : fs::directory_iterator(media.parent_path(), ec)) {
      if (!entry.is_regular_file(ec)) continue;
      const fs::path p = entry.path();
      if (p == media) continue;
      const std::string name = p.filename().string();
      if (name.rfind(stem + ".", 0) != 0) continue;
      if (deckboy::captions::formatForPath(p.string()) == deckboy::captions::Format::Unknown) continue;
      found.push_back(p);
    }
    std::sort(found.begin(), found.end());
    for (const fs::path& p : found) {
      deckboy::core::SubtitleTrack track;
      const auto format = deckboy::captions::formatForPath(p.string());
      if (format == deckboy::captions::Format::Srt) {
        track = deckboy::core::parseSrtFile(p.string());
      } else {
        std::ifstream in(p, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        track = deckboy::captions::parseText(text.str(), format);
      }
      if (!track.entries.empty()) subTracks_.emplace_back(p.filename().string(), std::move(track));
    }
    // And the ones inside the file, in the background.
    embeddedFor_ = cue.id;
    if (embeddedSubs_.valid()) parkedSubJobs_.push_back(std::move(embeddedSubs_));
    if (cue.subtitleTrackCount > 0) {
      const std::string path = cue.path;
      const int count = cue.subtitleTrackCount;
      embeddedSubs_ = std::async(std::launch::async, [path, count]() {
        std::vector<std::pair<std::string, deckboy::core::SubtitleTrack>> out;
        for (int i = 0; i < count; ++i) {
          const std::string srt = deckboy::core::media::extractEmbeddedSubtitleSrt(path, "0:s:" + std::to_string(i));
          auto track = deckboy::core::parseSrtText(srt);
          if (!track.entries.empty()) out.emplace_back("track " + std::to_string(i + 1) + " (in the file)", std::move(track));
        }
        return out;
      });
    }
    if (!subTracks_.empty() && subsWanted_) subIndex_ = 0;
    if (!subTracks_.empty()) {
      hud_.log(subTracks_.size() > 1
                 ? say("subtitles: {1} (+{2} more, J cycles)", {subTracks_.front().first, std::to_string(subTracks_.size() - 1)})
                 : say("subtitles: {1}", {subTracks_.front().first}));
    }
  }

  // #: the next sound track of the live file -- mpv's #. Reloaded where it
  // stands, playing or paused as it was.
  void cycleAudioTrack() {
    if (active_ < 0) return;
    Cue& c = cues_[static_cast<std::size_t>(active_)];
    if (c.audioTrackCount <= 1) {
      hud_.log(say(c.audioTrackCount == 1 ? "this file has one sound track" : "this file has no sound track"));
      return;
    }
    setAudioTrack((c.audioTrack + 1) % c.audioTrackCount);
  }

  void setAudioTrack(int track) {
    if (active_ < 0) return;
    Cue& c = cues_[static_cast<std::size_t>(active_)];
    const double at = engine_->position();
    const bool playing = engine_->state() == TransportState::Playing;
    c.audioTrack = track;
    engine_->loadCue(&c, playing);
    if (at > 0.0) engine_->seek(at);
    hud_.log(say("sound track {1} of {2}", {std::to_string(track + 1), std::to_string(std::max(1, c.audioTrackCount))}));
  }

  void collectEmbeddedSubtitles() {
    parkedSubJobs_.erase(std::remove_if(parkedSubJobs_.begin(), parkedSubJobs_.end(), [](auto& f) {
      return !f.valid() || f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    }), parkedSubJobs_.end());
    if (!embeddedSubs_.valid() ||
        embeddedSubs_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    auto found = embeddedSubs_.get();
    // Only for the cue they were read from: a take since then has its own.
    if (active_ < 0 || cues_[static_cast<std::size_t>(active_)].id != embeddedFor_ || found.empty()) return;
    const bool hadNone = subTracks_.empty();
    for (auto& t : found) subTracks_.push_back(std::move(t));
    if (hadNone && subsWanted_) subIndex_ = 0;
    hud_.log(say(subTracks_.size() > 1 ? "{1} subtitle track(s) in the file, J cycles" : "{1} subtitle track(s) in the file",
                 {std::to_string(found.size())}));
  }

  // J: through the tracks, then off -- mpv's j and v in one key.
  void cycleSubtitles() {
    if (subTracks_.empty()) { hud_.log(say("no subtitles beside this file")); return; }
    subIndex_ = subIndex_ + 1 >= static_cast<int>(subTracks_.size()) ? -1 : subIndex_ + 1;
    subsWanted_ = subIndex_ >= 0;
    hud_.log(subIndex_ < 0 ? say("subtitles off") : say("subtitles: {1}", {subTracks_[static_cast<std::size_t>(subIndex_)].first}));
  }

  // Drawn over the picture, low and centred, white with a black edge so it
  // reads over anything. The font is the bundled Liberation Sans, sized to
  // the output.
  void drawSubtitles() {
    if (subIndex_ < 0 || active_ < 0 || subIndex_ >= static_cast<int>(subTracks_.size())) return;
    const auto* entry = subTracks_[static_cast<std::size_t>(subIndex_)].second.entryAtTime(engine_->position());
    if (!entry) return;
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(renderer_, &w, &h);
    const int px = std::max(14, h / 20);
    if (!subFont_ || subFontPx_ != px) {
      if (subFont_) {
        deckboy::render::shaping::forgetFace(subFont_);
        TTF_CloseFont(subFont_);
      }
      const fs::path font = deckboy::core::Paths::dataDir() / "fonts" / "LiberationSans-Regular.ttf";
      subFont_ = TTF_OpenFont(font.string().c_str(), static_cast<float>(px));
      subFontPx_ = px;
      subTexText_.clear();
      if (!subFont_) return;
      deckboy::render::shaping::registerFace(subFont_, font.string(), static_cast<float>(px));
    }
    if (entry->text != subTexText_ || !subTex_) {
      if (subTex_) SDL_DestroyTexture(subTex_);
      subTex_ = nullptr;
      subTexText_ = entry->text;
      const SDL_Color white {255, 255, 255, 255};
      const SDL_Color black {0, 0, 0, 255};
      const int wrap = w * 9 / 10;
      namespace shaping = deckboy::render::shaping;
      // Each line centred, laid out by the bidi algorithm: an Arabic or Persian
      // subtitle reads right to left with its numbers and names in order.
      SDL_Surface* ink = shaping::renderTextWrapped(subFont_, entry->text.c_str(), 0, black, wrap,
                                                    shaping::Align::Centre);
      SDL_Surface* face = shaping::renderTextWrapped(subFont_, entry->text.c_str(), 0, white, wrap,
                                                     shaping::Align::Centre);
      if (ink && face) {
        // THE EDGE IS STAMPED, not asked of the font. TTF_SetFontOutline only
        // reaches the font it is set on, so the words a fallback face drew --
        // Arabic, Japanese -- came out with no edge to read against.
        const int o = std::max(1, px / 12);
        SDL_Surface* edge = SDL_CreateSurface(face->w + o * 2, face->h + o * 2,
                                              SDL_PIXELFORMAT_ARGB8888);
        if (edge) {
          SDL_FillSurfaceRect(edge, nullptr, 0);
          SDL_SetSurfaceBlendMode(ink, SDL_BLENDMODE_BLEND);
          for (int step = 0; step < 16; ++step) {
            const double angle = step * 3.14159265358979 / 8.0;
            SDL_Rect at {o + static_cast<int>(std::lround(std::cos(angle) * o)),
                         o + static_cast<int>(std::lround(std::sin(angle) * o)), ink->w, ink->h};
            SDL_BlitSurface(ink, nullptr, edge, &at);
          }
          SDL_Rect at {o, o, face->w, face->h};
          SDL_SetSurfaceBlendMode(face, SDL_BLENDMODE_BLEND);
          SDL_BlitSurface(face, nullptr, edge, &at);
          subTex_ = SDL_CreateTextureFromSurface(renderer_, edge);
          SDL_DestroySurface(edge);
        }
      }
      if (ink) SDL_DestroySurface(ink);
      if (face) SDL_DestroySurface(face);
    }
    if (!subTex_) return;
    float tw = 0, th = 0;
    SDL_GetTextureSize(subTex_, &tw, &th);
    SDL_FRect dst {(w - tw) / 2.0f, h - th - h / 14.0f, tw, th};
    SDL_RenderTexture(renderer_, subTex_, nullptr, &dst);
  }

  // ── Displays and sound ──

  std::vector<SDL_DisplayID> displayList() const {
    int count = 0;
    std::vector<SDL_DisplayID> out;
    if (SDL_DisplayID* ids = SDL_GetDisplays(&count)) {
      out.assign(ids, ids + count);
      SDL_free(ids);
    }
    return out;
  }

  std::string displayLine(int n, SDL_DisplayID id) const {
    SDL_Rect b {};
    SDL_GetDisplayBounds(id, &b);
    const char* name = SDL_GetDisplayName(id);
    return std::to_string(n) + " " + (name ? name : "display") + " " + std::to_string(b.w) + "x" + std::to_string(b.h);
  }

  // Move the output to display n (1-based), keeping fullscreen or window.
  bool moveToDisplay(int n) {
    const std::vector<SDL_DisplayID> ids = displayList();
    if (n < 1 || n > static_cast<int>(ids.size())) return false;
    const SDL_DisplayID id = ids[static_cast<std::size_t>(n - 1)];
    const bool wasFullscreen = fullscreen_;
    if (wasFullscreen) {
      SDL_SetWindowFullscreen(window_, false);
      SDL_SyncWindow(window_);
    }
    SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED_DISPLAY(id), SDL_WINDOWPOS_CENTERED_DISPLAY(id));
    SDL_SyncWindow(window_);
    if (wasFullscreen) setFullscreen(true);
    opt_.display = n;
    hud_.log(say("output on display {1}", {displayLine(n, id)}));
    return true;
  }

  void setOutputOn(bool on) {
    outputOn_ = on;
    if (on) SDL_ShowWindow(window_); else SDL_HideWindow(window_);
    hud_.log(say(on ? "output on" : "output off (sound carries on)"));
  }

  std::vector<std::pair<SDL_AudioDeviceID, std::string>> soundDevices() const {
    std::vector<std::pair<SDL_AudioDeviceID, std::string>> out;
    int count = 0;
    if (SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count)) {
      for (int i = 0; i < count; ++i) {
        const char* name = SDL_GetAudioDeviceName(ids[i]);
        out.emplace_back(ids[i], name ? name : "device");
      }
      SDL_free(ids);
    }
    return out;
  }

  // A new sound device means a new engine: the stream is the engine's from
  // birth. The cue on air is reloaded where it was, playing or paused as it was.
  bool useSoundDevice(SDL_AudioDeviceID id, const std::string& name) {
    SDL_AudioSpec spec {};
    spec.freq = kAudioRate;
    spec.format = kAudioFormat;
    spec.channels = kAudioChannels;
    SDL_AudioStream* fresh = SDL_OpenAudioDeviceStream(id, &spec, nullptr, nullptr);
    if (!fresh) {
      hud_.log(say("cannot open {1}: {2}", {name, SDL_GetError()}));
      return false;
    }
    const double at = active_ >= 0 ? engine_->position() : 0.0;
    const bool playing = active_ >= 0 && engine_->state() == TransportState::Playing;
    engine_.reset();
    if (audio_) SDL_DestroyAudioStream(audio_);
    audio_ = fresh;
    engine_ = std::make_unique<MediaEngine>(renderer_, audio_);
    engine_->setZeroCopyImport(zeroCopyRequested());
    engine_->setDrawsOwnTexture(true);
    engine_->setAnimatedPatternTakesHeld(true);
    applyVolume();
    if (active_ >= 0) {
      engine_->loadCue(&cues_[static_cast<std::size_t>(active_)], playing);
      if (at > 0.0) engine_->seek(at);
    }
    soundName_ = name;
    hud_.log(say("sound to {1}", {name}));
    return true;
  }

  void nextSoundDevice() {
    const auto devices = soundDevices();
    if (devices.empty()) { hud_.log(say("no sound devices")); return; }
    std::size_t at = 0;
    for (std::size_t i = 0; i < devices.size(); ++i) {
      if (devices[i].second == soundName_) at = (i + 1) % devices.size();
    }
    useSoundDevice(devices[at].first, devices[at].second);
  }

  // ── Output ──

  void draw() {
#if DECKBOY_MINI_VIDEO_LAYER
    if (drawOnVideoLayer()) return;
#endif
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    if (!blackout_ && active_ >= 0) {
      int w = 0, h = 0;
      SDL_GetRenderOutputSize(renderer_, &w, &h);
      const auto drawStarted = std::chrono::steady_clock::now();
      engine_->render(SDL_Rect {0, 0, w, h});
      deckboy::libav::StageTimings& timing = deckboy::libav::stageTimings();
      timing.drawNs += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now() - drawStarted).count());
      timing.draws += 1;
      if (const DecodedFrame* f = engine_->currentFrame(); f && f->index != lastShownIndex_) {
        // A jump of more than a dozen is a seek or a loop, not a stutter.
        if (lastShownIndex_ != static_cast<std::uint64_t>(-1) && f->index > lastShownIndex_ &&
            f->index - lastShownIndex_ <= 12) {
          framesSkipped_ += f->index - lastShownIndex_ - 1;
        }
        lastShownIndex_ = f->index;
        ++framesShown_;
      }
    }
    drawOverPicture();
    // OUTSNAP (a test verb, as on the desk): this frame as it leaves.
    if (!snapPath_.empty()) {
      if (SDL_Surface* shot = SDL_RenderReadPixels(renderer_, nullptr)) {
        SDL_SaveBMP(shot, snapPath_.c_str());
        SDL_DestroySurface(shot);
      }
      snapPath_.clear();
    }
    // A Mac's Metal vsync does not hold this to the screen's refresh
    // (platform/mac_vblank.hpp); its vblank does. A no-op elsewhere.
    deckboy::platform::waitForWindowVblank(window_, 34);
    SDL_RenderPresent(renderer_);
    ++presents_;
  }

  // What Mini lays over the picture, in order.
  void drawOverPicture() {
    if (!blackout_) drawSubtitles();
    if (cues_.empty() && !blackout_) drawEmptyHint();
    if (overlay_ || followWanted_) drawOverlay();
    drawPairBadge();
    drawPairCard();
  }

  // Whether drawOverPicture() would draw anything now.
  bool drawsOverPicture() {
    if (cardUp_ || !badgeText_.empty() || overlay_ || followWanted_ || cues_.empty()) return true;
    return !blackout_ && subIndex_ >= 0 && active_ >= 0 && subIndex_ < static_cast<int>(subTracks_.size()) &&
           subTracks_[static_cast<std::size_t>(subIndex_)].second.entryAtTime(engine_->position()) != nullptr;
  }

#if DECKBOY_MINI_VIDEO_LAYER
  // ── The display's own video layer (engine/kms_layers.hpp) ──
  //
  // ON A RASPBERRY PI the frame goes to the display's primary layer as the
  // decoder made it and Mini's drawing to a layer above, the way Kodi plays:
  // the Pi 3's GPU took about three refreshes to draw a 1080p frame, so Mini
  // showed 20 fps of a 24 fps film; on the layers, 24.0 at ~21% CPU, and
  // 720p59.94 at 59.6 (TV Pi, 12-17). Only while the frame is drawn plain
  // (engine scanoutPlacement); a transition, a fade, blackout or anything not
  // from the decoder's own buffer is drawn as before, the layers handed back.
  // DECKBOY_VIDEO_LAYER=0 keeps them off.
  deckboy::engine::KmsLayers layers_;
  bool layersTried_ = false;
  bool layerUiOn_ = false;
  bool layerUiPending_ = false;      // drawn, not yet on screen
  Uint64 layerUiDrawnAt_ = 0;
  Uint64 layerCommitAt_ = 0;
  std::string layerUiKey_;           // what the drawing layer showed last
  std::uint64_t layerFrameIndex_ = static_cast<std::uint64_t>(-1);

  bool leaveVideoLayer() {
    if (layers_.shown()) layers_.hide();   // SDL's own picture back first
    layerUiOn_ = false;
    layerUiPending_ = false;
    layerUiKey_.clear();
    layerFrameIndex_ = static_cast<std::uint64_t>(-1);
    engine_->setScanoutDrmFrames(false);
    return false;
  }

  bool drawOnVideoLayer() {
    if (!zeroCopyRequested() || blackout_ || active_ < 0) return leaveVideoLayer();
    if (!layersTried_) {
      // SDL lights the screen at its first present; the layers are found on it.
      if (presents_ < 2) return false;
      layersTried_ = true;
      const char* env = std::getenv("DECKBOY_VIDEO_LAYER");
      std::string why = "DECKBOY_VIDEO_LAYER=0";
      const bool ok = !(env && env[0] == '0') && layers_.open(window_, renderer_, why);
      std::fprintf(stderr, "video layer: %s (%s)\n", ok ? "on" : "off", why.c_str());
    }
    if (!layers_.isOpen()) return false;
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(renderer_, &w, &h);
    SDL_Rect src {}, dst {};
    const DecodedFrame* f = engine_->currentFrame();
    if (!f || !engine_->scanoutPlacement(SDL_Rect {0, 0, w, h}, src, dst)) return leaveVideoLayer();
    engine_->setScanoutDrmFrames(true);
    const bool newFrame = f->index != layerFrameIndex_ || !layers_.shown();
    // MINI'S DRAWING, ONLY WHEN IT CHANGES. Redrawing it ten times a second
    // and committing each redraw on its own skipped 13 frames in 10 s of a
    // film with subtitles (TV Pi, 12-17): every extra commit waits for a
    // refresh. Now it is redrawn when what is on it changes -- a subtitle
    // line, a card or the panel opening -- or four times a second while the
    // panel, a card or the badge is up (they show times), and a redraw goes
    // to the screen with the next frame; alone only when none is coming.
    const bool over = drawsOverPicture();
    const Uint64 now = SDL_GetTicks();
    std::string key;
    if (over) {
      const auto* sub = (!blackout_ && subIndex_ >= 0 && subIndex_ < static_cast<int>(subTracks_.size()))
                          ? subTracks_[static_cast<std::size_t>(subIndex_)].second.entryAtTime(engine_->position())
                          : nullptr;
      key = std::to_string(reinterpret_cast<std::uintptr_t>(sub)) + "|" + (cardUp_ ? "c" : "") + (overlay_ ? "o" : "") +
            (followWanted_ ? "f" : "") + (cues_.empty() ? "e" : "") + "|" + badgeText_;
    }
    const bool live = cardUp_ || overlay_ || followWanted_ || !badgeText_.empty();
    if (over && (key != layerUiKey_ || !layerUiOn_ || (live && now - layerUiDrawnAt_ >= 250))) {
      layers_.beginUi();
      drawOverPicture();
      layers_.endUi();
      layerUiDrawnAt_ = now;
      layerUiKey_ = key;
      layerUiPending_ = true;
    }
    if (!over) layerUiKey_.clear();
    const bool uiDue = (layerUiPending_ && now - layerCommitAt_ >= 60) || over != layerUiOn_;
    if (!newFrame && !uiDue) {
      snapVideoLayer();
      SDL_Delay(2);   // nothing new: no commit, so nothing paces this loop
      return true;
    }
    deckboy::engine::KmsLayers::Colour colour;
    const SDL_Colorspace cs = frameColorspace(*f);
    colour.matrix = SDL_ISCOLORSPACE_MATRIX_BT601(cs) ? 601 : SDL_ISCOLORSPACE_MATRIX_BT2020_NCL(cs) ? 2020 : 709;
    colour.fullRange = SDL_ISCOLORSPACE_FULL_RANGE(cs);
    const auto started = std::chrono::steady_clock::now();
    const bool shown = layers_.present(newFrame ? static_cast<const AVDRMFrameDescriptor*>(f->gpuTexture) : nullptr,
                                       f->gpuFrameRef, f->width, f->height, src, dst, colour, over);
    if (!shown) {
      // The display refused: said once by the layers; drawn as before from now on.
      layers_.close();
      engine_->setScanoutDrmFrames(false);
      return false;
    }
    deckboy::libav::StageTimings& timing = deckboy::libav::stageTimings();
    timing.drawNs += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now() - started).count());
    timing.draws += 1;
    layerUiOn_ = over;
    layerUiPending_ = false;
    layerCommitAt_ = now;
    if (newFrame) {
      if (lastShownIndex_ != static_cast<std::uint64_t>(-1) && f->index > lastShownIndex_ &&
          f->index - lastShownIndex_ <= 12) {
        framesSkipped_ += f->index - lastShownIndex_ - 1;
      }
      if (f->index != lastShownIndex_) ++framesShown_;
      lastShownIndex_ = f->index;
      layerFrameIndex_ = f->index;
    }
    snapVideoLayer();
    return true;
  }

  // OUTSNAP while the layers are up: the same picture composed off screen,
  // through the renderer, so a check sees what the screen shows.
  void snapVideoLayer() {
    if (snapPath_.empty()) return;
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(renderer_, &w, &h);
    SDL_Texture* target = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    if (target) {
      engine_->setScanoutDrmFrames(false);   // imports the frame on display
      SDL_SetRenderTarget(renderer_, target);
      SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
      SDL_RenderClear(renderer_);
      engine_->render(SDL_Rect {0, 0, w, h});
      drawOverPicture();
      if (SDL_Surface* shot = SDL_RenderReadPixels(renderer_, nullptr)) {
        SDL_SaveBMP(shot, snapPath_.c_str());
        SDL_DestroySurface(shot);
      }
      SDL_SetRenderTarget(renderer_, nullptr);
      SDL_DestroyTexture(target);
      engine_->setScanoutDrmFrames(true);
    }
    snapPath_.clear();
  }
#endif

  void pumpEvents() {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT) gQuit = true;
      if (e.type == SDL_EVENT_DROP_FILE && e.drop.data) addInputsAndStart({fs::path(e.drop.data)}, "dropped");
      if (padEvent(e)) continue;
      if (e.type != SDL_EVENT_KEY_DOWN || e.key.repeat) continue;
      if (auto key = windowKey(e.key.key, e.key.mod)) onKey(*key, false);
    }
  }

  // ── Game controllers ──
  //
  // A gamepad or a flight stick drives Mini through the same handlers as the
  // keys, by one fixed map (Mini has no map to edit; the desk has):
  //   confirm (A, where the pad puts it) GO   |  the other face button STOP
  //   West  play/pause  |  North  take the picked cue
  //   D-pad up/down  pick (held, it repeats)  |  left/right  the cue before/after
  //   LB / RB  10 s back / on  |  Back held 1 s  BLACKOUT on/off
  // A stick that is not a gamepad: button 1 GO, button 2 STOP, the hat as the
  // D-pad.
  struct Pad {
    SDL_Gamepad* pad = nullptr;
    SDL_Joystick* joy = nullptr;
    std::string name;
    bool confirmIsEast = false;
  };
  std::map<SDL_JoystickID, Pad> pads_;
  SDL_JoystickID virtualPad_ = 0;
  // A held direction repeats: first at 0.4 s, then every 0.12 s.
  int padHeld_ = -1;          // Key::Up / Key::Down, or -1
  Uint64 padHeldNext_ = 0;
  Uint64 padBackDown_ = 0;    // when Back went down; 0 when up

  void padAdded(SDL_JoystickID id) {
    if (pads_.count(id)) return;
    Pad pad;
    if (SDL_IsGamepad(id)) {
      pad.pad = SDL_OpenGamepad(id);
      if (!pad.pad) return;
      const char* n = SDL_GetGamepadName(pad.pad);
      pad.name = n ? n : "gamepad";
      pad.confirmIsEast = SDL_GetGamepadButtonLabel(pad.pad, SDL_GAMEPAD_BUTTON_SOUTH) == SDL_GAMEPAD_BUTTON_LABEL_B;
    } else {
      pad.joy = SDL_OpenJoystick(id);
      if (!pad.joy) return;
      const char* n = SDL_GetJoystickName(pad.joy);
      pad.name = n ? n : "joystick";
    }
    hud_.log(say("controller connected: {1}", {pad.name}));
    pads_[id] = pad;
  }

  void padRemoved(SDL_JoystickID id) {
    auto it = pads_.find(id);
    if (it == pads_.end()) return;
    hud_.log(say("controller gone: {1}", {it->second.name}));
    if (it->second.pad) SDL_CloseGamepad(it->second.pad);
    if (it->second.joy) SDL_CloseJoystick(it->second.joy);
    pads_.erase(it);
    padHeld_ = -1;
    padBackDown_ = 0;
  }

  // A direction: down presses it (and starts its repeat), up lets go.
  void padDirection(mini::Key::Kind kind, bool down) {
    using mini::Key;
    if (!down) {
      if (padHeld_ == static_cast<int>(kind)) padHeld_ = -1;
      return;
    }
    onKey(Key {kind}, false);
    if (kind == Key::Up || kind == Key::Down) {
      padHeld_ = static_cast<int>(kind);
      padHeldNext_ = SDL_GetTicks() + 400;
    }
  }

  void padButton(const Pad& pad, int button, bool down) {
    using mini::Key;
    const int confirm = pad.confirmIsEast ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_SOUTH;
    const int cancel = pad.confirmIsEast ? SDL_GAMEPAD_BUTTON_SOUTH : SDL_GAMEPAD_BUTTON_EAST;
    switch (button) {
      case SDL_GAMEPAD_BUTTON_DPAD_UP: padDirection(Key::Up, down); return;
      case SDL_GAMEPAD_BUTTON_DPAD_DOWN: padDirection(Key::Down, down); return;
      case SDL_GAMEPAD_BUTTON_DPAD_LEFT: padDirection(Key::Left, down); return;
      case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: padDirection(Key::Right, down); return;
      case SDL_GAMEPAD_BUTTON_BACK: padBackDown_ = down ? std::max<Uint64>(SDL_GetTicks(), 1) : 0; return;
      default: break;
    }
    if (!down) return;
    if (button == confirm) onKey(Key {Key::Char, ' '}, false);
    else if (button == cancel) onKey(Key {Key::Char, 's'}, false);
    else if (button == SDL_GAMEPAD_BUTTON_WEST) {
      if (active_ >= 0 && !followLocked()) {
        if (engine_->state() == TransportState::Playing) engine_->pause();
        else engine_->play();
      }
    } else if (button == SDL_GAMEPAD_BUTTON_NORTH) onKey(Key {Key::Enter}, false);
    else if (button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) onKey(Key {Key::Char, '['}, false);
    else if (button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) onKey(Key {Key::Char, ']'}, false);
  }

  void padHat(Uint8 value) {
    using mini::Key;
    static Uint8 last = SDL_HAT_CENTERED;
    const std::pair<Uint8, Key::Kind> dirs[] = {
      {SDL_HAT_UP, Key::Up}, {SDL_HAT_DOWN, Key::Down}, {SDL_HAT_LEFT, Key::Left}, {SDL_HAT_RIGHT, Key::Right}};
    for (const auto& [bit, kind] : dirs) {
      const bool was = (last & bit) != 0, is = (value & bit) != 0;
      if (was != is) padDirection(kind, is);
    }
    last = value;
  }

  bool padEvent(const SDL_Event& e) {
    using mini::Key;
    switch (e.type) {
      case SDL_EVENT_GAMEPAD_ADDED: padAdded(e.gdevice.which); return true;
      case SDL_EVENT_JOYSTICK_ADDED:
        if (!SDL_IsGamepad(e.jdevice.which)) padAdded(e.jdevice.which);
        return true;
      case SDL_EVENT_GAMEPAD_REMOVED: case SDL_EVENT_JOYSTICK_REMOVED: padRemoved(e.jdevice.which); return true;
      case SDL_EVENT_GAMEPAD_BUTTON_DOWN: case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        auto it = pads_.find(e.gbutton.which);
        if (it != pads_.end() && it->second.pad) padButton(it->second, e.gbutton.button, e.gbutton.down);
        return true;
      }
      case SDL_EVENT_JOYSTICK_BUTTON_DOWN: {
        auto it = pads_.find(e.jbutton.which);
        if (it == pads_.end() || it->second.pad) return true;   // a gamepad's own events carry it
        if (e.jbutton.button == 0) onKey(Key {Key::Char, ' '}, false);
        else if (e.jbutton.button == 1) onKey(Key {Key::Char, 's'}, false);
        return true;
      }
      case SDL_EVENT_JOYSTICK_HAT_MOTION: {
        auto it = pads_.find(e.jhat.which);
        if (it != pads_.end() && !it->second.pad && e.jhat.hat == 0) padHat(e.jhat.value);
        return true;
      }
      default: return false;
    }
  }

  // Each frame: a held direction repeats; Back held one second is BLACKOUT.
  void servicePads() {
    const Uint64 now = SDL_GetTicks();
    if (padHeld_ >= 0 && now >= padHeldNext_) {
      onKey(mini::Key {static_cast<mini::Key::Kind>(padHeld_)}, false);
      padHeldNext_ = now + 120;
    }
    if (padBackDown_ && now - padBackDown_ >= 1000) {
      padBackDown_ = 0;
      onKey(mini::Key {mini::Key::Char, 'b'}, false);
    }
  }

  // PADS: what is connected. PADS VIRTUAL ... drives SDL's virtual controller,
  // so a check with no controller in the room presses the same buttons.
  std::string padsCommand(std::istringstream& in) {
    std::string sub;
    in >> sub;
    for (char& c : sub) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (sub.empty() || sub == "LIST") {
      std::string out = "OK PADS: " + std::to_string(pads_.size()) + " connected";
      for (const auto& [id, pad] : pads_) {
        (void) id;
        out += " | " + pad.name + (pad.pad ? (pad.confirmIsEast ? " (gamepad, A right)" : " (gamepad, A bottom)")
                                           : " (joystick)");
      }
      return out + "\n";
    }
    if (sub != "VIRTUAL") return "ERR PADS: LIST or VIRTUAL\n";
    std::string what;
    in >> what;
    for (char& c : what) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (what == "ADD") {
      if (virtualPad_) return "ERR PADS: one virtual controller at a time\n";
      std::string kind;
      in >> kind;
      const bool gamepad = kind == "GAMEPAD" || kind == "gamepad";
      SDL_VirtualJoystickDesc desc;
      SDL_INIT_INTERFACE(&desc);
      desc.type = gamepad ? SDL_JOYSTICK_TYPE_GAMEPAD : SDL_JOYSTICK_TYPE_FLIGHT_STICK;
      desc.nbuttons = gamepad ? SDL_GAMEPAD_BUTTON_COUNT : 12;
      desc.naxes = gamepad ? SDL_GAMEPAD_AXIS_COUNT : 4;
      desc.nhats = gamepad ? 0 : 1;
      if (gamepad) {
        desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1u;
        desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1u;
      }
      desc.name = gamepad ? "Deckboy test gamepad" : "Deckboy test stick";
      virtualPad_ = SDL_AttachVirtualJoystick(&desc);
      if (!virtualPad_) return std::string("ERR PADS: ") + SDL_GetError() + "\n";
      return "OK PADS\n";
    }
    SDL_Joystick* joy = virtualPad_ ? SDL_GetJoystickFromID(virtualPad_) : nullptr;
    if (!joy) {
      auto it = pads_.find(virtualPad_);
      if (it != pads_.end()) joy = it->second.joy ? it->second.joy : SDL_GetGamepadJoystick(it->second.pad);
    }
    if (what == "REMOVE") {
      if (!virtualPad_) return "ERR PADS: no virtual controller\n";
      SDL_DetachVirtualJoystick(virtualPad_);
      virtualPad_ = 0;
      return "OK PADS\n";
    }
    int index = 0, value = 0;
    if (!(in >> index >> value)) return "ERR PADS: VIRTUAL BUTTON|HAT <index> <value>\n";
    if (!joy) return "ERR PADS: no virtual controller\n";
    const bool done = what == "BUTTON" ? SDL_SetJoystickVirtualButton(joy, index, value != 0)
                      : what == "HAT"  ? SDL_SetJoystickVirtualHat(joy, index, static_cast<Uint8>(value))
                                       : false;
    return done ? "OK PADS\n" : "ERR PADS: VIRTUAL BUTTON|HAT <index> <value>\n";
  }

  // ── Keys ──
  //
  // ONE SET OF HANDLERS for the terminal and the output window. The terminal
  // is the whole workflow -- typing a cue number, the command line, adding
  // files -- because it is the one place Mini can always be reached from: a
  // second display, or an SSH session on a box with no keyboard of its own.

  static std::optional<mini::Key> windowKey(SDL_Keycode k, SDL_Keymod mod = SDL_KMOD_NONE) {
    using mini::Key;
    switch (k) {
      case SDLK_UP: return Key {Key::Up};
      case SDLK_DOWN: return Key {Key::Down};
      case SDLK_LEFT: return Key {Key::Left};
      case SDLK_RIGHT: return Key {Key::Right};
      case SDLK_RETURN: case SDLK_KP_ENTER: return Key {Key::Enter};
      case SDLK_ESCAPE: return Key {Key::Escape};
      case SDLK_BACKSPACE: return Key {Key::Backspace};
      case SDLK_TAB: return Key {Key::Char, 'h'};  // the output bar, as before
      case SDLK_SLASH: return Key {Key::Char, '?'};
      // A TV remote through HDMI-CEC (or an IR receiver) arrives as keys; its
      // MENU key shows the pairing code, the one thing a remote is needed for.
      case SDLK_MENU: return Key {Key::Char, 'i'};
      default: break;
    }
    // SDL reports the unshifted key. Shift+L (loop this cue) has to arrive as
    // L, or the window's Shift+L looped the whole list instead.
    if (k >= 'a' && k <= 'z' && (mod & SDL_KMOD_SHIFT)) return Key {Key::Char, static_cast<char>(k - 'a' + 'A')};
    if (k >= 32 && k < 127) return Key {Key::Char, static_cast<char>(k)};
    return std::nullopt;
  }

  // ── Jump to a cue by name (Winamp's J) ──
  //
  // Every word typed has to appear in the cue's name, in any order and any
  // case, so "intro 2" finds "02 Intro" and "Intro part 2" alike. The
  // list shows only what matches while typing; Enter takes the picked one.
  // BEST MATCH FIRST. A typed word that is a whole word of the name counts
  // most, the start of one less, and letters inside another word least -- so
  // "clip c" puts clip-c ahead of clip-a, whose "clip" also contains a c.
  // Equal scores keep the list's own order.
  std::vector<int> jumpMatches() const {
    auto lowered = [](std::string t) {
      for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      return t;
    };
    auto split = [](const std::string& t, bool onAnySeparator) {
      std::vector<std::string> out;
      std::string word;
      for (char c : t + " ") {
        const bool sep = onAnySeparator ? !std::isalnum(static_cast<unsigned char>(c)) : c == ' ';
        if (sep) { if (!word.empty()) out.push_back(word); word.clear(); }
        else word += c;
      }
      return out;
    };
    const std::vector<std::string> words = split(lowered(jumpText_), false);
    std::vector<std::pair<int, int>> scored;   // (score, cue)
    for (int i = 0; i < static_cast<int>(cues_.size()); ++i) {
      const std::string name = lowered(cues_[static_cast<std::size_t>(i)].name);
      const std::vector<std::string> tokens = split(name, true);
      int score = 0;
      bool all = true;
      for (const std::string& w : words) {
        int best = name.find(w) != std::string::npos ? 1 : 0;
        for (const std::string& t : tokens) {
          if (t == w) best = std::max(best, 3);
          else if (t.rfind(w, 0) == 0) best = std::max(best, 2);
        }
        if (best == 0) { all = false; break; }
        score += best;
      }
      if (all) scored.push_back({score, i});
    }
    std::stable_sort(scored.begin(), scored.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<int> out;
    for (const auto& sc : scored) out.push_back(sc.second);
    return out;
  }

  // ── The media browser (A) ──
  //
  // A folder listed in the panel where the cue list is: arrows pick, typing
  // narrows it (every word in the name), Enter opens a folder or adds a file
  // and stays, Left or Backspace with nothing typed goes up a folder, Tab
  // switches to the typed ADD line in this folder (paths, completion), Esc
  // closes. The listing is core/media_browser.hpp, the desk's own, so both
  // show a folder the same way.

  std::string browseStartFolder() const {
    std::error_code ec;
    if (!browseFolder_.empty() && fs::is_directory(browseFolder_, ec)) return browseFolder_;
    // Then where the picked cue's file is: browsing means "more of this".
    for (int i : {selected_, active_}) {
      if (!validIndex(i)) continue;
      const fs::path parent = fs::path(cues_[static_cast<std::size_t>(i)].path).parent_path();
      if (!parent.empty() && fs::is_directory(parent, ec)) return parent.string();
    }
    return fs::current_path(ec).string();
  }

  void openBrowse(const fs::path& folder) {
    deckboy::core::browse::Listing listing = deckboy::core::browse::list(
      folder, [](const fs::path& p) { return playable(p) || isPlaylistPath(p); });
    if (!listing.error.empty()) {
      hud_.log(say("cannot open {1}: {2}", {folder.string(), listing.error}));
      return;                       // and stay where it was, browsing or not
    }
    const std::string from = browseList_.folder.string();
    browseList_ = std::move(listing);
    browseFolder_ = browseList_.folder.string();
    browseText_.clear();
    // The first folder or file, not "up"; coming back up, the folder just left.
    browsePick_ = browseList_.entries.size() > 1 &&
                  browseList_.entries[0].kind == deckboy::core::browse::Entry::Kind::Up ? 1 : 0;
    for (std::size_t i = 0; i < browseList_.entries.size(); ++i) {
      if (!from.empty() && browseList_.entries[i].kind != deckboy::core::browse::Entry::Kind::Up &&
          browseList_.entries[i].path.string() == from) {
        browsePick_ = static_cast<int>(i);
      }
    }
    browse_ = true;
    help_ = false;
    if (browseList_.error.empty() && browseList_.folders() == 0 && browseList_.files() == 0) {
      hud_.log(say("nothing playable in {1}", {browseFolder_}));
    } else if (!hud_.fancy()) {
      hud_.log(browseFolder_);   // a plain log has no panel: the folder, then each pick
    }
  }

  std::vector<int> browseMatches() const { return deckboy::core::browse::matches(browseList_, browseText_); }

  void browseKey(const mini::Key& key) {
    using mini::Key;
    using Kind = deckboy::core::browse::Entry::Kind;
    const std::vector<int> found = browseMatches();
    const int count = static_cast<int>(found.size());
    const deckboy::core::browse::Entry* picked =
      count > 0 ? &browseList_.entries[static_cast<std::size_t>(found[static_cast<std::size_t>(std::clamp(browsePick_, 0, count - 1))])]
                : nullptr;
    auto up = [&]() {
      const fs::path parent = browseList_.folder.parent_path();
      if (!parent.empty() && parent != browseList_.folder) openBrowse(parent);
    };
    auto announce = [&]() {
      if (hud_.fancy()) return;
      const std::vector<int> now = browseMatches();
      if (now.empty()) { hud_.log(say("nothing matches {1}", {"\"" + browseText_ + "\""})); return; }
      const auto& e = browseList_.entries[static_cast<std::size_t>(now[static_cast<std::size_t>(std::clamp(browsePick_, 0, static_cast<int>(now.size()) - 1))])];
      hud_.log(std::string(e.kind == Kind::Up ? ".. " : "") + e.name + (e.kind == Kind::Folder ? "/" : ""));
    };
    switch (key.kind) {
      case Key::Escape:
        if (!browseText_.empty()) { browseText_.clear(); browsePick_ = 0; return; }
        browse_ = false;
        return;
      case Key::Up: browsePick_ = std::max(0, browsePick_ - 1); announce(); return;
      case Key::Down: browsePick_ = std::min(std::max(0, count - 1), browsePick_ + 1); announce(); return;
      case Key::Left: up(); return;
      case Key::Right:
        if (picked && picked->kind != Kind::File) openBrowse(picked->path);
        return;
      case Key::Backspace:
        if (!browseText_.empty()) { browseText_.pop_back(); browsePick_ = 0; }
        else up();
        return;
      case Key::DeleteWord:
        while (!browseText_.empty() && browseText_.back() == ' ') browseText_.pop_back();
        while (!browseText_.empty() && browseText_.back() != ' ') browseText_.pop_back();
        browsePick_ = 0;
        return;
      case Key::Tab: {
        // The typed line, for a path the list cannot reach (another drive, a
        // share): ADD in this folder, with Tab completing as before.
        browse_ = false;
        std::string here = browseList_.folder.string();
        if (!here.empty() && here.back() != '/' && here.back() != '\\') here += static_cast<char>(fs::path::preferred_separator);
        openCommand("ADD " + here);
        return;
      }
      case Key::Enter:
        if (!picked) {
          hud_.log(say("nothing matches {1}", {"\"" + browseText_ + "\""}));
          return;
        }
        if (picked->kind != Kind::File) {
          openBrowse(picked->path);
          return;
        }
        // Added, and the browser stays, so six clips are six Enters.
        addInputsAndStart({picked->path}, "added");
        browsePick_ = std::min(std::max(0, count - 1), browsePick_ + 1);
        return;
      case Key::Char:
        if (key.ch >= 32 && key.ch < 127) {
          browseText_ += key.ch;
          browsePick_ = 0;
          // Past "up": the first real match is what Enter takes.
          const std::vector<int> now = browseMatches();
          if (now.size() > 1 && browseList_.entries[static_cast<std::size_t>(now[0])].kind == Kind::Up) browsePick_ = 1;
          announce();
        }
        return;
      default: return;
    }
  }

  void openJump() {
    jump_ = true;
    jumpText_.clear();
    jumpPick_ = 0;
    help_ = false;
  }

  void jumpKey(const mini::Key& key) {
    using mini::Key;
    const std::vector<int> matches = jumpMatches();
    switch (key.kind) {
      case Key::Escape: jump_ = false; return;
      case Key::Enter:
        jump_ = false;
        if (!matches.empty()) {
          const int i = matches[static_cast<std::size_t>(std::clamp(jumpPick_, 0, static_cast<int>(matches.size()) - 1))];
          selected_ = i;
          take(i);
        } else {
          hud_.log(say("no cue matches \"{1}\"", {jumpText_}));
        }
        return;
      case Key::Up: jumpPick_ = std::max(0, jumpPick_ - 1); return;
      case Key::Down: jumpPick_ = std::min(static_cast<int>(matches.size()) - 1, jumpPick_ + 1); return;
      case Key::Backspace: if (!jumpText_.empty()) jumpText_.pop_back(); jumpPick_ = 0; return;
      case Key::Char:
        if (key.ch >= 32 && key.ch < 127) { jumpText_ += key.ch; jumpPick_ = 0; }
        return;
      default: return;
    }
  }

  void onKey(const mini::Key& key, bool fromTerminal) {
    using mini::Key;
    if (command_) { commandKey(key); return; }
    if (jump_) { jumpKey(key); return; }
    if (browse_) { browseKey(key); return; }
    const bool quitWasPending = quitPending();
    quitArmedAt_ = {};
    const bool removeWasPending = removePending() && key.kind == Key::Char &&
                                  std::tolower(static_cast<unsigned char>(key.ch)) == 'x';
    removeArmedAt_ = {};
    if (key.kind == Key::Char && key.ch >= '0' && key.ch <= '9') {
      if (number_.size() < 5) number_ += key.ch;
      return;
    }
    switch (key.kind) {
      case Key::Enter:
        if (!number_.empty()) {
          const int n = std::atoi(number_.c_str());
          number_.clear();
          if (validIndex(n - 1)) take(n - 1);
          else hud_.log(say("no cue {1} ({2} cues)", {std::to_string(n), std::to_string(cues_.size())}));
        } else {
          take(selected_);
        }
        return;
      case Key::Escape:
        number_.clear(); help_ = false; helpPage_ = 0;
        if (cardUp_) closeCard("closed");
        return;
      case Key::Backspace: if (!number_.empty()) number_.pop_back(); return;
      case Key::Up: selected_ = std::max(0, selected_ - 1); return;
      case Key::Down: selected_ = std::min(static_cast<int>(cues_.size()) - 1, selected_ + 1); return;
      // From where the show IS: the live cue, or after a stop the cue that was
      // picked. At either end it says so -- it used to re-take the last cue,
      // restarting what was on air.
      case Key::Right: case Key::Left: {
        const int from = active_ >= 0 ? active_ : selected_;
        const int to = from + (key.kind == Key::Right ? 1 : -1);
        if (validIndex(to)) take(to);
        else hud_.log(say(key.kind == Key::Right ? "already the last cue" : "already the first cue"));
        return;
      }
      case Key::Tab: overlay_ = !overlay_; return;
      case Key::Char: break;
    }
    number_.clear();
    // KEYS THAT NEED TYPING say so in the output window instead of doing
    // nothing: rename, still time, save, open and the command line all open
    // a prompt, and the prompt lives in the terminal.
    // Shift+W watches a folder; w saves. Before the prompt guard below, so the
    // output window can turn a folder it already knows on and off.
    if (key.ch == 'W') {
      if (!watchDir_.empty()) setWatch(watch_.watching() ? std::string() : watchDir_);
      else if (fromTerminal) openCommand("WATCH ");
      else hud_.log(say("no folder to watch yet: Shift+W in the terminal, or --watch"));
      return;
    }
    if (!fromTerminal && key.ch != 0 && std::strchr("rtwoa:/", std::tolower(static_cast<unsigned char>(key.ch)))) {
      hud_.log(say("that key opens a prompt: use the terminal Mini runs in"));
      return;
    }
    // Shift+I turns phone control on and off, and Mini remembers it. I pairs.
    if (key.ch == 'I') {
      setPhone(phoneListen_ == kInvalidSocket);
      return;
    }
    if (key.ch == 'i') {
      if (cardUp_) closeCard("closed");
      else showCardOnRequest("key");
      return;
    }
    // CASE MATTERS FOR ONE KEY: Shift+L loops the selected cue, l the list.
    if (key.ch == 'L') {
      if (validIndex(selected_)) setCueLoop(selected_, !cues_[static_cast<std::size_t>(selected_)].loop);
      return;
    }
    switch (std::tolower(static_cast<unsigned char>(key.ch))) {
      // -- editing the list (the terminal: it needs typing) --
      case '<':
        if (moveCue(selected_, selected_ - 1)) hud_.log(say("moved up to {1}", {std::to_string(selected_ + 1)}));
        break;
      case '>':
        if (moveCue(selected_, selected_ + 1)) hud_.log(say("moved down to {1}", {std::to_string(selected_ + 1)}));
        break;
      // -- what mpv does --
      case ',': frameStep(-1); break;   // a frame back, paused (mpv's ,)
      case '.': frameStep(1); break;    // a frame on, paused (mpv's .)
      case '{': seekBy(-1.0); break;    // a second back
      case '}': seekBy(1.0); break;     // a second on
      case '(': setSpeed(speed_ / 1.1); break;
      case ')': setSpeed(speed_ * 1.1); break;
      case 'm': setMuted(!muted_); break;
      case 'k': abStep(); break;
      case 'j': cycleSubtitles(); break;
      case '#': cycleAudioTrack(); break;
      case 'x':
        // TWICE, like Q: one stray X must not take a cue out of the show.
        if (removeWasPending && removeArmedIndex_ == selected_) removeCue(selected_);
        else if (validIndex(selected_)) {
          removeArmedAt_ = std::chrono::steady_clock::now();
          removeArmedIndex_ = selected_;
        }
        break;
      case 'r':
        if (fromTerminal && validIndex(selected_))
          openCommand("RENAME " + std::to_string(selected_ + 1) + " " + cues_[static_cast<std::size_t>(selected_)].name);
        break;
      case 't':
        if (fromTerminal && validIndex(selected_)) {
          char still[32];
          std::snprintf(still, sizeof(still), "%g", cues_[static_cast<std::size_t>(selected_)].stillDurationSeconds);
          openCommand("STILL " + std::to_string(selected_ + 1) + " " + still);
        }
        break;
      case 'w':
        if (fromTerminal) openCommand("SAVE " + defaultSavePath().string());
        break;
      case 'o':
        if (fromTerminal) openCommand("OPEN ");
        break;
      // -- output and sound --
      case 'd': {
        const int count = static_cast<int>(displayList().size());
        if (count > 0) moveToDisplay(opt_.display % count + 1);
        break;
      }
      case 'v': setOutputOn(!outputOn_); break;
      case 'p': nextSoundDevice(); break;
      case ' ': go(); break;
      case 's': stop(); hud_.log(say("stop")); break;
      case 'b': blackout_ = !blackout_; hud_.log(say(blackout_ ? "blackout on" : "blackout off")); break;
      case 'l': opt_.loop = !opt_.loop; hud_.log(say(opt_.loop ? "loop on" : "loop off")); break;
      case 'f': setFullscreen(!fullscreen_); break;
      case 'h': overlay_ = !overlay_; hud_.log(say(overlay_ ? "status bar on the output" : "status bar off")); break;
      case '+': case '=': setVolume(opt_.volume + 10); break;
      case '-': case '_': setVolume(opt_.volume - 10); break;
      case ']': seekBy(10.0); break;
      case '[': seekBy(-10.0); break;
      case '?':
        // Pages: show, editing, output, playing, running order -- then closed.
        if (!help_) { help_ = true; helpPage_ = 0; }
        else if (helpPage_ < 4) ++helpPage_;
        else { help_ = false; helpPage_ = 0; }
        break;
      case ':': if (fromTerminal) openCommand(""); break;
      // -- the running order, after Winamp's habits --
      case '/': if (fromTerminal) openJump(); break;          // Winamp's J: find a cue by name
      case 'n': toggleQueued(selected_); break;               // Winamp's Q: this one next
      case 'e': setEndAfter(!endAfter_); break;               // stop when this cue ends
      case 'c':                                               // the clock: time left / time gone
        showRemaining_ = !showRemaining_;
        hud_.log(say(showRemaining_ ? "clock shows the time left" : "clock shows the time gone"));
        break;
      case 'z': setShuffle(!shuffle_); break;
      case 'g': cycleGlide(); break;                          // crossfade between cues
      case 'a': if (fromTerminal) openBrowse(browseStartFolder()); else hud_.log(say("A works in the terminal; drop files here instead")); break;
      case 'q':
        // TWICE, because the output is live: one stray Q in the middle of a
        // show would take the picture off the wall.
        if (quitWasPending) gQuit = true;
        else { quitArmedAt_ = std::chrono::steady_clock::now(); hud_.log(say("press Q again to quit")); }
        break;
      default: break;
    }
  }

  bool removePending() const {
    return removeArmedAt_ != std::chrono::steady_clock::time_point {} &&
           std::chrono::steady_clock::now() - removeArmedAt_ < std::chrono::seconds(3);
  }

  bool quitPending() const {
    return quitArmedAt_ != std::chrono::steady_clock::time_point {} &&
           std::chrono::steady_clock::now() - quitArmedAt_ < std::chrono::seconds(3);
  }

  void setVolume(int v) {
    opt_.volume = std::clamp(v, 0, 100);
    applyVolume();
    hud_.log(say("volume {1}", {std::to_string(opt_.volume)}));
  }

  void seekBy(double seconds) {
    if (active_ < 0) return;
    engine_->seek(std::max(0.0, engine_->position() + seconds));
    hud_.log(say("seek {1}s", {(seconds > 0 ? "+" : "") + std::to_string(static_cast<int>(seconds))}));
  }

  // ── The command line: any remote command, typed ──

  void openCommand(const std::string& start) {
    command_ = true;
    commandText_ = start;
    historyAt_ = static_cast<int>(history_.size());
    if (!hud_.fancy()) hud_.log(say("command: type it, Enter runs, Esc cancels"));
  }

  void commandKey(const mini::Key& key) {
    using mini::Key;
    switch (key.kind) {
      case Key::Escape: command_ = false; commandText_.clear(); return;
      case Key::Backspace: if (!commandText_.empty()) commandText_.pop_back(); return;
      case Key::Tab: completePath(); return;
      case Key::DeleteWord: {
        // Ctrl+W, as in every shell: renaming no longer means backspacing the
        // old name a letter at a time.
        while (!commandText_.empty() && commandText_.back() == ' ') commandText_.pop_back();
        while (!commandText_.empty() && commandText_.back() != ' ') commandText_.pop_back();
        return;
      }
      case Key::Up:
        if (historyAt_ > 0) commandText_ = history_[static_cast<std::size_t>(--historyAt_)];
        return;
      case Key::Down:
        if (historyAt_ + 1 < static_cast<int>(history_.size())) commandText_ = history_[static_cast<std::size_t>(++historyAt_)];
        else { historyAt_ = static_cast<int>(history_.size()); commandText_.clear(); }
        return;
      case Key::Enter: {
        const std::string line = commandText_;
        command_ = false;
        commandText_.clear();
        if (line.find_first_not_of(' ') == std::string::npos) return;
        if (history_.empty() || history_.back() != line) history_.push_back(line);
        std::string reply = handle(line, false);
        // STATUS answers with the whole report; the panel already shows it.
        if (reply.rfind("DECKBOY", 0) == 0) reply = "OK STATUS (see the panel)";
        while (!reply.empty() && (reply.back() == '\n' || reply.back() == '\r')) reply.pop_back();
        hud_.log("> " + line + "   " + reply.substr(0, reply.find('\n')));
        return;
      }
      case Key::Char: commandText_ += key.ch; return;
      default: return;
    }
  }

  // Tab after ADD: complete the file or folder name from what is on disk. One
  // match is filled in; several are filled to what they share, and listed.
  void completePath() {
    const std::string upperText = upper(commandText_);
    std::size_t verbLen = 0;
    for (const char* v : {"ADD ", "OPEN ", "SAVE ", "WATCH "}) {
      if (upperText.rfind(v, 0) == 0) verbLen = std::strlen(v);
    }
    if (verbLen == 0) return;
    std::string typed = commandText_.substr(verbLen);
    if (!typed.empty() && typed.front() == '"') typed.erase(0, 1);
    const fs::path partial(typed.empty() ? std::string(".") + static_cast<char>(fs::path::preferred_separator) : typed);
    const bool endsInSeparator = !typed.empty() && (typed.back() == '/' || typed.back() == '\\');
    const fs::path dir = endsInSeparator ? partial : (partial.has_parent_path() ? partial.parent_path() : fs::path("."));
    const std::string prefix = endsInSeparator ? std::string() : partial.filename().string();
    auto lower = [](std::string t) {
      for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      return t;
    };
    std::vector<std::string> matches;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
      std::string name = entry.path().filename().string();
      if (lower(name).rfind(lower(prefix), 0) != 0) continue;
      if (entry.is_directory(ec)) name += static_cast<char>(fs::path::preferred_separator);
      matches.push_back(name);
    }
    if (matches.empty()) { hud_.log(typed.empty() ? say("nothing matches here") : say("nothing matches {1}", {typed})); return; }
    std::sort(matches.begin(), matches.end());
    std::string common = matches.front();
    for (const std::string& m : matches) {
      std::size_t n = 0;
      while (n < common.size() && n < m.size() && std::tolower(static_cast<unsigned char>(common[n])) ==
                                                     std::tolower(static_cast<unsigned char>(m[n]))) ++n;
      common.resize(n);
    }
    const std::string base = (endsInSeparator || partial.has_parent_path()) ? (dir / "").string() : std::string();
    commandText_ = commandText_.substr(0, verbLen) + base + common;
    if (matches.size() > 1) {
      std::string list;
      for (std::size_t i = 0; i < matches.size() && i < 4; ++i) list += (i ? "  " : "") + matches[i];
      if (matches.size() > 4) list += "  +" + std::to_string(matches.size() - 4) + " more";
      hud_.log(list);
    }
  }

  // ── Phone control ──
  //
  // A phone on the same network opens Mini's page (mini/mini_phone_page.hpp)
  // and drives it with big buttons: play and pause, previous and next, stop,
  // volume, blackout, and the cue list to tap. It PAIRS from a code on the
  // output, because a Pi with only a TV for a screen has no other: the
  // PAIRING CARD shows a QR code, a 6-character code and the address. The
  // rules for the code and the keys are in mini/mini_phone.hpp.
  //
  // OFF UNTIL ASKED: Shift+I, --phone (see startPhone).
  //
  // THE CARD NEVER COVERS A SHOW. It opens at start only if --pair-card asks
  // (before the first cue plays), and otherwise only when nothing
  // is playing: I (or a TV remote's MENU key), PAIR SHOW on the remote port,
  // or "pair another phone" on a paired phone. It closes after its time, when
  // a phone pairs, on I or Esc, or the moment something plays. A phone that
  // pairs gets a corner badge for 10 s instead.
  //
  // ONE LISTENER ON EVERY ADDRESS, private peers only. The desk binds to its
  // LAN address and moves when that changes; a Pi often starts before its
  // network does, so Mini listens on all of them and refuses anyone outside
  // a private LAN, this machine or Tailscale, and checks each request's Host
  // against the address it arrived on (mini_phone.hpp, sameOrigin). Served
  // on Mini's own loop, like the remote port: requests are a few hundred
  // bytes, and the page is about 15 KB.

  struct PhoneClient {
    SocketHandle socket = kInvalidSocket;
    std::string buffer;
    std::uint32_t peer = 0;           // host byte order
    std::string local;                // the address it connected to
    std::chrono::steady_clock::time_point since {};
  };

  static constexpr int kStartCardSeconds = 30;
  static constexpr int kAskedCardSeconds = 60;

  // OFF UNTIL ASKED. Shift+I (or I, PHONES ON, PAIR SHOW) turns it on and
  // Mini remembers that in mini-phone-control.txt; --phone turns it on for
  // a run, --no-phone keeps it off for a run, and --pair-card first or
  // always asks for it too.
  void startPhone() {
    pairing_ = mini::phone::Pairing(deckboy::core::Paths::stateDir() / "mini-paired-phones.txt");
    checkForgetFiles();
    char host[256] {};
    std::string name = gethostname(host, static_cast<int>(sizeof(host) - 1)) == 0 ? std::string(host) : std::string();
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (!name.empty() && name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == std::string::npos) {
      ownLocalName_ = name + ".local";
    }
    if (opt_.phone == "off") return;
    if (opt_.phone == "on" || opt_.pairCard != "never" || rememberedPhone()) openPhone();
  }

  fs::path phoneSettingFile() const { return deckboy::core::Paths::stateDir() / "mini-phone-control.txt"; }

  bool rememberedPhone() const {
    std::ifstream in(phoneSettingFile());
    std::string word;
    in >> word;
    return word == "on";
  }

  void rememberPhone(bool on) {
    std::error_code ec;
    fs::create_directories(deckboy::core::Paths::stateDir(), ec);
    std::ofstream out(phoneSettingFile(), std::ios::trunc);
    out << (on ? "on" : "off") << "\n";
  }

  bool openPhone() {
    if (phoneListen_ != kInvalidSocket) return true;
    phoneListen_ = createBoundSocket(SOCK_STREAM, opt_.phonePort, true, false);
    if (phoneListen_ == kInvalidSocket) {
      std::cerr << "deckboy-mini: port " << opt_.phonePort
                << " is taken (is the desk's phone control on?). Phone control is off; use --phone-port to pick another.\n";
      hud_.log("phone control: port " + std::to_string(opt_.phonePort) + " is taken; --phone-port picks another");
      return false;
    }
    refreshLanAddress(true);
    hud_.log("phone control on: " + (phoneUrl().empty() ? std::string("waiting for a network, port ") + std::to_string(opt_.phonePort)
                                                          : phoneUrl()) +
             "  (" + std::to_string(pairing_.count()) + (pairing_.count() == 1 ? " phone paired)" : " phones paired)"));
    return true;
  }

  // The show carries on: only the listener, its phones and the card go.
  void closePhone() {
    if (phoneListen_ == kInvalidSocket) return;
    closeCard("closed: phone control is off");
    for (PhoneClient& c : phoneClients_) closeSocket(c.socket);
    phoneClients_.clear();
    closeSocket(phoneListen_);
    phoneListen_ = kInvalidSocket;
    hud_.log("phone control off  (paired phones are kept; Shift+I turns it on)");
  }

  // Shift+I, I, PHONES ON|OFF|TOGGLE and PAIR SHOW. Empty when done,
  // otherwise why not.
  std::string setPhone(bool on) {
    if (opt_.phone == "off") {
      const std::string why = "phone control is off for this run (--no-phone)";
      hud_.log(why);
      return why;
    }
    rememberPhone(on);
    if (!on) { closePhone(); return {}; }
    return openPhone() ? std::string() : "port " + std::to_string(opt_.phonePort) + " is taken";
  }

  // A file named deckboy-forget-phones forgets every paired phone at start:
  // on the SD card's boot partition (which any computer can open), or in
  // Mini's own state folder. See mini_phone.hpp, forgetFileStamp.
  void checkForgetFiles() {
    std::vector<fs::path> places;
#if defined(__linux__)
    places.emplace_back("/boot/firmware/deckboy-forget-phones");
    places.emplace_back("/boot/deckboy-forget-phones");
#endif
    places.push_back(deckboy::core::Paths::stateDir() / "deckboy-forget-phones");
    const fs::path seenFile = deckboy::core::Paths::stateDir() / "mini-forget-phones-seen";
    // One line per place: a file Mini may not delete (the boot partition is
    // root's) is remembered by its stamp, so it forgets once, not every start.
    std::vector<std::string> seen;
    {
      std::ifstream in(seenFile);
      for (std::string line; std::getline(in, line);) if (!line.empty()) seen.push_back(line);
    }
    bool forgot = false;
    std::vector<std::string> keep;
    for (const fs::path& file : places) {
      const std::string stamp = mini::phone::forgetFileStamp(file);
      if (stamp.empty()) continue;
      const std::string marked = file.string() + "|" + stamp;
      if (std::find(seen.begin(), seen.end(), marked) != seen.end()) { keep.push_back(marked); continue; }
      std::error_code ec;
      if (!fs::remove(file, ec)) keep.push_back(marked);
      if (forgot) continue;
      forgot = true;
      const int n = pairing_.forgetAll();
      hud_.log("found " + file.string() + ": forgot " + std::to_string(n) + (n == 1 ? " paired phone" : " paired phones"));
    }
    if (keep != seen) {
      std::ofstream out(seenFile, std::ios::trunc);
      for (const std::string& line : keep) out << line << '\n';
    }
  }

  void refreshLanAddress(bool now = false) {
    const Uint64 t = SDL_GetTicks();
    if (!now && t - lanCheckedMs_ < 3000) return;
    lanCheckedMs_ = t;
    lanAddress_ = privateLanIPv4Address();
  }

  std::string phoneUrl() const {
    if (lanAddress_.empty()) return {};
    return "http://" + lanAddress_ + ":" + std::to_string(opt_.phonePort) + "/";
  }

  bool somethingPlaying() const { return active_ >= 0 && engine_->state() == TransportState::Playing; }

  bool wantsBootCard() const {
    if (phoneListen_ == kInvalidSocket || !opt_.follow.empty() || opt_.pairCard == "never") return false;
    // "first" is for the box with only a TV: fullscreen, nothing paired yet.
    // In a window there is a keyboard and a screen (and I shows the card).
    return opt_.pairCard == "always" || (pairing_.count() == 0 && !opt_.windowed);
  }

  void openCard(int seconds, bool boot) {
    pairing_.open();
    cardUp_ = true;
    cardBoot_ = boot;
    cardUntil_ = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    refreshLanAddress(true);
    hud_.log("pairing code on the output for " + std::to_string(seconds) + " s" +
             (phoneUrl().empty() ? std::string("  (no network yet)") : "  at " + phoneUrl()));
  }

  void closeCard(const std::string& why) {
    if (!cardUp_) return;
    pairing_.close();
    cardUp_ = false;
    if (!why.empty() && why != "paired") hud_.log("pairing code " + why);
    // The start card held the first cue: it plays now, as it would have.
    if (cardBoot_) {
      cardBoot_ = false;
      if (!opt_.paused && active_ >= 0 && !somethingPlaying()) engine_->play();
    }
  }

  // I, PAIR SHOW, or a paired phone's "pair another phone". Empty when the
  // card went up; otherwise why not.
  std::string showCardOnRequest(const std::string& from) {
    // Asking to pair is asking for phone control: it turns on first.
    if (phoneListen_ == kInvalidSocket) {
      const std::string why = setPhone(true);
      if (!why.empty()) return why;
    }
    if (somethingPlaying()) {
      const std::string why = "the pairing code shows only when nothing is playing: pause or stop first";
      hud_.log(why);
      return why;
    }
    openCard(kAskedCardSeconds, false);
    if (from != "key") hud_.log("(asked by " + from + ")");
    return {};
  }

  void serviceCard() {
    if (badgeUntil_ != std::chrono::steady_clock::time_point {} && std::chrono::steady_clock::now() >= badgeUntil_) {
      badgeUntil_ = {};
      badgeText_.clear();
    }
    if (!cardUp_) return;
    refreshLanAddress();
    if (std::chrono::steady_clock::now() >= cardUntil_) closeCard("timed out");
    else if (somethingPlaying()) closeCard("closed: the show is playing");
  }

  // PAIR [SHOW|HIDE|STATUS] and PHONES [LIST|FORGET id|FORGET ALL], on the
  // remote port. STATUS gives the code itself, as the output does: the remote
  // port is this machine's alone unless --remote, which already lets the
  // network do anything a phone can.
  std::string phoneVerb(const std::string& verb, const std::vector<std::string>& parts) {
    const std::string arg = parts.size() > 1 ? upper(parts[1]) : std::string();
    if (verb == "PAIR") {
      if (arg.empty() || arg == "SHOW") {
        const std::string why = showCardOnRequest("the remote port");
        return why.empty() ? "OK PAIR\n" : "ERR PAIR: " + why + "\n";
      }
      if (arg == "HIDE") { closeCard("closed"); return "OK PAIR\n"; }
      if (arg == "STATUS") {
        return "OK PAIR: phone=" + std::string(phoneListen_ != kInvalidSocket ? "on" : "off") +
               " port=" + std::to_string(opt_.phonePort) + " card=" + (cardUp_ ? "up" : "down") +
               " code=" + (cardUp_ ? pairing_.code() : std::string("-")) +
               " url=" + (phoneUrl().empty() ? std::string("-") : phoneUrl()) +
               " phones=" + std::to_string(pairing_.count()) + "\n";
      }
      return "ERR PAIR: SHOW, HIDE or STATUS\n";
    }
    if (arg == "ON" || arg == "OFF" || arg == "TOGGLE") {
      const std::string why = setPhone(arg == "ON" || (arg == "TOGGLE" && phoneListen_ == kInvalidSocket));
      return why.empty() ? "OK PHONES\n" : "ERR PHONES: " + why + "\n";
    }
    if (arg.empty() || arg == "LIST") {
      std::string out = "OK PHONES: " + std::to_string(pairing_.count());
      for (const auto& p : pairing_.phones()) out += " " + p.id + "=\"" + p.name + "\"";
      return out + "\n";
    }
    if (arg == "FORGET" && parts.size() == 3) {
      if (upper(parts[2]) == "ALL") {
        const int n = pairing_.forgetAll();
        hud_.log("forgot " + std::to_string(n) + (n == 1 ? " paired phone" : " paired phones"));
        return "OK PHONES\n";
      }
      const mini::phone::Phone* p = pairing_.findById(lower(parts[2]));
      if (!p) return "ERR PHONES: no paired phone " + parts[2] + " (PHONES LIST shows them)\n";
      const std::string name = p->name;
      pairing_.forget(lower(parts[2]));
      hud_.log("forgot " + name);
      return "OK PHONES\n";
    }
    return "ERR PHONES: LIST, ON, OFF, TOGGLE, FORGET <id> or FORGET ALL\n";
  }

  static void setSendTimeout(SocketHandle s, int ms) {
#ifdef _WIN32
    DWORD t = static_cast<DWORD>(ms);
    setsockopt(static_cast<SOCKET>(s), SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&t), sizeof(t));
#else
    timeval t {ms / 1000, (ms % 1000) * 1000};
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof(t));
#endif
  }

  static void sendAll(SocketHandle s, const std::string& bytes) {
    std::size_t at = 0;
    while (at < bytes.size()) {
      const int n = static_cast<int>(send(s, bytes.data() + at, static_cast<int>(bytes.size() - at), kSocketSendFlags));
      if (n <= 0) return;
      at += static_cast<std::size_t>(n);
    }
  }

  void pollPhone() {
    if (phoneListen_ == kInvalidSocket) return;
    fd_set readable;
    FD_ZERO(&readable);
    SocketHandle maxFd = phoneListen_;
    watchFd(phoneListen_, &readable, maxFd);
    for (PhoneClient& c : phoneClients_) watchFd(c.socket, &readable, maxFd);
    timeval none {0, 0};
    const int ready = select(selectNfds(maxFd), &readable, nullptr, nullptr, &none);
    const auto now = std::chrono::steady_clock::now();
    if (ready > 0 && readyFd(phoneListen_, &readable)) {
      sockaddr_in from {};
      socklen_t len = sizeof(from);
      SocketHandle s = static_cast<SocketHandle>(accept(phoneListen_, reinterpret_cast<sockaddr*>(&from), &len));
      if (s != kInvalidSocket) {
        setCloseOnExec(s);
        setSendTimeout(s, 1000);
        sockaddr_in local {};
        socklen_t localLen = sizeof(local);
        const std::uint32_t peer = ntohl(from.sin_addr.s_addr);
        if (phoneClients_.size() >= 16 || getsockname(s, reinterpret_cast<sockaddr*>(&local), &localLen) != 0) {
          closeSocket(s);
        } else if (!mini::phone::privatePeer(peer)) {
          mini::phone::Response r {403, "text/plain; charset=utf-8", "ERR phone: private LAN or Tailscale only\n"};
          sendAll(s, mini::phone::httpBytes(r));
          closeSocket(s);
        } else {
          phoneClients_.push_back({s, {}, peer, socketAddressToString(local), now});
        }
      }
    }
    for (std::size_t i = 0; i < phoneClients_.size();) {
      PhoneClient& c = phoneClients_[i];
      bool done = false;
      if (ready > 0 && readyFd(c.socket, &readable)) {
        char buf[4096];
        const int n = static_cast<int>(recv(c.socket, buf, sizeof(buf), 0));
        if (n <= 0) {
          done = true;
        } else {
          c.buffer.append(buf, static_cast<std::size_t>(n));
          mini::phone::Request request;
          std::string why;
          const mini::phone::Parse parsed = mini::phone::parseRequest(c.buffer, request, why);
          if (parsed != mini::phone::Parse::NeedMore) {
            const mini::phone::Response r = parsed == mini::phone::Parse::Ready
              ? servePhone(request, c)
              : mini::phone::Response {400, "text/plain; charset=utf-8", "ERR phone: " + why + "\n"};
            sendAll(c.socket, mini::phone::httpBytes(r));
            done = true;
          }
        }
      }
      // A request that has not arrived whole in three seconds is dropped.
      if (!done && now - c.since > std::chrono::seconds(3)) done = true;
      if (!done) { ++i; continue; }
      closeSocket(c.socket);
      phoneClients_.erase(phoneClients_.begin() + static_cast<std::ptrdiff_t>(i));
    }
  }

  mini::phone::Response servePhone(const mini::phone::Request& r, const PhoneClient& from) {
    using mini::phone::Response;
    const auto text = [](int status, const std::string& body) {
      return Response {status, "text/plain; charset=utf-8", body + "\n"};
    };
    if (r.method == "GET" && (r.path == "/" || r.path == "/remote" || r.path == "/remote/" || r.path == "/mini")) {
      return Response {200, "text/html; charset=utf-8", mini::phone::page()};
    }
    if (r.method != "POST") return text(r.method == "GET" ? 404 : 405, r.method == "GET" ? "not found" : "ERR phone: POST required");
    if (r.path != "/mini/pair" && r.path != "/mini/state" && r.path != "/mini/command") return text(404, "ERR phone: unknown endpoint");
    if (!mini::phone::sameOrigin(r, from.local, opt_.phonePort, ownLocalName_)) {
      return text(403, "ERR phone: same-origin LAN access required");
    }
    const auto header = [&](const char* name) {
      const auto it = r.headers.find(name);
      return it == r.headers.end() ? std::string() : it->second;
    };
    if (r.path == "/mini/pair") {
      using Redeem = mini::phone::Pairing::Redeem;
      mini::phone::Phone paired;
      switch (pairing_.redeem(header("x-deckboy-pair"), header("user-agent"), from.peer,
                              std::chrono::steady_clock::now(), &paired)) {
        case Redeem::Paired:
          closeCard("paired");
          badgeText_ = paired.name + " paired";
          badgeUntil_ = std::chrono::steady_clock::now() + std::chrono::seconds(10);
          hud_.log("phone paired: " + paired.name + " (" + std::to_string(pairing_.count()) + " paired)");
          return text(200, paired.key);
        case Redeem::Wrong:
          hud_.log("a phone tried a wrong pairing code: the output shows a new one");
          return text(403, "ERR pair: that is not the code on the TV. It shows a new one now: try that");
        case Redeem::NotOpen:
          return text(403, "ERR pair: no code is showing on the TV. Show one first (I on Mini's keyboard)");
        case Redeem::Locked:
          return text(429, "ERR pair: too many wrong codes; wait a minute and try again");
      }
    }
    const mini::phone::Phone* phone = pairing_.byKey(header("x-deckboy-key"));
    if (!phone) return text(401, "ERR phone: this phone is not paired; type the code on the TV");
    if (r.path == "/mini/state") {
      return Response {200, "application/json; charset=utf-8", phoneStateJson(*phone, header("x-deckboy-list"))};
    }
    // /mini/command
    std::string command = r.body;
    while (!command.empty() && (command.back() == '\n' || command.back() == '\r' || command.back() == ' ')) command.pop_back();
    std::string forgetId;
    switch (mini::phone::commandAllowed(command, &forgetId)) {
      case mini::phone::Ask::Refused:
        return text(400, "ERR phone: command not allowed");
      case mini::phone::Ask::PairAnother: {
        const std::string why = showCardOnRequest(phone->name);
        return why.empty() ? text(200, "OK PAIR") : text(409, "ERR PAIR: " + why);
      }
      case mini::phone::Ask::Forget: {
        const mini::phone::Phone* gone = pairing_.findById(forgetId);
        if (!gone) return text(404, "ERR PHONES: no such phone");
        const std::string who = phone->name, name = gone->name;
        pairing_.forget(forgetId);   // `phone` may point at the one just forgotten
        hud_.log(who + " forgot " + name);
        return text(200, "OK PHONES");
      }
      case mini::phone::Ask::Transport: break;
    }
    hud_.log(phone->name + ": " + command);
    std::string reply = handle(command, false);
    while (!reply.empty() && reply.back() == '\n') reply.pop_back();
    return text(reply.rfind("OK", 0) == 0 ? 200 : 409, reply);
  }

  // The list's fingerprint: the page asks for the cues only when it changed.
  std::string cueListRevision() const {
    std::uint64_t h = 1469598103934665603ull;
    const auto mix = [&](const std::string& s) {
      for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
      h ^= 0xff; h *= 1099511628211ull;
    };
    mix(std::to_string(cues_.size()));
    for (const Cue& c : cues_) { mix(c.name); mix(std::to_string(std::lround(c.duration * 10.0))); }
    char out[17];
    std::snprintf(out, sizeof(out), "%016llx", static_cast<unsigned long long>(h));
    return out;
  }

  static std::string jsonNumber(double v) {
    if (!std::isfinite(v)) v = 0.0;
    char out[32];
    std::snprintf(out, sizeof(out), "%.2f", v);
    for (char* c = out; *c; ++c) if (*c == ',') *c = '.';   // a decimal comma from the locale
    return out;
  }

  std::string phoneStateJson(const mini::phone::Phone& you, const std::string& knownList) const {
    using deckboy::core::utils::escapeJson;
    const Cue* live = active_ >= 0 ? &cues_[static_cast<std::size_t>(active_)] : nullptr;
    std::string s = "{";
    s += "\"state\":\"" + std::string(active_ < 0 ? "stopped" : somethingPlaying() ? "playing" : "paused") + "\"";
    s += ",\"blackout\":" + std::string(blackout_ ? "true" : "false");
    s += ",\"following\":" + std::string(followWanted_ ? "true" : "false");
    s += ",\"cue\":" + std::to_string(active_ + 1);
    s += ",\"count\":" + std::to_string(cues_.size());
    s += ",\"name\":\"" + escapeJson(live ? live->name : std::string()) + "\"";
    s += ",\"position\":" + jsonNumber(live ? engine_->position() : 0.0);
    s += ",\"duration\":" + jsonNumber(live ? engine_->duration() : 0.0);
    s += ",\"volume\":" + std::to_string(opt_.volume);
    // NEXT, as the status panel has it: what GO or the list plays next.
    int next = -1;
    std::string nextName;
    if (active_ >= 0 && endAfter_) nextName = "nothing: stops after this cue";
    else if (active_ < 0) next = validIndex(selected_) ? selected_ : -1;
    else if (const int u = upcoming(); u == -2) nextName = "a shuffled cue";
    else next = validIndex(u) ? u : -1;
    if (next >= 0) nextName = cues_[static_cast<std::size_t>(next)].name;
    s += ",\"next\":" + std::to_string(next + 1);
    s += ",\"nextName\":\"" + escapeJson(nextName) + "\"";
    s += ",\"loop\":" + std::string(opt_.loop ? "true" : "false");
    s += ",\"muted\":" + std::string(muted_ ? "true" : "false");
    s += ",\"shuffle\":" + std::string(shuffle_ ? "true" : "false");
    s += ",\"endAfter\":" + std::string(endAfter_ ? "true" : "false");
    s += ",\"crossfade\":" + jsonNumber(glideSeconds_);
    s += ",\"cardUp\":" + std::string(cardUp_ ? "true" : "false");
    s += ",\"pairable\":" + std::string(!cardUp_ && !somethingPlaying() ? "true" : "false");
    const std::string revision = cueListRevision();
    s += ",\"list\":\"" + revision + "\"";
    if (knownList != revision) {
      s += ",\"cues\":[";
      for (std::size_t i = 0; i < cues_.size(); ++i) {
        if (i) s += ",";
        s += "{\"n\":" + std::to_string(i + 1) + ",\"name\":\"" + escapeJson(cues_[i].name) +
             "\",\"duration\":" + jsonNumber(cues_[i].duration) + "}";
      }
      s += "]";
    }
    s += ",\"phones\":[";
    bool first = true;
    for (const auto& p : pairing_.phones()) {
      if (!first) s += ",";
      first = false;
      s += "{\"id\":\"" + p.id + "\",\"name\":\"" + escapeJson(p.name) + "\",\"you\":" + (p.id == you.id ? "true" : "false") + "}";
    }
    s += "]}";
    return s;
  }

  // ── The pairing card and the badge ──
  //
  // Drawn in the 8x8 pixel font, like the empty hint: the card is read from
  // across a room, and its words are few. Black modules on white with a quiet
  // zone, because phone cameras are less forgiving than eyes.
  void drawPairCard() {
    if (!cardUp_) return;
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(renderer_, &w, &h);
    if (w <= 0 || h <= 0) return;
    SDL_SetRenderScale(renderer_, 1.0f, 1.0f);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(renderer_, 15, 56, 15, 255);   // deep LCD green, opaque
    SDL_FRect all {0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h)};
    SDL_RenderFillRect(renderer_, &all);

    const std::string url = phoneUrl();
    const std::string code = pairing_.code();
    const std::string spaced = code.size() == 6 ? code.substr(0, 3) + " " + code.substr(3) : code;
    const float margin = std::floor(std::min(w, h) * 0.07f);
    float textX = margin;
    if (!url.empty()) {
      const std::string qrText = url + "#pair=" + code;
      if (qrText != cardQrText_) {
        const qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(qrText.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
        cardQrSize_ = qr.getSize();
        cardQrModules_.assign(static_cast<std::size_t>(cardQrSize_ * cardQrSize_), false);
        for (int y = 0; y < cardQrSize_; ++y)
          for (int x = 0; x < cardQrSize_; ++x)
            cardQrModules_[static_cast<std::size_t>(y * cardQrSize_ + x)] = qr.getModule(x, y);
        cardQrText_ = qrText;
      }
      const int quiet = 4;
      const int span = cardQrSize_ + quiet * 2;
      const float room = std::min(h - margin * 2.0f, w * 0.42f);
      const float module = std::max(1.0f, std::floor(room / static_cast<float>(span)));
      const float side = module * static_cast<float>(span);
      const float qx = margin, qy = std::floor((h - side) / 2.0f);
      SDL_SetRenderDrawColor(renderer_, 255, 255, 255, 255);
      SDL_FRect ground {qx, qy, side, side};
      SDL_RenderFillRect(renderer_, &ground);
      SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
      for (int y = 0; y < cardQrSize_; ++y) {
        for (int x = 0; x < cardQrSize_; ++x) {
          if (!cardQrModules_[static_cast<std::size_t>(y * cardQrSize_ + x)]) continue;
          SDL_FRect m {qx + (x + quiet) * module, qy + (y + quiet) * module, module, module};
          SDL_RenderFillRect(renderer_, &m);
        }
      }
      textX = qx + side + margin;
    }

    // Lines of text, each at the largest whole scale that fits the column.
    struct Line { std::string text; float want; Uint8 r, g, b; float gapAfter; };
    const int left = std::max(0, static_cast<int>(std::ceil(std::chrono::duration<double>(
      cardUntil_ - std::chrono::steady_clock::now()).count())));
    std::vector<Line> lines;
    const float base = std::max(1.0f, std::floor(h / 270.0f));
    lines.push_back({"PAIR A PHONE", base * 2.0f, 155, 188, 15, 1.2f});
    if (url.empty()) {
      lines.push_back({"No network yet: connect Ethernet or Wi-Fi.", base, 230, 180, 60, 0.6f});
      lines.push_back({"The code appears here when it is up.", base, 139, 172, 15, 1.2f});
    } else {
      lines.push_back({"Scan the code with the phone's camera,", base, 139, 172, 15, 0.4f});
      lines.push_back({"or open this address and type the code:", base, 139, 172, 15, 0.8f});
      lines.push_back({url, base * 1.5f, 155, 188, 15, 0.4f});
      if (!ownLocalName_.empty()) {
        lines.push_back({"(or http://" + ownLocalName_ + ":" + std::to_string(opt_.phonePort) + "/)", base, 139, 172, 15, 1.0f});
      }
      lines.push_back({spaced, base * 6.0f, 155, 188, 15, 1.0f});
    }
    lines.push_back({(cardBoot_ ? "The show starts in " : "Closes in ") + std::to_string(left) + " s.  I or Esc: now.",
                     base, 139, 172, 15, 0.0f});
    const float column = std::max(64.0f, w - textX - margin);
    std::vector<float> scales;
    for (const Line& l : lines) {
      const float fit = std::floor(column / (8.0f * std::max<std::size_t>(1, l.text.size())));
      scales.push_back(std::max(1.0f, std::min(l.want, fit)));
    }
    // The small print is one size: the smallest any of its lines needs.
    float small = base;
    for (std::size_t i = 0; i < lines.size(); ++i)
      if (lines[i].want == base) small = std::min(small, scales[i]);
    for (std::size_t i = 0; i < lines.size(); ++i)
      if (lines[i].want == base) scales[i] = small;
    float total = 0.0f;
    for (std::size_t i = 0; i < lines.size(); ++i) total += 8.0f * scales[i] + 8.0f * base * lines[i].gapAfter;
    float y = std::floor((h - total) / 2.0f);
    for (std::size_t i = 0; i < lines.size(); ++i) {
      const float scale = scales[i];
      SDL_SetRenderScale(renderer_, scale, scale);
      SDL_SetRenderDrawColor(renderer_, lines[i].r, lines[i].g, lines[i].b, 255);
      SDL_RenderDebugText(renderer_, std::floor(textX / scale), std::floor(y / scale), lines[i].text.c_str());
      y += 8.0f * scale + 8.0f * base * lines[i].gapAfter;
    }
    SDL_SetRenderScale(renderer_, 1.0f, 1.0f);
  }

  void drawPairBadge() {
    if (badgeText_.empty() || cardUp_) return;
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(renderer_, &w, &h);
    if (w <= 0 || h <= 0) return;
    const float scale = std::max(1.0f, std::floor(h / 360.0f));
    const float vw = w / scale, vh = h / scale;
    const std::string text = badgeText_;
    const float pad = 6.0f;
    const float bw = text.size() * 8.0f + pad * 2.0f, bh = 8.0f + pad * 2.0f;
    const float x = vw - bw - 8.0f, y = vh - bh - 8.0f - (overlay_ || followWanted_ ? 40.0f : 0.0f);
    SDL_SetRenderScale(renderer_, scale, scale);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, 15, 56, 15, 230);
    SDL_FRect box {x, y, bw, bh};
    SDL_RenderFillRect(renderer_, &box);
    SDL_SetRenderDrawColor(renderer_, 155, 188, 15, 255);
    SDL_RenderDebugText(renderer_, x + pad, y + pad, text.c_str());
    SDL_SetRenderScale(renderer_, 1.0f, 1.0f);
  }


  // ── Remote control ──

  struct Client {
    SocketHandle socket = kInvalidSocket;
    std::string buffer;
  };

  void pollRemote() {
    if (listen_ == kInvalidSocket) return;
    fd_set readable;
    FD_ZERO(&readable);
    SocketHandle maxFd = listen_;
    watchFd(listen_, &readable, maxFd);
    for (Client& c : clients_) watchFd(c.socket, &readable, maxFd);
    timeval none {0, 0};
    if (select(selectNfds(maxFd), &readable, nullptr, nullptr, &none) <= 0) return;

    if (readyFd(listen_, &readable)) {
      sockaddr_in from {};
      socklen_t len = sizeof(from);
      SocketHandle s = static_cast<SocketHandle>(accept(listen_, reinterpret_cast<sockaddr*>(&from), &len));
      if (s != kInvalidSocket && clients_.size() < 16) clients_.push_back({s, {}});
      else if (s != kInvalidSocket) closeSocket(s);
    }
    for (size_t i = 0; i < clients_.size();) {
      Client& c = clients_[i];
      bool alive = true;
      if (readyFd(c.socket, &readable)) {
        char buf[2048];
        const int n = static_cast<int>(recv(c.socket, buf, sizeof(buf), 0));
        if (n <= 0) alive = false;
        else c.buffer.append(buf, static_cast<size_t>(n));
        size_t eol;
        while (alive && (eol = c.buffer.find('\n')) != std::string::npos) {
          std::string line = c.buffer.substr(0, eol);
          c.buffer.erase(0, eol + 1);
          if (!line.empty() && line.back() == '\r') line.pop_back();
          if (deckboy::core::isHttpRequestLine(line)) { alive = false; break; }   // a web page, not a controller
          reply(c.socket, handle(line));
        }
        if (c.buffer.size() > 65536) alive = false;
      }
      if (alive) { ++i; continue; }
      closeSocket(c.socket);
      clients_.erase(clients_.begin() + static_cast<std::ptrdiff_t>(i));
    }
  }

  static void reply(SocketHandle s, const std::string& text) {
    if (text.empty()) return;
    send(s, text.data(), static_cast<int>(text.size()), kSocketSendFlags);
  }

  // Same shape as the desk's replies: OK <VERB>, ERR <VERB>: <why>, and STATUS
  // as the report itself, so a client written for the desk reads Mini too.
  // fromNetwork: a command from the remote port is logged as "remote ..."; one
  // typed on Mini's own command line is logged with its reply by the caller.
  std::string handle(const std::string& raw, bool fromNetwork = true) {
    std::istringstream in(raw);
    std::vector<std::string> parts;
    for (std::string w; in >> w;) parts.push_back(w);
    if (parts.empty()) return {};
    std::string verb = upper(parts[0]);

    // Mini is deck 1. "DECK 1 TAKE" is "TAKE"; any other deck does not exist.
    if (verb == "DECK") {
      if (parts.size() < 2 || parts[1] != "1") return "ERR DECK: Mini has one deck\n";
      if (parts.size() == 2) return "OK DECK\n";
      parts.erase(parts.begin(), parts.begin() + 2);
      verb = upper(parts[0]);
    }
    const std::string arg = parts.size() > 1 ? parts[1] : std::string();
    auto ok = [&] { return "OK " + verb + "\n"; };
    auto err = [&](const std::string& why) { return "ERR " + verb + ": " + why + "\n"; };
    auto cueArg = [&]() -> std::optional<int> {
      try {
        size_t used = 0;
        const int n = std::stoi(arg, &used);
        if (used == arg.size() && validIndex(n - 1)) return n - 1;
      } catch (...) {}
      return std::nullopt;
    };
    auto noCue = [&] { return err("no cue " + arg + " (" + std::to_string(cues_.size()) + " cues)"); };
    auto onOff = [&](bool current) -> std::optional<bool> {
      const std::string a = upper(arg);
      if (a == "ON") return true;
      if (a == "OFF") return false;
      if (a.empty() || a == "TOGGLE") return !current;
      return std::nullopt;
    };

    if (verb == "PADS") {
      std::istringstream rest(raw);
      std::string skip;
      rest >> skip;
      return padsCommand(rest);
    }
    if (verb == "SYNC") {
      if (upper(arg) == "STATUS" && parts.size() == 2) return "OK SYNC: " + syncStatusFields() + "\n";
      if (upper(arg) == "STOP" && parts.size() == 2) { stopFollowing(); return ok(); }
      if (upper(arg) == "FOLLOW" && parts.size() == 3) {
        followHost_ = parts[2]; startFollowing();
        return followWanted_ ? ok() : err(followError_);
      }
      return err("SYNC FOLLOW <desk address[:port]> | STOP | STATUS");
    }
    if (followWanted_ && (verb == "GO" || verb == "TAKE" || verb == "BACK" || verb == "SKIP" || verb == "SKIPBACK" || verb == "FIND" || verb == "JUMP"))
      return err("The desk has GO while following. SYNC STOP to stop following.");
    if (verb == "BACK") { take(std::max(active_ - 1, 0)); return ok(); }
    if (verb == "STATUS" || verb == "STATE") return status();
    if (verb == "HELP") return kRemoteHelp;
    if (verb == "PING") return ok();
    if (verb == "PAIR" || verb == "PHONES") return phoneVerb(verb, parts);
    // PRESS is the keyboard arriving another way: the keys log what they do
    // themselves, and a "remote PRESS" line per key would bury that.
    if (fromNetwork && verb != "PRESS") hud_.log("remote " + raw);
    if (verb == "GO") { go(); return ok(); }
    if (verb == "TAKE") {
      if (arg.empty()) { take(selected_); return ok(); }
      auto n = cueArg();
      if (!n) return noCue();
      take(*n);
      return ok();
    }
    if (verb == "SELECT") {
      auto n = cueArg();
      if (!n) return noCue();
      selected_ = *n;
      return ok();
    }
    if (verb == "NEXT") { selected_ = std::min(selected_ + 1, static_cast<int>(cues_.size()) - 1); return ok(); }
    if (verb == "PREV" || verb == "PREVIOUS") { selected_ = std::max(selected_ - 1, 0); return ok(); }
    if (verb == "SKIP") { take(std::min(std::max(active_, selected_ - 1) + 1, static_cast<int>(cues_.size()) - 1)); return ok(); }
    if (verb == "SKIPBACK") { take(std::max(active_ - 1, 0)); return ok(); }
    if (verb == "PLAY") { if (active_ < 0) take(selected_); else engine_->play(); return ok(); }
    if (verb == "PAUSE") { engine_->pause(); return ok(); }
    if (verb == "STOP" || verb == "CLEAR" || verb == "PANIC") { stop(); return ok(); }
    if (verb == "SEEK" || verb == "SEEKPOS") {
      double s = 0.0;
      try { s = std::stod(arg); } catch (...) { return err("expected seconds"); }
      if (!std::isfinite(s)) return err("expected seconds");   // stod reads "nan" and "inf"
      if (active_ < 0) return err("nothing is playing");
      engine_->seek(std::max(0.0, verb == "SEEK" ? engine_->position() + s : s));
      return ok();
    }
    // LANGUAGE [code]: which language Mini speaks; with no code, which it is.
    if (verb == "LANGUAGE") {
      if (arg.empty()) return "OK LANGUAGE: " + languageCode_ + "\n";
      const std::string want = lower(arg);
      if (!applyLanguage(want)) return err("no catalogue for \"" + arg + "\": still " + languageCode_);
      deckboy::render::shaping::setFallbackChain(deckboy::render::scriptFallbacks(languageCode_));
      dropBarTexts();
      hud_.log(say("language: {1}", {languageCode_}));
      return "OK LANGUAGE: " + languageCode_ + "\n";
    }
    if (verb == "VOLUME") {
      int v = 0;
      try { v = std::stoi(arg); } catch (...) { return err("expected 0-100"); }
      if (v < 0 || v > 100) return err("expected 0-100");
      opt_.volume = v;
      engine_->setVolume(static_cast<float>(v) / 100.0f);
      return ok();
    }
    // The running order's habits (keys / N E C Z G).
    if (verb == "FIND" || verb == "JUMP") {
      // Takes the first cue whose name has every word given, as / does.
      const std::size_t v = upper(raw).find(verb);
      const std::size_t sp = raw.find_first_of(" \t", v);
      jumpText_ = sp == std::string::npos ? std::string() : raw.substr(sp + 1);
      if (jumpText_.find_first_not_of(" \t") == std::string::npos) return err("FIND <words in the cue's name>");
      const std::vector<int> matches = jumpMatches();
      if (matches.empty()) return err("no cue matches \"" + jumpText_ + "\"");
      selected_ = matches.front();
      take(matches.front());
      return ok();
    }
    if (verb == "QUEUE") {
      // QUEUE n adds (or, again, removes) cue n; QUEUE CLEAR empties it; QUEUE
      // alone reports it.
      if (upper(arg) == "CLEAR") { queue_.clear(); return ok(); }
      if (arg.empty()) {
        std::string list;
        for (int q : queue_) list += (list.empty() ? "" : " ") + std::to_string(q + 1);
        return "OK QUEUE: " + (list.empty() ? std::string("empty") : list) + "\n";
      }
      auto n = cueArg();
      if (!n) return noCue();
      toggleQueued(*n);
      return ok();
    }
    if (verb == "ENDAFTER") {
      auto v = onOff(endAfter_);
      if (!v) return err("ON, OFF or TOGGLE");
      setEndAfter(*v);
      return ok();
    }
    if (verb == "SHUFFLE") {
      auto v = onOff(shuffle_);
      if (!v) return err("ON, OFF or TOGGLE");
      setShuffle(*v);
      return ok();
    }
    if (verb == "CLOCK") {
      const std::string a = upper(arg);
      if (a == "REMAINING" || a == "LEFT") showRemaining_ = true;
      else if (a == "ELAPSED" || a == "GONE") showRemaining_ = false;
      else if (a.empty() || a == "TOGGLE") showRemaining_ = !showRemaining_;
      else return err("REMAINING, ELAPSED or TOGGLE");
      return ok();
    }
    if (verb == "CROSSFADE" || verb == "GLIDE") {
      if (arg.empty() || upper(arg) == "NEXT") { cycleGlide(); return ok(); }
      try {
        size_t used = 0;
        const double sec = deckboy::core::utils::finiteStod(arg, &used);
        if (used != arg.size() || !(sec >= 0.0 && sec <= 10.0)) return err("seconds, 0-10 (0 is a cut)");
        glideSeconds_ = sec;
        return ok();
      } catch (...) {
        return err("seconds, 0-10 (0 is a cut)");
      }
    }
    if (verb == "LOOP") {
      auto v = onOff(opt_.loop);
      if (!v) return err("ON, OFF or TOGGLE");
      opt_.loop = *v;
      return ok();
    }
    if (verb == "BLACKOUT") {
      auto v = onOff(blackout_);
      if (!v) return err("ON, OFF or TOGGLE");
      blackout_ = *v;
      return ok();
    }
    if (verb == "OVERLAY") {
      auto v = onOff(overlay_);
      if (!v) return err("ON, OFF or TOGGLE");
      overlay_ = *v;
      return ok();
    }
    if (verb == "ADD") {
      // The rest of the line is the path, spaces and all; quotes are optional.
      const std::size_t at = upper(raw).find("ADD");
      std::string path = at == std::string::npos ? std::string() : raw.substr(at + 3);
      const std::size_t first = path.find_first_not_of(" \t\"");
      path = first == std::string::npos ? std::string() : path.substr(first);
      while (!path.empty() && (path.back() == ' ' || path.back() == '\t' || path.back() == '"')) path.pop_back();
      if (path.empty()) return err("expected a file or folder");
      const int added = addInputsAndStart({fs::path(path)}, "added");
      if (added == 0) return err("nothing playable at " + path);
      return ok();
    }
    if (verb == "WATCH") {
      // WATCH reports; WATCH <folder> watches it; ON / OFF / TOGGLE switch the
      // folder Mini last watched. The desk's form, WATCH 1 <...>, works too.
      std::string rest = raw.substr(std::min(raw.size(), upper(raw).find("WATCH") + 5));
      const std::size_t a = rest.find_first_not_of(" \t");
      rest = a == std::string::npos ? std::string() : rest.substr(a);
      if (rest.size() > 2 && rest.rfind("1 ", 0) == 0) rest = rest.substr(2);
      while (!rest.empty() && (rest.back() == ' ' || rest.back() == '\t' || rest.back() == '"')) rest.pop_back();
      if (!rest.empty() && rest.front() == '"') rest.erase(0, 1);
      const std::string word = upper(rest);
      if (rest.empty()) {
        return "OK WATCH: " + (watch_.watching() ? watch_.folder() : std::string("off")) +
               "; scans=" + std::to_string(watch_.scans()) + " seen=" + std::to_string(watch_.lastSeen()) +
               " taken=" + std::to_string(watch_.taken()) + "\n";
      }
      if (word == "OFF") { setWatch({}); return ok(); }
      if (word == "ON" || word == "TOGGLE") {
        if (watchDir_.empty()) return err("no folder yet: WATCH <folder>");
        setWatch(word == "ON" || !watch_.watching() ? watchDir_ : std::string());
        return ok();
      }
      std::error_code ec;
      const fs::path folder = fs::absolute(rest, ec);
      // REFUSED, not stored: a watch on nothing looks exactly like a watch that
      // does not work.
      if (ec || !fs::is_directory(folder, ec)) return err("not a folder: " + rest);
      setWatch(folder.string());
      return ok();
    }
    // The rest of the line after the verb (and an optional cue number): names
    // and paths keep their spaces.
    auto restAfter = [&](int words) {
      std::istringstream rest(raw);
      std::string skip;
      for (int i = 0; i < words && rest >> skip; ++i) {}
      std::string tail;
      std::getline(rest, tail);
      const std::size_t a = tail.find_first_not_of(" \t\"");
      tail = a == std::string::npos ? std::string() : tail.substr(a);
      while (!tail.empty() && (tail.back() == ' ' || tail.back() == '\t' || tail.back() == '"')) tail.pop_back();
      return tail;
    };
    // DECK 1 X arrives with the DECK words already stripped from parts, but
    // raw still carries them.
    const int deckWords = upper(raw).rfind("DECK", 0) == 0 ? 2 : 0;

    if (verb == "OUTSNAP") {
      snapPath_ = restAfter(deckWords + 1);
      return snapPath_.empty() ? err("OUTSNAP <file.bmp>") : ok();
    }
    // PRESS (a test verb, like OUTSNAP): keys as if typed in Mini's terminal,
    // so the operator's own path -- prompts, the panel, the help -- can be
    // driven and recorded without a console. Words are single characters or
    // ENTER ESC UP DOWN LEFT RIGHT BACKSPACE TAB SPACE.
    if (verb == "PRESS") {
      if (parts.size() < 2) return err("PRESS <keys>");
      for (std::size_t i = 1; i < parts.size(); ++i) {   // parts has already lost any "DECK 1"
        const std::string w = upper(parts[i]);
        mini::Key k;
        if (w == "ENTER") k.kind = mini::Key::Enter;
        else if (w == "ESC") k.kind = mini::Key::Escape;
        else if (w == "UP") k.kind = mini::Key::Up;
        else if (w == "DOWN") k.kind = mini::Key::Down;
        else if (w == "LEFT") k.kind = mini::Key::Left;
        else if (w == "RIGHT") k.kind = mini::Key::Right;
        else if (w == "BACKSPACE") k.kind = mini::Key::Backspace;
        else if (w == "TAB") k.kind = mini::Key::Tab;
        else if (w == "SPACE") { k.kind = mini::Key::Char; k.ch = ' '; }
        else if (parts[i].size() == 1) { k.kind = mini::Key::Char; k.ch = parts[i][0]; }
        else return err("unknown key '" + parts[i] + "'");
        onKey(k, true);
      }
      return ok();
    }
    if (verb == "SPEED") {
      double v = 0.0;
      try { v = deckboy::core::utils::finiteStod(arg); } catch (...) { return err("SPEED 0.25-4"); }
      if (v < 0.25 || v > 4.0) return err("SPEED 0.25-4");
      setSpeed(v);
      return ok();
    }
    if (verb == "MUTE") {
      auto v = onOff(muted_);
      if (!v) return err("ON, OFF or TOGGLE");
      setMuted(*v);
      return ok();
    }
    if (verb == "FRAME") {
      if (active_ < 0) return err("nothing is playing");
      frameStep(upper(arg) == "BACK" || arg == "-1" ? -1 : 1);
      return ok();
    }
    if (verb == "ABLOOP") {
      if (active_ < 0) return err("nothing is playing");
      const std::string a = upper(arg);
      if (a == "OFF") { abA_ = abB_ = -1.0; return ok(); }
      if (parts.size() >= 3) {
        try { abA_ = deckboy::core::utils::finiteStod(parts[1]); abB_ = deckboy::core::utils::finiteStod(parts[2]); } catch (...) { return err("ABLOOP <a> <b> | OFF"); }
        if (abB_ <= abA_) { abA_ = abB_ = -1.0; return err("B must come after A"); }
        engine_->seek(abA_);
        return ok();
      }
      abStep();
      return ok();
    }
    if (verb == "AUDIOTRACK") {
      if (active_ < 0) return err("nothing is playing");
      const Cue& c = cues_[static_cast<std::size_t>(active_)];
      if (arg.empty() || upper(arg) == "NEXT") { cycleAudioTrack(); return ok(); }
      int n = 0;
      try { n = std::stoi(arg); } catch (...) { return err("AUDIOTRACK <n>|NEXT"); }
      if (n < 1 || n > std::max(1, c.audioTrackCount)) {
        return err("this file has " + std::to_string(c.audioTrackCount) + " sound track(s)");
      }
      setAudioTrack(n - 1);
      return ok();
    }
    if (verb == "SUBS" || verb == "SUBTITLES") {
      const std::string a = upper(arg);
      if (a == "OFF") { subIndex_ = -1; subsWanted_ = false; return ok(); }
      if (a == "ON") {
        if (subTracks_.empty()) return err("no subtitles beside this file");
        subIndex_ = std::max(0, subIndex_); subsWanted_ = true; return ok();
      }
      cycleSubtitles();
      return "OK SUBS: " + std::string(subIndex_ < 0 ? "off" : subTracks_[static_cast<std::size_t>(subIndex_)].first) + "\n";
    }
    if (verb == "MOVE") {
      auto from = cueArg();
      if (!from || parts.size() < 3) return err("MOVE <cue> <to>");
      int to = 0;
      try { to = std::stoi(parts[2]) - 1; } catch (...) { return err("MOVE <cue> <to>"); }
      if (!validIndex(to)) return err("no position " + parts[2]);
      moveCue(*from, to);
      return ok();
    }
    if (verb == "REMOVE" || verb == "DELETE") {
      auto n = cueArg();
      if (!n) return noCue();
      removeCue(*n);
      return ok();
    }
    if (verb == "RENAME") {
      auto n = cueArg();
      if (!n) return noCue();
      const std::string name = restAfter(deckWords + 2);
      if (name.empty()) return err("RENAME <cue> <name>");
      cues_[static_cast<std::size_t>(*n)].name = name;
      markDirty();
      return ok();
    }
    if (verb == "STILL") {
      auto n = cueArg();
      if (!n || parts.size() < 3) return err("STILL <cue> <seconds>");
      double secs = 0.0;
      try { secs = deckboy::core::utils::finiteStod(parts[2]); } catch (...) { return err("STILL <cue> <seconds>"); }
      if (secs <= 0.0) return err("seconds must be more than 0");
      Cue& c = cues_[static_cast<std::size_t>(*n)];
      if (c.kind != CueKind::Image) return err("cue " + arg + " is not a still");
      c.stillDurationSeconds = secs;
      if (*n == active_) engine_->syncActiveCueSnapshot(c);
      markDirty();
      return ok();
    }
    if (verb == "CUELOOP") {
      auto n = cueArg();
      if (!n) return noCue();
      const std::string mode = parts.size() > 2 ? upper(parts[2]) : std::string("TOGGLE");
      const bool now = cues_[static_cast<std::size_t>(*n)].loop;
      if (mode != "ON" && mode != "OFF" && mode != "TOGGLE") return err("ON, OFF or TOGGLE");
      setCueLoop(*n, mode == "ON" ? true : mode == "OFF" ? false : !now);
      return ok();
    }
    if (verb == "SAVE") {
      std::string path = restAfter(deckWords + 1);
      if (path.empty()) {
        if (listFile_.empty()) return err("SAVE <file> (this list has not been saved yet)");
        path = listFile_.string();
      }
      return savePlaylist(fs::path(path)) ? ok() : err("could not write " + path);
    }
    if (verb == "OPEN") {
      const std::string path = restAfter(deckWords + 1);
      if (path.empty()) return err("OPEN <playlist, file or folder>");
      // UNSAVED EDITS ARE NOT THROWN AWAY ON ONE COMMAND: the same OPEN again
      // within ten seconds means it, and W saves first.
      const auto now = std::chrono::steady_clock::now();
      if (listDirty_ && !(openArmedPath_ == path && now - openArmedAt_ < std::chrono::seconds(10))) {
        openArmedPath_ = path;
        openArmedAt_ = now;
        return err("the list has unsaved changes: SAVE first, or OPEN the same file again to drop them");
      }
      openArmedPath_.clear();
      return openPlaylist(fs::path(path)) ? ok() : err("nothing playable at " + path);
    }
    if (verb == "DISPLAYS") {
      std::string out;
      int n = 1;
      for (SDL_DisplayID id : displayList()) {
        out += (n == opt_.display ? "* " : "  ") + displayLine(n, id) + "\n";
        ++n;
      }
      if (!fromNetwork) {
        std::istringstream lines(out);
        for (std::string l; std::getline(lines, l);) hud_.log(l);
      }
      return "OK DISPLAYS\n" + out;
    }
    if (verb == "DISPLAY") {
      const int count = static_cast<int>(displayList().size());
      int n = 0;
      if (upper(arg) == "NEXT") n = count > 0 ? opt_.display % count + 1 : 0;
      else { try { n = std::stoi(arg); } catch (...) { return err("DISPLAY <n> or NEXT"); } }
      if (!moveToDisplay(n)) return err("no display " + arg + " (" + std::to_string(count) + " found)");
      return ok();
    }
    if (verb == "OUTPUT") {
      auto v = onOff(outputOn_);
      if (!v) return err("ON, OFF or TOGGLE");
      setOutputOn(*v);
      return ok();
    }
    if (verb == "AUDIO" || verb == "SOUND") {
      const std::string a = upper(arg);
      const auto devices = soundDevices();
      if (a.empty() || a == "LIST") {
        std::string out;
        for (const auto& d : devices) out += (d.second == soundName_ ? "* " : "  ") + d.second + "\n";
        if (!fromNetwork) {
          std::istringstream lines(out);
          for (std::string l; std::getline(lines, l);) hud_.log(l);
        }
        return "OK AUDIO\n" + out;
      }
      if (a == "NEXT") { nextSoundDevice(); return ok(); }
      if (a == "DEFAULT") {
        return useSoundDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, "default") ? ok() : err("no default device");
      }
      // By name: exact first, then the first that contains what was typed.
      const std::string want = restAfter(deckWords + 1);
      for (int pass = 0; pass < 2; ++pass) {
        for (const auto& d : devices) {
          const bool hit = pass == 0 ? upper(d.second) == upper(want)
                                     : upper(d.second).find(upper(want)) != std::string::npos;
          if (hit) return useSoundDevice(d.first, d.second) ? ok() : err("could not open " + d.second);
        }
      }
      return err("no sound device called " + want + " (AUDIO LIST shows them)");
    }
    if (verb == "QUIT") { gQuit = true; return ok(); }
    return "ERR " + verb + ": unknown command (send HELP)\n";
  }

  // The desk's STATUS shape, trimmed to what one deck has.
  // ON BY ITSELF ON A RASPBERRY PI'S CONSOLE (12-17), where reading each
  // decoded frame out costs more than a frame lasts and the display's own
  // video layer takes the decoder's buffer (engine/kms_layers.hpp). Not on a
  // Pi's desktop: there the frame would go through the desktop's GPU import,
  // a path no one has tried on a Pi, so a window plays as it did in 0.99.435.
  // DECKBOY_ZERO_COPY=0 or =1 decides anywhere. Elsewhere it stays off unless
  // asked: it swaps the renderer for OpenGL ES, and a PC's decoders do not
  // hand over their buffers this way. Asked after SDL_Init (the video driver
  // must be known).
  static bool zeroCopyRequested() {
    if (const char* env = std::getenv("DECKBOY_ZERO_COPY"); env && env[0]) return env[0] == '1';
#if defined(__linux__)
    static const bool pi = [] {
      std::ifstream model("/proc/device-tree/model");
      std::string text;
      std::getline(model, text, '\0');
      return text.rfind("Raspberry Pi", 0) == 0;
    }();
    const char* driver = SDL_GetCurrentVideoDriver();
    return pi && driver && SDL_strcmp(driver, "kmsdrm") == 0;
#else
    return false;
#endif
  }

  std::string status() const {
    const std::string status = active_ < 0 ? "Stopped" : ((engine_->state() == TransportState::Playing) ? "Playing" : "Paused");
    const Cue* live = active_ >= 0 ? &cues_[active_] : nullptr;
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    std::ostringstream s;
    s << "DECKBOY_0.01 app=mini focus=1 decks=1 outputs=1 master_vol=" << opt_.volume
      << " blackout=" << (blackout_ ? "on" : "off") << " loop=" << (opt_.loop ? "on" : "off")
      << " shuffle=" << (shuffle_ ? "on" : "off") << " endafter=" << (endAfter_ ? "on" : "off")
      << " crossfade=" << glideSeconds_ << " queued=" << queue_.size() << "\n";
    s << "DECK 1 name=\"Deck 1\" status=" << status
      << " selected=" << (cues_.empty() ? 0 : selected_ + 1) << " active=" << active_ + 1
      << " selected_num=\"" << (cues_.empty() ? 0 : selected_ + 1) << "\""
      << " active_num=\"" << (active_ < 0 ? 0 : active_ + 1) << "\""
      << " cues=" << cues_.size()
      << " cue=\"" << (live ? live->name : std::string()) << "\""
      << " pos=" << (live ? clock(engine_->position()) : std::string("--:--"))
      << " dur=" << (live && engine_->duration() > 0.0 ? clock(engine_->duration()) : std::string("--:--"))
      << " vol=" << opt_.volume << " speed=" << speed_ << " mute=" << (muted_ ? "on" : "off")
      << " level=" << static_cast<int>(std::lround(engine_->programAudioLevel01() * 100.0))
      << " track=" << (live ? live->audioTrack + 1 : 0) << "/" << (live ? live->audioTrackCount : 0)
      << " ab=" << (abA_ >= 0.0 && abB_ > abA_ ? clock(abA_) + "-" + clock(abB_) : std::string("off"))
      << " subs=\"" << (subIndex_ < 0 ? std::string("off") : subTracks_[static_cast<std::size_t>(subIndex_)].first) << "\"\n";
    s << "OUTPUT 1 name=\"Output 1\" enabled=" << (blackout_ ? "off" : "on")
      << " health=live display=" << opt_.display << " raster=" << w << "x" << h
      << " fullscreen=" << (fullscreen_ ? "on" : "off") << " window=" << (outputOn_ ? "shown" : "hidden")
      << " frames_shown=" << framesShown_ << " frames_skipped=" << framesSkipped_
      // The file's own rate. frames_skipped only sees frames the engine threw
      // away; a decoder that delivers too few is visible only against this.
      << " media_fps=" << (live && live->fps > 0.0 ? std::lround(live->fps * 1000.0) / 1000.0 : 0.0)
      // Running totals, in microseconds: diff two readings to see which stage
      // a frame's time goes to (decode_us includes convert_us; draw_us is the
      // engine's render, which uploads the frame).
      << " decode_us=" << deckboy::libav::stageTimings().decodeNs.load() / 1000
      << " convert_us=" << deckboy::libav::stageTimings().convertNs.load() / 1000
      << " decoded=" << deckboy::libav::stageTimings().decoded.load()
      << " draw_us=" << deckboy::libav::stageTimings().drawNs.load() / 1000
      << " draws=" << deckboy::libav::stageTimings().draws.load()
      << " decode_fps=" << std::lround(engine_->mediaFpsMeasured() * 10.0) / 10.0
      << " sound=\"" << soundName_ << "\"\n";
    s << "LIST file=\"" << listFile_.string() << "\" dirty=" << (listDirty_ ? "yes" : "no") << " cues=" << cues_.size();
    for (std::size_t i = 0; i < cues_.size(); ++i) {
      s << (i == 0 ? " order=" : "|") << cues_[i].name << (cues_[i].loop ? "(loop)" : "");
    }
    s << "\n";
    s << "SYNC " << syncStatusFields() << "\n";
    return s.str();
  }

  // New cues go on the end of the list; nothing already playing is touched.
  // Shared by a file dropped on the output and the remote ADD.
  // -- Watch folder (core/watch_folder.hpp, the desk's own) --
  // Empty stops watching but remembers the folder, so Shift+W and WATCH ON
  // can bring it back.
  void setWatch(const std::string& folder) {
    if (folder.empty()) {
      if (watch_.watching()) hud_.log(say("stopped watching {1}", {fs::path(watchDir_).filename().string()}));
      watch_.setFolder({});
      return;
    }
    watchDir_ = folder;
    watch_.setFolder(folder);
    hud_.log(say("watching {1} for new files", {folder}));
  }

  void serviceWatch() {
    if (!watch_.watching()) return;
    if (watch_.needsSeed()) {
      // What the list already holds is not new, or watching the folder the
      // list came from would add every file in it twice.
      std::vector<std::string> held;
      for (const Cue& c : cues_) held.push_back(c.path);
      watch_.seed(held);
    }
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const std::vector<std::string> arrived = watch_.poll(now);
    if (arrived.empty()) return;
    std::vector<fs::path> paths(arrived.begin(), arrived.end());
    addInputsAndStart(paths, "watched");
  }

  // Nothing had ever played because there was nothing to play: the first
  // files to arrive start the show, as the first file on the command line
  // would -- dropped on the window, ADDed, or landing in the watch folder.
  int addInputsAndStart(const std::vector<fs::path>& inputs, const char* how) {
    const bool waiting = cues_.empty() && active_ < 0;
    const int added = addInputs(inputs, how);
    if (added > 0 && waiting && !opt_.paused) take(0);
    return added;
  }

  int addInputs(const std::vector<fs::path>& inputs, const char* how) {
    std::vector<Cue> more = cuesForWithPlaylists(inputs, opt_.stillSeconds, nextId_,
                                                 [this](const std::string& t) { hud_.log(t); });
    nextId_ += more.size();
    if (!more.empty()) listDirty_ = true;
    for (Cue& c : more) {
      cues_.push_back(std::move(c));
      if (shuffle_) shuffleBag_.push_back(static_cast<int>(cues_.size()) - 1);   // new cues join the draw
    }
    if (!more.empty()) {
      // One whole sentence per way in, so each can be translated.
      const std::string n = std::to_string(more.size()), total = std::to_string(cues_.size());
      const bool one = more.size() == 1;
      const std::string way = how;
      hud_.log(way == "dropped" ? (one ? say("dropped 1 cue, {1} in the list", {total}) : say("dropped {1} cues, {2} in the list", {n, total}))
               : way == "added" ? (one ? say("added 1 cue, {1} in the list", {total}) : say("added {1} cues, {2} in the list", {n, total}))
               : (one ? say("1 cue arrived in the watch folder, {1} in the list", {total})
                      : say("{1} cues arrived in the watch folder, {2} in the list", {n, total})));
    }
    return static_cast<int>(more.size());
  }

  // The status bar on the OUTPUT, for a screen with no terminal beside it.
  // Off unless asked for, because the output is what the room sees. SDL's
  // built-in 8x8 font, scaled to the raster: pixel text, no font files.
  // What an EMPTY Mini shows -- started with nothing, or double-clicked: how
  // to give it something. The output's own 8x8 font, centred, in the status
  // bar's colours, so it reads as Mini talking rather than an error.
  void drawEmptyHint() {
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(renderer_, &w, &h);
    if (w <= 0 || h <= 0) return;
    const float scale = std::max(1.0f, std::floor(static_cast<float>(h) / 270.0f));
    const float vw = w / scale, vh = h / scale;
    const std::string lines[] = {"DECKBOY MINI", "",
                                 "drop videos, pictures or a folder here",
                                 "or press A in the terminal and type a path"};
    SDL_SetRenderScale(renderer_, scale, scale);
    float y = std::floor(vh / 2.0f - 24.0f);
    for (const std::string& line : lines) {
      const float x = std::floor((vw - static_cast<float>(line.size()) * 8.0f) / 2.0f);
      if (&line == &lines[0]) {
        SDL_SetRenderDrawColor(renderer_, 155, 188, 15, 255);   // bright LCD
      } else {
        SDL_SetRenderDrawColor(renderer_, 139, 172, 15, 255);
      }
      SDL_RenderDebugText(renderer_, std::max(0.0f, x), y, line.c_str());
      y += 12.0f;
    }
    SDL_SetRenderScale(renderer_, 1.0f, 1.0f);
  }

  void drawOverlay() {
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(renderer_, &w, &h);
    if (w <= 0 || h <= 0) return;
    const float scale = std::max(1.0f, std::floor(static_cast<float>(h) / 360.0f));
    const float vw = w / scale, vh = h / scale;   // the canvas in font pixels
    const float pad = 6.0f, line = 8.0f, gap = 5.0f;
    const float barH = pad * 2 + line * 2 + gap * 2 + 2.0f;
    const float top = vh - barH;
    const mini::HudState st = hudState();
    // ENGLISH keeps the bar's 8x8 pixel letters, which is its look. Any other
    // language is drawn with the bundled face and its fallbacks, shaped, so
    // Arabic joins and runs right to left and Chinese has its characters --
    // the pixel font has nothing past plain English (James 2026-12-02).
    const bool pixel = languageCode_ == "en";
    if (!pixel) prepareBarFont(static_cast<int>(std::lround(line * scale * 1.2f)));
    auto ascii = [&](std::string text) {
      if (!pixel) return text;
      for (char& c : text) if (static_cast<unsigned char>(c) > 126 || static_cast<unsigned char>(c) < 32) c = '?';
      return text;
    };
    // How wide a piece of text is, in canvas pixels.
    auto width = [&](const std::string& text) -> float {
      if (pixel || !barFont_) return static_cast<float>(text.size()) * 8.0f;
      const BarText* t = barText(text);
      return t ? static_cast<float>(t->w) / scale : static_cast<float>(text.size()) * 8.0f;
    };
    auto clip = [&](std::string text, float room) {
      if (width(text) <= room) return text;
      // Character by character, never through the middle of one.
      while (!text.empty() && width(text + "~") > room) {
        std::size_t cut = text.size() - 1;
        while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
        text.erase(cut);
      }
      return text.empty() ? text : text + "~";
    };
    auto draw = [&](float x, float y, const std::string& text, Uint8 r, Uint8 g, Uint8 b) {
      if (pixel || !barFont_) {
        SDL_SetRenderDrawColor(renderer_, r, g, b, 255);
        SDL_RenderDebugText(renderer_, x, y, text.c_str());
        return;
      }
      const BarText* t = barText(text);
      if (!t) return;
      SDL_SetTextureColorMod(t->texture, r, g, b);
      SDL_SetRenderScale(renderer_, 1.0f, 1.0f);
      // Centred on the pixel font's line, so the two look the same height.
      const SDL_FRect at {x * scale, (y + line / 2.0f) * scale - t->h / 2.0f, static_cast<float>(t->w), static_cast<float>(t->h)};
      SDL_RenderTexture(renderer_, t->texture, nullptr, &at);
      SDL_SetRenderScale(renderer_, scale, scale);
    };

    SDL_SetRenderScale(renderer_, scale, scale);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, 15, 56, 15, 238);              // deep LCD green
    SDL_FRect bar {0.0f, top, vw, barH};
    SDL_RenderFillRect(renderer_, &bar);
    SDL_SetRenderDrawColor(renderer_, 48, 98, 48, 255);
    SDL_FRect rule {0.0f, top, vw, 1.0f};
    SDL_RenderFillRect(renderer_, &rule);

    const std::string state = followWanted_ ? followHeadline()
                            : st.blackout ? say("BLACKOUT")
                            : st.status == "Playing" ? "> " + say("PLAYING")
                            : st.status == "Paused" ? "|| " + say("PAUSED") : "# " + say("STOPPED");
    const std::string times = st.cue > 0 ? clock(st.position) + " / " + (st.duration > 0.0 ? clock(st.duration) : std::string("--:--.-")) : std::string();
    const std::string cue = followWanted_ && !missingCue_.empty() ? ascii(missingCue_) : st.cue > 0 ? std::to_string(st.cue) + "/" + std::to_string(st.cueCount) + "  " + ascii(st.cueName)
                                       : "-/" + std::to_string(st.cueCount);
    const float y1 = top + pad, y2 = y1 + line + gap * 2 + 2.0f;
    const float timesX = vw - pad - static_cast<float>(times.size()) * 8.0f;

    draw(pad, y1, state, 155, 188, 15);                               // bright LCD
    const float cueX = pad + width(state) + 2.0f * line;
    draw(cueX, y1, clip(cue, timesX - cueX - gap), 155, 188, 15);
    SDL_SetRenderDrawColor(renderer_, 139, 172, 15, 255);
    SDL_RenderDebugText(renderer_, timesX, y1, times.c_str());        // digits: the pixel font in any language

    // Progress, a two-pixel line between the rows.
    const float py = y1 + line + gap - 1.0f;
    SDL_SetRenderDrawColor(renderer_, 48, 98, 48, 255);
    SDL_FRect track {pad, py, vw - pad * 2, 2.0f};
    SDL_RenderFillRect(renderer_, &track);
    if (st.cue > 0 && st.duration > 0.0) {
      SDL_SetRenderDrawColor(renderer_, 155, 188, 15, 255);
      SDL_FRect done {pad, py, static_cast<float>((vw - pad * 2) * std::clamp(st.position / st.duration, 0.0, 1.0)), 2.0f};
      SDL_RenderFillRect(renderer_, &done);
    }

    // The same answer as the terminal's NEXT line: a numbered cue, or what the
    // running order will do instead (a shuffled cue, a stop after this one).
    const std::string nextWord = say("NEXT");
    const std::string next = st.next > 0 ? nextWord + " " + std::to_string(st.next) + "  " + ascii(st.nextName)
                           : !st.nextName.empty() ? nextWord + " " + ascii(st.nextName)
                                                  : nextWord + " " + say("end of the list");
    std::string right = (st.loop ? say("LOOP") + "  " : std::string()) + say("VOL") + " " + std::to_string(st.volume);
    if (st.listening) right += "  :" + std::to_string(st.port);
    const float rightX = vw - pad - width(right);
    draw(pad, y2, clip(next, rightX - pad - 16.0f), 139, 172, 15);
    draw(rightX, y2, right, 139, 172, 15);
    SDL_SetRenderScale(renderer_, 1.0f, 1.0f);
  }

  // The status bar's words in a language other than English: one texture per
  // piece of text, white (tinted when drawn), made with the shaper.
  struct BarText { SDL_Texture* texture = nullptr; int w = 0, h = 0; };
  TTF_Font* barFont_ = nullptr;
  int barFontPx_ = 0;
  std::map<std::string, BarText> barTexts_;

  void dropBarTexts() {
    for (auto& [text, t] : barTexts_) if (t.texture) SDL_DestroyTexture(t.texture);
    barTexts_.clear();
  }
  void prepareBarFont(int px) {
    px = std::max(8, px);
    if (barFont_ && barFontPx_ == px) return;
    dropBarTexts();
    if (barFont_) {
      deckboy::render::shaping::forgetFace(barFont_);
      TTF_CloseFont(barFont_);
    }
    const fs::path font = deckboy::core::Paths::dataDir() / "fonts" / "LiberationSans-Regular.ttf";
    barFont_ = TTF_OpenFont(font.string().c_str(), static_cast<float>(px));
    barFontPx_ = px;
    if (barFont_) deckboy::render::shaping::registerFace(barFont_, font.string(), static_cast<float>(px));
  }
  const BarText* barText(const std::string& text) {
    if (!barFont_ || text.empty()) return nullptr;
    if (const auto it = barTexts_.find(text); it != barTexts_.end()) return &it->second;
    if (barTexts_.size() > 96) dropBarTexts();   // the clock changes them: keep it small
    SDL_Surface* surface = deckboy::render::shaping::renderText(barFont_, text.c_str(), text.size(),
                                                                SDL_Color {255, 255, 255, 255});
    if (!surface) return nullptr;
    BarText t;
    t.texture = deckboyCreateTextureFromSurface(renderer_, surface);
    t.w = surface->w;
    t.h = surface->h;
    SDL_DestroySurface(surface);
    if (!t.texture) return nullptr;
    SDL_SetTextureBlendMode(t.texture, SDL_BLENDMODE_BLEND);
    return &(barTexts_[text] = t);
  }

  // What the boot sequence reports: the real state of this run.
  std::vector<std::pair<std::string, std::string>> bootFacts() const {
    int video = 0, stills = 0, sound = 0;
    for (const Cue& c : cues_) {
      if (c.kind == CueKind::Image) ++stills;
      else if (c.kind == CueKind::Audio) ++sound;
      else ++video;
    }
    std::string parts;
    auto add = [&](int n, const char* what) {
      if (n) parts += (parts.empty() ? "" : ", ") + std::to_string(n) + " " + what;
    };
    add(video, say("video").c_str());
    add(stills, say(stills == 1 ? "still" : "stills").c_str());
    add(sound, say("sound").c_str());
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    return {
      {"cartridge", say(cues_.size() == 1 ? "1 cue ({1})" : "{1} cues ({2})",
                        cues_.size() == 1 ? std::vector<std::string> {parts} : std::vector<std::string> {std::to_string(cues_.size()), parts})},
      {"output", say(fullscreen_ ? "display {1}, {2}x{3}, fullscreen" : "display {1}, {2}x{3}, window",
                     {std::to_string(opt_.display), std::to_string(w), std::to_string(h)})},
      {"sound", say(audio_ ? "default device" : "none, picture only")},
      {"link", listen_ != kInvalidSocket
                 ? say(opt_.remote ? ":{1} (network)" : ":{1} (this machine)", {std::to_string(opt_.port)})
                 : say("off, port {1} is taken", {std::to_string(opt_.port)})},
    };
  }

  mini::HudState hudState() const {
    mini::HudState s;
    s.version = deckboy::core::version::kVersion;
    s.status = active_ < 0 ? "Stopped" : (engine_->state() == TransportState::Playing ? "Playing" : "Paused");
    s.cue = active_ + 1;
    s.cueCount = static_cast<int>(cues_.size());
    if (active_ >= 0) s.cueName = cues_[active_].name;
    // NEXT is what the list will actually do: E ends it, a queued cue goes
    // first, and a shuffle draws at the moment it is needed.
    if (active_ >= 0 && endAfter_) {
      s.nextName = "nothing: stops after this cue";
    } else if (active_ < 0) {
      if (validIndex(selected_)) { s.next = selected_ + 1; s.nextName = cues_[static_cast<std::size_t>(selected_)].name; }
    } else {
      const int nextIndex = upcoming();
      if (nextIndex == -2) s.nextName = "a shuffled cue";
      else if (validIndex(nextIndex)) { s.next = nextIndex + 1; s.nextName = cues_[static_cast<std::size_t>(nextIndex)].name; }
    }
    s.position = active_ >= 0 ? engine_->position() : 0.0;
    s.duration = active_ >= 0 ? engine_->duration() : 0.0;
    s.volume = opt_.volume;
    s.loop = opt_.loop;
    s.blackout = blackout_;
    s.display = opt_.display;
    SDL_GetWindowSizeInPixels(window_, &s.width, &s.height);
    s.fullscreen = fullscreen_;
    s.port = opt_.port;
    s.listening = listen_ != kInvalidSocket;
    s.network = opt_.remote;
    s.controllers = static_cast<int>(clients_.size());
    s.audioLevel = engine_->programAudioLevel01();
    // The list around the selection, so a cue can be picked by eye -- or,
    // while a name is being typed after /, only the cues that match it.
    const int rows = 6;
    auto rowFor = [&](int i, bool picked) {
      const Cue& c = cues_[static_cast<std::size_t>(i)];
      const bool queued = std::find(queue_.begin(), queue_.end(), i) != queue_.end();
      s.rows.push_back({i + 1, c.name, c.duration, i == active_, picked, c.loop, queued});
    };
    if (jump_) {
      const std::vector<int> matches = jumpMatches();
      const int count = static_cast<int>(matches.size());
      const int pick = std::clamp(jumpPick_, 0, std::max(0, count - 1));
      const int first = std::clamp(pick - rows / 2, 0, std::max(0, count - rows));
      for (int k = first; k < std::min(count, first + rows); ++k) rowFor(matches[static_cast<std::size_t>(k)], k == pick);
    } else {
      const int count = static_cast<int>(cues_.size());
      const int first = std::clamp(selected_ - rows / 2, 0, std::max(0, count - rows));
      for (int i = first; i < std::min(count, first + rows); ++i) rowFor(i, i == selected_);
    }
    if (browse_) {
      s.browsing = true;
      const std::vector<int> found = browseMatches();
      const int count = static_cast<int>(found.size());
      const int pick = std::clamp(browsePick_, 0, std::max(0, count - 1));
      const int first = std::clamp(pick - rows / 2, 0, std::max(0, count - rows));
      for (int k = first; k < std::min(count, first + rows); ++k) {
        const auto& e = browseList_.entries[static_cast<std::size_t>(found[static_cast<std::size_t>(k)])];
        using Kind = deckboy::core::browse::Entry::Kind;
        s.browseRows.push_back({e.kind == Kind::Up ? mini::HudState::BrowseRow::Up
                                : e.kind == Kind::Folder ? mini::HudState::BrowseRow::Folder
                                                         : mini::HudState::BrowseRow::File,
                                e.name, k == pick});
      }
    }
    s.remaining = showRemaining_;
    s.shuffle = shuffle_;
    s.phone = phoneListen_ != kInvalidSocket;
    s.endAfter = endAfter_;
    s.glide = glideSeconds_;
    s.keysLive = keys_.active();
    s.help = help_;
    s.helpPage = helpPage_;
    s.listName = listFile_.empty() ? std::string() : listFile_.filename().string();
    s.listDirty = listDirty_;
    s.outputOn = outputOn_;
    s.soundName = soundName_;
    if (command_) s.prompt = ": " + commandText_;
    else if (browse_) {
      const std::string where = browseList_.folder.filename().empty() ? browseList_.folder.string()
                                                                      : browseList_.folder.filename().string();
      // Short enough for the panel's width: the keys are in the manual and ?.
      s.prompt = browseText_.empty()
        ? where + "/  type to narrow  ENTER add  < up  TAB path  Esc"
        : where + "/ " + browseText_ + "  (" + std::to_string(browseMatches().size()) + ")  Esc clears";
    }
    else if (jump_) {
      const std::size_t n = jumpMatches().size();
      s.prompt = "/ " + jumpText_ + "   " + std::to_string(n) + (n == 1 ? " match" : " matches") +
                 "   ENTER takes it, Esc not";
    }
    else if (!number_.empty()) s.prompt = "go to cue " + number_ + "   Enter takes it, Esc clears";
    else if (quitPending()) s.prompt = listDirty_ ? "press Q again to quit (the list has unsaved changes: W saves)"
                                                  : "press Q again to quit";
    else if (removePending()) s.prompt = "press X again to remove cue " + std::to_string(removeArmedIndex_ + 1);
    return s;
  }

  enum class Follow { Off, Connecting, Joining, Following, Lost };

  using SyncLine = deckboy::core::follow::SyncLine;
  using ClockSample = deckboy::core::follow::ClockSample;

  static bool parseSyncLine(const std::string& line, SyncLine& out) {
    return deckboy::core::follow::parseSyncLine(line, out);
  }

  static void setNonBlocking(SocketHandle sock) {
#ifdef _WIN32
    u_long on = 1;
    ioctlsocket(static_cast<SOCKET>(sock), FIONBIO, &on);
#else
    fcntl(sock, F_SETFL, fcntl(sock, F_GETFL, 0) | O_NONBLOCK);
#endif
  }

  static bool wouldBlock() {
#ifdef _WIN32
    const int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS;
#endif
  }

  void startFollowing() {
    dropFollowSocket();
    followError_.clear();
    syncCue_.clear();
    missingCue_.clear();
    seekHoldUntil_ = 0;
    seekLanding_ = false;
    seekLead_ = driftFrames_ = 0.0;
    syncSeeks_ = 0;
    std::string host = followHost_;
    while (!host.empty() && host.back() == ' ') host.pop_back();
    int port = 5510;
    const std::size_t colon = host.find(':');
    if (colon != std::string::npos) {
      const std::string digits = host.substr(colon + 1);
      port = digits.empty() || digits.size() > 5 || digits.find_first_not_of("0123456789") != std::string::npos
               ? 0 : std::atoi(digits.c_str());
      host.erase(colon);
    }
    sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (host.empty() || port <= 0 || port > 65535 || inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
      followError_ = "Type the desk's IP address, like 192.168.1.20";
      follow_ = Follow::Off;
      followWanted_ = false;
      return;
    }
    followWanted_ = true;
    followAddr_ = addr;
    connectFollow();
  }

  void connectFollow() {
    dropFollowSocket();
    const SocketHandle sock = static_cast<SocketHandle>(socket(AF_INET, SOCK_STREAM, 0));
    if (sock == kInvalidSocket) {
      followError_ = "No network socket";
      follow_ = Follow::Lost;
      followRetryAt_ = SDL_GetTicks() + 2000;
      return;
    }
    setCloseOnExec(sock);
#ifdef SO_NOSIGPIPE
    int noSigpipe = 1;
    setsockopt(sock, SOL_SOCKET, SO_NOSIGPIPE, &noSigpipe, sizeof(noSigpipe));
#endif
    setNonBlocking(sock);
    const int rc = connect(sock, reinterpret_cast<const sockaddr*>(&followAddr_), sizeof(followAddr_));
    if (rc != 0 && !wouldBlock()) {
      closeSocket(sock);
      followError_ = "Cannot reach the desk";
      follow_ = Follow::Lost;
      followRetryAt_ = SDL_GetTicks() + 2000;
      return;
    }
    followSock_ = sock;
    follow_ = Follow::Connecting;
    followSince_ = SDL_GetTicks();
  }

  void dropFollowSocket() {
    if (followSock_ != kInvalidSocket) {
      const char bye[] = "UNFOLLOW\n";
      send(followSock_, bye, static_cast<int>(sizeof(bye) - 1), kSocketSendFlags);
      closeSocket(followSock_);
    }
    followSock_ = kInvalidSocket;
    followBuffer_.clear();
    followOutput_.clear();
    clockSamples_.clear();
    clockReady_ = false;
    nextTimeProbe_ = 0;
  }

  void stopFollowing() {
    dropFollowSocket();
    followWanted_ = false;
    follow_ = Follow::Off;
    followError_.clear();
    syncCue_.clear();
    missingCue_.clear();
  }

  // The desk went quiet or the connection closed: say so, keep playing what
  // is on air (a fleet screen does not go dark because Wi-Fi blinked), and
  // try again.
  void loseDesk(const std::string& why) {
    SDL_Log("mini: sync lost (%s); last line %llu ms ago, state %s", why.c_str(),
            static_cast<unsigned long long>(SDL_GetTicks() - lastHeard_), followHeadline().c_str());
    if (followSock_ != kInvalidSocket) closeSocket(followSock_);
    followSock_ = kInvalidSocket;
    followBuffer_.clear();
    followOutput_.clear();
    clockSamples_.clear();
    clockReady_ = false;
    if (!why.empty()) followError_ = why;
    follow_ = followWanted_ ? Follow::Lost : Follow::Off;
    followRetryAt_ = SDL_GetTicks() + 2000;
  }

  bool flushFollow() {
    while (!followOutput_.empty()) {
      const int n = static_cast<int>(send(followSock_, followOutput_.data(),
                                        static_cast<int>(followOutput_.size()), kSocketSendFlags));
      if (n > 0) followOutput_.erase(0, static_cast<std::size_t>(n));
      else if (n < 0 && wouldBlock()) return true;
      else { loseDesk("Cannot send to the desk"); return false; }
    }
    return true;
  }

  bool followSend(const std::string& line) {
    if (followSock_ == kInvalidSocket) return false;
    if (followOutput_.size() + line.size() > 65536) { loseDesk("The desk is not reading"); return false; }
    followOutput_ += line;
    return flushFollow();
  }

  std::string computerName() {
    char host[256] {};
    if (gethostname(host, sizeof(host) - 1) != 0) return "Mini";
    std::string name(host);
    for (char& c : name) if (std::isspace(static_cast<unsigned char>(c))) c = '-';
    return name;
  }

  void pollFollow() {
    const Uint64 now = SDL_GetTicks();
    if (follow_ == Follow::Off) return;
    if (followSock_ == kInvalidSocket) {
      if (followWanted_ && now >= followRetryAt_) connectFollow();
      return;
    }
    if (follow_ == Follow::Connecting) {
      fd_set writable, failed;
      FD_ZERO(&writable);
      FD_ZERO(&failed);
      SocketHandle maxFd = followSock_;
      watchFd(followSock_, &writable, maxFd);
      watchFd(followSock_, &failed, maxFd);
      timeval none {0, 0};
      if (::select(selectNfds(maxFd), nullptr, &writable, &failed, &none) > 0 &&
          (readyFd(followSock_, &writable) || readyFd(followSock_, &failed))) {
        int soError = 0;
        socklen_t len = sizeof(soError);
        const int checked = getsockopt(followSock_, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soError), &len);
        if (checked != 0 || soError != 0) { loseDesk("The desk did not answer on port " + std::to_string(ntohs(followAddr_.sin_port))); return; }
        follow_ = Follow::Joining;
        followSend("FOLLOW " + computerName() + " mini fleet\n");
        nextTimeProbe_ = 0;
      } else if (now - followSince_ > 4000) {
        loseDesk("No desk at that address (is network control on?)");
        return;
      }
      return;
    }
    if (!flushFollow()) return;
    // Clock probes: quick at first, then every two seconds.
    if (now >= nextTimeProbe_) {
      if (!followSend("TIME " + std::to_string(SDL_GetTicksNS()) + "\n")) return;
      nextTimeProbe_ = now + (clockSamples_.size() < 8 ? 150 : 2000);
    }
    char buf[4096];
    for (;;) {
      const int n = static_cast<int>(recv(followSock_, buf, sizeof(buf), 0));
      if (n > 0) {
        followBuffer_.append(buf, static_cast<std::size_t>(n));
        if (followBuffer_.size() > 65536) { loseDesk("The desk sent too much"); return; }
        continue;
      }
      if (n == 0) { loseDesk("The desk closed the connection"); return; }
      if (!wouldBlock()) { loseDesk("Lost the connection to the desk"); return; }
      break;
    }
    std::size_t eol;
    while ((eol = followBuffer_.find('\n')) != std::string::npos) {
      std::string line = followBuffer_.substr(0, eol);
      followBuffer_.erase(0, eol + 1);
      if (!line.empty() && line.back() == '\r') line.pop_back();
      takeFollowLine(line);
      if (followSock_ == kInvalidSocket) return;
    }
    if (followBuffer_.size() > 65536) { loseDesk("The desk sent too much"); return; }
    // Read the clock again: a line just taken set lastHeard_ after `now`
    // was read, and `now - lastHeard_` would wrap to a huge number -- which
    // dropped a working connection as "the desk went quiet".
    const Uint64 after = SDL_GetTicks();
    const Uint64 heard = std::max(lastHeard_, followSince_);
    const Uint64 quiet = after > heard ? after - heard : 0;
    if (follow_ == Follow::Following && quiet > 1000) {
      follow_ = Follow::Lost;   // the 4 Hz heartbeat stopped
    }
    if ((follow_ == Follow::Lost || follow_ == Follow::Joining) && quiet > 6000) {
      loseDesk(follow_ == Follow::Joining ? "The desk did not take FOLLOW" : "The desk went quiet");
    }
  }

  void takeFollowLine(const std::string& line) {
    const Uint64 now = SDL_GetTicks();
    if (line.rfind("OK FOLLOW", 0) == 0) {
      follow_ = Follow::Following;
      followError_.clear();
      lastHeard_ = now;
      return;
    }
    if (line.rfind("ERR FOLLOW", 0) == 0) {
      // Usually "this desk is not leading": keep asking, the operator may turn it on.
      const std::size_t colon = line.find(": ");
      loseDesk(colon == std::string::npos ? line : "Desk: " + line.substr(colon + 2));
      followRetryAt_ = now + 2000;
      return;
    }
    if (line.rfind("OK TIME: ", 0) == 0) {
      std::istringstream in(line.substr(9));
      Uint64 sent = 0, desk = 0;
      if (in >> sent >> desk && sent) {
        const Uint64 back = SDL_GetTicksNS();
        if (back >= sent) {
          ClockSample c;
          c.rtt = back - sent;
          c.offset = static_cast<Sint64>(desk) - static_cast<Sint64>(sent + c.rtt / 2);
          clockSamples_.push_back(c);
          if (clockSamples_.size() > 8) clockSamples_.erase(clockSamples_.begin());
          // The sample with the shortest round trip has the least room for error.
          const ClockSample* best = &clockSamples_.front();
          for (const ClockSample& k : clockSamples_) if (k.rtt < best->rtt) best = &k;
          clockOffset_ = best->offset;
          clockRtt_ = best->rtt;
          clockReady_ = clockSamples_.size() >= 3;
        }
      }
      return;
    }
    SyncLine sync;
    if (parseSyncLine(line, sync)) {
      lastHeard_ = now;
      if (follow_ != Follow::Following && follow_ != Follow::Off) follow_ = Follow::Following;
      if (clockReady_) applySync(sync);
    }
  }

  Uint64 deskNowNs() const {
    return static_cast<Uint64>(static_cast<Sint64>(SDL_GetTicksNS()) + clockOffset_);
  }

  static std::string lowerStem(const std::string& path) {
    std::string stem = dbfs::path(path).stem().string();
    for (char& c : stem) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return stem;
  }

  static std::string lower(std::string t) {
    for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return t;
  }

  // This Mini's copy of the desk's cue: the same id (the same show file on
  // both), else the same media (a file of the same name, the same generator),
  // else the same cue name.
  int localCueFor(const SyncLine& sync) const {
    for (std::size_t i = 0; i < cues_.size(); ++i) if (cues_[i].id == sync.cue) return static_cast<int>(i);
    if (!sync.file.empty()) {
      const bool pattern = sync.file.rfind("pattern://", 0) == 0;
      const std::string want = lower(pattern ? sync.file : dbfs::path(sync.file).filename().string());
      for (std::size_t i = 0; i < cues_.size(); ++i) {
        const std::string& path = cues_[i].path;
        if (path.empty()) continue;
        const std::string have = lower(pattern ? path : dbfs::path(path).filename().string());
        if (have == want) return static_cast<int>(i);
      }
      // Also accept a locally renamed copy whose cue name is the file stem.
      if (!pattern) {
        const std::string stem = lowerStem(sync.file);
        for (std::size_t i = 0; i < cues_.size(); ++i) if (lower(cues_[i].name) == stem) return static_cast<int>(i);
      }
    }
    if (!sync.name.empty()) {
      const std::string want = lower(sync.name);
      for (std::size_t i = 0; i < cues_.size(); ++i) if (lower(cues_[i].name) == want) return static_cast<int>(i);
      for (std::size_t i = 0; i < cues_.size(); ++i) {
        if (!cues_[i].path.empty() && lowerStem(cues_[i].path) == lowerStem(sync.name)) return static_cast<int>(i);
      }
    }
    return -1;
  }

  void applySync(const SyncLine& sync) {
    const Uint64 now = SDL_GetTicks();
    if (sync.cue == "-") {
      if (active_ >= 0) { engine_->clear(); active_ = -1; }
      syncCue_ = "-";
      missingCue_.clear();
      blackout_ = sync.state == "black";
      return;
    }
    if (sync.cue != syncCue_ || !missingCue_.empty() || active_ < 0) {
      syncCue_ = sync.cue;
      const int local = localCueFor(sync);
      if (local < 0) {
        // Never show the wrong picture: go dark and say which cue is missing.
        missingCue_ = !sync.name.empty() ? sync.name : !sync.file.empty() ? sync.file : "cue " + std::to_string(sync.num);
        if (active_ >= 0) { engine_->clear(); active_ = -1; }
        return;
      }
      missingCue_.clear();
      active_ = local;
      stopped_ = false;
      atEnd_ = false;
      abA_ = abB_ = -1.0;
      loadSubtitlesFor(cues_[static_cast<std::size_t>(local)]);
      Cue& c = cues_[static_cast<std::size_t>(local)];
      speed_ = sync.speed >= 0.25 && sync.speed <= 4.0 ? sync.speed : 1.0;
      c.playbackSpeed = speed_;
      const TransitionStyle style = deckboy::core::utils::parseTransitionStyleToken(sync.transStyle);
      const double fade = style == TransitionStyle::Cut ? 0.0 : std::max(0.0, sync.transSeconds);
      engine_->loadCue(&c, sync.state == "playing" || sync.state == "black", fade,
                       fade > 0 ? TransitionStyle::Crossfade : TransitionStyle::Cut);
      selected_ = std::min(local + 1, static_cast<int>(cues_.size()) - 1);
      seekHoldUntil_ = 0;
    }
    blackout_ = sync.state == "black";
    if (active_ < 0 || !missingCue_.empty()) return;
    const Cue& c = cues_[static_cast<std::size_t>(active_)];
    const bool playing = sync.state == "playing" || sync.state == "black";
    if (!playing && engine_->state() == TransportState::Playing) engine_->pause();
    if (playing && engine_->state() != TransportState::Playing) engine_->play();
    if (std::isfinite(sync.speed) && sync.speed >= 0.25 && sync.speed <= 4.0 && std::abs(speed_ - sync.speed) > 0.001) setSpeed(sync.speed);
    if (c.kind != CueKind::Video && c.kind != CueKind::Audio && c.kind != CueKind::Pattern) return;
    // Where the desk is now: its position when it wrote the line, plus the
    // time since in the desk's own clock.
    double expected = sync.pos;
    if (playing) {
      const double since = static_cast<double>(static_cast<Sint64>(deskNowNs() - sync.at)) / 1e9;
      expected += std::max(0.0, since) * (sync.speed > 0 ? sync.speed : 1.0);
    }
    const double in = 0.0, out = engine_->duration();
    if (out <= in) return;
    if (expected > out && c.loop && out > in) expected = in + std::fmod(expected - in, out - in);
    expected = std::clamp(expected, in, out);
    const double frame = (c.fps > 0.0 ? 1.0 / c.fps : 1.0 / 30.0);
    const double drift = engine_->position() - expected;
    driftFrames_ = drift / frame;
    if (now < seekHoldUntil_) return;   // a seek is still landing
    // The first look after a playing seek says how late it landed: learn
    // that, so the next seek aims ahead by as much (a phone's decoder takes
    // longer to land than a desk's, and each phone differs).
    if (seekLanding_ && playing && std::fabs(drift) < 0.5) {
      seekLead_ = std::clamp(seekLead_ - 0.7 * drift, 0.0, 0.5);
    }
    seekLanding_ = false;
    if (std::fabs(drift) > 2.0 * frame) {
      engine_->seek(expected + (playing ? seekLead_ : 0.0));
      seekHoldUntil_ = now + 600;   // let the decoder land before judging again
      seekLanding_ = playing;
      ++syncSeeks_;
    }
  }

  bool followLocked() {
    if (!followWanted_) return false;
    hud_.log(say("The desk has GO while following. SYNC STOP to stop following."));
    return true;
  }

  std::string followHeadline() const {
    if (follow_ == Follow::Lost) return deckboy::core::i18n::translate("LOST");
    if (!missingCue_.empty()) return deckboy::core::i18n::translate("MISSING CUE");
    return deckboy::core::i18n::translate("FOLLOWING");
  }

  std::string syncStatusFields() const {
    const char* names[] = {"off", "connecting", "joining", "following", "lost"};
    std::ostringstream o;
    o << std::fixed << std::setprecision(2);
    o << "follow=" << names[static_cast<int>(follow_)] << " desk=" << (followHost_.empty() ? "-" : followHost_)
      << " clock=" << (clockReady_ ? "ok" : "no") << " offset_ms=" << static_cast<double>(clockOffset_) / 1e6
      << " rtt_ms=" << static_cast<double>(clockRtt_) / 1e6 << " drift_frames=" << driftFrames_
      << " seeks=" << syncSeeks_ << " cue=" << (syncCue_.empty() ? "-" : syncCue_)
      << " missing=\"" << missingCue_ << "\" error=\"" << followError_ << "\"";
    return o.str();
  }

  Follow follow_ = Follow::Off;
  bool followWanted_ = false;
  std::string followHost_, followError_, followBuffer_, followOutput_;
  sockaddr_in followAddr_ {};
  SocketHandle followSock_ = kInvalidSocket;
  Uint64 followSince_ = 0, followRetryAt_ = 0, lastHeard_ = 0, nextTimeProbe_ = 0, seekHoldUntil_ = 0;
  std::vector<ClockSample> clockSamples_;
  Sint64 clockOffset_ = 0;
  Uint64 clockRtt_ = 0;
  bool clockReady_ = false;
  std::string syncCue_, missingCue_;
  double driftFrames_ = 0.0, seekLead_ = 0.0;
  int syncSeeks_ = 0;
  bool seekLanding_ = false;

  mini::Hud hud_;
  Options opt_;
  std::vector<Cue> cues_;
  SDL_Window* window_ = nullptr;
  SDL_Renderer* renderer_ = nullptr;
  SDL_AudioStream* audio_ = nullptr;
  std::unique_ptr<MediaEngine> engine_;
  // the pattern worker (see serviceAnimatedPattern)
  std::thread genThread_;
  std::mutex genLock_;
  std::condition_variable genCv_;
  bool genQuit_ = false, genHaveJob_ = false, genBusy_ = false, genReady_ = false;
  Cue genCue_;
  std::string genCueId_;
  double genTime_ = 0;
  int genW_ = 0, genH_ = 0;
  std::uint64_t genTake_ = 0;
  DecodedFrame genOut_, genSpare_;
  SocketHandle listen_ = kInvalidSocket;
  std::vector<Client> clients_;
  // -- phone control (see "Phone control") --
  SocketHandle phoneListen_ = kInvalidSocket;
  std::vector<PhoneClient> phoneClients_;
  mini::phone::Pairing pairing_;
  bool cardUp_ = false;
  bool cardBoot_ = false;              // the show waits for the start card
  std::chrono::steady_clock::time_point cardUntil_ {};
  std::string cardQrText_;
  int cardQrSize_ = 0;
  std::vector<bool> cardQrModules_;
  std::string badgeText_;
  std::chrono::steady_clock::time_point badgeUntil_ {};
  std::string lanAddress_;
  Uint64 lanCheckedMs_ = 0;
  std::string ownLocalName_;
  int selected_ = 0;
  int active_ = -1;
  bool stopped_ = true;
  bool blackout_ = false;
  bool fullscreen_ = false;
  bool overlay_ = false;
  mini::TerminalKeys keys_;
  std::string number_;                 // a cue number being typed
  bool command_ = false;               // the : command line is open
  std::string commandText_;
  std::vector<std::string> history_;
  int historyAt_ = 0;
  bool help_ = false;
  std::chrono::steady_clock::time_point quitArmedAt_ {};
  std::size_t nextId_ = 1;
  int helpPage_ = 0;
  std::string snapPath_;
  // -- what mpv does that a show player should too --
  bool muted_ = false;
  // Smoothness, as the output saw it: new frames put on screen, and frames the
  // clip had that never reached it (a gap in the display-order index). mpv's
  // frame-drop-count is the number to compare with on weak hardware.
  std::uint64_t framesShown_ = 0;
  std::uint64_t presents_ = 0;   // SDL presents made (the video layer waits for the screen to be lit)
  std::uint64_t framesSkipped_ = 0;
  std::uint64_t lastShownIndex_ = static_cast<std::uint64_t>(-1);
  double speed_ = 1.0;               // for every cue, the way mpv's carries over
  double abA_ = -1.0;                  // A-B loop points on the live cue, seconds
  double abB_ = -1.0;
  // Subtitles: every sidecar found beside the live cue's file, and which one
  // is shown (-1 none). Found again at each take, the way mpv looks.
  std::vector<std::pair<std::string, deckboy::core::SubtitleTrack>> subTracks_;
  int subIndex_ = -1;
  bool subsWanted_ = true;             // the operator has not switched them off
  TTF_Font* subFont_ = nullptr;
  int subFontPx_ = 0;
  SDL_Texture* subTex_ = nullptr;
  std::string subTexText_;
  // Subtitles INSIDE the file are pulled out in the background: ffmpeg has to
  // read the whole file for them, which on a film takes seconds the picture
  // must not wait for. They join the list when they arrive.
  std::future<std::vector<std::pair<std::string, deckboy::core::SubtitleTrack>>> embeddedSubs_;
  std::string embeddedFor_;
  // A job still running when the next cue is taken is parked here, not waited
  // for: assigning over a std::async future blocks until it finishes.
  std::vector<std::future<std::vector<std::pair<std::string, deckboy::core::SubtitleTrack>>>> parkedSubJobs_;
  std::string openArmedPath_;
  std::chrono::steady_clock::time_point openArmedAt_ {};
  bool atEnd_ = false;                 // a held list has played its last cue
  fs::path listFile_;                  // where the list was opened from / saved to
  bool listDirty_ = false;
  bool outputOn_ = true;
  std::string soundName_;
  std::chrono::steady_clock::time_point removeArmedAt_ {};
  int removeArmedIndex_ = -1;

  // ── The running order's habits, after Winamp's ──
  std::vector<int> queue_;             // N: cues to play next, in order, ahead of the list
  bool endAfter_ = false;              // E: stop when the cue on air finishes
  bool shuffle_ = false;               // Z: the list in a random order...
  std::vector<int> shuffleBag_;        // ...none twice until every cue has played
  std::mt19937 rng_ {std::random_device {}()};
  bool showRemaining_ = false;         // C: the clock counts down instead of up
  double glideSeconds_ = 0.0;          // G: crossfade between cues; 0 is a cut
  deckboy::core::WatchFolder watch_ {playable};   // Shift+W, --watch, WATCH
  std::string watchDir_;               // the folder last watched, for Shift+W
  bool jump_ = false;                  // /: typing narrows the list
  std::string jumpText_;
  int jumpPick_ = 0;                   // which of the matches Enter takes
  // A: the media browser (core/media_browser.hpp, shared with the desk's).
  bool browse_ = false;
  deckboy::core::browse::Listing browseList_;
  std::string browseText_;             // typing narrows the folder
  int browsePick_ = 0;                 // among the matches
  std::string browseFolder_;           // where A opens next: the last folder browsed
};

}  // namespace

int main(int argc, char** argv) {
  Options options = parseArgs(argc, argv);
  std::vector<Cue> cues = buildPlaylist(options);
  // Mini can start empty (see parseArgs), but files NAMED that hold nothing
  // playable are still an error: a script or a shortcut asked for them, and
  // an empty window would hide the mistake. A watch folder can start empty:
  // what arrives is the list.
  if (cues.empty() && !options.inputs.empty() && options.watch.empty()) {
    std::cerr << "deckboy-mini: nothing to play\n";
    return 2;
  }
#ifdef _WIN32
  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    std::cerr << "deckboy-mini: networking failed to start\n";
    return 1;
  }
#endif
  std::signal(SIGINT, [](int) { gQuit = true; });
  std::signal(SIGTERM, [](int) { gQuit = true; });
  const int code = Mini(std::move(options), std::move(cues)).run();
#ifdef _WIN32
  WSACleanup();
#endif
  return code;
}
