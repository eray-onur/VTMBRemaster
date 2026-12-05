#pragma once

// Zombies (npc_VZombie; docs/scripting/zombies.md), as vampire.dll's
// CNPC_VZombie runs them: each crawls out of the ground as it first thinks;
// then by its AI type it attacks the player, goes about its interesting
// places (the cemetery's gates: game::NpcPlaces has it then), stands, or
// cowers. One with the player for its enemy walks up and claws (its fists'
// attacks, whose hit records strike as any NPC's), and now and then lunges
// to grab the player and feed (the grab itself is the player's:
// sim::Player::begin_zombie_grab, game::FeedAnimation::start_zombie). Every
// hit makes it flinch. Dead, it ragdolls (should_ragdoll), plays its death
// and lies as it ends, or is blown apart.
//
// Nothing else fights for a zombie: game::NpcCombat and game::NpcReactions
// leave the class alone.

#include "openbl/game/melee.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <functional>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace openbl::game {

class Zombies {
public:
    explicit Zombies(const vfs::GameFileSystem& files) : files_(files) {}

    // A new map.
    void reset();

    // Moves the zombies on to `time`. `taken`: something outranks a zombie's
    // own doings now (a scripted sequence, a hold, the grab's embrace).
    // Returns the blows landing on the player this step.
    std::vector<NpcBlow> update(sim::World& world, NpcActions& actions, const NavGraph* graph, sim::Player& player,
                                float time, float dt, std::mt19937& rng,
                                const std::function<bool(sim::EntityId)>& taken);

    // The player struck it (or shot it): the player is its enemy from now on.
    void provoke(sim::EntityId id);
    // It has the zombie now (anything but going about its places, or
    // standing with nothing to do): nothing else moves or animates it.
    bool driving(sim::EntityId id) const;
    // It fights the player: seen or not (the combat music, the HUD).
    bool fighting(sim::EntityId id) const;
    bool fighting_anyone() const;
    // Not yet out of the ground: not drawn (the original's EF_NODRAW from
    // its spawn until the crawl begins).
    bool buried(sim::EntityId id) const;
    // A zombie's own way of dying: not the ragdoll every other NPC falls
    // into (it plays its death, or was blown apart), unless should_ragdoll.
    static bool ragdolls(const sim::Entity& zombie);

    // The zombies whose lunge has ended: each tries to grab the player.
    std::vector<sim::EntityId> take_grabs() { return std::exchange(grabs_, {}); }
    // The zombies that died to ragdoll since the last call.
    std::vector<sim::EntityId> take_ragdolls() { return std::exchange(ragdolls_, {}); }
    // "zombie crawls out", "zombie lunges".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }
    // The fists' dice (item_w_zombie_fists), for the blows; null before any
    // zombie has been met.
    const sim::MeleeWeapon* weapon() const { return weapon_ ? &*weapon_ : nullptr; }

    enum class Doing { None, Crawl, Chase, Attack, Failed, Lunge, Flinch, Cower, Stand };
    Doing doing(sim::EntityId id) const {
        const auto it = zombies_.find(id);
        return it == zombies_.end() ? Doing::None : it->second.doing;
    }

    // The figures read from vampire.dll, and OpenBL's own.
    static constexpr float kThink = 0.1f;        // Its AI runs ten times a second.
    static constexpr float kFailedWait = 2.0f;   // SCHED_VZOMBIE_MELEE_ATTACK_FAILED: TASK_WAIT 2,
    static constexpr float kFailedRandom = 1.0f; // TASK_WAIT_RANDOM 1.
    // Its paths to the player end within 24 units (10 for the lunge), or
    // where the player blocks it: the two hulls meet, 32 apart.
    static constexpr float kReach = 33.0f;
    static constexpr float kLungeReach = 33.0f;
    static constexpr float kCorpseRemove = 0.5f; // The static corpse made, the zombie goes this much later.
    static constexpr float kTurnRate = 360.0f;   // Degrees a second (the walkers').
    static constexpr int kGroanChance = 10;      // One check in this many groans (m_iFloatSoundFrequency 9).

private:
    struct Zombie {
        Doing doing = Doing::None;
        bool crawled = false;  // Out of the ground (m_iNeedsCrawlOutOfGround cleared).
        bool nodraw = true;    // Not drawn (NPCInit's Hide, EF_NODRAW): until its crawl begins, or an Unhide.
        std::uint32_t unhides = 0; // sim::Entity::unhides as last looked at.
        bool enemy = false;    // The player is its enemy.
        bool dead_seen = false;
        float until = 0;       // When what it does ends by itself.
        float grab_ready = 0;  // m_flGrappleReadyTimer.
        float next_groan = 0;  // m_flNextFloatSoundTime.
        // Its death played (SCHED_VZOMBIE_ANIMATED_DEATH): when it ends, a
        // static corpse takes its place; 0.5 s later it is removed.
        std::string death;     // The death's sequence.
        float corpse_at = 0, remove_at = 0;
        float next_think = 0;
        int cower = 1;         // ACT_COWER, 2 or 3: rolled once.
        std::uint32_t hits = 0; // sim::Npc::hits as last looked at.
        NpcWalk walk;
        MeleeMoves moves;
        bool moves_read = false;
        MeleeFighter fighter;
    };
    void die(sim::World& world, NpcActions& actions, sim::EntityId id, Zombie& z, float time);
    void play_death(sim::World& world, NpcActions& actions, sim::EntityId id, Zombie& z, float time);
    void make_corpse(sim::World& world, sim::EntityId id, Zombie& z, float time);
    void choose(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Zombie& z,
                sim::Entity& e, int type, float time);
    void say(const sim::Entity& e, std::string_view what);

    const vfs::GameFileSystem& files_;
    std::size_t counted_ = 0;
    std::map<sim::EntityId, Zombie> zombies_;
    std::optional<sim::MeleeWeapon> weapon_;
    std::vector<sim::EntityId> grabs_, ragdolls_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
