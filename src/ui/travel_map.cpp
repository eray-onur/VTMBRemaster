#include "openbl/ui/travel_map.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <cmath>

namespace openbl::ui {

void TravelMap::open(bool sewer, std::uint32_t open, std::string current_map) {
    open_ = true;
    sewer_ = sewer;
    offered_ = open;
    current_ = std::move(current_map);
}

std::optional<render::UiRect> TravelMap::place(std::size_t index) const {
    if ((offered_ & (1u << index)) == 0) {
        return std::nullopt;
    }
    const game::TravelDestination d = game::travel_destinations(sewer_).at(index);
    const float k = ui_.height() / 768.0f;
    const float x0 = std::floor((ui_.width() - 1024.0f * k) / 2);
    return render::UiRect{x0 + static_cast<float>(d.x) * k, static_cast<float>(d.y) * k, static_cast<float>(d.w) * k,
                          static_cast<float>(d.h) * k};
}

bool TravelMap::pickable(std::size_t index) const {
    const game::TravelDestination d = game::travel_destinations(sewer_).at(index);
    return place(index) && !formats::iequals(d.map, current_);
}

std::optional<std::size_t> TravelMap::click(float x, float y) const {
    if (!open_) {
        return std::nullopt;
    }
    // The last drawn first (they overlap: Downtown and the Nines' intro share a place).
    for (std::size_t i = 12; i-- > 0;) {
        if (const auto r = place(i); r && pickable(i) && x >= r->x && x <= r->x + r->w && y >= r->y &&
                                         y <= r->y + r->h) {
            return i;
        }
    }
    return std::nullopt;
}

void TravelMap::draw() {
    if (!open_) {
        return;
    }
    const float k = ui_.height() / 768.0f;
    const float x0 = std::floor((ui_.width() - 1024.0f * k) / 2);
    ui_.fill({0, 0, ui_.width(), ui_.height()}, render::UiColor{0, 0, 0, 1});
    // MapBack: the top 1024x768 of its 1024x1024 texture.
    ui_.image("interface/WorldMap/MapBack", {x0, 0, 1024.0f * k, 768.0f * k}, {}, {0, 0, 1, 0.75f});
    const auto destinations = game::travel_destinations(sewer_);
    const auto lit = click(pointer_.first, pointer_.second);
    for (std::size_t i = 0; i < destinations.size(); ++i) {
        const auto r = place(i);
        if (!r) {
            continue;
        }
        const game::TravelDestination& d = destinations[i];
        const std::string picture = std::string(sewer_ ? "interface/SewerMap/" : "interface/WorldMap/") +
                                    std::string(sewer_ ? d.sewer_picture : d.world_picture) + (lit == i ? "HL" : "");
        ui_.image(picture, *r, {},
                  {0, 0, static_cast<float>(d.w) / static_cast<float>(d.texture_w),
                   static_cast<float>(d.h) / static_cast<float>(d.texture_h)});
    }
}

} // namespace openbl::ui
