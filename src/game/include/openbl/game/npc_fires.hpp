#pragma once

// NPCs on fire (docs/scripting/damage.md#catching-fire): a burn that sets
// one alight (sim::World::take_ignitions) forces its SCHED_TROIKA_ONFIRE
// (vampire.dll 0x10331042, through 0x102ae750): it stops where it stands,
// cries Fear_Start and plays ACT_BURNING_INTO (TASK_ON_FIRE_INTO,
// 0x102a6f70), one pass of ACT_BURNING_LOOP (TASK_ON_FIRE_LOOP, 0x102a6f93,
// done as the sequence ends, 0x102abffe), whose end deals the burns held
// back and puts its fire out (sim::World::end_burning), then
// ACT_BURNING_OUTOF (TASK_ON_FIRE_OUTOF). The schedule has no interrupts.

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

class NpcFires {
public:
    void reset() {
        npcs_.clear();
        log_.clear();
    }
    // NPC `id` set on fire at `time`: its schedule begun (afresh, if it was
    // burning already: the original forces it again). `taken`: something
    // that outranks it holds the NPC (a script that cannot be interrupted,
    // a feed): the original's schedule is refused then (0x102ae780) and
    // the burns it held back are never dealt; *OpenBL's:* they are dealt at
    // once. A model without ACT_BURNING_INTO is dealt them at once too.
    void ignite(sim::World& world, NpcActions& actions, sim::EntityId id, float time, bool taken);
    // To `time`: each burning NPC's next step.
    void update(sim::World& world, NpcActions& actions, float time);
    // In its SCHED_TROIKA_ONFIRE: it neither fights, moves nor reacts.
    bool burning(sim::EntityId id) const { return npcs_.count(id) != 0; }
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

private:
    enum class Phase { Into, Loop, Out };
    struct Npc {
        Phase phase = Phase::Into;
        float until = 0; // When its sequence's pass ends.
    };
    std::map<sim::EntityId, Npc> npcs_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
