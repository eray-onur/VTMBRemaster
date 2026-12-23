#pragma once

// OpenBL's: the room round the listener, for its reverb
// (docs/AUDIO.md#room-reverb). The original names a room's sound by hand, on
// 20 of its maps; the rest have none.

#include "openbl/audio/reverb.hpp"
#include "openbl/formats/surface_properties.hpp"
#include "openbl/sim/world.hpp"

#include <array>

namespace openbl::game {

// The share of sound a surface takes in at each bounce, by the letter and
// name scripts/surfaceproperties.txt gives it.
float absorption(const formats::SurfaceProperty& surface);

// What one trace out of the listener found.
struct RoomRay {
    float distance = 0;  // Metres; held to RoomProbe::kReach.
    float slant = 1;     // |cos| of the angle it met the surface at.
    float absorbed = 1;  // The surface's; 1 for the sky and past the reach.
    bool open = true;    // The sky, or nothing within the reach.
};
// The room so many rays, spread evenly, describe: its volume and surfaces
// from their lengths, how long sound lasts in it by Sabine's formula.
audio::RoomAcoustics room_acoustics(const RoomRay* rays, std::size_t count);

class RoomProbe {
public:
    static constexpr std::size_t kRays = 64, kPerUpdate = 1, kCatchUp = 4;
    static constexpr float kReach = 60.0f; // Metres.
    // Traces kPerUpdate of the rays again from `at`, kCatchUp until all are
    // new when the listener is somewhere else altogether, and gives the room
    // they make.
    audio::RoomAcoustics update(const sim::World& world, const formats::Vec3& at);

private:
    std::array<RoomRay, kRays> rays_{};
    std::size_t next_ = 0, stale_ = 0; // stale_: rays from somewhere else.
    const sim::World* world_ = nullptr;
    formats::Vec3 at_{};
};

} // namespace openbl::game
