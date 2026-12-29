#pragma once

// The dogs (npc_VDog; docs/scripting/animals.md#the-dog), as vampire.dll's
// CNPC_VDog has them. No map of the game has one; the Unofficial Patch's do.
// A dog snarls at the player who comes within its warn_range, and goes for
// them once they are within its conflict_range while it snarls; hurt, it goes
// for whoever hurt it. A befriended one sits before the player. A fight is
// game::NpcCombat's; the bite is the class's own.
//
// *OpenBL's:* it can bite. The original's is given no weapon (the line that
// would is commented out in its equipment set), and its bite asks for one.

#include "openbl/game/melee.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

class Dogs {
public:
    explicit Dogs(const vfs::GameFileSystem& files) : files_(files) {}

    void reset(); // A new map.

    // Moves the dogs on to `time`; returns the bites that land.
    struct Senses {
        std::function<bool(sim::EntityId)> taken; // Something outranks a dog's own doings (a script, a hold).
        std::function<bool(sim::EntityId)> free;  // Nothing has it, no interesting place either: it may fidget.
        std::function<void(sim::EntityId)> frighten; // It flees (NpcReactions::frighten).
    };
    std::vector<NpcBlow> update(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                                float time, float dt, std::mt19937& rng, const Senses& senses);

    // SCHED_VDOG_SNARL and SCHED_VDOG_MADEFRIEND from a script
    // (ChangeSchedule); false: not one of them, or not a dog.
    bool schedule(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, std::string_view name,
                  float time, std::mt19937& rng);

    enum class Doing { None, Snarl, Sit, Fidget };
    Doing doing(sim::EntityId id) const {
        const auto it = dogs_.find(id);
        return it == dogs_.end() ? Doing::None : it->second.doing;
    }
    // Snarling or sitting: nothing else has it. (A fidget gives way.)
    bool driving(sim::EntityId id) const { return doing(id) == Doing::Snarl || doing(id) == Doing::Sit; }

    // What it makes of the player (+0x665c): nothing yet, warned, or made
    // friends with.
    enum class Regard { Unknown = 0, Warned = 1, Friend = 2 };
    Regard regard(sim::EntityId id) const {
        const auto it = dogs_.find(id);
        return it == dogs_.end() ? Regard::Unknown : it->second.regard;
    }

    // A trigger_hurt that goes about with it (the Unofficial Patch's Butch)
    // does the biting: its own does no harm.
    static bool map_bites(const sim::World& world, sim::EntityId id);

    // One the map bites for, with every such trigger off, hidden or gone: it
    // can hurt nobody. Then, as the original's always, it makes no attack: it
    // runs up to its enemy and stands by them (NpcCombat::set_harmless).
    // Clan Quest Mod's two by Jesse are so until he is angered.
    bool harmless(const sim::World& world, sim::EntityId id) const;

    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    // vampire.dll's figures.
    static constexpr float kThink = 0.1f;
    static constexpr float kSnarlFor = 2.0f, kSnarlMore = 5.0f; // SCHED_VDOG_SNARL's waits: 2 s and up to 5.
    static constexpr float kSitFor = 3.0f, kSitMore = 2.0f;     // SCHED_VDOG_MADEFRIEND's.
    static constexpr int kFidgetIn = 256;                       // A think in so many, standing idle.
    static constexpr std::int32_t kBiteEvent = 3001;
    // OpenBL's.
    static constexpr float kBiteReach = 72.0f; // From its middle to the bitten's, over the ground.
    static constexpr float kCornered = 64.0f;  // An enemy so near ends the snarl a fight may begin with.
    static constexpr float kTurnRate = 360.0f; // Degrees a second.

private:
    struct Dog {
        Doing doing = Doing::None;
        Regard regard = Regard::Unknown;
        bool snarls = false;    // ACT_SNARL plays (what the conditions ask for).
        bool fought = false;    // It was fighting at the last think.
        bool bites = true;      // Not map_bites.
        float until = 0;        // When its wait ends.
        float next_think = 0;
        std::uint32_t hits = 0; // The blows it had taken at the last think.
        MeleeMoves moves;
    };
    void begin(sim::World& world, NpcActions& actions, sim::EntityId id, Dog& d, Doing doing, float time,
               std::mt19937& rng);
    void end(sim::World& world, NpcActions& actions, sim::EntityId id, Dog& d);
    void say(const sim::World& world, sim::EntityId id, std::string_view what);

    const vfs::GameFileSystem& files_;
    std::size_t counted_ = 0; // Entities looked at.
    std::map<sim::EntityId, Dog> dogs_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
