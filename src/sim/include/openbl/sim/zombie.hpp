#pragma once

// Zombies (docs/scripting/zombies.md): the figures vampire.dll reads for
// them. What a zombie does is the game's (game::Zombies); the player held
// by one is sim::Player's (begin_zombie_grab).

#include "openbl/formats/keyvalues.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

namespace openbl::sim {

class World;

// npc_VZombie.
bool zombie_class(std::string_view classname);

// rules.txt's Zombie_Grapple_Info, with the code's own defaults (read at
// 0x101e6e64). The original never reads LungeTimeMin and LungeTimeMax (its
// lunge's timeout takes the distances for seconds); OpenBL uses them.
struct ZombieGrabRules {
    float lunge_min = 98.0f, lunge_max = 160.0f; // How far the player must be for a lunge to begin.
    float lunge_time_min = 3.6f, lunge_time_max = 3.6f; // How long a lunge may last (seconds).
    float reach = 64.0f;                         // GrappleDistanceMax: over the ground, as the lunge ends.
    int percent = 2;                             // The chance of a lunge, each time the zombie's AI runs.
    float damage_first = 1.3f, damage_step = 0.2f; // When the held player is first hurt, and how often after.
    int damage = 1;                                // DamagePerTick.
    float break_time = 9.0f;                       // How long the hold lasts with no key pressed;
    float break_press = 0.3f;                      // what a key newly pressed takes off it.
    float delay_first = 20.0f;                     // DelayInitial (10 as shipped): no lunge this soon after it spawns,
    float delay_between = 20.0f;                   // nor this soon after its last.

    static ZombieGrabRules from_rules_txt(const formats::KvDocument& doc);
};

// The cvars the zombie's damage reads (their defaults; docs/scripting/zombies.md#damage).
inline constexpr float kZombieHeadshotMod = 10.0f; // zombie_headshot_mod: a gun's shot to the head.
inline constexpr float kZombieMeleeMod = 1.0f;     // zombie_melee_mod: a melee weapon's blow.
inline constexpr int kZombieGibAmount = 100;       // zombie_gib_amt: a hit this much over what kills gibs it.

// The zombie AI types (StringToZombieAIType, 0x103e0cd0; the ZombieAIType
// key and SetZombieAIType's names).
enum class ZombieAi : int {
    None = 0,
    AttackPlayer = 1,
    AttackNearestGate = 2,
    AttackNextNearestGate = 3,
    AttackRandom = 4, // One of the three above, chosen as it is set.
    Idle = 5,
    Wander = 6,
    FearPlayer = 7,
    FearFacing = 8
};
// A type by its name ("AttackPlayer"), without case; an unknown name is
// None, as the original warns and takes it ("Invalid Zombie AI Type").
int zombie_ai_from_name(std::string_view name);

// A character blown apart as it dies (CBaseCombatCharacter::CorpseGib,
// 0x10327a90: from a zombie's CreateCorpse, 0x103dfbb0, and from
// Event_Gibbed, 0x1032af40, as Blood Boil's victim bursts): a chunk of
// flesh thrown from its head (25 s), its template's DeathGib model
// (models/gibs/hgibs.mdl) broken at once into the pieces its .phy lists
// (jaw, arms, leg, skull, torso), one time in twenty a severed arm to pick
// up; the character itself removed (unless `remove` is false: Event_Gibbed's
// explosive gibs leave the body to fade, World::die).
void gib_corpse(World& world, std::uint32_t id, bool remove = true);

// Whether an NPC killed by damage of these bits is blown apart in place of
// dying (CBaseCombatCharacter::OnTakeDamage, 0x1032f18e: after Event_Killed,
// Event_Gibbed when the class's ShouldGib, vtable 0x63c, says so, or the
// damage is DMG_ALWAYSGIB without DMG_NEVERGIB; else Event_Dying, which
// makes the corpse). Of the classes only npc_VTzimisceRunner's ShouldGib
// says so (0x103c3040, always); the base's says not (0x1014fa30).
bool gibs_on_death(std::string_view classname, int bits);

} // namespace openbl::sim
