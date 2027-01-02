#pragma once

// The Sheriff's fight (la_ventruetower_3; docs/scripting/sheriff.md), as
// vampire.dll's CNPC_VSheriffMan and CNPC_VManBat run it.
//
// game::Sheriff is the man in the office: his own choice at the end of each
// of the melee's schedules (the leaps between the room's two floors, the
// teleport), the blow that would kill him and the map's relay it triggers.
// Between his moves he fights as any NPC does (game::NpcCombat), which
// leaves him alone while busy() says so.
//
// game::ManBat is the bat on the roof, who fights by none of the melee's
// schedules: his flight between the map's nodes, the swoop, the screech,
// the things and the cops he throws, his minions, and the spotlights that
// bring him down.

#include "openbl/game/melee.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/game/thrown_object.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sheriff.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <cmath>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

class Sheriff {
public:
    explicit Sheriff(const vfs::GameFileSystem& files) : files_(files) {}

    // A new map.
    void reset();

    // The Sheriff once his fight is on (StartAttacking), to `time`.
    void update(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, float time, float dt);
    // His SelectSchedule (0x103ae8c0) at the end of a melee schedule
    // (NpcCombat::set_chooser), before the melee's own choice: true if he
    // begins a move of his own (a leap, a teleport).
    bool choose(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                sim::EntityId id, float time);
    // In one of his moves, or beaten: nothing else moves, turns or animates him.
    bool busy(sim::EntityId id) const;
    // StartAttacking came and he is not beaten: he has his enemy, and no
    // noise turns him from it.
    bool engaged(sim::EntityId id) const { return id == id_ && id_ != sim::kNoEntity && engaged_; }

    // A particle effect to play where he vanishes, appears or lands.
    struct Effect {
        std::string name;
        formats::Vec3 at{};
        float seconds = 2.0f;
    };
    std::vector<Effect> take_effects() { return std::exchange(effects_, {}); }
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }
    // His landing's blast and his sword's stroke with it.
    std::vector<NpcBlow> take_blows() { return std::exchange(blows_, {}); }
    // His sword put away for good (KillSheriff, 0x103b10f0).
    std::vector<sim::EntityId> take_disarmed() { return std::exchange(disarmed_, {}); }

    // A hint he may teleport to, and how it faces.
    struct Node {
        formats::Vec3 at{};
        float yaw = 0;
    };
    // SelectTeleportNode (0x103b0630): of `nodes` the one with the lowest
    // 0.6 min(d, 1000) / 1000 + 0.4 a, d its distance from the player with
    // the height counted a hundredfold, a (0 to 1) how far it lies from
    // straight behind the player. Not one under 100 from the player by that
    // measure, nor one within 100 of the Sheriff, of `last` (where he last
    // went) or of the player (PositionClearForTeleport, 0x103b0c70).
    static std::optional<std::size_t> teleport_node(const std::vector<Node>& nodes, const formats::Vec3& sheriff,
                                                    const formats::Vec3& last, const formats::Vec3& player,
                                                    float player_yaw);
    // CategorizeHeights (0x103b1680): nearer the ledges' height than the centre's.
    static bool upper_floor(float z, float lower, float upper) { return std::abs(z - upper) < std::abs(z - lower); }
    // SetupJump (0x103b1300): the arc's top over where it starts, 400 over
    // the higher of its two ends.
    static float jump_apex(float from_z, float to_z) { return std::max(from_z, to_z) + kJumpOver - from_z; }

    static constexpr float kTeleportDamage = 0.05f; // Of his full health, lost since he was last shown,
    static constexpr double kTeleportPause = 3.0;   // and that more than this long ago.
    static constexpr float kNodeClear = 100.0f;
    static constexpr float kJumpOver = 400.0f;
    static constexpr float kLandRadius = 300.0f;    // CausePlayerAOEDamage's reach at his landing.
    static constexpr int kLandDice = 25;            // The template's SpecialMoveADamage.
    static constexpr float kGravity = 800.0f;       // OpenBL's, for the leap's arc.
    static constexpr float kRunReach = 24.0f;
    static constexpr float kRunFor = 12.0f;         // OpenBL's: a run that gets nowhere becomes a teleport.

private:
    enum class Phase { Normal, Run, Turn, PreJump, Jump, Land };
    void find(sim::World& world);
    bool select(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                sim::SheriffState& s, float time);
    bool begin_leap(sim::World& world, bool down, const formats::Vec3& player);
    // SCHED_VSHERIFFMAN_TELEPORT: false with no node to go to.
    bool teleport(sim::World& world, NpcActions& actions, const sim::Player& player, sim::SheriffState& s,
                  std::string_view why);
    void run(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, sim::SheriffState& s,
             float time, float dt);
    void say(std::string_view what) { log_.push_back("the Sheriff " + std::string(what)); }

    const vfs::GameFileSystem& files_;
    bool looked_ = false;
    sim::EntityId id_ = sim::kNoEntity;
    std::vector<Node> teleports_;
    std::vector<formats::Vec3> ledges_;
    std::optional<formats::Vec3> centre_;
    std::optional<float> lower_, upper_; // CacheFloorHeights (0x103b1510).
    Phase phase_ = Phase::Normal;
    float phase_end_ = 0;
    bool fresh_ = false;    // A move of his has just ended: he chooses again where he stands.
    bool engaged_ = false;  // StartAttacking came and he is not beaten: he has his enemy.
    bool beaten_ = false;   // The blow that would have killed him has landed.
    bool taunting_ = false; // His change's ACT_SHERIFF_TAUNT is on.
    bool down_ = false;
    formats::Vec3 first_{}, second_{}, jump_from_{};
    float run_since_ = 0, jump_started_ = 0, jump_seconds_ = 0, apex_ = 0;
    NpcWalk walk_;
    MeleeMoves moves_;      // His model's sequences with hit records (the landing's).
    MeleeFighter fighter_;
    bool struck_ = false;
    std::vector<Effect> effects_;
    std::vector<std::string> log_;
    std::vector<NpcBlow> blows_;
    std::vector<sim::EntityId> disarmed_;
};

class ManBat {
public:
    // Where a bone of an NPC is as last drawn (the program's), if it is.
    using BonePosition = std::function<std::optional<formats::Vec3>(sim::EntityId, std::string_view)>;

    explicit ManBat(const vfs::GameFileSystem& files) : files_(files) {}

    // A new map.
    void reset();

    // Moves him on to `time`. Returns the blows his body, his claws and
    // what he throws land on the player.
    std::vector<NpcBlow> update(sim::World& world, NpcActions& actions, sim::Player& player, float time, float dt,
                                std::mt19937& rng, const BonePosition& bone_position = {});
    // The bat, shown: the melee never has him.
    bool busy(sim::EntityId id) const { return id == id_ && id_ != sim::kNoEntity; }
    bool mine(sim::EntityId id) const { return id == id_ && id_ != sim::kNoEntity; }
    // Shown, alive and out of the change's scene: his fight is on (the
    // HUD's boss bar).
    bool fighting(sim::EntityId id) const { return mine(id) && active_; }
    // item_w_manbat_claw (his Precache's, 0x1038afca).
    const sim::MeleeWeapon* weapon() const { return weapon_ ? &*weapon_ : nullptr; }
    static constexpr std::string_view kWeaponItem = "item_w_manbat_claw";

    // A particle effect to play at a place (sheriff_teleport_emitter where
    // his flight got stuck and where it goes on).
    struct Effect {
        std::string name;
        formats::Vec3 at{};
        float seconds = 2.0f;
    };
    std::vector<Effect> take_effects() { return std::exchange(effects_, {}); }
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }
    // The screech (0x1038e9c0) reaching the player: whose, and for how long
    // its effects hold; the program shakes the view, throws the player back
    // and starts the emitters. The sim's part (the slowing, the hearing) is
    // done here.
    struct Screech {
        sim::EntityId bat = sim::kNoEntity;
        formats::Vec3 from{};
        float seconds = 0;
    };
    std::optional<Screech> take_screech() { return std::exchange(screech_, std::nullopt); }
    // Its effects over (0x1038f020: their time up, or his death).
    bool take_screech_end() { return std::exchange(screech_ended_, false); }
    // The minions scared off since the last call (ScareMinions, 0x1038fc80):
    // one fighting the player leaves it and runs (NpcReactions::scare).
    std::vector<sim::EntityId> take_scared() { return std::exchange(scared_, {}); }
    // The minions roused since the last call (RouseMinions, 0x1038fd40): each
    // is to be back in its fight with the player at once, its flight over
    // (NpcReactions::rouse).
    std::vector<sim::EntityId> take_roused() { return std::exchange(roused_, {}); }

    // The next flight node's number after `n` among `count` (0x1038e480:
    // n + 1, back to 1 past the last).
    static int next_node(int n, int count) { return count <= 0 ? 0 : n >= count ? 1 : n + 1; }
    // A step of his flight (0x1038b370): his velocity `v` moved towards
    // `speed` along the way from `at` to `goal`, each axis by no more than
    // kDelta a second, a fall by three times that.
    static formats::Vec3 steer(const formats::Vec3& v, const formats::Vec3& at, const formats::Vec3& goal, float speed,
                               float dt);
    // His speed to a goal: 700 when it lies more than 30 units below him.
    static float speed_to(const formats::Vec3& at, const formats::Vec3& goal) {
        return goal[2] < at[2] - 30.0f ? kDiveSpeed : kSpeed;
    }
    // SelectSchedule's number from 1 to 10 (0x1038e340).
    enum class Choice { Missile, Screech, CopToss, Swoop, Fly };
    static Choice choice(int roll) {
        return roll == 1 ? Choice::Missile : roll == 2 ? Choice::Screech : roll == 3 ? Choice::CopToss
                                                     : roll <= 6 ? Choice::Swoop : Choice::Fly;
    }

    static constexpr float kSpeed = 500.0f, kDiveSpeed = 700.0f;
    static constexpr float kDelta = 600.0f;         // The cvar manbat_delta.
    static constexpr float kArrive = 0.2f;          // There within this much of his speed.
    static constexpr float kStuck = 0.5f;           // Seconds not moving before he is put elsewhere.
    static constexpr float kNodeReach = 5000.0f;
    static constexpr float kTakeOffSpeed = 200.0f;
    static constexpr float kFlap = 2.3f, kGlide = 4.0f;
    static constexpr float kFlyBySound = 400.0f;
    static constexpr float kPostSwoop = 1.0f;
    static constexpr float kAbovePlayer = 150.0f;   // The screech's height over them.
    static constexpr float kScreechMin = 15.0f, kScreechMax = 25.0f;
    static constexpr int kScreechSlow = 500;        // BeginSlowEntity's Encumbrance.
    static constexpr float kMissileWait = 5.0f;     // TASK_WAIT_RANDOM under the roof's edge.
    static constexpr double kMissileLife = 20.0;    // A thing not thrown goes.
    static constexpr float kThrowUp = 48.0f;        // Over the player's origin.
    static constexpr float kWrithe = 10.0f;
    static constexpr float kLastBlow = 25.0f;       // Under this much health only the player's blow counts.
    static constexpr float kGravity = 800.0f;
    static constexpr float kThrownSpeed = 200.0f;   // What he throws hurts while as fast (ThrownObject; OpenBL's).

private:
    enum class Sched { None, FlyStart, FlyContinue, Swoop, Screech, FlyBy, Missile, CopToss, Stun, Script, Cleanup, Dead };
    void find(sim::World& world);
    // His nodes by name (0x1038e480): the nearest so named within 5000 units.
    std::optional<formats::Vec3> node(const sim::World& world, const std::string& name, const formats::Vec3& at) const;
    std::optional<formats::Vec3> next_fly_node(const sim::World& world, sim::ManBatState& s, const formats::Vec3& at);
    void begin(sim::World& world, NpcActions& actions, sim::ManBatState& s, Sched sched, float time);
    void select(sim::World& world, NpcActions& actions, sim::ManBatState& s, const sim::Player& player, float time,
                std::mt19937& rng);
    void run(sim::World& world, NpcActions& actions, sim::ManBatState& s, sim::Player& player, float time, float dt,
             std::mt19937& rng, std::vector<NpcBlow>& blows);
    // A step of his flight to `goal`: true once there. `rng`: where a stuck
    // flight is put.
    bool fly(sim::World& world, NpcActions& actions, sim::Entity& e, const formats::Vec3& goal, float time, float dt,
             std::mt19937& rng);
    void animate(sim::World& world, NpcActions& actions, const sim::Entity& e, float time, float turn);
    void swing(sim::World& world, NpcActions& actions, std::string_view sequence, float time);
    // His sequence's hit records against the player's hull: one blow a swing.
    void strike(sim::World& world, const sim::Entity& e, const sim::Player& player, float time,
                std::vector<NpcBlow>& blows);
    void set_flying(sim::World& world, sim::ManBatState& s, bool flying);
    void scare_minions(sim::World& world, sim::ManBatState& s);
    void rouse_minions(sim::World& world, sim::ManBatState& s);
    void screech(sim::World& world, sim::ManBatState& s, sim::Player& player, std::mt19937& rng);
    void end_screech(sim::World& world, sim::ManBatState& s, sim::Player& player);
    // GrabMissile (0x1038f2c0): a prop of `model` hung from his foot.
    bool grab(sim::World& world, const std::string& model, bool explodes);
    void hold(sim::World& world, const BonePosition& bone_position);
    void drop(sim::World& world);
    void toss(sim::World& world, const sim::Player& player);
    void thrown(sim::World& world, const sim::Player& player, std::vector<NpcBlow>& blows);
    void break_spotlight(sim::World& world, const formats::Vec3& at);
    void say(std::string_view what) { log_.push_back("the bat " + std::string(what)); }
    // A scene playing has him as an actor (the change's flight to the roof).
    bool in_scene(const sim::World& world) const;

    const vfs::GameFileSystem& files_;
    bool looked_ = false;
    bool fresh_ = true;     // A new map or a loaded game: the screech does not carry over.
    std::vector<sim::EntityId> scenes_; // The map's logic_choreographed_scenes.
    bool active_ = false;   // His schedules run.
    sim::EntityId id_ = sim::kNoEntity;
    std::optional<sim::MeleeWeapon> weapon_;
    MeleeMoves moves_;      // manbat.mdl's sequences with hit records: the flight's, the claw's.
    MeleeFighter fighter_;
    std::string swinging_;  // The sequence the fighter steps.
    bool struck_ = false;   // This pass has landed its blow.
    bool near_ = false;     // Near enough the player for his swing to be stepped.
    bool continue_ = false; // An attack just over: the next node before another choice.
    int script_at_ = 1;     // The script node he flies to.
    Sched sched_ = Sched::None;
    int step_ = 0;
    float step_end_ = 0;
    formats::Vec3 goal_{}, velocity_{};
    formats::Vec3 fall_from_{};
    float fall_started_ = 0, fall_seconds_ = 0, fall_up_ = 0;
    // The flight's animation: flapping or gliding since when, or a bank.
    bool flapping_ = true;
    float wings_since_ = 0;
    std::string wings_;
    // Not moving since (the stuck flight).
    formats::Vec3 stood_{};
    float stood_since_ = 0;
    float flew_at_ = -1e9f; // His flight's last step: a flight taken up again has not stood.
    bool fly_by_sounded_ = false;
    int dive_ = 1;                  // The dive point of this missile.
    sim::EntityId cop_ = sim::kNoEntity;
    sim::EntityId missile_ = sim::kNoEntity;
    double missile_until_ = 0;
    bool missile_explodes_ = false;
    sim::EntityId flung_ = sim::kNoEntity; // The thing in the air, to burst where it ends.
    bool flung_explodes_ = false;
    ThrownObject thrown_;
    float health_seen_ = 0;         // COND_HEAVY_DAMAGE: a blow of NpcCombat::kHeavyDamage since.
    bool heavy_ = false;
    bool dead_seen_ = false;
    std::optional<Screech> screech_;
    bool screech_ended_ = false;
    std::vector<sim::EntityId> scared_, roused_;
    std::vector<Effect> effects_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
