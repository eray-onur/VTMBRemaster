#pragma once

// The dust in the air (docs/RENDERING.md#dust-in-the-light): the maps' own,
// their func_dustmotes volumes drawn as the original draws them
// (DustVolume, volume_motes), and OpenBL's dust in the light: motes
// of dust in the light of the lamps indoors, near the eye: in a spot
// light's cone, or about a bulb. A mote is made as the original's own are
// (func_dustmotes; client.dll's C_Func_Dust): it lives a few seconds,
// drifting slowly, fading in and out once, as large on the screen wherever
// it is, in the pale colour of the maps' dust; its next life is at another
// place. Each is a function of the time alone, so nothing is kept from
// frame to frame. OpenBL's: where they are (the original's fill the maps'
// volumes, lit or not), and that each is as clear as its lamp lights it.
// A lamp at one of the maps' volumes has none of them (near_dust_volume).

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

// A func_dustmotes of the map, the original's own dust (client.dll's
// C_Func_Dust): SpawnRate times a second a mote is made at a random place
// inside the volume's brush, with up to SpeedMax units a second each way,
// to live LifetimeMin to LifetimeMax seconds.
struct DustVolume {
    std::size_t model = 0;            // Its brush model.
    formats::Vec3 mins{}, maxs{};     // That model's box.
    std::int32_t contents = 0;        // What its brush holds: every leaf's of the model's tree.
    std::vector<std::int32_t> clusters; // The world's clusters at its box's middle and corners (none: not known).
    formats::Vec3 color{};            // Color, encoded, 0..1.
    float opacity = 0;                // Alpha over 255: the clearest a mote gets.
    float rate = 0;                   // SpawnRate.
    float life_min = 0, life_max = 0; // LifetimeMin and LifetimeMax, seconds.
    float speed = 0;                  // SpeedMax.
    float size_min = 0, size_max = 0; // SizeMin and SizeMax over 10,000: half a mote's width, a unit deep.
    float seen = 0;                   // DistMax: deeper in the view than this, none.
    std::uint32_t seed = 0;           // Its own motes (its entity's place in the map).
    bool on = true;                   // Neither StartDisabled nor Frozen.
};

// The map's func_dustmotes. A key an entity has not is 0, as in the
// original (CFunc_Dust's constructor, vampire.dll 0x10113c90, sets the
// flag for "on" alone).
std::vector<DustVolume> dust_volumes(const formats::BspFile& bsp);

// What a mote's place must hold, in its volume's brush model
// (BspFile::model_contents). The original keeps a place only if it tests
// as solid (client.dll 0x100bacdd: test al, 1), which the brushes built of
// tools/toolstrigger are and those built of tools/dust are not: that
// material is translucent with no %compile key, so vbsp made them window,
// and 62 of the game's 82 volumes never make a mote in the original.
// OpenBL's: with Dust in the Light on those 62 make theirs too.
inline constexpr std::int32_t kDustInsideOriginal = formats::contents::Solid;
inline constexpr std::int32_t kDustInsideAny = formats::contents::Solid | formats::contents::Window;

// How a volume's living motes were born, kept by volume_motes between
// calls so that it need not work each one out again: only a saving, for
// each is a function of its number.
struct DustBirths {
    struct Born {
        formats::Vec3 at{};    // Where; not `placed` if no place tried was inside the brush.
        formats::Vec3 speed{}; // Units a second each way.
        float life = 0;        // Seconds.
        float size = 0;        // Half its width, a unit deep.
        bool placed = false;
    };
    std::int32_t inside = 0;
    std::int64_t first = 0; // The number of born[0]; the rest follow.
    std::vector<Born> born;
};

inline constexpr int kDustTries = 10;          // Places tried for a new mote (client.dll's nTests).
inline constexpr float kDustWindPull = 50.0f;  // A mote's level speed goes to the wind's by this a second.
inline constexpr float kDustNearest = 4.0f;    // Nearer the eye's plane than this, none.
inline constexpr float kDustRateMost = 1000.0f; // A volume's SpawnRate at the most (OpenBL's).

// The motes of `volume` at `time` (the map's, in seconds), seen from `eye`
// looking along `forward` (of length 1), added to `out`; `inside` is
// kDustInsideOriginal or kDustInsideAny. As the original steps and draws
// them (client.dll 0x100ba3f0): a mote's alpha goes up and down once over
// its life, times 1 less its depth in the view over DistMax; half its
// width is its size times that depth; the level parts of its speed go to
// the wind's, which is none in every map that has a volume. OpenBL's: mote
// k is born at k over SpawnRate with all else worked out from k, so a
// volume is full from the first frame on (the original's fills over its
// first seconds); and kDustPixels, the least size on the screen. `kept`,
// if given, is that volume's from the last call: the motes come out the
// same with it, sooner.
void volume_motes(const formats::BspFile& bsp, const DustVolume& volume, std::int32_t inside, float time,
                  const formats::Vec3& eye, const formats::Vec3& forward, float pixel, std::vector<DustMote>& out,
                  DustBirths* kept = nullptr);

// True if one of `volumes` that makes motes with `inside` lies in the
// reach of the lamp's own dust: about a bulb, or down a spot's cone.
bool near_dust_volume(const std::vector<DustVolume>& volumes, std::int32_t inside, const formats::Vec3& origin,
                      bool spot, const formats::Vec3& direction);

} // namespace openbl::game
