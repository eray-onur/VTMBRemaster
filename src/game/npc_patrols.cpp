#include "openbl/game/npc_patrols.hpp"

#include "openbl/sim/npc.hpp"


namespace openbl::game {
namespace {

std::string name_of(const sim::Entity& e) {
    return e.targetname().empty() ? std::string(e.classname()) : e.targetname();
}

} // namespace

void NpcPatrols::roll(const sim::World& world, const sim::Npc& npc, Walker& w) {
    // 0x1029f650: m_bDoPatrolInterest = ip_percent > RandomInt(0, 99), for
    // the point the path is at.
    const sim::PatrolPath& patrol = *npc.patrol();
    const sim::Entity* point =
        patrol.index >= 0 && static_cast<std::size_t>(patrol.index) < patrol.points.size()
            ? world.entity(patrol.points[static_cast<std::size_t>(patrol.index)])
            : nullptr;
    w.stop = point && static_cast<int>(point->number("ip_percent")) > std::uniform_int_distribution<int>(0, 99)(rng_);
}

void NpcPatrols::reset(const NavGraph* graph) {
    graph_ = graph;
    rng_.seed(0x9a7e01u);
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
        const bool fresh = it == walkers_.end();
        Walker& w = fresh ? walkers_[id] : it->second;
        const NpcOwner o = owner ? owner(id) : NpcOwner::Idle;
        if (w.epoch != npc->patrol_epoch() || fresh) {
            // A path new by an input (FollowPatrolPath rolls for its first
            // point, 0x1029f547), or one taken up after a load.
            w.epoch = npc->patrol_epoch();
            w.walk.path.clear();
            w.retry_at = 0;
            w.stopping = false;
            if (npc->patrol()->kind != sim::PatrolKind::None) {
                roll(world, *npc, w);
            }
        }
        // Talked to on its stop, it goes on with the stop after (the stop
        // waits, paused, in NpcPlaces).
        const bool held_stop = w.stopping && o == NpcOwner::Talking && places_ && places_->stopping(id);
        if (o != NpcOwner::Idle && o != NpcOwner::Patrolling) {
            w.driving = false;
            w.walk.path.clear();
            if (!held_stop) {
                w.stopping = false;
                w.taken = true;
            }
            continue;
        }
        if (w.taken) {
            // Taken up again: the troika's idle rolls anew for the point it
            // heads for (0x102af738).
            w.taken = false;
            roll(world, *npc, w);
        }
        if (w.stopping) {
            if (places_ && places_->stopping(id)) {
                w.driving = true;
                continue;
            }
            // Done there (TASK_NEXT_PATROL_POINT, 0x102aa9e0): on along the
            // path, and the roll for the next point.
            w.stopping = false;
            w.driving = false;
            npc->advance_patrol();
            if (!npc->patrol()) {
                walkers_.erase(id);
                log_.push_back(name_of(*npc) + " finished its patrol");
                continue;
            }
            roll(world, *npc, w);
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
            // *OpenBL's:* a point the graph has no links to from here is
            // passed over, for the next of its path. The original fails
            // the schedule (the way asked for at 0x102aa640, its failure 12)
            // and asks again about a second later, for ever: the net
            // café's szlachta stood by the fallen bed that his third point
            // lies under, 15 units high where he is 24, with five points to
            // go. (A door or someone in the way leaves the links be:
            // that point is waited for.)
            NavGraph::NearNodes near;
            if (graph_ && patrol.points.size() > 1 &&
                !graph_->reaches(world, id, npc->position(), point->position(), near) &&
                graph_->nearest_node(world, id, npc->position()) &&
                !NavGraph::clear(world, id, npc->position(), point->position())) {
                npc->advance_patrol();
                w.walk = {};
                if (!npc->patrol()) {
                    actions.stop(world, id);
                    walkers_.erase(id);
                    log_.push_back(name_of(*npc) + " finished its patrol");
                    continue;
                }
                roll(world, *npc, w);
            }
            w.retry_at = time + 2.0f;
            continue;
        }
        w.driving = true;
        if (*arrived) {
            log_.push_back(name_of(*npc) + " -> " + std::string(point->value("Group")));
            // TASK_FACE_PATROL_INTEREST and TASK_DO_PATROL_INTEREST_ACTIVITY
            // (0x102a63bd, 0x102a64a6): with the roll come up, the place its
            // target_name names (the first of that name, 0x1029f780), turned
            // to as the point faces, and acted at.
            if (w.stop && places_) {
                const std::string_view target = point->value("target_name");
                const auto found = target.empty() ? std::vector<sim::EntityId>{} : world.find_by_name(target);
                if (!found.empty()) {
                    actions.stop(world, id);
                    if (places_->stop_at(world, id, found.front(), point->yaw())) {
                        w.stopping = true;
                        w.walk.path.clear();
                        continue;
                    }
                }
            }
            npc->advance_patrol();
            if (!npc->patrol()) {
                actions.stop(world, id);
                walkers_.erase(id);
                log_.push_back(name_of(*npc) + " finished its patrol");
                continue;
            }
            roll(world, *npc, w); // TASK_NEXT_PATROL_POINT's roll (0x102aaa07).
        }
    }
}

} // namespace openbl::game
