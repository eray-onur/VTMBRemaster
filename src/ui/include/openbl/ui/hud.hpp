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
    // The gun readied (empty: none), shown in the health bar's emblem with
    // the rounds in its magazine over its size, and those carried below.
    void set_readied_gun(std::string item, int rounds, int size, int carried) {
        gun_ = std::move(item);
        gun_rounds_ = rounds;
        gun_size_ = size;
        gun_carried_ = carried;
    }
    // Rounds in the guns' magazines, by class (a gun not in it: full).
    void set_magazines(std::map<std::string, int> rounds) { magazines_ = std::move(rounds); }
    // An NPC the player could stealth kill now (docs/scripting/stealth_kills.md):
    // the use icon shows stealth_succeed (the original's icon 19) for it
    // before anything else; kNoEntity: none.
    void set_stealth_target(sim::EntityId npc) { stealth_target_ = npc; }

private:
    struct Line {
        std::string text;
        double shown;
    };
    void draw_bars(const sim::World& world, double now);
    void draw_crosshair(const sim::World& world, sim::EntityId use_target, double now);
    // The use icon (client.dll's CHudUseIcon): what the player can use, in
    // its frame at the foot of the screen, fading in and out.
    void draw_use_icon(const sim::World& world, sim::EntityId use_target, double now);
    // A lock being picked: hud/lockpick_progressbar, filled with
    // lockpick_progressliquid as far as it is picked.
    void draw_lockpick(const sim::World& world);
    void draw_messages(const sim::World* world, double now);
    void draw_item_menu(const sim::World& world);
    std::vector<std::string> menu_;
    std::size_t menu_highlight_ = 0;
    std::string menu_icon_;
    std::map<std::string, int> magazines_;
    std::string gun_;
    int gun_rounds_ = 0, gun_size_ = 0, gun_carried_ = 0;
    void draw_readied_gun(const sim::World& world);

    render::UiRenderer& ui_;
    std::deque<Line> lines_;
    std::string partial_; // Text after the last newline, waiting for the rest of its line.
    float shown_health_ = -1; // The health bar's level, in percent (-1: not drawn yet).
    double bars_clock_ = 0;
    std::optional<sim::World::UseIcon> use_icon_; // The one shown (fading out once gone).
    float use_alpha_ = 0;
    sim::EntityId stealth_target_ = sim::kNoEntity;
    double use_clock_ = 0;
};

} // namespace openbl::ui
