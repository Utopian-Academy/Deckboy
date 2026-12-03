// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// Generated. Do not edit.
#include "plinth_data.inc"
#include "core/private_extras.hpp"
#include "core/i18n.hpp"
#include "extras/upstream/qrcodegen/qrcodegen.hpp"
#include "core/fs.hpp"
#include "core/paths.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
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
struct Measure { std::string kind; Pt a, b; std::vector<double> radii; int zbd = 0; bool muted = false; };
struct Zas { std::string look = S(9); std::vector<Pt> poly; bool muted = false; std::string label; };
struct Zaq {
std::string name = S(10), title = S(11);
std::string p1 = S(12), p2 = S(13);
std::string zav;
std::string pack, note;
std::string system = S(14);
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
bool clockOn = false, clockPaused = true;
double clock1 = 0, clock2 = 0;
std::chrono::steady_clock::time_point clockSince {};
std::vector<Measure> measures;
bool autoZbb = true;
std::map<std::pair<int, int>, int> awarded;
std::string lastZbb;
Clock::time_point zbbdAt {};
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
std::string ground = S(9);
double groundLevel = 0.6;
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
};
Projectors g_projectors;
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
bool iszam(const Zaq& p) { return p.system == S(15); }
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
visit(kind, i + 1, std::string(label) + S(16) + std::to_string(i + 1), list[i].muted);
};
for (std::size_t i = 0; i < zaq.zabs.size(); ++i) {
auto& ob = zaq.zabs[i];
visit(S(17), i + 1, S(18) + ob.label + (ob.kind.empty() ? S(19) : S(20) + ob.kind), ob.muted);
}
each(S(21), S(22), zaq.lines);
each(S(23), S(24), zaq.zads);
each(S(25), S(26), zaq.zacs);
each(S(27), S(28), zaq.zas);
each(S(29), S(30), zaq.zbgs);
each(S(31), S(32), zaq.places);
each(S(33), S(34), zba.measures);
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
const fs::path old = deckboy::core::Paths::stateDir() / S(35);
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
{S(36), S(37), S(38)},
{S(39), S(40), S(41)},
{S(42), S(43), S(44)},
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
};
struct Zag { const char* name; int zan; const char* type; const char* text; };
struct ZagCard { const char* slug; const char* name; const char* rules; Zag zags[3]; };
const ZagCard kZagCards[] = {
{S(93), S(94), S(95), {{S(96), 5, S(97), S(98)}, {S(99), 5, S(100), S(101)}, {S(102), 5, S(103), S(104)}}},
{S(105), S(106), S(107), {{S(108), 5, S(97), S(109)}, {S(110), 5, S(100), S(111)}, {S(112), 5, S(103), S(113)}}},
{S(114), S(115), S(19), {{S(116), 5, S(100), S(117)}, {S(118), 5, S(103), S(119)}, {S(120), 5, S(97), S(121)}}},
{S(122), S(123), S(19), {{S(124), 5, S(97), S(125)}, {S(126), 5, S(100), S(127)}, {S(128), 5, S(103), S(129)}}},
{S(130), S(131), S(19), {{S(132), 5, S(97), S(133)}, {S(134), 5, S(100), S(135)}, {S(136), 5, S(103), S(137)}}},
{S(138), S(139), S(19), {{S(140), 5, S(97), S(141)}, {S(142), 5, S(100), S(143)}, {S(144), 5, S(103), S(145)}}},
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
if (k == S(146) && f.size() >= 3) { zaq.w = std::max(6.0, num(1)); zaq.h = std::max(6.0, num(2)); }
else if (k == S(147) && f.size() >= 3) { zaq.p1 = f[1]; zaq.p2 = f[2]; }
else if (k == S(148) && f.size() >= 2) zaq.title = f[1];
else if (k == S(149) && f.size() >= 2) zaq.zav = f[1];
else if (k == S(150) && f.size() >= 2) zaq.pack = f[1];
else if (k == S(151) && f.size() >= 2) zaq.note = f[1];
else if (k == S(152) && f.size() >= 3) {
Zab o; o.p = {num(1), num(2)}; o.range = f.size() > 3 ? num(3) : 3.0;
o.label = f.size() > 4 ? f[4] : std::to_string(zaq.zabs.size() + 1);
o.kind = f.size() > 5 ? f[5] : S(19);
zaq.zabs.push_back(o);
}
else if (k == S(153) && f.size() >= 4) {
Zab o; o.label = f[1]; o.kind = f[2]; o.range = 0;
o.poly = parsePoints(f, 3);
if (o.poly.size() >= 3) {
for (const auto& p : o.poly) { o.p.x += p.x / o.poly.size(); o.p.y += p.y / o.poly.size(); }
zaq.zabs.push_back(o);
}
}
else if (k == S(154) && f.size() >= 5) zaq.lines.push_back({{num(1), num(2)}, {num(3), num(4)}});
else if ((k == S(155) || k == S(156)) && f.size() >= 3) {
Zone z; z.zbd = static_cast<int>(num(1)) == 2 ? 2 : 1; z.poly = parsePoints(f, 2);
(k == S(155) ? zaq.zads : zaq.zacs).push_back(z);
}
else if (k == S(157) && f.size() >= 3) zaq.places.push_back({{num(1), num(2)}, f.size() > 3 ? f[3] : S(19)});
else if (k == S(158) && f.size() >= 3) zaq.zbgs.push_back({{num(1), num(2)}, f.size() > 3 ? f[3] : S(19)});
else if (k == S(159) && f.size() >= 4) {
Zaq::Zbb sc;
sc.zan = static_cast<int>(num(1));
sc.rule = f[2];
const bool hasArg = sc.rule == S(160) || sc.rule == S(161);
sc.arg = hasArg && f.size() > 3 ? f[3] : S(19);
sc.text = f.size() > (hasArg ? 4u : 3u) ? f[hasArg ? 4 : 3] : S(19);
zaq.zbbs.push_back(sc);
}
else if (k == S(162) && f.size() >= 3) {
Zas t; t.look = f[1]; t.poly = parsePoints(f, 2); zaq.zas.push_back(t);
}
else if (k == S(163) && f.size() >= 3) {
Zas t; t.look = S(163); t.label = f[1]; t.poly = parsePoints(f, 2);
if (t.poly.size() >= 3) zaq.zas.push_back(t);
}
else if (k == S(164) && f.size() >= 2) zaq.system = f[1] == S(15) || f[1] == S(165) ? S(15) : S(14);
else if (k == S(166) && f.size() >= 2) zaq.zbbFrom = std::max(1, static_cast<int>(num(1)));
else if (k == S(167) && f.size() >= 2) zaq.zbbAtCommand = f[1] == S(168) || f[1] == S(169);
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
fs::path dirzam(const char* kind) { return zaqDir() / S(15) / kind; }
std::vector<std::string> listZaqs(const fs::path& dir) {
std::vector<std::string> out;
std::error_code ec;
for (const auto& e : fs::directory_iterator(dir, ec))
if (e.path().extension() == S(170)) out.push_back(e.path().stem().string());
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
spec = bar == std::string::npos ? S(19) : spec.substr(bar + 1);
}
std::string zac, zak, rule;
if (!readFile(dirzam(S(171)) / (parts[0] + S(170)), zac)) { why = S(172) + parts[0]; return false; }
if (!readFile(dirzam(S(173)) / (parts[1] + S(170)), zak)) { why = S(174) + parts[1]; return false; }
if (!parts[2].empty() && parts[2] != S(175) && !readFile(dirzam(S(176)) / (parts[2] + S(170)), rule)) {
why = S(177) + parts[2]; return false;
}
out = parseZaq(name, std::string(S(164)) + '\t' + S(15) + '\n' + zac + '\n' + zak);
out.system = S(15);
for (auto& o : out.zabs) if (o.poly.empty()) o.zbg = kzamZbgRadius;
const Zaq ruleText = parseZaq(parts[2], rule);
out.zav = rule.empty() ? S(19) : (ruleText.title == parts[2] ? parts[2] : ruleText.title);
const Zaq zakText = parseZaq(parts[1], zak);
out.title = (zakText.title == parts[1] ? parts[1] : zakText.title) + S(178) + parts[0];
return true;
}
bool loadZaq(const std::string& name, Zaq& out, std::string& why) {
if (name.rfind(S(179), 0) == 0) return composeZai(name, out, why);
std::ifstream in(zaqDir() / (name + S(170)));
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
why = S(180) + name;
return false;
}
bool applyLayout(Zaq& zaq, const std::string& layout, std::string& why) {
if (layout.empty()) return true;
std::string text;
if (!readFile(dirzam(S(181)) / (layout + S(170)), text)) { why = S(182) + layout; return false; }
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
void text(Canvas& c, const std::string& s, double cx, double cy, double cell, Rgb col, double a, bool flipped = false) {
const double w = textWidth(s, cell), h = 7 * cell;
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
if (look == S(183)) {
const double n = fbm(x * 0.5 + t * 0.12, y * 0.5 + t * 0.05);
col = {210, 220, 230}; a = 0.10 + 0.35 * n * n;
} else if (look == S(184)) {
const double n = fbm(x * 0.9, y * 0.9 - t * 0.7);
const double flick = 0.75 + 0.25 * noise(x * 3 + t * 6, y * 3);
col = {255, static_cast<int>(70 + 110 * n), 20}; a = std::pow(n, 2.2) * flick * 0.9;
} else if (look == S(185)) {
const double v = std::sin(x * 2.0 + t * 1.6) + std::sin(y * 2.3 - t * 1.3) + std::sin((x + y) * 1.4 + t);
col = {60, 150, 230}; a = 0.18 + 0.12 * (v / 3.0);
} else if (look == S(186)) {
const double v = 0.5 + 0.5 * std::sin(std::hypot(x - centre.x, y - centre.y) * 3 - t * 2.5);
col = {170, 90, 255}; a = 0.08 + 0.3 * v * v;
} else if (look == S(187)) {
const double n = fbm(x * 1.3 + 0.25 * std::sin(t * 0.8 + y), y * 1.3);
col = {60, 170, 70}; a = 0.08 + 0.3 * n;
} else {
col = {200, 200, 200}; a = 0.06;
}
}
void groundLook(const std::string& kind, double x, double y, double t, Rgb& col, double& a) {
if (kind == S(188)) {
const double base = fbm(x * 0.35, y * 0.35);
const double gust = 0.5 + 0.5 * std::sin(x * 0.45 + y * 0.18 - t * 1.4 + 2.0 * noise(x * 0.1, y * 0.1));
const double blades = noise(x * 3.0 + std::sin(t * 1.4 + y * 0.4) * 0.6, y * 6.0);
col = {static_cast<int>(40 + 50 * gust), static_cast<int>(110 + 70 * base + 40 * gust), 40};
a = 0.22 + 0.18 * base + 0.12 * gust * blades;
} else if (kind == S(189)) {
const double murk = fbm(x * 0.3 + t * 0.03, y * 0.3 - t * 0.02);
double bubble = 0.0;
const int cx = static_cast<int>(std::floor(x / 2.5)), cy = static_cast<int>(std::floor(y / 2.5));
const double zap = std::fmod(t * 0.35 + hash2(cx, cy) * 10.0, 1.0);
const double bx = (cx + 0.2 + 0.6 * hash2(cx + 7, cy)) * 2.5, by = (cy + 0.2 + 0.6 * hash2(cx, cy + 7)) * 2.5;
const double d = std::hypot(x - bx, y - by), rad = 0.15 + 0.35 * zap;
if (hash2(cx + 3, cy + 5) > 0.55 && std::abs(d - rad) < 0.06) bubble = (1.0 - zap) * 0.8;
col = {static_cast<int>(50 + 40 * murk), static_cast<int>(80 + 50 * murk), 40};
a = 0.22 + 0.25 * murk + bubble * 0.5;
} else if (kind == S(190)) {
const double drift = fbm(x * 0.4 - t * 0.25, y * 0.4 + t * 0.05);
const double glint = std::pow(std::max(0.0, noise(x * 2.5 - t * 0.8, y * 2.5 + t * 0.3) - 0.78) / 0.22, 2.0);
col = {static_cast<int>(110 + 90 * glint + 30 * drift), static_cast<int>(100 + 20 * glint + 25 * drift), static_cast<int>(95 - 40 * glint)};
a = 0.14 + 0.2 * drift + 0.5 * glint;
} else if (kind == S(191)) {
const double n = fbm(x * 0.28, y * 0.28);
const double crack = std::pow(std::max(0.0, 1.0 - std::abs(n - 0.5) * 24.0), 1.5);
const double breathe = 0.6 + 0.4 * std::sin(t * 1.1 + n * 9.0);
col = {255, static_cast<int>(70 + 110 * crack * breathe), 20};
a = 0.05 + 0.45 * crack * breathe;
} else if (kind == S(192)) {
const double drift = fbm(x * 0.25, y * 0.25);
const double blow = std::pow(fbm(x * 0.6 - t * 1.0, y * 2.4 + t * 0.15), 3.0);
col = {225, 232, 245};
a = 0.12 + 0.2 * drift + 0.35 * blow;
} else if (kind == S(193)) {
const double ripple = 0.5 + 0.5 * std::sin(y * 2.2 + 1.5 * noise(x * 0.3, y * 0.3) * 6.0 - t * 0.4);
const double tone = fbm(x * 0.2, y * 0.2);
col = {static_cast<int>(190 + 40 * tone), static_cast<int>(150 + 30 * tone), 90};
a = 0.14 + 0.16 * ripple;
} else {
a = 0.0; col = {0, 0, 0};
}
}
void drawGround(Canvas& c, const Zaq& zaq, const std::string& kind, double t, double level) {
const int x0 = std::max(0, c.X(0)), x1 = std::min(c.w, c.X(zaq.w));
const int y0 = std::max(0, c.Y(0)), y1 = std::min(c.h, c.Y(zaq.h));
constexpr int k = 4;
const int sw = (x1 - x0) / k + 2, sh = (y1 - y0) / k + 2;
std::vector<float> coarse(static_cast<std::size_t>(sw) * sh * 4);
parallelRows(sh, [&](int firstRow, int lastRow) {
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
text(c, std::to_string(x) + S(194) + std::to_string(y) + S(195), cx, cy + c.s * 1.2, cell, kGold, 1.0);
}
}
outline(c, {{0, 0}, {zaq.w, 0}, {zaq.w, zaq.h}, {0, zaq.h}}, tick * 2, kWhite, 1.0);
if (step > 0) {
text(c, S(196) + std::to_string(step) + S(197) + std::to_string(steps), c.X(zaq.w / 2), c.Y(zaq.h / 2),
cell * 1.6, kWhite, 0.9);
text(c, S(198), c.X(zaq.w / 2), c.Y(0) + c.s * 1.8, cell, kWhite, 0.9);
text(c, S(198), c.X(zaq.w / 2), c.Y(zaq.h) - c.s * 1.8, cell, kWhite, 0.9);
text(c, S(198), c.X(0) + c.s * 2.6, c.Y(zaq.h / 2), cell, kWhite, 0.9);
text(c, S(198), c.X(zaq.w) - c.s * 2.6, c.Y(zaq.h / 2), cell, kWhite, 0.9);
} else {
text(c, S(199) + std::to_string(static_cast<int>(zaq.w)) + S(200) + std::to_string(static_cast<int>(zaq.h)) + S(195),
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
void drawJoin(Canvas& c, const Zaq& zaq, const Join& j) {
if (!j.on || j.size <= 0) return;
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
text(c, S(201), c.X(zaq.w / 2), c.Y(y0 - 1.2), t, kWhite, 1.0);
const int n = phonesNow(j);
text(c, n == 1 ? std::string(S(202)) : std::to_string(n) + S(203), c.X(zaq.w / 2),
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
std::snprintf(out, sizeof(out), S(204), s / 60, s % 60);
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
if (sc.rule == S(160) && mine >= std::atoi(sc.arg.c_str())) zan += sc.zan;
else if (sc.rule == S(205) && mine > theirs) zan += sc.zan;
else if (sc.rule == S(161)) {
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
g.lastZbb = zbdName(zaq, g, g.zbf == 2 ? 2 : 1) + S(206) + std::to_string(total - before) + S(207);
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
g.lastZbb = S(208);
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
const std::string who = zba.over ? std::string(S(208))
: zbdName(zaq, zba, zba.zbf == 2 ? 2 : 1) + S(20) + zapAt(zaq, zba.zap).name;
const std::string r = S(209) + std::to_string(zba.zbi) + (iszam(zaq) ? S(210) : S(19));
const std::string zao = S(211) + std::to_string(zba.zao1) + S(20) + std::to_string(zba.zao2);
const std::string zaoTheirs = S(211) + std::to_string(zba.zao2) + S(20) + std::to_string(zba.zao1);
const std::string clk = zba.clockOn ? S(212) + clockText(clockSeconds(zba, 1)) + S(213) + clockText(clockSeconds(zba, 2)) + (zba.clockPaused ? S(214) : S(19)) : S(19);
const std::string clkTheirs = zba.clockOn ? S(212) + clockText(clockSeconds(zba, 2)) + S(213) + clockText(clockSeconds(zba, 1)) + (zba.clockPaused ? S(214) : S(19)) : S(19);
const std::string mine = r + S(212) + who + S(212) + zbdName(zaq, zba, 1) + S(16) + std::to_string(zba.zan1) + S(20) + std::to_string(zba.zan2) + S(16) + zbdName(zaq, zba, 2) + zao + clk;
const std::string theirs = r + S(212) + who + S(212) + zbdName(zaq, zba, 2) + S(16) + std::to_string(zba.zan2) + S(20) + std::to_string(zba.zan1) + S(16) + zbdName(zaq, zba, 1) + zaoTheirs + clkTheirs;
std::string second;
if (std::chrono::duration<double>(Clock::now() - zba.zbbdAt).count() < 8.0 && !zba.lastZbb.empty())
second = zba.lastZbb + S(212);
if (!zaq.zav.empty()) second += S(215) + zaq.zav;
{
const auto& activeZag = zba.tac[zba.zbf == 2 ? 1 : 0];
if (zaq.pack.empty() && activeZag.slot >= 0 && activeZag.pick >= 0 && activeZag.card[activeZag.slot] >= 0)
second += std::string(S(216)) + kZagCards[activeZag.card[activeZag.slot]].zags[activeZag.pick].name;
}
if (zba.zan1 != zba.zan2) second += (second.empty() ? S(19) : S(212)) + std::string(S(217)) + (zba.zan1 < zba.zan2 ? zbdName(zaq, zba, 1) : zbdName(zaq, zba, 2));
const double room = zaq.w * c.s - c.s * 0.8;
auto fit = [&](const std::string& words, double want) { return std::min(want, room / (words.size() * 6.0 + 3.0)); };
const double sc = fit(mine.size() > theirs.size() ? mine : theirs, cell * 0.75);
const double edge = c.s * 0.55 - (cell * 0.75 - sc) * 5;
lines.push_back({mine, c.Y(zaq.h) - edge, sc, 0.8, scaled(kWhite, B), false});
lines.push_back({theirs, c.Y(0) + edge, sc, 0.8, scaled(kWhite, B), true});
auto inner = [&](const std::string& words, bool top, Rgb col) {
const double sc2 = fit(words, sc * 0.85), in = edge + sc * 6.75 + sc2 * 5;
lines.push_back({words, top ? c.Y(0) + in : c.Y(zaq.h) - in, sc2, 0.75, col, top});
};
if (iszam(zaq)) {
for (int pl = 0; pl < 2; ++pl) {
std::string line2;
for (const auto& name : zba.sec[pl].active) line2 += (line2.empty() ? S(19) : S(218)) + name;
if (line2.empty()) line2 = S(219);
line2 = S(220) + line2;
if (!zaq.zav.empty()) line2 += S(221) + zaq.zav;
if (std::chrono::duration<double>(Clock::now() - zba.zbbdAt).count() < 8.0 && !zba.lastZbb.empty())
line2 = zba.lastZbb + S(212) + line2;
inner(line2, pl == 1, scaled(pl == 1 ? zba.c2 : zba.c1, B));
}
} else if (!second.empty()) {
inner(second, false, scaled(kGold, B));
inner(second, true, scaled(kGold, B));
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
{
std::lock_guard<std::mutex> lock(g_mutex);
zaq = g_zaq;
zba = g_zba;
lineup = g_lineup;
projectors = g_projectors;
join = g_join;
}
std::fill(rgba, rgba + static_cast<std::size_t>(w) * h * 4, std::uint8_t {0});
for (std::size_t i = 3; i < static_cast<std::size_t>(w) * h * 4; i += 4) rgba[i] = 255;
Canvas c = zatCanvas(rgba, w, h, zaq);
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
if (zba.ground != S(9)) drawGround(c, zaq, zba.ground, ts, zba.groundLevel * B);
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
for (const auto& tr : zaq.zas) {
if (tr.muted) continue;
Pt centre;
for (const auto& p : tr.poly) { centre.x += p.x / tr.poly.size(); centre.y += p.y / tr.poly.size(); }
fillPolySoft(c, tr.poly, [&](double ix, double iy, Rgb& col, double& a) {
zasLook(tr.look, ix, iy, centre, ts, zba.animate, col, a);
col = scaled(col, B);
});
outline(c, tr.poly, line * (tr.look == S(163) ? 1.4 : 1.0), grey, tr.look == S(163) ? 0.8 : 0.55);
if (!tr.label.empty())
text(c, tr.label, c.X(centre.x), clearOfEdges(tr.label, c.X(centre.x), c.Y(centre.y), c.Y(centre.y), cell * 1.4),
cell * 1.4, grey, 0.85);
}
for (const auto& m : zaq.zbgs) {
if (m.muted) continue;
const double breathe = 0.45 + 0.2 * std::sin(ts * 1.3 + m.p.x);
ring(c, c.X(m.p.x), c.Y(m.p.y), c.s * 1.0, line * 0.8, grey, breathe, 0, 12, ts * 0.2, 0.55);
if (zba.showLabels && !m.label.empty())
text(c, m.label, c.X(m.p.x), clearOfEdges(m.label, c.X(m.p.x), c.Y(m.p.y) + c.s * 1.5, c.Y(m.p.y) - c.s * 1.5, cell * 0.6),
cell * 0.6, grey, 0.75);
}
}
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
ring(c, cx, cy, r, line * 2.2, c1, 1.0, 0, 8, ts * 0.15, 0.5);
ring(c, cx, cy, r, line * 2.2, c2, 1.0, 0, 8, ts * 0.15 + 3.141592653589793 / 8, 0.5);
const bool above = o.p.y + o.range + o.zbg + 3.5 > zaq.h;
const double up = cy - r - c.s * 0.9, down = cy + r + c.s * 0.9;
const double ty = clearOfEdges(S(222), cx, above ? up : down, above ? down : up, cell * 0.6);
plate(c, S(222), cx, ty, cell * 0.6, 0.8);
text(c, S(222), cx, ty, cell * 0.6, white, 0.95);
} else {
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
if (m.kind == S(223)) {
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
const std::string d = S(224);
plate(c, d, cx, cy - r, cell * 0.8, 0.8);
text(c, d, cx, cy - r, cell * 0.8, red, 1.0);
continue;
}
if (m.kind == S(225)) {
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
std::snprintf(d, sizeof(d), S(226), len);
plate(c, d, (ax + bx) / 2, (ay + by) / 2 - c.s * 0.9, cell * 1.1, 0.85);
text(c, d, (ax + bx) / 2, (ay + by) / 2 - c.s * 0.9, cell * 1.1, mc, 1.0);
} else {
const double cx = c.X(m.a.x), cy = c.Y(m.a.y);
ring(c, cx, cy, c.s * 0.25, line * 1.4, mc, 1.0, 0);
for (std::size_t i = 0; i < m.radii.size(); ++i) {
const bool run = m.kind == S(227) && i == 1;
const double r = m.radii[i] * c.s;
if (run) ring(c, cx, cy, r, line * 1.2, mc, 0.8, 0, 48, ts * 0.1, 0.5);
else ring(c, cx, cy, r, line * 1.4, mc, 0.9, c.s * 0.25);
char d[24];
std::snprintf(d, sizeof(d), run ? S(228) : S(229), m.radii[i]);
plate(c, d, cx, cy - r, cell * 0.8, 0.8);
text(c, d, cx, cy - r, cell * 0.8, mc, 1.0);
}
}
}
if (zba.setup) {
std::vector<std::string> lines {
S(230) + zaq.title,
std::to_string(static_cast<int>(zaq.w)) + S(200) + std::to_string(static_cast<int>(zaq.h)) + S(195) +
(zaq.zav.empty() ? std::string() : S(221) + zaq.zav),
};
if (!zaq.zas.empty())
lines.push_back(std::string(S(231)) + (zba.layout.empty() ? S(232) : zba.layout) +
S(233));
lines.push_back(S(234));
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
drawJoin(c, zaq, join);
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
std::string statusJson() {
std::ostringstream o;
auto js = [](const std::string& v) {
std::string out;
for (char ch : v) { if (ch == '"' || ch == '\\') out += '\\'; out += ch; }
return out;
};
auto hex = [](Rgb c) { char b[8]; std::snprintf(b, sizeof(b), S(235), c.r, c.g, c.b); return std::string(b); };
o << S(236) << g_zaq.name << S(237) << g_zaq.title << S(238) << g_zaq.p1
<< S(239) << g_zaq.p2 << S(240) << js(g_zba.name1) << S(241) << js(g_zba.name2) << S(242) << g_zba.style << S(243) << g_zba.speed
<< S(244) << g_zba.bright << S(245) << g_zba.zbe60 << S(246) << g_zba.ground << S(247) << g_zba.groundLevel << S(248) << g_zba.showLabels
<< S(249) << hex(g_zba.c1) << S(250) << hex(g_zba.c2) << S(250) << hex(g_zba.hl) << S(250) << hex(g_zba.place) << S(251)
<< S(252) << g_zaq.w << S(253) << g_zaq.h
<< S(254) << js(g_zaq.pack) << S(255) << js(g_zaq.note) << S(195)
<< S(256) << g_zba.zbi << S(257) << g_zba.zbf << S(258) << (g_zba.over ? S(208) : zapAt(g_zaq, g_zba.zap).name) << S(259) << g_zba.showEdge
<< S(260) << g_zaq.system << S(261) << g_zba.over << S(262) << g_zba.setup << S(263) << zanCap(g_zaq)
<< S(264) << js(g_zba.layout) << S(195)
<< S(265) << g_projectors.two << S(266) << g_projectors.sideBySide
<< S(267) << g_projectors.first << S(268) << g_projectors.second << S(269) << g_projectors.overlap << S(270)
<< S(271) << g_undo.size()
<< S(272) << g_join.on << S(273) << phonesNow(g_join) << S(270)
<< S(274) << g_lineup.step << S(271) << g_lineup.undo.size() << S(275)
<< [] {
std::ostringstream m;
for (int p = 0; p < 2; ++p)
for (int k = 0; k < 4; ++k) m << (p || k ? S(276) : S(19)) << g_lineup.moved[p][k][0] << ',' << g_lineup.moved[p][k][1];
return m.str();
}() << S(277)
<< S(278)
;
for (int i = 0; i < zapCount(g_zaq); ++i) o << (i ? S(276) : S(19)) << '"' << zapAt(g_zaq, i).name << '"';
o << S(279);
for (int pl = 0; pl < 2; ++pl) {
o << (pl ? S(276) : S(19)) << S(280);
for (std::size_t i = 0; i < g_zba.sec[pl].active.size(); ++i) o << (i ? S(276) : S(19)) << '"' << js(g_zba.sec[pl].active[i]) << '"';
o << S(281);
for (std::size_t i = 0; i < g_zba.sec[pl].zbbd.size(); ++i)
o << (i ? S(276) : S(19)) << S(282) << js(g_zba.sec[pl].zbbd[i].first) << S(283) << g_zba.sec[pl].zbbd[i].second << ']';
o << S(277);
}
o << S(284);
{
const char* kinds[] = {S(171), S(173), S(176), S(181)};
for (int k = 0; k < 4; ++k) {
o << (k ? S(276) : S(19)) << '"' << kinds[k] << S(285);
const auto names = listZaqs(dirzam(kinds[k]));
for (std::size_t i = 0; i < names.size(); ++i) o << (i ? S(276) : S(19)) << '"' << js(names[i]) << '"';
o << ']';
}
}
o << S(286) << js((zaqDir() / S(15)).generic_string()) << S(195)
<< S(287) << g_zba.zao1 << ',' << g_zba.zao2 << S(288) << g_zba.clockOn << S(289) << g_zba.clockPaused
<< S(290) << clockText(clockSeconds(g_zba, 1)) << S(250) << clockText(clockSeconds(g_zba, 2)) << S(251)
<< S(291) << g_zaq.zav << S(292) << g_zba.measures.size() << S(293) << g_zba.zan1 << ',' << g_zba.zan2
<< S(294) << g_zba.highlight << S(295) << g_zba.calibrate << S(296) << g_zba.animate
<< S(297) << g_zba.showZads << S(298) << g_zba.showZac
<< S(299) << g_zba.showGuides << S(248) << g_zba.showLabels
<< S(300) << g_zba.showZas << S(301) << g_zba.showPlaces
<< S(302) << g_zba.showZabs << S(303) << g_zba.showStrip << S(304) << g_zba.showEdge << S(305);
for (std::size_t i = 0; i < g_zaq.zabs.size(); ++i) {
const auto& ob = g_zaq.zabs[i];
o << (i ? S(276) : S(19)) << '[' << ob.p.x << ',' << ob.p.y << ',' << ob.owner << S(306) << js(ob.label) << S(283) << (ob.range + ob.zbg) << S(307);
for (std::size_t j = 0; j < ob.poly.size(); ++j)
o << (j ? S(276) : S(19)) << '[' << ob.poly[j].x << ',' << ob.poly[j].y << ']';
o << S(308) << ob.muted << ']';
}
o << S(309);
for (std::size_t i = 0; i < g_zaq.lines.size(); ++i) {
const auto& l = g_zaq.lines[i];
o << (i ? S(276) : S(19)) << '[' << l.a.x << ',' << l.a.y << ',' << l.b.x << ',' << l.b.y << ',' << l.muted << ']';
}
o << S(310);
for (std::size_t i = 0; i < g_zaq.places.size(); ++i) {
const auto& pl = g_zaq.places[i];
o << (i ? S(276) : S(19)) << '[' << pl.p.x << ',' << pl.p.y << ',' << pl.owner << S(306) << js(pl.label) << S(283) << pl.muted << ']';
}
o << S(311);
bool firstElement = true;
visitElements(g_zaq, g_zba, [&](const char* kind, std::size_t index, const std::string& label, bool muted) {
o << (firstElement ? S(19) : S(276)) << S(282) << kind << S(283) << index << S(306) << js(label) << S(283) << muted << ']';
firstElement = false;
});
o << S(312) << g_zba.autoZbb << S(313) << js(g_zba.lastZbb) << S(314);
for (std::size_t i = 0; i < g_zaq.zbbs.size(); ++i) {
const auto& sc = g_zaq.zbbs[i];
o << (i ? S(276) : S(19)) << '[' << sc.zan << S(306) << sc.rule << S(250) << js(sc.text) << S(251);
}
o << S(315);
for (int pl = 0; pl < 2; ++pl) {
const auto& t = g_zba.tac[pl];
o << (pl ? S(276) : S(19)) << S(316) << t.card[0] << ',' << t.card[1] << S(317) << t.slot << S(318) << t.pick
<< S(319) << t.done.size() << '}';
}
o << S(320);
for (int i = 0; i < kZagCardCount; ++i) {
const auto& cd = kZagCards[i];
o << (i ? S(276) : S(19)) << S(321) << js(cd.name) << S(322);
for (int k = 0; k < 3; ++k)
o << (k ? S(276) : S(19)) << S(282) << js(cd.zags[k].name) << S(283) << cd.zags[k].zan << S(306) << cd.zags[k].type << S(250) << js(cd.zags[k].text) << S(251);
o << S(277);
}
o << S(323);
bool first = true;
std::vector<std::string> listed;
for (const auto& b : zaqCatalog()) {
o << (first ? S(19) : S(276)) << S(282) << b.slug << S(250) << b.title << S(250) << js(b.pack)
<< S(250) << (b.system == S(15) ? S(15) : b.pack.empty() ? S(324) : S(325)) << S(251);
listed.push_back(b.slug);
first = false;
}
std::error_code ec;
for (const auto& e : fs::directory_iterator(zaqDir(), ec)) {
const std::string stem = e.path().stem().string();
if (e.path().extension() != S(170) || std::find(listed.begin(), listed.end(), stem) != listed.end()) continue;
o << (first ? S(19) : S(276)) << S(282) << js(stem) << S(250) << js(stem) << S(326);
first = false;
}
o << S(277);
return o.str();
}
bool toggleWord(const std::string& word, bool current, bool& out) {
const std::string w = upper(word);
if (w == S(327)) out = true; else if (w == S(328)) out = false; else if (w == S(329) || w.empty()) out = !current;
else return false;
return true;
}
bool step(const std::string& word, int& value, int lo, int hi) {
if (word == S(330)) value = std::min(hi, value + 1);
else if (word == S(175)) value = std::max(lo, value - 1);
else if (!word.empty() && std::isdigit(static_cast<unsigned char>(word[0]))) value = std::clamp(std::atoi(word.c_str()), lo, hi);
else return false;
return true;
}
bool runDesk(const std::string& line, std::string& why) {
auto& run = deckboy::extras::deskCommand();
if (!run) { why = S(331); return false; }
std::string reply;
if (!run(line, reply)) { why = line + S(332) + reply; return false; }
return true;
}
bool selectOutput(int n, std::string& why) {
for (int tries = 0; tries < 4; ++tries) {
std::string ignored;
if (runDesk(S(333) + std::to_string(n), ignored)) return true;
if (!runDesk(S(334), why)) return false;
}
why = S(335) + std::to_string(n);
return false;
}
bool applyProjectors(const Projectors& p, double zatW, double zatH, std::string& why) {
if (!p.two) {
if (!selectOutput(p.first, why) || !runDesk(S(336), why) || !runDesk(S(337), why)) return false;
std::string ignored;
if (runDesk(S(333) + std::to_string(p.second), ignored)) {
runDesk(S(336), ignored);
runDesk(S(337), ignored);
runDesk(S(338), ignored);
}
return runDesk(S(333) + std::to_string(p.first), why);
}
if (!selectOutput(p.second, why) || !runDesk(S(339), why)) return false;
if (!selectOutput(p.first, why) || !runDesk(S(339), why)) return false;
const double across = p.sideBySide ? zatW : zatH;
char share[32];
std::snprintf(share, sizeof(share), S(340), 100.0 * p.overlap / std::max(1.0, across));
return runDesk(std::string(S(341)) + (p.sideBySide ? S(342) : S(343)) + std::to_string(p.second) + S(16) + share, why);
}
std::string projectorsText(const Projectors& p) {
if (!p.two) return S(344) + std::to_string(p.first);
char zbh[16];
std::snprintf(zbh, sizeof(zbh), S(345), p.overlap);
return std::string(S(346)) + (p.sideBySide ? S(347) : S(348)) + S(349) +
std::to_string(p.first) + S(350) + std::to_string(p.second) + S(351) + zbh + S(195);
}
bool projectorsCommand(const std::vector<std::string>& parts, std::string& reply) {
const std::string what = parts.size() > 2 ? upper(parts[2]) : S(352);
Projectors p;
double zatW = 60, zatH = 44;
{
std::lock_guard<std::mutex> lock(g_mutex);
p = g_projectors;
zatW = g_zaq.w;
zatH = g_zaq.h;
}
if (what == S(352)) { reply = projectorsText(p); return true; }
if (what == S(353)) p.two = false;
else if (what == S(354)) p.two = true;
else if (what == S(355) && parts.size() > 3 && (upper(parts[3]) == S(356) || upper(parts[3]) == S(357))) {
p.sideBySide = upper(parts[3]) == S(356);
} else if (what == S(358) && parts.size() > 4 && upper(parts[3]) != S(359)) {
const int a = std::atoi(parts[3].c_str()), b = std::atoi(parts[4].c_str());
if (a < 1 || b < 1 || a == b || a > 16 || b > 16) { reply = S(360); return false; }
p.first = a;
p.second = b;
} else if (what == S(358) && parts.size() > 4 && upper(parts[3]) == S(359)) {
const bool firstSide = upper(parts[4]) == S(361);
int count = 1;
std::string status;
if (auto& run = deckboy::extras::deskCommand(); run && run(S(362), status)) {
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
} else if (what == S(363) && parts.size() > 3) {
const std::string v = parts[3];
const double want = v == S(330) ? p.overlap + 1.0 : v == S(175) ? p.overlap - 1.0 : std::atof(v.c_str());
if (want < kOverlapMin || want > kOverlapMax) { reply = S(364); return false; }
p.overlap = want;
} else {
reply = S(365);
return false;
}
const Projectors before = p;
if ((what == S(353) || p.two) && !applyProjectors(p, zatW, zatH, reply)) return false;
{
std::lock_guard<std::mutex> lock(g_mutex);
g_projectors = before;
}
reply = projectorsText(before);
return true;
}
bool lineUpCommand(const std::vector<std::string>& parts, std::string& reply) {
const std::string what = parts.size() > 2 ? upper(parts[2]) : S(352);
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
if (!selectOutput(projectorOf(step), why) || !runDesk(S(366), why) ||
!runDesk(S(367), why) || !runDesk(S(368), why)) return false;
} else {
std::string ignored;
runDesk(S(369), ignored);
}
std::string ignored;
runDesk(S(333) + std::to_string(pj.first), ignored);
return true;
};
if (what == S(352)) {
} else if (what == S(370)) {
{
std::lock_guard<std::mutex> lock(g_mutex);
if (l.step == 0) l.calibrateBefore = g_zba.calibrate;
}
l.step = 1;
} else if (what == S(359) && parts.size() > 3) {
const int n = std::atoi(parts[3].c_str());
if (n < 1 || n > last) { reply = S(371) + std::to_string(last); return false; }
l.step = n;
} else if (what == S(372)) {
l.step = std::min(last, std::max(1, l.step + 1));
} else if (what == S(373)) {
l.step = std::max(1, l.step - 1);
} else if (what == S(374) && parts.size() > 5) {
if (l.step != 2 && l.step != 3) { reply = S(375); return false; }
static const char* kCorners[] = {S(376), S(377), S(378), S(379)};
int corner = -1;
for (int i = 0; i < 4; ++i) if (upper(parts[3]) == kCorners[i]) corner = i;
const double dx = std::atof(parts[4].c_str()), dy = std::atof(parts[5].c_str());
if (corner < 0 || std::abs(dx) > 25 || std::abs(dy) > 25) { reply = S(380); return false; }
char line[96];
std::snprintf(line, sizeof(line), S(381), kCorners[corner], dx, dy);
if (!selectOutput(projectorOf(l.step), why) || !runDesk(line, why)) { reply = why; return false; }
std::string ignored;
runDesk(S(333) + std::to_string(pj.first), ignored);
const int p = l.step == 3 ? 1 : 0;
l.moved[p][corner][0] += dx;
l.moved[p][corner][1] += dy;
l.undo.push_back({p, corner, dx, dy});
} else if (what == S(382)) {
if (l.undo.empty()) { reply = S(383); return false; }
const LineUp::Move m = l.undo.back();
static const char* kCorners[] = {S(376), S(377), S(378), S(379)};
char line[96];
std::snprintf(line, sizeof(line), S(381), kCorners[m.corner], -m.dx, -m.dy);
if (!selectOutput(m.projector ? pj.second : pj.first, why) || !runDesk(line, why)) { reply = why; return false; }
std::string ignored;
runDesk(S(333) + std::to_string(pj.first), ignored);
l.moved[m.projector][m.corner][0] -= m.dx;
l.moved[m.projector][m.corner][1] -= m.dy;
l.undo.pop_back();
} else if (what == S(384)) {
std::string ignored;
runDesk(S(369), ignored);
std::lock_guard<std::mutex> lock(g_mutex);
g_zba.calibrate = l.calibrateBefore;
g_lineup.step = 0;
reply = S(385);
return true;
} else {
reply = S(386);
return false;
}
if ((what == S(370) || what == S(359) || what == S(372) || what == S(373)) && !enter(l.step)) { reply = why; return false; }
{
std::lock_guard<std::mutex> lock(g_mutex);
g_lineup = l;
}
static const char* kSteps[] = {S(387), S(388), S(389), S(390), S(391)};
reply = S(392) + std::to_string(l.step) + S(393) + std::to_string(last) + S(332) + kSteps[std::clamp(l.step, 0, 4)];
return true;
}
bool zatCommandInner(const std::vector<std::string>& parts, std::string& reply);
bool mintJoin(std::string& why) {
auto& run = deckboy::extras::deskCommand();
std::string link;
if (!run) { why = S(331); return false; }
if (!run(S(394), link)) { why = link; return false; }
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
if (old || (run && run(S(395), spent) && spent == S(396))) {
std::string why;
mintJoin(why);
}
}
bool joinCommand(const std::vector<std::string>& parts, std::string& reply) {
const std::string what = parts.size() > 2 ? upper(parts[2]) : S(352);
bool on = false;
{
std::lock_guard<std::mutex> lock(g_mutex);
on = g_join.on;
}
bool want = on;
if (what == S(327)) want = true;
else if (what == S(328)) want = false;
else if (what == S(329)) want = !on;
else if (what != S(352)) { reply = S(397); return false; }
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
reply = std::string(g_join.on ? S(398) : S(399)) + S(400) + std::to_string(phonesNow(g_join)) + S(401);
return true;
}
bool zatCommand(const std::vector<std::string>& parts, std::string& reply) {
if (parts.size() > 1 && upper(parts[1]) == S(402)) return projectorsCommand(parts, reply);
if (parts.size() > 1 && upper(parts[1]) == S(403)) return lineUpCommand(parts, reply);
const std::string sub = parts.size() > 1 ? upper(parts[1]) : S(352);
if (sub == S(382)) {
std::lock_guard<std::mutex> lock(g_mutex);
if (g_undo.empty()) { reply = S(383); return false; }
Snapshot back = std::move(g_undo.back());
g_undo.pop_back();
const Zba now = g_zba;
g_zaq = std::move(back.zaq);
g_zba = std::move(back.zba);
g_zba.clock1 = now.clock1; g_zba.clock2 = now.clock2; g_zba.clockSince = now.clockSince;
g_zba.clockOn = now.clockOn; g_zba.clockPaused = now.clockPaused;
reply = S(404) + back.what;
return true;
}
if (sub == S(405)) return joinCommand(parts, reply);
if (sub == S(352)) {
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
for (std::size_t i = 1; i < parts.size(); ++i) before.what += (i > 1 ? S(16) : S(19)) + parts[i];
if (!zatCommandInner(parts, reply)) return false;
std::lock_guard<std::mutex> lock(g_mutex);
g_undo.push_back(std::move(before));
if (g_undo.size() > 30) g_undo.erase(g_undo.begin());
return true;
}
bool zatCommandInner(const std::vector<std::string>& parts, std::string& reply) {
std::lock_guard<std::mutex> lock(g_mutex);
const std::string sub = parts.size() > 1 ? upper(parts[1]) : S(352);
const std::string a = parts.size() > 2 ? parts[2] : S(19);
const std::string b = parts.size() > 3 ? parts[3] : S(19);
if (sub == S(352)) { reply = statusJson(); return true; }
if (sub == S(406)) {
const std::string pl = upper(a);
if (pl != S(407) && pl != S(408)) { reply = S(409); return false; }
std::string name;
for (std::size_t i = 3; i < parts.size(); ++i) name += (i > 3 ? S(16) : S(19)) + parts[i];
name = upper(name).substr(0, 16);
(pl == S(407) ? g_zba.name1 : g_zba.name2) = name;
reply = pl + S(410) + zbdName(g_zaq, g_zba, pl == S(407) ? 1 : 2);
return true;
}
if (sub == S(411)) {
if (a.empty()) { reply = S(412) + zaqDir().string() + S(413); return false; }
Zaq zaq;
if (!loadAndFit(a, zaq, reply)) return false;
adoptSystemColours(zaq, g_zba);
g_zaq = std::move(zaq);
g_zba.highlight = 0;
g_zba.measures.clear();
g_zba.awarded.clear(); g_zba.lastZbb.clear();
reply = S(414) + g_zaq.name;
return true;
}
if (sub == S(415)) {
if (!g_zaq.pack.empty()) { reply = S(416); return false; }
if (iszam(g_zaq)) { reply = S(417); return false; }
const std::string k = upper(a);
if (k == S(418) || k == S(419)) g_zba.zbe60 = true;
else if (k == S(420) || k == S(421)) g_zba.zbe60 = false;
else { reply = S(422); return false; }
Zaq zaq;
if (!loadAndFit(g_zaq.name, zaq, reply)) return false;
retainZaqState(zaq, g_zaq);
g_zaq = std::move(zaq);
reply = S(423) + std::to_string(static_cast<int>(g_zaq.w)) + S(424) + std::to_string(static_cast<int>(g_zaq.h));
return true;
}
if (sub == S(425)) {
Zaq zaq;
if (!loadAndFit(g_zaq.name, zaq, reply)) return false;
retainZaqState(zaq, g_zaq);
g_zaq = std::move(zaq);
reply = S(426) + g_zaq.name;
return true;
}
if (sub == S(427)) {
if (!g_zaq.pack.empty() && upper(a) != S(428) && !(a == S(429) && b == S(430))) {
reply = S(431); return false;
}
const std::string k = upper(a);
if (k == S(428)) { g_zaq.w = 30; g_zaq.h = 22; }
else if (k == S(432)) { g_zaq.w = 60; g_zaq.h = 44; }
else if (std::atof(a.c_str()) >= 6 && std::atof(b.c_str()) >= 6) { g_zaq.w = std::atof(a.c_str()); g_zaq.h = std::atof(b.c_str()); }
else { reply = S(433); return false; }
reply = S(434) + std::to_string(g_zaq.w) + S(424) + std::to_string(g_zaq.h);
return true;
}
if (sub == S(435)) {
const int n = std::atoi(a.c_str());
if (n < 1 || n > static_cast<int>(g_zaq.zabs.size())) { reply = S(436) + a; return false; }
if (g_zaq.zabs[n - 1].muted) { reply = S(437); return false; }
int& owner = g_zaq.zabs[n - 1].owner;
const std::string k = upper(b);
if (k == S(407)) owner = 1; else if (k == S(408)) owner = 2; else if (k == S(438)) owner = 0;
else if (k == S(222) && iszam(g_zaq)) owner = 3;
else if (k == S(372) || k.empty()) owner = (owner + 1) % (iszam(g_zaq) ? 4 : 3);
else { reply = iszam(g_zaq) ? S(439) : S(440); return false; }
g_zaq.zabs[n - 1].changed = Clock::now();
reply = S(441) + a + (owner == 3 ? S(442) : owner ? S(443) + std::to_string(owner) : S(444));
return true;
}
if (sub == S(445)) {
const int n = upper(a) == S(328) ? 0 : std::atoi(a.c_str());
if (n < 0 || n > static_cast<int>(g_zaq.zabs.size()) || (n && g_zaq.zabs[n - 1].muted)) {
reply = S(446); return false;
}
g_zba.highlight = (n == g_zba.highlight) ? 0 : n;
reply = g_zba.highlight ? S(447) + std::to_string(g_zba.highlight) : S(448);
return true;
}
if (sub == S(449)) {
const std::string kind = upper(a);
const bool all = kind == S(450);
const int index = std::atoi(b.c_str());
const std::string action = all ? b : parts.size() > 4 ? parts[4] : S(329);
bool checked = false;
if (!toggleWord(action, false, checked)) { reply = S(451); return false; }
bool found = false;
visitElements(g_zaq, g_zba, [&](const char* type, std::size_t n, const std::string&, bool& muted) {
if (all || (kind == type && index > 0 && n == static_cast<std::size_t>(index))) {
toggleWord(action, muted, muted); found = true;
}
});
if (!found && !all) { reply = S(452) + kind + S(16) + b; return false; }
if (g_zba.highlight > 0 && g_zba.highlight <= static_cast<int>(g_zaq.zabs.size()) &&
g_zaq.zabs[g_zba.highlight - 1].muted) g_zba.highlight = 0;
reply = all ? S(453) : kind + S(16) + b + S(454);
return true;
}
if (sub == S(455)) { if (!step(a, g_zba.zbi, 1, 99)) { reply = S(456); return false; } reply = S(457) + std::to_string(g_zba.zbi); return true; }
if (sub == S(458)) {
if (g_zaq.zbbs.empty()) { reply = S(459); return false; }
if (upper(a) == S(460)) {
if (!toggleWord(b, g_zba.autoZbb, g_zba.autoZbb)) { reply = S(461); return false; }
reply = g_zba.autoZbb ? S(462) : S(463);
return true;
}
const int n = std::atoi(a.c_str());
if (n < 1 || n > static_cast<int>(g_zaq.zbbs.size()) || (upper(b) != S(407) && upper(b) != S(408))) {
reply = S(464); return false;
}
const int pl = upper(b) == S(408) ? 2 : 1;
(pl == 2 ? g_zba.zan2 : g_zba.zan1) += g_zaq.zbbs[n - 1].zan;
capZan(g_zaq, g_zba);
g_zba.lastZbb = zbdName(g_zaq, g_zba, pl == 2 ? 2 : 1) + S(206) + std::to_string(g_zaq.zbbs[n - 1].zan) + S(207);
g_zba.zbbdAt = Clock::now();
reply = g_zba.lastZbb;
return true;
}
if (sub == S(465)) {
if (!g_zaq.pack.empty()) { reply = S(466); return false; }
if (iszam(g_zaq)) { reply = S(467); return false; }
const std::string what = upper(a), who = upper(b);
if (who != S(407) && who != S(408)) { reply = S(468); return false; }
auto& t = g_zba.tac[who == S(408) ? 1 : 0];
const std::string c3 = parts.size() > 4 ? upper(parts[4]) : S(19);
const std::string c4 = parts.size() > 5 ? upper(parts[5]) : S(19);
if (what == S(469)) {
const int slot = std::atoi(c3.c_str()) - 1;
if (slot < 0 || slot > 1) { reply = S(470); return false; }
int& card = t.card[slot];
if (c4 == S(372) || c4.empty()) card = card + 1 >= kZagCardCount ? -1 : card + 1;
else card = std::clamp(std::atoi(c4.c_str()) - 1, -1, kZagCardCount - 1);
if (t.slot == slot) t.pick = -1;
reply = card >= 0 ? std::string(kZagCards[card].name) : std::string(S(471));
return true;
}
if (what == S(472)) {
if (c3 == S(438)) { t.slot = t.pick = -1; reply = S(473); return true; }
const int slot = std::atoi(c3.c_str()) - 1, k = std::atoi(c4.c_str()) - 1;
if (slot < 0 || slot > 1 || k < 0 || k > 2 || t.card[slot] < 0) { reply = S(474); return false; }
t.slot = slot; t.pick = k;
reply = kZagCards[t.card[slot]].zags[k].name;
return true;
}
if (what == S(384)) {
if (t.slot < 0 || t.pick < 0 || t.card[t.slot] < 0) { reply = S(475); return false; }
const auto& tc = kZagCards[t.card[t.slot]].zags[t.pick];
(who == S(408) ? g_zba.zan2 : g_zba.zan1) += tc.zan;
t.done.push_back(tc.name);
g_zba.lastZbb = zbdName(g_zaq, g_zba, who == S(408) ? 2 : 1) + S(476) + tc.name + S(477) + std::to_string(tc.zan) + S(207);
g_zba.zbbdAt = Clock::now();
t.slot = t.pick = -1;
reply = g_zba.lastZbb;
return true;
}
reply = S(468);
return false;
}
if (sub == S(478)) {
int& v = upper(a) == S(408) ? g_zba.zao2 : g_zba.zao1;
if ((upper(a) != S(407) && upper(a) != S(408)) || !step(b, v, 0, 99)) { reply = S(479); return false; }
reply = S(480) + std::to_string(g_zba.zao1) + S(20) + std::to_string(g_zba.zao2);
return true;
}
if (sub == S(481)) {
const std::string k = upper(a);
if (k == S(327) || ((k == S(329) || k.empty()) && !g_zba.clockOn)) { g_zba.clockOn = true; g_zba.clockPaused = false; g_zba.clockSince = Clock::now(); }
else if (k == S(328) || k == S(329) || k.empty()) { bankClock(g_zba); g_zba.clockOn = false; }
else if (k == S(482)) { bankClock(g_zba); g_zba.clockPaused = !g_zba.clockPaused; g_zba.clockSince = Clock::now(); }
else if (k == S(483)) { g_zba.clock1 = g_zba.clock2 = 0; g_zba.clockSince = Clock::now(); }
else { reply = S(484); return false; }
reply = std::string(g_zba.clockOn ? S(485) : S(486)) + (g_zba.clockOn && g_zba.clockPaused ? S(487) : S(19));
return true;
}
if (sub == S(31)) {
const int n = std::atoi(a.c_str());
if (n < 1 || n > static_cast<int>(g_zaq.places.size())) { reply = S(488) + a; return false; }
if (g_zaq.places[n - 1].muted) { reply = S(489); return false; }
int& owner = g_zaq.places[n - 1].owner;
const std::string k = upper(b);
if (k == S(407)) owner = 1; else if (k == S(408)) owner = 2; else if (k == S(438)) owner = 0;
else if (k == S(372) || k.empty()) owner = (owner + 1) % 3;
else { reply = S(490); return false; }
reply = S(491) + a + (owner ? S(443) + std::to_string(owner) : S(444));
return true;
}
if (sub == S(492) || sub == S(493) || sub == S(374) || sub == S(33)) {
auto num = [&](std::size_t i) { return i < parts.size() ? std::atof(parts[i].c_str()) : 0.0; };
if (sub == S(33)) {
if (upper(a) != S(494)) { reply = S(495); return false; }
g_zba.measures.clear(); reply = S(496); return true;
}
Measure m;
m.kind = sub == S(492) ? S(497) : sub == S(493) ? S(225) : S(227);
m.a = {num(2), num(3)};
if (parts.size() < 4) { reply = sub + S(498); return false; }
if (sub == S(493)) {
if (parts.size() < 6) { reply = S(499); return false; }
m.b = {num(4), num(5)};
} else if (sub == S(374)) {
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
reply = m.kind + S(500);
return true;
}
if (sub == S(501)) {
const std::string who = upper(a);
if (who != S(407) && who != S(408)) { reply = S(502); return false; }
auto& sc = g_zba.sec[who == S(408) ? 1 : 0];
const std::string what = upper(b);
const std::string arg = parts.size() > 4 ? parts[4] : S(19);
if (what == S(503)) {
std::string name;
for (std::size_t i = 4; i < parts.size(); ++i) name += (name.empty() ? S(19) : S(16)) + upper(parts[i]);
if (name.empty()) { reply = S(504) + who + S(505); return false; }
if (sc.active.size() >= 4) { reply = S(506); return false; }
sc.active.push_back(name);
reply = who + S(507) + name;
return true;
}
if (what == S(458) || what == S(508)) {
const int n = std::atoi(arg.c_str());
if (n < 1 || n > static_cast<int>(sc.active.size())) { reply = S(509) + arg; return false; }
const std::string name = sc.active[static_cast<std::size_t>(n - 1)];
sc.active.erase(sc.active.begin() + (n - 1));
if (what == S(508)) { reply = who + S(510) + name; return true; }
const int zan = std::clamp(parts.size() > 5 ? std::atoi(parts[5].c_str()) : 0, 0, 100);
int& total = who == S(408) ? g_zba.zan2 : g_zba.zan1;
const int before = total;
total = std::min(zanCap(g_zaq), total + zan);
sc.zbbd.push_back({name, total - before});
g_zba.lastZbb = zbdName(g_zaq, g_zba, who == S(408) ? 2 : 1) + S(206) + name + S(477) + std::to_string(total - before);
g_zba.zbbdAt = Clock::now();
reply = g_zba.lastZbb;
return true;
}
if (what == S(494)) { sc.active.clear(); reply = who + S(511); return true; }
reply = S(502);
return false;
}
if (sub == S(512)) {
if (!toggleWord(a, g_zba.setup, g_zba.setup)) { reply = S(513); return false; }
reply = g_zba.setup ? S(514) : S(515);
return true;
}
if (sub == S(516)) {
if (parts.size() < 4) { reply = S(517); return false; }
Measure m; m.kind = S(223); m.a = {std::atof(a.c_str()), std::atof(b.c_str())}; m.radii = {9};
g_zba.measures.push_back(m);
if (g_zba.measures.size() > 8) g_zba.measures.erase(g_zba.measures.begin());
reply = S(518);
return true;
}
if (sub == S(519)) {
if (parts.size() < 4) {
reply = S(520) + (zaqDir() / S(15)).string() + S(413);
return false;
}
const std::string name = S(179) + a + S(521) + b + S(521) + (parts.size() > 4 ? parts[4] : S(175));
Zaq zaq;
if (!loadAndFit(name, zaq, reply)) return false;
adoptSystemColours(zaq, g_zba);
g_zaq = std::move(zaq);
g_zba.highlight = 0;
g_zba.measures.clear();
g_zba.awarded.clear(); g_zba.lastZbb.clear();
reply = S(522) + g_zaq.title;
return true;
}
if (sub == S(523)) {
if (a.empty()) { reply = S(524) + dirzam(S(181)).string() + S(413); return false; }
if (!iszam(g_zaq)) { reply = S(525); return false; }
const std::string next = upper(a) == S(328) ? S(19) : a;
Zaq zaq;
const std::string keep = g_zba.layout;
g_zba.layout = next;
if (!loadAndFit(g_zaq.name, zaq, reply)) { g_zba.layout = keep; return false; }
if (!next.empty() && zaq.zas.empty()) { g_zba.layout = keep; reply = S(526) + next; return false; }
retainZaqState(zaq, g_zaq);
g_zaq = std::move(zaq);
reply = next.empty() ? S(527) : S(528) + next;
return true;
}
if (sub == S(529)) {
const std::string k = upper(a);
const int count = zapCount(g_zaq);
if (k == S(372) || k.empty()) {
if (g_zba.over) { reply = S(530); return false; }
if (g_zba.zap + 1 >= count) advanceZbf(g_zaq, g_zba);
else ++g_zba.zap;
} else if (k == S(373) || k == S(531)) {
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
reply = iszam(g_zaq) ? S(532)
: S(533);
return false;
}
g_zba.zap = found;
}
reply = g_zba.over ? std::string(S(208)) : std::string(zapAt(g_zaq, g_zba.zap).name);
return true;
}
if (sub == S(534)) {
const std::string k = upper(a);
if (k == S(407) || k == S(408)) { bankClock(g_zba); g_zba.zbf = k == S(408) ? 2 : 1; g_zba.zap = 0; }
else if (k == S(372) || k.empty()) {
if (g_zba.over) { reply = S(530); return false; }
advanceZbf(g_zaq, g_zba);
}
else { reply = S(535); return false; }
reply = g_zba.over ? std::string(S(536)) : S(457) + std::to_string(g_zba.zbi) + S(443) + std::to_string(g_zba.zbf);
return true;
}
if (sub == S(537)) {
int& v = upper(a) == S(408) ? g_zba.zan2 : g_zba.zan1;
if ((upper(a) != S(407) && upper(a) != S(408)) || !step(b, v, 0, zanCap(g_zaq))) { reply = S(538); return false; }
reply = S(539) + std::to_string(g_zba.zan1) + S(20) + std::to_string(g_zba.zan2);
return true;
}
if (sub == S(540)) {
const std::string k = upper(a);
bool* layer = k == S(541) ? &g_zba.showZads : k == S(25) ? &g_zba.showZac
: k == S(27) ? &g_zba.showZas : k == S(542) ? &g_zba.showPlaces
: k == S(543) ? &g_zba.showZabs : k == S(544) ? &g_zba.showStrip
: k == S(545) || k == S(546) ? &g_zba.showGuides
: k == S(547) ? &g_zba.showLabels : k == S(198) ? &g_zba.showEdge : nullptr;
if (k == S(450) || k == S(438)) {
const bool on = k == S(450);
g_zba.showGuides = g_zba.showZads = g_zba.showZac = g_zba.showZas = on;
g_zba.showPlaces = g_zba.showZabs = g_zba.showStrip = on;
reply = on ? S(548) : S(549);
return true;
}
if (!layer || !toggleWord(b, *layer, *layer)) { reply = S(550); return false; }
reply = k + (*layer ? S(551) : S(552));
return true;
}
if (sub == S(553)) { if (!toggleWord(a, g_zba.calibrate, g_zba.calibrate)) { reply = S(554); return false; } reply = g_zba.calibrate ? S(555) : S(556); return true; }
if (sub == S(557)) { if (!toggleWord(a, g_zba.animate, g_zba.animate)) { reply = S(558); return false; } reply = g_zba.animate ? S(559) : S(560); return true; }
if (sub == S(561)) {
const int frames = std::clamp(a.empty() ? 30 : std::atoi(a.c_str()), 1, 600);
g_mutex.unlock();
std::vector<std::uint8_t> buf(1920u * 1080u * 4u);
const auto start = Clock::now();
for (int i = 0; i < frames; ++i) render(buf.data(), 1920, 1080, i / 60.0);
const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count() / frames;
g_mutex.lock();
char text[64];
std::snprintf(text, sizeof(text), S(562), ms, frames);
reply = text;
return true;
}
if (sub == S(563)) {
const std::string k = upper(a);
static const char* kinds[] = {S(438), S(564), S(565), S(566), S(567), S(568), S(569)};
if (k == S(330) || k == S(175)) {
g_zba.groundLevel = std::clamp(g_zba.groundLevel + (k == S(330) ? 0.15 : -0.15), 0.1, 1.5);
reply = S(570) + std::to_string(static_cast<int>(std::lround(g_zba.groundLevel * 100))) + S(571);
return true;
}
if (k == S(328)) { g_zba.ground = S(9); reply = S(572); return true; }
for (const char* kind : kinds) {
if (k == kind) {
std::string lower(kind);
for (auto& ch : lower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
g_zba.ground = lower;
reply = S(573) + lower;
return true;
}
}
reply = S(574);
return false;
}
if (sub == S(575)) {
const std::string k = upper(a);
const int st = k == S(576) ? 0 : k == S(577) ? 1 : k == S(578) ? 2 : k == S(372) ? (g_zba.style + 1) % 3 : -1;
if (st < 0) { reply = S(579); return false; }
g_zba.style = st;
reply = st == 0 ? S(580) : st == 1 ? S(581) : S(582);
return true;
}
if (sub == S(583) || sub == S(584)) {
double& v = sub == S(583) ? g_zba.speed : g_zba.bright;
const double lo = sub == S(583) ? 0.0 : 0.1, hi = sub == S(583) ? 3.0 : 1.0;
if (a == S(330)) v = std::min(hi, v + (sub == S(583) ? 0.25 : 0.1));
else if (a == S(175)) v = std::max(lo, v - (sub == S(583) ? 0.25 : 0.1));
else if (!a.empty() && (std::isdigit(static_cast<unsigned char>(a[0])) || a[0] == '.')) v = std::clamp(std::atof(a.c_str()) / 100.0, lo, hi);
else { reply = sub + S(585); return false; }
reply = (sub == S(583) ? S(586) : S(587)) + std::to_string(static_cast<int>(std::lround(v * 100))) + S(571);
return true;
}
if (sub == S(588) || sub == S(589)) {
const std::string k = upper(a);
Rgb* target = k == S(407) ? &g_zba.c1 : k == S(408) ? &g_zba.c2 : k == S(445) ? &g_zba.hl : k == S(31) ? &g_zba.place : nullptr;
unsigned int r = 0, g = 0, bl = 0;
if (!target || b.size() != 7 || b[0] != '#' || std::sscanf(b.c_str() + 1, S(590), &r, &g, &bl) != 3) {
reply = S(591); return false;
}
*target = {static_cast<int>(r), static_cast<int>(g), static_cast<int>(bl)};
reply = S(592) + k + S(16) + b;
return true;
}
if (sub == S(483)) {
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
reply = S(593);
return true;
}
reply = S(594);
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
std::string sec = S(595) + pl.title;
add(sec, 0, S(596), S(597));
add(sec, 0, S(209) + std::to_string(g.zbi), S(19));
add(sec, 0, S(598), S(599));
add(sec, 1, (g.zbf == 2 ? pl.p2 : pl.p1) + S(600), S(19));
add(sec, 1, S(601), S(602), true);
add(sec, 4, S(603), S(604));
add(sec, 4, g.over ? std::string(S(208)) : std::string(zapAt(pl, g.zap).name), S(19));
add(sec, 4, S(605), S(606), true);
add(sec, 2, a + S(607), S(608));
add(sec, 2, a + S(16) + std::to_string(g.zan1), S(19));
add(sec, 2, a + S(477), S(609));
add(sec, 3, d + S(607), S(610));
add(sec, 3, d + S(16) + std::to_string(g.zan2), S(19));
add(sec, 3, d + S(477), S(611));
sec = S(612);
for (std::size_t i = 0; i < pl.zabs.size(); ++i) {
const auto& o = pl.zabs[i];
const std::string n = std::to_string(i + 1);
const std::string who = o.owner == 1 ? pl.p1 : o.owner == 2 ? pl.p2 : S(175);
add(sec, static_cast<int>(i), o.label + S(613) + (o.kind.empty() ? std::string() : o.kind + S(613)) + who,
o.muted ? S(19) : S(614) + n + S(615), !o.muted && o.owner != 0);
add(sec, static_cast<int>(i), o.muted ? S(616) : g.highlight == static_cast<int>(i) + 1 ? S(617) : S(618), o.muted ? S(19) : S(619) + n,
g.highlight == static_cast<int>(i) + 1);
}
sec = S(620);
int elementRow = 0;
visitElements(pl, g, [&](const char* kind, std::size_t index, const std::string& label, bool muted) {
add(sec, elementRow++, (muted ? S(621) : S(622)) + label,
S(623) + std::string(kind) + S(16) + std::to_string(index) + S(624), muted);
});
add(sec, elementRow, S(625), S(626));
sec = S(627);
add(sec, 0, a + S(628), S(629));
add(sec, 0, a + S(16) + std::to_string(g.zao1), S(19));
add(sec, 0, a + S(630), S(631));
add(sec, 1, d + S(628), S(632));
add(sec, 1, d + S(16) + std::to_string(g.zao2), S(19));
add(sec, 1, d + S(630), S(633));
add(sec, 2, g.clockOn ? S(634) : S(635), S(636), g.clockOn);
add(sec, 2, g.clockPaused ? S(637) : S(482), S(638), g.clockOn && !g.clockPaused);
add(sec, 2, S(639), S(640));
if (g.clockOn) add(sec, 3, a + S(16) + clockText(clockSeconds(g, 1)) + S(212) + d + S(16) + clockText(clockSeconds(g, 2)), S(19));
if (!pl.places.empty()) {
sec = S(641);
for (std::size_t i = 0; i < pl.places.size(); ++i) {
const auto& p = pl.places[i];
const std::string who = p.owner == 1 ? pl.p1 : p.owner == 2 ? pl.p2 : S(175);
add(sec, static_cast<int>(i), std::to_string(i + 1) + S(613) + p.label + S(613) + who,
p.muted ? S(19) : S(642) + std::to_string(i + 1) + S(615), !p.muted && p.owner != 0);
}
}
if (!g.measures.empty()) {
sec = S(643);
add(sec, 0, std::to_string(g.measures.size()) + S(644), S(19));
add(sec, 0, S(494), S(645));
}
sec = S(646);
if (pl.zbbs.empty()) add(sec, 0, S(647), S(19));
else add(sec, 0, g.autoZbb ? S(648) : S(649), S(650), g.autoZbb);
for (std::size_t i = 0; i < pl.zbbs.size(); ++i) {
const auto& sc = pl.zbbs[i];
if (sc.rule != S(651)) continue;
add(sec, 1 + static_cast<int>(i), sc.text, S(19));
add(sec, 1 + static_cast<int>(i), a + S(477) + std::to_string(sc.zan), S(652) + std::to_string(i + 1) + S(653));
add(sec, 1 + static_cast<int>(i), d + S(477) + std::to_string(sc.zan), S(652) + std::to_string(i + 1) + S(654));
}
for (int who = 0; pl.pack.empty() && !iszam(pl) && who < 2; ++who) {
const auto& t = g.tac[who];
const std::string P = who ? S(408) : S(407), name = who ? pl.p2 : pl.p1;
sec = S(655) + name + S(656) + std::to_string(t.done.size()) + S(657);
for (int slot = 0; slot < 2; ++slot) {
const int cd = t.card[slot];
add(sec, slot * 2, S(658) + std::to_string(slot + 1) + S(332) + (cd >= 0 ? kZagCards[cd].name : S(438)),
S(659) + P + S(16) + std::to_string(slot + 1) + S(615));
if (cd >= 0)
for (int k = 0; k < 3; ++k)
add(sec, slot * 2 + 1, kZagCards[cd].zags[k].name, S(660) + P + S(16) + std::to_string(slot + 1) + S(16) + std::to_string(k + 1),
t.slot == slot && t.pick == k);
}
if (t.slot >= 0 && t.pick >= 0 && t.card[t.slot] >= 0) {
const auto& tc = kZagCards[t.card[t.slot]].zags[t.pick];
add(sec, 5, std::string(tc.type) + S(477) + std::to_string(tc.zan), S(19));
add(sec, 5, S(661), S(662) + P, true);
add(sec, 5, S(494), S(660) + P + S(663));
}
}
for (int who = 0; iszam(pl) && who < 2; ++who) {
const auto& sc = g.sec[who];
const std::string P = who ? S(408) : S(407), name = who ? pl.p2 : pl.p1;
sec = S(664) + name + S(665);
if (sc.active.empty()) add(sec, 0, S(666), S(19));
for (std::size_t i = 0; i < sc.active.size(); ++i) {
const std::string n = std::to_string(i + 1);
add(sec, static_cast<int>(i), sc.active[i], S(19));
for (int zan : {2, 3, 5})
add(sec, static_cast<int>(i), S(330) + std::to_string(zan), S(667) + P + S(668) + n + S(16) + std::to_string(zan));
add(sec, static_cast<int>(i), S(508), S(667) + P + S(669) + n);
}
}
sec = S(670);
add(sec, 0, S(541), S(671), g.showZads);
add(sec, 0, S(27), S(672), g.showZas);
add(sec, 0, S(542), S(673), g.showPlaces);
add(sec, 1, S(543), S(674), g.showZabs);
add(sec, 1, S(675), S(676), g.showStrip);
add(sec, 1, S(547), S(677), g.showLabels);
add(sec, 2, S(557), S(678), g.animate);
add(sec, 3, S(679), S(680), g.showEdge);
add(sec, 3, S(681), S(682), g.showGuides);
add(sec, 3, S(25), S(683), g.showZac);
add(sec, 2, S(553), S(684), g.calibrate);
add(sec, 2, S(685), S(686));
sec = S(563);
const char* grounds[] = {S(9), S(188), S(189), S(190), S(191), S(192), S(193)};
for (int i = 0; i < 7; ++i) {
std::string label = i == 0 ? S(687) : upper(grounds[i]);
add(sec, i / 4, label, std::string(S(688)) + (i == 0 ? S(328) : upper(grounds[i])), g.ground == grounds[i]);
}
add(sec, 1, S(689), S(690));
add(sec, 2, S(691), S(692));
sec = S(402);
{
const Projectors& pj = g_projectors;
char zbh[16];
std::snprintf(zbh, sizeof(zbh), S(229), pj.overlap);
add(sec, 0, S(353), S(693), !pj.two);
add(sec, 0, S(354), S(694), pj.two);
add(sec, 1, S(695), S(696), pj.sideBySide);
add(sec, 1, S(697), S(698), !pj.sideBySide);
add(sec, 2, std::string(pj.sideBySide ? S(699) : S(700)) + S(701) + std::to_string(pj.first), S(702));
add(sec, 2, std::string(pj.sideBySide ? S(703) : S(357)) + S(701) + std::to_string(pj.second), S(704));
add(sec, 3, S(705), S(706));
add(sec, 3, std::string(S(707)) + zbh, S(19));
add(sec, 3, S(708), S(709));
const LineUp& lu = g_lineup;
if (lu.step == 0) {
add(sec, 4, S(710), S(711));
} else {
static const char* kSteps[] = {S(19), S(712), S(713), S(714), S(715)};
add(sec, 4, std::string(S(716)) + kSteps[std::clamp(lu.step, 0, 4)], S(19));
add(sec, 5, S(717), S(718));
add(sec, 5, S(719), S(720));
add(sec, 5, S(384), S(721), true);
}
}
sec = S(722);
{
const int n = phonesNow(g_join);
add(sec, 0, g_join.on ? S(723) : S(724), S(725), g_join.on);
add(sec, 0, n == 1 ? std::string(S(726)) : std::to_string(n) + S(727), S(19));
}
sec = S(728);
add(sec, 0, S(576), S(729), g.style == 0);
add(sec, 0, S(577), S(730), g.style == 1);
add(sec, 0, S(578), S(731), g.style == 2);
add(sec, 1, S(732), S(733));
add(sec, 1, S(734) + std::to_string(static_cast<int>(std::lround(g.speed * 100))) + S(571), S(19));
add(sec, 1, S(735), S(736));
add(sec, 2, S(737), S(738));
add(sec, 2, S(739) + std::to_string(static_cast<int>(std::lround(g.bright * 100))) + S(571), S(19));
add(sec, 2, S(740), S(741));
add(sec, 3, S(742), S(743), g.speed == 0.0);
add(sec, 3, S(744), S(745), g.speed == 1.0);
sec = S(746);
add(sec, 0, S(747), pl.pack.empty() ? S(748) : S(19), pl.pack.empty() && g.zbe60);
add(sec, 0, S(749), pl.pack.empty() ? S(750) : S(19), pl.pack.empty() && !g.zbe60);
int row = 1;
for (const auto& b : zaqCatalog()) if (b.pack.empty() && b.system != S(15))
add(sec, row++, b.title, std::string(S(751)) + b.slug, pl.name == b.slug);
sec = S(752);
row = 0;
for (const auto& b : zaqCatalog()) if (b.system == S(15))
add(sec, row++, b.title, std::string(S(751)) + b.slug, pl.name == b.slug);
for (const auto& b : zaqCatalog()) if (!b.pack.empty()) {
const std::string group = S(753) + b.pack;
if (sec != group) { sec = group; row = 0; }
add(sec, row++, b.title, std::string(S(751)) + b.slug, pl.name == b.slug);
}
return out;
}
std::string phonePage() {
return
S(754)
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
if (const char* script = std::getenv(S(755))) {
std::istringstream in(script);
std::string one;
while (std::getline(in, one, ';')) {
std::istringstream words(one);
std::vector<std::string> parts {S(756)};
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
S(757)
) : std::string();
}});
const Registration kSeal(deckboy::extras::Seal {"b", [](const std::array<std::uint8_t, 32>& key) {
if (openText(key) != 1) return;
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
deckboy::extras::renameGenerator("plinth", S(758));
}});
}
