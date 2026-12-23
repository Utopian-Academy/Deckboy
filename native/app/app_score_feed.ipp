  // ── THE SCOREBOARD'S DATA: LIVE SCORES IN THE LOWER THIRDS ──────────────
  //
  // A scoreboard OCR tool (OSO, ScoreSight), a scoring console's software or
  // a script keeps a small document up to date with the clock, the scores and
  // the fouls: as a file, or on a web address. Deckboy reads it (a file when it
  // changes, an http(s) address twice a second, on a worker) into named fields
  // (core/score_feed.hpp), and any text cue or lower third whose words hold
  // {{Home Score}}, {{Clock}} and so on shows the current values on air.
  //
  // Nothing is pushed INTO Deckboy over the web: the control port refuses web
  // requests on purpose (app_network.ipp), and a page that could post scores
  // could post anything. Fields can also be set one at a time over the control
  // port (SCOREFEED SET), which is how a simulated scoreboard is driven.
  //
  // Remote: SCOREFEED [STATUS] | FILE <path> | URL <http(s)://...> | OFF |
  //         SET <field> <value> | CLEAR | FIELDS | TEXT (the selected cue's words, filled)

  deckboy::scorefeed::Fields scoreFeedFields_;        // what the source last said
  deckboy::scorefeed::Fields scoreFeedManual_;        // SCOREFEED SET, over the source
  std::string scoreFeedState_ = "off";                // for STATUS: off, ok, waiting, or why it failed
  std::string scoreFeedReadFrom_;                     // the source the fields came from
  double scoreFeedNextPoll_ = 0.0;
  double scoreFeedLastOk_ = -1.0;
  std::filesystem::file_time_type scoreFeedFileTime_ {};
  std::uintmax_t scoreFeedFileSize_ = 0;
  std::future<std::pair<bool, std::string>> scoreFeedFetch_;

  static bool scoreFeedIsUrl(const std::string& source) {
    const std::string lower = toLower(source);
    return lower.rfind("http://", 0) == 0 || lower.rfind("https://", 0) == 0;
  }

  // Called every tick.
  void serviceScoreFeed() {
    const std::string& source = project_.scoreFeedSource;
    if (source != scoreFeedReadFrom_) {
      // A new source: what the old one said is not this one's.
      scoreFeedReadFrom_ = source;
      scoreFeedFields_ = {};
      scoreFeedFileTime_ = {};
      scoreFeedFileSize_ = 0;
      scoreFeedLastOk_ = -1.0;
      scoreFeedNextPoll_ = 0.0;
      scoreFeedState_ = source.empty() ? "off" : "waiting";
    }
    if (source.empty()) return;
    const double now = static_cast<double>(SDL_GetTicks()) / 1000.0;
    if (scoreFeedIsUrl(source)) {
      if (scoreFeedFetch_.valid()) {
        if (scoreFeedFetch_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        const auto [ok, body] = scoreFeedFetch_.get();
        if (ok) {
          auto fields = deckboy::scorefeed::parse(body);
          if (fields.empty()) {
            scoreFeedState_ = "no fields in what the address sent";
          } else {
            scoreFeedFields_ = std::move(fields);
            scoreFeedState_ = "ok";
            scoreFeedLastOk_ = now;
          }
        } else {
          scoreFeedState_ = body.empty() ? "the address did not answer" : body;
        }
      }
      if (now < scoreFeedNextPoll_) return;
      scoreFeedNextPoll_ = now + 0.5;
      const std::string url = source;
      scoreFeedFetch_ = std::async(std::launch::async, [url]() -> std::pair<bool, std::string> {
        // A two-second limit: a scoreboard that stops answering must not
        // hold the next read back, and the last good values stay on air.
        const auto got = ::runCaptured({"curl", "-sS", "--fail", "--max-time", "2", "--max-filesize", "1048576", url},
                                       4000);
        if (got.ok()) return {true, got.output};
        std::string why = trim(got.output);
        if (why.size() > 120) why.resize(120);
        return {false, why};
      });
      return;
    }
    // A file: read again when it changes (its time or size), checked five
    // times a second.
    if (now < scoreFeedNextPoll_) return;
    scoreFeedNextPoll_ = now + 0.2;
    std::error_code ec;
    const std::filesystem::path path(source);
    const auto when = std::filesystem::last_write_time(path, ec);
    if (ec) {
      scoreFeedState_ = "no such file";
      return;
    }
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) return;
    if (when == scoreFeedFileTime_ && size == scoreFeedFileSize_ && scoreFeedLastOk_ >= 0.0) return;
    std::ifstream in(path, std::ios::binary);
    std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (body.size() > 1048576) body.resize(1048576);
    auto fields = deckboy::scorefeed::parse(body);
    // A file caught half-written reads as nothing: keep the last values and
    // look again next time rather than blanking the scores on air.
    if (fields.empty()) {
      if (scoreFeedLastOk_ < 0.0) scoreFeedState_ = "no fields in the file yet";
      return;
    }
    scoreFeedFileTime_ = when;
    scoreFeedFileSize_ = size;
    scoreFeedFields_ = std::move(fields);
    scoreFeedState_ = "ok";
    scoreFeedLastOk_ = now;
  }

  // The fields a text cue's words are filled from: the source's, with any set
  // by hand (SCOREFEED SET) on top.
  deckboy::scorefeed::Fields scoreFeedAllFields() const {
    deckboy::scorefeed::Fields all = scoreFeedFields_;
    for (const auto& [key, value] : scoreFeedManual_.values) {
      all.values[key] = value;
      if (!all.names.count(key)) all.names[key] = scoreFeedManual_.names.at(key);
    }
    return all;
  }

  // A text cue's or lower third's words as they go on air.
  std::string scoreFeedExpand(const std::string& text) const {
    if (!deckboy::scorefeed::hasPlaceholders(text)) return text;
    return deckboy::scorefeed::expand(text, scoreFeedAllFields());
  }

  std::string scoreFeedStatusText() const {
    std::string out = "source=" + (project_.scoreFeedSource.empty() ? std::string("none") : project_.scoreFeedSource) +
                      " state=" + scoreFeedState_;
    const auto all = scoreFeedAllFields();
    out += " fields=" + std::to_string(all.values.size());
    if (scoreFeedLastOk_ >= 0.0) {
      char age[48];
      std::snprintf(age, sizeof age, " age=%.1fs", static_cast<double>(SDL_GetTicks()) / 1000.0 - scoreFeedLastOk_);
      out += age;
    }
    return out;
  }

  void handleScoreFeedCommand(const std::vector<std::string>& parts) {
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
    if (sub == "STATUS") {
      remoteCommandDetail_ = scoreFeedStatusText();
      return;
    }
    if (sub == "FILE" || sub == "URL") {
      const std::string where = parts.size() > 2 ? trim(joinParts(parts, 2)) : std::string();
      if (where.empty() || (sub == "URL") != scoreFeedIsUrl(where)) {
        failRemoteCommand(sub == "URL" ? "URL: an http:// or https:// address"
                                       : "FILE: a file path");
        return;
      }
      project_.scoreFeedSource = where;
      markProjectDirty();
      remoteCommandDetail_ = scoreFeedStatusText();
      return;
    }
    if (sub == "OFF") {
      project_.scoreFeedSource.clear();
      markProjectDirty();
      remoteCommandDetail_ = scoreFeedStatusText();
      return;
    }
    if (sub == "SET") {
      // SET <field> <value>: the field's name is one word (Home_Score and
      // HomeScore both match {{Home Score}}); the rest is the value.
      if (parts.size() < 3) {
        failRemoteCommand("SET: a field name and a value");
        return;
      }
      const std::string value = parts.size() > 3 ? joinParts(parts, 3) : std::string();
      scoreFeedManual_.set(parts[2], value);
      remoteCommandDetail_ = parts[2] + "=" + value;
      return;
    }
    if (sub == "CLEAR") {
      scoreFeedManual_ = {};
      remoteCommandDetail_ = scoreFeedStatusText();
      return;
    }
    if (sub == "FIELDS") {
      const auto all = scoreFeedAllFields();
      std::string out;
      for (const auto& [key, value] : all.values) {
        if (out.size() > 3000) { out += " | ..."; break; }
        out += (out.empty() ? "" : " | ") + all.names.at(key) + "=" + value;
      }
      remoteCommandDetail_ = out.empty() ? "none" : out;
      return;
    }
    if (sub == "TEXT") {
      // The selected cue's words as they go on air now.
      const Cue* cue = selectedCueMutable();
      if (cue == nullptr) {
        failRemoteCommand("no cue selected");
        return;
      }
      std::string text = scoreFeedExpand(cue->textBody);
      std::replace(text.begin(), text.end(), '\n', '|');
      remoteCommandDetail_ = text;
      return;
    }
    failRemoteCommand("STATUS | FILE <path> | URL <address> | OFF | SET <field> <value> | CLEAR | FIELDS | TEXT");
  }
