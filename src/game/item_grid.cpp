#include "openbl/game/item_grid.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cctype>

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
            grid.places[i] = {0, y, true};
            y += heights[i] + space.gap + (i == selected ? space.selected_gap : 0.0f);
        }
        grid.rows = grid.shown_rows = count;
        return grid;
    }
    // Rows, each as tall as its tallest tile.
    std::vector<float> rows;
    const auto rows_of = [&](int columns) {
        rows.assign((count + static_cast<std::size_t>(columns) - 1) / static_cast<std::size_t>(columns), 0.0f);
        for (std::size_t i = 0; i < count; ++i) {
            float& row = rows[i / static_cast<std::size_t>(columns)];
            row = std::max(row, heights[i]);
        }
    };
    // How many rows from `from` on fit, at least one.
    const auto fitting = [&](std::size_t from) {
        float y = 0.0f;
        std::size_t n = 0;
        while (from + n < rows.size() && (n == 0 || y + rows[from + n] <= room)) {
            y += rows[from + n] + space.gap;
            ++n;
        }
        return n;
    };
    for (grid.columns = std::min(2, space.max_columns);; ++grid.columns) {
        rows_of(grid.columns);
        if (grid.columns >= space.max_columns || fitting(0) == rows.size()) {
            break;
        }
    }
    grid.rows = rows.size();
    while (grid.last_first + fitting(grid.last_first) < rows.size()) {
        ++grid.last_first;
    }
    grid.first = std::min(first, grid.last_first);
    grid.shown_rows = fitting(grid.first);
    float y = space.top;
    for (std::size_t r = grid.first; r < grid.first + grid.shown_rows; ++r) {
        const auto columns = static_cast<std::size_t>(grid.columns);
        for (std::size_t c = 0; c < columns && r * columns + c < count; ++c) {
            grid.places[r * columns + c] = {static_cast<int>(c), y, true};
        }
        y += rows[r] + space.gap;
    }
    return grid;
}

} // namespace openbl::game
