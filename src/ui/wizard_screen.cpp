#include "openbl/ui/wizard_screen.hpp"

#include "openbl/ui/vgui.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace openbl::ui {

namespace {

using render::UiColor;
using render::UiRect;

const UiColor kText = UiColor::rgba8(236, 236, 236);

// "Interface/Pop_Ups/Pop_Up_1": a material under materials/, in any case.
std::string material(std::string path) {
    std::replace(path.begin(), path.end(), '\\', '/');
    std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return path;
}

} // namespace

UiRect WizardScreen::rect(const game::Wizard::Rect& r) const {
    const float sx = ui_.width() / 1024.0f, sy = ui_.height() / 768.0f;
    return {std::floor(r.x * sx), std::floor(r.y * sy), std::round(r.w * sx), std::round(r.h * sy)};
}

void WizardScreen::draw(const game::Wizard& wizard) {
    const game::Wizard::Popup* p = wizard.current();
    if (!p) {
        return;
    }
    const float h = ui_.height();
    const render::UiFont* body = ui_.face("Vamp_Dialog_Base", static_cast<int>(std::lround(15 * h / 720.0f)), 900);
    const render::UiFont* small = ui_.font("Copperplate");
    if (!wizard.background().empty()) {
        ui_.image(material(wizard.background()), rect(p->region));
    }
    if (body) {
        // The text from its region's corner, wrapped to its width.
        const UiRect t = rect(p->text_region);
        const float pitch = std::round(15 * h / 720.0f);
        float y = t.y + std::round(14 * h / 720.0f);
        std::string text = p->text;
        std::erase(text, '\r');
        for (std::size_t at = 0; at <= text.size();) {
            const std::size_t end = std::min(text.find('\n', at), text.size());
            for (const std::string& line :
                 ui_.wrap(*body, std::string_view(text).substr(at, end - at), t.w - 2 * std::round(10 * h / 720.0f))) {
                ui_.text(*body, t.x + std::round(4 * h / 720.0f), y, line, kText);
                y += pitch;
            }
            // A line break leaves a line empty, as in a sign's text (the
            // same RichText). Only Prelude I's pop-ups have any.
            y += end < text.size() ? pitch : 0;
            at = end + 1;
        }
    }
    for (const std::size_t i : wizard.shown_actions()) {
        const game::Wizard::Action& a = p->actions[i];
        const UiRect r = rect(a.region);
        if (a.check_box) {
            // A light box, ticked or not, and its label.
            const float s = std::round(14 * h / 720.0f);
            const UiRect box{r.x + std::round(4 * h / 720.0f), std::floor(r.y + (r.h - s) / 2), s, s};
            vgui::box(ui_, box, UiColor::rgba8(160, 166, 150));
            if (std::find(ticked_.begin(), ticked_.end(), i) != ticked_.end()) {
                ui_.fill({box.x + s / 4, box.y + s / 4, s / 2, s / 2}, UiColor{0, 0, 0, 1});
            }
            if (small) {
                ui_.text(*small, box.x + s + std::round(8 * h / 720.0f), box.y + s - 1, a.text, kText);
            }
            continue;
        }
        if (a.border) {
            // The button's art (its frame 43..212 of 256 across, 2..61 of 64 down).
            ui_.image("interface/pop_ups/pop_up_button", r);
        }
        if (!body) {
            continue;
        }
        if (a.centred) {
            const float w = ui_.text_width(*body, a.text);
            ui_.text(*body, std::round(r.x + (r.w - w) / 2), std::round(r.y + r.h / 2 + body->ascent() / 2), a.text, kText);
        } else {
            float y = r.y + std::round(14 * h / 720.0f);
            for (const std::string& line : a.multi_line ? ui_.wrap(*body, a.text, r.w) : std::vector<std::string>{a.text}) {
                ui_.text(*body, r.x + std::round(4 * h / 720.0f), y, line, kText);
                y += std::round(15 * h / 720.0f);
            }
        }
    }
}

std::optional<std::size_t> WizardScreen::click(const game::Wizard& wizard, float x, float y) {
    const game::Wizard::Popup* p = wizard.current();
    if (!p) {
        return std::nullopt;
    }
    for (const std::size_t i : wizard.shown_actions()) {
        const game::Wizard::Action& a = p->actions[i];
        if (!vgui::inside(rect(a.region), x, y)) {
            continue;
        }
        if (a.check_box) {
            const auto it = std::find(ticked_.begin(), ticked_.end(), i);
            if (it == ticked_.end()) {
                ticked_.push_back(i);
            } else {
                ticked_.erase(it);
            }
            return std::nullopt;
        }
        return i;
    }
    return std::nullopt;
}

std::optional<std::size_t> WizardScreen::key(const game::Wizard& wizard, int number) const {
    const game::Wizard::Popup* p = wizard.current();
    if (!p) {
        return std::nullopt;
    }
    // The answer numbered so ("1. ..."), or the one its KeyLookup names.
    const std::string prefix = std::to_string(number) + ".";
    for (const std::size_t i : wizard.shown_actions()) {
        const game::Wizard::Action& a = p->actions[i];
        if (!a.check_box && (a.text.starts_with(prefix) || (a.key && *a.key == number - 1))) {
            return i;
        }
    }
    return std::nullopt;
}

} // namespace openbl::ui
