#pragma once

// *OpenBL's own:* the player's melee attacks find their target
// (docs/scripting/melee.md#attacks-that-find-their-target): an attack turns
// to an enemy about where the view looks or a strafe key points, and steps a
// little further to one just out of its reach. The original's face where the
// view looks (cl_meleefaceattack 1), and so do these with no enemy about.

#include "openbl/formats/bsp.hpp"
#include "openbl/game/melee.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace openbl::game {

// The whole of it, on or off. False: every attack faces where the view looks
// and moves as its animation has it.
inline constexpr bool kMeleeAim = true;

// How far ahead of where it starts an attack strikes, its body carried along
// by its motion at no more than `pace` units a second (the player's fastest),
// and when it strikes furthest, in seconds from its start. Both 0: it strikes
// nothing.
struct MeleeReach {
    float ahead = 0, when = 0;
};
MeleeReach melee_reach(const MeleeAttack& attack, float pace);

// Someone an attack may turn to: an enemy alive and in sight.
struct MeleeTarget {
    std::uint32_t id = 0;
    formats::Vec3 feet{};
    bool down = false; // Thrown, not up yet: another is preferred.
};

// The strafe key held points this way from where the view looks, degrees
// (left positive): 90 for left, 45 for left and forward. None held, both, or
// one with back (a leap ahead, in every weapon's moves): nullopt.
std::optional<float> steer_of(std::uint32_t held);

// Which way an attack goes.
struct MeleeAim {
    std::uint32_t id = 0;
    float yaw = 0;        // At the target, degrees.
    float distance = 0;   // To its middle, over the ground.
    bool steered = false; // Off to the side the strafe key points to, not ahead.
};
// The target for an attack from `feet` with the view along `yaw`: the one
// best in line with the strafe key held, if any is; else the one best in line
// with the view; within `reach` units over the ground. None: nullopt.
std::optional<MeleeAim> melee_aim(const std::vector<MeleeTarget>& targets, const formats::Vec3& feet, float yaw,
                                  std::optional<float> steer, float reach);

constexpr float kAimAhead = 45.0f; // Degrees off the view's line, either way.
constexpr float kAimSteer = 45.0f; // Off the way a strafe key points.
constexpr float kAimHeight = 60.0f; // Units above or below.
constexpr float kAimStep = 40.0f;  // The most a step is lengthened by.
constexpr float kAimTurn = 1080.0f; // Degrees a second the body turns to it.

// How much further than its own motion an attack that strikes `ahead` carries
// the body to one `distance` away: 0 within its reach, or too far for it.
float melee_step(float ahead, float distance);
// The furthest one is turned to: what the attack and the longest step reach.
float melee_aim_reach(float ahead);

} // namespace openbl::game
