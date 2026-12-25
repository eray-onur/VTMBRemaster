#include "openbl/ui/mods_dialog.hpp"

#include "openbl/ui/vgui.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <utility>

namespace openbl::ui {

namespace {

using render::UiColor;
using render::UiRect;
using namespace vgui;

// In the load menu's units (1024x768, from the frame's corner), its frame
// made taller for the details and the set's name.
constexpr float kFrameW = 786, kFrameH = 560;
constexpr UiRect kDivider{21, 25.7f, 497, 32};
constexpr float kTitleBaseline = 28, kHelpBaseline = 70.6f, kHelpPitch = 23.5f;
constexpr UiRect kList{20, 106, 750, 214};
constexpr float kRowsTop = 4, kRowPitch = 21.33f, kRowHeight = 19.2f, kRowBaseline = 15.9f;
constexpr float kTick = 13, kNameX = 26, kVersionX = 440, kNoteX = 540;
constexpr UiRect kDetails{20, 328, 750, 142};
constexpr float kDetailPitch = 21;
constexpr UiRect kName{190, 480, 330, 24};
constexpr float kButtonsY = 522, kButtonH = 24, kButtonTextX = 6, kButtonBaseline = 18.7f;
struct Button {
    float x, w;
};
constexpr Button kUp{20, 110}, kDown{136, 126}, kPlay{286, 136}, kCancel{430, 90}, kGameFolder{550, 220}, kInstall{550, 220}; // Install: beside the name.
constexpr std::size_t kRows = 9;

} // namespace

void ModsDialog::open(vfs::ModList list, std::string set) {
    list_ = std::move(list);
    set_ = std::move(set);
    selected_ = first_ = 0;
    if (!busy_) {
        message_.clear();
    }
}

void ModsDialog::put(const std::vector<vfs::ModInfo>& mods) {
    for (std::size_t i = mods.size(); i-- > 0;) {
        list_.put(mods[i]);
    }
    if (!mods.empty()) {
        selected_ = list_.put(mods.front());
        show_selected();
    }
}

void ModsDialog::say(std::string message, bool busy) {
    message_ = std::move(message);
    busy_ = busy;
}

bool ModsDialog::can_play() const {
    return !busy_ && list_.problem().empty() && (set_.empty() || vfs::valid_set_name(set_));
}

UiRect ModsDialog::rect(float x, float y, float w, float h) const {
    const float sx = ui_.width() / 1024.0f, sy = ui_.height() / 768.0f;
    const float fx = std::floor((ui_.width() - kFrameW * sx) / 2), fy = std::floor((ui_.height() - kFrameH * sy) / 2);
    return {std::floor(fx + x * sx), std::floor(fy + y * sy), std::round(w * sx), std::round(h * sy)};
}

std::string ModsDialog::text(const char* token, const char* fallback) const {
    const auto it = strings_.tokens.find(token);
    return it != strings_.tokens.end() ? it->second : fallback;
}

void ModsDialog::scroll(int rows) {
    const std::size_t count = list_.entries().size();
    const auto last = static_cast<long long>(count > kRows ? count - kRows : 0);
    first_ = static_cast<std::size_t>(std::clamp<long long>(static_cast<long long>(first_) + rows, 0, last));
}

void ModsDialog::show_selected() {
    if (selected_ < first_) {
        first_ = selected_;
    } else if (selected_ >= first_ + kRows) {
        first_ = selected_ - kRows + 1;
    }
}

void ModsDialog::type(std::string_view typed, bool backspace) {
    if (backspace && !set_.empty()) {
        set_.pop_back();
    }
    for (const char c : typed) {
        // Only what a set's name can have (vfs::valid_set_name).
        if (set_.size() < 40 && vfs::valid_set_name(std::string("a") + c + "a")) {
            set_ += c;
        }
    }
}

ModsDialog::Action ModsDialog::click(float x, float y, bool double_click) {
    auto in = [&](const UiRect& r) { return inside(rect(r.x, r.y, r.w, r.h), x, y); };
    auto on = [&](const Button& b) { return in({b.x, kButtonsY, b.w, kButtonH}); };
    if (!busy_) {
        message_.clear();
    }
    if (in({kInstall.x, kName.y, kInstall.w, kButtonH})) {
        return busy_ ? Action::None : Action::Install;
    }
    if (on(kPlay)) {
        return can_play() ? Action::Play : Action::None;
    }
    if (on(kCancel)) {
        return Action::Cancel;
    }
    if (on(kGameFolder)) {
        return Action::GameFolder;
    }
    if (on(kUp) || on(kDown)) {
        selected_ = list_.move(selected_, on(kUp) ? -1 : 1);
        show_selected();
        return Action::None;
    }
    for (std::size_t i = 0; i < kRows && first_ + i < list_.entries().size(); ++i) {
        const float top = kList.y + kRowsTop + kRowPitch * static_cast<float>(i);
        if (!in({kList.x + 1, top, kList.w - 2, kRowPitch})) {
            continue;
        }
        const bool again = selected_ == first_ + i;
        selected_ = first_ + i;
        // The tick, or a double click anywhere on the row.
        if (in({kList.x + 1, top, kNameX - 2, kRowPitch}) || (again && double_click)) {
            list_.toggle(selected_);
        }
        break;
    }
    return Action::None;
}

void ModsDialog::draw() {
    const float h = ui_.height();
    auto px = [&](float size) { return static_cast<int>(std::lround(size * h / 720.0f)); };
    const render::UiFont* caps = ui_.face("Vamp_MainFont", px(26));
    const render::UiFont* row_font = ui_.face("Tahoma", px(20), 500);
    const render::UiFont* small = ui_.face("Tahoma", px(17), 0);
    const auto& entries = list_.entries();

    const UiRect frame = rect(0, 0, kFrameW, kFrameH);
    box(ui_, frame, kFrame);
    if (caps) {
        const std::string title = "Vampire:  Mods";
        ui_.text(*caps, std::floor(frame.x + (frame.w - ui_.text_width(*caps, title)) / 2),
                 rect(0, kTitleBaseline, 0, 0).y, title, kTitle);
    }
    ui_.image("interface/charactermaintenance/cm_divider", rect(kDivider.x, kDivider.y, kDivider.w, kDivider.h));
    if (caps) {
        float y = kHelpBaseline;
        for (const char* line : {"Tick the mods to play. Of two that change the same thing,",
                                 "the one lower in the list wins."}) {
            const UiRect at = rect(kDivider.x, y, 0, 0);
            ui_.text(*caps, at.x, at.y, line, kBright);
            y += kHelpPitch;
        }
    }

    // Text cut to a width, "..." after it.
    auto cut = [&](const render::UiFont& font, std::string s, float width) {
        if (ui_.text_width(font, s) <= width) {
            return s;
        }
        while (!s.empty() && ui_.text_width(font, s + "...") > width) {
            // Whole UTF-8 characters.
            while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xc0) == 0x80) {
                s.pop_back();
            }
            if (!s.empty()) {
                s.pop_back();
            }
        }
        return s + "...";
    };

    const UiRect list = rect(kList.x, kList.y, kList.w, kList.h);
    box(ui_, list, kListBg);
    if (entries.empty() && row_font) {
        const UiRect at = rect(kList.x + 8, kList.y + kRowsTop + kRowBaseline, 0, 0);
        ui_.text(*row_font, at.x, at.y, "No mods found beside the game or in OpenBL's mods folder.", kRowText);
    }
    for (std::size_t i = 0; i < kRows && first_ + i < entries.size(); ++i) {
        const std::size_t row = first_ + i;
        const vfs::ModList::Entry& e = entries[row];
        const float top = kList.y + kRowsTop + kRowPitch * static_cast<float>(i);
        if (row == selected_) {
            const UiRect r = rect(kList.x, top, kList.w, kRowHeight);
            ui_.fill({r.x + 1, r.y, r.w - 2, r.h}, kSelected);
        }
        const UiRect tick = rect(kList.x + 6, top + (kRowHeight - kTick) / 2, 0, kTick);
        const UiRect square{tick.x, tick.y, tick.h, tick.h};
        box(ui_, square, kField);
        if (e.on) {
            const float in = std::max(2.0f, std::round(tick.h / 5));
            ui_.fill({square.x + in, square.y + in, square.w - 2 * in, square.h - 2 * in}, kHighlight);
        }
        if (!row_font) {
            continue;
        }
        // Not ticked, but another needs it.
        const bool added = !e.on && std::any_of(list_.order().mods.begin(), list_.order().mods.end(),
                                                [&](const vfs::ModInfo& m) { return m.id == e.mod.id; });
        const std::string note = !e.mod.problem.empty() ? "cannot be used" : added ? "added: needed" : "";
        const UiColor color = !e.mod.problem.empty() ? kDim : row == selected_ ? kBright : kRowText;
        const std::pair<float, const std::string*> cells[] = {
            {kNameX, &e.mod.name}, {kVersionX, &e.mod.version}, {kNoteX, &note}};
        for (std::size_t c = 0; c < 3; ++c) {
            const float end = c + 1 < 3 ? cells[c + 1].first : kList.w - 20;
            const UiRect at = rect(kList.x + cells[c].first, top + kRowBaseline, end - cells[c].first - 6, 0);
            ui_.text(*row_font, at.x, at.y, cut(*row_font, *cells[c].second, at.w), color);
        }
    }
    // More rows above or below.
    for (const bool up : {true, false}) {
        if (up ? first_ > 0 : first_ + kRows < entries.size()) {
            const UiRect at = rect(kList.x + kList.w - 10, up ? kList.y + 10 : kList.y + kList.h - 10, 0, 0);
            arrow(ui_, at.x, at.y, std::floor(5 * h / 768.0f), up, kBright);
        }
    }

    // Why they cannot be played, else what will be added; then what the
    // selected mod says of itself, as much as there is room for.
    const UiRect details = rect(kDetails.x, kDetails.y, kDetails.w, kDetails.h);
    box(ui_, details);
    if (small) {
        std::vector<std::pair<std::string, UiColor>> lines;
        const float width = details.w - 16 * ui_.width() / 1024.0f;
        auto add = [&](const std::string& s, UiColor color) {
            std::istringstream paragraphs(s);
            for (std::string paragraph; std::getline(paragraphs, paragraph);) {
                std::istringstream words(paragraph);
                std::string line;
                for (std::string word; words >> word;) {
                    const std::string longer = line.empty() ? word : line + " " + word;
                    if (!line.empty() && ui_.text_width(*small, longer) > width) {
                        lines.emplace_back(line, color);
                        line = word;
                    } else {
                        line = longer;
                    }
                }
                if (!line.empty()) {
                    lines.emplace_back(cut(*small, line, width), color);
                }
            }
        };
        add(message_, kHighlight);
        if (!list_.problem().empty()) {
            add("These cannot be played: " + list_.problem(), kHighlight);
        }
        for (const std::string& note : list_.order().notes) {
            add(note, kHighlight);
        }
        if (selected_ < entries.size()) {
            const vfs::ModInfo& mod = entries[selected_].mod;
            if (!mod.problem.empty()) {
                add(mod.problem, kHighlight);
            }
            add(mod.name + (mod.author.empty() ? "" : ", by " + mod.author), kBright);
            add(mod.description, kRowText);
            std::string needs;
            for (const vfs::ModInfo::Need& need : mod.needs) {
                needs += (needs.empty() ? "Needs " : ", ") + need.id +
                         (need.version.empty() ? "" : " " + need.version);
            }
            add(needs, kRowText);
            if (!mod.manifest) {
                add("Made for the original game" +
                        std::string(mod.native_code.empty() ? "." : "; its own program code (dlls) does not run in OpenBL."),
                    kRowText);
            }
            add(reinterpret_cast<const char*>(std::filesystem::path(mod.dir).make_preferred().u8string().c_str()), kDim);
        }
        const auto room = static_cast<std::size_t>((kDetails.h - 6) / kDetailPitch);
        for (std::size_t i = 0; i < lines.size() && i < room; ++i) {
            const UiRect at = rect(kDetails.x + 8, kDetails.y + 18 + kDetailPitch * static_cast<float>(i), 0, 0);
            ui_.text(*small, at.x, at.y, lines[i].first, lines[i].second);
        }
    }

    if (caps) {
        const UiRect label = rect(kDivider.x, kName.y + kButtonBaseline, 0, 0);
        ui_.text(*caps, label.x, label.y, "Name (optional)", kBright);
    }
    box(ui_, rect(kName.x, kName.y, kName.w, kName.h), kField);
    if (row_font) {
        const UiRect at = rect(kName.x + 6, kName.y + 17.5f, 0, 0);
        ui_.text(*row_font, at.x, at.y, set_ + "_", set_.empty() || vfs::valid_set_name(set_) ? kBright : kDim);
    }

    auto button = [&](const Button& b, const std::string& label, bool enabled, float y = kButtonsY) {
        box(ui_, rect(b.x, y, b.w, kButtonH));
        if (caps) {
            const UiRect at = rect(b.x + kButtonTextX, y + kButtonBaseline, 0, 0);
            ui_.text(*caps, at.x, at.y, label, enabled ? kBright : kDim);
        }
    };
    button(kUp, "Move up", selected_ > 0 && selected_ < entries.size());
    button(kDown, "Move down", selected_ + 1 < entries.size());
    button(kPlay, "Play", can_play());
    button(kCancel, text("GameUI_Cancel", "Cancel"), true);
    button(kGameFolder, "Game folder...", true);
    button(kInstall, "Install a mod...", !busy_, kName.y);
}

} // namespace openbl::ui
