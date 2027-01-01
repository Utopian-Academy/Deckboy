  // ── THE FACE, YOUR WAY ──────────────────────────────────────────────────
  //
  // The little companion that waits in an empty programme monitor, as the
  // operator likes it (Settings > System > FACE, or FACE over the control
  // port): its eyes, mouth, size, colour and stars, how much it moves, whether
  // it tires over the hours and reacts to being poked, and what it talks
  // about, including lines you write for it. It starts as the familiar face
  // and every setting changes only as much as you change it; START AGAIN puts
  // it all back. Project::face holds it, a desk setting, so a show never
  // brings a face with it and the face never touches playback, routing or an
  // output. The geometry is core/face.hpp's, shared with Pocket, which keeps
  // the familiar face.

  static constexpr int kFaceSettingRows = 12;   // the card's rows, in order (handleFaceSettingsRow)
  static constexpr const char* kFaceEyeNames[] = {"BARS", "DOTS", "WIDE", "SLEEPY"};
  static constexpr const char* kFaceMouthNames[] = {"SMILE", "GRIN", "FLAT", "OH"};
  static constexpr const char* kFaceMotionNames[] = {"STILL", "CALM", "NORMAL", "LIVELY"};
  static constexpr const char* kFaceTalkNames[] = {"TIPS", "YOUR LINES", "BOTH", "QUIET"};
  static constexpr int kFaceSizes[] = {60, 75, 100, 125, 150};

  deckboy::face::Style faceStyle() const {
    static const double kMotion[] = {0.0, 0.5, 1.0, 1.6};
    const auto& f = project_.face;
    deckboy::face::Style s;
    s.eyes = f.eyes;
    s.mouth = f.mouth;
    s.size = f.sizePercent / 100.0;
    s.stars = f.stars;
    s.motion = kMotion[std::clamp(f.motion, 0, 3)];
    return s;
  }

  // Its ink: the theme's (pal.light, the one that reads over the dark empty
  // monitor on every theme), or the colour you picked.
  SDL_Color faceInk() const {
    return project_.face.colour < 0 ? pal.light : lowerThirdColour(project_.face.colour);
  }

  // What it says on turn `turn`, by the Talks about setting, and whether it
  // is one of your lines (said as written, never translated). `tip` is the
  // desk's own line for that turn. Empty: it says nothing this turn.
  std::pair<std::string, bool> faceLineForTurn(int turn, const std::string& tip) const {
    const auto& f = project_.face;
    const auto& mine = f.lines;
    const std::size_t n = mine.size();
    switch (f.talk) {
      case 1:   // your lines alone; none written, nothing said
        return n == 0 ? std::make_pair(std::string(), false)
                      : std::make_pair(mine[static_cast<std::size_t>(turn) % n], true);
      case 2:   // yours and the tips, taking turns
        if (n > 0 && turn % 2 == 1) return {mine[static_cast<std::size_t>(turn / 2) % n], true};
        return {tip, false};
      case 3:
        return {std::string(), false};
      default:
        return {tip, false};
    }
  }

  // The card's value for each row, as drawn.
  std::string faceRowValue(int row) const {
    const auto& f = project_.face;
    switch (row) {
      case 0: return kFaceEyeNames[std::clamp(f.eyes, 0, 3)];
      case 1: return kFaceMouthNames[std::clamp(f.mouth, 0, 3)];
      case 2: return std::to_string(f.sizePercent) + "%";
      case 3: return f.colour < 0 ? std::string("THEME") : std::string();   // a swatch otherwise
      case 4: return f.stars ? "ON" : "OFF";
      case 5: return kFaceMotionNames[std::clamp(f.motion, 0, 3)];
      case 6: return f.moods ? "ON" : "OFF";
      case 7: return f.pokes ? "ON" : "OFF";
      case 8: return kFaceTalkNames[std::clamp(f.talk, 0, 3)];
      case 9: return std::to_string(f.lines.size());
      case 10: return "CLEAR";
      default: return "RESET";
    }
  }

  static const char* faceRowLabel(int row) {
    static const char* kLabels[kFaceSettingRows] = {
      "Eyes", "Mouth", "Size", "Colour", "Stars", "Movement", "Moods", "Pokes",
      "Talks about", "Your lines", "Clear your lines", "Start again"};
    return kLabels[std::clamp(row, 0, kFaceSettingRows - 1)];
  }

  // A click on a row: the choices step round, the lines open a prompt.
  void handleFaceSettingsRow(int row) {
    auto& f = project_.face;
    switch (row) {
      case 0: f.eyes = (f.eyes + 1) % deckboy::face::kEyeStyles; break;
      case 1: f.mouth = (f.mouth + 1) % deckboy::face::kMouthStyles; break;
      case 2: {
        int next = kFaceSizes[0];
        for (int s : kFaceSizes) {
          if (s > f.sizePercent) { next = s; break; }
        }
        f.sizePercent = next;
        break;
      }
      case 3: f.colour = f.colour + 1 >= kLowerThirdColourCount ? -1 : f.colour + 1; break;
      case 4: f.stars = !f.stars; break;
      case 5: f.motion = (f.motion + 1) % 4; break;
      case 6: f.moods = !f.moods; break;
      case 7:
        f.pokes = !f.pokes;
        if (!f.pokes) forgetFacePokes();
        break;
      case 8: f.talk = (f.talk + 1) % 4; break;
      case 9:
        settingsOpen_ = false;
        openInlineTextEditor("settings.face_line", "Add a line", "what Deckboy says, one line at a time", "",
                             [this](const std::string& value) { addFaceLine(value); });
        return;
      case 10: f.lines.clear(); break;
      default: f = Project::FaceSettings {}; forgetFacePokes(); break;
    }
    markProjectDirty();
  }

  // Pokes off, or back to the familiar face: it comes back if it had left.
  void forgetFacePokes() {
    mascotPokes_ = 0;
    mascotPokeAtMs_ = 0;
    mascotFleeStartedMs_ = 0;
    mascotHoldReaction_ = false;
  }

  bool addFaceLine(const std::string& value) {
    std::string line = trim(value);
    for (char& c : line) {
      if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    }
    if (line.empty() || project_.face.lines.size() >= 64) return false;
    if (line.size() > 120) line.resize(120);
    project_.face.lines.push_back(line);
    markProjectDirty();
    return true;
  }

  void handleFaceCommand(const std::vector<std::string>& parts) {
    // FACE [STATUS] | EYES|MOUTH|SIZE|COLOUR|STARS|MOVEMENT|MOODS|POKES|TALK <value>
    //      | LINE ADD <text> | LINE CLEAR | LINES | RESET
    auto& f = project_.face;
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
    const std::string value = parts.size() > 2 ? toUpper(parts[2]) : std::string();
    auto pick = [&](const char* const* names, int count, int& field) {
      for (int i = 0; i < count; ++i) {
        if (value == names[i] || (value == "YOURS" && std::string(names[i]) == "YOUR LINES") ||
            (value == "MINE" && std::string(names[i]) == "YOUR LINES")) {
          field = i;
          return true;
        }
      }
      return false;
    };
    auto onOff = [&](bool& field) {
      if (value != "ON" && value != "OFF") return false;
      field = value == "ON";
      return true;
    };
    bool ok = true;
    if (sub == "STATUS") {
      // nothing to change
    } else if (sub == "EYES") {
      ok = pick(kFaceEyeNames, 4, f.eyes);
    } else if (sub == "MOUTH") {
      ok = pick(kFaceMouthNames, 4, f.mouth);
    } else if (sub == "SIZE") {
      const int n = std::atoi(value.c_str());
      ok = n >= 60 && n <= 150;
      if (ok) f.sizePercent = n;
    } else if (sub == "COLOUR" || sub == "COLOR") {
      if (value == "THEME") {
        f.colour = -1;
      } else {
        ok = false;
        for (int i = 0; i < kLowerThirdColourCount; ++i) {
          if (toLower(value) == lowerThirdColourName(i)) {
            f.colour = i;
            ok = true;
          }
        }
      }
    } else if (sub == "STARS") {
      ok = onOff(f.stars);
    } else if (sub == "MOVEMENT" || sub == "MOTION") {
      ok = pick(kFaceMotionNames, 4, f.motion);
    } else if (sub == "MOODS") {
      ok = onOff(f.moods);
    } else if (sub == "POKES") {
      ok = onOff(f.pokes);
      if (ok && !f.pokes) forgetFacePokes();
    } else if (sub == "TALK") {
      const std::string rest = parts.size() > 2 ? toUpper(joinParts(parts, 2)) : std::string();
      ok = false;
      for (int i = 0; i < 4; ++i) {
        if (rest == kFaceTalkNames[i] || ((rest == "YOURS" || rest == "MINE") && i == 1)) {
          f.talk = i;
          ok = true;
        }
      }
    } else if (sub == "LINE" && value == "ADD" && parts.size() > 3) {
      ok = addFaceLine(joinParts(parts, 3));
    } else if (sub == "LINE" && value == "CLEAR") {
      f.lines.clear();
    } else if (sub == "LINES") {
      std::string out;
      for (std::size_t i = 0; i < f.lines.size(); ++i) out += (i ? " | " : "") + f.lines[i];
      remoteCommandDetail_ = out.empty() ? "none" : out;
      return;
    } else if (sub == "RESET") {
      f = Project::FaceSettings {};
      forgetFacePokes();
    } else {
      ok = false;
    }
    if (!ok) {
      failRemoteCommand("STATUS | EYES BARS|DOTS|WIDE|SLEEPY | MOUTH SMILE|GRIN|FLAT|OH | SIZE 60-150 | "
                        "COLOUR THEME|<name> | STARS ON|OFF | MOVEMENT STILL|CALM|NORMAL|LIVELY | MOODS ON|OFF | "
                        "POKES ON|OFF | TALK TIPS|YOURS|BOTH|QUIET | LINE ADD <text> | LINE CLEAR | LINES | RESET");
      return;
    }
    if (sub != "STATUS") markProjectDirty();
    remoteCommandDetail_ =
      std::string(f.familiar() ? "familiar" : "yours") + " eyes=" + toLower(kFaceEyeNames[f.eyes]) +
      " mouth=" + toLower(kFaceMouthNames[f.mouth]) + " size=" + std::to_string(f.sizePercent) +
      " colour=" + (f.colour < 0 ? std::string("theme") : std::string(lowerThirdColourName(f.colour))) +
      " stars=" + (f.stars ? "on" : "off") + " movement=" + toLower(kFaceMotionNames[f.motion]) +
      " moods=" + (f.moods ? "on" : "off") + " pokes=" + (f.pokes ? "on" : "off") +
      " talk=" + (f.talk == 1 ? std::string("yours") : toLower(kFaceTalkNames[f.talk])) +
      " lines=" + std::to_string(f.lines.size());
  }
