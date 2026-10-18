#include "openbl/ui/sign.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace openbl::ui {

namespace {

float number(const formats::KvNode& block, std::string_view key, float fallback = 0) {
    const formats::KvNode* n = block.find(key);
    return n && !n->is_block ? static_cast<float>(std::atof(n->value.c_str())) : fallback;
}

std::string string(const formats::KvNode& block, std::string_view key) {
    const formats::KvNode* n = block.find(key);
    return n && !n->is_block ? n->value : std::string();
}

} // namespace

SignData SignData::parse(const formats::KvDocument& doc) {
    SignData s;
    for (const formats::KvNode& root : doc.roots) {
        for (const formats::KvNode& b : root.children) {
            if (!b.is_block) {
                continue;
            }
            if (formats::iequals(b.key, "BackgroundImage")) {
                s.background = string(b, "Name");
                s.wide = number(b, "Wide");
                s.tall = number(b, "Tall");
            } else if (formats::iequals(b.key, "Rules")) {
                s.client_command = string(b, "ClientCommand");
                s.close_on_left_click = number(b, "CloseOnLeftClick") != 0;
                s.min_show_time = number(b, "MinShowTime");
            } else if (formats::iequals(b.key, "TextBlock")) {
                Text t;
                t.text = string(b, "Text");
                t.font = string(b, "Font");
                t.x = number(b, "XPos");
                t.y = number(b, "YPos");
                t.wide = number(b, "Wide");
                t.tall = number(b, "Tall");
                // "[245, 245, 245, 200]".
                int r = 255, g = 255, bl = 255, a = 255;
                std::sscanf(string(b, "TextRGBA").c_str(), " [ %d , %d , %d , %d", &r, &g, &bl, &a);
                t.color = render::UiColor::rgba8(r, g, bl, a);
                s.texts.push_back(std::move(t));
            }
        }
    }
    return s;
}

void Sign::open(SignData data, double now) {
    data_ = std::move(data);
    opened_ = now;
    open_ = true;
}

bool Sign::click(double now) {
    if (!open_ || !data_.close_on_left_click || now - opened_ < data_.min_show_time) {
        return false;
    }
    open_ = false;
    return true;
}

void Sign::draw() {
    if (!open_) {
        return;
    }
    // 1024x768 units, the background centred (captured in the original at
    // 1280x720: death.txt's 512x128 at 0.9375, its text where XPos and YPos
    // put it, within 3 pixels).
    const float k = ui_.height() / 768.0f;
    const float x0 = std::floor((ui_.width() - data_.wide * k) / 2);
    const float y0 = std::floor((ui_.height() - data_.tall * k) / 2);
    ui_.image(data_.background, {x0, y0, data_.wide * k, data_.tall * k});
    for (const SignData::Text& t : data_.texts) {
        const render::UiFont* font = ui_.font(t.font);
        if (!font) {
            font = ui_.font("HudFont");
        }
        if (!font) {
            continue;
        }
        float y = y0 + t.y * k + font->ascent();
        for (const std::string& line : ui_.wrap(*font, t.text, t.wide * k)) {
            ui_.text(*font, std::round(x0 + t.x * k), std::round(y), line, t.color);
            y += font->line_height();
        }
    }
}

} // namespace openbl::ui
