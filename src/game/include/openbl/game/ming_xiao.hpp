#pragma once

// Ming Xiao's fight (ch_temple_4; docs/scripting/ming_xiao.md): what
// CNPC_VMingXiao does beyond what the simulation keeps of her (sim::Npc: her
// change, her tentacles' state, her damage). Built so far: the effects of
// her change, what her damage leads to (the tentacles' effects, the severed
// tentacles made, the hits she reels from), and, once she is the monster,
// her own choice of what to do (SelectIdealState 0x103945a0,
// GatherConditions 0x10394e40, SelectSchedule 0x103941e0) and its
// schedules: her tentacles' blows, the charge, holding her distance round
// the player, chasing where she last saw them. Her proxies (npc_VMingXiao
// too, risen from her severed tentacles' grubs) fight as she does, closing
// in on the player where she would charge or keep her distance, and die
// as their own schedule plays out.
//
// Nothing else fights for her: game::NpcCombat and game::NpcReactions leave
// the class alone.

#include "openbl/game/melee.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/game/thrown_object.hpp"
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

class MingXiaoTentacle;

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
// tentacles she has and at least 0.1. A proxy's: ProxySpeedXMovement,
// ProxySpeedXAttack and ProxySpeedXGeneral as they are.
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
// The back tentacle that takes a prop at `prop` (0x103989b0), from her
// place `at` facing `yaw`: within 64 units up or down; across the ground,
// from -0.17 to 0.5 of the way along her facing (at her side, a little
// ahead or behind); to her right tentacle 4, else 5, if that one is on
// (`connected`: bit i tentacle i). Nullopt: none.
std::optional<int> ming_xiao_throw_tentacle(const formats::Vec3& at, float yaw, const formats::Vec3& prop,
                                            std::uint32_t severed_mask);
// Where she stands to take it (0x10398890): 15 units ahead of the prop
// along her facing and 70 to the side away from it (to its left for
// tentacle 4, its right for 5), so it ends at her side.
formats::Vec3 ming_xiao_pickup_spot(const formats::Vec3& prop, float yaw, int tentacle);
// Her throw's velocity (0x103990c0) from `from` (the prop's origin) at
// `aim`, her facing `yaw`: the way to the aim, held within 20 degrees of her
// facing (held: a unit across, the height kept, as coded:
// docs/ORIGINAL_ISSUES.md), made a unit; at ming_xiao_throw_base (150) plus
// ming_xiao_throw_power (0.004) times the squared distance, 1,000 at most;
// and ming_xiao_throw_hds (0.0005) times the squared distance more upward.
formats::Vec3 ming_xiao_throw_velocity(const formats::Vec3& from, const formats::Vec3& aim, float yaw);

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

    // Her severed tentacles' module (MingXiaoTentacle::link sets it): her
    // CoordinateTroops looks at them through it, her Sever hands them her
    // enemy.
    void set_tentacles(MingXiaoTentacle* tentacles) { tentacles_ = tentacles; }
    // A grub's TASK_VMING_XIAO_TENTACLE_SPAWN_PROXY (0x1039ef10): her
    // SpawnProxy (0x10397c70, sim::ming_xiao_spawn_proxy), which hands the
    // proxy her enemy (0x10397380) as it ends. The proxy, else kNoEntity.
    sim::EntityId spawn_proxy(sim::World& world, sim::Npc& ming, sim::Npc& grub);
    // A node she holds now (her FindLosNode's lock, a second), which other
    // NPCs' ways keep off.
    bool node_locked(std::size_t node, float time) const {
        const auto it = locked_nodes_.find(node);
        return it != locked_nodes_.end() && it->second > time;
    }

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
    // Her spit's weapon and item: a spit that strikes takes their dice and
    // impact whatever she holds by then (*inferred*: the projectile's own,
    // its weapon's; the base's damage path not read through).
    const sim::MeleeWeapon* spit_weapon() const { return spit_ ? &*spit_ : nullptr; }
    const std::string& spit_item() const { return spit_item_; }
    // What a spit trails as it flies (its weapon's projectile_particles).
    const std::string& spit_particles() const { return spit_particles_; }
    // Whether she may dodge or block a blow from `from` (WasMeleeBlocked,
    // docs/scripting/melee.md): alive, holding a melee weapon (hers only
    // while a tentacle's blow is under way: IsHoldingMeleeWeapon), her
    // vt+0x510 saying yes (the troika's, 0x1014f7f0, always does), and the
    // blow from in front of her. Her model has nothing to play for it.
    bool blocks(sim::World& world, sim::EntityId id, const formats::Vec3& from) const;
    const NavGraph* graph() const { return graph_ ? &*graph_ : nullptr; }

    // A particle effect to play: on a character (`on`: her, or one her
    // spit struck), over its body's bones (`tree`, attach type 1), at one
    // of them (`bone`, attach type 2) or at its place (0); in the middle of
    // the player's view (`screen`, attach type 14); or at a spot in the
    // world (`at`, the troika's 0x102c41d0: a temp entity where it is
    // put), for `seconds`.
    struct Effect {
        std::string name;
        sim::EntityId on = sim::kNoEntity;
        bool tree = false;
        float seconds = 3.0f;
        std::string bone;
        std::optional<formats::Vec3> at;
        bool screen = false;
    };
    std::vector<Effect> take_effects() { return std::exchange(effects_, {}); }
    // "MingXiao2 changes into the monster", "...'s tentacle 2 is severed".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    // Her NPC states (SelectIdealState: combat with an enemy, else idle).
    enum class State { Idle, Combat };
    // Her schedules (SCHED_VMING_XIAO_*; IdleStand the base's
    // SCHED_IDLE_STAND).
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
        Spit,          // ATTACK_SPIT.
        CloseDistance, // A proxy's.
        CloseDistanceDirect,
        CloseDistanceFailed,
        DieProxy,
        PickupThrowable, // PICKUP_THROWABLE_OBJECT: to the prop and take it.
        PickupFailed,    // PICKUP_THROWABLE_OBJECT_FAILED.
        Throw,           // TENTACLE_ATTACK_BACK_RIGHT / _LEFT: the back tentacle's throw.
        ThrowFailed,     // THROW_THROWABLE_OBJECT_FAILED.
        Die,             // DIE: her own death (a proxy's DieProxy).
        BloodBoil,       // D_BLOODBOIL_EXPLODE: Blood Boil's, ending in her death.
    };
    State state(sim::EntityId id) const;
    Sched schedule(sim::EntityId id) const;
    // The tentacle whose blow is chosen or under way; -1 none.
    int tentacle(sim::EntityId id) const;

    // Her spit in flight, or stuck on whom it struck (CVampireProjectile_
    // MingXiaoSpit): drawn as its trail (its weapon's projectile_particles;
    // its projectile_model, w_null.mdl, draws nothing).
    struct Spit {
        std::uint32_t number = 0; // New for each.
        sim::EntityId attacker = sim::kNoEntity;
        formats::Vec3 position{}, direction{};
        float speed = 0, left = 0;
        // Stuck on a character (projectile_sticks: the base's Touch,
        // 0x101eec30, sets it on them): whom, where on them (from their
        // place), and when it comes off with its slow (its Think, 0x103f1b60).
        sim::EntityId stuck_on = sim::kNoEntity;
        formats::Vec3 offset{};
        float until = 0;
    };
    const std::vector<Spit>& spits() const { return spits_; }
    // Where her spit met the world: its impact (its weapon's impact group).
    std::vector<NpcCombat::WorldHit> take_world_hits() { return std::exchange(world_hits_, {}); }
    // How much slower shots fly (the player's Celerity, game::kSlowBullets).
    void set_slow_bullets(float divisor) { slow_bullets_ = divisor; }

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
    // A proxy's CLOSE_DISTANCE: TASK_SET_TOLERANCE_DISTANCE 30, then
    // TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP 1.0.
    static constexpr float kCloseTolerance = 30.0f, kCloseAhead = 1.0f;
    // CoordinateTroops' look at a proxy (0x103999f0): one in the way within
    // this cosine of the way to the player.
    static constexpr float kBlockedCone = 0.965f;
    // What a proxy's death gives off (ming_xiao_death_proxy_emitter: 190
    // frames, 6.3 s at 30 a second); *OpenBL's:* taken away this long after.
    static constexpr float kProxyDeathSeconds = 8.0f;
    // What her death gives off (Ming_xiao_death_emitter, 190 frames, and
    // _emitter2, 240: 8 s); *OpenBL's:* taken away this long after.
    static constexpr float kDeathSeconds = 9.0f;
    // Her slime trail's emitters (Ming_xiao_slimetrail_emitter, _emitter2)
    // give no frames, so engine.dll's particle parser (0x200c8b65) gives
    // them their fps in frames: they give off one second, then stop.
    static constexpr float kSlimeSeconds = 1.0f;
    // Her think's slime trail (0x10394b15): a roll of 0 to 99 under this.
    static constexpr int kSlimeChance = 10;
    // D_BLOODBOIL_EXPLODE's TASK_WAIT 3 and TASK_WAIT_RANDOM 2.
    static constexpr float kBoilWait = 3.0f, kBoilWaitRandom = 2.0f;
    static constexpr int kMovementLevel = 75;     // movement.wav: attenuation 0.8.
    // Where her weapon's lines and shots leave from, above the place asked
    // about (Weapon_ShootPosition, 0x103338c0: the active weapon's
    // muzzleflash attachment, which w_null.mdl has none of, else
    // m_HackedGunPos, which NPCInit sets to 0 0 55, 0x10298e18).
    static constexpr float kShootHeight = 55.0f;
    // COND_VMING_XIAO_CAN_ATTACK_SPIT (GatherConditions): the player farther
    // than this; her two lines of fire beside the player's body target,
    // this much of their width off either side.
    static constexpr float kSpitReach = 200.0f, kSpitSide = 0.3f;
    // Her aim (her own, 0x10395d00): the base's target this much higher.
    static constexpr float kSpitAimUp = 20.0f;
    // Her spit's spread each way (SpreadAngle 3, as the second Tzimisce
    // creation's head); how far it flies at most (as that head's bolt); the
    // slow on whom it strikes (BeginSlowEntity, 500) and how long it lasts
    // (its Touch, 0x103f1950: 7 s).
    static constexpr float kSpitSpread = 0.026148f, kSpitReachMax = 4096.0f;
    static constexpr float kSpitSlow = 500.0f, kSpitSlowSeconds = 7.0f;
    // The vomit on whom it strikes and in the player's view gives off for
    // its definitions' 210 frames (7 s at 30 a second, as the slow); *OpenBL's:*
    // taken away this long after, what it gave off faded.
    static constexpr float kSpitEffectSeconds = 9.0f;
    // OpenBL's (as game::Tzimisce's).
    static constexpr float kFreeKnowledge = 2.5f; // The player's true place this long after sight,
    static constexpr float kDiscard = 60.0f;      // and given up after this long unseen.
    static constexpr float kStuck = 3.0f;         // A walk that gets nowhere this long fails.
    static constexpr float kVeer = 270.0f;        // Degrees a second her circling turns to a new way.
    // Her throws (docs/scripting/ming_xiao.md#her-throws). FindThrowable
    // (0x10398b20): the player at least this far (origin to origin); a prop
    // within this of her origin; at rest (each part of its velocity within
    // this); named starting so (strncmp, 8).
    static constexpr float kThrowReach = 150.0f, kFindRadius = 257.0f, kFindRest = 0.1f;
    static constexpr std::string_view kThrowablePrefix = "Pedestal";
    // A prop chosen is not chosen again this long (0x103662d0: the troika's
    // shunned list, as the first Tzimisce creation's ShunBody).
    static constexpr float kShun = 20.0f;
    // PICKUP_THROWABLE_OBJECT's TASK_SET_TOLERANCE_DISTANCE_ABS.
    static constexpr float kPickupTolerance = 2.0f;
    // After a throw or a drop, she and the prop pass through each other this
    // much longer (0x102c43b0).
    static constexpr float kLetGo = 0.75f;
    // The aim's lead (0x102c36d0 at ming_xiao_throw_power's speed, as the
    // first Tzimisce creation's: its time clamped to the longest): where she
    // knows the player, plus this long of their way over the ground.
    static constexpr float kThrowLead = 0.5f;
    // *OpenBL's:* what she throws hurts while as fast (ThrownObject): her
    // slowest throw, at 150 units, is 240.
    static constexpr float kThrownSpeed = 150.0f;
    // Where the prop is held (phys_animlink, 0x10398db0).
    static constexpr std::string_view kThrowBoneRight = "Bip01 R ThrowingTenticle5";
    static constexpr std::string_view kThrowBoneLeft = "Bip01 L ThrowingTenticle5";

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
        float next_slime = 0; // Her slime trail's next roll (each think's).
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
        // COND_VMING_XIAO_CAN_ATTACK_SPIT; her spit's next shot not before
        // (its weapon's next attack; *inferred:* Attack_Rate after the last).
        bool can_spit = false;
        float weapon_next = 0;
        // The props she has chosen to throw (the troika's shunned list:
        // not chosen again until then). *OpenBL's:* not saved.
        std::map<sim::EntityId, float> shunned;
        // OpenBL's: where the prop she holds sits by her (from her place,
        // turned by her yaw) when no bone place is to be had.
        formats::Vec3 held_offset{};
        // The prop her animlink holds as last linked, let go as she is
        // removed (her UpdateOnRemove, 0x10391230); kNoEntity none.
        sim::EntityId held = sim::kNoEntity;
        // *OpenBL's:* the prop she threw last, which hurts. Not saved.
        ThrownObject thrown;
    };

    void events(sim::World& world, sim::Npc& npc, const BonePosition& bone_position);
    // The last bone place handed to update (for the model events' attach).
    BonePosition bone_position_;
    // Her think's regrowth (sim::ming_xiao_regrow), and her regrowth
    // gestures forgotten once over.
    void regrow(sim::World& world, NpcActions& actions, sim::Npc& ming);
    void severed(sim::World& world, sim::Npc& ming, int tentacle, bool made, const BonePosition& bone_position);

    void gather(sim::World& world, sim::Player& player, sim::EntityId id, Fight& f, float time,
                std::mt19937& rng);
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
    // A run toward `goal` this step, done within `tolerance`: true there,
    // false on the way, nullopt no way (or stuck).
    std::optional<bool> run_to(sim::World& world, NpcActions& actions, sim::EntityId id, Fight& f,
                               const formats::Vec3& goal, float tolerance, float time, float dt,
                               std::string_view activity = "ACT_RUN");
    // TASK_GET_PATH_TO_ENEMY_LKP_LOS's place: a node with her spit's line
    // to where the player was (FindLosNode), locked a second.
    std::optional<formats::Vec3> los_place(const sim::World& world, sim::EntityId id, const Fight& f,
                                           const sim::Player& player, float time);
    // Her weapon's line as if she stood at `place` (CWeaponRanged's
    // WeaponLOSCondition, 0x1024f330: from her shoot position there, then
    // 0x1024f3d0) to `to`: MASK_SHOT, past herself; clear, or meeting the
    // player.
    bool shot_clear(const sim::World& world, sim::EntityId id, const sim::Player& player,
                    const formats::Vec3& place, const formats::Vec3& to) const;
    void event(sim::World& world, const sim::Player& player, sim::EntityId id, Fight& f, std::int32_t number,
               const std::string& options, float time, std::mt19937& rng);
    void ensure_moves(const sim::Entity& e, Fight& f);
    void say(const sim::World& world, sim::EntityId id, std::string_view what);
    // COND_VMING_XIAO_CAN_ATTACK_SPIT (GatherConditions, 0x10394ef5).
    bool can_spit(const sim::World& world, sim::EntityId id, const Fight& f, const sim::Player& player,
                  float time, std::mt19937& rng) const;
    // The player's body target (BodyTarget, 0x10174e60, noisy): their place
    // raised by their view's height times 0.5 to 1.
    formats::Vec3 body_target(const sim::Player& player, const formats::Vec3& at, std::mt19937& rng) const;
    // Her spit's shot (its event 3031, after the vomit at her mouth: the
    // base hands it to her ranged weapon, CWeaponRanged 0x102387b0).
    void spit(sim::World& world, const sim::Player& player, sim::EntityId id, Fight& f, float time,
              std::mt19937& rng);
    // Her spits on along their lines, and those stuck on someone.
    void fly(sim::World& world, sim::Player& player, float time, float dt, std::vector<NpcBlow>& blows);
    // Her spit stuck on `on` (its Touch): its slow and its effects.
    void stick(sim::World& world, sim::Player& player, Spit& s, sim::EntityId on, float time);
    // Its slow off whom it held (its Think, 0x103f1b60: EndSlowEntity).
    void unstick(sim::World& world, sim::Player& player, const Spit& s);

    // Her throws: the pickup's choice (0x10396bc0), FindThrowable
    // (0x10398b20), the attach (0x10398db0), the throw (0x103990c0), the drop
    // (0x10398fd0); each frame, what she holds held to her tentacle.
    bool pickup_select(sim::World& world, const sim::Player& player, sim::EntityId id, Fight& f,
                       std::mt19937& rng);
    bool find_throwable(sim::World& world, const sim::Player& player, sim::EntityId id, Fight& f,
                        float time);
    bool attach(sim::World& world, sim::EntityId id, Fight& f, const BonePosition& bone_position);
    void throw_prop(sim::World& world, const sim::Player& player, sim::EntityId id, Fight& f);
    // *OpenBL's:* the prop she threw, striking the player.
    void thrown(sim::World& world, const sim::Player& player, sim::EntityId id, Fight& f,
                std::vector<NpcBlow>& blows);
    void drop(sim::World& world, sim::EntityId id);
    void hold(sim::World& world, sim::EntityId id, Fight& f, const BonePosition& bone_position);
    // The throwable mode (TASK_VMING_XIAO_SET_TO_MODE).
    void set_mode(sim::World& world, sim::EntityId id, int mode);

    // CoordinateTroops (0x10399610): each think one of her tentacles'
    // severed tentacle and proxy, by turns.
    void coordinate(sim::World& world, sim::Npc& ming, const Fight& f, const sim::Player& player);
    // Her or a proxy's second Event_Killed (0x10395ba0), the death
    // schedule over: a proxy's, her OnProxyKilled (0x10397a50); hers, with
    // ming_xiao_grub_death, her brood's deaths (sim::ming_xiao_kill_brood);
    // then the base's (World::kill_npc).
    void second_death(sim::World& world, sim::EntityId id, Fight& f);
    // Her think's slime trail (docs/scripting/ming_xiao.md#her-slime-trail).
    void slime(sim::World& world, sim::EntityId id, const BonePosition& bone_position);

    const vfs::GameFileSystem& files_;
    MingXiaoTentacle* tentacles_ = nullptr;
    std::optional<NavGraph> graph_;
    std::map<sim::EntityId, double> changes_; // The change starts already seen, by Ming.
    std::map<sim::EntityId, Fight> fights_;
    std::map<sim::EntityId, formats::Vec3> handed_; // Her enemy handed to a proxy, not yet taken.
    std::map<std::size_t, float> locked_nodes_; // FindLosNode's locks, until.
    std::optional<sim::MeleeWeapon> melee_, spit_;
    std::string melee_item_, spit_item_;
    // Her spit's projectile_velocity and projectile_particles, and its
    // shots' Attack_Rate.
    float spit_speed_ = 750.0f, spit_rate_ = 0.25f;
    std::string spit_particles_;
    bool weapons_read_ = false;
    std::vector<Spit> spits_;
    std::uint32_t spit_number_ = 0;
    std::vector<NpcCombat::WorldHit> world_hits_;
    float slow_bullets_ = 1.0f;
    bool fresh_ = true; // A new map or a loaded game: no slow of hers is left.
    std::vector<Effect> effects_;
    std::vector<std::string> log_;
    // *OpenBL's:* the slime trail's roll has its own random sequence, so
    // that what shows does not move the fight's.
    std::mt19937 slime_rng_{0};
};

} // namespace openbl::game
