#include "openbl/game/ghoul_crouchers.hpp"

#include "openbl/sim/character.hpp"
#include "openbl/sim/npc.hpp"

#include <algorithm>

namespace openbl::game {

void GhoulCrouchers::reset() {
    counted_ = 0;
    crouchers_.clear();
    log_.clear();
}

void GhoulCrouchers::say(const sim::Entity& e, std::string_view what) {
    log_.push_back((e.targetname().empty() ? std::string(e.classname()) : std::string(e.targetname())) + " " +
                   std::string(what));
}

bool GhoulCrouchers::driving(sim::EntityId id) const {
    const auto it = crouchers_.find(id);
    return it != crouchers_.end() && !it->second.dead && (it->second.doing != Doing::None || !it->second.out);
}

void GhoulCrouchers::interrupt(sim::EntityId id) {
    if (const auto it = crouchers_.find(id); it != crouchers_.end()) {
        it->second.doing = Doing::None;
    }
}

void GhoulCrouchers::choose(sim::World& world, NpcActions& actions, sim::EntityId id, Croucher& c,
                            float time) {
    // SelectSchedule (0x1037bd60).
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    const sim::Npc::Croucher* state = npc ? npc->croucher() : nullptr;
    if (!state) {
        return;
    }
    const int type = std::clamp(state->unaware, 0, 3);
    if (!state->disturbed) {
        // SCHED_VGHOUL_CROUCHER_UNAWARE: TASK_VGHOUL_CROUCHER_PLAY_UNAWARE_ACTIVITY
        // (StartTask, 0x1037b8b0) resets the idle as the ideal activity
        // (ResetIdealActivity, 0x10289ee0); done when its sequence finishes,
        // which a loop does each time it comes round. Chosen again, it is
        // reset again: the loop starts afresh and, a change of activity
        // from ACT_RESET, says its sound again (Madness_Loop, Crying_Loop,
        // Laugh_Insane_Loop: the Unofficial Patch's files under
        // character/monster, cut to the loops' lengths; vanilla ships none
        // there, so its crouchers say nothing).
        const auto info = actions.sequence(world, id, kIdle[type]);
        if (!info || !actions.restart_loop(world, id, kIdle[type], time)) {
            // The task fails (0x15): it stands, and tries again.
            if (!c.failed) {
                say(*npc, std::string("has no ") + kIdle[type]);
                c.failed = true;
            }
            c.doing = Doing::None;
            return;
        }
        c.loop = std::max(info->duration, kThink);
        c.until = time + c.loop;
        c.doing = Doing::Unaware;
        return;
    }
    if (!state->exited) {
        // SCHED_VGHOUL_CROUCHER_UNAWARE_EXIT: the get-out; out as it ends,
        // or at once if its model has none (the task fails, out first).
        const auto info = actions.sequence(world, id, kGetOut[type]);
        if (!info || !actions.play(world, id, {kGetOut[type]}, time, std::nullopt, false)) {
            npc->croucher_exited(world);
            c.out = true;
            c.doing = Doing::None;
            actions.stop(world, id);
            return;
        }
        say(*npc, "gets out of its madness");
        c.doing = Doing::GetOut;
        c.until = time + info->duration;
        return;
    }
    // Out: CNPC_VHumanCombatant's schedules (game::NpcCombat), from its
    // idle.
    if (c.doing != Doing::None) {
        actions.stop(world, id);
    }
    c.doing = Doing::None;
}

void GhoulCrouchers::update(sim::World& world, NpcActions& actions, float time,
                            const std::function<bool(sim::EntityId)>& taken) {
    for (; counted_ < world.entity_count(); ++counted_) {
        const auto id = static_cast<sim::EntityId>(counted_);
        const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(id));
        if (npc && npc->ghoul_croucher() && !npc->removed()) {
            Croucher c;
            c.out = npc->croucher()->exited;
            c.disturbed = npc->croucher()->disturbed;
            crouchers_.emplace(id, c);
        }
    }
    for (auto it = crouchers_.begin(); it != crouchers_.end();) {
        const sim::EntityId id = it->first;
        Croucher& c = it->second;
        auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
        if (!npc || npc->removed()) {
            it = crouchers_.erase(it);
            continue;
        }
        ++it;
        const sim::Character* ch = world.character(id);
        if (!ch || sim::dead(*ch)) {
            c.dead = true;
            c.doing = Doing::None;
            continue;
        }
        const sim::Npc::Croucher& state = *npc->croucher();
        c.out = state.exited;
        if (state.disturbed && !c.disturbed) {
            say(*npc, "is disturbed");
        }
        c.disturbed = state.disturbed;
        if (npc->hidden() || npc->think_disabled()) {
            continue; // It does not think.
        }
        if (taken && taken(id)) {
            c.doing = Doing::None;
            continue;
        }
        if (time < c.next_think) {
            continue;
        }
        c.next_think = time + kThink;
        switch (c.doing) {
        case Doing::Unaware:
            if (time >= c.until) {
                choose(world, actions, id, c, time);
            }
            break;
        case Doing::GetOut:
            if (time >= c.until) {
                npc->croucher_exited(world);
                c.out = true;
                c.doing = Doing::None;
                choose(world, actions, id, c, time);
            }
            break;
        case Doing::None:
            // Out, it is the fight's; else (a reaction played over it) it
            // waits for the reaction to end.
            if (!c.out && !actions.reacting(id)) {
                choose(world, actions, id, c, time);
            }
            break;
        }
    }
}

} // namespace openbl::game
