// ============================================================================
// app_lesson_scripts.ipp -- every lesson, step by step.
//
// The lesson list's lookups (lessonDefs, lessonDef, lessonLine...) and
// buildLessons(), which writes each lesson as data: its steps, what the
// pointer points at, what counts as done and what SHOW ME does.
//
// Part of class App -- included inside the class body by app_lessons.ipp, at
// the place this code used to stand. Do NOT compile it separately.
// ============================================================================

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

    // ── Prof. Video: The tracker (the found orchestra, Madame Hex) ────────
    // James, 2026-12-22, on the Deckboy Collage demo song: "this will be part
    // of the new lesson teaching the tracker?" So the song is the practice
    // show: play it, swap a clip, write a note, hear the difference. The
    // players are real musicians on film (data/demos/collage-*/CREDITS.txt;
    // the import puts CREDITS.txt beside the clips it unpacks).
    {
      LessonDef l;
      l.id = "tracker";
      l.videoTrack = true;
      l.title = "The tracker";
      l.about = "Prof. Video's own invention, the music tracker: play a song of clips, swap a player, write a note, hear the difference.";
      l.show = "The found orchestra, with Madame Hex";
      l.setup = [this] {
        musicOpenDemo(nullptr, "tracker-collage.poop");
        // The tune's first note names its instrument and the rest leave the
        // column empty, as trackers allow: the channel keeps the instrument
        // it last had. So one number swaps the whole line.
        auto& s = musicSong();
        if (!s.patterns.empty()) {
          bool first = true;
          for (auto& row : s.patterns[0].rows) {
            if (row.empty() || row[0].note < 0) continue;
            if (!first) row[0].inst = 0;
            first = false;
          }
        }
        project_.dashboardMode = 0;
        project_.trackerMusicMode = false;
        markProjectDirty();
      };
      auto musicRect = [this](int code, int value) {
        const int want = musicParam(code, value);
        for (const auto& b : dashButtons_) {
          if (b.action == QuickAction::TrackerMusic && b.rect.w > 0 && b.param == want) return b.rect;
        }
        return SDL_Rect {};
      };
      auto trackerTabRect = [this] {
        for (const auto& b : dashButtons_) {
          if (b.action == QuickAction::TrackerToggle && b.rect.w > 0) return b.rect;
        }
        return SDL_Rect {};
      };
      auto tuneCell = [this](int row) -> deckboy::music::Cell* {
        auto& s = musicSong();
        if (s.patterns.empty() || row >= static_cast<int>(s.patterns[0].rows.size())) return nullptr;
        auto& r = s.patterns[0].rows[static_cast<std::size_t>(row)];
        return r.empty() ? nullptr : &r[0];
      };
      auto tuneNotes = [this] {
        std::vector<int> notes;
        const auto& s = musicSong();
        if (!s.patterns.empty()) {
          for (const auto& row : s.patterns[0].rows) notes.push_back(row.empty() ? -1 : row[0].note);
        }
        return notes;
      };
      auto notesBefore = std::make_shared<std::vector<int>>();
      l.steps = {
        {"THE FOUND ORCHESTRA", nullptr,
         "An orchestra of strangers, skapi, on a tracker Prof. Video invented himself. He has talked of nothing else all week. Press START.",
         "My tracker! I built it, and I am so glad you are here. Notes go down a page, and every note plays a clip: its sound and its picture, together.",
         "MADAME HEX", "Yes, Professor, we know you invented it. Players! The page, please. From zero-zero.",
         none, nullptr, noTarget, nullptr},
        {"THE TRACKER", "CTRL+D",
         "Press DASH, then the TRACKER tab, then MUSIC.",
         "SHOW is the tracker that fires cues. MUSIC is my pride and joy: it plays them like instruments.",
         "MADAME HEX", "Music. At last. The cues can wait in the corridor.",
         [this] { return musicTrackerOpen(); },
         [this] {
           dashboardOverlayOpen_ = true;
           project_.dashboardMode = 1;
           project_.trackerMusicMode = true;
           markProjectDirty();
         },
         [this, musicRect, trackerTabRect] {
           if (!dashboardOverlayOpen_) return tutorialButtonRect("DASH");
           if (project_.dashboardMode != 1) return trackerTabRect();
           return project_.trackerMusicMode ? SDL_Rect {} : musicRect(kMbModeMusic, 0);
         }, nullptr},
        {"FROM THE TOP", "ENTER",
         "Press > SONG. Each column is a channel, each line a row, and each player comes in when a note reaches them.",
         "Every tile is a channel, all playing at once: a marimba, a reed, a brass grandfather of the tuba, drums from three continents. Listen to them go!",
         "MADAME HEX", "Listen to the marimba. On the beat. Always on the beat.",
         [this] { return musicPlays_ > lessonCount_; },
         [this] { musicPlay(false); },
         [musicRect] { return musicRect(kMbPlaySong, 0); },
         [this] { lessonCount_ = musicPlays_; }},
        {"SWAP A PLAYER", nullptr,
         "Press EDIT. Click row 00 under Tune, move onto the 1 of 01 with the arrow keys, and type 5.",
         "The two digits after a note name its instrument. Left empty, the channel keeps the last one, so one digit swaps the whole tune. Isn't that beautiful?",
         "MADAME HEX", "A new soloist! The log xylophone. The marimba may sit. Quietly.",
         [tuneCell] {
           const deckboy::music::Cell* c = tuneCell(0);
           return c && c->inst > 0 && c->inst != 1;
         },
         [this, tuneCell] {
           musicEdit_ = true;
           musicRow_ = 0;
           musicCh_ = 0;
           musicField_ = 2;
           if (deckboy::music::Cell* c = tuneCell(0)) {
             pushUndoSnapshot();
             c->inst = 5;
             musicChanged();
           }
         },
         [this, musicRect] {
           if (!musicEdit_) return musicRect(kMbEdit, 0);
           return musicRect(kMbCell, 0);
         },
         // The song played on from FROM THE TOP and the page followed it:
         // stop it and come back to pattern 00, where the swap is.
         [this] { lessonTrackerToPatternZero(0); }},
        {"A NOTE OF YOUR OWN", nullptr,
         "Go to row 3B under Tune, onto the note, and press a key on the bottom two rows of your keyboard. They are a piano.",
         "Z is C, S is C sharp, X is D, and on up. I picked your soloist in the instrument list for you. Go on, write something new!",
         "MADAME HEX", "A different ending. Bold. I like bold.",
         [tuneNotes, notesBefore] { return !notesBefore->empty() && tuneNotes() != *notesBefore; },
         [this, tuneCell] {
           musicEdit_ = true;
           musicRow_ = 0x3B;
           musicCh_ = 0;
           musicField_ = 0;
           if (deckboy::music::Cell* c = tuneCell(0x3B)) {
             pushUndoSnapshot();
             c->note = 5 * 12 + 4;   // E-5 (C-0 is 0): the tune now ends a fifth above its A
             musicChanged();
           }
         },
         [musicRect] { return musicRect(kMbCell, 0x3B * 16); },
         [this, tuneCell, tuneNotes, notesBefore] {
           lessonTrackerToPatternZero(musicRow_);
           *notesBefore = tuneNotes();
           if (const deckboy::music::Cell* c = tuneCell(0)) {
             if (c->inst > 0) musicInst_ = c->inst;
           }
         }},
        {"HEAR IT", "CTRL+ENTER",
         "Press > PATTERN to hear it again, with your soloist and your ending.",
         "Same song, different players! The clips follow whatever you write. This is exactly what I dreamed it would do.",
         "MADAME HEX", "Again! From row zero-zero! With feeling!",
         [this] { return musicPlays_ > lessonCount_; },
         [this] { musicPlay(true); },
         [musicRect] { return musicRect(kMbPlayPattern, 0); },
         [this] {
           lessonTrackerToPatternZero(musicRow_);   // > PATTERN plays the one on the page
           lessonCount_ = musicPlays_;
         }},
        {"BRAVO", nullptr,
         "A tracker, a new soloist and a note of your own, skapi. The players are real musicians on film; their names are in CREDITS.txt, beside the clips.",
         "OPEN takes any PoopTracker song, and a clip dropped on the page becomes an instrument. Your whole show can be a band. I could not be prouder.",
         "MADAME HEX", "Players, bow. You too. Everyone bow. Not the metronome.",
         none, nullptr, noTarget, nullptr},
      };
      l.steps[3].react = [this, tuneCell]() -> const char* {
        const deckboy::music::Cell* c = tuneCell(0);
        if (!c || c->inst <= 1 || c->inst == 5) return nullptr;
        return "That is not the xylophone. ...But it is brave. Keep it.";
      };
      lessons_.push_back(std::move(l));
    }

    // ── Prof. Video: The mixer (the found orchestra, at the desk) ─────────
    // Big Tex 2026-12-22, on the tracker lesson: the mixer and its effects
    // want teaching too. The same song, the bass's strip: a low pass on its
    // sound, the letter J for the low pass's frequency, a kaleidoscope on its
    // picture, and J written in pattern 01 (the first the bass plays in), so
    // the pattern opens the filter as the site's video shows.
    {
      LessonDef l;
      l.id = "trackermix";
      l.videoTrack = true;
      l.title = "The mixer";
      l.about = "The music tracker's mixer: an effect on one player, a knob the pattern turns, and an effect on the picture.";
      l.show = "The found orchestra, at the mixing desk";
      l.setup = [this] {
        musicOpenDemo(nullptr, "tracker-collage.poop");
        musicView_ = MusicView::Pattern;
        musicChainPicture_ = false;
        musicStrip_ = deckboy::music::StripRef {deckboy::music::StripRef::Channel, 0};
        musicStripFollows_ = true;
        project_.dashboardMode = 0;
        project_.trackerMusicMode = false;
        markProjectDirty();
      };
      static constexpr int kBass = 2;   // the Collage's third channel, the ophicleide
      const deckboy::music::StripRef bass {deckboy::music::StripRef::Channel, kBass};
      auto musicRect = [this](int code, int value) {
        const int want = musicParam(code, value);
        for (const auto& b : dashButtons_) {
          if (b.action == QuickAction::TrackerMusic && b.rect.w > 0 && b.param == want) return b.rect;
        }
        return SDL_Rect {};
      };
      auto trackerTabRect = [this] {
        for (const auto& b : dashButtons_) {
          if (b.action == QuickAction::TrackerToggle && b.rect.w > 0) return b.rect;
        }
        return SDL_Rect {};
      };
      // The way to the bass's strip in the mixer: the dashboard, the tracker,
      // MUSIC, MIX, the strip. Empty once there.
      auto toBassStrip = [this, musicRect, trackerTabRect, bass]() -> SDL_Rect {
        if (!dashboardOverlayOpen_) return tutorialButtonRect("DASH");
        if (project_.dashboardMode != 1) return trackerTabRect();
        if (!project_.trackerMusicMode) return musicRect(kMbModeMusic, 0);
        if (musicView_ != MusicView::Mix) return musicRect(kMbMixView, 0);
        if (!(musicStrip_ == bass)) return musicRect(kMbMixStrip, (bass.kind << 8) | bass.which);
        return SDL_Rect {};
      };
      auto lowPass = [this]() -> int {
        const auto& s = musicSong();
        if (s.channelCount() <= kBass) return -1;
        const auto& fx = s.channels[kBass].strip.fx;
        for (std::size_t k = 0; k < fx.size(); ++k) {
          if (fx[k].kind == deckboy::audiofx::AudioEffectKind::LowPass) return static_cast<int>(k);
        }
        return -1;
      };
      // The letter on the low pass's frequency, or 0.
      auto frequencyLetter = [this, lowPass]() -> char {
        const auto& s = musicSong();
        const int slot = lowPass();
        if (slot < 0) return 0;
        for (const auto& k : s.channels[kBass].knobs) {
          if (k.where == deckboy::music::KnobLink::Sound && k.slot == slot && k.param == 1) return k.letter;
        }
        return 0;
      };
      auto kaleidoscope = [this] {
        const auto& s = musicSong();
        if (s.channelCount() <= kBass) return false;
        for (const auto& fx : s.channels[kBass].picture) {
          if (fx.kind == deckboy::effects::CueEffectKind::Kaleidoscope) return true;
        }
        return false;
      };
      // J written in the bass's column of pattern 01.
      auto turns = [this] {
        const auto& s = musicSong();
        if (s.patterns.size() < 2) return 0;
        int n = 0;
        for (const auto& row : s.patterns[1].rows) {
          if (row.size() > kBass && row[kBass].fx == deckboy::music::fxIndex('J')) ++n;
        }
        return n;
      };
      auto writeTurn = [this](int row, int value) {
        auto& s = musicSong();
        if (s.patterns.size() < 2 || row >= static_cast<int>(s.patterns[1].rows.size())) return;
        auto& r = s.patterns[1].rows[static_cast<std::size_t>(row)];
        if (r.size() <= kBass) return;
        r[kBass].fx = deckboy::music::fxIndex('J');
        r[kBass].param = value;
      };
      l.steps = {
        {"THE MIXING DESK", nullptr,
         "The same orchestra, skapi, and now the desk their sound goes through. Prof. Video has been looking forward to this one. Press START.",
         "The desk! Every channel in my tracker has a strip: a fader, sends, effects for its sound, and effects for its picture.",
         "MADAME HEX", "The players play. The desk decides how they sound. Both are music.",
         none, nullptr, noTarget, nullptr},
        {"THE MIXER", "CTRL+D",
         "Press DASH, then the TRACKER tab, then MUSIC, then MIX.",
         "MIX swaps the page for a whole mixing desk, and PATTERN, at its top, brings the page back. I drew every strip of it myself.",
         "MADAME HEX", "Six strips, one for each player. Mind the faders. They are shy.",
         [this] { return musicTrackerOpen() && musicView_ == MusicView::Mix; },
         [this] {
           dashboardOverlayOpen_ = true;
           project_.dashboardMode = 1;
           project_.trackerMusicMode = true;
           musicView_ = MusicView::Mix;
           markProjectDirty();
         },
         [toBassStrip, musicRect] {
           const SDL_Rect r = toBassStrip();
           return r.w > 0 ? r : musicRect(kMbMixView, 0);
         }, nullptr},
        {"A LOW PASS ON THE BASS", nullptr,
         "Click the Bass strip, then + EFFECT under it, and pick Low pass.",
         "A low pass lets the low notes through and takes the top off. Turned right down, the bass sounds as if it plays next door. Marvellous.",
         "MADAME HEX", "The ophicleide. A big brass serpent. Let us put a blanket over him.",
         [lowPass] { return lowPass() >= 0; },
         [this, bass] {
           musicView_ = MusicView::Mix;
           musicStrip_ = bass;
           musicStripFollows_ = true;
           musicCh_ = kBass;
           musicChainPicture_ = false;
           musicAddEffect(bass, deckboy::audiofx::AudioEffectKind::LowPass);
         },
         [this, toBassStrip, musicRect] {
           const SDL_Rect r = toBassStrip();
           if (r.w > 0) return r;
           return musicChainPicture_ ? musicRect(kMbPicShow, 0) : musicRect(kMbMixAdd, 0);
         }, nullptr},
        {"A LETTER FOR THE KNOB", nullptr,
         "Right-click the low pass's frequency and pick J.",
         "Now my favourite part: J in the Bass's effect column turns that knob. 00 all the way down, FF all the way up.",
         "MADAME HEX", "J. The old tracker effects never used it, so now it is ours.",
         [frequencyLetter] { return frequencyLetter() == 'J'; },
         [this, lowPass] {
           const int slot = lowPass();
           if (slot < 0) return;
           deckboy::music::KnobLink link;
           link.letter = 'J';
           link.where = deckboy::music::KnobLink::Sound;
           link.slot = slot;
           link.param = 1;
           pushUndoSnapshot();
           deckboy::music::setKnob(musicSong().channels[kBass], 'J', &link);
           musicChanged();
         },
         [this, toBassStrip, musicRect, lowPass] {
           const SDL_Rect r = toBassStrip();
           if (r.w > 0) return r;
           if (musicChainPicture_) return musicRect(kMbPicShow, 0);
           return musicRect(kMbMixKnob, std::max(0, lowPass()) << 3);
         }, nullptr},
        {"A PICTURE EFFECT", nullptr,
         "Press PICTURE on the Bass strip, then + EFFECT, and pick Kaleidoscope.",
         "PICTURE holds effects for the channel's tile: any of Deckboy's picture effects, on this player alone. Sound and picture side by side, as I always meant them to be.",
         "MADAME HEX", "Now he is seen from every side. An ophicleide deserves it.",
         [kaleidoscope] { return kaleidoscope(); },
         [this, bass] {
           musicView_ = MusicView::Mix;
           musicStrip_ = bass;
           musicCh_ = kBass;
           musicChainPicture_ = true;
           musicAddPicture(kBass, deckboy::effects::CueEffectKind::Kaleidoscope);
         },
         [this, toBassStrip, musicRect] {
           const SDL_Rect r = toBassStrip();
           if (r.w > 0) return r;
           return musicChainPicture_ ? musicRect(kMbPicAdd, 0) : musicRect(kMbPicShow, 1);
         }, nullptr},
        {"THE PATTERN TURNS IT", nullptr,
         "Press PATTERN, then EDIT. In the Bass column type J20 at the end of row 00, then JFF at the end of row 20.",
         "Watch this: the filter starts nearly shut and opens wide on row 20. Mark the rows between two and press Ctrl+I, and it slides open instead.",
         "MADAME HEX", "Closed... closed... closed... and then, the sun.",
         [turns] { return turns() > 0; },
         [this, writeTurn] {
           musicView_ = MusicView::Pattern;
           musicEdit_ = true;
           musicCh_ = kBass;
           musicField_ = 5;
           pushUndoSnapshot();
           writeTurn(0x00, 0x20);
           writeTurn(0x20, 0xFF);
           musicChanged();
         },
         [this, musicRect] {
           if (musicView_ == MusicView::Mix) return musicRect(kMbMixView, 0);
           if (!musicEdit_) return musicRect(kMbEdit, 0);
           return musicRect(kMbCell, kBass);
         },
         // The page on pattern 01, where the bass comes in, the cursor on it.
         [this] { lessonTrackerToPattern(1, 0, kBass); }},
        {"HEAR IT", "CTRL+ENTER",
         "Press > PATTERN. The bass is muffled until row 20, then it opens, in a kaleidoscope.",
         "There it is! The effects belong to the channel, so they follow it into every pattern, and into RENDER.",
         "MADAME HEX", "From the dark, the brass! Again!",
         [this] { return musicPlays_ > lessonCount_; },
         [this] { musicPlay(true); },
         [musicRect] { return musicRect(kMbPlayPattern, 0); },
         [this] {
           lessonTrackerToPattern(1, musicRow_, kBass);   // > PATTERN plays the one on the page
           lessonCount_ = musicPlays_;
         }},
        {"BRAVO", nullptr,
         "A low pass, a letter, a kaleidoscope, and a pattern that turns a knob, skapi.",
         "+ SEND makes an echo or a room any channel can feed, and + EFFECT also lists the VST3 plugins on this computer. I cannot wait to hear what you make.",
         "MADAME HEX", "The sound person takes a bow. So does the professor. He will take two.",
         none, nullptr, noTarget, nullptr},
      };
      l.steps[3].react = [frequencyLetter]() -> const char* {
        const char has = frequencyLetter();
        if (!has || has == 'J') return nullptr;
        return "That letter works too. But the pattern I wrote says J. Humour me.";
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

