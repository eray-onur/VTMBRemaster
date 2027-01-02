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
// Followers fight too (docs/scripting/followers.md#their-relationships):
// a follower hates its boss's enemies and they hate it, so a fighter's foe
// is the player or another NPC (Foe), and a blow names whom it lands on.

#include "openbl/game/melee.hpp"
#include "openbl/game/melee_places.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/game/furniture_cover.hpp"
#include "openbl/sim/cover_hint.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <functional>
#include <map>
#include <array>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace openbl::game {

// A weapon's activity as its class and the ones it falls back on name it
// (the weapon classes' activity tables: the Chang blade's on the katana's,
// then the shared one- or two-handed ones), plainest last (npc_brawl.cpp).
std::vector<std::string> activity_chain(std::string_view activity, std::string_view suffix);

// Whom a fighting NPC fights: the player, or another NPC (a follower and
// its boss's enemies). Its feet, eyes and hull, as the fight reads them.
struct Foe {
    sim::EntityId who = sim::kNoEntity;
    bool player = true;
    formats::Vec3 at{}, eyes{}, lo{}, hi{};
    formats::Vec3 lean{}; // The player leaning out (sim::Player::lean): where shots are aimed, over the feet.
    // Their middle, which shots are aimed at; low down with the player
    // ducked behind furniture (a lean down of more than 18).
    float middle() const { return 40.0f + std::min(lean[2] + 18.0f, 0.0f); }
    sim::EntityId id() const { return who; }
    const formats::Vec3& feet() const { return at; }
    const formats::Vec3& eye() const { return eyes; }
    const formats::Vec3& mins() const { return lo; }
    const formats::Vec3& maxs() const { return hi; }
    static Foe of(const sim::Player& player);
    // An NPC: its class's hull, its eyes as the senses have them
    // (sim::npc_eye: its model's eye position).
    static Foe of(const sim::World& world, const sim::Entity& npc);
};

// The kickable prop (npc_kickable) an NPC at `at` would kick at the player
// (CAI_BaseNPCTroika, 0x102b6650 and 0x102b62e0; docs/scripting/melee.md#kicking-props):
// the nearest across the ground of the physics props within 512 units across
// and 64 up or down of it, in the way to the player (the ways from the NPC
// to the prop and from the prop to the player, in the ground plane, within
// 10 degrees of each other) with a clear line from 8 units over its origin
// to the player's eyes. kNoEntity if none.
sim::EntityId kick_prop_for(const sim::World& world, sim::EntityId npc, const formats::Vec3& at, const Foe& foe);
inline sim::EntityId kick_prop_for(const sim::World& world, sim::EntityId npc, const formats::Vec3& at,
                                   const sim::Player& player) {
    return kick_prop_for(world, npc, at, Foe::of(player));
}
// The kick (KickObject, 0x102b6890): the prop flies at the player's feet
// raised 16 units, the way turned to within 20 degrees of the kicker's
// facing, at its mass times 100 (at most 1000) units a second plus 150 up,
// no longer turning.
void kick_prop(sim::World& world, const sim::Entity& kicker, sim::EntityId prop, const formats::Vec3& target);

// A blow an NPC lands on the player: a melee attack's strike, or (both
// null) a shot that hits, or (both null, `blast` set) an energy ball's
// detonation catching them: its dice damage (the ball item's Dmg).
struct NpcBlow {
    sim::EntityId attacker = sim::kNoEntity;
    const MeleeAttack* attack = nullptr;
    const MeleeHitWindow* hit = nullptr;
    std::optional<sim::DiceDamage> blast;
    // A shot's line through the player's box (from the muzzle on past them,
    // or a bullet's last stretch): the player's hitboxes it meets decide it.
    std::optional<std::array<formats::Vec3, 2>> shot;
    // Whom it lands on: kNoEntity the player, else an NPC (a follower's
    // fight, docs/scripting/followers.md#their-relationships).
    sim::EntityId victim = sim::kNoEntity;
    // A volley's other pellets through the box (a shotgun's Ammo_Fired 8),
    // and what each line counts for: one over the pellets fired (the
    // damage's multiplier is that times the lines that strike;
    // sim::ranged_damage).
    std::vector<std::array<formats::Vec3, 2>> pellets;
    float share = 1.0f;
    float flown = 0.0f; // How far a bullet had come before that stretch (sim::DamageRange).
    // A shot that struck someone it was not fired at, in its way: it makes
    // no enemy of them unless they hate the shooter (struck).
    bool stray = false;
    // A blast's knockback, which it always gives the player (a boss's
    // CausePlayerAOEDamage, 0x103c7230): their activity; empty, none.
    std::string knockback;
    // Whole points of DMG_CRUSH rather than dice, with that knockback: the
    // werewolf running into the player on its way through a hint
    // (CNPC_VWerewolf::UpdateFakeHull, 0x103d93b0). 0: none.
    float points = 0.0f;
    // Where a blast went off, if it throws the player away from there and
    // not from the attacker (Bach's grenades).
    std::optional<formats::Vec3> blast_at;
};

// The seconds from an NPC's shot to its next (vampire.dll 0x102c5570, asked
// at 0x102a33b0): its gun's Attack_Rate, and what `pause`, drawn from
// NPC_Attack_Rate_Min to _Max, is over it times the square root of the
// distance over NPC_Attack_Rate_Base_Range.
float npc_shot_pause(float attack_rate, float pause, float distance, float base_range);
// *OpenBL's:* a swing of Zygaena's lands one blow: seconds after one before
// another can. Both stretches of his claw strike an enemy he stands against,
// some 40 points, and he stands there now.
constexpr float kZygaenaBlowApart = 0.6f;

// A boss's blast catching the player, its centre at `centre` and their
// feet at `feet`, facing `facing` (CausePlayerAOEDamage, 0x103c7230:
// Andrei's charge, the Chang brothers' united attack): the boss's
// template's SpecialMoveADamage (`fallback` without one) as lethal dice of
// DMG_BLAST, with no falloff and no wall in the way, and the knockback it
// always gives them.
NpcBlow boss_blast(const sim::World& world, sim::EntityId boss, const formats::Vec3& centre, const formats::Vec3& feet,
                   float facing, int fallback);
// That knockback (the classify, 0x10344dd0), by the side the blast comes
// from as the player faces `player_yaw`: from their left,
// ACT_KNOCKBACK_BIGUPPERCUTRIGHT; from their right, _BIGUPPERCUTLEFT; else
// (in front or behind) ACT_KNOCKBACK_BIGUPPERCUT.
std::string blast_knockback(const formats::Vec3& player, float player_yaw, const formats::Vec3& centre);

// An energy ball touching something at `at` breaks the nearest of the Chang
// brothers' reliefs (the ball's touch, 0x103f00c0, and its search,
// 0x103f0200): of the solid entities named changcoffin* (any case) whose
// bounds meet the 80 units round it, the one whose origin is nearest takes
// one of relief_damaged.mdl, _damaged2 and _damaged3 at random, and no more
// damage, so no ball finds it again (*OpenBL's:* known by that model; the
// original clears its m_takedamage). The relief broken, if any.
sim::EntityId break_relief(sim::World& world, const formats::Vec3& at, std::mt19937& rng);

// The weapon class NPC models name a gun's activities by
// (ACT_RANGE_ATTACK_SMITH for the .38): by the item, else its anim_prefix
// in capitals. OpenBL's table, from the activities the models have.
std::string gun_class(std::string_view item, std::string_view anim_prefix);

// Whether a projectile weapon's projectile stays where it hits
// (docs/scripting/melee.md#stuck-projectiles): one whose item says so, and
// *OpenBL's* every one fired alone, the crossbows' bolts. Not a volley's
// pellets (mods' dragon's breath: 16 or 18 a shot, each burning for as long
// as it stays): they go as they hit, as the original's.
inline bool projectile_stays(bool item_sticks, int pellets) {
    return item_sticks || pellets <= 1;
}

// Shots between an NPC's fake reloads (the reroll, 0x102c54c0: RandomInt of
// its template's NpcFakeReloadCountMin and Max, read at 0x101d439a with 8
// and the min as the defaults).
int fake_reload_count(const sim::World& world, std::string_view stat_template, std::mt19937& rng);

// What a gunman does with the player out of sight, by its map keys
// percent_occluded_wait, _cover, _walk, _flank and _chase
// (docs/scripting/melee.md#out-of-sight-out-of-reach): the troika Spawn's
// cumulative thresholds of a roll of 0 to 99 (0x102990f3), each share over
// their sum. Shares adding to nothing (the keys not given) are the
// defaults, 10, 30, 10, 20 and 30: thresholds 10, 40, 50 and 70.
std::array<int, 4> occluded_thresholds(int wait, int cover, int walk, int flank, int chase);

// The weapon class a gun's activity falls back on when the model lacks the
// gun's own: the pistols' PISTOL, the long guns' TWOHANDED (the guns'
// second activity tables in vampire.dll: the .38's, Glock's, Anaconda's and
// Desert Eagle's PISTOL; the Ithaca's, Remingtons', Steyr's, super
// shotgun's and crossbows' TWOHANDED). Empty for the others.
std::string_view gun_family(std::string_view gun_class);
// A gun's activity as the NPC models may have it: the gun's class's, its
// family's, then the plain one (ACT_CROUCH_SMITH, _PISTOL, ACT_CROUCH).
std::vector<std::string> gun_activity(std::string_view activity, std::string_view gun_class);

// Taking cover (docs/scripting/melee.md#taking-cover): whether `hint` is
// cover for NPC `npc` (of hint groups `groups`, its feet at `at`, its gun
// reaching `range`) from an enemy with feet at `enemy` and eyes at
// `enemy_eye`, as vampire.dll's FValidateHintType (0x10295c20) and cover
// test (0x10296c40) have it. The hint enabled and of one of the NPC's
// groups, within 64 units up or down of it; the enemy dist_min to dist_max
// (and the gun's range) from the hint across the ground, within its cone
// (a corner's not too near its facing); a hint the NPC does not hold yet
// on its side of the enemy (the ways from the enemy to the NPC and to the
// hint at least 0.2 alike); and, with `line`, a clear line from `floor`
// (the hint on the floor) at the NPC's full height to the enemy's eyes
// (the search's m_bForceCoverLOSCheck, 0x102968f0). `current`: the hint
// it holds; `entrenched` (stay_entrenched): that one is good whatever the
// enemy does.
bool cover_hint_valid(const sim::World& world, sim::EntityId npc, std::uint32_t groups, const formats::Vec3& at,
                      float range, const sim::CoverHint& hint, const formats::Vec3& floor, const formats::Vec3& enemy,
                      const formats::Vec3& enemy_eye, bool current, bool entrenched, bool line);
// A kick hint (info_node_kick_over) a gunman with allow_kick_hint_use may
// go to (FValidateHintType's kick test, 0x10295ed0): a group in common, not
// disabled; the enemy across the ground within its distances (64 units
// more either way for the hint it holds, `current`); in front of it within
// its angle range; the NPC within 512 units of it (but for the one it
// holds); the enemy's eyes in sight from `floor` at the NPC's full height.
bool kick_hint_valid(const sim::World& world, sim::EntityId npc, std::uint32_t groups, const formats::Vec3& at,
                     const sim::CoverHint& hint, const formats::Vec3& floor, const formats::Vec3& enemy,
                     const formats::Vec3& enemy_eye, bool current);
// Where an NPC stands at a hint (TASK_SNAP_TO_HINT, 0x102b6120): on its
// floor; at a corner 1.4 times the hull's half width off it, 45 degrees
// right of its facing when it leans out to the left, left when right.
formats::Vec3 cover_stand(const sim::CoverHint& hint, const formats::Vec3& floor, bool lean_left);

// The height of an NPC at `to`, whose hull a sweep a little off the ground
// has brought there from where it stands, `from`: on the ground there, up to
// a step lower (one that stood on none, in the air, no lower than it was).
// With nothing it can stand on there, the height it had.
float grounded_height(const sim::World& world, const sim::Entity& e, const formats::Vec3& from,
                      const formats::Vec3& to);

// Moves an NPC's body by (dx, dy) over the ground as a walking one goes:
// stepping aside from someone in the way, up steps, sliding along walls,
// down to the floor (NpcCombat's and NpcReactions' walking). Without
// aside, it stops where it meets an NPC or the player (an attack's own
// movement: Source's AutoMovement stops at whoever it meets). `pass`: the
// side it goes round them by, kept by its walker from step to step.
void npc_step(sim::World& world, sim::Entity& e, float dx, float dy, bool aside = true, NpcPass* pass = nullptr);

// Where along `dir` (a unit vector) from `from`, within `length`, the
// segment enters the box [lo, hi]; nothing if it misses (a projectile
// meeting the player's box).
std::optional<float> line_box(const formats::Vec3& from, const formats::Vec3& dir, float length,
                              const formats::Vec3& lo, const formats::Vec3& hi);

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
    // NPC `id` fights the player from now on (struck by them), if armed;
    // not a follower of theirs (a follower never turns on its boss).
    void provoke(sim::World& world, sim::EntityId id);
    // NPC `id` fights `by` from now on (struck by it), if armed: the
    // player's provoke when `by` is the player; never its boss.
    void provoke(sim::World& world, sim::EntityId id, sim::EntityId by);
    // NPC `id` struck by `by`: it fights them if it hates them, and only
    // then. A blow makes no enemy of anyone (the original's BestEnemy,
    // 0x102743c0, takes those its relationship says to hate or fear): the
    // crime it is does (sim::Reactions), or the map's OnDamaged with a
    // SetRelationship, or what it felt before
    // (docs/scripting/reactions.md#struck).
    void struck(sim::World& world, sim::EntityId id, sim::EntityId by) {
        if (hates(world, id, by)) {
            provoke(world, id, by);
        }
    }
    // Whom it fights: an NPC, or kNoEntity for the player (or no one).
    sim::EntityId foe(sim::EntityId id) const {
        const auto it = fighters_.find(id);
        return it == fighters_.end() ? sim::kNoEntity : it->second.foe;
    }
    // The followers' relationships (docs/scripting/followers.md#their-relationships,
    // IRelationType 0x10299da0), between characters (the player among
    // them). A follower likes its boss; it hates whoever hates its boss or
    // fights it, and whomever an NPC boss fights; others hate the followers
    // of those they hate. Beyond that an NPC hates the player when its
    // player_reaction is D_HT or the player struck it, and the one it fights.
    bool hates(const sim::World& world, sim::EntityId a, sim::EntityId b) const;
    bool hates_player(const sim::World& world, sim::EntityId id) const;
    // How many times it has turned on an enemy (m_iEnemySightings): the more,
    // the likelier it looks around when idle.
    int enemy_sightings(sim::EntityId id) const {
        const auto it = sightings_.find(id);
        return it == sightings_.end() ? 0 : it->second;
    }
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
    // Whether one of those sees whom it fights (OpenBL's Hunted Music).
    bool seeing_anyone(sim::World& world) const;
    // *OpenBL's:* fighter `id` begins no attack for `seconds` from `time`: it
    // falters under the player's Presence (DisciplineVictims::falter).
    void falter(sim::EntityId id, float time, float seconds);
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
        sim::EntityId victim = sim::kNoEntity; // Whom it was fired at (kNoEntity: the player).
        float share = 1.0f; // One over its volley's pellets (FireBullets' projectiles).
        std::string model;  // What is drawn of it (projectile_model: bullet01.mdl unless the gun says).
        bool stays = false; // Where it hits (projectile_stays; not a bullet Celerity slowed).
        float flown = 0; // How far it has come.
        bool through_shield = false; // It has gone through what the player holds up.
    };
    const std::vector<Bullet>& bullets() const { return bullets_; }
    // Whether a friend in its line of fire has NPC `id` hold it now
    // (docs/scripting/melee.md#a-friend-in-the-way), and whether it goes
    // round for a clear shot.
    bool holds_fire(sim::EntityId id, float time) const {
        const auto it = fighters_.find(id);
        return it != fighters_.end() && time < it->second.line.blocked_until;
    }
    bool moves_for_shot(sim::EntityId id, float time) const {
        const auto it = fighters_.find(id);
        return it != fighters_.end() && holds_fire(id, time) && time < it->second.line.move_until;
    }
    // While the player's Celerity is 3 or more, others' bullets fly as
    // projectiles, their speed (projectile_velocity) divided by `divisor`
    // (vampire.dll's 1.1, 1.3, 1.5; 0x10268900), and so do the projectile
    // weapons' (crossbows, throwing stars); 0: bullets hit at once.
    void set_slow_bullets(float divisor) { slow_bullets_ = divisor; }

    // The weapon NPC `id` fights with (its dice); null if not armed.
    const sim::MeleeWeapon* weapon(sim::EntityId id) const;
    // How an item's activities are named ("item_w_knife": KNIFE, a gun its
    // class: GLOCK, SUBMACHINEGUN); empty for what is no weapon.
    static std::string weapon_suffix(const sim::Rules& rules, std::string_view item);
    // Whether it fights with a gun (docs/scripting/melee.md#npcs-with-guns).
    bool shoots(sim::EntityId id) const;
    // A gunman's shots to its next fake reload (-1: none drawn yet), and
    // the rounds in its gun (-1: no gunman).
    int shots_to_fake_reload(sim::EntityId id) const;
    void set_shots_to_fake_reload(sim::EntityId id, int shots);
    int rounds(sim::EntityId id) const;
    // A gunman's cover (docs/scripting/melee.md#taking-cover): the hint it
    // holds (kNoEntity: none), whether it has got there, and whether it is
    // out of it now (aiming or firing) rather than hidden.
    sim::EntityId cover_hint(sim::EntityId id) const;
    bool in_cover(sim::EntityId id) const;
    bool out_of_cover(sim::EntityId id) const;
    // Whether the player holds a gun: the original asks it of the enemy's
    // weapon. Against one who does not, a gunman in cover stays out of it
    // and keeps firing (SCHED_TROIKA_TAKE_COVER_HINT_VS_MELEE).
    void set_player_gun(bool gun) { player_gun_ = gun; }
    // The cover's figures (vampire.dll's) and OpenBL's own.
    static constexpr float kCoverSearch = 1024.0f; // The hints looked at are within this (0x101a6c20).
    static constexpr float kCoverHeight = 64.0f;   // Up or down of the NPC (0x10296c40).
    static constexpr float kCoverSide = 0.2f;      // "Projection (%.2f) < 0.2".
    static constexpr int kMaxPeeks = 4;            // m_iPeekOutCount: peeks before it gives the hint up.
    static constexpr float kCoverLock = 60.0f;     // A hint given up waits this long (ClearHintNode(60)).
    static constexpr float kCoverLook = 0.5f;      // OpenBL's: seconds between looks for a hint.
    static constexpr float kCoverReach = 8.0f;     // OpenBL's: it snaps there from within this.
    static constexpr float kHeavyDamage = 20.0f;   // A blow of this much is COND_HEAVY_DAMAGE.
    static constexpr float kReloadCover = 1024.0f; // A reload's cover is looked for this near (CoverRadius).
    static constexpr float kReloadRun = 10.0f;     // OpenBL's: the run to it given up after this.
    static constexpr float kCoverGiveUp = 10.0f;   // OpenBL's: seconds it tries to get there.

    // The player out of sight or reach (docs/scripting/melee.md#out-of-sight-out-of-reach).
    static constexpr float kUnreachableTime = 3.0f;   // RememberUnreachable holds this long,
    static constexpr float kUnreachableMove = 120.0f; // or until the player moves this far.
    static constexpr float kOccludedCoverReach = 1024.0f; // CoverRadius (0x101a6c20).
    static constexpr float kStepBackPace = 40.0f;     // A step back's units a second (inferred).
    static constexpr float kPlanGiveUp = 10.0f;       // OpenBL's: a walk to a spot given up after this.

    // The Chang brothers' energy balls (docs/scripting/melee.md#npcs-throwing):
    // each leaves the hand up at 45 degrees at 800 units a second, is
    // steered toward the player's waist for its first 0.65 s (5000
    // units/s^2, every 0.1 s), its speed held between 800 and 1400; it
    // stops on what it touches, breaking the relief nearest
    // (break_relief), and detonates at its next think: a blast over 256
    // units (sim::World::radius_damage).
    struct EnergyBall {
        std::uint32_t number = 0; // New for each ball.
        sim::EntityId attacker = sim::kNoEntity;
        formats::Vec3 position{}, velocity{};
        // Its model's forward (changball.mdl): as it was thrown, which its
        // steering never turns (the launch's spin draws are thrown away).
        formats::Vec3 facing{};
        float launched = 0;   // When it left the hand.
        float last_think = 0; // Its last think, and the next.
        float next_think = 0;
        bool touched = false; // Stopped on something: it detonates at its next think.
        // Detonated: still there (drawn, under its light) until then, a
        // tenth of a second on (its vt+0x1dc, 0x1024f7f0); before, -1.
        float removed_at = -1;
        sim::DiceDamage damage;
    };
    const std::vector<EnergyBall>& balls() const { return balls_; }
    // Where energy balls detonated since the last call (the program's
    // grenade_frag_emitter, light, sound and shake).
    std::vector<formats::Vec3> take_bursts() { return std::exchange(bursts_, {}); }
    // The NPCs' hitscan shots since the last call, each from the muzzle to
    // where it meets the world or the player (or 8192 units on): their
    // tracers (MakeTracer, 0x10267260, a tracer every shot).
    struct Tracer {
        sim::EntityId shooter = sim::kNoEntity;
        formats::Vec3 from{}, to{};
    };
    std::vector<Tracer> take_tracers() { return std::exchange(tracers_, {}); }
    // The NPCs that fired a gun since the last call (shoot, stray_shot), once
    // a shot: their muzzle flashes' lights.
    std::vector<sim::EntityId> take_shooters() { return std::exchange(shooters_, {}); }
    // And those that began to reload one (their clips thrown out).
    std::vector<sim::EntityId> take_reloaders() { return std::exchange(reloaders_, {}); }
    // Where the NPCs' shots (hitscan or flying) met the world or a prop
    // since the last call: their impacts and bullet holes (UTIL_ImpactTrace,
    // every shot's end; docs/scripting/damage.md#impact-effects).
    struct WorldHit {
        sim::EntityId attacker = sim::kNoEntity;
        sim::Trace trace;
    };
    std::vector<WorldHit> take_world_hits() { return std::exchange(world_hits_, {}); }
    // The projectile weapons' bolts that met the world or a prop since the
    // last call, where they stopped (the program keeps them stuck there:
    // docs/scripting/melee.md#stuck-projectiles). Not a bullet Celerity
    // slowed, nor one that met a character.
    struct Landed {
        std::uint32_t number = 0; // The bullet's (its trail's).
        sim::EntityId attacker = sim::kNoEntity;
        sim::EntityId entity = sim::kNoEntity; // The prop met; kNoEntity: the world.
        formats::Vec3 position{}, direction{};
        std::string model, particles;
    };
    std::vector<Landed> take_landed() { return std::exchange(landed_, {}); }
    // A shot its animation fires (events 3030-3044, game::AnimEventAction::
    // WeaponFire) from an NPC this class does not fight with: a scripted
    // gunman's (the tutorial's raid). Its gun's attack_npc sound, and a
    // hitscan from `muzzle` along `dir` (unit) to the world: its tracer and
    // impact as a fighter's shots (take_tracers, take_world_hits).
    // *OpenBL's:* it hurts nobody (the original's weapon fires as in a fight,
    // at its enemy; the raid's gunmen have none).
    void stray_shot(sim::World& world, sim::EntityId id, const formats::Vec3& muzzle, const formats::Vec3& dir);
    // A fighter's shot meeting a thing that is not a character (a prop, a
    // breakable): FireBullets (0x10268900) strikes each thing its pellets
    // met once, by the share of them, and RangedDamage (0x10268330) hands
    // it, unsoaked, the lethality x the Dmg's number x the share as plain
    // damage (sim::ranged_damage), pushed
    // from the shooter's middle (docs/scripting/melee.md#a-shots-damage).
    // Whether it took the damage.
    bool shoot_thing(sim::World& world, sim::EntityId attacker, sim::EntityId thing, float share,
                     const std::array<formats::Vec3, 2>& line) const;
    // What else a fighter's strike hits besides its foe (the private
    // overload's rule, below), for the fighter `id`.
    void swing_at_things(sim::World& world, sim::EntityId id, const MeleeStrike& s);
    // The same for a boss that swings by a fighter of its own: each thing is
    // marked struck there, so one swing strikes it once.
    void swing_at_things(sim::World& world, sim::EntityId id, MeleeFighter& fighter, const MeleeStrike& s);
    // What its fight gives an NPC to say, since the last call
    // (docs/scripting/voices.md#barks): Spotted, it has a new enemy
    // (COND_NEW_ENEMY: seen or struck); Lost, it gave up its hunt (its
    // enemy forgotten, ChooseEnemy's COND_LOST_ENEMY); Reacquired, it sees
    // the player again after losing them (UpdateEnemyMemory's HasEludedMe).
    enum class Cue { Spotted, Lost, Reacquired };
    std::vector<std::pair<sim::EntityId, Cue>> take_cues() { return std::exchange(cues_, {}); }
    // Whether NPC `id` throws energy balls (a Chang brother), and whether
    // it is charging one now (the ball glows in its hand until it leaves).
    bool throws(sim::EntityId id) const;
    bool charging(sim::EntityId id) const;
    // The brothers' own moves, run elsewhere (game::ChangBrothers): combat
    // then starts no throw itself, and is told of each. throw_due: a
    // thrower's pause since its last throw is over. charge: the ball glows
    // in its hands. release: it leaves them (and the next waits 3 to 6 s).
    // end_throw: the throw is over.
    void set_throws_elsewhere(bool elsewhere) { throws_elsewhere_ = elsewhere; }
    // NPCs in a move of their own now (a Chang brother's teleport or
    // leap): combat neither moves them, has them attack, nor counts what
    // they see meanwhile.
    void set_busy(std::function<bool(sim::EntityId)> busy) { busy_ = std::move(busy); }
    // NPCs that fight without a means to hurt (a dog whose bite is off:
    // Dogs::harmless): they run up to their enemy and stand by them, no
    // attack made (SCHED_TROIKA_ATTEMPT_TO_CLOSE_WITH_ENEMY, 0x102b0142, what
    // is left without a weapon).
    void set_harmless(std::function<bool(sim::EntityId)> harmless) { harmless_ = std::move(harmless); }
    // Where a shot's line `from` - `to`, which enters the box of `id` (an
    // NPC, or kNoEntity for the player) at the fraction `enters`, meets their
    // body: a fraction of the line, or nullopt where it passes between their
    // limbs. The program answers by their hitboxes as they are drawn; unset,
    // the box is the body.
    using BodyTest = std::function<std::optional<float>(sim::EntityId id, const formats::Vec3& from,
                                                        const formats::Vec3& to, float enters)>;
    void set_body_test(BodyTest test) { body_test_ = std::move(test); }
    // NPCs whose own SelectSchedule comes before the melee's choice
    // (game::Andrei, game::ChangBrothers): at the end of each of its melee schedules it is asked
    // first, and true means it began a move of its own (busy from then on).
    void set_chooser(std::function<bool(sim::EntityId)> chooser) { chooser_ = std::move(chooser); }
    // NPCs that cannot move on the ground now (Bach without MOVE_GROUND,
    // CapabilitiesRemove(1): docs/scripting/bach.md#where-he-stands): in
    // the melee they strike when they can and otherwise stand facing their
    // foe; a reload is played where they stand. (OpenBL's, for the
    // original's moving schedules failing into their fail schedules.)
    void set_rooted(std::function<bool(sim::EntityId)> rooted) { rooted_ = std::move(rooted); }
    // Its weapon changed (its "additionalequipment": Bach's Weapon_Switch):
    // its fighter made again from it, what it knows of its fight kept; a
    // gun it held before keeps the rounds it had in it.
    void rearm(sim::World& world, sim::EntityId id);
    // The weapon NPC `id` carries besides the one in hand (its
    // "alternateequipment"), when it can fight with it:
    // docs/scripting/melee.md#the-second-weapon.
    // *OpenBL's:* Bishop Vick has none while he holds a gun. The game gives
    // him a shotgun alone; the Unofficial Patch a knife besides, for which
    // he would leave it up close, as any gunman with one does.
    enum class Spare { None, Melee, Ranged };
    Spare spare(sim::World& world, sim::EntityId id);
    // The NPCs whose weapon in hand changed in their fights since the last
    // call (the program puts the new one in their hands).
    std::vector<sim::EntityId> take_rearmed() { return std::exchange(rearmed_, {}); }
    // Puts the melee weapon `item` in NPC `id`'s hand in place of its own, if
    // its model can fight with it (*OpenBL's:* the claws of a Protean it
    // uses, game::NpcPowers). Whether it did.
    bool hold_weapon(sim::World& world, sim::EntityId id, const std::string& item);
    // The original's figures for changing it (docs as above).
    static constexpr float kTooCloseForRanged = 100.0f; // COND_TOO_CLOSE_FOR_RANGED (0x1024f670).
    static constexpr float kMeleeForMin = 7.5f, kMeleeForMax = 15.0f;     // In the melee, gun put away (+0x6074).
    static constexpr float kYukieForMin = 22.5f, kYukieForMax = 45.0f;    // Yukie's (0x103dd8b0).
    static constexpr float kMeleeAgainMin = 5.0f, kMeleeAgainMax = 10.0f; // Out of it before the next (+0x6070).
    // A gunman's shot at its foe now, from its own move rather than combat's
    // (Bach's rifle, TASK_RANGE_ATTACK1): ACT_RANGE_ATTACK_<class> played,
    // the gun's sound, one off its magazine; the blows, to resolve as
    // combat's. Nothing when it holds no gun.
    std::vector<NpcBlow> fire(sim::World& world, NpcActions& actions, sim::EntityId id, float time,
                              std::mt19937& rng);
    // A gunman's reload as its ranged choice picks it, from its own move
    // (docs/scripting/melee.md#npcs-with-guns): true while one is under way
    // (a fake one or its magazine's), begun now if one is due.
    bool reload(sim::World& world, NpcActions& actions, sim::EntityId id, bool sees, float time, float dt,
                std::mt19937& rng);
    // When NPC `id`'s last melee attack began (m_flLastAttackTime, stamped
    // as an ordinary swing starts); far in the past if none has.
    float last_attack(sim::EntityId id) const {
        const auto it = fighters_.find(id);
        return it == fighters_.end() ? -1e9f : it->second.brain.last_attack;
    }
    bool throw_due(sim::EntityId id, float time) const;
    void charge(sim::EntityId id, float time);
    void release(sim::World& world, sim::EntityId id, float time, std::mt19937& rng);
    void end_throw(sim::EntityId id);
    // The ball's figures (CNPC_VChangBros::SpawnEnergyBall, the ball's Launch
    // and Think in vampire.dll) and OpenBL's own (the points, the range, the pause).
    static constexpr float kBallSpeed = 800.0f;     // Units a second: thrown at, and the least it flies at.
    static constexpr float kBallMaxSpeed = 1400.0f; // The most.
    static constexpr float kBallSteer = 5000.0f;    // Units/s^2 toward the target,
    static constexpr float kBallSteerFor = 0.65f;   // for this long after the throw.
    static constexpr float kBallThink = 0.1f;       // Its think's step.
    static constexpr float kBallAimUp = 40.0f;      // Above the target's feet.
    static constexpr float kBallRadius = 256.0f;    // Its detonation's reach.
    static constexpr float kBallLife = 8.0f;        // OpenBL's: seconds before one that touched nothing detonates.
    static constexpr float kBallLinger = 0.1f;      // Seconds it is still there after (0x1024f813).
    static constexpr float kThrowRange = 180.0f;    // Farther than this it throws rather than closes in.
    static constexpr float kThrowSeconds = 1.5f;    // RangedAttack01: 45 frames.
    static constexpr float kThrowRelease = 0.591f;  // The cycle at which the ball leaves the hand.
    static constexpr float kThrowPauseMin = 3.0f, kThrowPauseMax = 6.0f; // OpenBL's: between throws.
    // Its blow was blocked: its attack is cut short for the attack's blocked
    // reaction (ACT_BLOCKED_REACTION_LEFT_<weapon>).
    // False when it was striking nothing.
    bool recoil(sim::World& world, NpcActions& actions, sim::EntityId id, float time);
    // Struck: its attack under way is cut short (its knockback plays).
    void interrupt(sim::EntityId id);
    // The blows struck at an NPC, landed, dodged or blocked, by anyone, since
    // a swing of its own was last most of the way through
    // (m_iHitBuildupCount, +0x6064: counted at the end of MeleeHit,
    // 0x1029f800; cleared at 0x10346e43). After more than kHitBuildup of
    // them only a blow that throws knocks it back (0x1029fec0): it stands the
    // others and goes on with what it was doing
    // (docs/scripting/melee.md#hits-in-a-row).
    static constexpr int kHitBuildup = 2;      // npc_hit_buildup_amount.
    static constexpr float kSwingDone = 0.8f;  // melee_swing_completion_percent.
    // Whether a blow with these reactions (null: none, a light one) may knock
    // it back; asked before count_blow() counts it.
    bool may_knock_back(sim::EntityId id, const std::array<std::vector<std::string>, 4>* reactions) const;
    void count_blow(sim::EntityId id) { ++hit_buildup_[id]; }
    // `fighter`'s swing at `time`, NPC `id`'s own: far enough through, the
    // count starts anew. For its fighters NpcCombat asks itself; a class that
    // swings by a fighter of its own calls it.
    void note_swing(sim::EntityId id, const MeleeFighter& fighter, float time);
    // Warned of the player's blow (the troika's notice, vampire.dll
    // 0x1029fa50, from MeleeRollAndSendNotice), which the roll made then
    // says it dodges (docs/scripting/melee.md#the-npcs-dodge):
    // COND_SHOULD_DODGE. Fighting, and doing what a dodge cuts into
    // (0x1029f940), it dodges now (SCHED_TROIKA_MELEE_DODGE); else at its
    // next choice. `from`: the attacker's feet; `attack`: the blow's (the
    // dodge it calls for); `swing_end`: when its swing is over;
    // `counter`: the roll was a dodge with a counter. False when it is no
    // fighter hand to hand (its dodge is not this one).
    bool warn_dodge(sim::World& world, NpcActions& actions, sim::EntityId id, const formats::Vec3& from,
                    const MeleeAttack* attack, float swing_end, bool counter, float time);
    // The same notice for a block (COND_SHOULD_BLOCK): its guard
    // (SCHED_TROIKA_MELEE_PREBLOCK) at its next choice, which the
    // condition brings within a tenth of a second from most of what it
    // does. `swing_start`, `swing_end`: the blow's swing (its hit windows
    // in between end the guard). False when it is no fighter hand to hand.
    bool warn_block(sim::World& world, sim::EntityId id, const formats::Vec3& from, const MeleeAttack* attack,
                    float swing_start, float swing_end, float time);
    // A blow it avoids reaching it (the troika's vt+0x4f8, 0x1029fcf0,
    // from the melee damage, 0x10257c97, for a dodge as for a block):
    // fighting, it blocks now (SCHED_TROIKA_MELEE_BLOCK), heavily on a
    // staggering block (..._BLOCK_HEAVY, then its counter). False when it
    // does not (no fighter, not fighting).
    bool blocked(sim::World& world, NpcActions& actions, sim::EntityId id, const formats::Vec3& from,
                 sim::DefenderReaction reaction, float time);
    // It forgets its fight and the player (Brainwipe): as if never provoked.
    void forget(sim::EntityId id) {
        places_.remove(id);
        for (auto& [foe, places] : npc_places_) {
            places.remove(id);
        }
        fighters_.erase(id);
    }
    // Cop `id` no longer hates the player (CNPC_VCop's StopHating,
    // vampire.dll 0x10372dd0): its relationship "D_NU 10", its fight with
    // them over. It fights them again on sight while they are wanted.
    void stop_hating(sim::World& world, NpcActions& actions, sim::EntityId id);
    // Its model changed (a script's SetModel: the serial killer's beast
    // form): its moves read from the new model, its fight kept.
    void refit(sim::World& world, sim::EntityId id);

    // How close an NPC stands to attack with an attack that names no
    // distances: its centre this far from the player's.
    static constexpr float kReach = 36.0f;
    static constexpr float kStandsBy = 64.0f; // One that can do no harm: the schedule's TASK_SET_TOLERANCE_DISTANCE.

    // The melee (docs/scripting/melee.md#npcs-in-a-melee): what an NPC that
    // fights hand to hand and sees the player does, as vampire.dll's melee
    // schedules have it (SelectScheduleMeleeCombat, 0x10385e40; the Chang
    // brothers' 0x1036d800). Each is one of its schedules.
    enum class Brawl {
        None,
        Idle,          // SCHED_TROIKA_MELEE_IDLE: up to four combat moves round the player.
        StandStill,    // ..._IDLE_STAND_STILL: no room to move; half a second facing them.
        Advance,       // ..._MELEE_ADVANCE_NR: running up.
        AdvanceSlow,   // ..._MELEE_ADVANCE_SLOW_NR: closing in at the combat move's pace.
        CircleAdvance, // ..._MELEE_CIRCLE_ADVANCE_NR: round a friend in the way.
        Stepback,      // ..._MELEE_STEPBACK.
        Attack,        // ..._MELEE_ATTACK1_NR.
        WaitCircle,    // SCHED_TROIKA_WAIT_FOR_MELEE: no place; circling at the combat move distance.
        WaitCheer,     // ..._WAIT_FOR_MELEE_CHEER: no place; standing by.
        WaitAdvance,   // ..._WAIT_FOR_MELEE_ADVANCE: no place; running up to circling distance.
        WaitStill,     // A runner's wait where the others circle: standing facing the player.
        AdvanceNear,   // SCHED_VTZIMISCERUNNER_ADVANCE_ON_POTENTIAL_ENEMY: a runner running near.
        Dodge,         // SCHED_TROIKA_MELEE_DODGE: stepping back or ducking a blow (a counter is an Attack).
        Guard,         // SCHED_TROIKA_MELEE_PREBLOCK: its guard raised against a blow.
        Block,         // SCHED_TROIKA_MELEE_BLOCK, _BLOCK_HEAVY: blocking a blow that reached it.
    };
    Brawl brawl(sim::EntityId id) const {
        const auto it = fighters_.find(id);
        return it == fighters_.end() ? Brawl::None : it->second.brain.doing;
    }
    // Who holds the melee's two places (round the player); the second
    // Tzimisce creation takes them too (game::TzimisceHeadClaw::set_places).
    const MeleePlaces& places() const { return places_; }
    MeleePlaces& places() { return places_; }
    // How many times NPC `id` has chosen what to do next in the melee: each
    // choice is the end of what it did before (a schedule's end).
    std::uint32_t choices(sim::EntityId id) const {
        const auto it = fighters_.find(id);
        return it == fighters_.end() ? 0 : it->second.brain.choices;
    }
    // At its last choice it was too far to strike with a friend between it
    // and the player (told once): a Chang brother teleports then.
    bool take_blocked(sim::EntityId id) {
        const auto it = fighters_.find(id);
        return it != fighters_.end() && std::exchange(it->second.brain.blocked, false);
    }
    // COND_ENEMY_UNREACHABLE for NPC `id` now: no way led it to the player at
    // `feet` (the Sheriff teleports then, docs/scripting/sheriff.md).
    bool out_of_reach(sim::EntityId id, const formats::Vec3& feet, float time) {
        const auto it = fighters_.find(id);
        return it != fighters_.end() && unreachable(it->second, feet, time);
    }
    // debug_melee_advance_combatmove_dist: how near the player a melee is
    // moved about in.
    static constexpr float kCombatMove = 100.0f;
    // The player is knocked back, their reaction over at `over`: no NPC
    // begins an attack on them until then and knockback_no_attack_time (1 s)
    // more (the player's knockback, 0x101606e0, and the check the melee
    // weapon's attack condition makes of its victim, 0x10160f60).
    void player_knocked(float over) { no_attack_until_ = std::max(no_attack_until_, over + kNoAttackTime); }
    bool player_open(float time) const { return time >= no_attack_until_; }
    static constexpr float kNoAttackTime = 1.0f;
    // The map's node graph (reset); null without one.
    const NavGraph* graph() const { return graph_ ? &*graph_ : nullptr; }

private:
    // An NPC's part in the melee.
    struct Brain {
        Brawl doing = Brawl::None;
        bool ready = false;   // Its attacks are looked at.
        std::vector<std::size_t> attacks; // The ones an NPC makes, in MeleeMoves::ground().
        float least = 0, most = 0;        // The nearest and the farthest any of them is made from.
        float middle = 0;                 // melee_middle of them; 0: not known.
        bool placed = false;  // m_bInMelee: it holds a place.
        float wait = 0;       // TASK_WAIT_FINISH_SET's seconds.
        float until = 0;      // When what it does ends by itself.
        float move_until = 0; // A combat move's end,
        float cycle = 1, cycle_end = 0; // its sequence's length and next end,
        float angle = 0;      // and its direction against the facing, to the right positive.
        float going = 0;      // The direction it travels in now, turning to `angle`,
        float stepped = -1e9f; // and when it last stepped.
        int chose_in = 0;     // The attack condition it chose what it does in.
        int moves = 0;        // Combat moves left in the schedule.
        float tolerance = 0;  // Running up: to within this of the player.
        float outside = 0, inside = 0; // It ends beyond (within) this distance; 0: no such end.
        float last_attack = -1e9f, last_stepback = -1e9f;
        float next_attack = -1e9f; // None begins before: the player's Presence (OpenBL's).
        float high_at = -1;   // m_flMeleeHeightDiffTimer: when a player above or below has been so long enough.
        float next_think = 0; // Its conditions are gathered ten times a second.
        bool stepback = false; // COND_SHOULD_STEPBACK.
        // COND_SHOULD_DODGE (warn_dodge), until its next choice or the
        // next schedule begun otherwise (SetSchedule clears the conditions);
        // the blow's attacker's feet, the dodge its attack calls for, when
        // its swing is over, whether the roll gave a counter. The dodge
        // under way: ducking (ACT_DODGE_DUCK), since when, its sequence's
        // length.
        bool dodge_due = false;
        formats::Vec3 dodge_from{};
        std::string dodge_activity;
        float swing_end = 0;
        bool counter = false;
        bool ducking = false;
        float dodge_started = 0, dodge_length = 1;
        // COND_SHOULD_BLOCK (warn_block), as long; the blow's swing's
        // start, and the cycle its last hit window opens at (the guard is
        // held until then). Blocking: until when, heavily (a counter
        // follows). Its attack under way is a counter (no condition cuts
        // it short).
        bool block_due = false;
        float swing_start = 0, guard_until_cycle = 0;
        float block_until = 0;
        bool heavy = false;
        bool countering = false;
        std::string cheer;    // The activity it stands by with.
        bool breaks = false;  // A runner's wait: cut short by an attack it can make.
        std::uint32_t choices = 0;
        bool blocked = false;
    };
    struct Fighter {
        Brain brain;
        bool hostile = false;
        // One with a gun and a melee weapon (npc_combat.cpp, spare): when it
        // turns back to its gun (none: not in the melee with it), and from
        // when it may take its melee weapon out again.
        std::optional<float> melee_until;
        float no_melee_until = 0;
        // Whom it fights (kNoEntity: the player), whether the player struck
        // it (it hates them from then on), and when it next looks over whom
        // it hates for the nearest.
        sim::EntityId foe = sim::kNoEntity;
        bool player_enemy = false;
        float next_choose = 0;
        MeleeMoves moves;
        MeleeFighter fighter;
        sim::MeleeWeapon weapon;
        std::string suffix; // The weapon in activities: TIREIRON.
        float next_attack = 0;
        float landed_at = -1e9f; // When a blow of its swings last landed (kZygaenaBlowApart).
        float next_look = 0; // When it looks for the player again.
        std::vector<formats::Vec3> path; // The way to the player, when not straight.
        // A gun: its item (rearm keeps its rounds when it is put away) and
        // its activation's figures.
        std::string held_item;
        bool ranged = false;
        float spread = 0;      // SpreadAngle, degrees across.
        float range = 0;       // Range, in units (OpenBL: 40 a unit of Range).
        float attack_rate = 0; // Attack_Rate.
        int pellets = 1;       // Ammo_Fired: pellets a shot fires.
        float npc_rate_min = 1, npc_rate_max = 2.5f, npc_rate_range = 120; // NPC_Attack_Rate_Min/Max/Base_Range.
        // Its magazine (the gun's Magazine Size; 0: none): fired empty, it
        // reloads once its last shot has played, and is full after.
        int magazine = 0, magazine_size = 0;
        bool reload_due = false, reloading = false;
        // Its shots to its next fake reload (m_iFakeReloadCount, +0x65f0:
        // drawn from its template's NpcFakeReloadCountMin to Max at spawn
        // and after each, one off each shot; none: not drawn yet), and the
        // reload under way in the open (docs/scripting/melee.md#reloading):
        // a fake one (SCHED_TROIKA_HIDE_AND_FAKE_RELOAD1, _2) or its
        // magazine's (_HIDE_AND_RELOAD1, _2, SCHED_RELOAD), to cover first
        // when it has some.
        std::optional<int> fake_reload_count;
        struct Reload {
            enum class Kind { None, Fake, Real } kind = Kind::None;
            std::optional<formats::Vec3> cover; // TASK_FIND_COVER_FROM_ENEMY's place (none: where it stands).
            NpcWalk walk;
            float give_up = 0;
            bool playing = false;               // Its sequence under way.
            bool seeing_breaks = false;         // COND_SEE_ENEMY ends it (_HIDE_AND_RELOAD2).
        };
        Reload reload;
        std::uint32_t hits_seen = 0; // Its hits and health when last looked at:
        float health_seen = 0;    // a hit of kHeavyDamage is COND_HEAVY_DAMAGE.
        bool fires_projectile = false, projectile_sticks = false;
        float projectile_velocity = 1000;
        std::string projectile_particles, projectile_model;
        bool aiming = false;
        // The point it shoots at in place of its enemy (a shoot-at hint),
        // and its aim dials as last set (aim_dials).
        std::optional<formats::Vec3> shoots_at;
        float aim_pitch = 0, aim_yaw = 0;
        // A thrower (a Chang brother): its next throw, the throw under way
        // (-1: none) and whether its ball has left the hand.
        bool throws = false;
        sim::DiceDamage ball_damage; // The ball item's Dmg.
        float next_throw = 0;
        float throw_started = -1;
        bool thrown = false;
        float next_plan = 0; // When it looks for the way again.
        // Its memory of the player (the original's enemy memory): where it
        // last knew them, since when it has not seen them (-1: it does),
        // and the hunt there.
        formats::Vec3 known{}, goal{};
        float lost_at = -1;
        double struck_at = -1; // World time it was last struck: it knows where from for a moment.
        // World time it last gave up a hunt: its squad's older news of the
        // player does not set it on them again.
        double gave_up_at = -1;
        // The hunt: running (walking) to where it last knew them, on along
        // the way they were going (On), looking about, waiting.
        enum class Hunt { None, Chase, On, Look, Wait } hunt = Hunt::None;
        float hunt_until = 0;
        bool hunt_walks = false;              // SCHED_TROIKA_CHASE_ENEMY_LKP_WALK: walking, not running.
        bool hunt_settles = false;            // ..._WALK_SQUAD: it ends where it gets to, and chooses anew.
        formats::Vec3 known_velocity{};       // The player's when last seen (where they were going).
        std::optional<formats::Vec3> hunt_on; // Where the way on ends.
        NpcWalk hunt_walk;
        // The player out of reach (COND_ENEMY_UNREACHABLE: RememberUnreachable,
        // IsUnreachable 0x102741e0): no way led there, and they have not
        // moved kUnreachableMove from where they were then, for
        // kUnreachableTime at most.
        std::optional<formats::Vec3> unreachable_at;
        float unreachable_until = 0;
        // A gunman with the player out of sight (npc_occluded.cpp): its
        // thresholds (occluded_thresholds) and what it chose: the wait,
        // cover, the flank (the walk and the chase are the hunt's), or a
        // fighter's cover from a player out of reach.
        std::array<int, 4> occluded_shares{10, 40, 50, 70};
        struct Occluded {
            enum class Plan { None, Wait, Cover, Flank, TakeCover } plan = Plan::None;
            bool squad = false; // Its squad's variant (chosen while the squad saw the player).
            int step = 0;
            float until = 0;
            std::optional<formats::Vec3> spot;
            NpcWalk walk;
        };
        Occluded occluded;
        formats::Vec3 stood{}; // Its progress: where it last moved from, and when.
        float moved_at = 0;
        // Whether its run gets it on: when it last ran, and where and since
        // when it has been within kGotOn units of one spot. And whom it
        // goes round or through (npc_walk.hpp).
        float ran_at = -1, got_on_at = 0, pass_until = 0, through_until = 0;
        formats::Vec3 got_on{};
        NpcPass pass;
        formats::Vec3 planned{};              // What the way was looked for to.
        std::optional<formats::Vec3> passed;  // The way's last node passed (none: its first is ahead).
        NavGraph::Avoid avoid;                // What it found it could not walk, for a while.
        float avoid_until = 0;
        std::optional<std::pair<formats::Vec3, formats::Vec3>> tried; // The last link it looked along.
        // Taking cover (docs/scripting/melee.md#taking-cover): its hint
        // (kNoEntity: none) and what it does there, a step of the original's
        // cover schedules at a time.
        struct Cover {
            sim::EntityId hint = sim::kNoEntity;
            formats::Vec3 spot{};   // Where it stands there.
            // OpenBL's: behind loose furniture instead, `hint` the prop.
            std::optional<FurnitureSpot> furniture;
            NpcWalk walk;           // Its way there,
            float give_up = 0;      // and when it gives that up.
            bool arrived = false;   // AT_COVER_HINT.
            bool lean_left = false; // m_bLeaningLeft: at a corner it leans out to the left.
            int peeks = 0;          // m_iPeekOutCount.
            // Its schedule: the attack (..._HINT_ATTACK), a peek (_PEEK_OUT),
            // waiting out of cover (_PEEK_OUT_WAIT), firing or going back in
            // after that (_PEEK_OUT_FIRE, _PEEK_OUT_RETURN), out against a
            // fighter without a gun (_HINT_VS_MELEE, _VS_MELEE_ATK), the shot
            // at a shoot-at hint (_HINT_SHOOT_AT_HINT).
            enum class Plan { Attack, Peek, Wait, Fire, Return, Melee, Hint } plan = Plan::Attack;
            // The step of it: choosing the next, aiming out of cover (AIM,
            // after OUTOF), the shot, the way back in (INTO), hidden (IDLE),
            // out after a shot (the vs-melee wait), a reload.
            enum class Step { Choose, Aim, Fire, In, Hide, Linger, Reload } step = Step::Choose;
            float until = -1;       // A timed step's end (-1: not begun).
            float hide_for = 0;     // The hidden step's random wait.
            bool melee_mode = false; // COVER_VS_MELEE_MODE: out against a fighter without a gun.
            bool after_wait = false; // Its last schedule was the wait out of cover.
            bool kicked = false;     // At a kick hint: the kick is under way.
            float next_check = 0;   // COND_HINT_INVALID, ten times a second.
        };
        Cover cover;
        float seek_cover_at = -1; // m_flCanSeekCoverTimer (-1: none set).
        float next_cover_look = 0;
        // A gunman's line of fire (docs/scripting/melee.md#a-friend-in-the-way):
        // when he next looks along it; until when a friend on it blocks his
        // shot (COND_WEAPON_BLOCKED_BY_FRIEND, +0x5b88); from when, blocked
        // without a break, he moves for a clear one (-1: not blocked;
        // COND_EXTENDED_BLOCKED_BY_FRIEND, +0x5b8c); that move, its end and
        // its way against his facing; and until when he stands with no room
        // for one.
        struct Line {
            float next_look = 0;
            float blocked_until = -1;
            float extended_at = -1;
            float move_until = -1;
            float angle = 0;
            float stand_until = -1;
            // OpenBL's (docs/scripting/loose_things.md#shields): since when what
            // the player holds up stops his shots (-1: it does not; ahead of
            // now while he goes round them), and whether that is what blocks him.
            float shield_since = -1;
            bool shielded = false;
        };
        Line line;
        // Kicking a prop at the player (docs/scripting/melee.md#kicking-props):
        // the prop it goes for (kNoEntity: none), the spot behind it, its
        // way there, when it gives that up, and when it looks again.
        sim::EntityId kick_prop = sim::kNoEntity;
        formats::Vec3 kick_spot{};
        NpcWalk kick_walk;
        float kick_until = 0, next_kick_look = 0;
        // The hint a gunman shoots at in place of its enemy
        // (docs/scripting/melee.md#shooting-at-a-hint; kNoEntity: none),
        // and when it next looks for one.
        sim::EntityId shoot_hint = sim::kNoEntity;
        float next_shoot_hint_look = 0;
    };
    Fighter* fighter(sim::World& world, sim::EntityId id);
    // The melee (npc_brawl.cpp). brawl_think: its conditions, the end of
    // what it does and its next choice; returns how near the player it
    // runs up to, when running is what it does (the chase does the
    // running). brawl_act: what it does otherwise, this frame.
    std::optional<float> brawl_think(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id,
                                     Fighter& f, sim::Entity& e, float time, std::mt19937& rng);
    void brawl_act(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id, Fighter& f,
                   sim::Entity& e, float time, float dt);
    void brawl_leave(sim::EntityId id, Fighter& f);
    // A combat move's step this frame, at `angle` against the facing: the
    // first of `names` its model has, blended to that way, at its pace.
    void combat_step(sim::World& world, NpcActions& actions, sim::EntityId id, Fighter& f, sim::Entity& e,
                     const std::vector<std::string>& names, float angle, float time, float dt);
    // The first character a shot's line meets, `reach` units at most from
    // `from` along the unit vector `dir`: who (kNoEntity: the player) and
    // how far. Not `shooter`; `foe`, if an NPC, by its hull, the others by
    // their bodies (set_body_test).
    struct Body {
        sim::EntityId who = sim::kNoEntity;
        float at = 0;
    };
    std::optional<Body> first_body(sim::World& world, sim::EntityId shooter, sim::EntityId foe,
                                   const formats::Vec3& from, const formats::Vec3& dir, float reach) const;
    // Whether a character it does not hate stands between a gunman and its
    // foe (npc_combat.cpp).
    bool friend_on_line(sim::World& world, sim::EntityId id, const sim::Entity& e, const Foe& foe) const;
    // The line of fire looked along ten times a second while `can` (its foe
    // in sight, in range and in front of it): what Fighter::Line keeps.
    void look_along_line(sim::World& world, sim::EntityId id, Fighter& f, const sim::Entity& e, const Foe& foe,
                         bool can, float time);
    // A gunman in the open whose line is blocked (npc_brawl.cpp): true while
    // the frame is that's.
    // What a gun's shot does to a thing: its damage, by its share of the pellets.
    float gun_points(sim::World& world, sim::EntityId attacker, float share) const;
    bool clear_shot_think(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id, Fighter& f,
                          sim::Entity& e, float time, float dt, std::mt19937& rng);
    // The dodge (npc_brawl.cpp): whether what it plays now is one a dodge
    // cuts into (0x1029f940); its start (TASK_MELEE_DODGE), false when its
    // model has no sequence for it; and its run, with the counter
    // (TASK_MELEE_DODGE_ATTACK). dodge_think is true while the frame is
    // the dodge's.
    bool dodge_cuts_in(const sim::World& world, NpcActions& actions, sim::EntityId id, const Fighter& f);
    bool dodge_start(sim::World& world, NpcActions& actions, sim::EntityId id, Fighter& f, sim::Entity& e,
                     float time);
    bool dodge_think(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id, Fighter& f,
                     sim::Entity& e, float time, float dt);
    // The guard's start (TASK_MELEE_PREBLOCK), false without its sequence;
    // and the counter (TASK_MELEE_DODGE_ATTACK), false without one.
    bool guard_start(sim::World& world, NpcActions& actions, sim::EntityId id, Fighter& f, sim::Entity& e,
                     float time);
    bool counter_start(sim::World& world, NpcActions& actions, sim::EntityId id, Fighter& f, sim::Entity& e,
                       float time);
    // Kicking a prop at the player: looking for one in the way (every 2 s,
    // when `may_look`), running behind it, kicking it. True while the
    // frame is the kick's.
    bool kick_think(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id, Fighter& f,
                    sim::Entity& e, float time, float dt, bool may_look);
    // Taking cover (npc_cover.cpp): looking for a hint (when it may),
    // getting there and fighting from it. True while the frame is the
    // cover's. `sees`: the player; `knows`: where they are; `in_shot`: no
    // wall between them and the gun; `aim`: where it believes them to be.
    bool cover_think(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id, Fighter& f,
                     sim::Entity& e, bool sees, bool knows, bool in_shot, const formats::Vec3& aim, float time,
                     float dt, std::mt19937& rng, std::vector<NpcBlow>& blows);
    // The player out of sight or out of reach (npc_occluded.cpp).
    // occluded_choose: a gunman's choice (the occluded selector,
    // 0x102b8320), which sets its plan or the hunt. occluded_think: the
    // plan under way; true while the frame is its. `squad_sees`: a
    // squadmate saw the player within 0.2 s (Squads::others_see).
    // *OpenBL's*: the original's COND_SQUAD_SEE_ENEMY counts its own
    // sighting too, so its first choice in a squad was always a squad
    // variant.
    void occluded_choose(sim::World& world, sim::EntityId id, Fighter& f, const sim::Entity& e, bool squad_sees,
                         float time, std::mt19937& rng);
    bool occluded_think(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id, Fighter& f,
                        sim::Entity& e, bool sees, float time, float dt, std::mt19937& rng);
    // Whether it holds the player out of reach now (forgetting it once
    // that no longer holds).
    bool unreachable(Fighter& f, const formats::Vec3& feet, float time) const;
    // The hint it would take now; kNoEntity if none.
    // A gunman's reload in the open (npc_cover.cpp): true while it runs
    // to cover for it or plays it.
    bool reload_think(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id, Fighter& f,
                      sim::Entity& e, bool sees, float time, float dt, std::mt19937& rng);
    sim::EntityId find_cover(sim::World& world, sim::EntityId id, const Fighter& f, const sim::Entity& e,
                             const formats::Vec3& enemy, float time);
    // It gives its hint up, which no one takes for `lock` seconds.
    void leave_cover(sim::World& world, sim::EntityId id, Fighter& f, float lock, float time);
    // The hint's place on the floor (worked out once).
    const formats::Vec3& hint_floor(const sim::World& world, sim::EntityId id, const sim::CoverHint& hint);
    // OpenBL's: the nearest loose furniture that would hide it from its enemy
    // at `enemy`, their eyes at `eye` (docs/scripting/loose_things.md#furniture-as-cover).
    std::optional<FurnitureSpot> find_furniture(const sim::World& world, sim::EntityId id, const Fighter& f,
                                                const sim::Entity& e, const formats::Vec3& enemy,
                                                const formats::Vec3& eye, float time) const;
    // What else its swing strikes: the physics bodies and the breakables in
    // the box its points sweep (MeleeSwingStep, 0x10343020, which
    // UpdateCharacter runs for every character: UTIL_EntitiesInBox, mask
    // 0x22102080), each once a stretch, for the weapon's dice in points (sim::blow_dice; a
    // blow at what is not a character rolls none:
    // docs/scripting/physics.md#damage). *Not drawn:* its impact.
    void swing_at_things(sim::World& world, sim::EntityId id, MeleeFighter& fighter, const sim::MeleeWeapon& weapon,
                         const MeleeStrike& s);
    // A shot at the player: `activities` played, the gun's sound, the
    // magazine, the pause to the next, and the bullet's way.
    // A gunman's model points his gun at whoever he fights: its `aim_pitch`
    // and `aim_yaw`, from his eyes to their body, within 45 degrees of
    // straight ahead (0x102bf070); straight ahead with nobody to fight.
    void aim_dials(sim::World& world, NpcActions& actions, const sim::Player& player, float dt);
    // `aim_at`: the point the shot goes at in place of the enemy's chest (a
    // shoot-at hint: TASK_SET_SHOOT_TARGET_OVERRIDE).
    void shoot(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id, Fighter& f,
               sim::Entity& e, const std::vector<std::string>& activities, float time, std::mt19937& rng,
               std::vector<NpcBlow>& blows, const formats::Vec3* aim_at = nullptr);
    // The hint a gunman shoots at now (m_pShootAtHint): the one it has, if
    // it still passes, else one looked for every 2 to 2.5 s
    // (FindShootAtHint), none while its gun must be reloaded.
    const sim::ShootAtHint* shoot_hint_of(sim::World& world, const Foe& foe, sim::EntityId id, Fighter& f,
                                          const sim::Entity& e, float time, std::mt19937& rng);
    // A gunman's shoot-at hint in the open
    // (SCHED_TROIKA_RANGE_ATTACK1_SHOOT_AT_HINT): with one the standing,
    // facing and firing at it. True while the frame is the hint's. One at
    // a cover hint shoots from there (cover_think).
    bool shoot_hint_think(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id, Fighter& f,
                          sim::Entity& e, float time, float dt, std::mt19937& rng, std::vector<NpcBlow>& blows);
    const MeleeAttack* pick_attack(sim::World& world, sim::EntityId id, const Fighter& f, const sim::Entity& e,
                                   const formats::Vec3& target, std::mt19937& rng) const;
    // Another fighter between `e` and `target`, within `length` of `e`.
    bool friend_between(sim::World& world, sim::EntityId id, const sim::Entity& e, const formats::Vec3& target,
                        float length) const;
    // Its foe now (docs/scripting/followers.md#their-relationships): the
    // nearest it sees of those it hates, looked over twice a second; none
    // seen, the one it has while that one lives and is hated; else the
    // player if it hates them. False: no one left to fight.
    bool choose_foe(sim::World& world, sim::EntityId id, Fighter& f, const sim::Entity& e, float time);
    // A follower or one that hates a follower sees whom it hates: it
    // joins the fight (SCHED_TROIKA_FOLLOW's COND_SEE_ENEMY), five times a second.
    void join_followers_fights(sim::World& world, float time);
    // Whether NPC `id` sees `foe` (its senses' sight of a place; touching
    // counts).
    bool sees_npc(sim::World& world, sim::EntityId id, const sim::Entity& e, const Foe& foe) const;
    // The melee's places round its foe.
    MeleePlaces& places_of(const Fighter& f) { return f.foe == sim::kNoEntity ? places_ : npc_places_[f.foe]; }
    // Walks `e` by (dx, dy) as a hull: sliding, up steps, down to the floor.
    void walk(sim::World& world, sim::Entity& e, float dx, float dy) const { npc_step(world, e, dx, dy); }
    // An energy ball leaves `e`'s hand (40 ahead, 10 to the left, 50 up of
    // its origin) along its facing, raised 45 degrees, at kBallSpeed.
    void launch_ball(const sim::Entity& e, sim::EntityId id, const sim::DiceDamage& damage, float time);

    const vfs::GameFileSystem& files_;
    std::map<sim::EntityId, Fighter> fighters_;
    MeleePlaces places_;
    std::map<sim::EntityId, MeleePlaces> npc_places_; // Round NPC foes.
    bool any_followers_ = false; // Some NPC has a boss (its fights are looked for).
    float next_join_ = 0;
    float no_attack_until_ = 0;
    std::map<sim::EntityId, int> sightings_;
    std::function<bool(sim::EntityId)> handled_;
    std::function<bool(sim::EntityId)> busy_;
    std::function<bool(sim::EntityId)> harmless_;
    BodyTest body_test_;
    std::function<bool(sim::EntityId)> chooser_;
    std::function<bool(sim::EntityId)> rooted_;
    // The rounds left in guns their holders put away (rearm), by holder and item.
    std::map<std::pair<sim::EntityId, std::string>, int> stowed_rounds_;
    std::vector<Bullet> bullets_;
    std::uint32_t bullet_number_ = 0;
    std::vector<EnergyBall> balls_;
    std::vector<formats::Vec3> bursts_;
    std::vector<Tracer> tracers_;
    std::vector<sim::EntityId> shooters_, reloaders_;
    std::vector<WorldHit> world_hits_;
    std::vector<Landed> landed_;
    std::vector<std::pair<sim::EntityId, Cue>> cues_;
    std::uint32_t ball_number_ = 0;
    float slow_bullets_ = 0;
    bool throws_elsewhere_ = false;
    std::map<sim::EntityId, bool> unarmed_; // Looked at, and cannot fight.
    std::map<sim::EntityId, int> hit_buildup_; // count_blow()'s.
    // The other weapon looked at (its item, and what it is), those to change
    // to it once this step's fights are done, and those changed.
    std::map<sim::EntityId, std::pair<std::string, Spare>> spares_;
    std::vector<sim::EntityId> changing_;
    // Within update's loop over the fighters, and those rearm() was asked
    // for there: none is replaced under the loop.
    bool updating_ = false;
    std::vector<sim::EntityId> rearm_due_;
    std::vector<sim::EntityId> rearmed_;
    void change_weapon(sim::World& world, sim::EntityId id, float time, std::mt19937& rng);
    // Its melee over, its gun next (LeaveMelee, 0x10385cf0).
    void to_gun(sim::EntityId id, Fighter& f, float time, std::mt19937& rng);
    // Its melee weapon's moves by its model, and what its activities are
    // named by; none: it cannot fight with it.
    std::optional<std::pair<MeleeMoves, std::string>> melee_moves(std::string_view model, const std::string& item,
                                                                  const std::string& anim_prefix) const;
    std::optional<std::vector<sim::EntityId>> hints_;     // The map's cover hints, found once.
    std::map<sim::EntityId, formats::Vec3> hint_floors_; // Their places on the floor.
    std::map<sim::EntityId, float> hint_free_at_;        // Hints given up: no one takes them before then.
    bool player_gun_ = false;
    std::optional<float> last_;
    std::optional<NavGraph> graph_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
