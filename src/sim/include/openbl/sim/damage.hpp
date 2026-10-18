#pragma once

// Damage, healing and death (docs/scripting/damage.md), as vampire.dll runs
// them. The Health stat counts damage taken (0: unhurt; Max_Health: dead);
// Health_Aggravated_Dmg counts how much of it is aggravated.
//
// Damage arrives two ways. Plain damage (trigger_hurt) is a number: its whole
// points go onto Health unsoaked (CBaseCombatCharacter::OnTakeDamage_Alive).
// Dice damage (falls now, weapons later; the original's CVDmg_t) is a number
// of dice of a kind: rolled against difficulty 6, less what the target soaks
// (its Automatic_Soak_Successes, Fortitude's, and a roll of its soak feat).
// Burns and three of Bloodlines' own damage bits are aggravated: only
// Fortitude soaks them, and they heal more slowly.

#include "openbl/sim/character.hpp"

#include <random>

namespace openbl::sim {

// Source's damage bits the original reads.
namespace damage_bits {
constexpr int Burn = 8;
constexpr int Fall = 32;
// DMG_BURN and three of Bloodlines' own: aggravated damage.
constexpr int Aggravated = static_cast<int>(0xC8000008u);
} // namespace damage_bits

// Hit points left: Max_Health less the damage taken.
int hit_points(const Character& c);
bool dead(const Character& c);

// Plain damage, as OnTakeDamage_Alive takes it: its whole points onto
// Health (and Health_Aggravated_Dmg for aggravated bits). `unkillable`:
// Health stops at the cap. Returns the points taken.
int take_damage(Character& c, float amount, int bits, bool unkillable = false);
// CBaseCombatCharacter::HealthHeal: a point at a time while hurt and alive;
// the aggravated damage goes once the rest has. Returns the points healed.
int heal(Character& c, int points);

// A roll of d10s (the original's dice: a 10 succeeds and rolls again, at
// most 250 dice; a 1 takes a success away).
struct DiceRoll {
    int successes = 0, ones = 0;
    // Successes less ones, not below 0.
    int net() const { return successes > ones ? successes - ones : 0; }
    // No success and a 1.
    bool botched() const { return successes == 0 && ones > 0; }
};
DiceRoll roll_dice(int dice, int difficulty, std::mt19937& rng);

// The original's CVDmg_t: damage in dice.
enum class DamageKind { Bashing = 0, Lethal = 1, Aggravated = 2 };
struct DiceDamage {
    DamageKind kind = DamageKind::Bashing;
    int dice = 0;
    int bits = 0; // Source damage bits (DMG_FALL ...).
};
// What it does to `target` (the original's damage callback): the dice
// rolled at difficulty 6, at least one success unless they botch; less the
// target's soak (Automatic_Soak_Successes, and unless aggravated a roll of
// its soak feat for the kind at soak_difficulty_pc), never below 0.
int roll_damage(const Character& target, const DiceDamage& damage, std::mt19937& rng);
// The feat a character soaks a kind of damage with (Kindred's).
std::string_view soak_feat(DamageKind kind, int bits);

// Landing at `speed` (units per second down) under `gravity`: how far that
// fall was, past the safe distance, in dice (the game rules'
// FlPlayerFallDamage); 0 or less: no damage. Under 10 dice it is bashing,
// else lethal falling damage (DMG_FALL).
int fall_dice(const HealthRules& rules, float speed, float gravity);
DiceDamage fall_damage(int dice);

// The slow regeneration (UpdateVampHeal_HOT): seconds until the next
// point heals, from the damage now: 15 when unhurt (it looks again then),
// else heal_rate, longer while aggravated damage is left.
double heal_delay(const Character& c);
// The points that heal at once (at least 1).
int heal_amount(const Character& c);

} // namespace openbl::sim
