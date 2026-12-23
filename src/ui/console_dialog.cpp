#include "openbl/ui/console_dialog.hpp"

#include "openbl/ui/vgui.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace openbl::ui {

namespace {

using render::UiColor;
using render::UiRect;

// TrackerScheme's colours as the console shows them (measured at 1280x720).
const UiColor kControlBg = UiColor::rgba8(57, 47, 37);     // ControlBG: the frame, buttons, the list.
const UiColor kControlDarkBg = UiColor::rgba8(40, 30, 21); // ControlDarkBG: the scroll bar's track.
const UiColor kWindowBg = UiColor::rgba8(32, 32, 32);      // WindowBG: the output and the entry.
const UiColor kText = UiColor::rgba8(216, 222, 211);       // BaseText / ControlText: Print's, the entry's.
const UiColor kDeveloper = UiColor::rgba8(177, 167, 98);   // BrightControlText: DPrint's.
const UiColor kDim = UiColor::rgba8(150, 159, 142);        // DimBaseText: the list's rows, the arrows.
const UiColor kBright = UiColor::rgba8(255, 255, 255);     // The title, Submit.
const UiColor kBorderBright = UiColor::rgba8(145, 128, 128);
const UiColor kBorderDark = UiColor::rgba8(40, 30, 21);
const UiColor kSelection = UiColor::rgba8(90, 24, 24); // SelectionBG: the list's row under the mouse.

// The frame's own parts at 1280x720, in pixels (vgui's Frame lays them out;
// scaled with the screen's height, OpenBL's): the title bar's buttons, 18
// square, 7 down, the close button's left 32 from the frame's right and the
// minimize button's 57; the icon at (8, 7); the title's text.
constexpr float kButtonSize = 18, kButtonTop = 7, kCloseFromRight = 32, kMinimizeFromRight = 57;
constexpr float kIconX = 8, kIconY = 7, kIconW = 22, kIconH = 16;
constexpr float kTitleX = 29, kTitleBaseline = 22;
// The scroll bar (17 wide, its arrow buttons 18 tall), the rows' pitch, the
// text's inset; the list's rows (22 tall, the text 7 in); Submit's text.
constexpr float kScrollW = 17, kArrowH = 18;
constexpr float kRowPitch = 13, kTextInset = 3;
constexpr float kMenuRow = 22, kMenuTextX = 7, kMenuPadRight = 6;
constexpr float kSubmitTextX = 7;
// The list's rows (0x10012a3e: seven, the seventh "...").
constexpr int kMenuRows = 7;
// The entry takes 255 characters (GetText's buffer, 0x10012c71).
constexpr std::size_t kMaxEntry = 255;
// Sizing the frame: how near its edge the mouse takes hold, and the
// smallest it goes (OpenBL's).
constexpr float kGrip = 4, kMinW = 300, kMinH = 150;

// A raised border: bright above and to the left, dark below and to the right.
void raised(render::UiRenderer& ui, const UiRect& r, UiColor fill) {
    ui.fill(r, fill);
    ui.fill({r.x, r.y, r.w, 1}, kBorderBright);
    ui.fill({r.x, r.y, 1, r.h}, kBorderBright);
    ui.fill({r.x, r.y + r.h - 1, r.w, 1}, kBorderDark);
    ui.fill({r.x + r.w - 1, r.y, 1, r.h}, kBorderDark);
}

// What SDL types (UTF-8) as the fonts' Windows-1252: ASCII and Latin-1;
// anything else is dropped.
std::string to_1252(std::string_view utf8) {
    std::string out;
    for (std::size_t i = 0; i < utf8.size(); ++i) {
        const auto c = static_cast<unsigned char>(utf8[i]);
        if (c < 0x80) {
            if (c >= 0x20) {
                out += static_cast<char>(c);
            }
        } else if ((c & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
            const unsigned code = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu);
            if (code >= 0xA0 && code <= 0xFF) {
                out += static_cast<char>(code);
            }
            ++i;
        } else if ((c & 0xF0) == 0xE0) {
            i += 2;
        } else if ((c & 0xF8) == 0xF0) {
            i += 3;
        }
    }
    return out;
}

} // namespace

void ConsoleDialog::open(bool in_game) {
    in_game_ = in_game;
    if (!open_) {
        open_ = true;
        caret_time_ = now_;
        hovered_ = -1;
        drag_ = Drag::None;
    }
}

void ConsoleDialog::close() {
    open_ = false;
    drag_ = Drag::None;
    menu_visible_ = false;
}

void ConsoleDialog::place_initially() {
    // CGameConsole::Initialize (0x10003c40): 40 units in from the top left,
    // 560 by 400 units, no larger than the screen less those margins.
    const float W = ui_.width(), H = ui_.height();
    const float off = std::trunc(W / 1024.0f * 40.0f);
    x_ = off;
    y_ = off;
    w_ = std::trunc(std::min(W / 1024.0f * 560.0f, W - 2 * off));
    h_ = std::trunc(std::min(H / 768.0f * 400.0f, H - 2 * off));
    screen_w_ = W;
    screen_h_ = H;
    placed_ = true;
}

ConsoleDialog::Layout ConsoleDialog::layout() const {
    Layout l;
    const float W = screen_w_, H = screen_h_;
    l.s = H / 720.0f;
    const float s = l.s;
    // PerformLayout (0x10012e40), its lengths truncated as there.
    const float inset = std::trunc(W / 1024.0f * 8.0f), entry_h = std::trunc(H / 768.0f * 24.0f),
                top_h = std::trunc(H / 768.0f * 28.0f), entry_inset = std::trunc(W / 1024.0f * 4.0f),
                submit_w = std::trunc(W / 1024.0f * 64.0f);
    l.frame = {x_, y_, w_, h_};
    l.history = {x_ + inset, y_ + inset + top_h, w_ - 2 * inset, h_ - 2 * (entry_inset + inset) - top_h - entry_h};
    const float entry_y = h_ - 2 * entry_inset - entry_h;
    l.entry = {x_ + inset, y_ + entry_y, w_ - 3 * inset - submit_w, entry_h};
    l.submit = {x_ + w_ - submit_w - inset, y_ + entry_y, submit_w, entry_h};
    const float b = std::round(kButtonSize * s);
    l.close = {x_ + w_ - std::round(kCloseFromRight * s), y_ + std::round(kButtonTop * s), b, b};
    l.minimize = {x_ + w_ - std::round(kMinimizeFromRight * s), y_ + std::round(kButtonTop * s), b, b};
    l.icon = {x_ + std::round(kIconX * s), y_ + std::round(kIconY * s), std::round(kIconW * s), std::round(kIconH * s)};
    // The list under the entry (0x10013030): 32 units below the entry's top.
    l.menu = {x_ + inset, y_ + entry_y + std::trunc(H / 768.0f * 32.0f), 0, 0};
    // The output's scroll bar, inside its border on the right.
    const float sw = std::round(kScrollW * s), ah = std::round(kArrowH * s);
    l.scroll = {l.history.x + l.history.w - 1 - sw, l.history.y, sw, l.history.h - 2};
    l.up = {l.scroll.x, l.scroll.y, sw, ah};
    l.down = {l.scroll.x, l.scroll.y + l.scroll.h - ah, sw, ah};
    l.track = {l.scroll.x, l.up.y + ah, sw, l.down.y - (l.up.y + ah)};
    const int rows = static_cast<int>(rows_.size()), shown = visible_rows(l);
    if (rows > shown && shown > 0 && l.track.h > 0) {
        const float th = std::max(std::round(8 * s), std::round(l.track.h * static_cast<float>(shown) / rows));
        const float ty = l.track.y + std::round((l.track.h - th) * static_cast<float>(top_) / (rows - shown));
        l.thumb = {l.scroll.x, ty, sw, th};
    }
    return l;
}

int ConsoleDialog::visible_rows(const Layout& l) const {
    return std::max(0, static_cast<int>((l.history.h - 2) / std::round(kRowPitch * l.s)));
}

int ConsoleDialog::max_top(const Layout& l) const {
    return std::max(0, static_cast<int>(rows_.size()) - visible_rows(l));
}

void ConsoleDialog::scroll_by(int rows, const Layout& l) {
    top_ = std::clamp(top_ + rows, 0, max_top(l));
    follow_ = top_ == max_top(l);
}

bool ConsoleDialog::contains(float x, float y) const {
    if (!open_ || !placed_) {
        return false;
    }
    const Layout l = layout();
    return l.frame.contains(x, y) || (menu_visible_ && menu_rect(l).contains(x, y));
}

int ConsoleDialog::menu_rows() const { return menu_visible_ ? std::min(static_cast<int>(list_.size()), kMenuRows) : 0; }

std::string ConsoleDialog::menu_text(int row) const {
    return row == kMenuRows - 1 ? std::string("...") : list_[static_cast<std::size_t>(row)].shown;
}

ConsoleDialog::Rect ConsoleDialog::menu_rect(const Layout& l) const {
    const float s = l.s;
    const render::UiFont* big = ui_.face("Tahoma", static_cast<int>(std::lround(16 * s)), 500);
    if (!big) {
        big = ui_.font("Default");
    }
    float widest = 0;
    for (int i = 0; i < menu_rows(); ++i) {
        widest = std::max(widest, big ? ui_.text_width(*big, menu_text(i)) : 0.0f);
    }
    return {l.menu.x, l.menu.y, std::round((kMenuTextX + kMenuPadRight) * s) + widest,
            menu_rows() * std::round(kMenuRow * s) + 2};
}

void ConsoleDialog::rebuild(const std::string& partial) {
    list_ = console_.completions(partial);
    menu_visible_ = !partial.empty() && !list_.empty();
    hovered_ = -1;
}

void ConsoleDialog::autocomplete(bool reverse) {
    // OnAutoComplete (0x10012610). OpenBL's: with nothing typed the history
    // is taken as it is now; the original's list is the one built before
    // the last line was added to it (Submit rebuilds, then remembers), so
    // its first Up gave the line before the last.
    if (entry_.empty() && !auto_mode_) {
        list_ = console_.completions("");
    }
    if (!auto_mode_) {
        next_ = 0;
        auto_mode_ = true;
    }
    const int n = static_cast<int>(list_.size());
    if (reverse) {
        next_ -= 2;
        if (next_ < 0) {
            next_ = n - 1;
        }
    }
    if (next_ < 0 || next_ >= n) {
        next_ = 0;
    }
    if (n == 0) {
        return;
    }
    std::string text = list_[static_cast<std::size_t>(next_)].text;
    if (text.find(' ') == std::string::npos) {
        text += ' ';
    }
    entry_ = text.substr(0, kMaxEntry);
    caret_ = entry_.size();
    caret_time_ = now_;
    ++next_;
}

void ConsoleDialog::changed() {
    const std::string partial = entry_;
    // A space typed after a partial name completes it to the list's first
    // (0x100129cd). OpenBL's: not when the word is already a name (the
    // original's would turn "print" into the first command starting so).
    if (!auto_mode_ && !partial.empty() && partial.back() == ' ') {
        const std::string word = partial.substr(0, partial.find(' '));
        if (word.size() + 1 == partial.size() && !console_.has(word)) {
            next_ = 0;
            autocomplete(false);
        }
    }
    if (!partial.empty()) {
        auto_mode_ = false;
    }
    rebuild(partial);
}

void ConsoleDialog::insert(std::string_view text, Result& result) {
    for (const char c : text) {
        // The tilde (or backquote) typed closes the console and empties the
        // entry, unless Ctrl or Alt is held (0x10012939).
        if (c == '`' || c == '~') {
            if (!ctrl_ && !alt_) {
                entry_.clear();
                caret_ = 0;
                close();
                result.closed = true;
                return;
            }
            continue;
        }
        if (entry_.size() >= kMaxEntry) {
            continue;
        }
        entry_.insert(entry_.begin() + static_cast<std::ptrdiff_t>(caret_), c);
        ++caret_;
        caret_time_ = now_;
        changed();
    }
}

ConsoleDialog::Result ConsoleDialog::update(const Input& input, double now) {
    Result result;
    now_ = now;
    if (!open_) {
        return result;
    }
    if (!placed_ || screen_w_ != ui_.width() || screen_h_ != ui_.height()) {
        if (ui_.width() <= 0 || ui_.height() <= 0) {
            return result; // Not drawn yet: nothing to place it on.
        }
        place_initially();
    }
    ctrl_ = input.ctrl;
    alt_ = input.alt;
    if (wrapped_revision_ != console_.revision()) {
        wrap_rows();
    }
    Layout l = layout();
    const float s = l.s;

    // The mouse: moving and sizing the frame, the scroll bar, the buttons and the list.
    if (drag_ != Drag::None && !input.down) {
        drag_ = Drag::None;
    }
    if (drag_ == Drag::Move) {
        const float W = screen_w_, H = screen_h_;
        x_ = std::clamp(grab_frame_.x + input.x - grab_x_, 40 * s - w_, W - 40 * s);
        y_ = std::clamp(grab_frame_.y + input.y - grab_y_, 0.0f, H - 20 * s);
    } else if (drag_ == Drag::Size) {
        const float dx = input.x - grab_x_, dy = input.y - grab_y_;
        const float min_w = std::round(kMinW * s), min_h = std::round(kMinH * s);
        if (size_edges_ & 1) {
            const float right = grab_frame_.x + grab_frame_.w;
            w_ = std::max(min_w, grab_frame_.w - dx);
            x_ = right - w_;
        }
        if (size_edges_ & 2) {
            w_ = std::max(min_w, grab_frame_.w + dx);
        }
        if (size_edges_ & 4) {
            const float bottom = grab_frame_.y + grab_frame_.h;
            h_ = std::max(min_h, grab_frame_.h - dy);
            y_ = bottom - h_;
        }
        if (size_edges_ & 8) {
            h_ = std::max(min_h, grab_frame_.h + dy);
        }
        wrap_rows(); // Its width changes.
    } else if (drag_ == Drag::Thumb && l.thumb.h > 0) {
        const float span = l.track.h - l.thumb.h;
        const int range = max_top(l);
        if (span > 0 && range > 0) {
            top_ = std::clamp(grab_top_ + static_cast<int>(std::lround((input.y - grab_y_) / span * range)), 0, range);
            follow_ = top_ == range;
        }
    }
    l = layout();
    hovered_ = -1;
    if (const Rect menu = menu_rect(l); menu_rows() > 0 && menu.contains(input.x, input.y)) {
        hovered_ = std::clamp(static_cast<int>((input.y - menu.y - 1) / std::round(kMenuRow * s)), 0, menu_rows() - 1);
    }
    if (input.pressed && drag_ == Drag::None) {
        const float x = input.x, y = input.y;
        const float grip = std::max(2.0f, std::round(kGrip * s));
        int edges = 0;
        if (l.frame.contains(x, y)) {
            edges |= x < l.frame.x + grip ? 1 : 0;
            edges |= x >= l.frame.x + l.frame.w - grip ? 2 : 0;
            edges |= y < l.frame.y + grip ? 4 : 0;
            edges |= y >= l.frame.y + l.frame.h - grip ? 8 : 0;
        }
        if (hovered_ >= 0) {
            // A row picked (OnMenuItemSelected): its text and a space; "..." keeps the list up.
            if (!(hovered_ == kMenuRows - 1 && static_cast<int>(list_.size()) >= kMenuRows)) {
                entry_ = list_[static_cast<std::size_t>(hovered_)].shown.substr(0, kMaxEntry - 1) + " ";
                caret_ = entry_.size();
                caret_time_ = now_;
                changed();
            }
        } else if (l.close.contains(x, y) || (!in_game_ && l.minimize.contains(x, y))) {
            // OpenBL's: minimizing has nowhere to go, so it hides the console as closing does.
            close();
            result.closed = true;
            return result;
        } else if (l.submit.contains(x, y)) {
            result.submitted.push_back(entry_);
            entry_.clear();
            caret_ = 0;
            rebuild("");
        } else if (l.up.contains(x, y)) {
            scroll_by(-1, l);
        } else if (l.down.contains(x, y)) {
            scroll_by(1, l);
        } else if (l.thumb.h > 0 && l.thumb.contains(x, y)) {
            drag_ = Drag::Thumb;
            grab_y_ = y;
            grab_top_ = top_;
        } else if (l.track.contains(x, y) && l.thumb.h > 0) {
            const int page = std::max(1, visible_rows(l) - 1);
            scroll_by(y < l.thumb.y ? -page : page, l);
        } else if (edges != 0) {
            drag_ = Drag::Size;
            size_edges_ = edges;
            grab_x_ = x;
            grab_y_ = y;
            grab_frame_ = {x_, y_, w_, h_};
        } else if (l.frame.contains(x, y) && y < l.history.y) {
            drag_ = Drag::Move;
            grab_x_ = x;
            grab_y_ = y;
            grab_frame_ = {x_, y_, w_, h_};
        }
    }
    if (input.wheel != 0 && l.frame.contains(input.x, input.y)) {
        scroll_by(-static_cast<int>(std::lround(input.wheel)) * 3, l);
    }

    // The keyboard: what is typed goes into the entry; its keys edit it.
    insert(to_1252(input.text), result);
    if (!open_) {
        return result;
    }
    for (const std::string& key : input.keys) {
        if (key == "ENTER") {
            result.submitted.push_back(entry_);
            entry_.clear();
            caret_ = 0;
            caret_time_ = now_;
            rebuild("");
        } else if (key == "ESCAPE") {
            close();
            result.closed = true;
            return result;
        } else if (key == "TAB") {
            autocomplete(input.shift);
        } else if (key == "DOWNARROW") {
            autocomplete(false);
        } else if (key == "UPARROW") {
            autocomplete(true);
        } else if (key == "BACKSPACE") {
            if (caret_ > 0) {
                entry_.erase(--caret_, 1);
                caret_time_ = now_;
                changed();
            }
        } else if (key == "DEL") {
            if (caret_ < entry_.size()) {
                entry_.erase(caret_, 1);
                caret_time_ = now_;
                changed();
            }
        } else if (key == "LEFTARROW") {
            caret_ = caret_ > 0 ? caret_ - 1 : 0;
            caret_time_ = now_;
        } else if (key == "RIGHTARROW") {
            caret_ = std::min(caret_ + 1, entry_.size());
            caret_time_ = now_;
        } else if (key == "HOME") {
            caret_ = 0;
            caret_time_ = now_;
        } else if (key == "END") {
            caret_ = entry_.size();
            caret_time_ = now_;
        } else if (key == "PGUP" || key == "PGDN") {
            // OpenBL's: the output pages up and down (the entry has the keyboard in the original).
            const int page = std::max(1, visible_rows(l) - 1);
            scroll_by(key == "PGUP" ? -page : page, l);
        } else if ((key == "v" || key == "V") && input.ctrl && input.clipboard) {
            std::string pasted = to_1252(input.clipboard());
            std::replace(pasted.begin(), pasted.end(), '\n', ' ');
            insert(pasted, result);
            if (!open_) {
                return result;
            }
        } else if (key.size() >= 2 && key[0] == 'F' && std::isdigit(static_cast<unsigned char>(key[1]))) {
            result.function_keys.push_back(key);
        }
    }
    return result;
}

void ConsoleDialog::wrap_rows() {
    const std::uint64_t revision = console_.revision();
    const std::vector<game::Console::Line> lines = console_.lines();
    const bool open_line = console_.last_line_open();
    const float s = screen_h_ / 720.0f;
    const render::UiFont* font = ui_.face("Tahoma", static_cast<int>(std::lround(12 * s)), 0);
    if (!font) {
        font = ui_.font("DefaultVerySmall");
    }
    Layout l = layout();
    const float width = l.scroll.x - (l.history.x + std::round(kTextInset * s)) - 2;
    const bool at_end = follow_;
    rows_.clear();
    for (const auto& line : lines) {
        if (!font || width <= 0 || line.text.empty()) {
            rows_.push_back({line.text, line.tone});
            continue;
        }
        // Broken at spaces where it can, else at the character that does not fit.
        std::string_view rest = line.text;
        while (!rest.empty()) {
            if (ui_.text_width(*font, rest) <= width) {
                rows_.push_back({std::string(rest), line.tone});
                break;
            }
            std::size_t fit = 1;
            while (fit < rest.size() && ui_.text_width(*font, rest.substr(0, fit + 1)) <= width) {
                ++fit;
            }
            std::size_t cut = rest.rfind(' ', fit);
            if (cut == std::string_view::npos || cut == 0) {
                cut = fit;
            }
            rows_.push_back({std::string(rest.substr(0, cut)), line.tone});
            rest.remove_prefix(cut);
            while (!rest.empty() && rest.front() == ' ') {
                rest.remove_prefix(1);
            }
        }
    }
    if (!open_line) {
        rows_.push_back({"", game::Console::Tone::Normal});
    }
    wrapped_revision_ = revision;
    wrapped_width_ = width;
    l = layout();
    top_ = at_end ? max_top(l) : std::min(top_, max_top(l));
    follow_ = top_ == max_top(l);
}

void ConsoleDialog::draw(double now) {
    if (!open_) {
        return;
    }
    now_ = now;
    if (!placed_ || screen_w_ != ui_.width() || screen_h_ != ui_.height()) {
        place_initially();
    }
    if (wrapped_revision_ != console_.revision()) {
        wrap_rows();
    }
    const Layout l = layout();
    const float s = l.s;
    const render::UiFont* big = ui_.face("Tahoma", static_cast<int>(std::lround(16 * s)), 500);
    if (!big) {
        big = ui_.font("Default");
    }
    const render::UiFont* small = ui_.face("Tahoma", static_cast<int>(std::lround(12 * s)), 0);
    if (!small) {
        small = ui_.font("DefaultVerySmall");
    }
    // Marlett (the title bar's and the scroll bar's symbols): the scheme's
    // size nearest 14 at 720 lines, scaled.
    const render::UiFont* marlett = nullptr;
    {
        float best = 1e9f;
        for (const char* name : {"Marlett_640", "Marlett_800", "Marlett", "Marlett_1280", "Marlett_1600"}) {
            if (const render::UiFont* f = ui_.scheme_font(name)) {
                const float d = std::abs(f->ascent() + f->descent() - 14 * s);
                if (d < best) {
                    best = d;
                    marlett = f;
                }
            }
        }
    }
    const auto symbol = [&](const Rect& r, const char* glyph, UiColor color) {
        if (!marlett) {
            return;
        }
        const float gw = ui_.text_width(*marlett, glyph);
        const float tall = marlett->ascent() + marlett->descent();
        ui_.text(*marlett, std::floor(r.x + (r.w - gw) / 2), std::floor(r.y + (r.h - tall) / 2 + marlett->ascent()), glyph,
                 color);
    };
    const auto to_ui = [](const Rect& r) { return UiRect{r.x, r.y, r.w, r.h}; };

    // The frame: sunken, as the menus' dialogs are; its icon, title and buttons.
    vgui::box(ui_, to_ui(l.frame), kControlBg);
    ui_.image("hud/Vamp_Icon1", to_ui(l.icon));
    if (big) {
        ui_.text(*big, l.frame.x + std::round(kTitleX * s), l.frame.y + std::round(kTitleBaseline * s), "Console",
                 kBright);
    }
    raised(ui_, to_ui(l.close), kControlBg);
    symbol(l.close, "r", kBorderBright);
    if (!in_game_) {
        raised(ui_, to_ui(l.minimize), kControlBg);
        symbol(l.minimize, "0", kBorderBright);
    }

    // The output and its scroll bar.
    vgui::box(ui_, to_ui(l.history), kWindowBg);
    if (small) {
        const float pitch = std::round(kRowPitch * s);
        const int shown = visible_rows(l);
        for (int k = 0; k < shown && top_ + k < static_cast<int>(rows_.size()); ++k) {
            const Row& row = rows_[static_cast<std::size_t>(top_ + k)];
            if (row.text.empty()) {
                continue;
            }
            ui_.text(*small, l.history.x + std::round(kTextInset * s), l.history.y + 2 + k * pitch + small->ascent(),
                     row.text, row.tone == game::Console::Tone::Developer ? kDeveloper : kText);
        }
    }
    ui_.fill(to_ui(l.track), kControlDarkBg);
    raised(ui_, to_ui(l.up), kControlBg);
    raised(ui_, to_ui(l.down), kControlBg);
    symbol(l.up, "5", kDim);
    symbol(l.down, "6", kDim);
    if (l.thumb.h > 0) {
        vgui::box(ui_, to_ui(l.thumb), kControlBg);
    }

    // The entry, its text scrolled to keep the caret in sight, and Submit.
    vgui::box(ui_, to_ui(l.entry), kWindowBg);
    if (big) {
        const float inset = std::round(kTextInset * s);
        const float room = l.entry.w - 2 * inset;
        std::size_t first = 0;
        while (first < caret_ && ui_.text_width(*big, std::string_view(entry_).substr(first, caret_ - first)) > room) {
            ++first;
        }
        std::string shown = entry_.substr(first);
        while (!shown.empty() && ui_.text_width(*big, shown) > room) {
            shown.pop_back();
        }
        const float baseline = std::floor(l.entry.y + (l.entry.h - (big->ascent() + big->descent())) / 2 + big->ascent());
        ui_.text(*big, l.entry.x + inset, baseline, shown, kText);
        // The caret: shown as it moves, then blinking (OpenBL's rate).
        if (std::fmod(now - caret_time_, 1.0) < 0.5) {
            const float cx =
                l.entry.x + inset + ui_.text_width(*big, std::string_view(entry_).substr(first, caret_ - first));
            ui_.fill({cx, l.entry.y + std::round(3 * s), std::max(1.0f, std::round(s)), l.entry.h - 2 * std::round(3 * s) + 1},
                     kText);
        }
        vgui::box(ui_, to_ui(l.submit), kControlBg);
        const float sb = std::floor(l.submit.y + (l.submit.h - (big->ascent() + big->descent())) / 2 + big->ascent());
        ui_.text(*big, l.submit.x + std::round(kSubmitTextX * s), sb, "Submit", kBright);
    } else {
        vgui::box(ui_, to_ui(l.submit), kControlBg);
    }

    // The completion list under the entry.
    if (menu_rows() > 0 && big) {
        const Rect menu = menu_rect(l);
        const float row_h = std::round(kMenuRow * s);
        raised(ui_, to_ui(menu), kControlBg);
        for (int i = 0; i < menu_rows(); ++i) {
            const float ry = menu.y + 1 + i * row_h;
            if (i == hovered_) {
                ui_.fill({menu.x + 1, ry, menu.w - 2, row_h}, kSelection);
            }
            const float baseline = std::floor(ry + (row_h - (big->ascent() + big->descent())) / 2 + big->ascent());
            ui_.text(*big, menu.x + std::round(kMenuTextX * s), baseline, menu_text(i), i == hovered_ ? kBright : kDim);
        }
    }
}

} // namespace openbl::ui
