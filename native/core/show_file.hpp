// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "core/types.hpp"
#include <string>
#include <vector>

namespace deckboy::showfile {
// Same contract as the desk: save writes the supplied project; load applies
// legacy migrations and normalization (and supplies defaults for missing files).
// Call serially on the consumer's main thread, as the desk does.
bool save(const std::string& path, const Project& project);
Project load(const std::string& path);
// Canonical saved project records in memory, without saving or changing files.
std::string serializedProject(const Project& project);
// This computer's own settings (theme, language, sounds...): which keys, their
// lines as the desk-settings file holds them, and laying such lines over a show.
std::vector<std::string> deskSettingKeys();
std::string deskSettingLines(const Project& project);
void applyDeskSettingLines(Project& project, const std::string& lines);
}
