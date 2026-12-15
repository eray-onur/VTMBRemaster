#pragma once

// Ming Xiao's fight (ch_temple_4; docs/scripting/ming_xiao.md): what
// CNPC_VMingXiao does beyond what the simulation keeps of her (sim::Npc: her
// change, her tentacles' state, her damage). Built so far: the effects of
// her change, what her damage leads to (the tentacles' effects, the severed
// tentacles made, the hits she reels from), and, once she is the monster,
// her own choice of what to do (SelectIdealState 0x103945a0,
// GatherConditions 0x10394e40, SelectSchedule 0x103941e0) and its
// schedules: her tentacles' blows, the charge, holding her distance round
// the player, chasing where she last saw them.
//
// Nothing else fights for her: game::NpcCombat and game::NpcReactions leave
// the class alone.

#include "openbl/game/melee.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/ming_xiao.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

// Where Sever (0x10397410) puts a severed tentacle, its bone at `bone`:
// there if MING_XIAO_TENTACLE_HULL is clear there (IsAreaClear, 0x102a0fb0:
// the hull swept nowhere through the brushes and props, MASK_NPCSOLID_BRUSHONLY,
// Ming herself let through), else the first clear of eight points round it
// at the bone's height, 20 units out, then 40 and so on: (+r, +r), (+r, 0),
// (+r, -r), (0, -r), (-r, -r), (-r, 0), (-r, +r), (0, +r). The original
// looks for ever (with a warning past 32 tries); *OpenBL's:* past 1,024
// tries, the bone.
formats::Vec3 ming_xiao_severed_spot(const sim::World& world, sim::EntityId ming, const formats::Vec3& bone);

// Her playback rate for an activity (her SetActivity hook, 0x103947b0):
// ACT_WALK and ACT_RUN at MingXiaoSpeedXMovement, ACT_MELEE_ATTACK at
// MingXiaoSpeedXAttack, any other at MingXiaoSpeedXGeneral, each by the
// tentacles she has and at least 0.1. (A proxy's: not built yet.)
float ming_xiao_rate(const sim::MingXiaoRules& rules, const sim::MingXiaoState& state,
                     std::string_view activity);
// The activity of tentacle `i`'s blows (CanTentacleAttack, 0x10398030):
// ACT_MELEE_ATTACK_FRONT_RIGHT, _FRONT_LEFT, _MIDDLE_RIGHT, _MIDDLE_LEFT;
// empty for the back two, which throw.
std::string_view ming_xiao_attack_activity(int tentacle);
// Whether the player `distance` from her (origin to origin) is where
// tentacle `i` strikes from (CanTentacleAttack): the front two from 100 to
// under 300, the middle two from 100 to under 200; the back two at 150 or
// more (and then only holding something to throw).
bool ming_xiao_tentacle_range(int tentacle, float distance);

class MingXiao {
public:
    explicit MingXiao(const vfs::GameFileSystem& files) : files_(files) {}

    // A new map: its node graph for her hull (15), the links she walks.
    void reset(std::string_view map);
    void reset(std::optional<NavGraph> graph = std::nullopt);

    // Where a character's bone is now, as it is drawn (Source's
    // GetBonePosition); nullopt if it is not posed or has no such bone.
    using BonePosition = std::function<std::optional<formats::Vec3>(sim::EntityId, std::string_view)>;

    // What her change and her damage set off, up to the world's time: the
    // effects, the severed tentacles made, the hits she is to reel from.
    // `bone_position` places what her severed tentacles leave (without it,
    // or for a bone not posed, her middle).
    void update(sim::World& world, const BonePosition& bone_position = {});
    // That, and her fight moved on to `time`, `dt` on from the last (once she
    // is the monster). `taken`: something outranks her own doings (a
    // script). Returns the blows landing on the player.
    std::vector<NpcBlow> update(sim::World& world, NpcActions& actions, sim::Player& player, float time,
                                float dt, std::mt19937& rng, const std::function<bool(sim::EntityId)>& taken,
                                const BonePosition& bone_position = {});

    // The player struck her: the player is her enemy from now on.
    void provoke(sim::EntityId id);
    // It has her: nothing else moves, turns or animates her.
    bool driving(sim::EntityId id) const;
    // She fights the player (the combat music).
    bool fighting(sim::EntityId id) const;
    bool fighting_anyone() const;
    // The dice of her blows: her melee weapon's (item_w_mingxiao_melee)
    // while a tentacle's blow is under way, else the weapon she holds the
    // rest of the time, her spit's (item_w_mingxiao_spit), whose dice the
    // charge's blows take (docs/ORIGINAL_ISSUES.md).
    const sim::MeleeWeapon* weapon(sim::EntityId id) const;
    const std::string& item(sim::EntityId id) const;
    // Whether she may dodge or block a blow from `from` (WasMeleeBlocked,
    // docs/scripting/melee.md): alive, holding a melee weapon (hers only
    // while a tentacle's blow is under way: IsHoldingMeleeWeapon), her
    // vt+0x510 saying yes (the troika's, 0x1014f7f0, always does), and the
    // blow from in front of her. Her model has nothing to play for it.
    bool blocks(sim::World& world, sim::EntityId id, const formats::Vec3& from) const;
    const NavGraph* graph() const { return graph_ ? &*graph_ : nullptr; }

    // A particle effect to play: on her, over her body's bones (`tree`,
    // attach type 1), at one of them (`bone`, attach type 2) or at her
    // place (0), or at a spot in the world (`at`, the troika's 0x102c41d0:
    // a temp entity where it is put), for `seconds`.
    struct Effect {
        std::string name;
        sim::EntityId on = sim::kNoEntity;
        bool tree = false;
        float seconds = 3.0f;
        std::string bone;
        std::optional<formats::Vec3> at;
    };
    std::vector<Effect> take_effects() { return std::exchange(effects_, {}); }
    // "MingXiao2 changes into the monster", "...'s tentacle 2 is severed".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    // Her NPC states (SelectIdealState: combat with an enemy, else idle).
    enum class State { Idle, Combat };
    // Her schedules (SCHED_VMING_XIAO_*; IdleStand the base's
    // SCHED_IDLE_STAND). Not built yet: the back tentacles' throws, the
    // spit, the proxies' closing in, the pickup, her death.
    enum class Sched {
        None,
        IdleStand,
        TentacleAttack, // TENTACLE_ATTACK_FRONT_RIGHT .. _MID_LEFT: the tentacle in `tentacle(id)`.
        Charge,
        ChaseLkp,
        ChaseLkpFailed,
        HoldDistance,
        HoldDistanceFailed,
        HitInHead,
        HitInTentacle,
    };
    State state(sim::EntityId id) const;
    Sched schedule(sim::EntityId id) const;
    // The tentacle whose blow is chosen or under way; -1 none.
    int tentacle(sim::EntityId id) const;

    // vampire.dll's figures.
    static constexpr float kThink = 0.1f;
    static constexpr float kChargeReach = 120.0f; // The enemy nearer than this for the charge.
    static constexpr float kChaseTolerance = 24.0f;
    static constexpr float kCircleWait = 1.0f, kCircleWaitRandom = 2.0f; // HOLD_DISTANCE's wait.
    static constexpr float kCircleRandom = 50.0f;                        // Added to her ideal range.
    // TASK_GET_PATH_TO_ENEMY_LKP_LOS (0x102844d1): her weapon's ranges (her
    // spit's, the vampire weapons' constructor 0x10238070: 150 to 1024, 65
    // to 300; the least and the most of them), within m_flDistTooFar (1024).
    static constexpr float kLosMin = 65.0f, kLosMax = 1024.0f;
    static constexpr float kLosBlock = 1.0f;     // A node found is not found again this long.
    static constexpr float kDirectedAhead = 2.0f; // TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP 2.0.
    static constexpr int kMovementLevel = 75;     // movement.wav: attenuation 0.8.
    // OpenBL's (as game::Tzimisce's).
    static constexpr float kFreeKnowledge = 2.5f; // The player's true place this long after sight,
    static constexpr float kDiscard = 60.0f;      // and given up after this long unseen.
    static constexpr float kStuck = 3.0f;         // A walk that gets nowhere this long fails.
    static constexpr float kVeer = 270.0f;        // Degrees a second her circling turns to a new way.

private:
    struct Fight {
        State state = State::Idle;
        Sched sched = Sched::None;
        int step = 0;
        float until = 0;
        int tentacle = -1;     // TentacleAttack's.
        bool melee_up = false; // Her melee weapon active (a tentacle's blow under way).
        bool enemy = false;    // The player is her enemy.
        bool provoked = false;
        bool sees = false;      // COND_SEE_ENEMY.
        bool occluded = false;  // COND_ENEMY_OCCLUDED: no clear line from her eyes to theirs.
        bool new_enemy = false; // This think.
        bool lost = false;
        float lost_at = -1;
        formats::Vec3 known{};          // Where she thinks the player is (their last known place).
        formats::Vec3 known_velocity{}; // Their velocity when last seen.
        std::uint32_t hits = 0;
        float next_think = 0;
        // Her conditions (COND_VMING_XIAO_*): each tentacle's blow can be
        // made; none could be even loosely (MELEE_HELPLESS, set and never
        // cleared: docs/ORIGINAL_ISSUES.md).
        std::array<bool, sim::kMingTentacles> can_attack{};
        bool helpless = false;
        // A hit her damage forced (SetSchedule), waiting for her update:
        // HitInHead or HitInTentacle.
        Sched forced = Sched::None;
        MeleeMoves moves;
        bool moves_read = false;
        MeleeFighter fighter;
        NpcWalk walk;
        std::optional<formats::Vec3> goal;
        float moved_at = 0; // When her walk last got on.
        formats::Vec3 moved_from{};
        // HOLD_DISTANCE: the distance she keeps, her way against her facing
        // (the move_yaw she walks), and the way she goes now (turned to it).
        float wanted = 0, angle = 0, going = 0;
        // HIT_IN_TENTACLE's hit_yaw base: the yaw from the lost tentacle's
        // bone to her origin, as her damage forced it.
        float hit_yaw = 0;
        // What she does now (her SetActivity's activity), its rate, and the
        // movement sound it started.
        std::string activity;
        float rate = 1;
        sim::SoundId movement = 0;
        bool dead_seen = false;
    };

    void events(sim::World& world, sim::Npc& npc, const BonePosition& bone_position);
    void severed(sim::World& world, sim::Npc& ming, int tentacle, bool made, const BonePosition& bone_position);

    void gather(sim::World& world, sim::Player& player, sim::EntityId id, Fight& f, float time);
    bool interrupted(const Fight& f) const;
    Sched select(sim::World& world, const sim::Player& player, sim::EntityId id, Fight& f, std::mt19937& rng);
    void begin(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Fight& f,
               Sched s, float time, std::mt19937& rng);
    void fail(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Fight& f,
              float time, std::mt19937& rng);
    void run(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Fight& f,
             float time, float dt, std::mt19937& rng, std::vector<NpcBlow>& blows);
    // Her SetActivity hook (0x103947b0): the rate of `activity` (returned),
    // and movement.wav started by the gaits and the charge, stopped by any
    // other.
    float set_activity(sim::World& world, sim::EntityId id, Fight& f, std::string_view activity);
    // Loops `activity` at its rate.
    void loop(sim::World& world, NpcActions& actions, sim::EntityId id, Fight& f, std::string_view activity,
              float time);
    // CanTentacleAttack (0x10398030); `full`: one of the tentacle's blows
    // is made from where she stands (ChooseMeleeAttackSequence's choice).
    bool can_attack(const sim::World& world, sim::EntityId id, Fight& f, const sim::Player& player,
                    int tentacle, bool full) const;
    // ChooseMeleeAttackSequence (0x10347180) of the tentacle's activity.
    const MeleeAttack* pick_attack(const sim::World& world, sim::EntityId id, const Fight& f,
                                   const sim::Entity& e, std::string_view activity,
                                   const formats::Vec3& target, std::mt19937& rng) const;
    // The tentacle's blow (TASK_VMING_XIAO_ATTACK_*, 0x103937d0).
    void attack(sim::World& world, NpcActions& actions, const sim::Player& player, sim::EntityId id, Fight& f,
                float time, std::mt19937& rng);
    // A blow or the charge under way: its root motion, its strikes.
    void strike(sim::World& world, const sim::Player& player, sim::EntityId id, Fight& f, float time,
                float dt, std::vector<NpcBlow>& blows);
    // A run toward `goal` this step: true there, false on the way, nullopt no way (or stuck).
    std::optional<bool> run_to(sim::World& world, NpcActions& actions, sim::EntityId id, Fight& f,
                               const formats::Vec3& goal, float time, float dt);
    // TASK_GET_PATH_TO_ENEMY_LKP_LOS's place: a node with her spit's line
    // to where the player was (FindLosNode), locked a second.
    std::optional<formats::Vec3> los_place(const sim::World& world, sim::EntityId id, const Fight& f,
                                           const sim::Player& player, float time);
    // Her weapon's line from `from` (her eyes, moved there) to `to`
    // (WeaponLOSCondition, 0x1024f3d0): MASK_SHOT, past herself; clear, or
    // meeting the player.
    bool shot_clear(const sim::World& world, sim::EntityId id, const sim::Player& player,
                    const formats::Vec3& from, const formats::Vec3& to) const;
    void event(sim::World& world, sim::EntityId id, Fight& f, std::int32_t number,
               const std::string& options);
    void ensure_moves(const sim::Entity& e, Fight& f);
    void say(const sim::World& world, sim::EntityId id, std::string_view what);

    const vfs::GameFileSystem& files_;
    std::optional<NavGraph> graph_;
    std::map<sim::EntityId, double> changes_; // The change starts already seen, by Ming.
    std::map<sim::EntityId, Fight> fights_;
    std::map<std::size_t, float> locked_nodes_; // FindLosNode's locks, until.
    std::optional<sim::MeleeWeapon> melee_, spit_;
    std::string melee_item_, spit_item_;
    bool weapons_read_ = false;
    std::vector<Effect> effects_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
