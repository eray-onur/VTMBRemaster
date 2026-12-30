#include "openbl/game/item_grid.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <vector>

using namespace openbl;
using game::BagTab;

namespace {

std::vector<float> tiles(std::size_t n, float tall = 67.2f) { return std::vector<float>(n, tall); }
constexpr std::size_t kNone = 9999;

} // namespace

TEST_CASE("Item grid: up to eight tiles stand in one column, as the original's") {
    const auto grid = game::lay_out_items(tiles(8), 0, 2);
    CHECK(grid.columns == 1);
    CHECK(grid.last_first == 0);
    CHECK(grid.places[0].y == doctest::Approx(88.0f));
    CHECK(grid.places[2].y == doctest::Approx(88.0f + 2 * 71.2f));
    CHECK(grid.places[3].y == doctest::Approx(88.0f + 3 * 71.2f + 6.0f)); // Wider under the selected one.
    for (const auto& p : grid.places) {
        CHECK(p.shown);
        CHECK(p.y + 67.2f <= 666.0f);
    }
    CHECK(game::lay_out_items({}, 0, 0).places.empty());
    CHECK(game::lay_out_items(tiles(1, 900.0f), 0, 0).places[0].shown); // Taller than the space: shown all the same.
}

TEST_CASE("Item grid: more go across in rows, in as few columns as hold them, and then scroll") {
    const auto nine = game::lay_out_items(tiles(9), 0, kNone);
    CHECK(nine.columns == 2);
    CHECK(nine.places[1].column == 1);
    CHECK(nine.places[1].y == nine.places[0].y);
    CHECK(nine.places[2].y == doctest::Approx(88.0f + 71.2f));
    CHECK(game::lay_out_items(tiles(16), 0, kNone).columns == 2);
    CHECK(game::lay_out_items(tiles(17), 0, kNone).columns == 3);
    const auto full = game::lay_out_items(tiles(24), 5, kNone);
    CHECK(full.columns == 3);
    CHECK(full.last_first == 0);
    CHECK(full.first == 0); // Nothing to scroll.

    // 100 in 34 rows, eight at once.
    const auto many = game::lay_out_items(tiles(100), 10, kNone);
    CHECK(many.rows == 34);
    CHECK(many.shown_rows == 8);
    CHECK(many.last_first == 26);
    CHECK(many.first == 10);
    CHECK_FALSE(many.places[29].shown);
    CHECK(many.places[30].shown);
    CHECK(many.places[30].y == doctest::Approx(88.0f));
    CHECK(many.places[53].shown);
    CHECK_FALSE(many.places[54].shown);
    // Scrolled past the end: the last rows, the last tile among them.
    const auto end = game::lay_out_items(tiles(100), 500, kNone);
    CHECK(end.first == 26);
    CHECK(end.places[99].shown);
}

TEST_CASE("Item grid: every tile can be scrolled to, whatever the heights") {
    std::vector<float> heights;
    for (std::size_t i = 0; i < 70; ++i) {
        heights.push_back(i % 5 == 0 ? 134.4f : 67.2f); // Armour among the rest.
    }
    std::vector<bool> seen(heights.size());
    const std::size_t last = game::lay_out_items(heights, 0, kNone).last_first;
    for (std::size_t first = 0; first <= last; ++first) {
        const auto grid = game::lay_out_items(heights, first, kNone);
        CHECK(grid.last_first == last);
        for (std::size_t i = 0; i < heights.size(); ++i) {
            const auto& p = grid.places[i];
            if (p.shown) {
                seen[i] = seen[i] || p.height == doctest::Approx(heights[i]); // The whole of it.
                CHECK(p.y >= 88.0f);
                CHECK(p.y + p.height <= 666.0f);
            }
        }
    }
    CHECK(std::find(seen.begin(), seen.end(), false) == seen.end());
}

TEST_CASE("Item grid: small tiles fill in beside a tall one, and none lie over another") {
    // The gas station's shelves: 17 goods, a vest the ninth.
    std::vector<float> heights(17, 67.2f);
    heights[8] = 134.4f;
    const auto grid = game::lay_out_items(heights, 0, kNone);
    CHECK(grid.columns == 3);
    CHECK(grid.rows == 6);
    CHECK(grid.last_first == 0);
    // The vest ends the third row, and the next two stand left of its lower half.
    CHECK(grid.places[8].column == 2);
    CHECK(grid.places[9].column == 0);
    CHECK(grid.places[9].y == doctest::Approx(88.0f + 3 * 71.2f));
    CHECK(grid.places[10].column == 1);
    CHECK(grid.places[11].column == 0);
    CHECK(grid.places[11].y == doctest::Approx(88.0f + 4 * 71.2f));
    std::vector<int> cells(18);
    for (std::size_t i = 0; i < heights.size(); ++i) {
        const auto& p = grid.places[i];
        CHECK(p.shown);
        const auto cell = static_cast<std::size_t>(std::lround((p.y - 88.0f) / 71.2f)) * 3 + static_cast<std::size_t>(p.column);
        ++cells[cell];
        if (i == 8) {
            ++cells[cell + 3];
        }
    }
    CHECK(cells == std::vector<int>(18, 1)); // Full, but for nothing.

    // Half of a tall one scrolled away: the rest is still drawn.
    std::vector<float> many(60, 67.2f);
    many[0] = 134.4f;
    const auto scrolled = game::lay_out_items(many, 1, kNone);
    CHECK(scrolled.places[0].shown);
    CHECK(scrolled.places[0].y == doctest::Approx(88.0f));
    CHECK(scrolled.places[0].cut == doctest::Approx(71.2f));
    CHECK(scrolled.places[0].height == doctest::Approx(134.4f - 71.2f));
    CHECK_FALSE(scrolled.places[1].shown);
}

TEST_CASE("A vendor's goods: like with like") {
    const auto rank = [](const char* item, const char* type, auto set) {
        formats::ItemDef def;
        def.type = type;
        set(def);
        return game::goods_rank(item, def);
    };
    const auto none = [](auto&) {};
    const int ranks[] = {rank("item_w_katana", "weapon_melee", none),
                         rank("item_w_mac_10", "weapon_firearm", none),
                         rank("item_w_frag_grenade", "weapon_thrown", none),
                         rank("item_a_body_armor", "armor", none),
                         rank("item_g_bloodpack", "bloodpack", none),
                         rank("item_g_watch_fancy", "powerup", [](auto& d) { d.worth = 120; }),
                         rank("item_g_toy", "a_mods_own", none)};
    CHECK(std::is_sorted(std::begin(ranks), std::end(ranks)));
    CHECK(std::adjacent_find(std::begin(ranks), std::end(ranks)) == std::end(ranks));
}

TEST_CASE("Bag tabs: told from what an item's file says") {
    const auto tab = [](const char* item, const char* type, auto set) {
        formats::ItemDef def;
        def.type = type;
        set(def);
        return game::bag_tab(item, def);
    };
    CHECK(tab("item_g_bloodpack", "bloodpack", [](auto& d) { d.worth = 55; }) == BagTab::Usable);
    CHECK(tab("item_p_occult_regen", "powerup", [](auto& d) { d.occult_power = "regen"; }) == BagTab::Usable);
    CHECK(tab("item_p_research_mg_brawl", "powerup", [](auto& d) { d.upgrade_ability = "brawl", d.worth = 50; }) == BagTab::Books);
    // Before its name and its price are looked at.
    CHECK(tab("item_p_occult_presence", "powerup",
              [](auto& d) { d.equip_effect = "Item (Occult Presence)", d.print_name = "Key of Alamut", d.worth = 50; }) == BagTab::Occult);
    CHECK(tab("item_k_shrekhub_one_key", "generic", [](auto& d) { d.print_name = "Megahurtz Access Card"; }) == BagTab::Keys);
    CHECK(tab("item_w_zombie_fists", "generic", [](auto& d) { d.print_name = "Ji Wen Ja's Key"; }) == BagTab::Keys); // A mod's.
    CHECK(tab("item_g_keyring", "generic", [](auto& d) { d.print_name = "Keyring"; }) == BagTab::Keys);
    CHECK(tab("item_g_toy", "generic", [](auto& d) { d.print_name = "Monkey, Keyboard"; }) == BagTab::Other);
    CHECK(tab("item_g_watch_fancy", "powerup", [](auto& d) { d.worth = 120; }) == BagTab::Valuables);
    CHECK(tab("item_g_lilly_diary", "powerup", [](auto& d) { d.worth = -1; }) == BagTab::Other);
}
