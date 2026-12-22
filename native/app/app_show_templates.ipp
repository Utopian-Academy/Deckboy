  // ── SHOW TEMPLATES ─────────────────────────────────────────────────────
  //
  // MY DEFAULTS is one starting point and has no cues. A template is a whole
  // show kept by name to start from: the usual walk-in loop, holding slide
  // and countdown already in their playlists, the outputs patched, the DASH
  // laid out. NEW SHOW FROM on NEW's right-click menu, or TEMPLATE NEW <name>.
  // Templates live in the state folder beside the defaults, never in a show,
  // and starting from one never changes it: the new show is saved elsewhere.

  fs::path showTemplatesDir() const { return Paths::stateDir() / "templates"; }

  // A name that is also a file name on every system: letters, digits,
  // spaces, - and _, at most 60, with the spaces at the ends trimmed.
  static std::string cleanTemplateName(const std::string& typed) {
    std::string out;
    for (unsigned char c : typed) {
      if (std::isalnum(c) || c == ' ' || c == '-' || c == '_') out.push_back(static_cast<char>(c));
      else if (c >= 0x80) out.push_back(static_cast<char>(c));   // letters outside ASCII
    }
    const auto first = out.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    out = out.substr(first, out.find_last_not_of(' ') - first + 1);
    if (out.size() > 60) out.resize(60);
    return out;
  }

  fs::path showTemplateFile(const std::string& name) const {
    return showTemplatesDir() / fs::u8path(name + ".deckboy");
  }

  // Every template's name, A to Z whatever the case.
  std::vector<std::string> showTemplateNames() const {
    std::vector<std::string> names;
    std::error_code ec;
    for (fs::directory_iterator it(showTemplatesDir(), ec), end; !ec && it != end; it.increment(ec)) {
      if (!it->is_regular_file(ec) || it->path().extension() != ".deckboy") continue;
      names.push_back(utf8OfPath(it->path().stem()));
    }
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
      return toLower(a) < toLower(b);
    });
    return names;
  }

  // The template a typed name means, whatever its case, or empty.
  std::string findShowTemplate(const std::string& typed) const {
    const std::string want = toLower(cleanTemplateName(typed));
    if (want.empty()) return {};
    for (const std::string& name : showTemplateNames()) {
      if (toLower(name) == want) return name;
    }
    return {};
  }

  // THIS SHOW, cues and all, kept as a template. Nothing is live in it and
  // the title goes back to the default, so a show started from it is not
  // mistaken for the one it was saved from.
  bool saveShowTemplate(const std::string& typed) {
    const std::string name = cleanTemplateName(typed);
    if (name.empty()) {
      triggerToast("could not save the template", ToastKind::Warning);
      return false;
    }
    // Saving over a template of the same name in another case keeps one file.
    const std::string existing = findShowTemplate(name);
    Project kept = project_;   // saveProject leaves the desk's settings out
    for (auto& deck : kept.decks) deck.activeIndex = deck.standbyIndex = -1;
    kept.title = Project {}.title;
    std::error_code ec;
    fs::create_directories(showTemplatesDir(), ec);
    if (!existing.empty() && existing != name) fs::remove(showTemplateFile(existing), ec);
    const bool saved = saveProject(showTemplateFile(name), kept);
    triggerToast(saved ? deckboy::core::i18n::format("saved as the template {1}", {name})
                       : std::string("could not save the template"),
                 saved ? ToastKind::Help : ToastKind::Warning, kToastReadableMs);
    return saved;
  }

  // NEW, from a template: the same guard as NEW (twice within a few seconds
  // when something is live or unsaved). The template's name is held only for
  // this call, so a plain NEW straight after starts as plain NEW does.
  std::string newShowTemplate_;
  bool requestNewShowFromTemplate(const std::string& typed) {
    const std::string name = findShowTemplate(typed);
    if (name.empty()) {
      triggerToast(deckboy::core::i18n::format("no template called {1}", {cleanTemplateName(typed)}),
                   ToastKind::Warning);
      return false;
    }
    newShowTemplate_ = name;
    const bool started = requestNewShow(true);
    newShowTemplate_.clear();
    return started;
  }

  // Forgetting takes two presses within a few seconds, of the same template:
  // a template is a show someone built.
  std::string pendingTemplateForget_;
  Uint64 pendingTemplateForgetUntilMs_ = 0;
  bool forgetShowTemplate(const std::string& typed, bool confirmed = false) {
    const std::string name = findShowTemplate(typed);
    if (name.empty()) {
      triggerToast(deckboy::core::i18n::format("no template called {1}", {cleanTemplateName(typed)}),
                   ToastKind::Warning);
      return false;
    }
    const Uint64 now = SDL_GetTicks();
    if (!confirmed && (pendingTemplateForget_ != name || now > pendingTemplateForgetUntilMs_)) {
      pendingTemplateForget_ = name;
      pendingTemplateForgetUntilMs_ = now + 2500;
      triggerToast(deckboy::core::i18n::format("forget the template {1}? press again", {name}),
                   ToastKind::Help, 2500);
      return false;
    }
    pendingTemplateForget_.clear();
    std::error_code ec;
    fs::remove(showTemplateFile(name), ec);
    triggerToast(ec ? std::string("could not remove the template")
                    : deckboy::core::i18n::format("template {1} forgotten", {name}));
    return !ec;
  }

  // NEW's right-click menu: what NEW starts from, each template, and saving
  // this show as one.
  void openNewShowMenu(int mx, int my) {
    contextMenuOpen_ = true;
    contextMenuDeckIdx_ = -1;
    contextMenuCueIdx_ = -1;
    contextMenuAnchor_ = SDL_Point {mx, my};
    contextItems_.clear();
    contextItems_.push_back({"NEW SHOW FROM", {0, 0, 0, 0}, nullptr});
    contextItems_.push_back({haveShowDefaults() ? std::string("  my defaults") : std::string("  factory settings"),
                             {0, 0, 0, 0}, [this]() { requestNewShow(true); }});
    const std::vector<std::string> names = showTemplateNames();
    for (const std::string& name : names) {
      contextItems_.push_back({"  " + name, {0, 0, 0, 0}, [this, name]() { requestNewShowFromTemplate(name); }});
    }
    contextItems_.push_back({"TEMPLATES", {0, 0, 0, 0}, nullptr});
    contextItems_.push_back({"  save this show as a template...", {0, 0, 0, 0}, [this]() {
      openInlineTextEditor("show.template", "Save as template", "Template name", "",
                           [this](const std::string& value) { saveShowTemplate(value); });
    }});
    for (const std::string& name : names) {
      contextItems_.push_back({"  " + deckboy::core::i18n::format("forget {1}", {name}), {0, 0, 0, 0}, [this, name]() { forgetShowTemplate(name); }});
    }
    layoutContextMenu(mx, my);
  }

  // TEMPLATE [LIST] | SAVE <name> | NEW <name> | FORGET <name>
  // NEW, like NEWSHOW, is sent twice within 2.5 s when something is live or
  // unsaved; FORGET is always sent twice.
  void handleTemplateCommand(const std::vector<std::string>& parts) {
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("LIST");
    std::string name;
    for (std::size_t i = 2; i < parts.size(); ++i) name += (name.empty() ? "" : " ") + parts[i];
    if (sub == "LIST") {
      const std::vector<std::string> names = showTemplateNames();
      std::string out = std::to_string(names.size()) + " template" + (names.size() == 1 ? "" : "s");
      for (const std::string& n : names) out += " | " + n;
      remoteCommandDetail_ = out;
      return;
    }
    if (sub == "SAVE" || sub == "NEW" || sub == "FORGET") {
      if (cleanTemplateName(name).empty()) {
        failRemoteCommand("TEMPLATE " + sub + ": give a name");
        return;
      }
      if (sub == "SAVE") {
        if (!saveShowTemplate(name)) failRemoteCommand("TEMPLATE SAVE: could not save");
        else remoteCommandDetail_ = "saved " + cleanTemplateName(name);
        return;
      }
      if (sub == "NEW") {
        if (findShowTemplate(name).empty()) {
          failRemoteCommand("TEMPLATE NEW: no template called " + cleanTemplateName(name));
          return;
        }
        if (!requestNewShowFromTemplate(name)) failRemoteCommand("TEMPLATE NEW: something is live or unsaved -- send it again within 2.5 s");
        else remoteCommandDetail_ = "new show from " + findShowTemplate(name);
        return;
      }
      if (findShowTemplate(name).empty()) {
        failRemoteCommand("TEMPLATE FORGET: no template called " + cleanTemplateName(name));
        return;
      }
      const std::string found = findShowTemplate(name);
      if (!forgetShowTemplate(name)) failRemoteCommand("TEMPLATE FORGET: send it again within 2.5 s to forget it");
      else remoteCommandDetail_ = "forgot " + found;
      return;
    }
    failRemoteCommand("TEMPLATE: LIST | SAVE <name> | NEW <name> | FORGET <name>");
  }
