#include "openbl/game/npc_patrols.hpp"

#include "openbl/sim/npc.hpp"


namespace openbl::game {
namespace {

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
    return it != walkers_.end() && it->second.driving ? it->second.walk.next : std::nullopt;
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
            w.walk.path.clear();
            w.retry_at = 0;
        }
        const NpcOwner o = owner ? owner(id) : NpcOwner::Idle;
        if (o != NpcOwner::Idle && o != NpcOwner::Patrolling) {
            w.driving = false;
            w.walk.path.clear();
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
        const auto arrived =
            npc_walk_to(world, actions, graph_, *npc, w.walk, point->position(), activity, kReach, time, dt);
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
