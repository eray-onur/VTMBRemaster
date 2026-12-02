#pragma once

// The victims of the player's powers aimed at others
// (docs/scripting/disciplines.md#powers-aimed-at-others): each hit's
// AI_Schedule played as vampire.dll's schedules run it. Most are a chain
// on an oblivious victim: a way in, a loop while the hit lasts, a way out,
// then SCHED_TROIKA_DISORIENTED (ACT_DISORIENTED once), its death as the
// player's kill, or nothing. The rest: a knockback (the blood shot, the
// beetle), flight (afraid), a turn on the player (berserk), forgetting
// (brainwipe).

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
    // A hit over, by its time or broken: the way out and the end's schedule.
    void end(sim::World& world, NpcActions& actions, const sim::DisciplineHit& hit, float time);
    // To `time`: the chains' phases and ends.
    void update(sim::World& world, NpcActions& actions, float time);
    // Held by a power: oblivious, neither fighting nor reacting.
    bool held(sim::EntityId id) const;
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

private:
    // What follows the chain: nothing, the disoriented end, or death as the
    // player's kill (TASK_DIE_DUE_TO_PLAYER).
    enum class After { None, Disoriented, Die };
    enum class Phase { Into, Loop, GetOut, Disoriented, Dying };
    struct Victim {
        std::string name; // The power's.
        Phase phase = Phase::Loop;
        After after = After::None;
        std::string loop_activity, getout_activity;
        bool oblivious = false;
        bool ended = false; // The hit is over: the way out is playing or due.
        float until = -1;   // The disoriented end's or the death's cap, when playing them.
    };
    void leave(sim::World& world, NpcActions& actions, sim::EntityId id, Victim& v, float time);
    void finish(sim::World& world, NpcActions& actions, sim::EntityId id, Victim& v, float time);
    std::map<sim::EntityId, Victim> victims_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
