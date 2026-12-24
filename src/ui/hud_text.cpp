#include "openbl/ui/hud_text.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <vector>

namespace openbl::ui {

HudTextLetter hud_text_letter(const HudTextMessage& m, float t, std::size_t letter, std::size_t letters) {
    HudTextLetter l;
    if (t < 0) {
        return l;
    }
    if (m.effect == 2) {
        const float from = m.fade_in * static_cast<float>(letter + 1);
        if (from > t) {
            return l;
        }
        l.opacity = 1;
        const float fade_from = m.fade_in * static_cast<float>(letters) + m.hold;
        if (t > fade_from) {
            l.opacity = m.fade_out > 0 ? std::clamp(1 - (t - fade_from) / m.fade_out, 0.0f, 1.0f) : 0.0f;
        } else if (m.fx_time > 0 && t - from < m.fx_time) {
            l.second = 1 - (t - from) / m.fx_time;
        }
        return l;
    }
    if (t < m.fade_in) {
        l.opacity = t / m.fade_in;
    } else if (t <= m.fade_in + m.hold) {
        l.opacity = 1;
    } else if (m.fade_out > 0) {
        l.opacity = std::max(1 - (t - m.fade_in - m.hold) / m.fade_out, 0.0f);
    }
    return l;
}

bool hud_text_over(const HudTextMessage& m, float t, std::size_t letters) {
    const float in = m.effect == 2 ? m.fade_in * static_cast<float>(letters) : m.fade_in;
    return t > in + m.hold + m.fade_out;
}

float hud_text_place(float at, float size, float screen) {
    const float p = at == -1.0f ? (screen - size) * 0.5f : at < 0 ? (1 + at) * screen - size : at * screen;
    return std::floor(std::max(std::min(p, screen - size), 0.0f));
}

void HudText::draw(double now) {
    if (shown_.empty()) {
        return;
    }
    const render::UiFont* font = ui_.face("Trebuchet MS", 24, 900);
    if (!font) {
        font = ui_.font("Trebuchet");
    }
    if (!font) {
        return;
    }
    const float line = font->ascent() + font->descent();
    for (auto it = shown_.begin(); it != shown_.end();) {
        const HudTextMessage& m = it->second.m;
        const float t = static_cast<float>(now - it->second.from);
        if (t < 0 || hud_text_over(m, t, m.text.size())) {
            it = shown_.erase(it);
            continue;
        }
        std::vector<std::string_view> lines;
        for (std::string_view rest = m.text;;) {
            const std::size_t end = rest.find('\n');
            lines.push_back(rest.substr(0, end));
            if (end == std::string_view::npos) {
                break;
            }
            rest.remove_prefix(end + 1);
        }
        float y = hud_text_place(m.y, line * static_cast<float>(lines.size()), ui_.height());
        std::size_t letter = 0;
        for (const std::string_view l : lines) {
            float x = hud_text_place(m.x, ui_.text_width(*font, l), ui_.width());
            for (std::size_t i = 0; i < l.size(); ++i, ++letter) {
                const HudTextLetter look = hud_text_letter(m, t, letter, m.text.size());
                const auto mix = [&](int c) {
                    return static_cast<int>(std::lround(static_cast<float>(m.color[c]) * (1 - look.second) +
                                                        static_cast<float>(m.color2[c]) * look.second));
                };
                x += ui_.text(*font, x, y + font->ascent(), l.substr(i, 1),
                              render::UiColor::rgba8(mix(0), mix(1), mix(2), static_cast<int>(look.opacity * 255)));
            }
            y += line;
        }
        ++it;
    }
}

} // namespace openbl::ui
