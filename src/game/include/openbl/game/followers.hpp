#pragma once

// Followers (docs/scripting/followers.md): an NPC with a follower boss
// (sim::Npc::follower_boss) keeps near it while nothing else has it, by the
// troika's follower schedules (SelectFollowerSchedule, 0x102b93c0, the
// first thing an idle NPC looks at, before patrols and interesting places):
// too near, it backs away; beyond its type's walk distance it walks to the
// boss, beyond the run distance it runs; else it waits, facing the boss.
// Where it has no way to them, it goes the way they went (OpenBL's).

#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_owner.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/world.hpp"

#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace openbl::game {

class Followers {
public:
    // A new map: its graph (null: straight lines only).
    void reset(const NavGraph* graph);
    // `owner` tells which system has each NPC: one idle, patrolling or at
    // an interesting place is the follower's while it has a boss; anything
    // else (a fight, a fright, a conversation, a script) has it first, and
    // it follows again once let go.
    void update(sim::World& world, NpcActions& actions, float time, float dt, std::mt19937& rng,
                const std::function<NpcOwner(sim::EntityId)>& owner);
    // Whether it is following now (its owner, NpcOwner::Following).
    bool driving(sim::EntityId id) const;

    enum class Doing {
        None,
        Wait,     // SCHED_TROIKA_FOLLOWER_WAIT: facing the boss, 2 to 3 s.
        Walk,     // ..._FOLLOW_WALK: to within backaway + 10.
        Run,      // ..._FOLLOW_RUN: to within walk_to + 10.
        BackAway, // ..._BACKAWAY (then _BACKAWAY_ASTAR): away from the boss.
        Failed,   // ..._FOLLOW_FAILED and the back-away's: 2 to 3 s, then again.
    };
    Doing doing(sim::EntityId id) const;
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

private:
    struct Follower {
        Doing doing = Doing::None;
        float until = 0;
        NpcWalk walk;
        formats::Vec3 goal{};
        // *OpenBL's:* where its boss has gone, a step every kTrailStep
        // units, for where neither a straight line nor the graph leads to
        // them: it goes the way they went, from the newest step it can
        // walk straight to (follow_trail).
        std::deque<formats::Vec3> trail;
        bool on_trail = false;
        NpcWalk step;
        float look = 0; // When it looks for a way of its own again.
        // Pressing on over rough ground: the nearest it came to the step
        // it heads for, since when it came no nearer, how many it gave up.
        float nearest = 1e9f, held = 0;
        int lost = 0;
    };
    void keep_trail(Follower& f, const sim::Entity& boss, const formats::Vec3& at) const;
    std::optional<bool> follow_trail(sim::World& world, NpcActions& actions, sim::Entity& e, Follower& f,
                                     const formats::Vec3& boss, std::string_view activity, float time, float dt);
    void choose(sim::World& world, sim::Entity& e, Follower& f, const formats::Vec3& boss,
                const sim::FollowerType& type, float time, std::mt19937& rng);

    const NavGraph* graph_ = nullptr;
    std::map<sim::EntityId, Follower> followers_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
