#include "openbl/ui/credits.hpp"

#include <cmath>
#include <cstdio>

namespace openbl::ui {

float credits_scroll(double seconds, float rate, float height) {
    return std::trunc(static_cast<float>(seconds) * rate * height / 768.0f - height);
}

bool Credits::draw(double now, float rate) {
    using Kind = formats::CreditsLine::Kind;
    const float scroll = credits_scroll(now - from_, rate, ui_.height());
    const render::UiFont* font = ui_.font("Copperplate");
    int color[4] = {255, 255, 255, 255}, shadow[4] = {0, 0, 0, 0};
    float y = 0;
    for (const formats::CreditsLine& l : lines_) {
        if (l.kind == Kind::Font) {
            if (const render::UiFont* f = ui_.font(l.value)) {
                font = f;
            }
        } else if (l.kind == Kind::Color || l.kind == Kind::Shadow) {
            int(&c)[4] = l.kind == Kind::Color ? color : shadow;
            std::sscanf(l.value.c_str(), "%d %d %d %d", &c[0], &c[1], &c[2], &c[3]);
        } else if (l.kind == Kind::Text && font) {
            const float tall = font->ascent() + font->descent();
            if (y > scroll + ui_.height()) {
                return false; // Still to come.
            }
            if (y + tall >= scroll && !l.value.empty()) {
                const float x = std::floor((ui_.width() - ui_.text_width(*font, l.value)) * 0.5f);
                const float base = y - scroll + font->ascent();
                if (shadow[3] != 0) {
                    ui_.text(*font, x + 2, base + 2, l.value,
                             render::UiColor::rgba8(shadow[0], shadow[1], shadow[2], shadow[3]));
                }
                ui_.text(*font, x, base, l.value, render::UiColor::rgba8(color[0], color[1], color[2], color[3]));
            }
            y += tall;
        }
    }
    if (y >= scroll) {
        return false;
    }
    stop();
    return true;
}

} // namespace openbl::ui
