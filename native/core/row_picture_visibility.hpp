#pragma once

#include <cstdint>

namespace deckboy::core {

// Only the picture work, not the row layout, is conditional on intersection.
// Rect has integer x/y/w/h (SDL_Rect in the desk). A null clip is the flying
// row pass, which draws over the whole desk rather than inside the playlist.
template <class Rect>
constexpr bool rowPictureShouldDraw(bool enabled, const Rect& thumb,
                                    const Rect* listClip) noexcept {
  // Keep the existing thumbnail minimum, independent of clipping.
  if (!enabled || thumb.w <= 8 || thumb.h <= 6) return false;
  if (!listClip) return true;
  const Rect& clip = *listClip;
  if (clip.w <= 0 || clip.h <= 0) return false;
  // Half-open rectangles: touching edges share no pixels. Widen before
  // addition so even a malformed extreme coordinate cannot overflow.
  const auto right = [](const Rect& r) {
    return static_cast<std::int64_t>(r.x) + r.w;
  };
  const auto bottom = [](const Rect& r) {
    return static_cast<std::int64_t>(r.y) + r.h;
  };
  return thumb.x < right(clip) && clip.x < right(thumb) &&
         thumb.y < bottom(clip) && clip.y < bottom(thumb);
}

} // namespace deckboy::core
