#include "openbl/ui/info_window.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace openbl::ui {

namespace {

constexpr float kFull = 210;      // The box's alpha shown (0x43520000).
constexpr float kRate = 280;      // Its fade, a second (0x438c0000).
constexpr float kWidth = 0.793f;  // Of the screen's width (0x102293d8: 0.79296875).
constexpr float kMargin = 35;     // Half the 70 added to the text's height and taken from its width.
constexpr float kTextAlpha = 32;  // Added to the box's for the text (0x10224064).

} // namespace

void InfoWindow::message(bool open, std::string text, bool note) {
    if (open) {
        note_ = note;
        state_ = 1;
        text_ = std::move(text);
    } else {
        state_ = 2;
    }
}

void InfoWindow::draw(double now) {
    const float dt = last_ < 0 ? 0.0f : static_cast<float>(std::max(now - last_, 0.0));
    last_ = now;
    if (state_ == 1) {
        alpha_ = std::min(alpha_ + kRate * dt, kFull);
        if (alpha_ >= kFull) {
            state_ = 0;
        }
    } else if (state_ == 2) {
        alpha_ = std::max(alpha_ - kRate * dt, 0.0f);
        if (alpha_ <= 0) {
            text_.clear();
            state_ = 0;
        }
    }
    if (text_.empty()) {
        return;
    }
    const render::UiFont* font = ui_.font("Trebuchet");
    const float sw = ui_.width(), sh = ui_.height();
    const float w = std::floor(sw * kWidth);
    std::vector<std::string> lines;
    float text_width = 0;
    if (font) {
        lines = ui_.wrap(*font, text_, w - 2 * kMargin);
        text_width = ui_.text_width(*font, text_);
    }
    const float line = font ? font->ascent() + font->descent() : 0.0f;
    const float h = line * static_cast<float>(lines.size()) + 2 * kMargin;
    const float x = std::floor((sw - w) / 2), y = note_ ? sh - h : std::floor((sh - h) / 2);
    if (!note_) {
        ui_.fill({x, y, w, h}, render::UiColor::rgba8(0, 0, 0, static_cast<int>(alpha_)));
    }
    if (!font) {
        return;
    }
    const float in = std::max(std::floor((w - text_width - 2 * kMargin) / 2), kMargin);
    const int alpha = std::min(static_cast<int>(alpha_ + kTextAlpha), 255);
    const int grey = note_ ? 255 : 200;
    const render::UiColor color = render::UiColor::rgba8(grey, grey, grey, alpha);
    float top = y + kMargin;
    for (const std::string& l : lines) {
        if (note_) {
            ui_.text(*font, x + in + 2, top + 2 + font->ascent(), l, render::UiColor::rgba8(0, 0, 0, alpha));
        }
        ui_.text(*font, x + in, top + font->ascent(), l, color);
        top += line;
    }
}

} // namespace openbl::ui
