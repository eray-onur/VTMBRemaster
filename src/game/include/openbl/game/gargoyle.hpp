#pragma once

// The Gargoyle's fight (npc_VGargoyle, hw_chinese_1;
// docs/scripting/gargoyle.md), as vampire.dll's CNPC_VGargoyle has it. Once
// he hates the player (his dialogue, or any hurt) he fights as any NPC does
// (game::NpcCombat), with fists only his template gives him; an enemy he
// has no way to, he brings down: he walks to the nearest thing named
// "pillar" (the theatre's balcony, a section at a time) and smashes it.
// What stands in his way he walks through: a fixture breaks, a loose prop
// is pushed aside. His footfalls shake the ground
// (sim::play_npc_footstep). The blow that would kill
// him begins his death, at whose end he bursts into pieces of stone.

#include "openbl/game/melee.hpp"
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

class Gargoyle {
public:
    explicit Gargoyle(const vfs::GameFileSystem& files) : files_(files) {}

    // A new map; its node graph for his hull (none: the melee's is used).
    void reset(std::string_view map);
    void reset(std::optional<NavGraph> graph = std::nullopt);

    // Moves him on to `time`. Returns the blows the smashing of a pillar
    // lands on his enemy.
    // `taken`: an NPC something else has now (a script, a power).
    std::vector<NpcBlow> update(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                                float time, float dt,
                                const std::function<bool(sim::EntityId)>& taken = {});
    // His SelectSchedule at the end of a melee schedule
    // (NpcCombat::set_chooser): true if he goes for a pillar.
    bool choose(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, sim::EntityId id,
                float time);
    // In one of his own schedules: going for a pillar, or dying.
    bool busy(sim::EntityId id) const;
    // A blow of damage `bits` that would knock him back does not: half of
    // them, all of a shotgun's shots, and any as he dies (Knockback,
    // 0x10378d30). Asked once a blow. (*OpenBL's:* a shotgun's own shot is
    // meant; the original asks before the damage, so it goes by the last
    // damage before it.)
    bool refuses_knockback(const sim::World& world, sim::EntityId id, int bits, std::mt19937& rng) const;
    // Knocked back: what he was doing is over.
    void interrupt(sim::EntityId id);

    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    // His schedules (SCHED_VGARGOYLE_*), and the melee's (None).
    enum class Sched {
        None,
        FindPillar,
        RepeatFindPillar,
        Death,
        Knocked // OpenBL's: a knockback playing out.
    };
    Sched schedule(sim::EntityId id) const;
    // The pillar he goes for (kNoEntity: none).
    sim::EntityId pillar(sim::EntityId id) const;

    // FindPillar (0x10378ec0): the thing named "pillar" nearest to `from`
    // (his enemy, not him); kNoEntity: none left.
    static sim::EntityId find_pillar(const sim::World& world, const formats::Vec3& from);

    // vampire.dll's figures.
    static constexpr float kThink = 0.1f;
    static constexpr float kPillarReach = 40.0f; // TASK_SET_TOLERANCE_DISTANCE.
    static constexpr float kTouchDamage = 10.0f; // A touched pillar's, a club's (0x1037a270).
    // OpenBL's.
    static constexpr float kTouch = 2.0f;           // How near his hull a pillar is touched.
    static constexpr float kStuck = 2.0f;           // Seconds a walk gets nowhere: it fails.
    static constexpr float kUnreachableLook = 1.0f; // Seconds between looks for a way to the enemy.
    static constexpr float kDeathFor = 5.5f;        // His death, should his model have none.

private:
    struct Monster {
        bool active = false;
        Sched sched = Sched::None;
        int step = 0;
        float until = 0;
        NpcWalk walk;
        float last_move = 0;
        formats::Vec3 last_at{};
        sim::EntityId pillar = sim::kNoEntity; // m_hPillarTarget (+0x667c).
        std::optional<formats::Vec3> stand;    // Where he stands to smash it.
        // What he knows of the enemy.
        Foe enemy;
        bool has_enemy = false, unreachable = false;
        bool missed = false; // No way at the last look.
        formats::Vec3 known{};
        float next_think = 0, next_reach_look = 0;
        formats::Vec3 pushed_from{};
        float pushed_at = -1;
        float combat_attack = -1e9f;
        std::uint32_t hits = 0; // The blows he had taken at the last step.
        MeleeMoves moves;
        MeleeFighter fighter;
    };

    void find(sim::World& world, NpcActions& actions);
    void activate(sim::World& world, NpcCombat& combat, sim::EntityId id, Monster& m);
    void look(sim::World& world, NpcCombat& combat, const sim::Player& player, sim::EntityId id, Monster& m, float time);
    // SelectSchedule (0x103788d0), in combat: a pillar, or the melee's own.
    bool select(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m, float time);
    // Where his way to a pillar ends: within kPillarReach of it, on the
    // line to it from where he is or from the node nearest it that has one,
    // with nothing between but the pillar itself.
    std::optional<formats::Vec3> stand_by(const sim::World& world, const NpcCombat& combat, sim::EntityId id,
                                          sim::EntityId pillar) const;
    void begin(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m, Sched s,
               float time);
    void finish(sim::World& world, NpcActions& actions, Monster& m, sim::EntityId id);
    void run(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m, float time,
             float dt, std::vector<NpcBlow>& blows);
    void event(sim::World& world, sim::EntityId id, std::int32_t number);
    // What he walks into: a fixture broken, a loose prop pushed aside, a
    // pillar he touches hurt (0x10378b80, 0x10379b40, 0x1037a270).
    void obstructions(sim::World& world, sim::EntityId id, const formats::Vec3& velocity);
    void exert(sim::World& world, sim::EntityId id);
    void say(const sim::World& world, sim::EntityId id, std::string_view what);

    const vfs::GameFileSystem& files_;
    std::optional<NavGraph> graph_;
    std::size_t counted_ = 0; // Entities looked at.
    std::map<sim::EntityId, Monster> monsters_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
