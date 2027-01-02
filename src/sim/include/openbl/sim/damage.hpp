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

#include <array>
#include <random>
#include <string>

namespace openbl::sim {

// Source's damage bits the original reads, and Bloodlines' own (the names a
// weapon's "Dmg" gives: CVDmg_t::StrToDMGFlags, vampire.dll 0x101fab10).
namespace damage_bits {
constexpr int Crush = 1;
constexpr int Bullet = 2;
constexpr int Slash = 4;
constexpr int Burn = 8;
constexpr int Fall = 32;
constexpr int Blast = 64;
constexpr int Club = 0x80;
constexpr int NeverGib = 0x1000;  // DMG_NEVERGIB.
constexpr int AlwaysGib = 0x2000; // DMG_ALWAYSGIB.
constexpr int Buckshot = 0x4000000;
constexpr int SuperClawBite = 0x8000000;
constexpr int ClawBite = 0x10000000;
constexpr int Sunlight = 0x40000000;
constexpr int Faith = static_cast<int>(0x80000000u);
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
// OpenBL's: the share of a damage that nothing soaks (a fire's, a closing
// door's) left to one whose Fortitude is `level`: a tenth less a level, half
// at the least (docs/scripting/disciplines.md#fortitude-beyond).
float unsoaked_share(int level);
// OpenBL's: whether `c` has Fortitude at work to be seen (its sheen): a
// vampire's own, not the hunters' faith, which the files hang on the same.
bool fortitude_sheen(const Character& c);
// What it does to `target` (the original's damage callback): the dice
// rolled at difficulty 6, at least one success unless they botch; less the
// target's soak (Automatic_Soak_Successes, and unless aggravated a roll of
// its soak feat for the kind at the soak difficulty, the player's or NPCs'),
// never below 0; times the target's damage filter for the kind.
int roll_damage(const Character& target, const DiceDamage& damage, std::mt19937& rng);
// OpenBL's: what is left of `points` that land whole, not in dice (a thrown
// thing's), after the same soak and filter.
float soaked_points(const Character& target, DamageKind kind, float points, int bits, std::mt19937& rng);
// What is left of a discipline's damage (a hit's Dmg_Health, Dmg_Health_Src):
// lethal and a club's (0x101de2f0), its points the hits themselves, less
// the target's lethal soak (armour) and Fortitude. No damage filter: on
// this way the original works one out and never multiplies by it
// (docs/scripting/disciplines.md#a-powers-damage).
float soaked_discipline(const Character& target, float points, std::mt19937& rng);
// The feat a character soaks a kind of damage with: Kindred's
// (Soak_vs_Bashing_Kindred ...) or mortals' (Soak_vs_Bashing ...).
std::string_view soak_feat(DamageKind kind, int bits, bool kindred = true);
// The difficulty of `c`'s soak and defence rolls (Damage_Info).
int soak_difficulty(const Character& c);
int defense_difficulty(const Character& c);
// The part of a kind of damage `c` takes (its template's DamageFilter...;
// burns use DamageFilterFlame).
float damage_filter(const Character& c, DamageKind kind, int bits);

// A blast's throw of the player (DMG_BLAST; CreateDamageEffects at
// 0x10331211): the damage times 50 units a second, within 200 and 1000. The
// damage is its dice, which are rolled and soaked only after
// (CVDmg_t::GetDmg, 0x101faa70).
inline float blast_throw_speed(float points) {
    const float speed = points * 50.0f;
    return speed < 200.0f ? 200.0f : speed > 1000.0f ? 1000.0f : speed;
}
// How fast it leaves the player, struck at `centre` by a blast at `from`
// while moving at `velocity`: away from it at that speed, the vertical
// share tripled, added to what they had. *OpenBL's:* up at no less than
// kBlastLift, as a thrown NPC goes up. The original's goes straight away
// from the blast, so one level with the player's middle only slid them
// along the floor, and one above it pressed them into it.
constexpr float kBlastLift = 200.0f;
formats::Vec3 blast_throw(const formats::Vec3& centre, const formats::Vec3& from, const formats::Vec3& velocity,
                          float points);

// --- Melee (docs/scripting/melee.md#resolution) ------------------------------

// *OpenBL's:* how a gun's damage falls with the way its shot went
// (docs/scripting/melee.md#range): all of it as far as `full` units, half of
// it from `half` on, evenly between; `half` 0, no less however far.
struct DamageRange {
    float full = 0, half = 0;
    // The share of the damage left after `distance` units, 0.5 to 1.
    float share(float distance) const;
};

// A melee weapon's attack, from its item's activation.
struct MeleeWeapon {
    int base_lethality = 5;    // BaseLethality (vampire.dll's default when absent).
    int skill_requirement = 1; // SkillRequirement.
    std::string feat;          // The Dmg's feat, whose value is the attacker's skill.
    DiceDamage damage;         // The Dmg's kind and bits; its dice are left to the blow.
    // A stat the Dmg names before its number ("Strength 1 Aggravated ...":
    // the werewolf's head, the holy light, the physics hands), whose value
    // the attacker adds to the dice (CVDmg_t::SetSrc, 0x101fa960). Empty
    // for most.
    std::string dice_stat;
    // OpenBL's: a gun's DamageRange "600 1200" (Rules::load gives the game's
    // guns theirs).
    DamageRange range;
    // From an activation's fields ("Dmg" "2 Bashing Close_Combat_Brawl
    // DMG_FIST"), as CVDmg_t::Parse (0x101fb010) reads it: a first word
    // that is not a number is a stat (dice_stat), then the number and the
    // kind; its bits as StrToDMGFlags finds the names anywhere in it
    // (DMG_FIST gives none), and DMG_FALL's.
    static MeleeWeapon from_activation(const formats::VdataFields& activation);
};

// The number of a blow's CVDmg_t: the Dmg's number plus the attacker's value
// of its dice_stat (SetSrc). What a blow does to what is not a character
// (CVDmg_t::GetDmg, 0x101faa70, with no dice rolled).
int blow_dice(const Character* attacker, const MeleeWeapon& weapon);

// The points a blow does to what is not a character (MeleeHit, vampire.dll
// 0x10257d11 to 0x10257eb6): blow_dice, at least the attacker's Potence,
// times the weapon's number (weapon_number). `breakable`: the thing is of a
// class over CBreakableProp or CBreakable (breakable_class), which doubles a
// club's (0x1018f475).
float blow_points(const Character* attacker, const MeleeWeapon& weapon, bool breakable);

// A weapon for hand-to-hand fighting: its first activation's damage goes by
// a close-combat feat (Close_Combat_Brawl: fists, claws; Close_Combat_Melee:
// knives, bats, swords), whatever its item_type (the claws' is "hidden").
bool melee_item(const formats::ItemDef& item);
// A weapon the player readies and fires as a gun: a weapon_firearm, or a
// weapon_thrown that fires projectiles (the throwing star, cut content:
// *OpenBL's*, as vampire.dll has no class for it; docs/scripting/melee.md#throwing-stars).
bool ranged_item(const formats::ItemDef& item);
// What a melee blow from Obfuscate's cover is multiplied by
// (docs/scripting/perception.md#obfuscate): the level's
// Obf_StealthAtk_Bonus_Percent over 100, 1 where it is 0 (OpenBL's).
float stealth_attack_scale(const HealthRules& rules, int obfuscate_level);

// OpenBL's: the chance, 0 to 1, that a blow made to throw whom it strikes
// does, once it lands (docs/scripting/melee.md#a-throw-is-won): its weapon's
// knockback_chance (`weapon_chance`; the original reads it from the item's
// file and never uses it), kThrowChance for a weapon with none, and
// kThrowPerPoint more for each point the attacker's Strength (Potence's with
// it) is over the victim's Stamina, less for each under. A blow that does not
// throw staggers. One thrown is not thrown by a blow again for kThrowAgain
// seconds.
inline constexpr float kThrowChance = 0.1f, kThrowPerPoint = 0.1f, kThrowAgain = 5.0f;
// `braced`: so many points more of Stamina against it (Player::braced).
float throw_chance(float weapon_chance, const Character& attacker, const Character& victim, int braced = 0);

// OpenBL's: staking (docs/scripting/melee.md#staking). A vampire a stake can
// hold (World::can_be_staked) has less than kStakeBelow of its health left;
// the chance, 0 to kStakeMost, that a bolt or a heavy blow of a weapon that
// can stake goes through its heart: kStakeChance, kStakePerPoint more for
// each point of the attacker's `skill` (the weapon's feat) over twice the
// victim's Stamina, less for each under, and kStakeInChest more for a bolt
// that met the chest. It stands frozen for kStakedFor seconds.
inline constexpr float kStakeBelow = 0.25f, kStakeChance = 0.25f, kStakePerPoint = 0.05f, kStakeInChest = 0.25f,
                       kStakeMost = 0.9f, kStakedFor = 10.0f;
float stake_chance(int skill, const Character& victim, bool in_chest);

// The attacker's attack value: the weapon's lethality plus the attacker's
// value of its feat (Brawl + Strength for the fists) less the skill it asks
// for, not below 0 (GetRawAttackValue, 0x10258290). No dice are rolled.
int melee_attack_value(const Character& attacker, const MeleeWeapon& weapon);

// A blow's rolls, made as it is aimed (CalcAndStoreMeleeDiceRolls).
struct MeleeRoll {
    int attack = 0;  // melee_attack_value.
    int defense = 0; // The defender's Defensive_Maneuvers roll (Dodge + Wits), its successes less ones.
    int soak = 0;    // The defender's soak feat roll for the weapon's damage.
    // The points of it nothing takes away: the attacker's Potence
    // (OpenBL's: potence_points).
    int sure = 0;
    // What the weapon's number gains by the stat its Dmg names
    // (weapon_number less the Dmg's own); 0 for most.
    int stat = 0;
    // What decides the blow: the attack less the defence and the soak.
    int margin() const { return attack - defense - soak; }
};
// `guard`: dice more for the defence, a raised guard's (OpenBL's:
// guard_dice; docs/scripting/melee.md#a-guard-worth-raising).
MeleeRoll roll_melee(const Character& attacker, const Character& defender, const MeleeWeapon& weapon,
                     std::mt19937& rng, int guard = 0);

// The number MeleeHit multiplies by what of a blow goes through
// ("BaseDamage + DamageModifier", vampire.dll 0x10257e9f): the Dmg's, and
// for one that names a stat (dice_stat) the attacker's value of it twice,
// once in the number (SetSrc) and once beside it (0x10257d0c).
int weapon_number(const Character* attacker, const MeleeWeapon& weapon);

// The least of a character's blow that goes through a soak ("Potence level
// %d active! Remaining Lethality is auto-bumped", 0x10257da7), and OpenBL's
// through a block: the level of Potence in force
// (docs/scripting/disciplines.md#potence).
int potence_points(const Character& attacker);

// What a raised guard adds to the defence's dice: the Dexterity, as the
// loading tip says and nothing in the original does.
int guard_dice(const Character& defender);

// The moves an NPC has seen of the player's (docs/scripting/melee.md#the-same-move-again):
// one that comes again soon meets a better defence. The original's five
// (the NPC's +0x6028, set empty by 0x1028b160).
class MoveMemory {
public:
    // The points the defence gains against `move` (0x1028b300): how much
    // more often it was seen than the least seen of the five, at most
    // kMost; none for one not among them or last seen kFor seconds or more ago.
    int bonus(std::string_view move, double now) const;
    // It is seen now (0x1028b190): once more, or in the place of the one
    // seen longest ago, as often as the least seen.
    void note(std::string_view move, double now);

    static constexpr int kMost = 10;     // defense_bonus_cap.
    static constexpr double kFor = 3.0; // defense_bonus_max_time.

private:
    struct Seen {
        std::string move;
        int times = 0;
        double at = 0;
    };
    int least() const;
    std::array<Seen, 5> seen_;
};

// How a blow turns out for each side, by its margin and rules.txt's
// Melee_Reactions.
enum class AttackerReaction { Hit, Blocked, BlockedMajor };
enum class DefenderReaction { DodgeAttack, Dodge, Block, BlockStagger, Hit };
AttackerReaction attacker_reaction(const HealthRules& rules, int margin);
DefenderReaction defender_reaction(const HealthRules& rules, int margin);
// A dodge or a block: a defender able to, facing the blow, is not knocked
// back and takes only what goes through (WasMeleeBlocked, avoided_damage).
bool avoids(DefenderReaction reaction);
// A block of either kind, not a dodge: the blow met the defender.
bool blocks(DefenderReaction reaction);

// The damage a blow that lands does (MeleeHit, 0x102579f0): its margin as the
// hits (at least 1), less the defender's Automatic_Soak_Successes and, unless
// aggravated, the soak rolled (at most the hits; the soak counts against both
// the margin and the damage, as in the original); at least the roll's `sure`
// of them, the attacker's Potence; times the weapon's number (the Dmg's, the
// fists' 2, a bush hook's 4) and the defender's damage filter. The hits are
// first scaled by `scale`, before the soak. `special`, when over 0, is the
// percent of what is past the soak that counts (special_damage). (A gun's hit
// is ranged_damage's.)
float melee_damage(const Character& defender, const MeleeRoll& roll, const DiceDamage& damage, float scale = 1.0f,
                   int special = 0);
// What a blow that was blocked still does: its sure points times the
// weapon's number, by the defender's damage filter (OpenBL's); 0 without
// Potence.
float blocked_damage(const Character& defender, const MeleeRoll& roll, const DiceDamage& damage, int special = 0);
// What a blow an NPC dodges or blocks does (MeleeHit's DamageWentThrough,
// 0x10349650): with a margin over 0 (a staggering block's) all a landed one
// does; else nothing, but through a block its sure points.
float avoided_damage(const Character& defender, const MeleeRoll& roll, const DiceDamage& damage, int special = 0);

// What the things a character carries make of the damage a critter of class
// `attacker` does them (GetSpecialDamageModifier, vampire.dll 0x1033d9d0;
// docs/scripting/damage.md#carried-against-a-foe): the highest
// percent among the items whose DmgSpecialInfo names the class; 0, none does.
int special_damage(const Character& carrier, std::string_view attacker);

// A gun's hit on a character, as RangedDamage (vampire.dll 0x10268330) and
// the damage callback (0x1022f640) reckon it (docs/scripting/melee.md#a-shots-damage):
struct RangedHit {
    int lethality = 0;  // The attack value (BaseLethality + feat - SkillRequirement), at least 1.
    DamageKind kind{};  // The gun's, a lethal one bashing on a supernatural victim.
    int soak = 0;       // Automatic_Soak_Successes and, unless aggravated, the soak roll; at most the lethality.
    int defense = 0;    // A kindred victim's Defensive_Maneuvers roll, its successes less ones.
    int through = 0;    // The lethality less both, not below 0.
    float damage = 0;   // through × the Dmg's number × the multiplier × the damage filter.
};
// `multiplier` is the share of the volley's pellets that struck the victim
// (1 for a single bullet), or what replaces it (a zombie's head:
// zombie_headshot_mod). The hit groups' sk_npc_* and sk_player_* scales do
// not enter it: the original's TraceAttacks scale a damage the dice damage
// overrides. `firearm`: the attacker's weapon is a weapon_firearm. `special`:
// melee_damage's, on what is past the soak, before the defence.
RangedHit ranged_damage(const Character& attacker, const Character& victim, const MeleeWeapon& gun, float multiplier,
                        std::mt19937& rng, bool firearm = true, int special = 0);
// *OpenBL's:* what the damage of the player's shot in the head is multiplied
// by (docs/scripting/melee.md#headshots): a boss's (its template's Boss, or
// `marked`: the map's is_bossmonster, Bach's and Andrei's) 1.25, a Kindred's
// or another supernatural's 1.5, anyone else's 2. A zombie's head is the
// original's (kZombieHeadshotMod).
float headshot_scale(const Character& victim, bool marked = false);
// Whether a gun's shots can be headshots: all but the flamethrower's.
bool headshots(const MeleeWeapon& gun);
// A gun's hit on what is not a character (a prop, a breakable): no soak nor
// defence, the lethality times the Dmg's number times the multiplier.
// RangedDamage (0x10268330) does this for whatever a volley struck: it puts
// that number in g_MultiDamage as plain damage (no CVDmg_t, 0x101c28ab), and
// the thing's OnTakeDamage takes it off its health, cut short.
float ranged_damage(const Character& attacker, const MeleeWeapon& gun, float multiplier);
// A shot's lethality: its attack value, at least 1 (RangedDamage,
// 0x10268474). What its TraceAttack pushes by (Entity::Damage::trace_push).
int ranged_lethality(const Character& attacker, const MeleeWeapon& gun);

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

// The decal a bullet leaves on the world (DamageDecal, 0x100b4ea0, then the
// table at 0x101d00c4), by the struck surface's own gamematerial: metal (M)
// decals/hits/metal/shot1 to 5, wood (W) wood/shot, glass (Y) glass/shot,
// flesh (F) flesh/blood (soak1 to 5 when `soaked`), anything else
// concrete/shot; the variant at random.
std::string bullet_decal(char material, bool soaked, std::mt19937& rng);
// A func_breakable's own decal (CBreakable::DamageDecal, Source's): its
// glass (material 0) takes decals/break1 to 3, its unbreakable glass (7)
// decals/bproof1 (which does not ship); empty for the rest, whose surface's
// decal it takes (bullet_decal).
std::string breakable_decal(int material, std::mt19937& rng);
// The blood a hit puts on the walls behind its victim (TraceBleed,
// 0x10268ef0): for damage of `bits` with crush, bullet, slash, blast or
// club, by `amount` (a blow's Dmg dice, a shot's attack value): under 10, 1
// stain, its line jittered by up to 0.1 on each axis; under 25, 2 by 0.2;
// else 4 by 0.3. Each traced up to kBleedReach on along the hit from where
// it struck, brushes only. Nothing for other bits.
struct Bleed {
    int stains = 0;
    float noise = 0;
};
constexpr float kBleedReach = 172.0f;
Bleed trace_bleed(int bits, float amount);
// One of the red stains: decals/stains/blooda to bloodg (BloodColor 247,
// the player's and NPCs').
std::string blood_stain(std::mt19937& rng);
// All of them, in that order.
std::vector<std::string> blood_stains();

} // namespace openbl::sim
