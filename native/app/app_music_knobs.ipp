// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// app_music_knobs.ipp -- THE PATTERN TURNS A KNOB, on the desk.
//
// Big Tex 2026-12-22: "more useful. Think like renoise maybe", and a mixer whose
// effects can move with the song. A channel gives one of its eight letters
// (J M N U V W Y Z) to a knob; that letter in its effect column, with 00-FF,
// turns it on that row (core/music_tracker.hpp, KnobLink; the engine and the
// mixer do the turning). Here: a right-click on a knob to give it a letter,
// the letter and the moving value on the knob, turning one with EDIT on while
// the song plays to write it down, Ctrl+I to slide from one value to another,
// and the words on the wire (MUSIC KNOB, MUSIC SLIDE).
//
// Included inside class App, after app_music_mixer.ipp.

  // Where the pattern has every letter at the moment that is heard, -1 for
  // one it has not touched: read once a frame.
  std::array<std::array<double, deckboy::music::kKnobLetterCount>, deckboy::music::kMaxChannels> musicKnobNow_ {};
  void musicReadKnobs() {
    auto& live = deckboy::music::Live::get();
    std::lock_guard<std::mutex> lock(live.mutex());
    const double t = live.heardTime(SDL_GetTicks());
    for (std::size_t ch = 0; ch < musicKnobNow_.size(); ++ch) {
      for (std::size_t k = 0; k < musicKnobNow_[ch].size(); ++k) {
        musicKnobNow_[ch][k] = live.engine().playing() ? live.engine().knobValue(static_cast<int>(ch), static_cast<int>(k), t) : -1.0;
      }
    }
  }

  // The knob a button of the panel is, and the channel its letter would be
  // in: its own, or the cursor's for one that is no channel's.
  bool musicKnobOf(int code, int value, deckboy::music::KnobLink& link, int& ch) {
    using namespace deckboy::music;
    link = KnobLink {};
    ch = musicCh_;
    const auto strip = [&](StripRef ref) {
      link.where = ref.kind;
      if (ref.kind == StripRef::Channel) ch = ref.which;
      else link.which = ref.which;
    };
    switch (code) {
      case kMbMixKnob:
        strip(musicStrip_);
        link.slot = value >> 3;
        link.param = (value & 7) == 7 ? 0 : (value & 3) + 1;
        return true;
      case kMbMixGain: strip(musicStrip_); return true;
      case kMbMixFader: strip(StripRef {value >> 8, value & 0xFF}); return true;
      case kMbMixSend: case kMbMixFeed:
        ch = code == kMbMixFeed ? value >> 2 : musicStrip_.which;
        link.param = (value & 3) + 1;
        return true;
      case kMbPicKnob:
        if (musicStrip_.kind != StripRef::Channel) return false;
        ch = musicStrip_.which;
        link.where = KnobLink::Picture;
        link.slot = value >> 3;
        link.param = (value & 7) == 7 ? 0 : (value & 7) + 1;
        return true;
      case kMbInstKnob:
        link.where = KnobLink::Instrument;
        link.which = musicInst_ - 1;
        link.param = value;
        return true;
      default: return false;
    }
  }
  // The letter a knob has, and in which channel: a channel's own knob has it
  // there; for another's, the cursor's channel is looked at first.
  char musicLetterOf(const deckboy::music::KnobLink& link, int& ch) {
    using namespace deckboy::music;
    const auto& all = musicSong().channels;
    const bool own = link.where == KnobLink::Sound || link.where == KnobLink::Picture;
    const int n = static_cast<int>(all.size());
    for (int k = 0; k < (own ? 1 : n); ++k) {
      const int at = (ch + k) % std::max(1, n);
      if (at >= n) break;
      for (const KnobLink& o : all[static_cast<std::size_t>(at)].knobs) {
        if (o.sameKnob(link)) {
          ch = at;
          return o.letter;
        }
      }
    }
    return 0;
  }
  // The tag on a knob, "J", or "3J" for one another channel turns; and where
  // the pattern has it, 0-1, or -1.
  std::string musicKnobTag(int code, int value, double& now) {
    deckboy::music::KnobLink link;
    int ch = 0;
    now = -1.0;
    if (!musicKnobOf(code, value, link, ch)) return {};
    const char letter = musicLetterOf(link, ch);
    if (!letter) return {};
    now = musicKnobNow_[static_cast<std::size_t>(ch)][static_cast<std::size_t>(deckboy::music::knobLetterIndex(deckboy::music::fxIndex(letter)))];
    const bool own = link.where == deckboy::music::KnobLink::Sound || link.where == deckboy::music::KnobLink::Picture;
    return (own ? std::string() : std::to_string(ch + 1)) + letter;
  }
  static double musicKnobDb(double v) {
    return v <= 0.0 ? deckboy::music::kStripOffDb : std::max(deckboy::music::kStripOffDb, 20.0 * std::log10(deckboy::music::knobGain(v)));
  }

  bool musicKnobExists(const deckboy::music::KnobLink& k, int ch) {
    using namespace deckboy::music;
    auto& s = musicSong();
    if (k.where == KnobLink::Instrument) {
      const auto plugin = musicInstrumentPlugin(k.which + 1);
      return plugin && k.param < static_cast<int>(plugin->instance().parameters().size());
    }
    if (k.where == KnobLink::Picture) return k.slot < static_cast<int>(s.channels[static_cast<std::size_t>(ch)].picture.size());
    const Strip* strip = stripAt(s, StripRef {k.where, k.where == KnobLink::Sound ? ch : k.which});
    if (!strip) return false;
    return k.slot >= 0 ? k.slot < static_cast<int>(strip->fx.size()) : k.param <= static_cast<int>(s.sends.size());
  }
  // What it is called on the desk: "Low pass: AMOUNT", "S1 Echo: GAIN dB".
  std::string musicKnobLinkName(const deckboy::music::KnobLink& k, int ch) {
    using namespace deckboy::music;
    const auto tr = [](const char* text) { return std::string(deckboy::core::i18n::translate(text ? text : "")); };
    if (!musicKnobExists(k, ch)) return knobTarget(k);
    auto& s = musicSong();
    if (k.where == KnobLink::Instrument) {
      const auto plugin = musicInstrumentPlugin(k.which + 1);
      return hex2(k.which + 1) + ": " + plugin->instance().parameters()[static_cast<std::size_t>(k.param)].name;
    }
    if (k.where == KnobLink::Picture) {
      const auto& fx = s.channels[static_cast<std::size_t>(ch)].picture[static_cast<std::size_t>(k.slot)];
      return tr(deckboy::effects::cueEffectLabel(fx.kind)) + ": " + (k.param == 0 ? tr("AMOUNT") : tr(deckboy::effects::cueEffectParamLabelFor(fx, k.param - 1)));
    }
    const StripRef ref {k.where, k.where == KnobLink::Sound ? ch : k.which};
    const std::string who = k.where == KnobLink::Sound ? std::string() : musicStripName(ref) + ": ";
    if (k.slot < 0) return who + (k.param == 0 ? tr("GAIN dB") : "> " + musicStripName(StripRef {StripRef::Send, k.param - 1}));
    const auto& fx = stripAt(s, ref)->fx[static_cast<std::size_t>(k.slot)];
    const std::string name = fx.kind == deckboy::audiofx::AudioEffectKind::Plugin ? audioPluginSlotLabel(fx) : tr(deckboy::audiofx::audioEffectLabel(fx.kind));
    return who + name + ": " + (k.param == 0 ? tr("AMOUNT") : tr(musicKnobName(ref, k.slot, fx, k.param - 1).c_str()));
  }

  void musicGiveLetter(int ch, char letter, const deckboy::music::KnobLink* to) {
    pushUndoSnapshot();
    deckboy::music::setKnob(musicSong().channels[static_cast<std::size_t>(ch)], letter, to);
    musicChanged();
  }

  // The right button on a knob: which letter turns it. True when it was one.
  bool musicKnobMenu(int code, int value, const SDL_Rect& anchor) {
    using namespace deckboy::music;
    KnobLink link;
    int ch = 0;
    if (!musicKnobOf(code, value, link, ch) || !musicKnobExists(link, ch)) return false;
    const char has = musicLetterOf(link, ch);
    std::vector<std::pair<std::string, std::string>> choices {{"-", deckboy::core::i18n::translate("none")}};
    for (const char* l = kKnobLetters; *l; ++l) {
      const KnobLink* taken = knobAt(musicSong().channels[static_cast<std::size_t>(ch)], *l);
      choices.emplace_back(std::string(1, *l), std::string(1, *l) + "xx" + (taken ? "   " + musicKnobLinkName(*taken, ch) : std::string()));
    }
    openDropdown("tracker.music.knob", anchor, choices, has ? std::string(1, has) : "-", [this, ch, link, has](const std::string& pick) {
      if (ch >= musicSong().channelCount() || pick.empty()) return;
      if (pick == "-") {
        if (has) musicGiveLetter(ch, has, nullptr);
        return;
      }
      pushUndoSnapshot();
      auto& channel = musicSong().channels[static_cast<std::size_t>(ch)];
      if (has) deckboy::music::setKnob(channel, has, nullptr);   // one letter a knob
      deckboy::music::setKnob(channel, pick[0], &link);
      musicChanged();
      triggerToastTranslated(std::to_string(ch + 1) + "  " + pick + "xx: " + musicKnobLinkName(link, ch), ToastKind::Help, kToastReadableMs);
    });
    return true;
  }

  // A knob was turned by hand, to `v` as the pattern would write it. The
  // pattern lets go of it; and with EDIT on and the song playing, it is
  // written down on the row that is heard, over no other effect.
  void musicKnobTurned(int code, int value, double v) {
    using namespace deckboy::music;
    KnobLink link;
    int ch = 0;
    if (!musicKnobOf(code, value, link, ch)) return;
    const char letter = musicLetterOf(link, ch);
    if (!letter) return;
    const int fx = fxIndex(letter);
    Engine::RowAt at;
    bool heard = false;
    {
      auto& live = Live::get();
      std::lock_guard<std::mutex> lock(live.mutex());
      live.engine().releaseKnob(ch, knobLetterIndex(fx));
      heard = musicEdit_ && live.engine().playing() && live.engine().rowAt(live.heardTime(SDL_GetTicks()), at);
    }
    auto& s = musicSong();
    if (!heard || at.pattern >= static_cast<int>(s.patterns.size()) || at.row >= static_cast<int>(s.patterns[static_cast<std::size_t>(at.pattern)].rows.size())) return;
    Cell& c = s.patterns[static_cast<std::size_t>(at.pattern)].rows[static_cast<std::size_t>(at.row)][static_cast<std::size_t>(ch)];
    if (c.fx >= 0 && knobLetterIndex(c.fx) < 0) return;
    c.fx = fx;
    c.param = std::clamp(static_cast<int>(std::lround(v * 255.0)), 0, 255);
    musicChanged();
  }

  // From one value to another: in each column the first and the last cell of
  // these rows that have the same effect, and the rows between them filled in,
  // over no other effect. How many cells were written.
  int musicSlide(int pattern, int r0, int r1, int c0, int c1) {
    using namespace deckboy::music;
    auto& s = musicSong();
    if (pattern < 0 || pattern >= static_cast<int>(s.patterns.size())) return 0;
    Pattern next = s.patterns[static_cast<std::size_t>(pattern)];
    r1 = std::min(r1, static_cast<int>(next.rows.size()) - 1);
    c1 = std::min(c1, s.channelCount() - 1);
    int written = 0;
    for (int c = std::max(0, c0); c <= c1; ++c) {
      const auto cell = [&](int r) -> Cell& { return next.rows[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)]; };
      int first = std::max(0, r0), last = r1;
      while (first <= last && cell(first).fx < 0) ++first;
      while (last > first && cell(last).fx != cell(first).fx) --last;
      if (last <= first) continue;
      const Cell from = cell(first), to = cell(last);
      for (int r = first + 1; r < last; ++r) {
        Cell& now = cell(r);
        if (now.fx >= 0 && now.fx != from.fx) continue;
        now.fx = from.fx;
        now.param = from.param + static_cast<int>(std::lround(static_cast<double>(to.param - from.param) * (r - first) / (last - first)));
        ++written;
      }
    }
    if (!written) return 0;
    pushUndoSnapshot();
    s.patterns[static_cast<std::size_t>(pattern)] = std::move(next);
    musicChanged();
    return written;
  }

  // Where each slot of a chain of n is after one is taken out, or moved.
  static std::vector<int> musicWithout(std::size_t n, int gone) {
    std::vector<int> to;
    for (int i = 0; i < static_cast<int>(n); ++i) to.push_back(i == gone ? -1 : i > gone ? i - 1 : i);
    return to;
  }
  static std::vector<int> musicMoved(std::size_t n, int from, int at) {
    std::vector<int> order;
    for (int i = 0; i < static_cast<int>(n); ++i) order.push_back(i);
    order.erase(order.begin() + from);
    order.insert(order.begin() + at, from);
    std::vector<int> to(n);
    for (std::size_t i = 0; i < n; ++i) to[static_cast<std::size_t>(order[i])] = static_cast<int>(i);
    return to;
  }

  // MUSIC KNOB <1-10> [<letter> <knob>|OFF | CLEAR]; MUSIC SLIDE <pattern> <row> <row> <channel>.
  void musicKnobCommand(const std::vector<std::string>& parts) {
    using namespace deckboy::music;
    auto& s = musicSong();
    const auto word = [&](std::size_t i) { return i < parts.size() ? deckboy::music::detail::upper(parts[i]) : std::string(); };
    const int ch = std::atoi(word(2).c_str()) - 1;
    if (ch < 0 || ch >= s.channelCount()) {
      failRemoteCommand("MUSIC KNOB: a channel, 1-" + std::to_string(s.channelCount()));
      return;
    }
    Channel& channel = s.channels[static_cast<std::size_t>(ch)];
    if (word(3) == "CLEAR") {
      pushUndoSnapshot();
      channel.knobs.clear();
      musicChanged();
    } else if (parts.size() > 3) {
      const char letter = word(3).size() == 1 ? word(3)[0] : '?';
      KnobLink link;
      if (knobLetterIndex(fxIndex(letter)) < 0) {
        failRemoteCommand("MUSIC KNOB: J M N U V W Y Z");
        return;
      }
      if (word(4) == "OFF") {
        musicGiveLetter(ch, letter, nullptr);
      } else if (parts.size() == 5) {
        musicSyncMixer();   // a plugin instrument's controls are known once it is open
        if (!parseKnobTarget(parts[4], link) || !musicKnobExists(link, ch)) {
          failRemoteCommand("MUSIC KNOB: fx<n>.amount|a-d, pic<n>.amount|a-f, gain, send<n>, s<n>.gain, master.gain, inst<nn>.<n>");
          return;
        }
        musicGiveLetter(ch, letter, &link);
      } else {
        failRemoteCommand("MUSIC KNOB <channel> <letter> <knob>|OFF | CLEAR");
        return;
      }
    }
    musicReadKnobs();
    remoteCommandDetail_ = "channel " + std::to_string(ch + 1) + " knobs";
    for (const KnobLink& k : channel.knobs) {
      const double now = musicKnobNow_[static_cast<std::size_t>(ch)][static_cast<std::size_t>(knobLetterIndex(fxIndex(k.letter)))];
      remoteCommandDetail_ += std::string("; ") + k.letter + ":" + knobTarget(k) + (now >= 0.0 ? "=" + hex2(static_cast<int>(std::lround(now * 255.0))) : std::string());
    }
    if (channel.knobs.empty()) remoteCommandDetail_ += ": none";
  }
  void musicSlideCommand(const std::vector<std::string>& parts) {
    const auto num = [&](std::size_t i, int base) {
      if (i >= parts.size()) return -1;
      char* end = nullptr;
      const long v = std::strtol(parts[i].c_str(), &end, base);
      return *end || end == parts[i].c_str() || v < 0 || v > 255 ? -1 : static_cast<int>(v);
    };
    const int p = num(2, 16), a = num(3, 16), b = num(4, 16), ch = num(5, 10);
    if (p < 0 || p >= static_cast<int>(musicSong().patterns.size()) || a < 0 || b <= a || ch < 1 || ch > musicSong().channelCount()) {
      failRemoteCommand("MUSIC SLIDE <pattern> <first row> <last row> <channel>");
      return;
    }
    const int written = musicSlide(p, a, b, ch - 1, ch - 1);
    if (!written) {
      failRemoteCommand("to slide, the first and the last row need the same effect");
      return;
    }
    remoteCommandDetail_ = std::to_string(written) + " rows written";
  }
