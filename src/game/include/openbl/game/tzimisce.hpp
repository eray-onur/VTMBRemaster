#pragma once

// The first Tzimisce creation (npc_VTzimisce, the Hollywood warrens;
// docs/scripting/tzimisce.md), as vampire.dll's CNPC_VTzimisce picks and runs
// its own schedules (SelectIdealState 0x103bd690, GatherConditions
// 0x103bce40, SelectSchedule 0x103bb7c0, StartTask 0x103ba7c0, RunTask
// 0x103bb1e0). It walks or runs at the player and swings (the troika melee's
// choice of attack), pounces from 200 to 600 units off, chases where it last
// saw them, hides when it cannot get to them, and hunts when it loses them:
// turning, roaring, walking to where they were and about. Its voice is the
// spider chick's sentences (SPI_*), its steps shake the screen.
//
// Nothing else fights for it: game::NpcCombat and game::NpcReactions leave
// the class alone.

#include "openbl/game/melee.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_walk.hpp"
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

class Tzimisce {
  public:
    explicit Tzimisce(const vfs::GameFileSystem& files) : files_(files) {}

    // A new map: its node graph for the creation's hull (10), the links it walks.
    void reset(std::string_view map);
    void reset(std::optional<NavGraph> graph);

    // Moves the creations on to `time`. `taken`: something outranks its own
    // doings (a script: hw_warrens_3's drops it from the ceiling). Returns
    // the blows landing on the player.
    std::vector<NpcBlow> update(sim::World& world, NpcActions& actions, sim::Player& player, float time,
                                float dt, std::mt19937& rng, const std::function<bool(sim::EntityId)>& taken);

    // The player struck it: the player is its enemy from now on.
    void provoke(sim::EntityId id);
    // It has the creation: nothing else moves, turns or animates it.
    bool driving(sim::EntityId id) const;
    // It fights the player (the combat music).
    bool fighting(sim::EntityId id) const;
    bool fighting_anyone() const;
    // Its claws' dice (its template's kit, item_w_tzimisce_melee), for the blows.
    const sim::MeleeWeapon* weapon() const { return weapon_ ? &*weapon_ : nullptr; }
    const std::string& weapon_item() const { return weapon_item_; }
    const NavGraph* graph() const { return graph_ ? &*graph_ : nullptr; }
    // "tzimisce pounces".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    // A body it may pick up and throw (the map's prop_ragdolls, as the program
    // has them; FindBody, 0x103be180): where it lies, whether it rests, and
    // where its grab bones' bodies are (kGrabBones; none where that bone has
    // no body of its own).
    struct Body {
        sim::EntityId id = sim::kNoEntity;
        formats::Vec3 origin{};
        bool resting = false;
        std::array<std::optional<formats::Vec3>, 4> grab{};
    };
    static constexpr const char* kGrabBones[4] = {"Bip01 L Forearm", "Bip01 R Forearm", "Bip01 L Foot",
                                                  "Bip01 R Foot"};
    // The bone its phys_animlink holds a body to (PickupBody, 0x103bef20).
    static constexpr const char* kHandBone = "Bip01 R Finger1";
    // The bodies as they are now, before each update.
    void set_bodies(std::vector<Body> bodies) { bodies_ = std::move(bodies); }
    // A body carried: `body`'s `bone` held to `creation`'s hand (kHandBone).
    struct Carry {
        sim::EntityId creation = sim::kNoEntity, body = sim::kNoEntity;
        std::string bone;
    };
    std::vector<Carry> carries() const;
    // What became of a body: thrown at `velocity` (ThrowBody, 0x103bea90:
    // the whole ragdoll's velocity), let go to fall (DropBody, 0x103bf170),
    // or removed (a creation's death takes the ragdolls within 150 units).
    struct BodyEvent {
        enum class Kind { Throw, Drop, Remove } kind = Kind::Drop;
        sim::EntityId body = sim::kNoEntity;
        formats::Vec3 velocity{};
    };
    std::vector<BodyEvent> take_body_events() { return std::exchange(body_events_, {}); }
    bool carrying(sim::EntityId id) const;

    // Its NPC states (m_NPCState) as SelectIdealState moves it between them.
    enum class State { Idle, Alert, Combat, Hunting };
    // Its schedules (SCHED_VTZIMISCE_*; Swing is the troika's
    // SCHED_TROIKA_MELEE_ATTACK1_SWING, the attack itself).
    enum class Sched {
        None,
        IdleStand,
        AlertFace,
        MeleeIdle,
        MeleeAttack1,     // Runs at the player, then swings.
        MeleeAttack1Walk, // Walks at the player 2 to 3 s, then swings.
        Swing,
        Pounce,
        ChaseTimed,
        ChaseLkp,
        ChaseFailed,     // Unreachable: runs out of the player's sight,
        ChaseFailedWait, // and waits there.
        Standoff,
        HuntSetup,
        Hunt,
        HuntTurnLeft,
        HuntTurnRight,
        HuntRoar,
        HuntInvestigate,
        FindBody,     // Runs to a body and picks it up,
        FindBodyWalk, // walks to one 300 units off or nearer.
        RepeatFindBody,
        ChaseLkpBody, // Carrying: to where it last saw the player, 3 s.
        FaceThrowTarget,
        FaceThrowTargetForced,
        FaceThrowTargetFake,
        ThrowBody,
        ThrowBodyFake,
        DropBody,
    };
    State state(sim::EntityId id) const;
    Sched schedule(sim::EntityId id) const;

    // MeleeAttackChoice (0x103bc820): the attack it can make now, swung
    // where it stands; after a walk's time is up, the run; else by the
    // distance to the player and a roll of 0 to 99: beyond 400 units the run
    // seven times in ten, beyond 200 four in ten, nearer always the walk.
    static Sched melee_choice(bool can_attack, bool interrupt_time, float distance, int roll);
    // CanPounce's distances (0x103bf660): 200 to 600 units from its origin
    // to the player's last known place, both 0.1 up.
    static bool pounce_distance(const formats::Vec3& self, const formats::Vec3& known);
    // ThrowBody's velocity: from the body at `from` toward `aim` (48 units
    // over where the player is led to), no more than 20 degrees off the
    // creation's facing `yaw`; as fast as tzimisce_throw_power times the
    // distance squared (at most 1000), and tzimisce_throw_hds times it more
    // upward.
    static formats::Vec3 throw_velocity(const formats::Vec3& from, const formats::Vec3& aim, float yaw);

    // vampire.dll's figures.
    static constexpr float kThink = 0.1f;
    static constexpr float kPounceMin = 200.0f, kPounceMax = 600.0f;
    static constexpr float kPounceCheck = 2.5f; // COND_CAN_POUNCE: looked at this often at most.
    static constexpr float kMeleeIdle = 0.25f;  // SCHED_VTZIMISCE_MELEE_IDLE's wait.
    static constexpr float kChaseTolerance = 24.0f;
    static constexpr float kVoiceVolume = 1.0f;       // tzimisce_voice_volume,
    static constexpr int kVoiceLevel = 65;            // tzimisce_voice_attn (a sound level, dB).
    static constexpr float kUnreachableMove = 120.0f; // Unreachable until the player moves this far,
    static constexpr float kUnreachableTime = 3.0f;   // or for this long (RememberUnreachable).
    // MaxYawSpeed (0x103ba020), degrees a second (the motor's yaw speed x 10):
    // idling, running, anything else.
    static constexpr float kTurnIdle = 50.0f, kTurnRun = 300.0f, kTurnOther = 110.0f;
    // OpenBL's.
    static constexpr float kFreeKnowledge =
        2.5f;                                // NpcCombat's: the player's true place this long after sight,
    static constexpr float kDiscard = 60.0f; // and given up (COND_LOST_ENEMY) after this long unseen.
    static constexpr float kHeavyDamage = 20.0f;  // A blow of this much is COND_HEAVY_DAMAGE.
    static constexpr float kCoverReach = 1024.0f; // Cover is looked for this near.
    static constexpr float kPatrolReach = 600.0f; // The hunt walks to nodes this near where the player was.
    static constexpr float kStuck = 3.0f;         // A walk that gets nowhere this long fails.
    // The bodies (vampire.dll's figures and cvars).
    static constexpr float kBodyReach = 1024.0f;   // FindBody's sphere.
    static constexpr float kDropDistance = 160.0f; // SHOULD_DROP_BODY; PickupBody's reach too.
    static constexpr float kThrowPower = 0.007f;   // tzimisce_throw_power,
    static constexpr float kThrowHds = 0.0008f;    // tzimisce_throw_hds,
    static constexpr float kThrowPosY = -80.0f; // tzimisce_throw_pos_y (HasThrowLOS's start, to the right).
    static constexpr float kThrowMaxSpeed = 1000.0f;
    static constexpr float kThrowCone = 20.0f;  // Degrees off its facing it throws, at most.
    static constexpr float kThrowTurn = 200.0f; // ThrowStartTurn's yaw speed (20), degrees a second.
    static constexpr float kEyeHeight = 100.0f; // Its model's eye position.
    static constexpr float kShun = 20.0f;       // A body it failed to reach, passed over this long.
    static constexpr float kKillReach = 150.0f; // Its death removes the ragdolls this near.
    // What is in its way, pushed aside (FindObstruction, PushObstruction):
    // tzimisce_obstruction_lookahead, _scalar, _z.


    // Where its box fits nearest a place it goes to (OpenBL's).
    static formats::Vec3 room_near(const sim::World& world, sim::EntityId id, const formats::Vec3& goal);

  private:
    struct Creation {
        State state = State::Idle;
        Sched sched = Sched::None;
        int step = 0;
        float until = 0;
        bool done = false;           // The last schedule ran to its end (COND_SCHEDULE_DONE).
        bool interrupt_time = false; // Its last schedule was cut short by COND_INTERRUPT_TIME.
        float interrupt_at = -1;     // TASK_SET_INTERRUPT_TIME's moment.
        bool enemy = false;          // The player is its enemy.
        bool provoked = false;
        bool sees = false;
        bool new_enemy = false; // This think.
        bool lost = false;      // COND_LOST_ENEMY.
        float lost_at = -1;
        formats::Vec3 known{};                       // Where it thinks the player is.
        // The player's velocity when last seen (AI_EnemyInfo +0x18: zero
        // when only heard), for the directed chase.
        formats::Vec3 known_velocity{};
        std::optional<formats::Vec3> unreachable_at; // The player's place when no way led there,
        float unreachable_until = 0;                 // remembered until then.
        float last_news = 0; // When it last saw or heard anything (OpenBL's alert timeout).
        std::uint32_t hits = 0;
        float health_seen = 0;                 // Its Health stat (damage taken) as last looked at.
        bool hurt = false, hurt_heavy = false; // This think.
        double heard_at = -1;
        bool heard = false; // This think: a noise.
        formats::Vec3 heard_from{};
        float next_think = 0;
        float pounce_check = 0;
        bool can_pounce = false;
        bool made_hunt_path = false; // NPCFlag MADE_HUNT_PATH.
        std::optional<formats::Vec3> goal;
        float turn_yaw = 0;
        float moved_at = 0; // When its walk last got on.
        formats::Vec3 moved_from{};
        NpcWalk walk;
        std::optional<formats::Vec3> roomy_for; // The place it goes to, and where its box
        formats::Vec3 roomy{};                  // fits nearest it (room_near).
        MeleeMoves moves;
        bool moves_read = false;
        MeleeFighter fighter;
        bool dead_seen = false;
        // The bodies.
        sim::EntityId pickup = sim::kNoEntity; // m_hPickupTarget.
        int grab_bone = 0;
        formats::Vec3 pickup_at{}; // The grab bone's place (m_vecPickupTargetPos).
        bool finding = false, carrying = false, just_found = false, did_fake = false;
        float body_timer = 0; // When it must throw what it carries.
        int shunned_find = 0; // Schedules to go before it looks for a body again.
        float shunned_reset = 0;
        std::map<sim::EntityId, float> shunned;                           // Bodies passed over, until when.
        bool should_drop = false, throw_los = false, force_throw = false; // This think.
        bool cut_by_attack = false; // The last schedule was cut short by an attack it can make.
        float fail_at = 0;          // FACE_THROW_TARGET's second.
        // Where it stood at its last think (its velocity: OpenBL's, for
        // CBaseAnimating::GetVelocity).
        std::optional<formats::Vec3> last_at;
        float last_at_time = 0;
    };

    // Each think, before its AI (its RunAI, 0x103bdef0): the physics prop in
    // its way, pushed aside.
    void push_obstruction(sim::World& world, sim::EntityId id, Creation& c, float time);

    // GatherConditions and SelectIdealState, each think.
    void gather(sim::World& world, sim::Player& player, sim::EntityId id, Creation& c, float time);
    std::optional<State> ideal_state(sim::World& world, const sim::Player& player, sim::EntityId id,
                                     Creation& c, float time);
    // Whether the schedule under way is cut short by what it now knows.
    bool interrupted(sim::World& world, const sim::Player& player, sim::EntityId id, Creation& c, float time);
    // SelectSchedule, and the schedule's start.
    void choose(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Creation& c,
                float time, std::mt19937& rng);
    Sched select(sim::World& world, const sim::Player& player, sim::EntityId id, Creation& c, float time,
                 std::mt19937& rng);
    Sched select_combat(sim::World& world, const sim::Player& player, sim::EntityId id, Creation& c,
                        float time, std::mt19937& rng);
    void begin(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Creation& c,
               Sched s, float time, std::mt19937& rng);
    // A task failed: its schedule's fail schedule.
    void fail(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Creation& c,
              float time, std::mt19937& rng);
    void run(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Creation& c,
             float time, float dt, std::mt19937& rng, std::vector<NpcBlow>& blows);
    // The swing (TASK_MELEE_ATTACK1): the troika's choice of attack; false if none fits.
    bool swing(sim::World& world, NpcActions& actions, const sim::Player& player, sim::EntityId id,
               Creation& c, float time, std::mt19937& rng);
    // The attack under way: its root motion, its strikes on the player.
    void strike(sim::World& world, const sim::Player& player, sim::EntityId id, Creation& c, float time,
                float dt, std::vector<NpcBlow>& blows);
    // A walk toward `goal` this step: true there, false on the way, nullopt no way (or stuck).
    std::optional<bool> walk(sim::World& world, NpcActions& actions, sim::EntityId id, Creation& c,
                             const formats::Vec3& goal, bool run, float reach, float time, float dt);
    void sound(sim::World& world, sim::EntityId id, std::string_view group);
    void event(sim::World& world, sim::EntityId id, Creation& c, std::int32_t number,
               const sim::Player& player, float time, std::mt19937& rng);
    void die(sim::World& world, NpcActions& actions, sim::EntityId id, Creation& c);
    void ensure_moves(const sim::Entity& e, Creation& c);
    const MeleeAttack* pick_attack(const sim::World& world, sim::EntityId id, Creation& c,
                                   const sim::Entity& e, const formats::Vec3& target,
                                   std::mt19937& rng) const;
    bool can_attack(const sim::World& world, sim::EntityId id, Creation& c, const sim::Player& player) const;
    bool can_pounce(const sim::World& world, sim::EntityId id, const Creation& c,
                    const sim::Player& player) const;
    bool unreachable(const Creation& c, const sim::Player& player) const;
    // COND_TOO_FAR_FOR_MELEE.
    bool too_far(const sim::World& world, sim::EntityId id, const Creation& c) const;
    std::optional<formats::Vec3> find_cover(const sim::World& world, sim::EntityId id,
                                            const sim::Player& player) const;
    std::optional<formats::Vec3> patrol_point(const sim::World& world, sim::EntityId id,
                                              const formats::Vec3& around, std::mt19937& rng) const;
    void say(const sim::World& world, sim::EntityId id, std::string_view what);
    // MeleeAttackChoice as it is called: the choice, and the body search allowed again.
    Sched attack_choice(sim::World& world, const sim::Player& player, sim::EntityId id, Creation& c,
                        std::mt19937& rng);
    // COND_TOO_CLOSE_TO_ATTACK (the melee weapon's condition, 0x103ea7e0).
    bool too_close(const sim::World& world, sim::EntityId id, Creation& c, const sim::Player& player) const;
    // The bodies: SelectFindBodySchedule (0x103bc4e0), FindBody with
    // ChooseGrabBone (0x103be3d0), HasThrowLOS (0x103be630),
    // FacingThrowTarget (0x103be8e0), the lead (0x102c36d0), the pickup, the
    // throw, the drop.
    std::optional<Sched> select_find_body(sim::World& world, const sim::Player& player, sim::EntityId id,
                                          Creation& c, float time, std::mt19937& rng);
    bool find_body(const sim::World& world, sim::EntityId id, Creation& c, float time) const;
    const Body* body(sim::EntityId id) const;
    bool throw_los(const sim::World& world, sim::EntityId id, const sim::Player& player) const;
    formats::Vec3 lead(const Creation& c, const sim::Player& player) const;
    bool facing_throw_target(const sim::World& world, sim::EntityId id, const Creation& c,
                             const sim::Player& player) const;
    void pick_up(sim::World& world, sim::EntityId id, Creation& c, float time, std::mt19937& rng);
    void throw_body(sim::World& world, sim::EntityId id, Creation& c, const sim::Player& player);
    void drop_body(sim::World& world, sim::EntityId id, Creation& c);
    // Its activities while it carries a body (NPC_EarlyTranslateActivity,
    // 0x103bde40: the light carry, always).
    static std::string_view idle_activity(const Creation& c);

    const vfs::GameFileSystem& files_;
    std::optional<NavGraph> graph_;
    std::size_t counted_ = 0;
    std::map<sim::EntityId, Creation> creations_;
    std::optional<sim::MeleeWeapon> weapon_;
    std::string weapon_item_;
    std::vector<std::string> log_;
    std::vector<Body> bodies_;
    std::vector<BodyEvent> body_events_;
};

} // namespace openbl::game
