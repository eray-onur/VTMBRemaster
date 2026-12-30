#include "openbl/game/item_grid.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>

namespace openbl::game {

namespace {

// Whether a word of `text` begins with "key" ("Key Ring", "Clinic Guard's
// Keys"; not "Monkey").
bool names_a_key(std::string_view text) {
    for (std::size_t at = 0; at + 3 <= text.size(); ++at) {
        const bool starts = at == 0 || !std::isalpha(static_cast<unsigned char>(text[at - 1]));
        if (starts && formats::iequals(text.substr(at, 3), "key")) {
            const std::string_view rest = text.substr(at + 3);
            const auto end = std::find_if(rest.begin(), rest.end(), [](char c) { return !std::isalpha(static_cast<unsigned char>(c)); });
            const std::string_view tail(rest.data(), static_cast<std::size_t>(end - rest.begin()));
            if (tail.empty() || formats::iequals(tail, "s") || formats::iequals(tail, "ring") || formats::iequals(tail, "card")) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

BagTab bag_tab(std::string_view item, const formats::ItemDef& def) {
    const std::string_view type = std::string_view(def.type).substr(0, def.type.find(' '));
    if (formats::iequals(type, "bloodpack") || formats::iequals(def.occult_power, "regen")) {
        return BagTab::Usable;
    }
    if (!def.upgrade_ability.empty()) {
        return BagTab::Books;
    }
    if (!def.occult_power.empty() || !def.equip_effect.empty()) {
        return BagTab::Occult;
    }
    constexpr std::string_view kKey = "item_k_";
    if ((item.size() > kKey.size() && formats::iequals(item.substr(0, kKey.size()), kKey)) || names_a_key(def.print_name)) {
        return BagTab::Keys;
    }
    return def.worth > 0 ? BagTab::Valuables : BagTab::Other;
}

int goods_rank(std::string_view item, const formats::ItemDef& def) {
    const std::string_view type = std::string_view(def.type).substr(0, def.type.find(' '));
    constexpr std::array<std::string_view, 4> kFirst{"weapon_melee", "weapon_firearm", "weapon_thrown", "armor"};
    for (std::size_t i = 0; i < kFirst.size(); ++i) {
        if (formats::iequals(type, kFirst[i])) {
            return static_cast<int>(i);
        }
    }
    return static_cast<int>(kFirst.size()) + static_cast<int>(bag_tab(item, def));
}

ItemGrid lay_out_items(std::span<const float> heights, std::size_t first, std::size_t selected, const GridSpace& space) {
    ItemGrid grid;
    const std::size_t count = heights.size();
    grid.places.resize(count);
    if (count == 0) {
        return grid;
    }
    const float room = space.bottom - space.top;
    // One column, the selected tile's wider gap counted whichever is
    // selected, so that selecting another never changes the columns.
    float all = -space.gap + (count > 1 ? space.selected_gap : 0.0f);
    for (const float h : heights) {
        all += h + space.gap;
    }
    if (all <= room || count == 1) {
        float y = space.top;
        for (std::size_t i = 0; i < count; ++i) {
            grid.places[i] = {0, y, true, heights[i], 0.0f};
            y += heights[i] + space.gap + (i == selected ? space.selected_gap : 0.0f);
        }
        grid.rows = grid.shown_rows = count;
        return grid;
    }
    // Rows all alike, as tall as most tiles are: the tallest of those not
    // much over the middle one. A taller tile takes as many as it needs.
    std::vector<float> sorted(heights.begin(), heights.end());
    std::sort(sorted.begin(), sorted.end());
    const float middle = sorted[(count - 1) / 2];
    const float row = std::min(room, *std::prev(std::upper_bound(sorted.begin(), sorted.end(), middle * 1.25f)));
    const float step = row + space.gap;
    const auto fit = static_cast<std::size_t>((room + space.gap) / step + 0.001f); // At least one: `row` is no taller than the room.
    const auto span_of = [&](std::size_t i) {
        return static_cast<std::size_t>(std::max(1.0f, std::ceil((heights[i] + space.gap) / step - 0.01f)));
    };
    // Each tile in the first place it fits, row by row from the left.
    std::vector<std::size_t> at(count); // The tile's first row.
    const auto place = [&](int across) {
        const auto columns = static_cast<std::size_t>(across);
        std::vector<bool> taken; // Row by row.
        const auto free = [&](std::size_t cell) { return cell >= taken.size() || !taken[cell]; };
        std::size_t rows = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t span = span_of(i);
            std::size_t cell = 0;
            for (;; ++cell) {
                std::size_t n = 0;
                while (n < span && free(cell + n * columns)) {
                    ++n;
                }
                if (n == span) {
                    break;
                }
            }
            taken.resize(std::max(taken.size(), cell + (span - 1) * columns + 1));
            for (std::size_t n = 0; n < span; ++n) {
                taken[cell + n * columns] = true;
            }
            at[i] = cell / columns;
            grid.places[i].column = static_cast<int>(cell % columns);
            rows = std::max(rows, at[i] + span);
        }
        return rows;
    };
    for (grid.columns = std::min(2, space.max_columns);; ++grid.columns) {
        grid.rows = place(grid.columns);
        if (grid.columns >= space.max_columns || grid.rows <= fit) {
            break;
        }
    }
    grid.last_first = grid.rows > fit ? grid.rows - fit : 0;
    grid.first = std::min(first, grid.last_first);
    grid.shown_rows = std::min(fit, grid.rows);
    const float end = static_cast<float>(grid.shown_rows) * step - space.gap; // Of the rows shown, from the top.
    for (std::size_t i = 0; i < count; ++i) {
        ItemGrid::Place& p = grid.places[i];
        const float y = (static_cast<float>(at[i]) - static_cast<float>(grid.first)) * step;
        const float from = std::max(y, 0.0f), to = std::min(y + heights[i], end);
        p.shown = to - from > space.gap; // No sliver of one.
        p.y = space.top + from;
        p.height = std::max(0.0f, to - from);
        p.cut = from - y;
    }
    return grid;
}

} // namespace openbl::game
