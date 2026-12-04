#include "openbl/ui/terminal_screen.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::ui {

void TerminalScreen::draw(const game::Terminal& terminal, const std::string& hint, double now, bool hint_only) {
    const float w = ui_.width(), h = ui_.height();
    const float s = h / 720.0f;
    const auto draw_hint = [&]() {
        if (hint.empty()) {
            return;
        }
        if (const render::UiFont* hud = ui_.face("Tahoma", static_cast<int>(std::lround(16 * s)))) {
            const float hw = ui_.text_width(*hud, hint);
            ui_.text(*hud, std::round((w - hw) * 0.5f), std::round(h - 40 * s), hint, render::UiColor{1, 1, 1, 0.85f});
        }
    };
    if (hint_only) {
        draw_hint();
        return;
    }
    // The cells as a computer's 36 by 24 on a 4:3 screen three quarters of
    // the window's height (as the monitor fills the view in the footage);
    // the panel as big as the terminal's rows and columns (a keypad's 20 by
    // 6 smaller), with a cell's margin about them.
    const float cell_h = h * 0.75f / 26.0f, cell_w = cell_h * (4.0f / 3.0f) * (26.0f / 38.0f);
    const float panel_w = std::round(cell_w * static_cast<float>(terminal.columns() + 2));
    const float panel_h = std::round(cell_h * static_cast<float>(terminal.rows() + 2));
    // The original's is a system font (a monospaced pixel face, as the
    // footage shows); OpenBL's bitmap fonts have none, so Tahoma, each
    // character in its column (Vamp_LCD, the keypads', has capitals only).
    const render::UiFont* font = nullptr;
    for (const int tall : {28, 25, 22, 20, 18, 16, 13, 12, 11, 10, 8}) {
        if (static_cast<float>(tall) <= cell_h * 1.1f || tall == 8) {
            for (const int weight : {0, 500}) {
                if ((font = ui_.face("Tahoma", tall, weight))) {
                    break;
                }
            }
            if (font) {
                break;
            }
        }
    }
    if (!font) {
        font = ui_.font("HudFont");
    }
    if (!font) {
        return;
    }
    const float x0 = std::round((w - panel_w) * 0.5f), y0 = std::round((h - panel_h) * 0.5f);
    ui_.fill({0, 0, w, h}, render::UiColor{0, 0, 0, 0.6f});
    ui_.fill({x0 - 6 * s, y0 - 6 * s, panel_w + 12 * s, panel_h + 12 * s}, render::UiColor::rgba8(40, 44, 40));
    ui_.fill({x0, y0, panel_w, panel_h}, render::UiColor::rgba8(6, 18, 8));
    const render::UiColor green = render::UiColor::rgba8(80, 230, 90);
    const std::vector<std::string> lines = terminal.screen();
    for (std::size_t r = 0; r < lines.size(); ++r) {
        const float y = std::round(y0 + cell_h * static_cast<float>(r + 1) + font->ascent());
        for (std::size_t c = 0; c < lines[r].size(); ++c) {
            const char ch = lines[r][c];
            if (ch == ' ') {
                continue;
            }
            const std::string glyph(1, ch);
            const float gx = x0 + cell_w * static_cast<float>(c + 1) + (cell_w - ui_.text_width(*font, glyph)) * 0.5f;
            ui_.text(*font, std::round(gx), y, glyph, green);
        }
    }
    // The cursor after the last row's text, blinking.
    if (!lines.empty() && std::fmod(now, 1.0) < 0.5) {
        const std::size_t r = lines.size() - 1;
        const float cx = x0 + cell_w * static_cast<float>(lines[r].size() + 1);
        ui_.fill({cx, y0 + cell_h * static_cast<float>(r + 1) + cell_h * 0.8f, cell_w * 0.8f, std::max(1.0f, 2 * s)},
                 green);
    }
    draw_hint();
}

} // namespace openbl::ui
