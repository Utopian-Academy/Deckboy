// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// Generated. Do not edit.
#include "tide_data.inc"
#include "extras/tide/tide.hpp"
#include "core/i18n.hpp"
#include <array>
#include <cstdint>
#include <map>
#include <sstream>
#include <string>
#include <vector>
namespace {
const std::array<std::uint8_t, 32> kKey {{90,149,82,252,105,216,151,236,221,88,74,235,119,229,147,140,95,10,69,156,167,100,201,96,161,110,212,91,123,206,36,244}};
struct Tale { const char* line; const char* punch; };
const Tale kTales[] = {
{S(0), nullptr},
{S(1), nullptr},
{S(2), nullptr},
{S(3), nullptr},
{S(4), nullptr},
{S(5), nullptr},
{S(6), nullptr},
{S(7), nullptr},
{S(8), nullptr},
{S(9), S(10)},
{S(11), nullptr},
{S(12), nullptr},
};
}
namespace deckboy::extras::tide {
void open() {
if (openText(kKey) != 1) return;
std::map<std::string, std::vector<std::pair<std::string, std::string>>> lines;
std::istringstream in(langText());
std::string one;
while (std::getline(in, one)) {
const auto a = one.find('	');
const auto b = a == std::string::npos ? a : one.find('	', a + 1);
if (b == std::string::npos) continue;
lines[one.substr(0, a)].emplace_back(one.substr(a + 1, b - a - 1), one.substr(b + 1));
}
for (const auto& [code, list] : lines) deckboy::core::i18n::addLines(code, list);
}
bool isOpen() { return textOpen(); }
int count() { return static_cast<int>(sizeof(kTales) / sizeof(kTales[0])); }
const char* line(int i) { return textOpen() && i >= 0 && i < count() ? kTales[i].line : ""; }
const char* punch(int i) { return textOpen() && i >= 0 && i < count() ? kTales[i].punch : nullptr; }
const char* notice() { return textOpen() ? S(13) : ""; }
}
