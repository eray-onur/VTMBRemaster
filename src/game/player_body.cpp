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
constexpr float kLeapSpeed = 10.0f;  // Faster than this over the ground, a jump is a leap; slower, a hop (CheckJumpButton).
constexpr float kLongAir = 1.0f;     // A leap or hop still in the air after this long is falling.
// Rising faster than this, the body is flung higher than any jump takes it
// (rules.txt's BaseJumpVelocity, 185, held at most at that): OpenBL's
// Maintain and Descent (below).
constexpr float kFlung = 200.0f;
// Landing faster than a jump comes down (units/s) is a landing to show; a
// jump's own landing goes straight on. Past the speed of a fall that hurts
// (240 units at the player's 600 units/s^2) it is a hard one.
constexpr float kSoftLanding = 260.0f;
constexpr float kHardLanding = 537.0f;
constexpr float kLandTime = 19.0f / 30.0f;     // "land": its 20 frames,
constexpr float kLandHardTime = 70.0f / 30.0f; // "land_hard": its 71.

} // namespace

std::string player_model_name(const sim::Rules& rules, const sim::Character& character, int armor) {
    const std::string key = (character.male() ? "M_Body" : "F_Body") + std::to_string(std::clamp(armor, 0, 5));
    return std::string(sim::template_field(rules, character.clan_template(), key));
}

std::string player_body_model(const sim::Rules& rules, const sim::Character& character, int armor) {
    const std::string path = player_model_name(rules, character, armor);
    return path.empty() ? std::string{} : formats::normalize_game_path(path);
}

BodyAnimation BodyAnimator::update(const formats::Vec3& velocity, float facing, bool on_ground, bool jumping,
                                   bool crouched, float walk_speed, float wish_speed, float seconds, int water_level,
                                   int ladder) {
    BodyAnimation out;
    const float speed = std::sqrt(velocity[0] * velocity[0] + velocity[1] * velocity[1]);
    // The travel in the body's frame: x forward, y left.
    const float f = facing / kDegrees;
    const float forward = velocity[0] * std::cos(f) + velocity[1] * std::sin(f);
    const float left = -velocity[0] * std::sin(f) + velocity[1] * std::cos(f);
    // vampire.dll: the body's yaw less the travel's (right positive, as the
    // models' run_90 and walk_90 step to the right), eased at 720 degrees a
    // second while it keeps changing (0x10164870).
    const float target = speed > kStill ? std::atan2(-left, forward) * kDegrees : 0.0f;
    float diff = std::remainder(target - move_yaw_, 360.0f);
    const float most = 720.0f * seconds;
    move_yaw_ = std::remainder(move_yaw_ + std::clamp(diff, -most, most), 360.0f);
    out.move_yaw = move_yaw_;
    out.speed = speed;
    if (speed > kMoving) {
        moving_ = true;
    } else if (speed < kStill) {
        moving_ = false;
    }

    // On a ladder, or in water from the waist up, the player is off the
    // ground but not in the air. Until 2026-12-30 a swimmer was, and fell
    // all the way (Air::Falling's sequence) instead of swimming.
    const bool swimming = water_level >= 2;
    if (swimming) {
        airborne_ = landing_ = fall_speed_ = 0.0f;
        air_ = Air::None;
    }
    if (!on_ground && ladder == 0 && !swimming) {
        if (airborne_ == 0.0f && jumping) {
            // The take-off, as vampire.dll's CheckJumpButton tells them apart.
            air_ = speed > kLeapSpeed ? Air::Leap : Air::HopUp;
        } else if (airborne_ == 0.0f && was_on_ladder_) {
            // Off a ladder (its leap, or letting go): falling at once, as
            // vampire.dll's LadderMove sets it (0x10123821).
            air_ = Air::Falling;
        }
        airborne_ += seconds;
        landing_ = 0.0f;
        fall_speed_ = std::max(-velocity[2], 0.0f);
        if (air_ == Air::HopUp && velocity[2] <= 0.0f) {
            air_ = Air::HopDown;
        }
        // Flung higher than a jump goes (a push, a blast): the leap's flight
        // up, then its way down to the landing. vampire.dll's SetAnimation
        // maps Maintain and Descent to these, but its movement never sets
        // them (docs/CAMERA.md); when they play is OpenBL's.
        if (velocity[2] > kFlung) {
            air_ = Air::Maintain;
        } else if (air_ == Air::Maintain && velocity[2] <= 0.0f) {
            air_ = Air::Descent;
        }
        // Losing the ground at a bump or the top of a slope is no fall yet.
        if ((air_ == Air::None && airborne_ >= kFallDelay) ||
            ((air_ == Air::Leap || air_ == Air::HopDown) && airborne_ >= kLongAir)) {
            air_ = Air::Falling;
        }
        switch (air_) {
        case Air::Leap:
            out.sequence = "leap";
            return out;
        case Air::HopUp:
            out.sequence = "hop_up";
            return out;
        case Air::HopDown:
            out.sequence = "hop_down";
            return out;
        case Air::Falling:
            out.sequence = "falling";
            return out;
        case Air::Maintain:
            out.sequence = "leap_ascend";
            return out;
        case Air::Descent:
            out.sequence = "leap_descend";
            return out;
        case Air::None:
            break;
        }
    } else {
        // A jump lands straight back into what the player does; a fall shows
        // its landing, standing (vampire.dll lands only without movement keys).
        if (airborne_ > 0.0f && ladder == 0 &&
            (air_ == Air::Falling || air_ == Air::Descent || fall_speed_ > kSoftLanding) && !moving_) {
            hard_ = fall_speed_ > kHardLanding;
            landing_ = hard_ ? kLandHardTime : kLandTime;
        }
        airborne_ = 0.0f;
        air_ = Air::None;
    }
    if (moving_) {
        landing_ = 0.0f;
    }
    if (landing_ > 0.0f) {
        out.sequence = hard_ ? "land_hard" : "land";
        landing_ = std::max(landing_ - seconds, 0.0f);
        if (landing_ > 0.0f) {
            return out;
        }
    }
    was_on_ladder_ = ladder != 0;
    if (ladder != 0) {
        // Down (ACT_CLIMB_DOWN) when sinking faster than 40 units a second,
        // else up (ACT_CLIMB_UP), held while within 40 either way; at the
        // usual rate, not paced by the climb (0x10164bb8). OpenBL's: sliding
        // along the ladder (faster than 10 a second over the ground) plays
        // the climb up too, where the original holds it (its first person
        // never shows the body there; the models have no sideways climb).
        const bool sliding = speed > 10.0f;
        out.sequence = velocity[2] < -40.0f ? "ladder_down" : "ladder_up";
        out.rate = std::abs(velocity[2]) < 40.0f && !sliding ? 0.0f : 1.0f;
        out.speed = 0.0f;
        out.move_yaw = 0.0f;
        landing_ = 0.0f;
        return out;
    }
    if (water_level >= 2) {
        // ACT_SWIM faster than 25 units a second under water, or faster than
        // 75 off the bottom; ACT_TREADWATER otherwise (0x10164d1a). The
        // original also asks for more than 20 units a second along the
        // map's x (a slip, docs/ORIGINAL_ISSUES.md); OpenBL leaves that out.
        const bool swim = (speed > 25.0f && water_level >= 3) || (speed > 75.0f && !on_ground);
        out.sequence = swim ? "swim" : "treadwater";
        out.speed = 0.0f;
        landing_ = 0.0f;
        return out;
    }
    if (crouched) {
        out.sequence = moving_ ? "sneak" : "crouch";
    } else if (!moving_) {
        out.sequence = "idle01";
    } else {
        // A walk while both how fast it goes and how fast the controls ask
        // are within the forward walk's speed and a unit (the forward column
        // of m_flWalkForwardSpeeds, +0x1bd4; 0x10164b49), else a run.
        const bool walk = speed <= walk_speed + 1.0f && wish_speed <= walk_speed + 1.0f;
        out.sequence = walk ? "walk" : "run";
    }
    return out;
}

} // namespace openbl::game
