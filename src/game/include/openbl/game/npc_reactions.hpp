#pragma once

// What NPCs do about the player's acts (docs/scripting/reactions.md): the
// answers to sim::Reactions, as the original's states and schedules have
// them. Fleeing (NPC_STATE_FLEEING, SCHED_TROIKA_FLEE_AND_COWER): a run
// (ACT_PANIC_RUN) by the node graph to the node farthest from the player,
// then cowering there (ACT_COWER_INTO, ACT_COWER, facing the player) until
// the witnessed act is 20 seconds old, then up (ACT_COWER_OUTOF).
// Attacking: the fight (NpcCombat::provoke) and the relationship turned to
// hate; unarmed, it flees instead. Suspicion (NPC_STATE_CRIMINAL_SUSPICION):
// it walks up to the player and faces them a while; another act meanwhile
// is the fight. Investigating: it walks to where the act was, looks about,
// and walks back. Alerted by a noise of the player's (allow_alert_lookaround):
// it turns to where the noise was for a few seconds.

#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/world.hpp"

#include <map>
#include <random>
#include <string>
#include <vector>

namespace openbl::game {

class NpcReactions {
public:
    enum class State { None, Fleeing, Cowering, Suspicion, Investigating, Alert };

    // A new map: nothing under way; `graph` (NpcCombat's) to find the way by.
    void reset(const NavGraph* graph) {
        graph_ = graph;
        npcs_.clear();
        log_.clear();
    }
    // Takes the world's reactions and moves the NPCs' answers on to `time`
    // (the fight clock NpcCombat runs on).
    void update(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, float time,
                float dt, std::mt19937& rng);
    // NPC `id` struck by the player (a blow, a shot) and unable to fight
    // back: it runs (the original's damage conditions put an unarmed NPC
    // to flight; an armed one fights, NpcCombat::provoke).
    void struck(sim::World& world, NpcActions& actions, sim::EntityId id, float time);
    State state(sim::EntityId id) const {
        const auto it = npcs_.find(id);
        return it == npcs_.end() ? State::None : it->second.state;
    }
    // What happened, one line each ("pedestrian_male flees (criminal 3)"),
    // since last taken.
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

private:
    struct Npc {
        State state = State::None;
        formats::Vec3 goal{}, start{};
        std::vector<formats::Vec3> path;
        float next_plan = 0;
        float until = 0;   // When the state ends.
        bool arrived = false;
        bool returning = false;
        float look_yaw = 0; // Investigating: the way it looks now.
        float next_turn = 0;
    };
    // Moves `e` towards `goal` along the graph at its `activity`'s speed;
    // true once within `reach`.
    bool go(sim::World& world, NpcActions& actions, sim::Entity& e, Npc& n, const formats::Vec3& goal,
            std::string_view activity, float reach, float time, float dt);
    void begin(sim::World& world, NpcActions& actions, sim::EntityId id, Npc& n, State state, float time);
    formats::Vec3 flee_goal(sim::World& world, sim::EntityId id, const formats::Vec3& from) const;

    const NavGraph* graph_ = nullptr;
    std::map<sim::EntityId, Npc> npcs_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
