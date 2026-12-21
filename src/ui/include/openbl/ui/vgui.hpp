#pragma once

// The look of the original's VGUI dialogs (gameui.dll: load, options, ...):
// the scheme's colours (resource/trackerscheme.res, with the footage's where
// it names none) and its sunken borders. See docs/UI.md#load-game.

#include "openbl/render/ui_renderer.hpp"

#include <cmath>
#include <optional>
#include <string_view>

namespace openbl::ui::vgui {

using render::UiColor;
using render::UiRect;

inline const UiColor kFrame = UiColor::rgba8(55, 44, 37);
inline const UiColor kBorderDark = UiColor::rgba8(40, 30, 21);     // BorderDark.
inline const UiColor kBorderBright = UiColor::rgba8(145, 128, 128); // BorderBright.
inline const UiColor kListBg = UiColor::rgba8(77, 63, 47);
inline const UiColor kSelected = UiColor::rgba8(85, 16, 21);
inline const UiColor kRowText = UiColor::rgba8(232, 221, 206);
inline const UiColor kBright = UiColor::rgba8(255, 255, 255);  // BrightBaseText.
inline const UiColor kDim = UiColor::rgba8(150, 159, 142);     // DimBaseText.
inline const UiColor kTitle = UiColor::rgba8(168, 9, 9);       // BloodNormal.
inline const UiColor kHighlight = UiColor::rgba8(179, 172, 111); // The active tab, a set check box (footage).
inline const UiColor kControlBg = UiColor::rgba8(57, 47, 37);     // ControlBG: a scroll bar's thumb.
inline const UiColor kControlDarkBg = UiColor::rgba8(40, 30, 21); // ControlDarkBG: a scroll bar's track.
inline const UiColor kField = UiColor::rgba8(32, 32, 32);      // Combo boxes, slider tracks (footage).

inline bool inside(const UiRect& r, float x, float y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

// A sunken border: dark above and to the left, bright below and to the right.
inline void box(render::UiRenderer& ui, const UiRect& r, std::optional<UiColor> fill = std::nullopt) {
    if (fill) {
        ui.fill(r, *fill);
    }
    ui.fill({r.x, r.y, r.w, 1}, kBorderDark);
    ui.fill({r.x, r.y, 1, r.h}, kBorderDark);
    ui.fill({r.x, r.y + r.h - 1, r.w, 1}, kBorderBright);
    ui.fill({r.x + r.w - 1, r.y, 1, r.h}, kBorderBright);
}

// A small triangle, row by row, pointing up or down, centred on (cx, cy).
inline void arrow(render::UiRenderer& ui, float cx, float cy, float half, bool up, UiColor color) {
    for (float k = 0; k < half; ++k) {
        const float y = up ? cy - half / 2 + k : cy + half / 2 - k;
        ui.fill({std::floor(cx - k), std::floor(y), 2 * k + 1, 1}, color);
    }
}

} // namespace openbl::ui::vgui
