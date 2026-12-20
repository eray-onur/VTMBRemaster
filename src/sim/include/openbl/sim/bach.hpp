#pragma once

// Bach in sp_soc_4 (npc_VBach, vampire.dll's CNPC_VBach; docs/scripting/bach.md):
// what the simulation keeps of his fight. sim::Npc holds his state
// (BachState) and saves it; game::Bach runs the fight on it.

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/keyvalues.hpp"

#include <string_view>

namespace openbl::formats {
struct KvNode;
}

namespace openbl::sim {

// npc_VBach.
bool bach_class(std::string_view classname);

// CNPC_VBach's own fields (its datadesc, 0x1062d274), as his Spawn
// (0x10363850) sets them: all 0 but m_bBachInStartingPosition. Times are the
// world's.
struct BachState {
    // m_bCanFightYet (+0x66a8): set by SignalVulnerable. Until then he takes
    // no damage (OnTakeDamage, 0x10363c70), drops his enemy every think
    // (RunAI, 0x10363b60) and keeps out of combat (OnStateChange, 0x103639b0).
    bool can_fight = false;
    // m_iBachTeleportState (+0x669c): the teleport node he goes to next
    // (info_node_bach_teleport_<state + 1>), 0 to 3.
    int teleport_state = 0;
    // m_bBachInStartingPosition (+0x66a1): on his perch, until his first
    // holy light (TASK_VBACH_HOLY_LIGHT_WIELD clears it).
    bool starting_position = true;
    // m_bMovementSpot (+0x66a7): where he stands, he may take the troika's
    // own cover (TranslateSchedule, 0x10363a30).
    bool movement_spot = false;
    // His MOVE_GROUND capability (bit 1 of +0x5ba4): taken away at his
    // Spawn and at each teleport, given back for a run off one
    // (TASK_VBACH_FIND_RUN_TARGET), kept at a movement spot. Without it he
    // cannot walk.
    bool can_move = false;
    // m_iGrenadeActive (+0x667c): the grenade zone the player is in
    // (GrenadeEnter, GrenadeExit), 0 none.
    int grenade_zone = 0;
    double last_grenade = 0; // m_flLastGrenadeTime (+0x6680).
    // The shield (Shield of Faith): m_bShieldActive (+0x66a5), up until
    // m_flShieldTime (+0x6684), again no sooner than m_flNextShieldTime (+0x6688).
    bool shield_active = false;
    double shield_time = 0, next_shield = 0;
    double next_weapon_switch = 0; // m_flNextWeaponSwitchTime (+0x668c).
    double next_holy_light = 0;    // m_flNextHolyLightTime (+0x6690).
    // His sniping: m_flWarningTime (+0x6694), when the warning sounds;
    // m_bSkipToWarning (+0x66a2) and m_flSkipToWarningTime (+0x6698), his
    // first shot from a new place after this many seconds.
    double warning_time = 0;
    bool skip_to_warning = false;
    float skip_time = 0;
    // The rifle's shot due (+0x66a4, not saved by the original): set as the
    // wait before a shot ends, cleared by the shot.
    bool rifle_armed = false;
    // The camper (docs/scripting/bach.md#campers): m_iWasOccluded (+0x6674),
    // m_flOccludeEnterTime (+0x6670), m_iReusedOccludeCount (+0x6678),
    // m_vecLastOccludeOrigin (+0x6664), m_bCamperFlag (+0x66a0),
    // m_bFireOccluded (+0x66a3).
    bool was_occluded = false;
    double occlude_enter = 0;
    int reused_occlude = 0;
    formats::Vec3 last_occlude{};
    bool camper = false;
    bool fire_occluded = false;
    // A blow came through since game::Bach last looked (COND_LIGHT_DAMAGE,
    // COND_HEAVY_DAMAGE: his GatherAttackConditions, 0x10363db0, acts on
    // them). Not saved.
    bool hurt = false;

    // His inputs (0x103661d0, 0x10366120, 0x10366190): SignalVulnerable,
    // GrenadeEnter, GrenadeExit. False for any other.
    bool input(std::string_view name, std::string_view parameter);
    // OnTakeDamage (0x10363c70): the points the blow does, `bits` its
    // damage; none (refused) before he can fight. A bullet or buckshot
    // (0x4000002) does nothing while the shield is up and readies the
    // shield when it is down; any other damage readies the holy light.
    float take_damage(float points, int bits);

    void save(formats::KvNode& out) const;
    void load(const formats::KvNode& in);
};

} // namespace openbl::sim
