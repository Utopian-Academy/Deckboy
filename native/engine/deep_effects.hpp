// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// The effects only the processor draws, on an HDR picture, kept HDR: the same
// code as for SDR (core/cue_effects_sampled.hpp), on floats in deep bytes (255
// is SDR white, 1351 is 10000 nits). In a file of its own because each of them
// is made a second time here. The graphics card's effects have their HDR
// version in gpu_effects_deep.hpp; gpu::runGpuEffectsHdr puts the two together.
#pragma once

#include "core/cue_effects.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace deckboy::gpu {
struct HdrLook;
}

namespace deckboy::deepfx {

// Whether `kind` is one of them.
bool draws(effects::CueEffectKind kind);

// Linear light in half floats (RGBA, 1.0 = SDR white, BT.709 primaries; wide
// colours below 0) to deep bytes, and back.
void fromLight(const std::uint16_t* half, std::size_t pixels, std::vector<float>& deep);
// The same from rows `rowHalves` apart.
void fromLight(const std::uint16_t* half, int w, int h, std::size_t rowHalves, std::vector<float>& deep);
void toLight(const std::vector<float>& deep, std::vector<std::uint16_t>& half);
std::uint16_t halfOf(float v);
float floatOf(std::uint16_t half);

// The cue's own colour controls and key, as gradeMain (gpu_effects_deep.hpp).
void grade(std::vector<float>& deep, const gpu::HdrLook& look);

// One effect. `state` is its own slot: what an SDR picture of the same cue
// keeps is not in it.
void apply(std::vector<float>& deep, const effects::CueEffect& fx, const effects::CueEffectContext& ctx,
           std::vector<std::uint8_t>* state);

// A text mode for HDR out of the SDR one: `draw` gets the picture up to SDR
// white, and each cell its own colour back, highlights and all.
// `ownColour`: the letters are drawn in the picture's colours.
void textMode(float* deep, int w, int h, int cols, bool ownColour,
              const std::function<void(std::uint8_t*, int, int)>& draw);

}  // namespace deckboy::deepfx
