#pragma once

// The victims of the player's powers aimed at others
// (docs/scripting/disciplines.md#powers-aimed-at-others): each hit's
// AI_Schedule played as vampire.dll's schedules run it (SCHED_TROIKA_D_TRANCE
// and _D_MESMERIZE: oblivious, standing in ACT_DISPOSITION_MESMERIZED;
// _D_HYSTERIA: ACT_LAUGH_INTO, _IDLE and _GETOUT; _D_PURGE: the vomit's
// three and a supernatural act of 2 where it stands; _D_BLOODSHOT_KNOCKBACK:
// a small knockback; _D_AFRAID: flight; _D_BERSERK: it turns on the player),
// then SCHED_TROIKA_DISORIENTED (ACT_DISORIENTED once) as the hit ends or
// is broken.

#include "openbl/sim/discipline_targets.hpp"
#include "openbl/sim/entity.hpp"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace openbl::sim {
class World;
}

namespace openbl::game {

class NpcActions;
class NpcCombat;
class NpcReactions;

class DisciplineVictims {
public:
    // A hit begun: its schedule starts on the victim at `time`.
    void begin(sim::World& world, NpcActions& actions, NpcCombat& combat, NpcReactions& reactions,
               const sim::DisciplineHit& hit, float time);
    // A hit over, by its time or broken: its end's schedule (disoriented).
    void end(sim::World& world, NpcActions& actions, const sim::DisciplineHit& hit, float time);
    // To `time`: the chains' phases (a laugh's into, loop and way out) and
    // the disoriented ends.
    void update(sim::World& world, NpcActions& actions, float time);
    // Held by a power: oblivious, neither fighting nor reacting.
    bool held(sim::EntityId id) const;
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

private:
    // Dying: the death sequence (a suicide's choking, the vision of death)
    // plays, then it dies as the player's kill (TASK_DIE_DUE_TO_PLAYER).
    enum class Phase { Into, Loop, GetOut, Disoriented, Dying };
    struct Victim {
        std::string schedule;
        Phase phase = Phase::Loop;
        std::string loop_activity, getout_activity;
        bool oblivious = false;
        float until = -1; // The disoriented end's or the death's, when playing it.
    };
    void disorient(sim::World& world, NpcActions& actions, sim::EntityId id, Victim& v, float time);
    std::map<sim::EntityId, Victim> victims_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
