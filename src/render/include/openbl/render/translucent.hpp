#pragma once

// One queue for everything translucent, drawn in the original's order
// (docs/RENDERING.md): back to front by BSP slot (formats::BspDrawOrder); in
// a slot, world surfaces first, then entities farthest first. How far is the
// depth along the view to the middle of their bounds, not the way from the
// eye (client.dll's SortEntities, 0x101995e0); of two as deep, the one listed
// last is drawn last.

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace openbl::render {

struct TranslucentItem {
    std::uint32_t slot = 0;   // BspDrawOrder slot; larger is nearer.
    bool world = false;       // A world surface: before the slot's entities.
    float distance = 0;       // From the eye; farther first within a slot.
    // The middle of its bounds; with it and the way the view looks, the
    // distance is made the depth (sort_back_to_front). None: `distance` it is.
    std::optional<std::array<float, 3>> middle;
    std::uint32_t source = 0; // Which renderer draws it (the caller's numbering).
    std::uint32_t index = 0;  // That renderer's item.
};

// The depth of each item's middle along the view (`forward` a unit vector).
inline void set_depths(std::vector<TranslucentItem>& items, const std::array<float, 3>& eye,
                       const std::array<float, 3>& forward) {
    for (TranslucentItem& i : items) {
        if (i.middle) {
            i.distance = ((*i.middle)[0] - eye[0]) * forward[0] + ((*i.middle)[1] - eye[1]) * forward[1] +
                         ((*i.middle)[2] - eye[2]) * forward[2];
        }
    }
}

inline void sort_back_to_front(std::vector<TranslucentItem>& items) {
    std::stable_sort(items.begin(), items.end(), [](const TranslucentItem& a, const TranslucentItem& b) {
        if (a.slot != b.slot) {
            return a.slot < b.slot;
        }
        if (a.world != b.world) {
            return a.world;
        }
        return a.distance > b.distance;
    });
}

} // namespace openbl::render
