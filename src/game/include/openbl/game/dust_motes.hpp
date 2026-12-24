#pragma once

// OpenBL's dust in the light (docs/RENDERING.md#dust-in-the-light): motes
// of dust drifting in the light of the lamps indoors, near the eye: in a
// spot light's cone, or about a bulb. Each mote's place is a function of
// the time alone (a slow wander about a place of its own, which itself
// creeps through the light and comes round again), so nothing is kept
// from frame to frame. A mote is lit by where it is in its lamp's light,
// glints as it turns, and is seen only near the eye.

#include "openbl/formats/bsp.hpp"

#include <cstdint>
#include <vector>

namespace openbl::game {

struct DustLamp {
    formats::Vec3 origin{};
    formats::Vec3 color{1, 1, 1}; // Its hue, brightest channel 1.
    float weight = 1;             // How far it has faded in (game::ShaftLights).
    bool spot = false;
    formats::Vec3 direction{0, 0, -1}; // A spot's.
    float cos_outer = -1;              // A spot's outer cone.
    std::uint32_t seed = 0;            // Its own motes (its light's index).
};

struct DustMote {
    formats::Vec3 at{};
    formats::Vec3 right{}, up{}; // Half its width and height, facing the eye.
    formats::Vec3 color{};       // Encoded, 0..1.
    float opacity = 0;
};

inline constexpr int kMotesPerLamp = 450;
inline constexpr float kDustBulbReach = 72.0f;   // A bulb's motes, about it.
inline constexpr float kDustSpotReach = 170.0f;  // A spot's, down its cone.
inline constexpr float kDustSeen = 420.0f;       // Past this from the eye, none (fading from 0.5 of it).
inline constexpr float kDustFinest = 0.04f;      // Half a mote's width: most are near this,
inline constexpr float kDustLargest = 0.13f;     // a few near this.
inline constexpr float kDustPixels = 1.1f;       // Half its width on the screen at the least, in pixels.

// The motes `lamp` lights at `time`, seen from `eye`, added to `out`; those
// too dim to see are left out. `pixel`: a pixel's width in the world, one
// unit from the eye.
void dust_motes(const DustLamp& lamp, float time, const formats::Vec3& eye, float pixel, std::vector<DustMote>& out);

} // namespace openbl::game
