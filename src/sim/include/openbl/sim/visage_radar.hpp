#pragma once

// The warning a character of monstrous visage gets of the people near who
// would be frightened by their face (docs/scripting/reactions.md#the-warning):
// client.dll's HudAreaIcon element (0x10051df0), its numbers in 255ths and
// its speeds as there.

#include <optional>

namespace openbl::sim {

class VisageRadar {
public:
    // The client's cvars, with their defaults.
    float near_distance = 80; // nosradar_min_strike_dist: within it the arrow flashes.
    float far_distance = 190; // nosradar_max_strike_dist: from here on it fades in.
    float flash_speed = 8;    // nosradar_flash_speed, radians a second.

    struct Reading {
        float distance = 0; // From the player's feet to the NPC's.
        float bearing = 0;  // Degrees to the left of where the player looks.
    };
    // Each frame, at `now` seconds; nullopt: nobody to be warned of.
    void update(const std::optional<Reading>& reading, double now, double seconds);

    float frame() const { return frame_ / 255.0f; } // The dial's opacity, 0 to 1.
    float arrow() const { return arrow_ / 255.0f; } // The arrow's.
    float bearing() const { return bearing_; }      // Where the arrow points, degrees to the left of ahead.

private:
    float frame_ = 0, arrow_ = 0, bearing_ = 0;
};

} // namespace openbl::sim
