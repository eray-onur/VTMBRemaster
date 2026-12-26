#include "openbl/game/npc_walk.hpp"

#include "openbl/game/npc_combat.hpp"
#include "openbl/sim/cover_hint.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr float kTurnRate = 360.0f; // Degrees a second (OpenBL's, as its other walkers turn).
constexpr float kReplanMoved = 32.0f; // How far its goal moves before it looks for the way again (OpenBL's).
constexpr std::int32_t kDoorMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                   sim::contents::Moveable | sim::contents::MonsterClip;

// A door between `at` and `to` that opens for it (opened now, if shut).
bool door_ahead(sim::World& world, sim::Entity& e, const formats::Vec3& at, const formats::Vec3& to) {
    const sim::NpcHull hull = sim::npc_hull(e);
    const sim::Trace door = world.trace({at[0], at[1], at[2] + 18.0f}, {to[0], to[1], to[2] + 18.0f}, hull.mins,
                                        hull.maxs, kDoorMask, e.id());
    if (door.entity < 0 || (door.fraction >= 1.0f && !door.start_solid)) {
        return false;
    }
    sim::Entity* d = world.entity(static_cast<sim::EntityId>(door.entity));
    return d && d->open_for(world, e.id());
}

constexpr std::int32_t kWorld = kDoorMask;
// tzimisce_obstruction_lookahead, _scalar and _z, and the Hengeyokai's.
constexpr float kObstructionLookahead = 24.0f, kObstructionScalar = 5.0f, kObstructionZ = 75.0f;
constexpr float kStepHeight = 18.0f;

} // namespace

void npc_push_obstruction(sim::World& world, sim::EntityId id, const formats::Vec3& v, bool steps_over,
                          sim::EntityId except) {
    // FindObstruction (0x103c0160): its box, 4 units up, swept 24 units
    // along its facing (MASK_NPCSOLID: the characters too); the world is
    // none. (Passed as the second to leave out, so the light props OpenBL's
    // NPCs shove through count.)
    constexpr std::int32_t kNpcSolid = kWorld | sim::contents::Monster;
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    const formats::Vec3 at = e->position();
    const float yaw = e->yaw() / kDegrees;
    const formats::Vec3 from{at[0], at[1], at[2] + 4.0f};
    const formats::Vec3 to{from[0] + std::cos(yaw) * kObstructionLookahead,
                           from[1] + std::sin(yaw) * kObstructionLookahead, from[2]};
    const sim::NpcHull hull = sim::npc_hull(*e);
    const sim::Trace t = world.trace(from, to, hull.mins, hull.maxs, kNpcSolid, sim::kNoEntity, id);
    if (t.fraction >= 1.0f || t.entity < 0) {
        return;
    }
    if (steps_over && world.trace({from[0], from[1], from[2] + kStepHeight}, {to[0], to[1], to[2] + kStepHeight},
                                  hull.mins, hull.maxs, kNpcSolid, sim::kNoEntity, id)
                              .fraction >= 1.0f) {
        return;
    }
    // PushObstruction (0x103c05e0): only what has a physics object (a
    // physics prop; *inferred*: its filter, vt+0x114, not read through).
    // Debris lets NPCs through, so it is never in the way.
    const auto prop = static_cast<sim::EntityId>(t.entity);
    sim::PhysicsProps& physics = world.physics();
    const sim::PhysicsProps::Body* body = physics.body(prop);
    if (!body || prop == except || body->frozen || body->held || physics.debris(prop)) {
        return;
    }
    // Its velocity turned to its right, as long (x, y to y, -x); the other
    // way if a line that long from the prop's origin meets something.
    formats::Vec3 dir{v[1], -v[0], v[2]};
    const formats::Vec3 o = world.entity(prop)->position();
    const sim::Trace side =
        world.trace(o, {o[0] + dir[0], o[1] + dir[1], o[2] + dir[2]}, {0, 0, 0}, {0, 0, 0}, kNpcSolid, prop);
    if (side.fraction < 1.0f) {
        dir = {-dir[0], -dir[1], -dir[2]};
    }
    // Added to its velocity (IPhysicsObject's AddVelocity, vt+0xa4): times
    // 5, and 75 up.
    physics.set_velocity(prop,
                         {body->v[0] + dir[0] * kObstructionScalar, body->v[1] + dir[1] * kObstructionScalar,
                          body->v[2] + dir[2] * kObstructionScalar + kObstructionZ},
                         body->w);
}

bool npc_turn_to(sim::World& world, sim::Entity& e, float yaw, float dt, float turn_rate) {
    const float rate = turn_rate > 0.0f ? turn_rate : kTurnRate;
    const float off = std::remainder(yaw - e.yaw(), 360.0f);
    if (std::abs(off) <= rate * dt) {
        if (off != 0.0f) {
            e.face(world, yaw);
        }
        return true;
    }
    e.face(world, e.yaw() + std::copysign(rate * dt, off));
    return false;
}

std::optional<bool> npc_walk_to(sim::World& world, NpcActions& actions, const NavGraph* graph, sim::Entity& e,
                                NpcWalk& w, const formats::Vec3& goal, std::string_view activity, float reach,
                                float time, float dt) {
    const formats::Vec3 at = e.position();
    const float distance = std::hypot(goal[0] - at[0], goal[1] - at[1]);
    if (distance <= reach + 0.5f) {
        w.path.clear();
        return true;
    }
    formats::Vec3 next = goal;
    // Its look along the way (is the goal straight ahead; which nodes it
    // can skip; a door to open) is taken as often as an NPC thinks, ten
    // times a second, not every frame: each is hulls swept across the map
    // and the floor sounded under them. Between looks it walks on as it
    // was going. The first is put off by a part of that time that goes by
    // the NPC, so that a crowd's looks do not all fall in one frame.
    constexpr float kLook = 0.1f;
    const bool look = time >= w.next_look;
    if (look) {
        const float spread = w.next_look == 0.0f ? std::fmod(static_cast<float>(e.id()) * 0.618034f, 1.0f) : 0.0f;
        w.next_look = time + kLook * (1.0f + spread);
        w.direct = NavGraph::clear(world, e.id(), at, goal);
    }
    if (!w.direct) {
        if (!graph) {
            return std::nullopt;
        }
        // Its way is found once and followed (Source's navigator keeps its
        // route); found again only when it has none or, a second at most
        // after the last, when the goal has moved. Found afresh every
        // second, a way could start each time at the node just behind it
        // and send it back there, from where the next node was in sight
        // again, for ever (a rat in the Santa Monica sewer).
        const float moved = std::hypot(goal[0] - w.planned_for[0], goal[1] - w.planned_for[1]);
        if (w.path.empty() || (time >= w.next_plan && moved > kReplanMoved)) {
            w.path = graph->path(world, e.id(), at, goal);
            w.next_plan = time + 1.0f;
            w.planned_for = goal;
        }
        w.waiting = false;
        while (w.path.size() > 1) {
            const bool reached = std::hypot(w.path[0][0] - at[0], w.path[0][1] - at[1]) < 16.0f;
            // A crossing next on its way (two crosswalk nodes one after the
            // other): it goes by its near end, and stands there facing
            // across while the map says DontWalk (the original's check as
            // it comes to a node, 0x102a0bc0, and
            // SCHED_TROIKA_WAIT_AT_CROSSWALK).
            const sim::Crosswalk* near_end = w.crosswalks ? sim::crosswalk_at(world, *w.crosswalks, w.path[0]) : nullptr;
            const sim::Crosswalk* far_end = near_end ? sim::crosswalk_at(world, *w.crosswalks, w.path[1]) : nullptr;
            if (reached && far_end && sim::crossing_shut(*near_end, *far_end)) {
                actions.stop(world, e.id());
                npc_turn_to(world, e, std::atan2(w.path[1][1] - at[1], w.path[1][0] - at[0]) * kDegrees, dt, w.turn_rate);
                w.waiting = true;
                w.next = w.path[0];
                w.blocked = 0;
                return false;
            }
            if (!reached && !(look && !far_end && NavGraph::clear(world, e.id(), at, w.path[1]))) {
                break;
            }
            w.path.erase(w.path.begin());
        }
        if (w.path.empty()) {
            // No way by the graph: a door right ahead it can open is waited for.
            if (distance < 256.0f && door_ahead(world, e, at, goal)) {
                actions.stop(world, e.id());
                return false;
            }
            return std::nullopt;
        }
        next = w.path.front();
        if (std::hypot(next[0] - at[0], next[1] - at[1]) < 16.0f && w.path.size() == 1) {
            w.path.clear();
            return true; // The way ends short of the goal: as far as it goes.
        }
        if (look) {
            door_ahead(world, e, at, next); // A closed door in the way: it opens it.
        }
    } else {
        w.path.clear();
    }
    const formats::Vec3 target = next;
    // Round something in its way: by the point to its side first.
    if (w.detour) {
        if (time >= w.detour_until || std::hypot((*w.detour)[0] - at[0], (*w.detour)[1] - at[1]) < 6.0f) {
            w.detour.reset();
        } else {
            next = *w.detour;
        }
    }
    w.next = next;
    std::string move(activity);
    if (!actions.loop(world, e.id(), move, time, w.rate)) {
        move = "ACT_RUN";
        actions.loop(world, e.id(), move, time, w.rate);
    }
    float dx = next[0] - at[0], dy = next[1] - at[1];
    if (w.steer != 0.0f) {
        // Steered off its way by `steer` degrees (a rat's weave).
        const float c = std::cos(w.steer / kDegrees), sn = std::sin(w.steer / kDegrees);
        const float rx = c * dx - sn * dy, ry = sn * dx + c * dy;
        dx = rx;
        dy = ry;
    }
    const float ahead = std::max(std::hypot(dx, dy), 1e-3f);
    const float want = std::atan2(dy, dx) * kDegrees;
    const float off = std::remainder(w.facing.value_or(want) - e.yaw(), 360.0f);
    const float turn_rate = w.turn_rate > 0.0f ? w.turn_rate : kTurnRate;
    if (const float turn = std::clamp(off, -turn_rate * dt, turn_rate * dt); turn != 0.0f) {
        e.face(world, e.yaw() + turn);
    }
    float speed = std::max(actions.ground_speed(world, e.id(), move), 20.0f) * w.rate;
    if (w.facing) {
        // Its gait the way against its facing (as the circling's).
        const float move_yaw = std::remainder(e.yaw() - want, 360.0f);
        actions.set_move_yaw(e.id(), move_yaw);
        speed = std::max(actions.ground_speed(world, e.id(), move, move_yaw), 20.0f) * w.rate;
    }
    const float step = std::min(speed * dt, w.detour ? ahead : distance - reach);
    if (step > 0.0f && (w.facing || std::abs(std::remainder(want - e.yaw(), 360.0f)) < 90.0f)) {
        npc_step(world, e, dx / ahead * step, dy / ahead * step);
        const formats::Vec3 now = e.position();
        if (std::hypot(now[0] - at[0], now[1] - at[1]) >= step * 0.25f) {
            w.blocked = 0;
            return false;
        }
        // Not getting on. After half a second, a way round: a point to
        // either side, nearer ones first, clear from here and with the way
        // clear from it (as Source's local navigation triangulates). After
        // three, there is no way.
        const float before = w.blocked;
        w.blocked += dt;
        if (w.blocked >= 3.0f) {
            w.blocked = 0;
            w.detour.reset();
            w.path.clear();
            return std::nullopt;
        }
        if (std::floor(w.blocked / 0.5f) > std::floor(before / 0.5f)) {
            const formats::Vec3 to = target;
            const float tx = to[0] - now[0], ty = to[1] - now[1];
            const float length = std::max(std::hypot(tx, ty), 1e-3f);
            const float fx = tx / length, fy = ty / length;
            w.detour.reset();
            for (const float side : {24.0f, -24.0f, 48.0f, -48.0f, 72.0f, -72.0f, 96.0f, -96.0f}) {
                for (const float forward : {std::min(32.0f, length), 0.0f}) {
                    const formats::Vec3 apex{now[0] + fx * forward - fy * side, now[1] + fy * forward + fx * side, now[2]};
                    if (NavGraph::clear(world, e.id(), now, apex) && NavGraph::clear(world, e.id(), apex, to)) {
                        w.detour = apex;
                        w.detour_until = time + 4.0f;
                        break;
                    }
                }
                if (w.detour) {
                    break;
                }
            }
        }
    }
    return false;
}

} // namespace openbl::game
