// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// Generated. Do not edit.
#include "plinth_data.inc"
#include "core/private_extras.hpp"
#include "core/i18n.hpp"
#include "extras/upstream/qrcodegen/qrcodegen.hpp"
#include "core/fs.hpp"
#include "core/paths.hpp"
#include "core/sha256.hpp"
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "third_party/stb_image.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>
#include <tuple>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <sstream>
#include <string>
#include <vector>
namespace {
namespace fs = dbfs;
using deckboy::extras::Command;
using deckboy::extras::Generator;
using deckboy::extras::Registration;
using deckboy::extras::WebPage;
template <typename Fn>
void parallelRows(int n, Fn fn) {
const int threads = std::clamp(static_cast<int>(std::thread::hardware_concurrency()), 1, 8);
if (threads == 1 || n < 64) { fn(0, n); return; }
std::vector<std::thread> pool;
const int band = (n + threads - 1) / threads;
for (int i = 0; i < threads; ++i) {
const int a = i * band, b = std::min(n, a + band);
if (a < b) pool.emplace_back([=] { fn(a, b); });
}
for (auto& t : pool) t.join();
}
using Clock = std::chrono::steady_clock;
struct Pt { double x = 0, y = 0; };
struct Rgb { int r, g, b; };
struct Zap { const char* name; Rgb colour; };
const Zap kZaps[] = {
{S(0), {235, 235, 235}},
{S(1), {240, 200, 60}},
{S(2), {70, 210, 100}},
{S(3), {255, 150, 40}},
{S(4), {240, 60, 50}},
{S(5), {225, 50, 200}},
{S(6), {160, 100, 240}},
};
constexpr int kZapCount = static_cast<int>(sizeof(kZaps) / sizeof(kZaps[0]));
const Zap kZapszam[] = {
{S(7), {242, 209, 74}},
{S(2), {74, 208, 138}},
{S(3), {224, 72, 72}},
{S(4), {255, 122, 217}},
{S(8), {255, 255, 255}},
};
constexpr int kZapCountzam = static_cast<int>(sizeof(kZapszam) / sizeof(kZapszam[0]));
const char* zapReminder(const std::string& zap) {
if (zap == S(0)) return S(9);
if (zap == S(1)) return S(10);
if (zap == S(7)) return S(11);
if (zap == S(2)) return S(12);
if (zap == S(3)) return S(13);
if (zap == S(4)) return S(14);
if (zap == S(5)) return S(15);
if (zap == S(8)) return S(16);
if (zap == S(6)) return S(17);
return S(18);
}
const Rgb kzamP1 {74, 163, 255}, kzamP2 {255, 154, 60};
constexpr double kzamZbgRadius = 0.787;
const Rgb kP1 {232, 74, 58}, kP2 {79, 141, 255}, kWhite {255, 255, 255}, kGold {231, 211, 106};
struct Zab {
Pt p; double range = 3.0, zbg = 0.0; std::string label, kind; int owner = 0;
std::vector<Pt> poly;
Clock::time_point changed {};
bool muted = false;
};
struct Line { Pt a, b; bool muted = false; };
struct Zone { int zbd = 1; std::vector<Pt> poly; bool muted = false; };
struct Place { Pt p; std::string label; int owner = 0; bool muted = false; };
struct Bracket { int from = 0, to = 0; std::string note; };
struct Tracker {
int id = 0, zbd = 1;
std::string name;
int wounds = 1, max = 1;
int perModel = 0;
std::string rules;
std::vector<Bracket> brackets;
bool placed = false;
Pt at;
Clock::time_point bracketAt {}, downAt {};
};
const Bracket* bracketFor(const Tracker& t) {
for (const auto& b : t.brackets) if (t.wounds >= std::min(b.from, b.to) && t.wounds <= std::max(b.from, b.to)) return &b;
return nullptr;
}
struct Measure { std::string kind; Pt a, b; std::vector<double> radii; int zbd = 0; bool muted = false; Clock::time_point at {}; };
struct Zas { std::string look = S(19); std::vector<Pt> poly; bool muted = false; std::string label; bool painted = false; };
struct Paint { std::string look; double width = 0; std::vector<Pt> pts; };
Paint g_paint;
struct Zaq {
std::string name = S(20), title = S(21);
std::string p1 = S(22), p2 = S(23);
std::string zav;
std::string pack, note;
std::string system = S(24);
int zbbFrom = 1;
bool zbbAtCommand = false;
struct Zbb { int zan = 0; std::string rule, arg, text; };
std::vector<Zbb> zbbs;
double w = 44.0, h = 30.0;
std::vector<Zab> zabs;
std::vector<Line> lines;
std::vector<Zone> zads, zacs;
std::vector<Place> places;
std::vector<Place> zbgs;
std::vector<Zas> zas;
};
struct Zba {
int zbi = 1, zbf = 1, zan1 = 0, zan2 = 0, highlight = 0;
int zap = 0;
bool showEdge = true;
int zao1 = 0, zao2 = 0;
std::string name1, name2;
std::string army1, army2;
bool clockOn = false, clockPaused = true;
double clock1 = 0, clock2 = 0;
std::chrono::steady_clock::time_point clockSince {};
std::vector<Measure> measures;
std::vector<Tracker> trackers;
int nextTracker = 1;
bool autoZbb = true;
std::map<std::pair<int, int>, int> awarded;
std::string lastZbb;
Clock::time_point zbbdAt {};
Clock::time_point remindAt {};
std::vector<std::string> history;
std::vector<std::array<int, 2>> zanZbi;
struct Zags { int card[2] = {-1, -1}; int slot = -1, pick = -1; std::vector<std::string> done; };
Zags tac[2];
struct Zajs { std::vector<std::string> active; std::vector<std::pair<std::string, int>> zbbd; };
Zajs sec[2];
bool over = false;
bool setup = false;
std::string layout;
bool calibrate = false, animate = true;
bool showZads = true, showZac = true, showZabs = true;
bool showGuides = true;
bool showPlaces = true, showZas = true, showStrip = true, showLabels = true;
int style = 0;
double speed = 1.0, bright = 1.0;
bool zbe60 = true;
std::string ground = S(19);
double groundLevel = 0.6;
bool wildlife = true;
std::string weather = S(19);
double weatherLevel = 0.7;
double windDeg = 30, windSpeed = 1.0, flowDeg = 0;
Rgb c1 = kP1, c2 = kP2, hl = kWhite, place = kGold;
};
std::mutex g_mutex;
Zaq g_zaq;
Zba g_zba;
struct Projectors {
bool two = false;
bool sideBySide = true;
int first = 1, second = 2;
double overlap = 4.0;
double gain[2][4] = {{1, 1, 1, 1}, {1, 1, 1, 1}};
bool match = false;
};
Projectors g_projectors;
std::string g_pjDown;
struct LineUp {
int step = 0;
bool calibrateBefore = false;
double moved[2][4][2] = {};
struct Move { int projector, corner; double dx, dy; };
std::vector<Move> undo;
};
LineUp g_lineup;
struct Join {
bool on = false;
std::string link;
std::vector<bool> modules;
int size = 0;
Clock::time_point mintedAt {}, shownAt {};
std::map<std::string, Clock::time_point> phones;
};
Join g_join;
int phonesNow(const Join& j) {
int n = 0;
for (const auto& [id, at] : j.phones) n += Clock::now() - at < std::chrono::seconds(10);
return n;
}
struct Snapshot { Zaq zaq; Zba zba; std::string what; };
std::vector<Snapshot> g_undo;
bool iszam(const Zaq& p) { return p.system == S(25); }
int zapCount(const Zaq& p) { return iszam(p) ? kZapCountzam : kZapCount; }
const Zap& zapAt(const Zaq& p, int i) {
return iszam(p) ? kZapszam[std::clamp(i, 0, kZapCountzam - 1)] : kZaps[std::clamp(i, 0, kZapCount - 1)];
}
int zanCap(const Zaq& p) { return iszam(p) ? 100 : 999; }
std::string upper(std::string s);
std::string zbdName(const Zaq& zaq, const Zba& zba, int zbd) {
const std::string& name = zbd == 2 ? zba.name2 : zba.name1;
return name.empty() ? (zbd == 2 ? zaq.p2 : zaq.p1) : name;
}
void capZan(const Zaq& p, Zba& g) { g.zan1 = std::clamp(g.zan1, 0, zanCap(p)); g.zan2 = std::clamp(g.zan2, 0, zanCap(p)); }
template<class P, class G, class F>
void visitElements(P& zaq, G& zba, F visit) {
auto each = [&](const char* kind, const char* label, auto& list) {
for (std::size_t i = 0; i < list.size(); ++i)
visit(kind, i + 1, std::string(label) + S(26) + std::to_string(i + 1), list[i].muted);
};
for (std::size_t i = 0; i < zaq.zabs.size(); ++i) {
auto& ob = zaq.zabs[i];
visit(S(27), i + 1, S(28) + ob.label + (ob.kind.empty() ? S(18) : S(29) + ob.kind), ob.muted);
}
each(S(30), S(31), zaq.lines);
each(S(32), S(33), zaq.zads);
each(S(34), S(35), zaq.zacs);
each(S(36), S(37), zaq.zas);
each(S(38), S(39), zaq.zbgs);
each(S(40), S(41), zaq.places);
each(S(42), S(43), zba.measures);
}
void retainZaqState(Zaq& next, const Zaq& previous) {
auto copy = [](auto& to, const auto& from) {
for (std::size_t i = 0; i < std::min(to.size(), from.size()); ++i) to[i].muted = from[i].muted;
};
copy(next.zabs, previous.zabs); copy(next.lines, previous.lines);
copy(next.zads, previous.zads); copy(next.zacs, previous.zacs);
copy(next.zas, previous.zas); copy(next.zbgs, previous.zbgs); copy(next.places, previous.places);
for (std::size_t i = 0; i < std::min(next.zabs.size(), previous.zabs.size()); ++i)
next.zabs[i].owner = previous.zabs[i].owner;
for (std::size_t i = 0; i < std::min(next.places.size(), previous.places.size()); ++i)
next.places[i].owner = previous.places[i].owner;
}
fs::path zaqDir() {
const fs::path dir = deckboy::core::Paths::stateDir() / "plinth";
static const bool moved = [&] {
std::error_code ec;
const fs::path old = deckboy::core::Paths::stateDir() / S(44);
if (!fs::exists(dir, ec) && fs::exists(old, ec)) fs::rename(old, dir, ec);
return true;
}();
(void)moved;
return dir;
}
std::vector<std::string> splitTabs(const std::string& line) {
std::vector<std::string> out;
std::string cur;
for (char c : line) {
if (c == '\t') { out.push_back(cur); cur.clear(); } else if (c != '\r') cur += c;
}
out.push_back(cur);
return out;
}
std::vector<Pt> parsePoints(const std::vector<std::string>& f, std::size_t from) {
std::vector<Pt> pts;
for (std::size_t i = from; i < f.size(); ++i) {
std::istringstream in(f[i]);
std::string tok;
while (in >> tok) {
const auto comma = tok.find(',');
if (comma == std::string::npos) continue;
pts.push_back({std::atof(tok.c_str()), std::atof(tok.c_str() + comma + 1)});
}
}
return pts;
}
struct BuiltinZaq { const char* slug; const char* title; const char* text; };
const BuiltinZaq kBuiltinZaqs[] = {
{S(45), S(46), S(47)},
{S(48), S(49), S(50)},
{S(51), S(52), S(53)},
{S(54), S(55), S(56)},
{S(57), S(58), S(59)},
{S(60), S(61), S(62)},
{S(63), S(64), S(65)},
{S(66), S(67), S(68)},
{S(69), S(70), S(71)},
{S(72), S(73), S(74)},
{S(75), S(76), S(77)},
{S(78), S(79), S(80)},
{S(81), S(82), S(83)},
{S(84), S(85), S(86)},
{S(87), S(88), S(89)},
{S(90), S(91), S(92)},
{S(93), S(94), S(95)},
{S(96), S(97), S(98)},
{S(99), S(100), S(101)},
};
struct Zag { const char* name; int zan; const char* type; const char* text; };
struct ZagCard { const char* slug; const char* name; const char* rules; Zag zags[3]; };
const ZagCard kZagCards[] = {
{S(102), S(103), S(104), {{S(105), 5, S(106), S(107)}, {S(108), 5, S(109), S(110)}, {S(111), 5, S(112), S(113)}}},
{S(114), S(115), S(116), {{S(117), 5, S(106), S(118)}, {S(119), 5, S(109), S(120)}, {S(121), 5, S(112), S(122)}}},
{S(123), S(124), S(18), {{S(125), 5, S(109), S(126)}, {S(127), 5, S(112), S(128)}, {S(129), 5, S(106), S(130)}}},
{S(131), S(132), S(18), {{S(133), 5, S(106), S(134)}, {S(135), 5, S(109), S(136)}, {S(137), 5, S(112), S(138)}}},
{S(139), S(140), S(18), {{S(141), 5, S(106), S(142)}, {S(143), 5, S(109), S(144)}, {S(145), 5, S(112), S(146)}}},
{S(147), S(148), S(18), {{S(149), 5, S(106), S(150)}, {S(151), 5, S(109), S(152)}, {S(153), 5, S(112), S(154)}}},
};
constexpr int kZagCardCount = static_cast<int>(sizeof(kZagCards) / sizeof(kZagCards[0]));
Zaq parseZaq(const std::string& name, const std::string& text) {
Zaq zaq;
zaq.name = name;
zaq.title = name;
std::istringstream in(text);
std::string line;
while (std::getline(in, line)) {
if (line.empty() || line[0] == '#') continue;
const auto f = splitTabs(line);
const std::string& k = f[0];
auto num = [&](std::size_t i) { return i < f.size() ? std::atof(f[i].c_str()) : 0.0; };
if (k == S(155) && f.size() >= 3) { zaq.w = std::max(6.0, num(1)); zaq.h = std::max(6.0, num(2)); }
else if (k == S(156) && f.size() >= 3) { zaq.p1 = f[1]; zaq.p2 = f[2]; }
else if (k == S(157) && f.size() >= 2) zaq.title = f[1];
else if (k == S(158) && f.size() >= 2) zaq.zav = f[1];
else if (k == S(159) && f.size() >= 2) zaq.pack = f[1];
else if (k == S(160) && f.size() >= 2) zaq.note = f[1];
else if (k == S(161) && f.size() >= 3) {
Zab o; o.p = {num(1), num(2)}; o.range = f.size() > 3 ? num(3) : 3.0;
o.label = f.size() > 4 ? f[4] : std::to_string(zaq.zabs.size() + 1);
o.kind = f.size() > 5 ? f[5] : S(18);
zaq.zabs.push_back(o);
}
else if (k == S(162) && f.size() >= 4) {
Zab o; o.label = f[1]; o.kind = f[2]; o.range = 0;
o.poly = parsePoints(f, 3);
if (o.poly.size() >= 3) {
for (const auto& p : o.poly) { o.p.x += p.x / o.poly.size(); o.p.y += p.y / o.poly.size(); }
zaq.zabs.push_back(o);
}
}
else if (k == S(163) && f.size() >= 5) zaq.lines.push_back({{num(1), num(2)}, {num(3), num(4)}});
else if ((k == S(164) || k == S(165)) && f.size() >= 3) {
Zone z; z.zbd = static_cast<int>(num(1)) == 2 ? 2 : 1; z.poly = parsePoints(f, 2);
(k == S(164) ? zaq.zads : zaq.zacs).push_back(z);
}
else if (k == S(166) && f.size() >= 3) zaq.places.push_back({{num(1), num(2)}, f.size() > 3 ? f[3] : S(18)});
else if (k == S(167) && f.size() >= 3) zaq.zbgs.push_back({{num(1), num(2)}, f.size() > 3 ? f[3] : S(18)});
else if (k == S(168) && f.size() >= 4) {
Zaq::Zbb sc;
sc.zan = static_cast<int>(num(1));
sc.rule = f[2];
const bool hasArg = sc.rule == S(169) || sc.rule == S(170);
sc.arg = hasArg && f.size() > 3 ? f[3] : S(18);
sc.text = f.size() > (hasArg ? 4u : 3u) ? f[hasArg ? 4 : 3] : S(18);
zaq.zbbs.push_back(sc);
}
else if (k == S(171) && f.size() >= 3) {
Zas t; t.look = f[1]; t.poly = parsePoints(f, 2); zaq.zas.push_back(t);
}
else if (k == S(172) && f.size() >= 3) {
Zas t; t.look = S(172); t.label = f[1]; t.poly = parsePoints(f, 2);
if (t.poly.size() >= 3) zaq.zas.push_back(t);
}
else if (k == S(173) && f.size() >= 2) zaq.system = f[1] == S(25) || f[1] == S(174) ? S(25) : S(24);
else if (k == S(175) && f.size() >= 2) zaq.zbbFrom = std::max(1, static_cast<int>(num(1)));
else if (k == S(176) && f.size() >= 2) zaq.zbbAtCommand = f[1] == S(177) || f[1] == S(178);
}
if (iszam(zaq)) for (auto& o : zaq.zabs) if (o.poly.empty()) o.zbg = kzamZbgRadius;
return zaq;
}
struct CatalogZaq { const char* slug; const char* title; std::string pack, system; };
const std::vector<CatalogZaq>& zaqCatalog() {
static const auto catalog = [] {
std::vector<CatalogZaq> result;
for (const auto& b : kBuiltinZaqs) {
const Zaq parsed = parseZaq(b.slug, b.text);
result.push_back({b.slug, b.title, parsed.pack, parsed.system});
}
return result;
}();
return catalog;
}
void fitZbe(Zaq& zaq, bool zbe60) {
if (!zaq.pack.empty()) return;
if (iszam(zaq)) return;
double kx = 0, ky = 0, nw = 0, nh = 0;
if (zbe60 && zaq.w == 44.0 && zaq.h == 30.0) { kx = 60.0 / 44.0; ky = 44.0 / 30.0; nw = 60; nh = 44; }
else if (!zbe60 && zaq.w == 60.0 && zaq.h == 44.0) { kx = 44.0 / 60.0; ky = 30.0 / 44.0; nw = 44; nh = 30; }
else return;
auto fit = [&](Pt& p) { p.x *= kx; p.y *= ky; };
for (auto& o : zaq.zabs) { fit(o.p); for (auto& p : o.poly) fit(p); }
for (auto& l : zaq.lines) { fit(l.a); fit(l.b); }
for (auto* zones : {&zaq.zads, &zaq.zacs}) for (auto& z : *zones) for (auto& p : z.poly) fit(p);
for (auto& pl : zaq.places) fit(pl.p);
for (auto& m : zaq.zbgs) fit(m.p);
for (auto& t : zaq.zas) for (auto& p : t.poly) fit(p);
zaq.w = nw; zaq.h = nh;
}
fs::path dirzam(const char* kind) { return zaqDir() / S(25) / kind; }
std::vector<std::string> listZaqs(const fs::path& dir) {
std::vector<std::string> out;
std::error_code ec;
for (const auto& e : fs::directory_iterator(dir, ec))
if (e.path().extension() == S(179)) out.push_back(e.path().stem().string());
std::sort(out.begin(), out.end());
return out;
}
bool readFile(const fs::path& path, std::string& out) {
std::ifstream in(path);
if (!in) return false;
std::stringstream text;
text << in.rdbuf();
out = text.str();
return true;
}
bool composeZai(const std::string& name, Zaq& out, std::string& why) {
std::string spec = name.substr(8), parts[3];
for (int i = 0; i < 3; ++i) {
const auto bar = spec.find('|');
parts[i] = spec.substr(0, bar);
spec = bar == std::string::npos ? S(18) : spec.substr(bar + 1);
}
std::string zac, zak, rule;
if (!readFile(dirzam(S(180)) / (parts[0] + S(179)), zac)) { why = S(181) + parts[0]; return false; }
if (!readFile(dirzam(S(182)) / (parts[1] + S(179)), zak)) { why = S(183) + parts[1]; return false; }
if (!parts[2].empty() && parts[2] != S(184) && !readFile(dirzam(S(185)) / (parts[2] + S(179)), rule)) {
why = S(186) + parts[2]; return false;
}
out = parseZaq(name, std::string(S(173)) + '\t' + S(25) + '\n' + zac + '\n' + zak);
out.system = S(25);
for (auto& o : out.zabs) if (o.poly.empty()) o.zbg = kzamZbgRadius;
const Zaq ruleText = parseZaq(parts[2], rule);
out.zav = rule.empty() ? S(18) : (ruleText.title == parts[2] ? parts[2] : ruleText.title);
const Zaq zakText = parseZaq(parts[1], zak);
out.title = (zakText.title == parts[1] ? parts[1] : zakText.title) + S(187) + parts[0];
return true;
}
bool loadZaq(const std::string& name, Zaq& out, std::string& why) {
if (name.rfind(S(188), 0) == 0) return composeZai(name, out, why);
std::ifstream in(zaqDir() / (name + S(179)));
const BuiltinZaq* builtin = nullptr;
for (const auto& b : kBuiltinZaqs) if (name == b.slug) builtin = &b;
if (in) {
std::stringstream text;
text << in.rdbuf();
out = parseZaq(name, text.str());
if (builtin && out.title == name) out.title = builtin->title;
return true;
}
if (builtin) {
out = parseZaq(name, builtin->text);
out.title = builtin->title;
return true;
}
why = S(189) + name;
return false;
}
bool applyLayout(Zaq& zaq, const std::string& layout, std::string& why) {
if (layout.empty()) return true;
std::string text;
if (!readFile(dirzam(S(190)) / (layout + S(179)), text)) { why = S(191) + layout; return false; }
zaq.zas = parseZaq(layout, text).zas;
return true;
}
bool loadAndFit(const std::string& name, Zaq& out, std::string& why) {
if (!loadZaq(name, out, why)) return false;
fitZbe(out, g_zba.zbe60);
if (iszam(out)) applyLayout(out, g_zba.layout, why);
return true;
}
void adoptSystemColours(const Zaq& zaq, Zba& g) {
auto same = [](Rgb a, Rgb b) { return a.r == b.r && a.g == b.g && a.b == b.b; };
if (iszam(zaq) && same(g.c1, kP1) && same(g.c2, kP2)) { g.c1 = kzamP1; g.c2 = kzamP2; }
if (!iszam(zaq) && same(g.c1, kzamP1) && same(g.c2, kzamP2)) { g.c1 = kP1; g.c2 = kP2; }
}
struct Canvas {
std::uint8_t* px; int w, h;
double s, ox, oy;
int X(double zbh) const { return static_cast<int>(std::lround(ox + zbh * s)); }
int Y(double zbh) const { return static_cast<int>(std::lround(oy + zbh * s)); }
void blend(int x, int y, int r, int g, int b, double a) {
if (x < 0 || y < 0 || x >= w || y >= h || a <= 0.0) return;
a = std::min(1.0, a);
std::uint8_t* p = px + (static_cast<std::size_t>(y) * w + x) * 4;
p[0] = static_cast<std::uint8_t>(p[0] + (r - p[0]) * a);
p[1] = static_cast<std::uint8_t>(p[1] + (g - p[1]) * a);
p[2] = static_cast<std::uint8_t>(p[2] + (b - p[2]) * a);
p[3] = 255;
}
};
bool inside(const std::vector<Pt>& poly, double x, double y) {
bool in = false;
for (std::size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
if ((poly[i].y > y) != (poly[j].y > y) &&
x < (poly[j].x - poly[i].x) * (y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x) in = !in;
}
return in;
}
template <typename Shade>
void fillPoly(Canvas& c, const std::vector<Pt>& poly, Shade shade) {
if (poly.size() < 3) return;
double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
for (const auto& p : poly) { x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y); }
const int px0 = std::max(0, c.X(x0)), px1 = std::min(c.w - 1, c.X(x1));
const int py0 = std::max(0, c.Y(y0)), py1 = std::min(c.h - 1, c.Y(y1));
parallelRows(py1 - py0 + 1, [&](int firstRow, int lastRow) {
for (int y = py0 + firstRow; y < py0 + lastRow; ++y) {
const double iy = (y + 0.5 - c.oy) / c.s;
for (int x = px0; x <= px1; ++x) {
const double ix = (x + 0.5 - c.ox) / c.s;
if (inside(poly, ix, iy)) shade(x, y, ix, iy);
}
}
});
}
template <typename Look>
void fillPolySoft(Canvas& c, const std::vector<Pt>& poly, Look look) {
if (poly.size() < 3) return;
double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
for (const auto& p : poly) { x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y); }
const int px0 = std::max(0, c.X(x0)), px1 = std::min(c.w - 1, c.X(x1));
const int py0 = std::max(0, c.Y(y0)), py1 = std::min(c.h - 1, c.Y(y1));
if (px1 < px0 || py1 < py0) return;
constexpr int k = 4;
const int sw = (px1 - px0) / k + 2, sh = (py1 - py0) / k + 2;
std::vector<float> coarse(static_cast<std::size_t>(sw) * sh * 4);
parallelRows(sh, [&](int firstRow, int lastRow) {
for (int sy = firstRow; sy < lastRow; ++sy) {
for (int sx = 0; sx < sw; ++sx) {
Rgb col; double a;
look((px0 + sx * k - c.ox) / c.s, (py0 + sy * k - c.oy) / c.s, col, a);
float* q = &coarse[(static_cast<std::size_t>(sy) * sw + sx) * 4];
q[0] = static_cast<float>(col.r); q[1] = static_cast<float>(col.g); q[2] = static_cast<float>(col.b);
q[3] = static_cast<float>(a);
}
}
});
parallelRows(py1 - py0 + 1, [&](int firstRow, int lastRow) {
for (int y = py0 + firstRow; y < py0 + lastRow; ++y) {
const double iy = (y + 0.5 - c.oy) / c.s;
const double fy = static_cast<double>(y - py0) / k;
const int sy = std::min(sh - 2, static_cast<int>(fy));
const double ty = fy - sy;
for (int x = px0; x <= px1; ++x) {
if (!inside(poly, (x + 0.5 - c.ox) / c.s, iy)) continue;
const double fx = static_cast<double>(x - px0) / k;
const int sx = std::min(sw - 2, static_cast<int>(fx));
const double tx = fx - sx;
float v[4];
for (int ch = 0; ch < 4; ++ch) {
const auto at = [&](int ax, int ay) { return coarse[(static_cast<std::size_t>(ay) * sw + ax) * 4 + ch]; };
v[ch] = static_cast<float>((at(sx, sy) * (1 - tx) + at(sx + 1, sy) * tx) * (1 - ty) +
(at(sx, sy + 1) * (1 - tx) + at(sx + 1, sy + 1) * tx) * ty);
}
c.blend(x, y, static_cast<int>(v[0]), static_cast<int>(v[1]), static_cast<int>(v[2]), v[3]);
}
}
});
}
void segment(Canvas& c, double ax, double ay, double bx, double by, double t, Rgb col, double a, double dash = 0, double zap = 0) {
const double x0 = std::min(ax, bx) - t, x1 = std::max(ax, bx) + t;
const double y0 = std::min(ay, by) - t, y1 = std::max(ay, by) + t;
const double dx = bx - ax, dy = by - ay, len2 = std::max(1e-9, dx * dx + dy * dy), len = std::sqrt(len2);
for (int y = std::max(0, static_cast<int>(y0)); y <= std::min(c.h - 1, static_cast<int>(y1)); ++y) {
for (int x = std::max(0, static_cast<int>(x0)); x <= std::min(c.w - 1, static_cast<int>(x1)); ++x) {
const double u = std::clamp(((x - ax) * dx + (y - ay) * dy) / len2, 0.0, 1.0);
const double ex = ax + u * dx - x, ey = ay + u * dy - y;
const double d = std::sqrt(ex * ex + ey * ey);
if (d > t / 2 + 0.7) continue;
if (dash > 0 && std::fmod(u * len + zap + dash * 1000, dash * 2) > dash) continue;
c.blend(x, y, col.r, col.g, col.b, a * std::clamp(t / 2 + 0.7 - d, 0.0, 1.0));
}
}
}
void outline(Canvas& c, const std::vector<Pt>& poly, double t, Rgb col, double a, double dash = 0, double zap = 0) {
for (std::size_t i = 0; i < poly.size(); ++i) {
const Pt& p = poly[i]; const Pt& q = poly[(i + 1) % poly.size()];
segment(c, c.X(p.x), c.Y(p.y), c.X(q.x), c.Y(q.y), t, col, a, dash, zap);
}
}
void discGlow(Canvas& c, double cx, double cy, double r, Rgb col, double a) {
if (a <= 0.002 || r < 1) return;
const int y0 = std::max(0, static_cast<int>(cy - r)), y1 = std::min(c.h - 1, static_cast<int>(cy + r));
for (int y = y0; y <= y1; ++y) {
const double dy = y - cy, half = std::sqrt(std::max(0.0, r * r - dy * dy));
for (int x = std::max(0, static_cast<int>(cx - half)); x <= std::min(c.w - 1, static_cast<int>(cx + half)); ++x) {
const double d = std::hypot(x - cx, dy) / r;
const double w = (0.35 + 0.65 * d * d) * std::min(1.0, (1.0 - d) * 8.0);
c.blend(x, y, col.r, col.g, col.b, a * w);
}
}
}
void ring(Canvas& c, double cx, double cy, double r, double t, Rgb col, double a, double glow,
int segments = 0, double rot = 0, double duty = 0.5) {
const double reach = t / 2 + 0.7 + (glow > 0 ? glow * 1.5 : 0.0);
const double outer = r + reach, inner = std::max(0.0, r - reach);
const int y0 = std::max(0, static_cast<int>(std::floor(cy - outer)));
const int y1 = std::min(c.h - 1, static_cast<int>(std::ceil(cy + outer)));
for (int y = y0; y <= y1; ++y) {
const double dy = y - cy;
const double xo = std::sqrt(std::max(0.0, outer * outer - dy * dy));
const double xi = std::abs(dy) < inner ? std::sqrt(inner * inner - dy * dy) : 0.0;
const double spans[2][2] = {{cx - xo, cx - xi}, {cx + xi, cx + xo}};
for (int k = 0; k < (xi > 0 ? 2 : 1); ++k) {
const double from = xi > 0 ? spans[k][0] : cx - xo, to = xi > 0 ? spans[k][1] : cx + xo;
for (int x = std::max(0, static_cast<int>(std::floor(from))); x <= std::min(c.w - 1, static_cast<int>(std::ceil(to))); ++x) {
const double d = std::abs(std::hypot(x - cx, dy) - r);
if (d > reach) continue;
if (segments > 0) {
const double span = 6.283185307179586 / segments;
const double ang = std::atan2(dy, x - cx) - rot + 6.283185307179586 * 100;
if (std::fmod(ang, span) > span * duty) continue;
}
double v = std::clamp(t / 2 + 0.7 - d, 0.0, 1.0);
if (glow > 0 && d > t / 2) v = std::max(v, 0.45 * std::exp(-(d - t / 2) / (glow / 3)));
c.blend(x, y, col.r, col.g, col.b, a * v);
}
}
}
}
const std::array<std::uint8_t, 7>* glyph(char ch) {
struct G { char c; std::array<std::uint8_t, 7> rows; };
static const G font[] = {
{'%',{0x18,0x19,0x02,0x04,0x08,0x13,0x03}},
{'0',{0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}},{'1',{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}},
{'2',{0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}},{'3',{0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}},
{'4',{0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}},{'5',{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}},
{'6',{0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}},{'7',{0x1F,0x01,0x02,0x04,0x08,0x08,0x08}},
{'8',{0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}},{'9',{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}},
{'A',{0x0E,0x11,0x11,0x11,0x1F,0x11,0x11}},{'B',{0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}},
{'C',{0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}},{'D',{0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}},
{'E',{0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}},{'F',{0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}},
{'G',{0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}},{'H',{0x11,0x11,0x11,0x1F,0x11,0x11,0x11}},
{'I',{0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}},{'J',{0x07,0x02,0x02,0x02,0x02,0x12,0x0C}},
{'K',{0x11,0x12,0x14,0x18,0x14,0x12,0x11}},{'L',{0x10,0x10,0x10,0x10,0x10,0x10,0x1F}},
{'M',{0x11,0x1B,0x15,0x15,0x11,0x11,0x11}},{'N',{0x11,0x11,0x19,0x15,0x13,0x11,0x11}},
{'O',{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}},{'P',{0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}},
{'Q',{0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}},{'R',{0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}},
{'S',{0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}},{'T',{0x1F,0x04,0x04,0x04,0x04,0x04,0x04}},
{'U',{0x11,0x11,0x11,0x11,0x11,0x11,0x0E}},{'V',{0x11,0x11,0x11,0x11,0x11,0x0A,0x04}},
{'W',{0x11,0x11,0x11,0x15,0x15,0x15,0x0A}},{'X',{0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}},
{'Y',{0x11,0x11,0x11,0x0A,0x04,0x04,0x04}},{'Z',{0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}},
{'-',{0x00,0x00,0x00,0x1F,0x00,0x00,0x00}},{':',{0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}},
{'.',{0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}},{'"',{0x0A,0x0A,0x00,0x00,0x00,0x00,0x00}},
{'/',{0x01,0x01,0x02,0x04,0x08,0x10,0x10}},{',',{0x00,0x00,0x00,0x00,0x0C,0x04,0x08}},
{'+',{0x00,0x04,0x04,0x1F,0x04,0x04,0x00}},
{'!',{0x04,0x04,0x04,0x04,0x04,0x00,0x04}},{'\x27',{0x04,0x04,0x08,0x00,0x00,0x00,0x00}},
{'|',{0x04,0x04,0x04,0x04,0x04,0x04,0x04}},{'(',{0x02,0x04,0x08,0x08,0x08,0x04,0x02}},
{')',{0x08,0x04,0x02,0x02,0x02,0x04,0x08}},
};
const char up = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
for (const auto& g : font) if (g.c == up) return &g.rows;
return nullptr;
}
double textWidth(const std::string& s, double cell) { return s.size() * 6 * cell - cell; }
void plate(Canvas& c, const std::string& s, double cx, double cy, double cell, double a) {
const double w = textWidth(s, cell) + cell * 4, h = 7 * cell + cell * 3;
for (int y = static_cast<int>(cy - h / 2); y < static_cast<int>(cy + h / 2); ++y)
for (int x = static_cast<int>(cx - w / 2); x < static_cast<int>(cx + w / 2); ++x) c.blend(x, y, 0, 0, 0, a);
}
thread_local std::vector<std::array<double, 4>> tl_keepOut;
void text(Canvas& c, const std::string& s, double cx, double cy, double cell, Rgb col, double a, bool flipped = false) {
const double w = textWidth(s, cell), h = 7 * cell;
for (const auto& k : tl_keepOut)
if (cx + w / 2 > k[0] && cx - w / 2 < k[2] && cy + h / 2 > k[1] && cy - h / 2 < k[3]) return;
const double pad = 1.5 * cell;
for (int yy = static_cast<int>(cy - h / 2 - pad); yy < static_cast<int>(cy + h / 2 + pad); ++yy)
for (int xx = static_cast<int>(cx - w / 2 - pad); xx < static_cast<int>(cx + w / 2 + pad); ++xx) c.blend(xx, yy, 0, 0, 0, a);
for (std::size_t i = 0; i < s.size(); ++i) {
const auto* g = glyph(s[i]);
if (!g) continue;
for (int row = 0; row < 7; ++row) {
for (int col5 = 0; col5 < 5; ++col5) {
if (!((*g)[row] & (0x10 >> col5))) continue;
double gx = -w / 2 + (i * 6 + col5) * cell, gy = -h / 2 + row * cell;
if (flipped) { gx = -gx - cell; gy = -gy - cell; }
for (int yy = 0; yy < static_cast<int>(std::ceil(cell)); ++yy)
for (int xx = 0; xx < static_cast<int>(std::ceil(cell)); ++xx)
c.blend(static_cast<int>(cx + gx) + xx, static_cast<int>(cy + gy) + yy, col.r, col.g, col.b, a);
}
}
}
}
double hash2(int x, int y) {
std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u;
h = (h ^ (h >> 13)) * 1274126177u;
return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0;
}
double noise(double x, double y) {
const int xi = static_cast<int>(std::floor(x)), yi = static_cast<int>(std::floor(y));
const double fx = x - xi, fy = y - yi;
const double u = fx * fx * (3 - 2 * fx), v = fy * fy * (3 - 2 * fy);
const double a = hash2(xi, yi), b = hash2(xi + 1, yi), c = hash2(xi, yi + 1), d = hash2(xi + 1, yi + 1);
return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
}
double fbm(double x, double y) { return 0.55 * noise(x, y) + 0.3 * noise(x * 2.1, y * 2.1) + 0.15 * noise(x * 4.3, y * 4.3); }
void zasLook(const std::string& look, double x, double y, Pt centre, double t, bool animate, Rgb& col, double& a) {
if (!animate) t = 0;
if (look == S(192)) {
const double n = fbm(x * 0.5 + t * 0.12, y * 0.5 + t * 0.05);
col = {210, 220, 230}; a = 0.10 + 0.35 * n * n;
} else if (look == S(193)) {
const double n = fbm(x * 0.9, y * 0.9 - t * 0.7);
const double flick = 0.75 + 0.25 * noise(x * 3 + t * 6, y * 3);
col = {255, static_cast<int>(70 + 110 * n), 20}; a = std::pow(n, 2.2) * flick * 0.9;
} else if (look == S(194)) {
const double v = std::sin(x * 2.0 + t * 1.6) + std::sin(y * 2.3 - t * 1.3) + std::sin((x + y) * 1.4 + t);
col = {60, 150, 230}; a = 0.18 + 0.12 * (v / 3.0);
} else if (look == S(195)) {
const double v = 0.5 + 0.5 * std::sin(std::hypot(x - centre.x, y - centre.y) * 3 - t * 2.5);
col = {170, 90, 255}; a = 0.08 + 0.3 * v * v;
} else if (look == S(196)) {
const double n = fbm(x * 1.3 + 0.25 * std::sin(t * 0.8 + y), y * 1.3);
col = {60, 170, 70}; a = 0.08 + 0.3 * n;
} else {
col = {200, 200, 200}; a = 0.06;
}
}
struct GroundCtx {
double wx = 0.87, wy = 0.5, ws = 1.0;
double fx = 1.0, fy = 0.0;
const std::vector<float>* edge = nullptr;
int ew = 0, eh = 0;
};
thread_local GroundCtx tl_g;
constexpr int kMatPerInch = 5, kMatStride = 400, kMatRows = 300;
struct MatData {
std::vector<float> crack, glow;
std::vector<int> hot;
std::vector<Pt> smoke;
int cells = 0;
};
std::shared_ptr<const MatData> g_mat;
std::vector<std::uint8_t> g_matCells;
std::vector<Pt> g_matSmoke;
thread_local const MatData* tl_mat = nullptr;
std::shared_ptr<const MatData> buildMat(const std::vector<std::uint8_t>& cells, const std::vector<Pt>& smoke) {
auto m = std::make_shared<MatData>();
m->crack.assign(cells.begin(), cells.end());
m->smoke = smoke;
std::vector<float> a(m->crack.size()), b(a.size());
for (std::size_t i = 0; i < a.size(); ++i) a[i] = m->crack[i] >= 7 ? m->crack[i] : 0.0f;
for (int pass = 0; pass < 2; ++pass) {
for (int y = 0; y < kMatRows; ++y) {
float run = 0;
for (int x = -3; x < kMatStride + 3; ++x) {
if (x + 3 < kMatStride) run += a[static_cast<std::size_t>(y) * kMatStride + x + 3];
if (x - 4 >= 0) run -= a[static_cast<std::size_t>(y) * kMatStride + x - 4];
if (x >= 0 && x < kMatStride) b[static_cast<std::size_t>(y) * kMatStride + x] = run / 7.0f;
}
}
for (int x = 0; x < kMatStride; ++x) {
float run = 0;
for (int y = -3; y < kMatRows + 3; ++y) {
if (y + 3 < kMatRows) run += b[static_cast<std::size_t>(y + 3) * kMatStride + x];
if (y - 4 >= 0) run -= b[static_cast<std::size_t>(y - 4) * kMatStride + x];
if (y >= 0 && y < kMatRows) a[static_cast<std::size_t>(y) * kMatStride + x] = run / 7.0f;
}
}
}
m->glow = std::move(a);
for (std::size_t i = 0; i < cells.size(); ++i) {
if (cells[i] > 0) ++m->cells;
if (cells[i] >= 8) m->hot.push_back(static_cast<int>(i));
}
return m;
}
double matSample(const std::vector<float>& f, double x, double y) {
const double fx = x * kMatPerInch - 0.5, fy = y * kMatPerInch - 0.5;
const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy));
if (ix < 0 || iy < 0 || ix + 1 >= kMatStride || iy + 1 >= kMatRows) return 0.0;
const double tx = fx - ix, ty = fy - iy;
const auto at = [&](int ax, int ay) { return static_cast<double>(f[static_cast<std::size_t>(ay) * kMatStride + ax]); };
return (at(ix, iy) * (1 - tx) + at(ix + 1, iy) * tx) * (1 - ty) + (at(ix, iy + 1) * (1 - tx) + at(ix + 1, iy + 1) * tx) * ty;
}
double matTremor(double t) {
const double window = 80.0;
const int n = static_cast<int>(std::floor(t / window));
const double at = n * window + 10.0 + 55.0 * hash2(n, 17);
const double since = t - at;
if (since < 0 || since > 3.0) return 0.0;
return std::sin(since / 3.0 * 3.14159) * (0.75 + 0.25 * std::sin(since * 40.0));
}
void matLook(double x, double y, double t, Rgb& col, double& a) {
col = {0, 0, 0}; a = 0.0;
const MatData* m = tl_mat;
if (!m) return;
const double tremor = matTremor(t);
const double cr = matSample(m->crack, x, y) / 15.0;
const double heat = matSample(m->glow, x, y) / 15.0;
const double flow = 0.5 + 0.5 * std::sin(t * 1.2 - fbm(x * 0.45, y * 0.45) * 11.0 + x * 0.12);
const double haze = 0.65 + 0.35 * noise(x * 1.6 + t * 0.4, y * 1.6 - t * 1.3);
const double lava = std::min(1.0, std::pow(cr, 1.3) * 2.0 * (0.6 + 0.4 * flow) * (1.0 + 1.4 * tremor));
const double warm = std::min(1.0, heat * 1.2 * haze * (1.0 + tremor));
double r = 0, g = 0, b = 0, w = 0;
auto add = [&](double cr2, double cg, double cb, double wa) { r += cr2 * wa; g += cg * wa; b += cb * wa; w += wa; };
add(255, 55 + 115 * lava * lava, 15 + 35 * lava * lava * lava, lava);
add(200, 45, 10, warm * 0.22);
for (const Pt& p : m->smoke) {
const double dx = x - p.x, dy = y - p.y;
const double along = dx * tl_g.wx + dy * tl_g.wy, across = -dx * tl_g.wy + dy * tl_g.wx;
if (along < -1.0 || along > 12.0) continue;
const double width = 0.5 + std::max(0.0, along) * 0.28;
const double body = std::exp(-across * across / (width * width)) * std::exp(-std::max(0.0, along) / 7.0) *
std::min(1.0, (along + 1.0) / 1.2);
const double puff = fbm(x * 0.7 - t * 0.55 * tl_g.wx, y * 0.7 - t * 0.55 * tl_g.wy);
add(105, 95, 92, body * puff * 0.45);
}
const double ash = std::pow(std::max(0.0, noise(x * 2.2 - t * 0.9 * tl_g.wx, y * 2.2 - t * 0.9 * tl_g.wy) - 0.82) / 0.18, 2.0);
add(200, 70, 40, ash * 0.18);
if (w <= 0) return;
col = {static_cast<int>(r / w), static_cast<int>(g / w), static_cast<int>(b / w)};
a = std::min(1.0, w);
}
void drawMatEmbers(Canvas& c, double t, double level) {
const MatData* m = tl_mat;
if (!m || m->hot.empty()) return;
const int count = std::min<int>(180, static_cast<int>(m->hot.size()) / 3 + 20);
const double tremor = matTremor(t);
for (int i = 0; i < count; ++i) {
const double period = 2.5 + 3.0 * hash2(i, 3);
const double cycle = t / period + hash2(i, 5);
const int life = static_cast<int>(std::floor(cycle));
const double zap = cycle - life;
const int cell = m->hot[static_cast<std::size_t>(hash2(i, life) * m->hot.size()) % m->hot.size()];
const double sx = (cell % kMatStride + 0.5) / kMatPerInch, sy = (cell / kMatStride + 0.5) / kMatPerInch;
const double run = zap * (1.2 + 1.5 * hash2(i, 7));
const double wob = 0.25 * std::sin(zap * 9.0 + i);
const double px = sx + run * tl_g.wx - wob * tl_g.wy, py = sy + run * tl_g.wy + wob * tl_g.wx;
const double a = std::sin(zap * 3.14159) * (0.8 + 0.6 * tremor) * level;
const double rad = std::max(1.0, c.s * (0.05 + 0.04 * (1.0 - zap)));
const int cx = c.X(px), cy = c.Y(py);
const Rgb col {255, static_cast<int>(200 - 130 * zap), static_cast<int>(70 - 50 * zap)};
for (int yy = static_cast<int>(cy - rad); yy <= static_cast<int>(cy + rad); ++yy)
for (int xx = static_cast<int>(cx - rad); xx <= static_cast<int>(cx + rad); ++xx) {
const double d = std::hypot(xx - cx, yy - cy) / rad;
if (d <= 1.0) c.blend(xx, yy, col.r, col.g, col.b, a * (1.0 - d * d));
}
}
}
std::string matToken(int v) {
static const char* abc = S(197);
std::string s(4, 'A');
for (int k = 3; k >= 0; --k) { s[static_cast<std::size_t>(k)] = abc[v & 63]; v >>= 6; }
return s;
}
int matTokenValue(const std::string& s) {
int v = 0;
for (char ch : s) {
int d = -1;
if (ch >= 'A' && ch <= 'Z') d = ch - 'A';
else if (ch >= 'a' && ch <= 'z') d = ch - 'a' + 26;
else if (ch >= '0' && ch <= '9') d = ch - '0' + 52;
else if (ch == '-') d = 62;
else if (ch == '_') d = 63;
if (d < 0) return -1;
v = v * 64 + d;
}
return v;
}
bool matAddTokens(std::vector<std::uint8_t>& cells, const std::string& run) {
if (run.size() % 4) return false;
for (std::size_t i = 0; i < run.size(); i += 4) {
const int v = matTokenValue(run.substr(i, 4));
if (v < 0) return false;
const int idx = v / 16;
if (idx >= kMatStride * kMatRows) return false;
cells[static_cast<std::size_t>(idx)] = static_cast<std::uint8_t>(v % 16);
}
return true;
}
void saveMat(const std::vector<std::uint8_t>& cells, const std::vector<Pt>& smoke) {
std::error_code ec;
fs::create_directories(zaqDir(), ec);
std::ofstream out(zaqDir() / S(198), std::ios::trunc);
for (const Pt& p : smoke) out << S(199) << p.x << S(26) << p.y << S(200);
std::string line;
for (std::size_t i = 0; i < cells.size(); ++i) {
if (!cells[i]) continue;
line += matToken(static_cast<int>(i) * 16 + cells[i]);
if (line.size() >= 400) { out << S(201) << line << S(200); line.clear(); }
}
if (!line.empty()) out << S(201) << line << S(200);
}
void loadMatOnce() {
static bool done = false;
if (done) return;
done = true;
std::ifstream in(zaqDir() / S(198));
if (!in) return;
std::vector<std::uint8_t> cells(static_cast<std::size_t>(kMatStride) * kMatRows, 0);
std::vector<Pt> smoke;
std::string kind;
while (in >> kind) {
if (kind == S(202)) { Pt p; in >> p.x >> p.y; smoke.push_back(p); }
else if (kind == S(203)) { std::string run; in >> run; matAddTokens(cells, run); }
else break;
}
g_mat = buildMat(cells, smoke);
}
double edgeDistance(double x, double y) {
if (!tl_g.edge || tl_g.ew == 0) return 99.0;
const int ix = std::clamp(static_cast<int>(x * 4), 0, tl_g.ew - 1), iy = std::clamp(static_cast<int>(y * 4), 0, tl_g.eh - 1);
return (*tl_g.edge)[static_cast<std::size_t>(iy) * tl_g.ew + ix];
}
void worley(double x, double y, double& f1, double& f2, int& id) {
const int cx = static_cast<int>(std::floor(x)), cy = static_cast<int>(std::floor(y));
f1 = f2 = 9.0; id = 0;
for (int j = -1; j <= 1; ++j)
for (int i = -1; i <= 1; ++i) {
const double px = cx + i + hash2(cx + i, cy + j), py = cy + j + hash2(cx + i + 31, cy + j + 17);
const double d = std::hypot(x - px, y - py);
if (d < f1) { f2 = f1; f1 = d; id = (cx + i) * 73856093 ^ (cy + j) * 19349663; }
else if (d < f2) f2 = d;
}
}
void groundLook(const std::string& kind, double x, double y, double t, Rgb& col, double& a) {
const double wx = tl_g.wx, wy = tl_g.wy, ws = tl_g.ws;
const double u = x * wx + y * wy, v = -x * wy + y * wx;
if (kind == S(204)) {
const double base = fbm(x * 0.35, y * 0.35);
const double gust = std::clamp((fbm(u * 0.09 - t * 0.5 * (0.4 + ws), v * 0.14 + 3.7) - 0.4) * 2.2, 0.0, 1.0);
const double lean = gust * 0.6 * ws;
const double blades = noise(x * 3.0 + lean * wx, y * 6.0 + lean * wy);
col = {static_cast<int>(40 + 50 * gust), static_cast<int>(110 + 70 * base + 40 * gust), 40};
a = 0.22 + 0.18 * base + 0.14 * gust * blades;
} else if (kind == S(205)) {
const double murk = fbm(x * 0.3 + t * 0.03, y * 0.3 - t * 0.02);
double bubble = 0.0;
const int cx = static_cast<int>(std::floor(x / 2.5)), cy = static_cast<int>(std::floor(y / 2.5));
const double zap = std::fmod(t * 0.35 + hash2(cx, cy) * 10.0, 1.0);
const double bx = (cx + 0.2 + 0.6 * hash2(cx + 7, cy)) * 2.5, by = (cy + 0.2 + 0.6 * hash2(cx, cy + 7)) * 2.5;
const double d = std::hypot(x - bx, y - by), rad = 0.15 + 0.35 * zap;
if (hash2(cx + 3, cy + 5) > 0.55 && std::abs(d - rad) < 0.06) bubble = (1.0 - zap) * 0.8;
const double breath = 0.5 + 0.5 * std::sin(t * 0.25);
const double mist = std::pow(fbm(u * 0.18 - t * 0.12 * (0.3 + ws), v * 0.3), 2.0) * (0.5 + 0.5 * breath);
const double m = 0.22 + 0.25 * murk;
const double r = 50 + 40 * murk, g = 80 + 50 * murk, b = 40;
const double wm = mist * 0.35;
col = {static_cast<int>((r * m + 170 * wm) / (m + wm)), static_cast<int>((g * m + 190 * wm) / (m + wm)), static_cast<int>((b * m + 170 * wm) / (m + wm))};
a = m + wm + bubble * 0.5;
} else if (kind == S(206)) {
const double drift = fbm(u * 0.4 - t * 0.25 * (0.4 + ws), v * 0.4);
const double glint = std::pow(std::max(0.0, noise(x * 2.5 - t * 0.8 * wx * ws, y * 2.5 - t * 0.8 * wy * ws) - 0.78) / 0.22, 2.0);
col = {static_cast<int>(110 + 90 * glint + 30 * drift), static_cast<int>(100 + 20 * glint + 25 * drift), static_cast<int>(95 - 40 * glint)};
a = 0.14 + 0.2 * drift + 0.5 * glint;
} else if (kind == S(207)) {
const double sx = x / 2.2 - tl_g.fx * t * 0.05, sy = y / 2.2 - tl_g.fy * t * 0.05;
double f1, f2; int id;
worley(sx + 0.3 * noise(x * 0.4, y * 0.4), sy + 0.3 * noise(x * 0.4 + 9, y * 0.4), f1, f2, id);
const double open = 0.08 + 0.10 * (0.5 + 0.5 * std::sin(t * 0.7 + (id & 255) * 0.1));
const double seam = std::clamp(1.0 - (f2 - f1) / open, 0.0, 1.0);
const double pulse = 0.65 + 0.35 * std::sin(t * 1.6 - (u + v) * 0.4);
const double cool = std::clamp(f1 * 1.4, 0.0, 1.0);
const double crack = std::pow(std::max(0.0, noise(x * 3.0, y * 3.0) - 0.7) / 0.3, 2.0) * (1.0 - cool) * 0.6;
const double heat = std::max(seam * seam * pulse, crack);
col = {255, static_cast<int>(50 + 150 * heat * heat), static_cast<int>(10 + 40 * heat * heat * heat)};
a = 0.06 + 0.06 * (1.0 - cool) + 0.6 * heat;
} else if (kind == S(194)) {
const double fu = x * tl_g.fx + y * tl_g.fy, fv = -x * tl_g.fy + y * tl_g.fx;
const double streak = fbm(fu * 0.25 - t * 0.55, fv * 1.1);
const double glint = std::pow(std::max(0.0, noise(fu * 1.5 - t * 1.3, fv * 4.0) - 0.75) / 0.25, 2.0);
const double d = edgeDistance(x, y);
const double ring = d < 4.0 ? std::pow(0.5 + 0.5 * std::sin(d * 5.0 - t * 2.4), 3.0) * std::exp(-d / 1.3) : 0.0;
col = {static_cast<int>(40 + 120 * glint + 80 * ring), static_cast<int>(110 + 100 * glint + 80 * ring), static_cast<int>(200 + 50 * glint)};
a = 0.16 + 0.14 * streak + 0.35 * glint + 0.3 * ring;
} else if (kind == S(208)) {
matLook(x, y, t, col, a);
} else if (kind == S(209)) {
const double drift = fbm(x * 0.25, y * 0.25);
const double blow = std::pow(fbm(u * 0.6 - t * (0.4 + 0.7 * ws), v * 2.4), 3.0);
const int cx = static_cast<int>(std::floor(x / 0.8)), cy = static_cast<int>(std::floor(y / 0.8));
const double life = std::fmod(t * 0.3 + hash2(cx, cy) * 7.0, 1.0);
const double fx = (cx + 0.5 + 0.3 * (hash2(cx + 5, cy) - 0.5)) * 0.8, fy = (cy + 0.5 + 0.3 * (hash2(cx, cy + 5) - 0.5)) * 0.8;
const double flake = std::hypot(x - fx, y - fy) < 0.09 ? std::pow(1.0 - life, 3.0) : 0.0;
col = {225, 232, 245};
a = 0.14 + 0.22 * drift + 0.25 * blow + 0.6 * flake;
} else if (kind == S(210)) {
const double ripple = 0.5 + 0.5 * std::sin(u * 2.2 + 1.5 * noise(x * 0.3, y * 0.3) * 6.0 - t * 0.4 * ws);
const double tone = fbm(x * 0.2, y * 0.2);
const double ribbon = std::pow(fbm(u * 0.22 - t * (0.3 + 0.8 * ws), v * 1.7), 3.0);
col = {static_cast<int>(190 + 40 * tone + 25 * ribbon), static_cast<int>(150 + 30 * tone + 20 * ribbon), 90};
a = 0.14 + 0.16 * ripple + 0.3 * ribbon;
} else {
a = 0.0; col = {0, 0, 0};
}
}
std::array<std::uint8_t, 32> g_pictureKey {};
bool g_pictureKeySet = false;
std::mutex g_pictureMutex;
struct GroundPicture {
int w = 0, h = 0, ch = 3;
std::vector<std::uint8_t> px;
};
const std::string* picturePayload() {
static std::string payload;
static bool tried = false;
if (tried) return payload.empty() ? nullptr : &payload;
if (!g_pictureKeySet) return nullptr;
tried = true;
std::ifstream in(deckboy::core::Paths::dataDir() / S(211) / S(212), std::ios::binary);
if (!in) return nullptr;
std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
if (all.size() < 40) return nullptr;
std::string plain = all.substr(40);
deckboy::core::sha256Keystream(g_pictureKey, reinterpret_cast<const std::uint8_t*>(all.data()), 8,
reinterpret_cast<std::uint8_t*>(plain.data()), plain.size());
const auto check = deckboy::core::Sha256::of(plain);
if (std::memcmp(check.data(), all.data() + 8, 32) != 0) return nullptr;
payload = std::move(plain);
return &payload;
}
std::shared_ptr<const GroundPicture> groundPicture(const std::string& name) {
std::lock_guard<std::mutex> lock(g_pictureMutex);
static std::map<std::string, std::shared_ptr<const GroundPicture>> cache;
if (auto it = cache.find(name); it != cache.end()) return it->second;
std::shared_ptr<const GroundPicture> found;
if (const std::string* pay = picturePayload()) {
std::istringstream head(*pay);
std::string line;
std::getline(head, line);
std::size_t at = 0;
std::vector<std::tuple<std::string, std::size_t, std::size_t>> entries;
while (std::getline(head, line) && !line.empty()) {
std::istringstream f(line);
std::string n; int w = 0, h = 0; std::size_t bytes = 0;
f >> n >> w >> h >> bytes;
entries.emplace_back(n, at, bytes);
at += bytes;
}
const std::size_t base = static_cast<std::size_t>(head.tellg());
for (const auto& [n, off, bytes] : entries) {
if (n != name || base + off + bytes > pay->size()) continue;
auto pic = std::make_shared<GroundPicture>();
int comp = 0;
const bool gray = n.size() > 5 && n.compare(n.size() - 5, 5, S(213)) == 0;
const bool sprites = n == S(211);
const int want = sprites ? 4 : gray ? 1 : 3;
stbi_uc* data = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(pay->data() + base + off), static_cast<int>(bytes),
&pic->w, &pic->h, &comp, want);
if (!data) break;
pic->ch = want;
pic->px.assign(data, data + static_cast<std::size_t>(pic->w) * pic->h * pic->ch);
stbi_image_free(data);
found = pic;
break;
}
}
cache[name] = found;
return found;
}
inline void samplePicture(const GroundPicture& pic, double x, double y, double& r, double& g, double& b) {
const double sx = pic.w / 60.0, sy = pic.h / 44.0;
double fx = x * sx - 0.5, fy = y * sy - 0.5;
auto mirror = [](double v, int n) {
const double period = 2.0 * (n - 1);
v = std::fmod(std::fabs(v), period);
return v > n - 1 ? period - v : v;
};
fx = mirror(fx, pic.w); fy = mirror(fy, pic.h);
const int ix = std::min(static_cast<int>(fx), pic.w - 2), iy = std::min(static_cast<int>(fy), pic.h - 2);
const double tx = fx - ix, ty = fy - iy;
const std::uint8_t* p0 = &pic.px[(static_cast<std::size_t>(iy) * pic.w + ix) * pic.ch];
const std::uint8_t* p1 = p0 + static_cast<std::size_t>(pic.w) * pic.ch;
const int c = pic.ch;
auto lerp = [&](int k) {
return (p0[k] * (1 - tx) + p0[c + k] * tx) * (1 - ty) + (p1[k] * (1 - tx) + p1[c + k] * tx) * ty;
};
r = lerp(0);
g = c == 3 ? lerp(1) : r;
b = c == 3 ? lerp(2) : r;
}
void pictureOverlay(const std::string& kind, double x, double y, double t, double& mul, double& ar, double& ag, double& ab, double& glow) {
const double wx = tl_g.wx, wy = tl_g.wy, ws = tl_g.ws;
const double u = x * wx + y * wy, v = -x * wy + y * wx;
mul = 1.0; ar = ag = ab = 0.0; glow = 0.0;
if (kind == S(204)) {
const double gust = std::clamp((fbm(u * 0.09 - t * 0.5 * (0.4 + ws), v * 0.14 + 3.7) - 0.4) * 2.2, 0.0, 1.0);
mul = 0.88 + 0.24 * gust * gust;
} else if (kind == S(207)) {
const double flow = 0.5 + 0.5 * std::sin(t * 1.1 - fbm(x * 0.3, y * 0.3) * 9.0 + u * 0.1);
glow = 0.35 + 0.95 * flow + 1.4 * matTremor(t);
mul = 0.9 + 0.1 * flow;
} else if (kind == S(210)) {
const double ribbon = std::pow(fbm(u * 0.22 - t * (0.3 + 0.8 * ws), v * 1.7), 3.0);
ar = 28 * ribbon; ag = 22 * ribbon; ab = 14 * ribbon;
mul = 0.92 + 0.12 * fbm(u * 0.06 - t * 0.1 * ws, v * 0.1);
} else if (kind == S(209)) {
const double blow = std::pow(fbm(u * 0.6 - t * (0.4 + 0.7 * ws), v * 2.4), 3.0);
ar = ag = ab = 35 * blow;
} else if (kind == S(206)) {
const double drift = std::pow(fbm(u * 0.4 - t * 0.25 * (0.4 + ws), v * 0.5), 2.0);
const double glint = std::pow(std::max(0.0, noise(x * 2.5 - t * 0.8 * wx * ws, y * 2.5 - t * 0.8 * wy * ws) - 0.9) / 0.1, 2.0);
ar = 25 * drift + 160 * glint; ag = 24 * drift + 50 * glint; ab = 22 * drift + 10 * glint;
} else if (kind == S(194)) {
const double fu = x * tl_g.fx + y * tl_g.fy, fv = -x * tl_g.fy + y * tl_g.fx;
mul = 0.8 + 0.4 * fbm(fu * 0.35 - t * 0.5, fv * 0.6 + t * 0.15);
const double glint = std::pow(std::max(0.0, noise(fu * 1.5 - t * 1.3, fv * 4.0) - 0.86) / 0.14, 2.0);
ar = 60 * glint; ag = 85 * glint; ab = 95 * glint;
} else if (kind == S(214)) {
const double dust = std::pow(fbm(u * 0.3 - t * 0.35 * (0.4 + ws), v * 0.45), 2.5);
ar = 45 * dust; ag = 42 * dust; ab = 38 * dust;
} else if (kind == S(215)) {
const double dapple = fbm(x * 0.35 + 0.6 * std::sin(t * 0.5 + y * 0.05), y * 0.35 + 0.6 * std::cos(t * 0.4 + x * 0.05));
mul = 0.7 + 0.6 * std::clamp((dapple - 0.4) * 2.5, 0.0, 1.0);
} else if (kind == S(216)) {
const double smoke = std::pow(fbm(u * 0.2 - t * 0.3 * (0.4 + ws), v * 0.35), 3.0);
const double glint = std::pow(std::max(0.0, noise(x * 2.0 + t * 0.1, y * 2.0) - 0.9) / 0.1, 2.0) * (0.6 + 0.4 * std::sin(t * 3.0 + x));
ar = 40 * smoke + 200 * glint; ag = 38 * smoke + 60 * glint; ab = 36 * smoke + 10 * glint;
} else if (kind == S(217)) {
mul = 0.88 + 0.2 * (0.5 + 0.5 * std::sin(t * 0.7 + fbm(x * 0.08, y * 0.08) * 6.0));
} else if (kind == S(218)) {
const double gust = std::clamp((fbm(u * 0.09 - t * 0.5 * (0.4 + ws), v * 0.14 + 3.7) - 0.4) * 2.2, 0.0, 1.0);
mul = 0.88 + 0.24 * gust * gust;
} else if (kind == S(219)) {
const double dust = std::pow(fbm(u * 0.25 - t * 0.2 * (0.4 + ws), v * 0.4), 2.5);
const double glint = std::pow(std::max(0.0, noise(x * 2.5 - t * 0.3, y * 2.5) - 0.9) / 0.1, 2.0);
ar = 40 * dust + 120 * glint; ag = 38 * dust + 60 * glint; ab = 48 * dust + 200 * glint;
} else if (kind == S(220)) {
mul = 0.55 + 0.6 * fbm(u * 0.06 - t * 0.12 * (0.3 + ws), v * 0.09);
} else if (kind == S(221)) {
mul = 0.85 + 0.3 * std::pow(0.5 + 0.5 * std::sin(t * 0.9 + fbm(x * 0.1, y * 0.1) * 8.0), 2.0);
} else if (kind == S(222)) {
mul = 0.8 + 0.35 * (0.5 + 0.5 * std::sin(t * 2.2 - (x + y) * 0.35)) * (0.85 + 0.15 * noise(x * 0.5, t * 6.0));
} else if (kind == S(223)) {
mul = 0.88 + 0.22 * (0.5 + 0.5 * std::sin(t * 1.1 - fbm(x * 0.25, y * 0.25) * 7.0));
} else if (kind == S(224)) {
const double glint = std::pow(std::max(0.0, noise(x * 3.0 - t * 0.2, y * 3.0 + t * 0.15) - 0.88) / 0.12, 3.0);
ar = ag = ab = 90 * glint;
} else if (kind == S(205)) {
const double mist = std::pow(fbm(u * 0.18 - t * 0.12 * (0.3 + ws), v * 0.3), 2.0) * (0.5 + 0.5 * std::sin(t * 0.25));
ar = 28 * mist; ag = 32 * mist; ab = 28 * mist;
}
}
bool drawPictureGround(Canvas& c, const Zaq& zaq, const std::string& kind, double t, double level) {
const auto pic = groundPicture(kind);
if (!pic) return false;
const auto glowPic = kind == S(207) ? groundPicture(S(225)) : nullptr;
const int x0 = std::max(0, c.X(0)), x1 = std::min(c.w, c.X(zaq.w));
const int y0 = std::max(0, c.Y(0)), y1 = std::min(c.h, c.Y(zaq.h));
const double offX = std::max(0.0, (60.0 - zaq.w) / 2), offY = std::max(0.0, (44.0 - zaq.h) / 2);
constexpr int k = 8;
const int sw = (x1 - x0) / k + 2, sh = (y1 - y0) / k + 2;
std::vector<float> over(static_cast<std::size_t>(sw) * sh * 5);
const GroundCtx gctx = tl_g;
parallelRows(sh, [&](int firstRow, int lastRow) {
tl_g = gctx;
for (int sy = firstRow; sy < lastRow; ++sy)
for (int sx = 0; sx < sw; ++sx) {
const double ix = (x0 + sx * k - c.ox) / c.s, iy = (y0 + sy * k - c.oy) / c.s;
double mul, ar, ag, ab, glow;
pictureOverlay(kind, ix, iy, t, mul, ar, ag, ab, glow);
float* q = &over[(static_cast<std::size_t>(sy) * sw + sx) * 5];
q[0] = static_cast<float>(mul); q[1] = static_cast<float>(ar); q[2] = static_cast<float>(ag); q[3] = static_cast<float>(ab);
q[4] = static_cast<float>(glow);
}
});
struct Axis { int i0, i1; float t; int s; float st; };
auto axis = [](double zbh, double perInch, int n, double coarse, int coarseN) {
double f = zbh * perInch - 0.5;
const double period = 2.0 * (n - 1);
f = std::fmod(std::fabs(f), period);
if (f > n - 1) f = period - f;
Axis a;
a.i0 = std::min(static_cast<int>(f), n - 2); a.i1 = a.i0 + 1; a.t = static_cast<float>(f - a.i0);
a.s = std::min(coarseN - 2, static_cast<int>(coarse)); a.st = static_cast<float>(coarse - a.s);
return a;
};
std::vector<Axis> cols(static_cast<std::size_t>(std::max(0, x1 - x0)));
for (int x = x0; x < x1; ++x)
cols[static_cast<std::size_t>(x - x0)] = axis((x - c.ox) / c.s + offX, pic->w / 60.0, pic->w, static_cast<double>(x - x0) / k, sw);
const int pw = pic->w;
const std::uint8_t* P = pic->px.data();
const std::uint8_t* G = glowPic ? glowPic->px.data() : nullptr;
const int gw = glowPic ? glowPic->w : 0;
const float lv = static_cast<float>(level);
parallelRows(y1 - y0, [&](int firstRow, int lastRow) {
for (int y = y0 + firstRow; y < y0 + lastRow; ++y) {
const Axis ra = axis((y - c.oy) / c.s + offY, pic->h / 44.0, pic->h, static_cast<double>(y - y0) / k, sh);
const std::uint8_t* row0 = P + static_cast<std::size_t>(ra.i0) * pw * 3;
const std::uint8_t* row1 = P + static_cast<std::size_t>(ra.i1) * pw * 3;
const float* o0 = &over[static_cast<std::size_t>(ra.s) * sw * 5];
const float* o1 = o0 + static_cast<std::size_t>(sw) * 5;
const std::uint8_t* g0 = G ? G + static_cast<std::size_t>(std::min(ra.i0, glowPic->h - 1)) * gw : nullptr;
const std::uint8_t* g1 = G ? G + static_cast<std::size_t>(std::min(ra.i1, glowPic->h - 1)) * gw : nullptr;
const float ty = ra.t, uy = 1.0f - ty, oty = ra.st, ouy = 1.0f - oty;
std::uint8_t* out = c.px + (static_cast<std::size_t>(y) * c.w + x0) * 4;
for (int x = x0; x < x1; ++x, out += 4) {
const Axis& ca = cols[static_cast<std::size_t>(x - x0)];
const float tx = ca.t, ux = 1.0f - tx;
const float w00 = ux * uy, w01 = tx * uy, w10 = ux * ty, w11 = tx * ty;
const std::uint8_t* a0 = row0 + ca.i0 * 3; const std::uint8_t* a1 = row0 + ca.i1 * 3;
const std::uint8_t* b0 = row1 + ca.i0 * 3; const std::uint8_t* b1 = row1 + ca.i1 * 3;
float r = a0[0] * w00 + a1[0] * w01 + b0[0] * w10 + b1[0] * w11;
float g = a0[1] * w00 + a1[1] * w01 + b0[1] * w10 + b1[1] * w11;
float b = a0[2] * w00 + a1[2] * w01 + b0[2] * w10 + b1[2] * w11;
const float otx = ca.st, oux = 1.0f - otx;
const float* p00 = o0 + ca.s * 5; const float* p01 = p00 + 5; const float* p10 = o1 + ca.s * 5; const float* p11 = p10 + 5;
const float q00 = oux * ouy, q01 = otx * ouy, q10 = oux * oty, q11 = otx * oty;
const float mul = p00[0] * q00 + p01[0] * q01 + p10[0] * q10 + p11[0] * q11;
r = r * mul + (p00[1] * q00 + p01[1] * q01 + p10[1] * q10 + p11[1] * q11);
g = g * mul + (p00[2] * q00 + p01[2] * q01 + p10[2] * q10 + p11[2] * q11);
b = b * mul + (p00[3] * q00 + p01[3] * q01 + p10[3] * q10 + p11[3] * q11);
if (G) {
const float gl = g0[ca.i0] * w00 + g0[ca.i1] * w01 + g1[ca.i0] * w10 + g1[ca.i1] * w11;
const float extra = ((p00[4] * q00 + p01[4] * q01 + p10[4] * q10 + p11[4] * q11) - 1.0f) * gl * (1.0f / 255.0f);
r += 255.0f * extra; g += 95.0f * extra; b += 15.0f * extra;
}
out[0] = static_cast<std::uint8_t>(std::clamp(r * lv, 0.0f, 255.0f));
out[1] = static_cast<std::uint8_t>(std::clamp(g * lv, 0.0f, 255.0f));
out[2] = static_cast<std::uint8_t>(std::clamp(b * lv, 0.0f, 255.0f));
out[3] = 255;
}
}
});
return true;
}
double weatherFade(const Zaq& zaq, double x, double y) {
const double dx = (x - zaq.w / 2) / (zaq.w / 2), dy = (y - zaq.h / 2) / (zaq.h / 2);
return 0.65 + 0.35 * std::clamp(std::hypot(dx, dy), 0.0, 1.0);
}
double lightning(double t) {
const double window = 9.0;
const int n = static_cast<int>(std::floor(t / window));
if (hash2(n, 41) < 0.35) return 0.0;
const double since = t - (n * window + 1.0 + 6.5 * hash2(n, 43));
if (since < 0 || since > 0.6) return 0.0;
const double first = std::exp(-since * 22.0), echo = since > 0.18 ? std::exp(-(since - 0.18) * 14.0) * 0.7 : 0.0;
return std::min(1.0, first + echo);
}
void drawSoftWeather(Canvas& c, const Zaq& zaq, const std::string& kind, double t, double level) {
const int x0 = std::max(0, c.X(0)), x1 = std::min(c.w, c.X(zaq.w));
const int y0 = std::max(0, c.Y(0)), y1 = std::min(c.h, c.Y(zaq.h));
constexpr int k = 6;
const int sw = (x1 - x0) / k + 2, sh = (y1 - y0) / k + 2;
std::vector<float> soft(static_cast<std::size_t>(sw) * sh * 4);
const GroundCtx gctx = tl_g;
const double flash = kind == S(226) ? lightning(t) : 0.0;
parallelRows(sh, [&](int firstRow, int lastRow) {
tl_g = gctx;
const double wx = tl_g.wx, wy = tl_g.wy, ws = tl_g.ws;
for (int sy = firstRow; sy < lastRow; ++sy)
for (int sx = 0; sx < sw; ++sx) {
const double x = (x0 + sx * k - c.ox) / c.s, y = (y0 + sy * k - c.oy) / c.s;
const double u = x * wx + y * wy, v = -x * wy + y * wx;
const double fade = weatherFade(zaq, x, y);
double r = 0, g = 0, b = 0, a = 0;
if (kind == S(227)) {
const double bank = fbm(u * 0.06 - t * 0.05 * (0.3 + ws), v * 0.09);
const double wisp = fbm(u * 0.25 - t * 0.12 * (0.3 + ws), v * 0.35 + t * 0.02);
const double d = std::clamp((bank - 0.42) * 2.6, 0.0, 1.0) * (0.7 + 0.3 * wisp);
r = 200; g = 205; b = 212; a = d * 0.75;
} else if (kind == S(228) || kind == S(226)) {
const double band = fbm(u * 0.05 - t * 0.2 * (0.3 + ws), v * 0.08);
a = (kind == S(226) ? 0.42 : 0.22) * (0.7 + 0.3 * band);
r = 8; g = 12; b = 20;
if (flash > 0) { r = 225; g = 230; b = 255; a = 0.75 * flash; }
} else if (kind == S(209)) {
const double veil = fbm(u * 0.08 - t * 0.35 * (0.3 + ws), v * 0.12 + t * 0.03);
r = 235; g = 240; b = 248; a = 0.12 + 0.22 * veil;
} else if (kind == S(221)) {
double sx2 = 0, sy2 = 0;
for (int e = 0; e < 2; ++e) {
const double ex = zaq.w * (0.3 + 0.4 * (0.5 + 0.5 * std::sin(t * 0.03 + e * 2.1))), ey = zaq.h * (0.3 + 0.4 * (0.5 + 0.5 * std::cos(t * 0.027 + e * 1.3)));
const double dx = x - ex, dy = y - ey, dist = std::hypot(dx, dy) + 1.0;
const double ang = std::atan2(dy, dx) + t * 0.25 * (e ? -1 : 1) + 6.0 / dist;
sx2 += std::cos(ang) * dist; sy2 += std::sin(ang) * dist;
}
const double swirl = fbm(sx2 * 0.08, sy2 * 0.08);
const double crack = std::pow(std::max(0.0, 1.0 - std::abs(fbm(sx2 * 0.2 + t * 0.3, sy2 * 0.2) - 0.5) * 7.0), 2.0);
const double green = 0.5 + 0.5 * std::sin(swirl * 9.0 + t * 0.4);
r = 150 - 90 * green + 100 * crack; g = 40 + 160 * green * 0.6 + 120 * crack; b = 200 - 80 * green + 55 * crack;
a = std::clamp((swirl - 0.35) * 1.6, 0.0, 0.55) + 0.22 * crack;
}
a *= level * fade;
float* q = &soft[(static_cast<std::size_t>(sy) * sw + sx) * 4];
q[0] = static_cast<float>(r); q[1] = static_cast<float>(g); q[2] = static_cast<float>(b); q[3] = static_cast<float>(std::clamp(a, 0.0, 1.0));
}
});
parallelRows(y1 - y0, [&](int firstRow, int lastRow) {
for (int y = y0 + firstRow; y < y0 + lastRow; ++y) {
const double fy = static_cast<double>(y - y0) / k;
const int sy = std::min(sh - 2, static_cast<int>(fy));
const double ty = fy - sy;
for (int x = x0; x < x1; ++x) {
const double fx = static_cast<double>(x - x0) / k;
const int sx = std::min(sw - 2, static_cast<int>(fx));
const double tx = fx - sx;
double v[4];
for (int ch = 0; ch < 4; ++ch) {
const auto at = [&](int ax, int ay) { return soft[(static_cast<std::size_t>(ay) * sw + ax) * 4 + ch]; };
v[ch] = (at(sx, sy) * (1 - tx) + at(sx + 1, sy) * tx) * (1 - ty) + (at(sx, sy + 1) * (1 - tx) + at(sx + 1, sy + 1) * tx) * ty;
}
c.blend(x, y, static_cast<int>(v[0]), static_cast<int>(v[1]), static_cast<int>(v[2]), v[3]);
}
}
});
}
void softDot(Canvas& c, double cx, double cy, double rad, Rgb col, double a) {
if (a <= 0.002) return;
for (int yy = static_cast<int>(cy - rad); yy <= static_cast<int>(cy + rad); ++yy)
for (int xx = static_cast<int>(cx - rad); xx <= static_cast<int>(cx + rad); ++xx) {
const double d = std::hypot(xx - cx, yy - cy) / rad;
if (d <= 1.0) c.blend(xx, yy, col.r, col.g, col.b, a * (1.0 - d * d));
}
}
void drawWeatherBits(Canvas& c, const Zaq& zaq, const std::string& kind, double t, double level) {
const double wx = tl_g.wx, wy = tl_g.wy, ws = tl_g.ws;
if (kind == S(228) || kind == S(226)) {
const double cell = (kind == S(226) ? 0.65 : 0.9) / std::sqrt(std::max(0.3, level));
const int nx = static_cast<int>(zaq.w / cell) + 1, ny = static_cast<int>(zaq.h / cell) + 1;
const double thick = std::max(1.5, c.s * 0.05);
for (int j = 0; j < ny; ++j)
for (int i = 0; i < nx; ++i) {
const double period = 0.5 + 0.7 * hash2(i, j);
const double cyc = t / period + hash2(i + 9, j);
const int n = static_cast<int>(std::floor(cyc));
const double ph = cyc - n;
const double px = (i + hash2(i * 7 + n, j)) * cell, py = (j + hash2(i, j * 7 + n)) * cell;
if (px > zaq.w || py > zaq.h) continue;
const double fade = weatherFade(zaq, px, py) * level;
const double puddle = std::clamp((fbm(px * 0.12, py * 0.12) - 0.55) * 4.0, 0.0, 1.0);
if (ph < 0.25) {
const double k = ph / 0.25, len = (0.35 + 0.25 * ws);
const double ax = px - wx * len * (1 - k) * 2.0, ay = py - wy * len * (1 - k) * 2.0;
segment(c, c.X(ax), c.Y(ay), c.X(ax + wx * len * 0.6), c.Y(ay + wy * len * 0.6), thick, {215, 228, 250}, std::min(1.0, 0.8 * fade));
} else {
const double k = (ph - 0.25) / 0.75;
const double r = (0.08 + (0.25 + 0.35 * puddle) * k) * c.s;
ring(c, c.X(px), c.Y(py), r, thick, {200, 215, 240}, std::min(1.0, (1.0 - k) * (0.7 + 0.4 * puddle) * fade), 0);
}
}
} else if (kind == S(209)) {
const int count = static_cast<int>(zaq.w * zaq.h * 2.4 * std::max(0.3, level));
for (int i = 0; i < count; ++i) {
const double period = 6.0 + 6.0 * hash2(i, 3);
const double cyc = t / period + hash2(i, 5);
const int n = static_cast<int>(std::floor(cyc));
const double ph = cyc - n;
const double sx = hash2(i, n * 3 + 1) * zaq.w, sy = hash2(i, n * 3 + 2) * zaq.h;
const double run = ph * (2.0 + 4.0 * ws);
const double wob = 0.4 * std::sin(ph * 12.0 + i);
const double x = sx + wx * run - wy * wob, y = sy + wy * run + wx * wob;
if (x < 0 || y < 0 || x > zaq.w || y > zaq.h) continue;
const double a = std::min(1.0, std::sin(ph * 3.14159) * 1.3 * level * weatherFade(zaq, x, y));
softDot(c, c.X(x), c.Y(y), std::max(2.5, c.s * (0.1 + 0.12 * (1.0 - ph) * hash2(i, 9))), {250, 252, 255}, a);
}
}
}
std::string floorFor(const std::string& look) {
if (look == S(172) || look == S(229)) return S(214);
if (look == S(196)) return S(215);
if (look == S(194)) return S(194);
if (look == S(193)) return S(223);
if (look == S(195)) return S(221);
if (look == S(192)) return S(205);
return S(18);
}
bool named(const std::string& label, const char* word) {
return upper(label).find(word) != std::string::npos;
}
void plume(Canvas& c, double x, double y, double t, double level, Rgb col, double strength, double heat, int seed) {
const double wx = tl_g.wx, wy = tl_g.wy, ws = tl_g.ws;
const double reach = 9.0;
const double bx0 = std::min(x, x + wx * reach) - 3, bx1 = std::max(x, x + wx * reach) + 3;
const double by0 = std::min(y, y + wy * reach) - 3, by1 = std::max(y, y + wy * reach) + 3;
const int px0 = std::max(0, c.X(bx0)), px1 = std::min(c.w - 1, c.X(bx1));
const int py0 = std::max(0, c.Y(by0)), py1 = std::min(c.h - 1, c.Y(by1));
for (int py = py0; py <= py1; py += 2)
for (int px = px0; px <= px1; px += 2) {
const double ix = (px - c.ox) / c.s, iy = (py - c.oy) / c.s;
const double dx = ix - x, dy = iy - y;
const double along = dx * wx + dy * wy, across = -dx * wy + dy * wx;
if (along < -0.8 || along > reach) continue;
const double width = 0.5 + std::max(0.0, along) * 0.32;
const double body = std::exp(-across * across / (width * width)) * std::exp(-std::max(0.0, along) / 9.0) *
std::min(1.0, (along + 0.8) / 0.8);
const double puff = fbm(ix * 0.5 - t * 0.8 * (0.3 + ws) * wx + seed, iy * 0.5 - t * 0.8 * (0.3 + ws) * wy);
const double a = std::min(0.95, body * std::clamp((puff - 0.25) * 2.2, 0.0, 1.4) * strength * level);
const double r = col.r, g = col.g, b = col.b;
for (int qy = 0; qy < 2; ++qy)
for (int qx = 0; qx < 2; ++qx) c.blend(px + qx, py + qy, static_cast<int>(r), static_cast<int>(g), static_cast<int>(b), a);
}
if (heat > 0) {
for (int f = 0; f < 9; ++f) {
const double fx = x + (hash2(seed, f) - 0.5) * 1.6, fy = y + (hash2(f, seed) - 0.5) * 1.6;
const double flick = std::pow(0.5 + 0.5 * noise(f * 9.0 + seed, t * 7.0 + f), 1.5);
const double lick = 0.35 * flick;
discGlow(c, c.X(fx + wx * lick), c.Y(fy + wy * lick), c.s * (0.12 + 0.3 * flick), {255, 70 + static_cast<int>(110 * flick), 15},
std::min(1.0, 0.95 * heat * level * (0.3 + 0.7 * flick)));
}
}
}
void rubble(Canvas& c, const std::vector<Pt>& poly, int seed, double level) {
for (std::size_t k = 0; k < poly.size(); ++k) {
const Pt& a = poly[k]; const Pt& b = poly[(k + 1) % poly.size()];
const double len = std::hypot(b.x - a.x, b.y - a.y);
const double fallen = hash2(seed, static_cast<int>(k));
const int n = static_cast<int>(len * (2.0 + 8.0 * fallen));
for (int i = 0; i < n; ++i) {
const double t = hash2(seed * 31 + static_cast<int>(k), i), side = (hash2(i, seed + static_cast<int>(k) * 7) - 0.5) * 1.6;
const double nx = -(b.y - a.y) / std::max(1e-6, len), ny = (b.x - a.x) / std::max(1e-6, len);
const double x = a.x + (b.x - a.x) * t + nx * side * 0.6, y = a.y + (b.y - a.y) * t + ny * side * 0.6;
const double r = c.s * (0.1 + 0.18 * hash2(i * 3, seed + static_cast<int>(k)));
const int tone = 60 + static_cast<int>(70 * hash2(i, static_cast<int>(k) * 5 + seed));
softDot(c, c.X(x) + r * 0.35, c.Y(y) + r * 0.35, std::max(1.5, r), {10, 9, 8}, 0.6 * level);
softDot(c, c.X(x), c.Y(y), std::max(1.5, r), {tone, tone - 4, tone - 10}, 0.95 * level);
softDot(c, c.X(x) - r * 0.3, c.Y(y) - r * 0.3, std::max(1.0, r * 0.5), {tone + 50, tone + 46, tone + 40}, 0.5 * level);
}
}
}
enum SpriteRow { kCrow = 0, kCrowShadow = 1, kBee = 2, kButterfly = 3, kLeaf = 4 };
constexpr int kSpriteCell = 96, kSpriteFrames = 8;
void drawSprite(Canvas& c, const GroundPicture& sheet, int row, int frame, double x, double y, double heading,
double size, double alpha, double dark = 0.0) {
if (alpha <= 0.01) return;
const double half = size * c.s / 2;
const int cx = c.X(x), cy = c.Y(y);
const double cs = std::cos(heading), sn = std::sin(heading);
const double px = kSpriteCell / (2 * half);
for (int py = static_cast<int>(cy - half); py <= static_cast<int>(cy + half); ++py)
for (int qx = static_cast<int>(cx - half); qx <= static_cast<int>(cx + half); ++qx) {
if (qx < 0 || py < 0 || qx >= c.w || py >= c.h) continue;
const double dx = qx - cx, dy = py - cy;
const double u = (dx * cs + dy * sn) * px + kSpriteCell / 2.0, v = (-dx * sn + dy * cs) * px + kSpriteCell / 2.0;
if (u < 0 || v < 0 || u >= kSpriteCell - 1 || v >= kSpriteCell - 1) continue;
const int sx = frame * kSpriteCell + static_cast<int>(u), sy = row * kSpriteCell + static_cast<int>(v);
if (sx + 1 >= sheet.w || sy + 1 >= sheet.h) continue;
const std::uint8_t* s0 = &sheet.px[(static_cast<std::size_t>(sy) * sheet.w + sx) * 4];
const double a = s0[3] / 255.0 * alpha;
if (a <= 0.01) continue;
if (dark > 0) c.blend(qx, py, 0, 0, 0, a * dark);
else c.blend(qx, py, s0[0], s0[1], s0[2], a);
}
}
void drawCreatures(Canvas& c, const Zaq& zaq, const std::string& ground, double t, double level) {
const auto sheet = groundPicture(S(211));
if (!sheet || sheet->ch != 4) return;
const double wx = tl_g.wx, wy = tl_g.wy, ws = tl_g.ws;
const bool green = ground == S(204) || ground == S(215) || ground == S(218) || ground == S(205) || ground == S(19);
const bool bleak = ground == S(206) || ground == S(216) || ground == S(214) || ground == S(207) || ground == S(223) ||
ground == S(219) || ground == S(220) || ground == S(221) || ground == S(208) || ground == S(209) || ground == S(224);
auto wrapX = [&](double v) { return std::fmod(std::fmod(v, zaq.w + 8) + zaq.w + 8, zaq.w + 8) - 4; };
auto wrapY = [&](double v) { return std::fmod(std::fmod(v, zaq.h + 8) + zaq.h + 8, zaq.h + 8) - 4; };
for (int i = 0; i < 2; ++i) {
const double period = 38.0 + 17.0 * i;
const double ph = std::fmod(t / period + i * 0.37, 1.0);
if (ph > 0.45) continue;
const double k = ph / 0.45;
const double dir = -0.6 + 1.2 * hash2(i, static_cast<int>(t / period));
const double sx = -6, sy = zaq.h * (0.2 + 0.6 * hash2(i + 5, static_cast<int>(t / period)));
const double x = sx + (zaq.w + 12) * k * std::cos(dir), y = sy + (zaq.w + 12) * k * std::sin(dir);
drawSprite(c, *sheet, kCrowShadow, static_cast<int>(t * 8 + i * 3) % kSpriteFrames, x, y, dir + 1.5708, 4.5, 0.9, 0.35 * level);
}
{
for (int i = 0; i < (bleak ? 3 : 2); ++i) {
const double ccx = zaq.w * (0.2 + 0.6 * (0.5 + 0.5 * std::sin(t * 0.013 + i * 2.1))), ccy = zaq.h * (0.25 + 0.5 * (0.5 + 0.5 * std::cos(t * 0.011 + i * 1.7)));
const double rad = 4.0 + 2.5 * i, ang = t * (0.18 + 0.04 * i) * (i % 2 ? -1 : 1) + i * 2.0;
const double x = ccx + rad * std::cos(ang), y = ccy + rad * std::sin(ang);
const double heading = ang + (i % 2 ? -1.5708 : 1.5708) + 1.5708;
const int frame = (static_cast<int>(t * 9 + i * 2) % 16) < 8 ? static_cast<int>(t * 9 + i * 2) % kSpriteFrames : 4;
drawSprite(c, *sheet, kCrowShadow, frame, x, y, heading, 3.4, 0.6, 0.22 * level);
drawSprite(c, *sheet, kCrowShadow, frame, x + 0.15, y + 0.15, heading, 3.6, 0.5, 0.16 * level);
}
}
if (green) {
for (int i = 0; i < 4; ++i) {
const double x = wrapX(zaq.w * hash2(i, 61) + 6 * std::sin(t * 0.11 + i) + 3 * std::sin(t * 0.37 + i * 2) + t * 0.15 * wx);
const double y = wrapY(zaq.h * hash2(i, 67) + 4 * std::cos(t * 0.13 + i * 3) + 2 * std::sin(t * 0.41 + i) + t * 0.15 * wy);
const double dx = 6 * 0.11 * std::cos(t * 0.11 + i) + 3 * 0.37 * std::cos(t * 0.37 + i * 2) + 0.15 * wx;
const double dy = -4 * 0.13 * std::sin(t * 0.13 + i * 3) + 2 * 0.41 * std::cos(t * 0.41 + i) + 0.15 * wy;
drawSprite(c, *sheet, kButterfly, static_cast<int>(t * 12 + i * 3) % kSpriteFrames, x, y, std::atan2(dy, dx) + 1.5708, 1.6, level);
}
for (int i = 0; i < 6; ++i) {
const double hx = zaq.w * hash2(i, 71), hy = zaq.h * hash2(i, 73);
const double ang = t * (1.6 + 0.3 * i) + i;
const double x = hx + 1.2 * std::cos(ang) + 0.4 * std::sin(ang * 2.7), y = hy + 0.8 * std::sin(ang * 1.3);
drawSprite(c, *sheet, kBee, static_cast<int>(t * 30 + i) % kSpriteFrames, x, y, ang + 3.1416, 0.8, level);
}
if (ground != S(205))
for (int i = 0; i < 10; ++i) {
const double period = 9.0 + 4.0 * hash2(i, 79);
const double cyc = t / period + hash2(i, 83);
const int n = static_cast<int>(std::floor(cyc));
const double ph = cyc - n;
const double run = ph * (8.0 + 10.0 * ws);
const double x0 = zaq.w * hash2(i, n * 3 + 1), y0 = zaq.h * hash2(i, n * 3 + 2);
const double x = x0 + wx * run + 0.6 * std::sin(ph * 9 + i), y = y0 + wy * run + 0.6 * std::cos(ph * 7 + i);
const double fade = std::sin(ph * 3.14159);
drawSprite(c, *sheet, kLeaf, static_cast<int>(t * 8 + i) % kSpriteFrames, x, y, t * 0.7 + i, 1.1, fade * level);
}
}
}
Rgb scaled(Rgb c, double k);
void drawSummary(Canvas& c, const Zaq& zaq, const Zba& zba, double B) {
const double cell = std::max(1.0, c.s * 0.16);
const double cx = c.X(zaq.w / 2), cy = c.Y(zaq.h / 2);
const std::string n1 = zbdName(zaq, zba, 1), n2 = zbdName(zaq, zba, 2);
const std::string result = zba.zan1 == zba.zan2 ? S(230) : (zba.zan1 > zba.zan2 ? n1 : n2) + S(231);
const std::string zbb = n1 + S(26) + std::to_string(zba.zan1) + S(29) + std::to_string(zba.zan2) + S(26) + n2;
std::string rounds;
for (std::size_t i = 0; i < zba.zanZbi.size(); ++i)
rounds += (i ? S(232) : S(18)) + std::string(S(233)) + std::to_string(i + 1) + S(26) + std::to_string(zba.zanZbi[i][0]) + S(184) + std::to_string(zba.zanZbi[i][1]);
const double pw = std::max({textWidth(result, cell * 1.6), textWidth(zbb, cell), textWidth(rounds, cell * 0.6)}) + c.s * 2.0;
const double ph = c.s * 6.5;
for (int y = static_cast<int>(cy - ph / 2); y < static_cast<int>(cy + ph / 2); ++y)
for (int x = static_cast<int>(cx - pw / 2); x < static_cast<int>(cx + pw / 2); ++x) c.blend(x, y, 0, 0, 0, 0.82);
text(c, S(234), cx, cy - c.s * 2.5, cell * 0.7, scaled(kGold, B), 1.0);
text(c, result, cx, cy - c.s * 0.7, cell * 1.6, scaled(zba.zan1 == zba.zan2 ? kWhite : (zba.zan1 > zba.zan2 ? zba.c1 : zba.c2), B), 1.0);
text(c, zbb, cx, cy + c.s * 1.1, cell, scaled(kWhite, B), 1.0);
if (!rounds.empty()) text(c, rounds, cx, cy + c.s * 2.4, cell * 0.6, scaled(kWhite, B), 0.85);
}
void renderScoreboard(std::uint8_t* rgba, int w, int h, double) {
Zaq zaq;
Zba zba;
{
std::lock_guard<std::mutex> lock(g_mutex);
zaq = g_zaq;
zba = g_zba;
}
for (std::size_t i = 0; i < static_cast<std::size_t>(w) * h; ++i) {
rgba[i * 4] = 12; rgba[i * 4 + 1] = 12; rgba[i * 4 + 2] = 14; rgba[i * 4 + 3] = 255;
}
Canvas c {rgba, w, h, 1, 0, 0};
const double u = h / 30.0;
auto side = [&](int pl, double x) {
const Rgb col = pl == 2 ? zba.c2 : zba.c1;
const bool active = !zba.over && zba.zbf == pl;
for (int y = static_cast<int>(u * 6); y < static_cast<int>(u * 24); ++y)
for (int xx = static_cast<int>(x - w * 0.22); xx < static_cast<int>(x + w * 0.22); ++xx) c.blend(xx, y, col.r, col.g, col.b, active ? 0.22 : 0.1);
text(c, zbdName(zaq, zba, pl), x, u * 8.5, u * 0.2, col, 1.0);
text(c, std::to_string(pl == 2 ? zba.zan2 : zba.zan1), x, u * 14.5, u * 0.6, kWhite, 1.0);
text(c, S(235), x, u * 18.8, u * 0.14, kWhite, 0.7);
text(c, S(236) + std::to_string(pl == 2 ? zba.zao2 : zba.zao1), x, u * 21.5, u * 0.17, col, 0.9);
};
side(1, w * 0.27);
side(2, w * 0.73);
const std::string top = zba.over ? std::string(S(234)) : S(237) + std::to_string(zba.zbi) + S(232) + zapAt(zaq, zba.zap).name;
text(c, top, w / 2.0, u * 3.0, std::min(u * 0.22, w * 0.9 / (top.size() * 6.0 + 1)), kGold, 1.0);
text(c, upper(zaq.title), w / 2.0, u * 27.0, std::min(u * 0.14, w * 0.9 / (zaq.title.size() * 6.0 + 1)), kWhite, 0.7);
}
void drawMatchCard(Canvas& c, const Zaq& zaq, bool side) {
const int x0 = std::max(0, c.X(0)), x1 = std::min(c.w, c.X(zaq.w));
const int y0 = std::max(0, c.Y(0)), y1 = std::min(c.h, c.Y(zaq.h));
static const Rgb patches[] = {{64, 64, 64}, {128, 128, 128}, {192, 192, 192}, {255, 255, 255}, {200, 40, 40}, {40, 170, 60}, {50, 80, 210}};
const int n = 7;
for (int y = y0; y < y1; ++y)
for (int x = x0; x < x1; ++x) {
const double along = side ? static_cast<double>(y - y0) / std::max(1, y1 - y0) : static_cast<double>(x - x0) / std::max(1, x1 - x0);
const Rgb& col = patches[std::min(n - 1, static_cast<int>(along * n))];
std::uint8_t* p = c.px + (static_cast<std::size_t>(y) * c.w + x) * 4;
p[0] = static_cast<std::uint8_t>(col.r); p[1] = static_cast<std::uint8_t>(col.g); p[2] = static_cast<std::uint8_t>(col.b); p[3] = 255;
}
const double cell = std::max(1.0, c.s * 0.11);
text(c, S(238), c.X(zaq.w / 2), c.Y(zaq.h / 2), cell, kWhite, 1.0);
}
void applyProjectorGains(Canvas& c, const Zaq& zaq, const Projectors& pj) {
bool any = false;
for (const auto& g : pj.gain) for (double v : g) any = any || std::fabs(v - 1.0) > 1e-3;
if (!pj.two || !any) return;
const int x0 = std::max(0, c.X(0)), x1 = std::min(c.w, c.X(zaq.w));
const int y0 = std::max(0, c.Y(0)), y1 = std::min(c.h, c.Y(zaq.h));
const double mid = pj.sideBySide ? zaq.w / 2 : zaq.h / 2, half = pj.overlap / 2;
parallelRows(y1 - y0, [&](int firstRow, int lastRow) {
for (int y = y0 + firstRow; y < y0 + lastRow; ++y) {
std::uint8_t* p = c.px + (static_cast<std::size_t>(y) * c.w + x0) * 4;
for (int x = x0; x < x1; ++x, p += 4) {
const double pos = pj.sideBySide ? (x - c.ox) / c.s : (y - c.oy) / c.s;
double k = std::clamp((pos - (mid - half)) / std::max(1e-6, 2 * half), 0.0, 1.0);
k = k * k * (3 - 2 * k);
double g[4];
for (int i = 0; i < 4; ++i) g[i] = pj.gain[0][i] * (1 - k) + pj.gain[1][i] * k;
p[0] = static_cast<std::uint8_t>(std::clamp(p[0] * g[0] * g[1], 0.0, 255.0));
p[1] = static_cast<std::uint8_t>(std::clamp(p[1] * g[0] * g[2], 0.0, 255.0));
p[2] = static_cast<std::uint8_t>(std::clamp(p[2] * g[0] * g[3], 0.0, 255.0));
}
}
});
}
void saveProjectors(const Projectors& p) {
std::error_code ec;
fs::create_directories(zaqDir(), ec);
std::ofstream out(zaqDir() / S(239), std::ios::trunc);
out << p.two << S(26) << p.sideBySide << S(26) << p.first << S(26) << p.second << S(26) << p.overlap;
for (const auto& g : p.gain) for (double v : g) out << S(26) << v;
out << S(200);
}
void loadProjectors() {
std::ifstream in(zaqDir() / S(239));
Projectors p;
if (in >> p.two >> p.sideBySide >> p.first >> p.second >> p.overlap) {
for (auto& g : p.gain) for (double& v : g) if (!(in >> v)) v = 1.0;
std::lock_guard<std::mutex> lock(g_mutex);
g_projectors = p;
}
}
void drawGround(Canvas& c, const Zaq& zaq, const std::string& kind, double t, double level) {
if (kind != S(208) && drawPictureGround(c, zaq, kind, t, level / 0.6)) return;
const int x0 = std::max(0, c.X(0)), x1 = std::min(c.w, c.X(zaq.w));
const int y0 = std::max(0, c.Y(0)), y1 = std::min(c.h, c.Y(zaq.h));
constexpr int k = 4;
const int sw = (x1 - x0) / k + 2, sh = (y1 - y0) / k + 2;
std::vector<float> coarse(static_cast<std::size_t>(sw) * sh * 4);
const MatData* mat = tl_mat;
const GroundCtx gctx = tl_g;
parallelRows(sh, [&](int firstRow, int lastRow) {
tl_mat = mat;
tl_g = gctx;
for (int sy = firstRow; sy < lastRow; ++sy) {
for (int sx = 0; sx < sw; ++sx) {
const double ix = (x0 + sx * k - c.ox) / c.s, iy = (y0 + sy * k - c.oy) / c.s;
Rgb col; double a;
groundLook(kind, ix, iy, t, col, a);
float* q = &coarse[(static_cast<std::size_t>(sy) * sw + sx) * 4];
q[0] = static_cast<float>(col.r); q[1] = static_cast<float>(col.g); q[2] = static_cast<float>(col.b);
q[3] = static_cast<float>(std::clamp(a * level, 0.0, 1.0));
}
}
});
parallelRows(y1 - y0, [&](int firstRow, int lastRow) {
for (int y = y0 + firstRow; y < y0 + lastRow; ++y) {
const double fy = static_cast<double>(y - y0) / k;
const int sy = std::min(sh - 2, static_cast<int>(fy));
const double ty = fy - sy;
for (int x = x0; x < x1; ++x) {
const double fx = static_cast<double>(x - x0) / k;
const int sx = std::min(sw - 2, static_cast<int>(fx));
const double tx = fx - sx;
float v[4];
for (int ch = 0; ch < 4; ++ch) {
const auto at = [&](int ax, int ay) { return coarse[(static_cast<std::size_t>(ay) * sw + ax) * 4 + ch]; };
v[ch] = static_cast<float>((at(sx, sy) * (1 - tx) + at(sx + 1, sy) * tx) * (1 - ty) +
(at(sx, sy + 1) * (1 - tx) + at(sx + 1, sy + 1) * tx) * ty);
}
c.blend(x, y, static_cast<int>(v[0]), static_cast<int>(v[1]), static_cast<int>(v[2]), v[3]);
}
}
});
}
void drawCalibration(Canvas& c, const Zaq& zaq, int step = 0, int steps = 4) {
const double tick = std::max(1.0, c.s * 0.05);
for (double x = 0; x <= zaq.w + 1e-6; x += 6) segment(c, c.X(x), c.Y(0), c.X(x), c.Y(zaq.h), tick, kWhite, 0.25);
for (double y = 0; y <= zaq.h + 1e-6; y += 6) segment(c, c.X(0), c.Y(y), c.X(zaq.w), c.Y(y), tick, kWhite, 0.25);
for (int i = 0; i <= static_cast<int>(zaq.w); ++i) {
const double len = (i % 6 == 0 ? 0.9 : 0.4) * c.s;
segment(c, c.X(i), c.Y(0), c.X(i), c.Y(0) + len, tick, kWhite, 0.9);
segment(c, c.X(i), c.Y(zaq.h), c.X(i), c.Y(zaq.h) - len, tick, kWhite, 0.9);
}
for (int i = 0; i <= static_cast<int>(zaq.h); ++i) {
const double len = (i % 6 == 0 ? 0.9 : 0.4) * c.s;
segment(c, c.X(0), c.Y(i), c.X(0) + len, c.Y(i), tick, kWhite, 0.9);
segment(c, c.X(zaq.w), c.Y(i), c.X(zaq.w) - len, c.Y(i), tick, kWhite, 0.9);
}
const double cell = std::max(1.0, c.s * 0.07);
for (int x = 12; x < static_cast<int>(zaq.w); x += 12) {
for (int y = 12; y < static_cast<int>(zaq.h); y += 12) {
const double cx = c.X(x), cy = c.Y(y), arm = c.s * 0.75;
segment(c, cx - arm, cy, cx + arm, cy, tick * 1.5, kGold, 1.0);
segment(c, cx, cy - arm, cx, cy + arm, tick * 1.5, kGold, 1.0);
text(c, std::to_string(x) + S(240) + std::to_string(y) + S(241), cx, cy + c.s * 1.2, cell, kGold, 1.0);
}
}
outline(c, {{0, 0}, {zaq.w, 0}, {zaq.w, zaq.h}, {0, zaq.h}}, tick * 2, kWhite, 1.0);
if (step > 0) {
text(c, S(242) + std::to_string(step) + S(243) + std::to_string(steps), c.X(zaq.w / 2), c.Y(zaq.h / 2),
cell * 1.6, kWhite, 0.9);
text(c, S(244), c.X(zaq.w / 2), c.Y(0) + c.s * 1.8, cell, kWhite, 0.9);
text(c, S(244), c.X(zaq.w / 2), c.Y(zaq.h) - c.s * 1.8, cell, kWhite, 0.9);
text(c, S(244), c.X(0) + c.s * 2.6, c.Y(zaq.h / 2), cell, kWhite, 0.9);
text(c, S(244), c.X(zaq.w) - c.s * 2.6, c.Y(zaq.h / 2), cell, kWhite, 0.9);
} else {
text(c, S(245) + std::to_string(static_cast<int>(zaq.w)) + S(246) + std::to_string(static_cast<int>(zaq.h)) + S(241),
c.X(zaq.w / 2), c.Y(zaq.h / 2), cell * 1.6, kWhite, 0.9);
}
}
void drawLineUp(Canvas& c, const Zaq& zaq, const LineUp& lu, const Projectors& pjs) {
if (lu.step < 2 || !pjs.two) return;
const bool side = pjs.sideBySide;
const double across = side ? zaq.w : zaq.h;
const double half = across / 2 + pjs.overlap / 2;
const double tick = std::max(1.0, c.s * 0.04);
if (lu.step == 2 || lu.step == 3) {
const bool first = lu.step == 2;
const double from = first ? 0 : across - half, to = first ? half : across;
const double mid = (from + to) / 2;
const double cx = side ? c.X(mid) : c.X(zaq.w / 2), cy = side ? c.Y(zaq.h / 2) : c.Y(mid);
text(c, std::to_string(first ? pjs.first : pjs.second), cx, cy, std::max(1.0, c.s * 0.6),
first ? kP1 : kP2, 0.9);
return;
}
const double a = across - half, b = half;
for (double v = std::ceil(a); v <= b + 1e-6; v += 1.0) {
if (side) segment(c, c.X(v), c.Y(0), c.X(v), c.Y(zaq.h), tick, kGold, 0.8);
else segment(c, c.X(0), c.Y(v), c.X(zaq.w), c.Y(v), tick, kGold, 0.8);
}
for (double v = 0; v <= (side ? zaq.h : zaq.w) + 1e-6; v += 1.0) {
if (side) segment(c, c.X(a), c.Y(v), c.X(b), c.Y(v), tick, kGold, 0.8);
else segment(c, c.X(v), c.Y(a), c.X(v), c.Y(b), tick, kGold, 0.8);
}
}
void drawTrackers(Canvas& c, const Zba& zba) {
const auto now = Clock::now();
for (const auto& t : zba.trackers) {
if (!t.placed) continue;
const Rgb col = t.zbd == 2 ? zba.c2 : zba.c1;
const double w = 3.2, h = 0.38, x0 = t.at.x - w / 2, y0 = t.at.y + 1.0;
const bool flash = now - t.bracketAt < std::chrono::milliseconds(1500) &&
(std::chrono::duration<double>(now - t.bracketAt).count() * 6.0) - std::floor(std::chrono::duration<double>(now - t.bracketAt).count() * 6.0) < 0.5;
for (int py = c.Y(y0 - 0.08); py < c.Y(y0 + h + 0.08); ++py)
for (int px = c.X(x0 - 0.08); px < c.X(x0 + w + 0.08); ++px) c.blend(px, py, 0, 0, 0, 0.85);
const int segs = t.max <= 30 ? t.max : 1;
const double gap = segs > 1 ? 0.04 : 0.0, sw = (w - gap * (segs - 1)) / segs;
for (int i = 0; i < segs; ++i) {
const double share = segs > 1 ? (i < t.wounds ? 1.0 : 0.0) : static_cast<double>(t.wounds) / std::max(1, t.max);
const double sx = x0 + i * (sw + gap);
for (int py = c.Y(y0); py < c.Y(y0 + h); ++py) {
for (int px = c.X(sx); px < c.X(sx + sw); ++px) {
const bool full = segs > 1 ? share > 0 : (px - c.X(sx)) < share * (c.X(sx + sw) - c.X(sx));
const Rgb on = flash ? kWhite : col;
if (full) c.blend(px, py, on.r, on.g, on.b, 1.0);
else c.blend(px, py, 60, 60, 60, 1.0);
}
}
}
std::string label = t.name.substr(0, 14) + S(26) + std::to_string(t.wounds) + S(247) + std::to_string(t.max);
if (t.perModel > 0) label = t.name.substr(0, 14) + S(26) + std::to_string((t.wounds + t.perModel - 1) / t.perModel) + S(247) +
std::to_string(t.max / t.perModel) + S(248);
text(c, label, c.X(t.at.x), c.Y(y0 - 0.45), std::max(1.0, c.s * 0.06), t.wounds > 0 ? col : Rgb {140, 140, 140}, 1.0);
const double since = std::chrono::duration<double>(now - t.downAt).count();
if (t.wounds == 0 && since >= 1.0 && since < 60.0)
plume(c, t.at.x, t.at.y, std::chrono::duration<double>(now.time_since_epoch()).count() * 0.001, 1.0, {120, 116, 110}, 0.6 * (1.0 - since / 60.0), 0.0, t.id * 17);
if (t.wounds == 0 && since >= 0 && since < 4.0) {
for (int k = 0; k < 7; ++k) {
const double rise = since * (0.6 + 0.1 * k), r = 0.35 + 0.15 * since + 0.05 * k;
const double cx = t.at.x + std::sin(k * 1.7 + since) * 0.6, cy = t.at.y - rise;
const double a = 0.45 * (1.0 - since / 4.0);
for (int py = c.Y(cy - r); py < c.Y(cy + r); ++py)
for (int px = c.X(cx - r); px < c.X(cx + r); ++px) {
const double dx = (px - c.X(cx)) / (r * c.s), dy = (py - c.Y(cy)) / (r * c.s);
const double d = dx * dx + dy * dy;
if (d < 1.0) c.blend(px, py, 150, 150, 150, a * (1.0 - d));
}
}
}
}
}
void drawJoin(Canvas& c, const Zaq& zaq, const Join& j) {
if (!j.on || j.size <= 0) return;
tl_keepOut.clear();
const double side = 8.0, quiet = 4.0;
const double cell = side / (j.size + 2 * quiet);
const double x0 = zaq.w / 2 - side / 2, y0 = zaq.h - side - 4.5;
for (int py = c.Y(y0 - 2.4); py < c.Y(y0 + side + 1.8); ++py)
for (int px = c.X(x0 - 1.5); px < c.X(x0 + side + 1.5); ++px) c.blend(px, py, 0, 0, 0, 1.0);
for (int py = c.Y(y0); py < c.Y(y0 + side); ++py)
for (int px = c.X(x0); px < c.X(x0 + side); ++px) c.blend(px, py, 255, 255, 255, 1.0);
for (int my = 0; my < j.size; ++my) {
for (int mx = 0; mx < j.size; ++mx) {
if (!j.modules[static_cast<std::size_t>(my) * j.size + mx]) continue;
const double ix = x0 + (quiet + mx) * cell, iy = y0 + (quiet + my) * cell;
for (int py = c.Y(iy); py < c.Y(iy + cell); ++py)
for (int px = c.X(ix); px < c.X(ix + cell); ++px) c.blend(px, py, 0, 0, 0, 1.0);
}
}
const double t = std::max(1.0, c.s * 0.12);
text(c, S(249), c.X(zaq.w / 2), c.Y(y0 - 1.2), t, kWhite, 1.0);
const int n = phonesNow(j);
text(c, n == 1 ? std::string(S(250)) : std::to_string(n) + S(251), c.X(zaq.w / 2),
c.Y(y0 + side + 0.9), t * 0.8, kWhite, 0.9);
}
double clockSeconds(const Zba& g, int zbd) {
double t = zbd == 2 ? g.clock2 : g.clock1;
if (g.clockOn && !g.clockPaused && g.zbf == zbd)
t += std::chrono::duration<double>(Clock::now() - g.clockSince).count();
return t;
}
std::string clockText(double seconds) {
const int s = static_cast<int>(seconds);
char out[16];
std::snprintf(out, sizeof(out), S(252), s / 60, s % 60);
return out;
}
void bankClock(Zba& g) {
if (g.clockOn && !g.clockPaused) {
const auto now = Clock::now();
(g.zbf == 2 ? g.clock2 : g.clock1) += std::chrono::duration<double>(now - g.clockSince).count();
g.clockSince = now;
}
}
int autoZbbFor(const Zaq& zaq, int zbd) {
int mine = 0, theirs = 0;
for (const auto& o : zaq.zabs) if (!o.muted) { if (o.owner == zbd) ++mine; else if (o.owner) ++theirs; }
int zan = 0;
for (const auto& sc : zaq.zbbs) {
if (sc.rule == S(169) && mine >= std::atoi(sc.arg.c_str())) zan += sc.zan;
else if (sc.rule == S(253) && mine > theirs) zan += sc.zan;
else if (sc.rule == S(170)) {
for (const auto& o : zaq.zabs) if (!o.muted && o.owner == zbd && o.kind == sc.arg) { zan += sc.zan; break; }
}
}
return zan;
}
void zbbNow(const Zaq& zaq, Zba& g) {
if (!g.autoZbb || zaq.zbbs.empty() || g.zbi < zaq.zbbFrom) return;
int& total = g.zbf == 2 ? g.zan2 : g.zan1;
const int before = total;
total = std::min(zanCap(zaq), total + autoZbbFor(zaq, g.zbf));
g.awarded[{g.zbi, g.zbf}] = total - before;
g.lastZbb = zbdName(zaq, g, g.zbf == 2 ? 2 : 1) + S(254) + std::to_string(total - before) + S(255);
g.zbbdAt = Clock::now();
}
void endZbf(const Zaq& zaq, Zba& g) {
if (!zaq.zbbAtCommand) zbbNow(zaq, g);
}
void advanceZbf(const Zaq& zaq, Zba& g) {
bankClock(g);
endZbf(zaq, g);
if (iszam(zaq) && g.zbi >= 5 && g.zbf == 2) {
g.over = true;
g.zap = zapCount(zaq) - 1;
g.lastZbb = S(234);
g.zbbdAt = Clock::now();
return;
}
g.zap = 0;
if (g.zbf == 1) g.zbf = 2; else { g.zbf = 1; ++g.zbi; }
if (zaq.zbbAtCommand) zbbNow(zaq, g);
}
void unscoreZbf(Zba& g, int zbi, int zbf) {
auto it = g.awarded.find({zbi, zbf});
if (it == g.awarded.end()) return;
int& zan = zbf == 2 ? g.zan2 : g.zan1;
zan = std::max(0, zan - it->second);
g.awarded.erase(it);
}
Rgb scaled(Rgb c, double k) { return {static_cast<int>(c.r * k), static_cast<int>(c.g * k), static_cast<int>(c.b * k)}; }
Canvas zatCanvas(std::uint8_t* rgba, int w, int h, const Zaq& zaq) {
Canvas c {rgba, w, h, 1, 0, 0};
c.s = std::min(w / zaq.w, h / zaq.h);
c.ox = (w - zaq.w * c.s) / 2;
c.oy = (h - zaq.h * c.s) / 2;
return c;
}
struct EdgeLine { std::string text; double y, sc, plateAlpha; Rgb col; bool flipped; };
std::vector<EdgeLine> edgeLines(const Zaq& zaq, const Zba& zba, const Canvas& c) {
std::vector<EdgeLine> lines;
if (!zba.showStrip || zba.setup) return lines;
const double B = std::clamp(zba.bright, 0.1, 1.0), cell = std::max(1.0, c.s * 0.11);
const std::string who = zba.over ? std::string(S(234))
: zbdName(zaq, zba, zba.zbf == 2 ? 2 : 1) + S(29) + zapAt(zaq, zba.zap).name;
const std::string r = S(237) + std::to_string(zba.zbi) + (iszam(zaq) ? S(256) : S(18));
const std::string zao = S(257) + std::to_string(zba.zao1) + S(29) + std::to_string(zba.zao2);
const std::string zaoTheirs = S(257) + std::to_string(zba.zao2) + S(29) + std::to_string(zba.zao1);
const std::string clk = zba.clockOn ? S(232) + clockText(clockSeconds(zba, 1)) + S(258) + clockText(clockSeconds(zba, 2)) + (zba.clockPaused ? S(259) : S(18)) : S(18);
const std::string clkTheirs = zba.clockOn ? S(232) + clockText(clockSeconds(zba, 2)) + S(258) + clockText(clockSeconds(zba, 1)) + (zba.clockPaused ? S(259) : S(18)) : S(18);
const std::string mine = r + S(232) + who + S(232) + zbdName(zaq, zba, 1) + S(26) + std::to_string(zba.zan1) + S(29) + std::to_string(zba.zan2) + S(26) + zbdName(zaq, zba, 2) + zao + clk;
const std::string theirs = r + S(232) + who + S(232) + zbdName(zaq, zba, 2) + S(26) + std::to_string(zba.zan2) + S(29) + std::to_string(zba.zan1) + S(26) + zbdName(zaq, zba, 1) + zaoTheirs + clkTheirs;
std::string second;
if (std::chrono::duration<double>(Clock::now() - zba.zbbdAt).count() < 8.0 && !zba.lastZbb.empty())
second = zba.lastZbb + S(232);
if (!zaq.zav.empty()) second += S(260) + zaq.zav;
{
const auto& activeZag = zba.tac[zba.zbf == 2 ? 1 : 0];
if (zaq.pack.empty() && activeZag.slot >= 0 && activeZag.pick >= 0 && activeZag.card[activeZag.slot] >= 0)
second += std::string(S(261)) + kZagCards[activeZag.card[activeZag.slot]].zags[activeZag.pick].name;
}
if (zba.zan1 != zba.zan2) second += (second.empty() ? S(18) : S(232)) + std::string(S(262)) + (zba.zan1 < zba.zan2 ? zbdName(zaq, zba, 1) : zbdName(zaq, zba, 2));
const double room = zaq.w * c.s - c.s * 0.8;
auto fit = [&](const std::string& words, double want) { return std::min(want, room / (words.size() * 6.0 + 3.0)); };
const double sc = fit(mine.size() > theirs.size() ? mine : theirs, cell * 0.75);
const double edge = c.s * 0.55 - (cell * 0.75 - sc) * 5;
const Rgb active = zba.over ? kWhite : (zba.zbf == 2 ? zba.c2 : zba.c1);
lines.push_back({mine, c.Y(zaq.h) - edge, sc, 0.8, scaled(active, B), false});
lines.push_back({theirs, c.Y(0) + edge, sc, 0.8, scaled(active, B), true});
auto inner = [&](const std::string& words, bool top, Rgb col) {
const double sc2 = fit(words, sc * 0.85), in = edge + sc * 6.75 + sc2 * 5;
lines.push_back({words, top ? c.Y(0) + in : c.Y(zaq.h) - in, sc2, 0.75, col, top});
};
if (iszam(zaq)) {
for (int pl = 0; pl < 2; ++pl) {
std::string line2;
for (const auto& name : zba.sec[pl].active) line2 += (line2.empty() ? S(18) : S(263)) + name;
if (line2.empty()) line2 = S(264);
line2 = S(265) + line2;
if (!zaq.zav.empty()) line2 += S(266) + zaq.zav;
if (std::chrono::duration<double>(Clock::now() - zba.zbbdAt).count() < 8.0 && !zba.lastZbb.empty())
line2 = zba.lastZbb + S(232) + line2;
inner(line2, pl == 1, scaled(pl == 1 ? zba.c2 : zba.c1, B));
}
} else if (!second.empty()) {
inner(second, false, scaled(kGold, B));
inner(second, true, scaled(kGold, B));
}
if (std::chrono::duration<double>(Clock::now() - zba.remindAt).count() < 30.0 && zba.remindAt != Clock::time_point {}) {
const std::string zap = zapAt(zaq, zba.zap).name;
const std::string words = zap + S(267) + zapReminder(zap);
const double sc3 = fit(words, sc * 0.8), in3 = edge + sc * 6.75 + sc * 0.85 * 10.5 + sc3 * 5;
lines.push_back({words, c.Y(zaq.h) - in3, sc3, 0.8, scaled(kWhite, B), false});
lines.push_back({words, c.Y(0) + in3, sc3, 0.8, scaled(kWhite, B), true});
}
return lines;
}
struct PlateBox { double x0, y0, x1, y1; };
PlateBox plateBox(const EdgeLine& l, const Canvas& c, const Zaq& zaq) {
const double w = textWidth(l.text, l.sc) + l.sc * 4, cx = c.X(zaq.w / 2);
return {cx - w / 2, l.y - l.sc * 5, cx + w / 2, l.y + l.sc * 5};
}
void renderZat(std::uint8_t* rgba, int w, int h, double t) {
Zaq zaq;
Zba zba;
LineUp lineup;
Projectors projectors;
Join join;
std::shared_ptr<const MatData> matForFrame;
{
std::lock_guard<std::mutex> lock(g_mutex);
zaq = g_zaq;
zba = g_zba;
lineup = g_lineup;
projectors = g_projectors;
join = g_join;
if (zba.ground == S(208)) { loadMatOnce(); matForFrame = g_mat; }
}
std::fill(rgba, rgba + static_cast<std::size_t>(w) * h * 4, std::uint8_t {0});
for (std::size_t i = 3; i < static_cast<std::size_t>(w) * h * 4; i += 4) rgba[i] = 255;
Canvas c = zatCanvas(rgba, w, h, zaq);
tl_keepOut.clear();
if (join.on && join.size > 0) {
const double side = 8.0, x0 = zaq.w / 2 - side / 2, y0 = zaq.h - side - 4.5;
tl_keepOut.push_back({static_cast<double>(c.X(x0 - 1.5)), static_cast<double>(c.Y(y0 - 2.4)),
static_cast<double>(c.X(x0 + side + 1.5)), static_cast<double>(c.Y(y0 + side + 1.8))});
}
if (zba.calibrate || lineup.step > 0) {
drawCalibration(c, zaq, lineup.step, projectors.two ? 4 : 2);
drawLineUp(c, zaq, lineup, projectors);
drawJoin(c, zaq, join);
return;
}
const double ts = t * zba.speed;
const double B = std::clamp(zba.bright, 0.1, 1.0);
const Rgb c1 = scaled(zba.c1, B), c2 = scaled(zba.c2, B), hlc = scaled(zba.hl, B), pc = scaled(zba.place, B);
const Rgb white = scaled(kWhite, B), grey = scaled({200, 200, 200}, B);
auto side = [&](int p) { return p == 2 ? c2 : c1; };
const bool arcane = zba.style == 1, ember = zba.style == 2;
const double line = std::max(1.5, c.s * 0.08);
const double cell = std::max(1.0, c.s * 0.11);
const auto edges = edgeLines(zaq, zba, c);
auto clearOfEdges = [&](const std::string& label, double cx, double cy, double alt, double size) {
const double boxW = textWidth(label, size) + size * 2, boxH = size * 9;
const double mid = c.Y(zaq.h / 2);
auto hits = [&](double y) {
for (const auto& l : edges) {
const PlateBox box = plateBox(l, c, zaq);
if (cx + boxW / 2 > box.x0 && cx - boxW / 2 < box.x1 && y + boxH / 2 > box.y0 && y - boxH / 2 < box.y1) return true;
}
return false;
};
if (!hits(cy)) return cy;
if (!hits(alt)) return alt;
const bool low = cy > mid;
for (const auto& l : edges) {
const PlateBox box = plateBox(l, c, zaq);
if (cx + boxW / 2 > box.x0 && cx - boxW / 2 < box.x1 && (l.y > mid) == low)
cy = low ? std::min(cy, box.y0 - boxH / 2) : std::max(cy, box.y1 + boxH / 2);
}
return cy;
};
tl_mat = matForFrame.get();
{
const double wr = zba.windDeg * 3.14159265358979 / 180.0, fr = zba.flowDeg * 3.14159265358979 / 180.0;
tl_g.wx = std::cos(wr); tl_g.wy = std::sin(wr); tl_g.ws = zba.windSpeed;
tl_g.fx = std::cos(fr); tl_g.fy = std::sin(fr);
static std::string edgeKey;
static std::vector<float> edgeField;
static int edgeW = 0, edgeH = 0;
if (zba.ground == S(194)) {
const std::string key = zaq.name + S(268) + std::to_string(zaq.w) + S(268) + std::to_string(zaq.h) + S(268) +
std::to_string(zaq.zas.size()) + S(268) + std::to_string(zaq.zbgs.size());
if (key != edgeKey) {
edgeKey = key;
edgeW = static_cast<int>(zaq.w * 4) + 1; edgeH = static_cast<int>(zaq.h * 4) + 1;
edgeField.assign(static_cast<std::size_t>(edgeW) * edgeH, 99.0f);
for (int j = 0; j < edgeH; ++j)
for (int i = 0; i < edgeW; ++i) {
const double px = (i + 0.5) / 4.0, py = (j + 0.5) / 4.0;
double best = 99.0;
for (const auto& tr : zaq.zas) {
if (tr.poly.size() < 2 || inside(tr.poly, px, py)) { if (tr.poly.size() >= 3 && inside(tr.poly, px, py)) best = 99.0; continue; }
for (std::size_t k = 0, l = tr.poly.size() - 1; k < tr.poly.size(); l = k++) {
const Pt& p0 = tr.poly[l]; const Pt& p1 = tr.poly[k];
const double dx = p1.x - p0.x, dy = p1.y - p0.y, len2 = dx * dx + dy * dy;
const double tt = len2 > 0 ? std::clamp(((px - p0.x) * dx + (py - p0.y) * dy) / len2, 0.0, 1.0) : 0.0;
best = std::min(best, std::hypot(px - (p0.x + tt * dx), py - (p0.y + tt * dy)));
}
}
for (const auto& m : zaq.zbgs) best = std::min(best, std::max(0.0, std::hypot(px - m.p.x, py - m.p.y) - 1.0));
edgeField[static_cast<std::size_t>(j) * edgeW + i] = static_cast<float>(best);
}
}
tl_g.edge = &edgeField; tl_g.ew = edgeW; tl_g.eh = edgeH;
} else {
tl_g.edge = nullptr;
}
}
if (zba.ground != S(19)) drawGround(c, zaq, zba.ground, ts, zba.groundLevel * B);
if (zba.ground == S(208)) drawMatEmbers(c, ts, std::min(1.0, zba.groundLevel * B));
if (zba.weather != S(19)) {
drawWeatherBits(c, zaq, zba.weather, ts, zba.weatherLevel * B);
drawSoftWeather(c, zaq, zba.weather, ts, zba.weatherLevel * B);
}
if (zba.showEdge && !zba.setup) {
const Zap& ph = zapAt(zaq, zba.zap);
const Rgb col = scaled(ph.colour, B);
const double band = c.s * 0.35, dash = c.s * 1.5;
const double run = ts * c.s * 2.5;
const std::vector<Pt> rim {{0.15, 0.15}, {zaq.w - 0.15, 0.15}, {zaq.w - 0.15, zaq.h - 0.15}, {0.15, zaq.h - 0.15}};
outline(c, rim, band * 0.35, col, 0.35);
outline(c, rim, band, col, 0.9, dash, -run);
}
if (zba.showZads) {
for (const auto& z : zaq.zads) {
if (z.muted) continue;
const Rgb col = side(z.zbd);
if (arcane || ember) {
fillPolySoft(c, z.poly, [&](double ix, double iy, Rgb& out, double& a) {
out = col;
a = 0.10 + (arcane ? 0.05 * (fbm(ix * 0.35 + ts * 0.08, iy * 0.35 - ts * 0.05) - 0.5)
: 0.06 * (fbm(ix * 0.6, iy * 0.6 + ts * 0.3) - 0.5));
});
} else {
fillPoly(c, z.poly, [&](int x, int y, double, double) { c.blend(x, y, col.r, col.g, col.b, 0.10); });
}
outline(c, z.poly, line, col, 0.55, c.s * 0.8, ts * c.s * 1.2 * (z.zbd == 2 ? -1 : 1));
}
}
if (zba.showGuides) for (const auto& l : zaq.lines) if (!l.muted)
segment(c, c.X(l.a.x), c.Y(l.a.y), c.X(l.b.x), c.Y(l.b.y), line, white, 0.45, c.s * 0.6);
if (zba.showZac) {
for (const auto& z : zaq.zacs) {
if (z.muted) continue;
const Rgb col = side(z.zbd);
fillPoly(c, z.poly, [&](int x, int y, double, double) { c.blend(x, y, col.r, col.g, col.b, 0.16); });
outline(c, z.poly, line, col, 0.7);
}
}
if (zba.showZas) {
for (std::size_t ti = 0; ti < zaq.zas.size(); ++ti) {
const auto& tr = zaq.zas[ti];
if (tr.muted) continue;
Pt centre;
for (const auto& p : tr.poly) { centre.x += p.x / tr.poly.size(); centre.y += p.y / tr.poly.size(); }
const auto floorPic = groundPicture(floorFor(tr.look));
const int seed = static_cast<int>(ti) * 131 + 7;
fillPolySoft(c, tr.poly, [&](double ix, double iy, Rgb& col, double& a) {
zasLook(tr.look, ix, iy, centre, ts, zba.animate, col, a);
if (floorPic) {
double r, g, b;
samplePicture(*floorPic, ix + seed % 17, iy + seed % 11, r, g, b);
const double k = std::min(1.0, a * 1.3);
col = {static_cast<int>(r * (1 - k) + col.r * k), static_cast<int>(g * (1 - k) + col.g * k), static_cast<int>(b * (1 - k) + col.b * k)};
a = 0.85;
}
col = scaled(col, B);
});
if (tr.look == S(172)) {
rubble(c, tr.poly, seed, B);
if (hash2(seed, 3) > 0.45)
for (int f = 0; f < 1 + static_cast<int>(hash2(seed, 5) * 3); ++f) {
const Pt& a2 = tr.poly[static_cast<std::size_t>(hash2(seed, f + 9) * tr.poly.size()) % tr.poly.size()];
const double fx = a2.x + (centre.x - a2.x) * 0.15, fy = a2.y + (centre.y - a2.y) * 0.15;
const double flick = 0.55 + 0.45 * noise(f * 7.0 + seed, ts * 6.0);
discGlow(c, c.X(fx), c.Y(fy), c.s * (0.5 + 0.2 * flick), scaled(Rgb {255, 140, 40}, B), 0.55 * flick);
}
}
if (named(tr.label, S(269))) plume(c, centre.x, centre.y, ts, B, {165, 160, 152}, 0.8, 0.0, seed);
if (named(tr.label, S(270))) plume(c, centre.x, centre.y, ts, B, {22, 20, 18}, 1.0, 1.0, seed);
if (named(tr.label, S(271)) || named(tr.label, S(272))) plume(c, centre.x, centre.y, ts, B, {240, 244, 248}, 0.85 * (0.6 + 0.4 * std::sin(ts * 0.8 + seed)), 0.0, seed);
outline(c, tr.poly, line * (tr.look == S(172) ? 1.4 : 1.0), grey, tr.look == S(172) ? 0.8 : 0.55);
if (!tr.label.empty())
text(c, tr.label, c.X(centre.x), clearOfEdges(tr.label, c.X(centre.x), c.Y(centre.y), c.Y(centre.y), cell * 1.4),
cell * 1.4, grey, 0.85);
}
for (const auto& m : zaq.zbgs) {
if (m.muted) continue;
const double breathe = 0.45 + 0.2 * std::sin(ts * 1.3 + m.p.x);
ring(c, c.X(m.p.x), c.Y(m.p.y), c.s * 1.0, line * 0.8, grey, breathe, 0, 12, ts * 0.2, 0.55);
{
const int seed = static_cast<int>(m.p.x * 13 + m.p.y * 7);
if (named(m.label, S(269))) plume(c, m.p.x, m.p.y, ts, B, {165, 160, 152}, 0.8, 0.0, seed);
if (named(m.label, S(270))) plume(c, m.p.x, m.p.y, ts, B, {22, 20, 18}, 1.0, 1.0, seed);
if (named(m.label, S(271)) || named(m.label, S(272))) plume(c, m.p.x, m.p.y, ts, B, {240, 244, 248}, 0.85 * (0.6 + 0.4 * std::sin(ts * 0.8 + seed)), 0.0, seed);
}
if (zba.showLabels && !m.label.empty())
text(c, m.label, c.X(m.p.x), clearOfEdges(m.label, c.X(m.p.x), c.Y(m.p.y) + c.s * 1.5, c.Y(m.p.y) - c.s * 1.5, cell * 0.6),
cell * 0.6, grey, 0.75);
}
}
if (zba.wildlife) drawCreatures(c, zaq, zba.ground, ts, B);
if (zba.showPlaces) {
for (const auto& p : zaq.places) {
if (p.muted) continue;
const double spin = ts * 0.6, r = 0.7;
std::vector<Pt> diamond;
for (int k = 0; k < 4; ++k) {
const double ang = spin + k * 1.5707963267948966;
diamond.push_back({p.p.x + r * std::cos(ang), p.p.y + r * std::sin(ang)});
}
const double glow = 0.5 + 0.5 * std::sin(ts * 2.0);
const Rgb held = p.owner ? side(p.owner) : pc;
ring(c, c.X(p.p.x), c.Y(p.p.y), c.s * (1.1 + 0.15 * glow), line, held, (p.owner ? 0.5 : 0.25) + 0.3 * glow,
c.s * (p.owner ? 0.8 : 0.5) * glow);
outline(c, diamond, line * 1.2, held, 1.0);
if (zba.showLabels && !p.label.empty())
text(c, p.label, c.X(p.p.x), clearOfEdges(p.label, c.X(p.p.x), c.Y(p.p.y) + c.s * 1.7, c.Y(p.p.y) - c.s * 1.7, cell * 0.65),
cell * 0.65, held, 0.95);
}
}
if (zba.showZabs) {
const auto now = Clock::now();
for (std::size_t i = 0; i < zaq.zabs.size(); ++i) {
const auto& o = zaq.zabs[i];
if (o.muted) continue;
const double cx = c.X(o.p.x), cy = c.Y(o.p.y), r = (o.range + o.zbg) * c.s;
const bool zbc = o.owner == 3;
const Rgb col = zbc ? white : o.owner ? side(o.owner) : white;
const bool lit = zba.highlight == static_cast<int>(i) + 1;
const double pulse = lit ? 0.6 + 0.4 * std::sin(ts * 4.0) : 1.0;
if (!o.poly.empty()) {
if (o.owner || lit) fillPoly(c, o.poly, [&](int x, int y, double, double) {
c.blend(x, y, col.r, col.g, col.b, lit ? 0.12 * pulse : 0.06);
});
outline(c, o.poly, line * (lit ? 1.8 : 1.2), col, o.owner || lit ? 1.0 : 0.7);
if (lit) outline(c, o.poly, line * 2.5, hlc, 0.35 * pulse);
if (arcane || ember) outline(c, o.poly, line * 0.7, col, 0.9, c.s * 0.35, ts * c.s * 0.3);
const double ly = clearOfEdges(o.label, cx, cy, cy, cell * 1.3);
text(c, o.label, cx, ly, cell * 1.3, col, 1.0);
if (zba.showLabels && !o.kind.empty())
text(c, o.kind, cx, clearOfEdges(o.kind, cx, ly + c.s * 0.9, ly - c.s * 0.9, cell * 0.6), cell * 0.6, col, 0.8);
continue;
}
if (zbc) {
const double flick = std::floor(ts * 2.5 + noise(i * 3.0, ts * 1.5) * 1.5);
const double swap = std::fmod(flick, 2.0) * 3.141592653589793 / 8;
ring(c, cx, cy, r, line * 2.2, c1, 1.0, 0, 8, ts * 0.15 + swap, 0.5);
ring(c, cx, cy, r, line * 2.2, c2, 1.0, 0, 8, ts * 0.15 + 3.141592653589793 / 8 + swap, 0.5);
const bool first = std::fmod(flick, 2.0) < 1.0;
discGlow(c, cx, cy, r, first ? c1 : c2, 0.16 + 0.08 * noise(i * 5.0, ts * 4.0));
const bool above = o.p.y + o.range + o.zbg + 3.5 > zaq.h;
const double up = cy - r - c.s * 0.9, down = cy + r + c.s * 0.9;
const double ty = clearOfEdges(S(273), cx, above ? up : down, above ? down : up, cell * 0.6);
plate(c, S(273), cx, ty, cell * 0.6, 0.8);
text(c, S(273), cx, ty, cell * 0.6, white, 0.95);
} else {
if (o.owner) {
const double breathe = 0.5 + 0.5 * std::sin(ts * 1.6 + i * 1.3);
discGlow(c, cx, cy, r, col, 0.14 + 0.14 * breathe);
}
ring(c, cx, cy, r, line * (lit ? 1.6 : 1.2), col, o.owner || lit ? 1.0 : 0.7, o.owner || lit ? c.s * 0.6 * pulse : 0);
}
if (o.zbg > 0) ring(c, cx, cy, o.zbg * c.s, line, white, 0.9, 0);
const double dir = (i % 2) ? -1 : 1;
if (arcane) {
ring(c, cx, cy, r + c.s * 0.55, line * 1.4, col, 0.7, 0, 24, dir * ts * 0.35, 0.25);
ring(c, cx, cy, r + c.s * 0.95, line * 0.6, col, 0.4, 0, 6, -dir * ts * 0.2, 0.6);
} else if (ember) {
const double flick = 0.55 + 0.45 * noise(i * 7.0, ts * 3.0);
ring(c, cx, cy, r + c.s * 0.5, line, scaled(Rgb {255, 140, 40}, B), 0.35 * flick, c.s * 0.7 * flick, 10, dir * ts * 0.5, 0.7);
} else if (o.owner && !zbc) {
ring(c, cx, cy, r + c.s * 0.5, line, col, 0.5, 0, 8, dir * ts * 0.4, 0.5);
}
if (lit) ring(c, cx, cy, r + c.s * 0.6, line, hlc, 0.45 * pulse, 0);
const double since = std::chrono::duration<double>(now - o.changed).count();
if (o.changed != Clock::time_point {} && since < 1.5) {
const double k = since / 1.5;
ring(c, cx, cy, r + c.s * 4.0 * k, line * 2.0, zbc ? c2 : col, 0.8 * (1 - k), c.s * 0.4);
}
if (o.changed != Clock::time_point {} && since < 1.6 && o.owner) {
const double k = std::min(1.0, since / 1.2), fadeOut = since > 1.2 ? 1.0 - (since - 1.2) / 0.4 : 1.0;
ring(c, cx, cy, r, line * 3.5, zbc ? c1 : col, 0.95 * fadeOut, c.s * 0.35, 1, -1.5707963267948966, k);
}
text(c, o.label, cx, clearOfEdges(o.label, cx, cy, cy, cell * 1.3), cell * 1.3, col, 1.0);
if (zba.showLabels && !o.kind.empty()) {
const bool above = o.p.y + o.range + 1.5 > zaq.h;
const double up = cy - r - c.s * 0.9, down = cy + r + c.s * 0.9;
text(c, o.kind, cx, clearOfEdges(o.kind, cx, above ? up : down, above ? down : up, cell * 0.6), cell * 0.6, col, 0.8);
}
}
}
for (const auto& m : zba.measures) {
if (m.muted) continue;
const Rgb mc = m.zbd ? side(m.zbd) : scaled(Rgb {255, 240, 160}, B);
if (m.kind == S(274)) {
{
const double since = m.at == Clock::time_point {} ? 99.0 : std::chrono::duration<double>(Clock::now() - m.at).count();
const double hot = std::clamp(1.0 - since / 8.0, 0.0, 1.0);
const int cx = c.X(m.a.x), cy = c.Y(m.a.y);
const double r = c.s * 1.3;
for (int py = static_cast<int>(cy - r * 1.3); py <= static_cast<int>(cy + r * 1.3); ++py)
for (int px = static_cast<int>(cx - r * 1.3); px <= static_cast<int>(cx + r * 1.3); ++px) {
const double ix = (px - c.ox) / c.s, iy = (py - c.oy) / c.s;
const double d = std::hypot(px - cx, py - cy) / r + 0.35 * (fbm(ix * 1.5, iy * 1.5) - 0.5);
if (d >= 1.0) continue;
c.blend(px, py, 8, 6, 5, 0.75 * (1.0 - d * d) * B);
if (hot > 0 && d > 0.6) c.blend(px, py, 255, 110, 20, hot * (1.0 - std::fabs(d - 0.8) / 0.2) * 0.8);
}
}
const double cx = c.X(m.a.x), cy = c.Y(m.a.y), r = 9.0 * c.s;
const Rgb red = scaled(Rgb {224, 72, 72}, B);
const std::vector<Pt> disc = [&] {
std::vector<Pt> pts;
for (int k = 0; k < 64; ++k) pts.push_back({m.a.x + 9.0 * std::cos(k * 6.283185307179586 / 64), m.a.y + 9.0 * std::sin(k * 6.283185307179586 / 64)});
return pts;
}();
fillPoly(c, disc, [&](int x, int y, double, double) { c.blend(x, y, red.r, red.g, red.b, 0.10); });
ring(c, cx, cy, r, line * 1.4, red, 0.95, 0, 48, ts * 0.1, 0.55);
ring(c, cx, cy, c.s * 0.3, line * 1.4, red, 1.0, 0);
const std::string d = S(275);
plate(c, d, cx, cy - r, cell * 0.8, 0.8);
text(c, d, cx, cy - r, cell * 0.8, red, 1.0);
continue;
}
if (m.kind == S(276)) {
const double ax = c.X(m.a.x), ay = c.Y(m.a.y), bx = c.X(m.b.x), by = c.Y(m.b.y);
const double len = std::hypot(m.b.x - m.a.x, m.b.y - m.a.y);
const double gap = std::max(0.0, len - (iszam(zaq) ? 1.0 : 0.5));
const int need = std::max(2, static_cast<int>(std::ceil(gap - 1e-9)));
static const int ways[13] = {0, 0, 1, 2, 3, 4, 5, 6, 5, 4, 3, 2, 1};
int ok = 0;
for (int k = std::min(13, need); k <= 12; ++k) ok += k >= 2 ? ways[k] : 0;
const Rgb ccol = side(m.zbd ? m.zbd : 1);
segment(c, ax, ay, bx, by, line * 2.0, ccol, 0.95, c.s * 0.5, ts * c.s * 1.5);
ring(c, bx, by, c.s * 0.5, line * 1.6, ccol, 1.0, c.s * 0.4);
char d[48];
if (need > 12) std::snprintf(d, sizeof(d), S(277), len);
else std::snprintf(d, sizeof(d), S(278), len, need, static_cast<int>(std::lround(ok * 100.0 / 36.0)));
plate(c, d, (ax + bx) / 2, (ay + by) / 2 - c.s * 0.9, cell * 1.1, 0.85);
text(c, d, (ax + bx) / 2, (ay + by) / 2 - c.s * 0.9, cell * 1.1, ccol, 1.0);
} else if (m.kind == S(279)) {
const double ax = c.X(m.a.x), ay = c.Y(m.a.y), bx = c.X(m.b.x), by = c.Y(m.b.y);
segment(c, ax, ay, bx, by, line * 1.4, mc, 0.95);
const double len = std::hypot(m.b.x - m.a.x, m.b.y - m.a.y);
for (int i = 1; i < static_cast<int>(len); ++i) {
const double f = i / len, tx = ax + (bx - ax) * f, ty = ay + (by - ay) * f;
const double nx = -(by - ay) / std::max(1.0, std::hypot(bx - ax, by - ay)), ny = (bx - ax) / std::max(1.0, std::hypot(bx - ax, by - ay));
const double tl = c.s * (i % 6 == 0 ? 0.45 : 0.22);
segment(c, tx - nx * tl, ty - ny * tl, tx + nx * tl, ty + ny * tl, line, mc, 0.9);
}
ring(c, ax, ay, c.s * 0.25, line * 1.4, mc, 1.0, 0);
ring(c, bx, by, c.s * 0.25, line * 1.4, mc, 1.0, 0);
char d[16];
std::snprintf(d, sizeof(d), S(280), len);
plate(c, d, (ax + bx) / 2, (ay + by) / 2 - c.s * 0.9, cell * 1.1, 0.85);
text(c, d, (ax + bx) / 2, (ay + by) / 2 - c.s * 0.9, cell * 1.1, mc, 1.0);
} else {
const double cx = c.X(m.a.x), cy = c.Y(m.a.y);
ring(c, cx, cy, c.s * 0.25, line * 1.4, mc, 1.0, 0);
for (std::size_t i = 0; i < m.radii.size(); ++i) {
const bool run = m.kind == S(281) && i == 1;
const double r = m.radii[i] * c.s;
if (run) ring(c, cx, cy, r, line * 1.2, mc, 0.8, 0, 48, ts * 0.1, 0.5);
else ring(c, cx, cy, r, line * 1.4, mc, 0.9, c.s * 0.25);
char d[24];
std::snprintf(d, sizeof(d), run ? S(282) : S(283), m.radii[i]);
plate(c, d, cx, cy - r, cell * 0.8, 0.8);
text(c, d, cx, cy - r, cell * 0.8, mc, 1.0);
}
}
}
if (zba.setup) {
std::vector<std::string> lines {
S(284) + zaq.title,
std::to_string(static_cast<int>(zaq.w)) + S(246) + std::to_string(static_cast<int>(zaq.h)) + S(241) +
(zaq.zav.empty() ? std::string() : S(266) + zaq.zav),
};
if (!zaq.zas.empty())
lines.push_back(std::string(S(285)) + (zba.layout.empty() ? S(286) : zba.layout) +
S(287));
lines.push_back(S(288));
const double sc = cell * 0.9, gap = sc * 11;
double widest = 0;
for (const auto& l : lines) widest = std::max(widest, textWidth(l, sc));
const double pw = widest + sc * 8, ph = gap * lines.size() + sc * 6;
for (int side2 = 0; side2 < 2; ++side2) {
const bool flip = side2 == 1;
const double cy = c.Y(zaq.h * (flip ? 0.32 : 0.68)), cx = c.X(zaq.w / 2);
for (int y = static_cast<int>(cy - ph / 2); y < static_cast<int>(cy + ph / 2); ++y)
for (int x = static_cast<int>(cx - pw / 2); x < static_cast<int>(cx + pw / 2); ++x) c.blend(x, y, 0, 0, 0, 0.9);
outline(c, {{(cx - pw / 2 - c.ox) / c.s, (cy - ph / 2 - c.oy) / c.s}, {(cx + pw / 2 - c.ox) / c.s, (cy - ph / 2 - c.oy) / c.s},
{(cx + pw / 2 - c.ox) / c.s, (cy + ph / 2 - c.oy) / c.s}, {(cx - pw / 2 - c.ox) / c.s, (cy + ph / 2 - c.oy) / c.s}},
line, flip ? c2 : c1, 0.9);
for (std::size_t i = 0; i < lines.size(); ++i) {
const double off = (static_cast<double>(i) - (lines.size() - 1) / 2.0) * gap;
text(c, upper(lines[i]), cx, cy + (flip ? -off : off), sc, i == 0 ? white : grey, 0.95, flip);
}
}
}
for (const auto& l : edges) {
plate(c, l.text, c.X(zaq.w / 2), l.y, l.sc, l.plateAlpha);
text(c, l.text, c.X(zaq.w / 2), l.y, l.sc, l.col, 0.95, l.flipped);
}
drawTrackers(c, zba);
if (zba.over) drawSummary(c, zaq, zba, B);
drawJoin(c, zaq, join);
if (projectors.two && projectors.match) drawMatchCard(c, zaq, projectors.sideBySide);
applyProjectorGains(c, zaq, projectors);
}
void render(std::uint8_t* rgba, int w, int h, double t) {
double pw, ph;
{
std::lock_guard<std::mutex> lock(g_mutex);
pw = g_zaq.w;
ph = g_zaq.h;
}
const int tw = std::max(w, static_cast<int>(std::lround(h * pw / ph)));
const int th = std::max(h, static_cast<int>(std::lround(w * ph / pw)));
if (tw == w && th == h) { renderZat(rgba, w, h, t); return; }
thread_local std::vector<std::uint8_t> zat;
zat.resize(static_cast<std::size_t>(tw) * th * 4);
renderZat(zat.data(), tw, th, t);
const std::uint8_t* src = zat.data();
const double kx = static_cast<double>(tw) / w, ky = static_cast<double>(th) / h;
parallelRows(h, [&](int firstRow, int lastRow) {
for (int y = firstRow; y < lastRow; ++y) {
const int y0 = static_cast<int>(y * ky), y1 = std::max(y0 + 1, std::min(th, static_cast<int>((y + 1) * ky)));
for (int x = 0; x < w; ++x) {
const int x0 = static_cast<int>(x * kx), x1 = std::max(x0 + 1, std::min(tw, static_cast<int>((x + 1) * kx)));
unsigned sum[3] = {0, 0, 0};
for (int sy = y0; sy < y1; ++sy) {
const std::uint8_t* row = src + (static_cast<std::size_t>(sy) * tw + x0) * 4;
for (int sx = x0; sx < x1; ++sx, row += 4) { sum[0] += row[0]; sum[1] += row[1]; sum[2] += row[2]; }
}
const unsigned n = static_cast<unsigned>((y1 - y0) * (x1 - x0));
std::uint8_t* out = &rgba[(static_cast<std::size_t>(y) * w + x) * 4];
out[0] = static_cast<std::uint8_t>(sum[0] / n);
out[1] = static_cast<std::uint8_t>(sum[1] / n);
out[2] = static_cast<std::uint8_t>(sum[2] / n);
out[3] = 255;
}
}
});
}
std::string upper(std::string s) { for (auto& ch : s) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch))); return s; }
constexpr double kOverlapMin = 1.0, kOverlapMax = 12.0;
std::vector<Tracker> savedTrackers();
std::vector<std::string> zaeNames();
std::string statusJson() {
std::ostringstream o;
auto js = [](const std::string& v) {
std::string out;
for (char ch : v) { if (ch == '"' || ch == '\\') out += '\\'; out += ch; }
return out;
};
auto hex = [](Rgb c) { char b[8]; std::snprintf(b, sizeof(b), S(289), c.r, c.g, c.b); return std::string(b); };
o << S(290) << g_zaq.name << S(291) << g_zaq.title << S(292) << g_zaq.p1
<< S(293) << g_zaq.p2 << S(294) << js(g_zba.name1) << S(295) << js(g_zba.name2) << S(296) << js(g_zba.army1) << S(297) << js(g_zba.army2) << S(298) << g_zba.style << S(299) << g_zba.speed
<< S(300) << g_zba.bright << S(301) << g_zba.zbe60 << S(302) << g_zba.ground << S(303) << g_zba.groundLevel
<< S(304) << g_zba.wildlife
<< S(305) << g_zba.weather << S(306) << g_zba.weatherLevel
<< S(307) << g_zba.windDeg << S(308) << g_zba.windSpeed << S(309) << g_zba.flowDeg
<< S(310) << (g_mat ? g_mat->cells : 0) << S(311) << (g_mat ? g_mat->smoke.size() : 0) << S(312) << g_zba.showLabels
<< S(313) << hex(g_zba.c1) << S(314) << hex(g_zba.c2) << S(314) << hex(g_zba.hl) << S(314) << hex(g_zba.place) << S(315)
<< S(316) << g_zaq.w << S(317) << g_zaq.h
<< S(318) << js(g_zaq.pack) << S(319) << js(g_zaq.note) << S(241)
<< S(320) << g_zba.zbi << S(321) << g_zba.zbf << S(322) << (g_zba.over ? S(234) : zapAt(g_zaq, g_zba.zap).name) << S(323) << g_zba.showEdge
<< S(324) << [&] {
std::ostringstream t;
const auto names = zaeNames();
for (std::size_t i = 0; i < names.size(); ++i) t << (i ? S(325) : S(18)) << S(241) << js(names[i]) << S(241);
return t.str();
}() << S(326)
<< S(327) << [&] {
std::ostringstream t;
bool firstT = true;
for (const auto& tr : g_zaq.zas) {
if (tr.muted) continue;
t << (firstT ? S(18) : S(325)) << S(328) << tr.look << S(329) << tr.painted << S(330);
for (std::size_t i = 0; i < tr.poly.size(); ++i) t << (i ? S(325) : S(18)) << S(331) << tr.poly[i].x << S(325) << tr.poly[i].y << S(326);
t << S(332);
firstT = false;
}
return t.str();
}() << S(326)
<< S(333) << [&] {
std::ostringstream t;
for (std::size_t i = 0; i < g_zba.zanZbi.size(); ++i) t << (i ? S(325) : S(18)) << S(331) << g_zba.zanZbi[i][0] << S(325) << g_zba.zanZbi[i][1] << S(326);
return t.str();
}() << S(334) << [&] {
std::ostringstream t;
for (std::size_t i = 0; i < g_zba.history.size(); ++i) t << (i ? S(325) : S(18)) << S(241) << js(g_zba.history[i]) << S(241);
return t.str();
}() << S(326)
<< S(335) << g_zaq.system << S(336) << g_zba.over << S(337) << g_zba.setup << S(338) << zanCap(g_zaq)
<< S(339) << js(g_zba.layout) << S(241)
<< S(340) << g_projectors.two << S(341) << g_projectors.sideBySide
<< S(342) << g_projectors.first << S(343) << g_projectors.second << S(344) << g_projectors.overlap
<< S(345) << js(g_pjDown) << S(241)
<< S(346) << g_projectors.match << S(347) << g_projectors.gain[0][0] << S(325) << g_projectors.gain[0][1] << S(325) << g_projectors.gain[0][2] << S(325) << g_projectors.gain[0][3]
<< S(348) << g_projectors.gain[1][0] << S(325) << g_projectors.gain[1][1] << S(325) << g_projectors.gain[1][2] << S(325) << g_projectors.gain[1][3] << S(349)
<< S(350) << g_undo.size()
<< S(351) << [&] {
std::ostringstream t;
bool first = true;
for (const auto& tr : g_zba.trackers) {
const Bracket* b = bracketFor(tr);
t << (first ? S(18) : S(325)) << S(331) << tr.id << S(325) << tr.zbd << S(352) << js(tr.name) << S(329) << tr.wounds << S(325) << tr.max
<< S(352) << (b ? js(std::to_string(b->from) + S(184) + std::to_string(b->to)) : std::string()) << S(314)
<< (b ? js(b->note) : std::string()) << S(329) << tr.placed << S(325) << tr.at.x << S(325) << tr.at.y << S(325) << tr.perModel << S(352) << js(tr.rules) << S(315);
first = false;
}
return t.str();
}() << S(353) << [&] {
std::ostringstream t;
const auto shapes = savedTrackers();
for (std::size_t i = 0; i < shapes.size(); ++i) t << (i ? S(325) : S(18)) << S(328) << js(shapes[i].name) << S(329) << shapes[i].max << S(326);
return t.str();
}() << S(326)
<< S(354) << g_join.on << S(355) << phonesNow(g_join) << S(356)
<< S(357) << g_lineup.step << S(350) << g_lineup.undo.size() << S(358)
<< [] {
std::ostringstream m;
for (int p = 0; p < 2; ++p)
for (int k = 0; k < 4; ++k) m << (p || k ? S(325) : S(18)) << g_lineup.moved[p][k][0] << ',' << g_lineup.moved[p][k][1];
return m.str();
}() << S(359)
<< S(360)
;
for (int i = 0; i < zapCount(g_zaq); ++i) o << (i ? S(325) : S(18)) << '"' << zapAt(g_zaq, i).name << '"';
o << S(361);
for (int pl = 0; pl < 2; ++pl) {
o << (pl ? S(325) : S(18)) << S(362);
for (std::size_t i = 0; i < g_zba.sec[pl].active.size(); ++i) o << (i ? S(325) : S(18)) << '"' << js(g_zba.sec[pl].active[i]) << '"';
o << S(363);
for (std::size_t i = 0; i < g_zba.sec[pl].zbbd.size(); ++i)
o << (i ? S(325) : S(18)) << S(328) << js(g_zba.sec[pl].zbbd[i].first) << S(329) << g_zba.sec[pl].zbbd[i].second << ']';
o << S(359);
}
o << S(364);
{
const char* kinds[] = {S(180), S(182), S(185), S(190)};
for (int k = 0; k < 4; ++k) {
o << (k ? S(325) : S(18)) << '"' << kinds[k] << S(365);
const auto names = listZaqs(dirzam(kinds[k]));
for (std::size_t i = 0; i < names.size(); ++i) o << (i ? S(325) : S(18)) << '"' << js(names[i]) << '"';
o << ']';
}
}
o << S(366) << js((zaqDir() / S(25)).generic_string()) << S(241)
<< S(367) << g_zba.zao1 << ',' << g_zba.zao2 << S(368) << g_zba.clockOn << S(369) << g_zba.clockPaused
<< S(370) << clockText(clockSeconds(g_zba, 1)) << S(314) << clockText(clockSeconds(g_zba, 2)) << S(315)
<< S(371) << g_zaq.zav << S(372) << g_zba.measures.size() << S(373) << [&] {
std::ostringstream t;
for (std::size_t i = 0; i < g_zba.measures.size(); ++i) {
const Measure& m = g_zba.measures[i];
t << (i ? S(325) : S(18)) << S(328) << m.kind << S(329) << m.a.x << S(325) << m.a.y << S(325) << m.b.x << S(325) << m.b.y << S(325)
<< (m.radii.empty() ? 0.0 : m.radii.back()) << S(326);
}
return t.str();
}() << S(326) << S(374) << g_zba.zan1 << ',' << g_zba.zan2
<< S(375) << g_zba.highlight << S(376) << g_zba.calibrate << S(377) << g_zba.animate
<< S(378) << g_zba.showZads << S(379) << g_zba.showZac
<< S(380) << g_zba.showGuides << S(312) << g_zba.showLabels
<< S(381) << g_zba.showZas << S(382) << g_zba.showPlaces
<< S(383) << g_zba.showZabs << S(384) << g_zba.showStrip << S(385) << g_zba.showEdge << S(386);
for (std::size_t i = 0; i < g_zaq.zabs.size(); ++i) {
const auto& ob = g_zaq.zabs[i];
o << (i ? S(325) : S(18)) << '[' << ob.p.x << ',' << ob.p.y << ',' << ob.owner << S(352) << js(ob.label) << S(329) << (ob.range + ob.zbg) << S(330);
for (std::size_t j = 0; j < ob.poly.size(); ++j)
o << (j ? S(325) : S(18)) << '[' << ob.poly[j].x << ',' << ob.poly[j].y << ']';
o << S(387) << ob.muted << ']';
}
o << S(388);
for (std::size_t i = 0; i < g_zaq.lines.size(); ++i) {
const auto& l = g_zaq.lines[i];
o << (i ? S(325) : S(18)) << '[' << l.a.x << ',' << l.a.y << ',' << l.b.x << ',' << l.b.y << ',' << l.muted << ']';
}
o << S(389);
for (std::size_t i = 0; i < g_zaq.places.size(); ++i) {
const auto& pl = g_zaq.places[i];
o << (i ? S(325) : S(18)) << '[' << pl.p.x << ',' << pl.p.y << ',' << pl.owner << S(352) << js(pl.label) << S(329) << pl.muted << ']';
}
o << S(390);
bool firstElement = true;
visitElements(g_zaq, g_zba, [&](const char* kind, std::size_t index, const std::string& label, bool muted) {
o << (firstElement ? S(18) : S(325)) << S(328) << kind << S(329) << index << S(352) << js(label) << S(329) << muted << ']';
firstElement = false;
});
o << S(391) << g_zba.autoZbb << S(392) << js(g_zba.lastZbb) << S(393);
for (std::size_t i = 0; i < g_zaq.zbbs.size(); ++i) {
const auto& sc = g_zaq.zbbs[i];
o << (i ? S(325) : S(18)) << '[' << sc.zan << S(352) << sc.rule << S(314) << js(sc.text) << S(315);
}
o << S(394);
for (int pl = 0; pl < 2; ++pl) {
const auto& t = g_zba.tac[pl];
o << (pl ? S(325) : S(18)) << S(395) << t.card[0] << ',' << t.card[1] << S(396) << t.slot << S(397) << t.pick
<< S(398) << t.done.size() << '}';
}
o << S(399);
for (int i = 0; i < kZagCardCount; ++i) {
const auto& cd = kZagCards[i];
o << (i ? S(325) : S(18)) << S(400) << js(cd.name) << S(401);
for (int k = 0; k < 3; ++k)
o << (k ? S(325) : S(18)) << S(328) << js(cd.zags[k].name) << S(329) << cd.zags[k].zan << S(352) << cd.zags[k].type << S(314) << js(cd.zags[k].text) << S(315);
o << S(359);
}
o << S(402);
bool first = true;
std::vector<std::string> listed;
for (const auto& b : zaqCatalog()) {
o << (first ? S(18) : S(325)) << S(328) << b.slug << S(314) << b.title << S(314) << js(b.pack)
<< S(314) << (b.system == S(25) ? S(25) : b.pack.empty() ? S(403) : S(404)) << S(315);
listed.push_back(b.slug);
first = false;
}
std::error_code ec;
for (const auto& e : fs::directory_iterator(zaqDir(), ec)) {
const std::string stem = e.path().stem().string();
if (e.path().extension() != S(179) || std::find(listed.begin(), listed.end(), stem) != listed.end()) continue;
o << (first ? S(18) : S(325)) << S(328) << js(stem) << S(314) << js(stem) << S(405);
first = false;
}
o << S(359);
return o.str();
}
bool toggleWord(const std::string& word, bool current, bool& out) {
const std::string w = upper(word);
if (w == S(406)) out = true; else if (w == S(407)) out = false; else if (w == S(408) || w.empty()) out = !current;
else return false;
return true;
}
bool step(const std::string& word, int& value, int lo, int hi) {
if (word == S(409)) value = std::min(hi, value + 1);
else if (word == S(184)) value = std::max(lo, value - 1);
else if (!word.empty() && std::isdigit(static_cast<unsigned char>(word[0]))) value = std::clamp(std::atoi(word.c_str()), lo, hi);
else return false;
return true;
}
bool runDesk(const std::string& line, std::string& why) {
auto& run = deckboy::extras::deskCommand();
if (!run) { why = S(410); return false; }
std::string reply;
if (!run(line, reply)) { why = line + S(267) + reply; return false; }
return true;
}
bool selectOutput(int n, std::string& why) {
for (int tries = 0; tries < 4; ++tries) {
std::string ignored;
if (runDesk(S(411) + std::to_string(n), ignored)) return true;
if (!runDesk(S(412), why)) return false;
}
why = S(413) + std::to_string(n);
return false;
}
bool applyProjectors(const Projectors& p, double zatW, double zatH, std::string& why) {
if (!p.two) {
if (!selectOutput(p.first, why) || !runDesk(S(414), why) || !runDesk(S(415), why)) return false;
std::string ignored;
if (runDesk(S(411) + std::to_string(p.second), ignored)) {
runDesk(S(414), ignored);
runDesk(S(415), ignored);
runDesk(S(416), ignored);
}
return runDesk(S(411) + std::to_string(p.first), why);
}
if (!selectOutput(p.second, why) || !runDesk(S(417), why)) return false;
if (!selectOutput(p.first, why) || !runDesk(S(417), why)) return false;
const double across = p.sideBySide ? zatW : zatH;
char share[32];
std::snprintf(share, sizeof(share), S(418), 100.0 * p.overlap / std::max(1.0, across));
return runDesk(std::string(S(419)) + (p.sideBySide ? S(420) : S(421)) + std::to_string(p.second) + S(26) + share, why);
}
std::string projectorsText(const Projectors& p) {
if (!p.two) return S(422) + std::to_string(p.first);
char zbh[16];
std::snprintf(zbh, sizeof(zbh), S(423), p.overlap);
return std::string(S(424)) + (p.sideBySide ? S(425) : S(426)) + S(427) +
std::to_string(p.first) + S(428) + std::to_string(p.second) + S(429) + zbh + S(241);
}
bool projectorsCommand(const std::vector<std::string>& parts, std::string& reply) {
const std::string what = parts.size() > 2 ? upper(parts[2]) : S(430);
Projectors p;
double zatW = 60, zatH = 44;
{
std::lock_guard<std::mutex> lock(g_mutex);
p = g_projectors;
zatW = g_zaq.w;
zatH = g_zaq.h;
}
if (what == S(430)) { reply = projectorsText(p); return true; }
if (what == S(431)) p.two = false;
else if (what == S(432)) p.two = true;
else if (what == S(433) && parts.size() > 3 && (upper(parts[3]) == S(434) || upper(parts[3]) == S(435))) {
p.sideBySide = upper(parts[3]) == S(434);
} else if (what == S(436) && parts.size() > 4 && upper(parts[3]) != S(437)) {
const int a = std::atoi(parts[3].c_str()), b = std::atoi(parts[4].c_str());
if (a < 1 || b < 1 || a == b || a > 16 || b > 16) { reply = S(438); return false; }
p.first = a;
p.second = b;
} else if (what == S(436) && parts.size() > 4 && upper(parts[3]) == S(437)) {
const bool firstSide = upper(parts[4]) == S(439);
int count = 1;
std::string status;
if (auto& run = deckboy::extras::deskCommand(); run && run(S(440), status)) {
const auto slash = status.find('/');
if (slash != std::string::npos) count = std::max(1, std::atoi(status.c_str() + slash + 1));
}
const int limit = std::max(count, 2);
int& mine = firstSide ? p.first : p.second;
const int other = firstSide ? p.second : p.first;
for (int step = 0; step < limit; ++step) {
mine = mine % limit + 1;
if (mine != other) break;
}
} else if (what == S(441)) {
const std::string k = parts.size() > 3 ? upper(parts[3]) : S(408);
if (k == S(442)) { for (auto& g : p.gain) for (double& v : g) v = 1.0; }
else p.match = k == S(406) ? true : k == S(407) ? false : !p.match;
} else if (what == S(443) && parts.size() > 5) {
const std::string who = upper(parts[3]), ch = upper(parts[4]), v = parts[5];
const int pi = who == S(444) ? 0 : who == S(445) ? 1 : -1;
const int ci = ch == S(446) ? 0 : ch == S(233) ? 1 : ch == S(447) ? 2 : ch == S(445) ? 3 : -1;
if (pi < 0 || ci < 0) { reply = S(448); return false; }
double& g = p.gain[pi][ci];
const double want = v == S(409) ? g + 0.02 : v == S(184) ? g - 0.02 : std::atof(v.c_str());
if (want < 0.5 || want > 1.5) { reply = S(449); return false; }
g = want;
} else if (what == S(450) && parts.size() > 3) {
const std::string v = parts[3];
const double want = v == S(409) ? p.overlap + 1.0 : v == S(184) ? p.overlap - 1.0 : std::atof(v.c_str());
if (want < kOverlapMin || want > kOverlapMax) { reply = S(451); return false; }
p.overlap = want;
} else {
reply = S(452);
return false;
}
const Projectors before = p;
const bool deskSide = what != S(441) && what != S(443);
if (deskSide && (what == S(431) || p.two) && !applyProjectors(p, zatW, zatH, reply)) return false;
{
std::lock_guard<std::mutex> lock(g_mutex);
g_projectors = before;
}
saveProjectors(before);
reply = projectorsText(before);
return true;
}
bool lineUpCommand(const std::vector<std::string>& parts, std::string& reply) {
const std::string what = parts.size() > 2 ? upper(parts[2]) : S(430);
LineUp l;
Projectors pj;
{
std::lock_guard<std::mutex> lock(g_mutex);
l = g_lineup;
pj = g_projectors;
}
const int last = pj.two ? 4 : 2;
auto projectorOf = [&](int step) { return step == 3 ? pj.second : pj.first; };
std::string why;
auto enter = [&](int step) -> bool {
if (step == 2 || step == 3) {
if (!selectOutput(projectorOf(step), why) || !runDesk(S(453), why) ||
!runDesk(S(454), why) || !runDesk(S(455), why)) return false;
} else {
std::string ignored;
runDesk(S(456), ignored);
}
std::string ignored;
runDesk(S(411) + std::to_string(pj.first), ignored);
return true;
};
if (what == S(430)) {
} else if (what == S(457)) {
{
std::lock_guard<std::mutex> lock(g_mutex);
if (l.step == 0) l.calibrateBefore = g_zba.calibrate;
}
l.step = 1;
} else if (what == S(437) && parts.size() > 3) {
const int n = std::atoi(parts[3].c_str());
if (n < 1 || n > last) { reply = S(458) + std::to_string(last); return false; }
l.step = n;
} else if (what == S(459)) {
l.step = std::min(last, std::max(1, l.step + 1));
} else if (what == S(460)) {
l.step = std::max(1, l.step - 1);
} else if (what == S(461) && parts.size() > 5) {
if (l.step != 2 && l.step != 3) { reply = S(462); return false; }
static const char* kCorners[] = {S(463), S(464), S(465), S(466)};
int corner = -1;
for (int i = 0; i < 4; ++i) if (upper(parts[3]) == kCorners[i]) corner = i;
const double dx = std::atof(parts[4].c_str()), dy = std::atof(parts[5].c_str());
if (corner < 0 || std::abs(dx) > 25 || std::abs(dy) > 25) { reply = S(467); return false; }
char line[96];
std::snprintf(line, sizeof(line), S(468), kCorners[corner], dx, dy);
if (!selectOutput(projectorOf(l.step), why) || !runDesk(line, why)) { reply = why; return false; }
std::string ignored;
runDesk(S(411) + std::to_string(pj.first), ignored);
const int p = l.step == 3 ? 1 : 0;
l.moved[p][corner][0] += dx;
l.moved[p][corner][1] += dy;
l.undo.push_back({p, corner, dx, dy});
} else if (what == S(469)) {
if (l.undo.empty()) { reply = S(470); return false; }
const LineUp::Move m = l.undo.back();
static const char* kCorners[] = {S(463), S(464), S(465), S(466)};
char line[96];
std::snprintf(line, sizeof(line), S(468), kCorners[m.corner], -m.dx, -m.dy);
if (!selectOutput(m.projector ? pj.second : pj.first, why) || !runDesk(line, why)) { reply = why; return false; }
std::string ignored;
runDesk(S(411) + std::to_string(pj.first), ignored);
l.moved[m.projector][m.corner][0] -= m.dx;
l.moved[m.projector][m.corner][1] -= m.dy;
l.undo.pop_back();
} else if (what == S(471)) {
std::string ignored;
runDesk(S(456), ignored);
std::lock_guard<std::mutex> lock(g_mutex);
g_zba.calibrate = l.calibrateBefore;
g_lineup.step = 0;
reply = S(472);
return true;
} else {
reply = S(473);
return false;
}
if ((what == S(457) || what == S(437) || what == S(459) || what == S(460)) && !enter(l.step)) { reply = why; return false; }
{
std::lock_guard<std::mutex> lock(g_mutex);
g_lineup = l;
}
static const char* kSteps[] = {S(474), S(475), S(476), S(477), S(478)};
reply = S(479) + std::to_string(l.step) + S(480) + std::to_string(last) + S(267) + kSteps[std::clamp(l.step, 0, 4)];
return true;
}
bool zatCommandInner(const std::vector<std::string>& parts, std::string& reply);
std::vector<Tracker> savedTrackers() {
std::vector<Tracker> out;
std::ifstream in(zaqDir() / S(481));
std::string line;
while (std::getline(in, line)) {
const auto f = splitTabs(line);
if (f.size() < 2) continue;
Tracker t;
t.name = f[0];
t.max = t.wounds = std::clamp(std::atoi(f[1].c_str()), 1, 99);
for (std::size_t i = 2; i + 2 < f.size(); i += 3) {
Bracket b; b.from = std::atoi(f[i].c_str()); b.to = std::atoi(f[i + 1].c_str()); b.note = f[i + 2];
t.brackets.push_back(b);
}
out.push_back(t);
}
return out;
}
void writeSavedTrackers(const std::vector<Tracker>& list) {
std::error_code ec;
fs::create_directories(zaqDir(), ec);
std::ofstream out(zaqDir() / S(481), std::ios::trunc);
for (const auto& t : list) {
out << t.name << '\t' << t.max;
for (const auto& b : t.brackets) out << '\t' << b.from << '\t' << b.to << '\t' << b.note;
out << '\n';
}
}
bool mintJoin(std::string& why) {
auto& run = deckboy::extras::deskCommand();
std::string link;
if (!run) { why = S(410); return false; }
if (!run(S(482), link)) { why = link; return false; }
const qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(link.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
std::vector<bool> modules(static_cast<std::size_t>(qr.getSize()) * qr.getSize());
for (int y = 0; y < qr.getSize(); ++y)
for (int x = 0; x < qr.getSize(); ++x) modules[static_cast<std::size_t>(y) * qr.getSize() + x] = qr.getModule(x, y);
std::lock_guard<std::mutex> lock(g_mutex);
g_join.link = link;
g_join.modules = std::move(modules);
g_join.size = qr.getSize();
g_join.mintedAt = Clock::now();
return true;
}
void refreshJoin() {
bool on = false, old = false;
{
std::lock_guard<std::mutex> lock(g_mutex);
on = g_join.on;
old = Clock::now() - g_join.mintedAt > std::chrono::seconds(100);
if (on && Clock::now() - g_join.shownAt > std::chrono::minutes(10)) { g_join.on = false; on = false; }
}
if (!on) return;
std::string spent;
auto& run = deckboy::extras::deskCommand();
if (old || (run && run(S(483), spent) && spent == S(484))) {
std::string why;
mintJoin(why);
}
}
bool joinCommand(const std::vector<std::string>& parts, std::string& reply) {
const std::string what = parts.size() > 2 ? upper(parts[2]) : S(430);
bool on = false;
{
std::lock_guard<std::mutex> lock(g_mutex);
on = g_join.on;
}
bool want = on;
if (what == S(406)) want = true;
else if (what == S(407)) want = false;
else if (what == S(408)) want = !on;
else if (what != S(430)) { reply = S(485); return false; }
if (want && !on) {
if (!mintJoin(reply)) return false;
std::lock_guard<std::mutex> lock(g_mutex);
g_join.on = true;
g_join.shownAt = Clock::now();
} else if (!want && on) {
std::lock_guard<std::mutex> lock(g_mutex);
g_join.on = false;
}
std::lock_guard<std::mutex> lock(g_mutex);
reply = std::string(g_join.on ? S(486) : S(487)) + S(488) + std::to_string(phonesNow(g_join)) + S(489);
return true;
}
std::mutex g_logMutex;
bool g_replaying = false;
bool zbaLogOff() { return std::getenv(S(490)) != nullptr; }
fs::path zbaLogPath() { return zaqDir() / S(491); }
void zbaLogWrite(const std::vector<std::string>& parts, bool restart) {
if (g_replaying || zbaLogOff()) return;
std::lock_guard<std::mutex> lock(g_logMutex);
std::error_code ec;
fs::create_directories(zaqDir(), ec);
std::ofstream out(zbaLogPath(), restart ? std::ios::trunc : std::ios::app);
if (restart) return;
for (std::size_t i = 1; i < parts.size(); ++i) out << (i > 1 ? S(26) : S(18)) << parts[i];
out << S(200);
}
bool zbaLogged(const std::string& sub) {
return sub != S(430) && sub != S(492) && sub != S(493) && sub != S(494) && sub != S(495) && sub != S(496);
}
fs::path zaeDir() { return zaqDir() / S(497); }
std::string zaeName(const std::string& raw) {
std::string out;
for (char ch : raw) if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '-' || ch == '_') out += ch;
return out.substr(0, 24);
}
std::vector<std::string> zaeNames() {
std::vector<std::string> out;
std::error_code ec;
for (const auto& e : fs::directory_iterator(zaeDir(), ec))
if (e.path().extension() == S(179)) out.push_back(e.path().stem().string());
std::sort(out.begin(), out.end());
return out;
}
std::vector<std::string> zaeCommands() {
std::lock_guard<std::mutex> lock(g_mutex);
std::vector<std::string> c;
const Zaq& p = g_zaq;
const Zba& g = g_zba;
if (p.name.rfind(S(188), 0) == 0) {
std::string rest = p.name.substr(8), parts[3];
for (int i = 0; i < 3; ++i) { const auto bar = rest.find('|'); parts[i] = rest.substr(0, bar); rest = bar == std::string::npos ? S(18) : rest.substr(bar + 1); }
c.push_back(S(498) + parts[0] + S(26) + parts[1] + (parts[2].empty() || parts[2] == S(184) ? S(18) : S(26) + parts[2]));
} else {
c.push_back(S(499) + p.name);
}
if (!iszam(p) && p.pack.empty()) c.push_back(std::string(S(500)) + (g.zbe60 ? S(501) : S(502)));
if (!g.layout.empty()) c.push_back(S(503) + g.layout);
c.push_back(S(504) + (g.ground == S(19) ? std::string(S(407)) : upper(g.ground)));
c.push_back(S(505) + (g.weather == S(19) ? std::string(S(407)) : upper(g.weather)));
c.push_back(S(506) + std::to_string(static_cast<int>(g.windDeg)));
for (int k = 0; k < static_cast<int>(std::lround((g.windSpeed - 1.0) / 0.25)); ++k) c.push_back(S(507));
for (int k = 0; k < static_cast<int>(std::lround((1.0 - g.windSpeed) / 0.25)); ++k) c.push_back(S(508));
c.push_back(S(509) + std::to_string(static_cast<int>(g.flowDeg)));
c.push_back(g.wildlife ? S(510) : S(511));
if (!g.name1.empty()) c.push_back(S(512) + g.name1);
if (!g.name2.empty()) c.push_back(S(513) + g.name2);
auto hex = [](Rgb col) { char b[8]; std::snprintf(b, sizeof(b), S(289), col.r, col.g, col.b); return std::string(b); };
c.push_back(S(514) + hex(g.c1));
c.push_back(S(515) + hex(g.c2));
c.push_back(S(516) + hex(g.hl));
c.push_back(S(517) + hex(g.place));
for (const auto& t : p.zas) {
if (!t.painted) continue;
c.push_back(S(518) + t.look);
for (std::size_t i = 0; i < t.poly.size(); i += 9) {
std::string pts;
for (std::size_t j = i; j < std::min(t.poly.size(), i + 9); ++j) {
char b[32];
std::snprintf(b, sizeof(b), S(519), j > i ? S(520) : S(18), t.poly[j].x, t.poly[j].y);
pts += b;
}
c.push_back(S(521) + pts);
}
c.push_back(S(522));
}
if (!g.army1.empty()) c.push_back(S(523) + g.army1);
if (!g.army2.empty()) c.push_back(S(524) + g.army2);
for (const auto& t : g.trackers) {
const std::string pl = t.zbd == 2 ? S(525) : S(526);
if (t.perModel > 0) c.push_back(S(527) + pl + S(26) + std::to_string(t.max / t.perModel) + S(26) + std::to_string(t.perModel) + S(26) + t.name);
else c.push_back(S(528) + pl + S(26) + std::to_string(t.max) + S(26) + t.name);
if (!t.rules.empty()) c.push_back(S(529) + t.rules);
}
return c;
}
bool zatCommand(const std::vector<std::string>& parts, std::string& reply);
bool zaeCommand(const std::vector<std::string>& parts, std::string& reply) {
const std::string k = parts.size() > 2 ? upper(parts[2]) : S(18);
const std::string name = parts.size() > 3 ? zaeName(parts[3]) : S(18);
if (k == S(530) && !name.empty()) {
std::error_code ec;
fs::create_directories(zaeDir(), ec);
std::ofstream out(zaeDir() / (name + S(179)), std::ios::trunc);
for (const auto& line : zaeCommands()) out << line << S(200);
reply = S(531) + name;
return static_cast<bool>(out);
}
if (k == S(532) && !name.empty()) {
std::ifstream in(zaeDir() / (name + S(179)));
if (!in) { reply = S(533) + name; return false; }
std::string r;
for (const char* first : {S(442), S(534), S(535), S(536)}) {
std::istringstream w(first);
std::vector<std::string> cmd {S(537)};
for (std::string x; w >> x;) cmd.push_back(x);
zatCommand(cmd, r);
}
std::string line, lastTracker;
int ok = 0, failed = 0;
while (std::getline(in, line)) {
if (!line.empty() && line.back() == '\r') line.pop_back();
if (line.empty()) continue;
std::istringstream w(line);
std::vector<std::string> cmd {S(537)};
for (std::string x; w >> x;) cmd.push_back(x == S(538) ? lastTracker : x);
if (zatCommand(cmd, r)) ++ok; else ++failed;
const auto at = r.find(S(539));
if (cmd.size() > 2 && upper(cmd[1]) == S(540) && at != std::string::npos) lastTracker = std::to_string(std::atoi(r.c_str() + at + 8));
}
reply = S(541) + name + (failed ? S(542) + std::to_string(failed) + S(543) : S(18));
return true;
}
if (k == S(544) && !name.empty()) {
std::error_code ec;
const bool gone = fs::remove(zaeDir() / (name + S(179)), ec);
reply = gone ? S(545) + name : S(546) + name;
return gone;
}
reply = S(547);
return false;
}
bool zatCommandRun(const std::vector<std::string>& parts, std::string& reply);
bool zatCommand(const std::vector<std::string>& parts, std::string& reply) {
const std::string sub = parts.size() > 1 ? upper(parts[1]) : S(430);
if (sub == S(548)) return zaeCommand(parts, reply);
if (!zatCommandRun(parts, reply)) return false;
if (zbaLogged(sub) && sub != S(442) && sub != S(549) && sub != S(550) && sub != S(551) && sub != S(446) && sub != S(552)) {
std::lock_guard<std::mutex> lock(g_mutex);
auto& h = g_zba.history;
h.push_back(S(233) + std::to_string(g_zba.zbi) + S(26) + (g_zba.over ? std::string(S(234)) : std::string(zapAt(g_zaq, g_zba.zap).name)) +
S(267) + upper(reply).substr(0, 70));
if (h.size() > 400) h.erase(h.begin());
if (g_zba.zanZbi.size() < static_cast<std::size_t>(g_zba.zbi)) g_zba.zanZbi.resize(static_cast<std::size_t>(g_zba.zbi), {0, 0});
g_zba.zanZbi[static_cast<std::size_t>(g_zba.zbi - 1)] = {g_zba.zan1, g_zba.zan2};
}
if (sub == S(442)) zbaLogWrite(parts, true);
else if (zbaLogged(sub)) zbaLogWrite(parts, false);
return true;
}
void zbaLogReplay() {
if (zbaLogOff()) return;
std::ifstream in(zbaLogPath());
if (!in) return;
g_replaying = true;
std::string line;
int n = 0;
while (std::getline(in, line)) {
if (!line.empty() && line.back() == '\r') line.pop_back();
if (line.empty()) continue;
std::istringstream words(line);
std::vector<std::string> parts {S(537)};
for (std::string w; words >> w;) parts.push_back(w);
std::string reply;
zatCommandRun(parts, reply);
++n;
}
g_replaying = false;
}
void refreshProjectorHealth() {
static Clock::time_point last {};
if (Clock::now() - last < std::chrono::seconds(2)) return;
last = Clock::now();
Projectors p;
{ std::lock_guard<std::mutex> lock(g_mutex); p = g_projectors; }
std::string down;
std::string health;
if (p.two) {
if (auto& run = deckboy::extras::deskCommand(); run && run(S(553), health)) {
std::istringstream in(health);
for (std::string tok; in >> tok;) {
const auto eq = tok.find('=');
if (eq == std::string::npos) continue;
const int n = std::atoi(tok.c_str());
const std::string state = tok.substr(eq + 1);
if ((n == p.first || n == p.second) && (state == S(407) || state == S(554) || state == S(555)))
down += (down.empty() ? S(18) : S(488)) + std::to_string(n) + S(26) + state;
}
}
}
std::lock_guard<std::mutex> lock(g_mutex);
g_pjDown = down;
}
bool zatCommandRun(const std::vector<std::string>& parts, std::string& reply) {
if (parts.size() > 1 && upper(parts[1]) == S(494)) return projectorsCommand(parts, reply);
if (parts.size() > 1 && upper(parts[1]) == S(495)) return lineUpCommand(parts, reply);
const std::string sub = parts.size() > 1 ? upper(parts[1]) : S(430);
if (sub == S(469)) {
std::lock_guard<std::mutex> lock(g_mutex);
if (g_undo.empty()) { reply = S(470); return false; }
Snapshot back = std::move(g_undo.back());
g_undo.pop_back();
const Zba now = g_zba;
g_zaq = std::move(back.zaq);
g_zba = std::move(back.zba);
g_zba.clock1 = now.clock1; g_zba.clock2 = now.clock2; g_zba.clockSince = now.clockSince;
g_zba.clockOn = now.clockOn; g_zba.clockPaused = now.clockPaused;
reply = S(556) + back.what;
return true;
}
if (sub == S(492)) return joinCommand(parts, reply);
if (sub == S(430)) {
refreshProjectorHealth();
if (parts.size() > 2) {
const std::string id = parts[2].substr(0, 24);
std::lock_guard<std::mutex> lock(g_mutex);
g_join.phones[id] = Clock::now();
}
refreshJoin();
return zatCommandInner(parts, reply);
}
Snapshot before;
{
std::lock_guard<std::mutex> lock(g_mutex);
before.zaq = g_zaq;
before.zba = g_zba;
}
for (std::size_t i = 1; i < parts.size(); ++i) before.what += (i > 1 ? S(26) : S(18)) + parts[i];
if (!zatCommandInner(parts, reply)) return false;
std::lock_guard<std::mutex> lock(g_mutex);
g_undo.push_back(std::move(before));
if (g_undo.size() > 30) g_undo.erase(g_undo.begin());
return true;
}
bool zatCommandInner(const std::vector<std::string>& parts, std::string& reply) {
std::lock_guard<std::mutex> lock(g_mutex);
const std::string sub = parts.size() > 1 ? upper(parts[1]) : S(430);
const std::string a = parts.size() > 2 ? parts[2] : S(18);
const std::string b = parts.size() > 3 ? parts[3] : S(18);
if (sub == S(430)) { reply = statusJson(); return true; }
if (sub == S(540)) {
const std::string act = upper(a);
auto find = [&](const std::string& idText) -> Tracker* {
const int id = std::atoi(idText.c_str());
for (auto& t : g_zba.trackers) if (t.id == id) return &t;
return nullptr;
};
auto rest = [&](std::size_t from) { std::string out; for (std::size_t i = from; i < parts.size(); ++i) out += (i > from ? S(26) : S(18)) + parts[i]; return out; };
if ((act == S(557) && parts.size() > 5) || (act == S(558) && parts.size() > 6)) {
Tracker t;
t.id = g_zba.nextTracker++;
t.zbd = upper(parts[3]) == S(525) ? 2 : 1;
if (act == S(558)) {
const int models = std::clamp(std::atoi(parts[4].c_str()), 1, 60);
t.perModel = std::clamp(std::atoi(parts[5].c_str()), 1, 60);
t.max = t.wounds = std::min(999, models * t.perModel);
if (models == 1) t.perModel = 0;
t.name = upper(rest(6)).substr(0, 24);
} else {
t.max = t.wounds = std::clamp(std::atoi(parts[4].c_str()), 1, 99);
t.name = upper(rest(5)).substr(0, 24);
}
for (const auto& saved : savedTrackers()) if (saved.name == t.name && saved.max == t.max) t.brackets = saved.brackets;
g_zba.trackers.push_back(t);
reply = S(539) + std::to_string(t.id) + S(267) + t.name + S(26) + std::to_string(t.max) +
(t.brackets.empty() ? std::string() : S(488) + std::to_string(t.brackets.size()) + S(559));
return true;
}
if (act == S(560) && parts.size() > 3) {
const int pl = upper(parts[3]) == S(525) ? 2 : 1;
g_zba.trackers.erase(std::remove_if(g_zba.trackers.begin(), g_zba.trackers.end(), [&](const Tracker& x) { return x.zbd == pl; }),
g_zba.trackers.end());
reply = S(561);
return true;
}
if (act == S(562) && parts.size() > 4) {
const auto shapes = savedTrackers();
const int n = std::atoi(parts[3].c_str()) - 1;
if (n < 0 || n >= static_cast<int>(shapes.size())) { reply = S(563) + parts[3]; return false; }
Tracker t = shapes[static_cast<std::size_t>(n)];
t.id = g_zba.nextTracker++;
t.zbd = upper(parts[4]) == S(525) ? 2 : 1;
t.wounds = t.max;
g_zba.trackers.push_back(t);
reply = S(539) + std::to_string(t.id) + S(267) + t.name + S(26) + std::to_string(t.max);
return true;
}
if (act == S(564) && parts.size() > 3) {
auto shapes = savedTrackers();
const int n = std::atoi(parts[3].c_str()) - 1;
if (n < 0 || n >= static_cast<int>(shapes.size())) { reply = S(565) + parts[3]; return false; }
shapes.erase(shapes.begin() + n);
writeSavedTrackers(shapes);
reply = S(566);
return true;
}
Tracker* t = parts.size() > 3 ? find(parts[3]) : nullptr;
if (!t) { reply = S(567); return false; }
if (act == S(568) || act == S(569)) {
const int n = parts.size() > 4 ? std::max(1, std::atoi(parts[4].c_str())) : 1;
const Bracket* before = bracketFor(*t);
const int was = t->wounds;
t->wounds = std::clamp(t->wounds + (act == S(568) ? -n : n), 0, t->max);
if (t->perModel > 0 && act == S(568) && parts.size() > 4 && upper(parts.back()) == S(570)) {
t->wounds = std::max(0, ((t->wounds + t->perModel - 1) / t->perModel - 1) * t->perModel);
}
if (bracketFor(*t) != before) t->bracketAt = Clock::now();
if (t->wounds == 0 && was > 0) t->downAt = Clock::now();
const Bracket* b = bracketFor(*t);
reply = t->name + S(26) + std::to_string(t->wounds) + S(247) + std::to_string(t->max) + (b ? S(29) + b->note : std::string());
return true;
}
if (act == S(571)) {
t->brackets.clear();
std::istringstream in(rest(4));
std::string one;
while (std::getline(in, one, '|')) {
int from = 0, to = 0, used = 0;
if (std::sscanf(one.c_str(), S(572), &from, &to, &used) >= 2) {
Bracket b; b.from = from; b.to = to; b.note = one.substr(static_cast<std::size_t>(used));
while (!b.note.empty() && b.note.back() == ' ') b.note.pop_back();
t->brackets.push_back(b);
}
}
reply = std::to_string(t->brackets.size()) + S(559);
return true;
}
if (act == S(40) && parts.size() > 5) {
t->placed = true;
t->at = {std::clamp(std::atof(parts[4].c_str()), 0.0, g_zaq.w), std::clamp(std::atof(parts[5].c_str()), 0.0, g_zaq.h)};
reply = S(573);
return true;
}
if (act == S(574)) { t->placed = false; reply = S(575); return true; }
if (act == S(576) && parts.size() > 4) {
const std::string& path = parts[4];
if (path.size() > 160 || path.find(S(577)) != std::string::npos ||
!std::all_of(path.begin(), path.end(), [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '-' || ch == '/'; })) {
reply = S(578);
return false;
}
t->rules = path;
reply = S(579);
return true;
}
if (act == S(580)) {
const int id = t->id;
g_zba.trackers.erase(std::remove_if(g_zba.trackers.begin(), g_zba.trackers.end(), [&](const Tracker& x) { return x.id == id; }),
g_zba.trackers.end());
reply = S(581);
return true;
}
if (act == S(530)) {
auto shapes = savedTrackers();
shapes.erase(std::remove_if(shapes.begin(), shapes.end(), [&](const Tracker& x) { return x.name == t->name; }), shapes.end());
shapes.push_back(*t);
writeSavedTrackers(shapes);
reply = S(582);
return true;
}
reply = S(583) + act;
return false;
}
if (sub == S(584)) {
const std::string pl = upper(a);
if (pl != S(526) && pl != S(525)) { reply = S(585); return false; }
std::string name;
for (std::size_t i = 3; i < parts.size(); ++i) name += (i > 3 ? S(26) : S(18)) + parts[i];
(pl == S(526) ? g_zba.army1 : g_zba.army2) = name.substr(0, 40);
reply = name.empty() ? S(586) : name;
return true;
}
if (sub == S(587)) {
const std::string pl = upper(a);
if (pl != S(526) && pl != S(525)) { reply = S(588); return false; }
std::string name;
for (std::size_t i = 3; i < parts.size(); ++i) name += (i > 3 ? S(26) : S(18)) + parts[i];
name = upper(name).substr(0, 16);
(pl == S(526) ? g_zba.name1 : g_zba.name2) = name;
reply = pl + S(589) + zbdName(g_zaq, g_zba, pl == S(526) ? 1 : 2);
return true;
}
if (sub == S(590)) {
if (a.empty()) { reply = S(591) + zaqDir().string() + S(592); return false; }
Zaq zaq;
if (!loadAndFit(a, zaq, reply)) return false;
adoptSystemColours(zaq, g_zba);
g_zaq = std::move(zaq);
g_zba.highlight = 0;
g_zba.measures.clear();
g_zba.awarded.clear(); g_zba.lastZbb.clear();
reply = S(593) + g_zaq.name;
return true;
}
if (sub == S(594)) {
if (!g_zaq.pack.empty()) { reply = S(595); return false; }
if (iszam(g_zaq)) { reply = S(596); return false; }
const std::string k = upper(a);
if (k == S(501) || k == S(597)) g_zba.zbe60 = true;
else if (k == S(502) || k == S(598)) g_zba.zbe60 = false;
else { reply = S(599); return false; }
Zaq zaq;
if (!loadAndFit(g_zaq.name, zaq, reply)) return false;
retainZaqState(zaq, g_zaq);
g_zaq = std::move(zaq);
reply = S(600) + std::to_string(static_cast<int>(g_zaq.w)) + S(601) + std::to_string(static_cast<int>(g_zaq.h));
return true;
}
if (sub == S(602)) {
Zaq zaq;
if (!loadAndFit(g_zaq.name, zaq, reply)) return false;
retainZaqState(zaq, g_zaq);
g_zaq = std::move(zaq);
reply = S(603) + g_zaq.name;
return true;
}
if (sub == S(604)) {
if (!g_zaq.pack.empty() && upper(a) != S(605) && !(a == S(606) && b == S(607))) {
reply = S(608); return false;
}
const std::string k = upper(a);
if (k == S(605)) { g_zaq.w = 30; g_zaq.h = 22; }
else if (k == S(609)) { g_zaq.w = 60; g_zaq.h = 44; }
else if (std::atof(a.c_str()) >= 6 && std::atof(b.c_str()) >= 6) { g_zaq.w = std::atof(a.c_str()); g_zaq.h = std::atof(b.c_str()); }
else { reply = S(610); return false; }
reply = S(611) + std::to_string(g_zaq.w) + S(601) + std::to_string(g_zaq.h);
return true;
}
if (sub == S(612)) {
const int n = std::atoi(a.c_str());
if (n < 1 || n > static_cast<int>(g_zaq.zabs.size())) { reply = S(613) + a; return false; }
if (g_zaq.zabs[n - 1].muted) { reply = S(614); return false; }
int& owner = g_zaq.zabs[n - 1].owner;
const std::string k = upper(b);
if (k == S(526)) owner = 1; else if (k == S(525)) owner = 2; else if (k == S(615)) owner = 0;
else if (k == S(273) && iszam(g_zaq)) owner = 3;
else if (k == S(459) || k.empty()) owner = (owner + 1) % (iszam(g_zaq) ? 4 : 3);
else { reply = iszam(g_zaq) ? S(616) : S(617); return false; }
g_zaq.zabs[n - 1].changed = Clock::now();
reply = S(618) + a + (owner == 3 ? S(619) : owner ? S(620) + std::to_string(owner) : S(621));
return true;
}
if (sub == S(622)) {
const int n = upper(a) == S(407) ? 0 : std::atoi(a.c_str());
if (n < 0 || n > static_cast<int>(g_zaq.zabs.size()) || (n && g_zaq.zabs[n - 1].muted)) {
reply = S(623); return false;
}
g_zba.highlight = (n == g_zba.highlight) ? 0 : n;
reply = g_zba.highlight ? S(624) + std::to_string(g_zba.highlight) : S(625);
return true;
}
if (sub == S(626)) {
const std::string kind = upper(a);
const bool all = kind == S(627);
const int index = std::atoi(b.c_str());
const std::string action = all ? b : parts.size() > 4 ? parts[4] : S(408);
bool checked = false;
if (!toggleWord(action, false, checked)) { reply = S(628); return false; }
bool found = false;
visitElements(g_zaq, g_zba, [&](const char* type, std::size_t n, const std::string&, bool& muted) {
if (all || (kind == type && index > 0 && n == static_cast<std::size_t>(index))) {
toggleWord(action, muted, muted); found = true;
}
});
if (!found && !all) { reply = S(629) + kind + S(26) + b; return false; }
if (g_zba.highlight > 0 && g_zba.highlight <= static_cast<int>(g_zaq.zabs.size()) &&
g_zaq.zabs[g_zba.highlight - 1].muted) g_zba.highlight = 0;
reply = all ? S(630) : kind + S(26) + b + S(631);
return true;
}
if (sub == S(632)) { if (!step(a, g_zba.zbi, 1, 99)) { reply = S(633); return false; } reply = S(634) + std::to_string(g_zba.zbi); return true; }
if (sub == S(635)) {
if (g_zaq.zbbs.empty()) { reply = S(636); return false; }
if (upper(a) == S(637)) {
if (!toggleWord(b, g_zba.autoZbb, g_zba.autoZbb)) { reply = S(638); return false; }
reply = g_zba.autoZbb ? S(639) : S(640);
return true;
}
const int n = std::atoi(a.c_str());
if (n < 1 || n > static_cast<int>(g_zaq.zbbs.size()) || (upper(b) != S(526) && upper(b) != S(525))) {
reply = S(641); return false;
}
const int pl = upper(b) == S(525) ? 2 : 1;
(pl == 2 ? g_zba.zan2 : g_zba.zan1) += g_zaq.zbbs[n - 1].zan;
capZan(g_zaq, g_zba);
g_zba.lastZbb = zbdName(g_zaq, g_zba, pl == 2 ? 2 : 1) + S(254) + std::to_string(g_zaq.zbbs[n - 1].zan) + S(255);
g_zba.zbbdAt = Clock::now();
reply = g_zba.lastZbb;
return true;
}
if (sub == S(642)) {
if (!g_zaq.pack.empty()) { reply = S(643); return false; }
if (iszam(g_zaq)) { reply = S(644); return false; }
const std::string what = upper(a), who = upper(b);
if (who != S(526) && who != S(525)) { reply = S(645); return false; }
auto& t = g_zba.tac[who == S(525) ? 1 : 0];
const std::string c3 = parts.size() > 4 ? upper(parts[4]) : S(18);
const std::string c4 = parts.size() > 5 ? upper(parts[5]) : S(18);
if (what == S(646)) {
const int slot = std::atoi(c3.c_str()) - 1;
if (slot < 0 || slot > 1) { reply = S(647); return false; }
int& card = t.card[slot];
if (c4 == S(459) || c4.empty()) card = card + 1 >= kZagCardCount ? -1 : card + 1;
else card = std::clamp(std::atoi(c4.c_str()) - 1, -1, kZagCardCount - 1);
if (t.slot == slot) t.pick = -1;
reply = card >= 0 ? std::string(kZagCards[card].name) : std::string(S(648));
return true;
}
if (what == S(649)) {
if (c3 == S(615)) { t.slot = t.pick = -1; reply = S(650); return true; }
const int slot = std::atoi(c3.c_str()) - 1, k = std::atoi(c4.c_str()) - 1;
if (slot < 0 || slot > 1 || k < 0 || k > 2 || t.card[slot] < 0) { reply = S(651); return false; }
t.slot = slot; t.pick = k;
reply = kZagCards[t.card[slot]].zags[k].name;
return true;
}
if (what == S(471)) {
if (t.slot < 0 || t.pick < 0 || t.card[t.slot] < 0) { reply = S(652); return false; }
const auto& tc = kZagCards[t.card[t.slot]].zags[t.pick];
(who == S(525) ? g_zba.zan2 : g_zba.zan1) += tc.zan;
t.done.push_back(tc.name);
g_zba.lastZbb = zbdName(g_zaq, g_zba, who == S(525) ? 2 : 1) + S(653) + tc.name + S(654) + std::to_string(tc.zan) + S(255);
g_zba.zbbdAt = Clock::now();
t.slot = t.pick = -1;
reply = g_zba.lastZbb;
return true;
}
reply = S(645);
return false;
}
if (sub == S(655)) {
int& v = upper(a) == S(525) ? g_zba.zao2 : g_zba.zao1;
if ((upper(a) != S(526) && upper(a) != S(525)) || !step(b, v, 0, 99)) { reply = S(656); return false; }
reply = S(657) + std::to_string(g_zba.zao1) + S(29) + std::to_string(g_zba.zao2);
return true;
}
if (sub == S(658)) {
const std::string k = upper(a);
if (k == S(406) || ((k == S(408) || k.empty()) && !g_zba.clockOn)) { g_zba.clockOn = true; g_zba.clockPaused = false; g_zba.clockSince = Clock::now(); }
else if (k == S(407) || k == S(408) || k.empty()) { bankClock(g_zba); g_zba.clockOn = false; }
else if (k == S(659)) { bankClock(g_zba); g_zba.clockPaused = !g_zba.clockPaused; g_zba.clockSince = Clock::now(); }
else if (k == S(442)) { g_zba.clock1 = g_zba.clock2 = 0; g_zba.clockSince = Clock::now(); }
else { reply = S(660); return false; }
reply = std::string(g_zba.clockOn ? S(661) : S(662)) + (g_zba.clockOn && g_zba.clockPaused ? S(663) : S(18));
return true;
}
if (sub == S(40)) {
const int n = std::atoi(a.c_str());
if (n < 1 || n > static_cast<int>(g_zaq.places.size())) { reply = S(664) + a; return false; }
if (g_zaq.places[n - 1].muted) { reply = S(665); return false; }
int& owner = g_zaq.places[n - 1].owner;
const std::string k = upper(b);
if (k == S(526)) owner = 1; else if (k == S(525)) owner = 2; else if (k == S(615)) owner = 0;
else if (k == S(459) || k.empty()) owner = (owner + 1) % 3;
else { reply = S(666); return false; }
reply = S(667) + a + (owner ? S(620) + std::to_string(owner) : S(621));
return true;
}
if (sub == S(668) || sub == S(669)) {
auto num2 = [&](std::size_t i) { return i < parts.size() ? std::atof(parts[i].c_str()) : 0.0; };
Measure m;
m.a = {num2(2), num2(3)};
if (sub == S(668)) {
if (parts.size() < 6) { reply = S(670); return false; }
m.kind = S(276); m.b = {num2(4), num2(5)};
m.zbd = g_zba.zbf;
} else {
if (parts.size() < 4) { reply = S(671); return false; }
m.kind = S(672); m.radii = {iszam(g_zaq) ? 1.0 : 3.0};
}
g_zba.measures.push_back(m);
if (g_zba.measures.size() > 8) g_zba.measures.erase(g_zba.measures.begin());
reply = m.kind + S(673);
return true;
}
if (sub == S(674) || sub == S(675) || sub == S(461) || sub == S(42)) {
auto num = [&](std::size_t i) { return i < parts.size() ? std::atof(parts[i].c_str()) : 0.0; };
if (sub == S(42)) {
if (upper(a) == S(461) && parts.size() > 5) {
const int n = std::atoi(parts[3].c_str());
if (n < 1 || n > static_cast<int>(g_zba.measures.size())) { reply = S(676) + parts[3]; return false; }
Measure& m = g_zba.measures[static_cast<std::size_t>(n - 1)];
const Pt to {std::clamp(num(4), 0.0, g_zaq.w), std::clamp(num(5), 0.0, g_zaq.h)};
if (m.kind == S(279) || m.kind == S(276)) { m.b.x += to.x - m.a.x; m.b.y += to.y - m.a.y; }
m.a = to;
reply = S(677);
return true;
}
if (upper(a) != S(560)) { reply = S(678); return false; }
g_zba.measures.clear(); reply = S(679); return true;
}
Measure m;
m.kind = sub == S(674) ? S(672) : sub == S(675) ? S(279) : S(281);
m.a = {num(2), num(3)};
if (parts.size() < 4) { reply = sub + S(680); return false; }
if (sub == S(675)) {
if (parts.size() < 6) { reply = S(681); return false; }
m.b = {num(4), num(5)};
} else if (sub == S(461)) {
const double mv = parts.size() > 4 ? num(4) : 5;
const double run = parts.size() > 5 ? num(5) : 6;
m.radii = {mv, mv + run};
m.zbd = g_zba.zbf;
} else {
if (parts.size() > 4) {
std::istringstream in(parts[4]);
std::string tok;
while (std::getline(in, tok, ',')) if (std::atof(tok.c_str()) > 0) m.radii.push_back(std::atof(tok.c_str()));
}
if (m.radii.empty()) m.radii = {3, 6, 9, 12};
}
g_zba.measures.push_back(m);
if (g_zba.measures.size() > 8) g_zba.measures.erase(g_zba.measures.begin());
reply = m.kind + S(673);
return true;
}
if (sub == S(682)) {
const std::string who = upper(a);
if (who != S(526) && who != S(525)) { reply = S(683); return false; }
auto& sc = g_zba.sec[who == S(525) ? 1 : 0];
const std::string what = upper(b);
const std::string arg = parts.size() > 4 ? parts[4] : S(18);
if (what == S(557)) {
std::string name;
for (std::size_t i = 4; i < parts.size(); ++i) name += (name.empty() ? S(18) : S(26)) + upper(parts[i]);
if (name.empty()) { reply = S(684) + who + S(685); return false; }
if (sc.active.size() >= 4) { reply = S(686); return false; }
sc.active.push_back(name);
reply = who + S(687) + name;
return true;
}
if (what == S(635) || what == S(688)) {
const int n = std::atoi(arg.c_str());
if (n < 1 || n > static_cast<int>(sc.active.size())) { reply = S(689) + arg; return false; }
const std::string name = sc.active[static_cast<std::size_t>(n - 1)];
sc.active.erase(sc.active.begin() + (n - 1));
if (what == S(688)) { reply = who + S(690) + name; return true; }
const int zan = std::clamp(parts.size() > 5 ? std::atoi(parts[5].c_str()) : 0, 0, 100);
int& total = who == S(525) ? g_zba.zan2 : g_zba.zan1;
const int before = total;
total = std::min(zanCap(g_zaq), total + zan);
sc.zbbd.push_back({name, total - before});
g_zba.lastZbb = zbdName(g_zaq, g_zba, who == S(525) ? 2 : 1) + S(254) + name + S(654) + std::to_string(total - before);
g_zba.zbbdAt = Clock::now();
reply = g_zba.lastZbb;
return true;
}
if (what == S(560)) { sc.active.clear(); reply = who + S(691); return true; }
reply = S(683);
return false;
}
if (sub == S(692)) {
if (!toggleWord(a, g_zba.setup, g_zba.setup)) { reply = S(693); return false; }
reply = g_zba.setup ? S(694) : S(695);
return true;
}
if (sub == S(696)) {
if (parts.size() < 4) { reply = S(697); return false; }
Measure m; m.kind = S(274); m.a = {std::atof(a.c_str()), std::atof(b.c_str())}; m.radii = {9}; m.at = Clock::now();
g_zba.measures.push_back(m);
if (g_zba.measures.size() > 8) g_zba.measures.erase(g_zba.measures.begin());
reply = S(698);
return true;
}
if (sub == S(699)) {
if (parts.size() < 4) {
reply = S(700) + (zaqDir() / S(25)).string() + S(592);
return false;
}
const std::string name = S(188) + a + S(268) + b + S(268) + (parts.size() > 4 ? parts[4] : S(184));
Zaq zaq;
if (!loadAndFit(name, zaq, reply)) return false;
adoptSystemColours(zaq, g_zba);
g_zaq = std::move(zaq);
g_zba.highlight = 0;
g_zba.measures.clear();
g_zba.awarded.clear(); g_zba.lastZbb.clear();
reply = S(701) + g_zaq.title;
return true;
}
if (sub == S(702)) {
if (a.empty()) { reply = S(703) + dirzam(S(190)).string() + S(592); return false; }
if (!iszam(g_zaq)) { reply = S(704); return false; }
const std::string next = upper(a) == S(407) ? S(18) : a;
Zaq zaq;
const std::string keep = g_zba.layout;
g_zba.layout = next;
if (!loadAndFit(g_zaq.name, zaq, reply)) { g_zba.layout = keep; return false; }
if (!next.empty() && zaq.zas.empty()) { g_zba.layout = keep; reply = S(705) + next; return false; }
retainZaqState(zaq, g_zaq);
g_zaq = std::move(zaq);
reply = next.empty() ? S(706) : S(707) + next;
return true;
}
if (sub == S(708)) {
const std::string k = upper(a);
const int count = zapCount(g_zaq);
if (k == S(459) || k.empty()) {
if (g_zba.over) { reply = S(709); return false; }
if (g_zba.zap + 1 >= count) advanceZbf(g_zaq, g_zba);
else ++g_zba.zap;
} else if (k == S(460) || k == S(710)) {
if (g_zba.over) { g_zba.over = false; if (!g_zaq.zbbAtCommand) unscoreZbf(g_zba, g_zba.zbi, g_zba.zbf); }
else if (g_zba.zap > 0) --g_zba.zap;
else {
if (g_zaq.zbbAtCommand) unscoreZbf(g_zba, g_zba.zbi, g_zba.zbf);
if (g_zba.zbf == 2) { g_zba.zbf = 1; g_zba.zap = count - 1; if (!g_zaq.zbbAtCommand) unscoreZbf(g_zba, g_zba.zbi, 1); }
else if (g_zba.zbi > 1) { --g_zba.zbi; g_zba.zbf = 2; g_zba.zap = count - 1; if (!g_zaq.zbbAtCommand) unscoreZbf(g_zba, g_zba.zbi, 2); }
}
} else if (!k.empty() && std::isdigit(static_cast<unsigned char>(k[0]))) {
g_zba.zap = std::clamp(std::atoi(k.c_str()) - 1, 0, count - 1);
} else {
int found = -1;
for (int i = 0; i < count; ++i) if (std::string(zapAt(g_zaq, i).name).rfind(k, 0) == 0) found = i;
if (found < 0) {
reply = iszam(g_zaq) ? S(711)
: S(712);
return false;
}
g_zba.zap = found;
}
reply = g_zba.over ? std::string(S(234)) : std::string(zapAt(g_zaq, g_zba.zap).name);
return true;
}
if (sub == S(713)) {
const std::string k = upper(a);
if (k == S(526) || k == S(525)) { bankClock(g_zba); g_zba.zbf = k == S(525) ? 2 : 1; g_zba.zap = 0; }
else if (k == S(459) || k.empty()) {
if (g_zba.over) { reply = S(709); return false; }
advanceZbf(g_zaq, g_zba);
}
else { reply = S(714); return false; }
reply = g_zba.over ? std::string(S(715)) : S(634) + std::to_string(g_zba.zbi) + S(620) + std::to_string(g_zba.zbf);
return true;
}
if (sub == S(235)) {
int& v = upper(a) == S(525) ? g_zba.zan2 : g_zba.zan1;
if ((upper(a) != S(526) && upper(a) != S(525)) || !step(b, v, 0, zanCap(g_zaq))) { reply = S(716); return false; }
reply = S(717) + std::to_string(g_zba.zan1) + S(29) + std::to_string(g_zba.zan2);
return true;
}
if (sub == S(549)) {
const std::string k = upper(a);
bool* layer = k == S(718) ? &g_zba.showZads : k == S(34) ? &g_zba.showZac
: k == S(36) ? &g_zba.showZas : k == S(719) ? &g_zba.showPlaces
: k == S(720) ? &g_zba.showZabs : k == S(721) ? &g_zba.showStrip
: k == S(722) || k == S(723) ? &g_zba.showGuides
: k == S(724) ? &g_zba.showLabels : k == S(244) ? &g_zba.showEdge : nullptr;
if (k == S(627) || k == S(615)) {
const bool on = k == S(627);
g_zba.showGuides = g_zba.showZads = g_zba.showZac = g_zba.showZas = on;
g_zba.showPlaces = g_zba.showZabs = g_zba.showStrip = on;
reply = on ? S(725) : S(726);
return true;
}
if (!layer || !toggleWord(b, *layer, *layer)) { reply = S(727); return false; }
reply = k + (*layer ? S(728) : S(729));
return true;
}
if (sub == S(496)) { if (!toggleWord(a, g_zba.calibrate, g_zba.calibrate)) { reply = S(730); return false; } reply = g_zba.calibrate ? S(731) : S(732); return true; }
if (sub == S(733)) { if (!toggleWord(a, g_zba.animate, g_zba.animate)) { reply = S(734); return false; } reply = g_zba.animate ? S(735) : S(736); return true; }
if (sub == S(737)) {
const int frames = std::clamp(a.empty() ? 30 : std::atoi(a.c_str()), 1, 600);
g_mutex.unlock();
std::vector<std::uint8_t> buf(1920u * 1080u * 4u);
const auto start = Clock::now();
for (int i = 0; i < frames; ++i) render(buf.data(), 1920, 1080, i / 60.0);
const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count() / frames;
g_mutex.lock();
char text[64];
std::snprintf(text, sizeof(text), S(738), ms, frames);
reply = text;
return true;
}
if (sub == S(739)) {
const std::string k = upper(a);
static const char* kinds[] = {S(615), S(740), S(741), S(742), S(743), S(744), S(745), S(746), S(493),
S(747), S(748), S(749), S(750), S(751), S(752), S(753),
S(754), S(755), S(756), S(757)};
if (k == S(409) || k == S(184)) {
g_zba.groundLevel = std::clamp(g_zba.groundLevel + (k == S(409) ? 0.15 : -0.15), 0.1, 1.5);
reply = S(758) + std::to_string(static_cast<int>(std::lround(g_zba.groundLevel * 100))) + S(759);
return true;
}
if (k == S(407)) { g_zba.ground = S(19); reply = S(760); return true; }
for (const char* kind : kinds) {
if (k == kind) {
std::string lower(kind);
for (auto& ch : lower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
g_zba.ground = lower;
reply = S(761) + lower;
if (lower == S(208)) {
loadMatOnce();
if (!g_mat || !g_mat->cells) reply += S(762);
}
return true;
}
}
reply = S(763);
return false;
}
if (sub == S(36)) {
const std::string k = upper(a);
if (k == S(764) && parts.size() > 3) {
static const std::map<std::string, std::pair<std::string, double>> kinds = {
{S(741), {S(192), 0}}, {S(765), {S(196), 0}}, {S(743), {S(193), 0}},
{S(766), {S(194), 2.0}}, {S(767), {S(229), 2.5}}};
const auto it = kinds.find(upper(parts[3]));
if (it == kinds.end()) { reply = S(768); return false; }
g_paint = Paint {it->second.first, it->second.second, {}};
reply = S(769) + it->second.first;
return true;
}
if (k == S(770) && parts.size() > 3) {
g_paint = Paint {parts[3], 0, {}};
reply = S(771) + parts[3];
return true;
}
if (k == S(772) && parts.size() > 3) {
std::istringstream in(parts[3]);
std::string pair;
while (std::getline(in, pair, ';')) {
const auto comma = pair.find(',');
if (comma == std::string::npos) continue;
g_paint.pts.push_back({std::clamp(std::atof(pair.substr(0, comma).c_str()), 0.0, g_zaq.w),
std::clamp(std::atof(pair.substr(comma + 1).c_str()), 0.0, g_zaq.h)});
}
if (g_paint.pts.size() > 400) g_paint.pts.resize(400);
reply = std::to_string(g_paint.pts.size()) + S(773);
return true;
}
if (k == S(471)) {
if (g_paint.look.empty() || g_paint.pts.size() < 2) { reply = S(774); return false; }
Zas t;
t.look = g_paint.look;
t.painted = true;
const auto& p = g_paint.pts;
if (g_paint.width > 0) {
std::vector<Pt> left, right;
for (std::size_t i = 0; i < p.size(); ++i) {
const Pt& a2 = p[i == 0 ? 0 : i - 1];
const Pt& b2 = p[i + 1 < p.size() ? i + 1 : i];
double dx = b2.x - a2.x, dy = b2.y - a2.y;
const double len = std::max(1e-6, std::hypot(dx, dy));
dx /= len; dy /= len;
const double h = g_paint.width / 2 * (0.85 + 0.3 * hash2(static_cast<int>(i), 5));
left.push_back({p[i].x - dy * h, p[i].y + dx * h});
right.push_back({p[i].x + dy * h, p[i].y - dx * h});
}
t.poly = left;
t.poly.insert(t.poly.end(), right.rbegin(), right.rend());
} else {
if (p.size() < 3) { reply = S(775); return false; }
t.poly = p;
}
g_zaq.zas.push_back(t);
g_paint = Paint {};
reply = t.look + S(776);
return true;
}
if (k == S(469) || k == S(560)) {
auto& tr = g_zaq.zas;
if (k == S(560)) tr.erase(std::remove_if(tr.begin(), tr.end(), [](const Zas& x) { return x.painted; }), tr.end());
else for (auto it = tr.rbegin(); it != tr.rend(); ++it) if (it->painted) { tr.erase(std::next(it).base()); break; }
reply = k == S(560) ? S(777) : S(778);
return true;
}
reply = S(779);
return false;
}
if (sub == S(780)) {
g_zba.remindAt = Clock::now();
reply = std::string(S(781)) + zapReminder(zapAt(g_zaq, g_zba.zap).name);
return true;
}
if (sub == S(782)) {
const std::string k = upper(a);
g_zba.wildlife = k == S(406) ? true : k == S(407) ? false : !g_zba.wildlife;
reply = g_zba.wildlife ? S(783) : S(784);
return true;
}
if (sub == S(785)) {
const std::string k = upper(a);
if (k == S(409) || k == S(184)) {
g_zba.weatherLevel = std::clamp(g_zba.weatherLevel + (k == S(409) ? 0.15 : -0.15), 0.1, 1.5);
reply = S(786) + std::to_string(static_cast<int>(std::lround(g_zba.weatherLevel * 100))) + S(759);
return true;
}
static const char* kinds[] = {S(615), S(787), S(744), S(788), S(789), S(748)};
if (k == S(407)) { g_zba.weather = S(19); reply = S(790); return true; }
for (const char* kind : kinds)
if (k == kind) {
std::string lower(kind);
for (auto& ch : lower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
g_zba.weather = lower;
reply = S(786) + lower;
return true;
}
reply = S(791);
return false;
}
if (sub == S(792) || sub == S(793)) {
const std::string k = upper(a);
double& deg = sub == S(792) ? g_zba.windDeg : g_zba.flowDeg;
if (k == S(713)) deg = std::fmod(deg + 45.0, 360.0);
else if (sub == S(792) && (k == S(409) || k == S(184))) g_zba.windSpeed = std::clamp(g_zba.windSpeed + (k == S(409) ? 0.25 : -0.25), 0.0, 3.0);
else if (!k.empty() && (std::isdigit(static_cast<unsigned char>(k[0])) || k[0] == '-')) deg = std::fmod(std::fmod(std::atof(k.c_str()), 360.0) + 360.0, 360.0);
else { reply = sub + S(794) + (sub == S(792) ? std::string(S(795)) : std::string()); return false; }
reply = sub == S(792) ? S(796) + std::to_string(static_cast<int>(g_zba.windDeg)) + S(797) + std::to_string(g_zba.windSpeed).substr(0, 4)
: S(798) + std::to_string(static_cast<int>(g_zba.flowDeg)) + S(799);
return true;
}
if (sub == S(493)) {
const std::string act = upper(a);
if (g_matCells.size() != static_cast<std::size_t>(kMatStride) * kMatRows) g_matCells.assign(static_cast<std::size_t>(kMatStride) * kMatRows, 0);
if (act == S(560)) {
std::fill(g_matCells.begin(), g_matCells.end(), std::uint8_t {0});
g_matSmoke.clear();
reply = S(800);
return true;
}
if (act == S(557) && parts.size() > 3) {
if (!matAddTokens(g_matCells, parts[3])) { reply = S(801); return false; }
reply = S(802);
return true;
}
if (act == S(803) && parts.size() > 4) {
if (g_matSmoke.size() >= 16) { reply = S(804); return false; }
g_matSmoke.push_back({std::clamp(std::atof(parts[3].c_str()), 0.0, 80.0), std::clamp(std::atof(parts[4].c_str()), 0.0, 60.0)});
reply = S(199) + std::to_string(g_matSmoke.size());
return true;
}
if (act == S(471)) {
g_mat = buildMat(g_matCells, g_matSmoke);
saveMat(g_matCells, g_matSmoke);
reply = S(805) + std::to_string(g_mat->cells) + S(806) + std::to_string(g_matSmoke.size()) + S(807);
return true;
}
reply = S(808);
return false;
}
if (sub == S(550)) {
const std::string k = upper(a);
const int st = k == S(809) ? 0 : k == S(810) ? 1 : k == S(811) ? 2 : k == S(459) ? (g_zba.style + 1) % 3 : -1;
if (st < 0) { reply = S(812); return false; }
g_zba.style = st;
reply = st == 0 ? S(813) : st == 1 ? S(814) : S(815);
return true;
}
if (sub == S(551) || sub == S(446)) {
double& v = sub == S(551) ? g_zba.speed : g_zba.bright;
const double lo = sub == S(551) ? 0.0 : 0.1, hi = sub == S(551) ? 3.0 : 1.0;
if (a == S(409)) v = std::min(hi, v + (sub == S(551) ? 0.25 : 0.1));
else if (a == S(184)) v = std::max(lo, v - (sub == S(551) ? 0.25 : 0.1));
else if (!a.empty() && (std::isdigit(static_cast<unsigned char>(a[0])) || a[0] == '.')) v = std::clamp(std::atof(a.c_str()) / 100.0, lo, hi);
else { reply = sub + S(816); return false; }
reply = (sub == S(551) ? S(817) : S(818)) + std::to_string(static_cast<int>(std::lround(v * 100))) + S(759);
return true;
}
if (sub == S(552) || sub == S(819)) {
const std::string k = upper(a);
Rgb* target = k == S(526) ? &g_zba.c1 : k == S(525) ? &g_zba.c2 : k == S(622) ? &g_zba.hl : k == S(40) ? &g_zba.place : nullptr;
unsigned int r = 0, g = 0, bl = 0;
if (!target || b.size() != 7 || b[0] != '#' || std::sscanf(b.c_str() + 1, S(820), &r, &g, &bl) != 3) {
reply = S(821); return false;
}
*target = {static_cast<int>(r), static_cast<int>(g), static_cast<int>(bl)};
reply = S(822) + k + S(26) + b;
return true;
}
if (sub == S(442)) {
const Zba fresh;
g_zba.zbi = fresh.zbi; g_zba.zbf = fresh.zbf; g_zba.zan1 = g_zba.zan2 = 0; g_zba.highlight = 0;
g_zba.zap = 0;
g_zba.zao1 = g_zba.zao2 = 0;
g_zba.clock1 = g_zba.clock2 = 0; g_zba.clockSince = Clock::now();
g_zba.measures.clear();
g_zba.awarded.clear(); g_zba.lastZbb.clear();
for (auto& t : g_zba.tac) { t.slot = t.pick = -1; t.done.clear(); }
for (auto& sc : g_zba.sec) { sc.active.clear(); sc.zbbd.clear(); }
g_zba.over = false;
for (auto& pl : g_zaq.places) pl.owner = 0;
for (auto& o : g_zaq.zabs) o.owner = 0;
visitElements(g_zaq, g_zba, [](const char*, std::size_t, const std::string&, bool& muted) { muted = false; });
g_zba.history.clear(); g_zba.zanZbi.clear();
reply = S(823);
return true;
}
reply = S(824);
return false;
}
void ensureBooted();
std::vector<deckboy::extras::DeskControl> deskControls() {
ensureBooted();
std::lock_guard<std::mutex> lock(g_mutex);
std::vector<deckboy::extras::DeskControl> out;
auto add = [&](const std::string& section, int row, const std::string& label, const std::string& cmd, bool lit = false) {
out.push_back({section, row, label, cmd, lit});
};
const Zaq& pl = g_zaq;
const Zba& g = g_zba;
const std::string a = pl.p1.substr(0, 3), d = pl.p2.substr(0, 3);
std::string sec = S(825) + pl.title;
add(sec, 0, S(826), S(827));
add(sec, 0, S(237) + std::to_string(g.zbi), S(18));
add(sec, 0, S(828), S(829));
add(sec, 1, (g.zbf == 2 ? pl.p2 : pl.p1) + S(830), S(18));
add(sec, 1, S(831), S(832), true);
add(sec, 4, S(833), S(834));
add(sec, 4, S(835), S(836));
add(sec, 4, g.over ? std::string(S(234)) : std::string(zapAt(pl, g.zap).name), S(18));
add(sec, 4, S(837), S(838), true);
add(sec, 2, a + S(839), S(840));
add(sec, 2, a + S(26) + std::to_string(g.zan1), S(18));
add(sec, 2, a + S(654), S(841));
add(sec, 3, d + S(839), S(842));
add(sec, 3, d + S(26) + std::to_string(g.zan2), S(18));
add(sec, 3, d + S(654), S(843));
sec = S(844);
for (std::size_t i = 0; i < pl.zabs.size(); ++i) {
const auto& o = pl.zabs[i];
const std::string n = std::to_string(i + 1);
const std::string who = o.owner == 1 ? pl.p1 : o.owner == 2 ? pl.p2 : S(184);
add(sec, static_cast<int>(i), o.label + S(845) + (o.kind.empty() ? std::string() : o.kind + S(845)) + who,
o.muted ? S(18) : S(846) + n + S(847), !o.muted && o.owner != 0);
add(sec, static_cast<int>(i), o.muted ? S(848) : g.highlight == static_cast<int>(i) + 1 ? S(849) : S(850), o.muted ? S(18) : S(851) + n,
g.highlight == static_cast<int>(i) + 1);
}
sec = S(852);
int elementRow = 0;
visitElements(pl, g, [&](const char* kind, std::size_t index, const std::string& label, bool muted) {
add(sec, elementRow++, (muted ? S(853) : S(854)) + label,
S(855) + std::string(kind) + S(26) + std::to_string(index) + S(856), muted);
});
add(sec, elementRow, S(857), S(858));
sec = S(859);
add(sec, 0, a + S(860), S(861));
add(sec, 0, a + S(26) + std::to_string(g.zao1), S(18));
add(sec, 0, a + S(862), S(863));
add(sec, 1, d + S(860), S(864));
add(sec, 1, d + S(26) + std::to_string(g.zao2), S(18));
add(sec, 1, d + S(862), S(865));
add(sec, 2, g.clockOn ? S(866) : S(867), S(868), g.clockOn);
add(sec, 2, g.clockPaused ? S(869) : S(659), S(870), g.clockOn && !g.clockPaused);
add(sec, 2, S(871), S(872));
if (g.clockOn) add(sec, 3, a + S(26) + clockText(clockSeconds(g, 1)) + S(232) + d + S(26) + clockText(clockSeconds(g, 2)), S(18));
if (!pl.places.empty()) {
sec = S(873);
for (std::size_t i = 0; i < pl.places.size(); ++i) {
const auto& p = pl.places[i];
const std::string who = p.owner == 1 ? pl.p1 : p.owner == 2 ? pl.p2 : S(184);
add(sec, static_cast<int>(i), std::to_string(i + 1) + S(845) + p.label + S(845) + who,
p.muted ? S(18) : S(874) + std::to_string(i + 1) + S(847), !p.muted && p.owner != 0);
}
}
if (!g.measures.empty()) {
sec = S(875);
add(sec, 0, std::to_string(g.measures.size()) + S(876), S(18));
add(sec, 0, S(560), S(877));
}
sec = S(878);
if (pl.zbbs.empty()) add(sec, 0, S(879), S(18));
else add(sec, 0, g.autoZbb ? S(880) : S(881), S(882), g.autoZbb);
for (std::size_t i = 0; i < pl.zbbs.size(); ++i) {
const auto& sc = pl.zbbs[i];
if (sc.rule != S(883)) continue;
add(sec, 1 + static_cast<int>(i), sc.text, S(18));
add(sec, 1 + static_cast<int>(i), a + S(654) + std::to_string(sc.zan), S(884) + std::to_string(i + 1) + S(885));
add(sec, 1 + static_cast<int>(i), d + S(654) + std::to_string(sc.zan), S(884) + std::to_string(i + 1) + S(886));
}
for (int who = 0; pl.pack.empty() && !iszam(pl) && who < 2; ++who) {
const auto& t = g.tac[who];
const std::string P = who ? S(525) : S(526), name = who ? pl.p2 : pl.p1;
sec = S(887) + name + S(542) + std::to_string(t.done.size()) + S(888);
for (int slot = 0; slot < 2; ++slot) {
const int cd = t.card[slot];
add(sec, slot * 2, S(889) + std::to_string(slot + 1) + S(267) + (cd >= 0 ? kZagCards[cd].name : S(615)),
S(890) + P + S(26) + std::to_string(slot + 1) + S(847));
if (cd >= 0)
for (int k = 0; k < 3; ++k)
add(sec, slot * 2 + 1, kZagCards[cd].zags[k].name, S(891) + P + S(26) + std::to_string(slot + 1) + S(26) + std::to_string(k + 1),
t.slot == slot && t.pick == k);
}
if (t.slot >= 0 && t.pick >= 0 && t.card[t.slot] >= 0) {
const auto& tc = kZagCards[t.card[t.slot]].zags[t.pick];
add(sec, 5, std::string(tc.type) + S(654) + std::to_string(tc.zan), S(18));
add(sec, 5, S(892), S(893) + P, true);
add(sec, 5, S(560), S(891) + P + S(894));
}
}
for (int who = 0; iszam(pl) && who < 2; ++who) {
const auto& sc = g.sec[who];
const std::string P = who ? S(525) : S(526), name = who ? pl.p2 : pl.p1;
sec = S(895) + name + S(896);
if (sc.active.empty()) add(sec, 0, S(897), S(18));
for (std::size_t i = 0; i < sc.active.size(); ++i) {
const std::string n = std::to_string(i + 1);
add(sec, static_cast<int>(i), sc.active[i], S(18));
for (int zan : {2, 3, 5})
add(sec, static_cast<int>(i), S(409) + std::to_string(zan), S(898) + P + S(899) + n + S(26) + std::to_string(zan));
add(sec, static_cast<int>(i), S(688), S(898) + P + S(900) + n);
}
}
sec = S(901);
add(sec, 0, S(718), S(902), g.showZads);
add(sec, 0, S(36), S(903), g.showZas);
add(sec, 0, S(719), S(904), g.showPlaces);
add(sec, 1, S(720), S(905), g.showZabs);
add(sec, 1, S(906), S(907), g.showStrip);
add(sec, 1, S(724), S(908), g.showLabels);
add(sec, 2, S(733), S(909), g.animate);
add(sec, 3, S(910), S(911), g.showEdge);
add(sec, 3, S(912), S(913), g.showGuides);
add(sec, 3, S(34), S(914), g.showZac);
add(sec, 2, S(496), S(915), g.calibrate);
add(sec, 2, S(916), S(917));
sec = S(739);
const char* grounds[] = {S(19), S(204), S(205), S(206), S(207), S(209), S(210), S(194), S(208),
S(214), S(221), S(222), S(215), S(224), S(216), S(217), S(223), S(218), S(219), S(220)};
for (int i = 0; i < 20; ++i) {
std::string label = i == 0 ? S(918) : upper(grounds[i]);
add(sec, i / 4, label, std::string(S(919)) + (i == 0 ? S(407) : upper(grounds[i])), g.ground == grounds[i]);
}
add(sec, 5, S(920), S(921));
add(sec, 5, S(922), S(923));
sec = S(785);
{
const char* weathers[] = {S(19), S(228), S(209), S(227), S(226), S(221)};
for (int i = 0; i < 6; ++i)
add(sec, i / 3, i == 0 ? std::string(S(560)) : upper(weathers[i]), std::string(S(924)) + (i == 0 ? S(407) : upper(weathers[i])), g.weather == weathers[i]);
add(sec, 2, S(925), S(926));
add(sec, 2, S(927), S(928));
}
sec = S(494);
{
const Projectors& pj = g_projectors;
char zbh[16];
std::snprintf(zbh, sizeof(zbh), S(283), pj.overlap);
add(sec, 0, S(431), S(929), !pj.two);
add(sec, 0, S(432), S(930), pj.two);
add(sec, 1, S(931), S(932), pj.sideBySide);
add(sec, 1, S(933), S(934), !pj.sideBySide);
add(sec, 2, std::string(pj.sideBySide ? S(935) : S(936)) + S(937) + std::to_string(pj.first), S(938));
add(sec, 2, std::string(pj.sideBySide ? S(939) : S(435)) + S(937) + std::to_string(pj.second), S(940));
add(sec, 3, S(941), S(942));
add(sec, 3, std::string(S(943)) + zbh, S(18));
add(sec, 3, S(944), S(945));
const LineUp& lu = g_lineup;
if (lu.step == 0) {
add(sec, 4, S(946), S(947));
} else {
static const char* kSteps[] = {S(18), S(948), S(949), S(950), S(951)};
add(sec, 4, std::string(S(952)) + kSteps[std::clamp(lu.step, 0, 4)], S(18));
add(sec, 5, S(953), S(954));
add(sec, 5, S(955), S(956));
add(sec, 5, S(471), S(957), true);
}
}
sec = S(958);
{
const int n = phonesNow(g_join);
add(sec, 0, g_join.on ? S(959) : S(960), S(961), g_join.on);
add(sec, 0, n == 1 ? std::string(S(962)) : std::to_string(n) + S(963), S(18));
}
sec = S(964);
add(sec, 0, S(809), S(965), g.style == 0);
add(sec, 0, S(810), S(966), g.style == 1);
add(sec, 0, S(811), S(967), g.style == 2);
add(sec, 1, S(968), S(969));
add(sec, 1, S(970) + std::to_string(static_cast<int>(std::lround(g.speed * 100))) + S(759), S(18));
add(sec, 1, S(971), S(972));
add(sec, 2, S(973), S(974));
add(sec, 2, S(975) + std::to_string(static_cast<int>(std::lround(g.bright * 100))) + S(759), S(18));
add(sec, 2, S(976), S(977));
add(sec, 3, S(978), S(979), g.speed == 0.0);
add(sec, 3, S(980), S(981), g.speed == 1.0);
sec = S(982);
add(sec, 0, S(983), pl.pack.empty() ? S(984) : S(18), pl.pack.empty() && g.zbe60);
add(sec, 0, S(985), pl.pack.empty() ? S(986) : S(18), pl.pack.empty() && !g.zbe60);
int row = 1;
for (const auto& b : zaqCatalog()) if (b.pack.empty() && b.system != S(25))
add(sec, row++, b.title, std::string(S(987)) + b.slug, pl.name == b.slug);
sec = S(988);
row = 0;
for (const auto& b : zaqCatalog()) if (b.system == S(25))
add(sec, row++, b.title, std::string(S(987)) + b.slug, pl.name == b.slug);
for (const auto& b : zaqCatalog()) if (!b.pack.empty()) {
const std::string group = S(989) + b.pack;
if (sec != group) { sec = group; row = 0; }
add(sec, row++, b.title, std::string(S(987)) + b.slug, pl.name == b.slug);
}
return out;
}
std::string phonePage() {
return
S(990)
;
}
bool zatCommand(const std::vector<std::string>& parts, std::string& reply);
void ensureBooted() {
static const bool booted = [] {
std::string why;
Zaq zaq;
if (loadZaq(kBuiltinZaqs[0].slug, zaq, why)) {
fitZbe(zaq, true);
std::lock_guard<std::mutex> lock(g_mutex);
g_zaq = std::move(zaq);
}
loadProjectors();
zbaLogReplay();
if (const char* script = std::getenv(S(991))) {
std::istringstream in(script);
std::string one;
while (std::getline(in, one, ';')) {
std::istringstream words(one);
std::vector<std::string> parts {S(537)};
std::string w;
while (words >> w) parts.push_back(w);
std::string reply;
zatCommand(parts, reply);
}
}
return true;
}();
(void)booted;
}
const Registration kGenerator(Generator {"plinth", "",
[](std::uint8_t* rgba, int w, int h, double t) {
if (!textOpen()) { std::fill(rgba, rgba + static_cast<std::size_t>(w) * h * 4, std::uint8_t {0});
for (std::size_t i = 3; i < static_cast<std::size_t>(w) * h * 4; i += 4) rgba[i] = 255; return; }
ensureBooted();
render(rgba, w, h, t);
}, "plinth", [] { return textOpen() ? deskControls() : std::vector<deckboy::extras::DeskControl> {}; }, true});
const Registration kScoreboard(Generator {"plinth-board", "",
[](std::uint8_t* rgba, int w, int h, double t) {
if (!textOpen()) { std::fill(rgba, rgba + static_cast<std::size_t>(w) * h * 4, std::uint8_t {0});
for (std::size_t i = 3; i < static_cast<std::size_t>(w) * h * 4; i += 4) rgba[i] = 255; return; }
ensureBooted();
renderScoreboard(rgba, w, h, t);
}, "", {}, true});
const Registration kCommand(Command {"PLINTH", true, [](const std::vector<std::string>& parts, std::string& reply) {
if (!textOpen()) { reply = "closed"; return false; }
ensureBooted();
return zatCommand(parts, reply);
}});
const Registration kPage(WebPage {"plinth", "text/html; charset=utf-8", [] {
return textOpen() ? phonePage() : std::string();
}});
const Registration kScript(WebPage {"plinth.js", "application/javascript; charset=utf-8", [] {
return textOpen() ? std::string(
S(992)
) : std::string();
}});
const Registration kSeal(deckboy::extras::Seal {"b", [](const std::array<std::uint8_t, 32>& key) {
if (openText(key) != 1) return;
{
std::lock_guard<std::mutex> lock(g_pictureMutex);
std::copy(key.begin(), key.end(), g_pictureKey.begin());
g_pictureKeySet = true;
}
{
std::lock_guard<std::mutex> lock(g_mutex);
g_zaq = Zaq {};
g_zba = Zba {};
g_projectors = Projectors {};
g_lineup = LineUp {};
g_undo.clear();
g_join = Join {};
}
std::map<std::string, std::vector<std::pair<std::string, std::string>>> lines;
std::istringstream in(langText());
std::string line;
while (std::getline(in, line)) {
const auto a = line.find('\t');
const auto b = a == std::string::npos ? a : line.find('\t', a + 1);
if (b == std::string::npos) continue;
lines[line.substr(0, a)].emplace_back(line.substr(a + 1, b - a - 1), line.substr(b + 1));
}
for (const auto& [code, list] : lines) deckboy::core::i18n::addLines(code, list);
deckboy::extras::renameGenerator("plinth", S(993));
deckboy::extras::renameGenerator("plinth-board", S(994));
}});
}
