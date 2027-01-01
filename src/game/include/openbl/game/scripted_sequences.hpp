#pragma once

// The NPCs scripted_sequences have (sim::ScriptedSequence;
// docs/scripting/scripted_sequences.md), moved and played as vampire.dll's
// scripted schedules do: to the mark at a walk, a run or the script's own
// gait, planted on it and turned as it faces; the pre-idle until the
// script's time comes; the action, with its root motion; the post-idle,
// once or for as long as nothing else waits for the NPC.

#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/scripted.hpp"
#include "openbl/sim/world.hpp"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace openbl::game {

class ScriptedSequences {
public:
    // A new map: its graph (null: straight lines only).
    void reset(const NavGraph* graph);

    // Every script with an NPC, to `time`, `dt` seconds on. `taken`: an NPC
    // something stronger has now (a fight, a flight, death, a hold); a
    // script that can be interrupted lets it go, as do all of its name.
    // `waits`: an NPC walking up to the player to talk. A script it was on
    // its way to the mark of waits meanwhile, and goes on should the talk be
    // refused; the talk itself takes the NPC from it.
    void update(sim::World& world, NpcActions& actions, float time, float dt,
                const std::function<bool(sim::EntityId)>& taken = {},
                const std::function<bool(sim::EntityId)>& waits = {});

    // A script has it (or an aiscripted_schedule walks it).
    bool possessed(sim::EntityId npc) const { return puppets_.count(npc) != 0 || scheduled_.count(npc) != 0; }
    // The NPCs an aiscripted_schedule made the player the enemy of (its
    // schedule 3): the game's fight takes them.
    std::vector<sim::EntityId> take_provoked() { return std::exchange(provoked_, {}); }
    static constexpr float kScheduleReach = 16.0f; // OpenBL's: how near the goal a walk ends.
    // One that cannot be interrupted has it (spawnflag 32): nothing else
    // moves the NPC, not even a conversation.
    bool shielded(sim::EntityId npc) const {
        const auto it = puppets_.find(npc);
        return it != puppets_.end() && it->second.shielded;
    }
    // Where it walks to next, on its way to the mark.
    std::optional<formats::Vec3> waypoint(sim::EntityId npc) const;
    // What happened: "Romero walks to romero_move0_seq5", "doris_cower: Doris plays ACT_COWER".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    static constexpr float kReach = 2.0f; // TASK_SET_TOLERANCE_DISTANCE 2.

private:
    struct Puppet {
        sim::EntityId script = sim::kNoEntity;
        std::uint32_t epoch = 0;
        sim::ScriptState shown = sim::ScriptState::None; // What it was last set to show.
        bool shielded = false;
        bool planted = false; // On the mark, turning as it faces.
        NpcWalk walk;
        float retry_at = 0;
        int tries = 0;     // At a way to the mark.
        float fall_speed = 0; // Falling to the mark (0: not).
        float ends_at = 0; // The action's, or a post-idle's one pass.
        std::uint32_t number = 0; // NpcActions' for what it was last shown (0: its idle).
        bool seen = false; // By this update.
    };
    void drive(sim::World& world, NpcActions& actions, sim::ScriptedSequence& script, sim::Npc& npc, Puppet& p,
               float time, float dt);
    // The NPC to where the end of `action` has its body: Bip01's place, half
    // a hull down, turned as the action turned it (MoveToBoneOriginAngles,
    // vampire.dll 0x103281b0).
    void move_to_body(sim::World& world, NpcActions& actions, sim::Npc& npc, std::string_view action);
    // A step or more over its mark: falls towards it for `dt`. True while it does.
    static bool falls_to(sim::World& world, sim::Npc& npc, const formats::Vec3& mark, Puppet& p, float dt);
    // Shows `name` (a label or an activity): looping if it loops, else once
    // and held at its end. False if the model has none.
    bool show(sim::World& world, NpcActions& actions, sim::EntityId npc, std::string_view name, float time,
              float* ends_at = nullptr);

    // aiscripted_schedule's orders (sim::World::take_schedule_requests).
    void take_schedules(sim::World& world, NpcActions& actions, float time);
    void walk_schedules(sim::World& world, NpcActions& actions, float time, float dt,
                        const std::function<bool(sim::EntityId)>& taken);
    struct Scheduled {
        std::vector<formats::Vec3> way; // The goal, then (a path schedule) the path on from it.
        std::size_t next = 0;
        std::string gait; // ACT_WALK or ACT_RUN.
        NpcWalk walk;
        sim::EntityId script = sim::kNoEntity;
    };
    std::map<sim::EntityId, Scheduled> scheduled_; // By NPC.
    std::vector<sim::EntityId> provoked_;

    const NavGraph* graph_ = nullptr;
    std::vector<sim::EntityId> scripts_;
    std::size_t counted_ = 0;
    std::map<sim::EntityId, Puppet> puppets_; // By NPC.
    std::vector<std::string> log_;
};

} // namespace openbl::game
