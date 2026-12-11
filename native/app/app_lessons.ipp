// ============================================================================
// LEARN THE BASICS, PART TWO: the lessons.
//
// James, 2026-11-05, tutorials board Cihkd2Se ("i dig"; tracks "perf"). At
// the end of part one the operator chooses whom to follow -- Dr. Pixel into
// running the show, or Prof. Video into the signal -- and picks lessons from
// a list that ticks off the ones done. The choice is never final.
//
// A lesson runs on part one's own card (app_tutorial.ipp: the dim with a hole
// round the control, SHOW ME / SKIP / EXIT, resumable), in a practice show of
// its own, so it never touches the operator's. Each step is data: its lines,
// what the pointer points at, what counts as done, and what SHOW ME does.
// Some lessons run inside a small show with a guest -- original characters
// in a genre's spirit, never copies.
//
// Built so far: the four lessons for what was new (Patterns/synths/Draw,
// Masks, Warp/blend/slices, Multiview), Effects (the art school crit),
// Datamosh (STAIRLIFT's music video), and Bug Swat. The list shows only
// lessons that exist.
//
// Part of class App -- included inside the class body in main.cpp.
// ============================================================================

  struct LessonStep {
    const char* title;
    const char* key;          // key chip, or nullptr
    const char* pixel;
    const char* video;
    const char* guestName;    // nullptr for none
    const char* guest;
    std::function<bool()> done;      // null: only START / SHOW ME moves on
    std::function<void()> showMe;    // null: SHOW ME moves on
    std::function<SDL_Rect()> target;
    std::function<void()> enter;     // on arriving at the step
    // A settings control the step needs that may be below the page's fold.
    // A button registers only while it is on screen, so the page is paged
    // down until it does.
    int seekSetting = 0;
    // A guest who answers what the operator did (James, 2026-11-13: guests
    // should react). Returns one of the step's own fixed lines -- never
    // built text, so each still has a whole-line translation -- or nullptr
    // for the step's usual line. Set after the step list, by index.
    std::function<const char*()> react;
    // A step the operator has already learned elsewhere: on arrival its
    // SHOW ME runs and the lesson moves on. Used for "make a second
    // playlist" once the magic show has taught it.
    std::function<bool()> skip;
  };

  struct LessonDef {
    const char* id;
    bool videoTrack;          // Prof. Video's (the signal) or Dr. Pixel's (running the show)
    const char* title;
    const char* about;        // one line in the list
    const char* show;         // the practice show's story, or "" for a plain lesson
    bool game = false;        // Bug Swat: the list starts the game instead
    // Raise it when the practice show changes (new media, new cues): a
    // lesson left half-way in an older practice show starts again in a new
    // one. The Sound lesson's tone became the song in 2.
    int practiceVersion = 1;
    // A desk layout the lesson runs in (the Pro Player's). The layout is
    // this computer's setting, not the show's, so the lesson keeps the
    // operator's and gives it back when it ends; setting it in the practice
    // show left the whole desk in the lesson's layout afterwards.
    const char* layout = nullptr;
    std::function<void()> setup;   // builds the practice show the first time
    std::vector<LessonStep> steps;
  };

  std::vector<LessonDef> lessons_;
  bool lessonsListOpen_ = false;
  bool lessonsTrackVideo_ = true;    // whom the operator follows: the list's open column
  int lessonCount_ = 0;              // a step's baseline, set by its enter
  bool lessonTakeWhenReady_ = false;   // SHOW ME came before the moshable copy (Datamosh)
  double lessonReelSeenTo_ = 0.0;      // how far the clean reel has played in WATCH THE CUTS (Datamosh)
  Uint64 lessonPanicStepAt_ = 0;       // when the PANIC step was reached (When it goes wrong)
  Uint64 lessonHeldSinceMs_ = 0;     // when a step's result first held (the magic show)
  SDL_Rect lessonsCardRect_ {}, lessonsPixelTabRect_ {}, lessonsVideoTabRect_ {}, lessonsBasicsRect_ {},
           lessonsCloseRect_ {};
  std::vector<std::pair<SDL_Rect, int>> lessonsRowRects_;
  // SUPER DECKBOY during a lesson (James, 2026-11-05: "Make it a joke
  // instead" ... "It IS part of deckboy"): the power-up fires when a
  // practice show gets its second playlist, and the teachers celebrate it in
  // the card's header -- it is Deckboy, not a glitch to apologise for.
  Uint64 lessonEvolveSeen_ = 0;
  Uint64 lessonQuipUntilMs_ = 0;
  int lessonQuips_ = 0;

  std::string lessonQuipNow() const {
    if (!tutorial_.active || tutorial_.lesson <= 0 || SDL_GetTicks() >= lessonQuipUntilMs_) return {};
    static const char* kQuips[] = {
      "DR. PIXEL: Two playlists: Deckboy becomes SUPER DECKBOY. It earned it, skapi.",
      "PROF. VIDEO: It evolved! My oscillators never got a fanfare.",
      "DR. PIXEL: SUPER DECKBOY! Every show deserves one. Bravo.",
      "PROF. VIDEO: The power-up! More playlists, more layers, more super.",
    };
    return kQuips[(lessonQuips_ - 1 + 4) % 4];
  }

  // ── Progress: whom they follow, what is done, where a lesson was left ────

  fs::path lessonsProgressFile() const { return Paths::stateDir() / "lessons.txt"; }
  fs::path lessonPracticeFile(const LessonDef& def) const {
    return Paths::stateDir() / (std::string("lesson-") + def.id + ".deckboy");
  }

  struct LessonsProgress {
    bool trackVideo = true;
    bool trackChosen = false;
    std::set<std::string> done;
    std::map<std::string, int> at;   // lesson id -> step it was left on
    std::set<std::string> glasses;   // "tour" and lesson ids: where a rakia was poured (noteRakiaGlass)
    std::map<std::string, int> practice;   // lesson id -> practiceVersion its practice show was built for
  };

  LessonsProgress readLessonsProgress() const {
    LessonsProgress p;
    std::ifstream in(lessonsProgressFile());
    std::string word;
    while (in >> word) {
      if (word == "track") {
        std::string who;
        if (in >> who) {
          p.trackVideo = who != "pixel";
          p.trackChosen = true;
        }
      } else if (word == "done") {
        std::string id;
        if (in >> id) p.done.insert(id);
      } else if (word == "at") {
        std::string id;
        int step = 0;
        if (in >> id >> step) p.at[id] = std::max(0, step);
      } else if (word == "practice") {
        std::string id;
        int version = 1;
        if (in >> id >> version) p.practice[id] = version;
      } else if (word == "glass") {
        std::string id;
        if (in >> id) p.glasses.insert(id);
      }
    }
    return p;
  }

  void writeLessonsProgress(const LessonsProgress& p) const {
    std::error_code ec;
    fs::create_directories(Paths::stateDir(), ec);
    std::ofstream out(lessonsProgressFile(), std::ios::trunc);
    if (!out) return;
    if (p.trackChosen) out << "track " << (p.trackVideo ? "video" : "pixel") << '\n';
    for (const auto& id : p.done) out << "done " << id << '\n';
    for (const auto& [id, step] : p.at) out << "at " << id << ' ' << step << '\n';
    for (const auto& [id, version] : p.practice) out << "practice " << id << ' ' << version << '\n';
    for (const auto& id : p.glasses) out << "glass " << id << '\n';
  }

  void markLessonDone(const std::string& id) {
    LessonsProgress p = readLessonsProgress();
    p.done.insert(id);
    p.at.erase(id);
    writeLessonsProgress(p);
  }

  // THE NAPKIN (James, 2026-11-15: two "EXTREMELY DIFFICULT TO UNLOCK" splash
  // panels). A rakia poured in the tour and in every lesson but the game
  // makes act three Rat Dad's napkin: a riddle whose answer, typed on the
  // About page, opens the sealed panels (unsealPanels). Secret like the
  // rakia: never in CHANGES, the manual or the site.
  void noteRakiaGlass() {
    std::string id = "tour";
    if (tutorial_.lesson > 0) {
      const LessonDef* def = lessonDef(tutorial_.lesson - 1);
      if (!def || def->game) return;
      id = def->id;
    }
    LessonsProgress p = readLessonsProgress();
    p.glasses.insert(id);
    writeLessonsProgress(p);
    tutorial_.rakiaNapkin = rakiaGlassesComplete(p);
  }

  bool rakiaGlassesComplete(const LessonsProgress& p) {
    if (!p.glasses.count("tour")) return false;
    for (const LessonDef& def : lessonDefs()) {
      if (!def.game && !p.glasses.count(def.id)) return false;
    }
    return true;
  }

  void chooseLessonsTrack(bool video) {
    lessonsTrackVideo_ = video;
    LessonsProgress p = readLessonsProgress();
    p.trackVideo = video;
    p.trackChosen = true;
    writeLessonsProgress(p);
  }

  // ── Where things are, for the pointer ────────────────────────────────────

  SDL_Rect lessonQuickRect(QuickAction action, int param = -1) const {
    for (const auto& qb : quickButtons_) {
      if (qb.action == action && qb.rect.w > 0 && (param < 0 || qb.param == param)) return qb.rect;
    }
    return SDL_Rect {};
  }

  // The LAST control registered for an action: where a readout and a button
  // share one (the timer's clock face and its START/STOP both run the clock),
  // the button is drawn after, and the card says "press START".
  SDL_Rect lessonQuickRectLast(QuickAction action) const {
    SDL_Rect found {};
    for (const auto& qb : quickButtons_) {
      if (qb.action == action && qb.rect.w > 0) found = qb.rect;
    }
    return found;
  }

  // A menu item by its label, while the menu is open (the lessons' "right-click: make group").
  SDL_Rect lessonMenuItemRect(const char* name) const {
    if (!contextMenuOpen_) return SDL_Rect {};
    for (const auto& item : contextItems_) {
      if (item.rect.w > 0 && trim(item.label) == name) return item.rect;
    }
    return SDL_Rect {};
  }

  // A control of a desk layout (the Pro Player's TAKE, its rows), by its hit.
  SDL_Rect lessonLayoutHitRect(LayoutHitKind kind, int a, int b = -999999) const {
    for (const auto& h : layoutHits_) {
      if (h.kind == kind && h.a == a && (b == -999999 || h.b == b)) return h.rect;
    }
    return SDL_Rect {};
  }

  // The operator's monitor view and lone scope, kept while a lesson runs.
  std::optional<std::pair<MonitorView, int>> lessonMonitorWas_;
  // The operator's desk layout, kept while a lesson runs in its own.
  std::optional<std::string> lessonLayoutWas_;
  // The operator's spoken countdown, kept while its lesson changes it.
  std::optional<deckboy::countdown::Settings> lessonSpokenWas_;

  SDL_Rect lessonSettingRect(int action) const {
    if (!settingsOpen_) return SDL_Rect {};
    for (const auto& sb : settingsBtns_) {
      if (sb.action == action) return sb.rect;
    }
    return SDL_Rect {};
  }

  int lessonFindCue(const std::function<bool(const Cue&)>& match, int* deckOut = nullptr) const {
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      const auto& cues = project_.decks[static_cast<std::size_t>(d)].cues;
      for (int i = 0; i < static_cast<int>(cues.size()); ++i) {
        if (match(cues[static_cast<std::size_t>(i)])) {
          if (deckOut) *deckOut = d;
          return i;
        }
      }
    }
    return -1;
  }

  int lessonCountCues(const std::function<bool(const Cue&)>& match) const {
    int n = 0;
    for (const Deck& deck : project_.decks) {
      for (const Cue& cue : deck.cues) n += match(cue) ? 1 : 0;
    }
    return n;
  }

  // A matching cue sits in playlist minDeck or later. A new playlist is not
  // the focused one, so a cue added before its tab is clicked lands in
  // playlist 1, and a count over every playlist passed anyway.
  bool lessonCueInDeckFrom(const std::function<bool(const Cue&)>& match, int minDeck) const {
    for (int d = std::max(0, minDeck); d < static_cast<int>(project_.decks.size()); ++d) {
      for (const Cue& cue : project_.decks[static_cast<std::size_t>(d)].cues) {
        if (match(cue)) return true;
      }
    }
    return false;
  }

  // A cue's row, or -- while its playlist is not the one shown -- that
  // playlist's tab: only the selected playlist's list is on screen, so a row
  // in another one has nowhere to be pointed at (multiview's ON SCREEN and
  // the magic show's TA-DA pointed at nothing, 2026-11-07).
  SDL_Rect lessonCueRowRect(int deck, int cue) const {
    const SDL_Rect row = tutorialCueRowRect(deck, cue);
    if (row.w > 0 || deck == project_.focusedDeckIndex) return row;
    return lessonDeckTabRect(deck);
  }

  SDL_Rect lessonDeckTabRect(int deck) const {
    if (deck < 0 || deck >= static_cast<int>(deckTabRects_.size())) return SDL_Rect {};
    return deckTabRects_[static_cast<std::size_t>(deck)];
  }

  // Point at a button while playlist 2 or later is focused; otherwise back at
  // the Deck 2 tab, because the button would add to the wrong playlist.
  SDL_Rect lessonOnSecondDeck(const SDL_Rect& button) const {
    return project_.focusedDeckIndex >= 1 ? button : lessonDeckTabRect(1);
  }

  // The step after the + (James, 2026-11-07: the lessons never said to select
  // the new playlist before adding to it). Same check in every lesson, its
  // own lines in each.
  LessonStep lessonSelectSecondDeckStep(const char* pixel, const char* video,
                                        const char* guestName, const char* guest) {
    return {"SELECT DECK 2", nullptr, pixel, video, guestName, guest,
            [this] { return project_.decks.size() >= 2 && project_.focusedDeckIndex >= 1; },
            [this] {
              if (project_.decks.size() < 2) addDeck();
              lessonLayerSecondDeck();
              setFocusedDeckIndex(1);
            },
            [this] { return lessonDeckTabRect(1); },
            [this] { lessonLayerSecondDeck(); }};
  }

  // A new playlist reaches no output until it is routed (its tab's chip
  // says "no output"), so every lesson built on a second layer -- the ink
  // over the replay, the chicken in the trunk, the name over the map --
  // showed nothing of that layer on the air. The lesson routes playlist 2
  // over playlist 1 on playlist 1's output, and the magic show says so.
  void lessonLayerSecondDeck() {
    if (project_.decks.size() < 2 || project_.outputs.empty()) return;
    for (int o = 0; o < static_cast<int>(project_.outputs.size()); ++o) {
      if (assignmentIndexForDeckOutput(1, o).has_value()) return;
    }
    const int out = std::max(0, outputIndexForHostDeck(0));
    assignDeckToOutput(1, out);
  }

  // The cue a match finds is live on its playlist.
  bool lessonCueLive(const std::function<bool(const Cue&)>& match) const {
    for (const Deck& deck : project_.decks) {
      if (deck.activeIndex >= 0 && deck.activeIndex < static_cast<int>(deck.cues.size()) &&
          match(deck.cues[static_cast<std::size_t>(deck.activeIndex)])) {
        return true;
      }
    }
    return false;
  }

  // Point at the cue's row until it is selected, then at TAKE.
  SDL_Rect lessonTakeTarget(const std::function<bool(const Cue&)>& match) const {
    int deck = -1;
    const int index = lessonFindCue(match, &deck);
    if (index < 0) return SDL_Rect {};
    const Deck& d = project_.decks[static_cast<std::size_t>(deck)];
    if (project_.focusedDeckIndex != deck || d.selectedIndex != index) return lessonCueRowRect(deck, index);
    return tutorialButtonRect("TAKE");
  }

  void lessonTake(const std::function<bool(const Cue&)>& match) {
    int deck = -1;
    const int index = lessonFindCue(match, &deck);
    if (index < 0) return;
    project_.focusedDeckIndex = deck;
    selectCueInDeck(deck, index, false, false);
    jumpSelectedCue();
  }

  static bool lessonIsDraw(const Cue& c) {
    return c.kind == CueKind::Pattern && normalizePatternTypeId(c.path) == "draw";
  }
  static bool lessonIsTestPattern(const Cue& c) {
    if (c.kind != CueKind::Pattern) return false;
    const std::string type = normalizePatternTypeId(c.path);
    return type != "draw" && type != "code";
  }
  static bool lessonIsSynth(const Cue& c) { return c.kind == CueKind::VideoSynth; }

  // ── The practice shows' pictures ─────────────────────────────────────────
  //
  // Each show draws its own premise (James, 2026-11-13: "the lessons have
  // good ideas, but the implementation falls short"). Eight shows used to be
  // stock patterns with new names -- the "rubber chicken" was Fireside, full
  // frame. Code-source expressions, so nothing ships but text; each was
  // looked at with --code-dump before it went in. The chicken has alpha, so
  // it stands in the trunk on the layer above.
  static const char* lessonPictureExpr(const std::string& id) {
    struct Pic { const char* id; const char* expr; };
    static const Pic kPics[] = {
      {"replay",
        "p = fract(t/5);"
        "ex = p*p*(3 - 2*p);"
        "rx = 0.18 + ex*0.62;"
        "ry = 0.62 - sin(ex*3.14159)*0.26;"
        "stripe = step(0.5, fract(x*10));"
        "yl = 1 - step(0.012, abs(fract(x*10 + 0.5) - 0.5));"
        "side = step(y, 0.1) + step(0.92, y);"
        "w = (1 - smoothstep(0.0176, 0.022, length((x - (0.55 + sin(t*1.3 + 0)*0.01))*1.78, y - (0.34)))) + (1 - smoothstep(0.0176, 0.022, length((x - (0.6 + sin(t*1.3 + 1)*0.01))*1.78, y - (0.5)))) + (1 - smoothstep(0.0176, 0.022, length((x - (0.66 + sin(t*1.3 + 2)*0.01))*1.78, y - (0.66)))) + (1 - smoothstep(0.0176, 0.022, length((x - (0.72 + sin(t*1.3 + 3)*0.01))*1.78, y - (0.42)))) + (1 - smoothstep(0.0176, 0.022, length((x - (0.5 + sin(t*1.3 + 4)*0.01))*1.78, y - (0.78))));"
        "rd = (1 - smoothstep(0.0176, 0.022, length((x - (0.3 + p*0.08))*1.78, y - (0.32)))) + (1 - smoothstep(0.0176, 0.022, length((x - (0.27 + p*0.08))*1.78, y - (0.5)))) + (1 - smoothstep(0.0176, 0.022, length((x - (0.33 + p*0.08))*1.78, y - (0.7))));"
        "run = (1 - smoothstep(0.0208, 0.026, length((x - (rx))*1.78, y - (ry))));"
        "ball = (1 - smoothstep(0.0072, 0.009, length((x - (rx + 0.012))*1.78, y - (ry - 0.012))));"
        "gr = 0.10 + stripe*0.03;"
        "gg = 0.42 + stripe*0.06;"
        "gb = 0.14;"
        "r1 = mix(gr, 0.9, yl*0.8);"
        "g1 = mix(gg, 0.95, yl*0.8);"
        "b1 = mix(gb, 0.9, yl*0.8);"
        "r2 = mix(r1, 0.08, side);"
        "g2 = mix(g1, 0.1, side);"
        "b2 = mix(b1, 0.14, side);"
        "r3 = mix(mix(mix(r2, 0.95, w), 0.85, rd), 1.0, run);"
        "g3 = mix(mix(mix(g2, 0.95, w), 0.15, rd), 0.85, run);"
        "b3 = mix(mix(mix(b2, 0.95, w), 0.12, rd), 0.1, run);"
        "mix(r3, 0.45, ball), mix(g3, 0.25, ball), mix(b3, 0.1, ball)"},
      {"trunk_closed",
        "cur = step(x, 0.16) + step(0.84, x);"
        "fold = 0.55 + 0.45*sin(x*90);"
        "flr = step(0.8, y);"
        "spot = 1 - smoothstep(0.18, 0.42, length((x - 0.5)*1.78*0.6, y - 0.62));"
        "br = 0.06 + spot*0.32;"
        "bg = 0.04 + spot*0.22;"
        "bb = 0.10 + spot*0.14;"
        "br2 = mix(br, 0.26 + spot*0.2, flr);"
        "bg2 = mix(bg, 0.14 + spot*0.12, flr);"
        "bb2 = mix(bb, 0.06, flr);"
        "sr = mix(br2, 0.45*fold, cur);"
        "sg = mix(bg2, 0.05*fold, cur);"
        "sb = mix(bb2, 0.08*fold, cur);"
        "body = (step(0.4, x)*step(x, 0.6)*step(0.62, y)*step(y, 0.84));"
        "band = body*(step(0.66, y)*step(y, 0.68) + step(0.78, y)*step(y, 0.80));"
        "clasp = (step(0.49, x)*step(x, 0.51)*step(0.62, y)*step(y, 0.66));"
        "lid = (step(0.39, x)*step(x, 0.61)*step(0.56, y)*step(y, 0.62));"
        "r1 = mix(mix(sr, 0.42, body), 0.78, band + clasp);"
        "g1 = mix(mix(sg, 0.22, body), 0.6, band + clasp);"
        "b1 = mix(mix(sb, 0.1, body), 0.2, band + clasp);"
        "mix(r1, 0.36, lid), mix(g1, 0.19, lid), mix(b1, 0.09, lid)"},
      {"trunk_open",
        "cur = step(x, 0.16) + step(0.84, x);"
        "fold = 0.55 + 0.45*sin(x*90);"
        "flr = step(0.8, y);"
        "spot = 1 - smoothstep(0.18, 0.42, length((x - 0.5)*1.78*0.6, y - 0.62));"
        "br = 0.06 + spot*0.32;"
        "bg = 0.04 + spot*0.22;"
        "bb = 0.10 + spot*0.14;"
        "br2 = mix(br, 0.26 + spot*0.2, flr);"
        "bg2 = mix(bg, 0.14 + spot*0.12, flr);"
        "bb2 = mix(bb, 0.06, flr);"
        "sr = mix(br2, 0.45*fold, cur);"
        "sg = mix(bg2, 0.05*fold, cur);"
        "sb = mix(bb2, 0.08*fold, cur);"
        "body = (step(0.4, x)*step(x, 0.6)*step(0.62, y)*step(y, 0.84));"
        "band = body*(step(0.66, y)*step(y, 0.68) + step(0.78, y)*step(y, 0.80));"
        "clasp = (step(0.49, x)*step(x, 0.51)*step(0.62, y)*step(y, 0.66));"
        "lid = (step(0.4, x)*step(x, 0.6)*step(0.47, y)*step(y, 0.6));"
        "lidband = lid*step(0.52, y)*step(y, 0.54);"
        "hole = (step(0.41, x)*step(x, 0.59)*step(0.6, y)*step(y, 0.65));"
        "r0 = mix(mix(sr, 0.3, lid), 0.6, lidband);"
        "g0 = mix(mix(sg, 0.16, lid), 0.45, lidband);"
        "b0 = mix(mix(sb, 0.07, lid), 0.15, lidband);"
        "r1 = mix(mix(r0, 0.42, body), 0.78, band);"
        "g1 = mix(mix(g0, 0.22, body), 0.6, band);"
        "b1 = mix(mix(b0, 0.1, body), 0.2, band);"
        "mix(r1, 0.05, hole), mix(g1, 0.03, hole), mix(b1, 0.03, hole)"},
      {"chicken",
        "bob = sin(t*3)*0.008;"
        "body = 1 - smoothstep(0.085, 0.095, length((x - 0.49)*1.78*0.75, y - 0.500 - bob));"
        "neck = step(abs(x - 0.525 - (0.5 - y)*0.12), 0.022)*step(0.26, y)*step(y, 0.48);"
        "head = 1 - smoothstep(0.05, 0.058, length((x - 0.545)*1.78, y - 0.250 - bob));"
        "comb = (1 - smoothstep(0.016, 0.024, length((x - 0.535)*1.78, y - 0.190 - bob))) + (1 - smoothstep(0.016, 0.024, length((x - 0.555)*1.78, y - 0.195 - bob)));"
        "beak = step(0.585, x)*step(x, 0.635)*step(abs(y - 0.255 - bob)*3.0, 0.635 - x);"
        "eye = 1 - smoothstep(0.006, 0.01, length((x - 0.56)*1.78, y - 0.240 - bob));"
        "yel = max(max(body, neck), head);"
        "al = clamp(yel + comb + beak, 0, 1);"
        "cr = mix(mix(0.98, 0.9, comb), 1.0, beak);"
        "cg = mix(mix(0.86, 0.12, comb), 0.55, beak);"
        "cb = mix(0.2, 0.1, max(comb, beak));"
        "cr*(1 - eye), cg*(1 - eye), cb*(1 - eye), al"},
      {"contestant1",
        "tx = floor(x*24);"
        "ty = floor(y*14);"
        "inb = step(0.06, y)*step(y, 0.42)*step(0.1, x)*step(x, 0.9);"
        "gx = fract(x*24);"
        "gy = fract(y*14);"
        "tile = step(0.08, gx)*step(gx, 0.92)*step(0.08, gy)*step(gy, 0.92)*inb;"
        "word = step(0.5, fract(sin(tx*12.9 + ty*78.2)*437.5))*step(2, ty)*step(ty, 4);"
        "bulbs = step(0.5, fract(x*48 + t*2))*(step(0.43, y)*step(y, 0.45) + step(0.04, y)*step(y, 0.06))*step(0.1, x)*step(x, 0.9);"
        "pod = (step(0.19, x)*step(x, 0.35)*step(0.66, y)*step(y, 0.92)) + (step(0.42, x)*step(x, 0.58)*step(0.66, y)*step(y, 0.92)) + (step(0.65, x)*step(x, 0.81)*step(0.66, y)*step(y, 0.92));"
        "litpod = (step(0.19, x)*step(x, 0.35)*step(0.66, y)*step(y, 0.92));"
        "spot = (1 - smoothstep(0.08, 0.2, length((x - 0.27)*1.78*0.7, y - 0.66)))*0.6;"
        "light = (step(0.2, x)*step(x, 0.34)*step(0.68, y)*step(y, 0.72));"
        "bgr = 0.10 + y*0.12 + spot;"
        "bgg = 0.04 + y*0.06 + spot*0.8;"
        "bgb = 0.22 + y*0.08 + spot*0.4;"
        "r1 = mix(bgr, mix(0.1, 0.95, word), tile);"
        "g1 = mix(bgg, mix(0.5, 0.95, word), tile);"
        "b1 = mix(bgb, mix(0.3, 0.95, word), tile);"
        "r2 = mix(r1, 1.0, bulbs);"
        "g2 = mix(g1, 0.85, bulbs);"
        "b2 = mix(b1, 0.4, bulbs);"
        "r3 = mix(r2, 0.22 + litpod*0.4, pod);"
        "g3 = mix(g2, 0.12 + litpod*0.25, pod);"
        "b3 = mix(b2, 0.35 + litpod*0.2, pod);"
        "mix(r3, 1.0, light), mix(g3, 0.9, light), mix(b3, 0.3, light)"},
      {"contestant2",
        "tx = floor(x*24);"
        "ty = floor(y*14);"
        "inb = step(0.06, y)*step(y, 0.42)*step(0.1, x)*step(x, 0.9);"
        "gx = fract(x*24);"
        "gy = fract(y*14);"
        "tile = step(0.08, gx)*step(gx, 0.92)*step(0.08, gy)*step(gy, 0.92)*inb;"
        "word = step(0.5, fract(sin(tx*12.9 + ty*78.2)*437.5))*step(2, ty)*step(ty, 4);"
        "bulbs = step(0.5, fract(x*48 + t*2))*(step(0.43, y)*step(y, 0.45) + step(0.04, y)*step(y, 0.06))*step(0.1, x)*step(x, 0.9);"
        "pod = (step(0.19, x)*step(x, 0.35)*step(0.66, y)*step(y, 0.92)) + (step(0.42, x)*step(x, 0.58)*step(0.66, y)*step(y, 0.92)) + (step(0.65, x)*step(x, 0.81)*step(0.66, y)*step(y, 0.92));"
        "litpod = (step(0.42, x)*step(x, 0.58)*step(0.66, y)*step(y, 0.92));"
        "spot = (1 - smoothstep(0.08, 0.2, length((x - 0.5)*1.78*0.7, y - 0.66)))*0.6;"
        "light = (step(0.43, x)*step(x, 0.57)*step(0.68, y)*step(y, 0.72));"
        "bgr = 0.10 + y*0.12 + spot;"
        "bgg = 0.04 + y*0.06 + spot*0.8;"
        "bgb = 0.22 + y*0.08 + spot*0.4;"
        "r1 = mix(bgr, mix(0.1, 0.95, word), tile);"
        "g1 = mix(bgg, mix(0.5, 0.95, word), tile);"
        "b1 = mix(bgb, mix(0.3, 0.95, word), tile);"
        "r2 = mix(r1, 1.0, bulbs);"
        "g2 = mix(g1, 0.85, bulbs);"
        "b2 = mix(b1, 0.4, bulbs);"
        "r3 = mix(r2, 0.22 + litpod*0.4, pod);"
        "g3 = mix(g2, 0.12 + litpod*0.25, pod);"
        "b3 = mix(b2, 0.35 + litpod*0.2, pod);"
        "mix(r3, 1.0, light), mix(g3, 0.9, light), mix(b3, 0.3, light)"},
      {"contestant3",
        "tx = floor(x*24);"
        "ty = floor(y*14);"
        "inb = step(0.06, y)*step(y, 0.42)*step(0.1, x)*step(x, 0.9);"
        "gx = fract(x*24);"
        "gy = fract(y*14);"
        "tile = step(0.08, gx)*step(gx, 0.92)*step(0.08, gy)*step(gy, 0.92)*inb;"
        "word = step(0.5, fract(sin(tx*12.9 + ty*78.2)*437.5))*step(2, ty)*step(ty, 4);"
        "bulbs = step(0.5, fract(x*48 + t*2))*(step(0.43, y)*step(y, 0.45) + step(0.04, y)*step(y, 0.06))*step(0.1, x)*step(x, 0.9);"
        "pod = (step(0.19, x)*step(x, 0.35)*step(0.66, y)*step(y, 0.92)) + (step(0.42, x)*step(x, 0.58)*step(0.66, y)*step(y, 0.92)) + (step(0.65, x)*step(x, 0.81)*step(0.66, y)*step(y, 0.92));"
        "litpod = (step(0.65, x)*step(x, 0.81)*step(0.66, y)*step(y, 0.92));"
        "spot = (1 - smoothstep(0.08, 0.2, length((x - 0.73)*1.78*0.7, y - 0.66)))*0.6;"
        "light = (step(0.66, x)*step(x, 0.8)*step(0.68, y)*step(y, 0.72));"
        "bgr = 0.10 + y*0.12 + spot;"
        "bgg = 0.04 + y*0.06 + spot*0.8;"
        "bgb = 0.22 + y*0.08 + spot*0.4;"
        "r1 = mix(bgr, mix(0.1, 0.95, word), tile);"
        "g1 = mix(bgg, mix(0.5, 0.95, word), tile);"
        "b1 = mix(bgb, mix(0.3, 0.95, word), tile);"
        "r2 = mix(r1, 1.0, bulbs);"
        "g2 = mix(g1, 0.85, bulbs);"
        "b2 = mix(b1, 0.4, bulbs);"
        "r3 = mix(r2, 0.22 + litpod*0.4, pod);"
        "g3 = mix(g2, 0.12 + litpod*0.25, pod);"
        "b3 = mix(b2, 0.35 + litpod*0.2, pod);"
        "mix(r3, 1.0, light), mix(g3, 0.9, light), mix(b3, 0.3, light)"},
      {"rocket",
        "u = 0;"
        "sky = 0.04 + y*0.12;"
        "star = step(0.995, fract(sin(floor(x*160)*91.7 + floor(y*90)*47.3)*9134.1))*step(y, 0.7);"
        "moon = 1 - smoothstep(0.075, 0.08, length((x - 0.8)*1.78, y - 0.2));"
        "holes = (1 - smoothstep(0.012, 0.016, length((x - 0.79)*1.78, y - 0.18))) + (1 - smoothstep(0.009, 0.013, length((x - 0.82)*1.78, y - 0.23)));"
        "ground = step(0.86, y);"
        "gantry = (step(0.58, x)*step(x, 0.6)*step(0.4, y)*step(y, 0.86)) + (step(0.53, x)*step(x, 0.58)*step(0.5, y)*step(y, 0.51)) + (step(0.53, x)*step(x, 0.58)*step(0.64, y)*step(y, 0.65));"
        "ry = y + u;"
        "body = step(0.475, x)*step(x, 0.525)*step(0.42, ry)*step(ry, 0.8);"
        "nose = step(0.3, ry)*step(ry, 0.42)*step(abs(x - 0.5)*2.4, (ry - 0.3));"
        "fins = step(0.72, ry)*step(ry, 0.84)*step(abs(x - 0.5), 0.025 + (ry - 0.72)*0.5)*(1 - body);"
        "win = 1 - smoothstep(0.012, 0.016, length((x - 0.5)*1.78, ry - 0.52));"
        "fl = 0;"
        "smoke = 0;"
        "r1 = mix(sky + star*0.8, 0.95, moon*(1 - holes*0.4));"
        "g1 = mix(sky*1.1 + star*0.8, 0.85, moon*(1 - holes*0.4));"
        "b1 = mix(sky*2.0 + star*0.8, 0.35, moon*(1 - holes*0.4));"
        "r2 = mix(mix(r1, 0.2, ground), 0.55, gantry);"
        "g2 = mix(mix(g1, 0.18, ground), 0.2, gantry);"
        "b2 = mix(mix(b1, 0.16, ground), 0.15, gantry);"
        "r3 = mix(mix(mix(r2, 0.92, body), 0.85, nose + fins), 0.3, win*body);"
        "g3 = mix(mix(mix(g2, 0.9, body), 0.15, nose + fins), 0.6, win*body);"
        "b3 = mix(mix(mix(b2, 0.86, body), 0.12, nose + fins), 0.8, win*body);"
        "r4 = mix(r3, 1.0, fl);"
        "g4 = mix(g3, 0.6 + 0.3*fract(t*7), fl);"
        "b4 = mix(b3, 0.1, fl);"
        "mix(r4, 0.75, smoke), mix(g4, 0.72, smoke), mix(b4, 0.7, smoke)"},
      {"liftoff",
        "u = min(0.9, t*t*0.03);"
        "sky = 0.04 + y*0.12;"
        "star = step(0.995, fract(sin(floor(x*160)*91.7 + floor(y*90)*47.3)*9134.1))*step(y, 0.7);"
        "moon = 1 - smoothstep(0.075, 0.08, length((x - 0.8)*1.78, y - 0.2));"
        "holes = (1 - smoothstep(0.012, 0.016, length((x - 0.79)*1.78, y - 0.18))) + (1 - smoothstep(0.009, 0.013, length((x - 0.82)*1.78, y - 0.23)));"
        "ground = step(0.86, y);"
        "gantry = (step(0.58, x)*step(x, 0.6)*step(0.4, y)*step(y, 0.86)) + (step(0.53, x)*step(x, 0.58)*step(0.5, y)*step(y, 0.51)) + (step(0.53, x)*step(x, 0.58)*step(0.64, y)*step(y, 0.65));"
        "ry = y + u;"
        "body = step(0.475, x)*step(x, 0.525)*step(0.42, ry)*step(ry, 0.8);"
        "nose = step(0.3, ry)*step(ry, 0.42)*step(abs(x - 0.5)*2.4, (ry - 0.3));"
        "fins = step(0.72, ry)*step(ry, 0.84)*step(abs(x - 0.5), 0.025 + (ry - 0.72)*0.5)*(1 - body);"
        "win = 1 - smoothstep(0.012, 0.016, length((x - 0.5)*1.78, ry - 0.52));"
        "fl = step(0.8, ry)*step(ry, 0.8 + 0.12 + 0.03*sin(t*40))*step(abs(x - 0.5)*3.0, 0.92 - ry + 0.03*noise(x*40, t*20));"
        "smoke = smoothstep(0.55, 0.75, noise(x*8 + t*0.5, y*6))*step(0.74, y)*(1 - smoothstep(0.2, 0.45, abs(x - 0.5)))*min(1, t*0.5);"
        "r1 = mix(sky + star*0.8, 0.95, moon*(1 - holes*0.4));"
        "g1 = mix(sky*1.1 + star*0.8, 0.85, moon*(1 - holes*0.4));"
        "b1 = mix(sky*2.0 + star*0.8, 0.35, moon*(1 - holes*0.4));"
        "r2 = mix(mix(r1, 0.2, ground), 0.55, gantry);"
        "g2 = mix(mix(g1, 0.18, ground), 0.2, gantry);"
        "b2 = mix(mix(b1, 0.16, ground), 0.15, gantry);"
        "r3 = mix(mix(mix(r2, 0.92, body), 0.85, nose + fins), 0.3, win*body);"
        "g3 = mix(mix(mix(g2, 0.9, body), 0.15, nose + fins), 0.6, win*body);"
        "b3 = mix(mix(mix(b2, 0.86, body), 0.12, nose + fins), 0.8, win*body);"
        "r4 = mix(r3, 1.0, fl);"
        "g4 = mix(g3, 0.6 + 0.3*fract(t*7), fl);"
        "b4 = mix(b3, 0.1, fl);"
        "mix(r4, 0.75, smoke), mix(g4, 0.72, smoke), mix(b4, 0.7, smoke)"},
      {"kitchen_fire",
        "tile = step(0.06, fract(x*16))*step(0.06, fract(y*12));"
        "wall = step(y, 0.62);"
        "counter = (step(0, x)*step(x, 1)*step(0.62, y)*step(y, 0.66));"
        "cab = step(0.66, y);"
        "kr = mix(0.32 + cab*0.1, mix(0.6, 0.8, tile), wall);"
        "kg = mix(0.2 + cab*0.06, mix(0.62, 0.82, tile), wall);"
        "kb = mix(0.12, mix(0.62, 0.8, tile), wall);"
        "kr2 = mix(kr, 0.75, counter);"
        "kg2 = mix(kg, 0.72, counter);"
        "kb2 = mix(kb, 0.68, counter);"
        "doors = step(0.985, fract(x*5))*cab;"
        "kr3 = mix(kr2, 0.15, doors);"
        "kg3 = mix(kg2, 0.1, doors);"
        "kb3 = mix(kb2, 0.08, doors);"
        "pan = (step(0.36, x)*step(x, 0.62)*step(0.58, y)*step(y, 0.62)) + (step(0.62, x)*step(x, 0.78)*step(0.595, y)*step(y, 0.605));"
        "n = noise(x*12, y*8 + t*3)*0.5 + noise(x*24, y*16 + t*6)*0.25;"
        "h = (0.58 - y)/0.5;"
        "env = clamp(1 - abs(x - 0.49)/0.15, 0, 1);"
        "fire = step(0, h)*step(h, env*env*(0.25 + n*1.3));"
        "hot = fire*(1 - h*1.6);"
        "smoke = smoothstep(0.5, 0.8, noise(x*5 + t*0.3, y*5 - t*0.5))*step(y, 0.4);"
        "glow = (1 - smoothstep(0.0, 0.5, length((x - 0.49)*1.78, y - 0.5)))*(0.8 + 0.2*sin(t*13));"
        "r1 = kr3 + glow*0.35;"
        "g1 = kg3 + glow*0.15;"
        "b1 = kb3;"
        "r2 = mix(r1, 0.1, pan);"
        "g2 = mix(g1, 0.1, pan);"
        "b2 = mix(b1, 0.1, pan);"
        "r3 = mix(r2, 1.0, fire);"
        "g3 = mix(g2, 0.35 + hot*0.6, fire);"
        "b3 = mix(b2, 0.05 + hot*0.3, fire);"
        "mix(r3, 0.25, smoke*0.8), mix(g3, 0.24, smoke*0.8), mix(b3, 0.25, smoke*0.8)"},
      {"souffle",
        "tile = step(0.06, fract(x*16))*step(0.06, fract(y*12));"
        "wall = step(y, 0.62);"
        "counter = (step(0, x)*step(x, 1)*step(0.62, y)*step(y, 0.66));"
        "cab = step(0.66, y);"
        "kr = mix(0.32 + cab*0.1, mix(0.6, 0.8, tile), wall);"
        "kg = mix(0.2 + cab*0.06, mix(0.62, 0.82, tile), wall);"
        "kb = mix(0.12, mix(0.62, 0.8, tile), wall);"
        "kr2 = mix(kr, 0.75, counter);"
        "kg2 = mix(kg, 0.72, counter);"
        "kb2 = mix(kb, 0.68, counter);"
        "doors = step(0.985, fract(x*5))*cab;"
        "kr3 = mix(kr2, 0.15, doors);"
        "kg3 = mix(kg2, 0.1, doors);"
        "kb3 = mix(kb2, 0.08, doors);"
        "dish = (step(0.42, x)*step(x, 0.58)*step(0.5, y)*step(y, 0.62));"
        "ridges = step(0.5, fract(x*60))*dish;"
        "dome = (1 - smoothstep(0.1, 0.11, length((x - 0.5)*1.78*0.9, (y - 0.5)*1.4)))*step(y, 0.5);"
        "crust = smoothstep(0.03, 0.1, length((x - 0.5)*1.78*0.9, (y - 0.5)*1.4));"
        "steam = smoothstep(0.62, 0.8, noise(x*10, y*6 + t*0.6))*step(y, 0.4)*(1 - smoothstep(0.05, 0.15, abs(x - 0.5)));"
        "r1 = mix(mix(kr3, 0.95, dish), 0.85, ridges);"
        "g1 = mix(mix(kg3, 0.95, dish), 0.85, ridges);"
        "b1 = mix(mix(kb3, 0.92, dish), 0.85, ridges);"
        "r2 = mix(r1, 0.98 - crust*0.25, dome);"
        "g2 = mix(g1, 0.82 - crust*0.3, dome);"
        "b2 = mix(b1, 0.45 - crust*0.3, dome);"
        "mix(r2, 0.95, steam*0.6), mix(g2, 0.95, steam*0.6), mix(b2, 0.95, steam*0.6)"},
      {"titles",
        "st = step(0.996, fract(sin(floor(x*220)*12.9 + floor(y*124)*78.2)*43758.5));"
        "neb = noise(x*3, y*3)*0.12;"
        "bars = step(y, 0.12) + step(0.88, y);"
        "flare = exp(-length((x - 0.5)*1.78*0.25, (y - 0.5)*6.0)*3.0)*(0.8 + 0.2*sin(t*2));"
        "streak = exp(-abs(y - 0.5)*120.0)*(1 - smoothstep(0.0, 0.5, abs(x - 0.5)));"
        "tr = st + neb*0.6 + flare*0.6 + streak*0.4;"
        "tg = st + neb*0.3 + flare*0.7 + streak*0.6;"
        "tb = st + neb + flare + streak;"
        "tr*(1 - bars), tg*(1 - bars), tb*(1 - bars)"},
      {"planet",
        "st = step(0.996, fract(sin(floor(x*220)*12.9 + floor(y*124)*78.2)*43758.5));"
        "neb = noise(x*3, y*3)*0.12;"
        "d = length((x - 0.5)*1.78, y - 0.55);"
        "ball = 1 - smoothstep(0.3, 0.305, d);"
        "lit = clamp(0.3 + ((x - 0.5)*1.78*(-0.6) + (y - 0.55)*(-0.6))/0.3*0.9, 0.05, 1.2);"
        "bands = 0.5 + 0.5*sin(y*60 + noise(x*6, y*6)*4);"
        "rx = (x - 0.5)*1.78;"
        "ry = (y - 0.55)*4.2 - rx*0.9;"
        "rd = length(rx, ry);"
        "ring = step(0.45, rd)*step(rd, 0.62)*(1 - ball*step(ry, 0));"
        "r1 = mix(st + neb*0.5, (0.75 + bands*0.2)*lit, ball);"
        "g1 = mix(st + neb*0.3, (0.5 + bands*0.2)*lit, ball);"
        "b1 = mix(st + neb, (0.3 + bands*0.1)*lit, ball);"
        "mix(r1, 0.85, ring*0.8), mix(g1, 0.78, ring*0.8), mix(b1, 0.6, ring*0.8)"},
      {"battle",
        "st = step(0.996, fract(sin(floor(x*220)*12.9 + floor(y*124)*78.2)*43758.5));"
        "neb = noise(x*3, y*3)*0.12;"
        "s1 = step(abs(y - 0.35 - (x - 0.2)*0.1), 0.02 - abs(x - 0.22)*0.25)*step(0.12, x)*step(x, 0.3);"
        "s2 = step(abs(y - 0.62), 0.03 - abs(x - 0.75)*0.3)*step(0.66, x)*step(x, 0.84);"
        "k = fract(t*1.5);"
        "laser = step(abs(y - (0.36 + (x - 0.3)*0.58)), 0.003)*step(0.3, x)*step(x, 0.3 + k*0.4)*step(0.3 + k*0.4 - 0.12, x);"
        "laser2 = step(abs(y - (0.6 - (0.68 - x)*0.4)), 0.003)*step(x, 0.68)*step(0.68 - fract(t*1.1 + 0.4)*0.38, x)*step(x, 0.68 - fract(t*1.1 + 0.4)*0.38 + 0.1);"
        "ex = noise(x*14 + t, y*14)*(1 - smoothstep(0.02, 0.12, length((x - 0.5)*1.78, y - 0.48)))*(0.6 + 0.4*sin(t*9));"
        "r1 = st + neb*0.4 + ex*1.6;"
        "g1 = st + neb*0.2 + ex*0.9;"
        "b1 = st + neb*0.8 + ex*0.2;"
        "r2 = mix(mix(r1, 0.7, s1), 0.55, s2);"
        "g2 = mix(mix(g1, 0.72, s1), 0.5, s2);"
        "b2 = mix(mix(b1, 0.78, s1), 0.5, s2);"
        "mix(mix(r2, 1.0, laser), 0.3, laser2), mix(mix(g2, 0.2, laser), 1.0, laser2), mix(mix(b2, 0.2, laser), 0.3, laser2)"},
      {"nebula",
        "st = step(0.996, fract(sin(floor(x*220)*12.9 + floor(y*124)*78.2)*43758.5));"
        "neb = noise(x*3, y*3)*0.12;"
        "n = noise(x*3 + t*0.02, y*3)*0.6 + noise(x*7, y*7 - t*0.03)*0.3 + noise(x*15, y*15)*0.1;"
        "st + n*n*0.9 + 0.03, st + n*0.35, st + n*1.1 + 0.08"},
      {"engine",
        "d = length((x - 0.5)*1.78, y - 0.5);"
        "rings = 0.5 + 0.5*sin(d*60 - t*6);"
        "core = exp(-d*9)*(0.85 + 0.15*sin(t*8));"
        "pipe = step(0.5, fract(y*8))*(step(x, 0.12) + step(0.88, x));"
        "0.08 + core*1.3 + rings*exp(-d*4)*0.35 + pipe*0.25, 0.05 + core*0.8 + rings*exp(-d*4)*0.15 + pipe*0.2, 0.04 + core*0.3 + pipe*0.18"},
      {"deck3",
        "persp = abs(x - 0.5)*2.0;"
        "wall = step(abs(y - 0.5)*2.0, persp*0.7 + 0.1);"
        "lights = step(0.85, fract(x*12))*step(0.48, y)*step(y, 0.52);"
        "mx = fract(t*0.07)*1.4 - 0.2;"
        "m = 1 - smoothstep(0.06, 0.09, length((x - mx)*1.78*0.8, (y - 0.56 - 0.02*sin(t*5))*1.0));"
        "eyes = (1 - smoothstep(0.006, 0.01, length((x - mx - 0.015)*1.78, y - 0.52))) + (1 - smoothstep(0.006, 0.01, length((x - mx + 0.015)*1.78, y - 0.52)));"
        "r1 = 0.06 + (1 - wall)*0.05 + lights*0.4;"
        "g1 = 0.08 + (1 - wall)*0.07 + lights*0.4;"
        "b1 = 0.1 + (1 - wall)*0.1 + lights*0.3;"
        "mix(mix(r1, 0.15, m), 1.0, eyes*m), mix(mix(g1, 0.55, m), 0.2, eyes*m), mix(mix(b1, 0.2, m), 0.1, eyes*m)"},
      {"sickbay",
        "bed = (step(0.2, x)*step(x, 0.8)*step(0.6, y)*step(y, 0.7));"
        "pillow = (step(0.22, x)*step(x, 0.32)*step(0.55, y)*step(y, 0.6));"
        "mon = (step(0.62, x)*step(x, 0.9)*step(0.12, y)*step(y, 0.4));"
        "px = (x - 0.62)/0.28;"
        "ph = fract(px*2 - t*0.8);"
        "beat = exp(-pow((ph - 0.5)*30, 2))*0.1 - exp(-pow((ph - 0.56)*30, 2))*0.04;"
        "trace = step(abs(y - (0.28 - beat)), 0.004)*mon;"
        "r1 = 0.75 - y*0.2;"
        "g1 = 0.88 - y*0.15;"
        "b1 = 0.88 - y*0.1;"
        "r2 = mix(mix(r1, 0.9, bed), 0.98, pillow);"
        "g2 = mix(mix(g1, 0.92, bed), 0.98, pillow);"
        "b2 = mix(mix(b1, 0.95, bed), 0.98, pillow);"
        "r3 = mix(r2, 0.04, mon);"
        "g3 = mix(g2, 0.08, mon);"
        "b3 = mix(b2, 0.08, mon);"
        "mix(r3, 0.2, trace), mix(g3, 1.0, trace), mix(b3, 0.4, trace)"},
      {"look_one",
        "run = step(0.7, y)*step(abs(x - 0.5)*2.0, 0.3 + (y - 0.7)*1.6);"
        "spot = 1 - smoothstep(0.1, 0.35, length((x - 0.5)*1.78*0.8, y - 0.45));"
        "head = 1 - smoothstep(0.03, 0.035, length((x - 0.5)*1.78, y - 0.25));"
        "torso = step(abs(x - 0.5)*2.0, 0.05 + (y - 0.3)*0.1)*step(0.29, y)*step(y, 0.52);"
        "legs = step(0.52, y)*step(y, 0.74)*(step(abs(x - 0.488), 0.009) + step(abs(x - 0.512), 0.009));"
        "body = max(max(head, torso), legs);"
        "cape = 0;"
        "lr = 0.25;"
        "lg = 0.45;"
        "lb = 0.9;"
        "r1 = 0.03 + spot*lr*0.6;"
        "g1 = 0.03 + spot*lg*0.6;"
        "b1 = 0.04 + spot*lb*0.6;"
        "r2 = mix(r1, 0.14 + spot*0.2, run);"
        "g2 = mix(g1, 0.12 + spot*0.2, run);"
        "b2 = mix(b1, 0.13 + spot*0.2, run);"
        "r3 = mix(r2, 0.06, body);"
        "g3 = mix(g2, 0.06, body);"
        "b3 = mix(b2, 0.08, body);"
        "mix(r3, 0.85, cape), mix(g3, 0.05, cape), mix(b3, 0.1, cape)"},
      {"look_two",
        "run = step(0.7, y)*step(abs(x - 0.5)*2.0, 0.3 + (y - 0.7)*1.6);"
        "spot = 1 - smoothstep(0.1, 0.35, length((x - 0.5)*1.78*0.8, y - 0.45));"
        "head = 1 - smoothstep(0.03, 0.035, length((x - 0.5)*1.78, y - 0.25));"
        "torso = step(abs(x - 0.5)*2.0, 0.05 + (y - 0.3)*0.1)*step(0.29, y)*step(y, 0.52);"
        "legs = step(0.52, y)*step(y, 0.74)*(step(abs(x - 0.488), 0.009) + step(abs(x - 0.512), 0.009));"
        "body = max(max(head, torso), legs);"
        "cape = step(0.29, y)*step(y, 0.72)*step(abs(x - 0.5 - sin(y*12 + t*3)*0.01)*2.0, 0.07 + (y - 0.29)*0.35)*(1 - body);"
        "lr = 0.9;"
        "lg = 0.15;"
        "lb = 0.75;"
        "r1 = 0.03 + spot*lr*0.6;"
        "g1 = 0.03 + spot*lg*0.6;"
        "b1 = 0.04 + spot*lb*0.6;"
        "r2 = mix(r1, 0.14 + spot*0.2, run);"
        "g2 = mix(g1, 0.12 + spot*0.2, run);"
        "b2 = mix(b1, 0.13 + spot*0.2, run);"
        "r3 = mix(r2, 0.95, body);"
        "g3 = mix(g2, 0.8, body);"
        "b3 = mix(b2, 0.2, body);"
        "mix(r3, 0.85, cape), mix(g3, 0.05, cape), mix(b3, 0.1, cape)"},
      {"bus",
        "sun = 1 - smoothstep(0.08, 0.09, length((x - 0.75)*1.78, y - 0.5));"
        "skyr = 0.95 - y*0.5;"
        "skyg = 0.55 - y*0.3 + (1 - y)*0.1;"
        "skyb = 0.35 + (0.5 - y)*0.4;"
        "hills = step(0.55 + 0.04*sin(x*9) + 0.02*sin(x*23), y);"
        "road = step(0.78, y)*step(abs(x - 0.5)*2.0, 0.2 + (y - 0.78)*4.0);"
        "dash = road*step(abs(x - 0.5), 0.004 + (y - 0.78)*0.02)*step(0.5, fract(y*30 - t*2));"
        "bx = 0.18 + fract(t*0.03)*0.0;"
        "bus = (step(0.12, x)*step(x, 0.42)*step(0.56, y)*step(y, 0.72));"
        "wins = (step(0.14, x)*step(x, 0.4)*step(0.58, y)*step(y, 0.63))*step(0.15, fract(x*24));"
        "wheels = (1 - smoothstep(0.022, 0.026, length((x - 0.18)*1.78, y - 0.72))) + (1 - smoothstep(0.022, 0.026, length((x - 0.36)*1.78, y - 0.72)));"
        "stripe = (step(0.12, x)*step(x, 0.42)*step(0.66, y)*step(y, 0.675));"
        "r1 = mix(mix(skyr, 1.0, sun), 0.22, hills);"
        "g1 = mix(mix(skyg, 0.85, sun), 0.18, hills);"
        "b1 = mix(mix(skyb, 0.4, sun), 0.15, hills);"
        "r2 = mix(mix(r1, 0.28, road), 0.95, dash);"
        "g2 = mix(mix(g1, 0.26, road), 0.85, dash);"
        "b2 = mix(mix(b1, 0.26, road), 0.4, dash);"
        "r3 = mix(mix(mix(r2, 0.92, bus), 0.25, wins), 0.85, stripe);"
        "g3 = mix(mix(mix(g2, 0.88, bus), 0.35, wins), 0.2, stripe);"
        "b3 = mix(mix(mix(b2, 0.8, bus), 0.45, wins), 0.45, stripe);"
        "mix(r3, 0.08, wheels), mix(g3, 0.08, wheels), mix(b3, 0.08, wheels)"},
      {"earth",
        "st = step(0.996, fract(sin(floor(x*220)*12.9 + floor(y*124)*78.2)*43758.5));"
        "neb = noise(x*3, y*3)*0.12;"
        "d = length((x - 0.5)*1.78, y - 1.55);"
        "planet = 1 - smoothstep(1.0, 1.004, d);"
        "atm = exp(-abs(d - 1.0)*40.0)*0.8;"
        "cl = smoothstep(0.5, 0.7, noise(x*6 + t*0.01, y*14));"
        "land = smoothstep(0.55, 0.6, noise(x*3 + 4, y*7));"
        "win = smoothstep(0.38, 0.4, length((x - 0.5)*1.78*0.62, (y - 0.5)*1.0));"
        "pr = mix(0.05, 0.25, land) + cl*0.7;"
        "pg = mix(0.2, 0.4, land) + cl*0.7;"
        "pb = mix(0.55, 0.15, land) + cl*0.7;"
        "r1 = mix(st, pr, planet) + atm*0.3;"
        "g1 = mix(st, pg, planet) + atm*0.55;"
        "b1 = mix(st, pb, planet) + atm;"
        "mix(r1, 0.18, win), mix(g1, 0.18, win), mix(b1, 0.2, win)"},
      {"cctv-lobby",
        "wall = step(y, 0.7)*0.22;"
        "fl = step(0.7, y)*(0.32 + 0.1*step(0.5, fract(x*8 + y*4)));"
        "fr = step(0.37, x)*step(x, 0.63)*step(0.18, y)*step(y, 0.52);"
        "pa = step(0.39, x)*step(x, 0.61)*step(0.2, y)*step(y, 0.5);"
        "sm = pa*(1 - smoothstep(0.05, 0.06, length((x - 0.5)*1.78*0.9, y - 0.33)));"
        "pi2 = (step(abs(x - 0.17), 0.03) + step(abs(x - 0.83), 0.03))*step(y, 0.7);"
        "L = wall + fl + fr*0.5 - pa*0.3 + sm*0.35 + pi2*0.3;"
        "sl = 0.86 + 0.14*step(0.5, fract(y*140));"
        "rec = (1 - smoothstep(0.012, 0.016, length((x - 0.06)*1.78, y - 0.07)))*step(0.5, fract(t*0.8));"
        "bar = step(0.68, x)*step(x, 0.96)*step(0.045, y)*step(y, 0.095);"
        "tick = bar*step(0.5, fract(x*60 + floor(t)*0.37));"
        "L2 = clamp(L*sl + noise(x*300, y*300 + t*40)*0.06 + bar*0.25 + tick*0.2, 0, 1);"
        "mix(L2*0.72, 0.95, rec), mix(L2*0.9, 0.12, rec), mix(L2*0.74, 0.12, rec)"},
      {"cctv-vault",
        "d = length((x - 0.5)*1.78, y - 0.5);"
        "door = 1 - smoothstep(0.32, 0.33, d);"
        "rim = step(0.28, d)*door;"
        "an = atan2(y - 0.5, (x - 0.5)*1.78);"
        "bolts = step(0.29, d)*step(d, 0.31)*step(0.8, fract(an*8/(2*pi)));"
        "sp = step(abs(fract(an*3/(2*pi) + t*0.02) - 0.5), 0.03)*step(0.05, d)*step(d, 0.2);"
        "hub = 1 - smoothstep(0.05, 0.06, d);"
        "L = 0.16 + door*0.25 + rim*0.25 + bolts*0.25 + sp*0.35 + hub*0.35;"
        "sl = 0.86 + 0.14*step(0.5, fract(y*140));"
        "rec = (1 - smoothstep(0.012, 0.016, length((x - 0.06)*1.78, y - 0.07)))*step(0.5, fract(t*0.8));"
        "bar = step(0.68, x)*step(x, 0.96)*step(0.045, y)*step(y, 0.095);"
        "tick = bar*step(0.5, fract(x*60 + floor(t)*0.37));"
        "L2 = clamp(L*sl + noise(x*300, y*300 + t*40)*0.06 + bar*0.25 + tick*0.2, 0, 1);"
        "mix(L2*0.72, 0.95, rec), mix(L2*0.9, 0.12, rec), mix(L2*0.74, 0.12, rec)"},
      {"cctv-roof",
        "sky = 0.14 + (1 - y)*0.12;"
        "moon = 1 - smoothstep(0.05, 0.056, length((x - 0.8)*1.78, y - 0.2));"
        "h = 0.48 + 0.16*step(0.5, fract(x*5)) + 0.08*step(0.5, fract(x*13 + 0.3));"
        "b = step(h, y);"
        "win = b*step(0.55, fract(x*40))*step(0.55, fract(y*30))*step(0.4, noise(floor(x*40), floor(y*30)));"
        "rope = step(abs(x - 0.32 - (y - 0.1)*0.05), 0.003)*step(y, 0.6)*step(0.1, y);"
        "L = sky + moon*0.6 - b*0.1 + win*0.3 + rope*0.4;"
        "sl = 0.86 + 0.14*step(0.5, fract(y*140));"
        "rec = (1 - smoothstep(0.012, 0.016, length((x - 0.06)*1.78, y - 0.07)))*step(0.5, fract(t*0.8));"
        "bar = step(0.68, x)*step(x, 0.96)*step(0.045, y)*step(y, 0.095);"
        "tick = bar*step(0.5, fract(x*60 + floor(t)*0.37));"
        "L2 = clamp(L*sl + noise(x*300, y*300 + t*40)*0.06 + bar*0.25 + tick*0.2, 0, 1);"
        "mix(L2*0.72, 0.95, rec), mix(L2*0.9, 0.12, rec), mix(L2*0.74, 0.12, rec)"},
      {"cctv-van",
        "road = step(0.62, y)*0.28;"
        "lines = step(abs(y - 0.8), 0.006)*step(0.5, fract(x*6 - t*2))*0.5;"
        "vx = 0.25 + fract(t*0.12)*1.2;"
        "van = step(vx - 0.2, x)*step(x, vx)*step(0.46, y)*step(y, 0.72);"
        "cab = step(vx, x)*step(x, vx + 0.07)*step(0.55, y)*step(y, 0.72);"
        "wh = (1 - smoothstep(0.025, 0.03, length((x - vx + 0.16)*1.78, y - 0.73))) + (1 - smoothstep(0.025, 0.03, length((x - vx + 0.03)*1.78, y - 0.73)));"
        "L = 0.1 + road + lines + van*0.5 + cab*0.42 - wh*0.3;"
        "sl = 0.86 + 0.14*step(0.5, fract(y*140));"
        "rec = (1 - smoothstep(0.012, 0.016, length((x - 0.06)*1.78, y - 0.07)))*step(0.5, fract(t*0.8));"
        "bar = step(0.68, x)*step(x, 0.96)*step(0.045, y)*step(y, 0.095);"
        "tick = bar*step(0.5, fract(x*60 + floor(t)*0.37));"
        "L2 = clamp(L*sl + noise(x*300, y*300 + t*40)*0.06 + bar*0.25 + tick*0.2, 0, 1);"
        "mix(L2*0.72, 0.95, rec), mix(L2*0.9, 0.12, rec), mix(L2*0.74, 0.12, rec)"},
      {"concert",
        "b1 = step(abs(x - 0.3 - 0.12*sin(t*1.3)), 0.02 + y*0.14)*(1 - y*0.8);"
        "b2 = step(abs(x - 0.7 + 0.12*sin(t*1.1)), 0.02 + y*0.14)*(1 - y*0.8);"
        "b3 = step(abs(x - 0.5 + 0.2*sin(t*0.7)), 0.015 + y*0.1)*(1 - y*0.8);"
        "hair = 1 - smoothstep(0.075, 0.085, length((x - 0.5)*1.78, y - 0.5));"
        "face = 1 - smoothstep(0.045, 0.052, length((x - 0.5)*1.78, y - 0.53));"
        "body = step(abs(x - 0.5), 0.04 + (y - 0.58)*0.3)*step(0.58, y)*step(y, 0.8);"
        "crowd = step(0.82 + 0.035*sin(x*60 + sin(t*4)*0.5) + 0.02*sin(x*23), y);"
        "r1 = 0.06 + b1*0.85 + b2*0.25 + b3*0.6 + body*0.9;"
        "g1 = 0.03 + b1*0.25 + b2*0.4 + b3*0.2 + body*0.2;"
        "b4 = 0.12 + b1*0.6 + b2*0.95 + b3*0.8 + body*0.7;"
        "r2 = mix(mix(r1, 1.0, hair), 0.95, face);"
        "g2 = mix(mix(g1, 0.92, hair), 0.82, face);"
        "b5 = mix(mix(b4, 0.45, hair), 0.72, face);"
        "mix(r2, 0.02, crowd), mix(g2, 0.02, crowd), mix(b5, 0.05, crowd)"},
      {"homework",
        "ln = step(0.55, fract(y*16))*step(fract(y*16), 0.6);"
        "mg = step(abs(x - 0.14), 0.003);"
        "s1 = step(abs(y - 0.34 - 0.012*sin(x*90)), 0.004)*step(0.2, x)*step(x, 0.66);"
        "s2 = step(abs(y - 0.47 - 0.012*sin(x*70 + 1)), 0.004)*step(0.2, x)*step(x, 0.52);"
        "s3 = step(abs(y - 0.6 - 0.012*sin(x*110 + 2)), 0.004)*step(0.2, x)*step(x, 0.74);"
        "ex = step(abs((x - 0.8) - (y - 0.3)), 0.006)*step(abs(x - 0.8), 0.04) + step(abs((x - 0.8) + (y - 0.3)), 0.006)*step(abs(x - 0.8), 0.04);"
        "ink = clamp(s1 + s2 + s3, 0, 1);"
        "r1 = 0.97 - ln*0.35;"
        "g1 = 0.96 - ln*0.2;"
        "b1 = 0.92 - ln*0.02;"
        "r2 = mix(mix(r1, 0.9, mg), 0.15, ink);"
        "g2 = mix(mix(g1, 0.25, mg), 0.2, ink);"
        "b3 = mix(mix(b1, 0.25, mg), 0.55, ink);"
        "mix(r2, 0.85, ex), mix(g2, 0.15, ex), mix(b3, 0.15, ex)"},
      {"encore",
        "b1 = step(abs(x - 0.25 - 0.15*sin(t*2.1)), 0.02 + y*0.16)*(1 - y*0.8);"
        "b2 = step(abs(x - 0.75 + 0.15*sin(t*1.7)), 0.02 + y*0.16)*(1 - y*0.8);"
        "cf = step(0.9, fract(x*37 + sin(y*23 + t*3)))*step(0.88, fract(y*29 - t*0.9));"
        "hair = 1 - smoothstep(0.075, 0.085, length((x - 0.5)*1.78, y - 0.5));"
        "face = 1 - smoothstep(0.045, 0.052, length((x - 0.5)*1.78, y - 0.53));"
        "crowd = step(0.8 + 0.05*abs(sin(x*40 + t*6)), y);"
        "r1 = 0.1 + b1*0.9 + b2*0.4 + cf*fract(x*7);"
        "g1 = 0.05 + b1*0.4 + b2*0.7 + cf*fract(x*13);"
        "b4 = 0.2 + b1*0.7 + b2*0.9 + cf*fract(x*17);"
        "r2 = mix(mix(r1, 1.0, hair), 0.95, face);"
        "g2 = mix(mix(g1, 0.92, hair), 0.82, face);"
        "b5 = mix(mix(b4, 0.45, hair), 0.72, face);"
        "mix(r2, 0.02, crowd), mix(g2, 0.02, crowd), mix(b5, 0.05, crowd)"},
      {"interview",
        "an = atan2(y - 0.45, (x - 0.5)*1.78) + t*0.4;"
        "ls = step(0.5, fract(an*6/(2*pi)));"
        "gl = step(0.93, fract(t*0.6))*step(abs(y - fract(t*2.3)), 0.04);"
        "hd = 1 - smoothstep(0.15, 0.16, length((x - 0.5)*1.78*0.9, y - 0.45));"
        "hr = hd*step(y, 0.37);"
        "gs = hd*step(abs(y - 0.43), 0.022)*step(abs(x - 0.5), 0.085);"
        "mo = hd*step(abs(y - 0.53), 0.008)*step(abs(x - 0.5), 0.045);"
        "su = step(0.64, y)*step(abs(x - 0.5), 0.2 + (y - 0.64)*0.7);"
        "sh = su*step(abs(x - 0.5), 0.03 - (y - 0.64)*0.0);"
        "r1 = 0.08 + ls*0.12;"
        "g1 = 0.35 + ls*0.35;"
        "b1 = 0.55 + ls*0.35;"
        "r2 = mix(mix(mix(mix(r1, 0.96, hd), 0.98, hr), 0.05, gs), 0.6, mo);"
        "g2 = mix(mix(mix(mix(g1, 0.86, hd), 0.9, hr), 0.05, gs), 0.25, mo);"
        "b2 = mix(mix(mix(mix(b1, 0.76, hd), 0.55, hr), 0.05, gs), 0.25, mo);"
        "r3 = mix(mix(r2, 0.08, su), 0.95, sh);"
        "g3 = mix(mix(g2, 0.08, su), 0.95, sh);"
        "b3 = mix(mix(b2, 0.1, su), 0.95, sh);"
        "clamp(r3 + gl*0.4, 0, 1), clamp(g3 + gl*0.4, 0, 1), clamp(b3 + gl*0.5, 0, 1)"},
      {"weather",
        "land = step(0.55, noise(x*3.2 + 7, y*3.2 + 3)*0.7 + noise(x*9, y*9)*0.3);"
        "coast = step(0.52, noise(x*3.2 + 7, y*3.2 + 3)*0.7 + noise(x*9, y*9)*0.3)*(1 - land);"
        "sun = 1 - smoothstep(0.06, 0.065, length((x - 0.3)*1.78, y - 0.35));"
        "an = atan2(y - 0.35, (x - 0.3)*1.78);"
        "ray = step(0.75, fract(an*12/(2*pi) + t*0.1))*step(0.08, length((x - 0.3)*1.78, y - 0.35))*step(length((x - 0.3)*1.78, y - 0.35), 0.12);"
        "cl = (1 - smoothstep(0.05, 0.055, length((x - 0.68 - sin(t*0.3)*0.03)*1.78, y - 0.5))) + (1 - smoothstep(0.06, 0.065, length((x - 0.74 - sin(t*0.3)*0.03)*1.78, y - 0.47)));"
        "r1 = mix(mix(0.15, 0.3, land), 0.85, coast);"
        "g1 = mix(mix(0.35, 0.65, land), 0.8, coast);"
        "b1 = mix(mix(0.75, 0.25, land), 0.55, coast);"
        "s = clamp(sun + ray, 0, 1);"
        "c = clamp(cl, 0, 1);"
        "mix(mix(r1, 1.0, s), 0.96, c), mix(mix(g1, 0.85, s), 0.96, c), mix(mix(b1, 0.2, s), 0.98, c)"},
      {"goodnight",
        "st = step(0.985, noise(floor(x*160), floor(y*90)))*(0.6 + 0.4*sin(t*3 + x*50));"
        "m1 = 1 - smoothstep(0.09, 0.095, length((x - 0.72)*1.78, y - 0.32));"
        "m2 = 1 - smoothstep(0.09, 0.095, length((x - 0.75)*1.78, y - 0.29));"
        "moon = m1*(1 - m2);"
        "sky = 0.08 + y*0.12;"
        "r1 = sky*0.5 + st;"
        "g1 = sky*0.6 + st;"
        "b1 = sky*1.6 + st;"
        "mix(r1, 0.98, moon), mix(g1, 0.95, moon), mix(b1, 0.8, moon)"},
      {"talkshow",
        "sk = step(0.42 + 0.1*step(0.5, fract(x*7)) + 0.05*step(0.5, fract(x*17)), y)*step(y, 0.62);"
        "wn = sk*step(0.6, fract(x*50))*step(0.6, fract(y*40))*0.6;"
        "cu = step(0.62, y)*step(y, 0.66)*0.3;"
        "couch = step(abs(x - 0.5), 0.3)*step(0.68, y)*step(y, 0.84);"
        "arm = (step(abs(x - 0.2), 0.04) + step(abs(x - 0.8), 0.04))*step(0.62, y)*step(y, 0.84);"
        "fl = step(0.84, y);"
        "r1 = 0.32 + y*0.2 - sk*0.25 + wn;"
        "g1 = 0.1 + y*0.05 - sk*0.08 + wn*0.9;"
        "b1 = 0.45 + y*0.1 - sk*0.3 + wn*0.5;"
        "c = clamp(couch + arm, 0, 1);"
        "r2 = mix(r1, 0.75, c);"
        "g2 = mix(g1, 0.12, c);"
        "b2 = mix(b1, 0.2, c);"
        "mix(r2, 0.2, fl), mix(g2, 0.12, fl), mix(b2, 0.14, fl)"},
      {"portrait",
        "bg = 0.55 + 0.45*sin((x + y)*6 + t);"
        "hair = 1 - smoothstep(0.33, 0.34, length((x - 0.5)*1.78*0.85, y - 0.48));"
        "face = 1 - smoothstep(0.24, 0.25, length((x - 0.5)*1.78*0.95, y - 0.52));"
        "sn = 1 - smoothstep(0.07, 0.075, length((x - 0.5)*1.78*0.8, y - 0.58));"
        "nos = (1 - smoothstep(0.012, 0.016, length((x - 0.48)*1.78, y - 0.58))) + (1 - smoothstep(0.012, 0.016, length((x - 0.52)*1.78, y - 0.58)));"
        "ey = (1 - smoothstep(0.018, 0.022, length((x - 0.43)*1.78, y - 0.45))) + (1 - smoothstep(0.018, 0.022, length((x - 0.57)*1.78, y - 0.45)));"
        "lip = step(abs(y - 0.68), 0.012)*step(abs(x - 0.5), 0.05);"
        "pe = step(0.78, y)*step(y, 0.8)*step(0.5, fract(x*30))*step(abs(x - 0.5), 0.15);"
        "r1 = mix(mix(0.85*bg, 0.98, hair), 1.0, face);"
        "g1 = mix(mix(0.7*bg, 0.86, hair), 0.68, face);"
        "b1 = mix(mix(0.9*bg, 0.45, hair), 0.75, face);"
        "r2 = mix(mix(mix(r1, 0.95, sn), 0.4, nos), 0.1, ey);"
        "g2 = mix(mix(mix(g1, 0.55, sn), 0.15, nos), 0.1, ey);"
        "b2 = mix(mix(mix(b1, 0.65, sn), 0.2, nos), 0.15, ey);"
        "r3 = mix(mix(r2, 0.85, lip), 0.98, pe);"
        "g3 = mix(mix(g2, 0.1, lip), 0.96, pe);"
        "b3 = mix(mix(b2, 0.3, lip), 0.9, pe);"
        "r3, g3, b3"},
      {"drawbridge",
        "sky = 0.05 + (1 - y)*0.08;"
        "moon = 1 - smoothstep(0.07, 0.075, length((x - 0.62)*1.78, y - 0.14));"
        "wall = step(0.42, y)*step(abs(x - 0.5), 0.3)*step(y, 0.8);"
        "cren = step(0.36, y)*step(y, 0.42)*step(abs(x - 0.5), 0.3)*step(0.5, fract(x*20));"
        "tw = (step(abs(x - 0.2), 0.07) + step(abs(x - 0.8), 0.07))*step(0.26, y)*step(y, 0.8);"
        "roof = (step(abs(x - 0.2), 0.08*(y - 0.14)/0.12)*step(0.14, y)*step(y, 0.26)) + (step(abs(x - 0.8), 0.08*(y - 0.14)/0.12)*step(0.14, y)*step(y, 0.26));"
        "op = clamp(t/18, 0, 1);"
        "gate = step(abs(x - 0.5), 0.07)*step(0.55, y)*step(y, 0.8);"
        "bridge = step(abs(x - 0.5), 0.07)*step(0.8 - (1 - op)*0.25, y)*step(y, 0.8 + op*0.12);"
        "moat = step(0.8, y);"
        "bat = (1 - smoothstep(0.008, 0.012, length((x - fract(t*0.07))*1.78, y - 0.18 - 0.02*sin(t*9)))) + (1 - smoothstep(0.008, 0.012, length((x - fract(t*0.05 + 0.4))*1.78, y - 0.12 - 0.02*sin(t*8))));"
        "win = (step(abs(x - 0.2), 0.012) + step(abs(x - 0.8), 0.012))*step(abs(y - 0.4), 0.025);"
        "s = clamp(wall + cren + tw + roof, 0, 1);"
        "r1 = mix(mix(sky*0.6, 0.95, moon), 0.18, s);"
        "g1 = mix(mix(sky*0.6, 0.92, moon), 0.15, s);"
        "b1 = mix(mix(sky*1.8, 0.75, moon), 0.22, s);"
        "r2 = mix(mix(mix(r1, 0.05, gate), 0.45, bridge), 0.05, moat*(1 - bridge));"
        "g2 = mix(mix(mix(g1, 0.04, gate), 0.3, bridge), 0.1, moat*(1 - bridge));"
        "b2 = mix(mix(mix(b1, 0.06, gate), 0.15, bridge), 0.25, moat*(1 - bridge));"
        "r3 = mix(mix(r2, 0.02, clamp(bat, 0, 1)), 1.0, win);"
        "g3 = mix(mix(g2, 0.02, clamp(bat, 0, 1)), 0.8, win);"
        "b3 = mix(mix(b2, 0.03, clamp(bat, 0, 1)), 0.3, win);"
        "r3, g3, b3"},
    };
    for (const Pic& p : kPics) {
      if (id == p.id) return p.expr;
    }
    return "0.1, 0.1, 0.1";
  }

  // The magic show is where layers are taught. Once it is done, the other
  // lessons make their second playlist for the operator (James, 2026-11-13:
  // "once it's been established").
  bool lessonLayersKnown() const { return readLessonsProgress().done.count("layers") > 0; }

  // One playlist off the air, the others untouched.
  void lessonClearDeck(int d) {
    if (d < 0 || d >= static_cast<int>(project_.decks.size())) return;
    Deck& deck = project_.decks[static_cast<std::size_t>(d)];
    deck.overlayActiveIndices.clear();
    syncPipOverlayRuntimesForDeck(d, SDL_GetTicks());
    deck.activeIndex = -1;
    if (MediaEngine* engine = mediaEngineForDeck(d)) engine->clear();
  }

  // Strokes drawn on the first Draw cue, for Coach Marv to judge.
  int lessonDrawStrokes() const {
    int d = -1;
    const int i = lessonFindCue(lessonIsDraw, &d);
    if (i < 0) return 0;
    int n = 0;
    for (const auto& frame : project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].drawing.frames) {
      n += static_cast<int>(frame.strokes.size());
    }
    return n;
  }

  // A code-source cue of the practice show's own, on the focused playlist.
  void lessonAddCodeCue(const char* name, const char* expression) {
    addGeneratorCue("code");
    Deck& deck = focusedDeckMutable();
    if (deck.cues.empty()) return;
    Cue& cue = deck.cues.back();
    cue.name = name;
    cue.codeExpression = expression;
    cue.width = 960;
    cue.height = 540;
    markProjectDirty();
  }

  // ── The guests' faces ────────────────────────────────────────────────────
  //
  // James, 2026-11-05: "they ALL need faces with personality", then "mostly
  // women", "where is the scully?" and "not close enough allusions": each is
  // now an unmistakable parody, original names, no copied lines -- Mr. Salty
  // (the critic Jerry Saltz: "Use jerry", "Mr salty"), Marv (John Madden),
  // Hollis and Brandt (Mulder and Scully), Rook (Willem Dafoe in The
  // Lighthouse), and on the multiview lesson's starship Lt. Haila (Uhura) and
  // Ensign Jinkley (Velma: "Uhura!", "Maybe uhura and velma", "mystery on
  // the enterprise", "jinkys!"). Madden is only in the telestrator booth
  // ("do we NEED a 2nd sports themed thing?"); Donna Wheel (Vanna White),
  // June O'Neil (April O'Neil), Wallis and Grommet (Wallace and Gromit; a
  // grommet is also what a cable goes through), Turnip Top (Carrot Top),
  // Chef Bork (the Swedish Chef), Optimus Primetime (Optimus Prime) and Deft
  // Funk (Daft Punk, who speak only in visor text). Sixteen by
  // twenty, in the teachers' letters and the theme's inks, so they sit on the
  // card beside Dr. Pixel and the Professor on every colourway. A off-white
  // (Rook's beard, Dot's headset), R red and Y yellow are fixed colours, as
  // the teachers' lipstick and sparkle are. Each blinks out of step with the
  // others and talks for a moment when their line arrives.
  struct GuestFace {
    const char* name;
    const char* rows[20];
    int eyeRow;
    int eyeCols[6];
    int mouthRow;
    int mouthCols[4];
  };

  static const GuestFace* guestFace(const char* name) {
    static const GuestFace kFaces[] = {
      {"MR. SALTY",
        {
         "................",
         "....AAAAAAAA....",
         "...AAAAAAAAAA...",
         "...AAAAAAAAAAA..",
         "...ASSSSSSSSAA..",
         "...SSSSSSSSSSS..",
         "...SHHSSSSHHSS..",
         "..GGGGGSSGGGGG..",
         "..GSWEGSSGSWEG..",
         "..GGGGGDDGGGGG..",
         "...SSSSDDSSSSS..",
         "...SSSSSSSSSSS..",
         "....SSMMMMMSS...",
         ".....SSSSSSS....",
         "......SSSSS.....",
         "...KKKCCCCKKK...",
         "..KKKKCCCCKKKK..",
         ".KKKKKCCCCKKKKK.",
         ".KKKKKCCCCKKKKK.",
         ".KKKKKKKKKKKKKK."},
        8, {4, 5, 11, 12, -1, -1}, 12, {7, 8, -1, -1}},
      {"COACH MARV",
        {
         "................",
         "....HHHHHHHH....",
         "...HHHHHHHHHH...",
         "..HHSSSSSSSSHH..",
         "..HSSSSSSSSSSH..",
         "..SSHHHSSHHHSS..",
         "..SSSWESSWESSS..",
         "..SSSSSSSSSSSS..",
         ".SSSSSSDDSSSSSS.",
         ".SSSSSSDDSSSSSS.",
         ".SSSSMMMMMMSSSS.",
         ".SSSSMSSSSMSSSS.",
         ".SSSSSMMMMSSSSS.",
         "..SSSSSSSSSSSS..",
         "...SSSSSSSSSS..Y",
         "..KKKKCCCCKKKKY.",
         ".KKKKKCCCCKKKY..",
         "KKKKKKCRRCKKAKKK",
         "KKKKKKCRRCKKKKKK",
         "KKKKKKKKKKKKKKKK"},
        6, {5, 6, 9, 10, -1, -1}, 11, {6, 7, 8, 9}},
      {"AGENT HOLLIS",
        {
         "................",
         "....HHHHHHHH....",
         "...HHHHHHHHHH...",
         "...HHHHHHH.HHH..",
         "...HHSSSSSSSHH..",
         "...HSSSSSSSSSH..",
         "...SHHSSSSHHSS..",
         "...SWESSSSWESS..",
         "...SSSSDDSSSSS..",
         "...SSSSDDSSSSS..",
         "...SSSSSSSSSSS..",
         "....SSMMMMSSS...",
         ".....SSSSSSS....",
         "......SSSSS.....",
         "...KKKCCRCCKKK..",
         "..KKKKCCYCCKKKK.",
         ".KKKKKCRRCKKKKK.",
         ".KKKKKKCYCKKKKK.",
         ".KKKKKKCRCKKKKK.",
         ".KKKKKKKKKKKKKK."},
        7, {4, 5, 10, 11, -1, -1}, 11, {7, 8, -1, -1}},
      {"AGENT BRANDT",
        {
         "....RRRRRRRR....",
         "...RRRRRRRRRR...",
         "..RRRRRRRRRRRR..",
         "..RRRRSSSSRRRR..",
         "..RRRSSSSSSSRR..",
         "..RRSHHSSHHSRR..",
         "..RRSWESSWESRR..",
         "..RRSSSSSSSSRR..",
         "..RRSSSSDSSSRR..",
         "..RRSSSSSSSSRR..",
         "..RRSSSMMSSSRR..",
         "...RRSSSSSSRR...",
         "...RR.SSSS.RR...",
         "......SSSS......",
         "...KKKCCCCKKK...",
         "..KKKKCCCCKKKK..",
         ".KKKKKKCCKKKKKKY",
         ".KKKKKKKKKKKKAAY",
         ".KKKKKKKKKKKKAA.",
         ".KKKKKKKKKKKKKK."},
        6, {5, 6, 9, 10, -1, -1}, 10, {7, 8, -1, -1}},
      {"KEEPER ROOK",
        {
         "................",
         "....KKKKKKKK....",
         "...KKKKKKKKKK...",
         "..KKKKKKKKKKKK..",
         "..DDDDDDDDDDDD..",
         "...SSSSSSSSSS...",
         "...SHHSSSSHHS...",
         "...SFESSSSEFS...",
         "...SSSSDDSSSS...",
         "..ASSSSDDSSSSA..",
         "..AAASMMMMSAAAK.",
         "..AAAAAAAAAAAKKK",
         "..AAAAAAAAAAAA.Y",
         "...AAAAAAAAAA...",
         "....AAAAAAAA....",
         "..KKKKAAAAKKKK..",
         ".KKKKKKAAKKKKKK.",
         "KKCKKKKKKKKKKCKK",
         "KKKKKKKKKKKKKKKK",
         "KKCKKKKKKKKKKCKK"},
        7, {5, 10, -1, -1, -1, -1}, 10, {6, 7, 8, 9}},
      {"LT. HAILA",
        {
         "....HHHHHHHH....",
         "...HHHHHHHHHH...",
         "..HHHHHHHHHHHH..",
         "..HHHNNNNNNHHH..",
         "..HHNNNNNNNNHH..",
         "..HHNHHNNHHNHH..",
         "..HHNWENNWENHH..",
         "..HYNNNNNNNNYH..",
         "..HYNNNNDNNNNH..",
         "...HNNNNNNNNH...",
         "...HNNNRRNNNH...",
         "....NNNNNNNN....",
         ".....NNNNNN.....",
         "......NNNN......",
         "....KKKKKKKK....",
         "...RRRRRRRRRR...",
         "..RRRRRRRRRYRR..",
         ".RRRRRRRRRYYYRR.",
         ".RRRRRRRRRRRRRR.",
         ".RRRRRRRRRRRRRR."},
        6, {5, 6, 9, 10, -1, -1}, 10, {7, 8, -1, -1}},
      {"ENSIGN JINKLEY",
        {
         "....NNNNNNNN....",
         "...NNNNNNNNNN...",
         "..NNNNNNNNNNNN..",
         "..NNNNNNNNNNNN..",
         "..NNSSSSSSSSNN..",
         "..NGGGGSSGGGGN..",
         "..NGWEGSSGWEGN..",
         "..NGGGGDDGGGGN..",
         "..NNSSSSSSSSNN..",
         "..NNSBSSSSBSNN..",
         "..NNSSSMMSSSNN..",
         "..NNNSSSSSSNNN..",
         "...NN.SSSS.NN...",
         "......SSSS......",
         "....OOOOOOOO....",
         "...UUUOOOOUUU...",
         "..UUUUUUUUUUYU..",
         ".UUUUUUUUUUYYYU.",
         ".UUUUUUUUUUUUUU.",
         ".UUUUUUUUUUUUUU."},
        6, {4, 5, 10, 11, -1, -1}, 10, {7, 8, -1, -1}},
      {"DONNA WHEEL",
        {
         "...YYYYYYYYYY...",
         "..YYYYYYYYYYYY..",
         ".YYYYYYYYYYYYYY.",
         ".YYYSSSSSSSSYYY.",
         ".YYSSSSSSSSSSYY.",
         ".YYSHHSSSSHHSYY.",
         ".YYSWESSSSWESYY.",
         ".YYSSSSSSSSSSYY.",
         ".YYSSSSDDSSSSYY.",
         ".YYSBSSSSSSBSYY.",
         "..YSSMWWWWMSSY..",
         "..YYSSMMMMSSYY..",
         "...YY.SSSS.YY...",
         "......SSSS......",
         "....RYRRRRYR....",
         "...RRRRYRRRRRR..",
         "..RRYRRRRRRYRRR.",
         ".RRRRRRYRRRRRRR.",
         ".RRYRRRRRRRYRRR.",
         ".RRRRRRRRRRRRRR."},
        6, {4, 5, 10, 11, -1, -1}, 11, {7, 8, -1, -1}},
      {"JUNE O'NEIL",
        {
         "....RRRRRRRR....",
         "...RRRRRRRRRR...",
         "..RRRRRRRRRRRR..",
         "..RRRRRRRRRRRR..",
         "..RRSSSSSSSSRR..",
         "..RRSHHSSHHSRR..",
         "..RRSWESSWESRR..",
         "..RRSSSSSSSSRR..",
         "..RRSSSSDSSSRR..",
         "..RRSSSSSSSSRR..",
         "..RRRSSMMSSRRR..",
         "...RRSSSSSSRR...",
         "...RR.SSSS.RR.K.",
         "......SSSS...KK.",
         "....YYYYYYYYKY..",
         "...YYYYYYYYKYY..",
         "..YYYYYYYYYKYYY.",
         ".YYYYYYKKYYYYYY.",
         ".YYYYYYKKYYYYYY.",
         ".YYYYYYYYYYYYYY."},
        6, {5, 6, 9, 10, -1, -1}, 10, {7, 8, -1, -1}},
      {"WALLIS",
        {
         "................",
         ".....SSSSSS.....",
         "...SSSSSSSSSS...",
         "..SSSSSSSSSSSS..",
         ".NSSSSSSSSSSSSN.",
         ".NSSSWESSWESSSN.",
         "..SSSSSSDDSSSS..",
         "..SSSSSSDDSSSS..",
         ".SSSSSSSSSSSSSS.",
         ".SSMMMMMMMMMMSS.",
         ".SSMAAAAAAAAMSS.",
         ".SSSMMMMMMMMSSS.",
         "..SSSSSSSSSSSS..",
         "....SSSSSSSS....",
         "...AAAAARRAAAA..",
         "..CCCCAARRAACCC.",
         ".CCCCCCARRACCCC.",
         "CCCCCCCARRACCCCC",
         "CCCCCCCCRRCCCCCC",
         "CCCCCCCCCCCCCCCC"},
        5, {5, 6, 9, 10, -1, -1}, 10, {6, 7, 8, 9}},
      {"GROMMET",
        {
         "................",
         "..NN........NN..",
         ".NNNN......NNNN.",
         ".NNNSSSSSSSSNNN.",
         ".NNSSSSSSSSSSNN.",
         "..NSHHHHHHHHSN..",
         "..SSWESSSSWESS..",
         "..SSSSSSSSSSSS..",
         "..SSSSSKKSSSSS..",
         "...SSSSKKSSSS...",
         "...SSSSSSSSSS...",
         "....SSSSSSSS....",
         ".....SSSSSS.....",
         "......SSSS......",
         "....SSSSSSSS....",
         "...SSSSSSSSSS...",
         "..SSSSSSSSSSSS..",
         "..SSSSSSSSSSSS..",
         "..SSSSSSSSSSSS..",
         "..SSSSSSSSSSSS.."},
        6, {4, 5, 10, 11, -1, -1}, -1, {-1, -1, -1, -1}},
      {"TURNIP TOP",
        {
         ".OO.OO.OO.OO.OO.",
         "OOOOOOOOOOOOOOOO",
         "OOOOOOOOOOOOOOOO",
         "OOOOSSSSSSSSOOOO",
         "OOOSSSSSSSSSSOOO",
         ".OOSHHSSSSHHSOO.",
         "..OSWESSSSWESO..",
         "...SSSSSSSSSS...",
         "...SSSSDDSSSSS..",
         "...SBSSSSSSBSS..",
         "...SMWWWWWWMSS..",
         "....SMMMMMMSS...",
         ".....SSSSSSS....",
         "......SSSSS.....",
         "...KKKKKKKKKK...",
         "..KKKKKYKKKKKK..",
         ".KKKKKYYYKKKKKK.",
         ".KKKKKKYKKKKKKK.",
         ".KKKKKKKKKKKKKK.",
         ".KKKKKKKKKKKKKK."},
        6, {4, 5, 10, 11, -1, -1}, 10, {6, 7, 8, 9}},
      {"CHEF BORK",
        {
         "....AAAAAAAA....",
         "...AAAAAAAAAA...",
         "...AAAAAAAAAA...",
         "...AAAAAAAAAA...",
         "....AAAAAAAA....",
         "....DDDDDDDD....",
         "...SSSSSSSSSS...",
         "...HHHHSSHHHH...",
         "...HHHHSSHHHH...",
         "...SSSSDDSSSS...",
         "...SSSDDDDSSS...",
         "..HHHHHHHHHHHH..",
         "..HHHHHHHHHHHH..",
         "...SSSSSSSSSS...",
         "....SSSSSSSS....",
         "...AAAARRAAAA...",
         "..AAAAARRAAAAA..",
         ".AAAAAAAAAAAAAA.",
         ".AAAKAAAAAAKAAA.",
         ".AAAAAAAAAAAAAA."},
        -1, {-1, -1, -1, -1, -1, -1}, 12, {6, 7, 8, 9}},
      {"OPTIMUS PRIMETIME",
        {
         "..U..........U..",
         "..UU...UU...UU..",
         "..UUUUUUUUUUUU..",
         ".UUUUUUUUUUUUUU.",
         ".UUAAAAAAAAAAUU.",
         ".UUAYYAAAAYYAUU.",
         ".UUAYYAAAAYYAUU.",
         ".UUAAAAAAAAAAUU.",
         ".UUAAAAKKAAAAUU.",
         ".UUAKAKAAKAKAUU.",
         ".UUAKAKAAKAKAUU.",
         ".UUAKAKAAKAKAUU.",
         "..UUAAAAAAAAUU..",
         "...UUUUUUUUUU...",
         "....RRRRRRRR....",
         "..RRRRRRRRRRRR..",
         ".RRAAARRRRAAARR.",
         ".RRAAARRRRAAARR.",
         ".RRRRRRRRRRRRRR.",
         ".RRRRRRRRRRRRRR."},
        5, {4, 5, 10, 11, -1, -1}, 9, {7, 8, -1, -1}},
      {"DEFT FUNK (SILVER)",
        {
         ".....AAAAAA.....",
         "...AAAAAAAAAA...",
         "..AAAAAAAAAAAA..",
         ".AAAAAAAAAAAAAA.",
         ".AAKKKKKKKKKKAA.",
         ".AKKKKKKKKKKKKA.",
         ".AKKYKYKYKYKKKA.",
         ".AKKKKKKKKKKKKA.",
         ".AAKKKKKKKKKKAA.",
         ".AAAAAAAAAAAAAA.",
         "..AAAAAAAAAAAA..",
         "...AAAAAAAAAA...",
         ".....AAAAAA.....",
         "......AAAA......",
         "....KKKKKKKK....",
         "..KKKKKKKKKKKK..",
         ".KKKKKKAAKKKKKK.",
         ".KKKKKKAAKKKKKK.",
         ".KKKKKKKKKKKKKK.",
         ".KKKKKKKKKKKKKK."},
        -1, {-1, -1, -1, -1, -1, -1}, 6, {4, 6, 8, 10}},
      {"DEFT FUNK (GOLD)",
        {
         ".....YYYYYY.....",
         "...YYYYYYYYYY...",
         "..YYYYYYYYYYYY..",
         ".YYYYYYYYYYYYYY.",
         ".YYKKKKKKKKKKYY.",
         ".YYKKKKKKKKKKYY.",
         ".YYKRKRKRKRKKYY.",
         ".YYKKKKKKKKKKYY.",
         ".YYKKKKKKKKKKYY.",
         ".YYYYYYYYYYYYYY.",
         "..YYYYYYYYYYYY..",
         "...YYYYYYYYYY...",
         ".....YYYYYY.....",
         "......YYYY......",
         "....KKKKKKKK....",
         "..KKKKKKKKKKKK..",
         ".KKKKKKYYKKKKKK.",
         ".KKKKKKYYKKKKKK.",
         ".KKKKKKKKKKKKKK.",
         ".KKKKKKKKKKKKKK."},
        -1, {-1, -1, -1, -1, -1, -1}, 6, {4, 6, 8, 10}},
      // The three plain lessons' guests (James, 2026-11-13: "surprise me"):
      // Caroline Polkadot of STAIRLIFT (the synth-pop duo Chairlift): a black
      // bob, red lips, the polka-dot dress. The datamosh lesson's guest.
      {"CAROLINE POLKADOT",
        {
         "................",
         "....HHHHHHHH....",
         "...HHHHHHHHHH...",
         "..HHHHHHHHHHHH..",
         "..HHHHHHHHHHHH..",
         "..HHSSSSSSSSHH..",
         "..HHSWESSWESHH..",
         "..HHSSSSSSSSHH..",
         "..HHSBSSSSBSHH..",
         "..HHSSSRRSSSHH..",
         "..HHHSSSSSSHHH..",
         "..HHH.SSSS.HHH..",
         "......SSSS......",
         "...BABBBABBBAB..",
         "..BBBABBBABBBAB.",
         ".BABBBABBBABBBA.",
         ".BBBABBBABBBABB.",
         ".BABBBABBBABBBA.",
         ".BBBABBBABBBABB.",
         ".BBBBBBBBBBBBBB."},
        6, {5, 6, 9, 10, -1, -1}, 9, {6, 7, 8, 9}},
      // Polly Carton (Dolly Parton) on the road, Edda Mod (Edna Mode) on
      // presets, and Major Tomasina (Major Tom) out of the building.
      {"POLLY CARTON",
        {
         "..YYYYYYYYYYYY..",
         ".YYYYYYYYYYYYYY.",
         "YYYYYYYYYYYYYYYY",
         "YYYYYYYYYYYYYYYY",
         "YYYYSSSSSSSSYYYY",
         "YYYSHHSSSSHHSYYY",
         "YYYSWESSSSWESYYY",
         "YYYSSSSSSSSSSYYY",
         "YYYSSSSDDSSSSYYY",
         "YYYSBSSSSSSBSYYY",
         ".YYSSRRRRRRSSYY.",
         ".YYYSSSSSSSSYYY.",
         "..YYY.SSSS.YYY..",
         "......SSSS......",
         "...BBBBAABBBB...",
         "..BBABBBBBBABB..",
         ".BBBBBBABBBBBBB.",
         ".BABBBBBBBBBABB.",
         ".BBBBBABBBBBBBB.",
         ".BBBBBBBBBBBBBB."},
        6, {4, 5, 10, 11, -1, -1}, 10, {6, 7, 8, 9}},
      {"EDDA MOD",
        {
         "................",
         "...KKKKKKKKKK...",
         "..KKKKKKKKKKKK..",
         ".KKKKKKKKKKKKKK.",
         ".KKKSSSSSSSSKKK.",
         ".KKSSSSSSSSSSKK.",
         ".KGGGGGSSGGGGGK.",
         ".KGWEWGSSGWEWGK.",
         ".KGWWWGSSGWWWGK.",
         ".KKGGGSDDSGGGKK.",
         "..KSSSSSSSSSSK..",
         "..KSSSMMMMSSSK..",
         "...SSSSSSSSSS...",
         ".....SSSSSS.....",
         "......SSSS......",
         "....KKKAAKKK....",
         "..KKKKKAAKKKKK..",
         ".KKKKKKAAKKKKKK.",
         ".KKKKKKKKKKKKKK.",
         ".KKKKKKKKKKKKKK."},
        7, {4, 11, -1, -1, -1, -1}, 11, {6, 7, 8, 9}},
      {"MAJOR TOMASINA",
        {
         "....AAAAAAAA....",
         "..AAAAAAAAAAAA..",
         ".AAAKKKKKKKKAAA.",
         ".AAKNNNNNNNNKAA.",
         "AAKNNSSSSSSNNKAA",
         "AAKNSSSSSSSSNKAA",
         "AAKSHHSSSSHHSKAA",
         "AAKSWESSSSWESKAA",
         "AAKSSSSSSSSSSKAA",
         "AAKSSSSDDSSSSKAA",
         "AAKSSSMMMMSSSKAA",
         ".AAKSSSSSSSSKAA.",
         ".AAAKKKKKKKKAAA.",
         "..AAAAAAAAAAAA..",
         "....AAAAAAAA....",
         "..UUUUUUUUUUUU..",
         ".UUUURUUUUUUUUU.",
         ".UUUUUUUUAAUUUU.",
         ".UUUUUUUUUUUUUU.",
         ".UUUUUUUUUUUUUU."},
        7, {4, 5, 10, 11, -1, -1}, 10, {6, 7, 8, 9}},
      {"CARMINE SANDIAGO",
        {
         "................",
         "...RRRRRRRRRR...",
         "...RRRRRRRRRR...",
         "..RKKKKKKKKKKR..",
         "RRRRRRRRRRRRRRRR",
         "...HHSSSSSSHH...",
         "..HHSSSSSSSSHH..",
         "..HSWESSSSWESH..",
         "..HSSSSSSSSSSH..",
         "..HSSSSDDSSSSH..",
         "..HHSSSSSSSSHH..",
         "..HHSSRRRRSSHH..",
         "..HHHSSSSSSHHH..",
         "...HHHSSSSHHH...",
         "....RRSSSSRR....",
         "...RRRRSSRRRR...",
         "..RRRRRRRRRRRR..",
         ".RRRRRRRRRRRRRR.",
         ".RRRRKRRRRKRRRR.",
         ".RRRRRRRRRRRRRR."},
        7, {4, 5, 10, 11, -1, -1}, 11, {6, 7, 8, 9}},
      {"HANNA MONTANYA",
        {
         "...YYYYYYYYYY...",
         "..YYYYYYYYYYYY..",
         ".YYYYYYYYYYYYYY.",
         ".YYYYYYYYYSSYYY.",
         "YYYYYSSSSSSSSYYY",
         "YYYSSSSSSSSSSSYY",
         "YYSSHHSSSSHHSSYY",
         "YYSSWESSSSWESSYY",
         "YYSSSSSSSSSSSSYY",
         "YYSSSSSDDSSSSSYY",
         "YYSSSSSSSSSSSSYY",
         "YYSSSSBBBBSSSSYY",
         "YYYSSSSSSSSSSYYY",
         "YYYYSSSSSSSSYYYY",
         "YYYYYYSSSSYYYYYY",
         "YYYUUUSSSSUUUYYY",
         "YYUUUUUYYUUUUUYY",
         ".UUUUUUYYUUUUUU.",
         ".UUUUUUUUUUUUUU.",
         ".UUUUUUUUUUUUUU."},
        7, {4, 5, 10, 11, -1, -1}, 11, {6, 7, 8, 9}},
      {"MAX HEADSPACE",
        {
         "................",
         "...YYYYYYYYYY...",
         "..YYYYYYYYYYYY..",
         "..YYYYYYYYYYYY..",
         "..YSSSSSSSSSSY..",
         "..SSSSSSSSSSSS..",
         "..SGGGGSSGGGGS..",
         "..SGGGGGGGGGGS..",
         "..SSSSSSSSSSSS..",
         "..SSSSSDDSSSSS..",
         "..SSSSSSSSSSSS..",
         "..SSMAAAAAAMSS..",
         "..SSSMMMMMMSSS..",
         "...SSSSSSSSSS...",
         "....SSSSSSSS....",
         "..KKKKCCCCKKKK..",
         ".KKKKKCCCCKKKKK.",
         "KKKKKKCRRCKKKKKK",
         "KKKKKKCRRCKKKKKK",
         "KKKKKKKKKKKKKKKK"},
        7, {4, 5, 10, 11, -1, -1}, 12, {6, 7, 8, 9}},
      {"MISS PIGGLES",
        {
         "...YYYYYYYYYY...",
         "..YYYYYYYYYYYY..",
         ".YYYYYYYYYYYYYY.",
         ".YYYBBBBBBBBYYY.",
         "YYBBBBBBBBBBBBYY",
         "YYBHHBBBBBBHHBYY",
         "YYBWEBBBBBBWEBYY",
         "YYBBBBBBBBBBBBYY",
         "YYBBBBDDDDBBBBYY",
         "YYBBBBDKKDBBBBYY",
         "YYBBBBDDDDBBBBYY",
         "YYBBBBBBBBBBBBYY",
         "YYBBBBRRRRBBBBYY",
         ".YYBBBBBBBBBBYY.",
         "..YYBBBBBBBBYY..",
         "...AAAAAAAAAA...",
         "..UUUUUUUUUUUU..",
         ".UUUUUUUUUUUUUU.",
         ".UUUUUUUUUUUUUU.",
         ".UUUUUUUUUUUUUU."},
        6, {3, 4, 11, 12, -1, -1}, 12, {6, 7, 8, 9}},
      {"THE COUNTESS",
        {
         "................",
         "...HHHHHHHHHH...",
         "..HHHHHHHHHHHH..",
         "..HHHHHSSHHHHH..",
         "..HHHSSSSSSHHH..",
         "..HHSSSSSSSSHH..",
         "..HSHHSSSSHHSH..",
         "..HSWESSSSWESH..",
         "..HSSSSDDSSSSH..",
         "..HSSSSSSSSSSH..",
         "..HSSSRRRRSSSH..",
         "..HSSSSSSSSSSH..",
         "...SSSSSSSSSS...",
         "....SSSSSSSS....",
         "RRK...SSSS...KRR",
         "RRKK..SSSS..KKRR",
         "RRKKKKCCCCKKKKRR",
         "RRKKKKCYYCKKKKRR",
         "RKKKKKKKKKKKKKKR",
         "KKKKKKKKKKKKKKKK"},
        7, {4, 5, 10, 11, -1, -1}, 10, {6, 7, 8, 9}},
    };
    if (!name) return nullptr;
    for (const GuestFace& face : kFaces) {
      if (std::strcmp(face.name, name) == 0) return &face;
    }
    return nullptr;
  }

  std::string guestLineSeen_;
  Uint64 guestTalkUntilMs_ = 0;
  Uint64 guestTalkFromMs_ = 0;      // the guest waits for the teacher to finish
  std::vector<DmgNote> guestPendingNotes_;   // the guest's line, held until the teacher stops
  Uint64 guestPendingAtMs_ = 0;

  // False when there is no face for that name (the card then draws none).
  // mouth: -1 opens and shuts it while speaking; 0 / 1 hold it shut / open
  // (Caroline's song gives its own shapes).
  bool drawGuestPortrait(const SDL_Rect& box, const char* name, bool speaking, int mouth = -1) {
    const GuestFace* face = guestFace(name);
    if (!face) return false;
    char rows[20][17];
    for (int r = 0; r < 20; ++r) std::memcpy(rows[r], face->rows[r], 17);
    const std::size_t seed = std::hash<std::string> {}(name);
    const bool blinking = (animationNow_ + seed % 3100) % 4300 < 140;
    const bool mouthOpen = mouth >= 0 ? mouth == 1 : speaking && ((animationNow_ / 110) % 2) == 0;
    if (blinking && face->eyeRow >= 0 && face->eyeRow < 20) {
      for (int c : face->eyeCols) {
        if (c >= 0 && c < 16 && rows[face->eyeRow][c] != '.') rows[face->eyeRow][c] = 'F';
      }
    }
    if (mouthOpen && face->mouthRow >= 0 && face->mouthRow < 20) {
      for (int c : face->mouthCols) {
        if (c >= 0 && c < 16) rows[face->mouthRow][c] = 'D';
      }
    }
    Primitives::fillRect(controlRenderer_, box, speaking ? pal.mid : pal.dark);
    const int cell = std::max(1, std::min(box.w / 16, box.h / 20));
    const int ox = box.x + (box.w - cell * 16) / 2;
    const int bob = speaking ? static_cast<int>((animationNow_ / 260) % 2) : 0;
    const int oy = box.y + (box.h - cell * 20) / 2 - bob;
    for (int r = 0; r < 20; ++r) {
      for (int c = 0; c < 16; ++c) {
        SDL_Color color;
        switch (rows[r][c]) {
          case 'H': case 'G': case 'M': case 'E': case 'K': color = pal.deep; break;
          case 'S': case 'W': case 'C': color = pal.light; break;
          case 'D': case 'F': color = pal.dark; break;
          case 'R': color = SDL_Color {200, 36, 60, 255}; break;
          case 'Y': color = SDL_Color {255, 220, 0, 255}; break;
          case 'B': color = SDL_Color {255, 143, 168, 255}; break;
          case 'A': color = SDL_Color {232, 232, 220, 255}; break;
          case 'N': color = SDL_Color {150, 98, 66, 255}; break;    // Haila's skin, Jinkley's hair
          case 'O': color = SDL_Color {236, 128, 32, 255}; break;   // Jinkley's turtleneck
          case 'U': color = SDL_Color {50, 100, 210, 255}; break;   // Jinkley's science tunic
          default: continue;
        }
        Primitives::fillRect(controlRenderer_, SDL_Rect {ox + c * cell, oy + r * cell, cell, cell}, color);
      }
    }
    return true;
  }

  // ── The lessons ──────────────────────────────────────────────────────────

  const std::vector<LessonDef>& lessonDefs() {
    if (lessons_.empty()) buildLessons();
    return lessons_;
  }
  const LessonDef* lessonDef(int index) const {
    auto& self = const_cast<App&>(*this);
    const auto& defs = self.lessonDefs();
    return index >= 0 && index < static_cast<int>(defs.size()) ? &defs[static_cast<std::size_t>(index)] : nullptr;
  }
  int lessonIndex(const std::string& id) {
    const auto& defs = lessonDefs();
    for (int i = 0; i < static_cast<int>(defs.size()); ++i) {
      if (id == defs[static_cast<std::size_t>(i)].id) return i;
    }
    return -1;
  }

  int lessonStepCount(int index) const {
    const LessonDef* def = lessonDef(index);
    return def ? std::max(1, static_cast<int>(def->steps.size())) : 1;
  }

  TutorialLine lessonLine(int index, int step) const {
    const LessonDef* def = lessonDef(index);
    if (!def || def->steps.empty()) return TutorialLine {"", nullptr, "", ""};
    const LessonStep& s = def->steps[static_cast<std::size_t>(std::clamp(step, 0, static_cast<int>(def->steps.size()) - 1))];
    const char* guest = s.guest;
    if (s.react) {
      if (const char* said = s.react()) guest = said;
    }
    return TutorialLine {s.title, s.key, s.pixel, s.video, s.guestName, guest};
  }

  const LessonStep* currentLessonStep() const {
    const LessonDef* def = lessonDef(tutorial_.lesson - 1);
    if (!def || tutorial_.step < 0 || tutorial_.step >= static_cast<int>(def->steps.size())) return nullptr;
    return &def->steps[static_cast<std::size_t>(tutorial_.step)];
  }

  void buildLessons() {
    lessons_.clear();
    auto none = std::function<bool()> {};
    auto noTarget = [] { return SDL_Rect {}; };

    // ── Dr. Pixel: Taking it on the road (a plain lesson) ─────────────────
    // CHECK only appears when a show has a problem, so this one starts with
    // one: a video left on another computer.
    {
      LessonDef l;
      l.id = "road";
      l.videoTrack = false;
      l.title = "Taking it on the road";
      l.about = "CHECK a show before it travels, fix what it finds, and bundle it with its media.";
      l.show = "The tour bus, with Polly Carton";
      l.setup = [this] {
        lessonAddCodeCue("Opener (the bus at dawn)", lessonPictureExpr("bus"));
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        jumpSelectedCue();
        Deck& deck = focusedDeckMutable();
        Cue lost;
        lost.kind = CueKind::Video;
        lost.name = "Intro video (left on the office PC)";
        lost.path = (Paths::stateDir() / "lesson-road" / "intro-video-on-another-computer.mp4").string();
        lost.formatName = "mp4";
        applyDeckDefaultsToCue(lost, deck);
        deck.cues.push_back(lost);
        scanProjectMediaPresence();
        markProjectDirty();
      };
      auto isLost = [](const Cue& c) { return c.name == "Intro video (left on the office PC)"; };
      l.steps = {
        {"ON THE ROAD", nullptr,
         "Polly Carton's tour bus leaves at six, skapi, and this show goes with it. Press START.",
         "A show that travels needs three things first: a check, a fix and a bundle.",
         "POLLY CARTON", "Honey, I've played four thousand towns. Not one of them had my laptop.", std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
        {"CHECK", nullptr,
         "See CHECK in the top bar? It only appears when something is wrong. Press it.",
         "It lists what the show would trip over: missing files, empty cues, outputs it cannot reach.",
         "POLLY CARTON", "Every show has a problem. Find yours before the audience does.",
         [this] { return showProblemListOpens_ > lessonCount_; },
         [this] { openShowProblemList(); },
         [this] { return fileCheckBtnRect_; },
         [this] {
           lessonCount_ = showProblemListOpens_;
           lastShowCheckMs_ = 0;   // CHECK appears now, not on the next rescan
         }},
        {"FIX IT", "DEL",
         "The intro video is on the office computer. Select it and delete it, or RELINK it if you have the file.",
         "Fix it here, with time and coffee. Not at the venue, with neither.",
         "POLLY CARTON", "Leave it behind, sugar. I left a whole wig in Tulsa and the show went on.",
         [this, isLost] {
           int d = -1;
           const int i = lessonFindCue(isLost, &d);
           return i < 0 || !project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].mediaMissing;
         },
         [this, isLost] {
           int d = -1;
           const int i = lessonFindCue(isLost, &d);
           if (i < 0) return;
           project_.focusedDeckIndex = d;
           selectCueInDeck(d, i, false, false);
           deleteSelected();
         },
         [this, isLost] {
           int d = -1;
           const int i = lessonFindCue(isLost, &d);
           return i < 0 ? SDL_Rect {} : lessonCueRowRect(d, i);
         }, nullptr},
        {"BUNDLE IT", nullptr,
         "Press BUNDLE and choose where: a USB stick, a shared folder. The show and all its media, in one folder.",
         "The copy finds its media beside it, wherever the folder goes.",
         "POLLY CARTON", "Pack it like a wig box. Everything inside, nothing loose.",
         [this] { return bundlesWritten_ > lessonCount_; },
         [this] {
           const fs::path dir = Paths::stateDir() / "lesson-road-bundle";
           std::error_code ec;
           fs::create_directories(dir, ec);
           exportProjectBundleTo(dir / "on-the-road.deckboy", true);
         },
         [this] { return fileBundleBtnRect_; },
         [this] { lessonCount_ = bundlesWritten_; }},
        {"SAFE TRAVELS", nullptr,
         "Checked, fixed, bundled. On the other computer, open the show in the bundle and everything is there.",
         "The show file is only text, so it travels light. The media is the luggage.",
         "POLLY CARTON", "Bus leaves at six. Show starts at eight. Hair takes until seven.", std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
      };
      lessons_.push_back(std::move(l));
    }

    // ── Prof. Video: Effects, oscillators and colour (the art school crit) ─
    // James picked this show, 2026-11-05: the critic hates every picture
    // until it has a ~ on it. The critic is Mr. Salty (Jerry Saltz).
    {
      LessonDef l;
      l.id = "effects";
      l.videoTrack = true;
      l.title = "Effects, oscillators and colour";
      l.about = "An effect, a ~ on its knob, and the colour picker.";
      l.show = "The art school crit, with Mr. Salty";
      l.setup = [this] {
        lessonAddCodeCue("Student work no. 4 (untitled)",
                         "sq = (1 - step(0.18, abs(x - 0.5)*1.78))*(1 - step(0.18, abs(y - 0.5)));"
                         "0.86 - sq*0.36, 0.80 - sq*0.30, 0.68 - sq*0.18");
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        jumpSelectedCue();
      };
      auto selected = [this]() -> Cue* { return selectedCueMutable(); };
      auto anyEffect = [this] {
        const Cue* cue = selectedCueMutable();
        if (!cue) return false;
        for (const auto& fx : cue->effects) {
          if (fx.kind != deckboy::effects::CueEffectKind::None) return true;
        }
        return false;
      };
      auto openEffects = [this] {
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        openInspectorSection(QuickAction::CueSectionEffectsToggle);
      };
      l.steps = {
        {"THE CRIT", nullptr,
         "An art school, skapi. One student, one picture, one critic who has seen it all. Press START.",
         "Effects change a picture; an oscillator keeps changing it. The critic only likes the second kind.",
         "MR. SALTY", "A grey square on beige. I have seen this at every graduate show since 1987.",
         std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
        {"AN EFFECT", nullptr,
         "In the inspector's EFFECTS section, + adds one. Edges is a good start: it draws the outlines.",
         "There are dozens, and most of them run on the graphics card, so you can stack them.",
         "MR. SALTY", "Take a risk! Bad art is fine. Boring art is a crime.",
         anyEffect,
         [this] { handleRemoteCommand("FX ADD edges 1"); },
         [this] { return lessonQuickRect(QuickAction::EffectAdd); }, openEffects},
        {"A ~ ON ITS KNOB", nullptr,
         "Every control with a ~ beside it can follow an oscillator. Press one. The knob starts to breathe.",
         "A low-frequency oscillator: slow, so the eye can follow it. A quarter of a hertz is a four-second breath.",
         "MR. SALTY", "Now it MOVES. Okay. Okay. I'm listening.",
         // ANY ~, as the card says: not only an effect's (cueHasAnyLfo).
         [selected] {
           const Cue* cue = selected();
           return cue && cueHasAnyLfo(*cue);
         },
         [this] {
           const Cue* cue = selectedCueMutable();
           if (!cue || cue->effects.empty()) handleRemoteCommand("FX ADD edges 1");
           handleRemoteCommand("FX LFO 1 A ON");
         },
         [this] { return lessonQuickRect(QuickAction::EffectLfoToggle); }, openEffects},
        {"A COLOUR OF ITS OWN", nullptr,
         "Effects that draw a colour, like Edges' line, have a colour chip. It opens the picker: a wheel, typed names, or a colour off the screen.",
         "Every colour has a name somewhere. Mine is 'oscilloscope green'. Nobody else uses it.",
         "MR. SALTY", "That colour is doing something. I don't know what. I love it.",
         [selected] {
           const Cue* cue = selected();
           if (!cue) return false;
           for (const auto& fx : cue->effects) {
             if (deckboy::effects::cueEffectColourSlot(fx.kind) >= 0 && fx.colour != 0xFFFFFFu) return true;
           }
           return false;
         },
         [this] {
           Cue* cue = selectedCueMutable();
           int at = -1;
           if (cue) {
             for (int i = 0; i < static_cast<int>(cue->effects.size()); ++i) {
               if (deckboy::effects::cueEffectColourSlot(cue->effects[static_cast<std::size_t>(i)].kind) >= 0) at = i;
             }
           }
           if (at < 0) {
             handleRemoteCommand("FX ADD edges 1");
             cue = selectedCueMutable();
             at = cue ? static_cast<int>(cue->effects.size()) - 1 : -1;
           }
           if (at >= 0) handleRemoteCommand("FX COLOUR " + std::to_string(at + 1) + " #ff3c8c");
         },
         [this] { return lessonQuickRect(QuickAction::EffectColourPick); }, openEffects},
        {"THE VERDICT", nullptr,
         "An effect, a ~ and a colour. The critic is crying. Good crying, I think.",
         "Stack a few more. Order matters: each effect works on the picture the one above it made.",
         "MR. SALTY", "It's still a square. But it's YOUR square. Post it.",
         std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
      };
      // Mr. Salty counts the stack.
      l.steps[4].react = [this]() -> const char* {
        const Cue* cue = selectedCuePtr();
        int n = 0;
        if (cue) {
          for (const auto& fx : cue->effects) n += fx.kind != deckboy::effects::CueEffectKind::None ? 1 : 0;
        }
        return n >= 3 ? "Three effects! It's a mess! It's ALIVE! Post it." : nullptr;
      };
      lessons_.push_back(std::move(l));
    }

    // ── Prof. Video: Datamosh (STAIRLIFT's music video) ──────────────────
    // James, 2026-11-14: "a how to data mosh lesson ... with guest ... parody
    // of chairlift ... the teachers should emphasize a good mosh starts with
    // a well made source clip". The clip ships in data/lessons (mosh_reel.mp4:
    // eleven hard cuts of NASA launches, balloons and drop tests and a roller
    // coaster ride, each on a bar of the theme; see data/lessons/CREDITS.md).
    {
      LessonDef l;
      l.id = "datamosh";
      l.practiceVersion = 2;   // the NASA reel
      l.videoTrack = true;
      l.title = "Datamosh";
      l.about = "Smear one shot into the next: the clip that moshes well, the effect, and the wait for it.";
      l.show = "STAIRLIFT's music video, with Caroline Polkadot";
      auto isReel = [](const Cue& c) {
        return c.kind == CueKind::Video && c.path.find("mosh_reel") != std::string::npos;
      };
      l.setup = [this, isReel] {
        importPaths({(Paths::dataDir() / "lessons" / "mosh_reel.mp4").string()});
        int d = -1;
        const int i = lessonFindCue(isReel, &d);
        if (i >= 0) {
          project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].name =
            "STAIRLIFT - 'Escalator' (music video)";
          selectCueInDeck(d, i, false, false);
        }
        markProjectDirty();
      };
      auto reel = [this, isReel]() -> Cue* {
        int d = -1;
        const int i = lessonFindCue(isReel, &d);
        return i < 0 ? nullptr : &project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)];
      };
      auto prepared = [reel] {
        const Cue* cue = reel();
        if (!cue || cue->moshPath.empty()) return false;
        std::error_code ec;
        return fs::exists(fs::u8path(cue->moshPath), ec);
      };
      // The reel on air is the MOSHED decode. Taken before its copy was ready,
      // it plays the clean file, and the step passed anyway once the copy
      // existed: the student never saw a mosh, and on a slow machine (CI's
      // Windows runner, 2026-11-14) the reel had ended before the copy was
      // ready, so the step never passed at all.
      auto moshing = [this, isReel] {
        for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
          const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
          if (deck.activeIndex < 0 || deck.activeIndex >= static_cast<int>(deck.cues.size())) continue;
          if (!isReel(deck.cues[static_cast<std::size_t>(deck.activeIndex)])) continue;
          const MediaEngine* engine = mediaEngineForDeck(d);
          return engine != nullptr && engine->decodingDatamosh();
        }
        return false;
      };
      auto openEffects = [this, isReel] {
        int d = -1;
        const int i = lessonFindCue(isReel, &d);
        if (i < 0) return;
        project_.focusedDeckIndex = d;
        selectCueInDeck(d, i, false, false);
        openInspectorSection(QuickAction::CueSectionEffectsToggle);
      };
      l.steps = {
        {"THE VIDEO", nullptr,
         "STAIRLIFT, skapi: a synth-pop duo with one music video, a budget of nine dollars and a dream. Press START.",
         "Datamosh breaks a video on purpose: one shot smears into the next, and the colours drag along the motion.",
         "CAROLINE POLKADOT", "We wanted it to look like a memory of a dream of a ride on an escalator.",
         std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
        {"THE SOURCE CLIP", nullptr,
         "A good mosh starts with a well-made source clip. Moshing a dull clip only makes a smudge.",
         "What it needs: hard CUTS, a bright busy picture before each cut, and big steady MOTION after it. This clip has eleven, one on each bar of the music.",
         "CAROLINE POLKADOT", "Rockets, balloons and a roller coaster. The rockets are public domain. The feelings are ours.",
         std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
        {"WATCH THE CUTS", "ENTER",
         "TAKE the music video and watch it once. Count the cuts. Each one lands on the beat: the rocket, the balloon, the coaster, the capsule, the jet.",
         "Every cut starts with a KEYFRAME: a whole picture. Every frame after it is only the changes. Datamosh throws the keyframe away.",
         "CAROLINE POLKADOT", "The rocket is the chorus. The balloon is the bridge. The coaster is the key change.",
         // WATCHED ONCE, TO THE END (James, 2026-11-16: the lesson "doesnt
         // have you look at the video before the moshing"). It passed the
         // moment the reel was live, so the effect came before anyone had
         // seen the clean cuts it smears.
         [this, isReel] {
           for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
             const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
             if (deck.activeIndex < 0 || deck.activeIndex >= static_cast<int>(deck.cues.size())) continue;
             if (!isReel(deck.cues[static_cast<std::size_t>(deck.activeIndex)])) continue;
             const MediaEngine* engine = mediaEngineForDeck(d);
             if (!engine || engine->state() == TransportState::Stopped || engine->duration() <= 1.0) return false;
             lessonReelSeenTo_ = std::max(lessonReelSeenTo_, engine->position());
             return lessonReelSeenTo_ >= engine->duration() - 0.5;
           }
           return false;
         },
         [this, isReel] { lessonTake(isReel); },
         [this, isReel] { return lessonTakeTarget(isReel); },
         [this] { lessonReelSeenTo_ = 0.0; }},
        {"THE EFFECT", nullptr,
         "In EFFECTS, + adds one: choose DATAMOSH.",
         "With no keyframe, the next shot's changes land on the LAST shot's picture. The rocket's fire smears into the balloon's sky.",
         "CAROLINE POLKADOT", "Yes. Break it. Break it like you mean it.",
         [reel] {
           const Cue* cue = reel();
           return cue && cue->datamoshEnabled;
         },
         [this, openEffects] {
           openEffects();
           handleRemoteCommand("FX ADD datamosh 1");
         },
         [this] { return lessonQuickRect(QuickAction::EffectAdd); }, openEffects},
        {"THE WAIT", nullptr,
         "Deckboy makes a moshable copy first: the same clip encoded without the extras that would repair the damage. A few seconds.",
         "This is the other half of a good source: a copy made FOR moshing. The Encoder tab shows it working.",
         "CAROLINE POLKADOT", "Like waiting for the tour bus. But the tour bus is a codec.",
         prepared, nullptr, [] { return SDL_Rect {}; }, nullptr},
        {"MOSH", "ENTER",
         "It is ready. TAKE it from the top and watch each cut smear into the next.",
         "The coaster rolls through the capsule, and the capsule splashes down on the coaster.",
         "CAROLINE POLKADOT", "THAT is the video. That is literally what it looked like in my head.",
         [this, isReel, prepared, moshing] {
           // SHOW ME pressed while the copy was still being made takes the
           // reel the moment it is ready, so the mosh is what plays.
           if (lessonTakeWhenReady_ && prepared()) {
             lessonTakeWhenReady_ = false;
             lessonTake(isReel);
           }
           if (!prepared() || !lessonCueLive(isReel) || !moshing()) {
             lessonHeldSinceMs_ = 0;
             return false;
           }
           const Uint64 now = SDL_GetTicks();
           if (lessonHeldSinceMs_ == 0) lessonHeldSinceMs_ = now;
           return now - lessonHeldSinceMs_ >= 3000;
         },
         [this, isReel, prepared] {
           if (prepared()) {
             lessonTake(isReel);
           } else {
             lessonTakeWhenReady_ = true;
           }
         },
         [this, isReel] { return lessonTakeTarget(isReel); },
         [this] {
           lessonHeldSinceMs_ = 0;
           lessonTakeWhenReady_ = false;
         }},
        {"YOUR OWN CLIPS", nullptr,
         "For your own: shoot or cut for it. Hard cuts, loud colour, then one big move: a pan, a zoom, someone running at the lens.",
         "Avoid slow fades and still talking heads: no motion means nothing to drag, and a fade is already a gentle mosh.",
         "CAROLINE POLKADOT", "Thank you, Deckboy. We are calling the album 'Keyframe Not Found'.",
         std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
      };
      // Caroline answers a mosh that is on but still preparing.
      l.steps[5].react = [this, reel, prepared]() -> const char* {
        const Cue* cue = reel();
        return cue && cue->datamoshEnabled && !prepared() ? "Still making the copy. Hum something. Anything." : nullptr;
      };
      lessons_.push_back(std::move(l));
    }

    // ── Prof. Video: Patterns, synths and Draw (the telestrator booth) ────
    {
      LessonDef l;
      l.id = "draw";
      l.videoTrack = true;
      l.title = "Patterns, synths and Draw";
      l.about = "A test pattern, drawing on a replay, a still, and the video synth at halftime.";
      l.show = "The telestrator booth, with Coach Marv";
      // Marv's want: explain ONE play to the folks at home before the break.
      // His comedy is Madden's: the obvious, stated as insight; drawing until
      // the field disappears; food. The synth is the halftime show, where "no
      // camera" is the point, and the ink staying up over halftime is what
      // teaches that each playlist changes on its own.
      l.setup = [this] {
        lessonAddCodeCue("The replay", lessonPictureExpr("replay"));
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
      };
      auto isReplay = [](const Cue& c) { return c.name == "The replay"; };
      auto synthOnDeckOne = [this] {
        if (project_.decks.empty()) return false;
        for (const Cue& c : project_.decks[0].cues) {
          if (lessonIsSynth(c)) return true;
        }
        return false;
      };
      l.steps = {
        {"THE TELESTRATOR BOOTH", nullptr,
         "Coach Marv has two minutes of airtime, one replay and a pen, skapi. He will use all three. Press START.",
         "Tonight: a test pattern, drawing on the picture, and the video synth.",
         "COACH MARV", "Folks, I've watched this play forty times. It's still a play.", none, nullptr, noTarget, nullptr},
        {"CHECK THE MONITORS", nullptr,
         "PATTERN adds Pocket Test. If its circles are not round, a screen is stretched. Find out now, not on air.",
         "Its bars and steps are checked against real meters, so a wrong screen looks wrong at once.",
         "COACH MARV", "That's a test pattern. You test with it. That's why they call it that.",
         [this] { return lessonCountCues(lessonIsTestPattern) > 0; },
         [this] { addKawaiiPatternCue(); },
         [this] { return tutorialButtonRect("PATTERN"); }, nullptr},
        {"ROLL THE REPLAY", "ENTER",
         "Select The replay and TAKE it.",
         "A replay loops, so the pundit can talk over it for as long as he likes. He likes.",
         "COACH MARV", "Here's number 22. Number 22 has the ball. That's important, because the ball is how you score.",
         [this, isReplay] { return lessonCueLive(isReplay); },
         [this, isReplay] { lessonTake(isReplay); },
         [this, isReplay] { return lessonTakeTarget(isReplay); }, nullptr},
        {"A SECOND PLAYLIST", nullptr,
         "The pen goes over the replay, on its own layer. Press the + at the end of the playlist tabs.",
         "A second playlist is a layer over the first.",
         "COACH MARV", "Over it. Not under it. Under it, you can't see it. That's football.",
         [this] { return project_.decks.size() >= 2; },
         [this] {
           if (project_.decks.size() < 2) addDeck();
           setFocusedDeckIndex(1);
         },
         [this] { return deckAddTabRect_; }, nullptr},
        lessonSelectSecondDeckStep(
          "Now click its tab, Deck 2. A new playlist is not the selected one until you click it.",
          "The lit tab is where SOURCE puts things. Skip this and the ink lands under the replay.",
          "COACH MARV", "See that tab? Click it. Fundamentals."),
        {"A DRAW CUE", nullptr,
         "In playlist 2: SOURCE, then Draw.",
         "A Draw cue is clear wherever there is no ink, so the replay shows through.",
         "COACH MARV", "Give me the pen. I've waited all season for the pen.",
         [this] { return lessonCueInDeckFrom(lessonIsDraw, 1); },
         [this] {
           if (project_.decks.size() < 2) addDeck();
           setFocusedDeckIndex(1);
           addGeneratorCue("draw");
         },
         [this] { return lessonOnSecondDeck(tutorialButtonRect("SOURCE")); }, nullptr},
        {"TAKE THE INK", "ENTER",
         "Select the Draw cue and TAKE it. Two playlists, two layers, one picture.",
         "Both are live now: the replay underneath, the ink on top.",
         "COACH MARV", "We're on the air. Nobody touches the pen but me.",
         [this] { return lessonCueLive(lessonIsDraw); },
         [this] { lessonTake(lessonIsDraw); },
         [this] { return lessonTakeTarget(lessonIsDraw); }, nullptr},
        {"CIRCLE HIM", nullptr,
         "Press DRAW in the inspector, then circle number 22 on the programme monitor. He is the yellow one.",
         "A pen's pressure makes the line thicker. A mouse presses at one strength.",
         "COACH MARV", "Circle him! The yellow one! There's only one yellow one. Circle that one.",
         [this] { return lessonDrawStrokes() > 0; },
         [this] {
           int d = -1;
           const int i = lessonFindCue(lessonIsDraw, &d);
           if (i < 0) return;
           project_.focusedDeckIndex = d;
           selectCueInDeck(d, i, false, false);
           openDrawEditor(true);
           Cue& cue = project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)];
           deckboy::draw::Stroke stroke;
           stroke.rgba = 0xFFDC00FFu;
           stroke.size = 0.014f;
           for (int k = 0; k <= 48; ++k) {
             const double a = k / 48.0 * 6.283185307;
             stroke.points.push_back({static_cast<float>(0.5 + 0.08 * std::cos(a)),
                                      static_cast<float>(0.5 + 0.14 * std::sin(a)), 1.0f, k * 0.02f});
           }
           auto& frames = cue.drawing.frames;
           if (frames.empty()) frames.emplace_back();
           frames[static_cast<std::size_t>(std::clamp(cue.drawing.editFrame, 0, static_cast<int>(frames.size()) - 1))]
             .strokes.push_back(stroke);
           ++cue.drawing.revision;
           markProjectDirty();
         },
         [this] { return drawEditor_.open ? SDL_Rect {} : lessonQuickRect(QuickAction::DrawEditToggle); },
         [this] { openInspectorSection(QuickAction::CueSectionDrawToggle); }},
        {"SAVE A STILL", nullptr,
         "Draw as much as you like. Then SAVE STILL keeps the drawing as a picture with a clear background, in the playlist.",
         "For next week's show. He will want that circle again.",
         "COACH MARV", "Put that in the Hall of Fame. Next to the turducken.",
         [this] { return lessonCountCues([](const Cue& c) { return c.kind == CueKind::Image; }) > lessonCount_; },
         [this] {
           int d = -1;
           const int i = lessonFindCue(lessonIsDraw, &d);
           if (i < 0) return;
           project_.focusedDeckIndex = d;
           selectCueInDeck(d, i, false, false);
           handleDrawQuickAction(QuickAction::DrawSaveStill, -1);
         },
         [this] { return lessonQuickRect(QuickAction::DrawSaveStill); },
         [this] {
           lessonCount_ = lessonCountCues([](const Cue& c) { return c.kind == CueKind::Image; });
           openInspectorSection(QuickAction::CueSectionDrawToggle);
         }},
        {"HALFTIME", nullptr,
         "Halftime. Click the Deck 1 tab, then SOURCE, then Video Synth.",
         "My favourite source: oscillators, mirrors and feedback. A halftime show with no camera at all.",
         "COACH MARV", "Halftime! Somebody get me some lights. And a band. And a sandwich.",
         synthOnDeckOne,
         [this] {
           setFocusedDeckIndex(0);
           addVideoSynthCue();
         },
         [this] { return project_.focusedDeckIndex != 0 ? lessonDeckTabRect(0) : tutorialButtonRect("SOURCE"); },
         nullptr},
        {"TAKE HALFTIME", "ENTER",
         "Select the synth and TAKE it. Then look at the monitor: your ink is still up.",
         "Playlist 2 did not change, so its ink stays over whatever playlist 1 shows. Each playlist changes on its own.",
         "COACH MARV", "Leave the circle up. It's a good circle. It goes with everything.",
         [this] { return lessonCueLive(lessonIsSynth); },
         [this] { lessonTake(lessonIsSynth); },
         [this] { return lessonTakeTarget(lessonIsSynth); }, nullptr},
        {"THAT'S THE BOOTH", nullptr,
         "A test pattern, a replay, ink on a layer, a still, and halftime. That's the booth.",
         "Replay in the Draw section draws your lines back the way you drew them. He will love that.",
         "COACH MARV", "Same time next week. Bring a bigger pen.", none, nullptr, noTarget, nullptr},
      };
      // Skipped once the magic show has taught layers.
      l.steps[3].skip = [this] { return lessonLayersKnown(); };
      l.steps[4].skip = [this] { return lessonLayersKnown(); };
      // Marv judges the ink.
      l.steps[8].react = [this]() -> const char* {
        return lessonDrawStrokes() >= 4 ? "Now THAT is a busy play. I can't see the field. I love it." : nullptr;
      };
      lessons_.push_back(std::move(l));
    }

    // ── Prof. Video: Masks (The Signal Files) ─────────────────────────────
    {
      LessonDef l;
      l.id = "masks";
      l.videoTrack = true;
      l.title = "Masks";
      l.about = "A heart from the library, the pen, invert and feather.";
      l.show = "The Signal Files: redact the evidence";
      l.setup = [this] {
        lessonAddCodeCue("Saucer photo (CLASSIFIED)",
                         "sx = (x - 0.62)*1.78; sy = y - 0.4;"
                         "d = sqrt(sx*sx/0.04 + sy*sy/0.004);"
                         "dome = sqrt(sx*sx + (sy + 0.035)*(sy + 0.035));"
                         "s = 1 - smoothstep(0.7, 1.3, d); g = 1 - smoothstep(0.03, 0.09, dome);"
                         "lights = s*(0.5 + 0.5*sin(x*90 + t*4)); sky = 0.08 + y*0.25;"
                         "c = max(s*0.75, g*0.6);"
                         "sky*0.6 + c + lights*0.3, sky*0.8 + c*0.95, sky*1.3 + c*0.8");
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        jumpSelectedCue();
      };
      l.steps = {
        {"THE SIGNAL FILES", nullptr,
         "The Bureau of Unexplained Signals. Two agents, one photo, and it must not air. Press START.",
         "Masks cut a picture into shapes. Tonight we cut evidence.",
         "AGENT HOLLIS", "That's a craft, Brandt. Look at the lights. I want to believe.", none, nullptr, noTarget, nullptr},
        {"A MASK FROM THE LIBRARY", nullptr,
         "In the inspector's MASK section: mask, then 'new heart'. Any shape will do. The heart is funnier.",
         "The library has circles, stars, hearts. Each one is points you can move.",
         "AGENT BRANDT", "A heart, Hollis? The Bureau redacts with black bars.",
         [this] {
           const MaskModel* m = maskFocus();
           if (!m) return false;
           for (const auto& path : m->paths) {
             if (path.name == deckboy::masks::maskShapeLabel(deckboy::masks::MaskShape::Heart)) return true;
           }
           return !m->paths.empty();
         },
         [this] { newMaskOnTarget(deckboy::masks::MaskShape::Heart); },
         [this] { return lessonQuickRect(QuickAction::MaskPick); },
         [this] {
           selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
           openInspectorSection(QuickAction::CueSectionMaskToggle);
         }},
        {"THE PEN", "P",
         "Set the tool to pen, then click round the saucer on the monitor. Click the first point to close it.",
         "Click for corners, drag for curves. The way the Bezier brothers intended.",
         "AGENT HOLLIS", "Draw round it carefully. It might be watching.",
         [this] {
           const MaskModel* m = maskFocus();
           if (!m) return false;
           for (const auto& path : m->paths) {
             if (path.closed && path.name.rfind("pen", 0) == 0) return true;
           }
           return false;
         },
         [this] {
           MaskModel* m = maskFocus();
           if (!m) m = newMaskOnTarget(deckboy::masks::MaskShape::Heart);
           if (!m) return;
           pushUndoSnapshot();
           deckboy::masks::MaskPath path;
           path.name = "pen path";
           path.points = {{0.50f, 0.30f}, {0.75f, 0.30f}, {0.78f, 0.49f}, {0.48f, 0.49f}};
           m->paths.push_back(path);
           markProjectDirty();
         },
         [this] {
           return maskEditor_.tool == MaskTool::Pen && maskEditor_.open ? SDL_Rect {}
                                                                         : lessonQuickRect(QuickAction::MaskToolCycle);
         },
         [this] { openInspectorSection(QuickAction::CueSectionMaskToggle); }},
        {"INVERT", nullptr,
         "Invert keeps the outside and cuts the inside. The saucer goes. The sky stays.",
         "The same shape, the other way round. Very useful. Slightly spooky.",
         "AGENT BRANDT", "Hollis, there's a heart-shaped hole in the sky.",
         [this] {
           const MaskModel* m = maskFocus();
           return m && m->invert;
         },
         [this] {
           if (MaskModel* m = maskFocus()) {
             pushUndoSnapshot();
             m->invert = true;
             markProjectDirty();
           }
         },
         [this] { return lessonQuickRect(QuickAction::MaskInvertToggle); },
         [this] { openInspectorSection(QuickAction::CueSectionMaskToggle); }},
        {"FEATHER", nullptr,
         "Feather softens the edge, so nobody sees the cut. Press + on feather.",
         "A hard edge says 'someone was here'. A soft one says nothing at all.",
         "AGENT HOLLIS", "They'll never know.",
         [this] {
           const MaskModel* m = maskFocus();
           return m && m->feather > 0.004f;
         },
         [this] {
           if (MaskModel* m = maskFocus()) {
             pushUndoSnapshot();
             m->feather = 0.04f;
             markProjectDirty();
           }
         },
         [this] {
           const SDL_Rect inc = lessonQuickRect(QuickAction::NumericParamInc, static_cast<int>(NumericParam::MaskFeather));
           return inc.w > 0 ? inc : lessonQuickRect(QuickAction::EditNumericParam, static_cast<int>(NumericParam::MaskFeather));
         },
         [this] { openInspectorSection(QuickAction::CueSectionMaskToggle); }},
        {"CASE CLOSED", nullptr,
         "A library shape, the pen, invert and feather. The Bureau thanks you. The Bureau was never here.",
         "Masks also go on a layer, an output, or its matte: MASK ON chooses. And every control takes a ~.",
         "AGENT BRANDT", "The truth is in the waveform, Hollis. Next time, the scopes.", none, nullptr, noTarget, nullptr},
      };
      lessons_.push_back(std::move(l));
    }

    // ── Prof. Video: Warp, blend and slices (the haunted lighthouse) ──────
    {
      LessonDef l;
      l.id = "warp";
      l.videoTrack = true;
      l.title = "Warp, blend and slices";
      l.about = "A corner pin, two soft edges, then three slices in the Screens window.";
      l.show = "The haunted lighthouse, with Keeper Rook";
      l.setup = [this] {
        lessonAddCodeCue("The ghost",
                         "gx = (x - 0.5)*1.78; gy = y - 0.5 + 0.03*sin(t*1.3);"
                         "body = 1 - smoothstep(0.16, 0.24, sqrt(gx*gx + gy*gy*0.6));"
                         "e1 = 1 - smoothstep(0.015, 0.025, sqrt((gx - 0.06)*(gx - 0.06) + (gy + 0.06)*(gy + 0.06)));"
                         "e2 = 1 - smoothstep(0.015, 0.025, sqrt((gx + 0.06)*(gx + 0.06) + (gy + 0.06)*(gy + 0.06)));"
                         "glow = body*(0.8 + 0.2*sin(t*2)) - e1 - e2;"
                         "0.05 + glow*0.75, 0.08 + glow*0.9, 0.18 + glow*0.95");
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        jumpSelectedCue();
      };
      auto menuOr = [this](int action) {
        if (!settingsOpen_) return tutorialButtonRect("MENU");
        return lessonSettingRect(action);
      };
      l.steps = {
        {"THE HAUNTED LIGHTHOUSE", nullptr,
         "A lighthouse, a ghost, and a keeper who has been alone with the lamp far too long. Press START.",
         "Projection mapping: bending the picture to fit the building. Warp, blend, slices.",
         "KEEPER ROOK", "Ye'll be wanting the ghost on the windows. Mind the lamp. The lamp is MINE.", none, nullptr, noTarget, nullptr},
        {"THE OUTPUT'S GEOMETRY", nullptr,
         "MENU, then Video Outputs, then Geometry. Where an output's shape lives.",
         "Geometry: the projector-menu word for 'what shape is the picture'.",
         nullptr, nullptr,
         [this] { return settingsOpen_ && settingsTab_ == 3 && settingsVideoSubTab_ == 1; },
         [this] { debugOpenSettings(3, 1); },
         [this] { return settingsOpen_ ? SDL_Rect {} : tutorialButtonRect("MENU"); }, nullptr},
        {"PIN A CORNER", nullptr,
         "Press warp edit, then drag a corner on the programme monitor. The window is not square. Neither is the keeper.",
         "A corner pin moves the four corners. Perspective keeps the lines straight, like a real window.",
         "KEEPER ROOK", "LEFT! Ye call that a corner? I've seen straighter gulls.",
         [this] {
           const OutputTarget& o = focusedOutput();
           return o.warpEnabled && (o.warpTopLeftX != 0.0f || o.warpTopLeftY != 0.0f || o.warpTopRightX != 0.0f ||
                                    o.warpTopRightY != 0.0f || o.warpBottomRightX != 0.0f ||
                                    o.warpBottomRightY != 0.0f || o.warpBottomLeftX != 0.0f ||
                                    o.warpBottomLeftY != 0.0f);
         },
         [this] {
           OutputTarget& o = focusedOutputMutable();
           pushUndoSnapshot();
           o.warpEnabled = true;
           // The output's warp is in OUTPUT PIXELS (its raster does not
           // move); these were fractions, which drew a fraction of a pixel
           // of warp: nothing to see, and the step's check still passed.
           const auto [ow, oh] = outputRenderSizeForOutput(project_.focusedOutputIndex);
           const float w = static_cast<float>(ow), h = static_cast<float>(oh);
           o.warpTopLeftX = 0.06f * w;
           o.warpTopLeftY = 0.04f * h;
           o.warpTopRightX = -0.03f * w;
           o.warpBottomRightX = -0.06f * w;
           o.warpBottomRightY = -0.02f * h;
           markProjectDirty();
         },
         [this, menuOr] { return warpEditMode_ ? SDL_Rect {} : menuOr(kSettingsActionOutputWarpEdit); }, nullptr,
         kSettingsActionOutputWarpEdit},
        {"TWO SOFT EDGES", nullptr,
         "Back in Geometry: edge blend, + on the left and + on the right.",
         "Two projectors overlap, and each fades its edge so the overlap is not twice as bright. Watch the sides of the monitor go soft.",
         nullptr, nullptr,
         [this] { return focusedOutput().edgeBlendLeft > 0.0f && focusedOutput().edgeBlendRight > 0.0f; },
         [this] {
           OutputTarget& o = focusedOutputMutable();
           pushUndoSnapshot();
           o.edgeBlendLeft = std::max(o.edgeBlendLeft, 0.12f);
           o.edgeBlendRight = std::max(o.edgeBlendRight, 0.12f);
           markProjectDirty();
         },
         [this, menuOr] {
           return menuOr(focusedOutput().edgeBlendLeft <= 0.0f ? kSettingsActionOutputEdgeBlendLInc
                                                               : kSettingsActionOutputEdgeBlendRInc);
         }, nullptr, kSettingsActionOutputEdgeBlendLInc},
        {"THE SCREENS WINDOW", nullptr,
         "Geometry, SLICES, open. The Screens window is where slices are cut and placed.",
         "A slice is a piece of the picture, put anywhere on the output.",
         nullptr, nullptr,
         [this] { return screensOpen_; },
         [this] { setScreensVisible(true); },
         [this, menuOr] { return menuOr(kSettingsActionOpenScreens); }, nullptr, kSettingsActionOpenScreens},
        {"THREE SLICES", nullptr,
         "In the Screens window, + SLICE three times, and drag each crop to a third of the picture.",
         "Three windows, three slices: left, middle and right of one picture.",
         "KEEPER ROOK", "Three windows. The lamp gets the middle one. The lamp ALWAYS gets the middle one.",
         [this] { return focusedOutput().slices.size() >= 3; },
         [this] {
           const char* names[3] = {"left window", "middle window", "right window"};
           for (int i = static_cast<int>(focusedOutput().slices.size()); i < 3; ++i) {
             handleRemoteCommand(std::string("SLICE ADD ") + names[i]);
             const int n = static_cast<int>(focusedOutput().slices.size());
             char crop[96];
             std::snprintf(crop, sizeof crop, "SLICE %d CROP %d 0 33 100", n, i * 33);
             handleRemoteCommand(crop);
             std::snprintf(crop, sizeof crop, "SLICE %d PLACE %d 10 30 80", n, 2 + i * 33);
             handleRemoteCommand(crop);
           }
           setScreensVisible(true);
         },
         noTarget, nullptr},
        {"THE GHOST IS PLEASED", nullptr,
         "Warp, blend, slices. The keeper will finally sleep. The gulls will not.",
         "Slices have their own warp and mesh in the Screens window. And a ~ on the place and the turn.",
         "KEEPER ROOK", "Ye did alright, lad. Now get away from the lamp.", none, nullptr, noTarget, nullptr},
      };
      lessons_.push_back(std::move(l));
    }

    // ── Dr. Pixel: GO from anywhere (the game show, with Donna Wheel) ─────
    {
      LessonDef l;
      l.id = "go";
      l.videoTrack = false;
      l.title = "GO from anywhere";
      l.about = "Cue numbers, GOTO, a hotkey, and where Companion, MIDI and OSC come in.";
      l.show = "The game show, with Donna Wheel";
      // Donna (Vanna White) turned the letters for forty years; tonight the
      // host is missing and she has the microphone. Each contestant is the
      // stage with that one's podium lit.
      l.setup = [this] {
        const char* pics[3] = {"contestant1", "contestant2", "contestant3"};
        for (int i = 0; i < 3; ++i) {
          const std::string name = "Contestant " + std::to_string(i + 1);
          lessonAddCodeCue(name.c_str(), lessonPictureExpr(pics[i]));
        }
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
      };
      auto contestant = [](int n) {
        const std::string name = "Contestant " + std::to_string(n);
        return [name](const Cue& c) { return c.name == name; };
      };
      auto selectContestant = [this, contestant](int n, QuickAction section) {
        int d = -1;
        const int i = lessonFindCue(contestant(n), &d);
        if (i < 0) return;
        project_.focusedDeckIndex = d;
        selectCueInDeck(d, i, false, false);
        openInspectorSection(section);
      };
      l.steps = {
        {"THE GAME SHOW", nullptr,
         "A game show, skapi. Three contestants, one buzzer, and a host who is not here tonight. Press START.",
         "Cue numbers, hotkeys, and GO from other machines.",
         "DONNA WHEEL", "Forty years I turned the letters. Tonight they gave me the microphone. Nobody panic.", std::function<bool()> {}, nullptr,
         [] { return SDL_Rect {}; }, nullptr},
        {"A CUE NUMBER", nullptr,
         "Contestant 3 is selected. In the inspector's metadata, give it a cue number: 3.",
         "Theatre numbers its cues: Q3, Q3.5, Q12A. Deckboy reads them all.",
         "DONNA WHEEL", "Numbers! I know letters. Numbers are letters that went to college.",
         [this, contestant] {
           int d = -1;
           const int i = lessonFindCue(contestant(3), &d);
           return i >= 0 && !project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].cueNumber.empty();
         },
         [this, contestant] {
           int d = -1;
           const int i = lessonFindCue(contestant(3), &d);
           if (i < 0) return;
           project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].cueNumber = "3";
           markProjectDirty();
         },
         [this] { return lessonQuickRect(QuickAction::EditCueNumber); },
         [selectContestant] { selectContestant(3, QuickAction::CueSectionMetadataToggle); }},
        {"GO TO IT", "CTRL+G",
         "Ctrl+G, type the number, Enter. It goes live wherever the list happens to be standing.",
         "GOTO crosses a long list faster than scrolling. Much faster.",
         "DONNA WHEEL", "And the number is... three!",
         [this, contestant] { return lessonCueLive(contestant(3)); },
         [this, contestant] {
           int d = -1;
           const int i = lessonFindCue(contestant(3), &d);
           if (i < 0) return;
           const std::string number = project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].cueNumber;
           project_.focusedDeckIndex = d;
           handleRemoteCommand("GOTO " + (number.empty() ? std::string("3") : number));
         },
         [] { return SDL_Rect {}; },
         [this] { selectCueInDeck(project_.focusedDeckIndex, 0, false, false); }},
        {"A BUZZER", "F5",
         "Contestant 1 is selected. In TRIGGERS, press key, then F5. That key now fires this cue.",
         "F1 to F10, F12, or the number pad. Each one is a buzzer.",
         "DONNA WHEEL", "Every contestant gets a buzzer. I get the letters. It's fine. It's fine.",
         [this] { return lessonCountCues([](const Cue& c) { return !c.triggerHotkey.empty(); }) > 0; },
         [this, contestant] {
           int d = -1;
           const int i = lessonFindCue(contestant(1), &d);
           if (i < 0) return;
           project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].triggerHotkey = "F5";
           markProjectDirty();
         },
         [this] { return lessonQuickRect(QuickAction::TriggerLearnKey); },
         [selectContestant] { selectContestant(1, QuickAction::CueSectionTriggersToggle); }},
        {"BUZZ IN", nullptr,
         "Press the key. The cue fires, wherever the list is standing.",
         "No mouse, no list, no looking. Only the key.",
         "DONNA WHEEL", "Buzz! A winner! I've never said that. I've only pointed at it.",
         [this] { return lessonCueLive([](const Cue& c) { return !c.triggerHotkey.empty(); }); },
         [this] { lessonTake([](const Cue& c) { return !c.triggerHotkey.empty(); }); },
         [] { return SDL_Rect {}; }, nullptr},
        {"FROM ANYWHERE", nullptr,
         "Companion, a MIDI note, an OSC message: MENU, then Control, says where each one connects.",
         "A Stream Deck in the next room can press GO. So can a keyboard synth. I prefer the synth.",
         "DONNA WHEEL", "And for our viewers at home: yes, you can push the buttons too.",
         [this] { return settingsOpen_ && settingsTab_ == 6; },
         [this] { debugOpenSettings(6); },   // the Control tab
         [this] { return settingsOpen_ ? SDL_Rect {} : tutorialButtonRect("MENU"); }, nullptr},
        {"THAT'S OUR SHOW", nullptr,
         "Numbers, GOTO, a buzzer, and GO from anywhere. You could host a game show now.",
         "A cue can have a key, a MIDI note and an OSC address at once. Belt, braces and a second belt.",
         "DONNA WHEEL", "Goodnight, everybody! Tomorrow I go back to the letters. I'll miss you.", std::function<bool()> {}, nullptr,
         [] { return SDL_Rect {}; }, nullptr},
      };
      // Donna reads the number off the card.
      l.steps[2].react = [this, contestant]() -> const char* {
        int d = -1;
        const int i = lessonFindCue(contestant(3), &d);
        if (i < 0) return nullptr;
        const std::string& n = project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].cueNumber;
        return !n.empty() && n != "3" ? "And the number is... not three. I'll allow it. I turn anything." : nullptr;
      };
      lessons_.push_back(std::move(l));
    }

    // ── Dr. Pixel: Words on screen (the kaiju weather report) ─────────────
    {
      LessonDef l;
      l.id = "words";
      l.videoTrack = false;
      l.title = "Words on screen";
      l.about = "The SOURCE picker: a Lower Third with a name on it, then a title card with a key-green backdrop.";
      l.show = "The kaiju weather report, with June O'Neil";
      l.setup = [this] {
        lessonAddCodeCue("Weather map",
                         "land = step(0.55, sin(x*7.0 + 1.3)*0.5 + sin(y*5.0 + x*2.0)*0.5 + 0.5);"
                         "kx = 0.2 + fract(t*0.03)*0.7; ky = 0.55 + 0.03*sin(t*3.0);"
                         "k = 1 - smoothstep(0.05, 0.08, sqrt((x - kx)*(x - kx)*3.16 + (y - ky)*(y - ky)));"
                         "0.10 + land*0.25 - k*0.1, 0.25 + land*0.35 - k*0.2, 0.55 - land*0.3 - k*0.4");
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        jumpSelectedCue();
      };
      auto isLowerThird = [](const Cue& c) { return c.kind == CueKind::Text && c.lowerThird.on; };
      auto isTitle = [](const Cue& c) { return c.kind == CueKind::Text && !c.lowerThird.on; };
      l.steps = {
        {"THE KAIJU WEATHER", nullptr,
         "Channel 6 weather, skapi. A map, a presenter, and a very large lizard. Press START.",
         "Words on screen: Lower Thirds, text, and backdrops.",
         "JUNE O'NEIL", "I'm June O'Neil, and nothing about this forecast is normal.", std::function<bool()> {},
         nullptr, [] { return SDL_Rect {}; }, nullptr},
        {"A LAYER FOR WORDS", nullptr,
         "Words go on their own layer: press the + at the end of the playlist tabs.",
         "A second playlist is a layer over the map. The lizard stays underneath. For now.",
         "JUNE O'NEIL", "Words on top. Always on top.",
         [this] { return project_.decks.size() >= 2; },
         [this] {
           if (project_.decks.size() < 2) addDeck();
           setFocusedDeckIndex(1);
         },
         [this] { return deckAddTabRect_; }, nullptr},
        lessonSelectSecondDeckStep(
          "Click its tab, Deck 2. The lit tab is the playlist SOURCE adds to.",
          "Skip this and the words go under the map. With the lizard.",
          "JUNE O'NEIL", "Nine years of live weather. Always click the tab."),
        {"A LOWER THIRD", nullptr,
         "In the new playlist: SOURCE, then Lower Third.",
         "A name and a title, low on the screen, out of the lizard's way.",
         nullptr, nullptr,
         [this, isLowerThird] { return lessonCueInDeckFrom(isLowerThird, 1); },
         [this] {
           if (project_.decks.size() < 2) addDeck();
           setFocusedDeckIndex(1);
           addLowerThirdTextCue();
         },
         [this] { return lessonOnSecondDeck(tutorialButtonRect("SOURCE")); }, nullptr},
        {"HER NAME", nullptr,
         "In the inspector, title: type the presenter's name. The second line is her job.",
         "Spelling counts. The audience reads it at the speed of light.",
         "JUNE O'NEIL", "Spell it right. Last week it said 'Jane O'Meal'.",
         [this, isLowerThird] {
           int d = -1;
           const int i = lessonFindCue(isLowerThird, &d);
           return i >= 0 && project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].textBody !=
                                "Name Surname\nTitle or role";
         },
         [this, isLowerThird] {
           int d = -1;
           const int i = lessonFindCue(isLowerThird, &d);
           if (i < 0) return;
           project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].textBody =
             "June O'Neil\nChannel 6 Weather";
           markProjectDirty();
         },
         [this] { return lessonQuickRect(QuickAction::LowerThirdEditTitle); },
         [this, isLowerThird] {
           int d = -1;
           const int i = lessonFindCue(isLowerThird, &d);
           if (i < 0) return;
           project_.focusedDeckIndex = d;
           selectCueInDeck(d, i, false, false);
           openInspectorSection(QuickAction::CueSectionTextToggle);
         }},
        {"ON AIR", "ENTER",
         "TAKE the Lower Third. Her name slides in over the map.",
         "Two layers live: the weather, and the words on top of it.",
         "JUNE O'NEIL", "Thank you. Now, about that lizard...",
         [this, isLowerThird] { return lessonCueLive(isLowerThird); },
         [this, isLowerThird] { lessonTake(isLowerThird); },
         [this, isLowerThird] { return lessonTakeTarget(isLowerThird); }, nullptr},
        {"BREAKING NEWS", nullptr,
         "SOURCE, then Text: a title card. Then its backdrop chip: key green, for the vision mixer to key out.",
         "A backdrop fills behind the words. Key green or key blue, and the mixer does the rest.",
         "JUNE O'NEIL", "Breaking news: it's standing on the five-day forecast.",
         [this, isTitle] {
           int d = -1;
           const int i = lessonFindCue(isTitle, &d);
           if (i < 0) return false;
           const int bd = project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].backdrop;
           return bd != -1 && bd != kTimerBackdropTransparent;
         },
         [this, isTitle] {
           if (lessonCountCues(isTitle) == 0) addTextCue();
           int d = -1;
           const int i = lessonFindCue(isTitle, &d);
           if (i < 0) return;
           Cue& cue = project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)];
           cue.textBody = "BREAKING: KAIJU";
           cue.backdrop = 0x00b140;
           markProjectDirty();
         },
         [this, isTitle] {
           return lessonCountCues(isTitle) == 0 ? tutorialButtonRect("SOURCE") : lessonQuickRect(QuickAction::CueBackdropPreset);
         }, nullptr},
        {"BACK TO YOU", nullptr,
         "A Lower Third, a name, a title card, a backdrop. The lizard has left the studio.",
         "Lower Thirds can wait, slide and leave on their own. Their section has every setting.",
         "JUNE O'NEIL", "That's the weather. Back to you, guys. Run.", std::function<bool()> {}, nullptr,
         [] { return SDL_Rect {}; }, nullptr},
      };
      // Skipped once the magic show has taught layers.
      l.steps[1].skip = [this] { return lessonLayersKnown(); };
      l.steps[2].skip = [this] { return lessonLayersKnown(); };
      // June reads her own name.
      l.steps[5].react = [this, isLowerThird]() -> const char* {
        int d = -1;
        const int i = lessonFindCue(isLowerThird, &d);
        if (i < 0) return nullptr;
        const std::string& body = project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].textBody;
        return body.rfind("June", 0) == 0 ? nullptr
                                          : "That's not my name. It's a lovely name. Now, about that lizard...";
      };
      lessons_.push_back(std::move(l));
    }

    // ── Dr. Pixel: Keeping time (a grand day out, with Wallis and Grommet) ─
    {
      LessonDef l;
      l.id = "timers";
      l.videoTrack = false;
      l.title = "Keeping time";
      l.about = "A stage timer over a picture, held, a presenter view for the person on stage, and a launch.";
      l.show = "A grand day out, with Wallis and Grommet";
      // The rocket is on playlist 1 and the clock goes on playlist 2, over
      // it, with its backdrop cleared: a countdown that counts down TO
      // something. The launch is the payoff (James, 2026-11-13: the show put
      // nothing on screen at all).
      l.setup = [this] {
        lessonAddCodeCue("The rocket (on the pad)", lessonPictureExpr("rocket"));
        lessonAddCodeCue("The rocket (lift-off)", lessonPictureExpr("liftoff"));
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        jumpSelectedCue();
        addDeck();
        lessonLayerSecondDeck();
        setFocusedDeckIndex(1);
        lessonEvolveSeen_ = superDeckboyEvolveAt_;   // the show was built with two; not this lesson's joke
      };
      auto isTimer = [](const Cue& c) { return c.kind == CueKind::Timer; };
      auto isLiftOff = [](const Cue& c) { return c.name == "The rocket (lift-off)"; };
      // The live timer's own clock: it runs on START and holds on STOP, apart
      // from playback, so the steps read it rather than the transport.
      auto timerClock = [this, isTimer]() -> const TimerRuntime* {
        for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
          const Cue* cue = activeCuePtr(d);
          if (!cue || !isTimer(*cue)) continue;
          const auto it = timerRuntimes_.find(cue->id);
          return it == timerRuntimes_.end() ? nullptr : &it->second;
        }
        return nullptr;
      };
      // START or STOP, the way the student does it: the timer's own button.
      auto runTimer = [this, isTimer](bool run) {
        int d = -1;
        const int i = lessonFindCue(isTimer, &d);
        if (i < 0) return;
        project_.focusedDeckIndex = d;
        selectCueInDeck(d, i, false, false);
        if (timerRuntimeFor(project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)]).running != run) {
          timerToggleRun();
        }
      };
      l.steps = {
        {"A GRAND DAY OUT", nullptr,
         "A rocket built in a basement, skapi, an inventor who wants cheese, and a dog who does the real work. Press START.",
         "Stage timers: a countdown over a picture, a hold, and a view for the person on stage.",
         "WALLIS", "Cheese, Grommet! The moon's made of it. We'll need a countdown.", std::function<bool()> {},
         nullptr, [] { return SDL_Rect {}; }, nullptr},
        {"A COUNTDOWN", nullptr,
         "Playlist 2 is selected, over the rocket. SOURCE, then Stage Timer.",
         "Its colours change as it runs out: white, amber, red. Like a VU meter for time.",
         "GROMMET", "*checks his watch, then the rocket, then his watch*",
         [this, isTimer] { return lessonCountCues(isTimer) > 0; },
         [this] {
           if (project_.decks.size() >= 2) setFocusedDeckIndex(1);
           addTimerCue(10);
         },
         [this] { return project_.decks.size() >= 2 ? lessonOnSecondDeck(tutorialButtonRect("SOURCE"))
                                                     : tutorialButtonRect("SOURCE"); }, nullptr},
        // A timer runs on its own START and STOP, apart from playback (by
        // design: the clock is operated while its picture stays on air). The
        // lesson said TAKE starts it and Space holds it, so the clock never
        // ran and HOLD! passed on its own; James approved the new text
        // 2026-11-16 ("right pleas fix timer text").
        {"COUNT IT DOWN", "ENTER",
         "Select the timer and TAKE it, then press START in its section. I have cleared its backdrop, so the rocket shows behind the numbers.",
         "Past zero it keeps going and counts the overtime. Very honest. Slightly rude.",
         "WALLIS", "Ten... nine... ooh, I do love a countdown.",
         [this, isTimer, timerClock] {
           const TimerRuntime* clock = timerClock();
           return lessonCueLive(isTimer) && clock && clock->running;
         },
         [this, isTimer, runTimer] {
           if (!lessonCueLive(isTimer)) lessonTake(isTimer);
           runTimer(true);
         },
         [this, isTimer] {
           return lessonCueLive(isTimer) ? lessonQuickRectLast(QuickAction::TimerRunToggle) : lessonTakeTarget(isTimer);
         },
         // A clock over a picture needs no backdrop. The timer section has
         // the switch; the lesson flips it so the countdown sits on the rocket.
         [this, isTimer] {
           for (Deck& deck : project_.decks) {
             for (Cue& cue : deck.cues) {
               if (isTimer(cue)) cue.timer.colorBackground = kTimerBackdropTransparent;
             }
           }
           markProjectDirty();
         }},
        {"HOLD!", nullptr,
         "Something's loose! Press STOP. The clock says HELD.",
         "A hold keeps its place. START again, and it carries on from where it was.",
         "GROMMET", "*holds up a spanner*",
         [timerClock] {
           const TimerRuntime* clock = timerClock();
           return clock && !clock->running && clock->elapsedSeconds > 0.0;
         },
         [runTimer] { runTimer(false); },
         [this] { return lessonQuickRectLast(QuickAction::TimerRunToggle); }, nullptr},
        {"THE PILOT'S VIEW", nullptr,
         "MENU, Video Outputs: make an output's type PRESENTER. The person on stage gets the timer, the next cue and their notes.",
         "A presenter view is an output like any other. Point it at the confidence monitor.",
         "WALLIS", "So the pilot can see the time. The pilot is Grommet.",
         [this] {
           for (const OutputTarget& o : project_.outputs) {
             if (normalizeOutputType(o.outputType) == "presenter") return true;
           }
           return false;
         },
         [this] {
           if (project_.outputs.empty()) return;
           pushUndoSnapshot();
           focusedOutputMutable().outputType = "presenter";
           markProjectDirty();
         },
         [this] {
           if (!settingsOpen_) return tutorialButtonRect("MENU");
           return lessonSettingRect(kSettingsActionOutputTypeCycle);
         }, nullptr},
        {"LIFT-OFF", "ENTER",
         "Close MENU, click the Deck 1 tab, then select 'The rocket (lift-off)' and TAKE it.",
         "The clock is on playlist 2, so it stays up while the rocket changes underneath it.",
         "WALLIS", "We have lift-off, Grommet! ...Grommet? Who's flying it?",
         [this, isLiftOff] { return lessonCueLive(isLiftOff); },
         [this, isLiftOff] {
           settingsOpen_ = false;
           lessonTake(isLiftOff);
         },
         [this, isLiftOff] {
           if (settingsOpen_) return SDL_Rect {};
           return project_.focusedDeckIndex != 0 ? lessonDeckTabRect(0) : lessonTakeTarget(isLiftOff);
         }, nullptr},
        {"TO THE MOON", nullptr,
         "A countdown, a hold, a pilot's view and a launch. Bring crackers.",
         "Timers can also count up, or show the time of day. Their section has the lot.",
         "GROMMET", "*waves from the window*", std::function<bool()> {}, nullptr,
         [] { return SDL_Rect {}; }, nullptr},
      };
      lessons_.push_back(std::move(l));
    }

    // ── Dr. Pixel: Two playlists and TAKE ALL (the magic show) ────────────
    {
      LessonDef l;
      l.id = "layers";
      l.videoTrack = false;
      l.title = "Two playlists and TAKE ALL";
      l.about = "A second playlist as a layer, TAKE ALL so two things change on one beat, and a playlist's opacity.";
      l.show = "The magic show, with Turnip Top";
      // James, 2026-11-13: "is there any magic in the show?" There was not:
      // the trunk was a test card and the chicken was Fireside, full frame.
      // Now there are three tricks, and the first goes wrong on purpose --
      // two TAKEs leave the trunk open and empty for a moment -- so TAKE ALL
      // is seen fixing something rather than described.
      l.setup = [this] {
        lessonAddCodeCue("The trunk (closed)", lessonPictureExpr("trunk_closed"));
        lessonAddCodeCue("The trunk (open)", lessonPictureExpr("trunk_open"));
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        jumpSelectedCue();
      };
      auto isOpenTrunk = [](const Cue& c) { return c.name == "The trunk (open)"; };
      auto isClosedTrunk = [](const Cue& c) { return c.name == "The trunk (closed)"; };
      auto isChicken = [](const Cue& c) { return c.name == "The rubber chicken"; };
      // Playlist 1 shows the open trunk and playlist 2 the chicken.
      auto revealed = [this, isOpenTrunk, isChicken] {
        if (project_.decks.size() < 2) return false;
        const Deck& one = project_.decks[0];
        const Deck& two = project_.decks[1];
        return one.activeIndex >= 0 && one.activeIndex < static_cast<int>(one.cues.size()) &&
               isOpenTrunk(one.cues[static_cast<std::size_t>(one.activeIndex)]) &&
               two.activeIndex >= 0 && two.activeIndex < static_cast<int>(two.cues.size()) &&
               isChicken(two.cues[static_cast<std::size_t>(two.activeIndex)]);
      };
      auto chickenOpacity = [this] {
        return project_.decks.size() >= 2 ? project_.decks[1].playlistOpacity : 1.0f;
      };
      auto faderTarget = [this] {
        if (project_.decks.size() < 2 || deckOpacityFaderRects_.size() < 2) return SDL_Rect {};
        return deckOpacityFaderRects_[1];
      };
      l.steps = {
        {"THE MAGIC SHOW", nullptr,
         "A magic show, skapi. A trunk, a rubber chicken, and one beat where everything changes at once. Press START.",
         "Two playlists are two layers, and TAKE ALL changes both together. Tonight you will see why that matters.",
         "TURNIP TOP", "Every trick needs two things happening at once. And a rubber chicken.",
         std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
        {"A SECOND PLAYLIST", nullptr,
         "The chicken goes on its own layer. Press the + at the end of the playlist tabs.",
         "Playlist 2 sits on top of playlist 1. Like a transparency on an overhead projector.",
         "TURNIP TOP", "Nothing up my sleeve. Everything in my trunk.",
         [this] { return project_.decks.size() >= 2; },
         [this] { addDeck(); },
         [this] { return deckAddTabRect_; }, nullptr},
        lessonSelectSecondDeckStep(
          "Click its tab, Deck 2. A new playlist waits until you choose it.",
          "The lit tab is the playlist that gets the next cue. Its chip now says 'to Out 1': it is layered over playlist 1 on that output.",
          "TURNIP TOP", "Pick a deck. Any deck. ...Deck 2. Pick Deck 2."),
        {"TRICK ONE", nullptr,
         "Turnip Top has put the chicken in playlist 2. In playlist 1, TAKE 'The trunk (open)'. Then in playlist 2, TAKE the chicken.",
         "The chicken is clear all round, so it covers only itself. Watch the monitor between the two TAKEs.",
         "TURNIP TOP", "Is it a rubber chicken? It's always a rubber chicken.",
         // Held a moment, so the chicken is seen before the trick resets.
         [this, revealed] {
           if (!revealed()) {
             lessonHeldSinceMs_ = 0;
             return false;
           }
           const Uint64 now = SDL_GetTicks();
           if (lessonHeldSinceMs_ == 0) lessonHeldSinceMs_ = now;
           return now - lessonHeldSinceMs_ >= 1500;
         },
         [this, isOpenTrunk, isChicken] {
           lessonTake(isOpenTrunk);
           lessonTake(isChicken);
         },
         [this, isOpenTrunk, isChicken] {
           if (!lessonCueLive(isOpenTrunk)) {
             return project_.focusedDeckIndex != 0 ? lessonDeckTabRect(0) : lessonTakeTarget(isOpenTrunk);
           }
           return project_.focusedDeckIndex != 1 ? lessonDeckTabRect(1) : lessonTakeTarget(isChicken);
         },
         [this, isChicken] {
           if (project_.decks.size() < 2) addDeck();
           if (lessonCountCues(isChicken) == 0) {
             const int was = project_.focusedDeckIndex;
             project_.focusedDeckIndex = 1;
             lessonAddCodeCue("The rubber chicken", lessonPictureExpr("chicken"));
             project_.focusedDeckIndex = was;
           }
         }},
        {"TA-DA", "CTRL+ENTER",
         "Did you see it? For a moment the trunk was open and empty: two TAKEs are two moments. The trick is reset. Now select the open trunk in playlist 1 and the chicken in playlist 2, then TAKE ALL.",
         "TAKE ALL takes every playlist's selected cue on one beat. No gap, no empty trunk.",
         "TURNIP TOP", "The chicken was late. They saw an empty trunk. In magic we call that a trunk.",
         revealed,
         [this, isOpenTrunk, isChicken] {
           int d = -1;
           const int open = lessonFindCue(isOpenTrunk, &d);
           const int chicken = lessonFindCue(isChicken, &d);
           if (open < 0 || chicken < 0 || project_.decks.size() < 2) return;
           selectCueInDeck(0, open, false, false);
           selectCueInDeck(1, chicken, false, false);
           takeAllDecks(true);
         },
         [this, isOpenTrunk, isChicken] {
           int d = -1;
           const int open = lessonFindCue(isOpenTrunk, &d);
           if (open >= 0 && project_.decks[0].selectedIndex != open) return lessonCueRowRect(0, open);
           const int chicken = lessonFindCue(isChicken, &d);
           if (chicken >= 0 && project_.decks.size() >= 2 && project_.decks[1].selectedIndex != chicken) {
             return lessonCueRowRect(1, chicken);
           }
           return tutorialButtonRect("TAKE ALL");
         },
         // The reset: the trunk closed and the chicken off the air, so the
         // trick can be done again, properly.
         [this, isClosedTrunk] {
           const int was = project_.focusedDeckIndex;
           int d = -1;
           const int closed = lessonFindCue(isClosedTrunk, &d);
           if (closed >= 0) {
             project_.focusedDeckIndex = 0;
             selectCueInDeck(0, closed, false, false);
             jumpSelectedCue();
           }
           lessonClearDeck(1);
           project_.focusedDeckIndex = was;
         }},
        {"THE VANISH", nullptr,
         "Trick two. Drag playlist 2's opacity fader down to nothing. The chicken fades away.",
         "Every playlist has its own opacity. Down is a fade out, with no cue at all.",
         "TURNIP TOP", "Ta-daaa! ...Hold for applause. Hold. Now watch it go.",
         [chickenOpacity] { return chickenOpacity() <= 0.05f; },
         [this] { setDeckPlaylistOpacity(1, 0.0f, false); },
         faderTarget, nullptr},
        {"THE PRESTIGE", nullptr,
         "Trick three. Bring it back: playlist 2's opacity all the way up.",
         "A magician never reveals. A playlist never minds being revealed.",
         "TURNIP TOP", "Where did it go? Back in the trunk. Everything goes back in the trunk.",
         [chickenOpacity] { return chickenOpacity() >= 0.95f; },
         [this] { setDeckPlaylistOpacity(1, 1.0f, false); },
         faderTarget, nullptr},
        {"THAT'S MAGIC", nullptr,
         "An appearance done wrong, then right, a vanish and a return. Nazdrave.",
         "A playlist can also sit on any output. Two layers, a great many tricks.",
         "TURNIP TOP", "It's back! Thank you! I'm here all week! The chicken is here forever.",
         std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
      };
      lessons_.push_back(std::move(l));
    }

    // ── Dr. Pixel: When it goes wrong (the cooking show, Chef Bork) ───────
    {
      LessonDef l;
      l.id = "wrong";
      l.videoTrack = false;
      l.title = "When it goes wrong";
      l.about = "BLACK against PANIC, and getting a show back.";
      l.show = "The cooking show, with Chef Bork";
      l.setup = [this] {
        lessonAddCodeCue("The kitchen (on fire)", lessonPictureExpr("kitchen_fire"));
        lessonAddCodeCue("A lovely souffle", lessonPictureExpr("souffle"));
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        jumpSelectedCue();
      };
      auto isSouffle = [](const Cue& c) { return c.name == "A lovely souffle"; };
      l.steps = {
        {"THE COOKING SHOW", nullptr,
         "A cooking show, skapi. Live. The kitchen is on fire. Press START.",
         "BLACK hides the picture and keeps the show running. PANIC stops everything. Know which you need.",
         "CHEF BORK", "Bork bork! Hurdy-flurdy, de kitchen is fire-a-flurdy!", std::function<bool()> {}, nullptr,
         [] { return SDL_Rect {}; }, nullptr},
        {"BLACK", "B",
         "The audience must not see this. Press BLACK, or B.",
         "The picture goes. The cue keeps playing underneath, ready to come back.",
         "CHEF BORK", "Bork? Bork. Oh, de picture is gun.",
         [this] { return masterDimmerTarget_ < 0.5; },
         [this] { masterDimmerTarget_ = 0.0; },
         [this] { return tutorialButtonRect("BLACK"); }, nullptr},
        {"AND BACK", "B",
         "The fire's out. Press B again: the picture comes back, still running.",
         "Nothing was lost. A mute on a mixer, for pictures.",
         "CHEF BORK", "Ta-da! Still cookin'! ...Still burnin'.",
         [this] { return masterDimmerTarget_ > 0.5; },
         [this] { masterDimmerTarget_ = 1.0; },
         [this] { return tutorialButtonRect("BLACK"); }, nullptr},
        {"PANIC", nullptr,
         "Worse: MENU, System, the SAFETY card: PANIC. Everything stops, the way the panic setting says.",
         "PANIC is the big red button. Use it when BLACK is not enough. Then breathe.",
         "CHEF BORK", "Bork! De fire extinguisher is also on fire!",
         // Passed by PANIC itself. It asked "is nothing running?", which was
         // true before anyone touched it: the kitchen is a generated cue, and
         // a generated cue shows its picture paused. So the step went by on
         // its own and PANIC was never pressed (found 2026-11-16, walking
         // every lesson for James).
         [this] { return lessonPanicStepAt_ != 0 && panicPressedAt_ >= lessonPanicStepAt_; },
         [this] { triggerPanicProfile(); },
         [this] {
           if (!settingsOpen_) return tutorialButtonRect("MENU");
           return lessonSettingRect(207);
         },
         [this] { lessonPanicStepAt_ = std::max<Uint64>(1, SDL_GetTicks()); }},
        {"GET IT BACK", "ENTER",
         "Close MENU, select the souffle, and TAKE it. The show is back on.",
         "After a panic, the show is still there. Pick up where you meant to be.",
         "CHEF BORK", "Voila! De souffle, he is risen!",
         [this, isSouffle] { return lessonCueLive(isSouffle); },
         [this, isSouffle] {
           settingsOpen_ = false;
           lessonTake(isSouffle);
         },
         [this, isSouffle] { return settingsOpen_ ? SDL_Rect {} : lessonTakeTarget(isSouffle); }, nullptr},
        {"BON APPETIT", nullptr,
         "BLACK to hide, PANIC to stop, TAKE to come back. You will survive any kitchen.",
         "The panic setting chooses what PANIC does: fade out, cut, or just the outputs.",
         "CHEF BORK", "Bork bork bork! Goodnight!", std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; },
         nullptr},
      };
      lessons_.push_back(std::move(l));
    }

    // ── Dr. Pixel: Presets (a plain lesson, so the face drops in) ─────────
    {
      LessonDef l;
      l.id = "presets";
      l.videoTrack = false;
      l.title = "Presets";
      l.about = "Capture a look on a DASH button, change everything, and get it back with one press.";
      l.show = "The fashion show, with Edda Mod";
      l.setup = [this] {
        lessonAddCodeCue("Look one", lessonPictureExpr("look_one"));
        lessonAddCodeCue("Look two", lessonPictureExpr("look_two"));
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        jumpSelectedCue();
      };
      auto presetSlot = [this]() -> int {
        for (int i = 0; i < static_cast<int>(project_.dashboard.size()); ++i) {
          if (project_.dashboard[static_cast<std::size_t>(i)].command.rfind("PRESET RECALL ", 0) == 0) return i;
        }
        return -1;
      };
      auto dashRect = [this](QuickAction action, int param) {
        for (const auto& b : dashButtons_) {
          if (b.action == action && b.rect.w > 0 && (param < 0 || b.param == param)) return b.rect;
        }
        return SDL_Rect {};
      };
      l.steps = {
        {"PRESETS", nullptr,
         "A fashion show, skapi. One designer, one runway, and a look she will want back. Press START.",
         "A preset stores a whole look and brings it back with one button.",
         "EDDA MOD", "Darling. A look is not a look until you can get it back.", std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
        {"THE DASH", "CTRL+D",
         "Press DASH: buttons of your own, for anything at all.",
         "Ctrl+D also works. Very fast. Very professional.",
         "EDDA MOD", "Buttons. Good. I design with buttons.",
         [this] { return dashboardOverlayOpen_; },
         [this] { dashboardOverlayOpen_ = true; },
         [this] { return dashboardOverlayOpen_ ? SDL_Rect {} : tutorialButtonRect("DASH"); }, nullptr},
        {"A PRESET BUTTON", nullptr,
         "Press +, then 'preset - a new preset from what is on now'. The button remembers this look.",
         "Store. Like saving the patch before the drummer leans on the synth.",
         "EDDA MOD", "Store it. Before somebody has ideas.",
         [this, presetSlot] { return !project_.presets.empty() && presetSlot() >= 0; },
         [this] {
           dashboardOverlayOpen_ = true;
           const ShowPreset& preset = savePresetFromNow("Look one");
           DashboardSlot slot;
           slot.label = preset.name;
           slot.command = presetRecallCommand(preset);
           slot.glyph = "*";
           project_.dashboard.push_back(slot);
           markProjectDirty();
         },
         [dashRect] { return dashRect(QuickAction::DashSlotAdd, -1); }, nullptr},
        {"CHANGE EVERYTHING", "ENTER",
         "Close the DASH (Esc), then select Look two and TAKE it.",
         "Change it all. Don't worry. It remembers.",
         "EDDA MOD", "A cape. On my runway. Someone will trip, darling. Someone always trips.",
         [this] { return focusedDeck().activeIndex >= 0 && focusedDeck().activeIndex != lessonCount_; },
         [this] {
           dashboardOverlayOpen_ = false;
           const Deck& deck = focusedDeck();
           for (int i = 0; i < static_cast<int>(deck.cues.size()); ++i) {
             if (i != deck.activeIndex) {
               selectCueInDeck(project_.focusedDeckIndex, i, false, false);
               jumpSelectedCue();
               break;
             }
           }
         },
         [this] {
           if (dashboardOverlayOpen_) return dashCloseRect_;
           const Deck& deck = focusedDeck();
           for (int i = 0; i < static_cast<int>(deck.cues.size()); ++i) {
             if (i != deck.activeIndex) {
               return deck.selectedIndex == i ? tutorialButtonRect("TAKE") : lessonCueRowRect(project_.focusedDeckIndex, i);
             }
           }
           return SDL_Rect {};
         },
         [this] { lessonCount_ = focusedDeck().activeIndex; }},
        {"ONE PRESS", nullptr,
         "Open the DASH and press your preset button. The first look comes back.",
         "Recall: the whole look comes back at once.",
         "EDDA MOD", "Thank you. We will never speak of the cape again.",
         [this] { return focusedDeck().activeIndex == lessonCount_; },
         [this, presetSlot] {
           const int at = presetSlot();
           if (at >= 0) handleRemoteCommand(project_.dashboard[static_cast<std::size_t>(at)].command);
         },
         [this, presetSlot, dashRect] {
           if (!dashboardOverlayOpen_) return tutorialButtonRect("DASH");
           return dashRect(QuickAction::DashSlotFire, presetSlot());
         }, nullptr},
        {"REMEMBERED", nullptr,
         "A look, stored and recalled. A preset can keep cues, positions, effects, levels and routing; its button's menu chooses which.",
         "And a DASH button can run any command at all. Any. Even the exciting ones.",
         "EDDA MOD", "Simple. Timeless. Recallable. Now go, darling. I have a fitting.", std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
      };
      lessons_.push_back(std::move(l));
    }

    // ── Prof. Video: Transitions (the trailer, Optimus Primetime) ─────────
    {
      LessonDef l;
      l.id = "transitions";
      l.videoTrack = true;
      l.title = "Transitions";
      l.about = "The styles beyond the crossfade: an iris, a shatter, and their times.";
      l.show = "The space-opera trailer, with Optimus Primetime";
      l.setup = [this] {
        lessonAddCodeCue("Opening titles", lessonPictureExpr("titles"));
        lessonAddCodeCue("The planet", lessonPictureExpr("planet"));
        lessonAddCodeCue("The battle", lessonPictureExpr("battle"));
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        jumpSelectedCue();
      };
      auto named = [](const char* name) {
        const std::string n = name;
        return [n](const Cue& c) { return c.name == n; };
      };
      auto fancy = [](const std::string& style) {
        return !style.empty() && style != "cut" && style != "crossfade";
      };
      auto selectNamed = [this, named](const char* name) {
        int d = -1;
        const int i = lessonFindCue(named(name), &d);
        if (i < 0) return;
        project_.focusedDeckIndex = d;
        selectCueInDeck(d, i, false, false);
        openInspectorSection(QuickAction::CueSectionPlaybackToggle);
      };
      auto setStyle = [this, named](const char* name, const char* style) {
        int d = -1;
        const int i = lessonFindCue(named(name), &d);
        if (i < 0) return;
        Cue& cue = project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)];
        pushUndoSnapshot();
        cue.cueTransitionStyle = style;
        if (cue.cueTransitionSeconds <= 0.0) cue.cueTransitionSeconds = 1.0;
        markProjectDirty();
      };
      l.steps = {
        {"THE TRAILER", nullptr,
         "A space-opera trailer, skapi. A narrator with a very deep voice and opinions about transitions. Press START.",
         "A transition is how one cue becomes the next. There are far more than the crossfade.",
         "OPTIMUS PRIMETIME", "In a galaxy of content... one operator... must choose a transition.",
         std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
        {"A STYLE", nullptr,
         "'The planet' is selected. In the inspector, its transition style: choose iris.",
         "Pushes, wipes, iris, dip to white, and more. I wrote half of them. On a Tuesday.",
         "OPTIMUS PRIMETIME", "The planet deserves... a dramatic entrance.",
         [this, named, fancy] {
           int d = -1;
           const int i = lessonFindCue(named("The planet"), &d);
           return i >= 0 && fancy(project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].cueTransitionStyle);
         },
         [setStyle] { setStyle("The planet", "iris"); },
         [this] { return cueTransitionStyleDropdownRect_; },
         [selectNamed] { selectNamed("The planet"); }},
        {"A TIME", nullptr,
         "Give it a time: + on transition until it says a second or more.",
         "No time, no transition. A style needs a duration to do anything at all.",
         nullptr, nullptr,
         [this, named] {
           int d = -1;
           const int i = lessonFindCue(named("The planet"), &d);
           return i >= 0 && project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].cueTransitionSeconds > 0.0;
         },
         [setStyle] { setStyle("The planet", "iris"); },
         [this] { return tutorialTransitionRowRect(); },
         [selectNamed] { selectNamed("The planet"); }},
        {"ROLL IT", "ENTER",
         "TAKE the planet. Watch it arrive.",
         "The transition belongs to the cue arriving. Each cue chooses its own entrance. Each output can also have its own: Settings > Video Outputs > Screen, OUTPUT TRANSITION.",
         "OPTIMUS PRIMETIME", "Operators... roll the transition.",
         [this, named] { return lessonCueLive(named("The planet")); },
         [this, named] { lessonTake(named("The planet")); },
         [this, named] { return lessonTakeTarget(named("The planet")); }, nullptr},
        {"THE BATTLE", "ENTER",
         "Now 'The battle': choose shatter, give it a time, and TAKE it.",
         "Shatter drops the old picture like a pane of glass. Please do not do this at a funeral.",
         "OPTIMUS PRIMETIME", "Transform... and shatter out!",
         [this, named, fancy] {
           int d = -1;
           const int i = lessonFindCue(named("The battle"), &d);
           return i >= 0 && lessonCueLive(named("The battle")) &&
                  fancy(project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].cueTransitionStyle);
         },
         [this, setStyle, named] {
           setStyle("The battle", "shatter");
           lessonTake(named("The battle"));
         },
         [this, named] {
           int d = -1;
           const int i = lessonFindCue(named("The battle"), &d);
           if (i < 0) return SDL_Rect {};
           if (project_.decks[static_cast<std::size_t>(d)].selectedIndex != i) return lessonCueRowRect(d, i);
           return cueTransitionStyleDropdownRect_;
         },
         [selectNamed] { selectNamed("The battle"); }},
        {"IN CINEMAS NOW", nullptr,
         "A style, a time, and two very dramatic entrances. Roll credits.",
         "A playlist has a default style too, for every cue that does not choose its own.",
         "OPTIMUS PRIMETIME", "Coming soon... to a desk near you.",
         std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
      };
      // The narrator notices a style that is not the one he asked for.
      l.steps[3].react = [this, named]() -> const char* {
        int d = -1;
        const int i = lessonFindCue(named("The planet"), &d);
        if (i < 0) return nullptr;
        const std::string& style = project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)].cueTransitionStyle;
        return !style.empty() && style != "iris" ? "That is not an iris. ...It is better. I will allow it." : nullptr;
      };
      lessons_.push_back(std::move(l));
    }

    // ── Prof. Video: Sound (the robot DJs, Deft Funk) ─────────────────────
    {
      LessonDef l;
      l.id = "sound";
      l.practiceVersion = 2;   // "Around the Mix", not the tone
      l.videoTrack = true;
      l.title = "Sound";
      l.about = "An audio effect on a cue, a bend that damages it beautifully, and where the patch lives.";
      l.show = "The robot DJs, with Deft Funk";
      // The robots' own song (James 2026-11-14: "it should have its own around
      // the world inspired song", meaning the robot DJs' famous one -- "the 2nd
      // one <3"): an original house groove that travels round the world while
      // the robots chant "around the mix" in the Experimental voice. Made in
      // Deckboy's synth; data/lessons/CREDITS.md. It loops, as the tone did.
      auto isSong = [](const Cue& c) { return c.path.find("around_the_mix") != std::string::npos; };
      l.setup = [this, isSong] {
        importPaths({(Paths::dataDir() / "lessons" / "around_the_mix.mp3").string()});
        int d = -1;
        const int i = lessonFindCue(isSong, &d);
        if (i >= 0) {
          Cue& song = project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)];
          song.name = "Deft Funk - 'Around the Mix'";
          song.endAction = CueEndAction::Loop;
          selectCueInDeck(d, i, false, false);
          jumpSelectedCue();
        }
        markProjectDirty();
      };
      auto effectCount = [this]() -> int {
        const Cue* cue = selectedCuePtr();
        return cue ? static_cast<int>(cue->audioEffects.size()) : 0;
      };
      auto openFx = [this] {
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        openInspectorSection(QuickAction::CueSectionAudioFxToggle);
      };
      l.steps = {
        {"THE ROBOT DJS", nullptr,
         "Two robot DJs, skapi. They do not talk. Their helmets do. Press START.",
         "Every cue has its own chain of audio effects, and some of them break the sound on purpose.",
         "DEFT FUNK (SILVER)", "> HELLO. WE ARE HERE TO FIX YOUR MIX.",
         std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
        {"AN EFFECT", nullptr,
         "The song is selected. In its AUDIO EFFECTS section, + adds one. Try the delay.",
         "Delay, reverb, filters, a compressor. Amount always means 'less of this'.",
         "DEFT FUNK (GOLD)", "> ONE MORE TIME. WITH ECHO. ECHO. ECHO.",
         [effectCount] { return effectCount() >= 1; },
         [this] { handleRemoteCommand("AUDIOFX ADD delay 40"); },
         [this] { return lessonQuickRect(QuickAction::AudioEffectAdd); }, openFx},
        {"A BEND", nullptr,
         "Add a second: a bend, like crush. It damages the sound the way a broken file would.",
         "The bends are my favourite. Like a tape left in the sun. On purpose.",
         "DEFT FUNK (SILVER)", "> HARDER. BETTER. CRUNCHIER. LOUDER.",
         [effectCount] { return effectCount() >= 2; },
         [this] { handleRemoteCommand("AUDIOFX ADD crush 60"); },
         [this] { return lessonQuickRect(QuickAction::AudioEffectAdd); }, openFx},
        {"THE PATCH", nullptr,
         "MENU, then Audio: where each playlist's sound goes, and the patch for named outputs.",
         "Speakers, monitors, an in-ear for the drummer. The patch sends each its own.",
         "DEFT FUNK (GOLD)", "> AROUND THE MIX. AROUND THE MIX. AROUND THE MIX.",
         [this] { return settingsOpen_ && settingsTab_ == 1; },
         [this] { debugOpenSettings(1); },
         [this] { return settingsOpen_ ? SDL_Rect {} : tutorialButtonRect("MENU"); }, nullptr},
        {"ENCORE", nullptr,
         "An effect, a bend and the patch. The robots approve, I think. Their faces are helmets.",
         "Every audio effect can follow a ~ too, even Motion. Wave at the delay. It's wonderful.",
         "DEFT FUNK (SILVER)", "> THANK YOU. GOOD NIGHT. WE ARE ROBOTS.",
         std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
      };
      lessons_.push_back(std::move(l));
    }

    // ── Prof. Video: Reading the scopes (The Signal Files, again) ─────────
    {
      LessonDef l;
      l.id = "scopes";
      l.videoTrack = true;
      l.title = "Reading the scopes";
      l.about = "The waveform, the vectorscope, and false colour: is the glow real, or just too bright?";
      l.show = "The Signal Files: is the glow on the horizon a craft?";
      l.setup = [this] {
        lessonAddCodeCue("The glow on the horizon (evidence #2)",
                         "g = 1 - smoothstep(0.0, 0.25, sqrt((x - 0.7)*(x - 0.7)*3.16 + (y - 0.62)*(y - 0.62)*4.0));"
                         "sky = 0.05 + (1 - y)*0.12; land = step(0.72, y);"
                         "(sky + g*1.3)*(1 - land*0.85), (sky*0.5 + g*0.05)*(1 - land*0.85), (sky*1.6 + g*1.4)*(1 - land*0.85)");
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        jumpSelectedCue();
      };
      l.steps = {
        {"EVIDENCE #2", nullptr,
         "The Bureau again, skapi. A glow on the horizon, and two agents who disagree about it. Press START.",
         "The scopes measure a picture: brightness, colour, levels. Numbers, not opinions.",
         "AGENT HOLLIS", "It's them, Brandt. It's a craft. Look how it glows.", std::function<bool()> {}, nullptr,
         [] { return SDL_Rect {}; }, nullptr},
        {"THE REAL SIGNAL", nullptr,
         "The scopes read only what really goes out, never a preview. Turn the output on: MENU, Video Outputs, OUTPUT OFF.",
         "Measuring a scaled-down preview would be measuring a photocopy. We measure the original.",
         "AGENT BRANDT", "Chain of evidence, Hollis. The real signal or nothing.",
         [this] { return tutorialAnyOutputOn(); },
         [this] { setFocusedOutputEnabled(true, false); },
         [this] {
           if (!settingsOpen_) return tutorialButtonRect("MENU");
           return lessonSettingRect(kSettingsActionOutputToggle);
         },
         [this] {
           tutorialAimOutputs(tutorialScreens());
           if (settingsOpen_) settingsTab_ = 3;
         }},
        {"THE SCOPES", nullptr,
         "Close MENU. Above the monitor, the PROGRAM button: press it until it says SCOPES or BOTH.",
         "Both shows the picture and its scopes side by side. Very civilised.",
         "AGENT BRANDT", "Let the scopes decide, Hollis.",
         [this] { return monitorView_ != MonitorView::Program; },
         [this] { monitorView_ = MonitorView::Both; },
         [this] { return scopesViewBtnRect_; }, nullptr},
        {"THE WAVEFORM", nullptr,
         "Click the waveform to make it big. Bright things sit high, dark things low, left to right as in the picture.",
         "The glow is that spike near the top. Very bright. Bright is not the same as alien.",
         "AGENT BRANDT", "Look at the peak. Nothing a streetlight couldn't do.",
         [this] { return scopesBig_ == kScopeWaveform; },
         [this] { setScopeBig(kScopeWaveform); },
         [this] { return scopesBig_ == kScopeWaveform ? SDL_Rect {} : scopesPanelRects_[kScopeWaveform]; }, nullptr},
        {"THE VECTORSCOPE", nullptr,
         "Click it again to go back, then click the vectorscope: colour round a circle. Saturated runs to the edge.",
         "Magenta, far out by the rim. A strong colour. Strong is not illegal. Yet.",
         "AGENT HOLLIS", "It's off the chart, Brandt! Literally off the chart!",
         [this] { return scopesBig_ == kScopeVector; },
         [this] { setScopeBig(kScopeVector); },
         [this] { return scopesBig_ == kScopeVector ? SDL_Rect {} : scopesPanelRects_[scopesBig_ >= 0 ? scopesBig_ : kScopeVector]; }, nullptr},
        {"FALSE COLOUR", nullptr,
         "And false colour: red is clipped, yellow nearly. Is the glow red?",
         "Clipped means the brightest the signal can carry, and then some lost. Detail gone.",
         "AGENT BRANDT", "Red. Clipped. Not alien, Hollis. Just too bright. Case closed.",
         [this] { return scopesBig_ == kScopeFalseColour; },
         [this] { setScopeBig(kScopeFalseColour); },
         // FALSE COLOUR is a button under the picture now, not a panel of
         // the grid: point at it where it is drawn (lessons audit, 12-09).
         [this] { return scopesBig_ == kScopeFalseColour ? SDL_Rect {}
                         : scopesFalseBtnRect_.w > 0 ? scopesFalseBtnRect_
                         : scopesPanelRects_[scopesBig_ >= 0 ? scopesBig_ : kScopeFalseColour]; },
         nullptr},
        {"THE TRUTH", nullptr,
         "Waveform, vectorscope, false colour. The scopes settled it. The agents did not.",
         "SCOPES SOURCE reads any output, and the matrix can be 709 or 2020. For the curious.",
         "AGENT HOLLIS", "Too bright for a streetlight, Brandt. Too bright for anything. ...I want to believe.",
         std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
      };
      lessons_.push_back(std::move(l));
    }

    // ── Prof. Video: Out of the building (a plain lesson) ─────────────────
    // Offers only what this computer has: NDI is a step where its runtime is
    // installed, and SHOW ME moves on where it is not.
    {
      LessonDef l;
      l.id = "outside";
      l.practiceVersion = 2;
      l.videoTrack = true;
      l.title = "Out of the building";
      l.about = "Where NDI, SDI and ST 2110 live, and NDI switched on where this computer has it.";
      l.show = "Ground control, with Major Tomasina";
      l.setup = [this] {
        lessonAddCodeCue("The view from the capsule", lessonPictureExpr("earth"));
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        jumpSelectedCue();
      };
      l.steps = {
        {"OUT OF THE BUILDING", nullptr,
         "Major Tomasina is in orbit, skapi, and her picture has to reach the ground. Press START.",
         "Pictures leave by cable or network: NDI, SDI from a DeckLink card, ST 2110 for broadcast plants.",
         "MAJOR TOMASINA", "Ground control, this is Major Tomasina. Can you see my picture?", std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
        {"THE DEVICES PAGE", nullptr,
         "MENU, Video Outputs, then Devices: every way an output can leave this computer.",
         "Each one says whether this machine can do it, and what it needs if not.",
         "MAJOR TOMASINA", "Every way down, on one page. Good. Space has very few cables.",
         [this] { return settingsOpen_ && settingsTab_ == 3 && settingsVideoSubTab_ == 2; },
         [this] { debugOpenSettings(3, 2); },
         [this] { return settingsOpen_ ? SDL_Rect {} : tutorialButtonRect("MENU"); }, nullptr},
        {"NDI", nullptr,
         "If this computer has NDI, switch NDI SENDING on: the picture is on the network. If not, SHOW ME moves on.",
         "NDI finds itself on the network. No cables, only a good switch and patience.",
         "MAJOR TOMASINA", "Sending now. If nobody answers, I'll just float here.",
         [this] { return focusedOutput().ndiEnabled; },
         [this] {
           if (ndiRuntimeAvailable()) {
             setFocusedOutputNdiEnabled(true);
           } else {
             advanceTutorial();
           }
         },
         [this] { return lessonSettingRect(271); }, nullptr},
        {"OUT THERE", nullptr,
         "The output's own page has the rest: a DeckLink card's SDI, ST 2110 with NMOS, Spout and Syphon.",
         "Every one is just an output. The show does not know or care how it leaves.",
         "MAJOR TOMASINA", "Ground control, signing off. Tell my mother I waved.", std::function<bool()> {}, nullptr, [] { return SDL_Rect {}; }, nullptr},
      };
      // Ground control answers, where this computer has NDI on.
      l.steps[3].react = [this]() -> const char* {
        return focusedOutput().ndiEnabled ? "Ground control can see me! I can see my house from here." : nullptr;
      };
      lessons_.push_back(std::move(l));
    }

    // ── Prof. Video: Motion, the game ─────────────────────────────────────
    {
      LessonDef l;
      l.id = "bugswat";
      l.videoTrack = true;
      l.title = "Motion: Bug Swat";
      l.about = "The webcam as a controller, as a game. Five rounds, a high score.";
      l.show = "A handheld, and bugs";
      l.game = true;
      lessons_.push_back(std::move(l));
    }

    // ── Dr. Pixel: The multiview (mystery on the starship Cathode) ────────
    {
      LessonDef l;
      l.id = "multiview";
      l.videoTrack = false;
      l.title = "The multiview";
      l.about = "Windows, the ... menu, what each one shows, layouts, and tally.";
      l.show = "Mystery on the starship Cathode, with Lt. Haila and Ensign Jinkley";
      l.setup = [this] {
        const char* gens[4] = {"nebula", "engine", "deck3", "sickbay"};
        const char* feeds[4] = {"Nebula ahead", "Engine room", "Deck 3: something moving", "Sickbay"};
        for (int d = 0; d < 4; ++d) {
          if (d > 0) addDeck();
          project_.focusedDeckIndex = d;
          lessonAddCodeCue(feeds[d], lessonPictureExpr(gens[d]));
        }
        project_.focusedDeckIndex = 0;
        selectCueInDeck(0, 0, false, false);
        jumpSelectedCue();
      };
      auto tileShows = [this](const char* source) {
        for (const auto& tile : project_.multiviewTiles) {
          if (tile.source == source) return true;
        }
        return false;
      };
      auto chip = [this] { return multiviewChipRects_.empty() ? SDL_Rect {} : multiviewChipRects_.back(); };
      l.steps = {
        {"THE BRIDGE", nullptr,
         "The bridge of the starship Cathode, skapi. Four feeds, one main viewer, one mystery. Press START.",
         "The multiview shows every playlist at once. Like a wall of oscilloscopes, but in space.",
         "LT. HAILA", "Frequencies open, Captain. All of them. That's the problem.", none, nullptr, noTarget, nullptr},
        {"MULTI ON", nullptr,
         "MULTI, above the monitor: every playlist in its own window.",
         "One window per playlist, the programme first.",
         "ENSIGN JINKLEY", "Jinkys! Four feeds. And one of them has a monster in it.",
         [this] { return project_.multiviewMode != 0; },
         [this] { handleRemoteCommand("MULTIVIEW ON"); },
         [this] { return multiviewBtnRect_; }, nullptr},
        {"WHAT'S NEXT", nullptr,
         "Add a window (+), then its ... menu: make it show NEXT. What goes live when you press TAKE.",
         "Every window has a ... button. It chooses what that window shows.",
         "LT. HAILA", "I need to see who's calling before they reach the main viewer.",
         [tileShows] { return tileShows("next"); },
         [this] {
           handleRemoteCommand("MULTIVIEW WINDOW ADD");
           handleRemoteCommand("MULTIVIEW WINDOW " + std::to_string(project_.multiviewTiles.size()) + " NEXT");
         },
         chip, nullptr},
        {"A CLOCK", nullptr,
         "And one more window, showing the clock. Operators who watch a clock are never late.",
         "Time of day, big. Stardates are just very long timecode.",
         "ENSIGN JINKLEY", "The monster only shows up at midnight. We're going to need a clock.",
         [tileShows] { return tileShows("clock"); },
         [this] {
           handleRemoteCommand("MULTIVIEW WINDOW ADD");
           handleRemoteCommand("MULTIVIEW WINDOW " + std::to_string(project_.multiviewTiles.size()) + " CLOCK");
         },
         chip, nullptr},
        {"ONE BIG ONE", nullptr,
         "Any window's ... menu, then a layout: one big, the rest small.",
         "The big window is window one, which is usually the programme.",
         "LT. HAILA", "Main viewer big. The captain likes it big.",
         [this] { return project_.multiviewLayout != deckboy::multiview::Layout::Grid; },
         [this] { handleRemoteCommand("MULTIVIEW LAYOUT BIG"); },
         chip, nullptr},
        {"ON SCREEN", "ENTER",
         "Select Deck 3 in playlist 3 and TAKE. Watch its window.",
         "The red border is TALLY: the window that is on air. On screen, as they say on starships.",
         "ENSIGN JINKLEY", "There! Feed three! Put it on screen!",
         [this] { return project_.decks.size() > 2 && project_.decks[2].activeIndex >= 0; },
         [this] {
           if (project_.decks.size() <= 2 || project_.decks[2].cues.empty()) return;
           project_.focusedDeckIndex = 2;
           selectCueInDeck(2, 0, false, false);
           jumpSelectedCue();
         },
         [this] {
           if (project_.decks.size() <= 2 || project_.decks[2].cues.empty()) return SDL_Rect {};
           if (project_.focusedDeckIndex != 2 || project_.decks[2].selectedIndex != 0) return lessonCueRowRect(2, 0);
           return tutorialButtonRect("TAKE");
         }, nullptr},
        {"THAT'S A WRAP", nullptr,
         "Windows, the ... menu, NEXT, the clock, a layout, tally. Mystery solved.",
         "A window can also show an output, with its warp and slices. Handy when it's a lighthouse.",
         "ENSIGN JINKLEY", "And the monster was... the ship's cook, all along. Jinkys.", none, nullptr, noTarget, nullptr},
      };
      lessons_.push_back(std::move(l));
    }
    // ── Dr. Pixel: Group cues (the heist, with Carmine Sandiago) ─────────
    // James 2026-12-09: five lessons for 0.99.432's features, new guests.
    // Carmine is Dr. Pixel's alter ego ("it could be. Joke?"): never on the
    // card at the same moment, and the last card all but says so.
    {
      LessonDef l;
      l.id = "groups";
      l.videoTrack = false;
      l.title = "The heist";
      l.about = "Group cues: four cameras in one row, in order, all at once, or on a timeline.";
      l.show = "The museum, with Carmine Sandiago";
      static const char* const kCams[] = {"Lobby camera", "Vault camera", "Roof camera", "Getaway van"};
      static const char* const kCamPics[] = {"cctv-lobby", "cctv-vault", "cctv-roof", "cctv-van"};
      l.setup = [this] {
        for (int i = 0; i < 4; ++i) {
          lessonAddCodeCue(kCams[i], lessonPictureExpr(kCamPics[i]));
          Deck& deck = focusedDeckMutable();
          if (!deck.cues.empty()) deck.cues.back().stillDurationSeconds = 3.0;
        }
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        markProjectDirty();
      };
      auto isGroup = [](const Cue& c) { return c.kind == CueKind::Group; };
      auto isLobby = [](const Cue& c) { return c.name == "Lobby camera"; };
      auto isVan = [](const Cue& c) { return c.name == "Getaway van"; };
      // The group cue's mode, or "" while there is none.
      auto groupMode = [this, isGroup]() -> std::string {
        int d = -1;
        const int g = lessonFindCue(isGroup, &d);
        return g < 0 ? std::string() : project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(g)].groupMode;
      };
      auto selectGroup = [this, isGroup] {
        int d = -1;
        const int g = lessonFindCue(isGroup, &d);
        if (g < 0) return -1;
        project_.focusedDeckIndex = d;
        selectCueInDeck(d, g, false, false);
        return g;
      };
      // The group is on the air: one of its cues on the playlist's engine
      // (SEQUENCE puts the child there, not the group), or its layers.
      auto groupLive = [this, isGroup] {
        int d = -1;
        const int g = lessonFindCue(isGroup, &d);
        if (g < 0 || d >= static_cast<int>(deckRuntimes_.size())) return false;
        const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
        const std::string& id = deck.cues[static_cast<std::size_t>(g)].id;
        if (deckRuntimes_[static_cast<std::size_t>(d)].groupLiveId == id) return true;
        const int a = deck.activeIndex;
        return a >= 0 && a < static_cast<int>(deck.cues.size()) &&
               (a == g || deck.cues[static_cast<std::size_t>(a)].groupId == id);
      };
      // The group's row until it is selected, then what the step wants.
      auto groupSelectedOr = [this, isGroup](const SDL_Rect& then) {
        int d = -1;
        const int g = lessonFindCue(isGroup, &d);
        if (g < 0) return SDL_Rect {};
        if (project_.focusedDeckIndex != d || project_.decks[static_cast<std::size_t>(d)].selectedIndex != g) return lessonCueRowRect(d, g);
        return then;
      };
      l.steps = {
        {"THE CAPER", nullptr,
         "Midnight at the museum, skapi. Four cameras, one thief, and you on the buttons. Press START.",
         "A GROUP folds several cues into one row that one GO plays. Shows use them for anything that must happen together, every time, with no fumbled clicks.",
         "CARMINE SANDIAGO", "Four cameras and one operator. Darling, I've robbed the Louvre with worse odds.", none, nullptr, noTarget, nullptr},
        {"GATHER THE CREW", nullptr,
         "Click Lobby, Shift+click Getaway van: all four lit. Right-click one of them: make group.",
         "Shift+click selects a run of cues; Ctrl+click picks them one by one. The group keeps its cues indented under it, so the order stays readable.",
         "CARMINE SANDIAGO", "Everyone in the van. Nobody talks. Nobody counts the paintings.",
         [this, isGroup] { return lessonCountCues(isGroup) > 0; },
         [this, isLobby, isVan] {
           int d = -1;
           const int a = lessonFindCue(isLobby, &d);
           const int b = lessonFindCue(isVan);
           if (a < 0 || b < 0) return;
           project_.focusedDeckIndex = d;
           selectCueInDeck(d, a, false, false);
           selectCueInDeck(d, b, true, false);
           makeGroupFromSelection(d);
         },
         [this, isLobby, isVan] {
           if (const SDL_Rect r = lessonMenuItemRect("make group"); r.w > 0) return r;
           int d = -1;
           const int a = lessonFindCue(isLobby, &d);
           const int b = lessonFindCue(isVan);
           if (a < 0 || b < 0) return SDL_Rect {};
           const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
           if (deck.selectedIndices.size() >= 4) return lessonCueRowRect(d, a);   // right-click it
           return lessonCueRowRect(d, deck.selectedIndex == a ? b : a);
         }, nullptr},
        {"IN ORDER", "ENTER",
         "The group is selected. TAKE it, then keep your hands in your lap.",
         "SEQUENCE plays the cues one after another; each starts when the one before ends. It is a playlist inside a row, and the main list waits until the whole group is done.",
         "CARMINE SANDIAGO", "Lobby. Vault. Roof. Gone before the guard finishes his sandwich.",
         [groupLive] { return groupLive(); },
         [this, isGroup] { lessonTake(isGroup); },
         [this, isGroup] { return lessonTakeTarget(isGroup); }, nullptr},
        {"ALL AT ONCE", "ENTER",
         "GROUP section in the inspector: click the mode until it says MOSAIC. TAKE the group again.",
         "MOSAIC puts every cue on screen at once, in a grid, like a gallery of camera feeds. LAYERS stacks them on top of each other instead; the first cue is on top.",
         "CARMINE SANDIAGO", "Now I see every guard. Not one of them sees me. Professional courtesy.",
         [this, groupLive, groupMode] { return groupMode() == "mosaic" && groupLive() && takesMade_ > lessonCount_; },
         [this, isGroup, selectGroup] {
           int d = -1;
           const int g = lessonFindCue(isGroup, &d);
           if (g < 0) return;
           setGroupMode(d, g, "mosaic");
           if (selectGroup() >= 0) jumpSelectedCue();
         },
         [this, groupMode, groupSelectedOr] {
           return groupSelectedOr(groupMode() != "mosaic" ? lessonQuickRect(QuickAction::CueGroupModeCycle) : tutorialButtonRect("TAKE"));
         },
         [this] {
           lessonCount_ = takesMade_;
           openInspectorSection(QuickAction::CueSectionGroupToggle);
         }},
        {"THE TIMING", "ENTER",
         "Mode: TIMELINE. Drag the Getaway van's bar two seconds to the right. TAKE.",
         "TIMELINE starts each cue at its own time after the GO, and they may overlap. It is how you build a sting: the bang, then the logo, then the music, from one press.",
         "CARMINE SANDIAGO", "The van is never early. The van is never late. The van is a professional.",
         [this, isVan, groupMode, groupLive] {
           int d = -1;
           const int v = lessonFindCue(isVan, &d);
           return groupMode() == "timeline" && v >= 0 &&
                  project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(v)].groupStartSeconds >= 1.0 &&
                  groupLive() && takesMade_ > lessonCount_;
         },
         [this, isGroup, isVan, selectGroup] {
           int d = -1;
           const int g = lessonFindCue(isGroup, &d);
           const int v = lessonFindCue(isVan);
           if (g < 0 || v < 0) return;
           setGroupMode(d, g, "timeline");
           project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(v)].groupStartSeconds = 2.0;
           markProjectDirty();
           if (selectGroup() >= 0) jumpSelectedCue();
         },
         [this, isVan, groupMode, groupSelectedOr] {
           if (groupMode() != "timeline") return groupSelectedOr(lessonQuickRect(QuickAction::CueGroupModeCycle));
           int d = -1;
           const int v = lessonFindCue(isVan, &d);
           if (v >= 0 && project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(v)].groupStartSeconds < 1.0) {
             const SDL_Rect bar = lessonQuickRect(QuickAction::CueGroupTimelineBar, v);
             if (bar.w > 0) return bar;
           }
           return groupSelectedOr(tutorialButtonRect("TAKE"));
         },
         [this] {
           lessonCount_ = takesMade_;
           openInspectorSection(QuickAction::CueSectionGroupToggle);
         }},
        {"CLEAN GETAWAY", nullptr,
         "Right-click the group: ungroup, and the cues walk out as if nothing happened. Me? I was right here the whole time, skapi.",
         "MULTI-OUT, the last mode, sends each cue to its own output at once, for video walls and side screens. Dr. Pixel, where exactly were you during the heist?",
         "CARMINE SANDIAGO", "Obviously.", none, nullptr,
         [this, isGroup] {
           if (const SDL_Rect r = lessonMenuItemRect("ungroup"); r.w > 0) return r;
           int d = -1;
           const int g = lessonFindCue(isGroup, &d);
           return g < 0 ? SDL_Rect {} : lessonCueRowRect(d, g);
         }, nullptr},
      };
      lessons_.push_back(std::move(l));
    }

    // ── Prof. Video: One output per cue (two screens, Hanna Montanya) ────
    // The desk's PROGRAM monitor shows the output chosen in Video Outputs,
    // drawn even while that output is off, so the lesson switches it to
    // Output 2 when Output 2 is the point; no window opens on the desk.
    {
      LessonDef l;
      l.id = "outputs";
      l.videoTrack = true;
      l.title = "Two screens";
      l.about = "One output per cue: a cue for one screen while the other keeps what it had.";
      l.show = "The double life, with Hanna Montanya";
      l.setup = [this] {
        lessonAddCodeCue("The concert", lessonPictureExpr("concert"));
        lessonAddCodeCue("Algebra homework", lessonPictureExpr("homework"));
        lessonAddCodeCue("The encore", lessonPictureExpr("encore"));
        const int d = project_.focusedDeckIndex;
        while (project_.outputs.size() < 2) addOutput(d);
        project_.outputs[0].name = "Arena screen";
        project_.outputs[1].name = "School hall";
        project_.focusedOutputIndex = 0;
        selectCueInDeck(d, 0, false, false);
        markProjectDirty();
      };
      auto isConcert = [](const Cue& c) { return c.name == "The concert"; };
      auto isHomework = [](const Cue& c) { return c.name == "Algebra homework"; };
      auto isEncore = [](const Cue& c) { return c.name == "The encore"; };
      // The homework is on the air in Output 2's lane.
      auto homeworkOnTwo = [this, isHomework] {
        int d = -1;
        const int h = lessonFindCue(isHomework, &d);
        if (h < 0) return false;
        const DeckRuntime::Lane* lane = laneFor(d, 1);
        return lane && laneCueIndexNow(project_.decks[static_cast<std::size_t>(d)], *lane) == h;
      };
      l.steps = {
        {"SHOWTIME", nullptr,
         "A pop star with a secret, skapi: two screens, two lives, one very nervous operator. Press START.",
         "Output 1 is the arena screen; Output 2 is the school hall's. One playlist feeds both, which is normal, until somebody's double life is at stake.",
         "HANNA MONTANYA", "Rule one: the arena never sees my homework. Rule two: see rule one.", none, nullptr, noTarget, nullptr},
        {"BOTH SCREENS", "ENTER",
         "TAKE 'The concert'. Both screens light up. Watch the school hall panic.",
         "A cue plays on every output its playlist feeds; its OUTPUT section says PLAYLIST'S. That is the default, and the safe one: nothing gets left behind on a forgotten screen.",
         "HANNA MONTANYA", "Both screens?! That is the entire secret, live, in the school hall. Cool cool cool.",
         [this, isConcert] { return lessonCueLive(isConcert); },
         [this, isConcert] { lessonTake(isConcert); },
         [this, isConcert] { return lessonTakeTarget(isConcert); },
         [this] { project_.focusedOutputIndex = 0; lessonMonitorOutput_ = -1; }},
        {"JUST ONE", "ENTER",
         "The monitor shows Output 2, the school hall, now. Select 'Algebra homework'. OUTPUT section: click until it says Output 2. TAKE it.",
         "Only Output 2 changes; Output 1 keeps the concert. Each output has a lane of its own, so a confidence monitor or a side screen can run its own cue without touching the main picture.",
         "HANNA MONTANYA", "The arena gets the star. The school gets long division. Balance.",
         [homeworkOnTwo] { return homeworkOnTwo(); },
         [this, isHomework] {
           int d = -1;
           const int h = lessonFindCue(isHomework, &d);
           if (h < 0) return;
           project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(h)].outputTarget = 1;
           markProjectDirty();
           lessonTake(isHomework);
         },
         [this, isHomework] {
           int d = -1;
           const int h = lessonFindCue(isHomework, &d);
           if (h < 0) return SDL_Rect {};
           const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
           if (project_.focusedDeckIndex != d || deck.selectedIndex != h) return lessonCueRowRect(d, h);
           if (deck.cues[static_cast<std::size_t>(h)].outputTarget != 1) return lessonQuickRect(QuickAction::CueOutputInc);
           return tutorialButtonRect("TAKE");
         },
         [this] {
           project_.focusedOutputIndex = 1;
           lessonMonitorOutput_ = 1;   // "the monitor shows Output 2 now"
           openInspectorSection(QuickAction::CueSectionOutputToggle);
         }},
        {"THE ENCORE", "ENTER",
         "TAKE 'The encore'. It's for PLAYLIST'S, so both screens come home.",
         "A PLAYLIST'S cue ends whatever any one output had. Think of it as the reset button you can program: the next big moment takes every screen back.",
         "HANNA MONTANYA", "Secret's out. Might as well sing the bridge.",
         [this, isEncore, homeworkOnTwo] { return lessonCueLive(isEncore) && !homeworkOnTwo(); },
         [this, isEncore] { lessonTake(isEncore); },
         [this, isEncore] { return lessonTakeTarget(isEncore); },
         [this] { project_.focusedOutputIndex = 1; lessonMonitorOutput_ = 1; }},
        {"THE QUICK CHANGE", "ENTER",
         "Make the school hall change in a blink. Settings > Video Outputs, Output 2, Screen: OUTPUT TRANSITION, pick CUT. Then TAKE 'The concert'.",
         "Every output can have its own transition. PLAYLIST'S takes the take's, the playlist's or a cue's own. Give an output one of its own and it wins there: the arena dissolves while the school hall cuts.",
         "HANNA MONTANYA", "The arena gets the slow fade. The school hall gets a jump cut. Nobody suspects a thing.",
         [this, isConcert] {
           return project_.outputs.size() > 1 && !outputFollowsPlaylist(project_.outputs[1]) &&
                  parseTransitionStyleToken(project_.outputs[1].transitionMode) == TransitionStyle::Cut &&
                  lessonCueLive(isConcert);
         },
         [this, isConcert] {
           setOutputTransition(1, "cut", -1.0);
           settingsOpen_ = false;
           lessonTake(isConcert);
         },
         [this, isConcert] {
           const bool cutSet = project_.outputs.size() > 1 && !outputFollowsPlaylist(project_.outputs[1]) &&
                               parseTransitionStyleToken(project_.outputs[1].transitionMode) == TransitionStyle::Cut;
           if (!cutSet) return settingsOpen_ ? lessonSettingRect(kSettingsActionOutputTransitionStyle)
                                             : tutorialButtonRect("MENU");
           return settingsOpen_ ? SDL_Rect {} : lessonTakeTarget(isConcert);
         },
         [this] { project_.focusedOutputIndex = 1; lessonMonitorOutput_ = 1; }},
        {"A RED TAG", nullptr,
         "OUTPUT only offers the outputs that show this playlist. A red OUT 2! means that output stopped showing it, and your cue is singing to an empty room.",
         "Routing changes after cues are written; the tag catches it before the show does. Hover it and it tells you which output and why.",
         "HANNA MONTANYA", "A screen that shows nothing keeps a secret very well. Too well. Fix it.", none, nullptr, noTarget, nullptr},
        {"THAT'S A WRAP", nullptr,
         "Both screens, one screen, both again. You just ran a two-screen show, skapi.",
         "Each output keeps what it had until a cue for it, or for PLAYLIST'S, arrives. Nothing changes by accident; that is the whole point.",
         "HANNA MONTANYA", "The best of both outputs. Somebody print the shirt.", none, nullptr, noTarget, nullptr},
      };
      lessons_.push_back(std::move(l));
    }

    // ── Dr. Pixel: The Pro Player (roll the tape, with Max Headspace) ────
    // The practice show is in the Pro Player layout; the operator's own
    // show (and its layout) comes back when the lesson ends.
    {
      LessonDef l;
      l.id = "proplayer";
      l.videoTrack = false;
      l.title = "Roll the tape";
      l.about = "The Pro Player: preview and program, TAKE, the time left, GO TO 30 and speed.";
      l.show = "The newsroom, with Max Headspace";
      l.layout = "pro-player";
      l.setup = [this] {
        lessonAddCodeCue("The interview", lessonPictureExpr("interview"));
        lessonAddCodeCue("The weather", lessonPictureExpr("weather"));
        lessonAddCodeCue("The goodnight", lessonPictureExpr("goodnight"));
        Deck& deck = focusedDeckMutable();
        const double lengths[] = {180.0, 30.0, 20.0};
        for (std::size_t i = 0; i < deck.cues.size() && i < 3; ++i) deck.cues[i].stillDurationSeconds = lengths[i];
        selectCueInDeck(project_.focusedDeckIndex, 1, false, false);
        markProjectDirty();
      };
      auto isInterview = [](const Cue& c) { return c.name == "The interview"; };
      auto programNow = [this]() -> MediaEngine* { return activeCuePtr() ? focusedMediaEngine() : nullptr; };
      l.steps = {
        {"ON AIR IN SIXTY", nullptr,
         "A newsroom, skapi: three clips to roll on time, and a host who lives inside one of them. Press START.",
         "The Pro Player is a playback operator's desk: the running order on top, PREVIEW on the left, PROGRAM on the right. Broadcast desks have been laid out like this for decades, for a reason.",
         "MAX HEADSPACE", "S-s-sixty seconds to air. I was b-b-born ready. Twice. On VHS.", none, nullptr, noTarget, nullptr},
        {"LINE IT UP", nullptr,
         "Click the interview's number in the list. Blue. Not on air. Breathe.",
         "Blue is PREVIEW: what is next, checked privately. Red is PROGRAM: what the audience sees right now. Preview it, then take it; never the other way round.",
         "MAX HEADSPACE", "I-I-I'm in PREVIEW. Blue is m-m-my colour. Everything is m-my colour.",
         [this, isInterview] {
           int d = -1;
           const int i = lessonFindCue(isInterview, &d);
           return i >= 0 && project_.decks[static_cast<std::size_t>(d)].selectedIndex == i;
         },
         [this, isInterview] {
           int d = -1;
           const int i = lessonFindCue(isInterview, &d);
           if (i >= 0) selectCueInDeck(d, i, false, false);
         },
         [this, isInterview] {
           int d = -1;
           const int i = lessonFindCue(isInterview, &d);
           return i < 0 ? SDL_Rect {} : lessonLayoutHitRect(LayoutHitKind::Row, d, i);
         }, nullptr},
        {"ROLL IT", "ENTER",
         "Press TAKE, or Enter. The interview goes red.",
         "LEFT, the big red number, is the time left on air: the one number a director asks for. PLAYED is how long it has run. Call the out before LEFT hits zero, not after.",
         "MAX HEADSPACE", "Now I'm r-r-red. Red suits me. Everything suits me. Have you seen me?",
         [this, isInterview] { return lessonCueLive(isInterview); },
         [this, isInterview] {
           int d = -1;
           const int i = lessonFindCue(isInterview, &d);
           if (i < 0) return;
           selectCueInDeck(d, i, false, false);
           operatorTake();
         },
         [this] { return lessonLayoutHitRect(LayoutHitKind::Pro, 10); }, nullptr},
        {"THE LAST THIRTY", nullptr,
         "Press GO TO 30. Program jumps to thirty seconds before the end.",
         "GO TO 10, 20 and 30 rehearse the end of a clip: the out-words, the last shot, the hand-back. Rehearse the landing, not the take-off.",
         "MAX HEADSPACE", "Th-th-thirty seconds of m-me left. Make them c-c-count. I always do.",
         [this, isInterview, programNow] {
           const MediaEngine* e = programNow();
           return lessonCueLive(isInterview) && e && e->duration() > 40.0 && e->position() >= e->duration() - 32.0;
         },
         [this] { proGoEndIn(30.0); },
         [this] { return lessonLayoutHitRect(LayoutHitKind::Pro, 14); }, nullptr},
        {"TOO FAST", nullptr,
         "PROGRAM side: press SPEED and type 0.5. Then press TAPE until it says KEEP PITCH.",
         "TAPE slows sound like a tape machine, deeper and darker. KEEP PITCH stretches the time and keeps the voice where it was: slow motion that still sounds like a person.",
         "MAX HEADSPACE", "S-s-slower. Now I sound like an a-a-anchor. A very handsome anchor.",
         [programNow] {
           const MediaEngine* e = programNow();
           return e && std::abs(e->playerSpeed() - 0.5) < 0.02 && !e->playerTapeMode();
         },
         [programNow] {
           if (MediaEngine* e = programNow()) e->setPlayerSpeed(0.5, false);
         },
         [this, programNow] {
           const MediaEngine* e = programNow();
           return lessonLayoutHitRect(LayoutHitKind::Pro, e && std::abs(e->playerSpeed() - 0.5) < 0.02 ? 43 : 42);
         }, nullptr},
        {"GOODNIGHT", "ESC",
         "Press END ALL, or Esc. Everything stops. I'll put your layout back, skapi.",
         "END ALL stops preview and program at once. It is your panic button; know where it is before you need it.",
         "MAX HEADSPACE", "G-g-goodnight. This has been the n-n-n-news. I have been m-m-me.", none, nullptr,
         [this] { return lessonLayoutHitRect(LayoutHitKind::Pro, 11); }, nullptr},
      };
      lessons_.push_back(std::move(l));
    }

    // ── Prof. Video: Layer styles (the glamour shot, with Miss Piggles) ──
    {
      LessonDef l;
      l.id = "styles";
      l.videoTrack = true;
      l.title = "The glamour shot";
      l.about = "Layer styles: a border, round corners, a drop shadow and a glow on a picture over another.";
      l.show = "The talk show, with Miss Piggles";
      l.setup = [this] {
        lessonAddCodeCue("The talk show set", lessonPictureExpr("talkshow"));
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        jumpSelectedCue();
        if (project_.decks.size() < 2) addDeck();
        lessonLayerSecondDeck();
        setFocusedDeckIndex(1);
        lessonAddCodeCue("Her portrait", lessonPictureExpr("portrait"));
        Deck& deck = focusedDeckMutable();
        if (!deck.cues.empty()) {
          Cue& c = deck.cues.back();
          c.outputScaleX = c.outputScaleY = 0.4f;
          c.outputOffsetX = 520.0f;
          c.outputOffsetY = -40.0f;
        }
        selectCueInDeck(1, 0, false, false);
        jumpSelectedCue();
        markProjectDirty();
      };
      auto isPortrait = [](const Cue& c) { return c.name == "Her portrait"; };
      auto portrait = [this, isPortrait]() -> Cue* {
        int d = -1;
        const int i = lessonFindCue(isPortrait, &d);
        return i < 0 ? nullptr : &project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(i)];
      };
      auto selectPortrait = [this, isPortrait] {
        int d = -1;
        const int i = lessonFindCue(isPortrait, &d);
        if (i < 0) return;
        setFocusedDeckIndex(d);
        selectCueInDeck(d, i, false, false);
        openInspectorSection(QuickAction::CueSectionStyleToggle);
      };
      // Turn it on, then +: the toggle row until it is on, then its number's +.
      auto styleTarget = [this](bool on, int kind, NumericParam param) {
        if (!on) return lessonQuickRect(QuickAction::StyleToggle, kind);
        const SDL_Rect inc = lessonQuickRect(QuickAction::NumericParamInc, static_cast<int>(param));
        return inc.w > 0 ? inc : lessonQuickRect(QuickAction::EditNumericParam, static_cast<int>(param));
      };
      l.steps = {
        {"HER CLOSE-UP", nullptr,
         "A talk show, skapi, a diva, and a portrait she calls an insult. Press START, quickly, before she sees it.",
         "Layer styles frame a picture over another: border, rounded corners, shadow, glow, bevel. A picture-in-picture with no frame looks pasted on; a frame makes it look placed.",
         "MISS PIGGLES", "A plain box? For moi? I have been framed. Badly.", none, nullptr, noTarget, nullptr},
        {"A FRAME", nullptr,
         "Her portrait is selected. STYLE section in the inspector: turn border on, then + on its width.",
         "Every style is a share of the picture's short side, not pixels, so it looks the same at 720p and 4K. Thin borders read as polish; thick ones read as a frame shop.",
         "MISS PIGGLES", "Gold. It should be gold. Everything near moi should be gold.",
         [portrait] { const Cue* c = portrait(); return c && c->layerStyle.border && c->layerStyle.borderSize > 0.0201; },
         [this, portrait] { if (Cue* c = portrait()) { c->layerStyle.border = true; c->layerStyle.borderSize = 0.04; markProjectDirty(); } },
         [portrait, styleTarget] { const Cue* c = portrait(); return c ? styleTarget(c->layerStyle.border, 0, NumericParam::StyleBorderSize) : SDL_Rect {}; },
         [selectPortrait] { selectPortrait(); }},
        {"SOFTER", nullptr,
         "Turn rounded corners on, then + on its radius, a few times. Be generous; she is watching.",
         "Rounded corners soften a hard edge and feel friendlier. At 50, a square becomes a circle: that is how you make a round guest window.",
         "MISS PIGGLES", "Round. Like a pearl. Like a halo. Like moi.",
         [portrait] { const Cue* c = portrait(); return c && c->layerStyle.rounded && c->layerStyle.radius > 0.1001; },
         [this, portrait] { if (Cue* c = portrait()) { c->layerStyle.rounded = true; c->layerStyle.radius = 0.2; markProjectDirty(); } },
         [portrait, styleTarget] { const Cue* c = portrait(); return c ? styleTarget(c->layerStyle.rounded, 3, NumericParam::StyleRadius) : SDL_Rect {}; },
         [selectPortrait] { selectPortrait(); }},
        {"A SHADOW", nullptr,
         "Turn drop shadow on, then + on its distance. Its angle, 45, drops it down and to the right.",
         "A shadow lifts the picture off the background, so the eye reads it as in front. Light from the top left, shadow to the bottom right: what the eye expects.",
         "MISS PIGGLES", "Every star casts a shadow. Mine has its own dressing room.",
         [portrait] { const Cue* c = portrait(); return c && c->layerStyle.shadow && c->layerStyle.shadowDistance > 0.0401; },
         [this, portrait] { if (Cue* c = portrait()) { c->layerStyle.shadow = true; c->layerStyle.shadowDistance = 0.06; markProjectDirty(); } },
         [portrait, styleTarget] { const Cue* c = portrait(); return c ? styleTarget(c->layerStyle.shadow, 1, NumericParam::StyleShadowDistance) : SDL_Rect {}; },
         [selectPortrait] { selectPortrait(); }},
        {"A GLOW", nullptr,
         "Turn outer glow on, then + on its size.",
         "Glow is light round the frame, good on dark backgrounds and for drawing the eye. Each of these numbers can take a ~ and breathe, gently, please.",
         "MISS PIGGLES", "Now it glows. As it always should have. As I always have.",
         [portrait] { const Cue* c = portrait(); return c && c->layerStyle.glow && c->layerStyle.glowSize > 0.0601; },
         [this, portrait] { if (Cue* c = portrait()) { c->layerStyle.glow = true; c->layerStyle.glowSize = 0.09; markProjectDirty(); } },
         [portrait, styleTarget] { const Cue* c = portrait(); return c ? styleTarget(c->layerStyle.glow, 2, NumericParam::StyleGlowSize) : SDL_Rect {}; },
         [selectPortrait] { selectPortrait(); }},
        {"HER BEST SIDE", nullptr,
         "Border, corners, shadow, glow. She approves, skapi, which has never happened before.",
         "Styles travel with the cue, so they fade, move and scale with it. Every number can be typed, so a second picture can match the first exactly.",
         "MISS PIGGLES", "Both sides are my best side. The camera simply has to choose.", none, nullptr, noTarget, nullptr},
      };
      lessons_.push_back(std::move(l));
    }

    // ── Dr. Pixel: The spoken countdown (count it aloud, the Countess) ───
    // Its setup is this computer's, not the show's: the lesson keeps the
    // operator's and gives it back when it ends (endLesson).
    {
      LessonDef l;
      l.id = "spoken";
      l.videoTrack = false;
      l.title = "Count it aloud";
      l.about = "The spoken countdown: the time left, said in your ear, while your eyes stay on the stage.";
      l.show = "The castle, with the Countess";
      l.setup = [this] {
        lessonAddCodeCue("The drawbridge", lessonPictureExpr("drawbridge"));
        Deck& deck = focusedDeckMutable();
        if (!deck.cues.empty()) deck.cues.back().stillDurationSeconds = 20.0;
        selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        markProjectDirty();
      };
      auto isDrawbridge = [](const Cue& c) { return c.name == "The drawbridge"; };
      l.steps = {
        {"THE CASTLE", nullptr,
         "A castle, skapi, a countess who counts everything, and a clip that ends whether you are looking or not. Press START.",
         "The spoken countdown says the time left out loud, so your eyes can stay on the stage, the talent, or the other screen, where they belong.",
         "THE COUNTESS", "I count bats. I count stairs. Tonight, my darling, I count seconds.", none, nullptr, noTarget,
         [this] { if (!lessonSpokenWas_) lessonSpokenWas_ = spokenSettings(); }},
        {"THE VOICE", nullptr,
         "MENU, Audio: the SPOKEN COUNTDOWN card. Pick a voice, then press Try it.",
         "It is set once for this computer, not saved in the show: your ears, your voice. Pick the numbers you want said; 10, 5, 3, 2, 1 is the classic floor manager's count.",
         "THE COUNTESS", "That voice. Such a lovely ten. Such a dramatic three.",
         [this] { return spokenTriesMade_ > lessonCount_; },
         [this] { trySpokenVoice(); },
         [this] {
           if (!settingsOpen_) return tutorialButtonRect("MENU");
           return settingsTab_ == 1 ? lessonSettingRect(kSettingsActionSpokenTry) : SDL_Rect {};
         },
         [this] {
           if (!lessonSpokenWas_) lessonSpokenWas_ = spokenSettings();
           lessonCount_ = spokenTriesMade_;
         },
         kSettingsActionSpokenTry},
        {"SWITCH IT ON", nullptr,
         "Close MENU. Above the monitor, click the SPOKEN chip until it says ON.",
         "Send it to the sound device you chose in its card: headphones, a talkback feed. Never the audience's speakers; they do not need to know how long is left.",
         "THE COUNTESS", "On. Like a candle in a crypt. Like a crypt in a candle. Whichever.",
         [this] { return spokenSettings().on; },
         [this] {
           settingsOpen_ = false;
           setSpokenOn(true);
         },
         [this] { return settingsOpen_ ? SDL_Rect {} : spokenBadgeRect_; }, nullptr},
        {"THE DRAWBRIDGE", "ENTER",
         "TAKE 'The drawbridge' and listen near the end: ten, five, four, three, two, one.",
         "Each number lands as the time left passes it. Pause and it waits; play faster and it keeps up; trim the end and it counts to the new one.",
         "THE COUNTESS", "Five! Five seconds! Ha! Three! Magnificent. One! Thunder, please.",
         [this] { return spokenNumbersSaid_ > lessonCount_; },
         [this, isDrawbridge] {
           lessonTake(isDrawbridge);
           if (MediaEngine* e = focusedMediaEngine()) {
             e->seek(9.0);   // to just before "ten"
             e->play();      // the lesson's take cues it up; a count needs it running
           }
         },
         [this, isDrawbridge] { return lessonTakeTarget(isDrawbridge); },
         [this] { lessonCount_ = spokenNumbersSaid_; }},
        {"COUNTED", nullptr,
         "A voice, a switch, and not one second sneaking past you, skapi.",
         "A countdown in your ear is how floor managers and stage managers run tight shows. Now the desk does it for you.",
         "THE COUNTESS", "One drawbridge. Zero problems. Infinite satisfaction. Ha!", none, nullptr, noTarget, nullptr},
      };
      lessons_.push_back(std::move(l));
    }
  }

  // ── The face drops in (plain lessons only) ───────────────────────────────
  //
  // James, 2026-11-05 (board question 4: "yes, and maybe in the lessons
  // without themes"). Now and then the desk's own face pops into a corner
  // with something to say about how Deckboy is being run. Only in a lesson
  // with no show, so it never talks over a guest.
  Uint64 faceDropUntilMs_ = 0;
  std::string faceDropLine_;
  int faceDrops_ = 0;

  bool lessonIsPlain() const {
    const LessonDef* def = tutorial_.active && tutorial_.lesson > 0 ? lessonDef(tutorial_.lesson - 1) : nullptr;
    return def && (!def->show || !*def->show);
  }

  void faceDropIn(const std::string& line) {
    if (!lessonIsPlain()) return;
    faceDropLine_ = line;
    faceDropUntilMs_ = SDL_GetTicks() + 5200;
    ++faceDrops_;
  }

  void renderFaceDropIn(int width, int /*height*/) {
    if (!lessonIsPlain() || SDL_GetTicks() >= faceDropUntilMs_) return;
    const int w = std::min(uiScaled(340), width / 3);
    const int pad = uiScaled(10);
    const int faceH = uiScaled(130);
    const auto lines = codeWrapText(fontBase_, lessonText(faceDropLine_), w - pad * 2);
    const int lineH = textLineHeight(fontBase_);
    const int h = pad + faceH + static_cast<int>(lines.size()) * lineH + pad;
    // Slides down from the top-right corner, and back up at the end.
    const Uint64 left = faceDropUntilMs_ - SDL_GetTicks();
    const double in = std::clamp((5200.0 - static_cast<double>(left)) / 300.0, 0.0, 1.0);
    const double out = std::clamp(static_cast<double>(left) / 300.0, 0.0, 1.0);
    const int y = uiScaled(8) - static_cast<int>((1.0 - std::min(in, out)) * (h + uiScaled(16)));
    const SDL_Rect box {width - w - uiScaled(12), y, w, h};
    Primitives::drawFramedPanel(controlRenderer_, box, pal.deep, pal.deep, pal.light);
    // The face with nothing of its own to say; the line goes underneath,
    // wrapped, so a long one is read whole.
    drawStartupMascot(SDL_Rect {box.x + pad, box.y + pad, box.w - pad * 2, faceH}, animationNow_, "");
    int ty = box.y + pad + faceH;
    for (const auto& text : lines) {
      drawTextSafe(controlRenderer_, fontBase_, SDL_Rect {box.x + pad, ty, box.w - pad * 2, lineH}, text, pal.light);
      ty += lineH;
    }
  }

  // ── Running one ──────────────────────────────────────────────────────────

  // Starts a lesson, or says why not.
  // RESTART on a lesson card (James, 2026-11-16: "an option to restart a
  // lesson would be great"): leave it, forget the step it was at, and begin it
  // again, which builds a fresh practice show (beginLesson rebuilds whenever
  // there is no step to resume).
  void restartLesson() {
    if (!tutorial_.active || tutorial_.lesson <= 0) return;
    const int index = tutorial_.lesson - 1;
    const LessonDef* def = lessonDef(index);
    if (!def) return;
    const std::string id = def->id;
    endTutorial(false);
    LessonsProgress p = readLessonsProgress();
    p.at.erase(id);
    writeLessonsProgress(p);
    beginLesson(index);
  }

  bool beginLesson(int index, std::string* why = nullptr) {
    auto refuse = [&](const std::string& reason) {
      if (why) *why = reason;
      triggerToast("lesson: " + reason, ToastKind::Warning, kToastReadableMs);
      return false;
    };
    const LessonDef* def = lessonDef(index);
    if (!def) return refuse("there is no such lesson");
    if (tutorial_.active) return refuse("finish or leave the lesson you are in first");
    if (bugSwat_.active) return refuse("leave Bug Swat first");
    lessonsListOpen_ = false;
    if (def->game) return beginBugSwat(why);
    TutorialState next;
    DeskLoan loan;
    std::string reason;
    if (!lendDesk(loan, reason)) return refuse(reason);
    next.returnTo = loan.returnTo;
    next.outputsWere = loan.outputsWere;
    next.dimmerWas = loan.dimmerWas;
    // A power-up from before this lesson is not this lesson's to joke about.
    lessonEvolveSeen_ = superDeckboyEvolveAt_;
    lessonQuipUntilMs_ = 0;
    const fs::path practice = lessonPracticeFile(*def);
    LessonsProgress progress = readLessonsProgress();
    int step = 0;
    const auto at = progress.at.find(def->id);
    std::error_code ec;
    // A practice show from before practiceVersion existed counts as 1.
    const auto built = progress.practice.find(def->id);
    const int builtFor = built != progress.practice.end() ? built->second : 1;
    if (at != progress.at.end() && at->second > 0 && builtFor >= def->practiceVersion &&
        fs::exists(practice, ec)) {
      openProjectFromPath(practice);
      if (!fs::equivalent(currentProjectFile_, practice, ec) || ec) {
        handDeskBack(loan);
        return refuse("the practice show would not open");
      }
      step = std::clamp(at->second, 0, static_cast<int>(def->steps.size()) - 1);
    } else {
      if (!startNewShow(false)) {
        handDeskBack(loan);
        return refuse("could not start the practice show");
      }
      currentProjectFile_ = practice;
      // Practice senders have their own network names, just as their show
      // files have their own paths. Keep the namespace stable on resume and
      // separate for each state directory (including isolated test runs).
      const std::string ndiNamespace = "Deckboy Lesson - " + std::string(def->id) + " - " +
                                       std::to_string(fs::hash_value(practice));
      for (std::size_t i = 0; i < project_.outputs.size(); ++i) {
        OutputTarget& output = project_.outputs[i];
        output.ndiSourceName = ndiNamespace + " - " + std::to_string(i + 1);
        output.ndiKeySourceName = output.ndiSourceName + " Key";
      }
      if (def->setup) def->setup();
      if (!saveProjectNow(false)) {
        handDeskBack(loan);
        return refuse("could not write the practice show to " + practice.parent_path().string());
      }
      LessonsProgress p = readLessonsProgress();
      p.practice[def->id] = def->practiceVersion;
      p.at.erase(def->id);
      writeLessonsProgress(p);
    }
    dressPracticeLikeDesk(loan);
    // The monitor's view (PROGRAM, SCOPES, BOTH) and a scope shown alone are
    // the desk's, not the show's: kept, and given back at the end. After the
    // scopes lesson the desk stayed in BOTH, and so did the next lessons.
    if (!lessonMonitorWas_) lessonMonitorWas_ = std::make_pair(monitorView_, scopesBig_);
    monitorView_ = MonitorView::Program;
    scopesBig_ = -1;
    if (def->layout) {
      if (!lessonLayoutWas_) lessonLayoutWas_ = project_.deskLayout;
      project_.deskLayout = def->layout;
      operatorEditMode_ = false;
    }
    showStartupDialog_ = false;
    showSplashOverlay_ = false;
    settingsOpen_ = false;
    tutorial_ = next;
    tutorial_.active = true;
    tutorial_.lesson = index + 1;
    enterTutorialStep(step);
    triggerToast(deckboy::core::i18n::format("lesson: {1}. Esc leaves, and it picks up here next time",
                                             {deckboy::core::i18n::translate(def->title)}),
                 ToastKind::Help);
    return true;
  }

  // From enterTutorialStep: the step's own setup, and where the lesson is.
  void enterLessonStep() {
    const LessonDef* def = lessonDef(tutorial_.lesson - 1);
    if (!def) return;
    LessonsProgress p = readLessonsProgress();
    p.at[def->id] = tutorial_.step;
    writeLessonsProgress(p);
    if (const LessonStep* s = currentLessonStep()) {
      if (s->skip && s->skip() && tutorial_.step + 1 < tutorialStepCount()) {
        if (s->showMe) s->showMe();
        triggerToast("playlist 2 is ready: you built one in the magic show", ToastKind::Help);
        enterTutorialStep(tutorial_.step + 1);
        return;
      }
      if (s->enter) s->enter();
    }
    // The face drops in on the second step and on the one before the end.
    static const char* kHello[] = {
      "Psst. It's me, the desk. I'll be watching. Supportively.",
      "Hi! I'm the one doing all of this, by the way.",
      "Ctrl+D opens the DASH. I'm just saying.",
    };
    static const char* kNearly[] = {
      "Nearly there. I can feel it in my pixels.",
      "You're good at this. I can tell. I'm the one doing it.",
      "Every click, I heard. Every single one.",
    };
    const int count = tutorialStepCount();
    if (tutorial_.step == 1) faceDropIn(kHello[faceDrops_ % 3]);
    else if (count > 3 && tutorial_.step == count - 2) faceDropIn(kNearly[faceDrops_ % 3]);
  }

  // A target on the settings page's scrolled Video Outputs content.
  bool lessonRectInSettingsVideo(const SDL_Rect& r) const {
    const SDL_Rect& v = settingsVideoViewport_;
    return settingsOpen_ && settingsTab_ == 3 && v.w > 0 && r.w > 0 && r.x >= v.x && r.x + r.w <= v.x + v.w;
  }
  bool lessonRectInsideSettingsVideo(const SDL_Rect& r) const {
    const SDL_Rect& v = settingsVideoViewport_;
    return r.y >= v.y && r.y + r.h <= v.y + v.h;
  }

  // A target in the inspector's column: in its scrolled viewport, or not.
  bool lessonRectInInspectorColumn(const SDL_Rect& r) const {
    const SDL_Rect& v = cueSettingsViewportRect_;
    if (v.w <= 0 || r.w <= 0 || r.x < v.x || r.x + r.w > v.x + v.w) return false;
    // The bars' own buttons (MENU, DASH...) sit straight below the inspector
    // and are never scrolled. Counted as inspector rows, they looked
    // scrolled out and lost their pointer: twelve steps in eight lessons
    // pointed at nothing (2026-11-07).
    for (const auto& button : buttons_) {
      if (SDL_RectsEqual(&button.rect, &r)) return false;
    }
    return true;
  }

  void serviceLesson() {
    // Clicking all round the lit control: the face has something to say.
    if (tutorial_.missClicks == 3 && SDL_GetTicks() >= faceDropUntilMs_) {
      faceDropIn("The glowing one. I can see it from here. It's glowing for you.");
      ++tutorial_.missClicks;
    }
    if (superDeckboyEvolveAt_ != 0 && superDeckboyEvolveAt_ != lessonEvolveSeen_) {
      lessonEvolveSeen_ = superDeckboyEvolveAt_;
      ++lessonQuips_;
      lessonQuipUntilMs_ = SDL_GetTicks() + 6000;
    }
    const LessonStep* s = currentLessonStep();
    if (s && s->done && s->done()) {
      advanceTutorial();
      return;
    }
    // The control a step is about can sit below the inspector's fold (the
    // MASK section under a tall CODE one). Bring it into view, a few frames
    // at most, then leave the scroll to the operator -- as part one does.
    const SDL_Rect target = s && s->target ? s->target() : SDL_Rect {};
    if (lessonRectInInspectorColumn(target) && !tutorialRectInsideInspector(target) && tutorial_.inspectorNudges < 12) {
      const SDL_Rect& v = cueSettingsViewportRect_;
      const int margin = uiScaled(24);
      const int delta = target.y + target.h > v.y + v.h ? (target.y + target.h) - (v.y + v.h) + margin
                                                         : target.y - v.y - margin;
      cueSettingsScroll_ = std::clamp(cueSettingsScroll_ + delta, 0, std::max(0, cueSettingsScrollMax_));
      ++tutorial_.inspectorNudges;
    }
    // A settings control not on screen yet: page down until it registers,
    // and from the bottom start again at the top. Paging only down never
    // found a control ABOVE the view: the step before TWO SOFT EDGES leaves
    // Geometry scrolled to WARP, below EDGE BLEND (2026-11-07).
    if (s && s->seekSetting && settingsOpen_ && settingsTab_ == 3 && lessonSettingRect(s->seekSetting).w == 0 &&
        tutorial_.inspectorNudges < 24) {
      if (settingsVideoScroll_ < settingsVideoScrollMax_) {
        settingsVideoScroll_ = std::min(settingsVideoScrollMax_,
                                        settingsVideoScroll_ + std::max(uiScaled(60), settingsVideoViewport_.h / 2));
      } else {
        settingsVideoScroll_ = 0;
      }
      ++tutorial_.inspectorNudges;
    }
    // The same for a control further down a settings page (warp edit sits
    // below EDGE BLEND and MATTE on Geometry).
    if (lessonRectInSettingsVideo(target) && !lessonRectInsideSettingsVideo(target) && tutorial_.inspectorNudges < 24) {
      const SDL_Rect& v = settingsVideoViewport_;
      const int margin = uiScaled(24);
      const int delta = target.y + target.h > v.y + v.h ? (target.y + target.h) - (v.y + v.h) + margin
                                                         : target.y - v.y - margin;
      settingsVideoScroll_ = std::clamp(settingsVideoScroll_ + delta, 0, std::max(0, settingsVideoScrollMax_));
      ++tutorial_.inspectorNudges;
    }
  }

  void lessonShowMe() {
    const LessonStep* s = currentLessonStep();
    if (!s || !s->showMe) {
      advanceTutorial();
      return;
    }
    s->showMe();
  }

  SDL_Rect lessonTargetRect() const {
    const LessonStep* s = currentLessonStep();
    // INTO THE OPEN MENU: a card that says "SOURCE, then Stage Timer" points
    // at Stage Timer once the menu is open, wherever it sits in it. It
    // pointed at SOURCE only, so a reshuffled menu (Surf, the sections and
    // balanced columns of 0.99.431) left the reader hunting (James 12-09).
    if (s && s->pixel && contextMenuOpen_) {
      const std::string said = s->pixel;
      SDL_Rect best {};
      std::size_t bestLen = 0;
      for (const auto& item : contextItems_) {
        if (item.rect.w <= 0 || !item.action) continue;
        std::string name = trim(item.label);
        const std::size_t paren = name.find(" (");
        if (paren != std::string::npos) name = name.substr(0, paren);
        if (name.size() < 3 || name.size() <= bestLen) continue;
        if (said.find("then " + name) != std::string::npos) {
          best = item.rect;
          bestLen = name.size();
        }
      }
      if (bestLen) return best;
    }
    const SDL_Rect r = s && s->target ? s->target() : SDL_Rect {};
    // Not pointed at while it is scrolled out of the inspector's view.
    if (lessonRectInInspectorColumn(r) && !tutorialRectInsideInspector(r)) return SDL_Rect {};
    if (lessonRectInSettingsVideo(r) && !lessonRectInsideSettingsVideo(r)) return SDL_Rect {};
    return r;
  }

  void endLesson(bool finished) {
    const LessonDef* def = lessonDef(tutorial_.lesson - 1);
    tutorial_.active = false;
    closeDropdown(false);
    if (def && finished) markLessonDone(def->id);
    if (projectDirty_ && project_.loadedCleanly && !soakMode_) saveProjectNow(false);
    if (screensOpen_) setScreensVisible(false);
    warpEditMode_ = false;
    if (drawEditor_.open) openDrawEditor(false);
    if (maskEditor_.open) openMaskEditor(false);
    lessonMonitorOutput_ = -1;
    if (lessonMonitorWas_) {
      monitorView_ = lessonMonitorWas_->first;
      scopesBig_ = lessonMonitorWas_->second;
      lessonMonitorWas_.reset();
    }
    // The desk layout is this computer's too.
    if (lessonLayoutWas_) {
      project_.deskLayout = *lessonLayoutWas_;
      lessonLayoutWas_.reset();
    }
    // The spoken countdown is this computer's: its lesson gives it back.
    if (lessonSpokenWas_) {
      spokenSettings() = *lessonSpokenWas_;
      saveSpokenSettings();
      lessonSpokenWas_.reset();
    }
    stopAllDecksForLesson();
    handDeskBack({tutorial_.returnTo, tutorial_.outputsWere, tutorial_.dimmerWas});
    tutorial_.lesson = 0;
    if (finished) {
      lessonsListOpen_ = true;
      triggerToast(std::string("lesson done: ") + (def ? def->title : "") + ". Your show is back", ToastKind::Help);
    } else {
      triggerToast("lesson paused - MENU > LESSONS picks up where you left off", ToastKind::Help);
    }
  }

  // ── The list ─────────────────────────────────────────────────────────────

  void openLessonsList() {
    if (tutorial_.active || bugSwat_.active) return;
    const LessonsProgress p = readLessonsProgress();
    lessonsTrackVideo_ = p.trackVideo;
    settingsOpen_ = false;
    lessonsListOpen_ = true;
  }

  bool handleLessonsListClick(int x, int y) {
    if (!lessonsListOpen_) return false;
    if (pointInRect(x, y, lessonsCloseRect_) || !pointInRect(x, y, lessonsCardRect_)) {
      lessonsListOpen_ = false;
    } else if (pointInRect(x, y, lessonsPixelTabRect_)) {
      chooseLessonsTrack(false);
      playUiSound(UiSoundEffect::Navigate);
    } else if (pointInRect(x, y, lessonsVideoTabRect_)) {
      chooseLessonsTrack(true);
      playUiSound(UiSoundEffect::Navigate);
    } else if (pointInRect(x, y, lessonsBasicsRect_)) {
      lessonsListOpen_ = false;
      beginTutorial();
    } else {
      for (const auto& [rect, index] : lessonsRowRects_) {
        if (pointInRect(x, y, rect)) {
          beginLesson(index);
          break;
        }
      }
    }
    return true;
  }

  bool handleLessonsListKey(SDL_Keycode key) {
    if (!lessonsListOpen_) return false;
    if (key == SDLK_ESCAPE) lessonsListOpen_ = false;
    return true;
  }

  void renderLessonsList(int width, int height) {
    if (!lessonsListOpen_) return;
    const auto& defs = lessonDefs();
    const LessonsProgress progress = readLessonsProgress();
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(controlRenderer_, 6, 22, 6, 170);
    SDL_FRect all {0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)};
    SDL_RenderFillRect(controlRenderer_, &all);
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);

    TTF_Font* titleFont = fontPixelSmall_ ? fontPixelSmall_ : fontSmall_;
    const int pad = uiScaled(14);
    const int cardW = std::min(width - uiScaled(32), uiScaled(820));
    const int tabH = uiScaled(72);
    const int rowH = uiScaled(54);
    const int lineH = textLineHeight(fontBase_);
    std::vector<int> rows;
    for (int i = 0; i < static_cast<int>(defs.size()); ++i) {
      if (defs[static_cast<std::size_t>(i)].videoTrack == lessonsTrackVideo_) rows.push_back(i);
    }
    const std::string intro = lessonsTrackVideo_
      ? "PROF. VIDEO:  The signal: what the picture is made of, and how to bend it. Pick a lesson."
      : "DR. PIXEL:  Running the show, skapi. Fast hands, calm face. Pick a lesson.";
    const auto introLines = codeWrapText(fontBase_, lessonText(intro), cardW - pad * 2);
    const int headH = std::max(uiScaled(22), textLineHeight(titleFont));
    const int buttonH = uiScaled(40);
    const int cardH = pad + headH + uiScaled(10) + tabH + uiScaled(10) + static_cast<int>(introLines.size()) * lineH +
                      uiScaled(10) + static_cast<int>(rows.size()) * (rowH + uiScaled(6)) + uiScaled(8) + buttonH + pad;
    const SDL_Rect card {(width - cardW) / 2, std::max(uiScaled(8), (height - cardH) / 2), cardW, cardH};
    lessonsCardRect_ = card;
    Primitives::drawFramedPanel(controlRenderer_, card, pal.shellInner, pal.deep, pal.light);
    int y = card.y + pad;
    drawTextSafe(controlRenderer_, titleFont, SDL_Rect {card.x + pad, y, cardW - pad * 2, headH},
                 lessonText("LESSONS  -  PART TWO  -  WHO DO YOU FOLLOW?"), pal.inkSoft);
    y += headH + uiScaled(10);

    // The two teachers, as tabs. The one followed is lit.
    const int tabW = (cardW - pad * 2 - uiScaled(10)) / 2;
    for (int t = 0; t < 2; ++t) {
      const bool video = t == 1;
      const bool lit = video == lessonsTrackVideo_;
      const SDL_Rect tab {card.x + pad + t * (tabW + uiScaled(10)), y, tabW, tabH};
      (video ? lessonsVideoTabRect_ : lessonsPixelTabRect_) = tab;
      Primitives::drawFramedPanel(controlRenderer_, tab, lit ? pal.light : pal.tile, pal.deep, pal.mid);
      const int portrait = tabH - uiScaled(12);
      drawTutorialPortrait(SDL_Rect {tab.x + uiScaled(6), tab.y + uiScaled(6), portrait, portrait}, !video, false);
      const SDL_Color ink = lit ? pal.deep : pal.fg;
      const int tx = tab.x + portrait + uiScaled(16);
      drawTextSafe(controlRenderer_, fontBase_, SDL_Rect {tx, tab.y + uiScaled(10), tab.w - (tx - tab.x) - uiScaled(6), lineH},
                   video ? "FOLLOW PROF. VIDEO" : "FOLLOW DR. PIXEL", ink);
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect {tx, tab.y + uiScaled(12) + lineH, tab.w - (tx - tab.x) - uiScaled(6), textLineHeight(fontSmall_)},
                   video ? "the signal" : "running the show", ink);
    }
    y += tabH + uiScaled(10);
    for (const auto& text : introLines) {
      drawTextSafe(controlRenderer_, fontBase_, SDL_Rect {card.x + pad, y, cardW - pad * 2, lineH}, text, pal.fg);
      y += lineH;
    }
    y += uiScaled(10);

    lessonsRowRects_.clear();
    for (int index : rows) {
      const LessonDef& def = defs[static_cast<std::size_t>(index)];
      const SDL_Rect row {card.x + pad, y, cardW - pad * 2, rowH};
      lessonsRowRects_.push_back({row, index});
      Primitives::drawFramedPanel(controlRenderer_, row, pal.tile, pal.deep, pal.mid);
      const bool done = progress.done.count(def.id) > 0;
      const bool started = !done && progress.at.count(def.id) > 0 && progress.at.at(def.id) > 0;
      const char* tag = done ? "DONE" : started ? "PICK UP" : "NEW";
      const int chipW = measuredTextWidth(titleFont, tag) + uiScaled(20);
      const SDL_Rect chip {row.x + row.w - chipW - uiScaled(10), row.y + (rowH - uiScaled(26)) / 2, chipW, uiScaled(26)};
      Primitives::fillRect(controlRenderer_, chip, done ? pal.light : SDL_Color {255, 220, 0, 255});
      drawCenteredText(controlRenderer_, titleFont, tag, SDL_Color {15, 56, 15, 255}, chip);
      const int textW = chip.x - row.x - uiScaled(20);
      drawTextSafe(controlRenderer_, fontBase_, SDL_Rect {row.x + uiScaled(10), row.y + uiScaled(6), textW, lineH},
                   lessonText(def.title) + (def.show && *def.show ? std::string("   -   ") + lessonText(def.show) : std::string()),
                   pal.fg);
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect {row.x + uiScaled(10), row.y + uiScaled(8) + lineH, textW, textLineHeight(fontSmall_)},
                   def.about, pal.fgSoft);
      y += rowH + uiScaled(6);
    }
    y += uiScaled(2);

    auto button = [&](SDL_Rect& out, int right, const char* label) {
      const int w = std::max(uiScaled(96), measuredTextWidth(fontBase_, label) + uiScaled(28));
      out = SDL_Rect {right - w, y, w, buttonH};
      Primitives::drawFramedPanel(controlRenderer_, out, pal.dark, pal.deep, pal.mid);
      drawCenteredText(controlRenderer_, fontBase_, label, pal.light, out);
      return out.x;
    };
    int right = card.x + cardW - pad;
    right = button(lessonsCloseRect_, right, "CLOSE (Esc)") - uiScaled(10);
    button(lessonsBasicsRect_, right, "PART ONE: THE BASICS");
  }

  // ── LESSONS over the wire ────────────────────────────────────────────────
  // LESSONS [LIST|OPEN|CLOSE|START <id>|TRACK PIXEL|VIDEO|STATUS]
  void handleLessonsCommand(const std::vector<std::string>& parts) {
    const std::string arg = parts.size() > 1 ? toUpper(parts[1]) : std::string("OPEN");
    if (arg == "OPEN") {
      if (tutorial_.active || bugSwat_.active) {
        failRemoteCommand("LESSONS: a lesson is running");
        return;
      }
      openLessonsList();
    } else if (arg == "CLOSE") {
      lessonsListOpen_ = false;
    } else if (arg == "START") {
      const int index = parts.size() > 2 ? lessonIndex(toLower(parts[2])) : -1;
      if (index < 0) {
        std::string ids;
        for (const auto& def : lessonDefs()) ids += (ids.empty() ? "" : ", ") + std::string(def.id);
        failRemoteCommand("LESSONS START: expected one of " + ids);
        return;
      }
      std::string why;
      if (!beginLesson(index, &why)) {
        failRemoteCommand("LESSONS START: " + why);
        return;
      }
    } else if (arg == "TRACK") {
      const std::string who = parts.size() > 2 ? toUpper(parts[2]) : std::string();
      if (who != "PIXEL" && who != "VIDEO") {
        failRemoteCommand("LESSONS TRACK: PIXEL or VIDEO");
        return;
      }
      chooseLessonsTrack(who == "VIDEO");
    } else if (arg == "VOICE") {
      const std::string which = parts.size() > 2 ? toUpper(parts[2]) : std::string();
      const int v = which == "CHIP" ? 0 : (which == "WORDS" || which == "EXPERIMENTAL") ? 1
                  : which == "SOUNDS" ? 3 : which == "OFF" ? 2 : -1;
      if (v < 0) {
        failRemoteCommand("LESSONS VOICE: CHIP, WORDS, SOUNDS or OFF");
        return;
      }
      setLessonVoice(v);
    } else if (arg == "SONG") {
      // Caroline's song in the Datamosh lesson: playing or why not, where, and
      // how far from the reel's own clock (tools/check_lessons.py --song).
      remoteCommandDetail_ = carolineSongStatus();
      return;
    } else if (arg != "LIST" && arg != "STATUS") {
      failRemoteCommand("LESSONS: expected OPEN, CLOSE, START <id>, TRACK PIXEL|VIDEO, VOICE CHIP|WORDS|SOUNDS|OFF, LIST or STATUS");
      return;
    }
    const LessonsProgress p = readLessonsProgress();
    std::string list;
    for (const auto& def : lessonDefs()) {
      const char* state = p.done.count(def.id) ? "done" : p.at.count(def.id) && p.at.at(def.id) > 0 ? "started" : "new";
      list += (list.empty() ? "" : " ") + std::string(def.id) + ":" + state;
    }
    const LessonDef* running = tutorial_.active && tutorial_.lesson > 0 ? lessonDef(tutorial_.lesson - 1) : nullptr;
    remoteCommandDetail_ = std::string("open=") + (lessonsListOpen_ ? "1" : "0") +
                           " track=" + (lessonsTrackVideo_ ? "video" : "pixel") +
                           " running=" + (running ? running->id : "none") + " " + list;
  }
