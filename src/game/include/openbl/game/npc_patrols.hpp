#pragma once

// NPCs walking their patrols (sim::Npc::patrol; docs/scripting/patrols.md),
// as vampire.dll's SCHED_TROIKA_FOLLOW_PATROL_PATH schedules walk them: to
// the point the path is at, by the map's node graph, at the schedule's
// gait; within 20 units of it, on to the next, without a stop. Only while
// nothing else has the NPC: one that fights or reacts keeps its place in
// the path and takes it up again after.

#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_owner.hpp"
#include "openbl/sim/world.hpp"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace openbl::game {

class NpcPatrols {
public:
    // A new map: its graph (null: straight lines only).
    void reset(const NavGraph* graph);

    // Every NPC with a patrol, to `time`, `dt` seconds on. One `owner` gives
    // to something else is let be, its way forgotten. A path with no
    // schedule (followed, never set up) is cleared, as the original clears
    // it with a warning. Otherwise the NPC walks to its point: ACT_RUN for a
    // run, ACT_WALK for a walk, ACT_HUNT_WALK for a hunt where its model
    // has it (else ACT_WALK). There, the path moves on; over, the patrol is
    // cleared and the NPC idles where it stands. A point no way leads to is
    // tried again every 2 seconds.
    void update(sim::World& world, NpcActions& actions, float time, float dt,
                const std::function<NpcOwner(sim::EntityId)>& owner);

    // Walking it now.
    bool driving(sim::EntityId id) const;
    // Where it walks to next (the next node of its way, or its point).
    std::optional<formats::Vec3> waypoint(sim::EntityId id) const;
    // What happened, and what the inputs complained of: "patrol_cop -> s2".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    static constexpr float kReach = 20.0f; // TASK_SET_TOLERANCE_DISTANCE 20.

private:
    struct Walker {
        std::vector<formats::Vec3> path;
        float next_plan = 0;
        float retry_at = 0;
        bool driving = false;
        std::uint32_t epoch = 0;
        std::optional<formats::Vec3> next;
    };
    // True once within kReach of `goal`; false while walking; nullopt if no way leads there.
    std::optional<bool> go(sim::World& world, NpcActions& actions, sim::Entity& e, Walker& w, const formats::Vec3& goal,
                           std::string_view activity, float time, float dt);

    const NavGraph* graph_ = nullptr;
    std::vector<sim::EntityId> npcs_;
    std::size_t counted_ = 0;
    std::map<sim::EntityId, Walker> walkers_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
