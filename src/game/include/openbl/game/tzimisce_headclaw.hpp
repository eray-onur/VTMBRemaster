#pragma once

// The second Tzimisce creation (npc_VTzimisceHeadClaw: the Hollywood warrens
// and la_bradbury_2; docs/scripting/tzimisce.md#the-second-creation), as
// vampire.dll's CNPC_VTzimisceHeadClaw picks its schedules (SelectSchedule
// 0x103c1610) among the troika AI's (its melee and ranged selectors,
// 0x102b6c30 and 0x102b7fc0) and its own three. It carries two weapons: its
// head (item_w_tzimisce2_head), a gun whose bolt slows the player it hits,
// and its claw (item_w_tzimisce2_claw). With the head out it shoots, or
// walks at the player; a hit from 240 units off or farther makes it charge;
// near, it takes out its claw and swings, and goes back to the head when
// the player gets away, out of sight or out of reach.
//
// Nothing else fights for it: game::NpcCombat and game::NpcReactions leave
// the class alone.

#include "openbl/game/melee.hpp"
#include "openbl/game/melee_places.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

class TzimisceHeadClaw {
  public:
    explicit TzimisceHeadClaw(const vfs::GameFileSystem& files) : files_(files) {}

    // A new map (or a game loaded): its node graph for the creature's hull
    // (11), the links it walks.
    void reset(std::string_view map);
    void reset(std::optional<NavGraph> graph);

    // Moves the creatures and their bolts on to `time`. `taken`: something
    // outranks its own doings (a script, a discipline). Returns the blows
    // landing on the player: its claw's swings, the charge, its bolts.
    std::vector<NpcBlow> update(sim::World& world, NpcActions& actions, sim::Player& player, float time,
                                float dt, std::mt19937& rng, const std::function<bool(sim::EntityId)>& taken);

    // The player struck it: the player is its enemy from now on.
    void provoke(sim::EntityId id);
    // A blow knocked it back (NpcActions::react): what it was doing is cut
    // short, and it picks anew once the reaction is over.
    void interrupt(sim::EntityId id);
    // Its swings under way told to `combat` (NpcCombat::note_swing), which
    // counts the blows struck at it.
    void note_swings(NpcCombat& combat, float time) const;
    // It has the creature: nothing else moves, turns or animates it.
    bool driving(sim::EntityId id) const;
    // It fights the player (the combat music).
    bool fighting(sim::EntityId id) const;
    bool fighting_anyone() const;
    // The dice of what struck: its head's while the head is out (a bolt, the
    // charge), its claw's otherwise; and the item.
    const sim::MeleeWeapon* weapon(sim::EntityId id) const;
    std::string item(sim::EntityId id) const;
    const std::string& head_item() const { return head_item_; }
    const sim::MeleeWeapon* head() const { return head_ ? &*head_ : nullptr; }
    const sim::MeleeWeapon* claw() const { return claw_ ? &*claw_ : nullptr; }
    const NavGraph* graph() const { return graph_ ? &*graph_ : nullptr; }
    // The melee's places it shares (NpcCombat's round the player); none
    // given, its own.
    void set_places(MeleePlaces* places) { shared_places_ = places; }
    // While the player's Celerity is 3 or more its bolts fly slower: their
    // speed divided by `divisor` (NpcCombat::set_slow_bullets; 0: none).
    void set_slow_bullets(float divisor) { slow_bullets_ = divisor; }
    // "headclaw fires its head".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    // A bolt in flight (CVampireProjectile: straight, no gravity).
    struct Bolt {
        std::uint32_t number = 0; // New for each.
        sim::EntityId attacker = sim::kNoEntity;
        formats::Vec3 position{}, direction{};
        float speed = 0, left = 0;
    };
    const std::vector<Bolt>& bolts() const { return bolts_; }
    // Where its bolts met the world: their impacts and holes.
    std::vector<NpcCombat::WorldHit> take_world_hits() { return std::exchange(world_hits_, {}); }
    // The creatures whose slow is on the player now (each its own particle
    // on the player's spine and on the screen, OnProjectileImpact).
    std::vector<sim::EntityId> slowing() const;

    // Its NPC states (m_NPCState).
    enum class State { Idle, Alert, Combat };
    // Its schedules (SCHED_TROIKA_* as its TranslateSchedule has them, and
    // its own SCHED_TZIMISCEHEADCLAW_*).
    enum class Sched {
        None,
        IdleStand,
        AlertFace,
        Charge,              // SCHED_TZIMISCEHEADCLAW_CHARGE.
        MeleeAdvance,        // Walks at the player 2 to 3 s.
        MeleeAttack1,        // Faces the player, then swings.
        Swing,               // SCHED_TROIKA_MELEE_ATTACK1_SWING.
        StandStill,          // SCHED_TROIKA_MELEE_IDLE_STAND_STILL.
        SwitchToRanged,      // The head out, then a wait.
        SwitchToMelee,       // The claw out.
        AdvanceForMelee,     // The claw out, then up to the player.
        WaitForMelee,        // No place in the melee: it waits.
        WaitForMeleeAdvance, // SCHED_TZIMISCEHEADCLAW_WAIT_FOR_MELEE_ADVANCE.
        Cheer,               // SCHED_TROIKA_WAIT_FOR_MELEE_CHEER_ND.
        RangeAttack,         // SCHED_TROIKA_FORCED_RANGE_ATTACK1: a shot of its head.
        ChaseEnemy,
        ChaseLkp, // To where it last saw the player, and waits there.
        ChaseFailed,
        WaitForOccluded, // SCHED_TROIKA_WAIT_FOR_OCCLUDED_ENEMY: waits, looks about, steps back.
        FakeReload,      // SCHED_TROIKA_HIDE_AND_FAKE_RELOAD1: runs to cover from the player.
        FakeReload2,     // SCHED_TROIKA_HIDE_AND_FAKE_RELOAD2: faces them and reloads (ACT_RELOAD_FAST).
        BackAway,        // SCHED_TROIKA_BACK_AWAY_FROM_ENEMY: faces the player, then walks away from them.
        RunAway,         // SCHED_TROIKA_RUN_AWAY_FROM_ENEMY: to a node away from them.
        Standoff,        // SCHED_TROIKA_STANDOFF: stands facing them 2 s.
        WaitLook,        // SCHED_TROIKA_WAIT_FOR_OCCLUDED_ENEMY_LOOK: looks about, facing where they were.
        // SCHED_TROIKA_MOVE_FOR_CLEAR_SHOT_NOEX: its circling is ACT_IDLE
        // (its StartTask), so it idles a think and chooses again.
        MoveForClearShot,
        // SCHED_TROIKA_CHASE_ENEMY_SQUAD: out of its sight while its squad
        // sees the player, at them (docs/scripting/squads.md).
        ChaseSquad,
    };
    State state(sim::EntityId id) const;
    Sched schedule(sim::EntityId id) const;
    // Whether its claw is out (else its head).
    bool claw_out(sim::EntityId id) const;
    // Its shots until a fake reload (-1: not one of them); set, for tests.
    int shots_to_reload(sim::EntityId id) const;
    void set_shots_to_reload(sim::EntityId id, int shots);
    // Its head's next shot not before `time` (tests: COND_WAITING_ATTACK_TIME).
    void set_next_shot(sim::EntityId id, float time);

    // The ranged selector's choice with the head out (0x102b7fc0, as it
    // goes for this creature): its place in the melee kept, the claw; the
    // player within 100 units (and a place to be had), the claw; its shots
    // spent, a fake reload; within 150 (the head's least range), the step
    // back's test (0x102b7f40, `step_roll` under 75: its model has no
    // ACT_WALKB, which the test lets by), else a quarter of the time (`roll`)
    // the claw and up to the player, else the shot. The step back's shot is
    // the shot for this creature (its TranslateSchedule). While `waiting`
    // for its next shot (COND_WAITING_ATTACK_TIME), within 150 it backs away
    // if the test passes, else the claw if a place is to be had, else it
    // runs away. Unseen, after them (out of reach too, a wait); farther than
    // 1024, after them; else a shot. `place`: whether a place in the melee
    // is to be had (EnterMelee takes it). `reload`: its shots before a fake
    // reload are spent (the reload check, 0x102b8620).
    // `extended`: COND_EXTENDED_BLOCKED_BY_FRIEND, an NPC in its line of
    // fire 2.5 s on (after the occluded choice, before the far one: it
    // moves for a clear shot). Blocked at all counts as `waiting`.
    // `squad_sees`: COND_SQUAD_SEE_ENEMY, its squad seeing the player: the
    // occluded choice runs at them rather than to where it last saw them.
    static Sched ranged_choice(bool in_melee, float distance, bool occluded, bool unreachable, int roll,
                               bool place, bool reload = false, bool waiting = false, int step_roll = 99,
                               bool extended = false, bool squad_sees = false);

    // vampire.dll's figures.
    static constexpr float kThink = 0.1f;
    static constexpr float kCombatMove = 100.0f; // debug_melee_advance_combatmove_dist.
    static constexpr float kTooCloseForRanged = 100.0f;
    static constexpr float kHeadMin = 150.0f, kHeadMax = 1024.0f; // The head's ranges.
    // An NPC in its line of fire blocks its shots this long after it was
    // last there (COND_WEAPON_BLOCKED_BY_FRIEND), and blocked this long
    // without a break it is COND_EXTENDED_BLOCKED_BY_FRIEND (0x1026dfd0).
    static constexpr float kBlockedHold = 1.5f, kBlockedExtended = 2.5f;
    static constexpr float kChargeDistance = 240.0f; // A hit from this far off or farther: the charge.
    static constexpr float kAdvanceTolerance = 24.0f;
    static constexpr float kAbove = 64.0f;          // The player higher than this, 3 to 4 s: the head.
    static constexpr float kSlow = 500.0f;          // Encumbrance its hit adds (BeginSlowEntity).
    static constexpr float kBoltSpeed = 1150.0f;    // projectile_velocity.
    static constexpr float kBoltSpread = 0.026148f; // A shot's spread, each way.
    static constexpr float kFireRate = 0.25f;       // The head's Attack_Rate.
    static constexpr float kEyeHeight = 65.0f;      // Its model's eye position.
    // OpenBL's.
    static constexpr float kMuzzle = 56.0f; // Its shots leave this high (NpcCombat's).
    static constexpr float kFreeKnowledge =
        2.5f;                                // NpcCombat's: the player's true place this long after sight,
    static constexpr float kDiscard = 60.0f; // and given up (COND_LOST_ENEMY) after this long unseen.
    static constexpr float kHeavyDamage = 20.0f;      // A blow of this much is COND_HEAVY_DAMAGE.
    static constexpr float kStuck = 3.0f;             // A walk that gets nowhere this long fails.
    static constexpr float kCoverReach = 1024.0f;     // CoverRadius (0x101a6c20): cover this near.
    static constexpr float kBackAwayNode = 64.0f;     // FIND_BACKAWAY_FROM_SAVEPOSITION's distance.
    // A step back without ACT_WALKB: units walked a second of it (*inferred*).
    static constexpr float kStepBackPace = 40.0f;
    static constexpr float kUnreachableMove = 120.0f; // Unreachable until the player moves this far,
    static constexpr float kUnreachableTime = 3.0f;   // or for this long (RememberUnreachable).
    static constexpr float kBoltReach = 4096.0f;      // A bolt flies this far at most.

  private:
    struct Creature {
        State state = State::Idle;
        Sched sched = Sched::None;
        int step = 0;
        float until = 0;
        bool done = false;
        float interrupt_at = -1;     // TASK_SET_INTERRUPT_TIME's moment.
        bool interrupt_time = false; // COND_INTERRUPT_TIME.
        bool enemy = false, provoked = false, sees = false, new_enemy = false, lost = false;
        bool squad_sees = false; // COND_SQUAD_SEE_ENEMY.
        float lost_at = -1;
        formats::Vec3 known{};
        std::optional<formats::Vec3> unreachable_at; // The player's place when no way led there,
        float unreachable_until = 0;                 // remembered until then.
        float last_news = -1;
        std::uint32_t hits = 0;
        float health_seen = 0;
        bool hurt = false, hurt_heavy = false;
        // Its line of fire (the head's WeaponLOSCondition, 0x1024f3d0):
        // blocked by an NPC until then, and since then without a break
        // (-1: not).
        float blocked_until = -1, blocked_extended_at = -1;
        bool blocked = false, extended_blocked = false;
        double heard_at = -1;
        bool heard = false;
        formats::Vec3 heard_from{};
        float next_think = 0;
        bool claw = false;          // Its active weapon is the claw (else the head).
        bool in_melee = false;      // It holds a place in the melee.
        float above_at = -1;        // When the player above it has been so too long.
        bool should_charge = false; // COND_SHOULD_CHARGE.
        float next_fire = 0;        // The head's next shot may be from here (its next[0]).
        float slowed_expire = 0;    // m_flSlowedExpire: its slow on the player ends; 0, none.
        sim::SoundId affected = 0;  // Sluge_Affected, stopped as the slow ends.
        bool knocked = false;
        bool fired = false; // This attack's shot is away.
        float turn_yaw = 0;
        float reach = 0; // The walk's tolerance.
        float moved_at = 0;
        formats::Vec3 moved_from{};
        NpcWalk walk;
        MeleeMoves moves;
        bool moves_read = false;
        MeleeFighter fighter;
        bool dead_seen = false;
        // Its shots until a fake reload (m_iFakeReloadCount, +0x65f0): its
        // template's NpcFakeReloadCountMin to Max, one off each shot
        // (FireBullets, 0x10268919).
        int fake_reload_count = 0;
        std::optional<formats::Vec3> cover; // Where its fake reload, or its failed chase, runs to.
        // The player's velocity when last seen (AI_EnemyInfo +0x18: zero
        // when only heard), for the directed chase.
        formats::Vec3 known_velocity{};
        std::optional<formats::Vec3> away; // Where it backs or runs away to; the hunt's point.
    };

    void gather(sim::World& world, sim::Player& player, sim::EntityId id, Creature& c, float time);
    std::optional<State> ideal_state(sim::World& world, const sim::Player& player, sim::EntityId id,
                                     Creature& c, float time);
    bool interrupted(sim::World& world, const sim::Player& player, sim::EntityId id, Creature& c, float time);
    void choose(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Creature& c,
                float time, std::mt19937& rng);
    Sched select(sim::World& world, const sim::Player& player, sim::EntityId id, Creature& c, float time,
                 std::mt19937& rng);
    Sched select_melee(sim::World& world, const sim::Player& player, sim::EntityId id, Creature& c,
                       float time, std::mt19937& rng);
    void begin(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Creature& c,
               Sched s, float time, std::mt19937& rng);
    void fail(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Creature& c,
              float time, std::mt19937& rng);
    void run(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Creature& c,
             float time, float dt, std::mt19937& rng, std::vector<NpcBlow>& blows);
    std::optional<bool> walk(sim::World& world, NpcActions& actions, sim::EntityId id, Creature& c,
                             const formats::Vec3& goal, float reach, float time, float dt);
    bool swing(sim::World& world, NpcActions& actions, const sim::Player& player, sim::EntityId id,
               Creature& c, float time, std::mt19937& rng);
    void strike(sim::World& world, const sim::Player& player, sim::EntityId id, Creature& c, float time,
                float dt, std::vector<NpcBlow>& blows);
    void fire(sim::World& world, const sim::Player& player, sim::EntityId id, Creature& c, float time,
              std::mt19937& rng);
    void fly(sim::World& world, sim::Player& player, float time, float dt, std::mt19937& rng,
             std::vector<NpcBlow>& blows);
    // OnProjectileImpact (0x103c1d80): the player hit by `id`'s bolt.
    void impact(sim::World& world, sim::Player& player, sim::EntityId id, float time, std::mt19937& rng);
    // ClearSlow (0x103c2230): its slow ends at its time, or `force`d.
    void clear_slow(sim::World& world, sim::Player& player, Creature& c, float time, bool force);
    void event(sim::World& world, sim::EntityId id, Creature& c, std::int32_t number,
               const sim::Player& player, float time, std::mt19937& rng);
    void die(sim::World& world, sim::Player& player, sim::EntityId id, Creature& c, float time);
    void ensure_moves(const sim::Entity& e, Creature& c);
    const MeleeAttack* pick_attack(const sim::World& world, sim::EntityId id, Creature& c,
                                   const sim::Entity& e, const formats::Vec3& target,
                                   std::mt19937& rng) const;
    // COND_CAN_MELEE_ATTACK1 (the claw out) and COND_CAN_RANGE_ATTACK1 (the head).
    bool can_melee(const sim::World& world, sim::EntityId id, Creature& c, const sim::Player& player) const;
    bool can_range(const sim::World& world, sim::EntityId id, const Creature& c, float time) const;
    bool unreachable(const Creature& c, const sim::Player& player) const;
    float claw_reach(const Creature& c) const;
    // COND_TOO_FAR_FOR_MELEE (in the melee only), COND_TOO_CLOSE_TO_ATTACK
    // and COND_TOO_FAR_TO_ATTACK (by the weapon out).
    bool too_far_for_melee(const sim::World& world, sim::EntityId id, const Creature& c) const;
    bool too_close_to_attack(const sim::World& world, sim::EntityId id, const Creature& c) const;
    bool too_far_to_attack(const sim::World& world, sim::EntityId id, const Creature& c) const;
    // The melee manager: EnterMelee (0x103c19e0), LeaveMelee (0x103c1ad0),
    // MustLeaveMelee (0x103c1b10).
    MeleePlaces& places() { return shared_places_ ? *shared_places_ : own_places_; }
    bool enter_melee(sim::World& world, const sim::Player& player, sim::EntityId id, Creature& c);
    void leave_melee(sim::EntityId id, Creature& c);
    bool must_leave_melee(const sim::World& world, sim::EntityId id, Creature& c);
    float distance_to(const sim::World& world, sim::EntityId id, const formats::Vec3& to) const;
    void say(const sim::World& world, sim::EntityId id, std::string_view what);

    const vfs::GameFileSystem& files_;
    std::optional<NavGraph> graph_;
    std::size_t counted_ = 0;
    bool fresh_ = true; // No update since the reset.
    std::map<sim::EntityId, Creature> creatures_;
    std::optional<sim::MeleeWeapon> head_, claw_;
    std::string head_item_, claw_item_;
    std::vector<Bolt> bolts_;
    std::uint32_t bolt_number_ = 0;
    std::vector<NpcCombat::WorldHit> world_hits_;
    float slow_bullets_ = 0;
    MeleePlaces* shared_places_ = nullptr;
    MeleePlaces own_places_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
