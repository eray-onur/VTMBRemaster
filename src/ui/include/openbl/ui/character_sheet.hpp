#pragma once

// The character screen (docs/UI.md#character-sheet): the original's
// "character editor" (key C) with its Sheet, Info and Quest Log tabs (key L
// opens the last). Its layout is in the client's code, not in a data file:
// measured on footage of the original at 1280x720, where it is a 1024x768
// layout stretched to the screen (a 16x16 bubble is drawn 20x15).

#include "openbl/render/ui_renderer.hpp"
#include "openbl/sim/advancement.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/creation.hpp"

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace openbl::ui {

class CharacterSheet {
public:
    enum class Tab { Sheet, Info, QuestLog, Base };

    explicit CharacterSheet(render::UiRenderer& ui) : ui_(ui) {}

    Tab tab = Tab::Sheet;
    // The player's body in its model panel (docs/UI.md#model-panels): the
    // game's picture of it (null: none), drawn behind the windows at
    // model_rect(): 550, 133, 474 by 635 of the 1024x768 layout (0x10173f8e).
    const rhi::Texture* model_picture = nullptr;
    render::UiRect model_rect() const {
        return {550.0f * ui_.width() / 1024.0f, 133.0f * ui_.height() / 768.0f, 474.0f * ui_.width() / 1024.0f,
                635.0f * ui_.height() / 768.0f};
    }
    // The name in the header (the original's "name" setting; "unnamed" by
    // default).
    std::string name = "unnamed";
    // The quest log's region: "santamonica", "downtown", "hollywood" or
    // "chinatown" (the one being played is lit).
    std::string region = "santamonica";

    // Character creation (docs/UI.md#character-creation): the sheet edits a
    // new character, with Base (clan, gender) and Sheet tabs; its name is
    // typed in, the bubbles raise and lower stats with its points, and
    // Reset Stats, Accept and Cancel end it. Null: the game's sheet.
    sim::Creation* creation = nullptr;
    bool typing_name = false; // The name field has the keyboard.
    // The cvar vchar_edit_histories: creation's Base tab has a history to
    // choose, and the Info tab tells of it (as the Unofficial Patch plays).
    bool edit_histories = false;
    // The cvar vchar_skip_intro, once there is a saved game: creation's
    // sheet offers to skip the intro (client.dll 0x1017f340), ticked or not.
    std::optional<bool> skip_intro;
    // In the game: experience spent on the player's character
    // (docs/UI.md#spending-experience), the bubbles raising stats it can pay
    // for until Accept or Cancel. Null: the sheet only shows the character.
    sim::Advancement* advancement = nullptr;

    // The tab under a point of the screen, if any (clicking it switches).
    std::optional<Tab> tab_at(float x, float y) const;
    // A click in creation mode: tabs, the name field, the Base tab's lists
    // and Next, the bubbles, and the buttons (which the caller acts on). In
    // the game: the tabs, the quest log's scroll buttons and, with an
    // advancement, the bubbles and buttons.
    enum class Action { None, Accept, Cancel, ResetStats, AutoLevel, AutoSpend };
    Action click(float x, float y);
    // Whether a press at (x, y) goes down on one of the buttons that click,
    // as last drawn (client.dll's VRButton, VRAcceptButton and VHButton:
    // the buttons, the stats' rows, the feats, Humanity and the Masquerade;
    // not the tabs or the quest log's regions and scroll buttons). The
    // caller sounds interface/bubble_click_on as it goes down and
    // bubble_click_off as it comes up (their SetSelected, 0x1017b280).
    bool clicks(float x, float y) const;
    // The wheel over creation's Base tab: its description `lines` further
    // down (up: negative); and its scroll bar's thumb following the mouse at
    // `y` while the button is `held`.
    void scroll(int lines);
    void drag(float y, bool held);
    // Typing into the name field.
    void type(std::string_view text, bool backspace, bool enter);
    // The mouse is at (x, y) on the screen: a stat under it fills the
    // description box, which keeps the last one pointed at. A discipline's
    // dot under it tells of that level's power; its name, of the discipline.
    // A feat, Humanity, the Masquerade or a button tells of itself. While a
    // stat is under it the feats it feeds are lit, and its group's heading;
    // while a feat is, the stats it is made of.
    void point(float x, float y);
    // Accept in creation with points left (the panel's Accept, client.dll
    // 0x10181092): the box says "Points Remaining" and that every point must
    // be spent (strings.txt's UIMiscStrs 17 and 18) and each group that has
    // some gets its heading marked, until Accept is pressed again
    // (0x10182230 for each of the seven). True if any is left.
    bool points_left(const sim::Creation& made);
    // A new creation: no heading marked.
    void forget_points() { marked_.fill(false); }

    void draw(const sim::Character& character);

private:
    void draw_header(const sim::Character& character);
    void draw_sheet(const sim::Character& character);
    void draw_info(const sim::Character& character);
    void draw_quests(const sim::Character& character);
    void draw_base(const sim::Character& character);
    // A button; `help`: strings.txt's UIMiscStrs entry the box shows while
    // it is under the pointer (-1: none).
    void button(float x0, float y0, float x1, float y1, std::string_view text, int help = -1);
    // A section title over a divider, centred on `cx`, the divider from x0 to x1.
    void title(float cx, float x0, float x1, float y, std::string_view text, bool marked = false);
    void bubbles(float x, float y, int count, int filled, int base);
    // A texture at its own size in the 1024x768 layout (x1.25, x0.9375 at
    // 1280x720), its corner at (x, y).
    void art(std::string_view file, float x, float y);
    // Only its top-left `w` x `h` texels, as client.dll's image panels take
    // a size and the texture's (the quest log's boxes: 0x10188b05).
    void art(std::string_view file, float x, float y, float w, float h);

    // Measured 1280x720 coordinates to the screen's.
    float X(float x) const { return x * ui_.width() / 1280.0f; }
    float Y(float y) const { return y * ui_.height() / 720.0f; }
    const render::UiFont* font(std::string_view face, int tall_at_720) const;

    void draw_description(const sim::Character& character);
    // A click on a stat's bubbles: raise or lower it to the one clicked.
    void click_bubble(float x, float y);

    render::UiRenderer& ui_;
    // Each stat row as last drawn: where (screen), which stat, which group
    // (0-2 the attributes' columns, 3-5 the abilities', 6 disciplines).
    struct Row {
        float x0, y0, x1, y1;
        std::string stat;
        int group;
    };
    std::vector<Row> rows_;
    // The dot of a row at x (1 to 5), or -1 left of them (its name).
    int dot_at(const Row& row, float x) const;
    // What the description box tells of: a stat, its group, and the dot
    // that was pointed at (1 to 5; -1: the name). The original's selected
    // row and its m_iHoverLevel (client.dll, CharEditStatsPanel +0xbc).
    // Or a feat (its internal name), Humanity, the Masquerade, or a
    // button's help (UIMiscStrs `help`).
    struct Described {
        enum class Kind { Stat, Feat, Humanity, Masquerade, Help, Points };
        std::string stat;
        int group = 0;
        int level = -1;
        Kind kind = Kind::Stat;
        int help = -1;
    };
    std::optional<Described> described_;
    // The groups Accept found points in (points_left).
    std::array<bool, sim::kPoolCount> marked_{};
    // A text of strings.txt's UIMiscStrs, the buttons' labels among them
    // (16 Reset Stats, 20 and 21 the AutoLevel switch, 22 Auto-Spend Points:
    // 0x1017ef90, 0x1017f22f, 0x1017f25f, 0x1017efd8), or `otherwise`.
    std::string misc(const sim::Character& character, int index, std::string_view otherwise) const;
    // The other things the pointer can describe, as last drawn.
    struct Spot {
        float x0, y0, x1, y1;
        Described::Kind kind;
        std::string name; // A feat's internal name.
        int help = -1;
    };
    std::vector<Spot> spots_;
    // Every button as last drawn (with or without help), for clicks().
    struct Rect {
        float x0, y0, x1, y1;
    };
    std::vector<Rect> buttons_;
    // What is under the pointer now: a stat (and its group) or a feat, for
    // the names lit while it is (cleared as the pointer leaves it, as
    // VHButton::OnCursorExited does).
    struct Hovered {
        Described::Kind kind;
        std::string name;
        int group = -1;
    };
    std::optional<Hovered> hovered_;
    // A feat (internal name) made of the stat (its Base0, Base1).
    bool feeds(const sim::Character& character, std::string_view feat, std::string_view stat) const;
    std::optional<int> open_list_; // The Base tab's open drop-down: 0 clan, 1 gender, 2 history.
    struct Choice {
        std::string name, shown; // A clan's name is its template's.
        int value = 0; // The stat's, or the history's place (-1: none).
    };
    std::vector<Choice> list_choices(int list, const sim::Character& character) const;
    float list_top(int list) const;
    // The Base tab's description box: the clan's text, and under it that of
    // the history chosen, if there is one (OpenBL's: docs/UI.md
    // #character-creation). Its lines with the height each takes, the first
    // one shown, and the furthest that can be (0: they all fit, no scroll bar).
    struct TextLine {
        const render::UiFont* font;
        std::string text;
        float advance;
        bool heading;
    };
    std::vector<TextLine> base_text(const sim::Character& character, int& history_line) const;
    struct Thumb {
        float top, length;
    };
    Thumb base_thumb() const; // In 1280x720 units.
    int base_first_ = 0, base_last_ = 0;
    std::string base_clan_; // What it told of when last drawn: a new clan
    int base_history_ = -1; // shows from the top, a new history from its own.
    struct Drag {
        float y;
        int first;
    };
    std::optional<Drag> base_drag_;
    // The quest log's boxes (Active, Completed, Failed): the first line
    // shown, and whether lines are left below the box.
    std::array<int, 3> quest_scroll_{};
    std::array<bool, 3> quest_more_{};
};

} // namespace openbl::ui
