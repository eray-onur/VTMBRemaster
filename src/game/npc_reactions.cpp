#include "openbl/game/npc_reactions.hpp"

#include "openbl/sim/damage.hpp"
#include "openbl/sim/perception.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr float kTurnRate = 360.0f;
constexpr float kCowerSeconds = 20.0f;    // m_flCriminalWitnessedTimer: 20 s.
constexpr float kSuspicionSeconds = 10.0f;
constexpr float kSuspicionReach = 96.0f;
constexpr float kInvestigateSeconds = 4.0f;
constexpr float kAlertSeconds = 3.0f;
constexpr float kFleeRadius = 1500.0f; // Nodes considered when running away.
constexpr float kFleeStraight = 400.0f; // Without a graph: this far straight away.

float yaw_to(const formats::Vec3& from, const formats::Vec3& to) {
    return std::atan2(to[1] - from[1], to[0] - from[0]) * kDegrees;
}

void turn(sim::World& world, sim::Entity& e, float want, float dt) {
    const float off = std::remainder(want - e.yaw(), 360.0f);
    const float step = std::clamp(off, -kTurnRate * dt, kTurnRate * dt);
    if (step != 0.0f) {
        e.face(world, e.yaw() + step);
    }
}

} // namespace

formats::Vec3 NpcReactions::flee_goal(sim::World& world, sim::EntityId id, const formats::Vec3& from) const {
    const sim::Player* p = world.player();
    const formats::Vec3 threat = p ? p->feet() : from;
    if (graph_) {
        // The node farthest from the player within reach of the NPC.
        float best = -1;
        formats::Vec3 pick = from;
        for (const formats::Vec3& node : graph_->nodes()) {
            const float near = std::hypot(node[0] - from[0], node[1] - from[1]);
            if (near > kFleeRadius || near < 64.0f) {
                continue;
            }
            const float away = std::hypot(node[0] - threat[0], node[1] - threat[1]);
            if (away > best) {
                best = away;
                pick = node;
            }
        }
        if (best > 0) {
            return pick;
        }
    }
    (void)id;
    const float dx = from[0] - threat[0], dy = from[1] - threat[1];
    const float d = std::max(std::hypot(dx, dy), 1.0f);
    return {from[0] + dx / d * kFleeStraight, from[1] + dy / d * kFleeStraight, from[2]};
}

bool NpcReactions::go(sim::World& world, NpcActions& actions, sim::Entity& e, Npc& n, const formats::Vec3& goal,
                      std::string_view activity, float reach, float time, float dt) {
    const formats::Vec3 at = e.position();
    const float distance = std::hypot(goal[0] - at[0], goal[1] - at[1]);
    if (distance <= reach) {
        n.path.clear();
        return true;
    }
    formats::Vec3 next = goal;
    if (graph_ && !NavGraph::clear(world, e.id(), at, goal)) {
        if (n.path.empty() || time >= n.next_plan) {
            n.path = graph_->path(world, e.id(), at, goal);
            n.next_plan = time + 1.0f;
        }
        while (n.path.size() > 1 && (std::hypot(n.path[0][0] - at[0], n.path[0][1] - at[1]) < 16.0f ||
                                     NavGraph::clear(world, e.id(), at, n.path[1]))) {
            n.path.erase(n.path.begin());
        }
        if (!n.path.empty()) {
            next = n.path.front();
            if (std::hypot(next[0] - at[0], next[1] - at[1]) < 16.0f && n.path.size() == 1) {
                n.path.clear();
                return true; // The way ends short of the goal: as far as it goes.
            }
        }
    } else {
        n.path.clear();
    }
    std::string move(activity);
    if (!actions.loop(world, e.id(), move, time)) {
        move = "ACT_RUN";
        actions.loop(world, e.id(), move, time);
    }
    const float dx = next[0] - at[0], dy = next[1] - at[1];
    const float ahead = std::max(std::hypot(dx, dy), 1e-3f);
    turn(world, e, std::atan2(dy, dx) * kDegrees, dt);
    const float speed = std::max(actions.ground_speed(world, e.id(), move), 20.0f);
    const float step = std::min(speed * dt, distance - reach);
    if (step > 0.0f && std::abs(std::remainder(std::atan2(dy, dx) * kDegrees - e.yaw(), 360.0f)) < 90.0f) {
        npc_step(world, e, dx / ahead * step, dy / ahead * step);
    }
    return false;
}

void NpcReactions::begin(sim::World& world, NpcActions& actions, sim::EntityId id, Npc& n, State state, float time) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    n.state = state;
    n.path.clear();
    n.next_plan = 0;
    n.arrived = false;
    n.returning = false;
    const formats::Vec3 at = e->position();
    switch (state) {
    case State::Fleeing:
        n.goal = flee_goal(world, id, at);
        n.until = time + kCowerSeconds;
        world.perception().set_alert(id, true);
        break;
    case State::Cowering:
        actions.play(world, id, {"ACT_COWER_INTO"}, time, std::nullopt, false);
        n.until = time + kCowerSeconds;
        break;
    case State::Suspicion:
        n.until = time + kSuspicionSeconds;
        world.perception().set_alert(id, true);
        break;
    case State::Investigating:
        n.start = at;
        n.until = 0;
        n.look_yaw = e->yaw();
        n.next_turn = time;
        break;
    case State::Alert:
        n.until = time + kAlertSeconds;
        break;
    case State::None:
        actions.stop(world, id);
        world.perception().set_alert(id, false);
        break;
    }
}

void NpcReactions::struck(sim::World& world, NpcActions& actions, sim::EntityId id, float time) {
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = e ? world.character(id) : nullptr;
    if (!c || sim::dead(*c)) {
        return;
    }
    Npc& n = npcs_[id];
    if (n.state == State::Fleeing || n.state == State::Cowering) {
        n.until = time + kCowerSeconds;
        return;
    }
    begin(world, actions, id, n, State::Fleeing, time);
    log_.push_back((e->targetname().empty() ? std::string(e->classname()) : e->targetname()) + " flees (struck)");
}

void NpcReactions::update(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                          float time, float dt, std::mt19937& rng) {
    // The new reactions.
    for (const sim::Reaction& r : world.reactions().take()) {
        sim::Entity* e = world.entity(r.npc);
        if (!e || combat.fighting(r.npc)) {
            continue;
        }
        Npc& n = npcs_[r.npc];
        const std::string who = e->targetname().empty() ? std::string(e->classname()) : e->targetname();
        const std::string act = (r.supernatural ? "supernatural " : "criminal ") + std::to_string(r.level);
        switch (r.kind) {
        case sim::ReactionKind::Attack:
            if (combat.armed(world, r.npc)) {
                e->set_value("player_reaction", "D_HT 5");
                combat.provoke(world, r.npc);
                begin(world, actions, r.npc, n, State::None, time);
                log_.push_back(who + " attacks (" + act + ")");
                break;
            }
            [[fallthrough]]; // Unarmed: it runs.
        case sim::ReactionKind::Flee:
            if (n.state != State::Fleeing && n.state != State::Cowering) {
                begin(world, actions, r.npc, n, State::Fleeing, time);
                log_.push_back(who + " flees (" + act + ")");
            } else {
                n.until = time + kCowerSeconds; // Frightened afresh.
            }
            break;
        case sim::ReactionKind::Suspicion:
            if (n.state == State::Suspicion) {
                // Caught at it again: the fight (0x102ad340, a suspecting NPC in its suspicion state).
                if (combat.armed(world, r.npc)) {
                    e->set_value("player_reaction", "D_HT 5");
                    combat.provoke(world, r.npc);
                    begin(world, actions, r.npc, n, State::None, time);
                    log_.push_back(who + " attacks (" + act + ", suspected already)");
                }
            } else if (n.state == State::None || n.state == State::Alert || n.state == State::Investigating) {
                begin(world, actions, r.npc, n, State::Suspicion, time);
                log_.push_back(who + " suspects (" + act + ")");
            }
            break;
        case sim::ReactionKind::Investigate:
            if (n.state == State::None || n.state == State::Alert) {
                begin(world, actions, r.npc, n, State::Investigating, time);
                n.goal = r.where;
                log_.push_back(who + " investigates (level " + std::to_string(r.level) + ")");
            }
            break;
        }
    }
    // Noises: an NPC that may look around turns to one of the player's.
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->hidden() || e->removed() || !sim::npc_character_class(e->classname()) ||
            e->number("allow_alert_lookaround") == 0 || combat.fighting(id)) {
            continue;
        }
        const sim::Character* c = world.character(id);
        if (!c || sim::dead(*c)) {
            continue;
        }
        const auto it = npcs_.find(id);
        if (it != npcs_.end() && it->second.state != State::None && it->second.state != State::Alert) {
            continue;
        }
        const sim::Awareness* a = world.perception().awareness(id);
        if (a && a->heard_player_at >= 0 && world.time() - a->heard_player_at < 0.2 && !a->sees) {
            Npc& n = npcs_[id];
            if (n.state != State::Alert) {
                begin(world, actions, id, n, State::Alert, time);
            }
            n.goal = a->heard_from;
            n.until = time + kAlertSeconds;
        }
    }
    // Each under way.
    const formats::Vec3 feet = player.feet();
    for (auto it = npcs_.begin(); it != npcs_.end();) {
        const sim::EntityId id = it->first;
        Npc& n = it->second;
        sim::Entity* e = world.entity(id);
        const sim::Character* c = e ? world.character(id) : nullptr;
        if (!e || !c || sim::dead(*c) || e->removed() || n.state == State::None) {
            it = npcs_.erase(it);
            continue;
        }
        if (combat.fighting(id)) {
            n.state = State::None;
            it = npcs_.erase(it);
            continue;
        }
        const formats::Vec3 at = e->position();
        switch (n.state) {
        case State::Fleeing:
            if (go(world, actions, *e, n, n.goal, "ACT_PANIC_RUN", 48.0f, time, dt)) {
                begin(world, actions, id, n, State::Cowering, time);
            }
            break;
        case State::Cowering:
            if (!actions.reacting(id)) {
                actions.loop(world, id, "ACT_COWER", time);
            }
            turn(world, *e, yaw_to(at, feet), dt);
            if (time >= n.until) {
                actions.play(world, id, {"ACT_COWER_OUTOF"}, time, std::nullopt, false);
                n.state = State::None;
                world.perception().set_alert(id, false);
            }
            break;
        case State::Suspicion:
            if (go(world, actions, *e, n, feet, "ACT_WALK", kSuspicionReach, time, dt)) {
                actions.loop(world, id, "ACT_IDLE", time);
                turn(world, *e, yaw_to(at, feet), dt);
            }
            if (time >= n.until) {
                begin(world, actions, id, n, State::None, time);
            }
            break;
        case State::Investigating:
            if (!n.arrived) {
                if (go(world, actions, *e, n, n.goal, "ACT_WALK", 48.0f, time, dt)) {
                    n.arrived = true;
                    n.until = time + kInvestigateSeconds;
                    actions.loop(world, id, "ACT_IDLE", time);
                    n.look_yaw = e->yaw();
                }
            } else if (!n.returning) {
                // Looking about: a new way every second or so.
                if (time >= n.next_turn) {
                    n.look_yaw = e->yaw() + std::uniform_real_distribution<float>(-120.0f, 120.0f)(rng);
                    n.next_turn = time + 1.0f;
                }
                turn(world, *e, n.look_yaw, dt);
                if (time >= n.until) {
                    n.returning = true;
                    n.path.clear();
                }
            } else if (go(world, actions, *e, n, n.start, "ACT_WALK", 24.0f, time, dt)) {
                begin(world, actions, id, n, State::None, time);
            }
            break;
        case State::Alert:
            turn(world, *e, yaw_to(at, n.goal), dt);
            if (time >= n.until) {
                n.state = State::None;
            }
            break;
        case State::None:
            break;
        }
        ++it;
    }
}

} // namespace openbl::game
