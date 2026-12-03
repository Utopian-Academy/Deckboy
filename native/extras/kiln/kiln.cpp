// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// Generated. Do not edit.
#include "kiln_data.inc"
#include "core/private_extras.hpp"
#include "core/i18n.hpp"
#include "extras/kiln/kiln.hpp"
#include <array>
#include <map>
#include <sstream>
#include <string>
#include <vector>
namespace {
const deckboy::extras::Registration kSeal(deckboy::extras::Seal {"l", [](const std::array<std::uint8_t, 32>& key) {
if (openText(key) != 1) return;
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
}
namespace deckboy::extras::kiln {
bool isOpen() { return textOpen(); }
const char* text(Text which) {
if (!textOpen()) return "";
switch (which) {
case Text::Label: return S(0);
case Text::Found: return S(1);
case Text::FoundPocket: return S(2);
}
return "";
}
}
