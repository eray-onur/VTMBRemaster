#include "openbl/game/npc_patrols.hpp"

#include "openbl/game/npc_combat.hpp"
#include "openbl/sim/npc.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr float kTurnRate = 360.0f; // Degrees a second (OpenBL's, as its other walkers turn).

std::string name_of(const sim::Entity& e) {
    return e.targetname().empty() ? std::string(e.classname()) : e.targetname();
}

} // namespace

void NpcPatrols::reset(const NavGraph* graph) {
    graph_ = graph;
    npcs_.clear();
    counted_ = 0;
    walkers_.clear();
    log_.clear();
}

bool NpcPatrols::driving(sim::EntityId id) const {
    const auto it = walkers_.find(id);
    return it != walkers_.end() && it->second.driving;
}

std::optional<formats::Vec3> NpcPatrols::waypoint(sim::EntityId id) const {
    const auto it = walkers_.find(id);
    return it != walkers_.end() && it->second.driving ? it->second.next : std::nullopt;
}

std::optional<bool> NpcPatrols::go(sim::World& world, NpcActions& actions, sim::Entity& e, Walker& w,
                                   const formats::Vec3& goal, std::string_view activity, float time, float dt) {
    const formats::Vec3 at = e.position();
    const float distance = std::hypot(goal[0] - at[0], goal[1] - at[1]);
    if (distance <= kReach + 0.5f) {
        w.path.clear();
        return true;
    }
    formats::Vec3 next = goal;
    if (!NavGraph::clear(world, e.id(), at, goal)) {
        if (!graph_) {
            return std::nullopt;
        }
        if (w.path.empty() || time >= w.next_plan) {
            w.path = graph_->path(world, e.id(), at, goal);
            w.next_plan = time + 1.0f;
        }
        while (w.path.size() > 1 && (std::hypot(w.path[0][0] - at[0], w.path[0][1] - at[1]) < 16.0f ||
                                     NavGraph::clear(world, e.id(), at, w.path[1]))) {
            w.path.erase(w.path.begin());
        }
        if (w.path.empty()) {
            return std::nullopt;
        }
        next = w.path.front();
        if (std::hypot(next[0] - at[0], next[1] - at[1]) < 16.0f && w.path.size() == 1) {
            w.path.clear();
            return true; // The way ends short of the point: as far as it goes.
        }
    } else {
        w.path.clear();
    }
    w.next = next;
    std::string move(activity);
    if (!actions.loop(world, e.id(), move, time)) {
        move = "ACT_RUN";
        actions.loop(world, e.id(), move, time);
    }
    const float dx = next[0] - at[0], dy = next[1] - at[1];
    const float ahead = std::max(std::hypot(dx, dy), 1e-3f);
    const float want = std::atan2(dy, dx) * kDegrees;
    const float off = std::remainder(want - e.yaw(), 360.0f);
    if (const float turn = std::clamp(off, -kTurnRate * dt, kTurnRate * dt); turn != 0.0f) {
        e.face(world, e.yaw() + turn);
    }
    const float speed = std::max(actions.ground_speed(world, e.id(), move), 20.0f);
    const float step = std::min(speed * dt, distance - kReach);
    if (step > 0.0f && std::abs(std::remainder(want - e.yaw(), 360.0f)) < 90.0f) {
        npc_step(world, e, dx / ahead * step, dy / ahead * step);
    }
    return false;
}

void NpcPatrols::update(sim::World& world, NpcActions& actions, float time, float dt,
                        const std::function<NpcOwner(sim::EntityId)>& owner) {
    for (; counted_ < world.entity_count(); ++counted_) {
        if (dynamic_cast<sim::Npc*>(world.entity(static_cast<sim::EntityId>(counted_)))) {
            npcs_.push_back(static_cast<sim::EntityId>(counted_));
        }
    }
    for (const sim::EntityId id : npcs_) {
        auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
        if (!npc) {
            continue;
        }
        for (const std::string& warning : npc->take_patrol_warnings()) {
            log_.push_back(name_of(*npc) + ": " + warning);
        }
        const auto it = walkers_.find(id);
        if (!npc->patrol()) {
            if (it != walkers_.end()) {
                if (it->second.driving) {
                    actions.stop(world, id); // Cleared on its way: it stands.
                }
                walkers_.erase(it);
            }
            continue;
        }
        Walker& w = it != walkers_.end() ? it->second : walkers_[id];
        if (w.epoch != npc->patrol_epoch()) {
            w.epoch = npc->patrol_epoch();
            w.path.clear();
            w.retry_at = 0;
        }
        const NpcOwner o = owner ? owner(id) : NpcOwner::Idle;
        if (o != NpcOwner::Idle && o != NpcOwner::Patrolling) {
            w.driving = false;
            w.path.clear();
            continue;
        }
        const sim::PatrolPath& patrol = *npc->patrol();
        if (patrol.kind == sim::PatrolKind::None) {
            if (!patrol.points.empty()) {
                log_.push_back("WARNING: Patrol path for '" + name_of(*npc) + "' has no schedule");
                npc->clear_patrol();
                walkers_.erase(id);
            }
            continue;
        }
        const sim::Entity* point =
            patrol.index >= 0 && static_cast<std::size_t>(patrol.index) < patrol.points.size()
                ? world.entity(patrol.points[static_cast<std::size_t>(patrol.index)])
                : nullptr;
        if (!point) {
            w.driving = false;
            continue;
        }
        if (time < w.retry_at) {
            continue;
        }
        const std::string_view activity =
            patrol.kind == sim::PatrolKind::Run    ? "ACT_RUN"
            : patrol.kind == sim::PatrolKind::Hunt ? (actions.has(world, id, "ACT_HUNT_WALK") ? "ACT_HUNT_WALK" : "ACT_WALK")
                                                    : "ACT_WALK";
        const auto arrived = go(world, actions, *npc, w, point->position(), activity, time, dt);
        if (!arrived) {
            // No way there: it stands, and tries again.
            if (w.driving) {
                actions.stop(world, id);
                log_.push_back(name_of(*npc) + " can't reach patrol point " + std::string(point->value("Group")));
            }
            w.driving = false;
            w.retry_at = time + 2.0f;
            continue;
        }
        w.driving = true;
        if (*arrived) {
            log_.push_back(name_of(*npc) + " -> " + std::string(point->value("Group")));
            npc->advance_patrol();
            if (!npc->patrol()) {
                actions.stop(world, id);
                walkers_.erase(id);
                log_.push_back(name_of(*npc) + " finished its patrol");
            }
        }
    }
}

} // namespace openbl::game
