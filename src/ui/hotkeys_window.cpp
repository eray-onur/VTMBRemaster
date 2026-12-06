#include "openbl/ui/hotkeys_window.hpp"

#include "openbl/formats/vdata.hpp"
#include "openbl/ui/vgui.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::ui {

namespace {

using render::UiColor;
using render::UiRect;
using HotkeyType = sim::Character::HotkeyType;

// VHotkeysUI's layout (client.dll 0x101838d0, 0x10182750, 0x10183280), in
// 1024x768 units: the window 866x512, centred, 48 down; the title at
// (225, 12); Accept (496, 470) and Cancel (616, 470), 110x24; slot i's row
// at y0 = 130 + 80 (i mod 5), keys 1 to 5 left and 6 to 0 right, its number
// at (23 or 793, y0 - 63), its drop-downs 350x26 at (73 or 433, y0 - 67)
// and, under it, (…, y0 - 35).
constexpr float kWindowW = 866, kWindowH = 512, kWindowY = 48;
constexpr UiRect kAccept{496, 470, 110, 24}, kCancel{616, 470, 110, 24};
constexpr float kComboW = 350, kComboH = 26;
constexpr float kItemH = 22; // An open list's rows (OpenBL's).

// The texts: strings.txt's MiscStrs Name0 to Name6 and UIMiscStrs Name5 and Name6.
constexpr const char* kNone = "None";
constexpr const char* kMelee = "Melee Weapons";
constexpr const char* kRanged = "Ranged Weapons";
constexpr const char* kTitle = "Hotkeys";

const UiColor kText = UiColor::rgba8(232, 221, 206);

} // namespace

UiRect HotkeysWindow::rect(float x, float y, float w, float h) const {
    const float sx = ui_.width() / 1024.0f, sy = ui_.height() / 768.0f;
    const float fx = std::floor((ui_.width() - kWindowW * sx) / 2), fy = std::floor(kWindowY * sy);
    return {std::floor(fx + x * sx), std::floor(fy + y * sy), std::round(w * sx), std::round(h * sy)};
}

UiRect HotkeysWindow::combo(int slot, bool second) const {
    const float y0 = 130.0f + 80.0f * static_cast<float>(slot % 5);
    return rect(slot < 5 ? 73.0f : 433.0f, second ? y0 - 35.0f : y0 - 67.0f, kComboW, kComboH);
}

void HotkeysWindow::open(const sim::Character& c, const std::vector<Weapon>& melee, const std::vector<Weapon>& ranged) {
    entries_.clear();
    entries_.push_back({HotkeyType::None, {}, kNone, {}});
    // Each discipline the character has, its powers up to its dots (none
    // for a passive one).
    for (const formats::StatCategory& category : c.rules().stats) {
        if (!formats::iequals(category.key, "Disciplines")) {
            continue;
        }
        for (const formats::StatDef& d : category.stats) {
            if (d.disabled || c.current(d.internal_name) < 0) {
                continue;
            }
            Entry e{HotkeyType::Discipline, d.internal_name, d.name.empty() ? d.internal_name : d.name, {}};
            if (formats::vdata_field(d.fields, "Is_Passive") != "1") {
                for (int level = 1; level <= c.current(d.internal_name); ++level) {
                    e.choices.push_back({c.power_name(d.internal_name, level), {}, level});
                }
            }
            entries_.push_back(std::move(e));
        }
    }
    Entry m{HotkeyType::Melee, {}, kMelee, {}}, r{HotkeyType::Ranged, {}, kRanged, {}};
    for (const auto& [name, label] : melee) {
        m.choices.push_back({label, name, 0});
    }
    for (const auto& [name, label] : ranged) {
        r.choices.push_back({label, name, 0});
    }
    entries_.push_back(std::move(m));
    entries_.push_back(std::move(r));
    entries_.push_back({HotkeyType::Bloodpack, {}, "Bloodpack", {}});
    entries_.push_back({HotkeyType::BlueBloodpack, {}, "Blue Bloodpack", {}});
    entries_.push_back({HotkeyType::ElderVitae, {}, "Elder Bloodpack", {}});
    // The keys as they are.
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const sim::Character::Hotkey& h = c.hotkeys[i];
        rows_[i] = Row{};
        for (std::size_t e = 0; e < entries_.size(); ++e) {
            const Entry& en = entries_[e];
            if (en.kind != h.type) {
                continue;
            }
            if (h.type == HotkeyType::Discipline) {
                if (!formats::iequals(en.name, h.name)) {
                    continue;
                }
                rows_[i].entry = static_cast<int>(e);
                if (h.level >= 1 && h.level <= static_cast<int>(en.choices.size())) {
                    rows_[i].choice = h.level - 1;
                }
                break;
            }
            rows_[i].entry = static_cast<int>(e);
            for (std::size_t k = 0; k < en.choices.size(); ++k) {
                if (formats::iequals(en.choices[k].name, h.name)) {
                    rows_[i].choice = static_cast<int>(k);
                }
            }
            break;
        }
    }
    dropped_.reset();
    open_ = true;
}

void HotkeysWindow::close() {
    open_ = false;
    dropped_.reset();
}

std::vector<std::string> HotkeysWindow::list(int slot, bool second) const {
    std::vector<std::string> out;
    if (!second) {
        for (const Entry& e : entries_) {
            out.push_back(e.label);
        }
    } else {
        for (const Choice& c : entries_[static_cast<std::size_t>(rows_[static_cast<std::size_t>(slot)].entry)].choices) {
            out.push_back(c.label);
        }
    }
    return out;
}

HotkeysWindow::Action HotkeysWindow::click(float x, float y) {
    if (!open_) {
        return Action::None;
    }
    if (dropped_) {
        // A pick in the open list (OnTextChanged, 0x101840d0): a category
        // takes its first item, if it has any.
        const auto [slot, second] = *dropped_;
        dropped_.reset();
        const UiRect c = combo(slot, second);
        const auto items = list(slot, second);
        const float h = std::round(kItemH * ui_.height() / 768.0f);
        for (std::size_t k = 0; k < items.size(); ++k) {
            if (vgui::inside({c.x, c.y + c.h + h * static_cast<float>(k), c.w, h}, x, y)) {
                Row& row = rows_[static_cast<std::size_t>(slot)];
                if (!second) {
                    row.entry = static_cast<int>(k);
                    row.choice.reset();
                    if (!entries_[k].choices.empty()) {
                        row.choice = 0;
                    }
                } else {
                    row.choice = static_cast<int>(k);
                }
                return Action::None;
            }
        }
        return Action::None;
    }
    if (vgui::inside(rect(kAccept.x, kAccept.y, kAccept.w, kAccept.h), x, y)) {
        return Action::Accept;
    }
    if (vgui::inside(rect(kCancel.x, kCancel.y, kCancel.w, kCancel.h), x, y)) {
        return Action::Cancel;
    }
    for (int slot = 0; slot < 10; ++slot) {
        if (vgui::inside(combo(slot, false), x, y)) {
            dropped_ = std::pair{slot, false};
        } else if (!entries_[static_cast<std::size_t>(rows_[static_cast<std::size_t>(slot)].entry)].choices.empty() &&
                   vgui::inside(combo(slot, true), x, y)) {
            dropped_ = std::pair{slot, true};
        }
    }
    return Action::None;
}

std::array<sim::Character::Hotkey, 10> HotkeysWindow::keys() const {
    std::array<sim::Character::Hotkey, 10> out{};
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const Row& row = rows_[i];
        const Entry& e = entries_[static_cast<std::size_t>(row.entry)];
        sim::Character::Hotkey& h = out[i];
        h.type = e.kind;
        if (e.kind == HotkeyType::Discipline) {
            h.name = e.name;
            h.level = row.choice ? e.choices[static_cast<std::size_t>(*row.choice)].level : 0;
        } else if (e.kind == HotkeyType::Melee || e.kind == HotkeyType::Ranged) {
            if (row.choice) {
                h.name = e.choices[static_cast<std::size_t>(*row.choice)].name;
            } else {
                h.type = HotkeyType::None;
            }
        }
    }
    return out;
}

void HotkeysWindow::draw() {
    if (!open_) {
        return;
    }
    const float sy = ui_.height() / 768.0f;
    ui_.image("hud/hotkeywindow", rect(0, 0, kWindowW, kWindowH));
    const render::UiFont* heading = ui_.font("PercolatorMedium");
    const render::UiFont* button = ui_.font("Copperplate");
    const render::UiFont* body = ui_.font("ParagraphText");
    if (!body) {
        body = button;
    }
    if (heading) {
        const UiRect t = rect(225, 12, 415, 31);
        ui_.text(*heading, std::floor(t.x + (t.w - ui_.text_width(*heading, kTitle)) / 2), std::floor(t.y + t.h * 0.75f),
                 kTitle, vgui::kTitle);
    }
    // The rows: the key's number, the category and, under it, its pick.
    const auto draw_combo = [&](const UiRect& r, const std::string& text) {
        vgui::box(ui_, r, UiColor::rgba8(0, 0, 0, 160));
        ui_.fill({r.x, r.y, r.w, 1}, vgui::kBorderBright);
        ui_.fill({r.x, r.y, 1, r.h}, vgui::kBorderBright);
        const float b = std::round(r.h * 0.8f);
        ui_.image("interface/charactermaintenance/cm_dropdownbutton_dwn", {r.x + r.w - b - 2, r.y + (r.h - b) / 2, b, b});
        if (body) {
            ui_.text(*body, r.x + std::round(6 * sy), std::floor(r.y + r.h * 0.72f), text, kText);
        }
    };
    for (int slot = 0; slot < 10; ++slot) {
        const float y0 = 130.0f + 80.0f * static_cast<float>(slot % 5);
        if (heading) {
            const UiRect n = rect(slot < 5 ? 23.0f : 793.0f, y0 - 63.0f, 50, 31);
            const std::string label = slot == 9 ? "0" : std::to_string(slot + 1);
            ui_.text(*heading, std::floor(n.x + (n.w - ui_.text_width(*heading, label)) / 2), std::floor(n.y + n.h * 0.75f),
                     label, kText);
        }
        const Row& row = rows_[static_cast<std::size_t>(slot)];
        const Entry& e = entries_[static_cast<std::size_t>(row.entry)];
        draw_combo(combo(slot, false), e.label);
        if (!e.choices.empty()) {
            draw_combo(combo(slot, true), row.choice ? e.choices[static_cast<std::size_t>(*row.choice)].label : "");
        }
    }
    for (const auto& [r, label] : {std::pair{kAccept, "Accept"}, std::pair{kCancel, "Cancel"}}) {
        const UiRect b = rect(r.x, r.y, r.w, r.h);
        vgui::box(ui_, b, UiColor::rgba8(0, 0, 0, 160));
        if (button) {
            ui_.text(*button, std::floor(b.x + (b.w - ui_.text_width(*button, label)) / 2), std::floor(b.y + b.h * 0.72f),
                     label, kText);
        }
    }
    // The open list over everything.
    if (dropped_ && body) {
        const auto [slot, second] = *dropped_;
        const UiRect c = combo(slot, second);
        const auto items = list(slot, second);
        const float h = std::round(kItemH * sy);
        const UiRect all{c.x, c.y + c.h, c.w, h * static_cast<float>(items.size())};
        ui_.fill(all, vgui::kListBg);
        vgui::box(ui_, all);
        for (std::size_t k = 0; k < items.size(); ++k) {
            ui_.text(*body, c.x + std::round(6 * sy), std::floor(c.y + c.h + h * static_cast<float>(k) + h * 0.72f), items[k],
                     kText);
        }
    }
}

} // namespace openbl::ui
