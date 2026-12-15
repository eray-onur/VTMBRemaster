#pragma once

// Ming Xiao's severed tentacles (ch_temple_4; npc_VMingXiaoTentacle,
// vampire.dll's CNPC_VMingXiaoTentacle; docs/scripting/ming_xiao.md#the-severed-tentacle):
// what each does from her Sever on. It flops where it fell for 4 s, turns
// into a grub, and the grub keeps away from the player: it runs from them
// within 256 units (EVADE), else hides behind her or waits facing them
// (HIDE, TAUNT), and scatters when she comes its way (SCATTER, her
// CoordinateTroops). Its damage makes it flinch; killed, it dies a moment
// later and she loses the tentacle for good. Its time as a grub out and her
// leave given (her RequestProxy: one proxy at a time), it rises into a proxy
// of hers where there is room for her, going first to a TransformHint that
// has it: it morphs for 4 s and she makes the proxy in its place.
//
// sim::Npc holds its state (sim::MingXiaoTentacleState) and saves it; this
// runs its schedules on it, on the simulation thread. Nothing else drives
// it: game::NpcCombat and game::NpcReactions leave the class alone.

#include "openbl/game/ming_xiao.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/ming_xiao.hpp"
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

class MingXiaoTentacle {
  public:
    explicit MingXiaoTentacle(const vfs::GameFileSystem& files) : files_(files) {}

    // A new map: its node graph for the grub's hull (17).
    void reset(std::string_view map);
    void reset(std::optional<NavGraph> graph = std::nullopt);
    // Her module: her CoordinateTroops asks this one about her severed
    // tentacles (coordinate), and her node locks keep its random ways off
    // the nodes she holds (*OpenBL's:* the original's locks are on the
    // graph's nodes, shared by every NPC; hers are the only ones OpenBL keeps).
    void link(MingXiao& ming);

    // Their schedules moved on to `time`, `dt` on from the last. `taken`:
    // something outranks their own doings (a script).
    void update(sim::World& world, NpcActions& actions, const sim::Player& player, float time, float dt,
                std::mt19937& rng, const std::function<bool(sim::EntityId)>& taken);

    // Her CoordinateTroops' look at her severed tentacle `id` (0x103998d0):
    // a grub not hiding nor scattering already, within 128 units of her and
    // ahead of her (its way from her at least 0.25 along her facing, over
    // the ground) is told to scatter from her place (0x1039ef90:
    // COND_VMING_XIAO_TENTACLE_SCATTER, centred on her).
    void coordinate(sim::World& world, sim::EntityId ming, sim::EntityId id);
    // Her Sever's handing over of her enemy (0x10397380): UpdateEnemyMemory,
    // SetEnemy and COND_NEW_ENEMY on the severed tentacle made, at their place.
    void hand_enemy(sim::EntityId id, const formats::Vec3& known);

    // It has it: nothing else moves, turns or animates it.
    bool driving(sim::EntityId id) const;
    const NavGraph* graph() const { return graph_ ? &*graph_ : nullptr; }

    // Its schedules (SCHED_VMING_XIAO_TENTACLE_*).
    enum class Sched {
        None,
        Wriggle,
        TransformToGrub,
        TransformToGrubIdle,
        StartGrub,
        GrubIdle,
        Evade,
        EvadeFailed,
        Taunt,
        Hide,
        Scatter,
        ScatterRandom,
        ScatterFailed,
        TakeHit,
        Wander,
        DelayedDie,
        ExplodeDie,
        SimpleDie,
        TransformToProxy,
        TransformToProxyPre,
        TransformToProxyFailed,
    };
    Sched schedule(sim::EntityId id) const;
    // Where it runs to now (its run's goal), if it runs.
    std::optional<formats::Vec3> goal(sim::EntityId id) const;

    // What it plays at a spot in the world (MingXiao::Effect's `at`).
    std::vector<MingXiao::Effect> take_effects() { return std::exchange(effects_, {}); }
    // "Tentacle's tentacle 2 turns into a grub", "... runs from the player".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    // vampire.dll's figures.
    static constexpr float kThink = 0.1f;
    // Each phase's time (its SelectSchedule, 0x1039de20): the flopping
    // tentacle, turning into a grub, the grub, rising into a proxy.
    static constexpr float kPhaseTimes[4] = {4.0f, 0.5f, 10.0f, 9999.0f};
    static constexpr float kEvadeReach = 256.0f; // The player this near: FLEE, EVADE.
    static constexpr float kBackAway = 512.0f;   // FindBackAwayPos's distance.
    static constexpr float kStepHeight = 9.0f;   // Its StepHeight (0x1039b050).
    static constexpr float kEvadeTolerance = 12.0f;
    static constexpr float kHideBehind = 200.0f; // FIND_HIDE_PATH: past her, away from the player.
    static constexpr float kHideJitter = 20.0f;
    static constexpr float kScatterNear = 512.0f; // FIND_SCATTER_PATH: the player within, weighed in.
    static constexpr float kRandomPath = 256.0f;  // SCATTER_RANDOM's TASK_GET_PATH_TO_RANDOM_NODE.
    static constexpr float kCoordinateReach = 128.0f, kCoordinateAhead = 0.25f;
    static constexpr int kSoundLevel = 75; // Its sounds' attenuation 0.8.
    static constexpr float kMorphTime = 4.0f; // TASK_VMING_XIAO_TENTACLE_MORPH's sweep.
    // OpenBL's (as game::MingXiao's).
    static constexpr float kFreeKnowledge = 2.5f;
    static constexpr float kDiscard = 60.0f;
    static constexpr float kStuck = 3.0f;
    static constexpr float kTolerance = 24.0f; // A run's goal reached this near (the base's default).

  private:
    struct Life {
        Sched sched = Sched::None;
        int step = 0;
        float until = 0;
        bool combat = false; // NPC_STATE_COMBAT (SelectIdealState 0x1039e310), else idle.
        bool enemy = false, sees = false, new_enemy = false, lost = false;
        float lost_at = -1;
        formats::Vec3 known{};
        std::uint32_t hits = 0;
        float next_think = 0;
        // Its conditions (GatherConditions, 0x1039ec10).
        bool flee = false, phase_expired = false;
        NpcWalk walk;
        std::optional<formats::Vec3> goal;
        float tolerance = kTolerance;
        float moved_at = 0;
        formats::Vec3 moved_from{};
        std::string activity;
        sim::SoundId flopping = 0;
        bool face = false; // TASKS_FACE_ENEMY set.
        bool dead_seen = false;
        // MORPH's start; FIND_TRANSFORM_PATH's next look (a think on).
        float morph_start = 0, next_hint = 0;
    };

    void say(const sim::World& world, sim::EntityId id, std::string_view what);
    void gather(sim::World& world, const sim::Player& player, sim::EntityId id, Life& l, float time);
    bool interrupted(const sim::MingXiaoTentacleState& t, const Life& l) const;
    Sched select(sim::World& world, sim::EntityId id, Life& l, std::mt19937& rng);
    void begin(sim::World& world, NpcActions& actions, sim::EntityId id, Life& l, Sched s, float time,
               std::mt19937& rng);
    void fail(sim::World& world, NpcActions& actions, sim::EntityId id, Life& l, float time,
              std::mt19937& rng);
    void run(sim::World& world, NpcActions& actions, const sim::Player& player, sim::EntityId id, Life& l,
             float time, float dt, std::mt19937& rng);
    // Its RunAI (0x1039e3d0): its landing heard, and its run from the
    // player re-aimed as they come.
    void run_ai(sim::World& world, sim::EntityId id, Life& l, float time, std::mt19937& rng);
    // TASK_VMING_XIAO_TENTACLE_CHANGE_MODEL and _CHANGE_PHASE.
    void change_model(sim::World& world, sim::EntityId id, int phase);
    void change_phase(sim::World& world, sim::EntityId id, Life& l, int phase);
    // Its flopping loop stopped (0x1039f310).
    void stop_flopping(sim::World& world, Life& l);
    // FindBackAwayPos (the tactical query, 0x102edae0) from `from`, then
    // FIND_EVADE_PATH's five jittered tries round the node.
    std::optional<formats::Vec3> back_away(const sim::World& world, sim::EntityId id,
                                           const formats::Vec3& from, bool jitter, std::mt19937& rng) const;
    // IsAreaClear (0x102a0fb0) for its hull at `at`.
    bool area_clear(const sim::World& world, sim::EntityId id, const formats::Vec3& at) const;
    // A run toward `goal` this step: true there, false on the way, nullopt no way (or stuck).
    std::optional<bool> run_to(sim::World& world, NpcActions& actions, sim::EntityId id, Life& l, float time,
                               float dt);
    void loop(sim::World& world, NpcActions& actions, sim::EntityId id, Life& l, std::string_view activity,
              float time);
    // Plays `activity` once; its end in `until`. False if its model has none.
    bool play(sim::World& world, NpcActions& actions, sim::EntityId id, Life& l, std::string_view activity,
              float time, std::mt19937& rng, bool hold = false);
    // TASK_DIE, TASK_DIE_IMMEDIATE: its second Event_Killed (OnSeveredTentacleDied
    // on her, then the base's: World::kill_npc).
    void die(sim::World& world, sim::EntityId id, Life& l);
    // Her RequestProxy for it (0x1039eee0, through its Ming, 0x1039ede0).
    bool request_proxy(sim::World& world, sim::EntityId id);
    // Room for her to rise at `at` (0x1039ee20): IsAreaClear for her hull
    // (MING_XIAO_HULL) twice as wide and as deep, as tall.
    bool room_to_rise(const sim::World& world, sim::EntityId id, const formats::Vec3& at) const;
    // TASK_VMING_XIAO_TENTACLE_FIND_TRANSFORM_PATH's look (RunTask 0x1039d750,
    // case 0x150): the next TransformHint (hint type 19000) from the cursor
    // all grubs share, taken if it has room and a way; none, nothing yet.
    std::optional<formats::Vec3> transform_hint(sim::World& world, sim::EntityId id);
    // TASK_VMING_XIAO_TENTACLE_MORPH (case 0x14c) this frame: true once done.
    bool morph(sim::World& world, NpcActions& actions, sim::EntityId id, const Life& l, float time);
    // TASK_VMING_XIAO_TENTACLE_SPAWN_PROXY (case 0x14e, 0x1039ef10): her
    // SpawnProxy, and it goes.
    void spawn_proxy(sim::World& world, sim::EntityId id, Life& l);
    // TASK_VMING_XIAO_TENTACLE_SCATTER_GRUBS (her 0x10397e00): her other
    // severed tentacles told to scatter from it.
    void scatter_grubs(sim::World& world, sim::EntityId id);

    const vfs::GameFileSystem& files_;
    std::optional<NavGraph> graph_;
    MingXiao* ming_ = nullptr;
    std::map<sim::EntityId, Life> lives_;
    std::map<sim::EntityId, formats::Vec3> handed_; // Her enemy handed over, not yet taken.
    // The map's hints (CAI_Hint's list: each new one put first, so the
    // map's last first), read once a map, with their types; FIND_TRANSFORM_PATH's
    // cursor in it (0x1093bd34, a static all grubs share; -1 the head).
    std::vector<std::pair<sim::EntityId, int>> hints_;
    bool hints_read_ = false;
    int hint_cursor_ = -1;
    std::vector<MingXiao::Effect> effects_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
