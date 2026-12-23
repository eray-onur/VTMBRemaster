#pragma once

// The developer console's window (docs/UI.md#console): gameui.dll's
// CGameConsoleDialog, a "Console" frame in TrackerScheme's colours with its
// output (a RichText, "ConsoleHistory"), an entry line ("ConsoleEntry"), a
// Submit button and the list of completions under the entry. Laid out as
// its PerformLayout (0x10012e40) lays it out, in 1024x768 units; the
// frame's own parts (icon, title, buttons) and the fonts as measured on the
// original at 1280x720, scaled with the screen's height. What the lines do
// is game::Console's.

#include "openbl/game/console.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace openbl::ui {

class ConsoleDialog {
public:
    ConsoleDialog(render::UiRenderer& ui, game::Console& console) : ui_(ui), console_(console) {}

    // Shows it (where it was last, or where the original first puts it);
    // `in_game`: over the game, whose frame has no minimize button (over the
    // menu it has one).
    void open(bool in_game);
    void close();
    bool is_open() const { return open_; }

    // A frame's keyboard and mouse, in screen pixels.
    struct Input {
        std::string text;              // Typed since the last frame.
        std::vector<std::string> keys; // Keys gone down or repeating, by the original's names (BACKSPACE, TAB, UPARROW, F9...).
        bool shift = false, ctrl = false, alt = false;
        float x = 0, y = 0;
        bool pressed = false; // The left button went down.
        bool down = false;    // It is held.
        float wheel = 0;      // Positive: up.
        std::function<std::string()> clipboard; // Ctrl+V's text.
    };
    struct Result {
        bool closed = false;
        std::vector<std::string> submitted;     // Lines to run (game::Console::submit).
        std::vector<std::string> function_keys; // F1...F12 pressed: their bindings run, as the original's (0x10012d00).
    };
    Result update(const Input& input, double now);
    void draw(double now);

    // Over the frame or its completion list: the mouse is the console's.
    bool contains(float x, float y) const;
    // The mouse is held on the frame (moving or sizing it, its scroll bar).
    bool dragging() const { return drag_ != Drag::None; }

    const std::string& entry() const { return entry_; }

private:
    struct Rect {
        float x = 0, y = 0, w = 0, h = 0;
        bool contains(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    };
    struct Layout {
        Rect frame, history, entry, submit, close, minimize, icon, menu;
        Rect scroll, up, down, track, thumb;
        float s = 1; // The screen's height over 720.
    };
    Layout layout() const;
    void place_initially();
    // The entry's text changed by typing (OnTextChanged, 0x100128d0).
    void changed();
    void rebuild(const std::string& partial);
    void autocomplete(bool reverse);
    void insert(std::string_view text, Result& result);
    void wrap_rows();
    int visible_rows(const Layout& l) const;
    int max_top(const Layout& l) const;
    void scroll_by(int rows, const Layout& l);
    // The completion list's rows and where it is drawn (its width the widest row's).
    int menu_rows() const;
    std::string menu_text(int row) const;
    Rect menu_rect(const Layout& l) const;

    render::UiRenderer& ui_;
    game::Console& console_;
    bool open_ = false;
    bool in_game_ = false;
    bool ctrl_ = false, alt_ = false; // Held this frame.
    bool placed_ = false;
    float screen_w_ = 0, screen_h_ = 0;
    float x_ = 0, y_ = 0, w_ = 0, h_ = 0; // The frame, in pixels.

    std::string entry_;
    std::size_t caret_ = 0;
    double caret_time_ = 0; // When the caret last moved: it shows then, then blinks.
    double now_ = 0;

    // The completion list (m_CompletionList) and its menu.
    std::vector<game::Console::Completion> list_;
    bool menu_visible_ = false;
    bool auto_mode_ = false; // m_bAutoCompleteMode.
    int next_ = 0;           // m_iNextCompletion.
    int hovered_ = -1;       // The menu's row under the mouse.

    // The output as drawn: its lines broken to the history's width.
    struct Row {
        std::string text;
        game::Console::Tone tone;
    };
    std::vector<Row> rows_;
    std::uint64_t wrapped_revision_ = ~std::uint64_t{0};
    float wrapped_width_ = -1;
    int top_ = 0;        // The first row shown.
    bool follow_ = true; // The view keeps to the last row as output comes.

    enum class Drag { None, Move, Size, Thumb };
    Drag drag_ = Drag::None;
    int size_edges_ = 0; // 1 left, 2 right, 4 top, 8 bottom.
    float grab_x_ = 0, grab_y_ = 0;
    Rect grab_frame_;
    int grab_top_ = 0;
};

} // namespace openbl::ui
