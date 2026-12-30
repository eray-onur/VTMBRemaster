#pragma once

// How the inventory, barter and loot screens show many items (OpenBL's;
// docs/UI.md#many-items): the bag's tabs, one tile for what is carried more
// than once, and the tiles' rows, scrolled when they do not all fit. The
// screens themselves are ui::Inventory.

#include "openbl/formats/vdata.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

// The tabs of the bag (the general items: generic, bloodpack, powerup).
enum class BagTab { All, Usable, Occult, Books, Keys, Valuables, Other };
inline constexpr std::array<std::pair<BagTab, const char*>, 7> kBagTabs{{{BagTab::All, "All"},
                                                                        {BagTab::Usable, "Usable"},
                                                                        {BagTab::Occult, "Occult"},
                                                                        {BagTab::Books, "Books"},
                                                                        {BagTab::Keys, "Keys"},
                                                                        {BagTab::Valuables, "Valuables"},
                                                                        {BagTab::Other, "Other"}}};

// The tab of an item of class `item`, told from what its file says, so a
// mod's items sort themselves: Usable is what the Use button is for (blood
// packs, the Odious Chalice), Books raise a skill, Occult has a power or an
// effect while carried, Keys are named so, Valuables are worth something.
BagTab bag_tab(std::string_view item, const formats::ItemDef& def);

// Where an item stands among a vendor's or a container's: like with like, in
// the order of the inventory's categories (melee weapons, guns, thrown
// weapons, armour), then as the bag's tabs are.
int goods_rank(std::string_view item, const formats::ItemDef& def);

// Where tiles go. While all fit in one column they stand in it, as the
// original's do. More go across in rows, in as few columns as hold them all,
// and past `max_columns` full ones the rows scroll. A tile taller than a row
// (armour) stands in two, and the tiles after it fill in beside it.
struct ItemGrid {
    struct Place {
        int column = 0;
        float y = 0.0f; // The top of what is shown of it.
        bool shown = false;
        float height = 0.0f; // What is shown: less than all of a tall one half scrolled away,
        float cut = 0.0f;    // and how much of it is hidden above that.
    };
    std::vector<Place> places; // One a tile.
    int columns = 1;
    std::size_t rows = 0;
    std::size_t first = 0;       // The first row shown: `first`, or the last there is to scroll to.
    std::size_t last_first = 0;  // The furthest it scrolls; 0: everything fits.
    std::size_t shown_rows = 0;
};
struct GridSpace {
    float top = 88.0f, bottom = 666.0f, gap = 4.0f;
    float selected_gap = 6.0f; // More under the selected tile, in one column.
    int max_columns = 3;
};
// `heights`: each tile's. `selected`: its index, or past the end for none.
ItemGrid lay_out_items(std::span<const float> heights, std::size_t first, std::size_t selected, const GridSpace& space = {});

} // namespace openbl::game
