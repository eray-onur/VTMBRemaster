#include "openbl/ui/loading_screen.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace openbl::ui {

namespace {

// Seconds the screen takes to fade out. The original's stays full one second
// more, then takes two (0x101679c0); OpenBL's lets the player see sooner.
constexpr float kFadeTime = 1.0f;

} // namespace

void LoadingScreen::open(std::optional<game::LoadingTip> tip) {
    open_ = true;
    fading_ = false;
    shown_ = 1;
    tip_ = std::move(tip);
    progress_ = 0;
}

void LoadingScreen::draw(float dt) {
    if (!open_) {
        return;
    }
    if (fading_) {
        // A twentieth of a second a frame at most: the first come slowly, and
        // the time the load took is in one of them.
        shown_ -= std::min(dt, 0.05f) / kFadeTime;
        if (shown_ <= 0) {
            close();
            return;
        }
    }
    // The original's places (client.dll 0x101670d0, 0x10167460), for a screen
    // of 1024x768, stretched over the window's as it does.
    const float w = ui_.width(), h = ui_.height();
    const float sx = w / 1024.0f, sy = h / 768.0f;
    const float before = ui_.opacity();
    ui_.set_opacity(before * shown_);
    ui_.image("interface/TipInfoScreen/Background_Default", {0, 0, w, h});
    if (tip_) {
        const bool game = formats::iequals(tip_->type, "Game");
        ui_.image(game ? "interface/TipInfoScreen/Overlay_Tip" : "interface/TipInfoScreen/Overlay_Info", {0, 0, w, h});
        // How to play in the dialogue's hand, the setting in small capitals.
        const render::UiFont* font = ui_.font(game ? "Dlg_Base" : "PercolatorSmall");
        if (!font) {
            font = ui_.font("HudFont");
        }
        if (font) {
            // A vgui rich text box: its text 3 pixels in and 2 down, a row
            // the font's height and one more (as the footage's are).
            const float left = std::floor(217 * sx) + 3, width = std::floor(595 * sx) - 6;
            const float top = std::floor(191 * sy) + 2, bottom = top + std::floor(323 * sy) - 4;
            const float row = font->ascent() + font->descent() + 1;
            // The scheme's BaseText.
            const render::UiColor color = render::UiColor::rgba8(216, 222, 211);
            float y = top;
            std::string_view text = tip_->text;
            while (!text.empty() && y + row <= bottom) {
                // Its own line breaks kept, long lines wrapped.
                const std::size_t end = std::min(text.find('\n'), text.size());
                for (const std::string& line : ui_.wrap(*font, text.substr(0, end), width)) {
                    if (y + row > bottom) {
                        break;
                    }
                    ui_.text(*font, left, std::round(y + font->ascent()), line, color);
                    y += row;
                }
                text.remove_prefix(std::min(end + 1, text.size()));
            }
        }
    }
    // The bar: its art between the two emblems, the full one's over the tube
    // as far as the load has got. The original keeps the art's 64 rows on
    // every screen, which leaves a thread of a bar on a large one; OpenBL's
    // grow with a screen taller than 768, as its width does.
    const float y = std::floor(650 * sy), tall = 64 * std::max(1.0f, sy);
    const auto bar = [&](const char* art, float from, float to) {
        const float x0 = std::floor(from * sx), x1 = std::floor(to * sx);
        ui_.image(art, {x0, y, x1 - x0, tall}, {}, {from / 1024, 0, (to - from) / 1024, 1});
    };
    bar("interface/TipInfoScreen/LoadingBar_Empty", 152, 869);
    if (const float p = std::clamp(progress_, 0.0f, 1.0f); p > 0) {
        bar("interface/TipInfoScreen/LoadingBar_Full", 190, 190 + 640 * p);
    }
    ui_.set_opacity(before);
}

} // namespace openbl::ui
