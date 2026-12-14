#pragma once

// The Chang brothers' own moves (sp_giovanni_5; docs/scripting/chang_brothers.md),
// as vampire.dll's CNPC_VChangBros picks and runs them: the teleport, the
// super jump, the jump to a ledge to throw an energy ball from, and the
// united attack at the arena's centre. Between them the brothers fight as
// any NPC does (game::NpcCombat), which leaves them alone while busy() says
// so.

#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace openbl::game {

class ChangBrothers {
public:
    // A new map.
    void reset();

    // The brothers that fight the player, to `time`.
    void update(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, float time, float dt,
                std::mt19937& rng);
    // His SelectSchedule (0x1036b250) at the end of a melee schedule
    // (NpcCombat::set_chooser), before the melee's own choice: true if he
    // begins a move of his own (the united attack, the jump attack, the
    // teleport, the super jump), which busy() then says.
    bool choose(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                sim::EntityId id, float time);

    // In one of its moves: nothing else moves, turns or animates it.
    bool busy(sim::EntityId id) const;
    // A particle effect to play: where, or on whom (chang_teleport_in_emitter
    // where a brother vanishes, chang_blast_emitter at the arena's centre).
    struct Effect {
        std::string name;
        formats::Vec3 at{};
        float seconds = 2.0f;
    };
    std::vector<Effect> take_effects() { return std::exchange(effects_, {}); }
    // "ChangBrosBlade teleports", "the brothers' united attack hits you".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }
    // The united attack's blast catching the player (its dice, its knockback).
    std::vector<NpcBlow> take_blows() { return std::exchange(blows_, {}); }

    // The arena's sectors about its centre (GetSector, 0x1036e580): 1 and 2
    // the pit (the floor within 370 units; 1 within the square root of 270,
    // the original comparing a squared distance with 270), 3 the gallery
    // (200 units up or more, within 525), 4 outside; 0 with no centre.
    static int sector(const std::optional<formats::Vec3>& centre, const formats::Vec3& p);
    // A super jump's rise above where it starts (SetupSuperJump, 0x1036e160):
    // 150 on the level (ends within 40 units of height), else 50 over the
    // higher end.
    static float jump_apex(float from_z, float to_z);
    // How far `p` is from the line from `a` to `b`, over the ground.
    static float distance_to_line(const formats::Vec3& p, const formats::Vec3& a, const formats::Vec3& b);

    // The figures read from vampire.dll.
    static constexpr float kJumpPause = 16.0f;        // Between jump attacks, after a landing on the gallery.
    static constexpr float kFacedAlone = 7.0f;        // Faced by the player this long, a brother alone teleports;
    static constexpr float kFacedTogether = 21.0f;    // with both alive.
    static constexpr float kTeleportDamage = 0.1f;    // Or having lost this much of its health since the last.
    static constexpr float kUnitedPause = 30.0f;      // Between united attacks.
    static constexpr float kUnitedDamage = 0.5f;      // Once either has lost this much.
    static constexpr float kUnitedHold = 4.0f;        // From its start to the blast.
    static constexpr float kUnitedRadius = 1000.0f;   // The blast's reach from the centre.
    static constexpr int kUnitedDice = 40;            // npctemplate012's SpecialMoveADamage.
    static constexpr float kNodeClear = 100.0f;       // A node this near the player, or the brother, is not taken.
    static constexpr float kVanished = 1.2f, kVanishedEmergency = 0.2f; // Seconds gone in a teleport.
    static constexpr float kCharge = 1.5f;            // The ball's charge on the ledge.
    static constexpr float kGravity = 800.0f;         // OpenBL's, for the jump's arc.

private:
    enum class Phase {
        Normal, TeleportPre, Vanished, TeleportPost, JumpTurn, Jump, Land, Charge, Release, UnitedPre, UnitedIdle,
        UnitedPost
    };
    enum class Plan { None, Teleport, United, SuperJump, Ledge };
    struct Brother {
        sim::EntityId id = sim::kNoEntity;
        int index = 0; // 0: the blade's; 1: the claw's.
        std::string suffix;
        Phase phase = Phase::Normal;
        Plan plan = Plan::None;
        float phase_end = 0;
        bool emergency = false;
        bool waiting = false; // Vanished, for the other to be ready for the united attack.
        float waited_since = 0;
        formats::Vec3 target{}, last_target{1e9f, 1e9f, 1e9f};
        formats::Vec3 jump_from{};
        float jump_started = 0, jump_seconds = 0, apex = 0;
        float faced_since = 0;
        float damage_at_teleport = 0;
        float last_jump = 0, last_united = 0, united_until = 0;
        bool thrown = false;
        bool fresh = false; // A move of his has just ended: he chooses again wherever he is.
    };
    void find(sim::World& world);
    Brother* other(const Brother& b);
    // The teleport's node (SelectTeleportNode, 0x1036cce0): the nearest to
    // the player that is clear, one in the player's sector before any other.
    std::optional<formats::Vec3> teleport_node(sim::World& world, const Brother& b, const formats::Vec3& player) const;
    // The ledge to throw from (SelectLedgeNode, 0x1036cfa0): the farthest
    // from the brother a jump can reach.
    std::optional<formats::Vec3> ledge_node(sim::World& world, const Brother& b, const formats::Vec3& player) const;
    bool node_clear(sim::World& world, const Brother& b, const formats::Vec3& node) const;
    // CheckJumpPathToHintNode (0x1036df50).
    bool can_jump(sim::World& world, const Brother& b, const formats::Vec3& node, const formats::Vec3& player) const;
    void begin_teleport(sim::World& world, NpcActions& actions, Brother& b, Plan plan, bool emergency, float time,
                        std::string_view why = {});
    void begin_jump(sim::World& world, Brother& b, Plan plan, const formats::Vec3& node);
    // COND_ENEMY_UNREACHABLE (IsUnreachable, 0x1036e6f0): one in the pit,
    // the other on the gallery.
    bool unreachable(const formats::Vec3& at, const formats::Vec3& player) const;
    // SelectSchedule's own moves, in its order: true if one began.
    // `blocked`: the melee's choice was the teleport past his brother.
    bool select(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                Brother& b, float time, bool blocked);
    void run(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, Brother& b, float time,
             float dt, std::mt19937& rng);
    void say(const sim::World& world, const Brother& b, std::string_view what);

    bool looked_ = false;
    std::vector<Brother> brothers_;
    std::optional<formats::Vec3> centre_;
    std::vector<formats::Vec3> teleports_, ledges_, bases_; // The arena's nodes, by kind.
    std::vector<Effect> effects_;
    std::vector<std::string> log_;
    std::vector<NpcBlow> blows_;
};

} // namespace openbl::game
