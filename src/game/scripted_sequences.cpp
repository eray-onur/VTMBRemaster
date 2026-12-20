#include "openbl/game/scripted_sequences.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/player.hpp"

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

// The sequence a script's pre-idle, action or post-idle plays. A name the
// model lacks plays its sequence 0 (StartSequence, vampire.dll 0x101a82d0:
// "unknown scripted sequence", then sequence 0): Grout's library ghoul is
// told lever_pull, has only lever_pull_idle, and pulls the sconce by it.
// OpenBL's: not when sequence 0 is the model's ragdoll pose (Giovanni's
// guards and Nadia at the secret door, Yukie, the Lotus tub guy, the
// Vesuvius patron); nothing then. None: none.
std::string playable(const sim::World& world, NpcActions& actions, sim::EntityId npc, std::string_view name) {
    if (name.empty() || actions.sequence(world, npc, name)) {
        return std::string(name);
    }
    const auto first = actions.first_sequence(world, npc);
    const auto ragdoll = actions.sequence(world, npc, "ACT_DIERAGDOLL");
    if (!first || (ragdoll && formats::iequals(ragdoll->label, first->label))) {
        return {};
    }
    return first->label;
}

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

void ScriptedSequences::take_schedules(sim::World& world, NpcActions& actions, float time) {
    for (const sim::World::ScheduleRequest& r : world.take_schedule_requests()) {
        sim::Entity* npc = world.entity(r.npc);
        const sim::Entity* goal = world.entity(r.goal);
        const sim::Entity* script = world.entity(r.script);
        if (!npc || !goal) {
            continue;
        }
        const std::string who = name_of(*npc), from = script ? name_of(*script) : std::string("aiscripted_schedule");
        // forcestate (0x101a991c): 1 idle, 2 alert, 3 combat. (OpenBL has
        // no combat state without an enemy: combat is alert until the NPC
        // has one.)
        if (r.state == 1 || r.state == 2 || r.state == 3) {
            world.perception().set_alert(r.npc, r.state != 1);
        }
        switch (r.schedule) {
        case 1:
        case 2:
        case 4:
        case 5: {
            // To the goal (ScheduledMoveToGoalEntity) at a walk (1, 4:
            // ACT_WALK) or a run (2, 5: ACT_RUN); 4 and 5 then follow the
            // path on from it (ScheduledFollowPath): its target's, and on.
            Scheduled s;
            s.gait = r.schedule == 1 || r.schedule == 4 ? "ACT_WALK" : "ACT_RUN";
            s.script = r.script;
            s.way.push_back(goal->position());
            if (r.schedule >= 4) {
                const sim::Entity* at = goal;
                for (int k = 0; k < 64 && at; ++k) {
                    const std::string_view next = at->value("target");
                    const auto found = next.empty() ? std::vector<sim::EntityId>{} : world.find_by_name(next);
                    at = found.empty() ? nullptr : world.entity(found.front());
                    if (at == goal) {
                        break; // A loop: once round.
                    }
                    if (at) {
                        s.way.push_back(at->position());
                    }
                }
            }
            actions.stop(world, r.npc);
            scheduled_[r.npc] = std::move(s);
            log_.push_back(from + ": " + who + (r.schedule == 1 || r.schedule == 4 ? " walks to " : " runs to ") +
                           name_of(*goal));
            break;
        }
        case 3:
            // Its enemy the goal (SetEnemy, its place known; 0x101a9a59).
            // The player: the fight takes it. (NPCs fighting each other are
            // not built.)
            if (world.player() && r.goal == world.player()->id()) {
                provoked_.push_back(r.npc);
                log_.push_back(from + ": " + who + " turns on the player");
            } else {
                log_.push_back(from + ": " + who + " would turn on " + name_of(*goal) + " (not built)");
            }
            break;
        default:
            break; // "aiscripted_schedule - no schedule or state has been set!"
        }
    }
    (void)time;
}

void ScriptedSequences::walk_schedules(sim::World& world, NpcActions& actions, float time, float dt,
                                       const std::function<bool(sim::EntityId)>& taken) {
    for (auto it = scheduled_.begin(); it != scheduled_.end();) {
        const sim::EntityId id = it->first;
        Scheduled& s = it->second;
        sim::Entity* e = world.entity(id);
        const sim::Character* c = world.character(id);
        const auto* npc = dynamic_cast<const sim::Npc*>(e);
        // Gone, dead, taken by something stronger (a fight), or put in a
        // scripted_sequence: the order is over.
        if (!e || e->removed() || (c && sim::dead(*c)) || (taken && taken(id)) ||
            (npc && npc->script() != sim::kNoEntity)) {
            it = scheduled_.erase(it);
            continue;
        }
        const auto there = npc_walk_to(world, actions, graph_, *e, s.walk, s.way[s.next], s.gait, kScheduleReach, time, dt);
        if (!there) {
            log_.push_back(name_of(*e) + " finds no way on its schedule");
            actions.stop(world, id);
            it = scheduled_.erase(it);
            continue;
        }
        if (*there) {
            s.walk = {};
            if (++s.next >= s.way.size()) {
                actions.stop(world, id);
                log_.push_back(name_of(*e) + " is done with its schedule");
                it = scheduled_.erase(it);
                continue;
            }
        }
        ++it;
    }
}

void ScriptedSequences::update(sim::World& world, NpcActions& actions, float time, float dt,
                               const std::function<bool(sim::EntityId)>& taken) {
    take_schedules(world, actions, time);
    walk_schedules(world, actions, time, dt, taken);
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
                // On the mark itself, its height too (TASK_PLANT_ON_SCRIPT
                // takes the script's origin): Jack, teleported into the
                // tutorial's lift shaft, comes up to the floor his mark is on.
                npc.place(world, mark, npc.yaw());
                p.planted = true;
                p.walk = {};
                if (!custom) {
                    idle();
                }
                arrived = false;
            }
            if (!*arrived && !p.planted) {
                return;
            }
            // Planted on the mark (TASK_PLANT_ON_SCRIPT), at the height it
            // walked there at.
            if (!p.planted) {
                npc.place(world, {mark[0], mark[1], npc.position()[2]}, npc.yaw());
            }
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
            const std::string pre = playable(world, actions, id, script.pre_idle());
            bool shown = false;
            if (!pre.empty()) {
                const auto info = actions.sequence(world, id, pre);
                if (info && !info->looping && formats::iequals(script.pre_idle(), script.action())) {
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
            const std::string_view named = script.action();
            const std::string action = playable(world, actions, id, named);
            if (!named.empty() && !formats::iequals(named, action)) {
                log_.push_back(name_of(script) + ": " + name_of(npc) + " has no " + std::string(named) +
                               (action.empty() ? std::string() : ", plays its sequence 0, " + action));
            }
            // None to play: over at once.
            if (show(world, actions, id, action, time, &p.ends_at)) {
                p.number = Shown::of(actions, id);
                log_.push_back(name_of(script) + ": " + name_of(npc) + " plays " + action);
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
            const std::string post = playable(world, actions, id, script.post_idle());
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
