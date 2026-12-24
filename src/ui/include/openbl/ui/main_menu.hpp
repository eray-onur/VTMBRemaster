#pragma once

// The main menu (docs/UI.md#main-menu): the title over a column of buttons,
// as client.dll's CVMainMenu lays them out. Before a game: New Game, Load
// Game, Options, Quit; in one (Escape): Continue, Reload, Load Game, Save
// Game, Options, Main Menu. The scene behind it (the turning skybox, the
// glow behind the button under the mouse) is the program's.

#include "openbl/formats/localization.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <optional>
#include <string>
#include <vector>

namespace openbl::ui {

class MainMenu {
public:
    // The original's buttons, in its order (BTN_NEWGAME ...).
    enum class Button { NewGame, LoadGame, Reload, SaveGame, Options, Multiplayer, Manual, Tutorial, ViewIntro,
                        MainMenu, Quit, Continue,
                        Mods }; // OpenBL's own.
    // Which buttons show: before a game; in one; in one that cannot be saved
    // now; with the player dead.
    enum class Mode { Start, InGame, NoSave, Dead };

    // `strings`: resource/gameui_english.txt, for the labels (VMainMenu_BTN_*).
    MainMenu(render::UiRenderer& ui, formats::Localization strings) : ui_(ui), strings_(std::move(strings)) {}

    void set_mode(Mode mode) { mode_ = mode; }
    Mode mode() const { return mode_; }
    // `mods`: before a game, the mod menu's button too (docs/MODS.md#menu).
    static std::vector<Button> buttons(Mode mode, bool mods = false);
    void set_mods(bool mods) { mods_ = mods; }

    // The mouse is at (x, y); returns the button under it.
    std::optional<Button> point(float x, float y);
    std::optional<Button> hovered() const { return hovered_; }
    // The hovered button's label, on screen (the glow's area).
    std::optional<render::UiRect> hovered_label() const;
    // The button at (x, y), if any.
    std::optional<Button> at(float x, float y) const;

    // Lays out for the screen and draws the title and (unless a dialog is
    // up over the menu) the buttons.
    void draw(bool buttons = true);

private:
    struct Placed {
        Button button;
        std::string label;
        render::UiRect rect;  // The button.
        render::UiRect label_rect;
    };
    std::string label(Button button) const;
    std::vector<Placed> layout() const;

    render::UiRenderer& ui_;
    formats::Localization strings_;
    Mode mode_ = Mode::Start;
    bool mods_ = false;
    std::optional<Button> hovered_;
};

} // namespace openbl::ui
