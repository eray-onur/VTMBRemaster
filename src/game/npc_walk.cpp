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

// A walker and its way's nodes (OpenBL's, after what was read of the
// original's navigator, 0x102ef1a0, which walks to a waypoint itself and
// goes on from beside one only where it is held up there). A node is come
// by at the node itself; from within kNodeNear of it, or from anywhere on
// the way to it, only if the next one is straight ahead with nothing
// between; from within kNodeHeldUp once it has not got on for half a
// second with someone between it and the node (or on the node); and from
// within kNodeNear once it has not for a second, whatever holds it (a node
// it cannot stand at). Until 2026-12-28 a node counted as come by from 16
// units whatever lay ahead: a link that passes a corner closely was then
// begun from beside its node, into the corner, and the NPC stood against
// it for good (Prelude II's gas station: the clerk before the end of his
// counter, his place behind it).
constexpr float kAtNode = 2.0f, kNodeNear = 16.0f, kNodeHeldUp = 40.0f;
// Getting on is leaving less of its way than it has yet: by a tenth of a
// step at least (a slide along a wall up to some 70 degrees off its way
// still counts, as it did when any movement counted).
constexpr float kGain = 0.1f;
constexpr float kHeldUp = 0.5f, kNoWay = 3.0f; // Seconds not getting on: a way round looked for; no way.
// Its steps not moving it for this long, it stands and does not walk on
// the spot (as Source's navigator sets the stopped activity when a move is
// blocked).
constexpr float kStands = 0.25f;
// A walker that looks for another way (NpcWalk::reroute): how long a link
// it found no way along is kept off its ways (as the fighters', npc_combat.cpp),
// and how many it finds so before it has no way at all.
constexpr float kAvoidSeconds = 30.0f;
constexpr std::size_t kOtherWays = 3;
// One that goes through whoever holds it up: until it is this far clear
// of them, for this long at most.
constexpr float kThroughClear = 8.0f;
// A goal that was straight ahead and is so no more is taken for it again
// only from this much nearer (OpenBL's). Until 2026-12-30 it was as soon as
// NavGraph::clear said so, which near a goal that lies in something (a bus
// stop's place in Santa Monica, in its bench) said yes at one spot and no a
// step on: the NPC went at the goal, turned round for its way's node, and
// back, for ever, and as each turn began a way anew it never gave up.
constexpr float kNearer = 8.0f;
// How near a goal it may stop short of (NpcWalk::stops_short) the line to
// where it would stop is looked at too.
constexpr float kLooksShort = 96.0f;
constexpr float kBeside = 8.0f; // How near its hull one it stands against is.
// Looks for a way round, half a second apart, that found none with the same
// one holding it up in the same place (within kStoodStill units): from the
// second, what is in its way stands.
constexpr int kStandsFast = 2;
constexpr float kStoodStill = 4.0f;

// How far apart two characters' hulls are, along the axis they are
// furthest apart on (under 0: one is in the other).
float hulls_apart(const sim::Entity& a, const sim::Entity& b) {
    const sim::NpcHull ha = sim::npc_hull(a), hb = sim::npc_hull(b);
    const formats::Vec3 pa = a.position(), pb = b.position();
    float apart = -1e9f;
    for (int k = 0; k < 2; ++k) {
        apart = std::max(apart, std::max(pa[k] + ha.mins[k] - (pb[k] + hb.maxs[k]), pb[k] + hb.mins[k] - (pa[k] + ha.maxs[k])));
    }
    return apart;
}

} // namespace

sim::EntityId npc_push_obstruction(sim::World& world, sim::EntityId id, const formats::Vec3& v, bool steps_over,
                                   sim::EntityId except) {
    // FindObstruction (0x103c0160): its box, 4 units up, swept 24 units
    // along its facing (MASK_NPCSOLID: the characters too); the world is
    // none. (Passed as the second to leave out, so the light props OpenBL's
    // NPCs shove through count.)
    constexpr std::int32_t kNpcSolid = kWorld | sim::contents::Monster;
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return sim::kNoEntity;
    }
    const formats::Vec3 at = e->position();
    const float yaw = e->yaw() / kDegrees;
    const formats::Vec3 from{at[0], at[1], at[2] + 4.0f};
    const formats::Vec3 to{from[0] + std::cos(yaw) * kObstructionLookahead,
                           from[1] + std::sin(yaw) * kObstructionLookahead, from[2]};
    const sim::NpcHull hull = sim::npc_hull(*e);
    const sim::Trace t = world.trace(from, to, hull.mins, hull.maxs, kNpcSolid, sim::kNoEntity, id);
    if (t.fraction >= 1.0f || t.entity < 0) {
        return sim::kNoEntity;
    }
    if (steps_over && world.trace({from[0], from[1], from[2] + kStepHeight}, {to[0], to[1], to[2] + kStepHeight},
                                  hull.mins, hull.maxs, kNpcSolid, sim::kNoEntity, id)
                              .fraction >= 1.0f) {
        return sim::kNoEntity;
    }
    // PushObstruction (0x103c05e0): only what has a physics object (a
    // physics prop; *inferred*: its filter, vt+0x114, not read through).
    // Debris lets NPCs through, so it is never in the way.
    const auto prop = static_cast<sim::EntityId>(t.entity);
    sim::PhysicsProps& physics = world.physics();
    const sim::PhysicsProps::Body* body = physics.body(prop);
    if (!body || prop == except || body->frozen || body->held || physics.debris(prop)) {
        return prop;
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
    return prop;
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

formats::Vec3 npc_stands(const sim::World& world, const sim::Entity& e) {
    const sim::Player* player = world.player();
    return player && player->id() == e.id() ? player->feet() : e.position();
}

const sim::Entity* npc_standing_at(const sim::World& world, const sim::Entity& e, const formats::Vec3& at, float pad) {
    constexpr float kOver = 24.0f; // A step up, and some: one who stands higher than this is on another floor.
    const sim::NpcHull hull = sim::npc_hull(e);
    const sim::Trace t = world.trace({at[0], at[1], at[2] + hull.maxs[2] + kOver}, {at[0], at[1], at[2] + 1.0f},
                                     {hull.mins[0] - pad, hull.mins[1] - pad, hull.mins[2]},
                                     {hull.maxs[0] + pad, hull.maxs[1] + pad, hull.maxs[2]}, sim::contents::Monster,
                                     e.id());
    if (t.fraction >= 1.0f || t.entity < 0) {
        return nullptr;
    }
    const sim::Entity* by = world.entity(static_cast<sim::EntityId>(t.entity));
    if (!by) {
        return nullptr;
    }
    return std::abs(npc_stands(world, *by)[2] - at[2]) <= kOver ? by : nullptr;
}

const sim::Entity* npc_held_by(const sim::World& world, const sim::Entity& e, const formats::Vec3& target) {
    const formats::Vec3 at = e.position();
    const sim::NpcHull hull = sim::npc_hull(e);
    const float dx = target[0] - at[0], dy = target[1] - at[1];
    const float length = std::max(std::hypot(dx, dy), 1e-3f), far = std::min(length, 64.0f);
    const sim::Trace held =
        world.trace({at[0], at[1], at[2] + 1.0f}, {at[0] + dx / length * far, at[1] + dy / length * far, at[2] + 1.0f},
                    hull.mins, hull.maxs, sim::contents::Monster, e.id());
    if ((held.start_solid || held.fraction < 1.0f) && held.entity >= 0) {
        return world.entity(static_cast<sim::EntityId>(held.entity));
    }
    return npc_standing_at(world, e, at, kBeside);
}

bool npc_through(const sim::World& world, const sim::Entity& e, NpcPass& pass, float time, float until) {
    if (pass.through != sim::kNoEntity) {
        const sim::Entity* other = world.entity(pass.through);
        if (!other || other->removed() || time >= until || hulls_apart(e, *other) >= kThroughClear) {
            pass.through = sim::kNoEntity;
        }
    }
    return pass.through == sim::kNoEntity;
}

std::optional<bool> npc_walk_to(sim::World& world, NpcActions& actions, const NavGraph* graph, sim::Entity& e,
                                NpcWalk& w, const formats::Vec3& goal, std::string_view activity, float reach,
                                float time, float dt) {
    const formats::Vec3 at = e.position();
    const float distance = std::hypot(goal[0] - at[0], goal[1] - at[1]);
    // There: what it kept of this way is not the next one's.
    const auto there = [&w] {
        w.path.clear();
        w.detour.reset();
        w.passed.reset();
        w.blocked = w.still = 0;
        w.left = -1;
        w.no_straight_until = 0;
        w.direct_lost = -1;
        w.pass.through = sim::kNoEntity;
        return true;
    };
    // Whom it goes through, until it is clear of them.
    npc_through(world, e, w.pass, time, w.through_until);
    if (distance <= reach + 0.5f) {
        return there();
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
        if (w.direct_lost >= 0 &&
            std::hypot(goal[0] - w.direct_goal[0], goal[1] - w.direct_goal[1]) > kReplanMoved) {
            w.direct_lost = -1; // Another goal, or one that has moved.
        }
        const bool was = w.direct;
        const bool may = time >= w.no_straight_until;
        const bool nearer = w.direct_lost < 0 || distance <= w.direct_lost - kNearer;
        w.direct = may && nearer && NavGraph::clear(world, e.id(), at, goal);
        if (!w.direct && may && w.stops_short > 0.0f && distance <= kLooksShort) {
            // Straight to where it may stop short of it: near enough here,
            // or by a line that is clear so far.
            const float f = 1.0f - w.stops_short / std::max(distance, w.stops_short);
            w.direct = f <= 0.0f ||
                       (nearer && NavGraph::clear(world, e.id(), at,
                                                  {at[0] + (goal[0] - at[0]) * f, at[1] + (goal[1] - at[1]) * f, at[2]}));
        }
        if (was && !w.direct) {
            w.direct_lost = distance;
            w.direct_goal = goal;
        }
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
            const std::optional<formats::Vec3> heading = w.path.size() > 1 ? std::optional(w.path[0]) : std::nullopt;
            if (time >= w.avoid_until) {
                w.avoid = {};
            }
            w.path = graph->path(world, e.id(), at, goal, w.avoid.empty() ? nullptr : &w.avoid);
            w.next_plan = time + 1.0f;
            w.planned_for = goal;
            w.left = -1;
            // The new way begins at the node nearest it, which may be the
            // one it has just come by: not back to that, if the way goes
            // on by the node it was heading for.
            if (w.passed && heading && w.path.size() > 2 && w.path[0] == *w.passed && w.path[1] == *heading) {
                w.path.erase(w.path.begin());
            }
        }
        w.waiting = false;
        while (w.path.size() > 1) {
            const float to_node = std::hypot(w.path[0][0] - at[0], w.path[0][1] - at[1]);
            const bool reached = to_node < kNodeNear;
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
            // On to the next node: at this one; or with the next straight
            // ahead (from anywhere; with a crossing next, from beside its
            // near end), and not past a spot its way keeps off.
            if (to_node >= kAtNode &&
                !(look && (reached || !far_end) && NavGraph::clear(world, e.id(), at, w.path[1]) &&
                  !NavGraph::into_spot(w.avoid.spots, at, w.path[1]))) {
                break;
            }
            w.passed = w.path.front();
            w.path.erase(w.path.begin());
            w.detour.reset();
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
            return there(); // The way ends short of the goal: as far as it goes.
        }
        if (look) {
            door_ahead(world, e, at, next); // A closed door in the way: it opens it.
        }
    } else {
        w.path.clear();
        w.passed.reset();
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
    if (w.still >= kStands) {
        actions.stop(world, e.id());
        if (actions.ground_speed(world, e.id(), move) <= 0.0f) {
            move = "ACT_RUN";
        }
    } else if (!actions.loop(world, e.id(), move, time, w.rate)) {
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
    // No further than the goal's reach, nor past a node it has to come by.
    float limit = w.detour ? ahead : distance - reach;
    if (!w.detour && w.path.size() > 1) {
        limit = std::min(limit, ahead);
    }
    const float step = std::min(speed * dt, limit);
    if (step > 0.0f && (w.facing || std::abs(std::remainder(want - e.yaw(), 360.0f)) < 90.0f)) {
        // What is left of its way from a point: to where it heads, and on
        // along its nodes.
        const auto left_from = [&](const formats::Vec3& from) {
            float d = std::hypot(target[0] - from[0], target[1] - from[1]);
            for (std::size_t k = 1; k < w.path.size(); ++k) {
                d += std::hypot(w.path[k][0] - w.path[k - 1][0], w.path[k][1] - w.path[k - 1][1]);
            }
            return d;
        };
        w.pass.met = false;
        npc_step(world, e, dx / ahead * step, dy / ahead * step, true, &w.pass);
        if (w.pass.met) {
            w.pass_until = time + 1.0f;
        } else if (time >= w.pass_until) {
            w.pass.whom = sim::kNoEntity;
            w.pass.way = w.pass.turned = 0;
        }
        const formats::Vec3 now = e.position();
        w.still = std::hypot(now[0] - at[0], now[1] - at[1]) >= step * 0.25f ? 0.0f : w.still + dt;
        // Getting on is leaving less of its way than it has yet (OpenBL's;
        // until 2026-12-28, having moved at all: two who stepped aside
        // before each other and back, for ever, were getting on by that,
        // and never looked for a way round). Towards a goal that moves,
        // and at a way's first step, less than before the step. Two things
        // neither count nor are held against it: nearing the point it goes
        // round something by, and a step that brings it nearer without
        // leaving less than it has yet (making up what a way round cost).
        const float gain = step * kGain;
        bool on = false, round = false;
        if (w.detour) {
            const float apex = std::hypot((*w.detour)[0] - now[0], (*w.detour)[1] - now[1]);
            round = w.detour_left < 0 || apex <= w.detour_left - gain;
            w.detour_left = w.detour_left < 0 ? apex : std::min(w.detour_left, apex);
        } else {
            const float was = left_from(at), after = left_from(now);
            const bool afresh =
                w.left < 0 || (w.path.empty() && std::hypot(goal[0] - w.left_goal[0], goal[1] - w.left_goal[1]) > 0.01f);
            on = after <= (afresh ? was : w.left) - gain;
            round = after <= was - gain;
            w.left = afresh ? after : std::min(w.left, after);
            w.left_goal = goal;
        }
        if (on) {
            w.blocked = 0;
            w.held = 0;
            return false;
        }
        if (round) {
            return false;
        }
        // Not getting on. After half a second, held up beside the node it
        // heads for (kNodeHeldUp, kNodeNear), on to the next from here;
        // else a way round: a point to either side, nearer ones first, the
        // side it already goes round someone by before the other, clear
        // from here and with the way clear from it (as Source's local
        // navigation triangulates), nobody standing at it or on the way on
        // from it. After three, there is no way.
        const float before = w.blocked;
        w.blocked += dt;
        // Who holds it up: the first character its hull meets within 64
        // units on its way, or with nobody there one it stands against
        // (within 8 units of its hull: stepping round them has brought it
        // up against a wall or into a corner beside them). Nobody: the
        // world.
        const auto holder = [&] { return npc_held_by(world, e, target); };
        // Whether one stands where it is going: its hull at the goal would
        // be in theirs.
        const auto on_goal = [&](const sim::Entity& by) {
            const sim::NpcHull mine = sim::npc_hull(e), theirs = sim::npc_hull(by);
            const formats::Vec3 o = npc_stands(world, by);
            return std::abs(goal[0] - o[0]) < mine.maxs[0] + theirs.maxs[0] &&
                   std::abs(goal[1] - o[1]) < mine.maxs[1] + theirs.maxs[1];
        };
        const auto no_way = [&]() -> std::optional<bool> {
            w.blocked = 0;
            w.held = 0;
            w.detour.reset();
            w.left = -1;
            w.path.clear();
            w.passed.reset();
            w.avoid = {};
            w.no_straight_until = 0;
            w.direct_lost = -1;
            w.pass.through = sim::kNoEntity;
            return std::nullopt;
        };
        // As near as the world or a prop lets it, with the goal next and no
        // further than its tolerance: there. (CAI_Navigator's
        // OnObstructionPreSteer, 0x102ef1a0: a move at the goal that is
        // stopped less than the path's tolerance short of it ends there and
        // the way is done.)
        if (w.stops_short > 0.0f && w.path.size() <= 1 && w.blocked >= kStands &&
            std::hypot(goal[0] - now[0], goal[1] - now[1]) <= w.stops_short && !holder()) {
            return there();
        }
        // No way: after three seconds, or for one that gets on all the same
        // as soon as what holds it up has stood through two looks for a
        // way round (kStandsFast).
        if (w.blocked >= kNoWay || (w.reroute && w.held >= kStandsFast)) {
            w.blocked = 0;
            w.held = 0;
            w.detour.reset();
            w.left = -1;
            // One that gets on all the same (NpcWalk::reroute; OpenBL's:
            // the original's walkers are solid to each other but for a
            // sleeper and a scripted sequence's spawnflag 4096, nothing in
            // vampire.dll asks one who stands in the way to give way, and
            // its schedule fails). Who holds it up is the first its hull
            // meets within 64 units on its way, or with nobody there one
            // it stands against. By another way round by
            // the graph, no part of which comes within its own width and 4
            // units of where they stand (held up by the world: without the
            // link it was on), kept so for 30 seconds, and until then it
            // goes by the graph though its goal is straight ahead (after
            // Source's navigator, which marks a link it fails to move
            // along stale and finds its route again). Held up by a
            // character, only by a way no more than NpcWalk::round_about
            // longer; with none, it goes through an NPC, unless they stand
            // where it is going: no character stops its steps (npc_step)
            // until it is clear of that one. The player it does not go
            // through.
            if (w.reroute) {
                if (time >= w.avoid_until) {
                    w.avoid = {};
                }
                const sim::NpcHull hull = sim::npc_hull(e);
                const sim::Entity* by = holder();
                const bool npc = by && !(world.player() && world.player()->id() == by->id());
                std::vector<formats::Vec3> other;
                if (graph && w.avoid.links.size() + w.avoid.starts.size() + w.avoid.spots.size() < kOtherWays) {
                    NavGraph::Avoid avoid = w.avoid;
                    bool kept_off = true;
                    if (by) {
                        avoid.spots.push_back({npc_stands(world, *by), hull.maxs[0] - hull.mins[0] + 4.0f});
                    } else if (w.path.size() > 1 && w.passed) {
                        avoid.links.emplace_back(*w.passed, w.path.front());
                    } else if (w.path.size() > 1) {
                        avoid.starts.push_back(w.path.front());
                    } else {
                        kept_off = false; // Held up by the world on a straight way: nothing to keep off.
                    }
                    if (kept_off) {
                        other = graph->path(world, e.id(), now, goal, &avoid);
                    }
                    if (by && !other.empty()) {
                        float around = std::hypot(other[0][0] - now[0], other[0][1] - now[1]);
                        for (std::size_t k = 1; k < other.size(); ++k) {
                            around += std::hypot(other[k][0] - other[k - 1][0], other[k][1] - other[k - 1][1]);
                        }
                        if (around > left_from(now) + w.round_about) {
                            other.clear();
                        }
                    }
                    if (!other.empty()) {
                        w.avoid = std::move(avoid);
                        w.avoid_until = w.no_straight_until = time + kAvoidSeconds;
                        w.path = std::move(other);
                        w.passed.reset();
                        w.next_plan = time + 1.0f;
                        w.planned_for = goal;
                        w.direct = false;
                        ++w.reroutes;
                        return false;
                    }
                }
                if (npc && !w.pass.through_all && w.pass.through == sim::kNoEntity) {
                    if (!on_goal(*by)) {
                        w.pass.through = by->id();
                        w.through_until = time + kNpcThroughSeconds;
                        ++w.throughs;
                        // (Its next step not getting it on, a way round
                        // what else holds it is looked for at once.)
                        w.blocked = kHeldUp - 1e-3f;
                        return false;
                    }
                }
            }
            return no_way();
        }
        if (std::floor(w.blocked / kHeldUp) > std::floor(before / kHeldUp)) {
            w.detour.reset();
            w.detour_left = -1;
            const sim::NpcHull hull = sim::npc_hull(e);
            // Held up by one who stands where it is going, with the goal
            // next (no node left to come by): there is no way there, and
            // one that gets on all the same says so at once (OpenBL's; it
            // went round and round them for as long as each point to their
            // side brought it a little nearer).
            if (w.reroute && w.path.size() <= 1) {
                if (const sim::Entity* by = holder(); by && on_goal(*by)) {
                    return no_way();
                }
            }
            // (One that goes through whoever is there has nobody in its
            // way: stepping round them it may have come up against a wall
            // or a pole beside them, and the way round that is through
            // where they stand.)
            const bool through = w.pass.through != sim::kNoEntity || w.pass.through_all;
            const auto nobody = [&](const formats::Vec3& a, const formats::Vec3& b) {
                if (through) {
                    return true;
                }
                const sim::Trace t = world.trace({a[0], a[1], a[2] + 1.0f}, {b[0], b[1], b[2] + 1.0f}, hull.mins,
                                                 hull.maxs, sim::contents::Monster, e.id());
                return !t.start_solid && t.fraction >= 1.0f;
            };
            // (And nobody at the point itself: the sweep on from it leaves
            // out one the hull starts in. Until 2026-12-28 a point in the
            // one who stood in the way was taken, the NPC walked at them
            // again, and had no way after its three seconds: Chinatown's
            // beat cop before a pedestrian at the waiting place by the
            // bench, at every try of his patrol.)
            const auto free = [&](const formats::Vec3& apex) {
                return through || !npc_standing_at(world, e, apex);
            };
            // (Not past the near end of a crossing: it waits there for the light.)
            if (w.path.size() > 1 && !(w.crosswalks && sim::crosswalk_at(world, *w.crosswalks, w.path[0]) &&
                                       sim::crosswalk_at(world, *w.crosswalks, w.path[1]))) {
                const float to_node = std::hypot(w.path[0][0] - now[0], w.path[0][1] - now[1]);
                if ((to_node < kNodeHeldUp && !nobody(now, w.path[0])) || (to_node < kNodeNear && w.blocked >= 1.0f)) {
                    w.passed = w.path.front();
                    w.path.erase(w.path.begin());
                    return false;
                }
            }
            const formats::Vec3 to = target;
            const float tx = to[0] - now[0], ty = to[1] - now[1];
            const float length = std::max(std::hypot(tx, ty), 1e-3f);
            const float fx = tx / length, fy = ty / length;
            const float first = w.pass.way > 0 ? -1.0f : 1.0f; // A point to its left has `side` over 0.
            for (const float width : {24.0f, 48.0f, 72.0f, 96.0f}) {
                for (const float side : {width * first, -width * first}) {
                    for (const float forward : {std::min(32.0f, length), 0.0f}) {
                        const formats::Vec3 apex{now[0] + fx * forward - fy * side, now[1] + fy * forward + fx * side,
                                                 now[2]};
                        if (!NavGraph::clear(world, e.id(), now, apex) || !NavGraph::clear(world, e.id(), apex, to)) {
                            continue;
                        }
                        // On from it: as far as the other's hull could reach.
                        const float ax = to[0] - apex[0], ay = to[1] - apex[1];
                        const float on_from = std::max(std::hypot(ax, ay), 1e-3f), far = std::min(on_from, 96.0f);
                        if (!free(apex) ||
                            !nobody(apex, {apex[0] + ax / on_from * far, apex[1] + ay / on_from * far, apex[2]})) {
                            continue;
                        }
                        w.detour = apex;
                        w.detour_until = time + 4.0f;
                        break;
                    }
                    if (w.detour) {
                        break;
                    }
                }
                if (w.detour) {
                    break;
                }
            }
            // None: who holds it up, and whether they are where they were
            // at the last look. (Held up by the world it waits the three
            // seconds out: a door it has opened is still swinging.)
            const sim::Entity* by = w.reroute && !w.detour ? holder() : nullptr;
            if (!by) {
                w.held = 0;
            } else {
                const formats::Vec3 where = npc_stands(world, *by);
                const bool same = w.held > 0 && by->id() == w.held_by &&
                                  std::hypot(where[0] - w.held_at[0], where[1] - w.held_at[1]) < kStoodStill;
                w.held = same ? w.held + 1 : 1;
                w.held_by = by->id();
                w.held_at = where;
            }
        }
    }
    return false;
}

} // namespace openbl::game
