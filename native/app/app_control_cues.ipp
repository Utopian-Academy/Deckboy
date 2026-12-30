// ============================================================================
// app_control_cues.ipp — cues that act on other things, and the text cues.
//
// MIDI, timecode, script and DMX cues (with the fixture patch), the audio
// crosspoint matrix, MIDI file playback, presets, lower thirds and network
// cues: how each is fired, serviced and edited.
//
// Part of class App — included inside the class body by app_cue_transport.ipp,
// at the place these functions used to stand. Do NOT compile it separately.
// ============================================================================

  // ── MIDI CUES ─────────────────────────────────────────────────────────
  //
  // Deckboy has listened to MIDI, MSC and MMC for a long time and has never
  // said anything. This is the other direction: a cue that, on GO, tells the
  // lighting desk or the sound rig or another Deckboy to do something.
  //
  // The bytes are built by a pure function in platform/midi.hpp, which is what
  // lets them be tested with no hardware in the room -- and the encoder tests
  // in --smoke are the only part of this a machine can check.

  // Resolve the port a cue asks for, opening it only when it changes.
  //
  // A NAMED PORT THAT IS ABSENT IS REPORTED, NOT SWAPPED, the same rule the
  // app already applies to a named MIDI input and a named audio device. A cue
  // that quietly drove whatever port happened to enumerate first would be a
  // show sending GOs to the wrong desk.
  bool ensureMidiOutPort(const std::string& requested, std::string& reasonOut) {
    const std::string want = trim(requested);
    // A PORT THAT WILL NOT OPEN IS NOT RETRIED EVERY FRAME. A MIDI file cue
    // asks for its port on every tick, and a port that exists but refuses to
    // open (another program holding it) fails slowly -- so the interface
    // stalled for as long as the cue ran. One retry every two seconds still
    // picks the port up as soon as it is free.
    //
    // Two seconds of IDLE, counted from the END of the failed attempt.
    // Counted from its start, an attempt that itself took two seconds (a CI
    // runner's GS synth, with no audio device behind it) was due again on the
    // very next tick, and the desk got barely a frame between attempts. One
    // that slow waits thirty, since every retry costs the desk that long again.
    const Uint64 nowMs = SDL_GetTicks();
    if (!midiOut_.isOpen() && midiOutHasFailed_ && midiOutFailedKey_ == want &&
        nowMs < midiOutRetryAtMs_) {
      reasonOut = midiOutFailedReason_;
      return false;
    }
    auto failed = [&](const std::string& reason) {
      const Uint64 endedMs = SDL_GetTicks();
      midiOutHasFailed_ = true;
      midiOutFailedKey_ = want;
      midiOutRetryAtMs_ = endedMs + (endedMs - nowMs > 250 ? 30000 : 2000);
      midiOutFailedReason_ = reason;
      reasonOut = reason;
      return false;
    };
    if (want.empty()) {
      // No port named: use the first one there is, which is what a rig with a
      // single interface wants and never has to configure.
      const auto ports = deckboy::platform::midi::MidiOutput::listDevices();
      if (ports.empty()) {
        reasonOut = "no MIDI output ports on this machine";
        return false;
      }
      if (midiOut_.isOpen() && midiOutPortRequested_.empty()) {
        return true;
      }
      midiOutPortRequested_.clear();
      if (!midiOut_.open(ports.front().id)) {
        return failed("could not open " + ports.front().name);
      }
      midiOutHasFailed_ = false;
      return true;
    }
    if (midiOut_.isOpen() && midiOutPortRequested_ == want) {
      return true;
    }
    if (!midiOut_.openByName(want)) {
      midiOutPortRequested_.clear();
      return failed("MIDI port not found: " + want);
    }
    midiOutHasFailed_ = false;
    midiOutPortRequested_ = want;
    return true;
  }

  deckboy::platform::midi::OutMessage midiMessageForCue(const Cue& cue) const {
    deckboy::platform::midi::OutMessage message;
    message.kind = deckboy::platform::midi::outMessageKindFromToken(cue.midiMessage);
    message.channel = cue.midiChannel;
    message.data1 = cue.midiData1;
    message.data2 = cue.midiData2;
    message.mscDevice = cue.mscDevice;
    message.mscCue = cue.mscCue;
    message.mscList = cue.mscList;
    message.rawHex = cue.midiRawHex;
    return message;
  }

  std::string fireMidiCue(int deckIndex, int cueIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return "no deck";
    }
    const Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
      return "no cue";
    }
    const Cue& cue = deck.cues[cueIndex];
    const auto message = midiMessageForCue(cue);
    const auto bytes = deckboy::platform::midi::encodeOutMessage(message);
    // AN UNBUILDABLE MESSAGE SENDS NOTHING AND SAYS SO. Half a MIDI message on
    // a show network is worse than silence, and a cue that silently sent
    // nothing would be indistinguishable from a cable fault.
    if (bytes.empty()) {
      const std::string why = cue.name + ": nothing to send (check the message)";
      triggerToast(why);
      return why;
    }
    std::string reason;
    if (!ensureMidiOutPort(cue.midiPortName, reason)) {
      triggerToast(cue.name + ": " + reason);
      return reason;
    }
    if (!midiOut_.send(bytes)) {
      const std::string why = cue.name + ": the port refused the message";
      triggerToast(why);
      return why;
    }
    const std::string did = deckboy::platform::midi::describeOutMessage(message) +
                            " -> " + (midiOut_.portInUse().empty()
                                        ? std::string("default port")
                                        : midiOut_.portInUse());
    showLog("MIDI OUT", did);
    triggerToast(did);
    return did;
  }

  // ── TIMECODE CUES ─────────────────────────────────────────────────────
  //
  // The LTC generator has existed for a while and could only be reached from a
  // settings toggle, which is not something a show can cue. Three verbs cover
  // what a running order needs: start the carrier, stop it, and jam it to a
  // value at a known moment.
  std::string fireTimecodeCue(int deckIndex, int cueIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return "no deck";
    }
    const Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
      return "no cue";
    }
    const Cue& cue = deck.cues[cueIndex];
    const std::string action = toLower(trim(cue.tcAction));

    if (action == "stop") {
      project_.ltcOutputEnabled = false;
      stopLtcOutput();
      markProjectDirty();
      const std::string did = "timecode stopped";
      showLog("TIMECODE", did);
      triggerToast(did);
      return did;
    }

    if (action == "jam") {
      // The jam is the DIFFERENCE between where the clock is about to read and
      // where the operator wants it to read, worked out now. Computed rather
      // than stored so a jam means the same thing wherever the deck happens to
      // be when it fires.
      ltcJamOffsetSeconds_ = 0.0;
      const double natural = ltcOutputTimecodeSeconds();
      ltcJamOffsetSeconds_ = cue.tcJamSeconds - natural;
      const std::string did = "timecode jammed to " +
                              formatTimecode(cue.tcJamSeconds, deck.playlistTimebaseFps);
      showLog("TIMECODE", did);
      triggerToast(did);
      return did;
    }

    // START, which is also what an unrecognised action does -- the safe
    // reading of a cue somebody labelled "timecode" is that they want some.
    if (!project_.ltcOutputEnabled) {
      project_.ltcOutputEnabled = true;
      markProjectDirty();
    }
    if (!startLtcOutput()) {
      // startLtcOutput already said why -- no libltc, no encoder, no device.
      project_.ltcOutputEnabled = false;
      return "timecode could not start";
    }
    const std::string did = "timecode running @ " +
                            fmtFloat(std::clamp(project_.ltcOutputFps, 23.0, 60.0), 2) + "fps";
    showLog("TIMECODE", did);
    triggerToast(did);
    return did;
  }

  // ── SCRIPT CUES ───────────────────────────────────────────────────────
  //
  // A script cue runs Deckboy's OWN remote-protocol lines. That is deliberate
  // and it is most of why this was worth building: every verb the socket
  // accepts already exists, is already tested, and already answers honestly,
  // so a script cue inherits all of it without the project taking on an
  // embedded language and its security surface.
  //
  // It also composes with everything else: one cue that fires a master, sends
  // MIDI, jams timecode and pings the media server is four lines.
  static constexpr int kMaxScriptDepth = 4;

  std::string runScriptCue(int deckIndex, int cueIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return "no deck";
    }
    const Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
      return "no cue";
    }
    // A SCRIPT THAT RUNS A SCRIPT IS FINE. A script that runs ITSELF is not,
    // and neither is a pair that run each other -- both hang the app with no
    // way back. Depth is the guard because it catches every shape of it,
    // including ones that are not literally a cycle.
    if (scriptDepth_ >= kMaxScriptDepth) {
      const std::string why = "script nesting stopped at " +
                              std::to_string(kMaxScriptDepth) + " deep";
      triggerToast(why);
      showLog("SCRIPT", why);
      return why;
    }

    // COPIED before anything runs: a line can delete the cue it is written on.
    const std::string text = deck.cues[cueIndex].scriptText;
    const std::string name = deck.cues[cueIndex].name;

    // THE DISPATCHER'S REPLY STATE IS SAVED AND PUT BACK.
    //
    // handleRemoteCommand writes remoteCommandRecognized_, _Detail_ and
    // _Error_, and this calls it in a loop -- so a script containing one bad
    // line left those flags set to that line's failure, and whatever asked
    // for the script (the socket, a TAKE) reported ITSELF as unknown. Caught
    // by the test: `SCRIPTCUE RUN` on a script with a typo in it answered
    // "ERR unknown command: SCRIPTCUE".
    const bool savedRecognized = remoteCommandRecognized_;
    const std::string savedDetail = remoteCommandDetail_;
    const std::string savedError = remoteCommandError_;

    ++scriptDepth_;
    int ran = 0;
    int failed = 0;
    std::string firstError;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
      // A trailing CR from a file that travelled through Windows, a blank
      // line, and a comment are all "nothing to do" rather than errors.
      if (!line.empty() && line.back() == '\r') {
        line.pop_back();
      }
      const std::string trimmed = trim(line);
      if (trimmed.empty() || trimmed.front() == '#' ||
          trimmed.compare(0, 2, "//") == 0) {
        continue;
      }
      ++ran;
      // Straight into the dispatcher the socket uses, so a script line means
      // exactly what the same line typed over the wire means. There is no
      // second interpretation of the protocol to keep in step with this one.
      remoteCommandRecognized_ = true;
      remoteCommandDetail_.clear();
      remoteCommandError_.clear();
      handleRemoteCommand(trimmed);
      if (!remoteCommandRecognized_ || !remoteCommandError_.empty()) {
        ++failed;
        if (firstError.empty()) {
          firstError = trimmed + (remoteCommandError_.empty()
                                    ? std::string(" - unknown command")
                                    : (" - " + remoteCommandError_));
        }
      }
    }
    --scriptDepth_;
    remoteCommandRecognized_ = savedRecognized;
    remoteCommandDetail_ = savedDetail;
    remoteCommandError_ = savedError;

    std::string did = name + ": " + std::to_string(ran) + " line" +
                      (ran == 1 ? "" : "s");
    if (failed > 0) {
      // THE FAILURES ARE NAMED, not counted silently. A script that half-ran
      // and said "ok" is the worst outcome available here.
      did += ", " + std::to_string(failed) + " failed - " + firstError;
    }
    showLog("SCRIPT", did);
    triggerToast(did);
    return did;
  }

  // ── DMX CUES ──────────────────────────────────────────────────────────
  //
  // A cue that sends channel levels over Art-Net, with a fade time. NOT a
  // lighting console: "house lights to 20% on cue 14" is the case, and it is
  // served at a fraction of the cost of patch, instruments, groups and
  // submasters -- see the plan's Phase 5, which recommends exactly this and
  // recommends against the console.
  //
  // The app already LISTENED to Art-Net and could not speak it, the same shape
  // MIDI was in this morning.
  struct DmxUniverse {
    int universe = 0;
    bool sacn = false;            // ANSI E1.31 instead of Art-Net
    std::string host;
    int port = 6454;
    std::array<std::uint8_t, 512> level {};   // where the levels are now
    std::array<std::uint8_t, 512> from {};    // where a fade started
    std::array<std::uint8_t, 512> to {};      // where it is going
    bool fading = false;
    double fadeSeconds = 0.0;
    Uint64 fadeStartMs = 0;
    std::uint8_t sequence = 1;
  };
  std::vector<DmxUniverse> dmxUniverses_;
  // A fixture a DMX cue left oscillating, by fixture name. Runs until a later
  // cue sets that fixture, or a blackout.
  struct DmxModulator {
    CueFixtureLevel level;
    deckboy::fixtures::Fixture fixture;
    int universe = 0;
    bool sacn = false;
  };
  std::map<std::string, DmxModulator> dmxModulators_;
  // THE VIDEO-ROLL DIP: 0 = not dipped, 1 = fully dipped, ramped over the
  // fade time. Applied to what is SENT, never to the levels themselves, so
  // the lights come back to exactly where they were, LFOs and all.
  double videoDipAmount_ = 0.0;
  Uint64 videoDipTickMs_ = 0;

  // A video cue playing on any deck Output 1 shows.
  bool videoRolling() const {
    if (project_.outputs.empty()) return false;
    const int programme = std::max(0, primaryProgrammeOutputIndex(-1));
    for (const auto& [deck, layer] : layeredDeckEntriesForOutput(programme)) {
      (void)layer;
      const Cue* cue = activeCuePtr(deck);
      const MediaEngine* engine = mediaEngineForDeck(deck);
      if (cue && engine && cue->kind == CueKind::Video &&
          engine->state() == TransportState::Playing && engine->hasPictureToShow()) {
        return true;
      }
    }
    return false;
  }

  void serviceVideoDip(Uint64 now) {
    const double dt = videoDipTickMs_ ? static_cast<double>(now - videoDipTickMs_) / 1000.0 : 0.0;
    videoDipTickMs_ = now;
    const bool any = std::any_of(project_.fixtures.begin(), project_.fixtures.end(),
                                 [](const deckboy::fixtures::Fixture& f) { return f.videoDip >= 0; });
    const double want = project_.videoDipEnabled && any && videoRolling() ? 1.0 : 0.0;
    const double fade = std::clamp(project_.videoDipFadeSeconds, 0.0, 30.0);
    const double step = fade <= 0.0 ? 1.0 : dt / fade;
    if (want > videoDipAmount_) videoDipAmount_ = std::min(want, videoDipAmount_ + step);
    else if (want < videoDipAmount_) videoDipAmount_ = std::max(want, videoDipAmount_ - step);
  }

  void applyVideoDip(const DmxUniverse& u, std::vector<std::uint8_t>& out) const {
    if (videoDipAmount_ <= 0.0) return;
    for (const auto& fixture : project_.fixtures) {
      if (fixture.videoDip < 0) continue;
      // A fixture's universe number, whichever network it went out on.
      const int number = u.sacn ? std::max(1, fixture.universe) : fixture.universe;
      if (number != u.universe) continue;
      deckboy::fixtures::applyDip(out.data(), fixture, fixture.videoDip / 100.0, videoDipAmount_);
    }
  }

  static std::string videoDipLabel(int dip) {
    return dip < 0 ? std::string("LEAVE") : dip == 0 ? std::string("DIP OFF") : "DIP " + std::to_string(dip) + "%";
  }

  void cycleFixtureVideoDip(std::size_t index) {
    if (index >= project_.fixtures.size()) return;
    static const int kSteps[] = {-1, 0, 10, 20, 30, 50};
    int& dip = project_.fixtures[index].videoDip;
    std::size_t at = 0;
    for (std::size_t i = 0; i < std::size(kSteps); ++i) if (kSteps[i] == dip) at = i;
    dip = kSteps[(at + 1) % std::size(kSteps)];
    markProjectDirty();
  }
  struct DmxFind {
    bool active = false;
    deckboy::fixtures::Fixture fixture;
    int universe = 0;
    bool sacn = false;
    Uint64 untilMs = 0;
    std::vector<std::pair<int, std::uint8_t>> saved;
  } dmxFind_;

  // The selected DMX cue's entry for the patch's fixture `row`, or null when
  // the cue leaves that fixture alone.
  CueFixtureLevel* selectedDmxFixtureLevel(int row) {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Dmx || row < 0 || row >= static_cast<int>(project_.fixtures.size())) {
      return nullptr;
    }
    const std::string& name = project_.fixtures[static_cast<std::size_t>(row)].name;
    for (CueFixtureLevel& level : cue->dmxFixtures) {
      if (level.fixture == name) return &level;
    }
    return nullptr;
  }

  void toggleDmxFixtureIncluded(int row) {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Dmx || row < 0 || row >= static_cast<int>(project_.fixtures.size())) return;
    const std::string& name = project_.fixtures[static_cast<std::size_t>(row)].name;
    auto& list = cue->dmxFixtures;
    auto it = std::find_if(list.begin(), list.end(), [&](const CueFixtureLevel& l) { return l.fixture == name; });
    if (it != list.end()) {
      list.erase(it);
      triggerToast(name + ": left as it is");
    } else {
      CueFixtureLevel level;
      level.fixture = name;
      list.push_back(level);
      triggerToast(name + ": sent by this cue");
    }
    markProjectDirty();
  }

  void nudgeDmxFixtureLevel(int row, float delta) {
    CueFixtureLevel* level = selectedDmxFixtureLevel(row);
    if (!level) {
      toggleDmxFixtureIncluded(row);
      level = selectedDmxFixtureLevel(row);
      if (!level) return;
      level->intensity = delta > 0.0f ? 0.05f : 0.0f;
    } else {
      level->intensity = std::clamp(std::round((level->intensity + delta) * 100.0f) / 100.0f, 0.0f, 1.0f);
    }
    markProjectDirty();
  }

  void cycleDmxFixtureColour(int row) {
    CueFixtureLevel* level = selectedDmxFixtureLevel(row);
    if (!level) return;
    level->colour = level->colour + 1 >= deckboy::fixtures::kColourCount ? 0 : level->colour + 1;
    markProjectDirty();
  }

  // ── THE PATCH, EDITED ─────────────────────────────────────────────────
  std::string addFixture(const std::string& wantedName, deckboy::fixtures::FixtureType type,
                         int universe, int address) {
    std::string name = trim(wantedName);
    if (name.empty()) {
      for (int n = 1; n < 10000; ++n) {
        name = "Fixture " + std::to_string(n);
        if (!patchedFixture(name)) break;
      }
    }
    if (patchedFixture(name)) return "ERR " + name + " is already in the patch";
    deckboy::fixtures::Fixture fixture;
    fixture.name = name;
    fixture.type = type;
    fixture.universe = std::clamp(universe, 0, 63999);
    fixture.address = address > 0 ? std::clamp(address, 1, 512)
                                   : deckboy::fixtures::nextFreeAddress(project_.fixtures, fixture.universe, type);
    if (fixture.address < 1) return "ERR universe " + std::to_string(fixture.universe) + " is full";
    project_.fixtures.push_back(fixture);
    markProjectDirty();
    return name + " at " + std::to_string(fixture.universe) + "/" + std::to_string(fixture.address);
  }

  void renameFixture(std::size_t index, const std::string& wanted) {
    const std::string name = trim(wanted);
    if (index >= project_.fixtures.size() || name.empty()) return;
    if (patchedFixture(name)) {
      triggerToast(name + " is already in the patch", ToastKind::Warning, kToastReadableMs);
      return;
    }
    const std::string old = project_.fixtures[index].name;
    project_.fixtures[index].name = name;
    for (Deck& deck : project_.decks) {
      for (Cue& cue : deck.cues) {
        for (CueFixtureLevel& level : cue.dmxFixtures) {
          if (level.fixture == old) level.fixture = name;
        }
      }
    }
    dmxModulators_.erase(old);
    markProjectDirty();
  }

  void removeFixture(std::size_t index) {
    if (index >= project_.fixtures.size()) return;
    const std::string name = project_.fixtures[index].name;
    int cues = 0;
    for (Deck& deck : project_.decks) {
      for (Cue& cue : deck.cues) {
        const auto before = cue.dmxFixtures.size();
        cue.dmxFixtures.erase(std::remove_if(cue.dmxFixtures.begin(), cue.dmxFixtures.end(),
                                             [&](const CueFixtureLevel& l) { return l.fixture == name; }),
                              cue.dmxFixtures.end());
        if (cue.dmxFixtures.size() != before) ++cues;
      }
    }
    dmxModulators_.erase(name);
    project_.fixtures.erase(project_.fixtures.begin() + static_cast<std::ptrdiff_t>(index));
    markProjectDirty();
    triggerToast(name + " removed" + (cues ? " (and from " + std::to_string(cues) + " cue" +
                                               (cues == 1 ? ")" : "s)") : std::string()));
  }

  bool handleFixtureSettingsClick(int action) {
    if (action == kSettingsActionVideoDipToggle) {
      project_.videoDipEnabled = !project_.videoDipEnabled;
      markProjectDirty();
      triggerToast(project_.videoDipEnabled ? "lights dip when a video rolls" : "video dip off");
      return true;
    }
    if (action == kSettingsActionVideoDipFade) {
      openInlineTextEditor("fixture.dipfade", "Video dip fade", "Seconds (0-30)",
                           fmtFloat(static_cast<float>(project_.videoDipFadeSeconds), 1),
                           [this](const std::string& value) {
        const double s = deckboy::core::utils::finiteAtofD(value.c_str());
        if (trim(value).empty() || s < 0.0 || s > 30.0) {
          triggerToast("video dip fade: 0-30 seconds", ToastKind::Warning, kToastReadableMs);
          return;
        }
        project_.videoDipFadeSeconds = s;
        markProjectDirty();
      });
      return true;
    }
    if (action == kSettingsActionFixtureAdd) {
      const int universe = project_.fixtures.empty() ? 0 : project_.fixtures.back().universe;
      const std::string did = addFixture("", deckboy::fixtures::FixtureType::Dimmer, universe, 0);
      triggerToast(did.rfind("ERR ", 0) == 0 ? did.substr(4) : did + " added");
      return true;
    }
    if (action < kSettingsActionFixtureRowBase || action >= kSettingsActionFixtureEnd) return false;
    const int packed = action - kSettingsActionFixtureRowBase;
    const std::size_t index = static_cast<std::size_t>(packed / kSettingsActionFixtureRowStride);
    const int field = packed % kSettingsActionFixtureRowStride;
    if (index >= project_.fixtures.size()) return true;
    deckboy::fixtures::Fixture& fixture = project_.fixtures[index];
    switch (field) {
      case 0:
        openInlineTextEditor("fixture.name", "Rename fixture", "Fixture name", fixture.name,
                             [this, index](const std::string& value) { renameFixture(index, value); });
        break;
      case 1:
        fixture.type = static_cast<deckboy::fixtures::FixtureType>(
          (static_cast<int>(fixture.type) + 1) % static_cast<int>(deckboy::fixtures::FixtureType::Count));
        markProjectDirty();
        break;
      case 2:
        openInlineTextEditor("fixture.universe", "Fixture universe", "Universe (0-63999)",
                             std::to_string(fixture.universe), [this, index](const std::string& value) {
          if (index >= project_.fixtures.size()) return;
          const int n = std::atoi(value.c_str());
          if (trim(value).empty() || n < 0 || n > 63999) {
            triggerToast("universe: 0-63999", ToastKind::Warning, kToastReadableMs);
            return;
          }
          project_.fixtures[index].universe = n;
          markProjectDirty();
        });
        break;
      case 3:
        openInlineTextEditor("fixture.address", "Fixture address", "First channel (1-512)",
                             std::to_string(fixture.address), [this, index](const std::string& value) {
          if (index >= project_.fixtures.size()) return;
          const int n = std::atoi(value.c_str());
          if (n < 1 || n > 512) {
            triggerToast("address: 1-512", ToastKind::Warning, kToastReadableMs);
            return;
          }
          project_.fixtures[index].address = n;
          markProjectDirty();
        });
        break;
      case 4:
        triggerToast(findFixture(fixture.name));
        break;
      case 5:
        removeFixture(index);
        break;
      case 6:
        cycleFixtureVideoDip(index);
        break;
      default:
        break;
    }
    return true;
  }

  const deckboy::fixtures::Fixture* patchedFixture(const std::string& name) const {
    for (const auto& fixture : project_.fixtures) {
      if (fixture.name == name) return &fixture;
    }
    return nullptr;
  }

  DmxUniverse* findDmxUniverse(int universe, bool sacn) {
    for (DmxUniverse& u : dmxUniverses_) {
      if (u.universe == universe && u.sacn == sacn) return &u;
    }
    return nullptr;
  }

  // FIND: flash one fixture to full white for two seconds on the universe it
  // was last sent on (Art-Net broadcast when nothing has been sent yet).
  std::string findFixture(const std::string& name) {
    const deckboy::fixtures::Fixture* fixture = patchedFixture(name);
    if (!fixture) return name + " is not in the patch";
    if (dmxFind_.active) {
      if (DmxUniverse* u = findDmxUniverse(dmxFind_.universe, dmxFind_.sacn)) {
        for (const auto& [channel, value] : dmxFind_.saved) u->level[static_cast<std::size_t>(channel - 1)] = value;
      }
    }
    DmxUniverse* u = findDmxUniverse(fixture->universe, false);
    if (!u) u = findDmxUniverse(fixture->universe, true);
    if (!u) u = &dmxUniverseFor(std::clamp(fixture->universe, 0, 32767), "255.255.255.255", 6454);
    dmxFind_.active = true;
    dmxFind_.fixture = *fixture;
    dmxFind_.universe = u->universe;
    dmxFind_.sacn = u->sacn;
    dmxFind_.untilMs = SDL_GetTicks() + 2000;
    dmxFind_.saved.clear();
    for (const auto& [channel, value] : deckboy::fixtures::fixtureChannels(*fixture, 1.0, 0)) {
      (void)value;
      dmxFind_.saved.emplace_back(channel, u->level[static_cast<std::size_t>(channel - 1)]);
    }
    return "finding " + name;
  }
  std::uint8_t sacnCid_[16] {};
  bool sacnCidReady_ = false;
  Uint64 dmxLastSendMs_ = 0;

  DmxUniverse& dmxUniverseFor(int universe, const std::string& host, int port, bool sacn = false) {
    for (DmxUniverse& u : dmxUniverses_) {
      if (u.universe == universe && u.sacn == sacn) {
        u.host = host;
        u.port = port;
        return u;
      }
    }
    DmxUniverse added;
    added.universe = universe;
    added.sacn = sacn;
    added.host = host;
    added.port = port;
    dmxUniverses_.push_back(added);
    return dmxUniverses_.back();
  }

  std::string fireDmxCue(int deckIndex, int cueIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return "no deck";
    }
    const Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
      return "no cue";
    }
    const Cue& cue = deck.cues[cueIndex];

    auto parsed = deckboy::platform::parseDmxChannelSpec(cue.dmxChannels);
    // NOTHING, rather than as much as it could read. A DMX line that
    // half-applies is a lighting state nobody asked for.
    if (!cue.dmxChannels.empty() && (!parsed || parsed->empty())) {
      const std::string why = cue.name + ": channel list is not readable";
      triggerToast(why);
      return why;
    }
    // Fixtures by name, from the patch. A name the patch no longer has stops
    // the cue for the same reason: half a look is not the look.
    std::vector<std::pair<const CueFixtureLevel*, const deckboy::fixtures::Fixture*>> fixtures;
    for (const CueFixtureLevel& level : cue.dmxFixtures) {
      const deckboy::fixtures::Fixture* found = patchedFixture(level.fixture);
      if (!found) {
        const std::string why = cue.name + ": " + level.fixture + " is not in the patch";
        triggerToast(why);
        return why;
      }
      fixtures.emplace_back(&level, found);
    }
    if (fixtures.empty() && (!parsed || parsed->empty())) {
      const std::string why = cue.name + ": no fixtures or channels set";
      triggerToast(why);
      return why;
    }

    const bool sacn = cue.dmxProtocol == "sacn";
    const auto destination = deckboy::platform::dmxDestinationForCue(trim(cue.dmxHost), sacn, cue.dmxUniverse);
    const std::string& host = destination.host;
    if (!destination.ok()) {
      const std::string why = cue.name + ": " + host + " is not an IPv4 address";
      triggerToast(why);
      return why;
    }

    const int port = sacn ? (cue.dmxPort == 6454 ? deckboy::platform::kSacnPort : std::clamp(cue.dmxPort, 1, 65535))
                          : std::clamp(cue.dmxPort, 1, 65535);
    auto universeFor = [&](int number) -> DmxUniverse& {
      const int clamped = sacn ? std::clamp(number, 1, 63999) : std::clamp(number, 0, 32767);
      return dmxUniverseFor(clamped, destination.forUniverse(clamped), port, sacn);
    };
    // Every universe this cue touches starts its fade from WHERE THE LEVELS
    // ARE, not from zero, so a cue that takes the house from 80% to 20% does
    // not dip to black on the way.
    std::vector<DmxUniverse*> touched;
    auto begin = [&](DmxUniverse& u) {
      if (std::find(touched.begin(), touched.end(), &u) == touched.end()) {
        u.from = u.level;
        u.to = u.level;
        touched.push_back(&u);
      }
    };
    int channelCount = 0;
    for (const auto& [level, fixture] : fixtures) {
      DmxUniverse& u = universeFor(fixture->universe);
      begin(u);
      for (const auto& [channel, value] : deckboy::fixtures::fixtureChannels(*fixture, level->intensity, level->colour)) {
        u.to[static_cast<std::size_t>(channel - 1)] = value;
        ++channelCount;
      }
      // A fixture this cue sets is this cue's now: an oscillator a previous
      // cue left on it stops, and this cue's own (if any) takes over.
      dmxModulators_.erase(fixture->name);
      if (level->intensityLfo.on || level->colourLfo.on) {
        DmxModulator mod;
        mod.level = *level;
        mod.fixture = *fixture;
        mod.universe = u.universe;
        mod.sacn = u.sacn;
        dmxModulators_[fixture->name] = mod;
      }
    }
    // The hand-written channels go last, so one can override a fixture.
    if (parsed && !parsed->empty()) {
      DmxUniverse& u = universeFor(cue.dmxUniverse);
      begin(u);
      for (const auto& [channel, value] : *parsed) {
        u.to[static_cast<std::size_t>(channel - 1)] = value;
        ++channelCount;
      }
    }
    const double fade = std::max(0.0, cue.dmxFadeSeconds);
    for (DmxUniverse* u : touched) {
      u->fadeSeconds = fade;
      if (fade <= 0.0) {
        u->level = u->to;
        u->fading = false;
      } else {
        u->fading = true;
        u->fadeStartMs = SDL_GetTicks();
      }
    }

    std::string universes;
    for (DmxUniverse* u : touched) universes += (universes.empty() ? "" : ", ") + std::to_string(u->universe);
    const std::string did = (fixtures.empty() ? std::string()
                               : std::to_string(fixtures.size()) + " fixture" + (fixtures.size() == 1 ? "" : "s") + ", ") +
      std::to_string(channelCount) + " channel" + (channelCount == 1 ? "" : "s") + " on universe " +
      universes + (sacn ? " (sACN)" : "") +
      (fade > 0.0 ? (" over " + formatSeconds(fade)) : std::string(" now"));
    showLog("DMX", did);
    triggerToast(did);
    return did;
  }

  // Called every tick. Art-Net nodes expect a CONTINUOUS stream and hold their
  // last value only briefly, so this keeps sending at about 30 Hz for as long
  // as any universe has been touched -- which is what a lighting output does,
  // and what stops a rig snapping back between cues.
  void serviceDmx() {
    if (dmxUniverses_.empty()) {
      return;
    }
    const Uint64 now = SDL_GetTicks();
    serviceVideoDip(now);

    for (DmxUniverse& u : dmxUniverses_) {
      if (!u.fading) {
        continue;
      }
      const double elapsed = static_cast<double>(now - u.fadeStartMs) / 1000.0;
      if (u.fadeSeconds <= 0.0 || elapsed >= u.fadeSeconds) {
        // LANDS EXACTLY on the target, for the same reason the fade cue does:
        // a house light that finishes at 19% instead of 20% is invisible in
        // rehearsal and visible on the night.
        u.level = u.to;
        u.fading = false;
        continue;
      }
      const double t = elapsed / u.fadeSeconds;
      for (std::size_t i = 0; i < u.level.size(); ++i) {
        const double a = static_cast<double>(u.from[i]);
        const double b = static_cast<double>(u.to[i]);
        u.level[i] = static_cast<std::uint8_t>(std::lround(a + (b - a) * t));
      }
    }

    // FIXTURE OSCILLATORS, over whatever the fades left. A fixture's own fade
    // lands first: an oscillator starts once its universe has arrived.
    for (auto& [name, mod] : dmxModulators_) {
      DmxUniverse* u = findDmxUniverse(mod.universe, mod.sacn);
      if (!u || u->fading) continue;
      const double audio01 = std::clamp(reactiveAudioLevel_, 0.0, 1.0);
      const float intensity = deckboy::effects::lfoApply(mod.level.intensityLfo, mod.level.intensity,
                                                         lfoSeconds_, lfoBeats_, audio01);
      double hueTurn = 0.0;
      if (mod.level.colourLfo.on) {
        // Depth is how far round the colour wheel it travels, centred on the
        // colour that was set.
        const double unit = deckboy::effects::lfoUnitValue(mod.level.colourLfo, lfoSeconds_, lfoBeats_, audio01);
        hueTurn = (unit - 0.5) * static_cast<double>(mod.level.colourLfo.depth);
      }
      const int colour = mod.level.colourLfo.on && mod.level.colour < 0 ? 0 : mod.level.colour;
      for (const auto& [channel, value] : deckboy::fixtures::fixtureChannels(mod.fixture, intensity, colour, hueTurn)) {
        u->level[static_cast<std::size_t>(channel - 1)] = value;
      }
    }
    // FIND: a fixture at full white for two seconds, then back.
    if (dmxFind_.active) {
      DmxUniverse* u = findDmxUniverse(dmxFind_.universe, dmxFind_.sacn);
      if (u) {
        if (now >= dmxFind_.untilMs) {
          for (const auto& [channel, value] : dmxFind_.saved) u->level[static_cast<std::size_t>(channel - 1)] = value;
          dmxFind_.active = false;
        } else {
          for (const auto& [channel, value] : deckboy::fixtures::fixtureChannels(dmxFind_.fixture, 1.0, 0)) {
            u->level[static_cast<std::size_t>(channel - 1)] = value;
          }
        }
      } else {
        dmxFind_.active = false;
      }
    }

    // 30 Hz. Faster buys nothing a lighting rig can use and costs a packet per
    // universe per frame on a network that is carrying a show.
    if (now - dmxLastSendMs_ < 33) {
      return;
    }
    dmxLastSendMs_ = now;
    if (companionUdpSocket_ == deckboy::platform::kInvalidSocket) {
      return;
    }
    for (DmxUniverse& u : dmxUniverses_) {
      sockaddr_in target {};
      target.sin_family = AF_INET;
      target.sin_port = htons(static_cast<uint16_t>(u.port));
      if (inet_pton(AF_INET, u.host.c_str(), &target.sin_addr) != 1) {
        continue;
      }
      std::vector<std::uint8_t> channels(u.level.begin(), u.level.end());
      applyVideoDip(u, channels);
      if (u.sacn && !sacnCidReady_) {
        // One source identity per run, as E1.31 asks of a sender.
        std::random_device device;
        for (auto& b : sacnCid_) b = static_cast<std::uint8_t>(device() & 0xFF);
        sacnCidReady_ = true;
      }
      const auto packet = u.sacn
        ? deckboy::platform::buildSacnPacket(u.universe, channels, u.sequence, sacnCid_, "Deckboy")
        : deckboy::platform::buildArtDmxPacket(u.universe, channels, u.sequence);
      // The sequence byte wraps 1..255; 0 means "sequencing disabled" and must
      // not appear in a stream that is using it.
      u.sequence = u.sequence == 255 ? 1 : static_cast<std::uint8_t>(u.sequence + 1);
      sendto(companionUdpSocket_, reinterpret_cast<const char*>(packet.data()),
             static_cast<int>(packet.size()), 0,
             reinterpret_cast<const sockaddr*>(&target),
             static_cast<socklen_t>(sizeof(target)));
    }
  }

  // Everything to zero, on every universe this session has touched. The one
  // thing a lighting output must always be able to do.
  std::string dmxBlackout() {
    dmxModulators_.clear();
    videoDipAmount_ = 0.0;
    dmxFind_.active = false;
    if (dmxUniverses_.empty()) {
      return "no DMX universes in use";
    }
    for (DmxUniverse& u : dmxUniverses_) {
      u.level.fill(0);
      u.to.fill(0);
      u.from.fill(0);
      u.fading = false;
    }
    const std::string did = "DMX blackout on " +
      std::to_string(dmxUniverses_.size()) + " universe(s)";
    showLog("DMX", did);
    triggerToast(did);
    return did;
  }

  // ── THE AUDIO CROSSPOINT MATRIX ───────────────────────────────────────
  //
  // How much of a cue's left and right reaches each channel of the deck's
  // audio device. QLab's signature audio feature, and the thing that makes a
  // 64-channel Dante or ASIO interface worth having.
  static constexpr int kMatrixSources = kMaxCueAudioSources;

  // `output` names a named output (the playlist is in the patch), and `dest`
  // is then its channel, 0 or 1; empty is a channel of the deck's device.
  float cueMatrixGain(const Cue& cue, int source, int dest, const std::string& output = {}) const {
    for (const AudioCrosspoint& p : cue.audioMatrix) {
      if (p.source == source && p.dest == dest && p.output == output) {
        return p.gain;
      }
    }
    return 0.0f;
  }

  void setCueMatrixGain(Cue& cue, int source, int dest, float gain, const std::string& output = {}) {
    auto& list = cue.audioMatrix;
    for (auto it = list.begin(); it != list.end(); ++it) {
      if (it->source == source && it->dest == dest && it->output == output) {
        if (gain <= 0.0f) {
          // A ZERO CELL IS THE ABSENCE OF A CELL. Keeping zeroes would grow
          // the show file by a 2xN grid per cue and mean "silent" and "not
          // routed" were two different things that look identical.
          list.erase(it);
        } else {
          it->gain = gain;
        }
        markProjectDirty();
        return;
      }
    }
    if (gain > 0.0f) {
      list.push_back(AudioCrosspoint {source, dest, gain, output});
      markProjectDirty();
    }
  }

  // The grid's columns on a playlist in the patch: each named output's
  // channels in order, "FOH L", "FOH R", "SUB". A column is packed as
  // output * 2 + its channel, which stays inside one row of the cell param.
  struct MatrixNamedColumn {
    std::string output;
    int outputIndex = 0;
    int channel = 0;
    int width = 2;
  };
  std::vector<MatrixNamedColumn> matrixNamedColumns() const {
    std::vector<MatrixNamedColumn> columns;
    for (std::size_t i = 0; i < project_.namedAudioOutputs.size(); ++i) {
      const NamedAudioOutput& named = project_.namedAudioOutputs[i];
      for (int k = 0; k < std::max(1, named.width); ++k) {
        MatrixNamedColumn column;
        column.output = named.name;
        column.outputIndex = static_cast<int>(i);
        column.channel = k;
        column.width = named.width;
        columns.push_back(column);
      }
    }
    return columns;
  }

  // Click a cell to walk it: off -> full -> -3 -> -6 -> -12 -> off.
  //
  // A cycle rather than a drag, because the grid is a grid of small squares
  // and a drag in one would be a drag in all of them. The steps are the ones
  // an operator actually reaches for; anything between them is a job for the
  // remote verb, which takes a number.
  void cycleCueMatrixCell(int packed) {
    Cue* cue = selectedCueMutable();
    if (!cue) {
      return;
    }
    const int source = packed / MediaEngine::kMaxAudioMatrixOuts;
    int dest = packed % MediaEngine::kMaxAudioMatrixOuts;
    if (source < 0 || source >= kMatrixSources) {
      return;
    }
    // In the patch the cell is a named output's channel, packed output * 2 + k.
    std::string output;
    if (deckInPatch(focusedDeck())) {
      const int which = dest / 2;
      if (which >= static_cast<int>(project_.namedAudioOutputs.size())) return;
      output = project_.namedAudioOutputs[static_cast<std::size_t>(which)].name;
      dest %= 2;
    }
    const float now = cueMatrixGain(*cue, source, dest, output);
    float next = 0.0f;
    if (now <= 0.0f)            next = 1.0f;     // off  -> full
    else if (now > 0.85f)       next = 0.707f;   // full -> -3 dB
    else if (now > 0.6f)        next = 0.5f;     // -3   -> -6 dB
    else if (now > 0.35f)       next = 0.25f;    // -6   -> -12 dB
    else                        next = 0.0f;     // -12  -> off
    setCueMatrixGain(*cue, source, dest, next, output);
    refreshLiveCueAudioMatrix();
  }

  // A matrix edit has to reach the engine NOW, not at the next cue change: an
  // operator ringing out a PA is listening while they click.
  void refreshLiveCueAudioMatrix() {
    const int deckIndex = project_.focusedDeckIndex;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    const Deck& deck = project_.decks[deckIndex];
    if (deck.activeIndex < 0 || deck.activeIndex != deck.selectedIndex ||
        deck.activeIndex >= static_cast<int>(deck.cues.size())) {
      return;
    }
    if (MediaEngine* engine = mediaEngineForDeck(deckIndex)) {
      // In the patch the engine works the gains out itself from the cue on
      // its next sync (publishPatchGains); writing the channel matrix here
      // would put the old meaning over the patch's gains for a tick.
      if (engine->patchRoutingActive()) {
        return;
      }
      const Cue& cue = deck.cues[deck.activeIndex];
      if (cue.audioMatrix.empty()) {
        engine->clearAudioMatrix();
      } else {
        engine->setAudioMatrix(cue.audioMatrix);
      }
    }
  }

  // Start from what the cue does today, so turning the matrix on never changes
  // the sound. Without this the first click would silence a cue that was
  // happily playing, which is the worst possible introduction to a feature.
  void seedCueMatrixFromPair() {
    Cue* cue = selectedCueMutable();
    if (!cue || !cue->audioMatrix.empty()) {
      return;
    }
    const Deck& deck = focusedDeck();
    if (deckInPatch(deck)) {
      // IN THE PATCH, what the cue does today is the playlist's crosspoints,
      // so the matrix opens as those, by name.
      for (const NamedAudioOutput& named : project_.namedAudioOutputs) {
        const AudioPatchPoint* point = audioPatchPoint(deck, named.name);
        if (!point) continue;
        const float gain = static_cast<float>(std::pow(10.0, point->gainDb / 20.0));
        if (cue->audioChannelMode) {
          for (int c = 0; c < named.width; ++c) {
            const int source = named.firstChannel - 1 + c;
            if (source < cueAudioSourceCount(*cue)) cue->audioMatrix.push_back(AudioCrosspoint {source, c, gain, named.name});
          }
        } else if (named.width >= 2) {
          cue->audioMatrix.push_back(AudioCrosspoint {0, 0, gain, named.name});
          cue->audioMatrix.push_back(AudioCrosspoint {1, 1, gain, named.name});
        } else {
          cue->audioMatrix.push_back(AudioCrosspoint {0, 0, gain * 0.5f, named.name});
          cue->audioMatrix.push_back(AudioCrosspoint {1, 0, gain * 0.5f, named.name});
        }
      }
      markProjectDirty();
      refreshLiveCueAudioMatrix();
      triggerToast("matrix on, routed as the patch had it");
      return;
    }
    if (cue->audioChannelMode) {
      for (int c = 0; c < cueAudioSourceCount(*cue); ++c)
        cue->audioMatrix.push_back(AudioCrosspoint {c, c, 1.0f});
      markProjectDirty();
      refreshLiveCueAudioMatrix();
      return;
    }
    const int pair = std::clamp(cue->audioOutputPair, 0, 31);
    cue->audioMatrix.push_back(AudioCrosspoint {0, pair * 2, 1.0f});
    cue->audioMatrix.push_back(AudioCrosspoint {1, pair * 2 + 1, 1.0f});
    markProjectDirty();
    refreshLiveCueAudioMatrix();
    triggerToast("matrix on, routed as it was");
  }

  void clearCueMatrix() {
    Cue* cue = selectedCueMutable();
    if (!cue) {
      return;
    }
    cue->audioMatrix.clear();
    markProjectDirty();
    refreshLiveCueAudioMatrix();
    triggerToast("matrix off - back to the output pair");
  }

  // A fireside edit must reach the picture NOW: it is an animated pattern, so
  // the next frame rebuilds from the cue -- but the engine holds its own
  // snapshot, and without marking dirty the hearth would not change until
  // something else did.
  void nudgeFireside(int which, double delta) {
    Cue* cue = selectedCueMutable();
    if (!cue || !isFiresideType(normalizePatternTypeId(cue->path))) {
      return;
    }
    if (which == 0) {
      cue->firesideIntensity = std::clamp(cue->firesideIntensity + delta * 0.1, 0.2, 2.0);
    } else if (which == 1) {
      cue->firesideSparks = std::clamp(cue->firesideSparks + static_cast<int>(std::lround(delta * 4)), 0, 160);
    } else {
      // Wraps, so one row reaches all five views without a second button.
      // The `+ kFiresideViewCount` is what keeps a step backwards positive --
      // C++'s % would hand back -1 from view 0.
      cue->firesideView = (cue->firesideView + kFiresideViewCount + static_cast<int>(delta)) %
                          kFiresideViewCount;
      triggerToast(std::string("hearth window: ") +
                   firesideViewLabel(cue->firesideView));
    }
    markProjectDirty();
  }

  // ── PLAYING A MIDI FILE ───────────────────────────────────────────────
  //
  // Parsed once and cached by path, because a file with ten thousand events
  // is parsed in a millisecond but not sixty times a second.
  // HELD BY POINTER so the parsed files never move. A vector of them by
  // VALUE reallocates on push_back, which invalidates every pointer handed
  // out by an earlier call -- and this function hands out pointers: the
  // inspector holds one while it draws, and the player holds one while it
  // walks the events. It had not crashed yet because no caller kept one
  // across a second call, which is not a property anybody can rely on.
  struct LoadedMidiFile {
    std::unique_ptr<deckboy::platform::midi::File> file;
    std::string path;
  };
  std::vector<LoadedMidiFile> midiFileCache_;

  const deckboy::platform::midi::File* loadedMidiFile(const std::string& path) {
    for (const LoadedMidiFile& entry : midiFileCache_) {
      if (entry.path == path) {
        return entry.file.get();
      }
    }
    if (path.empty()) {
      return nullptr;
    }
    LoadedMidiFile entry;
    entry.path = path;
    entry.file = std::make_unique<deckboy::platform::midi::File>(
      deckboy::platform::midi::readMidiFile(path));
    // CACHED EVEN WHEN IT FAILED. Otherwise a file that cannot be parsed is
    // re-read from disk every frame for as long as the cue is selected.
    const deckboy::platform::midi::File* result = entry.file.get();
    midiFileCache_.push_back(std::move(entry));
    if (midiFileCache_.size() > 32) {
      midiFileCache_.erase(midiFileCache_.begin());
    }
    return result;
  }

  // Where each deck's MIDI file playhead had got to, so the next tick knows
  // which events it has already sent. Negative means "nothing sent yet".
  std::vector<double> midiFileSentUpTo_;
  // AND WHICH PORT IT WAS SENDING TO. Needed because the cue may be GONE by
  // the time we have to silence it -- re-racked, deleted, or replaced -- and
  // an all-notes-off sent to "the first available port" goes to the wrong
  // instrument while the notes it was meant to stop ring on for ever.
  std::vector<std::string> midiFilePortInUse_;

  // DECKBOY'S OWN SYNTH AS A MIDI FILE'S DESTINATION (James, 2026-11-15:
  // "synths can take midi files as cues, right?" ... "please do so for
  // midi"). A MIDI File cue whose port is this plays its notes on every synth
  // on air, the way MIDI IN and SYNTHNOTEON do: the sound synth (the chip, or
  // a hosted instrument) live on another playlist, and any video synth. The
  // chip has one voice, so the newest note wins; an instrument plays chords.
  // Only notes go there: the file's other messages have nothing to drive.
  static constexpr const char* kMidiPortDeckboySynth = "<deckboy synth>";
  static bool midiPortIsDeckboySynth(const std::string& port) { return port == kMidiPortDeckboySynth; }
  static std::string midiPortLabel(const std::string& port) {
    if (port.empty()) return "first available";
    if (midiPortIsDeckboySynth(port)) return "DECKBOY SYNTH";
    return port;
  }
  // What a deck's MIDI file holds down on the synth, so stopping it lets go
  // of ITS notes and not the ones someone is playing on the keyboard.
  struct MidiFileSynthState {
    std::set<int> held;
    int played = 0;        // notes sent since the take (MIDIFILE reports it)
    bool warned = false;   // "no synth is live" said once per take
  };
  std::vector<MidiFileSynthState> midiFileSynth_;

  MidiFileSynthState& midiFileSynthForDeck(int deckIndex) {
    if (midiFileSynth_.size() <= static_cast<std::size_t>(deckIndex)) {
      midiFileSynth_.resize(static_cast<std::size_t>(deckIndex) + 1);
    }
    return midiFileSynth_[static_cast<std::size_t>(deckIndex)];
  }

  // One note to every synth on air; returns how many played it.
  int playSynthNote(bool on, int note, int velocity) {
    int played = 0;
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
      if (deck.activeIndex < 0 || deck.activeIndex >= static_cast<int>(deck.cues.size())) continue;
      if (deck.cues[static_cast<std::size_t>(deck.activeIndex)].kind != CueKind::VideoSynth) continue;
      if (MediaEngine* vsEngine = mediaEngineForDeck(d)) {
        if (on) vsEngine->videoSynthKeyOn(note, velocity); else vsEngine->videoSynthKeyOff(note);
        ++played;
      }
    }
    if (Cue* cue = liveSynthCue()) {
      if (MediaEngine* engine = liveSynthEngine()) {
        const double hz = synthNoteToHz(note, cue->tone.synth.tuning, cue->tone.synth.referenceHz);
        if (on) engine->synthNoteOn(hz, velocity); else engine->synthNoteOff(hz);
        ++played;
      }
    }
    return played;
  }

  // A MIDI file message for the synth: note on and note off only.
  void sendMidiEventToSynth(int deckIndex, const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() < 3) return;
    const int kind = bytes[0] & 0xF0;
    const int note = bytes[1] & 0x7F;
    const int velocity = bytes[2] & 0x7F;
    MidiFileSynthState& synth = midiFileSynthForDeck(deckIndex);
    if (kind == 0x90 && velocity > 0) {
      synth.held.insert(note);
      ++synth.played;
      if (playSynthNote(true, note, velocity) == 0 && !synth.warned) {
        synth.warned = true;
        triggerToast("MIDI file to DECKBOY SYNTH: no synth is live. Put a synth cue live on another playlist",
                     ToastKind::Warning, kToastReadableMs);
      }
    } else if (kind == 0x80 || kind == 0x90) {
      synth.held.erase(note);
      playSynthNote(false, note, 0);
    }
  }

  void releaseMidiFileSynthNotes(int deckIndex) {
    MidiFileSynthState& synth = midiFileSynthForDeck(deckIndex);
    for (const int note : synth.held) playSynthNote(false, note, 0);
    synth.held.clear();
  }

  std::string& midiFilePortForDeck(int deckIndex) {
    if (midiFilePortInUse_.size() <= static_cast<std::size_t>(deckIndex)) {
      midiFilePortInUse_.resize(deckIndex + 1);
    }
    return midiFilePortInUse_[deckIndex];
  }

  double& midiFileCursorForDeck(int deckIndex) {
    if (midiFileSentUpTo_.size() <= static_cast<std::size_t>(deckIndex)) {
      midiFileSentUpTo_.resize(deckIndex + 1, -1.0);
    }
    return midiFileSentUpTo_[deckIndex];
  }

  // EVERY NOTE OFF ON EVERY CHANNEL. Sent whenever a MIDI file stops, is
  // re-racked or is scrubbed backwards, because a note-on whose note-off was
  // never reached is a note that plays until the instrument is power-cycled.
  // Two messages per channel: all-notes-off, then all-sound-off, because
  // plenty of instruments honour only one of them.
  void silenceMidiFile(const std::string& portName, int deckIndex) {
    if (midiPortIsDeckboySynth(portName)) {
      releaseMidiFileSynthNotes(deckIndex);
      return;
    }
    std::string reason;
    if (!ensureMidiOutPort(portName, reason)) {
      return;
    }
    auto& out = midiOut_;
    for (int channel = 0; channel < 16; ++channel) {
      const std::uint8_t status = static_cast<std::uint8_t>(0xB0 | channel);
      out.send({status, 0x7B, 0x00});   // all notes off
      out.send({status, 0x78, 0x00});   // all sound off
    }
  }

  // Called once a tick per deck. Sends everything between where the playhead
  // was and where it is now.
  void serviceMidiFileCues() {
    for (int deckIndex = 0; deckIndex < static_cast<int>(project_.decks.size()); ++deckIndex) {
      double& cursor = midiFileCursorForDeck(deckIndex);
      const Cue* cue = activeCuePtr(deckIndex);
      if (!cue || cue->kind != CueKind::MidiFile) {
        if (cursor >= 0.0) {
          // The cue has gone, so its port is remembered rather than asked
          // for -- see midiFilePortInUse_.
          silenceMidiFile(midiFilePortForDeck(deckIndex), deckIndex);
          cursor = -1.0;
        }
        continue;
      }
      midiFilePortForDeck(deckIndex) = cue->midiPortName;
      const MediaEngine* engine = mediaEngineForDeck(deckIndex);
      if (!engine) {
        continue;
      }
      if (engine->state() != TransportState::Playing) {
        if (cursor >= 0.0) {
          silenceMidiFile(cue->midiPortName, deckIndex);
          cursor = -1.0;
        }
        continue;
      }
      const deckboy::platform::midi::File* file =
        loadedMidiFile(resolvedCueFilesystemPathString(*cue, currentProjectFile_));
      if (!file || !file->ok || file->events.empty()) {
        continue;
      }
      const double now = engine->position();
      // A JUMP BACKWARDS is a scrub or a loop, not a gap to fill in. Sending
      // everything between the old position and the new one would replay the
      // whole file at once.
      if (now < cursor) {
        silenceMidiFile(cue->midiPortName, deckIndex);
        cursor = -1.0;
      }
      const bool toSynth = midiPortIsDeckboySynth(cue->midiPortName);
      if (cursor < 0.0) {   // a new take, or the top again
        MidiFileSynthState& synth = midiFileSynthForDeck(deckIndex);
        synth.played = 0;
        synth.warned = false;
      }
      std::string reason;
      if (!toSynth && !ensureMidiOutPort(cue->midiPortName, reason)) {
        continue;
      }
      for (const auto& event : file->events) {
        if (event.seconds <= cursor) {
          continue;
        }
        if (event.seconds > now) {
          break;   // sorted, so nothing after this is due either
        }
        if (toSynth) {
          sendMidiEventToSynth(deckIndex, event.bytes);
        } else {
          midiOut_.send(event.bytes);
        }
      }
      cursor = now;
    }
  }

  // Steps through the ports this machine actually has, ending on "first
  // available" -- which is what a rig with one interface wants and never has
  // to configure. Shared by the MIDI cue and the MIDI file cue, because a
  // port is a port.
  void cycleMidiPortForSelectedCue() {
    Cue* cue = selectedCueMutable();
    if (!cue) {
      return;
    }
    // A MIDI file can also play Deckboy's own synth: the ports, then
    // DECKBOY SYNTH, then "first available". A MIDI cue sends messages a
    // synth has no use for, so it has only the ports.
    std::vector<std::string> choices;
    for (const auto& port : deckboy::platform::midi::MidiOutput::listDevices()) choices.push_back(port.name);
    if (cue->kind == CueKind::MidiFile) choices.push_back(kMidiPortDeckboySynth);
    if (choices.empty()) {
      triggerToast("no MIDI output ports on this machine");
      return;
    }
    int at = -1;   // -1 is "first available"
    for (int i = 0; i < static_cast<int>(choices.size()); ++i) {
      if (choices[static_cast<std::size_t>(i)] == cue->midiPortName) {
        at = i;
        break;
      }
    }
    ++at;
    cue->midiPortName = (at >= static_cast<int>(choices.size()))
      ? std::string() : choices[static_cast<std::size_t>(at)];
    markProjectDirty();
    triggerToast(midiPortLabel(cue->midiPortName));
  }

  Cue* selectedTextCue() {
    Cue* cue = selectedCueMutable();
    return (cue && cue->kind == CueKind::Text) ? cue : nullptr;
  }

  void cycleTextAnimation() {
    Cue* cue = selectedTextCue();
    if (!cue) {
      return;
    }
    static const CueTextAnimation kOrder[] = {
      CueTextAnimation::None, CueTextAnimation::FadeIn,
      CueTextAnimation::Typewriter, CueTextAnimation::ScrollUp,
      CueTextAnimation::Crawl, CueTextAnimation::Pulse,
      CueTextAnimation::Wobble, CueTextAnimation::Bounce,
    };
    const int count = static_cast<int>(sizeof(kOrder) / sizeof(kOrder[0]));
    int at = 0;
    for (int i = 0; i < count; ++i) {
      if (kOrder[i] == cue->textAnimation) {
        at = i;
        break;
      }
    }
    cue->textAnimation = kOrder[(at + 1) % count];
    markProjectDirty();
    triggerToast(cueTextAnimationLabel(cue->textAnimation));
  }

  void cycleTextAlign() {
    Cue* cue = selectedTextCue();
    if (!cue) {
      return;
    }
    cue->textAlign = (cue->textAlign + 1) % 3;
    markProjectDirty();
  }

  // 0 size, 1 speed, 2 background
  void nudgeTextField(int which, double delta) {
    Cue* cue = selectedTextCue();
    if (!cue) {
      return;
    }
    if (which == 0) {
      cue->textSizePct = std::clamp(cue->textSizePct + delta * 1.0, 1.0, 100.0);
    } else if (which == 1) {
      cue->textSpeed = std::clamp(cue->textSpeed + delta * 0.1, 0.05, 20.0);
    } else {
      cue->textBgAlpha = std::clamp(cue->textBgAlpha + static_cast<int>(std::lround(delta * 16)), 0, 255);
    }
    markProjectDirty();
  }

  void editTextBody() {
    if (!selectedTextCue()) {
      return;
    }
    // The CODE editor, because it is the only multi-line one there is and a
    // title card with two lines is the normal case, not the exception.
    openCodeEditor();
  }

  // ── PRESETS ───────────────────────────────────────────────────────────
  //
  // See ShowPreset. Capture takes everything; recall puts back only what the
  // preset's scope says. A preset that recalls POSITION without CUES puts the
  // captured geometry on whatever each playlist is showing NOW -- which is
  // what "a preset for just positions" means to an operator.

  bool deckIsOnAir(int deckIndex) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size()) ||
        deckIndex >= static_cast<int>(deckRuntimes_.size())) {
      return false;
    }
    const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    const auto& engine = deckRuntimes_[static_cast<std::size_t>(deckIndex)].mediaEngine;
    return deck.activeIndex >= 0 && deck.activeIndex < static_cast<int>(deck.cues.size()) &&
           engine && engine->state() != TransportState::Stopped;
  }

  // By 1-based number, id, or name -- whichever the caller has.
  ShowPreset* findPreset(const std::string& key) {
    if (key.empty()) {
      return nullptr;
    }
    if (key.find_first_not_of("0123456789") == std::string::npos) {
      const int n = std::atoi(key.c_str());
      if (n >= 1 && n <= static_cast<int>(project_.presets.size())) {
        return &project_.presets[static_cast<std::size_t>(n - 1)];
      }
    }
    for (ShowPreset& p : project_.presets) {
      if (p.id == key) return &p;
    }
    const std::string wanted = toLower(key);
    for (ShowPreset& p : project_.presets) {
      if (toLower(p.name) == wanted) return &p;
    }
    return nullptr;
  }

  // Everything, as it is now, into `into` (keeping its id, name and scope).
  void capturePresetState(ShowPreset& into) const {
    into.decks.clear();
    into.outputs.clear();
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
      PresetDeckState s;
      s.deckIndex = d;
      s.live = deckIsOnAir(d);
      s.opacity = deck.playlistOpacity;
      // The live cue's parameters; with nothing live, the selected one's, so
      // a preset captured with a playlist parked still knows its geometry.
      int source = s.live ? deck.activeIndex : deck.selectedIndex;
      if (source >= 0 && source < static_cast<int>(deck.cues.size())) {
        const Cue& cue = deck.cues[static_cast<std::size_t>(source)];
        s.cueId = cue.id;
        s.scaleMode = static_cast<int>(cue.scaleMode);
        s.scaleX = cue.outputScaleX;
        s.scaleY = cue.outputScaleY;
        s.offsetX = cue.outputOffsetX;
        s.offsetY = cue.outputOffsetY;
        s.rotation = cue.outputRotationDegrees;
        s.cropLeft = cue.cropLeft;
        s.cropRight = cue.cropRight;
        s.cropTop = cue.cropTop;
        s.cropBottom = cue.cropBottom;
        s.geometryLfo = serializeGeometryLfos(cue.geometryLfo);
        s.brightness = cue.brightness;
        s.contrast = cue.contrast;
        s.saturation = cue.saturation;
        s.hueShift = cue.hueShift;
        s.keyOn = cue.chromaKeyEnabled;
        s.keyColor = cue.chromaKeyColor;
        s.keyTolerance = cue.chromaKeyTolerance;
        s.keySoftness = cue.chromaKeySoftness;
        s.effects = serializeCueEffects(cue.effects);
        if(cue.kind==CueKind::Pattern)
          s.liquidLook=deckboy::liquid::preset::capture(normalizePatternTypeId(cue.path),cue.liquid,cue.id);
      }
      into.decks.push_back(s);
    }
    for (int o = 0; o < static_cast<int>(project_.outputs.size()); ++o) {
      const OutputTarget& output = project_.outputs[static_cast<std::size_t>(o)];
      PresetOutputState s;
      s.outputIndex = o;
      s.hostDeckIndex = output.hostDeckIndex;
      s.layers = joinLayerList(output.layerDecks);
      s.crossfadeEnabled = output.crossfadeEnabled;
      s.crossfadeFrom = output.crossfadeFrom;
      s.crossfadeTo = output.crossfadeTo;
      s.crossfadeMix = output.crossfadeMix;
      into.outputs.push_back(s);
    }
    into.masterDimmer = masterDimmerTarget_;
    into.masterVolume = project_.masterVolume;
  }

  ShowPreset& savePresetFromNow(const std::string& name) {
    ShowPreset preset;
    // Unique for the life of the show: a dashboard button holds the id, so it
    // must not be reused by a preset made after this one is deleted.
    preset.id = "preset-" + std::to_string(SDL_GetTicks()) + "-" +
                std::to_string(project_.presets.size() + 1);
    preset.name = name.empty() ? "Preset " + std::to_string(project_.presets.size() + 1)
                               : name;
    capturePresetState(preset);
    project_.presets.push_back(preset);
    markProjectDirty();
    return project_.presets.back();
  }

  std::string presetScopeSummary(unsigned scope) const {
    if ((scope & kPresetScopeAll) == kPresetScopeAll) {
      return "everything";
    }
    std::string out;
    for (int bit = 0; bit < kPresetScopeCount; ++bit) {
      if (scope & (1u << bit)) {
        if (!out.empty()) out += ", ";
        out += presetScopeToken(bit);
      }
    }
    return out.empty() ? std::string("nothing") : out;
  }

#if defined(DECKBOY_EXPERIMENTAL_BEAT_LOOK_MORPH)
  // Explicit local dashboard action; no transport/routing/master changes, no new
  // saved show schema. Values are committed at the last valid tick on cancel.
  struct BeatLookTarget {
    std::uint64_t runtimeKey = 0;
    int deckIndex = -1;
    std::string cueId, path;
    deckboy::look_morph::Look from, to, last;
    bool cpu = false;
  };
  deckboy::look_morph::Clock beatLookClock_;
  std::vector<BeatLookTarget> beatLookTargets_;
  bool beatLookChanged_ = false;
  int beatLookTakeCount_ = 0;
  fs::path beatLookProject_;
  static bool liquidLookLfoActive(const Cue& c) {
    using deckboy::params::NumericParam;
    for(auto id:{NumericParam::LiquidSpeed,NumericParam::LiquidScale,NumericParam::LiquidDensity,
                 NumericParam::LiquidTurbulence,NumericParam::LiquidColour,NumericParam::LiquidIntensity}) {
      const auto it=c.paramLfo.find(static_cast<int>(id));
      if(it!=c.paramLfo.end()&&it->second.on)return true;
    }
    return false;
  }
  static deckboy::look_morph::Look captureBeatLook(const Cue& c) {
    deckboy::look_morph::Look x;
    x.fit=static_cast<int>(c.scaleMode);
    x.geometry={c.outputScaleX,c.outputScaleY,c.outputOffsetX,c.outputOffsetY,c.outputRotationDegrees,
                c.cropLeft,c.cropRight,c.cropTop,c.cropBottom};
    x.grade={c.brightness,c.contrast,c.saturation,c.hueShift,c.chromaKeyTolerance,c.chromaKeySoftness};
    x.key=c.chromaKeyEnabled;
    x.color={c.chromaKeyColor.r,c.chromaKeyColor.g,c.chromaKeyColor.b,c.chromaKeyColor.a};
    x.geometryLfo=c.geometryLfo;
    x.fx=c.effects;
    if(c.kind==CueKind::Pattern&&deckboy::liquid::enabled(normalizePatternTypeId(c.path)))
      x.liquid=deckboy::liquid::preset::capture(normalizePatternTypeId(c.path),c.liquid,c.id);
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
    deckboy::effects::clearMusicalEffectTokens(x.fx);
#endif
    return x;
  }
  static void applyBeatLook(Cue& c, const deckboy::look_morph::Look& x) {
    c.scaleMode=static_cast<ScaleMode>(x.fit);
    c.outputScaleX=x.geometry[0]; c.outputScaleY=x.geometry[1];
    c.outputOffsetX=x.geometry[2]; c.outputOffsetY=x.geometry[3]; c.outputRotationDegrees=x.geometry[4];
    c.cropLeft=x.geometry[5]; c.cropRight=x.geometry[6]; c.cropTop=x.geometry[7]; c.cropBottom=x.geometry[8];
    c.brightness=x.grade[0]; c.contrast=x.grade[1]; c.saturation=x.grade[2]; c.hueShift=x.grade[3];
    c.chromaKeyTolerance=x.grade[4]; c.chromaKeySoftness=x.grade[5];
    c.chromaKeyEnabled=x.key; c.chromaKeyColor={x.color[0],x.color[1],x.color[2],x.color[3]};
    c.geometryLfo=x.geometryLfo;
    deckboy::look_morph::replaceEffects(c.effects,x.fx);
    if(x.liquid) (void)deckboy::liquid::preset::apply(c.liquid,normalizePatternTypeId(c.path),c.id,*x.liquid);
  }
  void cancelBeatLookMorph(bool notify=true) {
    if (beatLookTargets_.empty()) return;
    beatLookTargets_.clear();
    beatLookClock_.phase=deckboy::look_morph::Phase::Cancelled;
    if(beatLookChanged_) markProjectDirty();
    beatLookChanged_=false;
    if(notify) triggerToast("look morph cancelled");
  }
  void startBeatLookMorph(const ShowPreset& p,int beats) {
    using namespace deckboy::look_morph;
    cancelBeatLookMorph(false);
    const unsigned scope=p.scope & (kPresetPosition|kPresetLook|kPresetEffects);
    if(!scope || masterDimmerTarget_<0.99 || project_.masterDimmer<0.99 ||
       panicProfilePending_ || vjTake_.pending() || p.decks.size()>maxDecks) {
      triggerToast("look morph unavailable"); return;
    }
    std::vector<BeatLookTarget> targets;
    for(const PresetDeckState& s:p.decks) {
      const int d=s.deckIndex;
      if(d<0 || d>=static_cast<int>(project_.decks.size()) || !deckIsOnAir(d)) continue;
      const Deck& deck=project_.decks[static_cast<std::size_t>(d)];
      if(!deck.phoneName.empty() || deck.runtimeKey==0 || deckIsAuditioning(d) || deckIsPreloading(d) ||
         std::any_of(targets.begin(),targets.end(),[&](const auto& t){return t.runtimeKey==deck.runtimeKey;})) {
        triggerToast("look morph unavailable"); return;
      }
      const Cue& c=deck.cues[static_cast<std::size_t>(deck.activeIndex)];
      BeatLookTarget t; t.runtimeKey=deck.runtimeKey; t.deckIndex=d; t.cueId=c.id; t.path=c.path;
      t.from=t.last=captureBeatLook(c); t.to=t.from; t.cpu=cueNeedsCpuPixelPath(c);
      if(scope & kPresetPosition) {
        t.to.fit=s.scaleMode; t.to.geometry={s.scaleX,s.scaleY,s.offsetX,s.offsetY,s.rotation,s.cropLeft,s.cropRight,s.cropTop,s.cropBottom};
        t.to.geometryLfo=parseGeometryLfos(s.geometryLfo);
      }
      if(scope & kPresetLook) {
        t.to.grade={s.brightness,s.contrast,s.saturation,s.hueShift,s.keyTolerance,s.keySoftness};
        t.to.key=s.keyOn; t.to.color={s.keyColor.r,s.keyColor.g,s.keyColor.b,s.keyColor.a};
        // Older presets have no source subsection and retain current source
        // controls. New ones must describe the same active generator/layout.
        if(s.liquidLook) {
          if(!t.from.liquid||!deckboy::liquid::preset::compatible(*t.from.liquid,*s.liquidLook)) {
            triggerToast("look morph source identity or topology differs");return;
          }
          if(*t.from.liquid!=*s.liquidLook&&liquidLookLfoActive(c)) {
            triggerToast("look morph source oscillator active");return;
          }
          t.to.liquid=s.liquidLook;
        }
      }
      if(scope & kPresetEffects) t.to.fx=parseCueEffects(s.effects);
      if(!compatible(t.from,t.to)) {triggerToast("look morph unavailable"); return;}
      // A video can bridge NV12 to RGBA with the existing no-restart
      // adoption API. Other sources must keep their original render path.
      // Preflight endpoints and both sides of the discrete handover.
      Cue trial=c;
      for(double f:{0.0,0.25,0.499999,0.5,0.500001,0.75,1.0}) {
        applyBeatLook(trial,interpolate(t.from,t.to,f));
        if(cueNeedsCpuPixelPath(trial)!=t.cpu && c.kind!=CueKind::Video) {triggerToast("look morph changes render path"); return;}
      }
      if(!(t.from==t.to)) targets.push_back(std::move(t));
    }
    if(targets.empty() || !beatLookClock_.arm(double(SDL_GetTicks())/1000.0,vjBeatCount(),project_.vjTempoBpm,beats)) {
      triggerToast("look morph unavailable"); return;
    }
    beatLookTargets_=std::move(targets); beatLookTakeCount_=takesMade_; beatLookProject_=currentProjectFile_;
    triggerToast("look morph armed");
  }
  void serviceBeatLookMorph() {
    using namespace deckboy::look_morph;
    if(beatLookTargets_.empty()) return;
    if(masterDimmerTarget_<0.99 || project_.masterDimmer<0.99 || panicProfilePending_ ||
       vjTake_.pending() || beatLookTakeCount_!=takesMade_ || beatLookProject_!=currentProjectFile_) {cancelBeatLookMorph();return;}
    // All-or-none preflight: owner, source, and previous value equality before
    // touching any deck, so a manual edit or changed cue cancels the entire morph.
    for(const auto& t:beatLookTargets_) {
      if(t.deckIndex>=static_cast<int>(project_.decks.size()) || !deckIsOnAir(t.deckIndex) ||
         deckIsAuditioning(t.deckIndex) || deckIsPreloading(t.deckIndex)) {cancelBeatLookMorph();return;}
      const Deck& d=project_.decks[static_cast<std::size_t>(t.deckIndex)];
      const Cue& c=d.cues[static_cast<std::size_t>(d.activeIndex)];
      const bool liquidChanging=t.from.liquid&&t.to.liquid&&*t.from.liquid!=*t.to.liquid;
      if(d.runtimeKey!=t.runtimeKey || c.id!=t.cueId || c.path!=t.path ||
         (liquidChanging&&liquidLookLfoActive(c)) || !(captureBeatLook(c)==t.last)) {cancelBeatLookMorph();return;}
    }
    const double f=beatLookClock_.step(double(SDL_GetTicks())/1000.0,vjBeatCount(),project_.vjTempoBpm);
    if(f<0) {cancelBeatLookMorph();return;}
    if(f==0) return;
    // Validate the exact interpolated samples on all decks before commit. No
    // decoder restart, no source replacement and no background work.
    std::vector<Look> samples; samples.reserve(beatLookTargets_.size());
    std::vector<bool> cpuPaths; cpuPaths.reserve(beatLookTargets_.size());
    for(const auto& t:beatLookTargets_) {
      auto& d=project_.decks[static_cast<std::size_t>(t.deckIndex)];
      auto& c=d.cues[static_cast<std::size_t>(d.activeIndex)];
      Look x=interpolate(t.from,t.to,f);
      // Preserve exact live effect identities through a *probe*. A topology
      // transition deliberately clears tokens only when the transaction commits.
      auto originalEffects=c.effects;
      applyBeatLook(c,x);
      const bool cpu=cueNeedsCpuPixelPath(c);
      applyBeatLook(c,t.last);
      c.effects=std::move(originalEffects);
      if(cpu!=t.cpu && c.kind!=CueKind::Video) {cancelBeatLookMorph();return;}
      samples.push_back(std::move(x)); cpuPaths.push_back(cpu);
    }
    // Adopt only a changed video pixel path, never fall back to a restart.
    // If an engine declines, undo any previous snapshot adoptions in this
    // transaction before cancelling, with project cue values still untouched.
    for(std::size_t i=0;i<beatLookTargets_.size();++i) {
      const auto& t=beatLookTargets_[i];
      if(cpuPaths[i]==t.cpu) continue;
      auto& d=project_.decks[static_cast<std::size_t>(t.deckIndex)];
      auto& c=d.cues[static_cast<std::size_t>(d.activeIndex)];
      MediaEngine* engine=mediaEngineForDeck(t.deckIndex);
      auto originalEffects=c.effects;
      applyBeatLook(c,samples[i]);
      const bool adopted=engine && engine->adoptLookWithoutRestart(c);
      applyBeatLook(c,t.last);
      c.effects=std::move(originalEffects);
      if(!adopted) {
        for(std::size_t j=0;j<i;++j) if(cpuPaths[j]!=beatLookTargets_[j].cpu) {
          const auto& prior=beatLookTargets_[j];
          auto& pd=project_.decks[static_cast<std::size_t>(prior.deckIndex)];
          if(MediaEngine* pe=mediaEngineForDeck(prior.deckIndex))
            pe->adoptLookWithoutRestart(pd.cues[static_cast<std::size_t>(pd.activeIndex)]);
        }
        cancelBeatLookMorph();return;
      }
    }
    for(std::size_t i=0;i<beatLookTargets_.size();++i) {
      auto& t=beatLookTargets_[i];
      auto& d=project_.decks[static_cast<std::size_t>(t.deckIndex)];
      auto& c=d.cues[static_cast<std::size_t>(d.activeIndex)];
      applyBeatLook(c,samples[i]); t.last=std::move(samples[i]); t.cpu=cpuPaths[i];
    }
    beatLookChanged_=true;
    if(f>=1) {
      beatLookTargets_.clear(); beatLookChanged_=false;
      markProjectDirty(); triggerToast("look morph complete");
    }
  }
#endif

  void recallPreset(const ShowPreset& preset) {
#if defined(DECKBOY_EXPERIMENTAL_BEAT_LOOK_MORPH)
    cancelBeatLookMorph(false);
#endif
    const unsigned scope = preset.scope;
#if defined(DECKBOY_EXPERIMENTAL_BEAT_LOOK_MORPH)
    bool skippedLiquidLook=false;
#endif
    const int savedFocus = project_.focusedDeckIndex;
    for (const PresetDeckState& s : preset.decks) {
      if (s.deckIndex < 0 || s.deckIndex >= static_cast<int>(project_.decks.size())) {
        continue;
      }
      const int d = s.deckIndex;
      // CUES first, so the parameters below land on the cue that is now live.
      if (scope & kPresetCues) {
        const int idx = s.cueId.empty() ? -1 : findCueIndexById(d, s.cueId);
        if (s.live && idx >= 0) {
          if (!(project_.decks[static_cast<std::size_t>(d)].activeIndex == idx && deckIsOnAir(d))) {
            // The real take path, borrowing focus the way a master cue does.
            project_.focusedDeckIndex = d;
            selectCueInDeck(d, idx, false, false);
            takeSelected(true);
          }
        } else if (!s.live && deckIsOnAir(d)) {
          project_.focusedDeckIndex = d;
          stopTransport();
        }
      }
      Deck& deck = project_.decks[static_cast<std::size_t>(d)];
      if (scope & (kPresetPosition | kPresetLook | kPresetEffects)) {
        int target = -1;
        if (scope & kPresetCues) {
          target = s.cueId.empty() ? -1 : findCueIndexById(d, s.cueId);
        } else if (deckIsOnAir(d)) {
          target = deck.activeIndex;
        } else if (!s.cueId.empty()) {
          target = findCueIndexById(d, s.cueId);
        }
        if (target >= 0 && target < static_cast<int>(deck.cues.size())) {
          Cue& cue = deck.cues[static_cast<std::size_t>(target)];
          const bool neededCpu = cueNeedsCpuPixelPath(cue);
          if (scope & kPresetPosition) {
            cue.scaleMode = static_cast<ScaleMode>(s.scaleMode);
            cue.outputScaleX = s.scaleX;
            cue.outputScaleY = s.scaleY;
            cue.outputOffsetX = s.offsetX;
            cue.outputOffsetY = s.offsetY;
            cue.outputRotationDegrees = s.rotation;
            cue.cropLeft = s.cropLeft;
            cue.cropRight = s.cropRight;
            cue.cropTop = s.cropTop;
            cue.cropBottom = s.cropBottom;
            cue.geometryLfo = parseGeometryLfos(s.geometryLfo);
          }
          if (scope & kPresetLook) {
            cue.brightness = s.brightness;
            cue.contrast = s.contrast;
            cue.saturation = s.saturation;
            cue.hueShift = s.hueShift;
            cue.chromaKeyEnabled = s.keyOn;
            cue.chromaKeyColor = s.keyColor;
            cue.chromaKeyTolerance = s.keyTolerance;
            cue.chromaKeySoftness = s.keySoftness;
#if defined(DECKBOY_EXPERIMENTAL_BEAT_LOOK_MORPH)
            // Instant recall uses the same compatible source subsection but
            // never changes seed, generator identity or its existing clock.
            if(s.liquidLook) {
              const bool allowed=cue.kind==CueKind::Pattern&&deckboy::liquid::enabled(normalizePatternTypeId(cue.path))&&
                !liquidLookLfoActive(cue)&&deckboy::liquid::preset::apply(cue.liquid,normalizePatternTypeId(cue.path),cue.id,*s.liquidLook);
              if(!allowed)skippedLiquidLook=true;
            }
#endif
          }
          if (scope & kPresetEffects) {
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
            (void)deckboy::experimental::musical::multiRouteHub().eraseEffectOwner(cue.id);
#endif
            cue.effects = parseCueEffects(s.effects);
          }
          // The decode format is chosen at take. A recalled grade or effect
          // on a live cue that was decoding for the fast path would otherwise
          // do nothing until the next take -- the "control that does nothing"
          // this codebase keeps meeting.
          if (target == deck.activeIndex && cueNeedsCpuPixelPath(cue) != neededCpu) {
            if (MediaEngine* engine = mediaEngineForDeck(d)) {
              if (!engine->adoptLookWithoutRestart(cue)) {
                engine->refreshActiveCueRuntime(&cue);
              }
            }
          }
        }
      }
      if (scope & kPresetLevels) {
        setDeckPlaylistOpacity(d, s.opacity, true);
      }
    }
    project_.focusedDeckIndex = savedFocus;

    if (scope & kPresetRouting) {
      const int deckCount = static_cast<int>(project_.decks.size());
      for (const PresetOutputState& o : preset.outputs) {
        if (o.outputIndex < 0 || o.outputIndex >= static_cast<int>(project_.outputs.size())) {
          continue;
        }
        OutputTarget& output = project_.outputs[static_cast<std::size_t>(o.outputIndex)];
        output.hostDeckIndex = std::clamp(o.hostDeckIndex, 0, std::max(0, deckCount - 1));
        std::vector<OutputLayer> layers;
        for (const OutputLayer& layer : parseLayerList(o.layers)) {
          // A playlist removed since the capture is left out rather than
          // repointed at whichever deck now has its number.
          if (layer.deckIndex >= 0 && layer.deckIndex < deckCount &&
              layer.deckIndex != output.hostDeckIndex) {
            layers.push_back(layer);
          }
        }
        output.layerDecks.swap(layers);
        output.crossfadeEnabled = o.crossfadeEnabled;
        output.crossfadeFrom = o.crossfadeFrom;
        output.crossfadeTo = o.crossfadeTo;
        output.crossfadeMix = o.crossfadeMix;
      }
    }
    if (scope & kPresetMaster) {
      masterDimmerTarget_ = std::clamp(preset.masterDimmer, 0.0, 1.0);
      project_.masterVolume = std::clamp(preset.masterVolume, 0.0, 2.0);
    }
    markProjectDirty();
    triggerToast("preset: " + preset.name + " (" + presetScopeSummary(scope) + ")"
#if defined(DECKBOY_EXPERIMENTAL_BEAT_LOOK_MORPH)
      + (skippedLiquidLook ? " - " + deckboy::core::i18n::translate("source look unchanged - incompatible layout or oscillator") : std::string())
#endif
      );
  }

  // The dashboard tile that recalls a preset carries this command.
  static std::string presetRecallCommand(const ShowPreset& preset) {
    return "PRESET RECALL " + preset.id;
  }

  // Tick groups on and off; the menu comes back after each so several can be
  // changed in one visit.
  void openPresetScopeMenu(const std::string& presetId, const SDL_Rect& anchor) {
    ShowPreset* preset = findPreset(presetId);
    if (!preset) {
      return;
    }
    std::vector<std::pair<std::string, std::string>> choices;
    choices.emplace_back("all", "everything");
    for (int bit = 0; bit < kPresetScopeCount; ++bit) {
      choices.emplace_back(std::to_string(bit),
                           std::string((preset->scope & (1u << bit)) ? "[x] " : "[  ] ") +
                             presetScopeLabel(bit));
    }
    choices.emplace_back("done", "done");
    openDropdown("preset.scope." + presetId, anchor, choices, "done",
                 [this, presetId, anchor](const std::string& chosen) {
      ShowPreset* p = findPreset(presetId);
      if (!p || chosen == "done") {
        return;
      }
      if (chosen == "all") {
        p->scope = kPresetScopeAll;
      } else {
        const int bit = std::atoi(chosen.c_str());
        if (bit >= 0 && bit < kPresetScopeCount) {
          p->scope ^= (1u << bit);
        }
      }
      markProjectDirty();
      triggerToast(p->name + " recalls " + presetScopeSummary(p->scope));
      openPresetScopeMenu(presetId, anchor);
    });
  }

  // ── LOWER THIRDS ──────────────────────────────────────────────────────
  //
  // The layout lives on the text cue (see LowerThirdDesign); what lives here
  // is its exit. OUT marks the moment on the deck's transport clock, the
  // renderer plays the out move from there, and once it has finished the
  // playlist takes the cue off -- so OUT is never a cut unless the out move
  // is one.

  double lowerThirdOutAtFor(int deckIndex) const {
    return (deckIndex >= 0 && deckIndex < static_cast<int>(lowerThirdOutAt_.size()))
      ? lowerThirdOutAt_[static_cast<std::size_t>(deckIndex)] : -1.0;
  }

  // ON AIR, not merely the deck's last cue: a stopped deck still remembers
  // its active index, and OUT on a lower third that has already gone must say
  // there is nothing to send out rather than claim it sent one.
  const Cue* liveLowerThird(int deckIndex) const {
    const Cue* cue = activeCuePtr(deckIndex);
    if (!cue || cue->kind != CueKind::Text || !cue->lowerThird.on) {
      return nullptr;
    }
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckRuntimes_.size()) ||
        !deckRuntimes_[static_cast<std::size_t>(deckIndex)].mediaEngine ||
        deckRuntimes_[static_cast<std::size_t>(deckIndex)].mediaEngine->state() ==
          TransportState::Stopped) {
      return nullptr;
    }
    return cue;
  }

  // Start the out move on one playlist. False when nothing there is a lower
  // third on air.
  bool lowerThirdTakeOut(int deckIndex) {
    if (!liveLowerThird(deckIndex)) {
      return false;
    }
    MediaEngine* engine = mediaEngineForDeck(deckIndex);
    if (!engine) {
      return false;
    }
    if (static_cast<int>(lowerThirdOutAt_.size()) <= deckIndex) {
      lowerThirdOutAt_.resize(static_cast<std::size_t>(deckIndex) + 1, -1.0);
    }
    double& at = lowerThirdOutAt_[static_cast<std::size_t>(deckIndex)];
    if (at < 0.0) {
      at = engine->position();
    }
    return true;
  }

  // OUT from a button that does not say which playlist: the focused one if
  // its live cue is a lower third, otherwise every playlist that has one up.
  // Returns how many were sent out.
  int lowerThirdTakeOutAnywhere() {
    if (lowerThirdTakeOut(project_.focusedDeckIndex)) {
      return 1;
    }
    int sent = 0;
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      if (lowerThirdTakeOut(d)) {
        ++sent;
      }
    }
    return sent;
  }

  // Once a frame: finish the exits that have played out.
  void tickLowerThirds() {
    const int decks = static_cast<int>(project_.decks.size());
    if (static_cast<int>(lowerThirdOutAt_.size()) < decks) {
      lowerThirdOutAt_.resize(static_cast<std::size_t>(decks), -1.0);
    }
    for (int d = 0; d < decks; ++d) {
      double& manual = lowerThirdOutAt_[static_cast<std::size_t>(d)];
      const Cue* cue = liveLowerThird(d);
      MediaEngine* engine = cue ? mediaEngineForDeck(d) : nullptr;
      if (!cue || !engine) {
        manual = -1.0;
        continue;
      }
      const double position = engine->position();
      // Taken again: the clock has gone back past the moment OUT was pressed,
      // so that OUT belonged to the last time it was on.
      if (manual >= 0.0 && position + 0.001 < manual) {
        manual = -1.0;
      }
      const LowerThirdDesign& design = cue->lowerThird;
      const double outAt = manual >= 0.0 ? manual
        : (design.holdSeconds > 0.0 ? std::max(0.0, design.inSeconds) + design.holdSeconds
                                    : -1.0);
      if (outAt < 0.0 || position < outAt + std::max(0.0, design.outSeconds)) {
        continue;
      }
      manual = -1.0;
      // Off, the ordinary way: STOP on that playlist, borrowing focus the way
      // a master cue does, so it runs every guard a STOP runs.
      const int savedFocus = project_.focusedDeckIndex;
      project_.focusedDeckIndex = d;
      stopTransport();
      project_.focusedDeckIndex = savedFocus;
    }
  }

  // Replace one line of a text cue's body, making the lines up to it.
  static void setTextBodyLine(std::string& body, int line, const std::string& value) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (true) {
      const std::size_t nl = body.find('\n', start);
      lines.push_back(body.substr(start, nl == std::string::npos ? std::string::npos
                                                                  : nl - start));
      if (nl == std::string::npos) break;
      start = nl + 1;
    }
    while (static_cast<int>(lines.size()) <= line) {
      lines.emplace_back();
    }
    lines[static_cast<std::size_t>(line)] = value;
    // Trailing empty lines are dropped, so clearing the subtitle does not
    // leave a dangling newline on a one-line title.
    while (lines.size() > 1 && lines.back().empty()) {
      lines.pop_back();
    }
    body.clear();
    for (std::size_t i = 0; i < lines.size(); ++i) {
      if (i) body += '\n';
      body += lines[i];
    }
  }

  static std::string textBodyLine(const std::string& body, int line) {
    std::size_t start = 0;
    for (int i = 0; i < line; ++i) {
      const std::size_t nl = body.find('\n', start);
      if (nl == std::string::npos) return std::string();
      start = nl + 1;
    }
    const std::size_t nl = body.find('\n', start);
    return body.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
  }

  void editLowerThirdLine(int line) {
    Cue* cue = selectedTextCue();
    if (!cue) {
      return;
    }
    const std::string id = cue->id;
    openInlineTextEditor(line == 0 ? "lowerthird.title" : "lowerthird.sub",
                         line == 0 ? "Lower Third - title" : "Lower Third - subtitle",
                         line == 0 ? "the name" : "the role, or leave it empty",
                         textBodyLine(cue->textBody, line),
                         [this, id, line](const std::string& value) {
      for (Deck& deck : project_.decks) {
        for (Cue& each : deck.cues) {
          if (each.id == id) {
            setTextBodyLine(each.textBody, line, value);
            markProjectDirty();
            return;
          }
        }
      }
    });
  }

  void cycleLowerThird(int which) {
    Cue* cue = selectedTextCue();
    if (!cue || !cue->lowerThird.on) {
      return;
    }
    LowerThirdDesign& d = cue->lowerThird;
    auto step = [](int value, int count) { return (value + 1) % count; };
    switch (which) {
      case 0: {
        // A LIST, not a cycle: reaching the previous look should not take a
        // lap of the catalogue. Grouped, so "clean" and "magical" read as the
        // two kinds of thing on offer; the dropdown can search either.
        std::vector<std::pair<std::string, std::string>> choices;
        for (int pass = 0; pass < 2; ++pass) {
          for (int i = 0; i < static_cast<int>(LowerThirdLook::Count); ++i) {
            const auto look = static_cast<LowerThirdLook>(i);
            if (lowerThirdLookIsPlayful(look) != (pass == 1)) {
              continue;
            }
            choices.emplace_back(lowerThirdLookLabel(look),
                                 std::string(pass == 0 ? "clean    " : "magical  ") +
                                   lowerThirdLookLabel(look));
          }
        }
        SDL_Rect anchor {};
        for (const auto& button : quickButtons_) {
          if (button.action == QuickAction::LowerThirdCycle && button.param == 0) {
            anchor = button.rect;
          }
        }
        const std::string cueId = cue->id;
        openDropdown("l3.look", anchor, choices, lowerThirdLookLabel(d.look),
                     [this, cueId](const std::string& chosen) {
          Cue* now = selectedTextCue();
          if (!now || now->id != cueId) {
            return;
          }
          for (int i = 0; i < static_cast<int>(LowerThirdLook::Count); ++i) {
            if (chosen == lowerThirdLookLabel(static_cast<LowerThirdLook>(i))) {
              pushUndoSnapshot();
              now->lowerThird.look = static_cast<LowerThirdLook>(i);
              // EACH ARRIVES IN ITS OWN COLOURS, from the desk: a comic panel
              // on the default ink is a black box with black words in it, and
              // a card is not a card until it is pale. Indices into the fixed
              // list (ink, paper, red, orange, yellow, green, blue, violet,
              // deckboy, forest). Both stay one press away from changing.
              struct Pair { LowerThirdLook look; int bar; int accent; };
              static const Pair kPairs[] = {
                {LowerThirdLook::Split, 0, 2},   {LowerThirdLook::Card, 1, 6},
                {LowerThirdLook::Comic, 4, 2},   {LowerThirdLook::Neon, 0, 7},
                {LowerThirdLook::Sparkle, 7, 4}, {LowerThirdLook::Scroll, 1, 2},
                {LowerThirdLook::Arcade, 9, 4},
                {LowerThirdLook::Bulletin, 0, 2},
                {LowerThirdLook::Dateline, 0, 6},
                {LowerThirdLook::Sideline, 0, 5},
                {LowerThirdLook::Scoreboard, 0, 4},
                {LowerThirdLook::Podium, 0, 6},
                {LowerThirdLook::Pennant, 0, 2},
                {LowerThirdLook::Ribbon, 6, 4},
                {LowerThirdLook::Ledger, 1, 6},
                {LowerThirdLook::Dossier, 1, 3},
                {LowerThirdLook::Index, 1, 2},
                {LowerThirdLook::Bracket, 0, 6},
                {LowerThirdLook::Crosshair, 0, 4},
                {LowerThirdLook::Caption, 0, 4},
                {LowerThirdLook::Credit, 0, 1},
                {LowerThirdLook::Theatre, 0, 4},
                {LowerThirdLook::Placard, 1, 2},
                {LowerThirdLook::Rail, 0, 6},
                {LowerThirdLook::Survey, 0, 3},
                {LowerThirdLook::Tab, 0, 6},
                {LowerThirdLook::Ticket, 1, 2},
                {LowerThirdLook::Capsule, 0, 6},
                {LowerThirdLook::Film, 0, 1},
                {LowerThirdLook::Stacked, 1, 6},
                {LowerThirdLook::Flag, 0, 2},
                {LowerThirdLook::Terminal, 0, 5},
                {LowerThirdLook::Window, 1, 6},
                {LowerThirdLook::Diskette, 0, 6},
                {LowerThirdLook::Cassette, 0, 3},
                {LowerThirdLook::Cartridge, 0, 4},
                {LowerThirdLook::Blueprint, 6, 1},
                {LowerThirdLook::Circuit, 0, 5},
                {LowerThirdLook::Equalizer, 0, 5},
                {LowerThirdLook::Dotmatrix, 0, 4},
                {LowerThirdLook::Stamp, 1, 2},
                {LowerThirdLook::Sticky, 4, 3},
                {LowerThirdLook::Notebook, 1, 2},
                {LowerThirdLook::Sketch, 0, 4},
                {LowerThirdLook::Confetti, 7, 4},
                {LowerThirdLook::Marquee, 0, 4},
              };
              for (const Pair& pair : kPairs) {
                if (pair.look == now->lowerThird.look) {
                  now->lowerThird.bar = pair.bar;
                  now->lowerThird.accent = pair.accent;
                }
              }
              markProjectDirty();
              triggerToast("look: " + chosen);
              return;
            }
          }
        });
        return;
      }
      case 1:
        d.side = step(d.side, 3);
        triggerToast(d.side == 0 ? "left" : d.side == 2 ? "right" : "centre");
        break;
      case 2:
        d.bar = step(d.bar, kLowerThirdColourCount);
        triggerToast(std::string("bar: ") + lowerThirdColourName(d.bar));
        break;
      case 3:
        d.accent = step(d.accent, kLowerThirdColourCount);
        triggerToast(std::string("accent: ") + lowerThirdColourName(d.accent));
        break;
      case 4:
        d.moveIn = static_cast<LowerThirdMove>(
          step(static_cast<int>(d.moveIn), static_cast<int>(LowerThirdMove::Count)));
        triggerToast(std::string("in: ") + lowerThirdMoveLabel(d.moveIn));
        break;
      case 5:
        d.moveOut = static_cast<LowerThirdMove>(
          step(static_cast<int>(d.moveOut), static_cast<int>(LowerThirdMove::Count)));
        triggerToast(std::string("out: ") + lowerThirdMoveLabel(d.moveOut));
        break;
      case 6:
        pushUndoSnapshot();
        d.wiggle = !d.wiggle;
        triggerToast(d.look == LowerThirdLook::Arcade ? "arcade always wiggles"
                     : d.wiggle ? "wiggle on" : "wiggle off");
        break;
      default:
        return;
    }
    markProjectDirty();
  }

  void toggleLowerThirdLayout() {
    Cue* cue = selectedTextCue();
    if (!cue) {
      return;
    }
    cue->lowerThird.on = !cue->lowerThird.on;
    if (cue->lowerThird.on && cue->textBody.empty()) {
      cue->textBody = "Name Surname\nTitle or role";
    }
    markProjectDirty();
    triggerToast(cue->lowerThird.on ? "layout: Lower Third" : "layout: card");
  }

  Cue* selectedDmxCue() {
    Cue* cue = selectedCueMutable();
    return (cue && cue->kind == CueKind::Dmx) ? cue : nullptr;
  }

  void nudgeDmxField(int which, double delta) {
    Cue* cue = selectedDmxCue();
    if (!cue) {
      return;
    }
    if (which == 0) {
      cue->dmxUniverse = std::clamp(cue->dmxUniverse + static_cast<int>(delta), 0, 32767);
    } else {
      cue->dmxFadeSeconds = std::max(0.0, cue->dmxFadeSeconds + delta * 0.5);
    }
    markProjectDirty();
  }

  void editDmxChannels() {
    if (!selectedDmxCue()) {
      return;
    }
    openInlineTextEditor("cue.dmx_channels", "DMX Channels",
                         "e.g. 1=255, 10-14=64", selectedDmxCue()->dmxChannels,
                         [this](const std::string& value) {
                           if (Cue* c = selectedDmxCue()) {
                             c->dmxChannels = trim(value);
                             markProjectDirty();
                           }
                         });
  }

  void editDmxHost() {
    if (!selectedDmxCue()) {
      return;
    }
    openInlineTextEditor("cue.dmx_host", "Art-Net Destination",
                         "an IPv4 address, or 255.255.255.255 to broadcast",
                         selectedDmxCue()->dmxHost,
                         [this](const std::string& value) {
                           if (Cue* c = selectedDmxCue()) {
                             c->dmxHost = trim(value);
                             markProjectDirty();
                           }
                         });
  }

  void fireSelectedDmxCue() {
    const int deckIndex = project_.focusedDeckIndex;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    const Deck& deck = project_.decks[deckIndex];
    if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size()) ||
        deck.cues[deck.selectedIndex].kind != CueKind::Dmx) {
      return;
    }
    (void)fireDmxCue(deckIndex, deck.selectedIndex);
  }

  void runSelectedScriptCue() {
    const int deckIndex = project_.focusedDeckIndex;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    const Deck& deck = project_.decks[deckIndex];
    if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size()) ||
        deck.cues[deck.selectedIndex].kind != CueKind::Script) {
      return;
    }
    (void)runScriptCue(deckIndex, deck.selectedIndex);
  }

  // How many lines will actually run, for the inspector and the problem scan.
  static int scriptLineCount(const std::string& text) {
    int count = 0;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
      if (!line.empty() && line.back() == '\r') {
        line.pop_back();
      }
      const std::string trimmed = trim(line);
      if (trimmed.empty() || trimmed.front() == '#' ||
          trimmed.compare(0, 2, "//") == 0) {
        continue;
      }
      ++count;
    }
    return count;
  }

  Cue* selectedTimecodeCue() {
    Cue* cue = selectedCueMutable();
    return (cue && cue->kind == CueKind::Timecode) ? cue : nullptr;
  }

  void cycleTimecodeAction() {
    Cue* cue = selectedTimecodeCue();
    if (!cue) {
      return;
    }
    const std::string now = toLower(trim(cue->tcAction));
    cue->tcAction = now == "start" ? "stop" : (now == "stop" ? "jam" : "start");
    markProjectDirty();
    triggerToast(toUpper(cue->tcAction));
  }

  void nudgeTimecodeJam(double delta) {
    Cue* cue = selectedTimecodeCue();
    if (!cue) {
      return;
    }
    cue->tcJamSeconds = std::max(0.0, cue->tcJamSeconds + delta);
    markProjectDirty();
  }

  void editTimecodeJam() {
    if (!selectedTimecodeCue()) {
      return;
    }
    openInlineTextEditor("cue.tc_jam", "Jam To",
                         "hh:mm:ss or seconds",
                         formatTimecode(selectedTimecodeCue()->tcJamSeconds,
                                        focusedDeck().playlistTimebaseFps),
                         [this](const std::string& value) {
                           Cue* c = selectedTimecodeCue();
                           if (!c) {
                             return;
                           }
                           // Accepts a timecode or a bare number of seconds,
                           // because both are things people type.
                           const std::string text = trim(value);
                           double seconds = 0.0;
                           if (text.find(':') != std::string::npos) {
                             // The existing parser, which returns nullopt on
                             // rubbish rather than a plausible wrong time.
                             auto parsed = parseTimecodeSeconds(
                               text, focusedDeck().playlistTimebaseFps);
                             if (!parsed) {
                               triggerToast("jam: not a timecode");
                               return;
                             }
                             seconds = *parsed;
                           } else {
                             try {
                               seconds = deckboy::core::utils::finiteStod(text);
                             } catch (...) {
                               triggerToast("jam: not a time");
                               return;
                             }
                           }
                           c->tcJamSeconds = std::max(0.0, seconds);
                           markProjectDirty();
                         });
  }

  void fireSelectedTimecodeCue() {
    const int deckIndex = project_.focusedDeckIndex;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    const Deck& deck = project_.decks[deckIndex];
    if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size()) ||
        deck.cues[deck.selectedIndex].kind != CueKind::Timecode) {
      return;
    }
    (void)fireTimecodeCue(deckIndex, deck.selectedIndex);
  }

  Cue* selectedNetworkCue() {
    Cue* cue = selectedCueMutable();
    return (cue && cue->kind == CueKind::Network) ? cue : nullptr;
  }

  void cycleNetworkProtocol() {
    Cue* cue = selectedNetworkCue();
    if (!cue) {
      return;
    }
    const std::string now = toLower(trim(cue->netProtocol));
    cue->netProtocol = now == "osc" ? "udp" : (now == "udp" ? "tcp" : "osc");
    markProjectDirty();
    triggerToast(toUpper(cue->netProtocol));
  }

  void nudgeNetworkPort(int delta) {
    Cue* cue = selectedNetworkCue();
    if (!cue) {
      return;
    }
    cue->netPort = std::clamp(cue->netPort + delta, 1, 65535);
    markProjectDirty();
  }

  void editNetworkHost() {
    if (!selectedNetworkCue()) {
      return;
    }
    openInlineTextEditor("cue.net_host", "Destination Address",
                         "e.g. 192.168.1.50", selectedNetworkCue()->netHost,
                         [this](const std::string& value) {
                           if (Cue* c = selectedNetworkCue()) {
                             c->netHost = trim(value);
                             markProjectDirty();
                           }
                         });
  }

  void editNetworkAddress() {
    if (!selectedNetworkCue()) {
      return;
    }
    openInlineTextEditor("cue.net_address", "OSC Address",
                         "e.g. /cue/1/start", selectedNetworkCue()->netAddress,
                         [this](const std::string& value) {
                           if (Cue* c = selectedNetworkCue()) {
                             c->netAddress = trim(value);
                             markProjectDirty();
                           }
                         });
  }

  void editNetworkPayload() {
    if (!selectedNetworkCue()) {
      return;
    }
    openInlineTextEditor("cue.net_payload", "Payload",
                         "text to send", selectedNetworkCue()->netPayload,
                         [this](const std::string& value) {
                           if (Cue* c = selectedNetworkCue()) {
                             // NOT trimmed: a trailing newline is often the
                             // whole point of a TCP line, and trimming it here
                             // would silently break every line-based protocol.
                             c->netPayload = value;
                             markProjectDirty();
                           }
                         });
  }

  void sendSelectedNetworkCueNow() {
    const int deckIndex = project_.focusedDeckIndex;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    const Deck& deck = project_.decks[deckIndex];
    if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size()) ||
        deck.cues[deck.selectedIndex].kind != CueKind::Network) {
      return;
    }
    (void)fireNetworkCue(deckIndex, deck.selectedIndex);
  }

  Cue* selectedMidiCue() {
    Cue* cue = selectedCueMutable();
    return (cue && cue->kind == CueKind::Midi) ? cue : nullptr;
  }

  void cycleMidiCueKind() {
    Cue* cue = selectedMidiCue();
    if (!cue) {
      return;
    }
    static const char* kOrder[] = {"note-on", "note-off", "cc", "program",
                                   "msc-go", "msc-stop", "msc-resume", "raw"};
    const int count = static_cast<int>(sizeof(kOrder) / sizeof(kOrder[0]));
    int at = 0;
    for (int i = 0; i < count; ++i) {
      if (cue->midiMessage == kOrder[i]) {
        at = i;
        break;
      }
    }
    cue->midiMessage = kOrder[(at + 1) % count];
    markProjectDirty();
    triggerToast(deckboy::platform::midi::outMessageKindLabel(
      deckboy::platform::midi::outMessageKindFromToken(cue->midiMessage)));
  }

  // Steps through the ports that exist RIGHT NOW, plus an empty entry meaning
  // "the first one there is". Enumerated at every press rather than cached:
  // interfaces get plugged in during setup, and a list from boot would be a
  // list of what used to be there.
  void cycleMidiCuePort() {
    Cue* cue = selectedMidiCue();
    if (!cue) {
      return;
    }
    const auto ports = deckboy::platform::midi::MidiOutput::listDevices();
    if (ports.empty()) {
      triggerToast("no MIDI output ports on this machine");
      return;
    }
    int at = -1;
    for (int i = 0; i < static_cast<int>(ports.size()); ++i) {
      if (ports[i].name == cue->midiPortName) {
        at = i;
        break;
      }
    }
    const int next = at + 1;
    cue->midiPortName = next >= static_cast<int>(ports.size())
                          ? std::string() : ports[next].name;
    markProjectDirty();
    triggerToast(cue->midiPortName.empty() ? "first port available"
                                           : cue->midiPortName);
  }

  // 0 channel, 1 data1, 2 data2, 3 MSC device.
  void nudgeMidiCueField(int which, int delta) {
    Cue* cue = selectedMidiCue();
    if (!cue) {
      return;
    }
    switch (which) {
      case 0: cue->midiChannel = std::clamp(cue->midiChannel + delta, 1, 16); break;
      case 1: cue->midiData1 = std::clamp(cue->midiData1 + delta, 0, 127); break;
      case 2: cue->midiData2 = std::clamp(cue->midiData2 + delta, 0, 127); break;
      default: cue->mscDevice = std::clamp(cue->mscDevice + delta, 0, 127); break;
    }
    markProjectDirty();
  }

  void editMidiCueNumber() {
    Cue* cue = selectedMidiCue();
    if (!cue) {
      return;
    }
    openInlineTextEditor("cue.msc_number", "MSC Cue Number",
                         "e.g. 12.5", cue->mscCue,
                         [this](const std::string& value) {
                           if (Cue* c = selectedMidiCue()) {
                             c->mscCue = trim(value);
                             markProjectDirty();
                           }
                         });
  }

  void editMidiCueRawHex() {
    Cue* cue = selectedMidiCue();
    if (!cue) {
      return;
    }
    openInlineTextEditor("cue.midi_raw", "Raw MIDI Bytes",
                         "e.g. 90 3C 7F", cue->midiRawHex,
                         [this](const std::string& value) {
                           if (Cue* c = selectedMidiCue()) {
                             c->midiRawHex = trim(value);
                             markProjectDirty();
                           }
                         });
  }

  void sendSelectedMidiCueNow() {
    const int deckIndex = project_.focusedDeckIndex;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    const Deck& deck = project_.decks[deckIndex];
    if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size()) ||
        deck.cues[deck.selectedIndex].kind != CueKind::Midi) {
      return;
    }
    (void)fireMidiCue(deckIndex, deck.selectedIndex);
  }

  // ── NETWORK CUES ──────────────────────────────────────────────────────
  //
  // Deckboy listens on OSC, UDP and TCP and has never spoken on any of them
  // except as feedback. A network cue is the other direction: on GO, tell the
  // media server or the desk or the other Deckboy to do something.
  //
  // UDP AND OSC ARE FIRE AND FORGET and cost nothing on the main thread. TCP
  // is not: a connect to a machine that is off can block for the operating
  // system's timeout, and a GO that stalls for even a second is unusable. So
  // TCP runs on a detached thread and reports back through a queue.

  // The payload an operator typed, with the escapes they would expect. Kept
  // small deliberately: this is a show-control line, not a scripting language.
  static std::string expandNetworkEscapes(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
      if (text[i] != '\\' || i + 1 >= text.size()) {
        out.push_back(text[i]);
        continue;
      }
      switch (text[++i]) {
        case 'n': out.push_back('\n'); break;
        case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        case '0': out.push_back('\0'); break;
        case '\\': out.push_back('\\'); break;
        // An unknown escape keeps BOTH characters rather than eating the
        // backslash: a Windows path in a payload should survive being typed.
        default: out.push_back('\\'); out.push_back(text[i]); break;
      }
    }
    return out;
  }

  void drainNetworkResults() {
    std::vector<std::string> results;
    {
      std::lock_guard<std::mutex> lock(networkResultMutex_);
      if (networkResults_.empty()) {
        return;
      }
      results.swap(networkResults_);
    }
    for (const std::string& line : results) {
      triggerToast(line);
      showLog("NETWORK", line);
    }
  }

  std::string fireNetworkCue(int deckIndex, int cueIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return "no deck";
    }
    const Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
      return "no cue";
    }
    const Cue& cue = deck.cues[cueIndex];
    const std::string host = trim(cue.netHost);
    const int port = std::clamp(cue.netPort, 1, 65535);
    const std::string protocol = toLower(trim(cue.netProtocol));
    if (host.empty()) {
      const std::string why = cue.name + ": no host";
      triggerToast(why);
      return why;
    }

    sockaddr_in target {};
    target.sin_family = AF_INET;
    target.sin_port = htons(static_cast<uint16_t>(port));
    // NUMERIC ADDRESSES ONLY, and said so rather than guessed at. Resolving a
    // name means a DNS lookup, which is a blocking call with no bound on a
    // show network -- exactly what a GO must not do.
    if (inet_pton(AF_INET, host.c_str(), &target.sin_addr) != 1) {
      const std::string why = cue.name + ": " + host +
                              " is not an IPv4 address";
      triggerToast(why);
      return why;
    }

    const std::string payload = expandNetworkEscapes(cue.netPayload);
    const std::string where = host + ":" + std::to_string(port);

    if (protocol == "osc") {
      const std::string address = trim(cue.netAddress);
      if (address.empty() || address.front() != '/') {
        const std::string why = cue.name + ": an OSC address must start with /";
        triggerToast(why);
        return why;
      }
      sendOscStringTo(target, address, payload);
      const std::string did = "OSC " + address + " -> " + where;
      showLog("NETWORK", did);
      triggerToast(did);
      return did;
    }

    if (protocol == "udp") {
      if (companionUdpSocket_ == deckboy::platform::kInvalidSocket) {
        const std::string why = cue.name + ": no UDP socket";
        triggerToast(why);
        return why;
      }
      sendto(companionUdpSocket_, payload.data(),
             static_cast<int>(payload.size()), 0,
             reinterpret_cast<const sockaddr*>(&target),
             static_cast<socklen_t>(sizeof(target)));
      const std::string did = "UDP " + std::to_string(payload.size()) +
                              " bytes -> " + where;
      showLog("NETWORK", did);
      triggerToast(did);
      return did;
    }

    if (protocol == "tcp") {
      // OFF THE MAIN THREAD, always. Everything it needs is copied in: the cue
      // can be edited or deleted while this is in flight.
      std::thread([this, target, payload, where, name = cue.name]() {
        deckboyReleaseSdlStateAtThreadExit();
        std::string result;
        deckboy::platform::SocketHandle fd =
          socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (fd == deckboy::platform::kInvalidSocket) {
          result = name + ": could not open a socket";
        } else {
          if (connect(fd, reinterpret_cast<const sockaddr*>(&target),
                      static_cast<socklen_t>(sizeof(target))) == 0) {
            const int sent = static_cast<int>(
              ::send(fd, payload.data(), static_cast<int>(payload.size()), 0));
            result = sent >= 0
              ? ("TCP " + std::to_string(sent) + " bytes -> " + where)
              : (name + ": TCP send failed to " + where);
          } else {
            result = name + ": nothing answered at " + where;
          }
          deckboy::platform::closeSocket(fd);
        }
        std::lock_guard<std::mutex> lock(networkResultMutex_);
        networkResults_.push_back(result);
      }).detach();
      const std::string did = "TCP -> " + where + " (sending)";
      return did;
    }

    const std::string why = cue.name + ": unknown protocol " + protocol;
    triggerToast(why);
    return why;
  }

