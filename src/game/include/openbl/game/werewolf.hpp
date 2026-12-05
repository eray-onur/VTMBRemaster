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
    // own doings (a script). Returns the blows landing on the player.
    std::vector<NpcBlow> update(sim::World& world, NpcActions& actions, sim::Player& player, float time, float dt,
                                std::mt19937& rng, const std::function<bool(sim::EntityId)>& taken);

    enum class Doing {
        None,
        Hunt,        // The troika melee: running at the player, striking.
        Attack,
        Unreachable, // SCHED_VWEREWOLF_UNREACHABLE: its roar, or a sniff.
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
    // Within this of the player it steps back (COND_TOO_CLOSE_TO_ATTACK: its
    // hull's half-diagonal, 56.6, the player's, 22.6, and 1).
    static constexpr float kTooClose = 80.2f;
    // No melee across the platform's step (GatherAttackConditions, 0x103d02b0).
    static constexpr float kPlatformStep = 40.0f;
    static constexpr float kFastBreakChance = 40.0f; // werewolf_fastbreak_chance: the quick squeezes.
    static constexpr float kHintLock = 3.0f;          // A hint used is not used again for 3 s,
    static constexpr float kJumpLock = 15.0f;         // a jump or fence leap for 15.
    static constexpr float kGravity = 800.0f;         // sv_gravity, for its jumps.
    static constexpr float kTeleportOutTime = 4.0f;   // werewolf_teleport_out_time: unseen this long,
    static constexpr float kTeleportMinDistance = 179.2f; // and this far (the hulls' radii and 100),
    static constexpr float kTeleportInTime = 2.0f;    // werewolf_teleport_in_time: out this long first.
    static constexpr float kForceTeleportInTime = 25.0f; // werewolf_force_teleport_in_time.
    static constexpr float kPursuitDistance = 800.0f; // werewolf_pursuit_distance,
    static constexpr float kPursuitUnseen = 3.0f;     // werewolf_pursuit_unseen_time.
    static constexpr float kTeleportLock = 5.0f;      // FINISH_TELEPORT locks its hint.
    // Whether the player could see `point` (EnemyCouldSeeHull; OpenBL's:
    // in front of their view, within 60 degrees of it, in clear sight).
    static bool player_sees(const sim::World& world, const sim::Player& player, const formats::Vec3& point);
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
        sim::EntityId move_hint = sim::kNoEntity;
        sim::EntityId break_hint = sim::kNoEntity;
        sim::EntityId last_move_hint = sim::kNoEntity;
        std::map<sim::EntityId, float> locked; // Hints used lately, until when.
        bool unreachable = false;     // The sticky unreachable flag (+0x66a1).
        bool show_unreachable = false; // +0x66a9: the next choice plays UNREACHABLE.
        float last_seen = -1;   // +0x66ec: when the player last could see it.
        bool out = false;       // Teleported out.
        float out_at = 0;       // m_flTimeTeleportedOut.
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
    const MeleeAttack* pick_attack(const sim::World& world, sim::EntityId id, Wolf& w, const sim::Entity& e,
                                   const formats::Vec3& target, std::mt19937& rng);
    void begin_finale(sim::World& world, NpcActions& actions, sim::EntityId id, Wolf& w, float time);
    void say(const sim::Entity& e, std::string_view what);

    // Hints.
    bool has_path(const sim::World& world, sim::EntityId id, const formats::Vec3& from, const formats::Vec3& to) const;
    sim::EntityId imperative_move_hint(const sim::World& world, sim::EntityId id, std::uint32_t zones,
                                       int door_state) const;
    sim::EntityId find_move_hint(const sim::World& world, sim::EntityId id, const Wolf& w, const sim::Player& player,
                                 std::uint32_t zones, int door_state, float time) const;
    bool valid_move_hint(const sim::World& world, const Wolf& w, const sim::WerewolfHint& h, int door_state,
                         float time) const;
    // Starts the hint's own move where it stands (SetHintActivity: snapped
    // to the hint, then its activity); false if it has none.
    bool start_hint_move(sim::World& world, NpcActions& actions, sim::EntityId id, Wolf& w, sim::WerewolfHint& h,
                         float time, std::mt19937& rng);
    // Its hint move done: on through the hint it opens, else finished.
    void after_hint_move(sim::World& world, NpcActions& actions, sim::EntityId id, Wolf& w, float time,
                         std::mt19937& rng);
    void finish_special_move(sim::World& world, sim::EntityId id, Wolf& w, float time, float lock);
    void choose(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Wolf& w,
                std::uint32_t zones, float time, std::mt19937& rng);
    void teleport_out(sim::World& world, NpcActions& actions, sim::EntityId id, Wolf& w, float time);
    sim::EntityId find_teleport_hint(const sim::World& world, sim::EntityId id, const Wolf& w,
                                     const sim::Player& player, std::uint32_t zones, int door_state,
                                     float time) const;
    void init_hint_groups(sim::World& world);
    bool groups_done_ = false;

    const vfs::GameFileSystem& files_;
    std::optional<NavGraph> graph_;
    std::map<sim::EntityId, Wolf> wolves_;
    std::optional<sim::MeleeWeapon> weapon_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
