#include "openbl/game/player_body.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/sim/creation.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr float kStill = 5.0f;       // Slower than this (units/s) stands.
constexpr float kFallDelay = 0.15f;  // Off the ground this long without a jump: falling (not a step down).
constexpr float kLandAfter = 0.4f;   // A fall this long lands with "land",
constexpr float kLandTime = 19.0f / 30.0f; // which lasts its 20 frames.

} // namespace

std::string player_body_model(const sim::Rules& rules, const sim::Character& character, int armor) {
    const std::string clan(sim::clan_name(character.current("Clan")));
    const std::string key = (character.male() ? "M_Body" : "F_Body") + std::to_string(std::clamp(armor, 0, 5));
    const std::string path = sim::template_field(rules, "Player_" + clan, key);
    return path.empty() ? std::string{} : formats::normalize_game_path(path);
}

BodyAnimation BodyAnimator::update(const formats::Vec3& velocity, float facing, bool on_ground, bool crouched,
                                   float walk_speed, float run_speed, float seconds) {
    BodyAnimation out;
    const float speed = std::sqrt(velocity[0] * velocity[0] + velocity[1] * velocity[1]);
    // The travel in the body's frame: x forward, y left.
    const float f = facing / kDegrees;
    const float forward = velocity[0] * std::cos(f) + velocity[1] * std::sin(f);
    const float left = -velocity[0] * std::sin(f) + velocity[1] * std::cos(f);
    out.move_yaw = speed > kStill ? std::atan2(left, forward) * kDegrees : 0.0f;
    out.speed = speed;

    if (!on_ground) {
        if (airborne_ == 0.0f) {
            jumped_ = velocity[2] > 0.0f;
        }
        airborne_ += seconds;
        landing_ = 0.0f;
        if (jumped_ && velocity[2] > 0.0f) {
            out.sequence = "jump";
            return out;
        }
        if (jumped_ || airborne_ >= kFallDelay) {
            out.sequence = "falling";
            return out;
        }
    } else {
        if (airborne_ >= kLandAfter && speed <= kStill) {
            landing_ = kLandTime;
        }
        airborne_ = 0.0f;
        jumped_ = false;
    }
    if (speed > kStill) {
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
        out.sequence = speed > kStill ? "sneak" : "crouch";
    } else if (speed <= kStill) {
        out.sequence = "idle01";
    } else {
        out.sequence = speed < 0.5f * (walk_speed + run_speed) ? "walk" : "run";
    }
    return out;
}

} // namespace openbl::game
