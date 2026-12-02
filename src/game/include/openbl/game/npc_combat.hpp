#pragma once

// NPCs fighting the player hand to hand (docs/scripting/melee.md#npcs-fighting-back):
// an NPC holding a melee weapon its model can wield turns on the player when
// struck, or on sight when it hates the player ("player_reaction" D_HT);
// it runs at the player, stands ready within reach, turns to face them and
// swings its weapon's attacks (ACT_MELEE_ATTACK_<weapon>), whose hit
// records strike as the player's do. What a blow does is the caller's:
// the same dice as the player's blows, the other way round. Losing sight
// of the player it hunts where it last knew them, and gives up after a
// minute unseen (docs/scripting/melee.md#losing-the-player).

#include "openbl/game/melee.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <functional>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace openbl::game {

// A blow an NPC lands on the player: a melee attack's strike, or (both
// null) a shot that hits.
struct NpcBlow {
    sim::EntityId attacker = sim::kNoEntity;
    const MeleeAttack* attack = nullptr;
    const MeleeHitWindow* hit = nullptr;
};

// The weapon class NPC models name a gun's activities by
// (ACT_RANGE_ATTACK_SMITH for the .38): by the item, else its anim_prefix
// in capitals. OpenBL's table, from the activities the models have.
std::string gun_class(std::string_view item, std::string_view anim_prefix);

// Moves an NPC's body by (dx, dy) over the ground as a walking one goes:
// stepping aside from someone in the way, up steps, sliding along walls,
// down to the floor (NpcCombat's and NpcReactions' walking).
void npc_step(sim::World& world, sim::Entity& e, float dx, float dy);

class NpcCombat {
public:
    explicit NpcCombat(const vfs::GameFileSystem& files) : files_(files) {}

    // A new map: no fights, and its node graph to find the way by (none:
    // NPCs run straight at the player).
    void reset(std::optional<NavGraph> graph);

    // Whether NPC `id` can fight hand to hand: it holds a melee weapon
    // ("additionalequipment", a sim::melee_item) whose attacks
    // its model has (by the item's anim_prefix: ACT_MELEE_ATTACK_TIREIRON).
    bool armed(sim::World& world, sim::EntityId id);
    // NPC `id` fights the player from now on (struck by them), if armed.
    void provoke(sim::World& world, sim::EntityId id);
    // Engaged: it has seen the player and not given up since (hunting counts).
    bool fighting(sim::EntityId id) const;
    // Engaged but out of sight of the player: on its way to where it last
    // knew them, looking about there, or waiting there.
    bool hunting(sim::EntityId id) const;
    // What the fights did since the last call, a line each ("thug loses
    // sight of the player").
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }
    // Where a fighting NPC believes the player to be (seen, or last known),
    // and where it heads this moment (that, or a node of its way there).
    std::optional<formats::Vec3> known(sim::EntityId id) const {
        const auto it = fighters_.find(id);
        return fighting(id) ? std::optional(it->second.known) : std::nullopt;
    }
    std::optional<formats::Vec3> heading(sim::EntityId id) const {
        const auto it = fighters_.find(id);
        return fighting(id) ? std::optional(it->second.goal) : std::nullopt;
    }
    // The nodes left on its way (0: it goes straight).
    std::size_t way_left(sim::EntityId id) const {
        const auto it = fighters_.find(id);
        return it == fighters_.end() ? 0 : it->second.path.size();
    }
    // Whether any NPC alive fights the player (the schemes' combat music).
    bool fighting_anyone(sim::World& world) const;
    // NPCs something else moves or turns now (NpcReactions::handling): a
    // hater not yet fighting leaves its turning to noises to that.
    void set_handled(std::function<bool(sim::EntityId)> handled) { handled_ = std::move(handled); }

    // Moves the fights on to `time`: NPCs that hate the player and see them
    // within 512 units join; each fighting NPC not reacting to something
    // runs at the player (by the node graph's way when it cannot go
    // straight) (its weapon's run, ACT_RUN_<weapon>, at that run's
    // speed, sliding along walls and up steps), stands ready within reach
    // (ACT_READY_<weapon>) turning to face them, and attacks once it faces
    // them and has waited after its last attack. Returns the blows landing
    // on the player this step (each attack lands once).
    std::vector<NpcBlow> update(sim::World& world, NpcActions& actions, const sim::Player& player, float time,
                                std::mt19937& rng);

    // A shot flying as a projectile: a gun that fires them, or any gun's
    // while slow bullets are on (docs/scripting/disciplines.md#celerity).
    struct Bullet {
        std::uint32_t number = 0; // New for each bullet.
        sim::EntityId attacker = sim::kNoEntity;
        formats::Vec3 position{}, direction{};
        float speed = 0; // Units a second.
        float left = 0;  // How much further it flies.
        std::string particles; // Its trail (projectile_particles).
    };
    const std::vector<Bullet>& bullets() const { return bullets_; }
    // While the player's Celerity is 3 or more, others' bullets fly as
    // projectiles, their speed (projectile_velocity) divided by `divisor`
    // (vampire.dll's 1.1, 1.3, 1.5; 0x10268900); 0: they hit at once.
    void set_slow_bullets(float divisor) { slow_bullets_ = divisor; }

    // The weapon NPC `id` fights with (its dice); null if not armed.
    const sim::MeleeWeapon* weapon(sim::EntityId id) const;
    // Whether it fights with a gun (docs/scripting/melee.md#npcs-with-guns).
    bool shoots(sim::EntityId id) const;
    // Its blow was blocked: its attack is cut short for the attack's blocked
    // reaction (ACT_BLOCKED_REACTION_LEFT_<weapon>).
    void recoil(sim::World& world, NpcActions& actions, sim::EntityId id, float time);
    // Struck: its attack under way is cut short (its knockback plays).
    void interrupt(sim::EntityId id);
    // It forgets its fight and the player (Brainwipe): as if never provoked.
    void forget(sim::EntityId id) { fighters_.erase(id); }

    // How close an NPC stands to attack: its centre this far from the
    // player's.
    static constexpr float kReach = 36.0f;
    // The map's node graph (reset); null without one.
    const NavGraph* graph() const { return graph_ ? &*graph_ : nullptr; }

private:
    struct Fighter {
        bool hostile = false;
        MeleeMoves moves;
        MeleeFighter fighter;
        sim::MeleeWeapon weapon;
        std::string suffix; // The weapon in activities: TIREIRON.
        float next_attack = 0;
        float next_look = 0; // When it looks for the player again.
        std::uint32_t landed = 0; // The attack that has landed already.
        std::vector<formats::Vec3> path; // The way to the player, when not straight.
        // A gun: its activation's figures.
        bool ranged = false;
        float spread = 0;      // SpreadAngle, degrees across.
        float range = 0;       // Range, in units (OpenBL: 40 a unit of Range).
        float attack_rate = 0; // Attack_Rate.
        float npc_rate_min = 1, npc_rate_max = 2.5f, npc_rate_range = 120; // NPC_Attack_Rate_Min/Max/Base_Range.
        bool fires_projectile = false;
        float projectile_velocity = 1000;
        std::string projectile_particles;
        bool aiming = false;
        float next_plan = 0; // When it looks for the way again.
        // Its memory of the player (the original's enemy memory): where it
        // last knew them, since when it has not seen them (-1: it does),
        // and the hunt there.
        formats::Vec3 known{}, goal{};
        float lost_at = -1;
        double struck_at = -1; // World time it was last struck: it knows where from for a moment.
        enum class Hunt { None, Chase, Look, Wait } hunt = Hunt::None;
        float hunt_until = 0;
        formats::Vec3 stood{}; // Its progress: where it last moved from, and when.
        float moved_at = 0;
        formats::Vec3 planned{};              // What the way was looked for to.
        std::optional<formats::Vec3> passed;  // The way's last node passed (none: its first is ahead).
        NavGraph::Avoid avoid;                // What it found it could not walk, for a while.
        float avoid_until = 0;
    };
    Fighter* fighter(sim::World& world, sim::EntityId id);
    // Walks `e` by (dx, dy) as a hull: sliding, up steps, down to the floor.
    void walk(sim::World& world, sim::Entity& e, float dx, float dy) const { npc_step(world, e, dx, dy); }

    const vfs::GameFileSystem& files_;
    std::map<sim::EntityId, Fighter> fighters_;
    std::function<bool(sim::EntityId)> handled_;
    std::vector<Bullet> bullets_;
    std::uint32_t bullet_number_ = 0;
    float slow_bullets_ = 0;
    std::map<sim::EntityId, bool> unarmed_; // Looked at, and cannot fight.
    std::optional<float> last_;
    std::optional<NavGraph> graph_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
