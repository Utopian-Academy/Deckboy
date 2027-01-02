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
// The data stands in three files included here where it used to be:
// app_lesson_pictures.ipp (the practice shows' pictures),
// app_lesson_guests.ipp (the guests' faces) and app_lesson_scripts.ipp
// (every lesson's steps).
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
           lessonsCloseRect_ {}, lessonsPocketRect_ {};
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
    loadKarasoka();
    LessonsProgress p = readLessonsProgress();
    p.done.insert(id);
    p.at.erase(id);
    writeLessonsProgress(p);
    karasokaCheckAwards();
  }

  // THE NAPKIN (James, 2026-11-15: two "EXTREMELY DIFFICULT TO UNLOCK" splash
  // panels). A rakia poured in the tour and in every lesson but the game
  // makes act three Rat Dad's napkin: a riddle whose answer, typed on the
  // About page, opens the sealed panels (unsealPanels). Secret like the
  // rakia: never in CHANGES, the manual or the site.
  void noteRakiaGlass() {
    loadKarasoka();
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
    karasokaCheckAwards();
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

  // The tracker lesson works on pattern 00: the page there, the music
  // stopped (it followed the song on past 00), the cursor on the Tune channel.
  // The mixer lesson works on pattern 01, the first with the bass in it.
  void lessonTrackerToPattern(int pattern, int row, int ch) {
    if (musicPlaying()) musicStop();
    musicPattern_ = pattern;
    musicOrderPos_ = pattern;   // the Collage plays its patterns in order
    musicRow_ = row;
    musicCh_ = ch;
  }
  void lessonTrackerToPatternZero(int row) { lessonTrackerToPattern(0, row, 0); }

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

#include "app_lesson_pictures.ipp"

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

#include "app_lesson_guests.ipp"

#include "app_lesson_scripts.ipp"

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
    karasoka_.consideredThisLesson.fill(false);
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
    maybeKarasokaInvite();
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
    // The tracker lesson's song: the music engine plays a copy of the show's
    // song, and the practice show is about to be handed back.
    musicStop();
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
    loadKarasoka();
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
    } else if (karasoka_.inviteAnswer == 2 && karasoka_.starterGranted &&
               pointInRect(x, y, lessonsPocketRect_)) {
      openKarasoka();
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
    coverHoverTips();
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
    const int buttonH = uiScaled(40);
    const bool showPocket = karasoka_.inviteAnswer == 2 && karasoka_.starterGranted;
    const int pocketW = showPocket ? std::min(cardW / 3, std::max(uiScaled(96),
      measuredTextWidth(fontBase_, "Card Pocket") + uiScaled(28))) : 0;
    const int headH = std::max(std::max(uiScaled(22), textLineHeight(titleFont)), showPocket ? buttonH : 0);
    const int cardH = pad + headH + uiScaled(10) + tabH + uiScaled(10) + static_cast<int>(introLines.size()) * lineH +
                      uiScaled(10) + static_cast<int>(rows.size()) * (rowH + uiScaled(6)) + uiScaled(8) + buttonH + pad;
    const SDL_Rect card {(width - cardW) / 2, std::max(uiScaled(8), (height - cardH) / 2), cardW, cardH};
    lessonsCardRect_ = card;
    Primitives::drawFramedPanel(controlRenderer_, card, pal.shellInner, pal.deep, pal.light);
    int y = card.y + pad;
    drawTextSafe(controlRenderer_, titleFont, SDL_Rect {card.x + pad, y, cardW - pad * 2 - pocketW, headH},
                 lessonText("LESSONS  -  PART TWO  -  WHO DO YOU FOLLOW?"), pal.inkSoft);
    lessonsPocketRect_ = {};
    if (showPocket) {
      // Keep the unlocked entry in view even when the lesson list is taller
      // than the window. The hidden state has no button or hit target.
      lessonsPocketRect_ = {card.x + cardW - pad - pocketW, y, pocketW, buttonH};
      Primitives::drawFramedPanel(controlRenderer_, lessonsPocketRect_, pal.dark, pal.deep, pal.mid);
      drawCenteredText(controlRenderer_, fontBase_, "Card Pocket", pal.light, lessonsPocketRect_);
    }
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
    right = button(lessonsBasicsRect_, right, "PART ONE: THE BASICS") - uiScaled(10);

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
