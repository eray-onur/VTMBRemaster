#include "openbl/game/melee_weight.hpp"

#include <cmath>

namespace openbl::game {

float weapon_heaviness(int lethality, float knockback_chance) {
    return std::clamp(std::max((static_cast<float>(lethality) - 7.0f) / 9.0f, knockback_chance), 0.0f, 1.0f);
}

BlowWeight landed_weight(float heavy, bool throws, bool killed, bool harmless) {
    if (harmless) {
        return {0.03f, 0.25f};
    }
    BlowWeight w{0.04f + 0.03f * heavy, 0.4f + 0.6f * heavy};
    if (throws) {
        w.hold += 0.03f;
        w.jolt += 0.5f;
    }
    if (killed) {
        w.hold += 0.02f;
        w.jolt += 0.3f;
    }
    return {std::min(w.hold, kMostHold), std::min(w.jolt, kMostJolt)};
}

BlowWeight blocked_weight() {
    return {0.04f, 0.3f};
}

BlowWeight guard_weight(bool timed) {
    return timed ? BlowWeight{kMostHold, 1.2f} : BlowWeight{0.04f, 0.4f};
}

BlowWeight taken_weight(float share, int potence) {
    // A quarter of it is a hard blow, as is any with Potence 5.
    const float hard = std::clamp(share * 4.0f + 0.2f * static_cast<float>(std::max(potence, 0)), 0.0f, 1.0f);
    return {0.03f + 0.04f * hard, 0.5f + 1.2f * hard};
}

void BlowFeel::land(const BlowWeight& weight, float side, float down) {
    hold_ = std::max(hold_, std::min(weight.hold, kMostHold));
    const float length = std::max(std::hypot(side, down), 1.0f);
    const float yaw = weight.jolt * side / length, pitch = -weight.jolt * down / length;
    if (std::hypot(yaw, pitch) > std::hypot(yaw_, pitch_)) {
        yaw_ = yaw;
        pitch_ = pitch;
    }
}

float BlowFeel::step(float seconds) {
    const float held = std::min(hold_, seconds);
    hold_ -= held;
    // At its most while they stand still, then back within a fifth of a second.
    const float left = std::exp(-14.0f * (seconds - held));
    pitch_ *= left;
    yaw_ *= left;
    if (std::hypot(pitch_, yaw_) < 0.01f) {
        pitch_ = yaw_ = 0.0f;
    }
    return seconds - held;
}

} // namespace openbl::game
