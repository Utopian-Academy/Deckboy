// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// Original standalone Shadertoy-style Image test, no imported content.
void mainImage(out vec4 col, in vec2 pos) {
  if (iTime < 0.0 || iTimeDelta < 0.0 || iFrame < 0 || iFrameRate < 0.0 || iDate.y < 1.0) {
    col = vec4(1.0, 0.0, 1.0, 1.0);
  } else if (pos.x < 1.0) {
    col = vec4(1.0, 0.0, 0.0, 1.0);
  } else if (pos.y > iResolution.y * 0.5) {
    col = vec4(0.0, 1.0, 0.0, 1.0);
  } else {
    col = vec4(0.0, 0.0, 1.0, 1.0);
  }
}
