#pragma once

// Comforting (docs/scripting/squads.md#comfort): the victims of the hits
// with AddToComfort (sim::DisciplineHit::comfort) are on the comfort list
// while their hit lasts. An idle NPC, every 0.2 to 0.4 s (the troika's
// idle choice, vampire.dll 0x102b1a20), takes the nearest of them within
// 1024 units that is in no squad or in its own and that fewer than 3 have
// come to (the count at +0xe94, which only the list's removal resets), and
// plays SCHED_TROIKA_COMFORT: it runs to within 60 units, faces it, and
// plays one of the two comfort sets (ACT_COMFORT_INTO or ACT_COMFORT2_INTO
// at random, TASK_PLAY_COMFORT_INTO 0x102a51b3), then the set's idle and
// way out, then waits 4 s. A new or seen enemy, damage, fear, giving way
// or danger breaks it off (the schedule's interrupts).

#include "openbl/game/nav.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/entity.hpp"

#include <functional>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace openbl::sim {
class World;
}

namespace openbl::game {

class NpcActions;

class NpcComfort {
public:
    struct Senses {
        // In the Idle state with nothing else having it (idle, at a place,
        // patrolling, following): it may go to comfort someone.
        std::function<bool(sim::EntityId)> idle;
        // One of the schedule's interrupts is up (COND_NEW_ENEMY,
        // COND_SEE_ENEMY, COND_SQUAD_SEE_ENEMY, COND_SEE_FEAR,
        // COND_LIGHT_DAMAGE, COND_HEAVY_DAMAGE, COND_GIVE_WAY,
        // COND_HEAR_DANGER): fighting, fleeing, struck, held...
        std::function<bool(sim::EntityId)> interrupted;
    };
    void reset(const NavGraph* graph) {
        graph_ = graph;
        npcs_.clear();
        counts_.clear();
        next_choice_.clear();
        log_.clear();
    }
    // To `time`: the comfort list is `listed` (the victims of comfort hits
    // under way); NPCs may start comforting and the comforters go on.
    void update(sim::World& world, NpcActions& actions, const std::vector<sim::EntityId>& listed, const Senses& senses,
                float time, float dt, std::mt19937& rng);
    // Damage breaks it off (COND_LIGHT_DAMAGE, COND_HEAVY_DAMAGE).
    void interrupt(sim::EntityId id) { npcs_.erase(id); }
    // In its SCHED_TROIKA_COMFORT (Comfort lines, no dialogue).
    bool comforting(sim::EntityId id) const { return npcs_.count(id) != 0; }
    // Whom it comforts (kNoEntity: no one).
    sim::EntityId target(sim::EntityId id) const {
        const auto it = npcs_.find(id);
        return it == npcs_.end() ? sim::kNoEntity : it->second.target;
    }
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    static constexpr float kReach = 1024.0f;    // How far it looks for someone to comfort.
    static constexpr float kTolerance = 60.0f;  // TASK_SET_TOLERANCE_DISTANCE.
    static constexpr int kMostComforters = 3;   // +0xe94's limit.
    static constexpr float kWaitAfter = 4.0f;   // TASK_WAIT 4.

private:
    enum class Phase { Run, Face, Into, Loop, Out, Wait };
    struct Npc {
        sim::EntityId target = sim::kNoEntity;
        Phase phase = Phase::Run;
        int set = 0; // 0: ACT_COMFORT_*, 1: ACT_COMFORT2_*.
        float until = 0;
        NpcWalk walk;
    };
    bool step(sim::World& world, NpcActions& actions, sim::EntityId id, Npc& n, bool listed, float time, float dt);

    const NavGraph* graph_ = nullptr;
    std::map<sim::EntityId, Npc> npcs_;
    std::map<sim::EntityId, int> counts_;      // Comforters each listed one has had (+0xe94).
    std::map<sim::EntityId, float> next_choice_; // When each idle NPC next looks.
    std::vector<std::string> log_;
};

} // namespace openbl::game
