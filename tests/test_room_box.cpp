// OpenBL's room reflections (render/room_box.hpp; docs/RENDERING.md#room-reflections).
#include "openbl/render/room_box.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <vector>

using namespace openbl::render;

namespace {

using Vec = std::array<float, 3>;

// What lines from the origin meet in a room of these sides, turned by
// `degrees`; `reach`: a line longer than it meets nothing.
std::vector<RoomHit> room(const std::vector<RoomLine>& lines, const std::array<float, 6>& sides, float degrees) {
    const float c = std::cos(degrees * 3.14159265f / 180.0f), s = std::sin(degrees * 3.14159265f / 180.0f);
    std::vector<RoomHit> out;
    for (const RoomLine& line : lines) {
        const Vec d{line.direction[0] * c + line.direction[1] * s, line.direction[1] * c - line.direction[0] * s,
                    line.direction[2]};
        RoomHit hit{line.direction, kRoomReach, {}, false};
        for (std::size_t k = 0; k < 3; ++k) {
            const float to = (d[k] > 0.0f ? sides[k + 3] : sides[k]) / std::max(std::abs(d[k]), 1e-6f);
            if (to < hit.distance) {
                hit.distance = to;
                hit.wall = true;
                Vec n{};
                n[k] = d[k] > 0.0f ? -1.0f : 1.0f;
                hit.normal = {n[0] * c - n[1] * s, n[0] * s + n[1] * c, n[2]};
            }
        }
        out.push_back(hit);
    }
    return out;
}

Vec unit(const Vec& v) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return {v[0] / l, v[1] / l, v[2] / l};
}

} // namespace

TEST_CASE("A room's box is found, straight and turned") {
    const auto lines = room_lines();
    const std::array<float, 6> sides{100, 60, 48, 220, 300, 80};
    for (const float degrees : {0.0f, 30.0f}) {
        const RoomBox box = fit_room_box({10, 20, 30}, lines, room(lines, sides, degrees));
        CHECK(box.error < 0.01f);
        CHECK(box.strength == doctest::Approx(1.0f));
        CHECK(box.turn_sin == doctest::Approx(std::sin(degrees * 3.14159265f / 180.0f)).epsilon(0.001));
        for (std::size_t k = 0; k < 6; ++k) {
            CHECK(box.sides[k] == doctest::Approx(sides[k]).epsilon(0.02));
        }
    }
}

TEST_CASE("A pillar in the room is not one of its walls, and open country has no box") {
    const auto lines = room_lines();
    const std::array<float, 6> sides{200, 200, 48, 200, 200, 80};
    auto hits = room(lines, sides, 0.0f);
    for (RoomHit& h : hits) {
        // A pillar 40 units off along x, 24 wide.
        if (h.direction[0] > 0.5f && std::abs(h.direction[1] / h.direction[0]) < 0.3f) {
            h.distance = 40.0f / h.direction[0];
            h.normal = {-1, 0, 0};
        }
    }
    const RoomBox box = fit_room_box({0, 0, 0}, lines, hits);
    CHECK(box.sides[3] == doctest::Approx(200.0f).epsilon(0.02));
    CHECK(box.strength > 0.5f);

    // Ground alone, and things here and there at any distance and angle.
    std::vector<RoomHit> open;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const Vec d = lines[i].direction;
        RoomHit h{d, kRoomReach, {}, false};
        if (d[2] < -0.01f) {
            h = {d, std::min(60.0f / -d[2], kRoomReach), {0, 0, 1}, true};
        }
        if (d[2] < 0.7f && i % 3 != 0) {
            h = {d, 80.0f + static_cast<float>((i * 7919) % 1500), unit({-d[0], -d[1], 0.0f}), true};
        }
        open.push_back(h);
    }
    CHECK(fit_room_box({0, 0, 0}, lines, open).strength < 0.05f);
}

TEST_CASE("A reflection is looked up where it meets the room's wall") {
    RoomBox box;
    box.origin = {0, 0, 0};
    box.sides = {100, 100, 50, 100, 100, 50};
    box.strength = 1.0f;
    // From a place off the middle, straight at the wall at x = 100: seen from the middle, aside.
    const Vec a = room_direction(box, {0, 50, 0}, {1, 0, 0});
    CHECK(a[0] == doctest::Approx(100.0f));
    CHECK(a[1] == doctest::Approx(50.0f));
    // From the middle itself nothing changes.
    const Vec b = unit(room_direction(box, {0, 0, 0}, unit({1, 2, 0.5f})));
    CHECK(b[1] == doctest::Approx(unit({1, 2, 0.5f})[1]));
    // Outside the box the direction is kept.
    const Vec c = unit(room_direction(box, {0, 180, 0}, {1, 0, 0}));
    CHECK(c[0] == doctest::Approx(1.0f));
    // Turned a quarter, its short and long sides change places.
    box.sides = {100, 40, 50, 100, 40, 50};
    box.turn_cos = 0.0f;
    box.turn_sin = 1.0f;
    CHECK(room_direction(box, {0, 0, 0}, {1, 0, 0})[0] == doctest::Approx(40.0f));
    CHECK(room_direction(box, {0, 0, 0}, {0, 1, 0})[1] == doctest::Approx(100.0f));
}
