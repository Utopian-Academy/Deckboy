// SPDX-License-Identifier: GPL-3.0-or-later
// Display-only localization for static portable ISF/matte/bundle reasons.
// Machine response strings, file names, relative paths and raw compiler/OS
// diagnostics never go through this mapping in the engine or remote protocol.
#pragma once
#include "core/i18n.hpp"
#include <string>
#include <string_view>

namespace deckboy::core::asset_ui {
#define ASSET_UI_REASON(s) s,
inline constexpr std::string_view reasons[] = {
  ASSET_UI_REASON("asset belongs to another project or has a stale URI binding")
  ASSET_UI_REASON("asset changed while reading")
  ASSET_UI_REASON("asset could not be read")
  ASSET_UI_REASON("asset destination collision")
  ASSET_UI_REASON("asset folder unavailable")
  ASSET_UI_REASON("asset is not a regular file")
  ASSET_UI_REASON("asset path cannot be made absolute")
  ASSET_UI_REASON("bundle asset stage already used")
  ASSET_UI_REASON("bundle destination folder is unavailable")
  ASSET_UI_REASON("bundle destination has too many sibling entries")
  ASSET_UI_REASON("bundle destination is the live show")
  ASSET_UI_REASON("cannot inspect bundle destination folder")
  ASSET_UI_REASON("cannot read staged shader")
  ASSET_UI_REASON("could not create asset folder")
  ASSET_UI_REASON("could not create staged asset")
  ASSET_UI_REASON("could not reserve asset group")
  ASSET_UI_REASON("could not reserve bundle asset directory")
  ASSET_UI_REASON("could not stage shader/matte bundle assets")
  ASSET_UI_REASON("live matte asset budget exceeded (including undo and held TAKEs)")
  ASSET_UI_REASON("matte asset count budget exceeded")
  ASSET_UI_REASON("matte file could not be prepared")
  ASSET_UI_REASON("matte file is missing")
  ASSET_UI_REASON("matte filename is not portable")
  ASSET_UI_REASON("matte is not prepared for this source; reload before bundling")
  ASSET_UI_REASON("matte must be PNG/JPEG or an ISF shader")
  ASSET_UI_REASON("matte path cannot be resolved")
  ASSET_UI_REASON("matte shader cannot use audioFFT yet")
  ASSET_UI_REASON("matte shader exceeds 32 MiB asset budget")
  ASSET_UI_REASON("no unused bundle asset directory")
  ASSET_UI_REASON("prepared matte differs from disk; reload before bundling")
  ASSET_UI_REASON("shader bundle decoded asset budget exceeded")
  ASSET_UI_REASON("shader or matte asset path cannot be resolved")
  ASSET_UI_REASON("shader unavailable")
  ASSET_UI_REASON("shader/matte bundle asset count budget exceeded")
  ASSET_UI_REASON("shader/matte bundle byte budget exceeded or file unreadable")
  ASSET_UI_REASON("staged asset URI is not portable")
  ASSET_UI_REASON("staged asset failed destination binding")
  ASSET_UI_REASON("staged asset write failed")
  ASSET_UI_REASON("staged shader changed while reading")
  ASSET_UI_REASON("staged shader could not compile")
  ASSET_UI_REASON("staged shader imports changed")
  ASSET_UI_REASON("staged shader source exceeds limit")
  ASSET_UI_REASON("staged shader/import manifest differs")
  ASSET_UI_REASON("cannot read shader")
  ASSET_UI_REASON("cannot resolve project folder")
  ASSET_UI_REASON("cannot resolve project-relative shader")
  ASSET_UI_REASON("cannot resolve shader folder")
  ASSET_UI_REASON("could not inspect shader assets")
  ASSET_UI_REASON("cue has no shader path")
  ASSET_UI_REASON("imported image collides with shader filename")
  ASSET_UI_REASON("invalid project-relative shader path")
  ASSET_UI_REASON("project shader is missing or outside project folder")
  ASSET_UI_REASON("project shader's asset folder is outside project folder")
  ASSET_UI_REASON("project-relative shader must be resolved by opening its show")
  ASSET_UI_REASON("shader changed while reading")
  ASSET_UI_REASON("shader filename is not portable")
  ASSET_UI_REASON("shader is not a regular file")
  ASSET_UI_REASON("shader is unreadable or exceeds the source limit")
  ASSET_UI_REASON("matte asset budget exceeded")
  ASSET_UI_REASON("matte asset memory budget exceeded")
  ASSET_UI_REASON("matte file path cannot be resolved")
  ASSET_UI_REASON("select an incoming cue first")
  ASSET_UI_REASON("not loaded")
  ASSET_UI_REASON("unavailable")
};
#undef ASSET_UI_REASON

struct Detail { std::string_view prefix, key; };
#define ASSET_UI_DETAIL(prefix,key) {prefix,key},
inline constexpr Detail details[] = {
  ASSET_UI_DETAIL("case-insensitive asset destination collision: ", "case-insensitive asset destination collision: {1}")
  ASSET_UI_DETAIL("imported image escapes shader folder: ", "imported image escapes shader folder: {1}")
  ASSET_UI_DETAIL("imported image path is not portable: ", "imported image path is not portable: {1}")
};
#undef ASSET_UI_DETAIL

inline std::string reasonForDisplay(const std::string& raw) {
  // Cyphers are already applied by the existing painting helpers, not here.
  if (i18n::activeIsCypher()) return raw;
  for (const auto& key:reasons)
    if (raw == key) return i18n::translate(std::string(key));
  for (const auto& d:details)
    if (raw.starts_with(d.prefix) && raw.size() > d.prefix.size())
      return i18n::format(std::string(d.key), {raw.substr(d.prefix.size())});
  // Unrecognized raw compiler/OS or path details are diagnostics, not prose.
  return raw;
}
} // namespace deckboy::core::asset_ui
