#pragma once

// Andrei's beast (npc_VSabbatLeader, la_bradbury_3; docs/scripting/andrei.md),
// as vampire.dll's CNPC_VSabbatLeader picks and runs his own schedules once
// he has changed (docs/scripting/disciplines.md#the-bosses-change): the run
// round the arena by its hint nodes (info_node_sabbat_*) that ends in a leap
// at the player, the teleport behind them, the dive into the blood pool and
// out of it at them, the charge whose blast reaches 350 units, and his roar
// after every third blow he lands. Between them he fights as any NPC does
// (game::NpcCombat), which leaves him alone while busy() says so and lets
// him choose first at the end of each of its schedules (choose()).

#include "openbl/game/melee.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <array>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

class Andrei {
public:
    explicit Andrei(const vfs::GameFileSystem& files) : files_(files) {}

    // A new map.
    void reset();

    // Moves him on to `time`: his own schedules, and the melee's choice
    // where it has none to make (its hunt, a player it has no way to).
    // Returns the blows landing on the player (the dive out's and the
    // landing's strikes, the charge's blast).
    std::vector<NpcBlow> update(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                                float time, float dt, std::mt19937& rng);
    // His SelectSchedule at the end of a melee schedule
    // (NpcCombat::set_chooser): true if he begins one of his own (the roar,
    // the run to the pit's bottom, the dive, the charge, the run up to the
    // walkway), which busy() then says.
    bool choose(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, sim::EntityId id,
                float time, std::mt19937& rng);
    // In one of his own schedules: nothing else moves, turns or animates him.
    bool busy(sim::EntityId id) const;
    // The charge's glow in his hands (Andrei_powerup_emitter on Bip01 L
    // Hand and Bip01 R Hand, CHARGE_INTO to the release).
    bool charging(sim::EntityId id) const;
    // A blow of his landed on the player (OnVictimHitByMe, 0x103ab4a0): one
    // fewer before he roars.
    void landed(sim::EntityId attacker);

    // A particle effect where it plays (the splashes at the pool's surface,
    // the blast 80 units over him), for `seconds`.
    struct Effect {
        std::string name;
        formats::Vec3 at{};
        float seconds = 3.0f;
    };
    std::vector<Effect> take_effects() { return std::exchange(effects_, {}); }
    // "Andrei dives into the blood", "Andrei's blast hits you".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    // His schedules (SCHED_VSABBATLEADER_*), and the melee's (None).
    enum class Sched {
        None, Transform, Idle, RunToBottom, RunToBottomRandom, RunToArch, RunToHide, RunToTop, JumpUp, JumpDown,
        Teleport, DiveIn, Roar, Charge
    };
    Sched schedule(sim::EntityId id) const;

    // The node selectors, by where things are (the hint nodes of a kind as
    // the map lists them; nullopt if none qualifies).
    // SelectTeleportArchway (0x103a9540): the arch most directly behind the
    // player, by the angle between their facing and the way from the arch
    // to them, of those 24 units or more from them across the ground.
    static std::optional<std::size_t> teleport_arch(const std::vector<formats::Vec3>& arches, const formats::Vec3& player,
                                                    float player_yaw);
    // SelectDiveInPoint (0x103a9760): none within 45 units of the player
    // across the ground; else of the dive nodes 40 units or more from them,
    // on his side away from them, the lowest of the angle (degrees) between
    // their facing and the way from the node to them plus the node's
    // distance from them (units).
    static std::optional<std::size_t> dive_in_point(const std::vector<formats::Vec3>& dives, const formats::Vec3& self,
                                                    const formats::Vec3& player, float player_yaw);
    // SelectDiveOutPoint (0x103a9ad0): the same score, without the side.
    static std::optional<std::size_t> dive_out_point(const std::vector<formats::Vec3>& dives, const formats::Vec3& player,
                                                     float player_yaw);
    // PlayerInNoJumpZone (0x103a9e70): he and the player both within 100
    // units, across the ground, of the line through a nojump node along its
    // facing.
    struct NoJump {
        formats::Vec3 at{};
        float yaw = 0;
    };
    static bool in_no_jump_zone(const std::vector<NoJump>& lines, const formats::Vec3& self, const formats::Vec3& player);
    // SetJumpTargetNearPlayer (0x102c4ad0, 25): the player's feet, 25 units
    // short of them on his side (the feet when nearer than that).
    static formats::Vec3 jump_target(const formats::Vec3& self, const formats::Vec3& player);
    // The jump's speeds (ComputeJumpVelocity, 0x102c4c50, and 0x102c4cc0):
    // up as thrown to rise `apex` units (sqrt(2 g apex)), across so it comes
    // down to `to`'s height over `to`.
    static formats::Vec3 jump_velocity(const formats::Vec3& from, const formats::Vec3& to, float apex, float gravity);
    // The horizontal speeds for the rest of a flight going up at `vz` from
    // `from`, to come down over `to` (the homing's 0x102c4cc0).
    static std::array<float, 2> across_velocity(const formats::Vec3& from, const formats::Vec3& to, float vz,
                                                float gravity);
    // The knockback the blast gives the player (CausePlayerAOEDamage's
    // classify, 0x10344dd0): from his left, ACT_KNOCKBACK_BIGUPPERCUTRIGHT;
    // from his right, _BIGUPPERCUTLEFT; else ACT_KNOCKBACK_BIGUPPERCUT.
    static std::string blast_knockback(const formats::Vec3& player, float player_yaw, const formats::Vec3& centre);
    // Whether the player faces him (PlayerIsFacingMe, 0x103aaf50): within 70
    // degrees of their facing (cos 70 = 0.34202).
    static bool faced(const formats::Vec3& player, float player_yaw, const formats::Vec3& self);

    // vampire.dll's figures.
    static constexpr float kThink = 0.1f;            // Boss NPCThink: ten times a second.
    static constexpr float kHintSearch = 5000.0f;    // SelectHintNode's FindHint reach (3D).
    static constexpr float kArchClear = 24.0f;       // An arch this near the player is not taken.
    static constexpr float kDiveFromPlayer = 40.0f;  // A dive node this near the player is not taken,
    static constexpr float kDiveSelf = 45.0f;        // nor any with him this near them.
    static constexpr float kNoJumpWidth = 100.0f;    // Either side of a nojump node's line.
    static constexpr float kJumpUpApex = 200.0f;     // SETUP_JUMP_UP.
    static constexpr float kJumpDownApex = 35.0f;    // SETUP_JUMP_DOWN,
    static constexpr float kJumpShort = 25.0f;       // aimed this short of the player.
    static constexpr float kLandingSlide = 100.0f;   // LAND_HARD: at the player, units a second.
    static constexpr float kFacedCos = 0.34202f;     // PlayerIsFacingMe: cos 70 degrees.
    static constexpr float kJumpTimer = 8.0f;        // CheckForJumpCondition: since his last attack,
    static constexpr float kJumpHealth = 1.0f / 15;  // or this much more of his health lost,
    static constexpr float kJumpPlayerDamage = 2.0f; // or the player this much more hurt.
    static constexpr int kRoarHits = 3;              // m_RoarAttackCount.
    static constexpr int kRouteFailures = 6;         // TaskFail: then a jump, down and up in turn.
    static constexpr float kTeleportWait = 1.5f;     // TELEPORT: gone this long, and up to as long again;
    static constexpr float kTeleportIdle = 1.0f;     // then idle this long where he comes back.
    static constexpr float kIdle = 0.1f;             // SCHED_VSABBATLEADER_IDLE's wait.
    static constexpr float kDiveFlight = 1.1f;       // DIVE_IN: 33/30 s to the node,
    static constexpr float kDiveGravity = 0.1f;      // at a tenth of the gravity,
    static constexpr float kDiveSplash = 0.55f;      // the splash at this cycle (33/60).
    static constexpr float kDiveWait = 1.5f;         // DIVE_IN's wait in the blood,
    static constexpr float kDiveWarning = 1.0f;      // DIVE_OUT_WARNING's.
    static constexpr float kChargeHold = 1.0f;       // CHARGE_IDLE: from the schedule's start (0x103a9055).
    static constexpr float kBlastRadius = 350.0f;    // CHARGE_RELEASE: CausePlayerAOEDamage's reach,
    static constexpr float kBlastHeight = 80.0f;     // from his origin this far up.
    static constexpr float kSplashEvery = 0.25f;     // UpdateBloodSplash: wading.
    static constexpr float kRoarTurn = 100.0f;       // Degrees a second: ROAR turns to the player (10 x 10),
    static constexpr float kStrikeTurn = 500.0f;     // DIVE_OUT and LAND_HARD (50 x 10).
    static constexpr float kGravity = 800.0f;        // sv_gravity.
    // OpenBL's.
    static constexpr float kNodeReach = 16.0f;       // A run to a node ends this near it (across the ground).
    static constexpr float kStuck = 2.0f;            // Seconds a run gets nowhere: it fails (blocked).
    static constexpr float kUnreachableLook = 1.0f;  // Seconds between looks for a way to the player.
    static constexpr float kStuckPush = 1.0f;        // CheckStuck: clear of the player by this more.

private:
    struct Beast {
        sim::EntityId id = sim::kNoEntity;
        bool activated = false; // m_bActivated: changed (or seen changing).
        bool transforming = false;
        Sched sched = Sched::None;
        int step = 0;           // The schedule's task under way.
        float until = 0;        // A timed task's end.
        float sched_start = 0;  // m_fTaskStartTime as CHARGE_IDLE reads it: the schedule's start.
        std::optional<formats::Vec3> hint; // m_pHintNode's place.
        NpcWalk walk;
        float last_move = 0;     // When the run last got on.
        formats::Vec3 last_at{};
        // The jump under way: its start, its speeds then, and when.
        formats::Vec3 flight_from{}, flight_v{};
        float flight_start = 0, flight_gravity = kGravity;
        float next_aim = 0;      // The homing's next aim (a think's).
        // An animation he waits out (the dive's): its start and length.
        float phase_start = 0, phase_length = 0;
        formats::Vec3 face_at{}; // Where the player was as he came out of the blood.
        bool track = false;      // m_bTrackPlayer: the leap down homes in, the landing slides.
        bool diving = false;     // m_bDiving: no wading splashes.
        bool splashed = false;   // m_bLargeSplashSpawned.
        bool charging = false;   // m_bParticleSpawned: the hands glow.
        bool nova = false;       // m_bLastAttackWasNova: the last pick was a charge.
        int roar_count = kRoarHits;
        int route_failures = 0;  // m_RouteFailCount.
        bool failure_type = false; // m_FailureType: its flip picks the forced jump.
        // CheckForJumpCondition's marks: the last attack's time, his health
        // lost and the player's then.
        float last_attack = 0;
        float health_mark = 0;
        float player_mark = 0;
        float combat_attack = -1e9f; // NpcCombat::last_attack as last seen.
        bool ambient = false;    // ambient_run on his voice channel.
        sim::SoundId ambient_sound = 0;
        // UpdateBloodSplash.
        bool was_wading = false;
        float last_splash = -1e9f;
        float damage_seen = 0;   // His health lost when last looked (the interrupts' damage).
        float next_reach_look = 0;
        bool unreachable = false; // At the last look: no way to the player.
        float next_think = 0;
        MeleeMoves moves;        // His model's hit sequences (the dive out's, the landing's).
        bool moves_read = false;
        MeleeFighter fighter;
        std::uint32_t choices_seen = 0;
    };

    void find(sim::World& world);
    Beast* beast(sim::EntityId id);
    void activate(sim::World& world, NpcActions& actions, NpcCombat& combat, Beast& b, float time);
    // His SelectSchedule: the roar, then the jump's choice; `unreachable`
    // the melee's COND_ENEMY_UNREACHABLE (its RUN_TO_BOTTOM).
    bool select(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, Beast& b,
                float time, std::mt19937& rng, bool unreachable);
    void begin(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, Beast& b,
               Sched s, float time, std::mt19937& rng);
    // TaskFail (0x103a9400): `route` a failure of the no-route family.
    void fail(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, Beast& b, bool route,
              float time, std::mt19937& rng);
    // The schedule over: the next it names, or his choice (the melee's).
    void finish(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, Beast& b,
                float time, std::mt19937& rng);
    void run(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, Beast& b, float time,
             float dt, std::mt19937& rng, std::vector<NpcBlow>& blows);
    // The flight under way to `time`; true once landed.
    bool fly(sim::World& world, Beast& b, const sim::Player& player, float time, float dt);
    void strike(sim::World& world, Beast& b, const sim::Player& player, float time, std::vector<NpcBlow>& blows);
    bool time_to_jump(sim::World& world, const Beast& b, const sim::Player& player, float time) const;
    void mark(sim::World& world, Beast& b, const sim::Player& player, float time);
    void wade(sim::World& world, Beast& b, float time);
    void voice(sim::World& world, Beast& b, std::string_view file);
    void stop_ambient(sim::World& world, Beast& b);
    bool player_reachable(sim::World& world, NpcCombat& combat, const Beast& b, const sim::Player& player) const;
    std::optional<formats::Vec3> nearest(const std::vector<formats::Vec3>& nodes, const formats::Vec3& at) const;
    void say(const sim::World& world, const Beast& b, std::string_view what);

    const vfs::GameFileSystem& files_;
    bool looked_ = false;
    std::vector<Beast> beasts_;
    // The arena's hint nodes by kind (hinttype 16000 to 16005).
    std::vector<formats::Vec3> bottoms_, tops_, arches_, hides_, dives_;
    std::vector<NoJump> no_jumps_;
    std::vector<Effect> effects_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
