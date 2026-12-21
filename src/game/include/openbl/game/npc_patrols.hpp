#pragma once

// NPCs walking their patrols (sim::Npc::patrol; docs/scripting/patrols.md),
// as vampire.dll's SCHED_TROIKA_FOLLOW_PATROL_PATH schedules walk them: to
// the point the path is at, by the map's node graph, at the schedule's
// gait; within 20 units of it, on to the next. A point may stop it a while
// at an interesting place (its ip_percent and target_name; the stop is
// game::NpcPlaces'). Only while nothing else has the NPC: one that fights
// or reacts keeps its place in the path and takes it up again after.

#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_owner.hpp"
#include "openbl/game/npc_places.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/world.hpp"

#include <functional>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace openbl::game {

class NpcPatrols {
public:
    // A new map: its graph (null: straight lines only).
    void reset(const NavGraph* graph);
    // Who plays the stops at patrol points (null: no stops).
    void set_places(NpcPlaces* places) { places_ = places; }

    // Every NPC with a patrol, to `time`, `dt` seconds on. One `owner` gives
    // to something else is let be, its way forgotten. A path with no
    // schedule (followed, never set up) is cleared, as the original clears
    // it with a warning. Otherwise the NPC walks to its point: ACT_RUN for a
    // run, ACT_WALK for a walk, ACT_HUNT_WALK for a hunt where its model
    // has it (else ACT_WALK). There, if the point's roll came up (below),
    // it stops at the point's place; then the path moves on; over, the
    // patrol is cleared and the NPC idles where it stands. A point no way
    // leads to is tried again every 2 seconds.
    //
    // The roll (vampire.dll 0x1029f650): ip_percent against a number from
    // 0 to 99, made as the path heads for a point (FollowPatrolPath, the
    // path moving on) and again as the patrol is taken up after something
    // else had the NPC. A stop needs it to come up and target_name to name
    // an interesting place.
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
        NpcWalk walk;
        float retry_at = 0;
        bool driving = false;
        std::uint32_t epoch = 0;
        bool stop = false;        // The roll for the point it heads for came up.
        bool stopping = false;    // Stopping there now (NpcPlaces has it).
        bool taken = false;       // Something else had it: the roll is made anew.
    };
    void roll(const sim::World& world, const sim::Npc& npc, Walker& w);

    const NavGraph* graph_ = nullptr;
    NpcPlaces* places_ = nullptr;
    std::mt19937 rng_{0x9a7e01u};
    std::vector<sim::EntityId> npcs_;
    std::size_t counted_ = 0;
    std::map<sim::EntityId, Walker> walkers_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
