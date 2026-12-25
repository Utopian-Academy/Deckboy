// SPDX-License-Identifier: GPL-3.0-or-later
// An OFFLINE read-only preflight of TWO saved .deckboy shows. No runtime,
// network, decoding, automatic copying or failover decisions.
#include "core/show_parity.hpp"
#include "core/display_identity.hpp"
#include <iostream>
#include <stdexcept>

namespace parity = deckboy::show_parity;
namespace identity = deckboy::display_identity;
namespace fs = dbfs;
static int checks = 0;
static void require(bool ok, const std::string& label) {
  ++checks;
  if (!ok) throw std::runtime_error(label);
}
static void write(const fs::path& file, const std::string& data) {
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out.write(data.data(), static_cast<std::streamsize>(data.size()));
  if (!out) throw std::runtime_error("cannot write test fixture");
}
static int selfTest(const fs::path& dir) {
  const auto p = dir / "primary", b = dir / "backup";
  fs::create_directories(p); fs::create_directories(b);
  const auto pa = p / "show.deckboy", pb = b / "show.deckboy";
  Project project;
  Cue cue;
  cue.id = "test-uuid"; cue.name = "Opening"; cue.kind = CueKind::Video;
  cue.path = "opening.mov"; cue.duration = 10.0;
  project.decks[0].cues.push_back(cue);
  require(deckboy::showfile::save(pa.string(), project), "save primary fixture");
  project = deckboy::showfile::load(pa.string());
  require(project.loadedCleanly, "actual saved fixture parsed");
  project.decks[0].cues[0].path = "different-name.mov";
  require(deckboy::showfile::save(pb.string(), project), "save backup fixture");
  write(p / "opening.mov", "abc"); write(b / "different-name.mov", "abc");
  const auto hash = parity::hashFile(p / "opening.mov");
  require(hash.digest == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" && hash.error.empty(),
          "real file SHA-256 FIPS example");
  auto whitespace = cue;
  whitespace.path = "  opening.mov  ";
  std::map<fs::path, parity::Hash> cache;
  require(parity::mediaHash(whitespace, pa, cache).digest == hash.digest,
          "checker uses desk's trimmed path, not a differently named file with spaces");
  auto report = parity::compare(pa, pb);
  require(report.exitCode() == 0 && report.matchedFiles == 1 && report.configurationMatches,
          "same bytes at two path roots/names, same UUID/configuration");
  require(parity::compare(pa, pa).exitCode() == 2, "same show and media files do not prove independent copies");
  auto alias = project;
  alias.decks[0].cues[0].path = fs::absolute(p / "opening.mov").string();
  require(deckboy::showfile::save(pb.string(), alias), "save shared-media fixture");
  require(parity::compare(pa, pb).exitCode() == 2, "different shows sharing one media file are unverified");
  require(deckboy::showfile::save(pb.string(), project), "restore independent backup fixture");
  write(b / "different-name.mov", "abd");
  report = parity::compare(pa, pb);
  require(report.exitCode() == 1 && report.mismatches == 1 && !report.matchedFiles,
          "same-sized different bytes rejected (name is irrelevant)");
  fs::remove(b / "different-name.mov");
  report = parity::compare(pa, pb);
  require(report.exitCode() == 2 && report.unknown > 0, "missing backup file is not verified");
  write(b / "different-name.mov", "abc");
  auto derivative = project;
  derivative.decks[0].cues[0].playDirection = 1;
  require(deckboy::showfile::save(pb.string(), derivative), "prepared playback fixture");
  require(parity::compare(pa, pb).exitCode() == 2, "prepared reverse playback not a proven match");
  project.decks[0].cues[0].inPointSeconds = 1.5;
  require(deckboy::showfile::save(pb.string(), project), "different in-point fixture");
  report = parity::compare(pa, pb);
  require(report.exitCode() == 2 && report.matchedFiles == 1 && !report.configurationMatches,
          "identical bytes do not hide differing saved cue settings");
  project.decks[0].cues[0].id = "another-uuid";
  require(deckboy::showfile::save(pb.string(), project), "different UUID fixture");
  report = parity::compare(pa, pb);
  require(report.exitCode() == 1 && report.mismatches > 0, "UUID mismatch not rescued by file/name");
  project = deckboy::showfile::load(pa.string());
  project.decks[0].cues[0].kind = CueKind::Camera; project.decks[0].cues[0].path = "source://camera/1";
  require(deckboy::showfile::save(pa.string(), project) && deckboy::showfile::save(pb.string(), project), "live cue fixtures");
  report = parity::compare(pa, pb);
  require(report.exitCode() == 2 && report.unknown > 0 && !report.matchedFiles,
          "identical live sources not proof of content parity");
  write(pb, "title\ttruncated");
  require(parity::compare(pa, pb).exitCode() == 2, "corrupt saved show refused");
  require(parity::compare(pa, b / "missing.deckboy").exitCode() == 2, "missing show refused");
  using identity::State;
  require(identity::assess("LED", 0, {"desk", "LED"}).state == State::Match &&
          identity::assess("LED", 0, {"desk", "LED"}).resolvedIndex == 1,
          "unique display name follows reorder");
  require(identity::assess("LED", 1, {"LED", "LED"}).state == State::Ambiguous &&
          identity::assess("LED", 1, {"LED", "LED"}).resolvedIndex == 1,
          "duplicate name warns even when saved index matches");
  require(identity::assess("LED", 0, {"desk", "LED", "LED"}).state == State::Ambiguous &&
          identity::assess("LED", 0, {"desk", "LED", "LED"}).resolvedIndex == 1,
          "duplicate name warns when resolver uses first match");
  require(identity::assess("absent", 9, {"desk", "LED"}).state == State::Missing &&
          identity::assess("absent", 9, {"desk", "LED"}).resolvedIndex == 1,
          "name missing and index fallback not identity");
  require(identity::assess("", -5, {"desk", "LED"}).state == State::IndexOnly,
          "legacy index only is unverified");
  require(identity::assess("LED", 0, {}).state == State::NoDisplays, "no displays is unknown");
  require(identity::assess("LED", 0, {"led"}).state == State::Missing, "same exact-name rules as resolver");
  std::cout << checks << " parity/display assertions passed\n";
  return 0;
}
int main(int argc, char** argv) {
  try {
    if (argc == 3 && std::string(argv[1]) == "--self-test") return selfTest(fs::path(argv[2]));
    if (argc != 3) {
      std::cerr << "usage: deckboy-show-parity-check PRIMARY.deckboy BACKUP.deckboy\n";
      return 2;
    }
    const auto report = parity::compare(fs::path(argv[1]), fs::path(argv[2]));
    std::cout << "Verified primary-media file pairs=" << report.matchedFiles
              << ", mismatches=" << report.mismatches << ", unverified=" << report.unknown
              << ", saved configuration=" << (report.configurationMatches ? "matches" : "not verified") << '\n';
    for (const auto& issue : report.issues) std::cout << issue << '\n';
    std::cout << (report.exitCode() == 0 ? "MATCH (checked primary-media and saved configuration scope only)" :
                  report.exitCode() == 1 ? "MISMATCH" : "UNVERIFIED") << '\n'
              << "Not a failover authorization: auxiliary assets, live inputs, output hardware, and actual rendered playback require rehearsal.\n";
    return report.exitCode();
  } catch (const std::exception& e) {
    std::cerr << "UNVERIFIED: " << e.what() << '\n';
    return 2;
  }
}
