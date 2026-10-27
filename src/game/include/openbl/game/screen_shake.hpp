#pragma once

// Screen shakes, as Source's client shakes the view (CViewEffects::CalcShake):
// every 1 / frequency seconds a new random offset (up to the amplitude on
// each axis) and roll (up to a quarter of it); each frame they are scaled by
// the time left squared and a sine of time × frequency / time left, so the
// view jitters faster and smaller as the shake ends, while the amplitude
// itself decays over duration × frequency frames' worth of time. The
// shake's amplitude falls off with distance from where it started
// (UTIL_ScreenShake): 1 − distance / radius, nothing beyond the radius.
// Potence's killing blows shake the view so (rules.txt's
// Discipline_Info/Potence_ScreenShake; docs/scripting/disciplines.md#potence).

#include "openbl/formats/bsp.hpp"

#include <cstdint>
#include <random>
#include <vector>

namespace openbl::game {

struct ShakeParams {
    float amplitude = 0;  // Units (and a quarter of it degrees of roll).
    float frequency = 0;  // New offsets a second.
    float duration = 0;   // Seconds.
    float radius = 0;     // Units; 0: everywhere at full amplitude.
};

struct ShakeOffset {
    formats::Vec3 offset{}; // Added to the view's position.
    float roll = 0;         // Degrees, about the view's direction.
};

class ScreenShake {
public:
    explicit ScreenShake(std::uint32_t seed = 1) : rng_(seed) {}

    // A shake starting at `centre` at `time`, felt by a viewer at `viewer`.
    void start(const ShakeParams& params, const formats::Vec3& centre, const formats::Vec3& viewer, float time);
    // The view's offset at `time` (`dt` since the last call); ended shakes drop out.
    ShakeOffset update(float time, float dt);
    bool active() const { return !shakes_.empty(); }

private:
    struct Shake {
        float amplitude = 0, frequency = 0, duration = 0, end = 0, next = 0;
        formats::Vec3 offset{};
        float roll = 0;
    };
    std::vector<Shake> shakes_;
    std::mt19937 rng_;
};

} // namespace openbl::game
