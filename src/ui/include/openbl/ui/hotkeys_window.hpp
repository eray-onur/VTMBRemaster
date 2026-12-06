#pragma once

// The Hotkeys window (client.dll's VHotkeysUI; docs/UI.md#hotkeys): ten
// rows, keys 1 to 5 on the left and 6 to 0 on the right, each a drop-down
// of what the key runs (none, a discipline, the melee or ranged weapons, a
// blood pack) and, under it, one of that (the power, the weapon); Accept
// writes the keys, Cancel leaves them. The game is paused while it is open.

#include "openbl/render/ui_renderer.hpp"
#include "openbl/sim/character.hpp"

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace openbl::ui {

class HotkeysWindow {
public:
    explicit HotkeysWindow(render::UiRenderer& ui) : ui_(ui) {}

    // A weapon carried: its classname and the name the menus show.
    using Weapon = std::pair<std::string, std::string>;
    // Builds the lists (Build, 0x10182750) from the character and the
    // weapons it carries, and shows its keys (Populate, 0x10183e90).
    void open(const sim::Character& character, const std::vector<Weapon>& melee, const std::vector<Weapon>& ranged);
    void close();
    bool is_open() const { return open_; }

    enum class Action { None, Accept, Cancel };
    // A click (window pixels): opens a drop-down, picks in the open one, or
    // presses Accept or Cancel.
    Action click(float x, float y);
    // The keys as the rows now say (Accept, 0x10183b90; a row whose
    // category has nothing chosen under it is left empty, where the
    // original sends whatever its stack held).
    std::array<sim::Character::Hotkey, 10> keys() const;
    void draw();

private:
    struct Choice {
        std::string label;
        std::string name; // The weapon's classname; for a power, empty.
        int level = 0;    // A power's level, from 1.
    };
    struct Entry {
        sim::Character::HotkeyType kind = sim::Character::HotkeyType::None;
        std::string name; // The discipline's internal name.
        std::string label;
        std::vector<Choice> choices;
    };
    struct Row {
        int entry = 0;                // Into entries_.
        std::optional<int> choice;    // Into its entry's choices.
    };
    render::UiRect rect(float x, float y, float w, float h) const;
    render::UiRect combo(int slot, bool second) const;
    std::vector<std::string> list(int slot, bool second) const;

    render::UiRenderer& ui_;
    bool open_ = false;
    std::vector<Entry> entries_;
    std::array<Row, 10> rows_{};
    // The drop-down open: its slot and whether it is the second one.
    std::optional<std::pair<int, bool>> dropped_;
};

} // namespace openbl::ui
