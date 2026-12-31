#include "openbl/sim/visage_radar.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::sim {

namespace {

constexpr float kFadeSpeed = 510.0f; // Both opacities', a second.
constexpr float kTurnSpeed = 360.0f; // The arrow's, degrees a second.

float approach(float from, float to, float step) {
    return from + std::clamp(to - from, -step, step);
}

} // namespace

void VisageRadar::update(const std::optional<Reading>& reading, double now, double seconds) {
    const float dt = static_cast<float>(std::clamp(seconds, 0.0, 0.25));
    const float fade = kFadeSpeed * dt;
    if (!reading || reading->distance >= far_distance) {
        frame_ = approach(frame_, 0, fade);
        arrow_ = approach(arrow_, 0, fade);
        return;
    }
    if (reading->distance < near_distance) {
        // The flash: from 121 to 242 of 255.
        const double wave = std::clamp((std::sin(now * flash_speed) + 1.0) * 0.5, 0.0, 1.0);
        arrow_ = static_cast<float>(wave * 121.125 + 121.125);
        frame_ = approach(frame_, 255, fade);
    } else {
        const float span = std::max(far_distance - near_distance, 1.0f);
        const float level = (1.0f - (reading->distance - near_distance) / span) * 255.0f;
        arrow_ = approach(arrow_, level, fade);
        frame_ = approach(frame_, level, fade);
    }
    const float off = std::remainder(reading->bearing - bearing_, 360.0f);
    bearing_ = std::remainder(bearing_ + std::clamp(off, -kTurnSpeed * dt, kTurnSpeed * dt), 360.0f);
}

} // namespace openbl::sim
