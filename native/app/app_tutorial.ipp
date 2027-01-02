// ============================================================================
// app_tutorial.ipp — LEARN THE BASICS: the nine-step guided tour.
//
// Approved by James 2026-10-23 (design canvas "Deckboy tutorial", boards Main,
// Startup, StepOutput, StepTake, Finish, Teacher). Taught by a double act:
// Dr. Pixel and Professor Video take a line each per step.
//
// Four rules, all from the approved design:
//
//   - IT RUNS IN A PRACTICE SHOW. The operator's own show is saved first and
//     reopened when the tour ends; the practice show is its own file in the
//     state folder, so nothing the tour does can touch the real one.
//   - IT NEVER MOVES ON BY ITSELF. Each step watches for the REAL action (an
//     output that is on, a cue in the playlist, a take, a crossfade that ran,
//     a save) and only then advances. No timers.
//   - SHOW ME does the step for you; SKIP passes it; EXIT (or Esc) leaves.
//   - IT RESUMES. The step is written to the state folder, so the next LEARN
//     THE BASICS picks up where the last one stopped.
//
// The pointer is a dimmed window with a hole cut round the one control the
// step is about. The dimming is drawn, not modal: every control still works,
// because the tour is waiting for the operator to use them.
//
// Part of class App — included inside the class body in main.cpp.
// ============================================================================

  struct TutorialState {
    bool active = false;
    int step = 0;
    // 0 is part one, LEARN THE BASICS; n is part two's lesson n-1
    // (app_lessons.ipp), which runs on this same card.
    int lesson = 0;
    fs::path returnTo;          // the operator's show, reopened at the end
    // The desk as the operator left it, put back when the tour hands it back:
    // which outputs were on (and fullscreen), and whether BLACK was.
    struct OutputWas { bool on = false; bool fullscreen = false; };
    std::vector<OutputWas> outputsWere;
    double dimmerWas = 1.0;
    std::size_t cueBaseline = 0;
    int saveBaseline = 0;
    bool tabNudged = false;     // MENU opened on the outputs tab once
    int inspectorNudges = 0;    // frames spent scrolling the transition row into view
    // THE CROSSFADE STEP watches what the operator did, not an engine flag:
    // the cue that was live when it began, and the crossfade time the next
    // TAKE carried. transitionRunning() missed every playing video (the
    // outgoing clip moves to a tail engine and the new one has no texture to
    // fade from) and every hardware-decoded one, so step 6 waited for ever
    // with the second clip on screen (audit 2026-10-30, T6-01).
    std::string crossfadeFrom;       // the live cue's id; empty: nothing live yet
    double crossfadeSeconds = 0.0;   // the pending TAKE's crossfade, as last seen
    bool crossfadeWasCut = false;    // the last change was a cut, not a crossfade
    int missClicks = 0;         // clicks that hit nothing the step wanted
    // ONE SCREEN: OUTPUT ON fills the screen the desk is on, card and all.
    // The output that did it, held until a key or a click gives the desk
    // back; then the teachers get to talk about it for one step.
    int deskEatenOutput = -1;
    bool deskJoke = false;
    int deskEatenWhy = 0;       // TutorialDeskEaten: what the caption and the joke say
    // THE SCREENS, as last seen (tutorialScreens), so a screen plugged in,
    // pulled out or switched to mirrored mid-tour is noticed and answered.
    int screensSeen = -1;
    bool screensSeenMirrored = false;
    Uint64 screenLostMs = 0;    // when one went away: the desk eaten soon after says why
    std::string screenNote;     // Dr. Pixel's answer to a change, for a few seconds
    Uint64 screenNoteUntilMs = 0;
    // A tour resumed past the output step with the output off goes back to
    // that step first; this is the step it returns to once the output is on.
    int resumeAt = -1;
    Uint64 praiseUntilMs = 0;
    int praiseIndex = 0;
    SDL_Rect cardRect {};
    SDL_Rect showMeRect {};
    SDL_Rect voiceRect {};    // VOICE: CHIP / EXPERIMENTAL / OFF, bottom left
    SDL_Rect restartRect {};  // RESTART: the lesson again from its first card
    std::vector<SDL_Rect> dotRects;   // the progress dots: a click goes to that step
    SDL_Rect skipRect {};
    SDL_Rect exitRect {};
    SDL_Rect targetRect {};
    // The teachers talk: each line is said aloud once (tutorialBabble), the
    // speaker's mouth moving while it is, and a click on the Professor is
    // the joke (drawTutorialPortrait).
    std::string pixelBabbled;
    std::string videoBabbled;
    Uint64 babbleUntilMs = 0;
    bool babbleIsPixel = true;
    SDL_Rect videoPortraitRect {};
    // THE RAKIA (James, 2026-10-30: "hide a ridiculous easter egg somewhere in
    // the tutorial"). Three quick clicks on Dr. Pixel pour one: the card sways,
    // the Professor goes rosy and sentimental, and Rat Dad (app_rat_dad.ipp)
    // walks off with the glass. Secret: never in CHANGES, the manual or the site.
    SDL_Rect pixelPortraitRect {};
    int pixelClicks = 0;
    Uint64 pixelClickAtMs = 0;
    Uint64 rakiaAtMs = 0;       // when the last one was poured
    int rakiaPoured = 0;
    bool rakiaNapkin = false;   // this pour's act three is Rat Dad's napkin (noteRakiaGlass)
    Uint64 profCuteUntilMs = 0;
    int profCuteQuip = 0;
  };
  TutorialState tutorial_;
  // TESTSCREENS (local-only): the screens the tour believes are there, for
  // the check that walks it on a runner with one -- "1", "2", "3",
  // "mirrored", or empty for the real ones.
  std::string tutorialScreensOverride_;
  // Counted by saveProjectNow on every save that landed; the save step
  // watches it rather than the dirty flag, which autosave also clears.
  int projectSaveCount_ = 0;

  static constexpr int kTutorialSteps = 9;

  struct TutorialLine {
    const char* title;
    const char* key;      // the key chip beside the pointer, or nullptr
    const char* pixel;    // Dr. Pixel's line
    const char* video;    // Professor Video's line
    // Part two only: a guest of the lesson's show, and what they say.
    const char* guestName = nullptr;
    const char* guest = nullptr;
  };

  // A WHOLE LINE, TRANSLATED BEFORE IT IS WRAPPED. Drawing translates what it
  // is given, but a wrapped card line is half a sentence that no catalogue
  // has, so the tour spoke English in every language. A cypher is left to the
  // draw call: it works letter by letter there, and twice would undo ROT13.
  // The same rule the face's typed lines follow (drawStartupMascot).
  static std::string lessonText(const std::string& english) {
    if (deckboy::core::i18n::passthrough() || deckboy::core::i18n::activeIsCypher()) return english;
    return deckboy::core::i18n::translate(english);
  }

  // How many steps the running lesson has, and its line for a step.
  int tutorialStepCount() const { return tutorial_.lesson > 0 ? lessonStepCount(tutorial_.lesson - 1) : kTutorialSteps; }
  TutorialLine tutorialLineNow() const {
    return tutorial_.lesson > 0 ? lessonLine(tutorial_.lesson - 1, tutorial_.step) : tutorialLine(tutorial_.step);
  }

  static const TutorialLine& tutorialLine(int step) {
    static const TutorialLine kLines[kTutorialSteps] = {
      {"HELLO", nullptr,
       "Dobar den, skapi. I am Dr. Pixel. Five minutes, and you will run a show. Less, if you listen to me. Our voices change on the VOICE button, bottom left.",
       "And I'm Professor Video. Synths first, then video. Mostly video now. Press START and we'll patch... we'll begin."},
      {"TURN THE OUTPUT ON", nullptr,
       "Skapi, the screen is empty. Don't keep them waiting. Open MENU and make OUTPUT OFF say OUTPUT ON. Aide!",
       "Lesson one: nothing comes out until you patch the oscillator to the... the OUTPUT. It's video. I know."},
      {"BRING IN A CLIP", "I",
       "Now a picture. Press I and pick a clip from your computer. No clip? SHOW ME, and I lend you one of mine.",
       "Every clip becomes a cue in the playlist. Like loading a sample. A sample with pictures in it."},
      {"TAKE IT LIVE", "ENTER",
       "Your clip waits in the playlist. Select it, then TAKE. Or Enter. Confident operators press Enter.",
       "TAKE is the envelope trigger. The, ah, the GO button. Same thing, it just has pictures in it."},
      {"LINE UP THE NEXT ONE", nullptr,
       "Click another cue. It waits, ready, until you say. Only one cue? Import another, or SHOW ME.",
       "Selecting is not playing. The selected one is the next note in the sequence. The next CUE."},
      {"CROSSFADE TO IT", "ENTER",
       "Cuts are for amateurs. In the inspector, press + on transition, so it shows a time, not deck. Then TAKE.",
       "A crossfade! Portamento, but for pictures. Any time will do. A few more presses and it's a second. Then TAKE."},
      {"CLEAR THE SCREEN", "B",
       "Something goes wrong on stage? Press BLACK, or B. The picture goes. The show keeps running underneath.",
       "Nothing is lost. Press B again and it comes back. Like the mute on a mixer. Very calming."},
      {"SAVE THE SHOW", "CTRL+S",
       "Now save. Ctrl+S, or SAVE. Some programs lose your work and then blame you. I would never.",
       "Save your patch. Your SHOW. Show. This practice one lives in Deckboy's own folder; yours is safe."},
      {"THAT'S A SHOW", nullptr,
       "That's a show! Output, cue, TAKE, crossfade, BLACK, save. Nazdrave, skapi. Rakia is on me.",
       "Class dismissed. The example shows teach layers, titles and effects. MENU > LEARN THE BASICS runs this again."},
    };
    return kLines[std::clamp(step, 0, kTutorialSteps - 1)];
  }

  static const char* tutorialPraise(int index, bool& fromPixel) {
    static const char* kPraise[] = {
      "*shakes head* That means yes. Bravo.",
      "Wonderful! Lovely signal flow.",
      "Mm. I knew you had it in you.",
      "Yes! Have a gold star. It's a dot.",
    };
    fromPixel = (index % 2) == 0;
    return kPraise[index % 4];
  }

  static const char* tutorialRoast(int step, bool& fromPixel) {
    fromPixel = (step % 2) == 1;
    return fromPixel
      ? "Ready for the next step? *nods* ...That means no, skapi. The glowing one. It is glowing for you."
      : "You've clicked everything but the glowing one. Even my oscillators find the glowing one.";
  }

  fs::path tutorialPracticeFile() const { return Paths::stateDir() / "tutorial-practice.deckboy"; }
  fs::path tutorialProgressFile() const { return Paths::stateDir() / "tutorial-progress.txt"; }

  int readTutorialProgress() const {
    std::ifstream in(tutorialProgressFile());
    int step = 0;
    if (in >> step) return std::clamp(step, 0, kTutorialSteps - 1);
    return 0;
  }

  void writeTutorialProgress(int step) const {
    std::error_code ec;
    fs::create_directories(Paths::stateDir(), ec);
    std::ofstream out(tutorialProgressFile(), std::ios::trunc);
    if (out) out << step << '\n';
  }

  // ── Lending the desk to a lesson ──────────────────────────────────────────
  // Every lesson (the basics tour, Bug Swat) runs in a practice show, never
  // the operator's. Before one opens, the operator's show is saved to its own
  // file and the desk is noted as it was; afterwards it is handed back so.
  struct DeskLoan {
    fs::path returnTo;          // the operator's show, reopened at the end
    std::vector<TutorialState::OutputWas> outputsWere;
    double dimmerWas = 1.0;
    // The desk's own look and language, which live in the show: a practice
    // show wears them, or a Spanish operator's lesson arrives in English with
    // the default colours.
    std::string language;
    std::string theme;
    double uiScale = 0.0;
    int lessonVoice = 0;   // CHIP / WORDS / OFF / SOUNDS: a lesson speaks as the desk does
  };

  // False, with the reason, when the desk cannot be lent as it stands.
  bool lendDesk(DeskLoan& loan, std::string& reason) {
    // A running programme cannot be handed back as it was: opening a show
    // clears what is playing. So the lesson waits until nothing is.
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      if (deckIsRunning(d)) {
        reason = "stop playback first - the lesson cannot hand a running show back as it was";
        return false;
      }
    }
    if (!pendingProjectRecoveryFile_.empty()) {
      reason = "choose RECOVER or KEEP SAVED first";
      return false;
    }
    // THE OPERATOR'S SHOW FIRST: written to its own file, or no lesson.
    if (projectDirty_ && (!project_.loadedCleanly || soakMode_ || !saveProjectNow(false))) {
      reason = "your show could not be saved, so the lesson has not started. Save it (SAVE AS) and try again";
      return false;
    }
    loan.returnTo = currentProjectFile_;
    loan.outputsWere.clear();
    for (std::size_t i = 0; i < project_.outputs.size(); ++i) {
      const OutputRuntime* runtime = runtimeForOutput(static_cast<int>(i));
      loan.outputsWere.push_back({project_.outputs[i].enabled, runtime && runtime->fullscreenIntended});
    }
    loan.dimmerWas = masterDimmerTarget_;
    loan.language = project_.language;
    loan.theme = project_.theme;
    loan.uiScale = project_.uiScale;
    loan.lessonVoice = project_.lessonVoice;
    return true;
  }

  // A practice show, once open, in the operator's language, colours and size.
  void dressPracticeLikeDesk(const DeskLoan& loan) {
    // The voice lives in the show too; a practice show started fresh spoke
    // CHIP whatever the desk was set to (found by check_lesson_voice.py).
    if (project_.lessonVoice != loan.lessonVoice) {
      project_.lessonVoice = loan.lessonVoice;
      markProjectDirty();
    }
    if (project_.language == loan.language && project_.theme == loan.theme && project_.uiScale == loan.uiScale) {
      return;
    }
    project_.language = loan.language;
    project_.theme = loan.theme;
    project_.uiScale = loan.uiScale;
    if (!project_.theme.empty()) loadTheme(project_.theme);
    applyProjectLanguage();   // language before fonts, as on every open
    applyUiScale();
    markProjectDirty();
  }

  void handDeskBack(const DeskLoan& loan) {
    std::error_code ec;
    if (loan.returnTo.empty() || !fs::exists(loan.returnTo, ec)) return;
    const int voiceChosen = project_.lessonVoice;   // chosen on a lesson card: it sticks
    openProjectFromPath(loan.returnTo);
    if (project_.lessonVoice != voiceChosen) {
      project_.lessonVoice = voiceChosen;
      markProjectDirty();
    }
    // The desk handed back as it was lent: outputs the lesson switched on go
    // off, outputs that were on come back on (opening a show disarms them,
    // so each is re-armed, fullscreen or not as it was), and BLACK goes back
    // to how it was.
    const int focusWas = project_.focusedOutputIndex;
    for (std::size_t i = 0; i < project_.outputs.size(); ++i) {
      const TutorialState::OutputWas was = i < loan.outputsWere.size() ? loan.outputsWere[i]
                                                                      : TutorialState::OutputWas {};
      if (project_.outputs[i].enabled == was.on) continue;
      project_.focusedOutputIndex = static_cast<int>(i);
      setFocusedOutputEnabled(was.on, was.fullscreen);
    }
    project_.focusedOutputIndex = focusWas;
    masterDimmerTarget_ = loan.dimmerWas;
  }

  // Starts the tour, or says why not and leaves the operator's desk exactly as
  // it was. The audit of 0.99.419 (2026-10-24) found it starting after a
  // failed save, which lost an unsaved edit: the operator's work comes first.
  bool beginTutorial(std::string* why = nullptr) {
    if (tutorial_.active) return true;
    auto refuse = [&](const std::string& reason) {
      if (why) *why = reason;
      triggerToast("learn the basics: " + reason, ToastKind::Warning, kToastReadableMs);
      return false;
    };
    const fs::path practice = tutorialPracticeFile();
    std::error_code ec;
    const bool alreadyPractice = !currentProjectFile_.empty() &&
                                 fs::equivalent(currentProjectFile_, practice, ec) && !ec;
    TutorialState next;
    DeskLoan loan;
    loan.language = project_.language;
    loan.theme = project_.theme;
    loan.uiScale = project_.uiScale;
    if (!alreadyPractice) {
      std::string reason;
      if (!lendDesk(loan, reason)) return refuse(reason);
      next.returnTo = loan.returnTo;
      next.outputsWere = loan.outputsWere;
      next.dimmerWas = loan.dimmerWas;
    }
    auto backOut = [&](const std::string& reason) {
      if (!next.returnTo.empty() && fs::exists(next.returnTo, ec)) openProjectFromPath(next.returnTo);
      return refuse(reason);
    };
    int step = readTutorialProgress();
    if (step > 0 && deckboy::pathExists(practice)) {
      if (!alreadyPractice) {
        openProjectFromPath(practice);
        if (!fs::equivalent(currentProjectFile_, practice, ec) || ec) return backOut("the practice show would not open");
      }
    } else {
      step = 0;
      if (!startNewShow(false)) return backOut("could not start the practice show");
      currentProjectFile_ = practice;
      if (!saveProjectNow(false)) return backOut("could not write the practice show to " + practice.parent_path().string());
    }
    // Opening the practice show turns its outputs off, and the lessons after
    // the output step need the picture: BLACK on an output that is off
    // changes nothing anyone can see. So a resumed tour goes back to the
    // output step first, then on to where it was. It never turns an output
    // on by itself.
    if (step >= 2 && step <= 6 && !tutorialAnyOutputOn()) {
      next.resumeAt = step;
      step = 1;
    }
    dressPracticeLikeDesk(loan);
    showStartupDialog_ = false;
    showSplashOverlay_ = false;
    settingsOpen_ = false;
    tutorial_ = next;
    tutorial_.active = true;
    // On a screen the desk is not on, where there is one.
    tutorialAimOutputs(tutorialScreens());
    enterTutorialStep(step);
    triggerToast(tutorial_.resumeAt > 0
                   ? "learn the basics: the output is off. Turn it on, and the tour carries on from step " +
                       std::to_string(tutorial_.resumeAt + 1)
                   : std::string("learn the basics: Esc leaves, and it picks up here next time"),
                 ToastKind::Help);
    return true;
  }

  // The step after this one: the saved step, when a resumed tour went back
  // for the output.
  int nextTutorialStep() const { return tutorial_.resumeAt > 0 ? tutorial_.resumeAt : tutorial_.step + 1; }

  void enterTutorialStep(int step) {
    tutorial_.step = std::clamp(step, 0, tutorialStepCount() - 1);
    if (tutorial_.step != 1) tutorial_.resumeAt = -1;
    tutorial_.cueBaseline = focusedDeck().cues.size();
    tutorial_.saveBaseline = projectSaveCount_;
    tutorial_.tabNudged = false;
    tutorial_.inspectorNudges = 0;
    tutorial_.crossfadeFrom = tutorialLiveCueId();
    tutorial_.crossfadeSeconds = 0.0;
    tutorial_.crossfadeWasCut = false;
    tutorial_.missClicks = 0;
    tutorial_.deskJoke = false;
    if (tutorial_.lesson > 0) {
      enterLessonStep();
      return;
    }
    // Left during the detour, the tour still comes back to the saved step.
    writeTutorialProgress(tutorial_.resumeAt > 0 ? tutorial_.resumeAt : tutorial_.step);
  }

  void advanceTutorial() {
    tutorial_.praiseUntilMs = SDL_GetTicks() + 3500;
    ++tutorial_.praiseIndex;
    playUiSound(UiSoundEffect::Toggle);
    if (tutorial_.step + 1 < tutorialStepCount()) {
      enterTutorialStep(nextTutorialStep());
    }
  }

  // finished: the tour reached its end, so the next one starts from the top.
  // openExamples: leave for the example shows instead of the operator's show.
  void endTutorial(bool finished, bool openExamples = false) {
    if (!tutorial_.active) return;
    if (tutorial_.lesson > 0) {
      endLesson(finished);
      return;
    }
    tutorial_.active = false;
    writeTutorialProgress(finished ? 0 : tutorial_.resumeAt > 0 ? tutorial_.resumeAt : tutorial_.step);
    if (finished) {
      std::error_code ec;
      fs::remove(tutorialProgressFile(), ec);
    }
    // The practice show is saved as it stands, so a resumed tour finds it.
    if (projectDirty_ && project_.loadedCleanly && !soakMode_) saveProjectNow(false);
    if (openExamples) {
      masterDimmerTarget_ = tutorial_.dimmerWas;   // the examples start lit
      openExampleShows();
      return;
    }
    handDeskBack({tutorial_.returnTo, tutorial_.outputsWere, tutorial_.dimmerWas});
    triggerToast(finished ? "that's the basics - MENU > LESSONS has part two"
                          : "tour paused - LEARN THE BASICS picks up where you left off",
                 ToastKind::Help);
    // The end of part one is where the operator chooses whom to follow.
    if (finished) lessonsListOpen_ = true;
  }

  // ── What each step is waiting for ─────────────────────────────────────────

  double tutorialSelectedTransitionSeconds() const {
    const Deck& deck = focusedDeck();
    if (deck.selectedIndex >= 0 && deck.selectedIndex < static_cast<int>(deck.cues.size())) {
      const Cue& cue = deck.cues[static_cast<std::size_t>(deck.selectedIndex)];
      if (cue.cueTransitionSeconds >= 0.0) return cue.cueTransitionSeconds;
    }
    return deck.transitionSeconds;
  }

  // The id of the focused playlist's live cue, or empty.
  std::string tutorialLiveCueId() const {
    const Deck& deck = focusedDeck();
    if (deck.activeIndex < 0 || deck.activeIndex >= static_cast<int>(deck.cues.size())) return {};
    return deck.cues[static_cast<std::size_t>(deck.activeIndex)].id;
  }

  bool tutorialAnyOutputOn() const {
    for (const auto& output : project_.outputs) {
      if (output.enabled) return true;
    }
    return false;
  }

  // An output that is on, full screen, on the display the desk is on.
  bool tutorialOutputCoversDesk(int outputIndex) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) return false;
    const OutputTarget& output = project_.outputs[static_cast<std::size_t>(outputIndex)];
    if (!output.enabled || normalizeOutputType(output.outputType) != "window") return false;
    const OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->outputWindow || !runtime->fullscreenIntended || !controlWindow_) return false;
    return deckboyGetNumVideoDisplays() <= 1 ||
           outputDisplayIndex(outputIndex) == deckboyGetWindowDisplayIndex(controlWindow_);
  }

  // ── The screens in front of the operator ──────────────────────────────────
  //
  // James, 2026-10-30, on a PC with two screens: the tour said "One screen,
  // so the output took all of it", because a new show's output opens on the
  // first display -- usually the one the desk is on. "Make it adaptable and
  // reactable to whatever hardware config is being used." So the tour looks
  // at what is really there: how many screens, which one has the desk,
  // whether the desk's screen is mirrored onto another, and says and does
  // what suits that; and when a screen is plugged in, pulled out or
  // switched to mirrored mid-tour, it notices and answers.
  struct TutorialScreens {
    int count = 1;              // desktops (mirrored panels count as one)
    int desk = 0;               // the one the desk is on
    int spare = -1;             // where the picture should go: not the desk's
    std::string spareName;
    bool mirrored = false;      // the desk's desktop shows on more than one panel
    std::string mirroredWith;   // that other panel, when the OS says
    bool fake = false;          // TESTSCREENS is standing in
  };

  enum TutorialDeskEaten { kDeskEatenOneScreen, kDeskEatenMirrored, kDeskEatenWrongScreen, kDeskEatenScreenGone };

  TutorialScreens tutorialScreens() const {
    TutorialScreens s;
    if (!tutorialScreensOverride_.empty()) {
      s.fake = true;
      if (tutorialScreensOverride_ == "mirrored") {
        s.mirrored = true;
        s.mirroredWith = "TEST TV";
      } else {
        s.count = std::clamp(std::atoi(tutorialScreensOverride_.c_str()), 1, 8);
      }
      if (s.count > 1) {
        s.spare = 1;
        s.spareName = "TEST SCREEN 2";
      }
      return s;
    }
    s.count = std::max(1, deckboyGetNumVideoDisplays());
    s.desk = controlWindow_ ? std::clamp(deckboyGetWindowDisplayIndex(controlWindow_), 0, s.count - 1) : 0;
    for (int i = 0; i < s.count; ++i) {
      if (i != s.desk) {
        s.spare = i;
        break;
      }
    }
    if (s.spare >= 0) {
      const char* name = deckboyGetDisplayName(s.spare);
      s.spareName = name && *name ? std::string(name) : "screen " + std::to_string(s.spare + 1);
    }
    if (const auto* info = displayMirrorInfo(s.desk); info && info->known && info->panelCount > 1) {
      s.mirrored = true;
      if (!info->otherPanels.empty()) s.mirroredWith = info->otherPanels.front();
    }
    return s;
  }

  // A count of screens for a line that has more than two: "Three" in English,
  // as James wrote it, and digits in a translation, where a word put in from
  // outside cannot agree with its noun.
  static std::string tutorialScreenCount(int count, bool startsSentence) {
    static const char* kWords[] = {"no", "one", "two", "three", "four", "five", "six", "seven", "eight"};
    if (!deckboy::core::i18n::passthrough() || count < 0 || count > 8) return std::to_string(count);
    std::string word = kWords[count];
    if (startsSentence) word[0] = static_cast<char>(word[0] - 'a' + 'A');
    return word;
  }

  // How to stop mirroring, in the words of the system in front of them.
  static const char* tutorialExtendHow() {
#if defined(_WIN32)
    return "Press Win+P and choose Extend";
#elif defined(__APPLE__)
    return "In System Settings > Displays, use it as an extended display";
#else
    return "Set them to extend in your display settings";
#endif
  }

  // Step 1's instruction, for the screens there are.
  std::string tutorialOutputStepLine(const TutorialScreens& s) const {
    if (s.count >= 2) {
      // James's wording for two (2026-10-30), counted up for more.
      // Templates, so a language can put the count and the screen's name where
      // its own grammar wants them.
      // "Two" stays inside the line for two screens: a count word put in from
      // outside cannot agree with its noun in half the languages. More than
      // two is rare, and takes the number as digits.
      if (s.count == 2) {
        return deckboy::core::i18n::format(
          "Two screens, skapi. The desk stays on this one, the picture goes on the other: {1}. "
          "Open MENU and make OUTPUT OFF say OUTPUT ON.",
          {s.spareName});
      }
      return deckboy::core::i18n::format(
        "{1} screens, skapi. The desk stays on this one, the picture goes on {2}. "
        "Open MENU and make OUTPUT OFF say OUTPUT ON.",
        {tutorialScreenCount(s.count, true), s.spareName});
    }
    if (s.mirrored) {
      return deckboy::core::i18n::format(
        "Your screens are mirrored, skapi: {1} shows what this one shows, so the picture will cover "
        "the desk on both. {2}, and I put the picture on its own screen. Or open MENU and make "
        "OUTPUT OFF say OUTPUT ON.",
        {s.mirroredWith.empty() ? deckboy::core::i18n::translate("the other one") : s.mirroredWith,
         deckboy::core::i18n::translate(tutorialExtendHow())});
    }
    return tutorialLine(1).pixel;
  }

  // Why the output has the desk, for the caption drawn into it.
  static const char* tutorialDeskEatenCaption(int why) {
    switch (why) {
      case kDeskEatenMirrored: return "Mirrored screens, skapi. Press any key or click, and Dr. Pixel gives it back.";
      case kDeskEatenWrongScreen: return "Wrong screen, skapi. Press any key or click, and Dr. Pixel gives it back.";
      case kDeskEatenScreenGone:
        return "The other screen went away, skapi. Press any key or click, and Dr. Pixel gives it back.";
      default: return "One screen, skapi. Press any key or click, and Dr. Pixel gives it back.";
    }
  }

  // What Dr. Pixel says once the desk is back.
  std::string tutorialDeskEatenJoke(int why) const {
    const TutorialScreens s = tutorialScreens();
    switch (why) {
      case kDeskEatenMirrored:
        return deckboy::core::i18n::format(
          "It ate the desk, skapi. Mirrored screens show the picture on both, so I put it in a little window, "
          "behind. {1}, and it gets a screen of its own.",
          {deckboy::core::i18n::translate(tutorialExtendHow())});
      case kDeskEatenWrongScreen:
        // Whole lines, as for the output step: "two" agrees with its noun.
        if (s.count == 2) {
          return "It ate the desk, skapi. You have two screens: the output's DISPLAY in MENU puts it on the "
                 "other one.";
        }
        return deckboy::core::i18n::format(
          "It ate the desk, skapi. You have {1} screens: the output's DISPLAY in MENU puts it on another.",
          {tutorialScreenCount(s.count, false)});
      case kDeskEatenScreenGone:
        return "The other screen went away, skapi, so the picture came back to this one. I put it in a little "
               "window, behind. Plug it back in and the picture goes back on it.";
      default:
        return "It ate the desk, skapi. One screen, so the output took all of it. I put it in a little window, "
               "behind. A real show gets a second screen.";
    }
  }

  int tutorialDeskEatenWhy() const {
    const TutorialScreens s = tutorialScreens();
    if (s.count >= 2) return kDeskEatenWrongScreen;
    if (s.mirrored) return kDeskEatenMirrored;
    if (tutorial_.screenLostMs != 0 && SDL_GetTicks() - tutorial_.screenLostMs < 20000) return kDeskEatenScreenGone;
    return kDeskEatenOneScreen;
  }

  void tutorialSayAboutScreens(const std::string& note) {
    tutorial_.screenNote = note;
    tutorial_.screenNoteUntilMs = SDL_GetTicks() + 9000;
  }

  // An output on, or about to be, as a window on the desk's screen.
  bool tutorialOutputOnDeskScreen(int outputIndex, const TutorialScreens& s) const {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) return false;
    const OutputTarget& output = project_.outputs[static_cast<std::size_t>(outputIndex)];
    if (normalizeOutputType(output.outputType) != "window") return false;
    return resolveOutputDisplayIndex(output, s.count) == s.desk;
  }

  // The practice show's output, aimed at a screen the desk is not on. Quietly
  // while it is off; on, it moves there and fills it, the way turning it on
  // there would have.
  bool tutorialAimOutputs(const TutorialScreens& s) {
    if (s.fake || s.count < 2 || s.spare < 0) return false;
    bool moved = false;
    for (int i = 0; i < static_cast<int>(project_.outputs.size()); ++i) {
      if (!tutorialOutputOnDeskScreen(i, s)) continue;
      OutputTarget& output = project_.outputs[static_cast<std::size_t>(i)];
      if (!output.enabled) {
        output.displayIndex = s.spare;
        recordOutputDisplayName(output);
        markProjectDirty();
        moved = true;
        continue;
      }
      const int focusWas = project_.focusedOutputIndex;
      project_.focusedOutputIndex = i;
      setOutputRecoveryPausedByEscape(i, false);
      moved = setOutputDisplayIndex(s.spare) || moved;
      project_.focusedOutputIndex = focusWas;
    }
    return moved;
  }

  // Once a frame: a screen plugged in, pulled out, or the desk's switched to
  // mirrored or back, answered as it happens.
  void serviceTutorialScreens() {
    const TutorialScreens s = tutorialScreens();
    const int seen = tutorial_.screensSeen;
    const bool wasMirrored = tutorial_.screensSeenMirrored;
    tutorial_.screensSeen = s.count;
    tutorial_.screensSeenMirrored = s.mirrored;
    if (seen < 0 || (seen == s.count && wasMirrored == s.mirrored)) return;
    if (s.count > seen) {
      const bool anyOn = tutorialAnyOutputOn();
      // A stand-in screen cannot take a window, so it is only talked about.
      const bool moved = s.fake ? s.spare >= 0 : tutorialAimOutputs(s);
      const std::string which = seen == 1 ? "A second screen, skapi" : "Another screen, skapi";
      if (moved && anyOn) {
        if (!s.fake) tutorial_.deskEatenOutput = -1;   // it has a screen of its own now
        tutorialSayAboutScreens(which + "! The picture is on it now: " + s.spareName + ". The desk is all yours.");
        if (controlWindow_ && !s.fake) SDL_RaiseWindow(controlWindow_);
      } else if (moved) {
        tutorialSayAboutScreens(which + ". When the output goes on, the picture goes there: " + s.spareName + ".");
      }
      return;
    }
    tutorial_.screenLostMs = SDL_GetTicks();
    if (s.mirrored && !wasMirrored) {
      tutorialSayAboutScreens(std::string("Your screens are mirrored now, skapi, so the picture shows on both. ") +
                              tutorialExtendHow() + ", and it gets its own again.");
    } else {
      tutorialSayAboutScreens(std::string("The other screen went away, skapi. ") +
                              (tutorialAnyOutputOn() ? "The picture is on this one now."
                                                     : "The picture will open on this one."));
    }
  }

  // The desk back: the output in a small window in the corner of the screen,
  // still on, and the desk in front of it. The tour's lessons need the desk;
  // the programme monitor on it shows what the output shows.
  void tutorialGiveDeskBack() {
    const int outputIndex = tutorial_.deskEatenOutput;
    tutorial_.deskEatenOutput = -1;
    if (OutputRuntime* runtime = runtimeForOutput(outputIndex); runtime && runtime->outputWindow) {
      SDL_SetWindowFullscreen(runtime->outputWindow, false);
      // A Mac leaves full screen with an animation, and a size set during it
      // is dropped.
      SDL_SyncWindow(runtime->outputWindow);
      setOutputRecoveryPausedByEscape(outputIndex, true);
      runtime->fullscreenIntended = false;
      SDL_Rect usable {};
      if (const SDL_DisplayID display = SDL_GetDisplayForWindow(controlWindow_);
          display != 0 && SDL_GetDisplayUsableBounds(display, &usable) && usable.w > 0 && usable.h > 0) {
        auto [rasterW, rasterH] = outputRenderSizeForOutput(outputIndex);
        const int w = std::max(160, usable.w / 3);
        const int h = std::max(90, rasterW > 0 ? w * std::max(1, rasterH) / rasterW : w * 9 / 16);
        const int margin = uiScaled(24);
        SDL_SetWindowSize(runtime->outputWindow, w, h);
        SDL_SetWindowPosition(runtime->outputWindow, usable.x + usable.w - w - margin,
                              usable.y + usable.h - h - margin);
      }
      showOutputWindow(runtime->outputWindow);
    }
    if (controlWindow_) SDL_RaiseWindow(controlWindow_);
    playUiSound(UiSoundEffect::Toggle);
    // Step 1's lesson was the output; the desk coming back is its end. Later,
    // the lesson carries on where it was, and Dr. Pixel says what happened.
    if (tutorial_.step == 1) {
      advanceTutorial();
      tutorial_.deskJoke = true;
    } else {
      tutorialSayAboutScreens(tutorialDeskEatenJoke(tutorial_.deskEatenWhy));
    }
  }

  // A click in the output window that ate the desk.
  bool handleTutorialOutputClick(Uint32 windowId) {
    if (!tutorial_.active || tutorial_.deskEatenOutput < 0) return false;
    if (outputIndexForWindowId(windowId) != std::optional<int>(tutorial_.deskEatenOutput)) return false;
    tutorialGiveDeskBack();
    return true;
  }

  // Drawn INTO the picture of the output that ate the desk: it is the only
  // thing on the screen, so it is the only place the hint can go.
  void drawTutorialDeskEatenCaption(int outputIndex, SDL_Renderer* renderer, int width, int height) {
    if (!tutorial_.active || outputIndex != tutorial_.deskEatenOutput || !renderer || width <= 0 || height <= 0) return;
    TTF_Font* headFont = fontAtSize(fontPixel_, std::clamp(height / 12, 12, 400));
    TTF_Font* hintFont = fontAtSize(fontBase_, std::clamp(height / 30, 8, 160));
    if (!headFont) headFont = fontPixel_;
    if (!hintFont) hintFont = fontBase_;
    if (!headFont || !hintFont) return;
    const std::string head = "IT ATE THE DESK";
    const std::string hint = tutorialDeskEatenCaption(tutorial_.deskEatenWhy);
    const int headW = measuredWidthIn(headFont, head);
    const int hintW = measuredWidthIn(hintFont, hint);
    const int gap = height / 40;
    const int padX = height / 20;
    const int plateW = std::min(width, std::max(headW, hintW) + padX * 2);
    const int plateH = textLineHeight(headFont) + gap + textLineHeight(hintFont) + gap * 4;
    const SDL_FRect plate {static_cast<float>((width - plateW) / 2), static_cast<float>((height - plateH) / 2),
                           static_cast<float>(plateW), static_cast<float>(plateH)};
    SDL_SetRenderDrawColor(renderer, 15, 56, 15, 255);
    SDL_RenderFillRect(renderer, &plate);
    SDL_SetRenderDrawColor(renderer, 255, 220, 0, 255);
    for (int i = 0; i < std::max(2, height / 270); ++i) {
      const SDL_FRect edge {plate.x + i, plate.y + i, plate.w - 2.0f * i, plate.h - 2.0f * i};
      SDL_RenderRect(renderer, &edge);
    }
    int y = static_cast<int>(plate.y) + gap * 2;
    drawTextRaw(renderer, headFont, head, SDL_Color {255, 220, 0, 255}, (width - headW) / 2, y);
    y += textLineHeight(headFont) + gap;
    drawTextRaw(renderer, hintFont, hint, SDL_Color {214, 240, 160, 255}, (width - hintW) / 2, y);
  }

  void serviceTutorial() {
    if (!tutorial_.active || karasoka_.inviteStage) return;
    if (tutorial_.lesson > 0) {
      serviceLesson();
      return;
    }
    serviceTutorialScreens();
    // After the output lesson, an output that takes the desk's screen -- a
    // screen pulled out, the screens mirrored, a full screen asked for -- is
    // held the same way: the lesson waits behind it until a key or a click
    // gives the desk back.
    if (tutorial_.step >= 2) {
      if (tutorial_.deskEatenOutput >= 0) {
        if (!tutorialOutputCoversDesk(tutorial_.deskEatenOutput)) tutorial_.deskEatenOutput = -1;
      } else {
        for (int i = 0; i < static_cast<int>(project_.outputs.size()); ++i) {
          if (tutorialOutputCoversDesk(i)) {
            tutorial_.deskEatenOutput = i;
            tutorial_.deskEatenWhy = tutorialDeskEatenWhy();
            break;
          }
        }
      }
      if (tutorial_.deskEatenOutput >= 0) return;
    }
    const Deck& deck = focusedDeck();
    switch (tutorial_.step) {
      case 1:
        // MENU opens wherever it was last; once, during this step, it opens on
        // the outputs page, where the button the step is about lives.
        if (settingsOpen_ && settingsTab_ != 3 && !tutorial_.tabNudged) {
          settingsTab_ = 3;
          tutorial_.tabNudged = true;
        }
        if (tutorial_.deskEatenOutput >= 0) {
          // Waiting for the key or click. An output switched off some other
          // way has given the desk back on its own.
          if (!tutorialOutputCoversDesk(tutorial_.deskEatenOutput)) tutorial_.deskEatenOutput = -1;
          break;
        }
        if (tutorialAnyOutputOn()) {
          settingsOpen_ = false;
          for (int i = 0; i < static_cast<int>(project_.outputs.size()); ++i) {
            if (tutorialOutputCoversDesk(i)) {
              tutorial_.deskEatenOutput = i;
              tutorial_.deskEatenWhy = tutorialDeskEatenWhy();
              break;
            }
          }
          if (tutorial_.deskEatenOutput < 0) advanceTutorial();
        }
        break;
      case 2:
        if (deck.cues.size() > tutorial_.cueBaseline) advanceTutorial();
        break;
      case 3:
        if (deck.activeIndex >= 0) advanceTutorial();
        break;
      case 4:
        if (deck.selectedIndex >= 0 && deck.selectedIndex != deck.activeIndex) advanceTutorial();
        break;
      case 5:
        // The transition row sits low in the inspector, often below its fold.
        // Bring it into view, a few frames at most, and then leave the scroll
        // to the operator.
        if (tutorialSelectedTransitionSeconds() <= 0.0 && tutorial_.inspectorNudges < 12) {
          const SDL_Rect row = tutorialTransitionRowRect();
          if (row.w > 0 && !tutorialRectInsideInspector(row)) {
            const SDL_Rect& v = cueSettingsViewportRect_;
            const int margin = uiScaled(24);
            const int delta = row.y + row.h > v.y + v.h ? (row.y + row.h) - (v.y + v.h) + margin
                                                        : row.y - v.y - margin;
            cueSettingsScroll_ = std::clamp(cueSettingsScroll_ + delta, 0, std::max(0, cueSettingsScrollMax_));
            ++tutorial_.inspectorNudges;
          }
        }
        {
          // Passed by a DIFFERENT cue going live with a crossfade time. Not by
          // the first TAKE after a resume (nothing was live to fade from; it
          // only makes something live), and not by taking the same cue again.
          const std::string live = tutorialLiveCueId();
          if (tutorial_.crossfadeFrom.empty()) {
            tutorial_.crossfadeFrom = live;
          } else if (!live.empty() && live != tutorial_.crossfadeFrom) {
            if (tutorial_.crossfadeSeconds > 0.0) {
              advanceTutorial();
              break;
            }
            tutorial_.crossfadeFrom = live;   // a cut: the lesson is still to come
            tutorial_.crossfadeWasCut = true;
          } else {
            tutorial_.crossfadeSeconds = tutorialSelectedTransitionSeconds();
          }
        }
        break;
      case 6:
        if (masterDimmerTarget_ < 0.5) advanceTutorial();
        break;
      case 7:
        if (projectSaveCount_ > tutorial_.saveBaseline) advanceTutorial();
        break;
      default:
        break;
    }
  }

  void tutorialShowMe() {
    if (tutorial_.lesson > 0) {
      lessonShowMe();
      return;
    }
    Deck& deck = focusedDeckMutable();
    switch (tutorial_.step) {
      case 0:
        advanceTutorial();
        break;
      case 1:
        if (tutorial_.deskEatenOutput >= 0) {
          tutorialGiveDeskBack();
        } else {
          setFocusedOutputEnabled(true);
        }
        break;
      case 2:
        addGeneratorCue("swirl");
        break;
      case 3:
        if (deck.cues.empty()) {
          addGeneratorCue("swirl");
        }
        if (focusedDeck().selectedIndex < 0) selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
        jumpSelectedCue();
        break;
      case 4: {
        if (deck.cues.size() < 2) {
          addGeneratorCue("fireside");
        }
        const Deck& now = focusedDeck();
        for (int i = 0; i < static_cast<int>(now.cues.size()); ++i) {
          if (i != now.activeIndex) {
            selectCueInDeck(project_.focusedDeckIndex, i, false, false);
            break;
          }
        }
        break;
      }
      case 5: {
        Deck& d = focusedDeckMutable();
        if (d.cues.size() < 2) addGeneratorCue("fireside");
        if (focusedDeck().cues.size() < 2) addGeneratorCue("swirl");
        // Nothing live (a resumed tour, or a skipped step): one cue goes live
        // first, so there is something to crossfade FROM.
        if (focusedDeck().activeIndex < 0) {
          selectCueInDeck(project_.focusedDeckIndex, 0, false, false);
          jumpSelectedCue();
        }
        tutorial_.crossfadeFrom = tutorialLiveCueId();
        if (d.selectedIndex < 0 || d.selectedIndex == d.activeIndex) {
          for (int i = 0; i < static_cast<int>(d.cues.size()); ++i) {
            if (i != d.activeIndex) {
              selectCueInDeck(project_.focusedDeckIndex, i, false, false);
              break;
            }
          }
        }
        if (d.selectedIndex >= 0 && d.selectedIndex < static_cast<int>(d.cues.size()) &&
            tutorialSelectedTransitionSeconds() <= 0.0) {
          pushUndoSnapshot();
          d.cues[static_cast<std::size_t>(d.selectedIndex)].cueTransitionSeconds = 1.0;
          markProjectDirty();
        }
        tutorial_.crossfadeSeconds = tutorialSelectedTransitionSeconds();
        jumpSelectedCue();
        break;
      }
      case 6:
        masterDimmerTarget_ = 0.0;
        triggerToast("BLACKOUT");
        break;
      case 7:
        saveProjectNow(true);
        break;
      default:
        break;
    }
  }

  // ── Where the pointer goes ────────────────────────────────────────────────

  SDL_Rect tutorialButtonRect(const char* label) const {
    for (const auto& button : buttons_) {
      if (button.label == label) return button.rect;
    }
    return SDL_Rect {};
  }

  // The same arithmetic the click handler uses to find a row, so the pointer
  // lands on the row a click would select. Empty when the row is scrolled out.
  SDL_Rect tutorialCueRowRect(int deckIndex, int cueIndex) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size()) ||
        deckIndex >= static_cast<int>(deckListClipRects_.size()) ||
        deckIndex >= static_cast<int>(deckScrolls_.size())) {
      return SDL_Rect {};
    }
    const SDL_Rect& frame = deckListClipRects_[static_cast<std::size_t>(deckIndex)];
    const SDL_Rect clip {frame.x + 8, frame.y + 30, frame.w - 16, frame.h - 38};
    int listY = clip.y - deckScrolls_[static_cast<std::size_t>(deckIndex)];
    for (int index : cueIndicesForOverlayRole(project_.decks[static_cast<std::size_t>(deckIndex)], false)) {
      if (index == cueIndex) {
        if (listY < clip.y || listY + kRowHeight > clip.y + clip.h) return SDL_Rect {};
        return SDL_Rect {clip.x, listY, clip.w, kRowHeight};
      }
      listY += kRowHeight + 8;
    }
    return SDL_Rect {};
  }

  // The selected cue's transition row in the inspector: its - and + and the
  // value between them. Empty when the inspector is not showing it.
  SDL_Rect tutorialTransitionRowRect() const {
    SDL_Rect dec {}, inc {};
    for (const auto& qb : quickButtons_) {
      if (qb.action == QuickAction::TransDec && qb.rect.w > 0 && dec.w == 0) dec = qb.rect;
      if (qb.action == QuickAction::TransInc && qb.rect.w > 0 && inc.w == 0) inc = qb.rect;
    }
    if (dec.w == 0 || inc.w == 0) return SDL_Rect {};
    const int x0 = std::min(dec.x, inc.x), y0 = std::min(dec.y, inc.y);
    const int x1 = std::max(dec.x + dec.w, inc.x + inc.w), y1 = std::max(dec.y + dec.h, inc.y + inc.h);
    return SDL_Rect {x0, y0, x1 - x0, y1 - y0};
  }

  bool tutorialRectInsideInspector(const SDL_Rect& r) const {
    const SDL_Rect& v = cueSettingsViewportRect_;
    return v.h <= 0 || (r.y >= v.y && r.y + r.h <= v.y + v.h);
  }

  SDL_Rect tutorialTargetRect() const {
    if (tutorial_.lesson > 0) return lessonTargetRect();
    const Deck& deck = focusedDeck();
    const int deckIndex = project_.focusedDeckIndex;
    switch (tutorial_.step) {
      case 1:
        if (settingsOpen_) {
          for (const auto& sb : settingsBtns_) {
            if (sb.action == kSettingsActionOutputToggle) return sb.rect;
          }
          return SDL_Rect {};
        }
        return tutorialButtonRect("MENU");
      case 2:
        return tutorialButtonRect("IMPORT");
      case 3:
        if (deck.selectedIndex < 0 && !deck.cues.empty()) return tutorialCueRowRect(deckIndex, 0);
        return tutorialButtonRect("TAKE");
      case 4:
        if (deck.cues.size() < 2) return tutorialButtonRect("IMPORT");
        for (int i = 0; i < static_cast<int>(deck.cues.size()); ++i) {
          if (i != deck.activeIndex) return tutorialCueRowRect(deckIndex, i);
        }
        return SDL_Rect {};
      case 5:
        if (tutorialSelectedTransitionSeconds() <= 0.0) {
          const SDL_Rect row = tutorialTransitionRowRect();
          if (row.w > 0 && tutorialRectInsideInspector(row)) return row;
          if (deck.selectedIndex >= 0) return tutorialCueRowRect(deckIndex, deck.selectedIndex);
        }
        return tutorialButtonRect("TAKE");
      case 6:
        return tutorialButtonRect("BLACK");
      case 7:
        return fileSaveBtnRect_;
      default:
        return SDL_Rect {};
    }
  }

  // ── Input ─────────────────────────────────────────────────────────────────

  // True when the click was the tour's own (a card button). Every other click
  // is passed on: the tour is waiting for the operator to use the desk.
  bool handleTutorialClick(int x, int y) {
    if (!tutorial_.active) return false;
    if (karasoka_.inviteStage) return handleKarasokaInviteClick(x,y);
    if (pointInRect(x, y, tutorial_.exitRect)) {
      endTutorial(tutorial_.step == tutorialStepCount() - 1);
      return true;
    }
    if (pointInRect(x, y, tutorial_.showMeRect)) {
      if (tutorial_.step == tutorialStepCount() - 1) {
        // Part one's last card opens the example shows; a lesson's, the list.
        endTutorial(true, /*openExamples=*/tutorial_.lesson == 0);
      } else {
        tutorialShowMe();
      }
      return true;
    }
    if (pointInRect(x, y, tutorial_.voiceRect)) {
      setLessonVoice(nextLessonVoice());
      return true;
    }
    if (pointInRect(x, y, tutorial_.restartRect)) {
      restartLesson();
      return true;
    }
    for (std::size_t i = 0; i < tutorial_.dotRects.size(); ++i) {
      if (pointInRect(x, y, tutorial_.dotRects[i])) {
        if (static_cast<int>(i) != tutorial_.step && static_cast<int>(i) < tutorialStepCount()) {
          enterTutorialStep(static_cast<int>(i));
        }
        return true;
      }
    }
    if (pointInRect(x, y, tutorial_.skipRect)) {
      if (tutorial_.step + 1 < tutorialStepCount()) {
        enterTutorialStep(nextTutorialStep());
      }
      return true;
    }
    if (pointInRect(x, y, tutorial_.pixelPortraitRect)) {
      const Uint64 now = SDL_GetTicks();
      tutorial_.pixelClicks = now - tutorial_.pixelClickAtMs < 700 ? tutorial_.pixelClicks + 1 : 1;
      tutorial_.pixelClickAtMs = now;
      if (tutorial_.pixelClicks >= 3 && (tutorial_.rakiaAtMs == 0 || now - tutorial_.rakiaAtMs > 13000)) {
        tutorial_.pixelClicks = 0;
        tutorial_.rakiaAtMs = now;
        ++tutorial_.rakiaPoured;
        if (tutorial_.rakiaPoured <= 2) noteRakiaGlass();
        playUiSound(UiSoundEffect::Take);
      }
      return true;
    }
    if (pointInRect(x, y, tutorial_.videoPortraitRect)) {
      tutorial_.profCuteUntilMs = SDL_GetTicks() + 2600;   // the joke, see renderTutorial
      ++tutorial_.profCuteQuip;
      return true;
    }
    if (pointInRect(x, y, tutorial_.cardRect)) {
      return true;   // the card is not a hole into the desk under it
    }
    const SDL_Rect target = tutorialTargetRect();
    if (target.w > 0 && !pointInRect(x, y, target) && tutorial_.step > 0) {
      ++tutorial_.missClicks;
    }
    return false;
  }

  // Esc leaves the tour, but only when nothing else is waiting for it. That
  // is decided at the END of handleKeyDown (tutorialTakesEscape), not here:
  // a list of exceptions here missed DASH, so "Close the DASH (Esc)" in the
  // presets lesson closed the lesson instead (James, 2026-11-07), and every
  // page added later would have missed it too.
  // Esc that nothing open wanted: it leaves the tour rather than walking the
  // desk's own Esc ladder (which clears outputs on the second press).
  bool tutorialTakesEscape() {
    if (!tutorial_.active) return false;
    endTutorial(tutorial_.step == tutorialStepCount() - 1);
    return true;
  }

  bool handleTutorialKey(SDL_Keycode key, bool keyRepeat) {
    if (!tutorial_.active || keyRepeat) return false;
    if (karasoka_.inviteStage) return handleKarasokaInviteKey(key);
    // ANY key while the output has the screen, Esc included: Esc would
    // otherwise leave the tour from behind a screen with no tour on it.
    if (tutorial_.deskEatenOutput >= 0) {
      tutorialGiveDeskBack();
      return true;
    }
    if (tutorial_.step == 0 && (key == SDLK_RETURN || key == SDLK_KP_ENTER)) {
      advanceTutorial();
      return true;
    }
    return false;
  }

  // ── The teachers ──────────────────────────────────────────────────────────
  //
  // Sixteen by twenty, from the Teacher board. Drawn in the THEME's inks so
  // they belong on every colourway; the lipstick, the sparkle and the blush
  // are the fixed colours. Dr. Pixel is the "a tad cuter" one: round lenses
  // (F) with big eyes (E) and a glint (W), and a blush (B). James kept the
  // Professor as he was ("I love the new Dr Pixel but prefer the old prof
  // video. Maybe use the cute him as a joke?", 2026-10-28): the cute one,
  // bow tie and all, is what a click on him shows for a moment.
  //
  // And they move: a blink now and then, out of step with each other, and a
  // mouth that opens and shuts while the line is being said aloud.
  void drawTutorialPortrait(const SDL_Rect& box, bool pixelTeacher, bool speaking) {
    static const char* kPixel[20] = {
      "....HHHHHHHH....",
      "...HHHHHHHHHH...",
      "..HHHHHHHHHHHH..",
      "..HHHHHHHSSSHH..",
      "..HHHSSSSSSSSH..",
      "..HFFFFSSFFFFH..",
      "..HFWEFFFFWEFH..",
      "..HFEEFSSFEEFH..",
      "..HSFFSSSSFFSH..",
      "..HBBSSSSSSBBH..",
      "..HSSSSLLSSSSH..",
      "..HHSSSSSSSSHHY.",
      "..HHH.SSSS.HHH..",
      "...HH.SSSS.HH...",
      "....CCCDDCCC....",
      "...CCCCDDCCCC...",
      "..CCCCCDDCCCCC..",
      ".CCCCCCDDCCCCCC.",
      ".CCCCCCDDCCCCCC.",
      ".CCCCCCDDCCCCCC.",
    };
    static const char* kVideo[20] = {
      "..H.HH.HH.HH.H..",
      ".HHHHHHHHHHHHHH.",
      ".HHHHHHHHHHHHHH.",
      "HHHHSSSSSSSSHHHH",
      ".HHSSSSSSSSSSHH.",
      "..SGGGGSSGGGGS..",
      "..SGDDGGGGDDGS..",
      "..SGGGGSSGGGGS..",
      "..SSSSSSSSSSSS..",
      "..SSSSSDDSSSSS..",
      "..SDSMMMMMMSDS..",
      "..SSDMSSSSMDSS..",
      "...SDSMMMMSDS...",
      "....SSSSSSSS....",
      ".....SSSSSS.....",
      "..KKKKKSSKKKKK..",
      ".KKKKKKKKKKKKKK.",
      "KKKKKKKKKKKKKKKK",
      "KKKKKKKKKKKKKKKK",
      "KKKKKKKKKKKKKKKK",
    };
    static const char* kVideoCute[20] = {
      "...HH.HHHH.HH...",
      "..HHHHHHHHHHHH..",
      ".HHHHHHHHHHHHHH.",
      ".HHHSSSSSSSSHHH.",
      ".HHSSSSSSSSSSHH.",
      "..SFFFFSSFFFFS..",
      "..SFWEFFFFWEFS..",
      "..SFEEFSSFEEFS..",
      "..SSFFSSSSFFSS..",
      "..SBBSSDDSSBBS..",
      "..SSMMMMMMMMSS..",
      "..SSMSSDDSSMSS..",
      "...SSSSSSSSSS...",
      "....SSSSSSSS....",
      "......SSSS......",
      "..KKKKLLLLKKKK..",
      ".KKKKKKLLKKKKKK.",
      "KKKKKKKKKKKKKKKK",
      "KKKKKKKKKKKKKKKK",
      "KKKKKKKKKKKKKKKK",
    };
    const bool cute = !pixelTeacher && SDL_GetTicks() < tutorial_.profCuteUntilMs;
    const char* const* source = pixelTeacher ? kPixel : cute ? kVideoCute : kVideo;
    char rows[20][17];
    for (int r = 0; r < 20; ++r) {
      std::memcpy(rows[r], source[r], 17);
    }
    // A blink: 140 ms in every 3.9 s, the Professor 1.7 s behind.
    const bool blinking = (animationNow_ + (pixelTeacher ? 0 : 1700)) % 3900 < 140;
    // Talking: the mouth opens and shuts every 90 ms while the line is said.
    const bool talking = speaking && SDL_GetTicks() < tutorial_.babbleUntilMs &&
                         tutorial_.babbleIsPixel == pixelTeacher;
    const bool mouthOpen = talking && (lessonVoiceIsTract() ? teacherTractMouthOpen()
                                                                   : ((animationNow_ / 90) % 2) == 0);
    if (pixelTeacher || cute) {
      if (blinking) {
        for (int c = 0; c < 16; ++c) {
          if (rows[6][c] == 'W' || rows[6][c] == 'E') rows[6][c] = 'F';
        }
      }
      if (mouthOpen) {
        const int below = pixelTeacher ? 11 : 12;   // under the lips, or the smile
        rows[below][7] = 'D';
        rows[below][8] = 'D';
      }
    } else {
      if (blinking) {
        rows[6][4] = rows[6][5] = rows[6][10] = rows[6][11] = 'G';   // the pupils shut
      }
      if (mouthOpen) {
        rows[11][7] = 'D';
        rows[11][8] = 'D';
      }
    }
    Primitives::fillRect(controlRenderer_, box, speaking ? pal.mid : pal.dark);
    const int cell = std::max(1, std::min(box.w / 16, box.h / 20));
    const int ox = box.x + (box.w - cell * 16) / 2;
    // The one speaking bobs a pixel; the other holds still.
    const int bob = speaking ? static_cast<int>((animationNow_ / 260) % 2) : 0;
    const int oy = box.y + (box.h - cell * 20) / 2 - bob;
    const SDL_Color lipstick {200, 36, 60, 255};
    const SDL_Color sparkle {255, 220, 0, 255};
    const SDL_Color blush {255, 143, 168, 255};
    for (int r = 0; r < 20; ++r) {
      for (int c = 0; c < 16; ++c) {
        SDL_Color color;
        switch (rows[r][c]) {
          case 'H': case 'G': case 'M': case 'E': color = pal.deep; break;
          case 'S': case 'W': color = pal.light; break;
          case 'D': case 'F': color = pal.dark; break;
          case 'C': color = pal.light; break;
          case 'K': color = pal.deep; break;
          case 'L': color = lipstick; break;
          case 'Y': color = sparkle; break;
          case 'B': color = blush; break;
          default: continue;
        }
        Primitives::fillRect(controlRenderer_, SDL_Rect {ox + c * cell, oy + r * cell, cell, cell}, color);
      }
    }
  }

  // ANIMAL CROSSING ON A GAME BOY (James, 2026-10-28: "animal crossing esque
  // voices"). A blip a letter, pitched from the letter, so a line sounds like
  // itself every time it is said: Dr. Pixel bright and high, the Professor
  // an octave down and rounder. Vowels are the round pulse, consonants the
  // thin one. Through the desk's own DMG synth, so the Sound effects switch
  // turns it off, and only ever in the tour, which runs in its practice show.
  // A VOICE: what makes one speaker sound like themselves through the same
  // little synth. The teachers have one each, and so does every guest.
  struct BabbleVoice {
    double base = 440.0;     // the pitch of the first note of the scale
    int vowelMs = 64;        // how long a vowel lasts, a consonant a fifth less
    double vowelDuty = 0.5;  // round or thin
    double consonantDuty = 0.25;
    int range = 6;           // how many notes of the scale it uses: 1 is a monotone
    bool octaveBounce = false;   // every other letter an octave up (a chef, mostly)
    bool silent = false;     // a dog does not talk
    // On the wave channel, in chopped syllables (the robot DJs): which
    // wavetable, the notes it steps between, and the measured syllable length.
    int waveTable = 0;
    std::vector<double> notes;
    double syllableSec = 0.0, spreadSec = 0.0;
  };

  // THE ROBOTS' VOICE, from the reference James chose (2026-11-07, "Dubble
  // Bath (DIY Remix)"): measured pitch, syllable length and tone, rendered to
  // a WAV, measured again to match, and approved by ear ("thats fine"). A line
  // is cut into syllables (each vowel group with its consonants); each
  // syllable takes a note from the measured set, a length round the measured
  // median, sometimes a 2-semitone slide up, and a short gap after it.
  int waveBabbleNotes(const BabbleVoice& voice, const std::string& line, int delayMs,
                      std::vector<DmgNote>& notes) const {
    std::vector<std::string> syl;
    std::string word;
    auto flush = [&syl](const std::string& w) {
      std::string cur;
      bool seenVowel = false;
      for (char ch : w) {
        const bool vowel = std::strchr("aeiouy", ch) != nullptr;
        if (seenVowel && !vowel && !cur.empty()) {
          syl.push_back(cur);
          cur = std::string(1, ch);
          seenVowel = false;
        } else {
          cur += ch;
          seenVowel = seenVowel || vowel;
        }
      }
      if (!cur.empty()) syl.push_back(cur);
    };
    for (char ch : line) {
      if (std::isalpha(static_cast<unsigned char>(ch))) {
        word += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
      } else if (!word.empty()) {
        flush(word);
        word.clear();
      }
    }
    if (!word.empty()) flush(word);
    int at = delayMs;
    for (const std::string& s : syl) {
      long h = 0;
      for (std::size_t j = 0; j < s.size(); ++j) h += static_cast<unsigned char>(s[j]) * static_cast<long>(j + 3);
      const double f = voice.notes[static_cast<std::size_t>(h % static_cast<long>(voice.notes.size()))];
      const int dur = static_cast<int>(std::lround((voice.syllableSec + (h % 7 - 3) * voice.spreadSec) * 1000.0));
      DmgNote n {3, f, at, std::max(30, dur), 0.5, 12};
      n.table = voice.waveTable;
      n.slideSemitones = (h % 5 == 0) ? 2.0 : 0.0;
      notes.push_back(n);
      at += std::max(30, dur) + 35 + static_cast<int>(h % 3) * 15;
    }
    return at;
  }

  // The notes for a line, starting `delayMs` from now. Stage directions in
  // *asterisks* are not said: "*raises an eyebrow*" is a face, not words.
  int babbleNotes(const BabbleVoice& voice, const std::string& line, int delayMs,
                  std::vector<DmgNote>& notes) const {
    static const int kScale[6] = {0, 2, 4, 7, 9, 12};
    int at = delayMs;
    int letters = 0;
    bool inAction = false;
    for (std::size_t i = 0; i < line.size() && letters < 26; ++i) {
      if (line[i] == '*') { inAction = !inAction; continue; }
      if (inAction) continue;
      const int c = std::tolower(static_cast<unsigned char>(line[i]));
      if (c < 'a' || c > 'z') {
        if (c == '.' || c == '!' || c == '?') at += 110;
        else if (c == ' ' || c == ',') at += 30;
        continue;
      }
      const bool vowel = std::strchr("aeiouy", c) != nullptr;
      const int step = kScale[(c - 'a') % std::clamp(voice.range, 1, 6)];
      double freq = voice.base * std::pow(2.0, step / 12.0);
      if (voice.octaveBounce && (letters % 2) == 1) freq *= 2.0;
      const int len = vowel ? voice.vowelMs - 6 : voice.vowelMs * 4 / 5 - 6;
      notes.push_back(DmgNote {letters % 2, freq, at, std::max(20, len),
                               vowel ? voice.vowelDuty : voice.consonantDuty, vowel ? 11 : 9});
      at += vowel ? voice.vowelMs : voice.vowelMs * 4 / 5;
      ++letters;
    }
    return at;
  }

  // ── The Experimental voice (James 2026-11-14) ─────────────────────────────
  // core/vocal_tract.hpp says the line; it is rendered on a worker thread
  // (about 15 ms of work per second of speech) and queued when it is ready,
  // so the desk never waits. The mouths follow the tract's lips.
  struct TractLine {
    std::atomic<bool> ready {false};
    deckboy::voice::Spoken spoken;
  };
  std::shared_ptr<TractLine> teacherTract_, guestTract_;
  bool teacherTractQueued_ = true, guestTractQueued_ = true;
  Uint64 teacherTractStartMs_ = 0;

  // 0 CHIP, 1 EXPERIMENTAL: WORDS, 2 OFF, 3 EXPERIMENTAL: SOUNDS (the numbers
  // are saved in shows; SOUNDS came last). The button steps CHIP, WORDS,
  // SOUNDS, OFF.
  static const char* lessonVoiceName(int v) {
    return v == 1 ? "EXPERIMENTAL: WORDS" : v == 3 ? "EXPERIMENTAL: SOUNDS" : v == 2 ? "OFF" : "CHIP";
  }
  const char* lessonVoiceName() const { return lessonVoiceName(project_.lessonVoice); }
  bool lessonVoiceIsTract() const { return project_.lessonVoice == 1 || project_.lessonVoice == 3; }
  int nextLessonVoice() const {
    switch (project_.lessonVoice) {
      case 0: return 1;
      case 1: return 3;
      case 3: return 2;
      default: return 0;
    }
  }

  void setLessonVoice(int v) {
    project_.lessonVoice = std::clamp(v, 0, 3);
    markProjectDirty();
    triggerToast(deckboy::core::i18n::format("lesson voices: {1}", {deckboy::core::i18n::translate(lessonVoiceName())}));
    // The line being said stops at once: OFF means quiet now, not after the
    // sentence (in 0.99.428 a line went on for 5 s after OFF), and a new voice
    // never talks over the old one.
    if (uiAudioStream_) SDL_ClearAudioStream(uiAudioStream_);
    teacherTract_.reset();
    guestTract_.reset();
    teacherTractQueued_ = guestTractQueued_ = true;
    guestPendingNotes_.clear();
    // Said again in the new voice, so the choice is heard at once.
    tutorial_.pixelBabbled.clear();
    tutorial_.videoBabbled.clear();
    guestLineSeen_.clear();
  }

  static std::shared_ptr<TractLine> renderTractLine(const std::string& who, const std::string& line, bool sounds) {
    auto out = std::make_shared<TractLine>();
    std::thread([out, who, line, sounds] {
      const std::string said = sounds ? deckboy::voice::onomatopoeia(who, line) : line;
      out->spoken = deckboy::voice::speak(said, deckboy::voice::castVoice(who), kAudioRate);
      out->ready.store(true);
    }).detach();
    return out;
  }

  // Queue a rendered line on the UI stream (16-bit stereo), as queueDmgPattern does.
  bool queueTractLine(const TractLine& t) {
    if (!project_.uiSoundsEnabled || !uiAudioStream_ || t.spoken.samples.empty()) return false;
    SDL_ClearAudioStream(uiAudioStream_);
    // 0.5: as loud as the chip voices it stands in for, by ear on the meters.
    std::vector<std::int16_t> pcm(t.spoken.samples.size() * 2u);
    for (std::size_t i = 0; i < t.spoken.samples.size(); ++i) {
      const auto s = static_cast<std::int16_t>(std::lround(std::clamp(t.spoken.samples[i] * 0.5f, -1.0f, 1.0f) * 32767.0f));
      pcm[i * 2u] = pcm[i * 2u + 1u] = s;
    }
    if (const char* capture = std::getenv("DECKBOY_UI_SOUND_CAPTURE"); capture && *capture) {
      if (std::FILE* f = std::fopen(capture, "ab")) {
        std::fwrite(pcm.data(), sizeof(std::int16_t), pcm.size(), f);
        std::fclose(f);
      }
    }
    SDL_PutAudioStreamData(uiAudioStream_, pcm.data(), static_cast<int>(pcm.size() * sizeof(std::int16_t)));
    deckboySetAudioPaused(uiAudioStream_, false);
    return true;
  }

  static int tractLineMs(const TractLine& t) {
    return static_cast<int>(t.spoken.samples.size() * 1000 / static_cast<std::size_t>(kAudioRate));
  }

  // Is the teacher's mouth open now? The tract's lips, a frame at a time.
  bool teacherTractMouthOpen() const {
    if (!lessonVoiceIsTract() || !teacherTract_ || !teacherTractQueued_ || !teacherTract_->ready.load()) return false;
    const Uint64 now = SDL_GetTicks();
    if (now < teacherTractStartMs_) return false;
    const std::size_t frame = static_cast<std::size_t>((now - teacherTractStartMs_) * 60 / 1000);
    const auto& m = teacherTract_->spoken.mouth;
    return frame < m.size() && m[frame] > 0.35f;
  }

  void tutorialBabble(bool pixel, const std::string& line) {
    if (!tutorial_.active) return;
    if (lessonVoiceIsTract()) {
      teacherTract_ = renderTractLine(pixel ? "DR. PIXEL" : "PROF. VIDEO", line, project_.lessonVoice == 3);
      teacherTractQueued_ = false;
      tutorial_.babbleIsPixel = pixel;
      // Until it is ready and queued, the guest waits behind a line of unknown
      // length: hold it for now and let serviceGuestBabble start it.
      tutorial_.babbleUntilMs = SDL_GetTicks() + 60000;
      return;
    }
    BabbleVoice voice;
    voice.base = pixel ? 659.25 : 329.63;   // E5, E4
    std::vector<DmgNote> notes;
    const int at = babbleNotes(voice, line, 0, notes);
    if (notes.empty()) return;
    if (project_.lessonVoice == 0) queueDmgPattern(notes, 0.09f);   // OFF: the mouths still move
    tutorial_.babbleUntilMs = SDL_GetTicks() + static_cast<Uint64>(at);
    tutorial_.babbleIsPixel = pixel;
  }

  // EVERY GUEST HAS A VOICE (James, 2026-11-07: "the guests dont have
  // voices?"). Same synth as the teachers, cast to the character: the keeper
  // low and slow, the coach gruff, the robots one note, the chef bouncing.
  static BabbleVoice guestVoice(const std::string& name) {
    BabbleVoice v;
    if (name == "COACH MARV")             { v.base = 196.0; v.vowelMs = 48; v.vowelDuty = 0.5; v.consonantDuty = 0.5; }
    else if (name == "JUNE O'NEIL")       { v.base = 523.25; v.vowelMs = 56; }
    else if (name == "TURNIP TOP")        { v.base = 440.0; v.vowelMs = 70; v.range = 6; }
    else if (name == "CHEF BORK")         { v.base = 293.66; v.vowelMs = 58; v.octaveBounce = true; }
    else if (name == "DONNA WHEEL")       { v.base = 587.33; v.vowelMs = 46; }
    else if (name == "KEEPER ROOK")       { v.base = 146.83; v.vowelMs = 84; v.vowelDuty = 0.5; }
    else if (name == "AGENT BRANDT")      { v.base = 246.94; v.vowelMs = 60; v.vowelDuty = 0.125; v.range = 3; }
    else if (name == "AGENT HOLLIS")      { v.base = 311.13; v.vowelMs = 56; v.range = 4; }
    else if (name == "MR. SALTY")         { v.base = 392.0; v.vowelMs = 74; v.vowelDuty = 0.125; v.consonantDuty = 0.125; }
    else if (name == "OPTIMUS PRIMETIME") { v.base = 110.0; v.vowelMs = 92; v.vowelDuty = 0.5; v.range = 3; }
    else if (name.rfind("DEFT FUNK", 0) == 0) {
      // Silver the high voice, Gold the low one (see waveBabbleNotes).
      if (name.find("GOLD") != std::string::npos) {
        v.waveTable = 2;
        v.notes = {104.0, 117.0, 117.0, 132.0};
        v.syllableSec = 0.12;
        v.spreadSec = 0.025;
      } else {
        v.waveTable = 1;
        v.notes = {262.0, 300.0, 314.0, 350.0, 417.0, 466.0};
        v.syllableSec = 0.075;
        v.spreadSec = 0.012;
      }
    }
    else if (name == "WALLIS")            { v.base = 349.23; v.vowelMs = 60; }
    else if (name == "CAROLINE POLKADOT") { v.base = 659.25; v.vowelMs = 92; v.vowelDuty = 0.125; v.range = 10; }
    else if (name == "GROMMET")           { v.silent = true; }
    else if (name == "LT. HAILA")         { v.base = 466.16; v.vowelMs = 54; }
    else if (name == "ENSIGN JINKLEY")    { v.base = 415.30; v.vowelMs = 40; }
    else if (name == "MADAME HEX")        { v.base = 349.23; v.vowelMs = 52; v.range = 5; v.vowelDuty = 0.125; }
    else {
      // Anyone not cast yet still gets a voice of their own, from their name.
      unsigned h = 2166136261u;
      for (char ch : name) h = (h ^ static_cast<unsigned char>(ch)) * 16777619u;
      v.base = 220.0 * std::pow(2.0, (h % 24) / 12.0);
      v.vowelMs = 48 + static_cast<int>(h % 30);
    }
    return v;
  }

  // The guest speaks once the teacher has finished, and the mouth moves only
  // while it does.
  void tutorialGuestBabble(const char* name, const std::string& line) {
    if (!tutorial_.active || !name) return;
    const BabbleVoice voice = guestVoice(name);
    const Uint64 now = SDL_GetTicks();
    const int wait = tutorial_.babbleUntilMs > now
                       ? static_cast<int>(tutorial_.babbleUntilMs - now) + 250 : 200;
    if (voice.silent) {
      guestTalkFromMs_ = guestTalkUntilMs_ = 0;
      return;
    }
    if (lessonVoiceIsTract()) {
      guestTract_ = renderTractLine(name, line, project_.lessonVoice == 3);
      guestTractQueued_ = false;
      guestPendingNotes_.clear();
      guestTalkFromMs_ = guestTalkUntilMs_ = 0;
      return;
    }
    // HELD, NOT QUEUED NOW. Queuing a pattern clears whatever the synth is
    // playing, so a guest queued with the teacher's line cut the teacher off
    // mid-sentence. The notes wait in guestPendingNotes_ and go out when the
    // teacher has finished (serviceGuestBabble).
    guestPendingNotes_.clear();
    const int end = voice.waveTable > 0 ? waveBabbleNotes(voice, line, 0, guestPendingNotes_)
                                        : babbleNotes(voice, line, 0, guestPendingNotes_);
    if (guestPendingNotes_.empty()) return;
    guestPendingAtMs_ = now + static_cast<Uint64>(wait);
    guestTalkFromMs_ = guestPendingAtMs_;
    guestTalkUntilMs_ = guestPendingAtMs_ + static_cast<Uint64>(end);
  }

  // Sends the guest's held line once its moment comes.
  void serviceGuestBabble() {
    // The Experimental voice: the teacher's line goes out when it is ready,
    // the guest's 250 ms after the teacher has finished.
    if (lessonVoiceIsTract()) {
      if (!tutorial_.active) return;
      const Uint64 now = SDL_GetTicks();
      if (teacherTract_ && !teacherTractQueued_ && teacherTract_->ready.load()) {
        teacherTractQueued_ = true;
        queueTractLine(*teacherTract_);
        teacherTractStartMs_ = now;
        tutorial_.babbleUntilMs = now + static_cast<Uint64>(tractLineMs(*teacherTract_));
      }
      const bool teacherDone = teacherTractQueued_ && now >= tutorial_.babbleUntilMs + 250;
      if (guestTract_ && !guestTractQueued_ && guestTract_->ready.load() && teacherDone) {
        guestTractQueued_ = true;
        queueTractLine(*guestTract_);
        guestTalkFromMs_ = now;
        guestTalkUntilMs_ = now + static_cast<Uint64>(tractLineMs(*guestTract_));
      }
      return;
    }
    if (guestPendingNotes_.empty()) return;
    if (!tutorial_.active) {
      guestPendingNotes_.clear();
      return;
    }
    if (SDL_GetTicks() < guestPendingAtMs_) return;
    if (project_.lessonVoice == 0) queueDmgPattern(guestPendingNotes_, 0.09f);
    guestPendingNotes_.clear();
  }

  // ── Drawing ───────────────────────────────────────────────────────────────

  // Dr. Pixel's line now: the step's, fitted to the screens there are and to
  // what has just happened, before any roast takes it over. The card draws it
  // and TUTORIAL STATUS reports it.
  std::string tutorialPixelSays() const {
    if (tutorial_.lesson > 0) return tutorialLineNow().pixel;
    std::string says = tutorialLine(tutorial_.step).pixel;
    if (tutorial_.step == 1) {
      says = settingsOpen_ ? std::string("There. The button that says OUTPUT OFF. Make it say ON, skapi.")
                           : tutorialOutputStepLine(tutorialScreens());
    }
    if (tutorial_.step == 2 && tutorial_.deskJoke) {
      says = tutorialDeskEatenJoke(tutorial_.deskEatenWhy) + " Now a picture: press I, or SHOW ME.";
    }
    // The crossfade step says what is missing, rather than "TAKE" again.
    if (tutorial_.step == 5 && tutorial_.crossfadeFrom.empty()) {
      says = "Nothing is live to fade from, skapi. TAKE one cue first, then pick the other and give it a time.";
    } else if (tutorial_.step == 5 && tutorial_.crossfadeWasCut && tutorialSelectedTransitionSeconds() <= 0.0) {
      says = "That was a cut, skapi. Fast, but not a crossfade. Pick the other cue, press + on transition, then TAKE.";
    } else if (tutorial_.step == 5 && tutorialSelectedTransitionSeconds() > 0.0) {
      says = "Good. " + formatSeconds(tutorialSelectedTransitionSeconds()) + " of crossfade. Now TAKE, skapi.";
    }
    // A screen plugged in or pulled out is answered for a few seconds, then
    // the step's own instruction comes back.
    if (SDL_GetTicks() < tutorial_.screenNoteUntilMs) says = tutorial_.screenNote;
    return says;
  }

  void renderTutorial(int width, int height) {
    serviceTutorial();
    serviceGuestBabble();
    if (!tutorial_.active) return;
    if (karasoka_.inviteStage) { renderKarasokaInvite(width,height); return; }
    const TutorialLine line = tutorialLineNow();
    const int stepCount = tutorialStepCount();
    // An open menu is where the next click goes, whatever the step pointed at
    // to open it. The card is drawn after the menu and swallows clicks, so in
    // Coach Marv's lesson it sat on SOURCE's "Video Synth" row and the row
    // could not be clicked. While a menu is open it is the target: undimmed,
    // and the card goes beside it (menuTarget below).
    SDL_Rect menuOpenRect {};
    if (contextMenuOpen_ && contextMenuRect_.w > 0) {
      menuOpenRect = contextMenuRect_;
    } else if (dropdown_.open && dropdown_.popoverRect.w > 0) {
      menuOpenRect = dropdown_.popoverRect;
    }
    const bool menuTarget = menuOpenRect.w > 0;
    const SDL_Rect target = menuTarget ? menuOpenRect : tutorialTargetRect();
    tutorial_.targetRect = target;

    // The dim, with a hole round the target.
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(controlRenderer_, 6, 22, 6, 150);
    if (target.w > 0) {
      const int pad = uiScaled(4);
      const SDL_Rect hole {target.x - pad, target.y - pad, target.w + pad * 2, target.h + pad * 2};
      const SDL_FRect parts[4] = {
        {0.0f, 0.0f, static_cast<float>(width), static_cast<float>(std::max(0, hole.y))},
        {0.0f, static_cast<float>(hole.y + hole.h), static_cast<float>(width),
         static_cast<float>(std::max(0, height - hole.y - hole.h))},
        {0.0f, static_cast<float>(hole.y), static_cast<float>(std::max(0, hole.x)), static_cast<float>(hole.h)},
        {static_cast<float>(hole.x + hole.w), static_cast<float>(hole.y),
         static_cast<float>(std::max(0, width - hole.x - hole.w)), static_cast<float>(hole.h)},
      };
      SDL_RenderFillRects(controlRenderer_, parts, 4);
      // The glow: yellow, breathing, so the eye finds it from across a room.
      const double pulse = 0.5 + 0.5 * std::sin(static_cast<double>(animationNow_) * 0.006);
      const Uint8 a = static_cast<Uint8>(150 + 105 * pulse);
      for (int i = 0; i < uiScaled(4); ++i) {
        SDL_SetRenderDrawColor(controlRenderer_, 255, 220, 0, static_cast<Uint8>(a - i * 25));
        const SDL_FRect ring {static_cast<float>(hole.x - i), static_cast<float>(hole.y - i),
                              static_cast<float>(hole.w + i * 2), static_cast<float>(hole.h + i * 2)};
        SDL_RenderRect(controlRenderer_, &ring);
      }
    } else if (tutorial_.step == 0 || tutorial_.step == stepCount - 1) {
      SDL_FRect all {0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)};
      SDL_RenderFillRect(controlRenderer_, &all);
    }
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);

    // The card: two portraits, two lines, the progress and the three buttons.
    TTF_Font* titleFont = fontPixelSmall_ ? fontPixelSmall_ : fontSmall_;
    const int pad = uiScaled(14);
    const int cardW = std::min(width - uiScaled(32), uiScaled(780));
    const int portrait = uiScaled(64);
    const int textX = pad + portrait + uiScaled(12);
    const int textW = cardW - textX - pad;

    bool praiseFromPixel = true;
    const bool praising = SDL_GetTicks() < tutorial_.praiseUntilMs && tutorial_.step > 0;
    const char* praise = praising ? tutorialPraise(tutorial_.praiseIndex, praiseFromPixel) : nullptr;
    bool roastFromPixel = true;
    const char* roast = (tutorial_.missClicks >= 4 && !praising)
                          ? tutorialRoast(tutorial_.step, roastFromPixel) : nullptr;

    std::string pixelSays = tutorialPixelSays();
    std::string videoSays = line.video;
#ifdef __APPLE__
    // A Mac saves with Cmd, and the tour says what the keyboard in front of
    // the operator says.
    for (std::string* said : {&pixelSays, &videoSays}) {
      for (std::size_t at = said->find("Ctrl+"); at != std::string::npos; at = said->find("Ctrl+", at)) {
        said->replace(at, 4, "Cmd");
      }
    }
#endif
    if (tutorial_.step == 2 && tutorial_.deskJoke) {
      videoSays = "A feedback loop! Output patched straight back into the desk. Happens to the best of us. "
                  "Mostly to me. 1983. We don't talk about 1983.";
    }
    // A roast takes over the speaker's line; praise goes in the header, so the
    // next step's instructions are never hidden behind the last one's applause.
    if (roast) (roastFromPixel ? pixelSays : videoSays) = roast;
    // THE JOKE: a click on the Professor shows the cuter him for a moment,
    // and he has something to say about it.
    // The rakia: twelve seconds of it, in three acts. Twice a session; after
    // that Dr. Pixel cuts everyone off. Once a glass has been poured in the
    // tour and in every lesson, act three is Rat Dad's napkin instead, and it
    // stays up long enough to read.
    const double rakiaT = tutorial_.rakiaAtMs ? (SDL_GetTicks() - tutorial_.rakiaAtMs) / 1000.0 : 1e9;
    const bool rakiaDry = tutorial_.rakiaPoured > 2;
    const bool rakia = rakiaT < (rakiaDry ? 4.0 : (tutorial_.rakiaNapkin ? 30.0 : 12.0));
    if (rakia && rakiaDry) {
      pixelSays = "No more rakia. The rat has a problem.";
    } else if (rakia && rakiaT < 4.0) {
      pixelSays = "Nazdrave, skapi! Baba's rakia, from Belogradchik. One glass, for the lesson.";
      videoSays = "Is this... is this allowed during a tutorial?";
    } else if (rakia && rakiaT < 8.0) {
      pixelSays = "*shakes head* That means one more.";
      videoSays = "I love you all. I love the oscillator. I love the OUTPUT. It's video. I know. I KNOW.";
    } else if (rakia && tutorial_.rakiaNapkin) {
      pixelSays = "The rat left a napkin, skapi. It says: \"A fortress stands in the rocks above Baba's town. The locals just call it 'the fortress', in their own language. Type that word where Deckboy talks about itself.\"";
      videoSays = "A riddle, on a napkin. Is the rat a professor now?";
    } else if (rakia) {
      pixelSays = "...and the rat took the rakia. Every time, skapi. Every single time.";
      videoSays = "Was that a rat? In a hat? With a pizza?";
    }
    const bool profJoke = SDL_GetTicks() < tutorial_.profCuteUntilMs;
    if (profJoke) {
      static const char* kQuips[4] = {
        "Stop that. I am a serious man.",
        "Do not tell Dr. Pixel about this.",
        "This never happened. Back to the patch bay.",
        "It was the eighties. Everyone had a bow tie.",
      };
      videoSays = kQuips[(tutorial_.profCuteQuip + 3) % 4];
    }

    const auto pixelLines = codeWrapText(fontBase_, "DR. PIXEL:  " + lessonText(pixelSays), textW);
    const auto videoLines = codeWrapText(fontBase_, "PROF. VIDEO:  " + lessonText(videoSays), textW);
    const int lineH = textLineHeight(fontBase_);
    const int headH = std::max(uiScaled(22), textLineHeight(titleFont));
    const int blockGap = uiScaled(10);
    const int pixelH = std::max(portrait, static_cast<int>(pixelLines.size()) * lineH);
    const int videoH = std::max(portrait, static_cast<int>(videoLines.size()) * lineH);
    const int buttonH = uiScaled(40);
    // A lesson's guest: no portrait, the name in capitals, under the teachers.
    const auto guestLines = line.guest ? codeWrapText(fontBase_, std::string(line.guestName ? line.guestName : "GUEST") +
                                                                     ":  \"" + lessonText(line.guest) + "\"", textW)
                                       : std::vector<std::string> {};
    const bool guestHasFace = line.guest && guestFace(line.guestName) != nullptr;
    const int guestH = guestLines.empty() ? 0
                       : std::max(guestHasFace ? portrait : 0, static_cast<int>(guestLines.size()) * lineH) + blockGap;
    const int cardH = pad + headH + uiScaled(8) + pixelH + blockGap + videoH + guestH + uiScaled(12) + buttonH + pad;

    // Away from the target: above it when it is in the lower half, below it
    // when it is in the upper, centred when there is none.
    int cardY = (height - cardH) / 2;
    // A lesson step with nothing to point at is usually asking you to look
    // at something (a scope, the monitor): the card gets out of the middle.
    if (target.w <= 0 && tutorial_.lesson > 0 && tutorial_.step > 0 && tutorial_.step < stepCount - 1) {
      cardY = std::max(uiScaled(8), height - cardH - uiScaled(8));
    }
    if (target.w > 0) {
      const int gap = uiScaled(18);
      if (target.y + target.h / 2 > height / 2) {
        cardY = target.y - gap - cardH;
      } else {
        cardY = target.y + target.h + gap;
      }
      cardY = std::clamp(cardY, uiScaled(8), std::max(uiScaled(8), height - cardH - uiScaled(8)));
    }
    int cardX = (width - cardW) / 2;
    if (target.w > 0) {
      cardX = std::clamp(target.x + target.w / 2 - cardW / 2, uiScaled(8),
                         std::max(uiScaled(8), width - cardW - uiScaled(8)));
    }
    // A menu is tall, so above or below it often does not fit: beside it,
    // on whichever side has the room.
    if (menuTarget) {
      const int gap = uiScaled(18);
      const int roomRight = width - (target.x + target.w) - gap - uiScaled(8);
      const int roomLeft = target.x - gap - uiScaled(8);
      if (roomRight >= cardW || roomLeft >= cardW) {
        cardX = roomRight >= cardW ? target.x + target.w + gap : target.x - gap - cardW;
        cardY = std::clamp(target.y, uiScaled(8), std::max(uiScaled(8), height - cardH - uiScaled(8)));
      }
    }
    // NEVER OVER WHAT IT POINTS AT (James, 2026-11-16: "the text box covers
    // the duration selector for the shatter", then "check all lessons again
    // for the box covering the thing its telling you to use"). Above or below
    // the target was chosen by which half it is in, then clamped to the
    // window, and with no room on that side the clamp put the card back over
    // it. Now every side is tried -- the first choice, the other of above and
    // below, then right and left of it -- and the first that leaves the target
    // clear wins; if none can, the one covering the least of it.
    if (target.w > 0 && target.h > 0) {
      const int gap = uiScaled(18);
      const int edge = uiScaled(8);
      // Clear of the target AND the rows just above and below it: a step uses
      // its neighbours too ("choose shatter, give it a time" points at the
      // style row; the time row is the one above it, and the card sat on it).
      const int rows = uiScaled(96);
      const SDL_Rect keep {target.x, target.y - rows, target.w, target.h + rows * 2};
      auto clampX = [&](int x) { return std::clamp(x, edge, std::max(edge, width - cardW - edge)); };
      auto clampY = [&](int y) { return std::clamp(y, edge, std::max(edge, height - cardH - edge)); };
      auto covered = [&](int x, int y) {
        const int ox = std::max(0, std::min(x + cardW, keep.x + keep.w) - std::max(x, keep.x));
        const int oy = std::max(0, std::min(y + cardH, keep.y + keep.h) - std::max(y, keep.y));
        // The target itself weighs far more than its neighbours.
        const int tx = std::max(0, std::min(x + cardW, target.x + target.w) - std::max(x, target.x));
        const int ty = std::max(0, std::min(y + cardH, target.y + target.h) - std::max(y, target.y));
        return static_cast<long long>(ox) * oy + 1000LL * tx * ty;
      };
      const int centreX = clampX(target.x + target.w / 2 - cardW / 2);
      const int sideY = clampY(target.y + target.h / 2 - cardH / 2);
      const std::pair<int, int> tries[] = {
        {cardX, cardY},
        {centreX, clampY(keep.y - gap - cardH)},
        {centreX, clampY(keep.y + keep.h + gap)},
        {clampX(keep.x + keep.w + gap), sideY},
        {clampX(keep.x - gap - cardW), sideY},
      };
      long long best = -1;
      for (const auto& [x, y] : tries) {
        const long long c = covered(x, y);
        if (best < 0 || c < best) {
          best = c;
          cardX = x;
          cardY = y;
        }
        if (c == 0) break;
      }
    }
    // NEVER OVER THE PICTURE EITHER (James, 2026-12-09: "make sure the lesson
    // text screen never blocks critical items on the preview screen"). A
    // step with nothing to point at sat in the middle of the monitor, and a
    // pointed one could still land on it. The monitor's picture (and, in the
    // Pro Player, both pictures and the clocks) is protected: if the card
    // covers any of it, every spot -- the ones above, the corners, the top
    // and bottom middles -- is weighed, and the one covering least wins; the
    // pointed-at control still weighs most, the pictures next, its
    // neighbouring rows least.
    {
      std::vector<SDL_Rect> pictures;
      if (deskLayoutIs("pro-player")) {
        for (const SDL_Rect& r : proProtect_) if (r.w > 0 && r.h > 0) pictures.push_back(r);
      } else if (deskLayoutIsClassic() && warpMonitorInner_.w > 0 && warpMonitorInner_.h > 0) {
        pictures.push_back(warpMonitorInner_);
      }
      auto overlap = [&](const SDL_Rect& a, int x, int y) -> long long {
        const int ox = std::max(0, std::min(x + cardW, a.x + a.w) - std::max(x, a.x));
        const int oy = std::max(0, std::min(y + cardH, a.y + a.h) - std::max(y, a.y));
        return static_cast<long long>(ox) * oy;
      };
      // ...and nothing else the card names (James: "or cover other elements
      // relevant to the lesson"): every desk button it says in capitals
      // (TAKE, SOURCE, MENU, BLACK...) and every cue it names in quotes.
      std::vector<SDL_Rect> named;
      {
        const std::string& said = pixelSays;
        std::string word;
        auto flush = [&] {
          if (word.size() >= 3) {
            bool caps = true;
            for (char ch : word) caps = caps && (std::isupper(static_cast<unsigned char>(ch)) || ch == '+');
            if (caps) {
              const SDL_Rect r = tutorialButtonRect(word.c_str());
              if (r.w > 0) named.push_back(r);
            }
          }
          word.clear();
        };
        for (char ch : said) {
          if (std::isalnum(static_cast<unsigned char>(ch))) word += ch; else flush();
        }
        flush();
        if (tutorial_.lesson > 0) {
          for (std::size_t q = said.find('\''); q != std::string::npos; q = said.find('\'', q + 1)) {
            const std::size_t end = said.find('\'', q + 1);
            if (end == std::string::npos || end - q < 3 || end - q > 48) continue;
            const std::string cueName = said.substr(q + 1, end - q - 1);
            int d = -1;
            const int i = lessonFindCue([&](const Cue& c) { return c.name == cueName; }, &d);
            if (i >= 0) {
              const SDL_Rect r = lessonCueRowRect(d, i);
              if (r.w > 0) named.push_back(r);
            }
            q = end;
          }
        }
      }
      auto cost = [&](int x, int y) {
        long long c = 0;
        for (const SDL_Rect& p : pictures) c += 200LL * overlap(p, x, y);
        for (const SDL_Rect& n : named) c += 1000LL * overlap(n, x, y);
        if (target.w > 0 && target.h > 0) {
          const int rows = uiScaled(96);
          c += overlap(SDL_Rect {target.x, target.y - rows, target.w, target.h + rows * 2}, x, y);
          c += 100000LL * overlap(target, x, y);
        }
        return c;
      };
      long long onPicture = 0;
      for (const SDL_Rect& pic : pictures) onPicture += overlap(pic, cardX, cardY);
      for (const SDL_Rect& n : named) onPicture += overlap(n, cardX, cardY);
      if (onPicture > 0) {
        const int edge = uiScaled(8);
        const int right = std::max(edge, width - cardW - edge), bottom = std::max(edge, height - cardH - edge);
        const int midX = std::max(edge, (width - cardW) / 2);
        const std::pair<int, int> spots[] = {
          {cardX, cardY}, {midX, bottom}, {midX, edge}, {edge, bottom}, {right, bottom}, {edge, edge}, {right, edge},
        };
        long long best = -1;
        for (const auto& [x, y] : spots) {
          const long long c = cost(x, y);
          if (best < 0 || c < best) {
            best = c;
            cardX = x;
            cardY = y;
          }
        }
      }
    }
    // Rakia sways the card: gently at first, then less gently.
    if (rakia && !rakiaDry) {
      // Still after twelve seconds, so the napkin can be read.
      const double sway = std::min(1.0, rakiaT / 3.0) * (rakiaT > 10.0 ? std::max(0.0, (12.0 - rakiaT) / 2.0) : 1.0);
      cardX += static_cast<int>(std::sin(rakiaT * 2.6) * uiScaled(8) * sway);
      cardY += static_cast<int>(std::sin(rakiaT * 1.3) * uiScaled(3) * sway);
    }
    const SDL_Rect card {cardX, cardY, cardW, cardH};
    tutorial_.cardRect = card;
    Primitives::drawFramedPanel(controlRenderer_, card, pal.shellInner, pal.deep, pal.light);

    int y = card.y + pad;
    // A string, not a fixed buffer: a translated title is several bytes a
    // letter in Japanese or Greek, and a cut one draws a broken glyph.
    // "2 / 5" with its spaces is two numbers to the bidi algorithm, and a
    // right-to-left line puts them in its own order: "5 / 2". Without the
    // spaces it is one number, read the same way everywhere.
    const char* stepOf = deckboy::core::i18n::activeIsRtl() ? "/" : " / ";
    const std::string head = std::to_string(tutorial_.step + 1) + stepOf + std::to_string(stepCount) + "  -  " +
                             lessonText(line.title);
    drawTextSafe(controlRenderer_, titleFont, SDL_Rect {card.x + pad, y, cardW - pad * 2, headH},
                 head, pal.inkSoft);
    const std::string quip = lessonQuipNow();
    if (!quip.empty() || praise) {
      const std::string said = !quip.empty() ? quip
                                             : std::string(praiseFromPixel ? "DR. PIXEL: " : "PROF. VIDEO: ") + lessonText(praise);
      const int headLeftW = measuredTextWidth(titleFont, head) + uiScaled(24);
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect {card.x + pad + headLeftW, y, cardW - pad * 2 - headLeftW, headH},
                   said, pal.light);
    } else if (line.key && target.w > 0) {
#ifdef __APPLE__
      const std::string keyLabel = std::string(line.key) == "CTRL+S" ? "CMD+S" : line.key;
#else
      const std::string keyLabel = line.key;
#endif
      const int chipW = measuredTextWidth(titleFont, keyLabel) + uiScaled(20);
      const SDL_Rect chip {card.x + cardW - pad - chipW, y, chipW, headH};
      Primitives::fillRect(controlRenderer_, chip, SDL_Color {255, 220, 0, 255});
      drawCenteredText(controlRenderer_, titleFont, keyLabel.c_str(), SDL_Color {15, 56, 15, 255}, chip);
    }
    y += headH + uiScaled(8);

    const bool pixelSpeaking = profJoke ? false
                             : roast ? roastFromPixel : ((animationNow_ / 4000) % 2) == 0;
    // Said aloud once a line: when a teacher's turn comes round with a line
    // not yet said -- a new step, a praise, a roast, the joke -- and silent
    // after that however long the step is left open.
    {
      const std::string& spoken = pixelSpeaking ? pixelSays : videoSays;
      std::string& said = pixelSpeaking ? tutorial_.pixelBabbled : tutorial_.videoBabbled;
      if (said != spoken) {
        said = spoken;
        tutorialBabble(pixelSpeaking, spoken);
      }
    }
    tutorial_.pixelPortraitRect = SDL_Rect {card.x + pad, y, portrait, portrait};
    drawTutorialPortrait(tutorial_.pixelPortraitRect, true, pixelSpeaking);
    if (rakia && !rakiaDry && rakiaT < 8.0) {
      // The glass, raised beside the doctor: clear, with the good stuff in it.
      const int g = std::max(2, portrait / 16);
      const SDL_Rect glass {card.x + pad + portrait - g * 3, y + portrait - g * 7, g * 4, g * 6};
      Primitives::fillRect(controlRenderer_, glass, SDL_Color {230, 240, 240, 255});
      Primitives::fillRect(controlRenderer_, SDL_Rect {glass.x + g, glass.y + g * 2, g * 2, g * 3},
                           SDL_Color {250, 225, 150, 255});
    }
    // A right-to-left paragraph is read from the right, so each wrapped line
    // starts at the right edge. Left where the layout puts it, the short end
    // of an Arabic line sat at the left and read as the start of the next.
    const bool rtlCard = deckboy::core::i18n::activeIsRtl();
    const int lineInset = textW - safeTextRect(SDL_Rect {0, 0, textW, lineH}).w;
    auto drawCardLine = [&](const std::string& text, int lineY, SDL_Color ink) {
      int shift = 0;
      if (rtlCard) shift = std::max(0, textW - lineInset - measuredTextWidth(fontBase_, text));
      drawTextSafe(controlRenderer_, fontBase_, SDL_Rect {card.x + textX + shift, lineY, textW - shift, lineH},
                   text, ink);
    };
    for (std::size_t i = 0; i < pixelLines.size(); ++i) {
      drawCardLine(pixelLines[i], y + static_cast<int>(i) * lineH, pal.fg);
    }
    y += pixelH + blockGap;
    tutorial_.videoPortraitRect = SDL_Rect {card.x + pad, y, portrait, portrait};
    drawTutorialPortrait(tutorial_.videoPortraitRect, false, !pixelSpeaking);
    if (rakia && !rakiaDry && rakiaT >= 4.0) {
      // The Professor goes rosy.
      const SDL_Rect& v = tutorial_.videoPortraitRect;
      const int c = std::max(1, std::min(v.w / 16, v.h / 20));
      const int ox = v.x + (v.w - c * 16) / 2;
      const int oy = v.y + (v.h - c * 20) / 2;
      const SDL_Color rosy {255, 120, 140, 255};
      Primitives::fillRect(controlRenderer_, SDL_Rect {ox + c * 3, oy + c * 9, c * 2, c}, rosy);
      Primitives::fillRect(controlRenderer_, SDL_Rect {ox + c * 11, oy + c * 9, c * 2, c}, rosy);
    }
    for (std::size_t i = 0; i < videoLines.size(); ++i) {
      drawCardLine(videoLines[i], y + static_cast<int>(i) * lineH, pal.fg);
    }
    y += videoH;
    if (!guestLines.empty()) {
      y += blockGap;
      // The guest talks for a moment when their line arrives.
      const std::string guestSaid = line.guest;
      if (guestSaid != guestLineSeen_) {
        guestLineSeen_ = guestSaid;
        tutorialGuestBabble(line.guestName, lessonText(line.guest));
      }
      if (guestHasFace) {
        const Uint64 nowMs = SDL_GetTicks();
        // Caroline singing over the music video: her mouth follows the song.
        const int singing = std::strcmp(line.guestName, "CAROLINE POLKADOT") == 0 ? carolineSingingMouth() : -1;
        if (singing >= 0) {
          songMouthDrawn_ = singing;
          songMouthDrawnAt_ = nowMs;
        }
        drawGuestPortrait(SDL_Rect {card.x + pad, y, portrait, portrait}, line.guestName,
                          singing >= 0 || (nowMs >= guestTalkFromMs_ && nowMs < guestTalkUntilMs_), singing);
      }
      for (std::size_t i = 0; i < guestLines.size(); ++i) {
        drawCardLine(guestLines[i], y + static_cast<int>(i) * lineH, pal.fgSoft);
      }
      y += std::max(guestHasFace ? portrait : 0, static_cast<int>(guestLines.size()) * lineH);
    }
    y += uiScaled(12);

    // Progress: done, here, to come.
    const int dot = uiScaled(12);
    tutorial_.dotRects.assign(static_cast<std::size_t>(stepCount), SDL_Rect {});
    for (int i = 0; i < stepCount; ++i) {
      const SDL_Rect d {card.x + pad + i * (dot + uiScaled(5)), y + (buttonH - dot) / 2, dot, dot};
      // Each dot is its step: click one to go back or on to it (James,
      // 2026-11-16: "the ability to go back and forward a step"). The click
      // area is the dot's whole column, not only the small square.
      tutorial_.dotRects[static_cast<std::size_t>(i)] = SDL_Rect {d.x - uiScaled(2), y, dot + uiScaled(5), buttonH};
      if (i < tutorial_.step) {
        Primitives::fillRect(controlRenderer_, d, pal.light);
      } else if (i == tutorial_.step) {
        Primitives::fillRect(controlRenderer_, d, SDL_Color {255, 220, 0, 255});
      } else {
        Primitives::drawFramedPanel(controlRenderer_, d, pal.shellInner, pal.mid, pal.mid);
      }
    }

    // Buttons, right-aligned. The first and last steps have their own pair.
    const bool first = tutorial_.step == 0;
    const bool last = tutorial_.step == stepCount - 1;
    // A lesson step with nothing to do but read moves on with NEXT: SHOW ME
    // would promise a demonstration that never comes.
    const LessonStep* readOnly = tutorial_.lesson > 0 ? currentLessonStep() : nullptr;
    const bool justRead = readOnly && !readOnly->done && !readOnly->showMe;
    const char* primary = first ? "START" : (last ? (tutorial_.lesson > 0 ? "LESSON LIST" : "OPEN EXAMPLE SHOWS")
                                                  : (justRead ? "NEXT" : "SHOW ME"));
    const char* exitLabel = last ? "CLOSE" : "EXIT (Esc)";
    auto buttonW = [&](const char* label) {
      return std::max(uiScaled(96), measuredTextWidth(fontBase_, label) + uiScaled(28));
    };
    int bx = card.x + cardW - pad;
    const int exitW = buttonW(exitLabel);
    bx -= exitW;
    tutorial_.exitRect = SDL_Rect {bx, y, exitW, buttonH};
    tutorial_.skipRect = SDL_Rect {};
    if (!first && !last) {
      const int skipW = buttonW("SKIP");
      bx -= uiScaled(10) + skipW;
      tutorial_.skipRect = SDL_Rect {bx, y, skipW, buttonH};
    }
    const int primaryW = buttonW(primary);
    bx -= uiScaled(10) + primaryW;
    tutorial_.showMeRect = SDL_Rect {bx, y, primaryW, buttonH};

    Primitives::drawFramedPanel(controlRenderer_, tutorial_.showMeRect, pal.light, pal.deep, pal.mid);
    drawCenteredText(controlRenderer_, fontBase_, primary, pal.deep, tutorial_.showMeRect);
    if (tutorial_.skipRect.w > 0) {
      Primitives::drawFramedPanel(controlRenderer_, tutorial_.skipRect, pal.dark, pal.deep, pal.mid);
      drawCenteredText(controlRenderer_, fontBase_, "SKIP", pal.light, tutorial_.skipRect);
    }
    Primitives::drawFramedPanel(controlRenderer_, tutorial_.exitRect, pal.dark, pal.deep, pal.mid);
    drawCenteredText(controlRenderer_, fontBase_, exitLabel, pal.light, tutorial_.exitRect);
    // How the characters speak, on every card (the first card's line points
    // at it): quiet text after the progress dots, not a button (James,
    // 2026-11-16: "keep it more discreet"). It was a button drawn OVER the
    // dots, and a short label (CHIP, OFF) left the last dot sticking out of
    // its right edge. The same choice is in MENU > Settings, "Lesson voices".
    // RESTART follows it, in the same quiet style: the lesson from its first
    // card, with a fresh practice show (restartLesson). A lesson with many
    // steps (Draw: 12 dots) leaves no room for both side by side; then they
    // share the row's height, VOICE above and RESTART below. RESTART used to
    // be left out there (James, 2026-11-16).
    {
      const std::string voice = deckboy::core::i18n::format("VOICE: {1}", {deckboy::core::i18n::translate(lessonVoiceName())});
      const std::string restart = deckboy::core::i18n::translate("RESTART");
      const bool offerRestart = tutorial_.lesson > 0 && tutorial_.step > 0;
      const int dotsEnd = card.x + pad + stepCount * (dot + uiScaled(5));
      const int vx = dotsEnd + uiScaled(12);
      const int room = bx - vx - uiScaled(10);
      const int fontH = TTF_GetFontHeight(fontSmall_);
      const int voiceW = measuredTextWidth(fontSmall_, voice.c_str()) + uiScaled(8);
      const int restartW = measuredTextWidth(fontSmall_, restart.c_str()) + uiScaled(8);
      const bool beside = offerRestart && voiceW + uiScaled(16) + restartW <= room;
      // Two lines of the small font, centred on the button row. A tall font
      // (Linux's, 2026-11-18 CI) needs more than the row's 40: the stack may
      // stand into the gap the card keeps above the row and the pad below it.
      const bool stacked = offerRestart && !beside && std::max(voiceW, restartW) <= room &&
                           fontH * 2 <= buttonH + uiScaled(20);
      const auto drawLink = [&](const SDL_Rect& r, const std::string& text) {
        drawCenteredTextSafe(controlRenderer_, fontSmall_, r, text, pal.fgSoft, /*localise=*/false);
        // Under the words only: the hint that they can be clicked.
        const int lineW = std::min(measuredTextWidth(fontSmall_, text.c_str()), r.w);
        Primitives::fillRect(controlRenderer_,
                             SDL_Rect {r.x + (r.w - lineW) / 2, r.y + r.h / 2 + fontH / 2, lineW, 1}, pal.mid);
      };
      tutorial_.voiceRect = SDL_Rect {};
      tutorial_.restartRect = SDL_Rect {};
      if (stacked) {
        const int linkH = std::max(buttonH / 2, fontH);
        const int top = y + (buttonH - linkH * 2) / 2;
        const int w = std::max(voiceW, restartW);
        tutorial_.voiceRect = SDL_Rect {vx, top, w, linkH};
        tutorial_.restartRect = SDL_Rect {vx, top + linkH, w, linkH};
      } else {
        const int vw = std::min(voiceW, room);
        if (vw > uiScaled(40)) tutorial_.voiceRect = SDL_Rect {vx, y, vw, buttonH};
        if (beside) tutorial_.restartRect = SDL_Rect {vx + vw + uiScaled(16), y, restartW, buttonH};
      }
      if (tutorial_.voiceRect.w > 0) drawLink(tutorial_.voiceRect, voice);
      if (tutorial_.restartRect.w > 0) drawLink(tutorial_.restartRect, restart);
    }
    // Act three: Rat Dad walks along the top of the card, right to left, and
    // leaves with the glass.
    if (rakia && !rakiaDry && rakiaT >= 8.0 && rakiaT < 12.0) {
      const int cell = std::max(2, uiScaled(3));
      const int ratW = kRatDadW * cell;
      const int ratH = kRatDadH * cell;
      const double walk = std::clamp((rakiaT - 8.0) / 3.6, 0.0, 1.0);
      const int rx = card.x + card.w - static_cast<int>(walk * (card.w + ratW));
      const int ry = card.y - ratH + static_cast<int>((animationNow_ / 140) % 2) * cell;
      const Uint64 now = SDL_GetTicks();
      drawRatDadSprite(controlRenderer_, rx, ry, cell, ((now / 120) % 2) == 0, false);
      const SDL_Rect glass {rx + cell * 5, ry - cell * 4, cell * 3, cell * 4};
      Primitives::fillRect(controlRenderer_, glass, SDL_Color {230, 240, 240, 255});
      Primitives::fillRect(controlRenderer_, SDL_Rect {glass.x + cell / 2, glass.y + cell, cell * 2, cell * 2},
                           SDL_Color {250, 225, 150, 255});
    }
  }

  // ── The napkin's answer (noteRakiaGlass, app_lessons.ipp) ───────────────
  // The About page listens for it, as it does for the other codes. The
  // source holds only a STRETCHED hash of the answer (sha256Stretched, so a
  // guess costs real time), and the panels' key is derived from the answer,
  // so neither the answer nor the panels can be read from the repo or the
  // install (James, 2026-11-15: "hopefully even datamining cant find"). A
  // sealed file is "DBSEAL1\0", an 8-byte nonce, then the JPEG XORed with
  // sha256Keystream (core/sha256.hpp).

  // A letter of the keyboard's own layout, in Latin letters: a-z as they
  // are, Cyrillic and Greek written out (Bulgarian spelling first, so
  // shcha is "sht"). Empty for anything that is not a letter.
  static std::string sealedLatinFor(SDL_Keycode typed) {
    if (typed >= 'a' && typed <= 'z') return std::string(1, static_cast<char>(typed));
    if (typed >= 'A' && typed <= 'Z') return std::string(1, static_cast<char>(typed - 'A' + 'a'));
    struct Pair {
      Uint32 cp;
      const char* latin;
    };
    static const Pair kTable[] = {
      // Cyrillic: Bulgarian, then the Russian, Ukrainian, Serbian and Macedonian letters.
      {0x0430, "a"}, {0x0431, "b"}, {0x0432, "v"}, {0x0433, "g"}, {0x0434, "d"}, {0x0435, "e"},
      {0x0436, "zh"}, {0x0437, "z"}, {0x0438, "i"}, {0x0439, "y"}, {0x043A, "k"}, {0x043B, "l"},
      {0x043C, "m"}, {0x043D, "n"}, {0x043E, "o"}, {0x043F, "p"}, {0x0440, "r"}, {0x0441, "s"},
      {0x0442, "t"}, {0x0443, "u"}, {0x0444, "f"}, {0x0445, "h"}, {0x0446, "ts"}, {0x0447, "ch"},
      {0x0448, "sh"}, {0x0449, "sht"}, {0x044A, "a"}, {0x044B, "y"}, {0x044C, "y"}, {0x044D, "e"},
      {0x044E, "yu"}, {0x044F, "ya"}, {0x0450, "e"}, {0x0451, "e"}, {0x0452, "dj"}, {0x0453, "gj"},
      {0x0454, "e"}, {0x0455, "dz"}, {0x0456, "i"}, {0x0457, "i"}, {0x0458, "j"}, {0x0459, "lj"},
      {0x045A, "nj"}, {0x045B, "c"}, {0x045C, "kj"}, {0x045D, "i"}, {0x045E, "u"}, {0x045F, "dz"},
      {0x0491, "g"},
      // Greek, with the accented vowels.
      {0x03B1, "a"}, {0x03B2, "v"}, {0x03B3, "g"}, {0x03B4, "d"}, {0x03B5, "e"}, {0x03B6, "z"},
      {0x03B7, "i"}, {0x03B8, "th"}, {0x03B9, "i"}, {0x03BA, "k"}, {0x03BB, "l"}, {0x03BC, "m"},
      {0x03BD, "n"}, {0x03BE, "x"}, {0x03BF, "o"}, {0x03C0, "p"}, {0x03C1, "r"}, {0x03C2, "s"},
      {0x03C3, "s"}, {0x03C4, "t"}, {0x03C5, "y"}, {0x03C6, "f"}, {0x03C7, "ch"}, {0x03C8, "ps"},
      {0x03C9, "o"}, {0x03AC, "a"}, {0x03AD, "e"}, {0x03AE, "i"}, {0x03AF, "i"}, {0x03CC, "o"},
      {0x03CD, "y"}, {0x03CE, "o"},
    };
    Uint32 cp = static_cast<Uint32>(typed);
    if (cp >= 0x0410 && cp <= 0x042F) cp += 0x20;   // Cyrillic capitals
    if (cp >= 0x0400 && cp <= 0x040F) cp += 0x50;   // and the ones before them
    if (cp >= 0x0391 && cp <= 0x03A9) cp += 0x20;   // Greek capitals
    for (const Pair& pair : kTable) {
      if (pair.cp == cp) return pair.latin;
    }
    return {};
  }

  bool noteSealedKey(SDL_Keycode key) {
    const Uint64 now = SDL_GetTicks();
    if (now - sealedTypedAtMs_ > 2000) { sealedTyped_.clear(); crossTyped_.clear(); }
    sealedTypedAtMs_ = now;
    // THE LETTER THE KEYBOARD'S OWN LAYOUT TYPES (James, 2026-11-15: "make
    // sure typing the answer works in any language, especially bulgarian").
    // SDL's key events give a Cyrillic or Greek layout's letters as the US
    // letters in the same place, so shortcuts work -- which made the answer
    // typed in Bulgarian on the standard layout arrive as punctuation and
    // other letters. The scancode put back through the layout, without that
    // option, gives the letter on the key; written in Latin letters, the word
    // matches whichever alphabet it was typed in. A key event with no
    // scancode (a test's KEY) carries its letter in the keycode.
    SDL_Keycode typed = key;
    if (lastKeyScancode_ != SDL_SCANCODE_UNKNOWN) {
      const SDL_Keycode own = SDL_GetKeyFromScancode(lastKeyScancode_, SDL_KMOD_NONE, false);
      if (own != SDLK_UNKNOWN) typed = own;
    }
    const std::string latin = sealedLatinFor(typed);
    // Surf's words (core/surf.hpp), typed here like the other codes. Their
    // own buffer, because they are two words: a space does not clear it.
    if (typed != SDLK_SPACE) {
      if (latin.empty()) {
        crossTyped_.clear();
      } else {
        crossTyped_ += latin;
        if (crossTyped_.size() > 24) crossTyped_.erase(0, crossTyped_.size() - 24);
        for (std::size_t n = 3; n <= crossTyped_.size(); ++n) {
          if (deckboy::surf::isCrossingWord(crossTyped_.substr(crossTyped_.size() - n))) {
            crossTyped_.clear();
            sealedTyped_.clear();
            deckboy::surf::pushDrop({std::string(), "#x", -1.0f}, surfNowSeconds());
            deckboy::extras::tide::open();
            triggerToast(deckboy::extras::tide::notice());
            ratDadCrossed(true);
            return false;
          }
        }
      }
    }
    if (latin.empty()) {
      sealedTyped_.clear();
      return false;
    }
    sealedTyped_ += latin;
    if (sealedTyped_.size() > 16) sealedTyped_.erase(0, sealedTyped_.size() - 16);
    sealedCheckDueMs_ = now + 350;   // checked once the typing pauses (serviceSealedCheck)
    return false;
  }

  // The check is slow on purpose, so it runs on a worker once the typing
  // pauses, over every ending from 4 to 16 letters -- so the source does not
  // give away the answer's length either. About a second of one core.
  static constexpr int kSealedRounds = 200000;
  // Seal T's keys on the About page: arrows, Enter and letters, as letters.
  std::string sealTTyped_;
  void noteSealTKey(SDL_Keycode key) {
    char c = 0;
    switch (key) {
      case SDLK_UP: c = 'u'; break;
      case SDLK_DOWN: c = 'd'; break;
      case SDLK_LEFT: c = 'l'; break;
      case SDLK_RIGHT: c = 'r'; break;
      case SDLK_RETURN: case SDLK_KP_ENTER: c = 'e'; break;
      default:
        if (key >= SDLK_A && key <= SDLK_Z) c = static_cast<char>('a' + (key - SDLK_A));
        break;
    }
    if (!c) {
      sealTTyped_.clear();
      return;
    }
    sealTTyped_ += c;
    if (sealTTyped_.size() > deckboy::core::seal::kTLength) sealTTyped_.erase(0, 1);
    sealedCheckDueMs_ = SDL_GetTicks() + 350;   // checked once the typing pauses
  }

  struct SealedFind {
    std::string answer;
    deckboy::core::Sha256::Digest key {};
    bool openedB = false;                    // seal B (core/seal.hpp)
    bool openedT = false;                    // seal T
    deckboy::core::Sha256::Digest keyT {};
    deckboy::core::Sha256::Digest keyB {};
    bool openedM = false;                    // seal M
    deckboy::core::Sha256::Digest keyM {};
  };
  std::future<SealedFind> sealedCheck_;
  Uint64 sealedCheckDueMs_ = 0;

  // A key the desk already holds (desk settings) opens its seal once.
  std::string sealBOpenedFor_, sealTOpenedFor_, sealMOpenedFor_;
  static void openHeldSeal(const char* id, const std::string& hex, std::string& openedFor) {
    if (hex.size() != 64 || openedFor == hex) return;
    openedFor = hex;
    std::array<std::uint8_t, 32> key {};
    for (std::size_t i = 0; i < key.size(); ++i) {
      key[i] = static_cast<std::uint8_t>(std::stoi(hex.substr(i * 2, 2), nullptr, 16));
    }
    deckboy::extras::openSeal(id, key);
  }
  void serviceHeldSeals() {
    openHeldSeal("b", project_.sealB, sealBOpenedFor_);
    openHeldSeal("t", project_.sealT, sealTOpenedFor_);
    openHeldSeal("m", project_.sealM, sealMOpenedFor_);
  }

  void serviceSealedCheck() {
    serviceHeldSeals();
    serviceNook();
    if (sealedCheck_.valid() && sealedCheck_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
      const SealedFind found = sealedCheck_.get();
      if (!found.answer.empty()) {
        sealedTyped_.clear();
        unsealPanels(found.key);
      }
      if (found.openedT) {
        sealTTyped_.clear();
        project_.sealT = deckboy::core::Sha256::hex(found.keyT);
        deckboy::extras::openSeal("t", found.keyT);
        openVatSource();
        karasokaSecret(6);
      }
      if (found.openedB) {
        sealedTyped_.clear();
        project_.sealB = deckboy::core::Sha256::hex(found.keyB);
        deckboy::extras::openSeal("b", found.keyB);
        openPlinthSource();
        karasokaSecret(5);
      }
      if (found.openedM) {
        sealedTyped_.clear();
        project_.sealM = deckboy::core::Sha256::hex(found.keyM);
        sealMOpenedFor_ = project_.sealM;
        deckboy::extras::openSeal("m", found.keyM);
        markProjectDirty();
        openNookCard();
        karasokaSecret(7);
      }
    }
    if (sealedCheckDueMs_ == 0 || SDL_GetTicks() < sealedCheckDueMs_ || sealedCheck_.valid()) return;
    sealedCheckDueMs_ = 0;
    if (sealedTyped_.size() < 4 && sealTTyped_.size() < deckboy::core::seal::kTLength) return;
    const std::string typed = sealedTyped_;
    const std::string typedT = sealTTyped_;
    using deckboy::core::seal::kBLength;
    sealedCheck_ = std::async(std::launch::async, [typed, typedT]() {
      using deckboy::core::Sha256;
      using deckboy::core::sha256Stretched;
      static const char* kCheck = "aea64648603fc8dd83b5ed7430d9f7b49bee59a0166f7bfee5486275a4a4a121";
      SealedFind found;
      for (std::size_t n = 4; n <= typed.size(); ++n) {
        const std::string tail = typed.substr(typed.size() - n);
        if (Sha256::hex(sha256Stretched("deckboy:sealed-check:v2:" + tail, kSealedRounds)) == kCheck) {
          found.answer = tail;
          found.key = sha256Stretched("deckboy:sealed-key:v2:" + tail, kSealedRounds);
          break;
        }
      }
      if (deckboy::core::seal::opensT(typedT)) {
        found.openedT = true;
        found.keyT = deckboy::core::seal::keyT(typedT);
      }
      if (typed.size() >= kBLength) {
        const std::string tail = typed.substr(typed.size() - kBLength);
        if (deckboy::core::seal::opensB(tail)) {
          found.openedB = true;
          found.keyB = deckboy::core::seal::keyB(tail);
        }
      }
      using deckboy::core::seal::kMLength;
      if (typed.size() >= kMLength) {
        const std::string tail = typed.substr(typed.size() - kMLength);
        if (deckboy::core::seal::opensM(tail)) {
          found.openedM = true;
          found.keyM = deckboy::core::seal::keyM(tail);
        }
      }
      return found;
    });
  }

  // Open the sealed panels into stateDir()/sealed, where refreshSplashAsset
  // adds them to the splash pool, and show one now on its own.
  void unsealPanels(const deckboy::core::Sha256::Digest& key) {
    const fs::path from = uiPackRoot_ / "splash" / "sealed";
    const fs::path to = Paths::stateDir() / "sealed";
    std::error_code ec;
    fs::create_directories(to, ec);
    std::vector<fs::path> opened;
    for (const auto& entry : fs::directory_iterator(from, ec)) {
      if (!entry.is_regular_file() || toLower(entry.path().extension().string()) != ".bin") continue;
      std::ifstream in(entry.path(), std::ios::binary);
      std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      static const char kMagic[8] = {'D', 'B', 'S', 'E', 'A', 'L', '1', '\0'};
      constexpr std::size_t kHead = 16;   // magic + nonce
      if (bytes.size() < kHead + 4 || std::memcmp(bytes.data(), kMagic, sizeof(kMagic)) != 0) continue;
      deckboy::core::sha256Keystream(key, bytes.data() + 8, 8, bytes.data() + kHead, bytes.size() - kHead);
      if (bytes[kHead] != 0xFF || bytes[kHead + 1] != 0xD8) continue;   // not a JPEG: a damaged file
      const fs::path out = to / (entry.path().stem().string() + ".jpg");
      std::ofstream file(out, std::ios::binary | std::ios::trunc);
      file.write(reinterpret_cast<const char*>(bytes.data() + kHead), static_cast<std::streamsize>(bytes.size() - kHead));
      if (file.good()) opened.push_back(out);
    }
    if (opened.empty()) {
      triggerToast(deckboy::core::i18n::format("could not write to {1}", {to.string()}), ToastKind::Warning,
                   kToastReadableMs);
      return;
    }
    karasokaSecret(4);
    std::sort(opened.begin(), opened.end());
    const fs::path& show = opened[static_cast<std::size_t>(sealedShown_++) % opened.size()];
    if (uiSplashArt_.path != show) {
      releaseUiImage(uiSplashArt_);
      uiSplashArt_.path = show;
    }
    ensureUiImageLoaded(uiSplashArt_);
    splashTintStrength_ = 0.0f;
    splashArtOnly_ = true;
    splashStartedAt_ = 0;   // no boot timer: it stays until a click or a key
    settingsOpen_ = false;
    showSplashOverlay_ = true;
  }

  // ── SEAL M: a card on the About page (extras/nook) ──────────────────────
  // Opened by its code (serviceSealedCheck); everything it says and plays
  // comes from the extra, closed until then. Its sound goes to the computer's
  // own speakers on a stream of its own, like the interface sounds -- never an
  // output, a recording or a stream.
  struct NookTake {
    std::atomic<bool> done {false};
    bool ok = false;
    std::vector<std::int16_t> pcm;   // stereo at kAudioRate
  };
  struct NookCard {
    bool open = false;
    int show = -1;        // the item whose pages are shown; -1: the list
    int page = 0;
    int playing = -1;     // the item sounding; -1: none
    int loading = -1;     // the item being decoded
    SDL_Texture* pageTexture = nullptr;
    int pageW = 0, pageH = 0, textureItem = -1, texturePage = -1;
    std::vector<std::pair<SDL_Rect, int>> hits;   // where each control is drawn: rect, code
  } nook_;
  std::shared_ptr<NookTake> nookTake_;
  SDL_AudioStream* nookStream_ = nullptr;
  static constexpr int kNookClose = 1000, kNookBack = 1001, kNookPrev = 1002, kNookNext = 1003;

  void openNookCard() {
    if (!deckboy::extras::nook::isOpen()) return;
    settingsOpen_ = true;
    settingsTab_ = 4;
    nook_.open = true;
    nook_.show = -1;
  }
  void stopNook() {
    if (nookStream_) SDL_ClearAudioStream(nookStream_);
    nook_.playing = -1;
    nook_.loading = -1;
    nookTake_.reset();
  }
  void closeNookCard() {
    stopNook();
    nook_.open = false;
    nook_.show = -1;
    if (nook_.pageTexture) SDL_DestroyTexture(nook_.pageTexture);
    nook_.pageTexture = nullptr;
    nook_.textureItem = nook_.texturePage = -1;
  }

  // Each frame: a decoded item starts; one that has run out stops; leaving
  // the About page or Settings closes the card.
  void serviceNook() {
    if (nook_.open && (!settingsOpen_ || settingsTab_ != 4)) closeNookCard();
    if (nook_.loading >= 0 && nookTake_ && nookTake_->done.load()) {
      const int item = nook_.loading;
      nook_.loading = -1;
      std::shared_ptr<NookTake> take = std::move(nookTake_);
      if (!take->ok || take->pcm.empty()) {
        triggerToast(deckboy::core::i18n::format(deckboy::extras::nook::text(deckboy::extras::nook::Text::NotSaved),
                                                 {deckboy::extras::nook::name(item)}),
                     ToastKind::Warning, kToastReadableMs);
      } else {
        if (!nookStream_ && ensureUiAudioDevice()) {
          SDL_AudioSpec spec {};
          spec.freq = kAudioRate;
          spec.format = kAudioFormat;
          spec.channels = kAudioChannels;
          nookStream_ = SDL_OpenAudioDeviceStream(systemDefaultPlaybackTarget(), &spec, nullptr, nullptr);
          if (!nookStream_) nookStream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        }
        if (nookStream_) {
          SDL_ClearAudioStream(nookStream_);
          SDL_PutAudioStreamData(nookStream_, take->pcm.data(), static_cast<int>(take->pcm.size() * sizeof(std::int16_t)));
          SDL_FlushAudioStream(nookStream_);
          deckboySetAudioPaused(nookStream_, false);
          nook_.playing = item;
        }
      }
    }
    if (nook_.playing >= 0 && nookStream_ && SDL_GetAudioStreamQueued(nookStream_) <= 0) nook_.playing = -1;
  }

  void playNook(int item) {
    namespace nook = deckboy::extras::nook;
    const bool again = nook_.playing == item || nook_.loading == item;
    stopNook();
    if (again) return;   // the button read STOP
    auto take = std::make_shared<NookTake>();
    nookTake_ = take;
    nook_.loading = item;
    if (nook::chip(item)) {
      // The desk's own chip, made here (core/dmg_chip.hpp), at the level the
      // boot plays it -- and on this stream, so it sounds with the interface
      // sounds off too.
      take->pcm = deckboy::dmg::render(deckboy::dmg::startupJingle(), 0.11f, kAudioRate);
      take->ok = true;
      take->done.store(true);
      return;
    }
    const fs::path scratch = Paths::stateDir() / "cache";
    std::thread([take, item, scratch] {
      std::vector<std::uint8_t> bytes;
      if (deckboy::extras::nook::sound(item, bytes)) {
#if DECKBOY_INPROC_DECODE
        take->ok = deckboy::libav::decodeAudioS16Stereo(bytes.data(), bytes.size(), kAudioRate, take->pcm);
#endif
        if (!take->ok) {
          // A build without libav: the ffmpeg program, through two files in
          // the desk's own cache that are removed straight after.
          std::error_code ec;
          fs::create_directories(scratch, ec);
          const std::string in = (scratch / "n.tmp").string(), out = (scratch / "n.pcm").string();
          { std::ofstream f(in, std::ios::binary); f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())); }
          const ProcessCapture run = runCaptured({"ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-i", in,
                                                  "-f", "s16le", "-ac", "2", "-ar", std::to_string(kAudioRate), out}, 60000);
          if (run.ok()) {
            std::ifstream f(out, std::ios::binary | std::ios::ate);
            const std::streamoff length = f ? static_cast<std::streamoff>(f.tellg()) : 0;
            if (length >= 4) {
              take->pcm.resize(static_cast<std::size_t>(length / 2));
              f.seekg(0);
              take->ok = static_cast<bool>(f.read(reinterpret_cast<char*>(take->pcm.data()), static_cast<std::streamsize>(take->pcm.size() * 2)));
            }
          }
          std::remove(in.c_str());
          std::remove(out.c_str());
        }
      }
      take->done.store(true);
    }).detach();
  }

  void saveNookDocument(int item) {
    static const std::vector<SDL_DialogFileFilter> kPdf = {{"PDF", "pdf"}};
    showSaveFileDialog(kPdf, [this, item](std::vector<std::string> picked) {
      if (picked.empty() || picked.front().empty()) return;
      finishNookSave(item, picked.front());
    });
  }
  void finishNookSave(int item, std::string path) {
    namespace nook = deckboy::extras::nook;
    if (toLower(fs::path(path).extension().string()) != ".pdf") path += ".pdf";
    std::vector<std::uint8_t> bytes;
    bool ok = nook::document(item, bytes);
    if (ok) {
      std::ofstream f(path, std::ios::binary | std::ios::trunc);
      f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
      ok = f.good();
    }
    triggerToast(deckboy::core::i18n::format(nook::text(ok ? nook::Text::Saved : nook::Text::NotSaved), {path}),
                 ok ? ToastKind::Help : ToastKind::Warning, kToastReadableMs);
  }

  void showNookPage(int item, int page) {
    namespace nook = deckboy::extras::nook;
    const int count = nook::pages(item);
    if (count <= 0) return;
    nook_.show = item;
    nook_.page = std::clamp(page, 0, count - 1);
  }

  // The page's picture, made when it is first drawn.
  bool ensureNookPageTexture() {
    if (nook_.pageTexture && nook_.textureItem == nook_.show && nook_.texturePage == nook_.page) return true;
    if (nook_.pageTexture) SDL_DestroyTexture(nook_.pageTexture);
    nook_.pageTexture = nullptr;
    nook_.textureItem = nook_.show;
    nook_.texturePage = nook_.page;
    std::vector<std::uint8_t> png;
    if (!deckboy::extras::nook::page(nook_.show, nook_.page, png)) return false;
    SDL_Surface* surface = SDL_LoadSurface_IO(SDL_IOFromConstMem(png.data(), png.size()), true);
    if (!surface) return false;
    nook_.pageTexture = SDL_CreateTextureFromSurface(controlRenderer_, surface);
    nook_.pageW = surface->w;
    nook_.pageH = surface->h;
    SDL_DestroySurface(surface);
    // Scaled down to fit, so smoothly: nearest would drop the staff lines.
    if (nook_.pageTexture) SDL_SetTextureScaleMode(nook_.pageTexture, SDL_SCALEMODE_LINEAR);
    return nook_.pageTexture != nullptr;
  }

  void drawNookButton(const SDL_Rect& r, const std::string& label, int code, bool on = false) {
    drawSettingsStateFill(r, on);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, r, label, settingsStateInk(on));
    nook_.hits.push_back({r, code});
  }

  void drawNookCard(const SDL_Rect& content) {
    namespace nook = deckboy::extras::nook;
    nook_.hits.clear();
    const int pad = uiScaled(12);
    SDL_Rect card {content.x + pad, content.y + pad, content.w - pad * 2, content.h - pad * 2};
    const int btnH = std::max(uiScaled(26), textLineHeight(fontSmall_) + uiScaled(10));
    const int gap = uiScaled(8);
    if (nook_.show >= 0) {
      const int count = nook::pages(nook_.show);
      drawSettingsCard(card, nook::name(nook_.show));
      const int top = card.y + settingsHeaderHeight(fontBase_) + gap;
      SDL_Rect bar {card.x + pad, card.y + card.h - pad - btnH, card.w - pad * 2, btnH};
      SDL_Rect area {card.x + pad, top, card.w - pad * 2, bar.y - gap - top};
      if (ensureNookPageTexture() && nook_.pageW > 0 && nook_.pageH > 0 && area.w > 0 && area.h > 0) {
        const double fit = std::min(static_cast<double>(area.w) / nook_.pageW, static_cast<double>(area.h) / nook_.pageH);
        const int w = static_cast<int>(nook_.pageW * fit), h = static_cast<int>(nook_.pageH * fit);
        SDL_FRect dst {static_cast<float>(area.x + (area.w - w) / 2), static_cast<float>(area.y + (area.h - h) / 2),
                       static_cast<float>(w), static_cast<float>(h)};
        SDL_RenderTexture(controlRenderer_, nook_.pageTexture, nullptr, &dst);
      }
      const int bw = uiScaled(90);
      drawNookButton(SDL_Rect {bar.x, bar.y, bw, bar.h}, nook::text(nook::Text::Back), kNookBack);
      SDL_Rect next {bar.x + bar.w - bw, bar.y, bw, bar.h};
      SDL_Rect prev {next.x - gap - bw, bar.y, bw, bar.h};
      if (nook_.page > 0) drawNookButton(prev, "<", kNookPrev);
      if (nook_.page + 1 < count) drawNookButton(next, ">", kNookNext);
      const std::string where = deckboy::core::i18n::format(nook::text(nook::Text::Page),
                                                             {std::to_string(nook_.page + 1), std::to_string(count)});
      drawCenteredTextSafe(controlRenderer_, fontSmall_,
                           SDL_Rect {bar.x + bw + gap, bar.y, prev.x - gap - (bar.x + bw + gap), bar.h}, where, pal.fgSoft);
      return;
    }
    drawSettingsCard(card, nook::text(nook::Text::Title));
    int y = card.y + settingsHeaderHeight(fontBase_) + gap * 2;
    const int rowH = btnH + gap;
    const int playW = uiScaled(80), showW = uiScaled(80), saveW = uiScaled(100);
    for (int i = 0; i < nook::count(); ++i) {
      SDL_Rect row {card.x + pad, y, card.w - pad * 2, btnH};
      const int secs = static_cast<int>(std::lround(nook::seconds(i)));
      char length[16];
      std::snprintf(length, sizeof(length), "%d:%02d", secs / 60, secs % 60);
      SDL_Rect save {row.x + row.w - saveW, row.y, saveW, row.h};
      SDL_Rect show {save.x - gap - showW, row.y, showW, row.h};
      SDL_Rect play {show.x - gap - playW, row.y, playW, row.h};
      drawTextSafe(controlRenderer_, fontBase_, SDL_Rect {row.x, row.y, play.x - gap - row.x - uiScaled(60), row.h},
                   nook::name(i), pal.fg);
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {play.x - gap - uiScaled(56), row.y, uiScaled(56), row.h},
                   length, pal.fgSoft);
      const bool sounding = nook_.playing == i || nook_.loading == i;
      drawNookButton(play, nook::text(sounding ? nook::Text::Stop : nook::Text::Play), i * 8 + 0, sounding);
      drawNookButton(show, nook::text(nook::Text::Show), i * 8 + 1);
      drawNookButton(save, nook::text(nook::Text::Save), i * 8 + 2);
      y += rowH;
    }
    drawNookButton(SDL_Rect {card.x + card.w - pad - uiScaled(100), card.y + card.h - pad - btnH, uiScaled(100), btnH},
                   nook::text(nook::Text::Close), kNookClose);
  }

  // True when the card took the click.
  bool handleNookClick(int mx, int my) {
    for (const auto& [rect, code] : nook_.hits) {
      if (!pointInRect(mx, my, rect)) continue;
      if (code == kNookClose) closeNookCard();
      else if (code == kNookBack) nook_.show = -1;
      else if (code == kNookPrev) showNookPage(nook_.show, nook_.page - 1);
      else if (code == kNookNext) showNookPage(nook_.show, nook_.page + 1);
      else if (code % 8 == 0) playNook(code / 8);
      else if (code % 8 == 1) showNookPage(code / 8, 0);
      else if (code % 8 == 2) saveNookDocument(code / 8);
      return true;
    }
    return true;   // the card covers the page: a click elsewhere on it does nothing
  }

  // True when the card took the key.
  bool handleNookKey(SDL_Keycode key) {
    if (key == SDLK_ESCAPE) {
      if (nook_.show >= 0) nook_.show = -1;
      else closeNookCard();
      return true;
    }
    if (nook_.show >= 0 && (key == SDLK_LEFT || key == SDLK_PAGEUP)) { showNookPage(nook_.show, nook_.page - 1); return true; }
    if (nook_.show >= 0 && (key == SDLK_RIGHT || key == SDLK_PAGEDOWN)) { showNookPage(nook_.show, nook_.page + 1); return true; }
    return false;
  }

  // ── Caroline sings (the Datamosh lesson's music video) ──────────────────
  // James, 2026-11-15: "if caroline polkadot sang over the video ... i mean
  // live WITH the video ... make sure she sings no matter what voice type is
  // selected". Her song (core/caroline_song.hpp) is made once per voice type
  // on a worker -- CHIP a pulse, WORDS the lyrics, SOUNDS her own syllables --
  // and played on a stream of its own on the UI device, so a spoken line never
  // cuts it. It follows the reel's own clock: it plays only while the reel is
  // live and playing, and is put back in step when it is more than 60 ms out
  // (a seek, a retake, a pause). OFF is silent, as for her lines.
  struct SongTake {
    std::atomic<bool> ready {false};
    std::vector<std::int16_t> pcm;   // stereo at kAudioRate, from the reel's start
    std::vector<float> mouth;        // how open her mouth is, one per 1/60 s
  };
  std::shared_ptr<SongTake> songTakes_[4];   // by project_.lessonVoice
  SDL_AudioStream* songStream_ = nullptr;
  long long songNext_ = -1;   // the next frame of the take to queue; -1 when not playing
  int songVoice_ = -1;
  double songDriftMs_ = 0.0;
  int songJumps_ = 0;   // put back in step by a jump, since the lesson opened (LESSONS SONG)
  long long songHeardFrame_ = -1;   // the frame of her song the speaker is playing now; -1 when silent
  int songMouthDrawn_ = -1;          // what the card last drew for her singing mouth (LESSONS SONG)
  Uint64 songMouthDrawnAt_ = 0;
  std::string songWhy_ = "not in the Datamosh lesson";

  void stopCarolineSong(const char* why) {
    if (songStream_ && songNext_ >= 0) SDL_ClearAudioStream(songStream_);
    songNext_ = -1;
    songHeardFrame_ = -1;
    songWhy_ = why;
  }

  // HER MOUTH MOVES WHILE SHE SINGS (James, 2026-11-16: it stayed shut through
  // the whole song). The take keeps the tract's mouth shapes, as a spoken line
  // does, read at the frame the speaker is playing. -1: she is not singing;
  // 0: shut; 1: open.
  int carolineSingingMouth() const {
    if (songHeardFrame_ < 0 || songVoice_ < 0) return -1;
    const std::shared_ptr<SongTake>& take = songTakes_[songVoice_];
    if (!take || !take->ready.load()) return -1;
    const long long frame = songHeardFrame_ * 60 / kAudioRate;
    if (frame < 0 || frame >= static_cast<long long>(take->mouth.size())) return -1;
    return take->mouth[static_cast<std::size_t>(frame)] > 0.35f ? 1 : 0;
  }

  // She always SINGS with the voice synth (James, 2026-11-16: "can we have her
  // singing always be the voice synth not the chip?"): CHIP sings the words,
  // as WORDS does; SOUNDS sings her syllables. OFF stays silent.
  static int carolineSungVoice(int voiceType) { return voiceType == 3 ? 3 : 1; }

  std::shared_ptr<SongTake> carolineTake(int voiceType) {
    const int sung = carolineSungVoice(voiceType);
    std::shared_ptr<SongTake>& slot = songTakes_[sung];
    if (!slot) {
      slot = std::make_shared<SongTake>();
      std::shared_ptr<SongTake> out = slot;
      std::thread([out, sung] {
        auto sung_ = deckboy::voice::sing(deckboy::song::ascendimonia(sung == 3),
                                          deckboy::voice::castVoice("CAROLINE POLKADOT"), kAudioRate);
        const std::vector<float>& mono = sung_.samples;
        out->mouth = std::move(sung_.mouth);
        out->pcm.resize(mono.size() * 2u);
        for (std::size_t i = 0; i < mono.size(); ++i) {
          // 0.8: a lead vocal over a loud master (the theme peaks at -1 dBFS,
          // -13.5 dB mean); her spoken lines' 0.5 left it ten dB under.
          const auto s = static_cast<std::int16_t>(std::lround(std::clamp(mono[i] * 0.8f, -1.0f, 1.0f) * 32767.0f));
          out->pcm[i * 2u] = out->pcm[i * 2u + 1u] = s;
        }
        out->ready.store(true);
      }).detach();
    }
    return slot;
  }

  void serviceCarolineSong() {
    const LessonDef* def = tutorial_.active && tutorial_.lesson > 0 ? lessonDef(tutorial_.lesson - 1) : nullptr;
    if (!def || std::string(def->id) != "datamosh") {
      songJumps_ = 0;
      return stopCarolineSong("not in the Datamosh lesson");
    }
    // Made as the lesson opens, so it is ready by the time the video plays.
    if (project_.lessonVoice != 2) carolineTake(project_.lessonVoice);
    const MediaEngine* engine = nullptr;
    for (int d = 0; d < static_cast<int>(project_.decks.size()) && !engine; ++d) {
      const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
      if (deck.activeIndex < 0 || deck.activeIndex >= static_cast<int>(deck.cues.size())) continue;
      const Cue& cue = deck.cues[static_cast<std::size_t>(deck.activeIndex)];
      if (cue.kind == CueKind::Video && cue.path.find("mosh_reel") != std::string::npos) engine = mediaEngineForDeck(d);
    }
    if (!engine) return stopCarolineSong("the music video is not live");
    if (engine->state() != TransportState::Playing) return stopCarolineSong("the music video is not playing");
    const int voiceType = project_.lessonVoice;
    if (voiceType == 2) return stopCarolineSong("lesson voices are OFF");
    if (!project_.uiSoundsEnabled) return stopCarolineSong("UI sounds are off");
    std::shared_ptr<SongTake> take = carolineTake(voiceType);
    if (!take->ready.load()) return stopCarolineSong("her song is still being made");
    if (!songStream_) {
      if (!ensureUiAudioDevice()) return stopCarolineSong("no sound device");
      SDL_AudioSpec spec {};
      spec.freq = kAudioRate;
      spec.format = kAudioFormat;
      spec.channels = kAudioChannels;
      songStream_ = SDL_OpenAudioDeviceStream(systemDefaultPlaybackTarget(), &spec, nullptr, nullptr);
      if (!songStream_) {
        songStream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
      }
      if (!songStream_) return stopCarolineSong("no sound device");
      deckboySetAudioPaused(songStream_, false);
    }
    if (carolineSungVoice(voiceType) != songVoice_) {
      stopCarolineSong("changing voice");
      songVoice_ = carolineSungVoice(voiceType);
    }
    const long long frames = static_cast<long long>(take->pcm.size() / 2u);
    const long long want = static_cast<long long>(engine->position() * kAudioRate);
    // Her song (33.5 s) ends before the video (36 s): once all of it is queued
    // and the video is past its end, there is nothing left to keep in step.
    const long long queued = SDL_GetAudioStreamQueued(songStream_) / 4;   // stereo 16-bit frames
    const long long playing = songNext_ - queued;
    songHeardFrame_ = songNext_ < 0 || playing >= frames ? -1 : std::max(0LL, playing);
    if (songNext_ >= frames && want >= frames) {
      songWhy_.clear();
      return;
    }
    songDriftMs_ = songNext_ < 0 ? 0.0 : (playing - want) * 1000.0 / kAudioRate;
    // IN STEP WITHOUT CUTS. A seek, a retake or a jump of the video (more than
    // 150 ms) puts her back at once. Anything smaller is taken up by playing
    // her up to 1% fast or slow, which no ear hears. In 0.99.428 every 60 ms
    // of drift threw her queued song away and jumped; the drift sits at 40-60
    // ms by itself (the sound card's own buffer is not in what is queued), so
    // she was cut up several times a second.
    if (songNext_ < 0 || std::fabs(songDriftMs_) > 150.0) {
      if (songNext_ >= 0) ++songJumps_;
      SDL_ClearAudioStream(songStream_);
      SDL_SetAudioStreamFrequencyRatio(songStream_, 1.0f);
      songNext_ = std::clamp<long long>(want, 0, frames);
      songDriftMs_ = 0.0;
    } else {
      const double behind = std::fabs(songDriftMs_) < 20.0 ? 0.0 : songDriftMs_ / 1000.0;
      SDL_SetAudioStreamFrequencyRatio(songStream_, static_cast<float>(1.0 - std::clamp(behind * 0.5, -0.01, 0.01)));
    }
    songWhy_.clear();
    long long have = SDL_GetAudioStreamQueued(songStream_) / 4;
    while (have < kAudioRate * 15 / 100 && songNext_ < frames) {
      const long long n = std::min<long long>(kAudioRate / 20, frames - songNext_);
      SDL_PutAudioStreamData(songStream_, take->pcm.data() + songNext_ * 2, static_cast<int>(n * 4));
      songNext_ += n;
      have += n;
    }
  }

  std::string carolineSongStatus() const {
    if (!songWhy_.empty()) return "song=off why=\"" + songWhy_ + "\"";
    char buf[256];
    const bool drawnNow = songMouthDrawn_ >= 0 && SDL_GetTicks() < songMouthDrawnAt_ + 500;
    const int mouth = carolineSingingMouth();
    std::snprintf(buf, sizeof(buf), "song=playing voice=%s at=%.2f drift_ms=%.1f jumps=%d mouth=%s drawn=%s",
                  lessonVoiceName(songVoice_), static_cast<double>(songNext_) / kAudioRate, songDriftMs_, songJumps_,
                  mouth < 0 ? "none" : mouth ? "open" : "shut",
                  !drawnNow ? "none" : songMouthDrawn_ ? "open" : "shut");
    return buf;
  }
