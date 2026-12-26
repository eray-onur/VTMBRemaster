#pragma once

// OpenBL's dust in the light (docs/RENDERING.md#dust-in-the-light): motes
// of dust in the light of the lamps indoors, near the eye: in a spot
// light's cone, or about a bulb. A mote is made as the original's own are
// (func_dustmotes; client.dll's C_Func_Dust): it lives a few seconds,
// drifting slowly, fading in and out once, as large on the screen wherever
// it is, in the pale colour of the maps' dust; its next life is at another
// place. Each is a function of the time alone, so nothing is kept from
// frame to frame. OpenBL's: where they are (the original's fill the maps'
// volumes, lit or not), and that each is as clear as its lamp lights it.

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
// The original's motes, as nearly all of the game's 82 func_dustmotes have
// them (64 of them these very values):
inline constexpr float kDustOpacity = 100.0f / 255.0f; // Alpha 100: the clearest a mote gets.
inline constexpr formats::Vec3 kDustColour{205.0f / 255.0f, 201.0f / 255.0f, 182.0f / 255.0f}; // Color, encoded.
inline constexpr float kDustLifeMin = 3.0f;      // LifetimeMin and LifetimeMax, seconds.
inline constexpr float kDustLifeMax = 5.0f;
inline constexpr float kDustSpeed = 2.0f;        // SpeedMax: units a second each way, at the most.
inline constexpr float kDustSizeMin = 7.0e-4f;   // SizeMin and SizeMax over 10,000: half a mote's width,
inline constexpr float kDustSizeMax = 12.0e-4f;  // a unit from the eye.
inline constexpr float kDustPixels = 1.1f;       // Half its width on the screen at the least, in pixels.
inline constexpr float kDustFaintest = 0.01f;    // Fainter than this, a mote is left out.
inline constexpr float kDustLit = 3.0f;          // A third of its lamp's light makes a mote as clear as it gets.

// The motes `lamp` lights at `time`, seen from `eye`, added to `out`; those
// too dim to see are left out. `pixel`: a pixel's width in the world, one
// unit from the eye.
void dust_motes(const DustLamp& lamp, float time, const formats::Vec3& eye, float pixel, std::vector<DustMote>& out);

} // namespace openbl::game
