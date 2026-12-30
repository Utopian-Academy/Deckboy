// SPDX-License-Identifier: GPL-3.0-or-later
// Links the public codec without main.cpp. No windows, audio or media decode.
#include "core/show_file.hpp"
#include "core/fs.hpp"
#include "engine/isf_project_assets.hpp"
#include <cmath>
#include <fstream>
#include <limits>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>

namespace fs = dbfs;
static void require(bool ok, const std::string& what) {
  if (!ok) throw std::runtime_error(what);
}
static std::string bytes(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  require(bool(in), "read " + path.string());
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
static Project roundTrip(const fs::path& first, const fs::path& second) {
  Project loaded = deckboy::showfile::load(first.string());
  require(deckboy::showfile::save(second.string(), loaded), "save " + second.string());
  const auto a = bytes(first), b = bytes(second);
  require(a == b, "byte mismatch: " + first.string() + " -> " + second.string());
  std::cout << first.filename().string() << ": " << a.size() << " bytes, identical\n";
  return loaded;
}
int main(int argc, char** argv) {
  try {
    require(argc >= 2 && argc <= 3, "usage: show-file-check OUTPUT_DIR [DESK_SHOW]");
    const fs::path dir(argv[1]);
    fs::create_directories(dir);
    Project project;
    project.decks.resize(2);
    for (int d = 0; d < 2; ++d) {
      for (const auto kind : {CueKind::Video, CueKind::Pattern, CueKind::Text}) {
        Cue cue;
        cue.kind = kind;
        cue.name = "Fixture";
        cue.path = kind == CueKind::Video ? "media/clip.mp4" :
                   kind == CueKind::Pattern ? "pattern://smpte-bars" : "text://fixture";
        project.decks[d].cues.push_back(cue);
      }
    }
    // As the desk does before editing, give new decks/cues their generated
    // identities and normalized defaults. Test values are applied AFTER this.
    const auto seed = dir / "seed.deckboy";
    require(deckboy::showfile::save(seed.string(), project), "seed save");
    project = deckboy::showfile::load(seed.string());
    project.title = "Codec\tfixture\\with\nUnicode \xc3\xa9";
    {
      Project neon;
      neon.decks.resize(1);
      Cue fresh;
      fresh.kind = CueKind::Pattern;
      fresh.path = "neondrift";
      fresh.name = "New Detail";
      require(!fresh.neonDrift.nativeRaster, "new Neon cue defaults to Detail raster");
      Cue old = fresh;
      old.name = "Existing Native";
      old.neonDrift.nativeRaster = true;
      Cue assets = fresh;
      assets.name = "Detail with assets";
      assets.neonDrift.picture = "custom/frame|clip.mp4";
      assets.neonDrift.logo = "custom/logo%file.png";
      assets.neonDrift.models = {"custom/a;b.obj", "custom/second.glb"};
      // Match the desk and the main fixture above: initialize generated
      // identities/defaults before applying the values under test. The codec
      // normalizes them on load, so comparing an unseeded first save against
      // a normalized second save would fail for unrelated fields.
      neon.decks[0].cues = {fresh, fresh, fresh};
      const auto neonSeed = dir / "neon-raster-seed.deckboy";
      require(deckboy::showfile::save(neonSeed.string(), neon), "seed Neon raster fixture");
      neon = deckboy::showfile::load(neonSeed.string());
      require(neon.decks.size() == 1 && neon.decks[0].cues.size() == 3,
              "Neon seed retains all three cues");
      const Cue values[] = {fresh, old, assets};
      for (int i = 0; i < 3; ++i) {
        auto& cue = neon.decks[0].cues[i];
        cue.name = values[i].name;
        cue.neonDrift = values[i].neonDrift;
      }
      const auto a = dir / "neon-raster.deckboy";
      const auto b = dir / "neon-raster-again.deckboy";
      require(deckboy::showfile::save(a.string(), neon), "save Neon raster modes");
      const auto reopened = roundTrip(a, b);
      const auto& cues = reopened.decks[0].cues;
      require(cues.size() == 3 && !cues[0].neonDrift.nativeRaster &&
                  cues[1].neonDrift.nativeRaster && !cues[2].neonDrift.nativeRaster,
              "Neon raster modes roundtrip");
      require(cues[2].neonDrift == assets.neonDrift, "optional Neon assets retain exact fields");
      // Restore pre-mode saved strings by removing only the appended token.
      std::string legacyText = bytes(a);
      std::size_t at = 0;
      int removed = 0;
      while ((at = legacyText.find("|detail\t", at)) != std::string::npos) {
        legacyText.erase(at, 7);
        ++removed;
      }
      require(removed == 2, "only Detail cues append a mode token");
      const auto legacy = dir / "neon-raster-legacy.deckboy";
      { std::ofstream out(legacy, std::ios::binary); out << legacyText; }
      const auto restored = deckboy::showfile::load(legacy.string());
      for (const auto& c : restored.decks[0].cues)
        require(c.neonDrift.nativeRaster, "pre-mode Neon show preserves Native raster");
      auto oldAssets = assets.neonDrift;
      oldAssets.nativeRaster = true;
      require(restored.decks[0].cues[2].neonDrift == oldAssets,
              "legacy own-asset fields retain their indices");
      // An unrecognized appended mode must fall back to Native just as an
      // absent token does, without corrupting the existing own-asset fields.
      std::string invalidText = bytes(a);
      at = 0;
      int replaced = 0;
      while ((at = invalidText.find("|detail\t", at)) != std::string::npos) {
        invalidText.replace(at, 7, "|unknown-raster");
        ++replaced;
      }
      require(replaced == 2, "invalid raster fixture edits only Detail tokens");
      const auto invalid = dir / "neon-raster-invalid.deckboy";
      { std::ofstream out(invalid, std::ios::binary); out << invalidText; }
      const auto fallback = deckboy::showfile::load(invalid.string());
      require(fallback.decks.size() == 1 && fallback.decks[0].cues.size() == 3,
              "unknown raster mode retains all cues");
      for (const auto& c : fallback.decks[0].cues)
        require(c.neonDrift.nativeRaster, "unknown raster mode falls back to Native");
      require(fallback.decks[0].cues[2].neonDrift == oldAssets,
              "unknown raster mode leaves own-assets intact");
    }
    {
      auto& m=project.decks[0].cues[1];m.cueTransitionStyle="matte";
      m.matteWipe.path="project://mattes/field with spaces.fs";m.matteWipe.layout=deckboy::matte_wipe::Layout::Fill;
      m.matteWipe.feather=0.125;m.matteWipe.invert=true;
      const auto a=dir/"matte-codec.deckboy", b=dir/"matte-codec-again.deckboy";
      require(deckboy::showfile::save(a.string(),project),"matte save");
      const auto reopened=roundTrip(a,b);
      const auto& c=reopened.decks[0].cues[1];
      require(c.cueTransitionStyle=="matte"&&c.matteWipe.path==m.matteWipe.path&&c.matteWipe.layout==m.matteWipe.layout&&
              c.matteWipe.feather==0.125&&c.matteWipe.invert&&!c.matteAsset,"matte roundtrip, runtime not serialized");
      const auto& old=reopened.decks[0].cues[0].matteWipe;
      require(old.path.empty()&&old.layout==deckboy::matte_wipe::Layout::Fit&&old.feather==0.08&&!old.invert,"legacy defaults");
      m.matteWipe={};m.cueTransitionStyle.clear();
    }

    for (auto& deck : project.decks) {
      for (auto& cue : deck.cues) {
        cue.audioChannelMode = cue.kind == CueKind::Video ? 1 : 2;
        cue.audioMatrix = {{0, 7, 0.5f}, {7, 0, 1.0f}};
        cue.duration = 12.0;
        cue.comment = "Comment\twith\nUnicode \xc3\xa9";
        cue.section = "Section\\name";
        cue.inPointSeconds = cue.kind == CueKind::Video ? 1.25 : 0.0;
        cue.outPointSeconds = cue.kind == CueKind::Video ? 8.5 : 0.0;
        cue.fadeInSeconds = 0.75;
        cue.fadeOutSeconds = 1.5;
        cue.outputScaleX = 1.25f;
        cue.outputRotationDegrees = 27.0f;
        cue.cropLeft = 0.125f;
        cue.flipHorizontal = true;
        cue.flipVertical = true;
        cue.geometryLfo[0].on = true;
        cue.geometryLfo[0].rateHz = 0.75f;
        cue.geometryLfo[0].depth = 0.25f;
        cue.geometryLfo[0].lo = 0.25f;   // limits (tagged field)
        cue.geometryLfo[0].hi = 0.75f;
        cue.paramLfo[7].on = true;       // an oscillator on any number (Cue::paramLfo)
        cue.paramLfo[7].rateHz = 1.5f;
        cue.paramLfo[7].depth = 0.625f;
        cue.paramLfo[123].on = false;    // switched off but shaped: kept
        cue.paramLfo[123].rateHz = 2.0f;
        cue.paramLfo[9];                 // untouched: not written
        deckboy::effects::CueEffect fx;
        fx.kind = deckboy::effects::CueEffectKind::Blur;
        fx.amount = 0.375f;
        cue.effects = {fx};
        cue.textBody = "First\tline\nSecond \\ line";
      }
    }
    // OBJECT AUDIO: one cue placed in the room (its own line after the cue),
    // and the speakers: a pair placed, one channel placed, one not.
    // A keyed optical record must round-trip without shifting existing fields.
    auto& opticalCue = project.decks[1].cues[1];
    opticalCue.path = "pattern://optical-lab";
    opticalCue.opticalLab = {2, 1, 54321u, 17.0, 66.0, 875.0, 600.0, 35.0, 72.0};
    project.decks[1].cues[0].audioObject = {true, 0.25f, -0.5f, 0.375f};
    {
      NamedAudioOutput foh;
      foh.name = "FOH";
      foh.placed = true;
      foh.speakerX = {-0.75f, 0.5f};
      foh.speakerY = {1.0f, 0.875f};
      NamedAudioOutput sub;
      sub.name = "SUB";
      sub.firstChannel = 3;
      sub.width = 1;
      sub.placed = true;
      sub.speakerX = {0.0f, 0.0f};
      sub.speakerY = {-0.25f, 0.0f};
      NamedAudioOutput mon;
      mon.name = "MON";
      mon.firstChannel = 4;
      mon.width = 1;
      project.namedAudioOutputs = {foh, sub, mon};
      project.audioRoomWidthM = 24.5f;
      project.audioRoomDepthM = 12.0f;
      project.audioRoomDelays = false;
    }
    project.outputs.resize(1);
    auto& output = project.outputs[0];
    output.aoiLeft = 0.125f;
    output.aoiTop = 0.25f;
    output.aoiRight = 0.0625f;
    output.aoiBottom = 0.125f;
    output.outputFlipHorizontal = true;
    output.outputFlipVertical = true;
    output.outputOrientationDegrees = 270;
    output.matteAspect = "2.39:1";
    output.matteOpacity = 0.5;
    output.outputDelayMs = 321;
    const auto first = dir / "synthetic.deckboy";
    require(deckboy::showfile::save(first.string(), project), "synthetic save");
    const auto loaded = roundTrip(first, dir / "synthetic-again.deckboy");
    {
      std::istringstream input(bytes(first));
      std::ostringstream old;
      std::string line;
      while (std::getline(input, line)) {
        if (line.rfind("cue\t", 0) == 0) {
          // Everything after vs + 238: #13's slot, the comment and section,
          // then Illusion's rotation, the wiggle, the layer styles, Sutekh's
          // controls and (12-17) the Tone's sweep and identify, a Swirl's mode,
          // Neon Drift's controls, (12-22) its tempo (12-23) live upscale and (12-24) hard pixels.
          for (int n = 0; n < 12; ++n) line.erase(line.find_last_of('\t'));
        }
        old << line << '\n';
      }
      const auto legacy = dir / "before-pro-player.deckboy";
      { std::ofstream out(legacy); out << old.str(); }
      const auto before = deckboy::showfile::load(legacy.string());
      require(before.decks.size() == loaded.decks.size(), "legacy deck count");
      for (const auto& deck : before.decks) for (const auto& cue : deck.cues) {
        require(cue.comment.empty() && cue.section.empty(), "legacy metadata defaults empty");
        require(cue.audioChannelMode == (cue.kind == CueKind::Video ? 1 : 2), "legacy audio field preserved");
      }
      std::cout << "Pro Player: escaped metadata round trip and 3-field legacy tail pass\n";
    }
    require(loaded.title == project.title && loaded.decks.size() == 2, "title/decks preserved");
    const auto optical = loaded.decks[1].cues[1].opticalLab;
    require(optical.mode == 2 && optical.motion == 1 && optical.seed == 54321u &&
            optical.period == 17.0 && optical.density == 66.0 && optical.thickness == 875.0 &&
            optical.wavelength == 600.0 && optical.angle == 35.0 && optical.brightness == 72.0,
            "optical settings round-trip");
    require(loaded.decks[0].cues[1].opticalLab.seed == 1u,
            "optical settings do not leak to another cue");
    {
      const Cue::AudioObject want {true, 0.25f, -0.5f, 0.375f};
      require(loaded.decks[1].cues[0].audioObject == want, "a cue's place in the room preserved");
      require(!loaded.decks[0].cues[0].audioObject.on && !loaded.decks[1].cues[1].audioObject.on,
              "and only on the cue that has one");
      require(loaded.namedAudioOutputs.size() == 3, "named outputs preserved");
      const auto& foh = loaded.namedAudioOutputs[0];
      const auto& sub = loaded.namedAudioOutputs[1];
      require(foh.placed && foh.speakerX[0] == -0.75f && foh.speakerX[1] == 0.5f &&
              foh.speakerY[0] == 1.0f && foh.speakerY[1] == 0.875f, "a pair's two speakers preserved");
      require(sub.placed && sub.width == 1 && sub.speakerX[0] == 0.0f && sub.speakerY[0] == -0.25f,
              "one channel's speaker preserved");
      require(!loaded.namedAudioOutputs[2].placed, "an output never placed stays out of the room");
      require(loaded.audioRoomWidthM == 24.5f && loaded.audioRoomDepthM == 12.0f && !loaded.audioRoomDelays,
              "the room's size and its delays switch preserved");
      std::cout << "Object audio: a cue's place and the speakers round trip\n";
    }
    const auto& loadedOutput = loaded.outputs.at(0);
    require(loadedOutput.aoiLeft == output.aoiLeft && loadedOutput.aoiTop == output.aoiTop &&
            loadedOutput.aoiRight == output.aoiRight && loadedOutput.aoiBottom == output.aoiBottom &&
            loadedOutput.outputFlipHorizontal && loadedOutput.outputFlipVertical &&
            loadedOutput.outputOrientationDegrees == 270 && loadedOutput.matteAspect == "2.39:1" &&
            loadedOutput.matteOpacity == 0.5 && loadedOutput.outputDelayMs == 321, "output AREA fields preserved");
    for (std::size_t d = 0; d < 2; ++d) {
      require(loaded.decks[d].cues.size() == 3, "three cue kinds preserved");
      for (std::size_t c = 0; c < 3; ++c) {
        const auto& cue = loaded.decks[d].cues[c];
        require(cue.comment == project.decks[d].cues[c].comment &&
                cue.section == project.decks[d].cues[c].section, "Pro Player metadata preserved");
        require(cue.kind == project.decks[d].cues[c].kind &&
                cue.inPointSeconds == (cue.kind == CueKind::Video ? 1.25 : 0.0) &&
                cue.outPointSeconds == (cue.kind == CueKind::Video ? 8.5 : 0.0) &&
                cue.fadeInSeconds == 0.75 && cue.fadeOutSeconds == 1.5 &&
                cue.outputScaleX == 1.25f && cue.outputRotationDegrees == 27.0f &&
                cue.cropLeft == 0.125f && cue.flipHorizontal && cue.flipVertical &&
                cue.geometryLfo[0].on && cue.geometryLfo[0].rateHz == 0.75f &&
                cue.geometryLfo[0].depth == 0.25f && cue.geometryLfo[0].lo == 0.25f && cue.geometryLfo[0].hi == 0.75f &&
                cue.paramLfo.size() == 2 && cue.paramLfo.at(7).on && cue.paramLfo.at(7).rateHz == 1.5f &&
                cue.paramLfo.at(7).depth == 0.625f && !cue.paramLfo.at(123).on && cue.paramLfo.at(123).rateHz == 2.0f &&
                cue.effects.size() == 1 &&
                cue.effects[0].kind == deckboy::effects::CueEffectKind::Blur &&
                cue.effects[0].amount == 0.375f && cue.textBody == project.decks[d].cues[c].textBody,
                "non-default fields preserved");
      }
    }
    for (const auto& deck : loaded.decks) for (const auto& cue : deck.cues) {
      require(cue.audioChannelMode == (cue.kind == CueKind::Video ? 1 : 2), "discrete audio mode roundtrip");
      require(cue.audioMatrix.size() == 2 && cue.audioMatrix[1].source == 7, "eight-source matrix roundtrip");
    }
    std::cout << "2 decks, 6 cues, 3 kinds: non-default fields preserved\n";

    // A pre-mode show has no trailing field and must keep selected-track stereo.
    {
      const auto oldFile = dir / "legacy-audio.deckboy";
      std::istringstream input(bytes(seed));
      std::ofstream old(oldFile, std::ios::binary);
      std::string line;
      while (std::getline(input, line)) {
        if (line.rfind("cue\t", 0) == 0) line.erase(line.find_last_of('\t'));
        old << line << '\n';
      }
      old.close();
      const auto legacy = deckboy::showfile::load(oldFile.string());
      for (const auto& deck : legacy.decks) for (const auto& cue : deck.cues)
        require(cue.audioChannelMode == 0, "old show retains selected-track stereo");
    }

    // DESK SETTINGS are this computer's: a show file never holds them, and
    // laying the desk's lines over a show sets them and nothing else.
    {
      const auto keys = deckboy::showfile::deskSettingKeys();
      const std::string factoryLines = deckboy::showfile::deskSettingLines(Project {});
      for (const auto& key : keys) {
        require(factoryLines.find("\n" + key + "\t") != std::string::npos ||
                factoryLines.rfind(key + "\t", 0) == 0,
                "desk key is a real setting the show file writes: " + key);
      }
      Project desk = loaded;
      desk.theme = "desk-theme";
      desk.language = "de";
      desk.uiSoundsEnabled = false;
      desk.allowRemoteNetwork = true;
      desk.goGuardMs = 400;
      desk.deskLayoutSplits = {{"left", 0.3}, {"right", 0.6}};
      desk.jumpMode = "load";
      const auto deskShow = dir / "desk-keys.deckboy";
      require(deckboy::showfile::save(deskShow.string(), desk), "save with desk settings");
      const std::string file = bytes(deskShow);
      for (const auto& key : keys) {
        require(file.find("\n" + key + "\t") == std::string::npos && file.rfind(key + "\t", 0) != 0,
                "a show file leaves out desk setting " + key);
      }
      require(file.rfind("title\t", 0) == 0, "a show file still starts with its title");
      require(file.find("\njump_mode\t") != std::string::npos, "a show setting stays in the show file");

      const std::string lines = deckboy::showfile::deskSettingLines(desk);
      require(lines.find("theme\tdesk-theme\n") != std::string::npos, "the desk's lines carry the theme");
      require(lines.find("jump_mode") == std::string::npos, "the desk's lines carry no show setting");
      Project show = loaded;
      show.theme = "show-theme";
      show.jumpMode = "trigger";
      deckboy::showfile::applyDeskSettingLines(show, lines);
      require(show.theme == "desk-theme" && show.language == "de" && !show.uiSoundsEnabled &&
              show.allowRemoteNetwork && show.goGuardMs == 400 && show.deskLayoutSplits.size() == 2,
              "the desk's lines set the desk's settings");
      require(show.jumpMode == "trigger" && show.decks.size() == 2 && show.decks[0].cues.size() == 3,
              "and leave the show's alone");
      // A desk with no splits clears an old show's: written out as none.
      Project noSplits = desk;
      noSplits.deskLayoutSplits.clear();
      deckboy::showfile::applyDeskSettingLines(show, deckboy::showfile::deskSettingLines(noSplits));
      require(show.deskLayoutSplits.empty(), "a desk with no splits clears a show's");
      // Only desk keys are read: a hand-edited line cannot reach into the show.
      deckboy::showfile::applyDeskSettingLines(show, "# a comment\njump_mode\tcut\ntheme\tother\n");
      require(show.jumpMode == "trigger" && show.theme == "other", "only desk keys are read from desk lines");
      std::cout << keys.size() << " desk settings: kept out of the show file, laid over a show\n";
    }
    {   // THE SAMPLER (core/sampler.hpp): pad modes, patterns and pattern song rows survive a save
      namespace sp = deckboy::sampler;
      Project show;
      show.decks.resize(2);
      for (int k = 0; k < 3; ++k) {
        Cue c;
        c.kind = CueKind::Pattern;
        c.path = "pattern://full-red";
        c.id = "pad-" + std::to_string(k);
        show.decks[1].cues.push_back(c);
      }
      auto& ds = show.decks[1].sampler;
      ds.modes["pad-0"] = sp::PadMode::Loop;
      ds.modes["pad-2"] = sp::PadMode::Hold;
      ds.patterns[4].bars = 1;
      ds.patterns[4].fit();
      ds.patterns[4].steps[0] = "pad-0";
      ds.patterns[4].steps[2] = "pad-2";
      show.song = {{0, 2, -1}, {1, 3, 4}};
      const auto file = dir / "sampler.deckboy";
      require(deckboy::showfile::save(file.string(), show), "sampler save");
      const Project back = deckboy::showfile::load(file.string());
      require(back.decks.size() == 2, "sampler: both playlists back");
      const auto& bs = back.decks[1].sampler;
      require(bs.modeFor("pad-0") == sp::PadMode::Loop && bs.modeFor("pad-1") == sp::PadMode::One &&
              bs.modeFor("pad-2") == sp::PadMode::Hold, "sampler: pad modes back (ONE is the default)");
      require(bs.patterns[4].bars == 1 && bs.patterns[4].steps.size() == 4 && bs.patterns[4].steps[0] == "pad-0" &&
              bs.patterns[4].steps[1].empty() && bs.patterns[4].steps[2] == "pad-2", "sampler: a pattern with a rest back");
      require(back.decks[0].sampler.empty(), "sampler: an unused playlist writes nothing");
      require(back.song.size() == 2 && back.song[0].pattern == -1 && back.song[0].repeats == 2 &&
              back.song[1].playlist == 1 && back.song[1].pattern == 4 && back.song[1].repeats == 3,
              "sampler: a song's pattern row back beside a playlist row");
      // the timing rules
      require(sp::landingBeat(3.2, 1) == 4.0 && sp::landingBeat(3.2, 4) == 4.0 && sp::landingBeat(4.0, 4) == 4.0 &&
              sp::landingBeat(3.2, 0) == 3.2, "sampler: a tap lands on the next beat or bar, or at once");
      require(sp::recordStep(bs.patterns[4], 8.0, 9.9) == 2 && sp::recordStep(bs.patterns[4], 8.0, 11.6) == 0,
              "sampler: a recorded tap snaps to the nearest beat, round the loop");
      require(sp::stepAt(bs.patterns[4], 8.0, 13.0) == 1 && sp::beatsCrossed(2.9, 4.1).size() == 2,
              "sampler: the step playing, and each beat crossed once");
      std::cout << "sampler: pad modes, patterns and pattern song rows round-trip\n";
    }
    // NOT A NUMBER IS NOT SAVED BACK. A value that became NaN or infinite at
    // runtime is written as "nan"/"inf"; on load it must take the field's
    // default, not come back NaN for good (2026-12-17 audit: 31 damaged
    // shows loaded nan/inf into cue offset, rotation and pause points).
    {
      Project broken;
      broken.decks.resize(1);
      Cue cue;
      cue.kind = CueKind::Pattern;
      cue.name = "NotANumber";
      cue.path = "pattern://smpte-bars";
      cue.outputRotationDegrees = std::numeric_limits<float>::quiet_NaN();
      cue.outputOffsetX = std::numeric_limits<float>::infinity();
      cue.pausePoints = {1.0, std::numeric_limits<double>::quiet_NaN(), 3.0};
      cue.markerSeconds = {std::numeric_limits<double>::infinity(), 2.0};
      broken.decks[0].cues.push_back(cue);
      const auto path = dir / "not-a-number.deckboy";
      require(deckboy::showfile::save(path.string(), broken), "save not-a-number");
      const Project back = deckboy::showfile::load(path.string());
      require(!back.decks.empty() && !back.decks[0].cues.empty(), "not-a-number: cue lost");
      const Cue& c = back.decks[0].cues[0];
      require(std::isfinite(c.outputRotationDegrees) && c.outputRotationDegrees == 0.0f,
              "not-a-number: rotation came back " + std::to_string(c.outputRotationDegrees));
      require(std::isfinite(c.outputOffsetX), "not-a-number: offset came back non-finite");
      for (double point : c.pausePoints) require(std::isfinite(point), "not-a-number: a pause point came back non-finite");
      for (double mark : c.markerSeconds) require(std::isfinite(mark), "not-a-number: a marker came back non-finite");
      std::cout << "not-a-number: NaN and infinity load as defaults\n";
    }
    // AN OSCILLATOR SWITCHED OFF KEEPS ITS LIMITS. The geometry-format saver
    // (geometry, tone, Moire, Lumia, Illusion, masks, slices) had its own list
    // of fields meaning "touched", without the limits: an off oscillator with
    // only its limits set came back 0-1 (audit 12-17, Codex B2-1). Amount,
    // MIDI, motion zone and listen are saved only on a shape that uses them,
    // by design, and a changed shape already counted as touched.
    {
      Project shaped;
      shaped.decks.resize(1);
      Cue cue;
      cue.kind = CueKind::Pattern;
      cue.name = "OffButLimited";
      cue.path = "pattern://smpte-bars";
      cue.geometryLfo[0].lo = 0.25f;
      cue.geometryLfo[1].hi = 0.6f;
      cue.paramLfo[11].lo = 0.1f;
      shaped.decks[0].cues.push_back(cue);
      const auto path = dir / "off-but-limited.deckboy";
      require(deckboy::showfile::save(path.string(), shaped), "save off-but-limited");
      const Project back = deckboy::showfile::load(path.string());
      require(!back.decks.empty() && !back.decks[0].cues.empty(), "off-but-limited: cue lost");
      const Cue& c = back.decks[0].cues[0];
      require(c.geometryLfo[0].lo == 0.25f, "off-but-limited: geometry low limit lost");
      require(c.geometryLfo[1].hi == 0.6f, "off-but-limited: geometry high limit lost");
      require(c.paramLfo.count(11) && c.paramLfo.at(11).lo == 0.1f, "off-but-limited: oscillator low limit lost");
      std::cout << "off-but-limited: an oscillator switched off keeps its limits\n";
    }
    // A DAMAGED OSCILLATOR KEY IS DROPPED, NOT PUT ON PARAMETER 0. The key
    // was read with atoi, so "1x" became 1 and "x1" became 0.
    {
      Project lfoShow;
      lfoShow.decks.resize(1);
      Cue cue;
      cue.kind = CueKind::Pattern;
      cue.name = "DamagedKey";
      cue.path = "pattern://smpte-bars";
      cue.paramLfo[11].on = true;
      cue.paramLfo[11].rateHz = 1.5f;
      lfoShow.decks[0].cues.push_back(cue);
      const auto path = dir / "damaged-lfo-key.deckboy";
      require(deckboy::showfile::save(path.string(), lfoShow), "save damaged-lfo-key");
      std::string text;
      {
        std::ifstream in(path, std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
      }
      const std::size_t at = text.find("11@");
      require(at != std::string::npos, "damaged-lfo-key: the oscillator's key is not in the file");
      text.replace(at, 3, "x1@");
      {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << text;
      }
      const Project back = deckboy::showfile::load(path.string());
      require(!back.decks.empty() && !back.decks[0].cues.empty(), "damaged-lfo-key: cue lost");
      const Cue& c = back.decks[0].cues[0];
      require(c.paramLfo.empty(), "damaged-lfo-key: a damaged key came back as parameter " +
              (c.paramLfo.empty() ? std::string() : std::to_string(c.paramLfo.begin()->first)));
      std::cout << "damaged-lfo-key: a key that is not a number is dropped\n";
    }
    // CODEX'S ROUND-TRIP FINDINGS, 12-17 (B2-2 .. B2-5): each comes back.
    {
      Project p;
      p.decks.resize(1);
      p.ltcOutputEnabled = true;
      p.ltcOutputChannel = 3;            // B2-3
      p.ltcOutputChannelCount = 8;
      Cue fxCue;
      fxCue.kind = CueKind::Pattern;
      fxCue.name = "LfoLimits";
      fxCue.path = "pattern://smpte-bars";
      deckboy::effects::CueEffect blur;
      blur.kind = deckboy::effects::CueEffectKind::Blur;
      blur.amount = 0.5f;
      blur.lfo[0].on = true;             // B2-2: a running oscillator with limits
      blur.lfo[0].lo = 0.2f;
      blur.lfo[0].hi = 0.8f;
      blur.lfo[1].on = true;
      blur.lfo[1].rateHz = 2.0f;
      blur.paramE = 0.3f;
      blur.paramF = 0.4f;
      blur.choiceA = 2;
      fxCue.effects.push_back(blur);
      p.decks[0].cues.push_back(fxCue);
      Cue tone;
      tone.kind = CueKind::Tone;         // B2-4
      tone.name = "Sweep";
      tone.path = "tone://sweep";
      tone.tone.waveform = ToneWaveform::Sweep;
      tone.tone.sweepLowHz = 80.0;
      tone.tone.sweepHighHz = 18000.0;
      tone.tone.sweepSeconds = 12.0;
      tone.tone.identifySecondsPerChannel = 3.0;
      p.decks[0].cues.push_back(tone);
      p.decks[0].sampler.patterns[0].bars = 4;   // B2-5: chosen, still all rests
      p.decks[0].sampler.patterns[0].fit();
      const auto path = dir / "codex-roundtrip.deckboy";
      require(deckboy::showfile::save(path.string(), p), "save codex-roundtrip");
      auto check = [&](const Project& b, const std::string& how) {
        require(b.ltcOutputChannel == 3 && b.ltcOutputChannelCount == 8, how + ": LTC routing lost");
        require(b.decks.size() == 1 && b.decks[0].cues.size() == 2, how + ": cues lost");
        const Cue& c = b.decks[0].cues[0];
        require(c.effects.size() == 1, how + ": the effect lost");
        const auto& fx = c.effects[0];
        require(fx.lfo[0].on && fx.lfo[0].lo == 0.2f && fx.lfo[0].hi == 0.8f, how + ": a running oscillator's limits lost");
        require(fx.lfo[1].on && fx.lfo[1].rateHz == 2.0f, how + ": the next oscillator lost");
        require(fx.paramE == 0.3f && fx.paramF == 0.4f && fx.choiceA == 2, how + ": the effect's later settings moved");
        const Cue& t = b.decks[0].cues[1];
        require(t.tone.sweepLowHz == 80.0 && t.tone.sweepHighHz == 18000.0 && t.tone.sweepSeconds == 12.0 &&
                t.tone.identifySecondsPerChannel == 3.0, how + ": the tone's sweep or identify lost");
        require(b.decks[0].sampler.patterns[0].bars == 4, how + ": an empty pattern's length lost");
      };
      check(deckboy::showfile::load(path.string()), "codex-roundtrip");
      // A show saved before the fix: the limits written "L0.2:0.8" inside the
      // effect's record. It must come back right too.
      std::string text = bytes(path);
      const std::size_t at = text.find(",L0.2~0.8");
      require(at != std::string::npos, "codex-roundtrip: the limits are not where expected");
      text[at + 5] = ':';
      const auto legacy = dir / "codex-roundtrip-legacy.deckboy";
      { std::ofstream out(legacy, std::ios::binary); out << text; }
      check(deckboy::showfile::load(legacy.string()), "a show saved with L<lo>:<hi>");
      std::cout << "codex-roundtrip: effect oscillator limits, LTC routing, tone sweep, an empty pattern's length\n";
    }
    // Explicit project-relative shader binding must be runtime-only and
    // resolve against the show, including when moved to another folder.
    {
      namespace assets = deckboy::isf::project_assets;
      const auto original = dir / "isf-portability-original";
      const auto moved = dir / "isf-portability-moved";
      require(!fs::exists(original) && !fs::exists(moved), "fresh shader portability fixtures");
      fs::create_directories(original / "shaders");
      { std::ofstream shader(original / "shaders" / "card.fs"); shader << "/*{}*/ void main(){gl_FragColor=vec4(1.);}"; }
      Project show;
      show.decks.resize(1);
      Cue portable;
      portable.kind = CueKind::Pattern;
      portable.path = assets::cuePathForProjectAsset("shaders/card.fs");
      portable.name = "Portable shader";
      Cue legacy = portable;
      legacy.path = "pattern://isf:C:/Legacy/Card.fs";
      legacy.name = "Legacy shader";
      Cue missing = portable;
      missing.path = assets::cuePathForProjectAsset("shaders/missing.fs");
      missing.name = "Missing shader";
      show.decks[0].cues = {portable, legacy, missing};
      const auto showPath = original / "show.deckboy";
      require(deckboy::showfile::save(showPath.string(), show), "portable shader show save");
      const auto reloaded = deckboy::showfile::load(showPath.string());
      const auto& pc = reloaded.decks[0].cues[0];
      require(pc.path == portable.path && pc.isfProjectBinding && pc.isfProjectBinding->ok() &&
              assets::boundPath(pc.path, pc.isfProjectBinding) == fs::canonical(original / "shaders" / "card.fs").string(),
              "portable shader binds to physical project folder");
      require(!reloaded.decks[0].cues[1].isfProjectBinding &&
              assets::boundPath(legacy.path, {}) == "C:/Legacy/Card.fs", "legacy absolute shader unchanged");
      require(reloaded.decks[0].cues[2].isfProjectBinding && !reloaded.decks[0].cues[2].isfProjectBinding->ok() &&
              assets::boundPath(missing.path, reloaded.decks[0].cues[2].isfProjectBinding).empty(),
              "missing explicit URI has a diagnostic and no fallback");
      const auto again = original / "saved-again.deckboy";
      require(deckboy::showfile::save(again.string(), reloaded), "save bound portable cue");
      require(bytes(again).find(portable.path) != std::string::npos &&
              bytes(again).find(pc.isfProjectBinding->path) == std::string::npos,
              "runtime-only binding is not written into the serialized show");
      fs::create_directories(moved);
      require(!deckboy::showfile::save((moved / "wrong-folder.deckboy").string(), reloaded) &&
              !fs::exists(moved / "wrong-folder.deckboy"), "cross-folder save refuses to orphan bound shader URI");
      fs::remove(moved);
      fs::rename(original, moved);
      const auto reopened = deckboy::showfile::load((moved / "saved-again.deckboy").string());
      const auto& rc = reopened.decks[0].cues[0];
      require(rc.path == portable.path && rc.isfProjectBinding && rc.isfProjectBinding->ok() &&
              rc.isfProjectBinding->path != pc.isfProjectBinding->path &&
              fs::is_regular_file(fs::path(rc.isfProjectBinding->path)),
              "moving the entire saved folder and reopening recomputes binding");
      require(assets::boundPath(missing.path, rc.isfProjectBinding).empty(), "stale runtime binding never reused for another URI");
      std::cout << "portable shader: project-relative runtime binding survives save and relocation; missing fails closed\n";
      fs::remove_all(moved);
    }
    if (argc == 3) roundTrip(fs::path(argv[2]), dir / "desk-again.deckboy");
    std::cout << "show-file failures: 0\n";
    return 0;
  } catch (const std::exception& e) {
    std::cerr << "show-file failure: " << e.what() << '\n';
    return 1;
  }
}
