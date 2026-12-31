#pragma once

// Stealth kills (docs/scripting/stealth_kills.md): vampire.dll's
// CStealthKillRules (0x101be1f0 FindVictim, 0x101be500 InDeafArc, 0x101be710
// InDeafZone, 0x101bef50 ComputeMinDepth) and CBasePlayer's use of it. An
// NPC has a deaf zone behind it: an arc, DeafZoneArc wide by the player's
// Sneaking feat, that its hearing does not reach into as deep as
// ComputeMinDepth says (StealthKillDistMax less its share by the NPC's
// hearing scalar). The player sneaking up inside the arc, with a melee
// weapon, on an NPC that has not noticed it, kills it in one move
// (grapple type 3, ACT_SNEAKATTACK_SUCCESS: openbl/game/stealth_kill.hpp).

#include "openbl/formats/vdata.hpp"
#include "openbl/sim/entity.hpp"

#include <functional>

namespace openbl::sim {

class Player;
class World;

// DeafZoneArc for the Sneaking feat `sneaking` (1 on; a short table's last
// entry serves the rest; below 1 the first): the whole arc, in degrees.
float deaf_arc_degrees(const formats::StealthKillRules& rules, int sneaking);
// InDeafArc: `attacker` behind `victim` (facing `victim_yaw` degrees) within
// the arc, over the ground: the direction from the victim to the attacker
// dotted with the back of the victim's facing is at least the cosine of
// half the arc (InitTable).
bool in_deaf_arc(const formats::StealthKillRules& rules, int sneaking, const formats::Vec3& attacker,
                 const formats::Vec3& victim, float victim_yaw);
// ComputeMinDepth: how deep the zone is for an NPC whose hearing scalar is
// `hearing`: StealthKillDistMax less the scalar's share of it between
// HearingScalarMin and Max, never below 0 (a keen ear leaves no zone).
float deaf_zone_depth(const formats::StealthKillRules& rules, float hearing);
// InDeafZone: inside the arc and within its depth (what the NPC's hearing
// misses of the player's noises while it sneaks).
bool in_deaf_zone(const formats::StealthKillRules& rules, int sneaking, float hearing, const formats::Vec3& attacker,
                  const formats::Vec3& victim, float victim_yaw);

enum class StealthKillRefusal {
    None,
    NotSneaking, // The player stands (FL_DUCKING is the original's test).
    NoWeapon,    // Nothing but a melee weapon can (CWeaponMelee's m_bCanStealthKill).
    NoVictim,    // Nothing it could kill in reach the way the player looks.
    NotKillable, // Dead, invincible or otherwise not a target (IsValidStealthKillTarget).
    Aware,       // It sees or hears the player now, or is in a conversation (`talking`).
    NotBehind,   // Outside the deaf arc (and not oblivious, Npc::oblivious).
    TooFar,      // Beyond StealthKillDistMax over the ground.
};
struct StealthKillTarget {
    EntityId victim = kNoEntity; // Who, when `refusal` is None.
    StealthKillRefusal refusal = StealthKillRefusal::NoVictim;
};
// CStealthKillRules::FindVictim: the NPC the player faces (`yaw`; how far
// up or down they look does not count) within StealthKillDistMax, if the
// player may kill it now. `melee_weapon`: the player holds one. `talking`:
// whether an NPC is in a conversation; none: no NPC is. One that is alert or
// fights can be killed while it neither sees nor hears the player.
StealthKillTarget find_stealth_victim(World& world, const Player& player, float yaw, bool melee_weapon,
                                      const std::function<bool(EntityId)>& talking = {});

} // namespace openbl::sim
