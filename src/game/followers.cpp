#include "openbl/game/followers.hpp"

#include "openbl/game/npc_bodies.hpp"
#include "openbl/game/npc_combat.hpp"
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

void Followers::keep_trail(Follower& f, const sim::Entity& boss, const formats::Vec3& at) const {
    constexpr float kTrailStep = 32.0f, kLeap = 240.0f;
    constexpr std::size_t kMost = 600;
    const auto* player = dynamic_cast<const sim::Player*>(&boss);
    if (player && !player->on_ground()) {
        return; // In the air, on a ladder or swimming.
    }
    if (!f.trail.empty()) {
        const formats::Vec3& last = f.trail.back();
        const float gone = std::hypot(at[0] - last[0], at[1] - last[1], at[2] - last[2]);
        if (gone < kTrailStep) {
            return;
        }
        if (gone > kLeap) { // Moved by a script: no way to walk.
            f.trail.clear();
            f.on_trail = false;
        }
    }
    f.trail.push_back(at);
    if (f.trail.size() > kMost) {
        f.trail.pop_front();
    }
}

std::optional<bool> Followers::follow_trail(sim::World& world, NpcActions& actions, sim::Entity& e, Follower& f,
                                            const formats::Vec3& boss, std::string_view activity, float time,
                                            float dt) {
    constexpr float kJoin = 600.0f, kReach = 4.0f, kNear = 24.0f;
    constexpr int kTries = 24;
    const formats::Vec3 at = e.position();
    const auto off = [&](const formats::Vec3& p) { return std::hypot(p[0] - at[0], p[1] - at[1], p[2] - at[2]); };
    if (!f.on_trail) {
        int tries = 0;
        for (std::size_t i = f.trail.size(); i-- > 0 && tries < kTries;) {
            if (off(f.trail[i]) < kJoin && (++tries, NavGraph::clear(world, e.id(), at, f.trail[i]))) {
                f.trail.erase(f.trail.begin(), f.trail.begin() + static_cast<std::ptrdiff_t>(i));
                f.on_trail = true;
                f.step = {};
                f.nearest = 1e9f;
                f.held = time;
                f.lost = 0;
                f.look = time + 1.0f;
                log_.push_back(name_of(e) + " goes the way its boss went");
                break;
            }
        }
        if (!f.on_trail) {
            return std::nullopt;
        }
    } else if (time >= f.look) {
        // Once a second: a way of its own again?
        f.look = time + 1.0f;
        if (NavGraph::clear(world, e.id(), at, boss) ||
            (graph_ && !graph_->path(world, e.id(), at, boss).empty())) {
            f.on_trail = false;
            f.walk = {};
            return false;
        }
    }
    // At a step; or near it with the next in a straight line (a door's
    // frame is no place to cut a corner).
    while (!f.trail.empty() &&
           (std::hypot(f.trail.front()[0] - at[0], f.trail.front()[1] - at[1]) <= kReach + 1.0f ||
            (f.trail.size() > 1 && off(f.trail.front()) <= kNear && NavGraph::clear(world, e.id(), at, f.trail[1])))) {
        f.trail.pop_front();
        f.step = {};
        f.nearest = 1e9f;
        f.held = time;
        f.lost = 0;
    }
    if (f.trail.empty()) { // As far as they went.
        f.on_trail = false;
        return std::nullopt;
    }
    const auto there = npc_walk_to(world, actions, graph_, e, f.step, f.trail.front(), activity, kReach, time, dt);
    if (there) {
        return false; // (At it: passed above, the next time.)
    }
    // Not straight, and the graph knows no way: a cave's floor and its
    // bulging walls (sp_soc_3). They got through, so it presses on, sliding
    // along what it meets; a step it comes no nearer to is left out.
    const formats::Vec3& to = f.trail.front();
    const float dx = to[0] - at[0], dy = to[1] - at[1], ahead = std::max(std::hypot(dx, dy), 1e-3f);
    actions.loop(world, e.id(), activity, time);
    npc_turn_to(world, e, std::atan2(dy, dx) * kDegrees, dt);
    const float step = std::min(std::max(actions.ground_speed(world, e.id(), activity), 20.0f) * dt, ahead);
    npc_step(world, e, dx / ahead * step, dy / ahead * step);
    const formats::Vec3 now = e.position();
    if (const float left = std::hypot(to[0] - now[0], to[1] - now[1]); left < f.nearest - 1.0f) {
        f.nearest = left;
        f.held = time;
    } else if (time - f.held > 0.5f) {
        f.trail.pop_front();
        f.step = {};
        f.nearest = 1e9f;
        f.held = time;
        if (f.trail.empty() || ++f.lost > 5) {
            f.on_trail = false;
            return std::nullopt;
        }
    }
    return false;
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
        keep_trail(f, *boss, to);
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
            const char* gait = run ? "ACT_RUN" : "ACT_WALK";
            auto arrived = f.on_trail ? std::nullopt
                                      : npc_walk_to(world, actions, graph_, *npc, f.walk, to, gait, reach, time, dt);
            if (!arrived) {
                arrived = d <= reach ? std::optional(true) : follow_trail(world, actions, *npc, f, to, gait, time, dt);
            }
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
