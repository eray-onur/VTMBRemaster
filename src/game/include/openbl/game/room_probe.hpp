#pragma once

// OpenBL's: the room round the listener, for its reverb
// (docs/AUDIO.md#room-reverb). The original names a room's sound by hand, on
// 20 of its maps; the rest have none.

#include "openbl/audio/reverb.hpp"
#include "openbl/formats/surface_properties.hpp"
#include "openbl/sim/world.hpp"

#include <array>

namespace openbl::game {

// The share of sound a surface takes in at each bounce, about 200 Hz, 1 kHz
// and 4 kHz, by the letter and name scripts/surfaceproperties.txt gives it.
struct Absorption {
    float low, mid, high;
};
Absorption absorption(const formats::SurfaceProperty& surface);

// What one trace out of the listener found.
struct RoomRay {
    float distance = 0;  // Metres; held to RoomProbe::kReach.
    float slant = 1;     // |cos| of the angle it met the surface at.
    float absorbed = 1;  // The surface's; 1 for the sky and past the reach.
    bool open = true;    // The sky, or nothing within the reach.
    float low = 1, high = 1;  // Absorbed of the lows and the highs; `absorbed` is the middle's.
    formats::Vec3 normal{};   // The surface's, and
    float plane = 0;          // where it lies along that, metres.
};
// The room so many rays, spread evenly, describe: its volume and surfaces
// from their lengths, how long sound lasts in it by Sabine's formula.
// And how long its lows and highs last beside that, the air's share with them.
audio::RoomAcoustics room_acoustics(const RoomRay* rays, std::size_t count);
// Gives `room` the first echoes of a sound made where the listener is, `at`:
// off the walls and the ceiling the rays met nearly straight on, the
// strongest few, each from its side (`right`: the listener's). What they
// take of the level the rest of the reverb loses, kEchoShare of its power at
// most.
void first_echoes(audio::RoomAcoustics& room, const RoomRay* rays, std::size_t count, const formats::Vec3& at,
                  const formats::Vec3& right);
inline constexpr float kEchoShare = 0.4f;

class RoomProbe {
public:
    static constexpr std::size_t kRays = 64, kPerUpdate = 1, kCatchUp = 4;
    static constexpr float kReach = 60.0f; // Metres.
    // Traces kPerUpdate of the rays again from `at`, kCatchUp until all are
    // new when the listener is somewhere else altogether, and gives the room
    // they make.
    audio::RoomAcoustics update(const sim::World& world, const formats::Vec3& at, const formats::Vec3& right);

private:
    std::array<RoomRay, kRays> rays_{};
    std::size_t next_ = 0, stale_ = 0; // stale_: rays from somewhere else.
    const sim::World* world_ = nullptr;
    formats::Vec3 at_{};
};

} // namespace openbl::game
