#include "openbl/game/furniture_cover.hpp"

#include "openbl/sim/collision.hpp"
#include "openbl/sim/loose_things.hpp"
#include "openbl/sim/physics.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

using formats::Vec3;

constexpr float kDegrees = 57.29577951308232f;
constexpr float kStep = 18.0f;
constexpr float kGap = 2.0f; // Between the body's box and the prop.
constexpr std::int32_t kStops = sim::contents::Solid | sim::contents::Moveable | sim::contents::LightProps;

// `p`, of the body's own axes, turned into the world.
Vec3 turned(const sim::PhysicsProps::Quat& q, const Vec3& p) {
    const Vec3 u{q[0], q[1], q[2]};
    const Vec3 t{2 * (u[1] * p[2] - u[2] * p[1]), 2 * (u[2] * p[0] - u[0] * p[2]), 2 * (u[0] * p[1] - u[1] * p[0])};
    return {p[0] + q[3] * t[0] + u[1] * t[2] - u[2] * t[1], p[1] + q[3] * t[1] + u[2] * t[0] - u[0] * t[2],
            p[2] + q[3] * t[2] + u[0] * t[1] - u[1] * t[0]};
}

sim::EntityId player_of(const sim::World& world) { return world.player() ? world.player()->id() : sim::kNoEntity; }

} // namespace

bool is_furniture(const sim::World& world, sim::EntityId prop) {
    if (!kFurnitureCover || !sim::kLooseThings) {
        return false;
    }
    const sim::PhysicsProps& physics = world.physics();
    const sim::PhysicsProps::Body* b = physics.body(prop);
    const sim::Entity* e = world.entity(prop);
    if (!b || !e || e->removed() || e->hidden() || b->mass < kFurnitureMass || b->points.empty() || b->frozen ||
        b->held || b->debris || physics.held_by_constraint(prop) || (physics.carried() && physics.carried()->body == prop)) {
        return false;
    }
    return b->asleep || std::hypot(b->v[0], b->v[1], b->v[2]) < 5.0f;
}

std::optional<FurnitureSpot> behind_furniture(const sim::World& world, sim::EntityId prop, float yaw, float half,
                                              sim::EntityId who) {
    if (!is_furniture(world, prop)) {
        return std::nullopt;
    }
    const sim::PhysicsProps::Body& b = *world.physics().body(prop);
    // Square to the side of it that `yaw` meets: along whichever of its axes
    // lies nearest.
    float best = -2.0f;
    Vec3 ahead{std::cos(yaw / kDegrees), std::sin(yaw / kDegrees), 0};
    const Vec3 to = ahead;
    for (int k = 0; k < 3; ++k) {
        Vec3 axis{};
        axis[static_cast<std::size_t>(k)] = 1.0f;
        axis = turned(b.q, axis);
        const float flat = std::hypot(axis[0], axis[1]);
        if (flat < 0.7f) {
            continue; // The one that stands up.
        }
        const float along = (axis[0] * to[0] + axis[1] * to[1]) / flat, sign = along < 0 ? -1.0f : 1.0f;
        if (std::abs(along) > best) {
            best = std::abs(along);
            ahead = {sign * axis[0] / flat, sign * axis[1] / flat, 0};
        }
    }
    const Vec3 side{-ahead[1], ahead[0], 0};
    float back = 0, left = -1e9f, right = 1e9f, top = -1e9f, bottom = 1e9f;
    for (const Vec3& p : b.points) {
        const Vec3 c = turned(b.q, p);
        back = std::max(back, -(c[0] * ahead[0] + c[1] * ahead[1]));
        left = std::max(left, c[0] * side[0] + c[1] * side[1]);
        right = std::min(right, c[0] * side[0] + c[1] * side[1]);
        top = std::max(top, c[2]);
        bottom = std::min(bottom, c[2]);
    }
    if (left - right < kFurnitureWide) {
        return std::nullopt;
    }
    const float off = back + half * (std::abs(ahead[0]) + std::abs(ahead[1])) + kGap, middle = (left + right) * 0.5f;
    const Vec3 at{b.x[0] - ahead[0] * off + side[0] * middle, b.x[1] - ahead[1] * off + side[1] * middle,
                  b.x[2] + bottom};
    // The floor there, and room to stand on it.
    const sim::Trace down = world.trace({at[0], at[1], at[2] + kStep}, {at[0], at[1], at[2] - kStep}, {-half, -half, 0},
                                        {half, half, 72.0f}, kStops, who, player_of(world));
    if (down.start_solid || down.fraction >= 1.0f || down.normal[2] < 0.7f) {
        return std::nullopt;
    }
    FurnitureSpot spot;
    spot.prop = prop;
    spot.feet = {at[0], at[1], at[2] + kStep - 2.0f * kStep * down.fraction};
    spot.yaw = std::atan2(ahead[1], ahead[0]) * kDegrees;
    spot.top = b.x[2] + top - spot.feet[2];
    spot.wide = (left - right) * 0.5f;
    spot.at = b.x;
    if (spot.top < kFurnitureTall || spot.top > kFurnitureOver) {
        return std::nullopt;
    }
    return spot;
}

bool furniture_hides(const sim::World& world, const FurnitureSpot& spot, const Vec3& eye, sim::EntityId who) {
    const float yaw = spot.yaw / kDegrees;
    const Vec3 side{-std::sin(yaw), std::cos(yaw), 0};
    // Low down, and to either side of the middle: a table's open legs hide nobody.
    for (const auto& [aside, height] : {std::pair{0.0f, 12.0f}, {0.0f, 24.0f}, {-10.0f, 20.0f}, {10.0f, 20.0f}}) {
        const Vec3 at{spot.feet[0] + side[0] * aside, spot.feet[1] + side[1] * aside, spot.feet[2] + height};
        const sim::Trace t = world.trace(eye, at, {0, 0, 0}, {0, 0, 0}, kStops, who, player_of(world));
        if (t.fraction >= 1.0f) {
            return false;
        }
    }
    return true;
}

std::optional<FurnitureSpot> find_furniture_cover(const sim::World& world, sim::EntityId player, const Vec3& feet,
                                                  float yaw, float reach) {
    std::optional<FurnitureSpot> best;
    if (!kFurnitureCover) {
        return best;
    }
    constexpr float kHalf = 16.0f;
    for (const sim::EntityId prop : world.physics().heavy(kFurnitureMass)) {
        const sim::PhysicsProps::Body& b = *world.physics().body(prop);
        if (std::hypot(b.x[0] - feet[0], b.x[1] - feet[1]) > reach + b.radius + 2.0f * kHalf) {
            continue;
        }
        // The side they look at it over, or the one next to it: of a crate that
        // stands askew the nearer may be either.
        for (const float turn : {0.0f, 45.0f, -45.0f}) {
            const auto spot = behind_furniture(world, prop, yaw + turn, kHalf, player);
            if (!spot || std::abs(std::remainder(spot->yaw - yaw, 360.0f)) > 60.0f) {
                continue;
            }
            const float far = std::hypot(spot->feet[0] - feet[0], spot->feet[1] - feet[1]);
            if (far > reach || std::abs(spot->feet[2] - feet[2]) > kStep) {
                continue;
            }
            // It hides them from what is ahead, and they can look over it.
            const Vec3 ahead{std::cos(spot->yaw / kDegrees), std::sin(spot->yaw / kDegrees), 0};
            const float past = 2.0f * b.radius + 2.0f * kHalf;
            const Vec3 over{spot->feet[0], spot->feet[1], spot->feet[2] + 56.0f};
            const sim::Trace look = world.trace(over, {over[0] + ahead[0] * past, over[1] + ahead[1] * past, over[2]},
                                                {-2, -2, -2}, {2, 2, 2}, kStops, player);
            if (look.fraction < 1.0f || look.start_solid ||
                !furniture_hides(world, *spot, {over[0] + ahead[0] * past, over[1] + ahead[1] * past, over[2]}, player)) {
                continue;
            }
            const auto way = [&](float raised) {
                const sim::Trace t = world.trace({feet[0], feet[1], feet[2] + raised},
                                                 {spot->feet[0], spot->feet[1], spot->feet[2] + raised}, {-kHalf, -kHalf, 0},
                                                 {kHalf, kHalf, 72.0f}, sim::contents::PlayerSolid, player);
                return t.fraction >= 1.0f && !t.start_solid;
            };
            if (!way(1.0f) && !way(kStep)) {
                continue;
            }
            if (!best || far < std::hypot(best->feet[0] - feet[0], best->feet[1] - feet[1])) {
                best = spot;
            }
        }
    }
    return best;
}

bool way_behind(const sim::World& world, FurnitureSpot& spot, const Vec3& from, float half) {
    // A body's width of it, at the height of the knees.
    const auto clear = [&](const Vec3& a, const Vec3& b) {
        const Vec3 way{b[0] - a[0], b[1] - a[1], 0};
        const float length = std::max(std::hypot(way[0], way[1]), 1.0f);
        for (const float aside : {-half, 0.0f, half}) {
            const float dx = -way[1] / length * aside, dy = way[0] / length * aside, z = spot.feet[2] + 20.0f;
            const sim::Trace t = world.trace_prop(spot.prop, {a[0] + dx, a[1] + dy, z}, {b[0] + dx, b[1] + dy, z});
            if (t.fraction < 1.0f || t.start_solid) {
                return false;
            }
        }
        return true;
    };
    // (And past walls beside it.)
    const auto open = [&](const Vec3& a, const Vec3& b) {
        const sim::Trace t = world.trace({a[0], a[1], a[2] + kStep}, {b[0], b[1], b[2] + kStep}, {-half, -half, 0},
                                         {half, half, 72.0f - kStep}, kStops, player_of(world));
        return t.fraction >= 1.0f && !t.start_solid;
    };
    spot.round.clear();
    if (clear(from, spot.feet)) {
        return true;
    }
    const float yaw = spot.yaw / kDegrees;
    const Vec3 ahead{std::cos(yaw), std::sin(yaw), 0}, side{-ahead[1], ahead[0], 0};
    const auto place = [&](float along, float aside) {
        return Vec3{spot.feet[0] + ahead[0] * along + side[0] * aside, spot.feet[1] + ahead[1] * along + side[1] * aside,
                    spot.feet[2]};
    };
    const float deep = 2.0f * ((spot.at[0] - spot.feet[0]) * ahead[0] + (spot.at[1] - spot.feet[1]) * ahead[1]);
    const float near_side = (from[0] - spot.feet[0]) * side[0] + (from[1] - spot.feet[1]) * side[1] < 0 ? -1.0f : 1.0f;
    for (const float on : {near_side, -near_side}) {
        const float out = on * (spot.wide + 1.5f * half + 2.0f * kGap);
        const Vec3 back = place(0, out), front = place(deep, out);
        if (!clear(back, spot.feet) || !open(back, spot.feet)) {
            continue;
        }
        if (clear(from, back)) {
            spot.round = {back};
            return true;
        }
        if (clear(from, front) && clear(front, back) && open(front, back)) {
            spot.round = {front, back};
            return true;
        }
    }
    return false;
}

bool furniture_holds(const sim::World& world, const FurnitureSpot& spot) {
    const sim::PhysicsProps::Body* b = world.physics().body(spot.prop);
    const sim::Entity* e = world.entity(spot.prop);
    return b && e && !e->removed() && !e->hidden() &&
           std::hypot(b->x[0] - spot.at[0], b->x[1] - spot.at[1], b->x[2] - spot.at[2]) < kFurnitureMoved;
}

} // namespace openbl::game
