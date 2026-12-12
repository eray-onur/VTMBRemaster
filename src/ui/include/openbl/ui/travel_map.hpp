#pragma once

// The travel maps (docs/scripting/travel.md): client.dll's map screen for
// the cab (the world map) and the sewers. Los Angeles (interface/WorldMap/
// MapBack) with a picture for each destination open (game::
// travel_destinations), lit (its HL picture) under the pointer; the map the
// player is on cannot be picked. Laid out in 1024x768 units, scaled by the
// screen's height and centred.

#include "openbl/game/travel.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace openbl::ui {

class TravelMap {
public:
    explicit TravelMap(render::UiRenderer& ui) : ui_(ui) {}

    // Brings it up: which map, the destinations open (a bit each), the map
    // the player is on.
    void open(bool sewer, std::uint32_t open, std::string current_map);
    void close() { open_ = false; }
    bool is_open() const { return open_; }
    bool sewer() const { return sewer_; }
    // The pointer, in screen pixels.
    void point(float x, float y) { pointer_ = {x, y}; }
    // A click: the destination picked, if any.
    std::optional<std::size_t> click(float x, float y) const;
    void draw();

private:
    // A destination's place on the screen; nothing if it is not offered.
    std::optional<render::UiRect> place(std::size_t index) const;
    bool pickable(std::size_t index) const;

    render::UiRenderer& ui_;
    bool open_ = false, sewer_ = false;
    std::uint32_t offered_ = 0;
    std::string current_;
    std::pair<float, float> pointer_{-1.0f, -1.0f};
};

} // namespace openbl::ui
