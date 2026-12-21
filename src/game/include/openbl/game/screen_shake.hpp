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

#include <algorithm>
#include <cmath>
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

// The ship's waves (env_floating_camera; client.dll's CViewEffects, whose
// ScreenShake message takes Bloodlines' commands 5, start, and 6, stop:
// SetWaves 0x10196d70, CalcShake 0x10196540, the view's 0x10196b90). From
// `since` seconds after the start (at least 0.01), at the phase since /
// duration (radians): the view rises by sin(phase) x amplitude, and rolls by
// cos(phase) x frequency degrees times a triangle wave of the view's yaw
// plus the entity's (1 at 90 degrees, 0 at 0 and 180, -1 at 270). Any of the
// keys 0 or less: still. *OpenBL's:* the entity's yaw is kept; the
// original's view overwrites it with the roll it worked out, so from the
// second frame on its rolls follow the view's yaw plus the last roll.
inline ShakeOffset floating_camera(float amplitude, float frequency, float duration, float yaw, float since,
                                   float view_yaw) {
    ShakeOffset out;
    if (amplitude <= 0 || frequency <= 0 || duration <= 0) {
        return out;
    }
    const float phase = std::max(since, 0.01f) / duration;
    float a = std::fmod(view_yaw + yaw, 360.0f);
    if (a < 0) {
        a += 360.0f;
    }
    const bool back = a > 180.0f;
    if (back) {
        a = 360.0f - a;
    }
    float r = a / 90.0f;
    if (r > 1.0f) {
        r = 2.0f - r;
    }
    out.offset[2] = std::sin(phase) * amplitude;
    out.roll = (back ? -r : r) * std::cos(phase) * frequency;
    return out;
}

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
