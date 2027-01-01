// SPDX-License-Identifier: GPL-3.0-or-later
// Every operator-visible phrase is registered here for Deckboy's TSV audit.
// Brand, key labels, command switches and OS diagnostics are not rewritten.
#pragma once
#include "core/i18n.hpp"
#include <array>
#include <string>
#include <string_view>

namespace deckboy::pixellandia {
#define PIXELLANDIA_UI_KEYS(PX_KEY) \
 PX_KEY(Subtitle, "The Shifting Realms") \
 PX_KEY(Preview, "private preview") \
 PX_KEY(Projection, "isolated projection preview (F9 closes)") \
 PX_KEY(SeparatePreview, "Separate preview unavailable") \
 PX_KEY(MoveProjection, "Move the game projection window onto a separate display before fullscreen.") \
 PX_KEY(Calibration, "CALIBRATION: drag 4 corners | F2 identity | C exit | F5 save room") \
 PX_KEY(FoldedPin, "Invalid / folded corner pin rejected") \
 PX_KEY(Map, "MAP: left click polygon / Enter lock / right-drag vertex / Backspace remove") \
 PX_KEY(Match, "SIGNAL MATCH: first 3 signals / A,D,W and arrows / pad d-pad or stick + South") \
 PX_KEY(Controls, "Tab map | C calibrate | F9 output | F10 fullscreen | P pause | R reset") \
 PX_KEY(MapControls, "F2 default layout | Esc cancel draft | convex obstacles: max 12 points") \
 PX_KEY(InvalidGeometry, "Invalid geometry or room file action rejected.") \
 PX_KEY(RoomSaved, "Room saved / loaded") \
 PX_KEY(RoomControls, "F5 save room | F6 reload room") \
 PX_KEY(RoomHint, "Use --room FILE.pixroom to enable explicit map saving.") \
 PX_KEY(Paused, "PAUSED") \
 PX_KEY(Draw, "DRAW - R RESET") \
 PX_KEY(TealWins, "TEAL WINS - R RESET") \
 PX_KEY(AmberWins, "AMBER WINS - R RESET") \
 PX_KEY(ConfirmClose, "Close every Deckboy instance (including legacy/default builds), then run:") \
 PX_KEY(TestOnly, "Test only:") \
 PX_KEY(GateBlocked, "Pixellandia cannot start while Deckboy owns the session, or its gate is unavailable") \
 PX_KEY(InvalidRoom, "Invalid room file; no state changed.") \
 PX_KEY(LanguageFailed, "Unable to load interface language") \
 PX_KEY(FontFailed, "Unable to load interface font") \
 PX_KEY(InitFailed, "Unable to initialize Pixellandia") \
 PX_KEY(InvalidCLI, "Invalid command line.") \
 PX_KEY(GateLocalAppData, "cannot locate per-user LocalAppData") \
 PX_KEY(GateAlreadyOwned, "session gate already owned") \
 PX_KEY(GateOpen, "cannot open session gate") \
 PX_KEY(GateNotPlain, "session gate is not a plain file") \
 PX_KEY(GateRefused, "session gate lock refused") \
 PX_KEY(GateNotPrivate, "session gate not a regular file owned by this user")

enum class UiKey {
#define PX_ENUM(name, literal) name,
 PIXELLANDIA_UI_KEYS(PX_ENUM)
#undef PX_ENUM
 Count
};
inline constexpr std::array<std::string_view, static_cast<size_t>(UiKey::Count)> uiEnglish{
#define PX_LITERAL(name, literal) literal,
 PIXELLANDIA_UI_KEYS(PX_LITERAL)
#undef PX_LITERAL
};
#undef PIXELLANDIA_UI_KEYS
inline std::string pxText(UiKey key) {
 return deckboy::core::i18n::translate(std::string(uiEnglish[static_cast<size_t>(key)]));
}
// Only human-owned diagnostic prefix changes; OS code/detail is preserved.
inline std::string localizedGateReason(const std::string& reason) {
 for (auto key : {UiKey::GateLocalAppData,UiKey::GateAlreadyOwned,UiKey::GateOpen,
                  UiKey::GateNotPlain,UiKey::GateRefused,UiKey::GateNotPrivate}) {
   const std::string prefix(uiEnglish[static_cast<size_t>(key)]);
   if(reason==prefix) return pxText(key);
   if(reason.starts_with(prefix+": ")) return pxText(key)+reason.substr(prefix.size());
 }
 return reason;
}
}
