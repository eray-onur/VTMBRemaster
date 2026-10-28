#include "openbl/ui/loading_screen.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::ui {

void LoadingScreen::open(std::optional<game::LoadingTip> tip) {
    open_ = true;
    tip_ = std::move(tip);
    progress_ = 0;
}

void LoadingScreen::draw() {
    if (!open_) {
        return;
    }
    const float w = ui_.width(), h = ui_.height();
    ui_.fill({0, 0, w, h}, render::UiColor{0, 0, 0, 1});
    ui_.image("interface/TipInfoScreen/Background_Default", {0, 0, w, h});
    // The frame: a 1024x1024 texture over the 1024x768 screen (its top part),
    // scaled by the height and centred.
    const float k = h / 768.0f;
    const float x0 = std::floor((w - 1024.0f * k) / 2);
    if (tip_) {
        const bool game = formats::iequals(tip_->type, "Game");
        ui_.image(game ? "interface/TipInfoScreen/Overlay_Tip" : "interface/TipInfoScreen/Overlay_Info",
                  {x0, 0, 1024.0f * k, 768.0f * k}, {}, {0, 0, 1, 0.75f});
        // The text in the frame's dark panel (about 180..845 across, 210..725
        // down in the texture), with a margin.
        // Small tips in a larger hand than Large ones; the lines centred in
        // the panel.
        const bool small = !formats::iequals(tip_->size, "Large");
        const int tall = static_cast<int>(std::lround((small ? 24.0f : 18.0f) * h / 720.0f));
        const render::UiFont* font = ui_.face("Vamp_Dialog_Base", tall);
        if (!font) {
            font = ui_.font("HudFont");
        }
        if (font) {
            const float left = x0 + 215.0f * k, width = 595.0f * k, top = 240.0f * k, bottom = 700.0f * k;
            const std::vector<std::string> lines = ui_.wrap(*font, tip_->text, width);
            const float block = font->line_height() * static_cast<float>(lines.size());
            float y = std::max(top, (top + bottom - block) / 2) + font->ascent();
            for (const std::string& line : lines) {
                if (y > bottom) {
                    break;
                }
                const float lw = ui_.text_width(*font, line);
                ui_.text(*font, std::round(left + (width - lw) / 2), std::round(y), line,
                         render::UiColor::rgba8(232, 218, 186));
                y += font->line_height();
            }
        }
    }
    // The bar along the foot (its 1024x64 art, the full one cut at the progress).
    const float bar_h = 32.0f * k, bar_y = h - bar_h - 12.0f * k;
    ui_.image("interface/TipInfoScreen/LoadingBar_Empty", {x0, bar_y, 1024.0f * k, bar_h});
    const float p = std::clamp(progress_, 0.0f, 1.0f);
    if (p > 0) {
        ui_.image("interface/TipInfoScreen/LoadingBar_Full", {x0, bar_y, 1024.0f * k * p, bar_h}, {}, {0, 0, p, 1});
    }
}

} // namespace openbl::ui
