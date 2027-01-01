// SPDX-License-Identifier: GPL-3.0-or-later
// Which paths in a show name another computer, and what this desk does with
// them (core/known_computers.hpp).
#include "core/known_computers.hpp"

#include <cstdio>
#include <string>
#include <vector>

using namespace deckboy::computers;

namespace {
int failures = 0, checks = 0;
void expect(bool ok, const std::string& what) {
  ++checks;
  if (ok) return;
  ++failures;
  std::printf("FAIL: %s\n", what.c_str());
}
std::string names(const std::string& text) {
  std::string out;
  for (const Found& f : computersIn(text)) out += (out.empty() ? "" : ",") + f.name;
  return out;
}
std::string readFile(const dbfs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}
}  // namespace

int main() {
  // ── what is a path to another computer ──
  const std::pair<const char*, const char*> cases[] = {
    {"\\\\NAS\\media\\a.mp4", "nas"}, {"//nas/media/a.mp4", "nas"}, {"/\\nas\\media\\a.mp4", "nas"}, {"\\/nas/media/a.mp4", "nas"},
    {"\\\\10.0.0.9\\c$\\a.mp4", "10.0.0.9"}, {"\\\\nas@SSL\\dav\\a.mp4", "nas@ssl"}, {"\\\\nas", "nas"},
    {"\\\\?\\UNC\\nas\\media\\a.mp4", "nas"}, {"//?/UNC/nas/media/a.mp4", "nas"}, {"\\\\.\\unc\\nas\\a", "nas"},
    {"\\??\\UNC\\nas\\a.mp4", "nas"}, {"\\\\?\\GLOBALROOT\\Device\\Mup\\nas\\a", "globalroot"},
    {"file://nas/media/a.html", "nas"}, {"file:////nas/media/a.html", "nas"}, {"file:\\\\nas\\a.html", "nas"}, {"FILE://NAS/a.html", "nas"},
    {"pattern://isf:\\\\nas\\s\\x.fs", "nas"}, {"pattern://isf://nas/s/x.fs", "nas"}, {"project://\\\\nas\\s\\x.png", "nas"},
    {"concat:\\\\nas\\a.ts|\\\\two\\b.ts", "nas,two"}, {"concat://nas/a.ts|//two/b.ts", "nas,two"}, {"http:\\\\nas\\a", "nas"}, {"crypto+file://nas/a.mp4", "nas"},
    {"subfile,,start,0,end,9,,://nas/a.mp4", "nas"}, {"anything:\\\\nas\\a", "nas"},
    {"SHADER LOAD \\\\nas\\s\\x.fs", "nas"}, {"SHADER LOAD //nas/s/x.fs", "nas"}, {"x=\"\\\\nas\\s\\x.fs\"", "nas"},
    {"  \\\\nas\\media\\a.mp4", "nas"}, {"line one\n\\\\nas\\media", "nas"}, {"\\\\\\nas\\media\\a", "nas"},
    // not one
    {"", ""}, {"/", ""}, {"//", ""}, {"\\\\", ""}, {"C:\\media\\a.mp4", ""}, {"C:\\\\media\\\\a.mp4", ""}, {"C://media/a.mp4", ""},
    {"\\media\\a.mp4", ""}, {"/home/op/a.mp4", ""}, {"/home//op//a.mp4", ""}, {"media\\\\a.mp4", ""}, {"../a.mp4", ""},
    {"\\\\?\\C:\\media\\a.mp4", ""}, {"\\\\.\\pipe\\deckboy", ""}, {"file:///C:/media/a.html", ""}, {"file://C:/media/a.html", ""},
    {"file:///home/op/a.html", ""}, {"http://nas/a.mp4", ""}, {"https://example.com//x//y", ""}, {"srt://10.0.0.4:9000", ""},
    {"rtmps://live.example.com/app/key", ""}, {"ndi://NAS (Camera 1)", ""}, {"pattern://smpte", ""}, {"tone://", ""},
    {"pattern://isf:C:\\shaders\\x.fs", ""}, {"// a comment", ""}, {"//comment", ""}, {"take 3 // then wait", ""},
    {"plugin:1:0.5:0:0:0:0:vst3%3AC:/VST3/x.vst3://8AAf/", ""}, {"0://AB/", ""}, {"16:9", ""}, {"1/2\\3", ""}};
  for (const auto& [text, want] : cases) expect(names(text) == want, std::string("\"") + text + "\" names \"" + names(text) + "\", not \"" + want + "\"");

  // ── held, shown and written back ──
  const dbfs::path file = dbfs::temp_directory_path() / "deckboy-known-computers-check.txt";
  std::error_code ec;
  dbfs::remove(file, ec);
  auto& known = Known::get();
  {
    std::string path = "\\\\nas\\media\\a.mp4";
    std::vector<std::string> held;
    known.hold(path, held);
    expect(path == "\\\\nas\\media\\a.mp4" && held.empty(), "nothing is held before the desk starts the list");
  }
#if defined(_WIN32)
  _putenv_s("DECKBOY_TEST_ASK_COMPUTERS", "drives");
#else
  setenv("DECKBOY_TEST_ASK_COMPUTERS", "drives", 1);
#endif
  expect(known.start(file, {"/shows/last week.deckboy"}), "no list yet: the first start");
  for (const auto& [text, want] : cases) {
    std::string field = text;
    std::vector<std::string> held;
    known.opening("/shows/new.deckboy");
    known.hold(field, held);
    if (*want == '\0') {
      expect(field == text && held.empty(), std::string("\"") + text + "\" is left alone");
      continue;
    }
    expect(!held.empty() && isHeld(field) && computersIn(field).empty(), std::string("\"") + text + "\" can't reach it once held");
    expect(nameAfterMark(field, field.find(kHeld)) == held.back(), std::string("\"") + text + "\" still knows its computer");
    expect(Known::released(field) == text, std::string("\"") + text + "\" is written back as it was");
    std::string again = field;
    known.releaseKnown(again);
    expect(again == field, std::string("\"") + text + "\" stays held while nobody has said yes");
  }
  const auto isHeldIn = [&](const std::string& show, const std::string& path) {
    std::string field = path;
    std::vector<std::string> held;
    known.opening(show);
    known.hold(field, held);
    return !held.empty();
  };
  const std::string nas = "\\\\nas\\media\\a.mp4";
  expect(!isHeldIn("/shows/new.deckboy", "\\\\drives\\media\\a.mp4"), "a computer behind a network drive is known");
  expect(!isHeldIn("\\\\nas\\shows\\new.deckboy", nas), "so is the one the show itself is on");
  expect(isHeldIn("/shows/new.deckboy", nas), "but only for that show");
  {
    std::string field = std::string("/") + kHeld + "/nas/media/a.mp4";
    std::vector<std::string> held;
    known.opening("/shows/new.deckboy");
    known.hold(field, held);
    expect(held.size() == 1 && Known::released(field) == "//nas/media/a.mp4", "a show can't bring its own marks");
  }

  // ── the answers ──
  known.refuse("/shows/new.deckboy", {"nas"});
  expect(known.refused("/shows/new.deckboy", "nas") && !known.refused("/shows/other.deckboy", "nas"), "a no is for one show");
  expect(isHeldIn("/shows/new.deckboy", nas), "and keeps its files held");
  known.allow({"nas"});
  expect(!known.refused("/shows/new.deckboy", "nas") && !isHeldIn("/shows/new.deckboy", nas) && !isHeldIn("/shows/other.deckboy", nas),
         "a yes is for the computer");
  known.refuse("/shows/new.deckboy", {"elsewhere"});
  expect(!known.start(file, {"/shows/not this one.deckboy"}), "a list: a later start");
  expect(!isHeldIn("/shows/other.deckboy", nas) && known.refused("/shows/new.deckboy", "elsewhere"), "both are there after a restart");
  expect(isHeldIn("/shows/not this one.deckboy", "\\\\third\\a\\b.mp4"), "the shows from before are taken over once, at the first start");
  expect(!isHeldIn("/shows/last week.deckboy", "\\\\old-server\\a\\b.mp4"), "a show this desk had open before is known whole");
  expect(isHeldIn("/shows/last week.deckboy", "\\\\newer-server\\a\\b.mp4"), "and asks about a computer added to it since");
  expect(known.forget("nas") && isHeldIn("/shows/other.deckboy", nas) && !known.forget("nas"), "a computer can be forgotten");
  known.savedHere({"cue", "\\\\studio\\media\\b.mov", std::string("\\") + kHeld + "\\stranger\\x\\y.mp4"});
  expect(!isHeldIn("/shows/other.deckboy", "\\\\studio\\media\\b.mov"), "a computer in a show saved here is known");
  expect(isHeldIn("/shows/other.deckboy", "\\\\stranger\\x\\y.mp4"), "one still waiting for an answer is not");
  expect(readFile(file).find(kHeld) == std::string::npos, "no marks in the list");
  dbfs::remove(file, ec);

  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
