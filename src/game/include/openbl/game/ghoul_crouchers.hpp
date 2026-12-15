#pragma once

// The ghoul crouchers' madness (npc_VGhoulCroucher; docs/scripting/ghoul_crouchers.md),
// as CNPC_VGhoulCroucher's own two schedules run it, neither of which
// anything interrupts. Undisturbed (SCHED_VGHOUL_CROUCHER_UNAWARE), it plays
// its pose's idle by its unaware type (sim::Npc::Croucher::unaware:
// ACT_MADNESS_IDLE, ACT_LAUGH_IDLE, ACT_SOBBING_IDLE, ACT_MADNESS_IDLE), a
// loop, and chooses again each time the loop comes round (the task ends as
// the sequence finishes). Disturbed (sim::Npc::disturb), once the loop has
// come round it gets out of it (SCHED_VGHOUL_CROUCHER_UNAWARE_EXIT: the
// pose's ACT_*_GETOUT) and is out (sim::Npc::croucher_exited); struck, it
// is out already and needs no get-out. Out, it is game::NpcCombat's to
// fight with, as any combatant: until then that and game::NpcReactions
// leave it alone (driving).
//
// Its wakings, its fire and its burns are the simulation's (sim::Npc).

#include "openbl/game/npc_actions.hpp"
#include "openbl/sim/world.hpp"

#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace openbl::game {

class GhoulCrouchers {
public:
    // A new map.
    void reset();

    // Moves the crouchers on to `time`, each thinking every kThink.
    // `taken`: something outranks its own doings now (a script, a hold, a
    // conversation, a feed or a stealth kill): it chooses anew after.
    void update(sim::World& world, NpcActions& actions, float time,
                const std::function<bool(sim::EntityId)>& taken);

    // It has the croucher: in its madness, getting out of it, or not out
    // of it yet. Not once it is dead.
    bool driving(sim::EntityId id) const;
    // A reaction played over it (a knockback; the original's are not part
    // of its schedule): its schedule is over, and once the reaction has
    // played it chooses anew.
    void interrupt(sim::EntityId id);

    enum class Doing { None, Unaware, GetOut };
    Doing doing(sim::EntityId id) const {
        const auto it = crouchers_.find(id);
        return it == crouchers_.end() ? Doing::None : it->second.doing;
    }
    // "ghoul_entrance_c_1 is disturbed", "... gets out of its madness".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    static constexpr float kThink = 0.1f; // Its NPCThink's (RunAI) step.
    // The idle and the get-out of each unaware type (the tables at
    // 0x1063abcc and 0x1063abdc).
    static constexpr const char* kIdle[4] = {"ACT_MADNESS_IDLE", "ACT_LAUGH_IDLE", "ACT_SOBBING_IDLE",
                                             "ACT_MADNESS_IDLE"};
    static constexpr const char* kGetOut[4] = {"ACT_MADNESS_GETOUT", "ACT_LAUGH_GETOUT", "ACT_SOBBING_GETOUT",
                                               "ACT_MADNESS_GETOUT"};

private:
    struct Croucher {
        Doing doing = Doing::None;
        float until = 0; // When the loop comes round, or the get-out ends.
        float loop = 0;  // The idle's length.
        float next_think = 0;
        bool out = false; // sim::Npc::Croucher::exited, as last looked at.
        bool disturbed = false;
        bool dead = false;
        bool failed = false; // Its idle missing from its model (said once).
    };
    void choose(sim::World& world, NpcActions& actions, sim::EntityId id, Croucher& c, float time);
    void say(const sim::Entity& e, std::string_view what);

    std::size_t counted_ = 0;
    std::map<sim::EntityId, Croucher> crouchers_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
