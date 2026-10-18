#include "openbl/ui/load_dialog.hpp"

#include "openbl/ui/vgui.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace openbl::ui {

namespace {

using render::UiColor;
using render::UiRect;
using namespace vgui;

// The .res files: the frame, 786 wide (centred on the screen), and its
// controls, in 1024x768 units from the frame's corner. LoadGameDialog.res
// and SaveGameDialog.res differ in the frame's height, the list's place and
// the buttons' row.
struct Layout {
    float frame_h;
    UiRect list;
    float buttons_y;
};
constexpr float kFrameW = 786;
constexpr Layout kLoadLayout{390, {20, 98, 750, 244}, 352};
constexpr Layout kSaveLayout{414, {16, 138, 750, 230}, 378};
constexpr float kDeleteX = 20, kDeleteW = 206, kActionX = 286, kActionW = 136, kCancelX = 430, kCancelW = 90;
constexpr float kButtonH = 24;
// Measured on footage of the original's load menu at 1280x720: the title's
// baseline, the divider (interface/charactermaintenance/cm_divider), the
// help text's baselines, the list's header and rows, and the buttons' text.
// The save menu is taken to place them alike.
constexpr float kTitleBaseline = 28;
constexpr UiRect kDivider{21, 25.7f, 497, 32};
constexpr float kHelpX = 21, kHelpBaseline = 70.6f, kHelpPitch = 23.5f;
// The help label's height in the .res: the save menu's four lines are fitted
// into it (smaller and closer than the load menu's two; not measured).
constexpr float kHelpHeight = 90;
constexpr float kHeaderHeight = 17, kHeaderBaseline = 15; // From the list's top.
constexpr float kRowsTop = 21, kRowPitch = 21.33f, kRowHeight = 19.2f, kRowBaseline = 17.9f;
constexpr float kTextInset = 3.5f;
constexpr float kColumns[] = {0, 260.4f, 462.8f, 557.2f}; // From the list's left.
constexpr float kScrollWidth = 14.4f;
constexpr float kButtonTextX = 6, kButtonBaseline = 18.7f;

} // namespace

LoadDialog::LoadDialog(render::UiRenderer& ui, const formats::Localization& strings) : ui_(ui), strings_(strings) {}

void LoadDialog::open(std::vector<game::SaveSummary> saves, Mode mode) {
    mode_ = mode;
    saves_ = std::move(saves);
    if (mode_ == Mode::Save) {
        // Only OpenBL's own saves can be overwritten.
        std::erase_if(saves_, [](const game::SaveSummary& s) { return !s.openbl; });
    }
    selected_ = 0;
    first_ = 0;
    new_name_.clear();
}

std::size_t LoadDialog::rows() const {
    return saves_.size() + (mode_ == Mode::Save ? 1 : 0);
}

const game::SaveSummary* LoadDialog::selected() const {
    const std::size_t index = mode_ == Mode::Save ? selected_ - 1 : selected_;
    return (mode_ == Mode::Load || selected_ > 0) && index < saves_.size() ? &saves_[index] : nullptr;
}

bool LoadDialog::can_delete() const {
    const game::SaveSummary* s = selected();
    return s && s->openbl;
}

void LoadDialog::type(std::string_view text, bool backspace) {
    if (!new_save_selected()) {
        return;
    }
    if (backspace && !new_name_.empty()) {
        new_name_.pop_back();
    }
    for (const char c : text) {
        if (static_cast<unsigned char>(c) >= 32 && new_name_.size() < 64) {
            new_name_ += c;
        }
    }
}

std::string LoadDialog::text(const char* token, const char* fallback) const {
    const auto it = strings_.tokens.find(token);
    return it != strings_.tokens.end() ? it->second : fallback;
}

UiRect LoadDialog::rect(float x, float y, float w, float h) const {
    // The .res units stretch with the screen; the frame is centred.
    const Layout& l = mode_ == Mode::Save ? kSaveLayout : kLoadLayout;
    const float sx = ui_.width() / 1024.0f, sy = ui_.height() / 768.0f;
    const float fx = std::floor((ui_.width() - kFrameW * sx) / 2), fy = std::floor((ui_.height() - l.frame_h * sy) / 2);
    return {std::floor(fx + x * sx), std::floor(fy + y * sy), std::round(w * sx), std::round(h * sy)};
}

std::size_t LoadDialog::visible_rows() const {
    const Layout& l = mode_ == Mode::Save ? kSaveLayout : kLoadLayout;
    return static_cast<std::size_t>((l.list.h - kRowsTop) / kRowPitch);
}

void LoadDialog::scroll(int rows_by) {
    const std::size_t shown = visible_rows();
    const std::size_t last = rows() > shown ? rows() - shown : 0;
    const long long first = static_cast<long long>(first_) + rows_by;
    first_ = static_cast<std::size_t>(std::clamp<long long>(first, 0, static_cast<long long>(last)));
}

LoadDialog::Action LoadDialog::click(float x, float y, bool double_click) {
    const Layout& l = mode_ == Mode::Save ? kSaveLayout : kLoadLayout;
    const UiRect& list = l.list;
    auto in = [&](const UiRect& r) { return inside(rect(r.x, r.y, r.w, r.h), x, y); };
    if (in({kActionX, l.buttons_y, kActionW, kButtonH})) {
        if (mode_ == Mode::Save) {
            return Action::Save;
        }
        return selected() ? Action::Load : Action::None;
    }
    if (in({kDeleteX, l.buttons_y, kDeleteW, kButtonH})) {
        return can_delete() ? Action::Delete : Action::None;
    }
    if (in({kCancelX, l.buttons_y, kCancelW, kButtonH})) {
        return Action::Cancel;
    }
    // The scroll bar's arrows, then the rows.
    const UiRect up{list.x + list.w - kScrollWidth, list.y, kScrollWidth, kScrollWidth};
    const UiRect down{list.x + list.w - kScrollWidth, list.y + list.h - kScrollWidth, kScrollWidth, kScrollWidth};
    if (in(up)) {
        scroll(-1);
        return Action::None;
    }
    if (in(down)) {
        scroll(1);
        return Action::None;
    }
    for (std::size_t i = 0; i < visible_rows() && first_ + i < rows(); ++i) {
        const UiRect row{list.x + 1, list.y + kRowsTop + kRowPitch * static_cast<float>(i), list.w - kScrollWidth - 2,
                         kRowPitch};
        if (in(row)) {
            const bool again = selected_ == first_ + i;
            selected_ = first_ + i;
            if (again && double_click) {
                return mode_ == Mode::Save ? Action::Save : Action::Load;
            }
            return Action::None;
        }
    }
    return Action::None;
}

void LoadDialog::draw() {
    const bool saving = mode_ == Mode::Save;
    const Layout& l = saving ? kSaveLayout : kLoadLayout;
    const UiRect& kList = l.list;
    auto box = [&](const UiRect& r, std::optional<UiColor> fill) { vgui::box(ui_, r, fill); };
    // Fonts measured on the footage at 720 (text widths): Vamp_MainFont 26
    // for the title, help and buttons, Tahoma 20 for the rows and 16 for
    // the header; larger than the scheme's sizes for 720 by about 1.25.
    const float h = ui_.height();
    auto px = [&](float size) { return static_cast<int>(std::lround(size * h / 720.0f)); };
    const render::UiFont* caps = ui_.face("Vamp_MainFont", px(26));
    const render::UiFont* small_caps = ui_.face("Vamp_MainFont", px(23));
    const render::UiFont* row_font = ui_.face("Tahoma", px(20), 500);
    const render::UiFont* header = ui_.face("Tahoma", px(16), 0);

    // The frame, its title over the divider, and the help.
    const UiRect frame = rect(0, 0, kFrameW, l.frame_h);
    box(frame, kFrame);
    if (caps) {
        const std::string title = saving ? text("GameUI_SaveGame", "Vampire:  Save Game")
                                         : text("GameUI_LoadGame", "Vampire:  Load Game");
        const float tw = ui_.text_width(*caps, title);
        ui_.text(*caps, std::floor(frame.x + (frame.w - tw) / 2), rect(0, kTitleBaseline, 0, 0).y, title, kTitle);
    }
    ui_.image("interface/charactermaintenance/cm_divider", rect(kDivider.x, kDivider.y, kDivider.w, kDivider.h));
    if (caps && small_caps) {
        std::istringstream help(saving ? text("GameUI_SaveGameHelp",
                                              "Select 'New Saved Game' in the list below\nor a previously saved game\nto overwrite a file.")
                                       : text("GameUI_LoadGameHelp",
                                              "Select a saved game in the list below,\nthen click 'Load game'."));
        std::vector<std::string> lines;
        for (std::string line; std::getline(help, line);) {
            std::erase(line, '\r'); // The file's line ends.
            lines.push_back(line);
        }
        const bool fit = static_cast<float>(lines.size()) * kHelpPitch > kHelpHeight;
        const float pitch = fit ? (kHelpHeight - 6) / static_cast<float>(lines.size()) : kHelpPitch;
        float y = fit ? kHelpBaseline - 4 : kHelpBaseline;
        for (const std::string& line : lines) {
            const UiRect at = rect(kHelpX, y, 0, 0);
            ui_.text(fit ? *small_caps : *caps, at.x, at.y, line, kBright);
            y += pitch;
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
    const std::string empty;
    for (std::size_t i = 0; i < visible_rows() && first_ + i < rows(); ++i) {
        const std::size_t row = first_ + i;
        const float top = kList.y + kRowsTop + kRowPitch * static_cast<float>(i);
        const bool selected = row == selected_;
        if (selected) {
            const UiRect r = rect(kList.x, top, kList.w - kScrollWidth, kRowHeight);
            ui_.fill({r.x + 1, r.y, r.w - 1, r.h}, kSelected);
        }
        if (!row_font) {
            continue;
        }
        std::string new_label;
        const game::SaveSummary* s = saving ? (row > 0 ? &saves_[row - 1] : nullptr) : &saves_[row];
        if (!s) {
            // "New saved game", or the name being typed (a bar after it).
            new_label = new_name_.empty() ? text("GameUI_NewSavedGame", "New saved game")
                                          : new_name_ + (selected ? "_" : "");
        }
        const std::string* cells[] = {s ? &s->name : &new_label, s ? &s->map : &empty, s ? &s->elapsed : &empty,
                                      s ? &s->stamp : &empty};
        for (std::size_t c = 0; c < 4; ++c) {
            const UiRect at = rect(kList.x + kColumns[c] + kTextInset, top + kRowBaseline, 0, 0);
            ui_.text(*row_font, at.x, at.y, *cells[c], selected ? kBright : kRowText);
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

    // The buttons, dim when they would do nothing.
    auto button = [&](float x, float w, const std::string& label, bool enabled) {
        box(rect(x, l.buttons_y, w, kButtonH), std::nullopt);
        if (caps) {
            const UiRect at = rect(x + kButtonTextX, l.buttons_y + kButtonBaseline, 0, 0);
            ui_.text(*caps, at.x, at.y, label, enabled ? kBright : kDim);
        }
    };
    button(kDeleteX, kDeleteW, text("GameUI_Delete", "Delete saved game"), can_delete());
    if (saving) {
        button(kActionX, kActionW, text("GameUI_Save", "Save game"), true);
    } else {
        button(kActionX, kActionW, text("GameUI_Load", "Load game"), selected() != nullptr);
    }
    button(kCancelX, kCancelW, text("GameUI_Cancel", "Cancel"), true);
}

} // namespace openbl::ui
