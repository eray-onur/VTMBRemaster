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

// The schedules that are a chain on an oblivious victim (the server's,
// read with sched2.py): a way in played once, a loop while the hit
// lasts, a way out, and what follows. `act`: a supernatural act of that
// level for 2 seconds where the victim stands (TASK_SUPERNATURAL_ACT).
struct Chain {
    const char* schedule;
    const char* into;
    const char* loop;
    const char* getout;
    bool die;         // The way out is a death sequence, then TASK_DIE_DUE_TO_PLAYER.
    bool disoriented; // SCHED_TROIKA_DISORIENTED after.
    int act;
    const char* said;
};
constexpr Chain kChains[] = {
    {"SCHED_TROIKA_D_TRANCE", "", "ACT_DISPOSITION_MESMERIZED", "", false, true, 0, "entranced"},
    {"SCHED_TROIKA_D_MESMERIZE", "", "ACT_DISPOSITION_MESMERIZED", "", false, true, 0, "mesmerized"},
    {"SCHED_TROIKA_D_HYSTERIA", "ACT_LAUGH_INTO", "ACT_LAUGH_IDLE", "ACT_LAUGH_GETOUT", false, true, 0, "laughs"},
    {"SCHED_TROIKA_D_PURGE", "ACT_VOMIT_INTO", "ACT_VOMIT_IDLE", "ACT_VOMIT_GETOUT", false, true, 2, "purges"},
    {"SCHED_TROIKA_D_RAVENS", "ACT_RAVENS_INTO", "ACT_RAVENS_IDLE", "ACT_RAVENS_OUTOF", false, false, 0,
     "beset by ravens"},
    {"SCHED_TROIKA_D_SPECTRAL_WOLVES", "ACT_SPECTRAL_WOLF_INTO", "ACT_SPECTRAL_WOLF_IDLE", "ACT_SPECTRAL_WOLF_OUTOF",
     false, false, 0, "savaged by the wolf"},
    {"SCHED_TROIKA_D_SPECTRAL_WOLVES_ESCAPE", "ACT_SPECTRAL_WOLF_INTO", "ACT_SPECTRAL_WOLF_IDLE",
     "ACT_SPECTRAL_WOLF_OUTOF", false, false, 0, "fights the wolf off"},
    {"SCHED_TROIKA_D_BLOODSUCKERS_COMMUNION", "ACT_BLOODSUCKERS_COMMUNION", "", "", false, true, 0,
     "drained by the bats"},
    {"SCHED_TROIKA_SWAT_INSECTS", "ACT_PESTILENCE_INTO", "ACT_PESTILENCE_IDLE", "ACT_PESTILENCE_OUTOF", false, false,
     0, "swats at insects"},
    {"SCHED_TROIKA_D_PESTILENCE", "ACT_PESTILENCE_INTO", "ACT_PESTILENCE_IDLE", "ACT_PESTILENCE_OUTOF", true, false,
     0, "eaten by the pestilence"},
    {"SCHED_TROIKA_D_BLOODBOIL_EXPLODE", "ACT_CAULDRON_DEATH", "", "", true, false, 2, "boils"},
    {"SCHED_TROIKA_D_SUICIDE", "ACT_CHOKING", "", "", true, false, 2, "chokes"},
    {"SCHED_TROIKA_D_VISION_OF_DEATH", "ACT_VISION_OF_DEATH", "", "", true, false, 0, "sees death"},
    {"SCHED_TROIKA_D_POSSESSION", "", "ACT_IDLE", "", false, false, 0, "possessed (follows not yet)"},
    {"SCHED_TROIKA_D_MASS_HALLUCINATION", "", "ACT_IDLE", "", false, false, 0, "hallucinates"},
};

} // namespace

void DisciplineVictims::begin(sim::World& world, NpcActions& actions, NpcCombat& combat, NpcReactions& reactions,
                              const sim::DisciplineHit& hit, float time) {
    const std::string& s = hit.schedule;
    const std::string who = name_of(world, hit.target);
    const sim::Entity* e = world.entity(hit.target);
    if (s.empty() || !e) {
        return;
    }
    const sim::Player* p = world.player();
    // The ones that are no chain.
    if (formats::iequals(s, "SCHED_TROIKA_D_BLOODSHOT_KNOCKBACK") ||
        formats::iequals(s, "SCHED_TROIKA_D_BURROWING_BEETLE")) {
        // Struck by the player: a fighter turns on them, the rest flee.
        combat.provoke(world, hit.target);
        combat.recoil(world, actions, hit.target, time);
        if (!combat.fighting(hit.target)) {
            reactions.struck(world, actions, hit.target, time);
        }
        log_.push_back(who + " knocked back (" + hit.name + ")");
        return;
    }
    if (formats::iequals(s, "SCHED_TROIKA_D_AFRAID")) {
        reactions.struck(world, actions, hit.target, time);
        log_.push_back(who + " afraid (" + hit.name + ")");
        return;
    }
    if (formats::iequals(s, "SCHED_TROIKA_D_BERSERK")) {
        combat.provoke(world, hit.target);
        log_.push_back(who + " berserk (" + hit.name + ")");
        return;
    }
    if (formats::iequals(s, "SCHED_TROIKA_D_BRAINWIPE")) {
        // TASK_DISCONNECT_FROM_SQUAD, and the hit's calm: it forgets its fight.
        combat.forget(hit.target);
        log_.push_back(who + " forgets (" + hit.name + ")");
        return;
    }
    for (const Chain& chain : kChains) {
        if (!formats::iequals(s, chain.schedule)) {
            continue;
        }
        Victim v;
        v.name = hit.name;
        v.oblivious = true;
        v.after = chain.die ? After::Die : chain.disoriented ? After::Disoriented : After::None;
        v.loop_activity = chain.loop;
        v.getout_activity = chain.getout;
        combat.interrupt(hit.target);
        if (chain.act > 0 && p) {
            world.reactions().add_static_act(
                {true, e->position(), chain.act, world.time() + 2.0, p->id(), hit.target});
        }
        // The way in, held at its end when it is the whole and a death.
        const bool whole = *chain.loop == 0 && *chain.getout == 0;
        if (*chain.into != 0 &&
            actions.play(world, hit.target, {chain.into}, time, whole && chain.die ? std::optional<float>(1.0f) : std::nullopt)) {
            v.phase = Phase::Into;
            if (whole && chain.die) {
                v.until = time + 4.0f; // Held at its end: death by then.
            }
        } else if (*chain.loop != 0) {
            v.phase = Phase::Loop;
            if (!actions.loop(world, hit.target, chain.loop, time)) {
                actions.stop(world, hit.target);
            }
        } else {
            // Nothing to play: straight to what follows.
            v.phase = Phase::Into;
            v.until = time;
        }
        log_.push_back(who + " " + chain.said + " (" + hit.name + ")");
        victims_[hit.target] = std::move(v);
        return;
    }
    log_.push_back(who + ": " + s + " not built (" + hit.name + ")");
}

void DisciplineVictims::end(sim::World& world, NpcActions& actions, const sim::DisciplineHit& hit, float time) {
    const auto it = victims_.find(hit.target);
    if (it == victims_.end()) {
        return;
    }
    Victim& v = it->second;
    if (v.phase == Phase::Dying || v.phase == Phase::Disoriented || v.phase == Phase::GetOut) {
        return; // On its way out already.
    }
    log_.push_back(name_of(world, hit.target) + (hit.interrupted ? " broken out of " : " out of ") + hit.name);
    if (hit.interrupted) {
        // Broken by a blow or a bump: no way out, the interrupt's end at once.
        v.after = formats::iequals(hit.interrupt_schedule, "SCHED_TROIKA_DISORIENTED") ? After::Disoriented
                                                                                       : After::None;
        finish(world, actions, hit.target, v, time);
        return;
    }
    v.ended = true;
    if (v.phase == Phase::Loop) {
        leave(world, actions, hit.target, v, time);
    }
    // In the way in still: it leaves once that is over.
}

// The way out, then what follows.
void DisciplineVictims::leave(sim::World& world, NpcActions& actions, sim::EntityId id, Victim& v, float time) {
    if (!v.getout_activity.empty() &&
        actions.play(world, id, {v.getout_activity}, time, v.after == After::Die ? std::optional<float>(1.0f) : std::nullopt)) {
        v.phase = Phase::GetOut;
        v.oblivious = v.after == After::Die;
        v.until = time + 6.0f;
        return;
    }
    finish(world, actions, id, v, time);
}

// What follows the chain.
void DisciplineVictims::finish(sim::World& world, NpcActions& actions, sim::EntityId id, Victim& v, float time) {
    switch (v.after) {
    case After::Die: {
        const sim::Player* p = world.player();
        world.hurt_npc(id, 1.0e6f, 0, p ? p->id() : sim::kNoEntity);
        log_.push_back(name_of(world, id) + " dies");
        victims_.erase(id);
        return;
    }
    case After::Disoriented:
        v.oblivious = false;
        v.phase = Phase::Disoriented;
        v.until = time + (actions.play(world, id, {"ACT_DISORIENTED"}, time) ? 10.0f : 0.0f);
        return;
    case After::None:
        actions.stop(world, id);
        victims_.erase(id);
        return;
    }
}

void DisciplineVictims::update(sim::World& world, NpcActions& actions, float time) {
    for (auto it = victims_.begin(); it != victims_.end();) {
        Victim& v = it->second;
        const sim::EntityId id = it->first;
        const auto next = std::next(it);
        switch (v.phase) {
        case Phase::Into:
            if (!actions.reacting(id) || (v.until >= 0 && time >= v.until)) {
                if (!v.loop_activity.empty() && !v.ended) {
                    v.phase = Phase::Loop;
                    if (!actions.loop(world, id, v.loop_activity, time)) {
                        actions.stop(world, id);
                    }
                } else if (v.loop_activity.empty() && v.getout_activity.empty() && !v.ended &&
                           v.after != After::Die) {
                    // The way in is the whole, and the hit still holds: stand.
                    v.phase = Phase::Loop;
                    actions.stop(world, id);
                } else if (v.ended || v.after == After::Die) {
                    leave(world, actions, id, v, time);
                }
            }
            break;
        case Phase::Loop:
            break;
        case Phase::GetOut:
            if (!actions.reacting(id) || time >= v.until) {
                finish(world, actions, id, v, time);
            }
            break;
        case Phase::Disoriented:
            if (!actions.reacting(id) || time >= v.until) {
                actions.stop(world, id);
                victims_.erase(it);
            }
            break;
        case Phase::Dying:
            break;
        }
        it = next;
    }
}

bool DisciplineVictims::held(sim::EntityId id) const {
    const auto it = victims_.find(id);
    return it != victims_.end() && it->second.oblivious;
}

} // namespace openbl::game
