#pragma once

// The victims of the player's powers aimed at others
// (docs/scripting/disciplines.md#powers-aimed-at-others): each hit's
// AI_Schedule played as vampire.dll's schedules run it. Most are a chain
// on an oblivious victim: a way in, a loop while the hit lasts, a way out,
// then SCHED_TROIKA_DISORIENTED (ACT_DISORIENTED once), its death as the
// player's kill, or nothing. The rest: a knockback (the blood shot, the
// beetle), flight (afraid), a turn on the player (berserk), forgetting
// (brainwipe), following the caster (possession). A hit's OnEnd schedule
// follows when it ends by its time (the suicides after possession,
// berserk and Bedlam; the ravens' disoriented end).
//
// The one the player has fed on stands dazed the same way with no power
// behind it (let_go; docs/scripting/feeding.md#the-daze), and so does one
// with a stake through its heart, frozen (stake; OpenBL's,
// docs/scripting/melee.md#staking).

#include "openbl/game/copy_props.hpp"
#include "openbl/sim/discipline_targets.hpp"

#include "openbl/sim/entity.hpp"

#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::sim {
class World;
}

namespace openbl::game {

class NpcActions;
class NpcCombat;
class NpcReactions;

// Dominate's Possession on `victim` (DoPossession, vampire.dll 0x102c51a0;
// docs/scripting/followers.md#possession): its fight forgotten, fists
// given when it holds no weapon (the troika's 0x102b5b20), the player
// liked ("player D_LI 99") when the caster is the player, the caster its
// follower boss of type Combat, and no more talking (NO_DIALOG_PERSISTENT).
// It then fights whoever hates the caster, as a follower does.
void possess(sim::World& world, NpcCombat& combat, sim::EntityId victim, sim::EntityId caster);

class DisciplineVictims {
public:
    // A hit begun: its schedule starts on the victim at `time`. With a Flinch
    // the victim jerks away from the caster; with a Knockback, or one of the
    // schedules that are one (BLOODSHOT_KNOCKBACK, BURROWING_BEETLE), it is
    // knocked back a step first (docs/scripting/disciplines.md#knocked-back).
    // True if it was.
    bool begin(sim::World& world, NpcActions& actions, NpcCombat& combat, NpcReactions& reactions,
               const sim::DisciplineHit& hit, float time);
    // A hit over, by its time or broken: the way out and the end's schedule.
    void end(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::DisciplineHit& hit, float time);
    // The schedule of a chain put on an NPC by a script (ChangeSchedule),
    // no hit behind it: its loop, if it has one, goes on until the next.
    // False if no chain has the name.
    bool schedule(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id,
                  const std::string& schedule, float time) {
        return start_chain(world, actions, combat, id, schedule, "ChangeSchedule", time);
    }
    // The player has let go of `id`, which has blood left
    // (CBaseCombatCharacter::FeedInterrupt, 0x1033a9e0): unless it hates
    // them, SCHED_TROIKA_MESMERIZED from the end of the embrace on
    // (`grappled`), dazed for 30 to 150 s or until it is hurt
    // (docs/scripting/feeding.md#the-daze).
    void let_go(const sim::World& world, const NpcCombat& combat, sim::EntityId id);
    // A stake through the heart of `id` (OpenBL's;
    // docs/scripting/melee.md#staking): it clutches at its chest and stands
    // so, frozen, sim::kStakedFor seconds or until sim::Npc::staked is
    // cleared by what strikes it, its disciplines ended; then
    // ACT_DISORIENTED, and it is itself again. Fed on meanwhile, the time
    // waits, and the letting go ends it. False if something holds it already.
    bool stake(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, float time);
    // Whether it stands so.
    bool staked(sim::EntityId id) const {
        const auto it = victims_.find(id);
        return it != victims_.end() && it->second.stake;
    }
    // Whether an NPC is still in the embrace: its schedule waits (NPCThink,
    // 0x1026ca80, runs no AI on a grapple's victim).
    void set_grappled(std::function<bool(sim::EntityId)> grappled) { grappled_ = std::move(grappled); }
    // `id` has been hurt (COND_LIGHT_DAMAGE, any damage over 0, _HEAVY_ and
    // _REPEATED_DAMAGE): a chain these interrupt ends at once.
    void hurt(sim::World& world, NpcActions& actions, sim::EntityId id);
    // Another schedule has been forced on `id` (ForceScheduleChange,
    // 0x102ae750): the chain it was in is no more.
    void replaced(sim::EntityId id);
    // To `time`: the chains' phases and ends, and the victims made oblivious
    // by them or by a knockback let go once that is over.
    void update(sim::World& world, NpcActions& actions, NpcCombat& combat, float time);
    // Held by a power: oblivious, neither fighting nor reacting.
    bool held(sim::EntityId id) const;
    // On its way to a death the power deals (Blood Boil's burst, the
    // suicides): no blow makes it dodge, block or flinch out of it.
    bool doomed(sim::EntityId id) const;
    // *OpenBL's:* put to flight by the player's Presence
    // (sim::DisciplineHits::presence_beyond), till that is over: it runs and
    // cowers, struck or not, and does not fight.
    bool afraid(sim::EntityId id) const { return afraid_.contains(id); }
    // *OpenBL's:* `id` falters under it: the daze the powers' files name and
    // leave out (ACT_PRESENCE_DAZED, for the second they give it).
    static constexpr float kFalter = 1.0f;
    void falter(const sim::World& world, sim::EntityId id);
    // Possessed (its hit still on): it follows and fights for the caster,
    // and fears nothing.
    bool possessed(sim::EntityId id) const { return possessed_.count(id) != 0; }
    // Calmed (D_CALM): a hit naming it as its AI_NPCFlag (Presence's
    // mesmerize) sets it (0x101de6e1), and it stays: the hit's end clears
    // the flag from the wrong word (0x101def45), so the calm is for good.
    // A calmed NPC's idle lines are Upset (docs/scripting/voices.md#idle-lines).
    bool calm(sim::EntityId id) const { return calm_.count(id) != 0; }
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }
    // The summoned creatures copying the victims (the Ravens', the Spectral
    // Wolves', the Bloodsuckers'), for the client to draw.
    const CopyProps& copies() const { return copies_; }
    // Victims that dropped their weapon as their chain went on (Pestilence's
    // TASK_DROP_ALL_WEAPONS), for the client to take it from their hand.
    std::vector<sim::EntityId> take_disarmed() { return std::exchange(disarmed_, {}); }
    // The expression a hit put on `id`'s face (its table's Expression), at
    // world time `now`; empty when none is on.
    std::string_view expression(sim::EntityId id, double now) const {
        const auto it = expressions_.find(id);
        return it == expressions_.end() || (it->second.until >= 0 && now >= it->second.until)
                   ? std::string_view()
                   : std::string_view(it->second.name);
    }
    // Gestures the hits and their ends played over their victims
    // (Gesture_Anim), the player among them: an activity begun at a world
    // time, stretched to its seconds (0: its own length). Over ones go at the
    // next update.
    struct Gesture {
        sim::EntityId id = sim::kNoEntity;
        std::string activity;
        double start = 0;
        float seconds = 0;
    };
    const std::vector<Gesture>& gestures() const { return gestures_; }

private:
    // What follows the chain: nothing, the disoriented end, or death as the
    // player's kill (TASK_DIE_DUE_TO_PLAYER).
    enum class After { None, Disoriented, Die, Then };
    enum class Phase { Into, Loop, GetOut, Disoriented, Dying };
    struct Victim {
        std::string name; // The power's.
        Phase phase = Phase::Loop;
        After after = After::None;
        std::string loop_activity, getout_activity;
        bool oblivious = false;
        bool ended = false; // The hit is over: the way out is playing or due.
        float until = -1;   // The disoriented end's or the death's cap, when playing them.
        std::string then;   // After::Then: the OnEnd's schedule, a chain of its own.
        bool explode = false; // After::Die by bursting (Blood Boil).
        bool timed = false;   // The way in ends at `until` alone, not when nothing plays.
        float lasts = -1;     // The loop's own length, from when it begins (the knockout's); under 0 none.
        float loop_until = -1; // When such a loop ends.
        bool knockout = false; // ONE_HIT_KILL while the chain is on (TASK_KNOCKOUT to TASK_UNKNOCKOUT).
        bool wakes = false;   // Hurt, it is over (hurt()).
        bool stake = false;   // A stake through its heart (stake()).
        bool gripped = false; // And fed on since.
        bool burns = false;   // Pestilence's: burnt away and disarmed as the way in ends.
        float copy_fade = 0;  // Its creatures' fade before the way out (seconds; 0 none).
    };
    void gesture(sim::World& world, const formats::DisciplineBlock& block, sim::EntityId target);
    void start(sim::World& world, NpcActions& actions, NpcCombat& combat, NpcReactions& reactions,
               const sim::DisciplineHit& hit, float time);
    bool knock_back(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::DisciplineHit& hit, float time);
    // The chain of `schedule` on `target` begun; false if it names none.
    bool start_chain(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId target,
                     const std::string& schedule, const std::string& name, float time);
    void leave(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Victim& v, float time);
    void finish(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Victim& v, float time);
    void burn_and_drop(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id);
    // The staked `id`'s next moment; `v` may be gone after it.
    void run_stake(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Victim& v, float time);
    std::map<sim::EntityId, Victim> victims_;
    // Let go by the player, the embrace not over yet.
    std::set<sim::EntityId> let_go_;
    std::function<bool(sim::EntityId)> grappled_;
    std::set<sim::EntityId> possessed_;
    std::set<sim::EntityId> afraid_;
    std::set<sim::EntityId> calm_;
    // Cut off from its squad by its hit (D_DISCONNECT_SQUAD), until the hit ends.
    std::set<sim::EntityId> cut_off_;
    // Made oblivious by its chain's schedule (sim::Npc::make_oblivious),
    // until that is over or on to the disoriented end (update).
    std::set<sim::EntityId> chain_held_;
    // Knocked out: sim::Npc::one_hit_kill set, until the chain is gone.
    std::set<sim::EntityId> knocked_out_;
    // Staked: sim::Npc::staked set and its face fixed, until that is over.
    std::set<sim::EntityId> staked_;
    // Made oblivious by a knockback, until its recoil or flinch has played
    // or this time has come.
    std::map<sim::EntityId, float> knocked_;
    static constexpr float kKnockedMost = 3.0f;
    std::vector<std::string> log_;
    CopyProps copies_;
    std::vector<sim::EntityId> disarmed_;
    struct Expression {
        std::string name;
        double until = -1; // World time; below 0, for good.
    };
    std::map<sim::EntityId, Expression> expressions_;
    std::vector<Gesture> gestures_;
};

} // namespace openbl::game
