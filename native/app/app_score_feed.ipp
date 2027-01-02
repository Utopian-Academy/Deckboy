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
  fs::file_time_type scoreFeedFileTime_ {};
  std::uintmax_t scoreFeedFileSize_ = 0;
  struct ScoreFeedRead {
    enum class Result { Updated, Unchanged, Failed };
    Result result = Result::Failed;
    deckboy::scorefeed::Fields fields;
    std::string why;
    fs::file_time_type when {};
    std::uintmax_t size = 0;
  };
  struct ScoreFeedPending {
    std::uint64_t generation = 0;
    double began = 0.0;
    std::future<ScoreFeedRead> read;
  };
  // One in-flight read per source. A lost network drive must neither freeze
  // the show nor prevent the operator switching to another scoreboard.
  std::map<std::string, ScoreFeedPending> scoreFeedPending_;
  std::uint64_t scoreFeedGeneration_ = 0;

  static bool scoreFeedIsUrl(const std::string& source) {
    const std::string lower = toLower(source);
    return lower.rfind("http://", 0) == 0 || lower.rfind("https://", 0) == 0;
  }

  // Runs on a worker, never on the desk's show thread. Both the metadata
  // lookup and the actual file read can wait indefinitely on a lost share.
  static ScoreFeedRead readScoreFeed(const std::string& source, bool url,
                                     fs::file_time_type knownWhen, std::uintmax_t knownSize,
                                     bool haveSnapshot) {
    constexpr std::uintmax_t kLimit = 1048576;
    ScoreFeedRead answer;
    std::string body;
    if (url) {
      const auto got = ::runCaptured({"curl", "-sS", "--fail", "--max-time", "2", "--max-filesize", "1048576", source},
                                     4000);
      if (!got.ok()) {
        answer.why = trim(got.output);
        if (answer.why.size() > 120) answer.why.resize(120);
        if (answer.why.empty()) answer.why = "the address did not answer";
        return answer;
      }
      body = got.output;
    } else {
      std::error_code ec;
      const fs::path path = fs::u8path(source);
      answer.when = fs::last_write_time(path, ec);
      if (ec) {
        answer.why = "no such file";
        return answer;
      }
      answer.size = fs::file_size(path, ec);
      if (ec || answer.size > kLimit) {
        answer.why = "no fields in the file yet";
        return answer;
      }
      if (haveSnapshot && answer.when == knownWhen && answer.size == knownSize) {
        answer.result = ScoreFeedRead::Result::Unchanged;
        return answer;
      }
      std::ifstream in(path, std::ios::binary);
      if (!in) {
        answer.why = "no such file";
        return answer;
      }
      // Read only the measured size plus one byte. Do not parse a truncated
      // prefix of an oversized file, and retry a file that changes as we read.
      body.resize(static_cast<std::size_t>(answer.size) + 1);
      in.read(body.data(), static_cast<std::streamsize>(body.size()));
      if (in.bad() || in.gcount() != static_cast<std::streamsize>(answer.size)) {
        answer.why = "no fields in the file yet";
        return answer;
      }
      body.resize(static_cast<std::size_t>(answer.size));
      const auto afterWhen = fs::last_write_time(path, ec);
      if (ec || afterWhen != answer.when) {
        answer.why = "no fields in the file yet";
        return answer;
      }
      const auto afterSize = fs::file_size(path, ec);
      if (ec || afterSize != answer.size) {
        answer.why = "no fields in the file yet";
        return answer;
      }
    }
    if (body.size() <= kLimit) answer.fields = deckboy::scorefeed::parse(body);
    if (answer.fields.empty()) {
      answer.why = url ? "no fields in what the address sent" : "no fields in the file yet";
    } else {
      answer.result = ScoreFeedRead::Result::Updated;
    }
    return answer;
  }

  // Called every tick.
  void serviceScoreFeed() {
    const std::string& source = project_.scoreFeedSource;
    if (source != scoreFeedReadFrom_) {
      // A new source: what the old one said is not this one's.
      ++scoreFeedGeneration_;
      scoreFeedReadFrom_ = source;
      scoreFeedFields_ = {};
      scoreFeedFileTime_ = {};
      scoreFeedFileSize_ = 0;
      scoreFeedLastOk_ = -1.0;
      scoreFeedNextPoll_ = 0.0;
      scoreFeedState_ = source.empty() ? "off" : "waiting";
    }
    const double now = static_cast<double>(SDL_GetTicks()) / 1000.0;
    // Retire every completed job, including a job from a source just
    // switched off. Its answer is only applicable to the original generation.
    for (auto it = scoreFeedPending_.begin(); it != scoreFeedPending_.end();) {
      if (it->second.read.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        ++it;
        continue;
      }
      const bool current = it->first == source && it->second.generation == scoreFeedGeneration_;
      ScoreFeedRead answer;
      try {
        answer = it->second.read.get();
      } catch (...) {
        answer.why = scoreFeedIsUrl(it->first) ? "the address did not answer" : "no such file";
      }
      it = scoreFeedPending_.erase(it);
      if (!current) continue;
      if (answer.result == ScoreFeedRead::Result::Updated) {
        scoreFeedFields_ = std::move(answer.fields);
        scoreFeedFileTime_ = answer.when;
        scoreFeedFileSize_ = answer.size;
        scoreFeedState_ = "ok";
        scoreFeedLastOk_ = now;
      } else if (answer.result == ScoreFeedRead::Result::Unchanged) {
        scoreFeedState_ = "ok";
      } else if (answer.result == ScoreFeedRead::Result::Failed) {
        // The last complete snapshot stays on air on any read/parse failure.
        scoreFeedState_ = answer.why;
      }
    }
    if (source.empty()) return;
    const bool url = scoreFeedIsUrl(source);
    if (auto pending = scoreFeedPending_.find(source); pending != scoreFeedPending_.end()) {
      if (now - pending->second.began > (url ? 4.0 : 2.0)) {
        scoreFeedState_ = url ? "the address did not answer" : "the drive stopped answering";
      }
      return;
    }
    if (now < scoreFeedNextPoll_) return;
    scoreFeedNextPoll_ = now + (url ? 0.5 : 0.2);
    // A malicious/accidental series of source changes must not leave an
    // unbounded number of workers waiting on dead shares. A finished read
    // makes space again; the desk itself never waits for one.
    if (scoreFeedPending_.size() >= 8) {
      scoreFeedState_ = "the drive stopped answering";
      return;
    }
    const auto when = scoreFeedFileTime_;
    const auto size = scoreFeedFileSize_;
    const bool haveSnapshot = scoreFeedLastOk_ >= 0.0 && scoreFeedState_ == "ok";
    scoreFeedPending_.emplace(source, ScoreFeedPending {
      scoreFeedGeneration_, now, deckboy::core::runDetached([source, url, when, size, haveSnapshot]() {
        return readScoreFeed(source, url, when, size, haveSnapshot);
      })
    });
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
