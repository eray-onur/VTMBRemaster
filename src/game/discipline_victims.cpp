#include "openbl/game/discipline_victims.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/world.hpp"

namespace openbl::game {
namespace {

std::string name_of(const sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    return e ? (e->targetname().empty() ? e->classname() : e->targetname()) : std::string("?");
}

} // namespace

void DisciplineVictims::begin(sim::World& world, NpcActions& actions, NpcCombat& combat, NpcReactions& reactions,
                              const sim::DisciplineHit& hit, float time) {
    const std::string& s = hit.schedule;
    const std::string who = name_of(world, hit.target);
    if (s.empty() || !world.entity(hit.target)) {
        return;
    }
    Victim v;
    v.schedule = s;
    if (formats::iequals(s, "SCHED_TROIKA_D_TRANCE") || formats::iequals(s, "SCHED_TROIKA_D_MESMERIZE")) {
        v.oblivious = true;
        combat.interrupt(hit.target);
        if (!actions.loop(world, hit.target, "ACT_DISPOSITION_MESMERIZED", time)) {
            actions.stop(world, hit.target);
        }
        log_.push_back(who + " entranced (" + hit.name + ")");
    } else if (formats::iequals(s, "SCHED_TROIKA_D_HYSTERIA") || formats::iequals(s, "SCHED_TROIKA_D_PURGE")) {
        const bool laugh = formats::iequals(s, "SCHED_TROIKA_D_HYSTERIA");
        v.oblivious = true;
        combat.interrupt(hit.target);
        v.loop_activity = laugh ? "ACT_LAUGH_IDLE" : "ACT_VOMIT_IDLE";
        v.getout_activity = laugh ? "ACT_LAUGH_GETOUT" : "ACT_VOMIT_GETOUT";
        if (actions.play(world, hit.target, {laugh ? "ACT_LAUGH_INTO" : "ACT_VOMIT_INTO"}, time)) {
            v.phase = Phase::Into;
        } else if (!actions.loop(world, hit.target, v.loop_activity, time)) {
            actions.stop(world, hit.target);
        }
        if (!laugh) {
            // TASK_SUPERNATURAL_ACT 2: the purge is a supernatural act of 2
            // for 2 seconds where the victim stands, the player its offender.
            if (const sim::Player* p = world.player()) {
                world.reactions().add_static_act({true, world.entity(hit.target)->position(), 2,
                                                  world.time() + 2.0, p->id(), hit.target});
            }
        }
        log_.push_back(who + (laugh ? " laughs (" : " purges (") + hit.name + ")");
    } else if (formats::iequals(s, "SCHED_TROIKA_D_BLOODSHOT_KNOCKBACK")) {
        // Struck by the player: a fighter turns on them, the rest flee.
        combat.provoke(world, hit.target);
        combat.recoil(world, actions, hit.target, time);
        if (!combat.fighting(hit.target)) {
            reactions.struck(world, actions, hit.target, time);
        }
        log_.push_back(who + " knocked back (" + hit.name + ")");
        return; // Over as it lands: nothing held.
    } else if (formats::iequals(s, "SCHED_TROIKA_D_AFRAID")) {
        reactions.struck(world, actions, hit.target, time);
        log_.push_back(who + " afraid (" + hit.name + ")");
        return;
    } else if (formats::iequals(s, "SCHED_TROIKA_D_BERSERK")) {
        combat.provoke(world, hit.target);
        log_.push_back(who + " berserk (" + hit.name + ")");
        return;
    } else {
        log_.push_back(who + ": " + s + " not built (" + hit.name + ")");
        return;
    }
    victims_[hit.target] = std::move(v);
}

void DisciplineVictims::end(sim::World& world, NpcActions& actions, const sim::DisciplineHit& hit, float time) {
    const auto it = victims_.find(hit.target);
    if (it == victims_.end()) {
        return;
    }
    Victim& v = it->second;
    const std::string& after = hit.interrupted ? hit.interrupt_schedule : hit.end_schedule;
    log_.push_back(name_of(world, hit.target) + (hit.interrupted ? " broken out of " : " out of ") + hit.name);
    if (v.phase == Phase::Into || v.phase == Phase::Loop) {
        if (!v.getout_activity.empty() && actions.play(world, hit.target, {v.getout_activity}, time)) {
            v.phase = Phase::GetOut;
            v.oblivious = false;
            v.schedule = after;
            return;
        }
    }
    if (formats::iequals(after, "SCHED_TROIKA_DISORIENTED")) {
        disorient(world, actions, hit.target, v, time);
    } else {
        actions.stop(world, hit.target);
        victims_.erase(it);
    }
}

void DisciplineVictims::disorient(sim::World& world, NpcActions& actions, sim::EntityId id, Victim& v, float time) {
    v.oblivious = false;
    v.phase = Phase::Disoriented;
    if (actions.play(world, id, {"ACT_DISORIENTED"}, time)) {
        v.until = time + 10.0f; // Until the sequence is over, at most this.
    } else {
        actions.stop(world, id);
        v.until = time;
    }
}

void DisciplineVictims::update(sim::World& world, NpcActions& actions, float time) {
    for (auto it = victims_.begin(); it != victims_.end();) {
        Victim& v = it->second;
        const sim::EntityId id = it->first;
        bool done = false;
        switch (v.phase) {
        case Phase::Into:
            if (!actions.reacting(id)) {
                v.phase = Phase::Loop;
                if (!actions.loop(world, id, v.loop_activity, time)) {
                    actions.stop(world, id);
                }
            }
            break;
        case Phase::Loop:
            break;
        case Phase::GetOut:
            if (!actions.reacting(id)) {
                if (formats::iequals(v.schedule, "SCHED_TROIKA_DISORIENTED")) {
                    disorient(world, actions, id, v, time);
                } else {
                    actions.stop(world, id);
                    done = true;
                }
            }
            break;
        case Phase::Disoriented:
            if (!actions.reacting(id) || time >= v.until) {
                actions.stop(world, id);
                done = true;
            }
            break;
        }
        if (done) {
            it = victims_.erase(it);
        } else {
            ++it;
        }
    }
}

bool DisciplineVictims::held(sim::EntityId id) const {
    const auto it = victims_.find(id);
    return it != victims_.end() && it->second.oblivious;
}

} // namespace openbl::game
