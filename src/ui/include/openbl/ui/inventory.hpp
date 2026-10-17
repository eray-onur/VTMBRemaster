#pragma once

// The inventory (key I; docs/UI.md#inventory): the original's panel over the
// game. A category (melee, ranged, thrown weapons, armor, general items),
// cycled with its arrows; its items as tiles under it, one selected; the
// selected item's picture, name and description in the middle, with Equip,
// Drop and Exit under it. Measured on footage of the original at 1280x720.

#include "openbl/render/ui_renderer.hpp"
#include "openbl/sim/character.hpp"

#include <optional>
#include <string>
#include <vector>

namespace openbl::ui {

class Inventory {
public:
    explicit Inventory(render::UiRenderer& ui) : ui_(ui) {}

    // The categories that have items, in the original's order, with their
    // items' classnames.
    struct Category {
        std::string icon; // hud/catagory_icons/<icon>.
        std::vector<std::string> items;
    };
    static std::vector<Category> categories(const sim::Character& character);

    // A click at (x, y): an arrow changes the category, a tile selects its
    // item. True if it was on Exit (the inventory closes).
    bool click(const sim::Character& character, float x, float y);

    // The mouse is at (x, y): the arrow under it lights.
    void point(float x, float y) { mouse_ = {x, y}; }

    void draw(const sim::Character& character);

private:
    float X(float x) const { return x * ui_.width() / 1280.0f; }
    float Y(float y) const { return y * ui_.height() / 720.0f; }
    const render::UiFont* font(std::string_view face, int tall_at_720) const;
    // An item's tile art for this character: armor pictures are per clan
    // and sex (the files name Brujah's female ones).
    std::string sprite(const sim::Character& character, const formats::ItemDef& item, bool selected) const;

    render::UiRenderer& ui_;
    std::pair<float, float> mouse_{-1.0f, -1.0f};
    std::size_t category_ = 0;
    std::size_t selected_ = 0;
    // The tiles as last drawn (screen), for clicks.
    std::vector<std::pair<float, float>> tiles_; // Top, bottom.
};

} // namespace openbl::ui
