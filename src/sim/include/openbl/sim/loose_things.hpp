#pragma once

// OpenBL's own rules for loose things in a fight (docs/scripting/loose_things.md):
// thrown, held up as a shield, or shoved, they count. The numbers alone; who
// is struck and what holds is PhysicsProps', what it does to them the game's.

#include "openbl/formats/bsp.hpp"

#include <string_view>

namespace openbl::sim {

// All of it: false, and loose things do what they do in the original.
inline constexpr bool kLooseThings = true;

// What one weighing `mass` kilograms does to whom it meets at `speed` units
// a second: the root of the two multiplied, over 5, at most 40; half of it
// when it was shoved, not thrown. Bashing, before the soak.
float hurled_damage(float mass, float speed, bool shoved);
// Slower than this it does nothing: thrown, and shoved.
inline constexpr float kThrownLeast = 200.0f, kShovedLeast = 90.0f;
// What it makes one do who takes `damage` of it (before the soak): flinch
// under 8, stagger from there, and from 20 it may knock them down. Shoved, it
// staggers at most.
enum class HurledReaction { Flinch, Stagger, Fall };
HurledReaction hurled_reaction(float damage, bool shoved);
// How many successes a defence roll needs to get out of the way of one that
// comes at `speed`; one fewer raises a guard.
int hurled_dodge(float speed);

// What a blow or the player's running makes a thing hurt others: 10 to 85 kg.
inline constexpr float kShovedLightest = 10.0f, kShovedHeaviest = 85.0f;
// Each is hurt by a shoved thing once in so many seconds.
inline constexpr float kShovedAgain = 5.0f;
// How fast a melee blow sends one of `mass`, struck by one of `strength`.
float blow_shove_speed(float mass, int strength);

// How loud one lands at `speed`: 0 soft, 1 medium, 2 loud
// (PHYSICS_SOFT, _MEDIUM, _LOUD).
int landing_loudness(float speed);

// Held in a fight, a thing at least so wide and tall is a shield.
inline constexpr float kShieldWide = 20.0f, kShieldTall = 24.0f;
bool shield_sized(const formats::Vec3& lo, const formats::Vec3& hi);
// The points of damage it stops before it is used up: its kilograms, by its
// material (surfaceproperties.txt) once for cardboard, six times for metal,
// three times for the rest; 10 to 150.
float shield_toughness(float mass, std::string_view surface);
// Cardboard lets half of each shot through.
bool shield_half(std::string_view surface);
// From so many kilograms the player cannot run with it in a fight.
inline constexpr float kShieldSlows = 10.0f;
// A gunman whose shots it has stopped for so many seconds goes round it.
inline constexpr float kShieldPatience = 3.0f;

} // namespace openbl::sim
