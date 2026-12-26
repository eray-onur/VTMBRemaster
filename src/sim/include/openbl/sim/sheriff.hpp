#pragma once

// The Sheriff's fight in la_ventruetower_3 (npc_VSheriffMan, vampire.dll's
// CNPC_VSheriffMan, and the bat he becomes, npc_VManBat, CNPC_VManBat;
// docs/scripting/sheriff.md): what the simulation keeps of it. sim::Npc holds
// the states and saves them; game::Sheriff and game::ManBat run the fight on
// them.

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/keyvalues.hpp"

#include <string_view>

namespace openbl::formats {
struct KvNode;
}

namespace openbl::sim {

// npc_VSheriffMan; npc_VManBat.
bool sheriff_man_class(std::string_view classname);
bool manbat_class(std::string_view classname);

// CNPC_VSheriffMan's own fields, as his NPCInit (0x103ae6c0) sets them.
// Times are the world's.
struct SheriffState {
    // +0x66e6: StartAttacking came (0x103b1470). Until then his schedules
    // are any NPC's.
    bool attacking = false;
    // +0x66e5: the blow that would have killed him came
    // (OnTakeDamage_Alive, 0x103b0ea0); he takes no more.
    bool dead = false;
    // KillSheriff (0x103b10f0) ran: the map's logic_zap_player triggered.
    bool relayed = false;
    // +0x5d9c: when he was last shown by a teleport, or leapt, or the fight began.
    double last_teleport = 0;
    // His damage (the stat Health) at the last mark (0x103c6a00: his init
    // and each showing).
    float mark = 0;
    // +0x66d4: where he last teleported to; his own place at spawn.
    formats::Vec3 last_place{};

    void save(formats::KvNode& out) const;
    void load(const formats::KvNode& in);
};

// CNPC_VManBat's. Times are the world's.
struct ManBatState {
    // NAV_FLY (SetFlyMode, 0x1038c170, with 1): in the air.
    bool flying = false;
    // +0x6674: which "ManBat <n>", dive point or script node is next.
    int node = 0;
    // ManBatStun came (0x1038fa50): game::ManBat takes it for SCHED_MANBAT_FLY_STUN.
    bool stun = false;
    // ManBatFlyBegin's count (+0x6698): game::ManBat takes it for
    // SCHED_MANBAT_FLY_SCRIPT. 0: none asked.
    int script = 0;
    // +0x66b0: the minions were told to stand back (ScareMinions).
    bool minions_scared = false;
    // +0x6684: when the screech's hold on the player ends; 0 none.
    double screech_until = 0;
    // On the ground stunned until then (the schedule's wait of 10 s); 0 not.
    double stunned_until = 0;

    void save(formats::KvNode& out) const;
    void load(const formats::KvNode& in);
};

} // namespace openbl::sim
