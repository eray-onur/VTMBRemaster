#pragma once

// The powers aimed at others (docs/scripting/disciplines.md#powers-aimed-at-others),
// as vampire.dll picks their hits: a target's kind against a power's
// Affects_Filters and Affects_Tables (the check at 0x101daad0, the table's
// pick by a roll at 0x101db430), the hit applied to it for its Duration,
// and the caster's blood and recovery time.

#include "openbl/formats/vdata.hpp"
#include "openbl/sim/entity.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::sim {

class World;
class Player;

// What a target is to a power's filters.
struct TargetKind {
    bool critter = false;      // A character at all.
    bool supernatural = false; // IsSupernatural: the template's Supernatural.
    bool boss = false;         // IsBossMonster: the template's Boss.
    bool invulnerable = false; // FL_GODMODE (the player's MakePlayerUnkillable).
    bool player = false;
    std::string template_name;
    int strata = 0; // The template's DisciplineStrata (humans 0).
};
TargetKind target_kind(World& world, EntityId id);

// Whether `kind` passes `filters` (an Affects_Filters block; vampire.dll's
// 0x101daad0): Critter, Human (neither supernatural nor a boss),
// Supernatural and No_Supernatural, Boss and No_Boss, Invulnerable and
// No_Invulnerable, Player, No_Self (`self`), No_Friends (`friendly`),
// Primary_Target (`primary`: the one aimed at), a CharTemplate by name, a
// DisciplineStrata. NonCombatant and Combatant pass (not modelled).
bool affects(const formats::VdataFields& filters, const TargetKind& kind, bool self, bool friendly, bool primary);

// What one cast's picks share (pick_hit): how many targets each Mapping
// with a Count has taken in the cast now (`stamp`; a Mapping's tally starts
// again with a new stamp, 0x101db463), and the dice for nested tables.
struct HitPicks {
    std::uint32_t stamp = 0;
    std::map<const void*, std::pair<std::uint32_t, int>> used;
    std::mt19937* rng = nullptr;
};

// The hit table `power` deals `kind`: nothing when its Affects_Filters
// refuse it; else the first Affects_Table whose filters it meets decides
// (0x101db430): `roll` (0 to 100) laid over its Mappings' chances in order,
// a Mapping whose Count is spent this cast passed over (its chance still
// taken off the roll); then, with nested tables, a new roll for the first
// of them whose filters pass, its "Chance" filter passing at or under the
// roll and else taking its chance off it (0x101dacd4), and its own pick;
// else the Default_Mapping's table, or with none the first Mapping's.
// Empty: no hit. Without `picks`, no Count is kept and nested tables roll
// `roll` again.
std::string pick_hit(const formats::DisciplineTarget& power, const TargetKind& kind, int roll, bool self = false,
                     bool friendly = false, bool primary = true, HitPicks* picks = nullptr);

// The character the player aims a power at: the first hit by a ray from
// the eyes along the view, within `range`; kNoEntity when none.
EntityId find_discipline_target(World& world, const Player& player, float pitch, float yaw, float range);

// A number or a range ("10-14", "19-35%", "35%") rolled with `rng`.
float roll_range(std::string_view text, std::mt19937& rng);

// A hit in force on a target.
struct DisciplineHit {
    std::string power; // The power's InternalName.
    std::string name;  // The power's Name.
    std::string table; // The hit table's name.
    EntityId target = kNoEntity, caster = kNoEntity;
    std::string schedule;     // Its AI_Schedule, the victim's state for the game.
    std::string npc_flag;     // Its AI_NPCFlag (D_CALM: Presence's mesmerize), set on the victim.
    // Flinch and Knockback, "50%" where they are given: the original rolls
    // neither, so either is there or not (0x101dea40, 0x101dec33). The victim
    // jerks (World::flinch); it is knocked back a step (game::DisciplineVictims).
    bool flinch = false, knockback = false;
    // DoPossession (Possession's) and DoFrenzy (Berserk's and Bedlam's;
    // read at 0x101dfb00): the victim is possessed (0x102c5200) or frenzies
    // (0x102c5310), either way cut off from its squad until the hit ends.
    bool possession = false, frenzy = false;
    // AddToComfort (two hits on humans: disciplinetgt_001's and _002's
    // Hit_Human): the victim joins the comfort list as the hit lands
    // (AddToComfortList, 0x10323630, from 0x101de95d) and leaves it as the
    // hit ends or it dies (RemoveFromComfortList, 0x10323770): idle NPCs
    // come to comfort it (game::NpcComfort).
    bool comfort = false;
    std::string effect;       // Its trait effect group on the target, off when it ends.
    float damage = 0;         // Dmg_Health dealt.
    double until = 0;         // When it ends; below 0, not by time.
    bool remove_on_damage = false, remove_on_bump = false;
    std::string end_schedule, interrupt_schedule; // OnEnd's and OnInterrupt's AI_Schedule.
    bool interrupted = false; // Ended by damage or a bump rather than its time.
    // It gave a HealthBuffer (Blood Shield): it ends when that is spent.
    bool buffer = false;
    // Presence's: laid on whoever stands near its bearer, not cast
    // (update_presence). It lies beside whatever other hit holds the
    // target, and ends when the target is out of the power's Range or the
    // Presence is over.
    bool aura = false;
};

enum class UseOutcome {
    Used,       // Cast: the hits begun (take_begun), or none when no one was affected.
    NoTarget,   // Aimed at no one.
    Recovering, // Its RecoveryTime is not up.
    NoBlood,    // Short of its BloodCost.
};

// A power's projectile in flight (Blood Strike's bolt, the blood shot's
// return): it lands its hit on `target` when it arrives.
struct DisciplineFlight {
    std::string power, name; // The power's InternalName and Name.
    EntityId caster = kNoEntity, target = kNoEntity;
    formats::Vec3 from{};    // Where it left.
    double started = 0, arrives = 0; // World times.
    std::string particle, model, sound; // The Projectile block's.
    // ParticleDiesOnHit: the particle goes as it arrives; else it stops and
    // its live particles finish where it landed (Blood Strike's return:
    // its trail lies on the caster a moment). The original reads it with 0
    // for a block without it (vampire.dll 0x101dd573).
    bool particle_dies_on_hit = false;
    bool primary = true;
    std::uint32_t serial = 0; // Its own number, from 1, for the game to follow it by.
    // Syncs "DisciplineCastCounter" (the blood shot's return): its
    // target's cast count at launch (m_iTrackingSyncVal); -1 for none.
    int sync = -1;
    // Past the power's Range from where it left (0x101da7b0), at this
    // time it goes without landing; below 0, never.
    double out_of_range = -1;
    formats::Vec3 last{}; // Where it was at the last advance.
    // Gone without landing (take_broken): why, and where.
    enum class Broken {
        No,
        Blocked,     // It struck the world or a brush entity (its Touch, 0x101da020).
        OutOfRange,  // Past its power's Range.
        Interrupted, // Its target cast again (InterruptProjectile, 0x101e39b0).
    };
    Broken broken = Broken::No;
    formats::Vec3 at{};
};

// The hits of the player's powers on others.
class DisciplineHits {
public:
    // The player casts `power` at `target` (the one aimed at; kNoEntity for
    // a power that spreads from the caster): the blood paid and the
    // recovery started, then each affected character's hit picked and
    // applied: its damage (Dmg_Health, a percent of Max_Health), its
    // effect, its duration; the power's supernatural act registered. A
    // power with a Projectile flies first (take_flights) and lands on
    // arrival.
    UseOutcome use(World& world, Player& player, const formats::DisciplineTarget& power, EntityId target,
                   std::mt19937& rng);
    // A character casts `power` (an InternalName) on itself, as an NPC's
    // SetBloodShieldDiscipline 1 does (CAI_BaseNPCTroika, 0x102c32d0: the
    // disciplines' manager's cast, 0x101e3380, with the NPC as caster and
    // target): no blood, no recovery; its hit lands at once. False for no
    // such power.
    bool cast_on_self(World& world, std::string_view power, EntityId caster);
    // A character casts `power` (an InternalName) on another, by the same
    // cast of the manager's (0x101e3380): Python's DialogDiscipline
    // (0x10198310), which no script of the game or the mods read calls. No
    // blood, no recovery, no aim, no range; its hit lands at once. False
    // for no such power.
    bool cast_on(World& world, std::string_view power, EntityId caster, EntityId target);
    // Ends `target`'s hit of `power`, as it would end on its own (its
    // OnEnd); SetBloodShieldDiscipline 0 (0x101e3af0).
    void end_on(World& world, std::string_view power, EntityId target);
    // Ends every power's hit on `target` so, its own (Blood Shield) and
    // others' (0x101e3c80).
    void end_all_on(World& world, EntityId target);
    // Blood Boil's end on its victim (TASK_DIE_EXPLODE_GIB, vampire.dll
    // 0x102abb89; docs/scripting/disciplines.md#blood-boil): it bursts
    // unless it is a boss (BloodExplode, 0x1033d4b0: it casts
    // Thaumaturgy_Bloodboil_Explode_Inner and _Outer from itself, on whoever
    // stands within 250 units and 250 to 500), then dies as `killer`'s kill
    // and its corpse is blown apart (Event_Gibbed, CorpseGib: gib_corpse).
    void blood_explode(World& world, EntityId victim, EntityId killer);
    // The bursts since the last call: where, and the inner blast's power
    // (its Effect_Src_Hit, the nova, is the game's to show).
    struct Burst {
        EntityId victim = kNoEntity;
        formats::Vec3 at{};
        std::string power;
        std::string gib_particle; // Its template's DeathGibParticle (empty: the default).
    };
    std::vector<Burst> take_bursts() { return std::exchange(bursts_, {}); }
    // Ends the hits whose time is up, lands the flights that have arrived,
    // and keeps Presence (update_presence).
    void advance(World& world);
    // Presence about its bearer (docs/scripting/disciplines.md#presence).
    // Fx_Presence, which Discipline (Presence-Awe) raises while
    // Active_Presence is up, has a character on the list of those with
    // Presence about them (AddToPresenceList, vampire.dll 0x10323370): the
    // player, or an NPC a map gave it to (SetScriptedDiscipline). Every
    // other character, the player too, looks at that list every 0.2 to 0.4
    // seconds
    // (CBaseCombatCharacter::UpdatePresenceEffect, 0x10322b40):
    // - the level's power (Presence_Level1 to 5) lands its hit on it while
    //   it stands within the power's Range (150 to 700) in sight of the
    //   bearer, is no friend of theirs and is not under that hit already
    //   (0x101e34c0, CanAffect 0x101e1a60); out of the Range, the hit ends.
    //   So the chance to be mesmerized is rolled once each time it comes
    //   within reach;
    // - of several bearers' in reach, OpenBL lands the highest level's;
    // - within the discipline's Presence_Effect_Radius (512 to 1024), one
    //   who is no friend has the level as its presence_penalty, a friend
    //   its presence_benefit by Presence_Combat_Benefit (3 near to 1 far,
    //   over Presence_Combat_Ranges' ten bands), the highest of several;
    // - the player among the enemies has their view shaken and punched, the
    //   more the nearer (Presence_Jitter_Scalar and _Speed).
    // With no one on the list every Presence hit ends and the numbers go.
    void update_presence(World& world);
    // *OpenBL's* (Alternative Balancing; agreed with the owner on
    // 2027-01-02; docs/scripting/disciplines.md#presence-beyond): what the
    // player's own Presence does besides, by its level, to those under its
    // hit. Never to the player, nor by an NPC's Presence. Off: the original's.
    // - Their blows and shots come slower (Character::presence_pace).
    // - They falter (take_falters): as they come within reach, and those who
    //   fight the player now and then after.
    // - Who fights the player is rolled for anew every kPresenceRoll seconds
    //   in reach, not once: for the trance by the power's own chances, and at
    //   levels 4 and 5 for fear (the power's Hit_Human_Afraid, which nothing
    //   in the shipped files deals). Both have an end, a blow breaks the
    //   trance, and neither comes again for kPresenceRest seconds.
    bool presence_beyond = true;
    // OpenBL's (part of Alternative Balancing, agreed with the owner on
    // 2027-01-02; docs/scripting/disciplines.md#fortitude-beyond): what the
    // player's own Fortitude does besides its soak (Player::braced): it
    // takes its part of what nothing soaks, and holds the player up. Off:
    // the original's.
    bool fortitude_beyond = true;
    static constexpr double kPresenceRoll = 5.0;  // Seconds from one roll to the next.
    static constexpr double kPresenceRest = 5.0;  // After a trance or a fright.
    static constexpr double kTranceLeast = 6.0, kTranceMost = 9.0;
    static constexpr double kFearLasts = 8.0;
    // How one in reach stands to the player; only the game knows their fights.
    struct PresenceFoe {
        bool fights = false;  // It fights the player,
        bool alone = false;   // with nobody at its side.
        bool steady = false;  // Never put to flight (a fight or a part of its own).
    };
    void set_presence_foe(std::function<PresenceFoe(EntityId)> foe) { presence_foe_ = std::move(foe); }
    // Those who falter now, since the last call.
    std::vector<EntityId> take_falters() { return std::exchange(falters_, {}); }
    // What the player's Presence has people think of them, in points of a
    // hundred: the data's Reaction (Presence-Awe) +20 and (Presence-General)
    // +10 a level above the first, which nothing in the original reads. 0
    // without it, out of its effect radius, for bosses and whoever it has no
    // effect on.
    int presence_awe(World& world, EntityId id) const;
    const std::vector<DisciplineFlight>& flights() const { return flights_; }
    std::vector<DisciplineFlight> take_flights() { return std::exchange(flights_begun_, {}); }
    // The flights gone without landing since the last call
    // (DisciplineFlight::broken), for the game to end their particle and
    // model and play an interrupted one's Effect_Src_Proj_Interrupt.
    std::vector<DisciplineFlight> take_broken() { return std::exchange(broken_, {}); }
    // Where a flight is at `now`: on the straight line from where it left
    // to its target's chest (the player's eyes), as far as its time has
    // gone.
    static formats::Vec3 flight_point(const World& world, const DisciplineFlight& f, double now);
    // How many aimed powers `caster` has cast that reached someone
    // (m_iDisciplineCastCounter, raised by ActivateEffect_Trigger at
    // 0x101e3011).
    int cast_count(EntityId caster) const {
        const auto it = cast_counts_.find(caster);
        return it == cast_counts_.end() ? 0 : it->second;
    }
    // ShouldRemove_OnTakeDamage and _OnWasBumped: the hits on `victim` so marked end.
    void on_damage(World& world, EntityId victim);
    void on_bump(World& world, EntityId victim);
    // A power's callback (CVTgt_DisciplineFXMgr_t, 0x101e3e70, from the
    // animation event 4020 its victim plays, CBaseCombatCharacter::
    // HandleAnimEvent 0x1032e330; its options the power's InternalName):
    // while `target` is under `power`'s hit, that hit table's OnCallback
    // block applied, its caster the attacker: Dmg_Health, a percent of
    // Max_Health (Thaumaturgy's Purge: humans take their damage as they
    // vomit). Its damage, 0 when none.
    float callback(World& world, EntityId target, std::string_view power);
    const std::vector<DisciplineHit>& hits() const { return hits_; }
    const DisciplineHit* on(EntityId target) const;
    // Since the last call: the hits begun, and those ended (`interrupted`
    // says how), for the game's particles, sounds and NPC states.
    std::vector<DisciplineHit> take_begun() { return std::exchange(begun_, {}); }
    std::vector<DisciplineHit> take_ended() { return std::exchange(ended_, {}); }
    // When `power` (by InternalName) may be used again; 0 if at once.
    double ready_at(std::string_view power) const;

private:
    // `power` reaches `id` (the one aimed at when `primary`): its hit picked and applied.
    // With `as`, the hit table it names, for its seconds.
    struct LandAs {
        std::string table;
        double seconds = -1; // Below 0: the table's Duration.
        bool breaks = false; // A blow ends it.
        bool flinch = true;
    };
    void land(World& world, const formats::DisciplineTarget& power, EntityId caster, EntityId id, bool primary,
              const LandAs* as = nullptr);
    // The player's Presence on `id` (presence_beyond): its hit begun, or with
    // one held already (`again`) the next roll and falter.
    void sway(World& world, const formats::DisciplineTarget& power, EntityId caster, EntityId id, bool again);
    // `power` sent at `id` from `from` (one with a Projectile), to land on arrival.
    void launch(World& world, const formats::DisciplineTarget& power, EntityId caster, EntityId id,
                const formats::Vec3& from, bool primary);
    // A Trigger_Casting block: its power cast from `from` at `caster`.
    void cast_back(World& world, const formats::DisciplineBlock& casting, EntityId caster, EntityId from);
    void end(World& world, std::size_t index, bool interrupted);
    std::vector<DisciplineHit> hits_, begun_, ended_;
    std::vector<DisciplineFlight> flights_, flights_begun_, broken_;
    std::map<EntityId, int> cast_counts_;
    HitPicks picks_; // The Counts of the cast now (its stamp raised by each cast).
    std::uint32_t next_serial_ = 1;
    std::map<std::string, double> ready_;
    // A power's spread (Affects Radius or Cone) from `from`: everyone
    // within its Range (else MaxRadius) and not nearer than MinRadius.
    void cast_spread(World& world, const formats::DisciplineTarget& power, EntityId from);
    std::vector<Burst> bursts_;
    std::map<EntityId, double> presence_next_; // When each character next looks at the Presence about it.
    std::set<EntityId> presence_marked_;       // Those with a penalty or a benefit of it now.
    bool presence_on_ = false;
    struct Sway {
        bool rolled = false;
        double next_roll = 0;   // No trance and no fright before.
        double next_falter = 0;
    };
    std::map<EntityId, Sway> swayed_; // While the player's Presence lasts.
    std::function<PresenceFoe(EntityId)> presence_foe_;
    std::vector<EntityId> falters_;
    // A power's `points` on `id` (0x101de2f0), soaked by its armour and
    // Fortitude (soaked_discipline): what was left of them.
    float hurt_by_power(World& world, EntityId id, const Character& victim, float points, EntityId by);
    std::mt19937 rng_{20041116};
};

} // namespace openbl::sim
