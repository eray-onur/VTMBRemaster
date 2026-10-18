#include "openbl/game/player_body.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/sim/creation.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr float kStill = 5.0f;       // Slower than this (units/s) stands,
constexpr float kMoving = 15.0f;     // and faster than this moves (pushing against a wall jitters between).
constexpr float kFallDelay = 0.25f;  // Off the ground this long without a jump: falling (not a bump or a step down).
constexpr float kRunMargin = 15.0f;  // Units/s past halfway between walk and run speeds before switching.
constexpr float kLandAfter = 0.4f;   // A fall this long lands with "land",
constexpr float kLandTime = 19.0f / 30.0f; // which lasts its 20 frames.

} // namespace

std::string player_body_model(const sim::Rules& rules, const sim::Character& character, int armor) {
    const std::string clan(sim::clan_name(character.current("Clan")));
    const std::string key = (character.male() ? "M_Body" : "F_Body") + std::to_string(std::clamp(armor, 0, 5));
    const std::string path = sim::template_field(rules, "Player_" + clan, key);
    return path.empty() ? std::string{} : formats::normalize_game_path(path);
}

BodyAnimation BodyAnimator::update(const formats::Vec3& velocity, float facing, bool on_ground, bool jumping,
                                   bool crouched, float walk_speed, float run_speed, float seconds) {
    BodyAnimation out;
    const float speed = std::sqrt(velocity[0] * velocity[0] + velocity[1] * velocity[1]);
    // The travel in the body's frame: x forward, y left.
    const float f = facing / kDegrees;
    const float forward = velocity[0] * std::cos(f) + velocity[1] * std::sin(f);
    const float left = -velocity[0] * std::sin(f) + velocity[1] * std::cos(f);
    out.move_yaw = speed > kStill ? std::atan2(left, forward) * kDegrees : 0.0f;
    out.speed = speed;
    if (speed > kMoving) {
        moving_ = true;
    } else if (speed < kStill) {
        moving_ = false;
    }

    if (!on_ground) {
        airborne_ += seconds;
        landing_ = 0.0f;
        // A jump shows at once; losing the ground at a bump or the top of a
        // slope only once it is a fall.
        if (jumping && velocity[2] > 0.0f) {
            out.sequence = "jump";
            return out;
        }
        if (jumping || airborne_ >= kFallDelay) {
            out.sequence = "falling";
            return out;
        }
    } else {
        if (airborne_ >= kLandAfter && !moving_) {
            landing_ = kLandTime;
        }
        airborne_ = 0.0f;
    }
    if (moving_) {
        landing_ = 0.0f;
    }
    if (landing_ > 0.0f) {
        out.sequence = "land";
        landing_ = std::max(landing_ - seconds, 0.0f);
        if (landing_ > 0.0f) {
            return out;
        }
    }
    if (crouched) {
        out.sequence = moving_ ? "sneak" : "crouch";
    } else if (!moving_) {
        out.sequence = "idle01";
    } else {
        // Speed dips (turning, bumps) do not flicker between them.
        const float middle = 0.5f * (walk_speed + run_speed);
        if (speed > middle + kRunMargin) {
            running_ = true;
        } else if (speed < middle - kRunMargin) {
            running_ = false;
        }
        out.sequence = running_ ? "run" : "walk";
    }
    return out;
}

} // namespace openbl::game
