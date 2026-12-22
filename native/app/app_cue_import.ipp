// ============================================================================
// app_cue_import.ipp — bringing media in as cues.
//
// Surf (throwing things in), slide decks, M3U channel lists, splitting notes
// into cues, per-slide notes, watch folders and the media browser.
//
// Part of class App — included inside the class body by app_cue_mgmt.ipp,
// at the place these functions used to stand. Do NOT compile it separately.
// ============================================================================

  // ── SURF: THROWING THINGS IN (core/surf.hpp; board BBfda3Tf) ───────────
  //
  // A thing is a beach thing or a critter by name, or one of the show's cues
  // by ID ("cue:<id>", as a Target or a PiP points at its cue). A cue's picture
  // is made once -- a picture or a video's first frame decoded on a thread of
  // its own, a text cue's words drawn here -- shrunk, and registered with the
  // sea; the drop is asked for when the picture is ready. Every Surf on air
  // takes it. A cue thrown in joins the list each Surf throws in by itself.
  static bool surfPatternCue(const Cue& cue) {
    return cue.kind == CueKind::Pattern && normalizePatternTypeId(cue.path) == "surf";
  }

  double surfNowSeconds() const { return static_cast<double>(SDL_GetTicksNS()) / 1e9; }

  // A cue's words, drawn in the desk's face, for a text cue thrown in.
  deckboy::surf::PicturePtr surfTextPicture(const std::string& text) {
    TTF_Font* font = fontBase_;
    if (!font || text.empty()) return nullptr;
    SDL_Surface* surface = deckboy::render::shaping::renderText(font, text.c_str(), 0, SDL_Color {255, 255, 255, 255});
    if (!surface) return nullptr;
    SDL_Surface* rgba = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(surface);
    if (!rgba) return nullptr;
    std::vector<std::uint8_t> px(static_cast<std::size_t>(rgba->w) * rgba->h * 4);
    for (int y = 0; y < rgba->h; ++y) {
      std::memcpy(px.data() + static_cast<std::size_t>(y) * rgba->w * 4,
                  static_cast<const std::uint8_t*>(rgba->pixels) + static_cast<std::size_t>(y) * rgba->pitch,
                  static_cast<std::size_t>(rgba->w) * 4);
    }
    const int w = rgba->w, h = rgba->h;
    SDL_DestroySurface(rgba);
    return deckboy::surf::shrinkPicture(w, h, px);
  }

  // A beach thing or critter by name ("surprise" for anything). False for a name it does not know.
  bool surfThrowName(std::string name, float x01) {
    name = toLower(trim(name));
    if (deckboy::surf::isCrossingWord(name)) {   // core/surf.hpp: never named in the log
      deckboy::surf::pushDrop({std::string(), "#x", x01}, surfNowSeconds());
      ratDadCrossed(false);
      showLog("SURF", "threw in something");
      return true;
    }
    if (name != "surprise" && name != "critter") {
      const auto names = deckboy::surf::thingNames();
      if (std::find(names.begin(), names.end(), name) == names.end()) return false;
    }
    deckboy::surf::pushDrop({std::string(), name, x01}, surfNowSeconds());
    showLog("SURF", "threw in " + name);
    return true;
  }

  // One of the show's cues. False (with the reason) when it has no picture to give.
  bool surfThrowCue(const Cue& thing, float x01, std::string& why) {
    if (surfPatternCue(thing)) { why = "a Surf cannot be thrown into a Surf"; return false; }
    if (thing.kind == CueKind::Text || thing.kind == CueKind::LowerThird) {   // the same, written on a cue
      std::string words = thing.kind == CueKind::Text ? thing.textBody : thing.lowerThirdText;
      if (const auto nl = words.find('\n'); nl != std::string::npos) words.resize(nl);
      if (deckboy::surf::isCrossingWord(words)) {
        deckboy::surf::pushDrop({std::string(), "#x", x01}, surfNowSeconds());
        ratDadCrossed(false);
        return true;
      }
    }
    const std::string key = "cue:" + thing.id;
    // Each Surf in the show remembers it, for what it throws in by itself.
    for (Deck& deck : project_.decks) {
      for (Cue& c : deck.cues) {
        if (!surfPatternCue(c)) continue;
        auto& list = c.surf.throwList;
        if (std::find(list.begin(), list.end(), key) == list.end() && list.size() < 16) {
          list.push_back(key);
          markProjectDirty();
        }
      }
    }
    if (deckboy::surf::hasPicture(key)) {
      deckboy::surf::pushDrop({std::string(), key, x01}, surfNowSeconds());
      return true;
    }
    if (thing.kind == CueKind::Text || thing.kind == CueKind::LowerThird) {
      std::string words = thing.kind == CueKind::Text ? thing.textBody : thing.lowerThirdText;
      if (const auto nl = words.find('\n'); nl != std::string::npos) words.resize(nl);   // the first line
      if (trim(words).empty()) words = thing.name;
      auto pic = surfTextPicture(words);
      if (!pic) { why = "its words could not be drawn"; return false; }
      deckboy::surf::registerPicture(key, pic);
      deckboy::surf::pushDrop({std::string(), key, x01}, surfNowSeconds());
      return true;
    }
    if (thing.kind != CueKind::Image && thing.kind != CueKind::Video) {
      why = "only a picture, a video or a text cue can be thrown in";
      return false;
    }
    auto resolved = resolveCueFilesystemPath(thing, currentProjectFile_);
    if (!resolved || resolved->empty()) { why = "its file cannot be found"; return false; }
    const fs::path file = *resolved;
    const double asked = surfNowSeconds();
    auto work = [key, file, x01, asked]() {
      int w = 0, h = 0;
      std::vector<std::uint8_t> rgba;
      bool ok = false;
#if DECKBOY_INPROC_DECODE
      ok = deckboy::libav::decodeImageRgba(file.string(), w, h, rgba);
#endif
      if (!ok) {
        const auto size = probeStillImageSize(file);
        ok = size && decodeStillImageRgba(file, size->first, size->second, rgba);
        if (ok) { w = size->first; h = size->second; }
      }
      if (!ok) return;
      auto pic = deckboy::surf::shrinkPicture(w, h, rgba);
      if (!pic) return;
      deckboy::surf::registerPicture(key, pic);
      deckboy::surf::pushDrop({std::string(), key, x01}, asked);
    };
    std::thread(work).detach();   // a picture or a video's first frame, off the desk's thread
    return true;
  }

  int surfOnAirCount() const {
    int n = 0;
    for (const Deck& deck : project_.decks) {
      if (deck.activeIndex >= 0 && deck.activeIndex < static_cast<int>(deck.cues.size()) &&
          surfPatternCue(deck.cues[static_cast<std::size_t>(deck.activeIndex)])) ++n;
    }
    return n;
  }

  static bool surfCanThrow(const Cue& cue) {
    return cue.kind == CueKind::Image || cue.kind == CueKind::Video || cue.kind == CueKind::Text ||
           cue.kind == CueKind::LowerThird;
  }

  // A cue row let go over the monitor while a Surf is on air: that cue goes in
  // where it was let go. False when nothing was thrown (no Surf, or not over it).
  bool surfDropRowOnMonitor(int deckIndex, int cueIndex, int x, int y) {
    const SDL_Rect m = warpMonitorInner_;
    if (m.w <= 0 || m.h <= 0 || !pointInRect(x, y, m) || surfOnAirCount() == 0) return false;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return false;
    const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) return false;
    const Cue thing = deck.cues[static_cast<std::size_t>(cueIndex)];
    if (surfPatternCue(thing)) return false;
    std::string why;
    const float x01 = std::clamp(static_cast<float>(x - m.x) / static_cast<float>(m.w), 0.0f, 1.0f);
    if (!surfThrowCue(thing, x01, why)) {
      triggerToast(thing.name + ": " + why, ToastKind::Warning, kToastReadableMs);
      return true;
    }
    triggerToast(deckboy::core::i18n::format("{1} into the surf", {thing.name}));
    return true;
  }

  // The Surfs on air: a new beach, or clear the water.
  int surfOnAirApply(const std::function<void(Cue&)>& fn) {
    int n = 0;
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      Deck& deck = project_.decks[static_cast<std::size_t>(d)];
      if (deck.activeIndex < 0 || deck.activeIndex >= static_cast<int>(deck.cues.size())) continue;
      Cue& c = deck.cues[static_cast<std::size_t>(deck.activeIndex)];
      if (!surfPatternCue(c)) continue;
      fn(c);
      ++n;
    }
    if (n) markProjectDirty();
    return n;
  }

  // A cue named over the wire: its number in the focused playlist, its cue
  // number ("Q4"), or its name, in any playlist.
  const Cue* surfCueNamed(const std::string& token) const {
    if (!token.empty() && token.find_first_not_of("0123456789") == std::string::npos) {
      const Deck& deck = focusedDeck();
      const int n = std::atoi(token.c_str());
      if (n >= 1 && n <= static_cast<int>(deck.cues.size())) return &deck.cues[static_cast<std::size_t>(n - 1)];
    }
    const std::string want = toLower(token);
    for (const Deck& deck : project_.decks) {
      for (const Cue& c : deck.cues) if (!c.cueNumber.empty() && toLower(c.cueNumber) == want) return &c;
    }
    for (const Deck& deck : project_.decks) {
      for (const Cue& c : deck.cues) if (toLower(c.name) == want) return &c;
    }
    return nullptr;
  }

  // SURF DROP <thing|cue> [x%] | SURF CLEAR | SURF BEACH | SURF MUSIC ON|OFF | SURF SKY DAY|SUNSET|NIGHT | SURF THINGS
  void handleSurfCommand(const std::vector<std::string>& parts) {
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
    if (sub == "THINGS") {
      std::string list;
      for (const auto& n : deckboy::surf::thingNames()) list += (list.empty() ? "" : " ") + n;
      remoteCommandDetail_ = list + " critter surprise, or a cue by number or name";
      return;
    }
    if (sub == "CLEAR") {
      deckboy::surf::pushDrop({std::string(), "#clear", -1.0f}, surfNowSeconds());
      return;
    }
    // MUSIC and SKY change the selected cue when it is a Surf (what the
    // inspector shows), else every Surf on air.
    auto toSurfs = [this](const std::function<void(Cue&)>& apply) {
      Cue* selected = selectedCueMutable();
      if (selected && surfPatternCue(*selected)) {
        apply(*selected);
        markProjectDirty();
        return true;
      }
      if (surfOnAirApply(apply)) return true;
      failRemoteCommand("select a Surf cue, or put one on air");
      return false;
    };
    if (sub == "MUSIC") {   // SURF MUSIC ON|OFF
      const std::string to = parts.size() > 2 ? toUpper(parts[2]) : std::string();
      if (to != "ON" && to != "OFF") { failRemoteCommand("SURF MUSIC ON or SURF MUSIC OFF"); return; }
      const bool on = to == "ON";
      if (!toSurfs([on](Cue& c) {
            c.surf.music = on;
            if (on) c.hasAudio = c.audioEnabled = true;   // ON is asking to hear it
          })) {
        return;
      }
      remoteCommandDetail_ = on ? "on" : "off";
      return;
    }
    if (sub == "SKY") {   // SURF SKY DAY|SUNSET|NIGHT: the inspector's Sky row
      const std::string to = parts.size() > 2 ? toUpper(parts[2]) : std::string();
      const int sky = to == "DAY" ? 0 : to == "SUNSET" ? 1 : to == "NIGHT" ? 2 : -1;
      if (sky < 0) { failRemoteCommand("SURF SKY DAY, SUNSET or NIGHT"); return; }
      if (!toSurfs([sky](Cue& c) { c.surf.sky = sky; })) return;
      remoteCommandDetail_ = toLower(to);
      return;
    }
    if (sub == "BEACH") {
      const std::uint32_t seed = static_cast<std::uint32_t>(SDL_GetTicksNS() * 2654435761ull) | 1u;
      if (!surfOnAirApply([&](Cue& c) { c.surf.seed = seed; })) { failRemoteCommand("no Surf is on air"); return; }
      return;
    }
    if (sub == "DROP" && parts.size() > 2) {
      float x01 = -1.0f;
      std::size_t end = parts.size();
      const std::string& lastWord = parts.back();
      if (parts.size() > 3 && !lastWord.empty() && lastWord.back() == '%') {
        x01 = std::clamp(static_cast<float>(std::atof(lastWord.c_str())) / 100.0f, 0.0f, 1.0f);
        --end;
      }
      std::string what;
      for (std::size_t i = 2; i < end; ++i) what += (i > 2 ? " " : "") + parts[i];
      if (surfThrowName(what, x01)) { remoteCommandDetail_ = toLower(what); return; }
      const Cue* thing = surfCueNamed(what);
      if (!thing) { failRemoteCommand("no thing or cue \"" + what + "\" (SURF THINGS lists the things)"); return; }
      std::string why;
      if (!surfThrowCue(*thing, x01, why)) { failRemoteCommand(why); return; }
      remoteCommandDetail_ = thing->name;
      return;
    }
    failRemoteCommand("SURF DROP <thing|cue> [x%], SURF CLEAR, SURF BEACH, SURF MUSIC ON|OFF, SURF SKY DAY|SUNSET|NIGHT or SURF THINGS");
  }

  // One of the things Deckboy makes, from SOURCE > MADE BY DECKBOY.
  void addGeneratorCue(const std::string& typeId) {
    addPatternCue(typeId);
  }

  // What kind of thing a cue is, as the desk names it: a generator by its own
  // name -- a Portal is not a "Pattern" -- and everything else by its kind.
  static std::string cueTypeLabel(const Cue& cue) {
    if (cue.kind == CueKind::Pattern) {
      const std::string name = generatorPatternName(cue.path);
      if (!name.empty()) return name;
    }
    return cueKindLabel(cue.kind);
  }

  void addPatternCueFromMenu() {
    addPatternCue(patternDefaultTypeId_);
  }

  // The PATTERN button/key's quick-add: always Pocket Test, not whatever
  // pattern type was last touched anywhere in the app. It used to pass
  // patternDefaultTypeId_, which addPatternCue() and applyPatternTypeToSelectedCue()
  // also write to every time ANY pattern cue's type changes -- so editing one
  // cue into e.g. Fireside silently changed what this button inserts next,
  // with no indication why. This is the one-key "give me a test pattern"
  // action; it should be predictable every time, which is also what was asked.
  void addKawaiiPatternCue() {
    addPatternCue("pocket-test");
  }

  // ── Slide decks ─────────────────────────────────────────────────────────
  //
  // A PDF becomes one IMAGE CUE PER PAGE, rendered once at import. That is the
  // whole design: after this a slide is an ordinary cue, so it fades, carries
  // effects, crossfades to the next one, and walks under Page Down from the
  // presenter's clicker. Nothing during the show depends on a document
  // renderer, which is not a shortcut but the point -- a renderer that stalls
  // mid-keynote is a black screen in front of an audience.
  //
  // Rendered on a worker thread. A hundred-page deck takes seconds, and doing
  // it inline would freeze the app during load-in with no indication why.
  // What the rendering card shows. The two counts are written by the render
  // worker and read by the draw, so they are atomic; the flag and the title
  // are only ever touched on the main thread.
  // A COUNT, not a flag. Dropping two decks at once starts two renders, and a
  // flag meant the first to finish cleared the card while the second was still
  // going -- so the operator watched the progress vanish and the app fall
  // silent for another half minute.
  //
  // ONE RECORD PER IMPORT, shared with its worker. The worker writes the
  // atomics; the main thread owns the list. CANCEL takes the job off the list
  // at once, so the card goes the moment it is pressed, and sets `cancel`,
  // which stops the converter or renderer the worker is waiting on. When the
  // worker reports back, finishSlideJob finds its job gone and drops the result.
  enum class SlideJobStage { Reading, Converting, Rendering };
  struct SlideImportJob {
    std::string title;
    Uint64 startedMs = 0;
    std::atomic<SlideJobStage> stage {SlideJobStage::Converting};
    std::atomic<int> readPercent {0};
    std::atomic<int> page {0};
    std::atomic<int> total {0};
    std::atomic<bool> cancel {false};
  };
  std::vector<std::shared_ptr<SlideImportJob>> slideJobs_;
  SDL_Rect slideCardCancelRect_ {};

  // False when the job was cancelled: its result must not land.
  bool finishSlideJob(const std::shared_ptr<SlideImportJob>& job) {
    const auto it = std::find(slideJobs_.begin(), slideJobs_.end(), job);
    if (it == slideJobs_.end()) return false;
    slideJobs_.erase(it);
    return true;
  }

  void cancelSlideJobs() {
    if (slideJobs_.empty()) return;
    for (const auto& job : slideJobs_) {
      job->cancel = true;
      showLog("SLIDES", job->title + ": cancelled by the operator");
    }
    const std::size_t count = slideJobs_.size();
    slideJobs_.clear();
    slideCardCancelRect_ = {};
    triggerToast(count == 1 ? std::string("slide import cancelled")
                            : std::to_string(count) + " slide imports cancelled");
  }

  // ── AN M3U CHANNEL LIST IS A PLAYLIST, NOT A CLIP ────────────────────────
  //
  // IPTV providers hand out a .m3u (or .m3u8) listing hundreds of channels:
  //
  //     #EXTM3U
  //     #EXTINF:-1 tvg-id="bbc1" group-title="UK",BBC One HD
  //     http://example.net/live/bbc1.m3u8
  //
  // Each entry becomes a stream cue, named from the text after the comma and
  // colour-tagged nothing -- the group goes in the cue's notes, where it is
  // searchable, rather than inventing a taxonomy the rest of the app does not
  // have.
  //
  // THE HARD PART IS THAT .m3u8 MEANS TWO THINGS. An HLS MEDIA playlist has
  // the same extension and is a single stream's segment list -- importing that
  // as a hundred cues, one per segment, would be nonsense. They are told apart
  // by the `#EXT-X-` tags HLS requires and a channel list never has; anything
  // carrying one is handed to a single stream cue and played, which is what it
  // is for.
  bool importM3uPlaylist(const fs::path& path) {
    std::ifstream in(path);
    if (!in) {
      triggerToast(path.filename().string() + ": could not be read",
                   ToastKind::Warning, kToastReadableMs);
      return true;   // handled: it WAS a playlist, it just could not be opened
    }
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) {
      lines.push_back(trim(line));
    }

    for (const std::string& raw : lines) {
      if (raw.rfind("#EXT-X-", 0) == 0) {
        // An HLS media or master playlist: one stream, not a list of them.
        addSrtStreamCue(path.string());
        triggerToast("HLS playlist: added as one stream cue");
        return true;
      }
    }

    struct Channel {
      std::string name;
      std::string group;
      std::string url;
    };
    std::vector<Channel> channels;
    Channel pending;
    bool havePending = false;
    for (const std::string& entry : lines) {
      if (entry.empty()) {
        continue;
      }
      if (entry.rfind("#EXTINF", 0) == 0) {
        pending = Channel{};
        havePending = true;
        // The channel's NAME is everything after the last comma; the
        // attributes before it are key="value" pairs in no fixed order.
        const std::size_t comma = entry.rfind(',');
        if (comma != std::string::npos) {
          pending.name = trim(entry.substr(comma + 1));
        }
        const std::size_t group = entry.find("group-title=\"");
        if (group != std::string::npos) {
          const std::size_t from = group + 13;
          const std::size_t close = entry.find('"', from);
          if (close != std::string::npos) {
            pending.group = entry.substr(from, close - from);
          }
        }
        continue;
      }
      if (entry[0] == '#') {
        continue;                       // a comment or a tag we do not use
      }
      if (!havePending) {
        // A bare URL with no #EXTINF above it is still a channel; it just has
        // no name yet, and the URL is a better name than nothing.
        pending = Channel{};
      }
      pending.url = entry;
      if (pending.name.empty()) {
        pending.name = entry;
      }
      channels.push_back(pending);
      havePending = false;
    }

    if (channels.empty()) {
      return false;    // not a channel list after all -- let the caller try it as media
    }

    pushUndoSnapshot();
    Deck& deck = focusedDeckMutable();
    auto [rasterW, rasterH] = outputRenderSizeForOutput(project_.focusedOutputIndex);
    for (const Channel& channel : channels) {
      Cue cue;
      cue.kind = CueKind::SrtStream;
      cue.path = channel.url;
      cue.name = channel.name;
      // The group is where the operator will look for "which package is this
      // from", and notes are searchable. A new taxonomy would not be.
      if (!channel.group.empty()) {
        cue.notes = channel.group;
      }
      cue.width = rasterW;
      cue.height = rasterH;
      // A stream carries its sound unless it turns out not to -- the same as a
      // stream cue made from the menu. Without this, normalisation read "no
      // audio track" and switched the channel's sound off before it ever played.
      cue.hasAudio = true;
      cue.audioCodec = "stream";
      applyDeckDefaultsToCue(cue, deck);
      deck.cues.push_back(std::move(cue));
    }
    normalizeProject(project_);
    markProjectDirty();
    playUiSound(UiSoundEffect::Import);
    triggerToast(std::to_string(channels.size()) + " channels from " +
                   path.filename().string());
    return true;
  }

  void importSlideDeck(const fs::path& document) {
    std::string whyNot;
    if (!deckboy::platform::pdfRasterAvailable(whyNot)) {
      triggerToast("slides: " + whyNot, ToastKind::Warning,
                   kToastReadableMs);
      return;
    }
    // A presentation is converted to PDF first, by whatever owns the format.
    // Checked here rather than inside the worker so the operator is told the
    // converter is missing straight away instead of after a spinner.
    const bool needsConversion =
      deckboy::platform::isPresentationDocumentPath(document);
    if (needsConversion &&
        !deckboy::platform::presentationConvertAvailable(whyNot)) {
      triggerToast(document.filename().string() + ": " + whyNot,
                   ToastKind::Warning, kToastReadableMs);
      return;
    }
    // PAGES LIVE WITH THE SHOW. They are not a cache -- they ARE the cues
    // media, and every cue points at one -- so they belong beside the file
    // that references them: they travel with the show, a copy of the folder
    // is a complete copy, and deleting the show takes its renders with it.
    //
    // They used to go under the state dir, on the reasoning that a document
    // folder is read-only as often as not and a show should not scatter
    // renders through someone's Dropbox. True of the SOURCE document's
    // folder; not true of the show's own, which Deckboy already writes to
    // every time it saves. And the state dir had no eviction of any kind, so
    // it grew without limit -- a hundred-slide deck is a quarter of a
    // gigabyte of stills that nothing would ever remove.
    //
    // An unsaved show has nowhere of its own yet, so that still uses the
    // state dir; saving does not move what is already rendered, which would
    // break the cue paths pointing at it.
    const fs::path showFolder = currentProjectFile_.empty()
      ? (Paths::stateDir() / "_converted")
      : (currentProjectFile_.parent_path() /
         (currentProjectFile_.stem().string() + "_media"));
    const fs::path pagesDir = showFolder /
                              (document.stem().string() + "_pages");
    const std::string title = document.stem().string();
    // STAYS UP FOR THE WHOLE JOB. A hundred-slide deck takes half a minute to
    // convert and render, and the ordinary toast is gone in a second -- so the
    // operator got one flash and then a window that looked like it had ignored
    // them. The finish toast replaces this one, so the message on screen is
    // always the current one.
    // Every stage goes in the show log, so an import that fails on a machine
    // nobody can reach says afterwards where it stopped.
    showLog("SLIDES", "import \"" + document.string() + "\"" +
                        (needsConversion ? " (converting to PDF first)" : ""));
    auto job = std::make_shared<SlideImportJob>();
    job->title = title;
    job->startedMs = SDL_GetTicks();
    slideJobs_.push_back(job);

    std::thread([this, job, document, pagesDir, title, needsConversion]() {
      // NOTHING MAY LEAVE THIS THREAD BY EXCEPTION.
      //
      // A std::thread whose function throws calls std::terminate: no crash
      // handler, no message, no log, the app simply gone. Dropping a PDF did
      // exactly that, because the rasteriser could throw before its own try
      // block. That is fixed at the source, but the guarantee belongs here as
      // well -- this thread runs a document converter and a system PDF engine,
      // and neither is ours to promise for.
      //
      // The catch reports through the same queue the success path uses, so a
      // failure reaches the operator as a message instead of as silence.
      try {
      // The conversion lands beside the pages, under the state dir. It is kept
      // rather than deleted: re-importing the same deck is common, and the PDF
      // is the expensive half.
      fs::path source = document;
      std::string converter;
      // A FILE THAT IS ONLY IN THE CLOUD IS DOWNLOADED FIRST, by reading it.
      // PowerPoint handed a OneDrive "online only" deck waited a minute and
      // gave up (E_ABORT, measured 2026-11-11), and Windows' PDF engine stops
      // answering on one. Reading it here shows the download on the card and
      // can be cancelled.
      if (deckboy::platform::documentIsCloudOnly(document)) {
        job->stage = SlideJobStage::Reading;
        std::string readError;
        const bool read = deckboy::platform::readThroughDocument(
          document,
          [job](std::uint64_t done, std::uint64_t total) {
            job->readPercent = total ? static_cast<int>(done * 100 / total) : 0;
          },
          &job->cancel, readError);
        if (!read) {
          std::lock_guard<std::mutex> lock(sdlDialogMutex_);
          sdlDialogActions_.emplace_back([this, job, readError, title]() {
            if (!finishSlideJob(job)) return;
            showLog("SLIDES", title + ": download failed: " + readError);
            triggerToast(title + ": " + readError, ToastKind::Warning, kToastReadableMs);
          });
          return;
        }
        showLog("SLIDES", title + ": downloaded from the cloud");
      }
      job->stage = SlideJobStage::Converting;
      if (needsConversion) {
        auto converted =
          deckboy::platform::convertPresentationToPdf(document, pagesDir, &job->cancel);
        if (!converted.ok()) {
          std::lock_guard<std::mutex> lock(sdlDialogMutex_);
          sdlDialogActions_.emplace_back([this, job, converted, title]() {
            if (!finishSlideJob(job)) return;
            showLog("SLIDES", title + ": conversion failed: " + converted.error);
            triggerToast(title + ": " + converted.error, ToastKind::Warning, kToastReadableMs);
          });
          return;
        }
        source = converted.pdfPath;
        converter = converted.converter;
      }
      // 3840 wide, whatever shape the page is. A slide is mostly type, type is
      // the first thing to fall apart scaled up to a 4K output, and once the
      // page is a PNG the detail cannot be recovered -- so it renders for the
      // largest output this app supports rather than the one currently armed.
      // Straight into the atomics the card reads. Called once per page from
      // the render thread, which is why they are atomic and why nothing here
      // touches the renderer.
      job->stage = SlideJobStage::Rendering;
      auto onProgress = [job](int page, int total) {
        job->total.store(total, std::memory_order_relaxed);
        job->page.store(page, std::memory_order_relaxed);
      };
      auto result = deckboy::platform::rasterisePdf(source, pagesDir, 3840, onProgress,
                                                    &job->cancel);
      // Read on this thread, beside the render, so the main thread never
      // touches the disk for it.
      // Against the DOCUMENT THE OPERATOR CHOSE, not against `source` -- which
      // by now may be a PDF LibreOffice wrote into the state dir, where no
      // sidecar and no PowerPoint was ever going to be sitting. Importing a
      // .pptx directly then found nothing, and the notes it carries in its own
      // ZIP are the one case where they are certain to be there.
      const std::vector<std::string> slideNotes =
        loadSidecarSlideNotes(document, result.pagePaths.size());
      // Read from the ORIGINAL document, for the same reason the notes are:
      // by now `source` may be a PDF LibreOffice wrote, and a PDF has never
      // carried a transition in its life.
      const std::vector<deckboy::platform::SlideTransition> slideTransitions =
        slideTransitionsForDocument(document, result.pagePaths.size());
      std::lock_guard<std::mutex> lock(sdlDialogMutex_);
      sdlDialogActions_.emplace_back([this, job, result, title, converter, slideNotes,
                                     slideTransitions]() {
        if (!finishSlideJob(job)) return;
        showLog("SLIDES", title + ": " + (result.ok()
                  ? std::to_string(result.pagePaths.size()) + " page(s) rendered" +
                      (converter.empty() ? std::string() : ", converted by " + converter)
                  : "render failed: " + (result.error.empty() ? std::string("no pages") : result.error)));
        if (!result.ok()) {
          triggerToast("slides: " + (result.error.empty() ? std::string("no pages")
                                                          : result.error),
                       ToastKind::Warning, kToastReadableMs);
          return;
        }
        // Straight back through the ordinary import, so the pages get deck
        // defaults, probing, thumbnails and undo exactly like any other still.
        // Notes that came with the deck ride along -- see loadSidecarSlideNotes.
        importPaths(result.pagePaths, title, slideNotes, slideTransitions);
        // Naming the converter is not trivia: LibreOffice substitutes fonts it
        // has not got, so an operator who sees it named knows to check the
        // slides rather than discover a reflowed heading in front of a room.
        const std::string via =
          (converter.empty() || converter == "PowerPoint" ||
           converter == "Keynote")
            ? std::string()
            : ("  (converted by " + converter + " -- check the fonts)");
        triggerToast(title + ": " + std::to_string(result.pagePaths.size()) +
                       " slides imported" + via,
                     ToastKind::Help,
                     via.empty() ? 1800u : kToastReadableMs);
      });
      } catch (const std::exception& e) {
        const std::string what = e.what();
        std::lock_guard<std::mutex> lock(sdlDialogMutex_);
        sdlDialogActions_.emplace_back([this, job, title, what]() {
          if (!finishSlideJob(job)) return;
          showLog("SLIDES", title + ": failed: " + what);
          triggerToast(title + ": " + what, ToastKind::Warning,
                       kToastReadableMs);
        });
      } catch (...) {
        std::lock_guard<std::mutex> lock(sdlDialogMutex_);
        sdlDialogActions_.emplace_back([this, job, title]() {
          if (!finishSlideJob(job)) return;
          triggerToast(title + ": slide import failed", ToastKind::Warning, kToastReadableMs);
        });
      }
    }).detach();
  }

  // ── SPLIT A CUE'S NOTES INTO CUES ────────────────────────────────────────
  //
  // The other way to read a long note at your own pace. The presenter view's
  // note builds scroll WITHIN one cue; this turns one cue into several, each
  // carrying one part of the notes, so the ordinary NEXT walks them.
  //
  // Both are worth having and they are not the same tool. The scroll keeps the
  // playlist honest -- one slide is one cue -- and works with nothing but the
  // presenter screen switched on. The split puts the parts where everything
  // else in the show can see them: they take a cue number, they appear in the
  // playlist, they can be jumped to, timecoded, triggered from Companion, and
  // read by an operator who is not looking at a presenter screen at all.
  //
  // Nothing about the picture changes. The copies are the same media with the
  // same geometry, grade, effects and audio; only the notes differ, and the
  // fades between them are zeroed so the slide does not blink as the words
  // advance.
  bool splitCueNotesIntoCues(int deckIndex, int cueIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return false;
    }
    Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
      return false;
    }
    const std::vector<std::string> parts =
      noteBuildParts(deck.cues[static_cast<std::size_t>(cueIndex)].notes);
    if (parts.size() < 2) {
      triggerToast("split: this cue's notes have no parts -- separate them "
                   "with a line of ---",
                   ToastKind::Warning, kToastReadableMs);
      return false;
    }
    pushUndoSnapshot();

    const Cue original = deck.cues[static_cast<std::size_t>(cueIndex)];
    const int count = static_cast<int>(parts.size());
    std::vector<Cue> copies;
    copies.reserve(parts.size());
    for (int part = 0; part < count; ++part) {
      Cue copy = original;
      copy.notes = parts[static_cast<std::size_t>(part)];
      // Cleared, so normalizeProject gives each one its own. Keeping the
      // original's id on every copy would leave the show with N cues that
      // every id-addressed command -- GOTO, TAKEID, a Companion button --
      // resolves to whichever it found first.
      copy.id.clear();
      copy.name = original.name + "  [" + std::to_string(part + 1) + "/" +
                  std::to_string(count) + "]";
      // The picture must not blink between the parts: it is the same slide.
      // Only the first fades in and only the last fades out.
      if (part > 0) {
        copy.fadeInSeconds = 0.0;
      }
      if (part < count - 1) {
        copy.fadeOutSeconds = 0.0;
      }
      copies.push_back(std::move(copy));
    }

    deck.cues.erase(deck.cues.begin() + cueIndex);
    deck.cues.insert(deck.cues.begin() + cueIndex, copies.begin(), copies.end());

    // Anything pointing PAST the cue we replaced has to move with it, or the
    // live cue silently becomes a different slide. The split cue itself keeps
    // its index, which is the first part -- where the speaker was.
    const int added = count - 1;
    remapDeckCueIndices(deckIndex, [cueIndex, added](int index) {
      return index > cueIndex ? index + added : index;
    });

    normalizeProject(project_);
    markProjectDirty();
    triggerToast("split into " + std::to_string(count) + " cues");
    playUiSound(UiSoundEffect::Toggle);
    return true;
  }

  // ── PER-SLIDE NOTES THAT CAME WITH THE DECK ─────────────────────────────
  //
  // A PDF can carry speaker notes three ways, and only one of them is worth
  // reading without a PDF parser:
  //
  //   1. TEXT ANNOTATIONS (/Annots with /Subtype /Text). Real metadata, but
  //      modern PDFs keep their object table in compressed object streams, so
  //      reading them needs inflate and a cross-reference parser. Of the three
  //      renderers Deckboy uses, only CoreGraphics exposes annotations at all,
  //      so this would be a macOS-only feature pretending to be a general one.
  //   2. A SIDECAR FILE. pdfpc -- the presenter tool the LaTeX and Beamer
  //      world uses -- keeps notes in a plain text file beside the PDF, keyed
  //      by slide number. It is an open convention, it is trivially readable,
  //      and it works identically on all three platforms.
  //   3. NOTES RENDERED ONTO THE PAGE (PowerPoint and Keynote's "export with
  //      notes"). That is a picture of the notes, not the notes, and telling
  //      them apart from the slide's own text is guesswork.
  //
  // So this reads (2), and accepts the same shape from a plainly-named text
  // file so somebody who has never heard of pdfpc can still write notes for a
  // deck in Notepad.
  //
  // FORMAT, in any of `<deck>.pdfpc`, `<deck>.notes.txt`, `<deck>.notes.md`:
  //
  //     ### 1
  //     Welcome. Fire exits are behind you.
  //     ---
  //     The bar opens at six.
  //     ### 2
  //     Hand over to Dr Ellis here.
  //
  // `### <n>` starts the notes for slide n. Inside one slide's notes, a line
  // of `---` splits them into BUILDS, which the presenter advances through
  // without changing the slide -- the same separator the notes field uses
  // everywhere else, so one convention covers both.
  //
  // A `[file]` or `[notes]` section header (pdfpc writes them) is skipped, so
  // a real pdfpc file works unedited.
  // The transitions the deck was authored with, if the .pptx is reachable.
  //
  // Only PowerPoint can answer this. There is no sidecar convention for
  // transitions the way .pdfpc carries notes, and a PDF cannot hold one -- so
  // either the original file is beside the PDF (which is what a Google Slides
  // or Keynote export leaves you with) or the deck imports with the operator's
  // own defaults, exactly as it always has.
  std::vector<deckboy::platform::SlideTransition> slideTransitionsForDocument(
      const fs::path& deckPath, std::size_t pageCount) {
    std::vector<deckboy::platform::SlideTransition> none(pageCount);
    if (pageCount == 0) return none;
    std::error_code ec;
    // The document itself, when a .pptx was imported directly.
    const std::string ext = toLower(deckPath.extension().string());
    if (ext == ".pptx" && fs::is_regular_file(deckPath, ec)) {
      return deckboy::platform::slideTransitionsFromPptx(deckPath, pageCount);
    }
    // Or a .pptx sitting beside the PDF under the same name.
    const fs::path stem = deckPath.parent_path() / deckPath.stem();
    for (const char* candidate : {".pptx", ".PPTX"}) {
      const fs::path office(stem.string() + candidate);
      if (!fs::is_regular_file(office, ec)) continue;
      return deckboy::platform::slideTransitionsFromPptx(office, pageCount);
    }
    return none;
  }

  std::vector<std::string> loadSidecarSlideNotes(const fs::path& deckPath,
                                                 std::size_t pageCount) const {
    std::vector<std::string> notes(pageCount);
    if (pageCount == 0) {
      return notes;
    }
    const fs::path stem = deckPath.parent_path() / deckPath.stem();
    const std::vector<fs::path> candidates {
      fs::path(stem.string() + ".pdfpc"),
      fs::path(stem.string() + ".notes.txt"),
      fs::path(stem.string() + ".notes.md"),
      fs::path(stem.string() + ".notes"),
    };
    // (see slideTransitionsForDocument below, which looks in the same places)
    // THE DECK'S OWN POWERPOINT, FIRST. A .pptx is a ZIP with the notes as
    // XML inside, so if the team exported a PDF to keep their fonts and left
    // the PowerPoint beside it -- which is what a Google Slides workflow
    // produces, since Slides exports both -- the notes come across with no
    // sidecar to write and nothing for anybody to remember.
    for (const char* ext : {".pptx", ".PPTX"}) {
      const fs::path office(stem.string() + ext);
      std::error_code ec;
      if (!fs::exists(office, ec) || !fs::is_regular_file(office, ec)) continue;
      std::vector<std::string> fromOffice =
        deckboy::platform::slideNotesFromPptx(office, pageCount);
      bool any = false;
      for (const std::string& note : fromOffice) {
        if (!note.empty()) { any = true; break; }
      }
      if (any) return fromOffice;
    }

    fs::path found;
    for (const fs::path& candidate : candidates) {
      std::error_code ec;
      if (fs::exists(candidate, ec) && fs::is_regular_file(candidate, ec)) {
        found = candidate;
        break;
      }
    }
    if (found.empty()) {
      return notes;
    }
    std::ifstream in(found);
    if (!in) {
      return notes;
    }

    int page = -1;                       // -1 until a "### n" has been seen
    std::vector<std::string> current;
    auto commit = [&]() {
      if (page >= 1 && static_cast<std::size_t>(page) <= pageCount) {
        std::string joined;
        for (std::size_t i = 0; i < current.size(); ++i) {
          if (i) joined += "\n";
          joined += current[i];
        }
        // Trailing blank lines are an artefact of the file, not the note.
        while (!joined.empty() && (joined.back() == '\n' || joined.back() == ' ')) {
          joined.pop_back();
        }
        notes[static_cast<std::size_t>(page) - 1] = joined;
      }
      current.clear();
    };

    std::string line;
    while (std::getline(in, line)) {
      const std::string trimmed = trim(line);
      // pdfpc's own section headers carry no notes.
      if (trimmed == "[file]" || trimmed == "[notes]" || trimmed == "[font_size]") {
        continue;
      }
      if (trimmed.rfind("###", 0) == 0) {
        commit();
        const std::string number = trim(trimmed.substr(3));
        page = number.empty() ? -1 : std::atoi(number.c_str());
        continue;
      }
      if (page >= 1) {
        current.push_back(line);
      }
    }
    commit();
    return notes;
  }

  // `slideDeckName`, when set, says these files are the PAGES OF ONE DOCUMENT
  // and changes two things that matter on a show day: the cues are named after
  // the deck rather than after the render's filenames, and each one HOLDS
  // instead of auto-advancing. A slide that changes itself after eight seconds
  // while the presenter is still talking is the single worst thing this could
  // do, and it is what the deck defaults would have done.

  // ── WATCH FOLDERS ─────────────────────────────────────────────────────────
  //
  // A playlist that fills itself from a folder. See Deck::watchFolder for the
  // design; the scanning, and the rule that a file must hold still before it
  // is taken, are core/watch_folder.hpp, shared with Deckboy Mini's --watch.
  // One per playlist, by index, following Deck::watchFolder every tick.
  std::vector<deckboy::core::WatchFolder> watchFolders_;

  // The WATCH verb's counters, summed over the playlists: an operator whose
  // files are not arriving has to be able to tell a folder nobody is looking
  // at from a folder that is being looked at and is empty.
  std::string watchFolderCounters() const {
    int scans = 0, seen = 0, taken = 0;
    for (const auto& folder : watchFolders_) {
      scans += folder.scans();
      seen += folder.lastSeen();
      taken += folder.taken();
    }
    return "scans=" + std::to_string(scans) + " seen=" + std::to_string(seen) +
           " taken=" + std::to_string(taken);
  }


  // ── MEDIA BROWSER ─────────────────────────────────────────────────────────
  //
  // Browse the disk and add cues without going out to the operating system's
  // file dialog. Built on the dropdown because the dropdown already is a
  // scrollable, type-to-filter, keyboard-navigable list with a callback --
  // see the note above openMediaBrowser for why that beats a new panel.

  // Parked here and acted on in the update tick rather than reopened inside
  // the dropdown's own callback: the click that chose the row is still being
  // handled, and the next mouse-up would land on the new list.
  std::string pendingBrowseFolder_;

  void serviceMediaBrowser() {
    if (pendingBrowseFolder_.empty()) return;
    const std::string folder = pendingBrowseFolder_;
    pendingBrowseFolder_.clear();
    openMediaBrowser(folder);
  }

  // Where browsing starts. The last folder used, remembered with the show, so
  // a desk set up for one job opens where that job's media lives.
  std::string mediaBrowserStartFolder() const {
    std::error_code ec;
    if (!project_.browseFolder.empty() &&
        fs::is_directory(fs::path(project_.browseFolder), ec)) {
      return project_.browseFolder;
    }
    // Then the folder the focused playlist's own media came from: browsing
    // almost always means "more of what is already here".
    const Deck& deck = focusedDeck();
    for (auto it = deck.cues.rbegin(); it != deck.cues.rend(); ++it) {
      if (it->path.empty()) continue;
      fs::path parent = fs::path(it->path).parent_path();
      if (!parent.empty() && fs::is_directory(parent, ec)) {
        return parent.string();
      }
    }
    return fs::current_path(ec).string();
  }

  void openMediaBrowser(const std::string& folderIn) {
    std::error_code ec;
    fs::path folder = fs::absolute(fs::path(folderIn), ec);
    if (ec || !fs::is_directory(folder, ec)) {
      triggerToast("browse: not a folder: " + folderIn,
                   ToastKind::Warning, kToastReadableMs);
      return;
    }

    std::vector<std::pair<std::string, std::string>> options;
    const fs::path parent = folder.parent_path();
    if (!parent.empty() && parent != folder) {
      options.push_back({"dir:" + parent.string(), ".. up to " +
                         (parent.filename().empty() ? parent.string()
                                                    : parent.filename().string())});
    }

    std::vector<std::pair<std::string, std::string>> dirs;
    std::vector<std::pair<std::string, std::string>> files;
    std::error_code walkEc;
    fs::directory_iterator it(folder, walkEc), end;
    if (walkEc) {
      // A folder that cannot be read says so. Listing it as empty is the
      // difference between "there is nothing here" and "I could not look".
      triggerToast("browse: cannot read " + folder.filename().string() +
                     " (" + walkEc.message() + ")",
                   ToastKind::Warning, kToastReadableMs);
      return;
    }
    for (; it != end; it.increment(walkEc)) {
      if (walkEc) break;
      const fs::path entry = it->path();
      const std::string name = entry.filename().string();
      if (name.empty() || name[0] == '.') continue;   // hidden, and "." / ".."
      std::error_code kindEc;
      if (it->is_directory(kindEc)) {
        dirs.push_back({"dir:" + entry.string(), "[ " + name + " ]"});
      } else if (it->is_regular_file(kindEc) && deckboy::core::media::isDeskImportablePath(entry)) {
        files.push_back({"file:" + entry.string(), name});
      }
    }
    // Case-insensitive, so a folder of episodes reads the way it does
    // everywhere else rather than putting every capital letter first.
    const auto byName = [](const std::pair<std::string, std::string>& a,
                           const std::pair<std::string, std::string>& b) {
      return toLower(a.second) < toLower(b.second);
    };
    std::sort(dirs.begin(), dirs.end(), byName);
    std::sort(files.begin(), files.end(), byName);
    options.insert(options.end(), dirs.begin(), dirs.end());
    options.insert(options.end(), files.begin(), files.end());

    if (options.empty()) {
      triggerToast(folder.filename().string() + ": nothing playable here");
      return;
    }
    // Remembered before the list is shown, not after a choice: an operator
    // who browses somewhere and closes the list still meant to go there.
    project_.browseFolder = folder.string();
    markProjectDirty();

    // Anchored on the IMPORT button, which is the thing this is an
    // alternative to. The owner carries the path so two openings of different
    // folders are never mistaken for a toggle of the same dropdown.
    SDL_Rect anchor {0, 0, 0, 0};
    for (const auto& button : buttons_) {
      if (button.label == "IMPORT") { anchor = button.rect; break; }
    }
    if (anchor.w <= 0) {
      int winW = 0, winH = 0;
      SDL_GetWindowSize(controlWindow_, &winW, &winH);
      anchor = SDL_Rect{winW / 2 - uiScaled(160), winH / 2, uiScaled(320), uiScaled(28)};
    }
    openDropdown("media_browser:" + folder.string(), anchor, options, std::string(),
      [this, folder](const std::string& chosen) {
        if (chosen.rfind("dir:", 0) == 0) {
          pendingBrowseFolder_ = chosen.substr(4);
          return;
        }
        if (chosen.rfind("file:", 0) == 0) {
          importPaths({chosen.substr(5)});
          // Straight back to the same folder, so adding six clips is six
          // clicks rather than six trips through the menu.
          pendingBrowseFolder_ = folder.string();
        }
      });
  }

  void pickWatchFolder() {
    // The FOCUSED playlist, captured at the moment the dialog CLOSES rather
    // than when it opens. The dialog is not modal to the application -- the
    // callback can arrive after the operator has clicked a different playlist
    // tab -- and pointing the wrong playlist at a folder is a fault nobody
    // would think to look for.
    const int deckIndex = project_.focusedDeckIndex;
    showFolderDialog([this, deckIndex](std::vector<std::string> chosen) {
      if (chosen.empty() || chosen.front().empty()) return;
      if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
        return;   // the playlist was deleted while the dialog was open
      }
      Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
      // The playlist's WatchFolder sees the new path on the next tick and
      // forgets what it took from the last one.
      deck.watchFolder = chosen.front();
      markProjectDirty();
      triggerToast(deck.name + " is watching " +
                   fs::path(deck.watchFolder).filename().string());
    });
  }

  void serviceWatchFolders() {
    // The desk's own filter: MIDI files and presentations too.
    while (watchFolders_.size() < project_.decks.size()) {
      watchFolders_.emplace_back([](const dbfs::path& p) { return deckboy::core::media::isDeskImportablePath(p); });
    }
    if (watchFolders_.size() > project_.decks.size()) {
      watchFolders_.erase(watchFolders_.begin() + static_cast<std::ptrdiff_t>(project_.decks.size()), watchFolders_.end());
    }
    const double now = nowSeconds();
    // importPaths works on the FOCUSED playlist, so the focus moves once per
    // playlist that has something, and goes back where it was.
    const int wasFocused = project_.focusedDeckIndex;
    int imported = 0;
    for (std::size_t i = 0; i < project_.decks.size(); ++i) {
      deckboy::core::WatchFolder& watch = watchFolders_[i];
      watch.setFolder(project_.decks[i].watchFolder);
      if (watch.needsSeed()) {
        // What the playlist already holds is not new: without this, opening a
        // show whose watch folder still has yesterday's files imports every
        // one of them a second time.
        std::vector<std::string> held;
        for (const auto& cue : project_.decks[i].cues) held.push_back(cue.path);
        watch.seed(held);
      }
      const std::vector<std::string> arrived = watch.poll(now);
      if (arrived.empty()) continue;
      setFocusedDeckIndex(static_cast<int>(i));
      importPaths(arrived);
      imported += static_cast<int>(arrived.size());
    }
    if (imported == 0) return;
    setFocusedDeckIndex(wasFocused);
    triggerToast(std::to_string(imported) +
                 (imported == 1 ? " file arrived in a watched playlist"
                                : " files arrived in watched playlists"));
  }

  void importPaths(const std::vector<std::string>& rawPaths,
                   const std::string& slideDeckName = std::string(),
                   const std::vector<std::string>& slideNotes = {},
                   const std::vector<deckboy::platform::SlideTransition>&
                     slideTransitions = {}) {
    int deckIndex = project_.focusedDeckIndex;
    Deck& deck = focusedDeckMutable();

    // Expand any dropped/imported folders into the acceptable media they
    // contain, recursively and in name order. Individual files are taken as-is.
    std::vector<fs::path> files;
    for (const auto& raw : rawPaths) {
      std::error_code ec;
      fs::path path = fs::absolute(trim(raw), ec);
      if (ec || !fs::exists(path, ec)) {
        // SAY SO. This skipped silently, so importing something that is not
        // there -- media on a drive that has been unplugged, a file whose
        // folder has been renamed, a path that arrived with its quoting
        // mangled -- looked exactly like an app that had ignored the drop.
        // It cost an hour to diagnose here; on a show day it is worse.
        triggerToast(fs::path(trim(raw)).filename().string() +
                       ": not found (has the drive gone away?)",
                     ToastKind::Warning, kToastReadableMs);
        continue;
      }
      if (fs::is_directory(path, ec)) {
        // WALKED ON A WORKER, NOT HERE.
        //
        // A deep folder is thousands of stat() calls, and doing them inline
        // meant the app drew no frame and answered no click until the whole
        // tree had been read -- which is indistinguishable from a hang, and is
        // what it looked like. The walk goes to a thread; the import restarts
        // on the main thread once it has the list, through the same queue the
        // file dialogs use.
        if (importScanBusy_.load(std::memory_order_acquire)) {
          triggerToast("still reading the last folder -- one at a time",
                       ToastKind::Warning, kToastReadableMs);
          continue;
        }
        importScanBusy_.store(true, std::memory_order_release);
        importScanFound_.store(0, std::memory_order_relaxed);
        importScanLabel_ = path.filename().string();
        const std::string deckName = slideDeckName;
        std::thread([this, path, deckName]() {
          std::vector<fs::path> found;
          std::error_code itEc;
          for (fs::recursive_directory_iterator it(path, fs::directory_options::skip_permission_denied, itEc), end;
               !itEc && it != end; it.increment(itEc)) {
            std::error_code fileEc;
            if (it->is_regular_file(fileEc) && deckboy::core::media::isDeskImportablePath(it->path())) {
              found.push_back(it->path());
              importScanFound_.store(static_cast<int>(found.size()),
                                     std::memory_order_relaxed);
            }
          }
          std::sort(found.begin(), found.end());
          std::vector<std::string> asStrings;
          asStrings.reserve(found.size());
          for (const fs::path& f : found) {
            asStrings.push_back(f.string());
          }
          std::lock_guard<std::mutex> lock(sdlDialogMutex_);
          sdlDialogActions_.emplace_back(
            [this, asStrings = std::move(asStrings), deckName]() {
              importScanBusy_.store(false, std::memory_order_release);
              if (asStrings.empty()) {
                triggerToast(importScanLabel_ + ": no media in that folder",
                             ToastKind::Warning, kToastReadableMs);
                return;
              }
              // Plain files now, so this cannot recurse back into the walk.
              importPaths(asStrings, deckName);
            });
        }).detach();
        continue;
      } else {
        files.push_back(path);
      }
    }

    // A document is not a cue. Pull them out here rather than letting the
    // loop below make a video cue out of a PDF, which is what it would do.
    std::vector<fs::path> media;
    for (const fs::path& path : files) {
      if (deckboy::platform::isPdfDocumentPath(path)) {
        importSlideDeck(path);
        continue;
      }
      // A CHANNEL LIST IS NOT A CLIP either, and ffmpeg would happily open one
      // and play whatever the first entry happened to be.
      {
        std::string ext = path.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
          return static_cast<char>(std::tolower(c));
        });
        if ((ext == ".m3u" || ext == ".m3u8") && importM3uPlaylist(path)) {
          continue;
        }
      }
      if (deckboy::platform::isPresentationDocumentPath(path)) {
        // Converted to PDF by whatever owns the format, then rasterised like
        // any other document. This used to tell the operator to go and export
        // a PDF by hand -- which is exactly the work the machine can do, and
        // the message went by too fast to read besides.
        importSlideDeck(path);
        continue;
      }
      media.push_back(path);
    }
    files.swap(media);

    bool changed = false;
    int addedCount = 0;
    for (const auto& path : files) {
      std::string pathStr = path.string();

      // Create placeholder cue (metadata filled in async)
      Cue placeholder;
      placeholder.path = pathStr;
      placeholder.name = path.stem().string();
      placeholder.kind = isImagePath(path) ? CueKind::Image
                       : isMidiFilePath(path) ? CueKind::MidiFile
                       : isAudioPath(path) ? CueKind::Audio
                       : CueKind::Video;
      if (placeholder.kind == CueKind::MidiFile) {
        // Parsed AT IMPORT, for two reasons: the cue needs its length before
        // it can sit in a playlist at all, and a file that is not really a
        // MIDI file should be refused here rather than racked as a cue that
        // does nothing when it is taken.
        const auto parsed = deckboy::platform::midi::readMidiFile(pathStr);
        if (!parsed.ok || parsed.events.empty()) {
          triggerToast(path.filename().string() + ": " +
                       (parsed.error.empty() ? "not a playable MIDI file" : parsed.error));
          continue;
        }
        placeholder.duration = parsed.durationSeconds;
        placeholder.stillDurationSeconds = parsed.durationSeconds;
        placeholder.hasAudio = false;
        placeholder.formatName = "midi";
        placeholder.color = {90, 60, 130, 255};
      }
      applyDeckDefaultsToCue(placeholder, deck);
      if (!slideDeckName.empty()) {
        placeholder.name = slideDeckName + " " + std::to_string(addedCount + 1);
        placeholder.transitionToNext = false;   // wait for the click
        placeholder.pauseOnLastFrame = true;
        // Notes that shipped with the deck, if any -- straight into the cue,
        // where the presenter view reads them.
        if (static_cast<std::size_t>(addedCount) < slideNotes.size() &&
            !slideNotes[static_cast<std::size_t>(addedCount)].empty()) {
          placeholder.notes = slideNotes[static_cast<std::size_t>(addedCount)];
        }
        // AND WHAT THE DECK DOES BETWEEN SLIDES, when the .pptx is there to
        // read it from. A PDF cannot carry a transition, so an imported deck
        // has always cut between every slide no matter how it was authored --
        // the operator then rebuilt by hand what the file already knew.
        //
        // An unset style is left alone deliberately: a deck with no
        // transitions authored keeps the operator's own deck defaults rather
        // than being flattened to cuts by an importer's opinion.
        if (static_cast<std::size_t>(addedCount) < slideTransitions.size()) {
          const auto& from = slideTransitions[static_cast<std::size_t>(addedCount)];
          if (!from.style.empty()) {
            placeholder.cueTransitionStyle = from.style;
          }
          if (from.seconds >= 0.0) {
            placeholder.cueTransitionSeconds = from.seconds;
          }
          // A deck built to run itself keeps running: PowerPoint's "advance
          // after N seconds" becomes the still's own duration and lets the
          // deck move on, instead of waiting for a click nobody is there to
          // give it.
          if (from.advanceAfterSeconds > 0.0) {
            placeholder.stillDurationSeconds = from.advanceAfterSeconds;
            placeholder.transitionToNext = true;
            placeholder.pauseOnLastFrame = false;
          }
        }
      }
      const bool midiFile = placeholder.kind == CueKind::MidiFile;
      // One undo step for the whole import, as for every add (and a watch
      // folder's arrivals: their own step, so UNDO never takes an edit with them).
      if (addedCount == 0) pushUndoSnapshot();
      deck.cues.push_back(std::move(placeholder));
      changed = true;
      addedCount += 1;

      // Queue the probe. pumpProbeQueue starts them a few at a time. Not for a
      // MIDI file: it was parsed above, and an ffmpeg built with libopenmpt
      // (ffmpeg-full, which the Windows build ships) reads a .mid as AUDIO, so
      // the probe turned every MIDI file cue into a sound cue. Found by CI's
      // MIDI-file check, 2026-11-15; a local ffprobe without it never showed it.
      if (!midiFile) enqueueProbe(deckIndex, pathStr);
    }

    if (!changed) {
      return;
    }

    if (deck.selectedIndex < 0 && !deck.cues.empty()) {
      deck.selectedIndex = 0;
      onSelectionChanged();
    }
    triggerToast(addedCount == 1 ? "1 cue imported (probing...)" : std::to_string(addedCount) + " cues imported (probing...)");
    playUiSound(UiSoundEffect::Import);
    markProjectDirty();
  }

