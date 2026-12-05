#pragma once

// Rats (npc_VRat, and npc_VScurrying it derives from; docs/scripting/animals.md),
// as vampire.dll's CNPC_VScurrying runs them: a rat never attacks. It goes
// about its interesting places (game::NpcPlaces has it then), or fidgets
// where it stands; it runs from the player when they come within its
// detection distance and it sees or hears them (not a Nosferatu, for a rat
// that ignores them), and for five seconds from whoever fired a shot whose
// impact it heard. It runs by the rat hull's node graph to a node far from
// the threat, weaving as it goes.
//
// Nothing else moves a rat: game::NpcCombat and game::NpcReactions leave the
// classes alone.

#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <functional>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

class Rats {
public:
    explicit Rats(const vfs::GameFileSystem& files) : files_(files) {}

    // A new map: its node graph for the rat hull.
    void reset(std::string_view map);
    // Or a graph given (tests).
    void reset(std::optional<NavGraph> graph);

    // Moves the rats on to `time`. `taken`: something outranks a rat's own
    // doings (a script, a scene, a hold). `in_player_pvs`: whether the player
    // could see where a rat stands (a fidgeting rat's TASK_WAIT_PVS).
    void update(sim::World& world, NpcActions& actions, const sim::Player& player, float time, float dt,
                std::mt19937& rng, const std::function<bool(sim::EntityId)>& taken,
                const std::function<bool(sim::EntityId)>& in_player_pvs = {});

    enum class Doing { None, Evade, EvadeFailed, Loiter };
    Doing doing(sim::EntityId id) const {
        const auto it = rats_.find(id);
        return it == rats_.end() ? Doing::None : it->second.doing;
    }
    // It has the rat now (running, or idling after a run that failed, or
    // fidgeting): nothing else moves or animates it.
    bool driving(sim::EntityId id) const;
    // Where it runs to now, if it runs.
    std::optional<formats::Vec3> evade_goal(sim::EntityId id) const;
    // The rat graph (null: the map has none).
    const NavGraph* graph() const { return graph_ ? &*graph_ : nullptr; }

    // The point a rat at `at` runs to from a threat at `from`, to be `distance`
    // away (CNPC_VScurrying::FindEvadePoint, 0x103acba0): a node by
    // FindBackAwayNode, then a jittered point round it; else a straight line
    // away, halved until clear. Nothing if none is found.
    std::optional<formats::Vec3> find_evade_point(const sim::World& world, sim::EntityId id, const formats::Vec3& from,
                                                  float distance, std::mt19937& rng) const;

    // "Splinter runs from the player".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    // The figures read from vampire.dll.
    static constexpr float kThink = 0.1f;          // Its AI runs ten times a second.
    static constexpr float kTolerance = 12.0f;     // SCHED_VSCURRYING_EVADE: TASK_SET_TOLERANCE_DISTANCE 12.
    static constexpr float kWeave = 20.0f;         // CAI_RatPlaneSolver: +/-20 degrees ...
    static constexpr float kWeaveCycle = 1.5f;     // ... a cycle every 1.5 s,
    static constexpr float kWeaveReset = 45.0f;    // started again when its heading moves more than 45.
    static constexpr float kStepHeight = 18.0f;    // StepHeight(): evade points are set half of it up.

private:
    struct Rat {
        Doing doing = Doing::None;
        float next_think = 0;
        float until = 0;          // When EVADE_FAILED's waits end.
        float fright_end = 0;     // m_flFrightEnd: Spawn sets it to now.
        formats::Vec3 fright_from{}; // m_vecFrightPos: whose shot it heard (the shooter's place).
        double last_noise = -1;   // The last noise weighed (sim::Awareness::heard_at).
        formats::Vec3 goal{};
        NpcWalk walk;
        float weave_yaw = 0, weave_reset = 0; // CAI_RatPlaneSolver's base yaw and next reset.
        bool seen = false;
    };
    void say(const sim::Entity& e, std::string_view what);

    const vfs::GameFileSystem& files_;
    std::optional<NavGraph> graph_;
    std::map<sim::EntityId, Rat> rats_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
