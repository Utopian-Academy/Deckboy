// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// Generated. Do not edit.
#include "nook_data.inc"
#include "core/private_extras.hpp"
#include "core/i18n.hpp"
#include "core/paths.hpp"
#include "core/sdl_compat.hpp"
#include "core/sha256.hpp"
#include "extras/nook/nook.hpp"
#include <array>
#include <cstring>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
namespace {
struct Item {
const char* name;
double seconds;
bool chip;
int pages;
const char* file;
};
const Item kItems[] = {
{S(0), 83.1, false, 6, S(1)},
{S(2), 26.5, false, 1, S(3)},
{S(4), 113.5, false, 2, S(5)},
{S(6), 3.1, true, 1, S(7)},
};
constexpr int kCount = static_cast<int>(sizeof(kItems) / sizeof(kItems[0]));
std::mutex& guard() {
static std::mutex* m = new std::mutex();
return *m;
}
std::array<std::uint8_t, 32> g_key {};
bool g_haveKey = false;
bool g_tried = false;
std::vector<std::uint8_t> g_plain;
std::map<std::string, std::pair<std::size_t, std::size_t>> g_entries;
const deckboy::extras::Registration kSeal(deckboy::extras::Seal {"m", [](const std::array<std::uint8_t, 32>& key) {
if (openText(key) != 1) return;
{
std::lock_guard<std::mutex> lock(guard());
g_key = key;
g_haveKey = true;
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
}});
bool loadLocked() {
if (!g_plain.empty()) return true;
if (g_tried || !g_haveKey) return false;
g_tried = true;
const std::string onDisk = (deckboy::core::Paths::dataDir() / S(8) / S(9)).string();
std::size_t size = 0;
void* raw = SDL_LoadFile(onDisk.c_str(), &size);
if (!raw) raw = SDL_LoadFile(S(10), &size);
if (!raw) return false;
std::vector<std::uint8_t> bytes(static_cast<std::uint8_t*>(raw), static_cast<std::uint8_t*>(raw) + size);
SDL_free(raw);
if (bytes.size() < 48) return false;
std::vector<std::uint8_t> plain(bytes.begin() + 40, bytes.end());
deckboy::core::sha256Keystream(g_key, bytes.data(), 8, plain.data(), plain.size());
const auto check = deckboy::core::Sha256::of(std::string(reinterpret_cast<const char*>(plain.data()), plain.size()));
if (std::memcmp(check.data(), bytes.data() + 8, 32) != 0) return false;
if (plain.size() < 8 || std::memcmp(plain.data(), S(11), 4) != 0) return false;
std::uint32_t count = 0;
std::memcpy(&count, plain.data() + 4, 4);
std::size_t at = 8;
for (std::uint32_t i = 0; i < count; ++i) {
if (at + 2 > plain.size()) return false;
std::uint16_t nameLength = 0;
std::memcpy(&nameLength, plain.data() + at, 2);
at += 2;
if (at + nameLength + 4 > plain.size()) return false;
std::string name(reinterpret_cast<const char*>(plain.data() + at), nameLength);
at += nameLength;
std::uint32_t length = 0;
std::memcpy(&length, plain.data() + at, 4);
at += 4;
if (at + length > plain.size()) return false;
g_entries[name] = {at, length};
at += length;
}
g_plain = std::move(plain);
return true;
}
bool entry(const std::string& name, std::vector<std::uint8_t>& out) {
std::lock_guard<std::mutex> lock(guard());
if (!loadLocked()) return false;
const auto found = g_entries.find(name);
if (found == g_entries.end()) return false;
out.assign(g_plain.begin() + static_cast<std::ptrdiff_t>(found->second.first),
g_plain.begin() + static_cast<std::ptrdiff_t>(found->second.first + found->second.second));
return true;
}
bool valid(int item) { return textOpen() && item >= 0 && item < kCount; }
}
namespace deckboy::extras::nook {
bool isOpen() { return textOpen(); }
const char* text(Text which) {
if (!textOpen()) return "";
switch (which) {
case Text::Title: return S(12);
case Text::Play: return S(13);
case Text::Stop: return S(14);
case Text::Show: return S(15);
case Text::Save: return S(16);
case Text::Close: return S(17);
case Text::Back: return S(18);
case Text::Page: return S(19);
case Text::Saved: return S(20);
case Text::NotSaved: return S(21);
case Text::Opening: return S(22);
case Text::SavedPhone: return S(23);
}
return "";
}
int count() { return textOpen() ? kCount : 0; }
const char* name(int item) { return valid(item) ? kItems[item].name : ""; }
double seconds(int item) { return valid(item) ? kItems[item].seconds : 0.0; }
bool chip(int item) { return valid(item) && kItems[item].chip; }
int pages(int item) { return valid(item) ? kItems[item].pages : 0; }
const char* fileName(int item) { return valid(item) ? kItems[item].file : ""; }
bool sound(int item, std::vector<std::uint8_t>& out) {
return valid(item) && !kItems[item].chip && entry(S(24) + std::to_string(item), out);
}
bool page(int item, int n, std::vector<std::uint8_t>& out) {
return valid(item) && n >= 0 && n < kItems[item].pages &&
entry(S(25) + std::to_string(item) + S(26) + std::to_string(n + 1), out);
}
bool document(int item, std::vector<std::uint8_t>& out) {
return valid(item) && entry(S(27) + std::to_string(item), out);
}
}
