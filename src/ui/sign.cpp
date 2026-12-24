#include "openbl/ui/sign.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace openbl::ui {

namespace {

const formats::KvNode* leaf(const formats::KvNode& block, std::string_view key) {
    const formats::KvNode* n = block.find(key);
    return n && !n->is_block ? n : nullptr;
}

float number(const formats::KvNode& block, std::string_view key, float fallback = 0) {
    const formats::KvNode* n = leaf(block, key);
    return n ? static_cast<float>(std::atof(n->value.c_str())) : fallback;
}

std::string string(const formats::KvNode& block, std::string_view key) {
    const formats::KvNode* n = leaf(block, key);
    return n ? n->value : std::string();
}

// "[245, 245, 245, 200]" (client.dll 0x10061690); a part missing stays the fallback's.
render::UiColor rgba(const formats::KvNode& block, std::string_view key, render::UiColor fallback) {
    const formats::KvNode* n = leaf(block, key);
    if (!n) {
        return fallback;
    }
    int c[4] = {static_cast<int>(std::lround(fallback.r * 255)), static_cast<int>(std::lround(fallback.g * 255)),
                static_cast<int>(std::lround(fallback.b * 255)), static_cast<int>(std::lround(fallback.a * 255))};
    std::sscanf(n->value.c_str(), " [ %d , %d , %d , %d", &c[0], &c[1], &c[2], &c[3]);
    return render::UiColor::rgba8(c[0], c[1], c[2], c[3]);
}

// A TextBlock's or a Label's keys, with SignUI's defaults (0x10061cc0, 0x10061f60).
SignData::Text text_block(const formats::KvNode& b) {
    SignData::Text t;
    t.text = string(b, "Text");
    t.text.erase(std::remove(t.text.begin(), t.text.end(), '\r'), t.text.end());
    t.font = string(b, "Font");
    for (const int w : {640, 800, 1024, 1280, 1600}) {
        if (const std::string f = string(b, "Font_" + std::to_string(w)); !f.empty()) {
            t.fonts.emplace_back(w, f);
        }
    }
    t.x = number(b, "XPos", t.x);
    t.y = number(b, "YPos", t.y);
    t.wide = number(b, "Wide", t.wide);
    t.tall = number(b, "Tall", t.tall);
    t.color = rgba(b, "TextRGBA", t.color);
    t.background = rgba(b, "BackgroundRGBA", t.background);
    t.columns = std::max(1, static_cast<int>(number(b, "Columns", 1)));
    // The client's table of alignments (0x102878e8), vgui's Label::Alignment.
    static constexpr std::pair<std::string_view, int> kAlign[] = {
        {"north-west", 0}, {"north", 1}, {"north-east", 2}, {"west", 3},       {"center", 4},
        {"east", 5},       {"south-west", 6}, {"south", 7}, {"south-east", 8},
    };
    int align = 4;
    const std::string a = string(b, "Alignment");
    for (const auto& [name, n] : kAlign) {
        // "southeast", as one sign writes it, is the same.
        std::string bare(name);
        bare.erase(std::remove(bare.begin(), bare.end(), '-'), bare.end());
        if (formats::iequals(a, name) || formats::iequals(a, bare)) {
            align = n;
        }
    }
    t.align_x = align % 3;
    t.align_y = align / 3;
    t.image = string(b, "Image");
    std::replace(t.image.begin(), t.image.end(), '\\', '/');
    return t;
}

} // namespace

SignData SignData::parse(const formats::KvDocument& doc) {
    SignData s;
    for (const formats::KvNode& root : doc.roots) {
        if (const formats::KvNode* h = leaf(root, "HideHUD")) {
            s.hide_hud = std::atoi(h->value.c_str()) != 0;
        }
        for (const formats::KvNode& b : root.children) {
            if (!b.is_block) {
                continue;
            }
            if (formats::iequals(b.key, "BackgroundImage")) {
                s.background = string(b, "Name");
                std::replace(s.background.begin(), s.background.end(), '\\', '/');
                s.x = number(b, "XPos");
                s.y = number(b, "YPos");
                s.wide = number(b, "Wide");
                s.tall = number(b, "Tall");
            } else if (formats::iequals(b.key, "Rules")) {
                s.client_command = string(b, "ClientCommand");
                if (leaf(b, "CloseOnLeftClick")) {
                    s.close_on_left_click = number(b, "CloseOnLeftClick") != 0;
                }
                s.min_show_time = number(b, "MinShowTime");
            } else if (formats::iequals(b.key, "TextBlock")) {
                s.texts.push_back(text_block(b));
            } else if (formats::iequals(b.key, "Label")) {
                s.labels.push_back(text_block(b));
            }
        }
    }
    return s;
}

void Sign::open(SignData data, double now, float fade_in, float fade_out, bool pause) {
    data_ = std::move(data);
    // The background is loaded unseen (client.dll 0x10061a8f) and comes with
    // the fade-in; a sign with none is its text alone, as footage of the one
    // there is shows, the title of Prelude I's intro.
    if (fade_in <= 0) {
        data_.background.clear();
    }
    opened_ = now;
    fade_in_ = std::max(fade_in, 0.0f);
    fade_out_ = std::max(fade_out, 0.0f);
    pause_ = pause;
    open_ = true;
    closing_ = false;
}

void Sign::close(double now) {
    if (!open_ || closing_) {
        return;
    }
    alpha_at_close_ = alpha(now);
    closed_ = now;
    closing_ = true;
}

void Sign::close(double now, float fade_out) {
    if (!open_) {
        return;
    }
    alpha_at_close_ = alpha(now);
    closed_ = now;
    fade_out_ = std::max(fade_out, 0.0f);
    closing_ = true;
}

// The panel's alpha moves toward its target at 1/fade per second (the
// client's think); closed, it goes once it reaches 0.
float Sign::alpha(double now) const {
    if (!open_) {
        return 0;
    }
    if (closing_) {
        if (fade_out_ <= 0) {
            return 0;
        }
        return std::max(0.0f, alpha_at_close_ - static_cast<float>(now - closed_) / fade_out_);
    }
    if (fade_in_ <= 0) {
        return 1;
    }
    return std::clamp(static_cast<float>(now - opened_) / fade_in_, 0.0f, 1.0f);
}

bool Sign::visible(double now) const {
    return open_ && (!closing_ || alpha(now) > 0);
}

// Key_Event (0x10061450): the left button let go, the sign shown for its
// MinShowTime, and closing on a click (CloseOnLeftClick, else pausing).
bool Sign::click(double now) {
    if (!is_open() || !closes_on_click() || now - opened_ < data_.min_show_time) {
        return false;
    }
    close(now);
    return true;
}

void Sign::draw(double now) {
    if (!visible(now)) {
        if (closing_) {
            open_ = closing_ = false;
        }
        return;
    }
    const float opacity = alpha(now);
    ui_.set_opacity(opacity);
    const float k = ui_.height() / 768.0f;
    const float canvas_x = std::floor((ui_.width() - 1024.0f * k) / 2);
    // The panel: the whole canvas unless sized; centred unless placed
    // (0x10061520: XPos + YPos 0 centres it).
    const float wide = data_.wide > 0 ? data_.wide : 1024.0f;
    const float tall = data_.tall > 0 ? data_.tall : 768.0f;
    const bool centred = data_.x + data_.y == 0;
    const float px = centred ? (1024.0f - wide) / 2 : data_.x;
    const float py = centred ? (768.0f - tall) / 2 : data_.y;
    // Captured in the original at 1280x720: death.txt's 512x128 at 0.9375,
    // its text where XPos and YPos put it, within 3 pixels.
    const float x0 = std::floor(canvas_x + px * k);
    const float y0 = std::floor(py * k);
    if (!data_.background.empty()) {
        const render::UiRect rect{x0, y0, wide * k, tall * k};
        ui_.image(data_.background, rect);
        // OpenBL's: a background as wide as the canvas carries on to the
        // screen's edges in its outermost columns.
        if (px <= 1 && px + wide >= 1023.0f) { // The pop-ups sit at (1, 1).
            constexpr float kEdge = 1.0f / 1024.0f;
            if (rect.x > 0) {
                ui_.image(data_.background, {0, rect.y, rect.x, rect.h}, {}, {0, 0, kEdge, 1});
            }
            if (rect.x + rect.w < ui_.width()) {
                ui_.image(data_.background, {rect.x + rect.w, rect.y, ui_.width() - rect.x - rect.w, rect.h}, {},
                          {1 - kEdge, 0, kEdge, 1});
            }
        }
    }
    const auto font_of = [&](const SignData::Text& t) {
        // Font_<screen width> (the original's GetScreenSize), else Font,
        // else the HUD's.
        const render::UiFont* font = nullptr;
        for (const auto& [w, name] : t.fonts) {
            if (static_cast<float>(w) == ui_.width()) {
                font = ui_.font(name);
            }
        }
        if (!font && !t.font.empty()) {
            font = ui_.font(t.font);
        }
        return font ? font : ui_.font("HudFont");
    };
    for (const SignData::Text& t : data_.texts) {
        const render::UiFont* font = font_of(t);
        // Columns divide the block's width; text past its foot carries on in
        // a copy of the block to its right (the paint's overflow, 0x10061aa0).
        const float w = t.wide / static_cast<float>(t.columns);
        std::vector<std::string> lines;
        if (font) {
            std::size_t at = 0;
            while (at <= t.text.size()) {
                const std::size_t end = std::min(t.text.find('\n', at), t.text.size());
                for (std::string& line : ui_.wrap(*font, std::string_view(t.text).substr(at, end - at), w * k)) {
                    lines.push_back(std::move(line));
                }
                // A line break starts a paragraph after an empty line, as
                // vgui's RichText lays the text out (the block's SetText,
                // client.dll 0x1006057a; the tutorial's pop-ups in footage).
                // No shipped sign breaks a line twice running. A break
                // before any text leaves its own line only (footage).
                if (end < t.text.size() && end > 0) {
                    lines.emplace_back();
                }
                at = end + 1;
            }
        }
        std::size_t next = 0;
        for (int block = 0; block < 16 && (block == 0 || next < lines.size()); ++block) {
            const render::UiRect rect{std::round(x0 + (t.x + static_cast<float>(block) * (w + 1)) * k),
                                      std::round(y0 + t.y * k), w * k, t.tall * k};
            if (t.background.a > 0) {
                ui_.fill(rect, t.background);
            }
            if (!font) {
                break;
            }
            float y = rect.y + font->ascent();
            const std::size_t first = next;
            while (next < lines.size() && (next == first || y - font->ascent() + font->line_height() <= rect.y + rect.h)) {
                if (t.color.a > 0) {
                    ui_.text(*font, rect.x, std::round(y), lines[next], t.color);
                }
                y += font->line_height();
                ++next;
            }
        }
    }
    for (const SignData::Text& l : data_.labels) {
        const render::UiRect rect{std::round(x0 + l.x * k), std::round(y0 + l.y * k), l.wide * k, l.tall * k};
        if (l.background.a > 0) {
            ui_.fill(rect, l.background);
        }
        // An image replaces the text (set at the label's image index 0);
        // drawn to the label's size (OpenBL's: vgui draws it at its own).
        if (!l.image.empty()) {
            ui_.image(l.image, rect);
            continue;
        }
        const render::UiFont* font = font_of(l);
        if (!font || l.color.a <= 0) {
            continue;
        }
        const float tw = ui_.text_width(*font, l.text);
        const float th = font->ascent() + font->descent();
        const float tx = rect.x + (rect.w - tw) * static_cast<float>(l.align_x) / 2;
        const float ty = rect.y + (rect.h - th) * static_cast<float>(l.align_y) / 2 + font->ascent();
        ui_.text(*font, std::round(tx), std::round(ty), l.text, l.color);
    }
    ui_.set_opacity(1.0f);
}

} // namespace openbl::ui
