#pragma once

// OpenBL's lamp streaks (docs/RENDERING.md#lamp-streaks): which of a map's
// lamps leave a streak on rain-wet ground. A lamp does when the
// player sees it shine: a light with a glow sprite drawn at it. A light that
// only fills a street or a room leaves none, nor does a lamp whose glow is
// switched off.

#include "openbl/formats/bsp.hpp"

#include <array>
#include <cstddef>
#include <string_view>
#include <vector>

namespace openbl::render {

// A lamp and the glow drawn at it.
struct LampGlow {
    std::size_t light = 0;     // Its index in BspFile::world_lights,
    std::size_t entity = 0;    // the glow's in BspFile::entities,
    std::array<float, 3> at{}; // and where the glow is drawn.
};

constexpr float kLampGlowNear = 48.0f; // A glow no farther from a light is its glow.

// Whether an entity is a lamp's glow, by its class and its sprite.
bool lamp_glow(std::string_view classname, std::string_view model);

// The map's lamps, by light: each glow with the brightest point or spot light
// near it, and each light with one glow at most, so that a fixture lit by two
// lights streaks once.
std::vector<LampGlow> lamp_glows(const formats::BspFile& bsp);

} // namespace openbl::render
