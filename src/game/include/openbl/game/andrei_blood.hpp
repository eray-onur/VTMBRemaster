#pragma once

// Andrei in hw_609_1, 609 King's Way (npc_VAndreiBlood;
// docs/scripting/andrei_blood.md), as vampire.dll's CNPC_VAndreiBlood runs
// him once his conversation ends: he never strikes. He vanishes and comes
// back at one of the basement's teleport nodes (info_node_bach_teleport_*),
// waits there facing the player for 5 s or a few blows, and while fewer
// than two runners are about he summons one from the flesh pile nearest
// him (sim::summon_from_fleshpile). The blow that would kill him only marks
// him dying (World::hurt_npc); his next schedule is his death, a last
// vanishing, OnDeath and gone.

#include "openbl/game/npc_actions.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <functional>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace openbl::game {

class AndreiBlood {
  public:
    explicit AndreiBlood(const vfs::GameFileSystem& files) : files_(files) {}

    // A new map.
    void reset();

    // Moves him on to `time`. `taken`: something outranks his own doings
    // (his conversation, a power holding him); `in_pvs`: whether the player
    // can see where he stands (the PVS), which ends his idle before the
    // fight (TASK_WAIT_PVS).
    void update(sim::World& world, NpcActions& actions, const sim::Player& player, float time, float dt,
                std::mt19937& rng, const std::function<bool(sim::EntityId)>& taken,
                const std::function<bool(sim::EntityId)>& in_pvs);
    // His schedules have no interrupts and his SelectSchedule offers no
    // other: nothing else fights with him, moves or turns him, or has him
    // react.
    bool busy(sim::EntityId id) const;
    // In his fight: TriggerCombat has activated him (InputTriggerCombat,
    // 0x1035dd00, which puts him in combat), so his boss bar shows
    // (docs/UI.md#boss-health-bars). NpcCombat never fights for him.
    static bool fighting(const sim::World& world, sim::EntityId id);

    // His schedules (SCHED_VANDREIBLOOD_*; Idle: SCHED_TROIKA_IDLE_DISPOSITION,
    // where Activate puts him until the player can see him).
    enum class Sched { None, Idle, WaitForActivation, WaitToTeleport, Teleport, Summon, Death };
    Sched schedule(sim::EntityId id) const;

    // His emitters, each started anew where it was (StartBloodEmitter,
    // StartSummonEmitter: a new one removes the last of its kind): the
    // vanishing's and the coming back's on his origin, the summon's on his
    // right hand.
    struct Effect {
        sim::EntityId id = sim::kNoEntity;
        std::string name;
        std::string bone; // Empty: his origin.
        bool summon = false;
    };
    std::vector<Effect> take_effects() { return std::exchange(effects_, {}); }
    // "Andrei vanishes", "Andrei summons a runner".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    // SelectTeleportNode (0x1035ddd0): of the nodes 100 units or more (3D)
    // from the player, from him and from the last he came back at, the
    // nearest the player or (`farthest`) the farthest; of equals the first.
    static std::optional<std::size_t> teleport_node(const std::vector<formats::Vec3>& nodes,
                                                    const formats::Vec3& player, const formats::Vec3& self,
                                                    const formats::Vec3& last, bool farthest);

    // vampire.dll's figures.
    static constexpr float kNodeClear = 100.0f;         // SelectTeleportNode, PositionClearForTeleport.
    static constexpr float kWait = 5.0f;                // WAIT_BEFORE_TELEPORT (0x104a6f88).
    static constexpr float kAway = 1.2f;                // SCHED_VANDREIBLOOD_TELEPORT's TASK_WAIT, hidden.
    static constexpr float kUntouchable = 0.5f;         // TELEPORT_OUT: from this cycle on (0x104a6f84).
    static constexpr int kRunnersMost = 2;              // CanSummon (0x1035e920): fewer than 2.0 alive.
    static constexpr int kHitsLeast = 2, kHitsMost = 4; // m_iHitMax: RandomInt(2, 4) at Spawn.
    static constexpr float kTrackTurn = 100.0f;         // FacePlayerAdvance: yaw speed 10 (x 10 a second).
    static constexpr float kFaceTurn = 360.0f; // TASK_FACE_PLAYER (OpenBL's, as its other NPCs turn).

  private:
    struct Blood {
        sim::EntityId id = sim::kNoEntity;
        Sched sched = Sched::None;
        int step = 0;
        float started = 0;                 // The step's.
        float length = 0;                  // Its animation's seconds.
        bool force_teleport = true;        // m_bForceTeleport (Spawn sets it).
        int hit_max = kHitsLeast;          // m_iHitMax.
        float wait_start = 0;              // m_fTeleportWaitStartTime.
        formats::Vec3 last{};              // m_vLastTeleportPosition (vec3_origin at first).
        std::optional<formats::Vec3> node; // m_pHintNode: where he comes back.
        bool shown = true;
    };
    void find(sim::World& world, std::mt19937& rng);
    void say(const sim::World& world, const Blood& b, std::string_view what);
    void voice(sim::World& world, const Blood& b, std::string_view file);
    void begin(sim::World& world, NpcActions& actions, Blood& b, Sched s, float time);
    Sched select(sim::World& world, const Blood& b) const;
    // One tick of his schedule; false once it is over (then he chooses again).
    bool run(sim::World& world, NpcActions& actions, Blood& b, const sim::Player& player, float time,
             float dt, std::mt19937& rng);
    void hide(sim::World& world, Blood& b, bool hidden);

    const vfs::GameFileSystem& files_;
    bool looked_ = false;
    std::vector<Blood> bloods_;
    std::vector<formats::Vec3> nodes_; // Hint types 17000 and 17001, as the map lists them.
    std::vector<Effect> effects_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
