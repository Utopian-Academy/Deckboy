// ============================================================================
// pocket_remote.ipp — Pocket's remote control, and Pocket following a desk.
//
// The desk's line protocol on Pocket's own port (MENU > PHONE > REMOTE
// CONTROL, with its passphrase and private-address rule), and SYNC: following
// a desk's clock and cues, fetching its media and sending it Pocket's list.
//
// Part of class Pocket — included inside the class body by pocket_main.cpp,
// at the place this code used to stand. Do NOT compile it separately.
// ============================================================================

  // -- The remote: the desk's protocol --
  //
  // One line in, one reply out: OK <VERB>, ERR <VERB>: <why>, or the STATUS
  // report, the same shapes the desk and Mini use, so a client written for
  // either drives Pocket as deck 1.

  // A client on the phone itself (adb forward, an app) is trusted; one from
  // the network sends AUTH <passphrase> first, as Companion does to the desk.
  struct RemoteClient { SocketHandle socket; std::string buffer; bool authed = true; bool local = false; int fails = 0; };

  // -- REMOTE CONTROL FROM THE NETWORK (MENU > PHONE > REMOTE CONTROL) --
  //
  // Off the network unless asked for (security check 2026-11-25: it answered
  // anyone on the Wi-Fi). FROM THE NETWORK listens on every address, takes
  // private LAN and Tailscale addresses only, and wants the passphrase
  // (8 or more characters) before any command. Saved in pocket_remote.txt.
  std::string remoteFile() const {
    const char* state = SDL_getenv("DECKBOY_STATE_DIR");
    return std::string(state ? state : ".") + "/pocket_remote.txt";
  }

  void loadRemoteSettings() {
    size_t n = 0;
    char* saved = static_cast<char*>(SDL_LoadFile(remoteFile().c_str(), &n));
    if (!saved) return;
    std::istringstream in(std::string(saved, n));
    SDL_free(saved);
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.rfind("pass\t", 0) == 0) remotePass_ = line.substr(5);
      if (line == "network\t1") remoteNetwork_ = true;
    }
    if (remotePass_.size() < 8) remoteNetwork_ = false;
  }

  void saveRemoteSettings() {
    const std::string text = std::string("network\t") + (remoteNetwork_ ? "1" : "0") + "\npass\t" + remotePass_ + "\n";
    SDL_SaveFile(remoteFile().c_str(), text.data(), text.size());
  }

  void openRemotePort() {
    for (RemoteClient& c : clients_) closeSocket(c.socket);
    clients_.clear();
    if (listen_ != kInvalidSocket) closeSocket(listen_);
    listen_ = createBoundSocket(SOCK_STREAM, ownPort(), true, !remoteNetwork_);
    if (listen_ == kInvalidSocket) SDL_Log("pocket: remote port %d is taken; remote control is off", ownPort());
    else SDL_Log("pocket: remote control %s", remoteNetwork_ ? "from the network" : "on this phone only");
  }

  // ON | OFF: a passphrase of 8 or more is needed for ON.
  bool setRemoteNetwork(bool on) {
    if (on && remotePass_.size() < 8) return false;
    if (on == remoteNetwork_) return true;
    remoteNetwork_ = on;
    saveRemoteSettings();
    reopenRemote_ = true;   // after the replies in hand are sent (pollRemote)
    return true;
  }

  static bool remotePeerAllowed(std::uint32_t ip) {
    return (ip >> 24) == 127 || (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8 ||
           (ip >> 22) == (0x64400000u >> 22);   // 100.64/10: Tailscale
  }

  std::string remoteAddressText() const {
    const std::string ip = privateLanIPv4Address();
    return ip.empty() ? std::string("no Wi-Fi") : ip + ":" + std::to_string(ownPort());
  }

  void beginPassEdit() {
    passEditing_ = true;
    passDraft_ = remotePass_;
    SDL_StartTextInput(window_);
  }

  void endPassEdit(bool keep) {
    if (!passEditing_) return;
    passEditing_ = false;
    SDL_StopTextInput(window_);
    if (!keep) return;
    if (passDraft_.size() < 8) {
      notice_ = "The passphrase needs 8 or more characters";
      noticeUntil_ = SDL_GetTicks() + 3000;
      return;
    }
    remotePass_ = passDraft_;
    saveRemoteSettings();
    if (wantNetworkAfterPass_) setRemoteNetwork(true);
    wantNetworkAfterPass_ = false;
  }

  void pollRemote() {
    if (reopenRemote_) {
      reopenRemote_ = false;
      openRemotePort();
    }
    if (listen_ == kInvalidSocket) return;
    fd_set readable;
    FD_ZERO(&readable);
    SocketHandle maxFd = listen_;
    watchFd(listen_, &readable, maxFd);
    for (RemoteClient& c : clients_) watchFd(c.socket, &readable, maxFd);
    timeval none {0, 0};
    if (::select(selectNfds(maxFd), &readable, nullptr, nullptr, &none) <= 0) return;
    if (readyFd(listen_, &readable)) {
      sockaddr_in from {};
      socklen_t len = sizeof(from);
      SocketHandle sock = static_cast<SocketHandle>(accept(listen_, reinterpret_cast<sockaddr*>(&from), &len));
      const std::uint32_t ip = ntohl(from.sin_addr.s_addr);
      if (sock != kInvalidSocket && clients_.size() < 16 && (remotePeerAllowed(ip) && (remoteNetwork_ || (ip >> 24) == 127))) {
        RemoteClient c {sock, {}};
        c.local = (ip >> 24) == 127;    // on the phone itself (adb forward, an app)
        c.authed = c.local;
        clients_.push_back(c);
      } else if (sock != kInvalidSocket) {
        closeSocket(sock);
      }
    }
    for (std::size_t i = 0; i < clients_.size();) {
      RemoteClient& c = clients_[i];
      bool alive = true;
      if (readyFd(c.socket, &readable)) {
        char buf[2048];
        const int n = static_cast<int>(recv(c.socket, buf, sizeof(buf), 0));
        if (n <= 0) alive = false;
        else c.buffer.append(buf, static_cast<std::size_t>(n));
        std::size_t eol;
        while (alive && (eol = c.buffer.find('\n')) != std::string::npos) {
          std::string line = c.buffer.substr(0, eol);
          c.buffer.erase(0, eol + 1);
          if (!line.empty() && line.back() == '\r') line.pop_back();
          if (deckboy::core::isHttpRequestLine(line)) { alive = false; break; }   // a web page, not a controller
          std::string answer;
          const bool isAuth = line.size() >= 4 && (line.compare(0, 4, "AUTH") == 0 || line.compare(0, 4, "auth") == 0) &&
                              (line.size() == 4 || line[4] == ' ');
          if (isAuth) {
            const std::string given = line.size() > 5 ? line.substr(5) : std::string();
            if (c.authed || (!remotePass_.empty() && given == remotePass_)) {
              c.authed = true;
              c.fails = 0;
              answer = "OK AUTH\n";
            } else {
              answer = "ERR AUTH: wrong passphrase\n";
              if (++c.fails >= 5) alive = false;
            }
          } else if (!c.authed) {
            answer = "ERR AUTH: send AUTH <passphrase> first\n";
          } else {
            remoteCallerLocal_ = c.local;
            answer = remoteCommand(line);
            remoteCallerLocal_ = false;
          }
          if (!answer.empty()) send(c.socket, answer.data(), static_cast<int>(answer.size()), kSocketSendFlags);
        }
        if (c.buffer.size() > 65536) alive = false;
      }
      if (alive) { ++i; continue; }
      closeSocket(c.socket);
      clients_.erase(clients_.begin() + static_cast<std::ptrdiff_t>(i));
    }
  }

  std::string remoteCommand(const std::string& raw) {
    std::istringstream in(raw);
    std::string verb;
    in >> verb;
    for (char& ch : verb) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    std::string rest;
    std::getline(in, rest);
    while (!rest.empty() && rest.front() == ' ') rest.erase(rest.begin());
    auto ok = [&] { return "OK " + verb + "\n"; };
    auto err = [&](const std::string& why) { return "ERR " + verb + ": " + why + "\n"; };
    const int count = static_cast<int>(cues_.size());
    auto cueNumber = [&](int& out) {
      char* end = nullptr;
      const long n = std::strtol(rest.c_str(), &end, 10);
      if (end == rest.c_str() || n < 1 || n > count) return false;
      out = static_cast<int>(n) - 1;
      return true;
    };
    if (verb.empty()) return "";
    if (verb == "PING") return ok();
    if (verb == "HELP") {
      return "OK HELP\nPocket answers: PING STATUS GO BACK TAKE <n> SELECT <n> NEXT PREV PLAY PAUSE STOP\n"
             "SEEK <seconds|+s|-s> SEEKPOS <seconds> BLACK [ON|OFF] VOLUME <0-100> MUTE DECK 1 SKIP SKIPBACK\n"
             "SHUFFLE LOOP ENDAFTER [ON|OFF|TOGGLE] CROSSFADE <s> QUEUE <n>|CLEAR RENAME <n> <name>\n"
             "DIRECTION <n> FORWARD|REVERSE|BOUNCE SHELL <name>|FLAT SNAP <file.bmp>\n"
             "TBAR [HOLD|MOVE <seconds>|RUN] LANGUAGE [<code>|PHONE] PLACE <cue> SHOW TOUR\n"
             "AREA [L T R B | MIRROR H|V ON|OFF | TURN 0|90|180|270 | MATTE OFF|16:9|4:3|2.39:1|1.85:1|1:1|9:16 [opacity 0-1] | DELAY 0-5000 | RESET]\n"
             "SYNC FOLLOW <desk> [BACKUP|OUTPUT] SYNC STOP SYNC STATUS SYNC DRILL SYNC LIVE SYNC REARM SYNC TAKEOVER <ms>\n"
             "SENSORS [TILT|TURN|SHAKE|MIC <0..1> | LIVE] VALUE <cue> <number>\n"
             "NDI [STATUS] | ON | OFF | NAME <name> | SIZE 720|1080|NATIVE | LIBRARY <path> | REMOVE\n"
             "LFO <cue> <number> ON|OFF [sine|tri|saw|ramp|square|steps|sound|tilt|turn|shake|mic] [Hz] [depth %]\n";
    }
    if (verb == "SENSORS") {
      if (!remoteCallerLocal_) return err("local connections only");
      std::istringstream args(rest);
      std::string source, extra;
      args >> source;
      source = upper(source);
      if (source == "LIVE") {
        if (args >> extra) return err("SENSORS LIVE");
        sensorOverride_ = false;
        sensorValues_ = {0.5f, 0.5f, 0.0f, 0.0f};
        sensorTurn_ = 0;
        sensorTiltTarget_ = 0.5f;
      } else if (!source.empty()) {
        const int slot = source == "TILT" ? 0 : source == "TURN" ? 1 : source == "SHAKE" ? 2 : source == "MIC" ? 3 : -1;
        float value = 0;
        if (slot < 0 || !(args >> value) || !std::isfinite(value) || value < 0 || value > 1 || (args >> extra))
          return err("SENSORS [TILT|TURN|SHAKE|MIC <0..1> | LIVE]");
        sensorOverride_ = true;
        sensorValues_[static_cast<std::size_t>(slot)] = value;
      }
      if (!source.empty()) deckboy::effects::publishPhoneLfo(sensorValues_[0], sensorValues_[1], sensorValues_[2], sensorValues_[3]);
      std::ostringstream out;
      out << "OK SENSORS mode=" << (sensorOverride_ ? "test" : "live")
          << " tilt=" << sensorValues_[0] << " turn=" << sensorValues_[1]
          << " shake=" << sensorValues_[2] << " mic=" << sensorValues_[3]
          << " recording=" << (mic_ ? 1 : 0) << "\n";
      return out.str();
    }
    // Read a source number after the same modulation used by its renderer.
    if (verb == "VALUE") {
      std::istringstream args(rest);
      int n = 0;
      std::string key, extra;
      if (!(args >> n >> key) || n < 1 || n > count || (args >> extra)) return err("VALUE <cue> <number>");
      const Cue& base = cues_[static_cast<std::size_t>(n - 1)];
      if (!deckboy::params::generalParamLfoKind(base)) return err("VALUE supports general source numbers");
      Cue evaluated = base;
      const auto clockSample = deckboy::effects::readLfoClock();
      deckboy::params::applyParamLfos(evaluated, clockSample.seconds, clockSample.beats, clockSample.audio01);
      for (const auto& row : deckboy::params::paramRowsForCue(base)) {
        std::string name = upper(row.key);
        for (char& ch : name) if (ch == ' ') ch = '_';
        if (name != upper(key)) continue;
        double value = 0;
        if (!deckboy::params::readNumericParam(evaluated, row.id, value)) break;
        std::ostringstream out;
        out << "OK VALUE " << name << "=" << value << "\n";
        return out.str();
      }
      return err("unknown source number");
    }
    if (verb == "STATUS" || verb == "STATE") return remoteStatus();
    if (verb == "DECK") return rest.empty() || rest == "1" ? ok() : err("Pocket has one deck");
    // Playing the list (Mini's verbs, so one Companion page drives both).
    auto onOff = [&](bool current, bool& out) {
      std::string a = rest;
      for (char& ch : a) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      if (a == "ON") out = true;
      else if (a == "OFF") out = false;
      else if (a.empty() || a == "TOGGLE") out = !current;
      else return false;
      return true;
    };
    if (verb == "VIEW") {   // VIEW HOME | MENU <ADD|OUT|LIST|SYNC|SKIN|SHOW|SONG> | SHEET <cue>: what the screen shows
      std::istringstream args(rest);
      std::string what, arg;
      args >> what >> arg;
      for (char& ch : what) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      for (char& ch : arg) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      if (what == "HOME") { menuOpen_ = false; sheet_ = -1; phoneFull_ = false; return ok(); }
      if (what == "FULL") { menuOpen_ = false; sheet_ = -1; phoneFull_ = true; ghostUntil_ = SDL_GetTicks() + 3500; return ok(); }
      if (what == "MENU") {
        const char* tabs[] = {"SOURCES", "OUTPUT", "LIST", "SYNC", "PHONE", "SHOW"};
        menuTab_ = -1;   // MENU alone: the tiles
        for (int t = 0; t < 6; ++t) if (arg == tabs[t]) menuTab_ = t;
        if (arg == "SONG") menuTab_ = 10;
        if (arg == "ADD") menuTab_ = 0;
        if (arg == "OUT") menuTab_ = 1;
        if (arg == "SKIN") menuTab_ = 4;
        if (arg == "ABOUT") menuTab_ = 6;
        if (arg == "MAP") menuTab_ = 9;
        if (arg == "AREA") menuTab_ = 11;
        if (arg == "AVSYNC") menuTab_ = 12;
        menuOpen_ = true;
        sheet_ = -1;
        phoneFull_ = false;
        return ok();
      }
      if (what == "SHEET") {
        const int n = std::atoi(arg.c_str());
        if (n < 1 || n > count) return err("no cue " + arg);
        openSheet(n - 1);
        phoneFull_ = false;
        std::string pg;
        args >> pg;
        for (char& ch : pg) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        if (pg == "SET") page_ = Page::Source;
        else if (pg == "PLACE") page_ = Page::Place;
        else if (pg == "LOOK") page_ = Page::Look;
        else if (pg == "SOUND") page_ = Page::Sound;
        else if (pg == "FX") page_ = Page::Fx;
        else if (pg == "CALC" && !sliders_.empty()) {   // CALC [label]: that number's panel (the page drawn last), else the first
          std::string which;
          args >> which;
          for (char& ch : which) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
          const Slider* pick = &sliders_.front();
          for (const auto& sl : sliders_) if (!which.empty() && sl.spec.label == which) pick = &sl;
          if (!which.empty() && pick->spec.label != which) return err("no number " + which + " on this page");
          openCalc(pick->spec);
        }
        // the rotation's oscillator, opened as a tap on its ~ opens it (setting
        // the slot alone left the panel pointing at nothing)
        else if (pg == "LFO") { page_ = Page::Place; openLfo(kGeoLfoRotation); }
        return ok();
      }
      return err("VIEW HOME, VIEW MENU <tab> or VIEW SHEET <cue>");
    }
    if (verb == "SHOW") {   // SHOW SAVE [name] | SHOW OPEN <name or path> | SHOW NEW | SHOW PLAYLIST <n> | SHOW LIST
      std::istringstream a(rest);
      std::string sub;
      a >> sub;
      std::string arg;
      std::getline(a, arg);
      while (!arg.empty() && arg.front() == ' ') arg.erase(arg.begin());
      for (char& ch : sub) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      if (sub == "SAVE") { if (arg.empty()) { if (showFile_.empty()) return err("SHOW SAVE <name>: not saved yet"); saveShow(); } else saveShowAs(arg); return ok(); }
      if (sub == "OPEN") {
        if (arg.empty()) return err("SHOW OPEN <name>");
        std::string path = arg.find_first_of("/\\") != std::string::npos ? arg : joinPath(showsDir_, endsWithNoCase(arg, ".deckboy") ? arg : arg + ".deckboy");
        openShow(path);
        return ok();
      }
      if (sub == "NEW") { newShow(); return ok(); }
      if (sub == "TOUR") { loadTour(); return ok(); }   // the demo (MENU > SHOW > OPEN > TOUR OF TRICKS)
      if (sub == "PLAYLIST") {
        // SHOW PLAYLIST NEW [name] | RENAME <name> | DELETE | <n>
        const std::string first = upper(arg.substr(0, arg.find(' ')));
        const std::string rest2 = arg.find(' ') == std::string::npos ? std::string() : arg.substr(arg.find(' ') + 1);
        if (first == "NEW") { newPlaylist(); if (!rest2.empty()) renamePlaylist(rest2); return ok(); }
        if (first == "RENAME") { if (rest2.empty()) return err("SHOW PLAYLIST RENAME <name>"); renamePlaylist(rest2); return ok(); }
        if (first == "DELETE") { if (show_.decks.size() < 2) return err("the last playlist stays"); deletePlaylist(); return ok(); }
        const int n = std::atoi(arg.c_str());
        if (n < 1 || n > static_cast<int>(show_.decks.size())) return err("SHOW PLAYLIST <1.." + std::to_string(show_.decks.size()) + ">");
        show_ = currentShow();
        takePlaylist(n - 1);
        return ok();
      }
      if (sub == "LIST") {
        std::string out = "OK SHOW";
        for (const std::string& f : savedShows()) out += " | " + f.substr(f.find_last_of("/\\") + 1);
        return out + "\n";
      }
      return err("SHOW SAVE|OPEN|NEW|PLAYLIST|LIST");
    }
    if (verb == "AREA") return remoteArea(rest);
    // AVSYNC [ON|OFF|RESET|CALIBRATE [OFF]]: the A/V SYNC reading; ON measures
    // with the page shut, CALIBRATE takes this input's own offset off.
    if (verb == "AVSYNC") {
      std::istringstream args(rest);
      std::string sub, how;
      args >> sub >> how;
      for (char& ch : sub) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      for (char& ch : how) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      if (sub == "ON") { avSyncArmed_ = true; return ok(); }
      if (sub == "OFF") { avSyncArmed_ = false; return ok(); }
      if (sub == "RESET") { resetAvSync(); return ok(); }
      if (sub == "CALIBRATE") {
        if (how == "OFF") { setAvSyncCalibration(0.0); return ok(); }
        if (!avSync_.calibrate()) return err("needs five readings first");
        setAvSyncCalibration(avSync_.calibration());
        return ok();
      }
      if (!sub.empty()) return err("AVSYNC [ON|OFF|RESET|CALIBRATE [OFF]]");
      if (!avSyncWas_) return err("closed: AVSYNC ON or MENU > OUTPUT > A/V SYNC opens it");
      return "OK AVSYNC " + avSync_.status(1, SDL_GetTicksNS()) +
             (avSyncMode_ == 2 ? " source=room" : avSyncSelfCheck() ? " source=self-check" : " source=feed") + "\n";
    }
    if (verb == "MAP") {   // MAP ON|OFF|RESET | MAP TL|TR|BR|BL <dx> <dy> (output pixels)
      std::istringstream a(rest);
      std::string what;
      a >> what;
      for (char& ch : what) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      if (what == "ON" || what == "OFF") { mapOutput().warpEnabled = what == "ON"; mapOutput().warpMode = "perspective"; return ok(); }
      if (what == "RESET") { for (int k = 0; k < 4; ++k) { *mapCorner(k, false) = 0; *mapCorner(k, true) = 0; } return ok(); }
      static const char* kC[4] = {"TL", "TR", "BR", "BL"};
      for (int k = 0; k < 4; ++k) {
        if (what != kC[k]) continue;
        float dx = 0, dy = 0;
        a >> dx >> dy;
        if (!moveMapCorner(k, dx, dy)) return err("that would fold the picture over itself");
        mapOutput().warpEnabled = true;
        mapOutput().warpMode = "perspective";
        return ok();
      }
      return err("MAP ON|OFF|RESET | MAP TL|TR|BR|BL <dx> <dy>");
    }
    if (verb == "SPLASH") {   // SPLASH: show it again (for checking)
      if (splashTex_) SDL_DestroyTexture(splashTex_);
      splashTex_ = nullptr;
      for (SDL_Texture* t : splashChannels_) SDL_DestroyTexture(t);
      splashChannels_.clear();
      const bool was = splashOn_;
      splashOn_ = true;
      loadSplash();
      splashOn_ = was;
      splashPending_ = false;
      splashUntil_ = SDL_GetTicks() + kSplashMs;
      return splashTex_ ? ok() : err("no splash art in this build");
    }
    if (verb == "HELPERS") {   // HELPERS CLOCK OFF|24|12|ANALOG | HELPERS REMAINING ON|OFF | HELPERS FPS ON|OFF
      std::istringstream a(rest);
      std::string what, v;
      a >> what >> v;
      for (char& ch : what) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      for (char& ch : v) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      if (what == "CLOCK") clock_ = v == "24" ? ClockMode::H24 : v == "12" ? ClockMode::H12 : v == "ANALOG" ? ClockMode::Analog : ClockMode::Off;
      else if (what == "REMAINING") showRemaining_ = v == "ON";
      else if (what == "FPS") showFps_ = v == "ON";
      else return err("HELPERS CLOCK|REMAINING|FPS <setting>");
      saveHelpers();
      return ok();
    }
    if (verb == "FXGPU") { gpuOn_ = rest != "OFF"; fxMs_ = 0; engine_->setLookTexture(nullptr, 0, 0); return ok(); }   // FXGPU ON|OFF
    if (verb == "FXSIZE") { fxShrinkOn_ = rest != "FULL"; fxMs_ = 0; return ok(); }   // FXSIZE FULL | DRAWN: for measuring
    if (verb == "FX") {   // FX <cue> ADD <effect token> | FX <cue> CLEAR | FX <cue> LIST
      std::istringstream a(rest);
      int n = 0;
      std::string sub, token;
      a >> n >> sub >> token;
      if (n < 1 || n > static_cast<int>(cues_.size())) return err("FX <cue> ADD <effect>|CLEAR|LIST");
      for (char& ch : sub) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      Cue& c = cues_[static_cast<std::size_t>(n - 1)];
      if (sub == "ADD") {
        const auto kind = deckboy::effects::cueEffectFromToken(token);
        if (kind == deckboy::effects::CueEffectKind::None) return err("no effect called " + token);
        addEffect(n - 1, kind);
        return ok();
      }
      if (sub == "CLEAR") { c.effects.clear(); fxState_.clear(); lookChanged(n - 1); return ok(); }
      if (sub == "LIST") {
        std::string out = "OK FX";
        for (const auto& fx : c.effects) out += std::string(" | ") + deckboy::effects::cueEffectToken(fx.kind);
        return out + "\n";
      }
      return err("FX <cue> ADD <effect>|CLEAR|LIST");
    }
    // SET <cue> TYPE <type> | SET <cue> <setting> <value> | SET <cue> LIST:
    // what the SET page does (a setting's name with _ for its spaces).
    if (verb == "SET") {
      std::istringstream a(rest);
      int n = 0;
      std::string key, value;
      a >> n >> key >> value;
      if (n < 1 || n > static_cast<int>(cues_.size()) || key.empty()) return err("SET <cue> TYPE <type>|LIST|<setting> <value>");
      const int i = n - 1;
      Cue& c = cues_[static_cast<std::size_t>(i)];
      key = upper(key);
      if (key == "TYPE") {
        setSourceType(i, value);
        return ok();
      }
      // SET <cue> END HOLD|LOOP|NEXT [seconds]: how it ends, as the sheet's PLAY page
      // sets it; seconds is how long a still or a source runs before it ends.
      if (key == "END") {
        const std::string m = upper(value);
        if (m != "HOLD" && m != "LOOP" && m != "NEXT") return err("SET <cue> END HOLD|LOOP|NEXT [seconds]");
        setEndMode(c, m == "LOOP" ? EndMode::Loop : m == "NEXT" ? EndMode::Next : EndMode::Hold);
        double seconds = -1;
        if (a >> seconds) {
          if (seconds < 0 || seconds > 86400) return err("seconds: 0 to 86400");
          c.stillDurationSeconds = seconds;
        }
        cueEdited(i, false);
        return ok();
      }
      std::string out = "OK SET";
      for (const auto& ch : deckboy::params::choiceRowsForCue(c)) {
        std::string k = upper(ch.label);
        for (char& q : k) if (q == ' ') q = '_';
        if (key == "LIST") { out += " | " + k + "=" + ch.options[static_cast<std::size_t>(std::clamp(ch.get(c), 0, static_cast<int>(ch.options.size()) - 1))]; continue; }
        if (k != key) continue;
        for (std::size_t o = 0; o < ch.options.size(); ++o) {
          if (upper(ch.options[o]) == upper(value) || std::to_string(o) == value) { ch.set(c, static_cast<int>(o)); settingChanged(i); return ok(); }
        }
        return err("no " + value + " for " + k);
      }
      for (const auto& pr : deckboy::params::paramRowsForCue(c)) {
        std::string k = upper(pr.key);
        for (char& q : k) if (q == ' ') q = '_';
        double v = 0;
        if (!deckboy::params::readNumericParam(c, pr.id, v)) continue;
        if (key == "LIST") { out += " | " + k + "=" + std::to_string(v); continue; }
        if (k != key) continue;
        // A whole, finite number or nothing: atof read "fast" as 0 and "nan"
        // as NaN, and wrote either into the cue as if it had been asked for.
        char* end = nullptr;
        const double wanted = std::strtod(value.c_str(), &end);
        if (value.empty() || end != value.c_str() + value.size() || !std::isfinite(wanted))
          return err("a number for " + k);
        deckboy::params::writeNumericParam(c, pr.id, wanted);
        settingChanged(i);
        return ok();
      }
      if (key == "LIST") return out + "\n";
      return err("no setting " + key);
    }
    if (verb == "LAYOUT") {   // LAYOUT: where everything is, in the layout's units (for the shell renderers)
      const float u = unit_;
      auto rect = [&](const char* name, const SDL_FRect& f) {
        char b[160];
        std::snprintf(b, sizeof b, " | %s %.2f %.2f %.2f %.2f", name, static_cast<double>((f.x - safe_.x) / u),
                      static_cast<double>((f.y - safe_.y) / u), static_cast<double>(f.w / u), static_cast<double>(f.h / u));
        return std::string(b);
      };
      auto point = [&](const char* name, const SDL_FPoint& p0) {
        char b[96];
        std::snprintf(b, sizeof b, " | %s %.2f %.2f", name, static_cast<double>((p0.x - safe_.x) / u), static_cast<double>((p0.y - safe_.y) / u));
        return std::string(b);
      };
      char head[96];
      std::snprintf(head, sizeof head, "OK LAYOUT %s %.2f x %.2f units, unit %.2f px", landscape_ ? "wide" : "tall",
                    static_cast<double>(safe_.w / u), static_cast<double>(safe_.h / u), static_cast<double>(u));
      return std::string(head) + rect("program", program_) + rect("picture", picRect_) + rect("list", list_) + point("pad", padCentre_) +
             point("go", goCentre_) + point("back", backCentre_) + rect("black", blackPill_) + rect("menu", menuPill_) + "\n";
    }
    if (verb == "FACE") {   // FACE POKE [dx dy]: a finger on her, dx dy in face radii from her centre
      std::istringstream a(rest);
      std::string what;
      float dx = 0, dy = 0;
      a >> what >> dx >> dy;
      if (upper(what) == "SHAKE") {
        shakeFace();
        return ok();
      }
      if (upper(what) != "POKE") return err("FACE POKE [dx dy] | FACE SHAKE");
      if (!faceShown() || faceR_ <= 0) return err("no face to poke");
      const bool was = menuOpen_;
      const int sheet = sheet_;
      menuOpen_ = false;
      sheet_ = -1;
      facePoke(faceCx_ + dx * faceR_, faceCy_ + dy * faceR_);
      menuOpen_ = was;
      sheet_ = sheet;
      return ok();
    }
    if (verb == "DELETE") {   // DELETE <cue>: as a swipe does (the cue on air is refused)
      const int n = std::atoi(rest.c_str());
      if (n < 1 || n > static_cast<int>(cues_.size())) return err("DELETE <cue number>");
      if (n - 1 == active_) return err("that cue is on air");
      deleteCueAt(n - 1);
      return ok();
    }
    if (verb == "UNDO") { if (!undoCue_) return err("nothing to undo"); undoDelete(); return ok(); }
    if (verb == "CAMERA") {   // CAMERA LIST: the cameras, the open one, frames so far, any notice
      std::string out = "OK CAMERA";
      for (const CamInfo& k : cameras()) {
        const char* name = SDL_GetCameraName(k.id);
        out += " | " + k.key + " (" + (name ? name : "?") + ")";
      }
      out += " | open=" + std::string(cam_ || pocketcam::isOpen() ? "yes" : "no") + " frames=" + std::to_string(camFrames_);
      char mic[96];
      std::snprintf(mic, sizeof mic, " | mic=%s heard=%llu peak=%.3f", mic_ ? "open" : "closed",
                    static_cast<unsigned long long>(micFrames_), static_cast<double>(micPeak_));
      out += mic;
      if (!micNotice_.empty()) out += " | " + micNotice_;
      if (!camNotice_.empty()) out += " | " + camNotice_;
      return out + "\n";
    }
    if (verb == "SHAKE") {   // the Magic 8 Ball, as a shake of the phone would (tests, the desktop build)
      if (!eightBallLive()) return err("SHAKE: the Magic 8 Ball is not live");
      askEightBall();
      return ok();
    }
    if (verb == "ADD") {   // ADD <generator type> (smpte-bars, swirl, lumia...) or ADD video-synth
      if (rest.empty()) return err("ADD <generator> or ADD video-synth");
      if (rest == "video-synth" || rest == "VIDEO-SYNTH") addVideoSynth();
      else if (upper(rest) == "CAMERA" || upper(rest) == "CAMERA FRONT") addCamera(upper(rest) == "CAMERA FRONT" ? "front" : "back");
      else if (upper(rest).rfind("TEXT", 0) == 0) {   // ADD TEXT [words]: a text cue, its words typed here or on the phone
        addTextCue();
        std::string words = rest.size() > 4 ? rest.substr(5) : std::string();
        if (!words.empty()) { renameText_ = words; endRename(true); }
      }
      else addGenerator(rest.c_str());
      return ok();
    }
    if (verb == "WORDS") {   // WORDS <cue> <words>: a text cue's words; " / " starts a new line
      std::istringstream args(rest);
      int n = 0;
      args >> n;
      std::string words;
      std::getline(args, words);
      while (!words.empty() && words.front() == ' ') words.erase(words.begin());
      if (n < 1 || n > static_cast<int>(cues_.size())) return err("WORDS <cue> <words>");
      if (cues_[static_cast<std::size_t>(n - 1)].kind != CueKind::Text) return err("WORDS: that cue is not a text cue");
      if (words.empty()) return err("WORDS <cue> <words>");
      setCueWords(n - 1, words);
      return ok();
    }
    if (verb == "SHUFFLE") { bool v; if (!onOff(shuffle_, v)) return err("ON, OFF or TOGGLE"); setShuffle(v); return ok(); }
    if (verb == "LOOP") { bool v; if (!onOff(loopList_, v)) return err("ON, OFF or TOGGLE"); loopList_ = v; return ok(); }
    if (verb == "ENDAFTER") { bool v; if (!onOff(endAfter_, v)) return err("ON, OFF or TOGGLE"); endAfter_ = v; return ok(); }
    if (verb == "MUTE") { bool v; if (!onOff(muted_, v)) return err("ON, OFF or TOGGLE"); setMuted(v); return ok(); }
    if (verb == "TRANSITION") {   // TRANSITION <cue|LIST> <style> [seconds]
      std::istringstream args(rest);
      std::string which, token;
      double seconds = -1;
      args >> which >> token >> seconds;
      bool known = false;
      const TransitionStyle style = deckboy::core::utils::parseTransitionStyleToken(token, &known);
      if (!known) return err("a style: cut crossfade dipblack dipwhite pushleft... wipeleft... iris");
      std::string w = which;
      for (char& ch : w) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      if (w == "LIST") {
        listStyle_ = drawableStyle(style);
        if (seconds >= 0) glideSeconds_ = std::min(seconds, 10.0);
        return ok();
      }
      const int n = std::atoi(which.c_str());
      if (n < 1 || n > count) return err("no cue " + which);
      Cue& c = cues_[static_cast<std::size_t>(n - 1)];
      c.cueTransitionStyle = deckboy::core::utils::transitionStyleToken(style);
      if (seconds >= 0) c.cueTransitionSeconds = std::min(seconds, 10.0);
      return ok();
    }
    if (verb == "CROSSFADE" || verb == "GLIDE") {
      char* end = nullptr;
      const double v = std::strtod(rest.c_str(), &end);
      if (end == rest.c_str() || !std::isfinite(v) || v < 0 || v > 10) return err("seconds, 0-10 (0 is a cut)");
      glideSeconds_ = v;
      return ok();
    }
    if (verb == "QUEUE") {
      std::string a = rest;
      for (char& ch : a) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      if (a == "CLEAR") { queueIds_.clear(); return ok(); }
      if (a.empty()) {
        std::string list;
        for (const std::string& id : queueIds_) {
          const int q = indexOfCue(id);
          if (q >= 0) list += (list.empty() ? "" : " ") + std::to_string(q + 1);
        }
        return "OK QUEUE: " + (list.empty() ? std::string("empty") : list) + "\n";
      }
      int n = 0;
      if (!cueNumber(n)) return err("no cue " + rest);
      toggleQueued(n);
      return ok();
    }
    if (verb == "SKIP") { if (followLocked()) return err("following a desk"); go(); return ok(); }
    if (verb == "SKIPBACK") { if (followLocked()) return err("following a desk"); back(); return ok(); }
    if (verb == "RENAME") {
      std::istringstream args(rest);
      int n = 0;
      args >> n;
      std::string name;
      std::getline(args, name);
      while (!name.empty() && name.front() == ' ') name.erase(name.begin());
      if (n < 1 || n > count || name.empty()) return err("RENAME <cue> <name>");
      cues_[static_cast<std::size_t>(n - 1)].name = name;
      cueEdited(n - 1, false);
      return ok();
    }
    if (verb == "LFO") {   // LFO <cue> X|Y|SCALE|ROTATION ON|OFF [sine|tri|saw|ramp|square|steps|sound] [rate Hz] [depth %]
      std::istringstream args(rest);
      int n = 0;
      std::string what, onoff, shape;
      double rate = -1, depth = -1;
      args >> n >> what >> onoff >> shape >> rate >> depth;
      for (char& ch : what) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      for (char& ch : onoff) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      for (char& ch : shape) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
      if (n < 1 || n > count) return err("LFO <cue> X|Y|SCALE|ROTATION ON|OFF [shape] [rate] [depth]");
      const int slot = what == "X" ? kGeoLfoOffsetX : what == "Y" ? kGeoLfoOffsetY : what == "SCALE" ? kGeoLfoScaleX
                     : what == "ROTATION" ? kGeoLfoRotation : -1;
      // ...or any number of the source's, by its row's name (spaces as _)
      deckboy::effects::ParamLfo* found = nullptr;
      Cue& lc = cues_[static_cast<std::size_t>(n - 1)];
      if (slot < 0) {
        for (const auto& row : deckboy::params::paramRowsForCue(lc)) {
          std::string k = row.key;
          for (char& ch : k) ch = ch == ' ' ? '_' : static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
          if (k == what) { found = deckboy::params::paramLfoFor(lc, row.id); break; }
        }
        if (!found) return err("X, Y, SCALE, ROTATION or a number of the source's that can move");
      }
      using deckboy::effects::LfoShape;
      auto& l = found ? *found : lc.geometryLfo[static_cast<std::size_t>(slot)];
      l.on = onoff != "OFF";
      if (!shape.empty()) {
        l.shape = shape == "tri" ? LfoShape::Triangle : shape == "saw" ? LfoShape::Saw : shape == "ramp" ? LfoShape::Ramp
                : shape == "square" ? LfoShape::Square : shape == "steps" ? LfoShape::Sample : shape == "sound" ? LfoShape::Audio
                : shape == "tilt" ? LfoShape::Tilt : shape == "turn" ? LfoShape::Turn
                : shape == "shake" ? LfoShape::Shake : shape == "mic" ? LfoShape::Mic : LfoShape::Sine;
      }
      if (rate > 0) l.rateHz = static_cast<float>(std::min(rate, 8.0));
      if (depth >= 0) l.depth = static_cast<float>(std::min(depth, 100.0) / 100.0);
      cueEdited(n - 1, false);   // the engine plays its own copy of the live cue
      return ok();
    }
    if (verb == "DIRECTION") {   // DIRECTION <cue> FORWARD|REVERSE|BOUNCE (the desk's verb)
      std::istringstream args(rest);
      int n = 0;
      std::string d;
      args >> n >> d;
      for (char& ch : d) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      if (n < 1 || n > count) return err("DIRECTION <cue> FORWARD|REVERSE|BOUNCE");
      const int k = d == "FORWARD" ? 0 : d == "REVERSE" ? 1 : d == "BOUNCE" ? 2 : -1;
      if (k < 0) return err("FORWARD, REVERSE or BOUNCE");
      Cue& c = cues_[static_cast<std::size_t>(n - 1)];
      if (k != 0 && !cueDirectionApplies(c)) return err("only a video cue plays backwards");
      c.playDirection = k;
      cueEdited(n - 1, false);
      return ok();
    }
    if (verb == "LANGUAGE") {   // LANGUAGE [<code> | PHONE]: MENU > PHONE > LANGUAGE
      std::string want = rest;
      while (!want.empty() && want.back() == ' ') want.pop_back();
      if (!want.empty()) {
        if (upper(want) == "PHONE") want.clear();
        const auto& list = languages();
        if (!want.empty() && std::none_of(list.begin(), list.end(), [&](const LanguageChoice& l) { return l.code == want; })) {
          return err("no catalogue " + want + " (LANGUAGE PHONE follows the phone)");
        }
        language_ = want;
        SDL_SaveFile(statePath("pocket_language.txt").c_str(), language_.data(), language_.size());
        applyLanguage(dataDir_, sans_, language_);
        text_.clear();
      }
      return "OK LANGUAGE " + (language_.empty() ? std::string("PHONE ") + phoneLanguageCode() : language_) + "\n";
    }
    if (verb == "SHELL") {   // a rendered shell by its slug, or FLAT
      std::string want = rest;
      for (char& ch : want) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
      if (want == "flat" || want.empty()) { setShell(""); return ok(); }
      setShell(want);
      return shell_ == want ? ok() : err("no shell " + rest);
    }
    // REMOTE STATUS | REMOTE NETWORK ON|OFF | REMOTE PASS <8+ characters>:
    // from the phone itself only (adb), never over the network.
    if (verb == "REMOTE") {
      if (!remoteCallerLocal_) return err("set on the phone (MENU > PHONE > REMOTE CONTROL)");
      std::istringstream args(rest);
      std::string sub, value;
      args >> sub;
      std::getline(args, value);
      while (!value.empty() && value.front() == ' ') value.erase(value.begin());
      for (char& ch : sub) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      if (sub == "PASS") {
        if (value.size() < 8) return err("8 or more characters");
        remotePass_ = value;
        saveRemoteSettings();
        return ok();
      }
      if (sub == "NETWORK") {
        for (char& ch : value) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        if (value != "ON" && value != "OFF") return err("REMOTE NETWORK ON|OFF");
        if (!setRemoteNetwork(value == "ON")) return err("set a passphrase first (REMOTE PASS)");
        return ok();
      }
      // EDIT: open the passphrase editor as SET A PASSPHRASE does, for the
      // check that taps around it (check_pocket_editor_taps).
      if (sub == "EDIT") {
        wantNetworkAfterPass_ = false;
        beginPassEdit();
        return ok();
      }
      if (sub.empty() || sub == "STATUS") {
        // menu= the open MENU page (-1 the tiles, "closed" when shut), editing= the text editor open.
        const std::string page = menuOpen_ ? std::to_string(menuTab_) : std::string("closed");
        const char* editing = passEditing_ ? "pass" : hostEditing_ ? "host" : renameIndex_ != -1 ? "rename" : "none";
        return std::string("OK REMOTE: network=") + (remoteNetwork_ ? "on" : "off") + " pass=" +
               (remotePass_.size() >= 8 ? "set" : "none") + " address=" + remoteAddressText() +
               " menu=" + page + " editing=" + editing + "\n";
      }
      return err("REMOTE STATUS | EDIT | NETWORK ON|OFF | PASS <passphrase>");
    }
    // TOUCH DOWN|MOVE|UP x y: one finger at window pixels, delivered as SDL's own
    // finger events -- so a check can hold, drag and let go on the desktop build
    // exactly as a phone does (adb's input goes through Android instead).
    if (verb == "TOUCH") {
      std::istringstream args(rest);
      std::string what;
      float x = -1, y = -1;
      args >> what >> x >> y;
      for (char& ch : what) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      if ((what != "DOWN" && what != "MOVE" && what != "UP") || x < 0 || y < 0 || pxW_ <= 0 || pxH_ <= 0)
        return err("TOUCH DOWN|MOVE|UP <x> <y> (window pixels)");
      SDL_Event e {};
      e.type = what == "DOWN" ? SDL_EVENT_FINGER_DOWN : what == "MOVE" ? SDL_EVENT_FINGER_MOTION : SDL_EVENT_FINGER_UP;
      e.tfinger.fingerID = 4242;
      e.tfinger.x = x / pxW_;
      e.tfinger.y = y / pxH_;
      e.tfinger.pressure = what == "UP" ? 0.0f : 1.0f;
      SDL_PushEvent(&e);
      return ok();
    }
    // TRAY: where the picture is and, while Surf's THROW IN is open, each chip
    // (label@x,y,w,h), for the check that drags one onto the water.
    // SONG | SONG ADD <playlist> [times] | SONG REMOVE <step> | SONG CLEAR |
    // SONG PLAY | SONG STOP | SONG LOOP ON|OFF
    // THE SAMPLER: SAMPLER [ON|OFF|PADS|PATTERN] | PAD <1-64> [UP] | PADMODE <1-64> ONE|LOOP|HOLD |
    // BPM <20-300> | TAPTEMPO | QUANTISE OFF|BEAT|BAR | PATTERN [<1-16>] [PLAY|STOP|REC|
    // CLEAR|UNDO|BARS <1|2|4|8>|STEP <beat> <pad or REST>] | SONGPATTERN <1-16>
    if (verb == "SAMPLER") {
      const std::string w = upper(rest);
      if (w == "ON") samplerOn_ = true;
      else if (w == "OFF") samplerOn_ = false;
      else if (w == "PADS") samplerView_ = 0;
      else if (w == "PATTERN") samplerView_ = 1;
      else if (!w.empty()) return err("ON, OFF, PADS or PATTERN");
      return "OK SAMPLER " + samplerStatus() + "\n";
    }
    if (verb == "PAD" || verb == "PADMODE") {
      std::istringstream args(rest);
      int n = 0;
      std::string word;
      args >> n >> word;
      word = upper(word);
      const int i = n - 1;
      if (i < 0 || i >= static_cast<int>(cues_.size())) return err("a pad from 1 to " + std::to_string(cues_.size()));
      if (verb == "PADMODE") {
        if (word != "ONE" && word != "LOOP" && word != "HOLD") return err("ONE, LOOP or HOLD");
        setPadMode(i, word == "LOOP" ? deckboy::sampler::PadMode::Loop
                      : word == "HOLD" ? deckboy::sampler::PadMode::Hold : deckboy::sampler::PadMode::One);
        return ok();
      }
      if (word == "UP") { if (heldPad_ == i) padReleased(); return ok(); }
      if (!word.empty()) return err("PAD <n> or PAD <n> UP");
      padPressed(i);
      return ok();
    }
    if (verb == "BPM") {
      char* end = nullptr;
      const double v = std::strtod(rest.c_str(), &end);
      if (end == rest.c_str() || !std::isfinite(v) || v < 20 || v > 300) return err("20 to 300");
      setTempo(v);
      return ok();
    }
    if (verb == "TAPTEMPO") { tapTempo(); return ok(); }
    if (verb == "QUANTISE") {
      const std::string w = upper(rest);
      if (w == "OFF") quantise_ = 0;
      else if (w == "BEAT") quantise_ = 1;
      else if (w == "BAR") quantise_ = deckboy::sampler::kBeatsPerBar;
      else return err("OFF, BEAT or BAR");
      return ok();
    }
    if (verb == "PATTERN") {
      std::istringstream args(rest);
      std::string word;
      args >> word;
      if (!word.empty() && std::isdigit(static_cast<unsigned char>(word[0]))) {
        const int slot = std::atoi(word.c_str()) - 1;
        if (slot < 0 || slot >= deckboy::sampler::kPatterns) return err("a pattern from 1 to 16");
        selectPattern(slot);
        word.clear();
        args >> word;
      }
      word = upper(word);
      if (word.empty()) return "OK PATTERN " + samplerStatus() + "\n";
      if (word == "PLAY") { playPattern(); return ok(); }
      if (word == "STOP") { stopPattern(); return ok(); }
      if (word == "REC") { toggleRecord(); return ok(); }
      if (word == "CLEAR") { clearPattern(); return ok(); }
      if (word == "UNDO") { undoPattern(); return ok(); }
      if (word == "BARS") {
        int bars = 0;
        args >> bars;
        if (!deckboy::sampler::validBars(bars)) return err("BARS 1, 2, 4 or 8");
        setBars(bars);
        return ok();
      }
      if (word == "STEP") {
        int beatNo = 0;
        std::string pad;
        args >> beatNo >> pad;
        auto& pat = editPattern();
        if (beatNo < 1 || beatNo > pat.beats()) return err("a beat from 1 to " + std::to_string(pat.beats()));
        if (upper(pad) == "REST") {
          pat.steps[static_cast<std::size_t>(beatNo - 1)].clear();
        } else {
          const int pi = std::atoi(pad.c_str()) - 1;
          if (pi < 0 || pi >= static_cast<int>(cues_.size())) return err("a pad number or REST");
          pat.steps[static_cast<std::size_t>(beatNo - 1)] = cues_[static_cast<std::size_t>(pi)].id;
        }
        autosaveList();
        return ok();
      }
      return err("PLAY, STOP, REC, CLEAR, UNDO, BARS or STEP");
    }
    if (verb == "SONGPATTERN") {
      const int slot = std::atoi(rest.c_str()) - 1;
      if (slot < 0 || slot >= deckboy::sampler::kPatterns) return err("a pattern from 1 to 16");
      if (show_.song.size() >= 99) return err("the song is full");
      show_.song.push_back({showDeck_, 1, slot});
      autosaveList();
      return ok();
    }
    if (verb == "SONG") {
      std::istringstream args(rest);
      std::string what;
      args >> what;
      what = upper(what);
      if (what.empty()) {
        songSteps();
        std::ostringstream o;
        o << "OK SONG steps=";
        for (std::size_t i = 0; i < show_.song.size(); ++i) o << (i ? "," : "") << show_.song[i].playlist + 1 << 'x' << show_.song[i].repeats;
        o << " loops=" << (show_.songLoops ? 1 : 0) << " playing=" << (songPlaying_ ? 1 : 0) << " at=" << songAt_ + 1
          << " repeat=" << songRepeat_ + 1 << " playlist=" << showDeck_ + 1 << " cue=" << active_ + 1 << '\n';
        return o.str();
      }
      if (what == "ADD") {
        int n = 0, times = 1;
        args >> n >> times;
        if (n < 1 || n > static_cast<int>(show_.decks.size())) return err("SONG ADD <1.." + std::to_string(show_.decks.size()) + "> [times]");
        show_.song.push_back({n - 1, std::clamp(times, 1, 99)});
        return ok();
      }
      if (what == "REMOVE") {
        int n = 0;
        args >> n;
        if (n < 1 || n > static_cast<int>(show_.song.size())) return err("SONG REMOVE <step>");
        show_.song.erase(show_.song.begin() + (n - 1));
        return ok();
      }
      if (what == "CLEAR") { show_.song.clear(); stopSong(false); return ok(); }
      if (what == "PLAY") { playSong(); return songPlaying_ ? ok() : err(notice_); }
      if (what == "STOP") { stopSong(); return ok(); }
      if (what == "LOOP") {
        std::string v;
        args >> v;
        v = upper(v);
        if (v != "ON" && v != "OFF") return err("SONG LOOP ON|OFF");
        show_.songLoops = v == "ON";
        return ok();
      }
      return err("SONG [ADD <playlist> [times] | REMOVE <step> | CLEAR | PLAY | STOP | LOOP ON|OFF]");
    }
    if (verb == "TRAY") {
      std::ostringstream out;
      out << "OK TRAY open=" << (surfTray_ ? 1 : 0) << " pic=" << static_cast<int>(picRect_.x) << ','
          << static_cast<int>(picRect_.y) << ',' << static_cast<int>(picRect_.w) << ',' << static_cast<int>(picRect_.h);
      for (const TrayChip& c : trayChips_) {
        out << " |" << c.what << '@' << static_cast<int>(c.rect.x) << ',' << static_cast<int>(c.rect.y) << ','
            << static_cast<int>(c.rect.w) << ',' << static_cast<int>(c.rect.h);
      }
      out << '\n';
      return out.str();
    }
    if (verb == "SNAP") {    // the next frame as a BMP file, for checking the screen without touching it
      // A file name only, written in Pocket's own state folder: a path could
      // overwrite the show or anything else the app may write.
      if (rest.empty() || rest.find_first_of("/\\:") != std::string::npos || rest.find("..") != std::string::npos)
        return err("SNAP <file.bmp> (a name, saved in Pocket's folder)");
      {
        const char* state = SDL_getenv("DECKBOY_STATE_DIR");
        snapPath_ = joinPath(state ? state : ".", rest);
      }
      return ok();
    }
    if (verb == "PADS") return padsCommand(rest);
    if (verb == "NDI") return ndiCommand(rest);
    if (verb == "SYNC") {
      std::istringstream args(rest);
      std::string sub, host;
      args >> sub >> host;
      for (char& ch : sub) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      if (sub == "FOLLOW") {
        if (host.empty()) return err("SYNC FOLLOW <desk address> [BACKUP|OUTPUT]");
        std::string role;
        args >> role;
        for (char& ch : role) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        if (!role.empty() && role != "BACKUP" && role != "OUTPUT") return err("the role is BACKUP or OUTPUT");
        if (!role.empty() && !setBackupRole(role == "BACKUP")) return err("this backup is live (SYNC REARM first)");
        followHost_ = host;
        startFollowing();
        if (!followError_.empty() && follow_ == Follow::Off) return err(followError_);
        return ok();
      }
      if (sub == "STOP") { stopFollowing(); return ok(); }
      if (sub == "DRILL") {
        if (!backupRole_ || follow_ == Follow::Off) return err("this phone is not a backup (SYNC FOLLOW <desk> BACKUP)");
        if (backupLive_) return err("this backup is already live (SYNC REARM first)");
        backupTakeOver("drill", true);
        return ok();
      }
      if (sub == "REARM") {
        if (!backupLive_) return err("this backup is not live");
        if (!backupRearm()) return err("the desk is not leading yet: this phone stays live");
        return ok();
      }
      if (sub == "LIVE") {
        if (!backupRole_ || follow_ == Follow::Off) return err("this phone is not a backup (SYNC FOLLOW <desk> BACKUP)");
        if (backupLive_) return err("this backup is already live");
        backupTakeOver("Taken over by hand", false);
        return ok();
      }
      if (sub == "TAKEOVER") {
        const int ms = std::atoi(host.c_str());
        if (host.empty() || ms < 250 || ms > 10000) return err("SYNC TAKEOVER <ms>, 250 to 10000");
        takeoverMs_ = ms;
        saveSyncSettings();
        return ok();
      }
      if (sub.empty() || sub == "STATUS") return "OK SYNC: " + syncStatusFields() + "\n";
      return err("SYNC FOLLOW <desk address> [BACKUP|OUTPUT], SYNC STOP, SYNC STATUS, SYNC DRILL, SYNC LIVE, SYNC REARM or SYNC TAKEOVER <ms>");
    }
    if ((verb == "GO" || verb == "BACK" || verb == "TAKE") && follow_ != Follow::Off && !backupLive_) {
      return err("following the desk at " + followHost_ + " (SYNC STOP first)");
    }
    if (verb == "GO") { go(); return ok(); }
    if (verb == "BACK") { back(); return ok(); }
    if (verb == "TAKE") {
      int n = selected_;
      if (!rest.empty() && !cueNumber(n)) return err("no cue " + rest);
      if (!playsInOrder(n)) return err("cue " + std::to_string(n + 1) + " is disarmed");
      cancelWaiting();
      take(n);
      select(n + 1);
      return ok();
    }
    if (verb == "SELECT") {
      int n = 0;
      if (!cueNumber(n)) return err("no cue " + rest);
      select(n);
      return ok();
    }
    if (verb == "NEXT") { select(selected_ + 1); return ok(); }
    if (verb == "PREV" || verb == "PREVIOUS") { select(selected_ - 1); return ok(); }
    if (verb == "PLAY") { if (active_ < 0) go(); else engine_->play(); return ok(); }
    if (verb == "PAUSE") { if (active_ >= 0) engine_->pause(); return ok(); }
    if (verb == "PLACE") {   // PLACE <cue>: where a cue is placed (scale, position, turn, crop, flips, fit), read only
      const int n = std::atoi(rest.c_str());
      if (n < 1 || n > static_cast<int>(cues_.size())) return err("PLACE <cue 1.." + std::to_string(cues_.size()) + ">");
      const Cue& c = cues_[static_cast<std::size_t>(n - 1)];
      char line[320];
      std::snprintf(line, sizeof line,
                    "OK PLACE %d scale=%.4f,%.4f x=%.1f y=%.1f turn=%.2f crop=%.4f,%.4f,%.4f,%.4f flip=%d,%d fit=%s\n", n,
                    c.outputScaleX, c.outputScaleY, c.outputOffsetX, c.outputOffsetY, c.outputRotationDegrees, c.cropLeft, c.cropTop,
                    c.cropRight, c.cropBottom, c.flipHorizontal ? 1 : 0, c.flipVertical ? 1 : 0,
                    c.scaleMode == ScaleMode::Fit ? "fit" : c.scaleMode == ScaleMode::Fill ? "fill" : c.scaleMode == ScaleMode::Stretch ? "stretch" : "1:1");
      return line;
    }
    if (verb == "TBAR") {   // TBAR | TBAR HOLD | TBAR MOVE <seconds> | TBAR RUN: the transition, by hand
      std::istringstream args(rest);
      std::string what;
      double by = 0.0;
      args >> what >> by;
      for (char& ch : what) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      if (!what.empty() && follow_ != Follow::Off) {   // as GO and BACK: the desk runs the takes
        return err("following the desk at " + followHost_ + " (SYNC STOP first)");
      }
      if (what == "HOLD") {
        if (!engine_->transitionInProgress()) return err("TBAR: no transition is running");
        engine_->holdTransition();
      } else if (what == "MOVE") {
        if (!engine_->transitionHeld()) return err("TBAR MOVE: hold it first (TBAR HOLD)");
        if (engine_->moveTransition(by) <= 0.0 && by < 0) cancelTake();
      } else if (what == "RUN") {
        engine_->letTransitionRun();
      } else if (!what.empty()) {
        return err("TBAR [HOLD | MOVE <seconds> | RUN]");
      }
      char line[160];
      std::snprintf(line, sizeof line, "OK TBAR held=%d progress=%.3f seconds=%.2f active=%d\n", engine_->transitionHeld() ? 1 : 0,
                    engine_->transitionProgress01(), engine_->transitionSeconds(), active_ + 1);
      return line;
    }
    if (verb == "STOP" || verb == "CLEAR" || verb == "PANIC") {
      engine_->clear();
      active_ = -1; cancelWaiting();
      return ok();
    }
    // SEEKPOS is always a time from the start, as on the desk and Mini, so
    // Companion's "Absolute" seek works here too; SEEK with a sign moves.
    if (verb == "SEEK" || verb == "SEEKPOS") {
      if (active_ < 0) return err("nothing is live");
      char* end = nullptr;
      const double t = std::strtod(rest.c_str(), &end);
      // strtod reads "nan" and "inf" too; neither is a place in a clip.
      if (end == rest.c_str() || !std::isfinite(t)) return err("seconds, please");
      if (verb == "SEEK" && !rest.empty() && (rest[0] == '+' || rest[0] == '-')) { skipBy(t); return ok(); }   // SEEK +10 / SEEK -10
      if (t < 0) return err("seconds, please");
      const Cue& c = cues_[static_cast<std::size_t>(active_)];
      if (cueHasTimeline(c) && t > c.duration) return err("past the end");
      engine_->seek(t);
      return ok();
    }
    if (verb == "BLACK" || verb == "BLACKOUT") {
      std::string a = rest;
      for (char& ch : a) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      if (a.empty() || a == "TOGGLE") black_ = !black_;
      else if (a == "ON") black_ = true;
      else if (a == "OFF") black_ = false;
      else return err("ON, OFF or nothing");
      return ok();
    }
    if (verb == "VOLUME" || verb == "MASTERVOL") {
      char* end = nullptr;
      const double v = std::strtod(rest.c_str(), &end);
      if (end == rest.c_str() || !std::isfinite(v) || v < 0 || v > 100) return err("a percent, 0-100");   // never clamped silently
      volume_ = static_cast<int>(std::lround(v));
      setMuted(muted_);   // the new level, still silent while muted
      return ok();
    }
    return "ERR unknown command: " + verb + "\n";
  }

  std::string remoteStatus() const {
    const Cue* live = active_ >= 0 ? &cues_[static_cast<std::size_t>(active_)] : nullptr;
    const char* state = !live ? "Stopped" : engine_->state() == TransportState::Playing ? "Playing" : "Paused";
    std::ostringstream o;
    o << "DECKBOY_0.01 app=pocket focus=1 decks=1 outputs=1 master_vol=" << volume_
      << " blackout=" << (black_ ? "on" : "off") << "\n";
    o << "DECK 1 name=\"Pocket\" status=" << state << " selected=" << (cues_.empty() ? 0 : selected_ + 1)
      << " active=" << active_ + 1 << " cues=" << cues_.size() << " cue=\"" << (live ? live->name : std::string()) << "\""
      << " pos=" << (live ? clock(engine_->position()) : std::string("--:--"))
      << " dur=" << (live && live->duration > 0 ? clock(live->duration) : std::string("--:--"))
      << " shuffle=" << (shuffle_ ? "on" : "off") << " loop=" << (loopList_ ? "on" : "off")
      << " endafter=" << (endAfter_ ? "on" : "off") << " crossfade=" << listGlide() << " queued=" << queueIds_.size()
      << " muted=" << (muted_ ? "on" : "off") << " fps=" << static_cast<int>(fps_ + 0.5) << " pic_fps=" << static_cast<int>(picFps_ + 0.5) << " fx_gpu=" << (gpuFx_ && gpuOn_ ? "on" : "off") << " fx_ms=" << static_cast<int>(fxMs_ * 10 + 0.5) / 10.0
      << " stages=" << static_cast<int>(stageMs_[0] * 10 + 0.5) / 10.0 << "/" << static_cast<int>(stageMs_[1] * 10 + 0.5) / 10.0 << "/"
      << static_cast<int>(stageMs_[2] * 10 + 0.5) / 10.0 << "/" << static_cast<int>(stageMs_[3] * 10 + 0.5) / 10.0 << "\n";
    o << "OUTPUT 1 name=\""<< (outputLabel_.empty() ? "phone" : outputLabel_) << "\" enabled=" << (black_ ? "off" : "on")
      << " raster=" << programW_ << "x" << programH_ << " dark=" << (outputDark() ? "on" : "off")
      << " sound=" << static_cast<int>(std::lround(engine_->volume() * 100.0f)) << "\n";
    o << areaStatus() << "\n";
    o << "SYNC " << syncStatusFields() << "\n";
    o << "SHOW name=\"" << showName() << "\" file=\"" << showFile_ << "\" playlist=" << showDeck_ + 1 << "/" << std::max<std::size_t>(1, show_.decks.size())
      << "\n";
    for (std::size_t i = 0; i < cues_.size(); ++i) {   // one line per cue: what the list shows
      const EndMode m = endModeOf(cues_[i]);
      o << "CUE " << i + 1 << " kind=" << kindTag(cues_[i])
        << " end=" << endModeToken(m) << " name=\"" << cues_[i].name << "\"\n";
    }
    return o.str();
  }

  // -- SYNC: following a desk (private-notes/SYNC_DESIGN.md) --
  //
  // Pocket connects OUT to the desk's remote port (a desk cannot reliably
  // reach a phone behind a hotspot) and sends FOLLOW. The desk then streams
  // its focused deck four times a second:
  //   SYNC deck= cue=<id> num= state= pos= at=<desk ns> speed= trans=<style>/<s> name="<cue name>"
  // TIME probes give the offset between the desk's clock and this phone's.
  // Pocket takes the same cue (by id, then name, then the media's file name),
  // and seeks when it is more than two frames from where the desk is.

  enum class Follow { Off, Connecting, Joining, Following, Lost };

  using SyncLine = deckboy::core::follow::SyncLine;
  using ClockSample = deckboy::core::follow::ClockSample;

  // key=value pairs; a value in quotes may hold spaces.
  static std::map<std::string, std::string> syncFields(const std::string& body) {
    std::map<std::string, std::string> out;
    std::size_t at = 0;
    while (at < body.size()) {
      while (at < body.size() && body[at] == ' ') ++at;
      const std::size_t eq = body.find('=', at);
      if (eq == std::string::npos) break;
      const std::string k = body.substr(at, eq - at);
      if (eq + 1 < body.size() && body[eq + 1] == '"') {
        const std::size_t close = body.find('"', eq + 2);
        out[k] = body.substr(eq + 2, (close == std::string::npos ? body.size() : close) - eq - 2);
        at = close == std::string::npos ? body.size() : close + 1;
      } else {
        const std::size_t sp = body.find(' ', eq + 1);
        out[k] = body.substr(eq + 1, (sp == std::string::npos ? body.size() : sp) - eq - 1);
        at = sp == std::string::npos ? body.size() : sp + 1;
      }
    }
    return out;
  }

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

  std::string syncFile() const {
    const char* state = SDL_getenv("DECKBOY_STATE_DIR");
    return std::string(state ? state : ".") + "/pocket_sync.txt";
  }

  void saveSyncSettings() {
    const std::string text = "host\t" + followHost_ + "\nfollow\t" + (followWanted_ ? "1" : "0") + "\nrole\t" +
                             (backupRole_ ? "backup" : "output") + "\ntakeover\t" + std::to_string(takeoverMs_) +
                             "\nbefore\t" + beforeBackupShow_ + (carryLegacy_ ? "\ncarried\t" : "\ncarried2\t") + carryHave_ + "\n";
    SDL_SaveFile(syncFile().c_str(), text.data(), text.size());
  }

  // The desk typed last time, and whether Pocket was following it: a phone
  // that restarts mid-show rejoins by itself.
  void loadSyncSettings() {
    size_t n = 0;
    char* saved = static_cast<char*>(SDL_LoadFile(syncFile().c_str(), &n));
    if (!saved) return;
    std::istringstream in(std::string(saved, n));
    SDL_free(saved);
    std::string line;
    bool resume = false;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.rfind("host\t", 0) == 0) followHost_ = line.substr(5);
      if (line == "follow\t1") resume = true;
      if (line == "role\tbackup") backupRole_ = true;
      if (line.rfind("takeover\t", 0) == 0) takeoverMs_ = std::clamp(std::atoi(line.c_str() + 9), 250, 10000);
      if (line.rfind("before\t", 0) == 0) beforeBackupShow_ = line.substr(7);
      if (line.rfind("carried\t", 0) == 0) { carryHave_ = line.substr(8); carryLegacy_ = !carryHave_.empty(); }
      if (line.rfind("carried2\t", 0) == 0) { carryHave_ = line.substr(9); carryLegacy_ = false; }
    }
    if (resume && !followHost_.empty()) startFollowing();
  }

  void beginHostEdit() {
    hostEditing_ = true;
    SDL_StartTextInput(window_);
  }

  void endHostEdit() {
    if (!hostEditing_) return;
    hostEditing_ = false;
    SDL_StopTextInput(window_);
  }

  void startFollowing() {
    if (fetchForCarry_) { fetchCarryObsolete_ = true; fetchStop_ = true; }
    carryRev_.clear();
    carryQueue_.clear();
    carryRefused_.clear();
    backupArmed_ = false;
    carryWantShow_ = false;
    carrySavePending_ = false;
    carryRetryAt_ = 0;
    dropFollowSocket();
    followError_.clear();
    std::string host = followHost_;
    while (!host.empty() && host.back() == ' ') host.pop_back();
    int port = kRemotePort;
    const std::size_t colon = host.find(':');
    if (colon != std::string::npos) {
      port = std::atoi(host.c_str() + colon + 1);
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
    saveSyncSettings();
    followAddr_ = addr;
    connectFollow();
  }

  void connectFollow() {
    dropFollowSocket();
    const SocketHandle sock = static_cast<SocketHandle>(socket(AF_INET, SOCK_STREAM, 0));
    if (sock == kInvalidSocket) {
      followError_ = "No network socket";
      follow_ = Follow::Lost;
      followRetryAt_ = SDL_GetTicks() + 3000;
      return;
    }
    setNonBlocking(sock);
    const int rc = connect(sock, reinterpret_cast<const sockaddr*>(&followAddr_), sizeof(followAddr_));
    if (rc != 0 && !wouldBlock()) {
      closeSocket(sock);
      followError_ = "Cannot reach the desk";
      follow_ = Follow::Lost;
      followRetryAt_ = SDL_GetTicks() + 3000;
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
    followOut_.clear();
    listSent_.clear();
    clockSamples_.clear();
    clockReady_ = false;
    nextTimeProbe_ = 0;
  }

  void stopFollowing() {
    if (fetchForCarry_) { fetchCarryObsolete_ = true; fetchStop_ = true; }
    dropFollowSocket();
    followWanted_ = false;
    follow_ = Follow::Off;
    followError_.clear();
    syncCue_.clear();
    missingCue_.clear();
    assignPlays_ = "focus";
    assignName_.clear();
    assignDeck_ = phoneNumber_ = 0;
    ownMode_ = false;
    backupArmed_ = backupLive_ = backupDrill_ = false;
    carryQueue_.clear();
    saveSyncSettings();
    setMuted(muted_);
  }

  // The desk went quiet or the connection closed: say so, keep playing what
  // is on air (a fleet screen does not go dark because Wi-Fi blinked), and
  // try again.
  void loseDesk(const std::string& why) {
    // A backup in step that loses the desk takes over: the connection closing
    // is how a desk that crashed or lost its power looks from here.
    if (backupRole_ && backupArmed_ && !backupLive_) backupTakeOver(why.empty() ? std::string("Lost the desk") : why, false);
    backupArmed_ = false;
    SDL_Log("pocket: sync lost (%s); last line %llu ms ago, state %s", why.c_str(),
            static_cast<unsigned long long>(SDL_GetTicks() - lastHeard_), followHeadline().c_str());
    if (followSock_ != kInvalidSocket) closeSocket(followSock_);
    followSock_ = kInvalidSocket;
    followBuffer_.clear();
    followOut_.clear();
    listSent_.clear();
    clockSamples_.clear();
    clockReady_ = false;
    if (!why.empty()) followError_ = why;
    follow_ = followWanted_ ? Follow::Lost : Follow::Off;
    followRetryAt_ = SDL_GetTicks() + 2000;
  }

  // Lines to the desk go through a queue: a socket that takes only part of
  // a long line (a picture) would otherwise glue its tail to the next line.
  bool followSend(const std::string& line) {
    if (followSock_ == kInvalidSocket) return false;
    if (followOut_.size() > 512 * 1024) return false;   // the desk is not reading; drop rather than grow
    followOut_ += line;
    flushFollowOut();
    return true;
  }

  void flushFollowOut() {
    while (!followOut_.empty() && followSock_ != kInvalidSocket) {
      const int n = static_cast<int>(send(followSock_, followOut_.data(), static_cast<int>(std::min<std::size_t>(followOut_.size(), 65536)), kSocketSendFlags));
      if (n <= 0) return;   // full: the rest goes on the next poll
      followOut_.erase(0, static_cast<std::size_t>(n));
    }
  }

  std::string phoneName() {
    std::string name;
#if defined(SDL_PLATFORM_ANDROID)
    name = bridgeString("deviceName", "");
#endif
    if (name.empty()) name = "Pocket";
    for (char& c : name) if (c == ' ' || c == '\t') c = '-';
    return name;
  }

  void pollFollow() {
    const Uint64 now = SDL_GetTicks();
    if (fetchForCarry_) finishFetch();   // also retire cancelled downloads while stopped
    serviceBackup();
    if (follow_ == Follow::Off) return;
    if (followSock_ == kInvalidSocket) {
      if (followWanted_ && now >= followRetryAt_) connectFollow();
      return;
    }
    if (follow_ == Follow::Connecting) {
      fd_set writable;
      FD_ZERO(&writable);
      SocketHandle maxFd = followSock_;
      watchFd(followSock_, &writable, maxFd);
      timeval none {0, 0};
      if (::select(selectNfds(maxFd), nullptr, &writable, nullptr, &none) > 0 && readyFd(followSock_, &writable)) {
        int soError = 0;
        socklen_t len = sizeof(soError);
        getsockopt(followSock_, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soError), &len);
        if (soError != 0) { loseDesk("The desk did not answer on port " + std::to_string(ntohs(followAddr_.sin_port))); return; }
        follow_ = Follow::Joining;
        followSend("FOLLOW " + phoneName() + " pocket " + (backupRole_ ? "backup" : "fleet") + "\n");
        nextTimeProbe_ = 0;
      } else if (now - followSince_ > 4000) {
        loseDesk("No desk at that address (is network control on?)");
        return;
      }
      return;
    }
    finishFetch();
    flushFollowOut();
    if (ownMode_) sendListToDesk();
    // How this phone is doing, for its row on the desk (four times a second
    // while the desk runs this list: its monitor counts the live cue down).
    if (now >= nextReport_) {
      nextReport_ = now + (ownMode_ ? 250 : 1000);
      std::string missing = missingCue_;
      std::replace(missing.begin(), missing.end(), '"', '\'');
      std::ostringstream o;
      o << std::fixed << std::setprecision(1) << "SYNC REPORT state=" << (follow_ == Follow::Following ? "following" : "lost")
        << " drift=" << std::fabs(driftFrames_) << " battery=" << battery_
        << " heat=" << (thermal_ >= 3 ? "hot" : thermal_ == 2 ? "warm" : "cool")
        << " fetch=" << (fetchForCarry_ ? -1 : fetchPercent_.load()) << " missing=\"" << missing << "\"";
      if (backupRole_) {
        o << " role=backup backup=" << (backupLive_ ? (backupDrill_ ? "drill" : "live") : "dark")
          << " carry=" << (carryTotal_ - carryMissing_) << "/" << carryTotal_;
      }
      if (ownMode_) {
        const bool live = active_ >= 0 && active_ < static_cast<int>(cues_.size());
        o << std::setprecision(2) << " live=" << (live ? cues_[static_cast<std::size_t>(active_)].id : std::string("-"))
          << " pos=" << (live ? engine_->position() : 0.0)
          << " dur=" << (live ? cueOut(cues_[static_cast<std::size_t>(active_)]) : 0.0)
          << " play=" << (live && engine_->state() == TransportState::Playing ? 1 : 0)
          << " black=" << (black_ ? 1 : 0);
      }
      o << "\n";
      followSend(o.str());
    }
    // Clock probes: quick at first, then every two seconds.
    if (now >= nextTimeProbe_) {
      followSend("TIME " + std::to_string(SDL_GetTicksNS()) + "\n");
      nextTimeProbe_ = now + (clockSamples_.size() < 8 ? 150 : 2000);
    }
    char buf[4096];
    const char* closedWhy = nullptr;
    for (;;) {
      const int n = static_cast<int>(recv(followSock_, buf, sizeof(buf), 0));
      if (n > 0) { followBuffer_.append(buf, static_cast<std::size_t>(n)); continue; }
      if (n == 0) {
        closedWhy = "The desk closed the connection";
        break;
      }
      if (!wouldBlock()) {
        closedWhy = "Lost the connection to the desk";
        break;
      }
      break;
    }
    if (!deckboy::core::follow::finishRead(followBuffer_, closedWhy,
        [this](const std::string& line) {
          takeFollowLine(line);
          return followSock_ != kInvalidSocket;
        },
        [this](const char* why) { loseDesk(why); })) return;
    if (followBuffer_.size() > 65536) { loseDesk("The desk sent too much"); return; }
    // Read the clock again: a line just taken set lastHeard_ after `now`
    // was read, and `now - lastHeard_` would wrap to a huge number -- which
    // dropped a working connection as "the desk went quiet".
    const Uint64 after = SDL_GetTicks();
    const Uint64 heard = std::max(lastHeard_, followSince_);
    const Uint64 quiet = after > heard ? after - heard : 0;
    if (backupRole_ && backupArmed_ && !backupLive_ && quiet > static_cast<Uint64>(std::max(250, takeoverMs_))) {
      char secs[16];
      std::snprintf(secs, sizeof secs, "%.1f", static_cast<double>(quiet) / 1000.0);
      backupTakeOver(deckboy::core::i18n::format("The desk was silent for {1} s", {secs}), false);
      backupArmed_ = false;
    }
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
      if (follow_ != Follow::Following) buzz("lock");
      follow_ = Follow::Following;
      followError_.clear();
      lastHeard_ = now;
      return;
    }
    if (line.rfind("ERR FOLLOW", 0) == 0) {
      // Usually "this desk is not leading": keep asking, the operator may turn it on.
      const std::size_t colon = line.find(": ");
      loseDesk(colon == std::string::npos ? line : "Desk: " + line.substr(colon + 2));
      followRetryAt_ = now + 3000;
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
    // The desk says what this phone shows, and its number there.
    if (line.rfind("SYNC ASSIGN ", 0) == 0) {
      const auto f = syncFields(line.substr(12));
      auto get = [&](const char* k) { const auto it = f.find(k); return it == f.end() ? std::string() : it->second; };
      assignPlays_ = get("plays").empty() ? "focus" : get("plays");
      assignDeck_ = std::atoi(get("deck").c_str());
      assignName_ = get("name");
      phoneNumber_ = std::atoi(get("number").c_str());
      SDL_Log("pocket: the desk has this phone (number %d) show %s", phoneNumber_, assignPlays_.c_str());
      const bool own = assignPlays_ == "own";
      if (own != ownMode_) {
        ownMode_ = own;
        listSent_.clear();   // the desk gets the list at once
        syncCue_.clear();    // back to following: the next line is taken afresh
        missingCue_.clear();
      }
      lastHeard_ = now;
      return;
    }
    // Its own list: the desk's heartbeat, and the desk's GO, STOP, PLAY,
    // PAUSE and blackout.
    if (line.rfind("SYNC OWN", 0) == 0) {
      lastHeard_ = now;
      if (follow_ != Follow::Following && follow_ != Follow::Off) follow_ = Follow::Following;
      return;
    }
    if (line.rfind("SYNC DO ", 0) == 0) {
      lastHeard_ = now;
      if (ownMode_) runDeskCommand(line.substr(8));
      return;
    }
    if (line.rfind("SYNC SHOWREV ", 0) == 0) {
      lastHeard_ = now;
      std::istringstream in(line.substr(13));
      const std::string previous = carryRev_;
      in >> carryRev_;
      if (backupRole_) {
        if (previous != carryRev_) {
          carryRefused_.clear();
          // Re-read the authoritative paths after a restart or explicit
          // reconnect. The existing media cache is reused by source key.
          if (previous.empty()) carryWantShow_ = true;
        }
        startCarry();
      }
      return;
    }
    if (line.rfind("SYNC END", 0) == 0) {
      // The desk stopped leading on purpose (LEAD OFF, or it closed): not a
      // failure, so a backup does not take over.
      lastHeard_ = now;
      if (backupRole_ && backupArmed_ && !backupLive_) {
        notice_ = "The desk stopped leading on purpose. This backup will not take over.";
        noticeUntil_ = now + 5000;
      }
      backupArmed_ = false;
      followError_ = line.size() > 9 ? "Desk: " + line.substr(9) : std::string("The desk stopped leading");
      return;
    }
    if (line.rfind("SYNC IDENTIFY", 0) == 0) {
      const auto f = syncFields(line.size() > 14 ? line.substr(14) : std::string());
      const auto it = f.find("number");
      if (it != f.end()) phoneNumber_ = std::atoi(it->second.c_str());
      identifyUntil_ = now + 4000;
      buzz("lock");
      return;
    }
    SyncLine sync;
    if (parseSyncLine(line, sync)) {
      lastHeard_ = now;
      if (follow_ != Follow::Following && follow_ != Follow::Off) follow_ = Follow::Following;
      lastSync_ = sync;
      if (backupLive_) return;   // this phone has the show now: the desk's lines wait for RE-ARM
      // A backup carrying the show plays the desk's playlist from its own copy.
      if (backupRole_ && carryOpen()) {
        const auto f = syncFields(line.size() > 5 ? line.substr(5) : std::string());
        const auto it = f.find("deck");
        const int deck = it == f.end() ? 0 : std::atoi(it->second.c_str());
        if (deck >= 1 && deck - 1 != showDeck_ && deck - 1 < static_cast<int>(show_.decks.size())) {
          show_ = currentShow();
          takePlaylist(deck - 1, true, false);
          syncCue_.clear();
        }
      }
      if (clockReady_ && !ownMode_) {
        applySync(sync);
        if (backupRole_ && !carryLegacy_ && !carryWantShow_ && carryOpen() &&
            !carryRev_.empty() && carryRev_ == carryHave_) backupArmed_ = true;
      }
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

  // This phone's copy of the desk's cue: the same id (the same show file on
  // both), else the same media (a file of the same name, the same generator),
  // else the same cue name.
  int localCueFor(const SyncLine& sync) const {
    for (std::size_t i = 0; i < cues_.size(); ++i) if (cues_[i].id == sync.cue) return static_cast<int>(i);
    if (backupRole_) return -1;  // the carried show must match by id, not basename
    if (!sync.file.empty()) {
      const bool pattern = sync.file.rfind("pattern://", 0) == 0;
      const std::string want = lower(pattern ? sync.file : dbfs::path(sync.file).filename().string());
      for (std::size_t i = 0; i < cues_.size(); ++i) {
        const std::string& path = cues_[i].path;
        if (path.empty()) continue;
        const std::string have = lower(pattern ? path : dbfs::path(path).filename().string());
        if (have == want) return static_cast<int>(i);
      }
      // A file the picker added keeps its content:// address; its shown name is the file's.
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
      if (active_ >= 0) { engine_->clear(); active_ = -1; cancelWaiting(); }
      syncCue_ = "-";
      missingCue_.clear();
      black_ = sync.state == "black";
      return;
    }
    if (sync.cue != syncCue_) {
      syncCue_ = sync.cue;
      const int local = localCueFor(sync);
      if (local < 0 || (backupRole_ && carryOpen() && !cueMediaHere(cues_[static_cast<std::size_t>(local)]))) {
        // Never show the wrong picture: go dark and say which cue is missing,
        // and fetch its media from the desk.
        missingCue_ = !sync.name.empty() ? sync.name : !sync.file.empty() ? sync.file : "cue " + std::to_string(sync.num);
        if (active_ >= 0) { engine_->clear(); active_ = -1; cancelWaiting(); }
        if (backupRole_) carryFirst(sync.cue);
        else startFetch(sync);
        return;
      }
      missingCue_.clear();
      active_ = local;
      const Cue& c = cues_[static_cast<std::size_t>(local)];
      const TransitionStyle style = deckboy::core::utils::parseTransitionStyleToken(sync.transStyle);
      const double fade = style == TransitionStyle::Cut ? 0.0 : std::max(0.0, sync.transSeconds);
      engine_->loadCue(&forEngine(c), sync.state == "playing" || sync.state == "black", fade,
                       fade > 0 ? drawableStyle(style) : TransitionStyle::Cut);
      showTextCue(c);
      selected_ = std::min(local + 1, static_cast<int>(cues_.size()) - 1);
      seekHoldUntil_ = 0;
    }
    black_ = sync.state == "black";
    if (active_ < 0 || !missingCue_.empty()) return;
    const Cue& c = cues_[static_cast<std::size_t>(active_)];
    const bool playing = sync.state == "playing" || sync.state == "black";
    if (!playing && engine_->state() == TransportState::Playing) engine_->pause();
    if (playing && engine_->state() != TransportState::Playing) engine_->play();
    if (!cueHasTimeline(c)) return;
    // Where the desk is now: its position when it wrote the line, plus the
    // time since in the desk's own clock.
    double expected = sync.pos;
    if (playing) {
      const double since = static_cast<double>(static_cast<Sint64>(deskNowNs() - sync.at)) / 1e9;
      expected += std::max(0.0, since) * (sync.speed > 0 ? sync.speed : 1.0);
    }
    const double in = cueIn(c), out = cueOut(c);
    if (expected > out && endModeOf(c) == EndMode::Loop && out > in) expected = in + std::fmod(expected - in, out - in);
    expected = std::clamp(expected, in, out);
    const double frame = cueFrame(c);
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

  // -- THIS PHONE AS A BACKUP --
  //
  // MENU > SYNC > BACKUP (SYNC FOLLOW <desk> BACKUP). The phone carries the
  // show: it fetches the desk's playlists (SYNC MEDIA @show: the playlists
  // alone, never the desk's settings) and a copy of every cue's file into its
  // own media folder, opens that copy as its show, and plays the desk's
  // playlist in step with its output dark and its sound silent. When the desk
  // is silent for TAKE OVER AFTER (1 s unless set), or its connection drops
  // (a desk that crashed or lost power), the phone takes over where it is,
  // already in step, and stays live until RE-ARM: it never hands back by
  // itself, so a flapping network cannot flip the show between the two. GO,
  // BACK and each cue's own end then run its copy. A desk that stops leading
  // on purpose says so (SYNC END) and the phone does not take over. DRILL
  // rehearses a takeover; TAKE OVER takes the show by hand.

  bool outputDark() const { return backupRole_ && follow_ != Follow::Off && !backupLive_; }

  std::string carryPath() const {
    std::string host = followHost_;
    for (char& ch : host) if (ch == ':' || ch == '/' || ch == '\\') ch = '_';
    return joinPath(showsDir_, "Backup of " + (host.empty() ? std::string("the desk") : host) + ".deckboy");
  }
  bool carryOpen() const { return !carryHave_.empty() && !showFile_.empty() && showFile_ == carryPath(); }
  std::string carryDir() const { return joinPath(mediaDir_, "carried"); }

  static bool cueHasFile(const Cue& c) { return !c.path.empty() && c.path.find("://") == std::string::npos; }

  // Store each source in its own stable subfolder: two clips from different
  // desks or directories may have the same basename. Keep the extension for
  // the media probe, and count already-relinked copies by their real path.
  std::string carriedFileFor(const Cue& c) const {
    if (cueMediaHere(c) || c.path.rfind(joinPath(carryDir(), ""), 0) == 0) return c.path;
    std::string name = c.path.substr(c.path.find_last_of("/\\") + 1);
    for (char& ch : name) if (ch == ':' || ch == '\n' || ch == '\r') ch = '_';
    if (name.empty() || name == "." || name == "..") name = "media";
    return joinPath(joinPath(carryDir(), deckboy::core::follow::carriedMediaKey(followHost_, c.path)), name);
  }

  // A cue's file counts as carried only when this phone holds it: a path on
  // the desk's own disks, or a network share, may be gone when it is needed.
  bool cueMediaHere(const Cue& c) const {
    if (!cueHasFile(c)) return true;
    if (c.path.rfind(joinPath(mediaDir_, ""), 0) != 0) return false;
    std::error_code ec;
    return dbfs::is_regular_file(dbfs::path(c.path), ec);
  }

  void carryRelink(Cue& c) const {
    if (!cueHasFile(c) || cueMediaHere(c)) return;
    const std::string here = carriedFileFor(c);
    std::error_code ec;
    if (dbfs::is_regular_file(dbfs::path(here), ec)) c.path = here;
  }

  // A named backup and its rollback are portable only after every file is
  // relinked to this Pocket. The raw fetched Desk playlist is never a
  // generation of the named backup, including when an edit reuses all media.
  bool carriedProjectLocal(const Project& p) const {
    for (const Deck& d : p.decks)
      for (const Cue& c : d.cues)
        if (cueHasFile(c) && !cueMediaHere(c)) return false;
    return true;
  }

  bool saveCompleteCarriedShow() {
    if (!carryOpen() || carryMissing_ != 0) return false;
    const auto retry = [this]() {
      carrySavePending_ = true;
      carryError_ = "Could not keep the show";
      carryRetryAt_ = SDL_GetTicks() + 3000;
      return false;
    };
    const Project local = currentShow();
    if (!carriedProjectLocal(local) || !saveShowTo(showFile_)) return retry();
    // saveProject keeps the first pre-save generation as its rollback. A
    // generated backup from an older Pocket may contain Desk-side paths.
    // Preserve a genuinely local rollback; otherwise seed it from the
    // complete local show, never from the downloaded raw playlist.
    const std::string rollback = showFile_ + ".bak";
    bool localRollback = false;
    {
      std::ifstream existing(dbfs::path(rollback), std::ios::binary);
      std::string first;
      if (std::getline(existing, first) && first.rfind("title\t", 0) == 0) {
        existing.close();
        localRollback = carriedProjectLocal(deckboy::showfile::load(rollback));
      }
    }
    if (!localRollback &&
        !deckboy::core::replaceFileAtomically(dbfs::path(rollback),
          deckboy::showfile::serializedProject(local))) return retry();
    carrySavePending_ = false;
    carryError_.clear();
    return true;
  }

  // What is still to fetch: the playlist on air first, from the cue on air
  // on, then the rest of the show. One fetch per file, however many cues use it.
  void buildCarryQueue() {
    carryQueue_.clear();
    carryTotal_ = carryMissing_ = 0;
    std::set<std::string> files, queued;
    auto look = [&](const Cue& c, bool count) {
      if (!cueHasFile(c) || c.id.empty()) return;
      const std::string file = carriedFileFor(c);
      if (count && files.insert(file).second) {
        ++carryTotal_;
        if (!cueMediaHere(c)) ++carryMissing_;
      }
      if (cueMediaHere(c) || std::find(carryRefused_.begin(), carryRefused_.end(), c.id) != carryRefused_.end()) return;
      if (queued.insert(file).second) carryQueue_.push_back(c.id);
    };
    const int from = std::max(0, active_);
    for (int i = from; i < static_cast<int>(cues_.size()); ++i) look(cues_[static_cast<std::size_t>(i)], false);
    for (int i = 0; i < from && i < static_cast<int>(cues_.size()); ++i) look(cues_[static_cast<std::size_t>(i)], false);
    for (const Deck& d : show_.decks) for (const Cue& c : d.cues) look(c, true);
  }

  void carryFirst(const std::string& id) {
    const auto it = std::find(carryQueue_.begin(), carryQueue_.end(), id);
    if (it != carryQueue_.end()) std::rotate(carryQueue_.begin(), it, it + 1);
  }

  void beginCarryFetch(const std::string& id, const std::string& name, const std::string& target) {
    const std::string dir = joinPath(carryDir(), "pending");
    std::error_code ec;
    dbfs::create_directories(dbfs::path(dir), ec);
    fetchCarryHost_ = followHost_;
    fetchCarryRev_ = carryRev_;
    fetchCarryTarget_ = target;
    fetchCarryObsolete_ = false;
    fetchForCarry_ = true;
    fetchCue_ = id;
    fetchName_ = name;
    fetchPercent_ = 0;
    fetchDone_ = false;
    fetchStop_ = false;
    const sockaddr_in addr = followAddr_;
    fetchThread_ = std::thread([this, addr, id, dir] { fetchMedia(addr, id, dir); });
  }

  // The desk named a copy of its show: fetch it unless this phone has it.
  void startCarry() {
    if (!backupRole_ || carryRev_.empty() || backupLive_) return;
    if (!carryLegacy_ && carryRev_ == carryHave_ && carryOpen()) return;
    carryWantShow_ = true;   // serviceBackup asks when no fetch is running
  }

  void finishCarryFetch(const std::string& path, const std::string& error) {
    const Uint64 now = SDL_GetTicks();
    const std::string id = fetchCue_;
    // A download can finish after another desk, revision, role or takeover
    // has become current. Never install its data in the current show.
    if (fetchCarryObsolete_ || !backupRole_ || backupLive_ || follow_ == Follow::Off ||
        fetchCarryHost_ != followHost_ || fetchCarryRev_ != carryRev_ ||
        (id == "@show" && !path.empty() &&
         dbfs::path(path).filename().string() != fetchCarryRev_ + ".deckboy")) {
      std::error_code ec;
      if (!path.empty()) dbfs::remove(dbfs::path(path), ec);
      return;
    }
    if (path.empty()) {
      // A file the desk does not have is not asked for again; a busy or
      // unreachable desk is asked again in a few seconds.
      const bool final = error.rfind("no cue", 0) == 0 || error.rfind("cannot read", 0) == 0;
      if (id == "@show") carryWantShow_ = true;
      else if (final) carryRefused_.push_back(id);
      carryError_ = (id == "@show" ? std::string("the show") : fetchName_) + ": " + error;
      carryRetryAt_ = now + 3000;
      SDL_Log("pocket: carrying %s: %s", fetchName_.c_str(), error.c_str());
      if (id != "@show") buildCarryQueue();
      return;
    }
    carryError_.clear();
    if (id == "@show") {
      openCarried(path);
      return;
    }
    std::error_code ec;
    const dbfs::path target(fetchCarryTarget_);
    dbfs::create_directories(target.parent_path(), ec);
    if (ec || !deckboy::core::replacePreparedFileAtomically(dbfs::path(path), target)) {
      carryError_ = "Could not keep the file";
      carryRetryAt_ = now + 3000;
      return;
    }
    for (Cue& c : cues_) carryRelink(c);
    for (Deck& d : show_.decks) for (Cue& c : d.cues) carryRelink(c);
    buildCarryQueue();
    if (!missingCue_.empty()) syncCue_.clear();   // the cue the desk is on may be here now
    if (carryMissing_ == 0 && !showFile_.empty()) {
      carrySavePending_ = true;
      if (saveCompleteCarriedShow()) {
        notice_ = deckboy::core::i18n::format("Carrying the whole show: {1} files", {std::to_string(carryTotal_)});
        noticeUntil_ = now + 3000;
      }
    }
  }

  // The fetched copy becomes this phone's show. The show that was open is
  // kept, and comes back when the phone stops being a backup.
  void openCarried(const std::string& fetched) {
    const std::string target = carryPath();
    if (!carryOpen() && beforeBackupShow_.empty()) {
      if (showFile_.empty()) {
        const std::string keep = joinPath(showsDir_, "Before backup.deckboy");
        if (saveShowTo(keep)) beforeBackupShow_ = keep;
      } else {
        saveShowTo(showFile_);
        beforeBackupShow_ = showFile_;
      }
    }
    // Stage in the target directory so any project-relative resolution has
    // the same base, but never replace the stable show with raw Desk paths.
    const std::string incoming = target + ".incoming";
    if (!deckboy::core::replacePreparedFileAtomically(dbfs::path(fetched), dbfs::path(incoming))) {
      carryError_ = "Could not keep the show";
      carryWantShow_ = true;
      carryRetryAt_ = SDL_GetTicks() + 3000;
      return;
    }
    const int deck = showDeck_;
    // A new copy while a cue plays (the desk's operator edited the show):
    // the cue on air carries on untouched if the copy still has it.
    const std::string liveId = !carryLegacy_ && carryOpen() && active_ >= 0 && active_ < static_cast<int>(cues_.size())
                                   ? cues_[static_cast<std::size_t>(active_)].id : std::string();
    const int liveSelected = selected_;
    show_ = deckboy::showfile::load(incoming);
    std::error_code incomingError;
    dbfs::remove(dbfs::path(incoming), incomingError);
    showFile_ = target;
    carrySavePending_ = false;
    for (Deck& d : show_.decks) for (Cue& c : d.cues) carryRelink(c);
    takePlaylist(std::clamp(deck, 0, std::max(0, static_cast<int>(show_.decks.size()) - 1)), !liveId.empty(), false);
    for (Cue& c : cues_) carryRelink(c);
    carryHave_ = fetchCarryRev_;
    carryLegacy_ = false;
    carryWantShow_ = false;
    const int still = liveId.empty() ? -1 : indexOfCue(liveId);
    if (still >= 0) {
      active_ = still;
      selected_ = std::clamp(liveSelected, 0, std::max(0, static_cast<int>(cues_.size()) - 1));
      engine_->syncActiveCueSnapshot(forEngine(cues_[static_cast<std::size_t>(still)]));
    } else {
      if (!liveId.empty()) engine_->clear();
      syncCue_.clear();   // the desk's next line takes its cue from the copy
    }
    buildCarryQueue();
    // Edits can require zero transfers: commit this already-relinked
    // revision now, rather than leaving an obsolete or raw named show.
    if (carryMissing_ == 0) {
      carrySavePending_ = true;
      saveCompleteCarriedShow();
    }
    saveSyncSettings();
    autosaveList();
    SDL_Log("pocket: carrying the desk's show (%d files, %d to fetch)", carryTotal_, carryMissing_);
  }

  // Every frame: the output's dark and the sound's silence follow the role,
  // and the next file is fetched.
  void serviceBackup() {
    const bool dark = outputDark();
    if (dark != darkApplied_) {
      darkApplied_ = dark;
      setMuted(muted_);
    }
    const Uint64 now = SDL_GetTicks();
    // The completed local show may need a retry after a held target file.
    // This needs no Desk connection and does not transfer or alter cues.
    if (backupRole_ && carrySavePending_ && carryOpen() &&
        carryMissing_ == 0 && now >= carryRetryAt_) saveCompleteCarriedShow();
    if (!backupRole_ || follow_ != Follow::Following || backupLive_ || fetchThread_.joinable()) return;
    if (now < carryRetryAt_) return;
    if (carryRev_.empty()) return;
    if (carryWantShow_ || carryLegacy_ || carryRev_ != carryHave_ || !carryOpen()) {
      carryWantShow_ = false;
      beginCarryFetch("@show", "the show", carryPath());
      return;
    }
    if (carryQueue_.empty()) return;
    const std::string id = carryQueue_.front();
    for (const Deck& d : show_.decks) for (const Cue& c : d.cues) if (c.id == id) {
      beginCarryFetch(id, c.name, carriedFileFor(c));
      return;
    }
    buildCarryQueue();
  }

  // How far behind or ahead of the desk, in whole frames, for the labels.
  std::string frameGap() const { return std::to_string(static_cast<int>(std::lround(std::fabs(driftFrames_)))); }

  std::string backupHeadline() const {
    if (backupLive_) return backupDrill_ ? "DRILL: BACKUP LIVE" : "BACKUP LIVE";
    if (follow_ != Follow::Following) return "BACKUP: LOST THE DESK";
    if (carryHave_.empty()) return "BACKUP: FETCHING THE SHOW";
    if (carryMissing_ > 0) {
      return deckboy::core::i18n::format("BACKUP: CARRYING {1} OF {2}", {std::to_string(carryTotal_ - carryMissing_), std::to_string(carryTotal_)});
    }
    if (!missingCue_.empty()) return "BACKUP: MISSING CUE";
    if (backupInStep()) return "BACKUP: DARK, IN STEP";
    if (backupArmed_) return deckboy::core::i18n::format("BACKUP: DARK, {1} FRAMES OFF", {frameGap()});
    return "BACKUP: DARK";
  }

  // THE TAKEOVER: the phone is already playing in step, so taking over is
  // lifting the dark and the silence. Latched until RE-ARM.
  void backupTakeOver(const std::string& why, bool drill) {
    if (!backupRole_ || backupLive_ || follow_ == Follow::Off) return;
    backupLive_ = true;
    backupDrill_ = drill;
    backupWhy_ = why;
    darkApplied_ = outputDark();
    setMuted(muted_);
    SDL_Log("pocket: %sBACKUP TOOK OVER: %s", drill ? "DRILL: " : "", why.c_str());
    notice_ = drill ? std::string("DRILL: this phone is live. RE-ARM to go back.")
                    : deckboy::core::i18n::format("BACKUP LIVE: {1}. This phone has the show.", {deckboy::core::i18n::translate(why)});
    noticeUntil_ = SDL_GetTicks() + 6000;
    buzz("lock");
  }

  bool backupRearm() {
    if (!backupLive_) return false;
    if (follow_ != Follow::Following) {
      notice_ = "The desk is not leading yet: this phone stays live";
      noticeUntil_ = SDL_GetTicks() + 3000;
      return false;
    }
    backupLive_ = backupDrill_ = backupArmed_ = false;
    backupWhy_.clear();
    syncCue_.clear();   // the desk's next line puts this phone back in step
    darkApplied_ = outputDark();
    setMuted(muted_);
    SDL_Log("pocket: backup re-armed: dark, following again");
    notice_ = "Re-armed: dark again, following the desk";
    noticeUntil_ = SDL_GetTicks() + 3000;
    return true;
  }

  // PLAY ALONG or BACKUP. Not while live: the show is on this phone.
  bool setBackupRole(bool on) {
    if (on == backupRole_) return true;
    if (backupLive_) {
      notice_ = "This backup is live: RE-ARM first";
      noticeUntil_ = SDL_GetTicks() + 3000;
      return false;
    }
    backupRole_ = on;
    backupArmed_ = false;
    carryQueue_.clear();
    carryWantShow_ = false;
    carrySavePending_ = false;
    if (!on && carryOpen() && !beforeBackupShow_.empty()) {
      std::error_code ec;
      if (dbfs::exists(dbfs::path(beforeBackupShow_), ec)) openShow(beforeBackupShow_);
      beforeBackupShow_.clear();
    }
    if (on && !carryRev_.empty()) startCarry();
    saveSyncSettings();
    darkApplied_ = outputDark();
    setMuted(muted_);
    if (follow_ != Follow::Off) startFollowing();   // the desk hears the new role
    return true;
  }

  // -- THIS PHONE AS A DECK --
  //
  // The desk shows this list as a playlist of its own and sends GO: the list
  // goes to the desk whenever it changes (a cue added, renamed, moved,
  // deleted), and four times a second a 160x90 picture of what is on air.
  void sendListToDesk() {
    std::ostringstream list;
    list << std::fixed << std::setprecision(2) << "SYNC LIST BEGIN\n";
    for (const Cue& c : cues_) {
      std::string name = c.name;
      std::replace(name.begin(), name.end(), '"', '\'');
      std::replace(name.begin(), name.end(), '\n', ' ');
      list << "SYNC CUE id=" << c.id << " kind=" << deckboy::core::utils::cueKindToken(c.kind)
           << " dur=" << (cueHasTimeline(c) ? cueOut(c) - cueIn(c) : 0.0) << " name=\"" << name << "\"\n";
    }
    list << "SYNC LIST END\n";
    const std::string text = list.str();
    if (text == listSent_) return;
    if (followSend(text)) listSent_ = text;
  }

  void runDeskCommand(const std::string& command) {
    std::istringstream in(command);
    std::string verb, arg;
    in >> verb >> arg;
    if (verb == "TAKEID") {
      for (std::size_t i = 0; i < cues_.size(); ++i) {
        if (cues_[i].id == arg) {
          take(static_cast<int>(i));
          select(static_cast<int>(i) + 1);
          return;
        }
      }
      SDL_Log("pocket: the desk asked for cue %s, which is not in the list", arg.c_str());
    } else if (verb == "STOP") {
      engine_->clear();
      active_ = -1; cancelWaiting();
    } else if (verb == "PLAY") {
      if (active_ >= 0) engine_->play();
    } else if (verb == "PAUSE") {
      if (active_ >= 0) engine_->pause();
    } else if (verb == "BLACK") {
      black_ = arg == "ON";
    }
  }

  void sendDeskPicture() {
    if (!ownMode_ || follow_ != Follow::Following || !programTex_) return;
    const Uint64 now = SDL_GetTicks();
    if (now < nextPicture_ || followOut_.size() > 128 * 1024) return;   // the desk is behind: skip one
    nextPicture_ = now + 250;
    constexpr int kW = 160, kH = 90;
    if (!deskPicTex_) deskPicTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, kW, kH);
    if (!deskPicTex_) return;
    SDL_Texture* before = SDL_GetRenderTarget(renderer_);
    SDL_SetRenderTarget(renderer_, deskPicTex_);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    if (!black_) {
      float pw = 0, ph = 0;
      SDL_GetTextureSize(programTex_, &pw, &ph);
      if (pw > 0 && ph > 0) {
        const float k = std::min(static_cast<float>(kW) / pw, static_cast<float>(kH) / ph);
        const SDL_FRect dst {(kW - pw * k) / 2, (kH - ph * k) / 2, pw * k, ph * k};
        SDL_RenderTexture(renderer_, programTex_, nullptr, &dst);
      }
    }
    SDL_Surface* shot = SDL_RenderReadPixels(renderer_, nullptr);
    SDL_SetRenderTarget(renderer_, before);
    if (!shot) return;
    SDL_Surface* rgba = shot->format == SDL_PIXELFORMAT_RGBA32 ? shot : SDL_ConvertSurface(shot, SDL_PIXELFORMAT_RGBA32);
    if (rgba && rgba->w == kW && rgba->h == kH) {
      std::string pixels(static_cast<std::size_t>(kW * kH * 2), '\0');
      for (int y = 0; y < kH; ++y) {
        const Uint8* row = static_cast<const Uint8*>(rgba->pixels) + static_cast<std::size_t>(y) * static_cast<std::size_t>(rgba->pitch);
        for (int x = 0; x < kW; ++x) {
          const Uint16 v = static_cast<Uint16>(((row[x * 4] >> 3) << 11) | ((row[x * 4 + 1] >> 2) << 5) | (row[x * 4 + 2] >> 3));
          pixels[static_cast<std::size_t>((y * kW + x) * 2)] = static_cast<char>(v & 0xFF);
          pixels[static_cast<std::size_t>((y * kW + x) * 2 + 1)] = static_cast<char>(v >> 8);
        }
      }
      followSend("SYNC PIC " + std::to_string(kW) + " " + std::to_string(kH) + " " +
                 deckboy::audiofx::detail::base64Encode(pixels) + "\n");
    }
    if (rgba && rgba != shot) SDL_DestroySurface(rgba);
    SDL_DestroySurface(shot);
  }

  // -- FETCHING A CUE'S MEDIA FROM THE DESK --
  //
  // A second connection to the desk's remote port: "SYNC MEDIA <cue id>",
  // and the desk answers "OK MEDIA <bytes> <file name>" and the file. It
  // lands in Pocket's media folder (".part" until whole), becomes a cue, and
  // the desk's next line finds it by its file name. A cue the desk cannot
  // give (a stream, a generator, a file it cannot read) is not asked again.
  // A blocking recv that waited out SO_RCVTIMEO (not an error: the desk is slow).
  static bool recvTimedOut() {
#ifdef _WIN32
    const int e = WSAGetLastError();
    return e == WSAETIMEDOUT || e == WSAEWOULDBLOCK;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
  }

  void startFetch(const SyncLine& sync) {
    if (fetchThread_.joinable() || sync.cue == "-") return;
    if (std::find(fetchRefused_.begin(), fetchRefused_.end(), sync.cue) != fetchRefused_.end()) return;
    if (sync.file.empty() || sync.file.rfind("pattern://", 0) == 0) return;
    fetchCue_ = sync.cue;
    fetchName_ = sync.name;
    fetchPercent_ = 0;
    fetchDone_ = false;
    fetchStop_ = false;
    const sockaddr_in addr = followAddr_;
    const std::string id = sync.cue, dir = mediaDir_;
    fetchThread_ = std::thread([this, addr, id, dir] { fetchMedia(addr, id, dir); });
  }

  void fetchMedia(sockaddr_in addr, const std::string& id, const std::string& dir) {
    std::string error, path;
    const SocketHandle sock = static_cast<SocketHandle>(socket(AF_INET, SOCK_STREAM, 0));
    auto done = [&] {
      if (sock != kInvalidSocket) closeSocket(sock);
      std::lock_guard<std::mutex> hold(fetchLock_);
      fetchError_ = error;
      fetchPath_ = path;
      fetchDone_ = true;
    };
    if (sock == kInvalidSocket) { error = "No network socket"; done(); return; }
#ifdef _WIN32
    DWORD wait = 2000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&wait), sizeof wait);
#else
    timeval wait {2, 0};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
#endif
    if (connect(sock, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0) { error = "Cannot reach the desk"; done(); return; }
    const std::string ask = "SYNC MEDIA " + id + "\n";
    if (send(sock, ask.data(), static_cast<int>(ask.size()), kSocketSendFlags) != static_cast<int>(ask.size())) {
      error = "The desk did not take the request";
      done();
      return;
    }
    // The answer's first line, a byte at a time (the file follows it).
    std::string head;
    int quiet = 0;
    while (head.size() < 1024 && !fetchStop_.load()) {
      char c = 0;
      const int n = static_cast<int>(recv(sock, &c, 1, 0));
      if (n == 1) { if (c == '\n') break; head += c; continue; }
      if (n == 0 || !recvTimedOut() || ++quiet > 5) break;
    }
    if (!head.empty() && head.back() == '\r') head.pop_back();
    if (head.rfind("OK MEDIA ", 0) != 0) {
      error = head.rfind("ERR MEDIA: ", 0) == 0 ? head.substr(11) : std::string("The desk did not answer");
      done();
      return;
    }
    std::istringstream in(head.substr(9));
    long long size = -1;
    in >> size;
    std::string name;
    std::getline(in, name);
    while (!name.empty() && name.front() == ' ') name.erase(name.begin());
    for (char& ch : name) if (ch == '/' || ch == '\\' || ch == ':') ch = '_';
    if (name.empty() || name == "." || name == "..") name = "from-desk-" + id;
    if (size < 0) { error = "The desk sent no size"; done(); return; }
    const std::string target = joinPath(dir, name);
    const std::string part = target + ".part";
    SDL_IOStream* out = SDL_IOFromFile(part.c_str(), "wb");
    if (!out) { error = "No room for it on this phone"; done(); return; }
    std::vector<char> buf(256 * 1024);
    long long got = 0;
    quiet = 0;
    while (got < size && !fetchStop_.load()) {
      const int n = static_cast<int>(recv(sock, buf.data(), static_cast<int>(std::min<long long>(size - got, static_cast<long long>(buf.size()))), 0));
      if (n > 0) {
        if (SDL_WriteIO(out, buf.data(), static_cast<std::size_t>(n)) != static_cast<std::size_t>(n)) { error = "This phone is full"; break; }
        got += n;
        quiet = 0;
        fetchPercent_ = size > 0 ? static_cast<int>(got * 100 / size) : 100;
        continue;
      }
      if (n == 0 || !recvTimedOut() || ++quiet > 5) { error = "The desk stopped sending"; break; }
    }
    if (!SDL_CloseIO(out) && error.empty()) error = "This phone is full";
    std::error_code ec;
    if (got == size && error.empty() && !fetchStop_.load()) {
      if (!deckboy::core::replacePreparedFileAtomically(dbfs::path(part), dbfs::path(target))) error = "Could not keep the file";
      else path = target;
    } else {
      dbfs::remove(dbfs::path(part), ec);
      if (error.empty()) error = "Stopped";
    }
    done();
  }

  // On the main thread: a finished fetch becomes a cue.
  void finishFetch() {
    if (!fetchDone_.load()) return;
    if (fetchThread_.joinable()) fetchThread_.join();
    fetchDone_ = false;
    fetchPercent_ = -1;
    std::string path, error;
    {
      std::lock_guard<std::mutex> hold(fetchLock_);
      path = fetchPath_;
      error = fetchError_;
    }
    if (fetchForCarry_) {
      fetchForCarry_ = false;
      finishCarryFetch(path, error);
      return;
    }
    if (path.empty()) {
      fetchRefused_.push_back(fetchCue_);
      SDL_Log("pocket: fetching %s from the desk: %s", fetchName_.c_str(), error.c_str());
      notice_ = deckboy::core::i18n::format("Could not fetch {1}: {2}", {fetchName_, deckboy::core::i18n::translate(error)});
      noticeUntil_ = SDL_GetTicks() + 5000;
      return;
    }
    std::optional<Cue> probed = deckboy::core::media::probeCue(dbfs::path(path));
    if (!probed) {
      fetchRefused_.push_back(fetchCue_);
      notice_ = deckboy::core::i18n::format("Could not read {1}", {fetchName_});
      noticeUntil_ = SDL_GetTicks() + 5000;
      return;
    }
    Cue cue = std::move(*probed);
    cue.id = "pocket-" + std::to_string(++nextId_);
    applyDefaults(cue);
    if (cue.kind == CueKind::Image) cue.stillDurationSeconds = 0.0;
    cue.pauseOnLastFrame = true;
    if (!fetchName_.empty()) cue.name = fetchName_;
    cues_.push_back(std::move(cue));
    SDL_Log("pocket: fetched %s from the desk", path.c_str());
    notice_ = deckboy::core::i18n::format("Fetched {1}", {fetchName_});
    noticeUntil_ = SDL_GetTicks() + 3000;
    syncCue_.clear();   // the desk's next line takes it
  }

  bool followLocked() {
    if (follow_ == Follow::Off || backupLive_) return false;
    notice_ = "The desk has GO while following. MENU > SYNC to stop.";
    noticeUntil_ = SDL_GetTicks() + 2500;
    return true;
  }

  std::string followHeadline() const { return followHeadline(follow_); }
  std::string followHeadline(Follow state) const {
    switch (state) {
      case Follow::Connecting: return "FINDING DESK";
      case Follow::Joining: return "JOINING DESK";
      case Follow::Following:
        if (backupRole_) return backupHeadline();
        if (!missingCue_.empty()) return fetchPercent_.load() >= 0 ? "FETCHING " + std::to_string(fetchPercent_.load()) + "%" : "MISSING CUE";
        if (assignPlays_ == "own") return "DESK RUNS THIS LIST";
        if (assignPlays_ == "dark") return "DARK";
        if (assignPlays_ != "focus" && assignDeck_ > 0) return "PLAYLIST " + std::to_string(assignDeck_);
        return "FOLLOWING DESK";
      case Follow::Lost: return backupRole_ ? backupHeadline() : "LOST THE DESK";
      default: return "DECKBOY POCKET";
    }
  }

  std::string syncStatusFields() const {
    const char* names[] = {"off", "connecting", "joining", "following", "lost"};
    std::ostringstream o;
    o << std::fixed << std::setprecision(2);
    o << "follow=" << names[static_cast<int>(follow_)] << " desk=" << (followHost_.empty() ? "-" : followHost_)
      << " clock=" << (clockReady_ ? "ok" : "no") << " offset_ms=" << static_cast<double>(clockOffset_) / 1e6
      << " rtt_ms=" << static_cast<double>(clockRtt_) / 1e6 << " drift_frames=" << driftFrames_
      << " seeks=" << syncSeeks_ << " cue=" << (syncCue_.empty() ? "-" : syncCue_)
      << " missing=\"" << missingCue_ << "\" error=\"" << followError_ << "\""
      << " role=" << (backupRole_ ? "backup" : "output") << " armed=" << (backupArmed_ ? 1 : 0)
      << " backup=" << (!backupRole_ ? "-" : backupLive_ ? (backupDrill_ ? "drill" : "live") : "dark")
      << " output=" << (outputDark() ? "dark" : "on") << " takeover_ms=" << takeoverMs_
      << " carry=" << (carryTotal_ - carryMissing_) << "/" << carryTotal_ << " show=" << (carryHave_.empty() ? "-" : carryHave_)
      << " instep=" << (backupInStep() ? 1 : 0) << " why=\"" << backupWhy_ << "\""
      << " headline=\"" << followHeadline() << "\"";
    return o.str();
  }

