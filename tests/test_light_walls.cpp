#include "openbl/render/light_walls.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <random>
#include <vector>

using namespace openbl;

namespace {

using Point = std::array<float, 3>;
struct Box {
    Point lo, hi;
};

// The nearest place the line a -> b enters one of the boxes: its share of the
// line and the face's normal.
struct BoxHit {
    float t = 0.0f;
    Point normal{};
};
std::optional<BoxHit> box_trace(const std::vector<Box>& boxes, const Point& a, const Point& b) {
    std::optional<BoxHit> best;
    const Point d = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    for (const Box& box : boxes) {
        float t0 = 0.0f, t1 = 1.0f;
        Point normal{};
        bool entered = false, met = true;
        for (std::size_t i = 0; i < 3 && met; ++i) {
            if (std::abs(d[i]) < 1e-12f) {
                met = a[i] >= box.lo[i] && a[i] <= box.hi[i];
                continue;
            }
            float ta = (box.lo[i] - a[i]) / d[i], tb = (box.hi[i] - a[i]) / d[i];
            if (ta > tb) {
                std::swap(ta, tb);
            }
            if (ta > t0) {
                t0 = ta;
                normal = {};
                normal[i] = d[i] > 0.0f ? -1.0f : 1.0f;
                entered = true;
            }
            t1 = std::min(t1, tb);
            met = t0 <= t1;
        }
        if (met && entered && (!best || t0 < best->t)) {
            best = BoxHit{t0, normal};
        }
    }
    return best;
}

render::LightWalls table(const std::vector<Box>& boxes, const Point& origin, float radius) {
    return render::trace_light_walls(origin, radius,
                                     [&](const Point& a, const Point& b) -> std::optional<render::LightWallHit> {
                                         const std::optional<BoxHit> hit = box_trace(boxes, a, b);
                                         if (!hit) {
                                             return std::nullopt;
                                         }
                                         return render::LightWallHit{{a[0] + (b[0] - a[0]) * hit->t,
                                                                      a[1] + (b[1] - a[1]) * hit->t,
                                                                      a[2] + (b[2] - a[2]) * hit->t},
                                                                     hit->normal};
                                     });
}

bool seen(const std::vector<Box>& boxes, const Point& origin, const Point& p) {
    const std::optional<BoxHit> hit = box_trace(boxes, origin, p);
    return !hit || hit->t > 1.0f - 1e-4f;
}

// Points on the boxes' faces that face the light by a unit or more, a
// hundredth off them, within `radius` of it and inside no box.
std::vector<Point> surface_points(const std::vector<Box>& boxes, std::size_t count, const Point& light, float radius,
                                  unsigned seed) {
    std::mt19937 rng(seed);
    std::vector<Point> out;
    while (out.size() < count) {
        const Box& box = boxes[rng() % boxes.size()];
        const std::size_t axis = rng() % 3;
        const bool high = rng() % 2 != 0;
        Point p;
        for (std::size_t i = 0; i < 3; ++i) {
            p[i] = std::uniform_real_distribution<float>(box.lo[i], box.hi[i])(rng);
        }
        p[axis] = high ? box.hi[axis] + 0.01f : box.lo[axis] - 0.01f;
        if ((high ? light[axis] - p[axis] : p[axis] - light[axis]) < 1.0f) {
            continue;
        }
        const float x = p[0] - light[0], y = p[1] - light[1], z = p[2] - light[2];
        if (x * x + y * y + z * z > radius * radius) {
            continue;
        }
        bool inside = false;
        for (const Box& other : boxes) {
            inside = inside || (other.lo[0] < p[0] && p[0] < other.hi[0] && other.lo[1] < p[1] && p[1] < other.hi[1] &&
                                other.lo[2] < p[2] && p[2] < other.hi[2]);
        }
        if (!inside) {
            out.push_back(p);
        }
    }
    return out;
}

struct Score {
    std::size_t seen = 0, seen_dark = 0, hidden = 0, hidden_lit = 0;
    double leak = 0.0, loss = 0.0; // Means over the hidden and the seen.
};
Score score(const std::vector<Box>& boxes, const Point& light, float radius, unsigned seed) {
    const render::LightWalls walls = table(boxes, light, radius);
    Score s;
    for (const Point& p : surface_points(boxes, 4000, light, radius * 0.98f, seed)) {
        const float reach = render::light_walls_reach(walls, p);
        if (seen(boxes, light, p)) {
            ++s.seen;
            s.seen_dark += reach < 0.5f;
            s.loss += 1.0 - reach;
        } else {
            ++s.hidden;
            s.hidden_lit += reach > 0.5f;
            s.leak += reach;
        }
    }
    s.loss /= static_cast<double>(std::max<std::size_t>(s.seen, 1));
    s.leak /= static_cast<double>(std::max<std::size_t>(s.hidden, 1));
    return s;
}

constexpr float kBig = 2000.0f;

} // namespace

TEST_CASE("a light's table of walls: a direction's line keeps the plane it met, facing the light") {
    // A floor 40 under the light and a wall 100 east of it.
    const std::vector<Box> boxes = {{{-kBig, -kBig, -16}, {kBig, kBig, 0}}, {{100, -kBig, 0}, {108, kBig, 300}}};
    const Point light = {0, 0, 40};
    const render::LightWalls walls = table(boxes, light, 400.0f);
    CHECK(walls.origin == light);
    CHECK(walls.radius == 400.0f);
    // Straight down (the lowest ring): the floor, 40 under.
    const auto& down = walls.walls[0];
    CHECK(down[2] == doctest::Approx(1.0f));
    CHECK(down[3] == doctest::Approx(40.0f));
    // East, level (the first direction of the ring just over the middle): the wall, 100 off.
    const auto& east = walls.walls[8 * render::LightWalls::kAround];
    CHECK(east[0] == doctest::Approx(-1.0f));
    CHECK(east[3] == doctest::Approx(100.0f));
    // Up, where there is nothing within the radius: none.
    const auto& up = walls.walls[15 * render::LightWalls::kAround];
    CHECK(up[0] == 0.0f);
    CHECK(up[3] == render::LightWalls::kNone);
    // The directions: the first one's middle is half a step round from +x, the rings from straight down up.
    const auto d = render::light_walls_direction(0.0f, 8.0f);
    CHECK(d[0] == doctest::Approx(1.0f));
    CHECK(d[2] == doctest::Approx(0.0f).epsilon(1e-6));
    CHECK(render::light_walls_direction(3.0f, 0.0f)[2] == doctest::Approx(-1.0f));
    CHECK(render::light_walls_direction(8.0f, 8.0f)[1] == doctest::Approx(1.0f));
    // A plane along a line: the floor straight down at 40, along a line 60 degrees off at 80, and not at all upward.
    CHECK(render::light_wall_along(down, {0, 0, -1}) == doctest::Approx(40.0f));
    CHECK(render::light_wall_along(down, {0.8660254f, 0, -0.5f}) == doctest::Approx(80.0f));
    CHECK(render::light_wall_along(down, {0, 0, 1}) == render::LightWalls::kNone);
}

TEST_CASE("a light's table of walls: the room next door stays dark and what the light sees stays lit") {
    // Two rooms, a wall between them with a doorway, a floor and a ceiling:
    // the light in the first room, 100 units before the wall.
    const std::vector<Box> rooms = {
        {{-kBig, -kBig, -16}, {kBig, kBig, 0}},   {{-kBig, -kBig, 128}, {kBig, kBig, 144}},
        {{100, -kBig, 0}, {108, -24, 128}},       {{100, 24, 0}, {108, kBig, 128}},
        {{100, -24, 96}, {108, 24, 128}},         {{-200, -kBig, 0}, {-192, kBig, 128}},
        {{-kBig, 200, 0}, {kBig, 208, 128}},      {{-kBig, -208, 0}, {kBig, -200, 128}},
    };
    const Point light = {0, 0, 40};
    const render::LightWalls walls = table(rooms, light, 400.0f);
    // The floor on the light's side, and the wall's own face.
    CHECK(render::light_walls_reach(walls, {50, 60, 0.01f}) > 0.95f);
    CHECK(render::light_walls_reach(walls, {99.99f, 80, 60}) > 0.95f);
    // The floor behind the wall, which lies in the same plane as the lit floor: dark.
    CHECK(render::light_walls_reach(walls, {160, 120, 0.01f}) < 0.05f);
    CHECK(render::light_walls_reach(walls, {200, -150, 0.01f}) < 0.05f);
    // Through the doorway the next room's floor is lit.
    CHECK(render::light_walls_reach(walls, {180, 0, 0.01f}) > 0.95f);
    // The light's own place.
    CHECK(render::light_walls_reach(walls, {0.2f, 0, 40}) == 1.0f);
    // Over the surfaces at large: of those the light sees none comes out
    // under a half, of those it does not, a handful at the doorway's edge.
    const Score s = score(rooms, light, 400.0f, 7);
    CHECK(s.seen > 2000);
    CHECK(s.hidden > 200);
    CHECK(s.seen_dark * 200 <= s.seen);     // Half a percent at most.
    CHECK(s.hidden_lit * 100 <= s.hidden);  // One percent at most.
    CHECK(s.leak < 0.02);
    CHECK(s.loss < 0.02);
}

TEST_CASE("a light's table of walls: what is smaller than a direction's width stays lit") {
    // A stair of four steps 8 high, a kerb, a far wall: a rise is met by no
    // line of its own, and lies a little behind its neighbours' planes.
    const std::vector<Box> stairs = {
        {{-kBig, -kBig, -16}, {kBig, kBig, 0}}, {{60, -100, 0}, {300, 100, 8}},   {{80, -100, 8}, {300, 100, 16}},
        {{100, -100, 16}, {300, 100, 24}},      {{120, -100, 24}, {300, 100, 32}}, {{-150, -40, 0}, {-100, 40, 6}},
        {{300, -kBig, 0}, {308, kBig, 200}},
    };
    const Score s = score(stairs, {0, 0, 60}, 400.0f, 7);
    CHECK(s.seen > 3000);
    CHECK(s.seen_dark * 50 <= s.seen); // Two percent at most.
    CHECK(s.loss < 0.03);
    // A light low over the floor beside a wall's end, as a muzzle flash is.
    const std::vector<Box> corner = {
        {{-kBig, -kBig, -16}, {kBig, kBig, 0}}, {{30, -kBig, 0}, {38, 20, 128}}, {{-kBig, 60, 0}, {kBig, 68, 128}}};
    const Score c = score(corner, {0, 0, 48}, 120.0f, 7);
    CHECK(c.seen > 2000);
    CHECK(c.seen_dark * 200 <= c.seen);
    CHECK(c.hidden_lit * 50 <= std::max<std::size_t>(c.hidden, 50));
}

TEST_CASE("a light's table of walls: kept from frame to frame, two new ones a frame at most") {
    render::LightWallsCache cache;
    std::size_t made = 0;
    const auto make = [&](const std::array<float, 3>& origin, float radius) {
        ++made;
        auto walls = std::make_shared<render::LightWalls>();
        walls->origin = origin;
        walls->radius = radius;
        return std::shared_ptr<const render::LightWalls>(walls);
    };
    render::DynamicLight light;
    light.origin = {10, 20, 30};
    light.radius = 100.0f;
    cache.begin_frame();
    const auto first = cache.get(light, make);
    REQUIRE(first);
    CHECK(made == 1);
    // The same light a frame on, smaller and 5 units off (a flash shrinks; a hand moves): the kept table.
    cache.begin_frame();
    light.origin = {13, 24, 30};
    light.radius = 60.0f;
    CHECK(cache.get(light, make) == first);
    CHECK(made == 1);
    // Farther than the kept table was traced, or more than 8 units off: a new one.
    light.radius = 140.0f;
    const auto wider = cache.get(light, make);
    CHECK(wider != first);
    CHECK(made == 2);
    light.radius = 60.0f;
    light.origin = {30, 20, 30};
    const auto third = cache.get(light, make);
    CHECK(third != first);
    CHECK(third != wider);
    CHECK(made == 3);
    // A third new one in one frame is not traced: that light is not stopped this frame.
    light.origin = {500, 0, 0};
    CHECK(cache.get(light, make) == nullptr);
    CHECK(made == 3);
    cache.begin_frame();
    CHECK(cache.get(light, make) != nullptr);
    CHECK(made == 4);
    CHECK(cache.traced() == 4);
    // A light with no table to trace (inside a wall): that is kept as a table is, and not asked again.
    const auto none = [&](const std::array<float, 3>&, float) {
        ++made;
        return std::shared_ptr<const render::LightWalls>();
    };
    light.origin = {-500, 0, 0};
    CHECK(!cache.find(light).has_value());
    CHECK(cache.get(light, none) == nullptr);
    CHECK(made == 5);
    REQUIRE(cache.find(light).has_value());
    CHECK(*cache.find(light) == nullptr);
    cache.begin_frame();
    CHECK(cache.get(light, none) == nullptr);
    CHECK(made == 5);
    CHECK(cache.traced() == 4); // Tables, not askings.
    // No more than kTables are kept: the one unused longest goes.
    for (std::size_t i = 0; i < 2 * render::LightWallsCache::kTables; ++i) {
        cache.begin_frame();
        light.origin = {1000.0f + 100.0f * static_cast<float>(i), 0, 0};
        CHECK(cache.get(light, make) != nullptr);
    }
    cache.begin_frame();
    light.origin = {10, 20, 30};
    light.radius = 100.0f;
    const std::size_t before = made;
    CHECK(cache.get(light, make) != first);
    CHECK(made == before + 1);
    // Cleared (a map's end), nothing is kept.
    cache.clear();
    cache.begin_frame();
    CHECK(cache.get(light, make) != nullptr);
    CHECK(made == before + 2);
}

TEST_CASE("a light's table of walls: its rows for a shader") {
    render::LightWalls walls;
    walls.origin = {1, 2, 3};
    walls.radius = 77.0f;
    walls.walls[0] = {0, 0, 1, 40};
    walls.walls[render::LightWalls::kAround * render::LightWalls::kUp - 1] = {1, 0, 0, 9};
    std::vector<float> data = {5.0f, 6.0f, 7.0f, 8.0f};
    render::append_light_walls(data, walls);
    REQUIRE(data.size() == 4 + render::LightWalls::kRows * 4);
    CHECK(data[4] == 1.0f);
    CHECK(data[7] == 77.0f);
    CHECK(data[8 + 2] == 1.0f);
    CHECK(data[8 + 3] == 40.0f);
    CHECK(data[data.size() - 4] == 1.0f);
    CHECK(data[data.size() - 1] == 9.0f);
    CHECK(render::LightWalls::kRows == 513);
}
