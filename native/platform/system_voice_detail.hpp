// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once
#include <string>
#include <vector>
// Implementation helpers shared with the Objective-C++ backend; not public API.
namespace deckboy::platform::system_voice_detail {
bool resample(const std::vector<float>& input, double sourceRate, int rate,
              std::vector<float>& output, std::string& why);
bool validRequest(const std::string& id, const std::string& text, int rate,
                  std::vector<float>& samples, std::string& why);
}
