#include "openbl/game/followers.hpp"

#include "openbl/game/npc_bodies.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"

#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;

float uniform(std::mt19937& rng, float a, float b) {
    return std::uniform_real_distribution<float>(a, b)(rng);
}

std::string name_of(const sim::Entity& e) {
    return e.targetname().empty() ? std::string(e.classname()) : std::string(e.targetname());
}

// Whose follower schedules these are: the classes whose idle is
// CAI_BaseNPCTroika's (humans, pedestrians, cops, vampires...); not the
// animals', zombies', bosses' or Chang's own.
bool follows(const sim::Entity& e) {
    return disposition_idle_class(e.classname()) && !formats::iequals(e.classname(), "npc_VVampireBoss");
}

} // namespace

void Followers::reset(const NavGraph* graph) {
    graph_ = graph;
    followers_.clear();
    log_.clear();
}

bool Followers::driving(sim::EntityId id) const {
    const auto it = followers_.find(id);
    return it != followers_.end() && it->second.doing != Doing::None;
}

Followers::Doing Followers::doing(sim::EntityId id) const {
    const auto it = followers_.find(id);
    return it != followers_.end() ? it->second.doing : Doing::None;
}

void Followers::choose(sim::World& world, sim::Entity& e, Follower& f, const formats::Vec3& boss,
                       const sim::FollowerType& type, float time, std::mt19937& rng) {
    // SelectFollowerSchedule (0x102b93c0), by the distance between the two
    // (z too).
    const formats::Vec3 at = e.position();
    const float dx = boss[0] - at[0], dy = boss[1] - at[1], dz = boss[2] - at[2];
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    const Doing was = f.doing;
    f.walk = {};
    if (d < type.backaway) {
        // TASK_FIND_FOLLOWER_BACKAWAY_SIMPLE (0x102a2d9b): its distance away
        // from the boss, turned by up to 45 degrees either way; failing
        // that, _ASTAR (0x102a3096): a node at least walk_to - 10 from the
        // boss; failing that, it stands a while.
        const float yaw = std::atan2(at[1] - boss[1], at[0] - boss[0]) + uniform(rng, -45.0f, 45.0f) / kDegrees;
        const formats::Vec3 goal{at[0] + std::cos(yaw) * type.backaway, at[1] + std::sin(yaw) * type.backaway, at[2]};
        std::optional<formats::Vec3> to;
        if (NavGraph::clear(world, e.id(), at, goal)) {
            to = goal;
        } else if (graph_) {
            to = graph_->back_away_node(world, e.id(), boss, type.walk_to - sim::kFollowerOverlap,
                                        [](const formats::Vec3&) { return true; });
        }
        if (to) {
            f.doing = Doing::BackAway;
            f.goal = *to;
        } else {
            f.doing = Doing::Failed;
            f.until = time + 2.0f + uniform(rng, 0.0f, 1.0f);
        }
    } else if (d > type.run_to) {
        f.doing = Doing::Run;
    } else if (d > type.walk_to) {
        f.doing = Doing::Walk;
    } else {
        f.doing = Doing::Wait;
        f.until = time + 2.0f + uniform(rng, 0.0f, 1.0f);
    }
    if (f.doing != was) {
        static constexpr const char* kNames[] = {"", "waits", "walks to its boss", "runs to its boss", "backs away",
                                                 "stands (no way)"};
        log_.push_back(name_of(e) + " " + kNames[static_cast<int>(f.doing)]);
    }
}

void Followers::update(sim::World& world, NpcActions& actions, float time, float dt, std::mt19937& rng,
                       const std::function<NpcOwner(sim::EntityId)>& owner) {
    const std::vector<sim::EntityId>& npcs = world.ids_of<sim::Npc>();
    for (std::size_t i = 0; i < npcs.size(); ++i) {
        const sim::EntityId id = npcs[i];
        auto* npc = static_cast<sim::Npc*>(world.entity(id));
        const auto it = followers_.find(id);
        const sim::EntityId boss_id =
            !npc->removed() && follows(*npc) ? npc->follower_boss(world) : sim::kNoEntity;
        const sim::Entity* boss = boss_id != sim::kNoEntity ? world.entity(boss_id) : nullptr;
        if (!boss || boss->removed()) {
            // No boss (any more): what it was doing ends.
            if (it != followers_.end()) {
                if (it->second.doing != Doing::None) {
                    actions.stop(world, id);
                }
                followers_.erase(it);
            }
            continue;
        }
        const NpcOwner o = owner ? owner(id) : NpcOwner::Idle;
        if (o != NpcOwner::Idle && o != NpcOwner::Following && o != NpcOwner::Patrolling && o != NpcOwner::Visiting) {
            // Something else has it (only the Idle state looks at the
            // follower schedules): it follows again once let go.
            if (it != followers_.end()) {
                it->second.doing = Doing::None;
                it->second.walk = {};
            }
            continue;
        }
        Follower& f = followers_[id];
        const sim::FollowerType type = npc->follower_type(world);
        const auto* player = dynamic_cast<const sim::Player*>(boss);
        const formats::Vec3 to = player ? player->feet() : boss->position();
        const formats::Vec3 at = npc->position();
        const float dx = to[0] - at[0], dy = to[1] - at[1], dz = to[2] - at[2];
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        const auto fail = [&] {
            actions.stop(world, id);
            f.walk = {};
            f.doing = Doing::Failed;
            f.until = time + 2.0f + uniform(rng, 0.0f, 1.0f);
            log_.push_back(name_of(*npc) + " can't reach its boss");
        };
        // Every follower schedule faces the boss while it stands (its
        // TASKS_FACE_TARGET flag).
        const auto face = [&] { npc_turn_to(world, *npc, std::atan2(dy, dx) * kDegrees, dt); };
        switch (f.doing) {
        case Doing::None:
            if (o == NpcOwner::Patrolling || o == NpcOwner::Visiting) {
                actions.stop(world, id); // Taken from its patrol or place.
            }
            choose(world, *npc, f, to, type, time, rng);
            break;
        case Doing::Wait:
            // Interrupted when the boss comes within its back-away distance
            // or goes beyond walk_to + 10; else after its 2 to 3 s.
            if (d < type.backaway || d > type.walk_to + sim::kFollowerOverlap || time >= f.until) {
                choose(world, *npc, f, to, type, time, rng);
            } else {
                face();
            }
            break;
        case Doing::Walk:
        case Doing::Run: {
            // Walking, it runs once the boss is beyond run_to + 10; it walks
            // to within backaway + 10 and runs to within walk_to + 10, then
            // chooses again (the run ends in a walk or a wait).
            if (f.doing == Doing::Walk && d > type.run_to + sim::kFollowerOverlap) {
                f.doing = Doing::Run;
                log_.push_back(name_of(*npc) + " runs to its boss");
            }
            const bool run = f.doing == Doing::Run;
            const float reach = (run ? type.walk_to : type.backaway) + sim::kFollowerOverlap;
            const auto arrived = npc_walk_to(world, actions, graph_, *npc, f.walk, to, run ? "ACT_RUN" : "ACT_WALK",
                                             reach, time, dt);
            if (!arrived) {
                fail();
            } else if (*arrived) {
                actions.stop(world, id);
                choose(world, *npc, f, to, type, time, rng);
            }
            break;
        }
        case Doing::BackAway: {
            // Done once the boss is beyond walk_to - 10, or there (within
            // 20 of its goal).
            if (d > type.walk_to - sim::kFollowerOverlap) {
                actions.stop(world, id);
                choose(world, *npc, f, to, type, time, rng);
                break;
            }
            const auto arrived = npc_walk_to(world, actions, graph_, *npc, f.walk, f.goal, "ACT_WALK", 20.0f, time, dt);
            if (!arrived) {
                fail();
            } else if (*arrived) {
                actions.stop(world, id);
                choose(world, *npc, f, to, type, time, rng);
            }
            break;
        }
        case Doing::Failed:
            if (time >= f.until) {
                choose(world, *npc, f, to, type, time, rng);
            } else {
                face();
            }
            break;
        }
    }
}

} // namespace openbl::game
