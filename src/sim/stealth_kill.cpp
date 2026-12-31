// Stealth kills (docs/scripting/stealth_kills.md): vampire.dll's
// CStealthKillRules (0x101be020 InitTable, 0x101be1f0 FindVictim, 0x101be500
// InDeafArc, 0x101be710 InDeafZone, 0x101bef50 ComputeMinDepth), CBasePlayer
// 0x10167320 (sneaking with a weapon that can), CAI_BaseNPCTroika
// 0x102c2300 (IsValidStealthKillTarget) and CBaseCombatCharacter
// 0x103285a0 (CanStartGrappleAttack).

#include "openbl/sim/stealth_kill.hpp"

#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::sim {
namespace {

constexpr float kRadians = 3.14159265f / 180.0f;

// Over the ground, from `from` to `to`, unit length; zero at one spot.
std::array<float, 2> flat_direction(const formats::Vec3& from, const formats::Vec3& to) {
    const float dx = to[0] - from[0], dy = to[1] - from[1];
    const float len = std::sqrt(dx * dx + dy * dy);
    return len > 0 ? std::array<float, 2>{dx / len, dy / len} : std::array<float, 2>{0, 0};
}

// GetDeafZoneArcDot: the cosine of half the arc, as InitTable keeps it.
float deaf_arc_dot(const formats::StealthKillRules& rules, int sneaking) {
    return std::cos(deaf_arc_degrees(rules, sneaking) * 0.5f * kRadians);
}

} // namespace

float deaf_arc_degrees(const formats::StealthKillRules& rules, int sneaking) {
    if (rules.deaf_arc.empty()) {
        return 0;
    }
    const auto last = static_cast<int>(rules.deaf_arc.size()) - 1;
    return rules.deaf_arc[static_cast<std::size_t>(std::clamp(sneaking - 1, 0, last))];
}

bool in_deaf_arc(const formats::StealthKillRules& rules, int sneaking, const formats::Vec3& attacker,
                 const formats::Vec3& victim, float victim_yaw) {
    // The victim's facing turned about: the dot of the way to the attacker
    // with the victim's back, both over the ground (0x101d1120).
    const float yaw = victim_yaw * kRadians;
    const std::array<float, 2> back{-std::cos(yaw), -std::sin(yaw)};
    const std::array<float, 2> to = flat_direction(victim, attacker);
    return back[0] * to[0] + back[1] * to[1] >= deaf_arc_dot(rules, sneaking);
}

float deaf_zone_depth(const formats::StealthKillRules& rules, float hearing) {
    const float span = rules.hearing_max - rules.hearing_min;
    const float share = span > 0 ? std::clamp((hearing - rules.hearing_min) / span, 0.0f, 1.0f) : 1.0f;
    return std::max(0.0f, rules.dist_max - share * rules.dist_max);
}

bool in_deaf_zone(const formats::StealthKillRules& rules, int sneaking, float hearing, const formats::Vec3& attacker,
                  const formats::Vec3& victim, float victim_yaw) {
    const float dx = attacker[0] - victim[0], dy = attacker[1] - victim[1];
    return in_deaf_arc(rules, sneaking, attacker, victim, victim_yaw) &&
           dx * dx + dy * dy <= deaf_zone_depth(rules, hearing) * deaf_zone_depth(rules, hearing);
}

StealthKillTarget find_stealth_victim(World& world, const Player& player, float yaw, bool melee_weapon,
                                      const std::function<bool(EntityId)>& talking) {
    StealthKillTarget out;
    const Rules* rules = world.rules();
    const Character* me = player.character();
    if (!rules || !me || player.dead()) {
        return out;
    }
    // 0x10167320: crouched (FL_DUCKING), a weapon that can (every melee one).
    if (!player.crouched()) {
        out.refusal = StealthKillRefusal::NotSneaking;
        return out;
    }
    if (!melee_weapon) {
        out.refusal = StealthKillRefusal::NoWeapon;
        return out;
    }
    // FindVictim: a line from the eye, StealthKillDistMax long, level
    // whatever the view's pitch (BodyDirection2D, 0x101be2d5), to an NPC's
    // box (the mask 0x201400b, MASK_PLAYERSOLID, has no hitboxes).
    const formats::StealthKillRules& sk = rules->stealth_kill;
    if (sk.dist_max <= 0) {
        return out;
    }
    const float y = yaw * kRadians;
    const formats::Vec3 eye = player.eye();
    const formats::Vec3 end{eye[0] + std::cos(y) * sk.dist_max, eye[1] + std::sin(y) * sk.dist_max, eye[2]};
    const Trace t = world.trace(eye, end, {0, 0, 0}, {0, 0, 0}, contents::PlayerSolid, player.id());
    if (t.fraction >= 1.0f || t.entity < 0) {
        return out;
    }
    const auto id = static_cast<EntityId>(t.entity);
    const Entity* e = world.entity(id);
    const Character* them = e && npc_character_class(e->classname()) ? world.character(id) : nullptr;
    if (!them) {
        return out;
    }
    out.victim = id;
    // IsValidStealthKillTarget (CAI_BaseNPCTroika's): alive, not in a
    // conversation, not invincible, and neither seeing nor hearing the
    // player as of its last think (COND_SEE_PLAYER, COND_HEAR_PLAYER, which
    // each think gathers anew). Alert, fighting or in a script it can be
    // killed all the same: only without debug_allow_non_idle_auto_sk, which
    // is 1, must it be idle (0x102c2332). An undisturbed ghoul
    // croucher's (0x1037bbc0) asks none of it: always.
    // Nor is the Gargoyle ever a grapple's partner, a stealth kill's or a
    // feed's; nor, *OpenBL's*, a dog, whose model has none of its part.
    if (dead(*them) || e->hidden() || gargoyle_class(e->classname()) || dog(*e)) {
        out.refusal = StealthKillRefusal::NotKillable;
        return out;
    }
    const auto* npc = dynamic_cast<const Npc*>(e);
    if (!(npc && npc->unaware())) {
        if (e->number("invincible") != 0) {
            out.refusal = StealthKillRefusal::NotKillable;
            return out;
        }
        const Perception& perception = world.perception();
        const Awareness* a = perception.awareness(id);
        const bool noticed =
            a && (a->sees || (a->heard_player_at >= 0 && world.time() - a->heard_player_at < Perception::kThink));
        if (noticed || (talking && talking(id))) {
            out.refusal = StealthKillRefusal::Aware;
            return out;
        }
    }
    // Behind it, inside the deaf arc, unless it is oblivious (0x101be3fa:
    // held by a power, or by a script that cannot be interrupted); and
    // CanStartGrappleAttack's reach over the ground (StealthKillDistMax
    // again).
    const int sneaking = me->trait("Sneaking").value_or(0);
    const formats::Vec3 at = e->position();
    if (!(npc && npc->oblivious()) && !in_deaf_arc(sk, sneaking, player.feet(), at, e->yaw())) {
        out.refusal = StealthKillRefusal::NotBehind;
        return out;
    }
    const float dx = player.feet()[0] - at[0], dy = player.feet()[1] - at[1];
    if (dx * dx + dy * dy > sk.dist_max * sk.dist_max) {
        out.refusal = StealthKillRefusal::TooFar;
        return out;
    }
    out.refusal = StealthKillRefusal::None;
    return out;
}

} // namespace openbl::sim
