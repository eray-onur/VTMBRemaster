#pragma once

// The in-game HUD (docs/UI.md): the health bar on the left and the blood bar
// on the right in their frames, with their emblems below; the crosshair, which
// turns into the use cursor over something the player can use; and a few
// lines of messages at the top left (script prints, events), which fade.
//
// The art is the game's (materials/hud/new_ui, materials/hud/crosshairs); its
// placement is measured from footage of the original at 1280x720 and scales
// with the screen height.

#include "openbl/render/ui_renderer.hpp"
#include "openbl/sim/world.hpp"

#include <deque>
#include <map>
#include <vector>
#include <string>
#include <string_view>

namespace openbl::ui {

class Hud {
public:
    explicit Hud(render::UiRenderer& ui) : ui_(ui) {}

    // Adds message lines (split at newlines; empty lines dropped), shown from
    // `now` (seconds) for a few seconds.
    void message(std::string_view text, double now);

    // Draws the HUD for the player of `world` (none if null) at time `now`.
    // `use_target`: what the player is looking at within use reach.
    void draw(const sim::World* world, sim::EntityId use_target, double now);

    // The weapon menus (F1 melee, F2 ranged, F3 clothes; docs/UI.md#weapon-menus):
    // the items offered, by class, `highlighted` framed, under the menu's
    // emblem (`icon`: hud/catagory_icons/meleeweapons...); empty: no menu.
    void set_item_menu(std::vector<std::string> items, std::size_t highlighted,
                       std::string icon = "meleeweapons");
    // Rounds in the guns' magazines, by class (a gun not in it: full).
    void set_magazines(std::map<std::string, int> rounds) { magazines_ = std::move(rounds); }

private:
    struct Line {
        std::string text;
        double shown;
    };
    void draw_bars(const sim::World& world, double now);
    void draw_crosshair(const sim::World& world, sim::EntityId use_target);
    void draw_messages(const sim::World* world, double now);
    void draw_item_menu(const sim::World& world);
    std::vector<std::string> menu_;
    std::size_t menu_highlight_ = 0;
    std::string menu_icon_;
    std::map<std::string, int> magazines_;

    render::UiRenderer& ui_;
    std::deque<Line> lines_;
    std::string partial_; // Text after the last newline, waiting for the rest of its line.
    float shown_health_ = -1; // The health bar's level, in percent (-1: not drawn yet).
    double bars_clock_ = 0;
};

} // namespace openbl::ui
