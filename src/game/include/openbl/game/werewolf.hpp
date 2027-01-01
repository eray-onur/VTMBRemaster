#pragma once

// The werewolf (npc_VWerewolf, sp_observatory_2; docs/scripting/werewolf.md),
// as vampire.dll's CNPC_VWerewolf runs it. It hunts the player from the
// moment it is unhidden (the player is always its enemy, and it always
// "sees" them), running by the node graph's links for its own hull, and
// strikes with its attacks (the troika melee's choice), never dodging,
// blocking or flinching. Where it cannot reach the player it uses the map's
// hints (info_node_werewolf_hint): it smashes through a door or wall and
// squeezes through the opening, jumps onto or off the telescope platform,
// breaks the stairs under the player, and at the telescope doors reaches in
// at a player on the platform, where closing the doors on it crushes it.
// Unseen by the player for 4 s and far enough off, it teleports out (hides)
// and in again 2 s later at a hint near the player, by hints the level
// hard-codes for a player hiding in the bathroom, the station or on the
// platform; unseen for 3 s and over 800 units off, it retreats.
//
// Unlike the original's, it can be hurt and killed: CNPC_VWerewolf::NPCInit
// sets m_takedamage to DAMAGE_EVENTS_ONLY (0x103cafb5) and its TraceAttack
// zeroes every blow's and shot's damage (0x103ccc63); OpenBL does neither.
// Dying, by damage or the crush, it plays the crush's finale (death_finale),
// firing OnBeginCrushAnimation, then OnFinishCrushAnimation as it ends, and
// lies in play_dead for good. (The original's crush fires those; a health
// death is OpenBL's, and fires them too: the cable car comes, the countdown
// stops, the award is paid.)

#include "openbl/game/melee.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/werewolf.hpp"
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

class Werewolf {
public:
    explicit Werewolf(const vfs::GameFileSystem& files) : files_(files) {}

    // A new map: its node graph for the werewolf's hull (12), the links it walks.
    void reset(std::string_view map);
    void reset(std::optional<NavGraph> graph);

    // Moves the werewolves on to `time`. `taken`: something outranks its
    // own doings (a script). `player_open`: they may be attacked, not just
    // knocked back (NpcCombat::player_open). Returns the blows landing on
    // the player.
    std::vector<NpcBlow> update(sim::World& world, NpcActions& actions, sim::Player& player, float time, float dt,
                                std::mt19937& rng, const std::function<bool(sim::EntityId)>& taken,
                                bool player_open = true);

    enum class Doing {
        None,
        Hunt,        // The troika melee: running at the player, striking.
        Attack,      // Its claws, or the step back (ACT_STEPBACK), a blow too.
        RunToHint,   // RUN_TO_SPECIAL_MOVEMENT, DO_JUMP_HINT's run, the others'.
        SpecialMove, // DO_SPECIAL_MOVEMENT: a hint's move, and those it chains to.
        Jump,        // DO_JUMP_HINT's jump.
        Break,       // PLAYER_ON_BREAKABLE: breaking the stairs.
        DeathHint,   // DO_DEATH_HINT: reaching in at the telescope doors.
        ObsDoor,     // DO_OBS_DOOR_HINT: out through the telescope doors.
        RunToTeleport, // RUN_TO_TELEPORT: off to a random node until unseen.
        Out,         // Teleported out (hidden): DO_TELEPORT's wait and search.
        Finale,
        Dead,
    };
    Doing doing(sim::EntityId id) const {
        const auto it = wolves_.find(id);
        return it == wolves_.end() ? Doing::None : it->second.doing;
    }
    // It has the werewolf (always, once it is out): nothing else moves it.
    bool driving(sim::EntityId id) const;
    bool fighting_anyone() const;
    // The hint whose OnAnimEvent its animation event 1003 fires (its move
    // hint, else its break hint); kNoEntity if none (HandleAnimEvent,
    // 0x103d88e0; its teleport hint comes first there).
    sim::EntityId event_hint(sim::EntityId id) const;
    // The hint it goes to or acts at now; kNoEntity if none.
    sim::EntityId move_hint(sim::EntityId id) const;
    // The sound its animation event 2101 plays, by what it is doing
    // (0x103d8df0); empty if none.
    std::string event_sound(const sim::World& world, sim::EntityId id, std::mt19937& rng) const;
    // Its claws' dice (item_w_werewolf_attacks), for the blows.
    const sim::MeleeWeapon* weapon() const { return weapon_ ? &*weapon_ : nullptr; }
    const NavGraph* graph() const { return graph_ ? &*graph_ : nullptr; }
    // "werewolf smashes door_b_1_breakthrough".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    // Whether the telescope doors are open enough to reach through (0x103d1e50):
    // open (2), or moving (1, 3) with the two panels' centres more than
    // 135 units apart; closed (0), no.
    static bool doors_open_enough(const sim::World& world, int door_state);

    static constexpr float kThink = 0.1f;
    static constexpr std::size_t kHull = 12; // WEREWOLF_HULL in the node graphs.
    // How near the player its run at them ends: just inside where it is too
    // close and steps back (its hull's half-diagonal, 56.6, the player's,
    // 22.6, and 1).
    static constexpr float kTooClose = 80.2f;
    // No melee across the platform's step (GatherAttackConditions, 0x103d02b0).
    static constexpr float kPlatformStep = 40.0f;
    static constexpr float kFastBreakChance = 40.0f; // werewolf_fastbreak_chance: the quick squeezes.
    static constexpr float kHintLock = 3.0f;          // A hint used is not used again for 3 s,
    static constexpr float kJumpLock = 15.0f;         // a jump or fence leap for 15.
    static constexpr float kGravity = 800.0f;         // sv_gravity, for its jumps.
    static constexpr float kTeleportOutTime = 4.0f;   // werewolf_teleport_out_time: unseen this long,
    static constexpr float kTeleportMinDistance = 100.0f; // and this far past the hulls' radii,
    static constexpr float kTeleportInTime = 2.0f;    // werewolf_teleport_in_time: out this long first.
    static constexpr float kForceTeleportInTime = 25.0f; // werewolf_force_teleport_in_time.
    static constexpr float kPursuitDistance = 800.0f; // werewolf_pursuit_distance,
    static constexpr float kPursuitUnseen = 3.0f;     // werewolf_pursuit_unseen_time.
    static constexpr float kTeleportLock = 5.0f;      // FINISH_TELEPORT locks its hint.
    // The searches: at most this often, this many ways looked for in each
    // (FindMoveHint 0x103d2a10, FindRandomMoveHint 0x103d14f0,
    // FindTeleportHint 0x103d3c20), and how far off a hint may be.
    static constexpr float kMoveSearch = 0.5f, kRandomSearch = 0.25f, kTeleportSearch = 0.15f;
    static constexpr int kMoveWays = 15, kRandomWays = 5, kTeleportWays = 10;
    static constexpr float kMoveHintReach = 2500.0f, kRandomHintReach = 1500.0f;
    static constexpr float kSmashUnseen = 2.0f; // Unseen no longer than this, it smashes in at random.
    static constexpr float kRunOver = 20.0f;    // UpdateFakeHull's damage, at most once a second,
    static constexpr float kFakeHull = 1.25f;   // its box this many times its small hull.
    // Whether the player could see the werewolf standing at `feet`
    // (EnemyCouldSeeHull, 0x10366510): from their eyes a clear line to its
    // hull's middle, its low corner or its high one, each within their view
    // cone (60 degrees either side) unless `any_way`. Glass and grates hide
    // nothing.
    static bool player_sees(const sim::World& world, const sim::Player& player, const formats::Vec3& feet,
                            bool any_way);
    // The way it faces at a hint (GetForwardYawForHint, 0x103d7210; the map's
    // own yaw counts at the stairs and the death hint alone): from the hint to
    // where it leads. From a side of an opening, the way the front squeeze to the
    // same place goes (GetForwardHintForHint, 0x103d7090), a quarter turn off it.
    static float hint_yaw(const sim::World& world, const sim::WerewolfHint& h);
    // Where a sequence that carries the body in its bones alone has taken it
    // at `cycle`: where `feet`, facing `yaw`, would stand for the body to be
    // there (MatchOriginAnglesToAnimation, 0x1008eec0, by Bip01).
    struct Stand {
        formats::Vec3 feet{};
        float yaw = 0;
        formats::Vec3 bone{}; // Its Bip01.
    };
    static std::optional<Stand> stand_at(const formats::MdlFile& file, std::size_t sequence, float cycle,
                                         const formats::Vec3& feet, float yaw);
    // How near a hint its run ends before it snaps to it (its
    // TASK_SET_TOLERANCE_DISTANCE: the two hulls' half-diagonals and 5).
    static constexpr float kHintTolerance = 84.2f;

private:
    struct Wolf {
        Doing doing = Doing::None;
        int phase = 0;
        float next_think = 0;
        float until = 0;
        float finale_end = 0;
        std::string activity; // What it plays now, for its sounds and the trap.
        // The move it plays whose travel is in the bones, from where and when.
        NpcActions::FoundSequence move;
        float move_start = 0;
        std::optional<formats::Vec3> body; // Where that had it last (+0x66dc).
        float ran_over = -10;              // When it last ran the player over (+0x66f4).
        sim::EntityId move_hint = sim::kNoEntity;
        sim::EntityId break_hint = sim::kNoEntity;
        sim::EntityId going_to = sim::kNoEntity; // The hint its run is to.
        sim::EntityId move_cursor = sim::kNoEntity;     // +0x66b8: where the search for a hint goes on from,
        sim::EntityId teleport_cursor = sim::kNoEntity; // +0x66ac: the teleport's.
        float next_move_search = 0, next_random_search = 0, next_teleport_search = 0;
        std::optional<std::int32_t> zone; // +0x670c: the graph's zone it last went off at random in.
        std::map<sim::EntityId, float> lately; // Hints used lately (0x10366400), until when.
        bool unreachable = false; // ENEMY_UNREACHABLE.
        bool special = false;     // CAN_SPECIAL_MOVE.
        bool too_close = false;   // TOO_CLOSE_TO_ATTACK.
        bool pursue = true;       // ShouldPursueEnemy.
        const MeleeAttack* attack = nullptr; // CAN_MELEE_ATTACK: the one it would make.
        float last_seen = -1;   // +0x66ec: when the player last could see it.
        bool out = false;       // Teleported out.
        float out_at = 0;       // m_flTimeTeleportedOut.
        bool arriving = false;  // Its move is a teleport's (its hint used for 5 s).
        bool can_teleport = false;
        std::optional<formats::Vec3> run_goal; // RUN_TO_TELEPORT's random node.
        // A jump: from, to, its apex over the higher end, and its times.
        formats::Vec3 jump_from{}, jump_to{};
        float jump_apex = 0, jump_start = 0, jump_end = 0;
        NpcWalk walk;
        MeleeMoves moves;
        bool moves_read = false;
        MeleeFighter fighter;
    };
    // The map as one werewolf sees it at a think.
    struct Scene {
        sim::World& world;
        NpcActions& actions;
        const sim::Player& player;
        sim::EntityId id;
        std::uint32_t zones;
        int doors; // The telescope doors' state.
        float time;
        std::mt19937& rng;
    };
    void read_moves(Wolf& w, const sim::Entity& e);
    const MeleeAttack* pick_attack(const sim::World& world, sim::EntityId id, const Wolf& w, const sim::Entity& e,
                                   const formats::Vec3& target, std::mt19937& rng);
    // The strikes of what it plays now, on the player.
    void strike(sim::World& world, sim::EntityId id, Wolf& w, const sim::Player& player, float time,
                std::vector<NpcBlow>& blows);
    // Its death told to the map (an OnBegin- or OnFinishCrushAnimation).
    static void tell_death(sim::World& world, sim::Entity& e, std::string_view output, sim::EntityId activator);
    void begin_finale(sim::World& world, NpcActions& actions, sim::EntityId id, Wolf& w, float time);
    void say(const sim::Entity& e, std::string_view what);

    // Plays `activity`, a move that carries it in its bones, where it stands
    // (its blows with it); its length, nothing if it has none.
    std::optional<float> play_move(const Scene& s, Wolf& w, const std::string& activity);
    // Where that has its body now; nothing without one.
    std::optional<Stand> body_now(const sim::World& world, sim::EntityId id, const Wolf& w, float time) const;
    // The move over: it stands where the move left its body.
    void snap(const Scene& s, Wolf& w);
    // UpdateFakeHull (0x103d93b0): its body running into the player.
    void run_over(sim::World& world, sim::EntityId id, Wolf& w, const sim::Player& player, float time,
                  std::vector<NpcBlow>& blows);
    // CheckStuck (0x103cb920); `may_leave`: it may teleport out of there.
    // Whether it did.
    bool check_stuck(const Scene& s, Wolf& w, bool may_leave);

    // Hints.
    // Where it takes the player to be.
    static formats::Vec3 enemy_at(const Scene& s, sim::EntityId break_hint);
    bool has_path(const sim::World& world, sim::EntityId id, const formats::Vec3& from, const formats::Vec3& to) const;
    static void use_lately(Wolf& w, sim::EntityId hint, float until, float time);
    // Whether the hard-coded routes make it take `h`, whatever else there is.
    bool imperative_move(const Scene& s, const sim::WerewolfHint& h) const;
    bool imperative_random(const Scene& s, const sim::WerewolfHint& h) const;
    bool imperative_teleport(const Scene& s, const sim::WerewolfHint& h) const;
    bool valid_move(const Scene& s, const Wolf& w, const sim::WerewolfHint& h) const;
    bool valid_random(const Scene& s, const Wolf& w, const sim::WerewolfHint& h) const;
    bool valid_teleport(const Scene& s, const sim::WerewolfHint& h) const;
    // The searches: whether one is found (held as its move hint).
    bool check_all_moves(const Scene& s, Wolf& w);
    bool check_all_random(const Scene& s, Wolf& w);
    bool find_move(const Scene& s, Wolf& w);
    bool find_random(const Scene& s, Wolf& w);
    sim::EntityId find_teleport(const Scene& s, Wolf& w);
    // Starts the hint's own move where it stands (SetHintActivity: snapped
    // to the hint, then its activity); false if it has none.
    bool start_hint_move(const Scene& s, Wolf& w, sim::WerewolfHint& h);
    // Its hint move done: on through the hint it opens, else finished.
    void after_hint_move(const Scene& s, Wolf& w);
    void finish_special_move(const Scene& s, Wolf& w, float lock);
    void task_failed(const Scene& s, Wolf& w);
    // GatherConditions, SelectIdealState and SelectSchedule.
    void gather(const Scene& s, Wolf& w);
    void select(const Scene& s, Wolf& w);
    void go_to_hint(const Scene& s, Wolf& w);
    void teleport_out(const Scene& s, Wolf& w);
    void init_hint_groups(sim::World& world);
    bool groups_done_ = false;
    bool player_open_ = true;
    // What has_path found this update, for a hull so wide.
    struct Ways {
        float wide = 0;
        NavGraph::NearNodes near;
        std::map<std::pair<formats::Vec3, formats::Vec3>, bool> known;
    };
    mutable Ways ways_;

    const vfs::GameFileSystem& files_;
    std::optional<NavGraph> graph_;
    std::map<sim::EntityId, Wolf> wolves_;
    std::optional<sim::MeleeWeapon> weapon_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
