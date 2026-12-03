#include "openbl/game/scripted_sequences.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/damage.hpp"

#include <algorithm>
#include <string>

namespace openbl::game {
namespace {

std::string name_of(const sim::Entity& e) {
    return e.targetname().empty() ? std::string(e.classname()) : e.targetname();
}

bool moving(sim::ScriptState s) {
    return s == sim::ScriptState::WalkToMark || s == sim::ScriptState::RunToMark ||
           s == sim::ScriptState::CustomMoveToMark;
}

// What the runner last started on an NPC is still what it plays.
struct Shown {
    static std::uint32_t of(const NpcActions& actions, sim::EntityId id) {
        const NpcActions::Playing* p = actions.playing(id);
        return p ? p->number : 0;
    }
};

constexpr int kTriesBeforePlanting = 3; // OpenBL's: a mark no way leads to is taken anyway.

} // namespace

void ScriptedSequences::reset(const NavGraph* graph) {
    graph_ = graph;
    scripts_.clear();
    counted_ = 0;
    puppets_.clear();
    log_.clear();
}

std::optional<formats::Vec3> ScriptedSequences::waypoint(sim::EntityId npc) const {
    const auto it = puppets_.find(npc);
    return it != puppets_.end() && moving(it->second.shown) && !it->second.planted ? it->second.walk.next
                                                                                   : std::nullopt;
}

bool ScriptedSequences::show(sim::World& world, NpcActions& actions, sim::EntityId npc, std::string_view name,
                             float time, float* ends_at) {
    const auto info = name.empty() ? std::nullopt : actions.sequence(world, npc, name);
    if (!info) {
        return false;
    }
    if (ends_at) {
        // Once, with its root motion when it is the action, held at its end.
        *ends_at = time + info->duration;
        return actions.play(world, npc, {std::string(name)}, time, 1.0f, true);
    }
    if (info->looping) {
        return actions.loop(world, npc, name, time);
    }
    return actions.play(world, npc, {std::string(name)}, time, 1.0f, false);
}

void ScriptedSequences::update(sim::World& world, NpcActions& actions, float time, float dt,
                               const std::function<bool(sim::EntityId)>& taken) {
    for (; counted_ < world.entity_count(); ++counted_) {
        if (dynamic_cast<sim::ScriptedSequence*>(world.entity(static_cast<sim::EntityId>(counted_)))) {
            scripts_.push_back(static_cast<sim::EntityId>(counted_));
        }
    }
    for (auto& [id, p] : puppets_) {
        p.seen = false;
    }
    for (const sim::EntityId id : scripts_) {
        auto* script = dynamic_cast<sim::ScriptedSequence*>(world.entity(id));
        if (!script || script->removed() || script->npc() == sim::kNoEntity) {
            continue;
        }
        const sim::EntityId npc_id = script->npc();
        auto* npc = dynamic_cast<sim::Npc*>(world.entity(npc_id));
        if (!npc || npc->removed() || npc->script() != id) {
            script->release(world);
            continue;
        }
        if (const sim::Character* c = world.character(npc_id); c && sim::dead(*c)) {
            log_.push_back(name_of(*script) + ": " + name_of(*npc) + " died");
            script->release(world);
            continue;
        }
        if (script->interruptible() && taken && taken(npc_id)) {
            log_.push_back(name_of(*script) + ": " + name_of(*npc) + " interrupted");
            script->cancel(world);
            continue;
        }
        Puppet& p = puppets_[npc_id];
        if (p.script != id || p.epoch != npc->script_epoch()) {
            const std::uint32_t number = p.number;
            p = Puppet{};
            p.script = id;
            p.epoch = npc->script_epoch();
            p.shielded = !script->interruptible();
            p.number = number;
        }
        p.seen = true;
        drive(world, actions, *script, *npc, p, time, dt);
    }
    // Those their scripts let go: back to their idle, unless something
    // else plays them already.
    for (auto it = puppets_.begin(); it != puppets_.end();) {
        if (it->second.seen) {
            ++it;
            continue;
        }
        if (it->second.number != 0 && Shown::of(actions, it->first) == it->second.number) {
            actions.stop(world, it->first);
        }
        it = puppets_.erase(it);
    }
}

void ScriptedSequences::drive(sim::World& world, NpcActions& actions, sim::ScriptedSequence& script, sim::Npc& npc,
                              Puppet& p, float time, float dt) {
    const sim::EntityId id = npc.id();
    const sim::ScriptState state = npc.script_state();
    const auto idle = [&] {
        actions.stop(world, id);
        p.number = 0;
    };
    switch (state) {
    case sim::ScriptState::WalkToMark:
    case sim::ScriptState::RunToMark:
    case sim::ScriptState::CustomMoveToMark: {
        const bool custom = state == sim::ScriptState::CustomMoveToMark;
        if (p.shown != state) {
            p.shown = state;
            log_.push_back(name_of(script) + ": " + name_of(npc) +
                           (state == sim::ScriptState::RunToMark ? " runs" : " walks") + " to the mark");
        }
        if (!p.planted) {
            if (time < p.retry_at) {
                return;
            }
            std::string activity =
                custom ? std::string(script.custom_move()) : state == sim::ScriptState::RunToMark ? "ACT_RUN" : "ACT_WALK";
            if (activity.empty() || !actions.has(world, id, activity)) {
                activity = "ACT_WALK";
            }
            const formats::Vec3 mark = script.position();
            auto arrived = npc_walk_to(world, actions, graph_, npc, p.walk, mark, activity, kReach, time, dt);
            p.number = Shown::of(actions, id);
            if (!arrived) {
                // No way there: it stands, and tries again; after a few
                // tries it is put on the mark all the same (OpenBL's, so
                // that what waits for the script goes on).
                idle();
                if (++p.tries < kTriesBeforePlanting) {
                    p.retry_at = time + 1.5f;
                    return;
                }
                log_.push_back(name_of(script) + ": no way to the mark for " + name_of(npc) + ", placed on it");
                arrived = true;
            }
            if (!*arrived) {
                return;
            }
            // Planted on the mark (TASK_PLANT_ON_SCRIPT), at the height it stands.
            npc.place(world, {mark[0], mark[1], npc.position()[2]}, npc.yaw());
            p.planted = true;
            p.walk = {};
            if (!custom) {
                idle();
            }
        }
        if (!npc_turn_to(world, npc, script.yaw(), dt)) {
            return;
        }
        p.planted = false;
        script.arrived(world);
        break;
    }
    case sim::ScriptState::FaceMark:
        if (p.shown != state) {
            p.shown = state;
            idle();
        }
        if (!npc_turn_to(world, npc, script.yaw(), dt)) {
            return;
        }
        script.arrived(world);
        break;
    case sim::ScriptState::Wait: {
        if (p.shown != state) {
            p.shown = state;
            // The pre-idle (TASK_WAIT_FOR_SCRIPT, 0x102868f2). The same
            // one-shot as the action: held on its first frame. None: what a
            // custom move left it in, else its idle.
            const std::string_view pre = script.pre_idle();
            bool shown = false;
            if (!pre.empty()) {
                const auto info = actions.sequence(world, id, pre);
                if (info && !info->looping && formats::iequals(pre, script.action())) {
                    shown = actions.play(world, id, {std::string(pre)}, time, 0.0f, false);
                } else {
                    shown = show(world, actions, id, pre, time);
                }
            } else if (!script.custom_move().empty() && p.number != 0) {
                shown = true;
            }
            if (shown) {
                p.number = Shown::of(actions, id);
            } else {
                idle();
            }
        }
        if (!script.ready(world)) {
            return;
        }
        script.begin_action(world);
        break;
    }
    case sim::ScriptState::Playing:
        if (p.shown != state) {
            p.shown = state;
            p.ends_at = time;
            const std::string_view action = script.action();
            // An action the model lacks is over at once (the original
            // plays its sequence 0).
            if (show(world, actions, id, action, time, &p.ends_at)) {
                p.number = Shown::of(actions, id);
                log_.push_back(name_of(script) + ": " + name_of(npc) + " plays " + std::string(action));
            } else if (!action.empty()) {
                log_.push_back(name_of(script) + ": " + name_of(npc) + " has no " + std::string(action));
            }
        }
        if (time < p.ends_at) {
            return;
        }
        if (!script.action_done(world)) {
            return; // Let go, or another script's now.
        }
        break;
    case sim::ScriptState::PostIdle: {
        if (p.shown != state) {
            p.shown = state;
            const std::string_view post = script.post_idle();
            const auto info = actions.sequence(world, id, post);
            p.ends_at = time;
            if (info && show(world, actions, id, post, time)) {
                p.number = Shown::of(actions, id);
                p.ends_at = info->looping && script.has(sim::script_flags::LoopPostIdle)
                                ? 1e30f
                                : time + std::max(info->duration, 0.1f);
            } else if (script.has(sim::script_flags::LoopPostIdle)) {
                p.ends_at = 1e30f; // Nothing to loop: it stands until something else wants it.
                idle();
            }
        }
        if (!script.next_queued()) {
            if (time < p.ends_at) {
                return;
            }
            if (script.has(sim::script_flags::LoopPostIdle)) {
                p.shown = sim::ScriptState::None; // Once more (PostIdleDone, 0x101a8640).
                return;
            }
        }
        script.post_idle_done(world);
        return;
    }
    default:
        return;
    }
    // On to what the script has it do next, at once.
    if (script.npc() == id && npc.script() == script.id()) {
        drive(world, actions, script, npc, p, time, 0.0f);
    }
}

} // namespace openbl::game
