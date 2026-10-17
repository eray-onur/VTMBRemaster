#include "openbl/ui/load_dialog.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace openbl::ui {

namespace {

using render::UiColor;
using render::UiRect;

// LoadGameDialog.res: the frame, 786x390 (centred on the screen), and its
// controls, in 1024x768 units from the frame's corner.
constexpr float kFrameW = 786, kFrameH = 390;
constexpr UiRect kList{20, 98, 750, 244};
constexpr UiRect kDelete{20, 352, 206, 24}, kLoad{286, 352, 136, 24}, kCancel{430, 352, 90, 24};
// Measured on footage of the original at 1280x720: the title's baseline, the
// divider (interface/charactermaintenance/cm_divider), the help text's
// baselines, the list's header and rows, and the buttons' text.
constexpr float kTitleBaseline = 28;
constexpr UiRect kDivider{21, 25.7f, 497, 32};
constexpr float kHelpX = 21, kHelpBaseline = 70.6f, kHelpPitch = 23.5f;
constexpr float kHeaderHeight = 17, kHeaderBaseline = 15; // From the list's top.
constexpr float kRowsTop = 21, kRowPitch = 21.33f, kRowHeight = 19.2f, kRowBaseline = 17.9f;
constexpr float kTextInset = 3.5f;
constexpr float kColumns[] = {0, 260.4f, 462.8f, 557.2f}; // From the list's left.
constexpr float kScrollWidth = 14.4f;
constexpr float kButtonTextX = 6, kButtonBaseline = 18.7f;

// The scheme's (trackerscheme.res) and the footage's colours.
const UiColor kFrame = UiColor::rgba8(55, 44, 37);
const UiColor kBorderDark = UiColor::rgba8(40, 30, 21);
const UiColor kBorderBright = UiColor::rgba8(145, 128, 128);
const UiColor kListBg = UiColor::rgba8(77, 63, 47);
const UiColor kSelected = UiColor::rgba8(85, 16, 21);
const UiColor kRowText = UiColor::rgba8(232, 221, 206);
const UiColor kBright = UiColor::rgba8(255, 255, 255);
const UiColor kDim = UiColor::rgba8(150, 159, 142);
const UiColor kTitle = UiColor::rgba8(163, 0, 12);

bool inside(const UiRect& r, float x, float y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

} // namespace

LoadDialog::LoadDialog(render::UiRenderer& ui, const formats::Localization& strings) : ui_(ui), strings_(strings) {}

void LoadDialog::open(std::vector<game::SaveSummary> saves) {
    saves_ = std::move(saves);
    selected_ = 0;
    first_ = 0;
}

const game::SaveSummary* LoadDialog::selected() const {
    return selected_ < saves_.size() ? &saves_[selected_] : nullptr;
}

std::string LoadDialog::text(const char* token, const char* fallback) const {
    const auto it = strings_.tokens.find(token);
    return it != strings_.tokens.end() ? it->second : fallback;
}

UiRect LoadDialog::rect(float x, float y, float w, float h) const {
    // The .res units stretch with the screen; the frame is centred.
    const float sx = ui_.width() / 1024.0f, sy = ui_.height() / 768.0f;
    const float fx = std::floor((ui_.width() - kFrameW * sx) / 2), fy = std::floor((ui_.height() - kFrameH * sy) / 2);
    return {std::floor(fx + x * sx), std::floor(fy + y * sy), std::round(w * sx), std::round(h * sy)};
}

std::size_t LoadDialog::visible_rows() const {
    return static_cast<std::size_t>((kList.h - kRowsTop) / kRowPitch);
}

void LoadDialog::scroll(int rows) {
    const std::size_t shown = visible_rows();
    const std::size_t last = saves_.size() > shown ? saves_.size() - shown : 0;
    const long long first = static_cast<long long>(first_) + rows;
    first_ = static_cast<std::size_t>(std::clamp<long long>(first, 0, static_cast<long long>(last)));
}

LoadDialog::Action LoadDialog::click(float x, float y, bool double_click) {
    auto in = [&](const UiRect& r) { return inside(rect(r.x, r.y, r.w, r.h), x, y); };
    if (in(kLoad)) {
        return selected() ? Action::Load : Action::None;
    }
    if (in(kCancel)) {
        return Action::Cancel;
    }
    // The scroll bar's arrows, then the rows.
    const UiRect up{kList.x + kList.w - kScrollWidth, kList.y, kScrollWidth, kScrollWidth};
    const UiRect down{kList.x + kList.w - kScrollWidth, kList.y + kList.h - kScrollWidth, kScrollWidth, kScrollWidth};
    if (in(up)) {
        scroll(-1);
        return Action::None;
    }
    if (in(down)) {
        scroll(1);
        return Action::None;
    }
    for (std::size_t i = 0; i < visible_rows() && first_ + i < saves_.size(); ++i) {
        const UiRect row{kList.x + 1, kList.y + kRowsTop + kRowPitch * static_cast<float>(i),
                         kList.w - kScrollWidth - 2, kRowPitch};
        if (in(row)) {
            const bool again = selected_ == first_ + i;
            selected_ = first_ + i;
            return again && double_click ? Action::Load : Action::None;
        }
    }
    return Action::None;
}

void LoadDialog::draw() {
    auto box = [&](const UiRect& r, std::optional<UiColor> fill) {
        // VGUI's sunken border: dark above and to the left, bright below and to the right.
        if (fill) {
            ui_.fill(r, *fill);
        }
        ui_.fill({r.x, r.y, r.w, 1}, kBorderDark);
        ui_.fill({r.x, r.y, 1, r.h}, kBorderDark);
        ui_.fill({r.x, r.y + r.h - 1, r.w, 1}, kBorderBright);
        ui_.fill({r.x + r.w - 1, r.y, 1, r.h}, kBorderBright);
    };
    // Fonts measured on the footage at 720 (text widths): Vamp_MainFont 26
    // for the title, help and buttons, Tahoma 20 for the rows and 16 for
    // the header; larger than the scheme's sizes for 720 by about 1.25.
    const float h = ui_.height();
    auto px = [&](float size) { return static_cast<int>(std::lround(size * h / 720.0f)); };
    const render::UiFont* caps = ui_.face("Vamp_MainFont", px(26));
    const render::UiFont* rows = ui_.face("Tahoma", px(20), 500);
    const render::UiFont* header = ui_.face("Tahoma", px(16), 0);

    // The frame, its title over the divider, and the help.
    const UiRect frame = rect(0, 0, kFrameW, kFrameH);
    box(frame, kFrame);
    if (caps) {
        const std::string title = text("GameUI_LoadGame", "Vampire:  Load Game");
        const float tw = ui_.text_width(*caps, title);
        ui_.text(*caps, std::floor(frame.x + (frame.w - tw) / 2), rect(0, kTitleBaseline, 0, 0).y, title, kTitle);
    }
    ui_.image("interface/charactermaintenance/cm_divider", rect(kDivider.x, kDivider.y, kDivider.w, kDivider.h));
    if (caps) {
        std::istringstream help(text("GameUI_LoadGameHelp", "Select a saved game in the list below,\nthen click 'Load game'."));
        std::string line;
        for (float y = kHelpBaseline; std::getline(help, line); y += kHelpPitch) {
            std::erase(line, '\r'); // The file's line ends.
            const UiRect at = rect(kHelpX, y, 0, 0);
            ui_.text(*caps, at.x, at.y, line, kBright);
        }
    }

    // The list: a header with its columns, the rows, a scroll bar.
    const UiRect list = rect(kList.x, kList.y, kList.w, kList.h);
    box(list, kListBg);
    const UiRect head = rect(kList.x, kList.y, kList.w - kScrollWidth, kHeaderHeight);
    ui_.fill({head.x + 1, head.y + 1, head.w - 1, head.h - 1}, kFrame);
    ui_.fill({head.x + 1, head.y + head.h - 1, head.w - 1, 1}, kBorderBright);
    const char* titles[][2] = {{"GameUI_SavedGame", "Saved Game"},
                               {"GameUI_Map", "Map"},
                               {"GameUI_ElapsedTime", "Elapsed Time"},
                               {"GameUI_TimeStamp", "Time Stamp"}};
    for (std::size_t c = 0; c < 4; ++c) {
        const UiRect col = rect(kList.x + kColumns[c], kList.y, 0, kHeaderBaseline);
        if (c > 0) {
            ui_.fill({col.x, head.y + 1, 1, head.h - 2}, kBorderBright);
        }
        if (header) {
            ui_.text(*header, col.x + std::round(kTextInset * ui_.width() / 1024.0f), col.y + col.h,
                     text(titles[c][0], titles[c][1]), kBright);
        }
    }
    for (std::size_t i = 0; i < visible_rows() && first_ + i < saves_.size(); ++i) {
        const game::SaveSummary& s = saves_[first_ + i];
        const float top = kList.y + kRowsTop + kRowPitch * static_cast<float>(i);
        const bool selected = first_ + i == selected_;
        if (selected) {
            const UiRect r = rect(kList.x, top, kList.w - kScrollWidth, kRowHeight);
            ui_.fill({r.x + 1, r.y, r.w - 1, r.h}, kSelected);
        }
        if (!rows) {
            continue;
        }
        const std::string* cells[] = {&s.name, &s.map, &s.elapsed, &s.stamp};
        for (std::size_t c = 0; c < 4; ++c) {
            const UiRect at = rect(kList.x + kColumns[c] + kTextInset, top + kRowBaseline, 0, 0);
            ui_.text(*rows, at.x, at.y, *cells[c], selected ? kBright : kRowText);
        }
    }
    // The scroll bar: its arrows at the ends of a sunken track.
    const UiRect track = rect(kList.x + kList.w - kScrollWidth, kList.y, kScrollWidth, kList.h);
    ui_.fill({track.x, track.y + 1, track.w - 1, track.h - 2}, kFrame);
    for (const bool up : {true, false}) {
        const UiRect b = rect(kList.x + kList.w - kScrollWidth, up ? kList.y : kList.y + kList.h - kScrollWidth,
                              kScrollWidth, kScrollWidth);
        box({b.x + 1, b.y + 1, b.w - 2, b.h - 2}, std::nullopt);
        // A small triangle, row by row.
        const float cx = b.x + b.w / 2, half = std::floor(b.w / 4);
        for (float k = 0; k < half; ++k) {
            const float y = up ? b.y + b.h / 2 - half / 2 + k : b.y + b.h / 2 + half / 2 - k;
            ui_.fill({std::floor(cx - k), std::floor(y), 2 * k + 1, 1}, kDim);
        }
    }

    // The buttons. Deleting is not there yet: its button is dim.
    auto button = [&](const UiRect& r, const std::string& label, bool enabled) {
        box(rect(r.x, r.y, r.w, r.h), std::nullopt);
        if (caps) {
            const UiRect at = rect(r.x + kButtonTextX, r.y + kButtonBaseline, 0, 0);
            ui_.text(*caps, at.x, at.y, label, enabled ? kBright : kDim);
        }
    };
    button(kDelete, text("GameUI_Delete", "Delete saved game"), false);
    button(kLoad, text("GameUI_Load", "Load game"), selected() != nullptr);
    button(kCancel, text("GameUI_Cancel", "Cancel"), true);
}

} // namespace openbl::ui
