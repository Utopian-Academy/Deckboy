// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// app_music_mixer.ipp -- THE TRACKER'S MIX on the desk: the effects on a
// channel, on a send and on the master, their faders, and the plugins in them.
//
// Big Tex 2026-12-22: "get the audio side of the tracker working with vsts, and
// more useful. Think like renoise maybe". The sound is core/music_mixer.hpp's;
// the plugins are kept open by platform/music_rack.hpp; this is the panel under
// the pattern (FX in the pattern's bar) and the mixer (MIX), the words on the wire (MUSIC FX,
// GAIN, PAN, SEND, SENDS, VIEW) and the once-a-frame hand-over of an edited mix.
//
// Included inside class App, after app_music_tracker.ipp.

  // The pattern alone; with the channel's effects under it; or the mixer in
  // the pattern's place.
  enum class MusicView { Pattern, Fx, Mix };
  MusicView musicView_ = MusicView::Pattern;
  deckboy::music::StripRef musicStrip_ {deckboy::music::StripRef::Channel, 0};
  bool musicStripFollows_ = true;    // the panel shows the cursor's channel
  bool musicChainPicture_ = false;   // the panel shows the channel's picture effects, not its sound's
  std::unique_ptr<deckboy::music::PluginRack> musicRack_;
  // The mix the engine was last given. Only its strips: notes do not matter.
  std::vector<deckboy::music::Strip> musicMixStrips_;
  std::vector<deckboy::music::SendTrack> musicMixSends_;
  deckboy::music::Strip musicMixMaster_;
  std::vector<std::pair<std::string, std::string>> musicMixInstruments_;   // a plugin and its settings, by instrument
  std::vector<std::vector<deckboy::music::KnobLink>> musicMixKnobs_;        // the letters, by channel
  int musicKnobDrag_ = 0;            // the button code of a knob being dragged

  // ---- the hand-over ---------------------------------------------------------
  // An edited mix reaches the engine here, once a frame, before the song's
  // lock is taken: opening a plugin can take a second, and an output drawing
  // the song's picture must not wait for it.
  void musicSyncMixer() {
    using namespace deckboy::music;
    Song& s = musicSong();
    if (!musicRack_) {
      if (!s.mixed() && !s.plugged() && !s.linked()) return;
      musicRack_ = std::make_unique<PluginRack>(48000.0, false);
    }
    auto& mixer = Live::get().engine().mixer();
    mixer.collect();
    const bool moved = musicRack_->latencyMoved();
    bool same = !moved && musicMixStrips_.size() == s.channels.size() && musicMixSends_ == s.sends && musicMixMaster_ == s.master;
    for (std::size_t c = 0; same && c < s.channels.size(); ++c) same = musicMixStrips_[c] == s.channels[c].strip;
    same = same && musicMixKnobs_.size() == s.channels.size();
    for (std::size_t c = 0; same && c < s.channels.size(); ++c) same = musicMixKnobs_[c] == s.channels[c].knobs;
    same = same && musicMixInstruments_.size() == s.instruments.size();
    for (std::size_t i = 0; same && i < s.instruments.size(); ++i) {
      same = musicMixInstruments_[i].first == s.instruments[i].plugin && musicMixInstruments_[i].second == s.instruments[i].pluginState;
    }
    // A plugin the last build was still waiting on has finished opening (or
    // failed): build again to take it in.
    if (!same || musicRack_->opened()) {
      mixer.setRig(musicRack_->build(s));
      musicMixInstruments_.clear();
      for (const Instrument& i : s.instruments) musicMixInstruments_.emplace_back(i.plugin, i.pluginState);
      musicMixStrips_.clear();
      musicMixKnobs_.clear();
      for (const Channel& c : s.channels) {
        musicMixStrips_.push_back(c.strip);
        musicMixKnobs_.push_back(c.knobs);
      }
      musicMixSends_ = s.sends;
      musicMixMaster_ = s.master;
    }
    musicPluginsOpened();
    for (const std::string& id : musicRack_->takeMissing()) {
      const std::size_t slash = id.find_last_of("/\\");
      triggerToast("plugin not installed here: " + (slash == std::string::npos ? id : id.substr(slash + 1)),
                   ToastKind::Warning, kToastReadableMs);
    }
    for (const auto& [name, state] : musicRack_->takeFailed()) {
      const char* const why = state == PluginRack::State::Crashed ? "{1} crashed: the song plays on without it"
                                                                 : "{1} is too slow here: the song plays on without it";
      triggerToastTranslated(deckboy::core::i18n::format(why, {name}), ToastKind::Warning, kToastReadableMs);
    }
  }

  // What was asked of a plugin before it had opened, done now that it has.
  struct MusicWaitingControl {   // MUSIC FX PARAM and MUSIC INST PARAM
    deckboy::music::StripRef ref;
    int slot = 0;
    std::string id, control;
    double value = 0.0;
  };
  std::vector<MusicWaitingControl> musicWaitingControls_;
  struct MusicNewInstrument {    // whether it is an instrument at all shows once it is open
    int n = 0;
    std::string id;
    bool added = false;
    std::string was, wasState;   // what played it before
  };
  std::vector<MusicNewInstrument> musicNewInstruments_;

  // The plugin a slot of a song names; empty when there is none, or no slot.
  static std::string musicPluginAt(deckboy::music::Song& s, deckboy::music::StripRef ref, int slot) {
    using namespace deckboy::music;
    if (ref.kind == StripRef::Instrument) {
      const Instrument* I = s.instrument(ref.which + 1);
      return I ? I->plugin : std::string();
    }
    const Strip* strip = stripAt(s, ref);
    if (!strip || slot < 0 || slot >= static_cast<int>(strip->fx.size())) return {};
    const auto& fx = strip->fx[static_cast<std::size_t>(slot)];
    return fx.kind == deckboy::audiofx::AudioEffectKind::Plugin ? fx.pluginId : std::string();
  }

  // One control of an open plugin, by its number or its name, 0-1. One of the
  // four on a slot's panel moves its knob there; any other goes to the plugin
  // and is kept in its settings. The control's own name, or empty.
  static std::string musicTurnControl(deckboy::music::RackPlugin& plugin, deckboy::audiofx::AudioEffect* fx, const std::string& control, double value) {
    auto& instance = plugin.instance();
    const auto& all = instance.parameters();
    for (std::size_t i = 0; i < all.size(); ++i) {
      if (deckboy::music::detail::lower(all[i].name) != control && std::to_string(i + 1) != control) continue;
      const auto mapped = deckboy::music::mappedParameters(instance);
      for (std::size_t k = 0; fx && k < mapped.size(); ++k) {
        if (mapped[k].id == all[i].id) musicKnob(*fx, static_cast<int>(k)) = static_cast<float>(value);
      }
      plugin.set(all[i].id, value);
      return all[i].name;
    }
    return {};
  }

  // In a rack whose plugins have opened: the controls waiting for them. True
  // when one was turned. Those whose slot has another plugin by now are dropped.
  static bool musicTurnWaiting(std::vector<MusicWaitingControl>& waiting, deckboy::music::Song& s, deckboy::music::PluginRack& rack) {
    using namespace deckboy::music;
    bool turned = false;
    std::erase_if(waiting, [&](const MusicWaitingControl& w) {
      if (musicPluginAt(s, w.ref, w.slot) != w.id) return true;
      const auto state = rack.state(w.ref, w.slot);
      if (state != PluginRack::State::Running) return state != PluginRack::State::Loading;
      Strip* strip = w.ref.kind == StripRef::Instrument ? nullptr : stripAt(s, w.ref);
      turned |= !musicTurnControl(*rack.plugin(w.ref, w.slot), strip ? &strip->fx[static_cast<std::size_t>(w.slot)] : nullptr, w.control, w.value).empty();
      return true;
    });
    return turned;
  }

  void musicPluginsOpened() {
    using namespace deckboy::music;
    using State = PluginRack::State;
    Song& s = musicSong();
    if (!musicWaitingControls_.empty() && musicTurnWaiting(musicWaitingControls_, s, *musicRack_)) {
      musicCapturePlugins();
      musicChanged();
    }
    // A plugin chosen for an instrument that turns out to be an effect, or not
    // to open: the instrument is as it was, or gone again if it was made for it.
    for (std::size_t i = 0; i < musicNewInstruments_.size();) {
      const MusicNewInstrument want = musicNewInstruments_[i];
      Instrument* const I = s.instrument(want.n) ? &s.instruments[static_cast<std::size_t>(want.n - 1)] : nullptr;
      const State state = I && I->plugin == want.id ? musicInstrumentState(want.n) : State::Empty;
      if (state == State::Loading) {
        ++i;
        continue;
      }
      musicNewInstruments_.erase(musicNewInstruments_.begin() + static_cast<std::ptrdiff_t>(i));
      const bool effect = state == State::Running && !musicInstrumentPlugin(want.n)->instance().descriptor().isInstrument;
      if (state == State::Running && !effect) {
        if (I->name == musicPluginShortName(want.id)) I->name = musicInstrumentPlugin(want.n)->instance().descriptor().name.substr(0, 16);
        continue;
      }
      if (!effect && state != State::Missing) continue;   // it is another song's, or another plugin's by now
      if (effect) musicEffectPlugins_.insert(want.id);
      if (want.added && want.n == static_cast<int>(s.instruments.size())) {
        s.instruments.pop_back();
        musicInst_ = std::clamp(musicInst_, 1, std::max(1, static_cast<int>(s.instruments.size())));
      } else {
        I->plugin = want.was;
        I->pluginState = want.wasState;
      }
      musicChanged();
      triggerToast(effect ? "that plugin is an effect: add it to a channel" : "could not load that plugin", ToastKind::Warning, kToastReadableMs);
    }
  }

  // Before a save or a render: what the plugins are set to, into the song.
  void musicCapturePlugins() {
    if (musicRack_) musicRack_->capture(musicSong());
  }

  // ---- names -------------------------------------------------------------------
  std::string musicStripName(deckboy::music::StripRef ref) {
    using namespace deckboy::music;
    const auto& s = musicSong();
    if (ref.kind == StripRef::Master) return "MASTER";
    const std::string n = std::to_string(ref.which + 1);
    if (ref.kind == StripRef::Send) {
      const std::string name = ref.which < static_cast<int>(s.sends.size()) ? s.sends[static_cast<std::size_t>(ref.which)].name : std::string();
      return "S" + n + (name.empty() ? std::string() : " " + name);
    }
    const std::string name = ref.which < s.channelCount() ? s.channels[static_cast<std::size_t>(ref.which)].name : std::string();
    return n + (name.empty() ? std::string() : " " + name);
  }

  // "3", "S2", "MASTER".
  bool musicParseStrip(const std::string& text, deckboy::music::StripRef& out) {
    using namespace deckboy::music;
    std::string t = deckboy::music::detail::upper(text);
    if (t == "MASTER") {
      out = StripRef {StripRef::Master, 0};
      return true;
    }
    const bool send = !t.empty() && t[0] == 'S';
    if (send) t = t.substr(1);
    if (!deckboy::music::detail::isDigits(t) || t.size() > 2) return false;
    out = StripRef {send ? StripRef::Send : StripRef::Channel, std::atoi(t.c_str()) - 1};
    return stripAt(musicSong(), out) != nullptr;
  }

  // What a knob is called: the effect's own name for it, or the plugin's.
  std::string musicKnobName(deckboy::music::StripRef ref, int slot, const deckboy::audiofx::AudioEffect& fx, int knob) {
    if (fx.kind == deckboy::audiofx::AudioEffectKind::Plugin) {
      if (!musicRack_) return {};
      const auto plugin = musicRack_->plugin(ref, slot);
      if (!plugin) return {};
      const auto mapped = deckboy::music::mappedParameters(plugin->instance());
      return knob < static_cast<int>(mapped.size()) ? mapped[static_cast<std::size_t>(knob)].name : std::string();
    }
    const char* label = deckboy::audiofx::audioEffectParamLabel(fx.kind, knob);
    return label ? label : "";
  }
  static float& musicKnob(deckboy::audiofx::AudioEffect& fx, int knob) {
    return knob == 0 ? fx.paramA : knob == 1 ? fx.paramB : knob == 2 ? fx.paramC : fx.paramD;
  }

  // What a slot is called: an open plugin by its own name, one on its way by
  // its file's.
  std::string musicSlotLabel(deckboy::music::StripRef ref, int slot, const deckboy::audiofx::AudioEffect& fx) {
    using State = deckboy::music::PluginRack::State;
    if (musicRack_ && !fx.pluginId.empty()) {
      if (musicRack_->state(ref, slot) == State::Loading) return deckboy::core::i18n::format("{1}: loading", {musicPluginShortName(fx.pluginId)});
      if (const auto plugin = musicRack_->plugin(ref, slot)) return plugin->instance().descriptor().name;
    }
    return audioPluginSlotLabel(fx);
  }

  // ---- edits -------------------------------------------------------------------
  // One edit to one strip. undo: false for the later steps of a drag.
  template <typename Edit>
  bool musicEditStrip(deckboy::music::StripRef ref, Edit edit, bool undo = true) {
    deckboy::music::Strip* strip = deckboy::music::stripAt(musicSong(), ref);
    if (!strip) return false;
    if (undo) pushUndoSnapshot();
    edit(*strip);
    strip->db = std::clamp(std::round(strip->db * 10.0) / 10.0, deckboy::music::kStripOffDb, deckboy::music::kStripTopDb);
    musicChanged();
    return true;
  }

  // An effect at the end of a chain. Its slot, or -1 when the chain is full.
  int musicAddEffect(deckboy::music::StripRef ref, deckboy::audiofx::AudioEffectKind kind) {
    const deckboy::music::Strip* strip = deckboy::music::stripAt(musicSong(), ref);
    if (!strip) return -1;
    if (strip->fx.size() >= static_cast<std::size_t>(deckboy::music::kMaxStripFx)) {
      triggerToast("audio chain full (8)", ToastKind::Warning);
      return -1;
    }
    musicEditStrip(ref, [&](deckboy::music::Strip& s) { s.fx.push_back(deckboy::audiofx::audioEffectDefaults(kind)); });
    return static_cast<int>(strip->fx.size()) - 1;
  }

  // A plugin into a slot, from now on: the rack opens it, and the slot says
  // that it is loading. Its knobs are where the plugin has them once it has
  // opened, but for those that were set meanwhile. Because the slot itself
  // says which plugin it waits for, another choice, another song or an undo
  // while it opens needs nothing more: what opens then is simply not wanted.
  bool musicSetPlugin(deckboy::music::StripRef ref, int slot, const std::string& id) {
    const deckboy::music::Strip* strip = deckboy::music::stripAt(musicSong(), ref);
    if (!strip || slot < 0 || slot >= static_cast<int>(strip->fx.size())) return false;
    deckboy::audiofx::AudioEffect fx = strip->fx[static_cast<std::size_t>(slot)];
    fx.kind = deckboy::audiofx::AudioEffectKind::Plugin;
    fx.pluginId = id;
    // A different plugin's state means nothing to this one.
    fx.pluginState.clear();
    fx.paramA = fx.paramB = fx.paramC = fx.paramD = id.empty() ? 0.5f : deckboy::audiofx::kPluginKnobUnset;
    if (musicRack_) {
      using State = deckboy::music::PluginRack::State;
      const State state = musicRack_->state(ref, slot);
      if (state == State::Missing || state == State::Crashed || state == State::TooSlow) musicRack_->reopen(ref, slot);   // the same one again: try it again
    }
    musicEditStrip(ref, [&](deckboy::music::Strip& s) { s.fx[static_cast<std::size_t>(slot)] = fx; });
    musicMixStrips_.clear();   // hand it over, the same one included
    triggerToast(id.empty() ? "plugin slot cleared" : "opening the plugin...");
    return true;
  }

  // -- THE CHANNEL'S PICTURE EFFECTS: a cue's own, on one channel's tile.
  std::vector<deckboy::effects::CueEffect>* musicPictureStack(int ch) {
    auto& s = musicSong();
    return ch >= 0 && ch < s.channelCount() ? &s.channels[static_cast<std::size_t>(ch)].picture : nullptr;
  }
  template <typename Edit>
  bool musicEditPicture(int ch, Edit edit, bool undo = true) {
    if (!musicPictureStack(ch)) return false;
    if (undo) pushUndoSnapshot();
    edit(*musicPictureStack(ch));
    musicChanged();
    return true;
  }
  // The three that need the cue they are on: its file's own decoding, a clip
  // that drives the motion, the desk's text drawing.
  static bool musicPictureTakes(deckboy::effects::CueEffectKind kind) {
    using K = deckboy::effects::CueEffectKind;
    return kind != K::None && kind != K::Datamosh && kind != K::MotionPuppet && kind != K::TextMode;
  }
  std::vector<std::pair<std::string, std::string>> musicPictureChoices() {
    auto choices = cueEffectChoices();
    choices.erase(std::remove_if(choices.begin(), choices.end(), [](const auto& c) {
      return !musicPictureTakes(deckboy::effects::cueEffectFromToken(c.first));
    }), choices.end());
    return choices;
  }
  int musicAddPicture(int ch, deckboy::effects::CueEffectKind kind) {
    const auto* stack = musicPictureStack(ch);
    if (!stack || !musicPictureTakes(kind)) return -1;
    if (stack->size() >= static_cast<std::size_t>(deckboy::music::kMaxPictureFx)) {
      triggerToast("effect stack full (6)", ToastKind::Warning);
      return -1;
    }
    deckboy::effects::CueEffect fx;
    fx.kind = kind;
    deckboy::effects::applyCueEffectArrivalDefaults(fx);
    musicEditPicture(ch, [&](auto& t) { t.push_back(fx); });
    return static_cast<int>(stack->size()) - 1;
  }

  // On and off; and for a plugin that crashed or fell behind, ON opens it again.
  void musicToggleEffect(deckboy::music::StripRef ref, int slot, bool on) {
    using State = deckboy::music::PluginRack::State;
    if (on && musicRack_) {
      const State state = musicRack_->state(ref, slot);
      if (state == State::Crashed || state == State::TooSlow || state == State::Missing) {
        musicRack_->reopen(ref, slot);
        musicMixStrips_.clear();   // hand it over again
      }
    }
    musicEditStrip(ref, [&](deckboy::music::Strip& s) {
      if (slot < static_cast<int>(s.fx.size())) s.fx[static_cast<std::size_t>(slot)].bypassed = !on;
    });
  }

  // Sends: at most four, and one taken out takes every channel's feed with it.
  bool musicAddSend(const std::string& name) {
    using namespace deckboy::music;
    auto& s = musicSong();
    if (s.sends.size() >= static_cast<std::size_t>(kMaxSends)) return false;
    pushUndoSnapshot();
    s.sends.push_back(SendTrack {name.substr(0, 16), {}});
    musicChanged();
    return true;
  }
  void musicDeleteSend(int n) {
    using namespace deckboy::music;
    auto& s = musicSong();
    if (n < 0 || n >= static_cast<int>(s.sends.size())) return;
    pushUndoSnapshot();
    musicCapturePlugins();
    moveKnobs(s, 0, KnobLink::Send, 0, musicWithout(s.sends.size(), n), false);
    s.sends.erase(s.sends.begin() + n);
    for (Channel& c : s.channels) {
      for (int k = n; k + 1 < kMaxSends; ++k) c.strip.sends[static_cast<std::size_t>(k)] = c.strip.sends[static_cast<std::size_t>(k + 1)];
      c.strip.sends[kMaxSends - 1] = 0;
    }
    musicStrip_ = StripRef {StripRef::Channel, musicCh_};
    musicStripFollows_ = true;
    musicChanged();
  }

  // ---- the panel -----------------------------------------------------------------
  // The panel's buttons go through the tracker's own (QuickAction::TrackerMusic),
  // their value a slot and a knob: slot * 8 + knob, knob 7 the amount.
  void handleMusicMixButton(int code, int value, const SDL_Rect& anchor) {
    using namespace deckboy::music;
    Strip* strip = stripAt(musicSong(), musicStrip_);
    const int slot = value >> 3, knob = value & 7;
    switch (code) {
      case kMbMixOpen:
        musicView_ = musicView_ == MusicView::Fx ? MusicView::Pattern : MusicView::Fx;
        playUiSound(UiSoundEffect::Toggle);
        return;
      case kMbMixView:
        musicView_ = musicView_ == MusicView::Mix ? MusicView::Pattern : MusicView::Mix;
        playUiSound(UiSoundEffect::Toggle);
        return;
      case kMbMixStrip:
        musicStrip_ = StripRef {value >> 8, value & 0xFF};
        musicStripFollows_ = musicStrip_.kind == StripRef::Channel;
        if (musicStripFollows_) musicCh_ = musicStrip_.which;
        return;
      case kMbMixAddSend:
        if (musicAddSend({})) {
          musicStrip_ = StripRef {StripRef::Send, static_cast<int>(musicSong().sends.size()) - 1};
          musicStripFollows_ = false;
        }
        return;
      case kMbMixDelSend: musicDeleteSend(musicStrip_.which); return;
      case kMbMixSendName: {
        if (musicStrip_.kind != StripRef::Send || !strip) return;
        const int n = musicStrip_.which;
        openInlineTextEditor("tracker.music.send", "S" + std::to_string(n + 1), "at most 16 characters", musicSong().sends[static_cast<std::size_t>(n)].name,
                             [this, n](const std::string& v) {
          if (n >= static_cast<int>(musicSong().sends.size())) return;
          pushUndoSnapshot();
          musicSong().sends[static_cast<std::size_t>(n)].name = v.substr(0, 16);
          musicChanged();
        });
        return;
      }
      case kMbMixAdd: {
        const StripRef ref = musicStrip_;
        openDropdown("tracker.music.fx.add", anchor, audioEffectChoices(), {}, [this, ref](const std::string& token) {
          const auto kind = deckboy::audiofx::audioEffectKindFromToken(token);
          if (kind == deckboy::audiofx::AudioEffectKind::None) return;
          const int at = musicAddEffect(ref, kind);
          if (at >= 0 && kind == deckboy::audiofx::AudioEffectKind::Plugin) musicChoosePlugin(ref, at, lastInlineEditorAnchorRect_);
        });
        return;
      }
      case kMbMixPlugin: musicChoosePlugin(musicStrip_, slot, anchor); return;
      case kMbMixOn:
        if (strip && slot < static_cast<int>(strip->fx.size())) {
          const bool failed = musicRack_ && (musicRack_->state(musicStrip_, slot) == PluginRack::State::Crashed ||
                                             musicRack_->state(musicStrip_, slot) == PluginRack::State::TooSlow);
          musicToggleEffect(musicStrip_, slot, failed || strip->fx[static_cast<std::size_t>(slot)].bypassed);
        }
        return;
      case kMbMixDel:
        if (!strip || slot >= static_cast<int>(strip->fx.size())) return;
        musicCapturePlugins();
        musicEditStrip(musicStrip_, [&](Strip& s) {
          moveKnobs(musicSong(), musicStrip_.which, musicStrip_.kind, musicStrip_.which, musicWithout(s.fx.size(), slot));
          s.fx.erase(s.fx.begin() + slot);
        });
        return;
      case kMbMixLeft: case kMbMixRight: {
        const int to = slot + (code == kMbMixLeft ? -1 : 1);
        if (!strip || slot >= static_cast<int>(strip->fx.size()) || to < 0 || to >= static_cast<int>(strip->fx.size())) return;
        musicEditStrip(musicStrip_, [&](Strip& s) {
          moveKnobs(musicSong(), musicStrip_.which, musicStrip_.kind, musicStrip_.which, musicMoved(s.fx.size(), slot, to));
          std::swap(s.fx[static_cast<std::size_t>(slot)], s.fx[static_cast<std::size_t>(to)]);
        });
        return;
      }
      case kMbPicShow: musicChainPicture_ = value != 0; return;
      case kMbInstPlugin: musicChooseInstrumentPlugin(value, anchor); return;
      case kMbPicAdd: {
        const int ch = musicStrip_.which;
        openDropdown("tracker.music.pic.add", anchor, musicPictureChoices(), {}, [this, ch](const std::string& token) {
          musicAddPicture(ch, deckboy::effects::cueEffectFromToken(token));
        });
        return;
      }
      case kMbPicOn: case kMbPicDel: case kMbPicLeft: case kMbPicRight: case kMbPicChoice: case kMbPicWave: {
        const int ch = musicStrip_.which;
        const auto* stack = musicPictureStack(ch);
        const auto at = static_cast<std::size_t>(slot);
        if (musicStrip_.kind != StripRef::Channel || !stack || at >= stack->size()) return;
        const int to = slot + (code == kMbPicLeft ? -1 : 1);
        if ((code == kMbPicLeft || code == kMbPicRight) && (to < 0 || to >= static_cast<int>(stack->size()))) return;
        musicEditPicture(ch, [&](auto& t) {
          auto& fx = t[at];
          if (code == kMbPicOn) fx.bypassed = !fx.bypassed;
          else if (code == kMbPicDel) {
            moveKnobs(musicSong(), ch, KnobLink::Picture, 0, musicWithout(t.size(), slot));
            t.erase(t.begin() + slot);
          }
          else if (code == kMbPicChoice) {
            const int count = static_cast<int>(deckboy::effects::cueEffectChoiceOptions(fx.kind, knob).size());
            int& choice = knob == 0 ? fx.choiceA : fx.choiceB;
            if (count > 0) choice = (choice + 1) % count;
          } else if (code == kMbPicWave) {
            // In time with the song, a bar long, until told otherwise on the wire.
            auto& lfo = fx.lfo[knob == 7 ? 4 : deckboy::effects::cueEffectLfoIndex(knob)];
            const bool fresh = lfo == deckboy::effects::ParamLfo {};
            lfo.on = !lfo.on;
            if (fresh) lfo.beatSync = true;
          } else {
            moveKnobs(musicSong(), ch, KnobLink::Picture, 0, musicMoved(t.size(), slot, to));
            std::swap(t[at], t[static_cast<std::size_t>(to)]);
          }
        });
        return;
      }
      case kMbMixGain: case kMbMixSend: case kMbMixKnob: case kMbMixFader: case kMbMixPan: case kMbMixFeed: case kMbPicKnob: case kMbInstKnob:
        // Pressed: it goes where it was pressed, and follows until let go.
        musicKnobDrag_ = musicParam(code, value);
        musicDragKnob(anchor, true);
        return;
      default: break;
    }
    (void) knob;
  }

  void musicChoosePlugin(deckboy::music::StripRef ref, int slot, const SDL_Rect& anchor) {
    const auto* strip = deckboy::music::stripAt(musicSong(), ref);
    if (!strip || slot < 0 || slot >= static_cast<int>(strip->fx.size())) return;
    std::vector<std::pair<std::string, std::string>> choices;
    if (!audioPluginChoices(choices)) return;
    openDropdown("tracker.music.fx.plugin", anchor, choices, strip->fx[static_cast<std::size_t>(slot)].pluginId,
                 [this, ref, slot](const std::string& id) { musicSetPlugin(ref, slot, id); });
  }

  // Where in its track the pointer is, 0-1.
  static double musicTrackAt(const SDL_Rect& track, int x) {
    return std::clamp(static_cast<double>(x - track.x) / std::max(1, track.w - 1), 0.0, 1.0);
  }
  // A fader's travel is not even in dB: the top half is +12 to -12.
  static double musicFaderDb(double at) {
    if (at <= 0.0) return deckboy::music::kStripOffDb;
    return at >= 0.5 ? -12.0 + (at - 0.5) * 48.0 : deckboy::music::kStripOffDb + at * 96.0;
  }
  static double musicFaderAt(double db) {
    return db >= -12.0 ? 0.5 + (db + 12.0) / 48.0 : (db - deckboy::music::kStripOffDb) / 96.0;
  }

  void musicDragKnob(const SDL_Rect& rect, bool first) {
    using namespace deckboy::music;
    const int code = musicKnobDrag_ >> 16, value = musicKnobDrag_ & 0xFFFF;
    double at = musicTrackAt(rect, mouseX_);
    StripRef ref = musicStrip_;
    if (code == kMbMixPan) {
      auto& song = musicSong();
      if (value >= song.channelCount()) return;
      if (first) pushUndoSnapshot();
      int pan = std::clamp(static_cast<int>(std::lround(at * 256.0)), 0, 255);
      if (std::abs(pan - 0x80) < 8) pan = 0x80;   // it clicks into the middle
      song.channels[static_cast<std::size_t>(value)].pan = pan;
      musicChanged();
      return;
    }
    if (code == kMbInstKnob) {
      const auto plugin = musicInstrumentPlugin(musicInst_);
      if (!plugin || value >= static_cast<int>(plugin->instance().parameters().size())) return;
      if (first) {
        musicCapturePlugins();
        pushUndoSnapshot();
      }
      plugin->set(plugin->instance().parameters()[static_cast<std::size_t>(value)].id, std::round(at * 100.0) / 100.0);
      musicInstKnobMoved_ = true;   // into the song when it is let go
      musicKnobTurned(code, value, at);
      return;
    }
    if (code == kMbPicKnob) {
      if (ref.kind != StripRef::Channel) return;
      musicEditPicture(ref.which, [&](auto& t) {
        const std::size_t slot = static_cast<std::size_t>(value >> 3);
        if (slot >= t.size()) return;
        const float v = static_cast<float>(std::round(at * 100.0) / 100.0);
        if ((value & 7) == 7) t[slot].amount = v;
        else deckboy::effects::cueEffectParam(t[slot], value & 7) = v;
      }, first);
      musicKnobTurned(code, value, at);
      return;
    }
    if (code == kMbMixFader) {
      ref = StripRef {value >> 8, value & 0xFF};
      at = std::clamp(1.0 - static_cast<double>(mouseY_ - rect.y) / std::max(1, rect.h - 1), 0.0, 1.0);
    }
    if (code == kMbMixFeed) ref = StripRef {StripRef::Channel, value >> 2};
    musicEditStrip(ref, [&](Strip& s) {
      if (code == kMbMixGain || code == kMbMixFader) {
        s.db = musicFaderDb(at);
        if (std::fabs(s.db) < 0.6) s.db = 0.0;   // it clicks into 0 dB
      } else if (code == kMbMixSend || code == kMbMixFeed) {
        s.sends[static_cast<std::size_t>(value & 3)] = static_cast<int>(std::lround(at * 64.0));
      } else if (const std::size_t slot = static_cast<std::size_t>(value >> 3); slot < s.fx.size()) {
        const float v = static_cast<float>(std::round(at * 100.0) / 100.0);
        if ((value & 7) == 7) s.fx[slot].amount = v;
        else musicKnob(s.fx[slot], value & 3) = v;
      }
    }, first);
    const Strip* now = stripAt(musicSong(), ref);
    const bool fader = code == kMbMixGain || code == kMbMixFader;
    musicKnobTurned(code, value, !fader || !now ? at : now->db <= kStripOffDb ? 0.0 : std::min(1.0, std::pow(10.0, now->db / 20.0) * 128.0 / 255.0));
  }

  // One value as a bar that can be pressed and dragged: its name on the left,
  // its number on the right.
  void musicBar(const SDL_Rect& r, std::string name, double at, std::string number, int code, int value,
                const char* tip, bool localise = true) {
    // One the pattern turns shows its letter, and where the pattern has it.
    double now = -1.0;
    const std::string tag = musicKnobTag(code, value, now);
    if (now >= 0.0) {
      const bool gain = code == kMbMixGain, feed = code == kMbMixSend || code == kMbMixFeed;
      at = gain ? musicFaderAt(musicKnobDb(now)) : now;
      number = gain ? musicDbText(std::round(musicKnobDb(now) * 10.0) / 10.0)
                    : feed ? deckboy::music::hex2(static_cast<int>(std::lround(now * 64.0))) : std::to_string(static_cast<int>(std::lround(now * 100.0)));
    }
    Primitives::fillRect(controlRenderer_, r, paletteMix(pal.deep, pal.dark, 0.6));
    const int fill = static_cast<int>(std::lround(std::clamp(at, 0.0, 1.0) * r.w));
    Primitives::fillRect(controlRenderer_, SDL_Rect {r.x, r.y, fill, r.h}, paletteMix(pal.deep, pal.mid, 0.55));
    TTF_Font* mono = fontMono_ ? fontMono_ : fontSmall_;
    const int numberW = measuredWidthIn(mono, number) + uiScaled(8);
    const int tagW = musicDrawTag(SDL_Rect {r.x, r.y, r.w, r.h}, tag);
    drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {r.x + tagW + uiScaled(5), r.y + uiScaled(1), std::max(0, r.w - numberW - tagW - uiScaled(6)), r.h},
                 name, pal.light, localise);
    drawTextSafe(controlRenderer_, mono, SDL_Rect {r.x + r.w - numberW, r.y + uiScaled(1), numberW, r.h}, number, pal.light, false);
    musicDragTrack(r, code, value, tip);
  }

  // A knob's letter, at its left: how wide it is.
  int musicDrawTag(const SDL_Rect& r, const std::string& tag) {
    if (tag.empty()) return 0;
    TTF_Font* mono = fontMono_ ? fontMono_ : fontSmall_;
    const int w = measuredWidthIn(mono, tag) + uiScaled(6);
    Primitives::fillRect(controlRenderer_, SDL_Rect {r.x, r.y, w, r.h}, pal.light);
    drawCenteredTextSafe(controlRenderer_, mono, SDL_Rect {r.x, r.y, w, r.h}, tag, pal.deep, false);
    return w;
  }

  // A track that can be pressed and dragged: where it is, remembered while it
  // is the one being dragged.
  void musicDragTrack(const SDL_Rect& r, int code, int value, const char* tip) {
    dashButtons_.push_back({r, QuickAction::TrackerMusic, tip, musicParam(code, value)});
    if (musicKnobDrag_ != 0 && musicKnobDrag_ == musicParam(code, value)) musicDragNow_ = r;
  }
  SDL_Rect musicDragNow_ {0, 0, 0, 0};
  void musicMixBegin() {
    musicDragNow_ = SDL_Rect {0, 0, 0, 0};
    musicReadKnobs();
  }
  // The drag follows the pointer once a frame, and ends when the button is up
  // or the track is no longer on the screen.
  void musicMixEnd() {
    if (musicKnobDrag_ == 0) return;
    if (musicDragNow_.w <= 0 || (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK) == 0) {
      musicKnobDrag_ = 0;
      if (std::exchange(musicInstKnobMoved_, false)) {
        musicCapturePlugins();
        musicChanged();
      }
    } else {
      musicDragKnob(musicDragNow_, false);
    }
  }

  static std::string musicDbText(double db) {
    if (db <= deckboy::music::kStripOffDb) return "off";
    char b[24];
    std::snprintf(b, sizeof(b), db == 0.0 ? "%.1f" : "%+.1f", db);
    return b;
  }

  // How tall the panel is in a pattern `h` high, or 0 while it is shut.
  int musicMixHeight(int h) {
    if (musicView_ == MusicView::Pattern) return 0;
    const int line = textLineHeight(fontSmall_) + uiScaled(6);
    return musicView_ == MusicView::Fx ? std::min(h * 3 / 5, line * 10 + uiScaled(20)) : std::min(h / 2, line * 8 + uiScaled(8));
  }

  // What shows how loud: -48 dB at the foot, full scale at the top.
  static double musicMeterAt(double peak) {
    return peak <= 0.0 ? 0.0 : std::clamp(1.0 + 20.0 * std::log10(peak) / 48.0, 0.0, 1.0);
  }
  std::vector<deckboy::music::StripRef> musicStrips() {
    using namespace deckboy::music;
    std::vector<StripRef> out;
    forEachStrip(musicSong(), [&](StripRef ref, Strip&) { out.push_back(ref); });
    return out;
  }
  std::vector<float> musicLevels(const std::vector<deckboy::music::StripRef>& strips) {
    using namespace deckboy::music;
    std::vector<float> levels;
    auto& live = Live::get();
    std::lock_guard<std::mutex> lock(live.mutex());
    const auto& mixer = live.engine().mixer();
    for (const StripRef& r : strips) {
      // The channels are read before the mix is brought down by 0.55.
      levels.push_back(r.kind == StripRef::Master ? mixer.meter(Mixer::kMeters - 1)
                                                  : 0.55f * mixer.meter(r.kind == StripRef::Send ? kMaxChannels + r.which : r.which));
    }
    return levels;
  }

  // -- THE MIXER: a console, one strip a column --------------------------------
  void renderMusicStrips(const SDL_Rect& area) {
    using namespace deckboy::music;
    auto& s = musicSong();
    TTF_Font* mono = fontMono_ ? fontMono_ : fontSmall_;
    Primitives::fillRect(controlRenderer_, area, pal.deep);
    const int line = textLineHeight(fontSmall_) + uiScaled(6);
    const int pad = uiScaled(3);
    // the bar: back to the pattern, and another send
    int bx = area.x;
    const auto place = [&](int w) {
      SDL_Rect r {bx, area.y, w, uiScaled(24)};
      bx += r.w + uiScaled(3);
      return r;
    };
    const std::string back = deckboy::core::i18n::translateFor("tracker", "PATTERN");
    musicButton(place(musicLabelW(back, false)), back, kMbMixView, 0, "Back to the pattern", false, false);
    if (s.sends.size() < static_cast<std::size_t>(kMaxSends)) {
      musicButton(place(musicLabelW("+ SEND")), "+ SEND", kMbMixAddSend, 0, "A send: one echo or room that any channel can feed");
    }
    musicButton(place(musicLabelW("+ CHN")), "+ CHN", kMbChanAdd, 0, "A channel at the end (up to 10)");
    const std::vector<StripRef> strips = musicStrips();
    const std::vector<float> levels = musicLevels(strips);
    const int top = area.y + uiScaled(28);
    const int height = area.y + area.h - top;
    const int colW = std::min(uiScaled(132), area.w / std::max(1, static_cast<int>(strips.size())));
    const int slotRows = 3, pictureRows = 2;
    for (std::size_t i = 0; i < strips.size(); ++i) {
      const StripRef ref = strips[i];
      const Strip& strip = *stripAt(s, ref);
      const int code = (ref.kind << 8) | ref.which;
      const bool chosen = ref == musicStrip_;
      const bool channel = ref.kind == StripRef::Channel;
      // The master stands at the right-hand end, as on a desk.
      const int x = ref.kind == StripRef::Master ? area.x + area.w - colW : area.x + static_cast<int>(i) * colW;
      const SDL_Rect col {x, top, colW - pad, height};
      Primitives::fillRect(controlRenderer_, col, paletteMix(pal.deep, pal.dark, chosen ? 0.8 : 0.35));
      if (chosen) Primitives::strokeRect(controlRenderer_, col, pal.light);
      dashButtons_.push_back({col, QuickAction::TrackerMusic, "This strip's effects, below", musicParam(kMbMixStrip, code)});
      const int in = col.x + pad, w = col.w - pad * 2;
      int y = col.y + pad;
      drawUIPanel(SDL_Rect {in, y, w, line}, paletteToggleFill(chosen), pal.deep, pal.mid);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, SDL_Rect {in, y, w, line}, musicStripName(ref),
                           paletteToggleInk(chosen), false);
      y += line + pad;
      // its effects, by name
      for (int k = 0; k < slotRows; ++k) {
        const SDL_Rect slot {in, y, w, line - uiScaled(3)};
        Primitives::fillRect(controlRenderer_, slot, pal.deep);
        const int n = static_cast<int>(strip.fx.size());
        if (k < n) {
          const auto& fx = strip.fx[static_cast<std::size_t>(k)];
          std::string label;
          if (k == slotRows - 1 && n > slotRows) label = "+" + std::to_string(n - k);
          else if (fx.kind != deckboy::audiofx::AudioEffectKind::Plugin) label = deckboy::core::i18n::translate(deckboy::audiofx::audioEffectLabel(fx.kind));
          else label = musicSlotLabel(ref, k, fx);
          drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {slot.x + uiScaled(3), slot.y, slot.w - uiScaled(4), slot.h}, label, fx.bypassed ? pal.mid : pal.light, false);
        }
        y += line - uiScaled(1);
      }
      // and its picture's, marked with a line down their left
      for (int k = 0; k < pictureRows; ++k) {
        if (channel) {
          const auto& picture = s.channels[static_cast<std::size_t>(ref.which)].picture;
          const SDL_Rect slot {in, y, w, line - uiScaled(3)};
          Primitives::fillRect(controlRenderer_, slot, pal.deep);
          Primitives::fillRect(controlRenderer_, SDL_Rect {slot.x, slot.y, uiScaled(2), slot.h}, pal.mid);
          const int n = static_cast<int>(picture.size());
          if (k < n) {
            const auto& fx = picture[static_cast<std::size_t>(k)];
            const std::string label = k == pictureRows - 1 && n > pictureRows
              ? "+" + std::to_string(n - k) : deckboy::core::i18n::translate(deckboy::effects::cueEffectLabel(fx.kind));
            drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {slot.x + uiScaled(5), slot.y, slot.w - uiScaled(6), slot.h},
                         ellipsizeToPixelWidth(fontSmall_, label, slot.w - uiScaled(7)), fx.bypassed ? pal.mid : pal.light, false);
          }
        }
        y += line - uiScaled(1);
      }
      y += pad;
      // what each send gets, then where it stands
      for (int k = 0; k < static_cast<int>(s.sends.size()); ++k) {
        if (channel) {
          const int v = strip.sends[static_cast<std::size_t>(k)];
          musicBar(SDL_Rect {in, y, w, line - uiScaled(3)}, "S" + std::to_string(k + 1), v / 64.0, hex2(v), kMbMixFeed, (ref.which << 2) | k,
                   "How much of this channel the send gets, 00-40", false);
        }
        y += line - uiScaled(1);
      }
      if (channel) {
        const int pan = s.channels[static_cast<std::size_t>(ref.which)].pan;
        const SDL_Rect track {in, y, w, line - uiScaled(3)};
        Primitives::fillRect(controlRenderer_, track, paletteMix(pal.deep, pal.dark, 0.6));
        // the travel on the left, its number clear of it on the right
        const int numberW = measuredWidthIn(mono, "R100") + uiScaled(4);
        const SDL_Rect rail {track.x, track.y, std::max(uiScaled(12), track.w - numberW), track.h};
        const int mid = rail.x + rail.w / 2, at = rail.x + pan * (rail.w - 1) / 255;
        Primitives::fillRect(controlRenderer_, SDL_Rect {mid, rail.y, 1, rail.h}, pal.mid);
        Primitives::fillRect(controlRenderer_, SDL_Rect {std::min(mid, at), track.y, std::abs(at - mid) + uiScaled(2), track.h}, paletteMix(pal.deep, pal.mid, 0.55));
        Primitives::fillRect(controlRenderer_, SDL_Rect {at, track.y, uiScaled(2), track.h}, pal.light);
        const int off = (pan - 0x80) * 100 / 128;
        drawCenteredTextSafe(controlRenderer_, mono, SDL_Rect {rail.x + rail.w, track.y, track.w - rail.w, track.h},
                             off == 0 ? "C" : (off < 0 ? "L" : "R") + std::to_string(std::abs(off)), pal.light, false);
        musicDragTrack(rail, kMbMixPan, ref.which, "Where this channel stands, left to right");
      }
      y += line;
      if (channel) {
        const bool muted = (project_.musicMuted & (1u << ref.which)) != 0u;
        musicButton(SDL_Rect {in, y, w / 2 - uiScaled(1), line}, "M", kMbChanMute, ref.which, "Mute this channel (Shift+M)", muted);
        musicButton(SDL_Rect {in + w / 2 + uiScaled(1), y, w - w / 2 - uiScaled(1), line}, "S", kMbChanSolo, ref.which, "Hear only this channel; again: all");
      }
      y += line + pad;
      // the fader, its meter beside it, its number under them
      const int foot = col.y + col.h - line;
      const SDL_Rect travel {in, y, w, std::max(uiScaled(20), foot - y - pad)};
      const int meterW = std::max(uiScaled(8), w / 5);
      const SDL_Rect meter {travel.x + travel.w - meterW, travel.y, meterW, travel.h};
      const SDL_Rect rail {travel.x, travel.y, travel.w - meterW - uiScaled(4), travel.h};
      Primitives::fillRect(controlRenderer_, meter, pal.deep);
      const int lit = static_cast<int>(std::lround(musicMeterAt(levels[i]) * meter.h));
      Primitives::fillRect(controlRenderer_, SDL_Rect {meter.x, meter.y + meter.h - lit, meter.w, lit}, levels[i] > 0.9f ? pal.deleteBezel : pal.light);
      // The meter's marks, so a level reads as a number across a room: 0, -6, -12, -24 and -36 dB.
      for (const double mark : {0.0, -6.0, -12.0, -24.0, -36.0}) {
        const int my = meter.y + static_cast<int>(std::lround((1.0 - musicMeterAt(std::pow(10.0, mark / 20.0))) * (meter.h - 1)));
        Primitives::fillRect(controlRenderer_, SDL_Rect {meter.x - uiScaled(3), my, uiScaled(mark > -7.0 ? 3 : 2), 1}, pal.light);
        Primitives::fillRect(controlRenderer_, SDL_Rect {meter.x, my, meter.w, 1}, paletteMix(pal.deep, pal.mid, 0.6));
      }
      const int cx = rail.x + rail.w / 2;
      // and the fader's: +12, +6, -6, -12, -24, -48 dB beside the slot, 0 across it
      for (const double mark : {12.0, 6.0, -6.0, -12.0, -24.0, -48.0}) {
        const int my = rail.y + static_cast<int>(std::lround((1.0 - musicFaderAt(mark)) * (rail.h - 1)));
        Primitives::fillRect(controlRenderer_, SDL_Rect {cx - uiScaled(9), my, uiScaled(5), 1}, pal.mid);
        Primitives::fillRect(controlRenderer_, SDL_Rect {cx + uiScaled(4), my, uiScaled(5), 1}, pal.mid);
      }
      Primitives::fillRect(controlRenderer_, SDL_Rect {cx - uiScaled(2), rail.y, uiScaled(4), rail.h}, pal.deep);
      const int zero = rail.y + static_cast<int>(std::lround((1.0 - musicFaderAt(0.0)) * (rail.h - 1)));
      Primitives::fillRect(controlRenderer_, SDL_Rect {cx - rail.w / 3, zero, rail.w * 2 / 3, 1}, pal.mid);
      const int capH = uiScaled(12);
      double turned = -1.0;
      const std::string tag = musicKnobTag(kMbMixFader, code, turned);
      const double db = turned >= 0.0 ? std::round(musicKnobDb(turned) * 10.0) / 10.0 : strip.db;
      const int cap = rail.y + static_cast<int>(std::lround((1.0 - musicFaderAt(db)) * (rail.h - 1)));
      const SDL_Rect knob {rail.x + uiScaled(2), std::clamp(cap - capH / 2, rail.y, rail.y + rail.h - capH), rail.w - uiScaled(4), capH};
      drawUIPanel(knob, pal.mid, pal.deep, pal.light);
      Primitives::fillRect(controlRenderer_, SDL_Rect {knob.x + uiScaled(2), knob.y + capH / 2, knob.w - uiScaled(4), 1}, pal.deep);
      musicDragTrack(rail, kMbMixFader, code, "This strip's fader, after its effects: -60 (off) to +12 dB");
      drawCenteredTextSafe(controlRenderer_, mono, SDL_Rect {in, foot, w, line}, musicDbText(db), pal.light, false);
      musicDrawTag(SDL_Rect {in, foot, w, line - uiScaled(3)}, tag);
    }
  }

  // -- THE CHOSEN STRIP: its chain, left to right --------------------------------
  void renderMusicMix(const SDL_Rect& panel) {
    using namespace deckboy::music;
    auto& s = musicSong();
    if (musicStripFollows_) musicStrip_ = StripRef {StripRef::Channel, musicCh_};
    if (!stripAt(s, musicStrip_)) musicStrip_ = StripRef {StripRef::Channel, musicCh_};
    const Strip& strip = *stripAt(s, musicStrip_);
    const int line = textLineHeight(fontSmall_) + uiScaled(6);
    const int pad = uiScaled(4);
    const bool mixer = musicView_ == MusicView::Mix;   // the strips above say the rest
    Primitives::fillRect(controlRenderer_, panel, paletteMix(pal.deep, pal.dark, 0.35));
    Primitives::fillRect(controlRenderer_, SDL_Rect {panel.x, panel.y, panel.w, 1}, pal.mid);
    int y = panel.y + pad;
    if (!mixer) {
      const std::vector<StripRef> strips = musicStrips();
      const std::vector<float> levels = musicLevels(strips);
      const int tabH = line + uiScaled(4);
      const int cellW = (panel.w - pad * 2) / std::max(1, static_cast<int>(strips.size()));
      for (std::size_t i = 0; i < strips.size(); ++i) {
        const StripRef ref = strips[i];
        const SDL_Rect r {panel.x + pad + static_cast<int>(i) * cellW, y, cellW - uiScaled(2), tabH};
        const bool chosen = ref == musicStrip_;
        drawUIPanel(r, paletteToggleFill(chosen), pal.deep, pal.mid);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, SDL_Rect {r.x, r.y, r.w, r.h - uiScaled(4)},
                             ref.kind == StripRef::Send ? "S" + std::to_string(ref.which + 1) : ref.kind == StripRef::Master ? std::string("MST") : musicStripName(ref),
                             paletteToggleInk(chosen), false);
        // a corner says it has effects
        if (!stripAt(s, ref)->fx.empty() || (ref.kind == StripRef::Channel && !s.channels[static_cast<std::size_t>(ref.which)].picture.empty())) {
          Primitives::fillRect(controlRenderer_, SDL_Rect {r.x + r.w - uiScaled(6), r.y + uiScaled(2), uiScaled(4), uiScaled(4)}, paletteToggleInk(chosen));
        }
        const int lit = static_cast<int>(std::lround(musicMeterAt(levels[i]) * (r.w - uiScaled(4))));
        Primitives::fillRect(controlRenderer_, SDL_Rect {r.x + uiScaled(2), r.y + r.h - uiScaled(4), lit, uiScaled(2)}, pal.light);
        dashButtons_.push_back({r, QuickAction::TrackerMusic, "This strip's fader, sends and effects", musicParam(kMbMixStrip, (ref.kind << 8) | ref.which)});
      }
      y += tabH + pad;
    }

    // -- THE FADER, and what each send gets
    if (!mixer || musicStrip_.kind == StripRef::Send) {
      const int feeds = musicStrip_.kind == StripRef::Channel ? static_cast<int>(s.sends.size()) : musicStrip_.kind == StripRef::Send ? 1 : 0;
      const int w = (panel.w - pad * 2) / std::max(3, feeds + 1);
      musicBar(SDL_Rect {panel.x + pad, y, w - uiScaled(3), line}, "GAIN dB", musicFaderAt(strip.db), musicDbText(strip.db), kMbMixGain, 0,
               "This strip's fader, after its effects: -60 (off) to +12 dB");
      for (int k = 0; musicStrip_.kind == StripRef::Channel && k < feeds; ++k) {
        const int v = strip.sends[static_cast<std::size_t>(k)];
        musicBar(SDL_Rect {panel.x + pad + w * (k + 1), y, w - uiScaled(3), line}, "> " + musicStripName(StripRef {StripRef::Send, k}), v / 64.0, hex2(v),
                 kMbMixSend, k, "How much of this channel the send gets, 00-40", false);
      }
      if (musicStrip_.kind == StripRef::Send) {
        musicButton(SDL_Rect {panel.x + pad + w, y, w / 2 - uiScaled(3), line}, "NAME", kMbMixSendName, 0, "This send's name");
        musicButton(SDL_Rect {panel.x + pad + w + w / 2, y, w / 2 - uiScaled(3), line}, "DEL", kMbMixDelSend, 0, "Take this send out of the song");
      }
    }
    if (!mixer || musicStrip_.kind == StripRef::Send) y += line + pad;

    // -- THE CHAIN, left to right: the channel's sound, or its picture
    if (musicStrip_.kind == StripRef::Channel) {
      // Down the side in the mixer, across the top where the panel is narrow.
      const int tabW = mixer ? uiScaled(92) : (panel.w - pad * 2) / 2;
      const int count = static_cast<int>(s.channels[static_cast<std::size_t>(musicStrip_.which)].picture.size());
      const auto tab = [&](int k, const char* label, int n, const char* tip) {
        const SDL_Rect r = mixer ? SDL_Rect {panel.x + pad, y + k * (line + uiScaled(6)), tabW - uiScaled(4), line + uiScaled(3)}
                                 : SDL_Rect {panel.x + pad + k * tabW, y, tabW - uiScaled(3), line - uiScaled(2)};
        const bool lit = musicChainPicture_ == (k == 1);
        drawUIPanel(r, paletteToggleFill(lit), pal.deep, pal.mid);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, r, deckboy::core::i18n::translate(label) + (n ? " " + std::to_string(n) : std::string()),
                             paletteToggleInk(lit), false);
        dashButtons_.push_back({r, QuickAction::TrackerMusic, tip, musicParam(kMbPicShow, k)});
      };
      tab(0, "SOUND", static_cast<int>(strip.fx.size()), "The effects this channel's sound goes through");
      tab(1, "PICTURE", count, "The effects this channel's picture goes through");
      const int below = mixer ? 0 : line + pad;
      const SDL_Rect cards {panel.x + (mixer ? tabW : 0), y + below, panel.w - (mixer ? tabW : 0), panel.y + panel.h - y - below};
      if (musicChainPicture_) {
        renderMusicPictureChain(cards);
        return;
      }
      renderMusicSoundChain(cards);
      return;
    }
    renderMusicSoundChain(SDL_Rect {panel.x, y, panel.w, panel.y + panel.h - y});
  }

  // The chosen channel's picture effects, one card each.
  void renderMusicPictureChain(const SDL_Rect& panel) {
    using namespace deckboy::effects;
    const auto& stack = musicSong().channels[static_cast<std::size_t>(musicStrip_.which)].picture;
    const int line = textLineHeight(fontSmall_) + uiScaled(6);
    const int pad = uiScaled(4);
    const int n = static_cast<int>(stack.size());
    const int addW = n < deckboy::music::kMaxPictureFx ? uiScaled(92) : 0;
    const int cardW = std::min(uiScaled(210), (panel.w - pad * 2 - addW) / std::max(3, n));
    const int cardH = panel.h - pad;
    const int row = std::max(textLineHeight(fontSmall_) + uiScaled(1), std::min(line, cardH / 8));
    for (int k = 0; k < n; ++k) {
      const CueEffect& fx = stack[static_cast<std::size_t>(k)];
      const SDL_Rect card {panel.x + pad + k * cardW, panel.y, cardW - uiScaled(4), cardH};
      Primitives::fillRect(controlRenderer_, card, pal.deep);
      Primitives::strokeRect(controlRenderer_, card, pal.mid);
      const int b = uiScaled(20);
      int cy = card.y + uiScaled(2);
      musicButton(SDL_Rect {card.x + uiScaled(2), cy, std::max(uiScaled(30), std::min(musicLabelW("ON") - uiScaled(8), card.w - uiScaled(76))), row}, "ON", kMbPicOn, k << 3, "Off keeps its settings and its place", !fx.bypassed);
      musicButton(SDL_Rect {card.x + card.w - b * 3 - uiScaled(6), cy, b, row}, "<", kMbPicLeft, k << 3, "Earlier in the chain");
      musicButton(SDL_Rect {card.x + card.w - b * 2 - uiScaled(4), cy, b, row}, ">", kMbPicRight, k << 3, "Later in the chain");
      musicButton(SDL_Rect {card.x + card.w - b - uiScaled(2), cy, b, row}, "x", kMbPicDel, k << 3, "Take this effect out");
      cy += row + uiScaled(2);
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {card.x + uiScaled(5), cy, card.w - uiScaled(8), row}, cueEffectLabel(fx.kind), pal.light);
      cy += row;
      for (int which = 0; which < 2; ++which) {
        const auto options = cueEffectChoiceOptions(fx.kind, which);
        const int at = which == 0 ? fx.choiceA : fx.choiceB;
        if (options.empty() || cy + row > card.y + card.h) continue;
        musicButton(SDL_Rect {card.x + uiScaled(2), cy, card.w - uiScaled(4), row - uiScaled(1)},
                    options[static_cast<std::size_t>(std::clamp(at, 0, static_cast<int>(options.size()) - 1))], kMbPicChoice, (k << 3) | which,
                    cueEffectChoiceLabel(fx.kind, which));
        cy += row;
      }
      const int wave = uiScaled(16);
      for (int knob = -1; knob < kCueEffectParamSlots; ++knob) {
        if (cy + row > card.y + card.h) break;
        const char* label = knob < 0 ? "AMOUNT" : cueEffectParamLabelFor(fx, knob);
        if (!label || !*label) continue;
        CueEffect copy = fx;
        const float v = knob < 0 ? fx.amount : cueEffectParam(copy, knob);
        const ParamLfo& lfo = fx.lfo[knob < 0 ? 4 : cueEffectLfoIndex(knob)];
        const int value = (k << 3) | (knob < 0 ? 7 : knob);
        musicBar(SDL_Rect {card.x + uiScaled(2), cy, card.w - uiScaled(5) - wave, row - uiScaled(2)}, label, v,
                 std::to_string(static_cast<int>(std::lround(v * 100.0f))), kMbPicKnob, value, "Press or drag: 0-100%. Right-click: a letter the pattern turns it with");
        musicButton(SDL_Rect {card.x + card.w - wave - uiScaled(2), cy, wave, row - uiScaled(2)}, "~", kMbPicWave, value,
                    "Moves by itself, in time with the song", lfo.on);
        cy += row;
      }
    }
    if (n < deckboy::music::kMaxPictureFx) {
      const SDL_Rect add {panel.x + pad + n * cardW, panel.y, addW - uiScaled(4), row + uiScaled(4)};
      musicButton(add, "+ EFFECT", kMbPicAdd, 0, "One of Deckboy's picture effects, on this channel's picture alone");
    }
  }

  // The chosen strip's sound effects and plugins, one card each.
  void renderMusicSoundChain(const SDL_Rect& panel) {
    using namespace deckboy::music;
    const Strip& strip = *stripAt(musicSong(), musicStrip_);
    const int line = textLineHeight(fontSmall_) + uiScaled(6);
    const int pad = uiScaled(4);
    const int y = panel.y;
    const int n = static_cast<int>(strip.fx.size());
    // The cards share the width three at a time or more, so a knob's name has
    // room; the way to add one keeps its own place after them.
    const int addW = n < kMaxStripFx ? uiScaled(92) : 0;
    const int cardW = std::min(uiScaled(210), (panel.w - pad * 2 - addW) / std::max(3, n));
    const int cardH = panel.y + panel.h - pad - y;
    const int row = std::max(textLineHeight(fontSmall_) + uiScaled(1), std::min(line, cardH / 7));
    for (int k = 0; k < n; ++k) {
      const auto& fx = strip.fx[static_cast<std::size_t>(k)];
      const bool plugin = fx.kind == deckboy::audiofx::AudioEffectKind::Plugin;
      const auto state = plugin && musicRack_ ? musicRack_->state(musicStrip_, k) : PluginRack::State::Empty;
      const bool failed = state == PluginRack::State::Crashed || state == PluginRack::State::TooSlow || state == PluginRack::State::Missing;
      const SDL_Rect card {panel.x + pad + k * cardW, y, cardW - uiScaled(4), cardH};
      Primitives::fillRect(controlRenderer_, card, pal.deep);
      Primitives::strokeRect(controlRenderer_, card, failed ? pal.deleteBezel : pal.mid);
      const int b = uiScaled(20);
      int cy = card.y + uiScaled(2);
      musicButton(SDL_Rect {card.x + uiScaled(2), cy, std::max(uiScaled(30), std::min(musicLabelW("ON") - uiScaled(8), card.w - uiScaled(76))), row}, "ON", kMbMixOn, k << 3, "Off keeps its settings and its place", !fx.bypassed && !failed);
      musicButton(SDL_Rect {card.x + card.w - b * 3 - uiScaled(6), cy, b, row}, "<", kMbMixLeft, k << 3, "Earlier in the chain");
      musicButton(SDL_Rect {card.x + card.w - b * 2 - uiScaled(4), cy, b, row}, ">", kMbMixRight, k << 3, "Later in the chain");
      musicButton(SDL_Rect {card.x + card.w - b - uiScaled(2), cy, b, row}, "x", kMbMixDel, k << 3, "Take this effect out");
      cy += row + uiScaled(2);
      const SDL_Rect name {card.x + uiScaled(5), cy, card.w - uiScaled(8), row};
      if (plugin) {
        const std::string label = musicSlotLabel(musicStrip_, k, fx);
        drawTextSafe(controlRenderer_, fontSmall_, name, label, failed ? pal.deleteBezel : pal.light, fx.pluginId.empty());
        dashButtons_.push_back({name, QuickAction::TrackerMusic, "Which plugin: any VST3 on this computer", musicParam(kMbMixPlugin, k << 3)});
      } else {
        drawTextSafe(controlRenderer_, fontSmall_, name, deckboy::audiofx::audioEffectLabel(fx.kind), pal.light);
      }
      cy += row;
      const auto percent = [](float v) { return std::to_string(static_cast<int>(std::lround(v * 100.0f))); };
      for (int knob = -1; knob < 4; ++knob) {
        if (cy + row > card.y + card.h) break;
        const std::string label = knob < 0 ? std::string("AMOUNT") : musicKnobName(musicStrip_, k, fx, knob);
        if (label.empty()) continue;
        const float v = knob < 0 ? fx.amount : knob == 0 ? fx.paramA : knob == 1 ? fx.paramB : knob == 2 ? fx.paramC : fx.paramD;
        const char* tip = knob < 0 || plugin ? "Press or drag: 0-100%. Right-click: a letter the pattern turns it with" : deckboy::audiofx::audioEffectParamTip(fx.kind, knob);
        musicBar(SDL_Rect {card.x + uiScaled(2), cy, card.w - uiScaled(4), row - uiScaled(2)}, label, v, percent(v), kMbMixKnob,
                 (k << 3) | (knob < 0 ? 7 : knob), tip ? tip : "Press or drag: 0-100%. Right-click: a letter the pattern turns it with", !plugin || knob < 0);
        cy += row;
      }
    }
    if (n < kMaxStripFx) {
      const SDL_Rect add {panel.x + pad + n * cardW, y, addW - uiScaled(4), row + uiScaled(4)};
      musicButton(add, "+ EFFECT", kMbMixAdd, 0, "One of Deckboy's audio effects, or a VST3 plugin");
    }
  }

  // -- AN INSTRUMENT A PLUGIN PLAYS ----------------------------------------------
  bool musicInstKnobMoved_ = false;
  std::shared_ptr<deckboy::music::RackPlugin> musicInstrumentPlugin(int n) {
    using namespace deckboy::music;
    return musicRack_ ? musicRack_->plugin(StripRef {StripRef::Instrument, n - 1}, 0) : nullptr;
  }
  deckboy::music::PluginRack::State musicInstrumentState(int n) {
    using namespace deckboy::music;
    return musicRack_ ? musicRack_->state(StripRef {StripRef::Instrument, n - 1}, 0) : PluginRack::State::Empty;
  }
  bool musicInstrumentFailed(int n) {
    using State = deckboy::music::PluginRack::State;
    const State state = musicInstrumentState(n);
    return state == State::Missing || state == State::Crashed || state == State::TooSlow;
  }
  static std::string musicPluginFileName(const std::string& id) {
    const std::size_t slash = id.find_last_of("/\\");
    return slash == std::string::npos ? id : id.substr(slash + 1);
  }

  static std::string musicPluginShortName(const std::string& id) {
    std::string name = musicPluginFileName(id);
    if (name.size() > 5 && deckboy::music::detail::lower(name.substr(name.size() - 5)) == ".vst3") name.resize(name.size() - 5);
    return name.substr(0, 16);
  }

  // Instrument n plays this plugin from now on; n 0 is a new one. Its number,
  // or 0 when the plugin is known to be no instrument (why says so), and then
  // nothing has changed. Only an open plugin says what it is, a folder of them
  // does not: musicPluginsOpened takes it back if it turns out to be an effect.
  std::set<std::string> musicEffectPlugins_;   // opened once here, and found to be effects
  int musicSetInstrumentPlugin(int n, const std::string& id, std::string& why) {
    using namespace deckboy::music;
    auto& s = musicSong();
    if (n == 0 && static_cast<int>(s.instruments.size()) >= kMaxInstruments) {
      why = "a song has at most 255 instruments";
      return 0;
    }
    if (musicEffectPlugins_.count(id)) {
      why = "that plugin is an effect: add it to a channel";
      return 0;
    }
    musicCapturePlugins();
    pushUndoSnapshot();
    MusicNewInstrument wanted;
    wanted.id = id;
    if (n == 0) {
      Instrument I;
      I.name = musicPluginShortName(id);
      I.end = kMaxInstrumentSeconds;
      I.loopEnd = I.end;
      s.instruments.push_back(I);
      n = musicInst_ = static_cast<int>(s.instruments.size());
      wanted.added = true;
    }
    Instrument& I = s.instruments[static_cast<std::size_t>(n - 1)];
    wanted.was = I.plugin;
    wanted.wasState = I.pluginState;
    // Chosen again while the last choice is still opening: what it goes back to
    // is what was there before that one.
    std::erase_if(musicNewInstruments_, [&](const MusicNewInstrument& last) {
      if (last.n != n) return false;
      if (last.id == I.plugin) {
        wanted.was = last.was;
        wanted.wasState = last.wasState;
        wanted.added = last.added;
      }
      return true;
    });
    if (I.plugin != id) I.pluginState.clear();
    I.plugin = id;
    if (!id.empty()) {
      wanted.n = n;
      musicNewInstruments_.push_back(wanted);
      triggerToast("opening the plugin...");
    }
    if (musicRack_) musicRack_->reopen(StripRef {StripRef::Instrument, n - 1}, 0);
    musicMixInstruments_.clear();   // hand it over again, the same one that crashed included
    musicChanged();
    return n;
  }

  // From the list, without the ones already found to be effects.
  void musicChooseInstrumentPlugin(int n, const SDL_Rect& anchor) {
    std::vector<std::pair<std::string, std::string>> all, choices;
    if (!audioPluginChoices(all)) return;
    for (const auto& c : all) {
      if (!c.first.empty() && !musicEffectPlugins_.count(c.first)) choices.push_back(c);
    }
    const auto* I = musicSong().instrument(n);
    openDropdown("tracker.music.inst.plugin", anchor, choices, I ? I->plugin : std::string(), [this, n](const std::string& id) {
      std::string why;
      if (musicSetInstrumentPlugin(n, id, why) == 0) triggerToast(why, ToastKind::Warning, kToastReadableMs);
    });
  }

  // Its rows, where a clip's region and envelope would be: the plugin has its
  // own. Then its controls, as many as fit; MUSIC INST PARAM reaches the rest.
  void renderMusicPluginInstrument(const SDL_Rect& area, int lineH) {
    using namespace deckboy::music;
    const Instrument* I = musicSong().instrument(musicInst_);
    if (!I) return;
    TTF_Font* mono = fontMono_ ? fontMono_ : fontSmall_;
    const auto plugin = musicInstrumentPlugin(musicInst_);
    int y = area.y;
    int wordW = uiScaled(50);
    for (const char* w : {"NAME", "VST3", "CLIP", "VOL", "REV"}) wordW = std::max(wordW, musicLabelW(w));
    wordW = std::min(wordW, area.w * 2 / 5);
    const auto row = [&](const char* label, const std::string& value, int param, const char* tip, bool bad = false) {
      const SDL_Rect r {area.x, y, area.w, lineH};
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {r.x + uiScaled(2), r.y, wordW, r.h}, label, pal.fgSoft);
      drawTextSafe(controlRenderer_, mono, SDL_Rect {r.x + uiScaled(2) + wordW, r.y, r.w - wordW - uiScaled(4), r.h}, value, bad ? pal.deleteBezel : pal.light, false);
      dashButtons_.push_back({r, QuickAction::TrackerMusic, tip, param});
      y += lineH;
    };
    row("NAME", I->name, musicParam(kMbInstField, kMfName), "The instrument's name, shown on its tile");
    row("VST3", plugin ? plugin->instance().descriptor().name
        : musicInstrumentState(musicInst_) == PluginRack::State::Loading ? deckboy::core::i18n::format("{1}: loading", {musicPluginShortName(I->plugin)})
                                                                         : musicPluginFileName(I->plugin), musicParam(kMbInstPlugin, musicInst_),
        "Which plugin plays it; the same one again starts it afresh", musicInstrumentFailed(musicInst_));
    row("CLIP", I->video.empty() ? std::string("-") : fs::path(I->video).filename().string(), musicParam(kMbInstField, kMfFile), "A clip for its tile to show; the plugin makes the sound");
    row("VOL", hex2(I->vol), musicParam(kMbInstField, kMfVol), "The loudest this instrument gets, 00-40");
    row("REV", hex2(I->reverb), musicParam(kMbInstField, kMfRev), "How much goes into the shared hall, 00-40");
    if (!I->video.empty()) {
      char b[32];
      std::snprintf(b, sizeof(b), "%.3f", I->hit);
      row("HIT", b, musicParam(kMbInstField, kMfHit), "Where the picture hits: a note's hit lands on its row");
    }
    y += uiScaled(4);
    if (!plugin) return;
    const auto& all = plugin->instance().parameters();
    for (std::size_t i = 0; i < all.size() && y + lineH <= area.y + area.h; ++i) {
      if (!all[i].automatable) continue;
      const double v = plugin->instance().parameter(all[i].id);
      musicBar(SDL_Rect {area.x + uiScaled(2), y, area.w - uiScaled(4), lineH - uiScaled(2)}, all[i].name, v,
               std::to_string(static_cast<int>(std::lround(v * 100.0))), kMbInstKnob, static_cast<int>(i), "Press or drag: 0-100%. Right-click: a letter the pattern turns it with", false);
      y += lineH;
    }
  }

  // "<number or name> <0-100>" at the end of a command.
  static bool musicControlWords(const std::vector<std::string>& parts, std::size_t from, std::string& control, double& value) {
    if (parts.size() < from + 2) return false;
    control.clear();
    for (std::size_t i = from; i + 1 < parts.size(); ++i) control += (i > from ? " " : "") + deckboy::music::detail::lower(parts[i]);
    char* end = nullptr;
    value = deckboy::core::utils::finiteStrtod(parts.back().c_str(), &end);
    return end && end != parts.back().c_str() && !*end && value >= 0.0 && value <= 100.0;
  }
  // A control of a plugin that is still opening is turned when it has. What
  // controls it has can only be said then.
  void musicWaitForControl(deckboy::music::StripRef ref, int slot, const std::string& id, const std::vector<std::string>& parts, std::size_t from, const std::string& verb) {
    MusicWaitingControl w {ref, slot, id, {}, 0.0};
    if (verb != "PARAM" || !musicControlWords(parts, from, w.control, w.value)) {
      failRemoteCommand("MUSIC: " + musicPluginFileName(id) + " is still loading");
      return;
    }
    w.value /= 100.0;
    remoteCommandDetail_ = w.control + "=" + parts.back() + " when " + musicPluginFileName(id) + " has opened";
    std::erase_if(musicWaitingControls_, [&](const MusicWaitingControl& o) { return o.ref == ref && o.slot == slot && o.id == id && o.control == w.control; });
    musicWaitingControls_.push_back(std::move(w));
  }

  // MUSIC INST ADD PLUGIN <name> | INST <n> PLUGIN [<name>|OFF] | INST <n> PARAMS |
  //   INST <n> PARAM <number or name> <0-100>. False: it was none of these.
  bool musicPluginInstrumentCommand(const std::vector<std::string>& parts) {
    using namespace deckboy::music;
    const auto word = [&](std::size_t i) { return i < parts.size() ? deckboy::music::detail::upper(parts[i]) : std::string(); };
    const bool add = word(2) == "ADD";
    const std::string verb = word(3);
    if (verb != "PLUGIN" && (add || (verb != "PARAMS" && verb != "PARAM"))) return false;
    int n = 0;
    if (!add) {
      n = static_cast<int>(std::strtol(word(2).c_str(), nullptr, 16));
      if (!musicSong().instrument(n)) {
        failRemoteCommand("MUSIC INST: no such instrument");
        return true;
      }
    }
    const auto say = [&](int k) {
      using State = PluginRack::State;
      musicSyncMixer();
      const Instrument& I = *musicSong().instrument(k);
      const State state = musicInstrumentState(k);
      const auto plugin = musicInstrumentPlugin(k);
      remoteCommandDetail_ = "instrument " + hex2(k) + " plugin=\"" +
                             (I.plugin.empty() ? std::string("none") : plugin ? plugin->instance().descriptor().name : musicPluginFileName(I.plugin)) + "\" state=" +
                             (state == State::Running ? "running" : state == State::Missing ? "missing" : state == State::Crashed ? "crashed"
                              : state == State::TooSlow ? "too-slow" : state == State::Loading ? "loading" : "empty");
      if (plugin) remoteCommandDetail_ += " load=" + std::to_string(static_cast<int>(std::lround(plugin->load() * 100.0f))) + "%";
    };
    if (verb == "PLUGIN") {
      std::string want;
      for (std::size_t i = 4; i < parts.size(); ++i) want += (i > 4 ? " " : "") + parts[i];
      if (want.empty() && !add) {
        say(n);
        return true;
      }
      if (!add && word(4) == "OFF" && parts.size() == 5) {
        if (musicSong().instrument(n)->video.empty()) {
          failRemoteCommand("MUSIC INST PLUGIN OFF: it has no clip of its own");
          return true;
        }
        std::string why;
        musicSetInstrumentPlugin(n, {}, why);
        remoteCommandDetail_ = "instrument " + hex2(n) + " plays its clip";
        return true;
      }
      std::string id, why;
      if (!findAudioPlugin(want, id, why)) {
        failRemoteCommand("MUSIC INST PLUGIN: " + why);
        return true;
      }
      const int made = musicSetInstrumentPlugin(n, id, why);
      if (made == 0) {
        failRemoteCommand("MUSIC INST PLUGIN: " + why);
        return true;
      }
      say(made);
      return true;
    }
    musicSyncMixer();
    const auto plugin = musicInstrumentPlugin(n);
    if (!plugin) {
      const std::string id = musicSong().instrument(n)->plugin;
      if (musicInstrumentState(n) != PluginRack::State::Loading) failRemoteCommand("MUSIC INST " + verb + ": no plugin is running there");
      else musicWaitForControl(StripRef {StripRef::Instrument, n - 1}, 0, id, parts, 4, verb);
      return true;
    }
    const auto& all = plugin->instance().parameters();
    if (verb == "PARAMS") {
      for (std::size_t i = 0; i < all.size() && i < 128; ++i) {
        remoteCommandDetail_ += (i ? "; " : "") + std::to_string(i + 1) + ":" + all[i].name + "=" +
                                std::to_string(static_cast<int>(std::lround(plugin->instance().parameter(all[i].id) * 100.0)));
      }
      return true;
    }
    std::string control;
    double v = 0;
    if (musicControlWords(parts, 4, control, v)) {
      musicCapturePlugins();
      pushUndoSnapshot();
      const std::string said = musicTurnControl(*plugin, nullptr, control, v / 100.0);
      if (!said.empty()) {
        musicCapturePlugins();
        musicChanged();
        remoteCommandDetail_ = said + "=" + parts.back();
        return true;
      }
    }
    failRemoteCommand("MUSIC INST <n> PARAM <number or name> <0-100>");
    return true;
  }

  // ---- the wire --------------------------------------------------------------------
  // MUSIC FX <1-10|S1-S4|MASTER> [ADD <effect> [amount%] | CLEAR | <n> OFF |
  //   <n> BYPASS ON|OFF | <n> MOVE <m> | <n> PLUGIN <name or id> |
  //   <n> PARAMS | <n> PARAM <number or name> <0-100> | <n> <amount%> [a b c d]]
  // As AUDIOFX says it for a cue, so one learned is both.
  std::string musicDescribeStrip(deckboy::music::StripRef ref) {
    using State = deckboy::music::PluginRack::State;
    const auto* strip = deckboy::music::stripAt(musicSong(), ref);
    if (!strip) return {};
    char b[160];
    std::snprintf(b, sizeof(b), "gain=%.1f sends=%02X,%02X,%02X,%02X", strip->db, strip->sends[0], strip->sends[1], strip->sends[2], strip->sends[3]);
    std::string out = b;
    for (std::size_t i = 0; i < strip->fx.size(); ++i) {
      const auto& fx = strip->fx[i];
      const auto pc = [](float v) { return static_cast<int>(std::lround(v * 100.0f)); };
      std::snprintf(b, sizeof(b), "; %zu:%s amount=%d%% a=%d b=%d c=%d d=%d%s", i + 1, deckboy::audiofx::audioEffectToken(fx.kind), pc(fx.amount),
                    pc(fx.paramA), pc(fx.paramB), pc(fx.paramC), pc(fx.paramD), fx.bypassed ? " BYPASSED" : "");
      out += b;
      if (fx.kind != deckboy::audiofx::AudioEffectKind::Plugin) continue;
      const State state = musicRack_ ? musicRack_->state(ref, static_cast<int>(i)) : State::Empty;
      const auto plugin = musicRack_ ? musicRack_->plugin(ref, static_cast<int>(i)) : nullptr;
      out += " plugin=\"" + (fx.pluginId.empty() ? std::string("none") : plugin ? plugin->instance().descriptor().name : state == State::Loading ? musicPluginFileName(fx.pluginId) : audioPluginSlotLabel(fx)) + "\"";
      out += std::string(" state=") + (state == State::Running ? "running" : state == State::Missing ? "missing" : state == State::Crashed ? "crashed"
                                       : state == State::TooSlow ? "too-slow" : state == State::Loading ? "loading" : "empty");
      if (plugin && state == State::Running) {
        std::snprintf(b, sizeof(b), " latency=%d load=%d%%", plugin->latencyFrames(), static_cast<int>(std::lround(plugin->load() * 100.0f)));
        out += b;
      }
    }
    return out;
  }

  // MUSIC PIC <1-10> [ADD <effect> [amount%] | CLEAR | <n> OFF | <n> BYPASS ON|OFF |
  //   <n> MOVE <m> | <n> CHOICE <A|B> <name or number> | <n> COLOUR <#rrggbb> |
  //   <n> LFO <A-G> <on|off|shape|rate|depth|sync|beats> [value] | <n> <amount%> [a b c d e f]]
  // One channel's picture effects, spelt as MUSIC FX spells its sound's.
  std::string musicDescribePicture(int ch) {
    const auto* stack = musicPictureStack(ch);
    std::string out = "channel " + std::to_string(ch + 1) + " picture";
    if (!stack || stack->empty()) return out + ": no effects";
    const auto pc = [](float v) { return static_cast<int>(std::lround(v * 100.0f)); };
    for (std::size_t i = 0; i < stack->size(); ++i) {
      const auto& fx = (*stack)[i];
      char b[200];
      std::snprintf(b, sizeof(b), "; %zu:%s amount=%d%% a=%d b=%d c=%d d=%d e=%d f=%d%s", i + 1, deckboy::effects::cueEffectToken(fx.kind),
                    pc(fx.amount), pc(fx.paramA), pc(fx.paramB), pc(fx.paramC), pc(fx.paramD), pc(fx.paramE), pc(fx.paramF),
                    fx.bypassed ? " BYPASSED" : "");
      out += b;
      std::string moving;
      for (int k = 0; k < 7; ++k) {
        if (fx.lfo[k].on) moving += static_cast<char>('A' + k);
      }
      if (!moving.empty()) out += " lfo=" + moving;
    }
    return out;
  }
  void musicPictureCommand(const std::vector<std::string>& parts) {
    using namespace deckboy::effects;
    const auto word = [&](std::size_t i) { return i < parts.size() ? toUpper(parts[i]) : std::string(); };
    const auto number = [&](std::size_t i, double& out) {
      if (i >= parts.size()) return false;
      char* end = nullptr;
      out = deckboy::core::utils::finiteStrtod(parts[i].c_str(), &end);
      return end != parts[i].c_str() && (!*end || std::string(end) == "%") && std::isfinite(out);
    };
    const int ch = std::atoi(word(2).c_str()) - 1;
    const auto* stack = musicPictureStack(ch);
    if (!stack) {
      failRemoteCommand("MUSIC PIC: a channel, 1-" + std::to_string(musicSong().channelCount()));
      return;
    }
    const std::string verb = word(3);
    double v = 0;
    if (verb.empty()) {
      remoteCommandDetail_ = musicDescribePicture(ch);
      return;
    }
    if (verb == "CLEAR") {
      musicEditPicture(ch, [&](auto& t) {
        deckboy::music::moveKnobs(musicSong(), ch, deckboy::music::KnobLink::Picture, 0, std::vector<int>(t.size(), -1));
        t.clear();
      });
      remoteCommandDetail_ = musicDescribePicture(ch);
      return;
    }
    if (verb == "ADD") {
      const auto kind = cueEffectFromToken(toLower(parts.size() > 4 ? parts[4] : std::string()));
      if (!musicPictureTakes(kind)) {
        failRemoteCommand(kind == CueEffectKind::None ? "MUSIC PIC ADD: unknown effect \"" + (parts.size() > 4 ? parts[4] : std::string()) + "\""
                                                      : std::string("MUSIC PIC ADD: ") + cueEffectToken(kind) + " works on a whole cue only");
        return;
      }
      const int at = musicAddPicture(ch, kind);
      if (at < 0) {
        failRemoteCommand("MUSIC PIC ADD: chain full (6)");
        return;
      }
      if (number(5, v)) {
        musicEditPicture(ch, [&](auto& t) { t[static_cast<std::size_t>(at)].amount = static_cast<float>(std::clamp(v / 100.0, 0.0, 1.0)); }, false);
      }
      remoteCommandDetail_ = musicDescribePicture(ch);
      return;
    }
    double which = 0;
    if (!number(3, which) || which < 1 || which > static_cast<double>(stack->size()) || parts.size() < 5) {
      failRemoteCommand("MUSIC PIC <channel> ADD <effect> | CLEAR | <n> OFF|BYPASS|MOVE|CHOICE|COLOUR|LFO or <n> <amount> [a b c d e f]");
      return;
    }
    const std::size_t at = static_cast<std::size_t>(which) - 1;
    const CueEffectKind kind = (*stack)[at].kind;
    const std::string act = word(4);
    if (act == "OFF") {
      musicEditPicture(ch, [&](auto& t) {
        deckboy::music::moveKnobs(musicSong(), ch, deckboy::music::KnobLink::Picture, 0, musicWithout(t.size(), static_cast<int>(at)));
        t.erase(t.begin() + static_cast<std::ptrdiff_t>(at));
      });
    } else if (act == "BYPASS") {
      const bool on = word(5) == "ON" || (word(5).empty() && !(*stack)[at].bypassed);
      musicEditPicture(ch, [&](auto& t) { t[at].bypassed = on; });
    } else if (act == "MOVE") {
      if (!number(5, v) || v < 1 || v > static_cast<double>(stack->size())) {
        failRemoteCommand("MUSIC PIC MOVE: to a place in the chain");
        return;
      }
      musicEditPicture(ch, [&](auto& t) {
        const auto fx = t[at];
        deckboy::music::moveKnobs(musicSong(), ch, deckboy::music::KnobLink::Picture, 0, musicMoved(t.size(), static_cast<int>(at), static_cast<int>(v) - 1));
        t.erase(t.begin() + static_cast<std::ptrdiff_t>(at));
        t.insert(t.begin() + static_cast<std::ptrdiff_t>(v) - 1, fx);
      });
    } else if (act == "CHOICE") {
      const int w = word(5) == "A" ? 0 : word(5) == "B" ? 1 : -1;
      const auto options = w < 0 ? std::vector<const char*> {} : cueEffectChoiceOptions(kind, w);
      const std::string want = parts.size() > 6 ? toLower(joinParts(parts, 6)) : std::string();
      int pick = -1;
      std::string known;
      for (std::size_t k = 0; k < options.size(); ++k) {
        known += (known.empty() ? "" : ", ") + std::string(options[k]);
        if (toLower(options[k]) == want || std::to_string(k) == want) pick = static_cast<int>(k);
      }
      if (pick < 0) {
        failRemoteCommand(options.empty() ? std::string("MUSIC PIC CHOICE: ") + cueEffectToken(kind) + " has no such choice" : "MUSIC PIC CHOICE: one of " + known);
        return;
      }
      musicEditPicture(ch, [&](auto& t) { (w == 0 ? t[at].choiceA : t[at].choiceB) = pick; });
      remoteCommandDetail_ = options[static_cast<std::size_t>(pick)];
      return;
    } else if (act == "COLOUR") {
      const auto rgb = parts.size() > 5 ? tryParseColor(parts[5]) : std::nullopt;
      if (!rgb || cueEffectColourSlot(kind) < 0) {
        failRemoteCommand(rgb ? std::string("MUSIC PIC COLOUR: ") + cueEffectToken(kind) + " has no colour of its own" : std::string("MUSIC PIC COLOUR: expected #rrggbb"));
        return;
      }
      musicEditPicture(ch, [&](auto& t) {
        t[at].colour = (static_cast<std::uint32_t>(rgb->r) << 16) | (static_cast<std::uint32_t>(rgb->g) << 8) | rgb->b;
      });
    } else if (act == "LFO") {
      // The letters are FX LFO's: A-D, E the amount, F and G the fifth and sixth.
      const std::string slot = word(5);
      if (slot.size() != 1 || slot[0] < 'A' || slot[0] > 'G') {
        failRemoteCommand("MUSIC PIC LFO: slot must be A-D, E for the amount, or F/G for the fifth and sixth sliders");
        return;
      }
      ParamLfo lfo = (*stack)[at].lfo[slot[0] - 'A'];
      if (!setLfoFromRemote(lfo, parts, 6, "MUSIC PIC LFO")) return;
      musicEditPicture(ch, [&](auto& t) { t[at].lfo[slot[0] - 'A'] = lfo; });
    } else {
      double values[7] {};
      int given = 0;
      while (given < 7 && number(static_cast<std::size_t>(4 + given), values[given])) ++given;
      if (given == 0) {
        failRemoteCommand("MUSIC PIC <channel> <n>: OFF, BYPASS, MOVE, CHOICE, COLOUR, LFO or <amount> [a b c d e f]");
        return;
      }
      musicEditPicture(ch, [&](auto& t) {
        for (int i = 0; i < given; ++i) {
          const float x = static_cast<float>(std::clamp(values[i] / 100.0, 0.0, 1.0));
          if (i == 0) t[at].amount = x;
          else cueEffectParam(t[at], i - 1) = x;
        }
      });
    }
    remoteCommandDetail_ = musicDescribePicture(ch);
  }

  // True when `sub` was one of the mix's words, whether or not it worked.
  bool handleMusicMixCommand(const std::string& sub, const std::vector<std::string>& parts) {
    using namespace deckboy::music;
    if (sub != "FX" && sub != "GAIN" && sub != "SEND" && sub != "SENDS" && sub != "VIEW" && sub != "PAN" && sub != "PIC" &&
        sub != "KNOB" && sub != "SLIDE") return false;
    const auto word = [&](std::size_t i) { return i < parts.size() ? deckboy::music::detail::upper(parts[i]) : std::string(); };
    const auto rest = [&](std::size_t from, std::size_t to) {
      std::string t;
      for (std::size_t i = from; i < std::min(to, parts.size()); ++i) t += (i > from ? " " : "") + parts[i];
      return t;
    };
    const auto number = [&](std::size_t i, double& out) {
      if (i >= parts.size()) return false;
      char* end = nullptr;
      out = deckboy::core::utils::finiteStrtod(parts[i].c_str(), &end);
      return end != parts[i].c_str() && (!*end || std::string(end) == "%") && std::isfinite(out);
    };
    auto& s = musicSong();
    if (sub == "VIEW") {
      const std::string v = word(2);
      if (v != "PATTERN" && v != "FX" && v != "MIX") {
        failRemoteCommand("MUSIC VIEW: PATTERN, FX or MIX");
        return true;
      }
      // MUSIC VIEW FX|MIX [strip] [SOUND|PICTURE]: which strip's effects, and which of its two chains.
      StripRef chosen = musicStrip_;
      bool picture = musicChainPicture_;
      for (std::size_t i = 3; i < parts.size(); ++i) {
        if (word(i) == "SOUND" || word(i) == "PICTURE") picture = word(i) == "PICTURE";
        else if (!musicParseStrip(parts[i], chosen)) {
          failRemoteCommand("MUSIC VIEW FX|MIX [strip] [SOUND|PICTURE]");
          return true;
        }
      }
      musicView_ = v == "MIX" ? MusicView::Mix : v == "FX" ? MusicView::Fx : MusicView::Pattern;
      musicStrip_ = chosen;
      musicChainPicture_ = picture;
      if (parts.size() > 3) {
        musicStripFollows_ = chosen.kind == StripRef::Channel;
        if (musicStripFollows_) musicCh_ = chosen.which;
      }
      remoteCommandDetail_ = "view " + deckboy::music::detail::lower(v);
      return true;
    }
    if (sub == "PIC") {
      musicPictureCommand(parts);
      return true;
    }
    if (sub == "KNOB" || sub == "SLIDE") {
      if (sub == "KNOB") musicKnobCommand(parts);
      else musicSlideCommand(parts);
      return true;
    }
    if (sub == "PAN") {
      const int ch = std::atoi(word(2).c_str());
      double v = 0;
      if (ch < 1 || ch > s.channelCount() || !number(3, v) || v < -100 || v > 100) {
        failRemoteCommand("MUSIC PAN <channel> <-100 left to 100 right>");
        return true;
      }
      pushUndoSnapshot();
      s.channels[static_cast<std::size_t>(ch - 1)].pan = std::clamp(static_cast<int>(std::lround(128.0 + v * 1.28)), 0, 255);
      musicChanged();
      remoteCommandDetail_ = "channel " + std::to_string(ch) + " pan " + hex2(s.channels[static_cast<std::size_t>(ch - 1)].pan);
      return true;
    }
    if (sub == "SENDS") {
      const std::string verb = word(2);
      double n = 0;
      if (verb == "ADD") {
        if (!musicAddSend(rest(3, parts.size()))) {
          failRemoteCommand("MUSIC SENDS ADD: at most 4 sends");
          return true;
        }
      } else if (verb == "DEL" && number(3, n) && n >= 1 && n <= static_cast<double>(s.sends.size())) {
        musicDeleteSend(static_cast<int>(n) - 1);
      } else if (verb == "NAME" && number(3, n) && n >= 1 && n <= static_cast<double>(s.sends.size())) {
        pushUndoSnapshot();
        s.sends[static_cast<std::size_t>(n) - 1].name = rest(4, parts.size()).substr(0, 16);
        musicChanged();
      } else if (!verb.empty()) {
        failRemoteCommand("MUSIC SENDS ADD [name] | DEL <n> | NAME <n> <name>");
        return true;
      }
      remoteCommandDetail_ = std::to_string(s.sends.size()) + " sends";
      for (std::size_t k = 0; k < s.sends.size(); ++k) remoteCommandDetail_ += "; S" + std::to_string(k + 1) + " " + s.sends[k].name;
      return true;
    }
    StripRef ref;
    if (!musicParseStrip(parts.size() > 2 ? parts[2] : std::string(), ref)) {
      failRemoteCommand("MUSIC " + sub + ": a channel (1-" + std::to_string(s.channelCount()) + "), a send (S1-S4) or MASTER");
      return true;
    }
    if (sub == "GAIN") {
      double db = 0;
      if (parts.size() > 3 && word(3) == "OFF") db = kStripOffDb;
      else if (!number(3, db) || db < kStripOffDb || db > kStripTopDb) {
        failRemoteCommand("MUSIC GAIN <strip> <-60 to 12 dB>");
        return true;
      }
      musicEditStrip(ref, [&](Strip& t) { t.db = db; });
      remoteCommandDetail_ = musicDescribeStrip(ref);
      return true;
    }
    if (sub == "SEND") {
      double n = 0;
      char* end = nullptr;
      const long v = parts.size() > 4 ? std::strtol(parts[4].c_str(), &end, 16) : -1;
      if (ref.kind != StripRef::Channel || !number(3, n) || n < 1 || n > static_cast<double>(s.sends.size()) || !end || *end || v < 0 || v > 64) {
        failRemoteCommand("MUSIC SEND <channel> <send, 1-" + std::to_string(s.sends.size()) + "> <00-40, hex>");
        return true;
      }
      musicEditStrip(ref, [&](Strip& t) { t.sends[static_cast<std::size_t>(n) - 1] = static_cast<int>(v); });
      remoteCommandDetail_ = musicDescribeStrip(ref);
      return true;
    }
    // MUSIC FX
    const Strip& strip = *stripAt(s, ref);
    const std::string verb = word(3);
    if (verb.empty()) {
      remoteCommandDetail_ = musicDescribeStrip(ref);
      return true;
    }
    if (verb == "CLEAR") {
      musicCapturePlugins();
      musicEditStrip(ref, [&](Strip& t) {
        moveKnobs(s, ref.which, ref.kind, ref.which, std::vector<int>(t.fx.size(), -1));
        t.fx.clear();
      });
      remoteCommandDetail_ = musicDescribeStrip(ref);
      return true;
    }
    if (verb == "ADD") {
      const auto kind = deckboy::audiofx::audioEffectKindFromToken(toLower(parts.size() > 4 ? parts[4] : std::string()));
      if (kind == deckboy::audiofx::AudioEffectKind::None) {
        std::string known;
        for (const auto& [token, label] : audioEffectChoices()) known += (known.empty() ? "" : " ") + token;
        failRemoteCommand("MUSIC FX ADD: one of " + known);
        return true;
      }
      const int at = musicAddEffect(ref, kind);
      if (at < 0) {
        failRemoteCommand("MUSIC FX ADD: chain full (8)");
        return true;
      }
      if (double amount = 0; number(5, amount)) {
        musicEditStrip(ref, [&](Strip& t) { t.fx[static_cast<std::size_t>(at)].amount = static_cast<float>(std::clamp(amount / 100.0, 0.0, 1.0)); }, false);
      }
      remoteCommandDetail_ = musicDescribeStrip(ref);
      return true;
    }
    double which = 0;
    if (!number(3, which) || which < 1 || which > static_cast<double>(strip.fx.size()) || parts.size() < 5) {
      failRemoteCommand("MUSIC FX <strip> ADD <effect> | CLEAR | <n> OFF|BYPASS|MOVE|PLUGIN|PARAMS|PARAM or <n> <amount> [a b c d]");
      return true;
    }
    const int slot = static_cast<int>(which) - 1;
    const auto at = static_cast<std::size_t>(slot);
    const std::string act = word(4);
    double v = 0;
    if (act == "OFF") {
      musicCapturePlugins();
      musicEditStrip(ref, [&](Strip& t) {
        moveKnobs(s, ref.which, ref.kind, ref.which, musicWithout(t.fx.size(), slot));
        t.fx.erase(t.fx.begin() + slot);
      });
    } else if (act == "BYPASS") {
      musicToggleEffect(ref, slot, word(5) == "OFF" || (word(5).empty() && strip.fx[at].bypassed));
    } else if (act == "MOVE") {
      if (!number(5, v) || v < 1 || v > static_cast<double>(strip.fx.size())) {
        failRemoteCommand("MUSIC FX MOVE: to a place in the chain");
        return true;
      }
      const auto to = static_cast<std::size_t>(v) - 1;
      musicEditStrip(ref, [&](Strip& t) {
        const auto fx = t.fx[at];
        moveKnobs(s, ref.which, ref.kind, ref.which, musicMoved(t.fx.size(), slot, static_cast<int>(to)));
        t.fx.erase(t.fx.begin() + slot);
        t.fx.insert(t.fx.begin() + static_cast<std::ptrdiff_t>(to), fx);
      });
    } else if (act == "PLUGIN") {
      const std::string want = rest(5, parts.size());
      std::string id, why;
      if (!findAudioPlugin(want, id, why)) {
        failRemoteCommand("MUSIC FX PLUGIN: " + why);
        return true;
      }
      if (!musicSetPlugin(ref, slot, id)) {
        failRemoteCommand("MUSIC FX PLUGIN: could not load it");
        return true;
      }
      musicSyncMixer();
    } else if (act == "PARAMS" || act == "PARAM") {
      const auto plugin = musicRack_ ? musicRack_->plugin(ref, slot) : nullptr;
      if (!plugin) {
        if (!musicRack_ || musicRack_->state(ref, slot) != PluginRack::State::Loading) failRemoteCommand("MUSIC FX " + act + ": no plugin is running there");
        else musicWaitForControl(ref, slot, strip.fx[at].pluginId, parts, 5, act);
        return true;
      }
      auto& instance = plugin->instance();
      const auto& all = instance.parameters();
      if (act == "PARAMS") {
        for (std::size_t i = 0; i < all.size() && i < 128; ++i) {
          remoteCommandDetail_ += (i ? "; " : "") + std::to_string(i + 1) + ":" + all[i].name + "=" +
                                  std::to_string(static_cast<int>(std::lround(instance.parameter(all[i].id) * 100.0)));
        }
        return true;
      }
      std::string control;
      if (!musicControlWords(parts, 5, control, v)) {
        failRemoteCommand("MUSIC FX PARAM <number or name> <0-100>: PARAMS lists them");
        return true;
      }
      std::string said;
      musicEditStrip(ref, [&](Strip& t) { said = musicTurnControl(*plugin, &t.fx[at], control, v / 100.0); });
      if (said.empty()) failRemoteCommand("MUSIC FX PARAM <number or name> <0-100>: PARAMS lists them");
      else remoteCommandDetail_ = said + "=" + parts.back();
      return true;
    } else {
      double values[5] {};
      int given = 0;
      while (given < 5 && number(static_cast<std::size_t>(4 + given), values[given])) ++given;
      if (given == 0) {
        failRemoteCommand("MUSIC FX <strip> <n>: OFF, BYPASS, MOVE, PLUGIN, PARAMS, PARAM or <amount> [a b c d]");
        return true;
      }
      musicEditStrip(ref, [&](Strip& t) {
        for (int i = 0; i < given; ++i) {
          const float x = static_cast<float>(std::clamp(values[i] / 100.0, 0.0, 1.0));
          if (i == 0) t.fx[at].amount = x;
          else musicKnob(t.fx[at], i - 1) = x;
        }
      });
    }
    remoteCommandDetail_ = musicDescribeStrip(ref);
    return true;
  }
