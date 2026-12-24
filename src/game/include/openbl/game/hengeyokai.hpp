#pragma once

// Zygaena's fight (npc_VHengeyokai, ch_fishmarket_1; docs/scripting/zygaena.md),
// as vampire.dll's CNPC_VHengeyokai picks and runs his own schedules once he
// has changed: he goes for the fish lying about (props named "fish"), picks
// one up, throws it at his enemy or only feints, drops it when the enemy
// comes too close, and stands frozen for ten seconds when a coolant tank
// goes off by him. Between them he fights as any NPC does
// (game::NpcCombat), which leaves him alone while busy() says so and lets
// him choose first at the end of each of its schedules (choose()).
// A mod's NPC of the class whose model is the monster's from the start
// (Bloodlines Prelude I's beast on the rig) fights the same way at once.

#include "openbl/game/melee.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/game/thrown_object.hpp"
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

class Hengeyokai {
public:
    // Where a bone of an NPC is as last drawn (the program's), if it is.
    using BonePosition = std::function<std::optional<formats::Vec3>(sim::EntityId, std::string_view)>;

    explicit Hengeyokai(const vfs::GameFileSystem& files) : files_(files) {}

    // A new map; its node graph for his hull (none: the melee's is used).
    void reset(std::string_view map);
    void reset(std::optional<NavGraph> graph = std::nullopt);

    // Moves him on to `time`. Returns the blows his own swings land.
    // `taken`: an NPC something else has now (a script, a power).
    std::vector<NpcBlow> update(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                                float time, float dt, std::mt19937& rng,
                                const std::function<bool(sim::EntityId)>& taken = {},
                                const BonePosition& bone_position = {});
    // His SelectSchedule at the end of a melee schedule
    // (NpcCombat::set_chooser): true if he begins one of his own.
    bool choose(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, sim::EntityId id,
                float time, std::mt19937& rng);
    // In one of his own schedules, or holding a fish.
    bool busy(sim::EntityId id) const;
    // A blow that would knock him back does not: frozen, or half the time
    // (0x10380320). Asked once a blow.
    bool refuses_knockback(sim::EntityId id, std::mt19937& rng) const;
    // Knocked back: what he was doing is over (what he holds he keeps).
    void interrupt(sim::EntityId id);

    // A particle effect on him, along his bones, for `seconds`.
    struct Effect {
        std::string name;
        sim::EntityId on = sim::kNoEntity;
        float seconds = 5.0f;
    };
    std::vector<Effect> take_effects() { return std::exchange(effects_, {}); }
    // The ground shaking under his steps (UTIL_ScreenShake).
    struct Stomp {
        formats::Vec3 at{};
    };
    std::vector<Stomp> take_stomps() { return std::exchange(stomps_, {}); }
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    // His schedules (SCHED_VHENGEYOKAI_*), and the melee's (None).
    enum class Sched {
        None, FindFish, DropFish, MeleeIdle, FaceThrow, FaceThrowForced, FaceThrowFake, Throw, ThrowFake,
        ChaseLkpFish, Attack, AttackWalk, Swing, Stunned,
        Knocked // OpenBL's: a knockback playing out.
    };
    Sched schedule(sim::EntityId id) const;
    // The fish he holds (kNoEntity: none).
    sim::EntityId carrying(sim::EntityId id) const;

    // The throw (0x10382400): flat, at the speed that brings a fish let go
    // at `from` down on `to` raised 48 units; none from below that.
    static formats::Vec3 throw_velocity(const formats::Vec3& from, const formats::Vec3& to, float gravity);
    // The melee he goes back to from a fish (0x10382f60), by how far the
    // enemy is and a roll of 0 to 99: running at them (true) or walking.
    static bool runs_to_attack(float distance, int roll);

    // vampire.dll's figures.
    static constexpr float kThink = 0.1f;
    static constexpr float kFishSearch = 1024.0f;    // FindFish's reach.
    static constexpr int kFishChance = 80;           // Of 100, that he looks for one,
    static constexpr int kFishChanceAgain = 40;      // or having just found one.
    static constexpr int kFakeChance = 5;            // Of 100, once a fish: a feint.
    static constexpr float kFishReach = 80.0f;       // He stops this near it.
    static constexpr float kFishShunned = 20.0f;     // Seconds one he could not get to is left.
    static constexpr float kLetGo = 0.75f;           // Seconds he still passes through one let go.
    static constexpr float kCarryMin = 5.0f, kCarryMax = 8.0f; // Seconds until he must throw it.
    static constexpr float kThrowCone = 20.0f;       // Facing: within this many degrees.
    static constexpr float kThrowTurn = 200.0f;      // Degrees a second (yaw speed 20 x 10).
    static constexpr float kThrowUp = 48.0f;         // Over the enemy's origin.
    static constexpr float kThrowSide = 80.0f;       // The throw line's start, from his eyes.
    static constexpr float kFaceFor = 1.0f;          // FACE_THROW_TARGET fails after this.
    static constexpr float kChaseFor = 3.0f;         // CHASE_ENEMY_LKP_FISH runs this long at most.
    static constexpr float kStunned = 10.0f;
    static constexpr float kMeleeIdle = 0.25f;
    static constexpr float kStompShake = 2.0f, kStompFrequency = 0.2f, kStompSeconds = 0.2f, kStompRadius = 1024.0f;
    // OpenBL's.
    static constexpr float kStuck = 2.0f;            // Seconds a run gets nowhere: it fails.
    static constexpr float kAttackFor = 6.0f;        // His way to a swing given up after this.
    static constexpr float kThrownSpeed = 200.0f;    // What he throws hurts while as fast (ThrownObject).
    static constexpr float kUnreachableLook = 1.0f;  // Seconds between looks for a way to the enemy.

private:
    struct Monster {
        bool active = false; // The monster, fighting.
        bool changed = false; // He was a man and has changed (not the monster from the start).
        Sched sched = Sched::None;
        int step = 0;
        float until = 0, started = 0;
        NpcWalk walk;
        float last_move = 0;
        formats::Vec3 last_at{};
        // The fish.
        sim::EntityId fish = sim::kNoEntity;     // Gone for, or held.
        bool going = false;                      // Flag 0x10.
        bool held = false;                       // Flag 0x20.
        bool just_found = false;                 // +0x667c.
        bool faked = false;                      // One feint a fish.
        float throw_by = 0;                      // The fish timer's end.
        std::map<sim::EntityId, float> shunned;  // Until when.
        sim::EntityId ignoring = sim::kNoEntity; // Passed through, until ignoring_until (world time).
        double ignoring_until = 0;
        formats::Vec3 held_offset{};
        // The one he threw last, until it strikes someone or slows.
        ThrownObject thrown;
        // What he knows of the enemy.
        Foe enemy;
        bool has_enemy = false, sees = false, unreachable = false, throw_line = false;
        formats::Vec3 known{};
        float next_think = 0, next_reach_look = 0;
        std::uint32_t freezes = 0;
        formats::Vec3 pushed_from{};
        float pushed_at = -1;
        float combat_attack = -1e9f;
        float landed_at = -1e9f; // His own swings' last blow (kZygaenaBlowApart).
        MeleeMoves moves;
        MeleeFighter fighter;
        const MeleeAttack* next_swing = nullptr;
    };

    void find(sim::World& world, NpcActions& actions);
    void activate(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m);
    void look(sim::World& world, NpcCombat& combat, const sim::Player& player, sim::EntityId id, Monster& m, float time);
    // SelectSchedule (0x1037fca0), in combat; None: the melee's own.
    Sched select(sim::World& world, sim::EntityId id, Monster& m, float time, std::mt19937& rng);
    bool look_for_fish(sim::World& world, sim::EntityId id, Monster& m, float time, std::mt19937& rng);
    Sched melee(const sim::World& world, sim::EntityId id, const Monster& m, std::mt19937& rng) const;
    void begin(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m, Sched s,
               float time, std::mt19937& rng);
    void finish(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m, float time,
                std::mt19937& rng);
    void fail(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m, float time,
              std::mt19937& rng);
    bool interrupted(const sim::World& world, sim::EntityId id, const Monster& m) const;
    void run(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m, float time,
             float dt, std::mt19937& rng, std::vector<NpcBlow>& blows);
    void event(sim::World& world, sim::EntityId id, Monster& m, std::int32_t number, float time, std::mt19937& rng);
    void hold(sim::World& world, sim::EntityId id, Monster& m, const BonePosition& bone_position);
    void let_go(sim::World& world, sim::EntityId id, Monster& m);
    void throw_fish(sim::World& world, sim::EntityId id, Monster& m);
    // The object he threw, striking whom it meets (OpenBL's).
    void fly(sim::World& world, sim::EntityId id, Monster& m, const sim::Player& player, std::mt19937& rng,
             std::vector<NpcBlow>& blows);
    bool throw_line(const sim::World& world, sim::EntityId id, const Monster& m) const;
    bool facing(const sim::World& world, sim::EntityId id, const Monster& m) const;
    const MeleeAttack* pick_attack(const sim::World& world, sim::EntityId id, const Monster& m,
                                   std::mt19937* rng) const;
    // The nearest any of his attacks is made from.
    static float least_range(const MeleeMoves& moves);
    bool too_close(const sim::World& world, sim::EntityId id, const Monster& m) const;
    void thaw(sim::World& world, sim::EntityId id);
    void say(const sim::World& world, sim::EntityId id, std::string_view what);

    const vfs::GameFileSystem& files_;
    std::optional<NavGraph> graph_;
    std::size_t counted_ = 0; // Entities looked at.
    std::map<sim::EntityId, Monster> monsters_;
    std::vector<Effect> effects_;
    std::vector<Stomp> stomps_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
