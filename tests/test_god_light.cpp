#include "openbl/game/god_light.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

using namespace openbl;

TEST_CASE("God light: the holy light's rays, as client.dll's CGodLight") {
    game::GodLightRays rays;
    const auto check = [](const std::vector<game::GodLightRay>& r) {
        REQUIRE(r.size() == game::GodLightRays::kRays);
        for (std::size_t i = 0; i < r.size(); ++i) {
            CHECK(r[i].angle >= 0.0f);
            CHECK(r[i].angle < 360.0f);
            CHECK(r[i].speed >= -20.0f);
            CHECK(r[i].speed <= 20.0f);
            CHECK(r[i].inner >= 0.1f);
            CHECK(r[i].inner <= 0.2f);
            CHECK(r[i].outer >= 0.9f);
            CHECK(r[i].outer <= 1.0f);
            if (i > 0) {
                CHECK(r[i - 1].angle <= r[i].angle);
            }
        }
        // Every slot once: twenty lit (multiples of 3).
        std::vector<std::uint32_t> slots;
        for (const auto& ray : r) {
            slots.push_back(ray.slot);
        }
        std::sort(slots.begin(), slots.end());
        for (std::uint32_t i = 0; i < slots.size(); ++i) {
            CHECK(slots[i] == i);
        }
    };
    check(rays.rays());
    // Many frames: rays pass each other and wrap round 0 and 360.
    for (int i = 0; i < 2000; ++i) {
        rays.update(0.05f);
    }
    check(rays.rays());

    // The cone: apex at eye - (17, 97, -10), axis (25.5, 145.5, -15), 20
    // degrees about it; the eye on the axis two thirds of the way.
    const std::array<float, 3> eye{100, 200, 300};
    const std::vector<float> mesh = game::GodLightRays::mesh(rays.rays(), eye);
    REQUIRE(mesh.size() == game::GodLightRays::kRays * 3 * 8);
    const float apex[3] = {eye[0] - 17, eye[1] - 97, eye[2] + 10};
    const float axis[3] = {25.5f, 145.5f, -15.0f};
    const float axis_len = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    for (int k = 0; k < 3; ++k) {
        CHECK(apex[k] + axis[k] * 2.0f / 3.0f == doctest::Approx(eye[k]));
    }
    int lit = 0;
    for (std::size_t v = 0; v < mesh.size() / 8; ++v) {
        const float* p = &mesh[v * 8];
        const float d[3] = {p[0] - apex[0], p[1] - apex[1], p[2] - apex[2]};
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const float c = (d[0] * axis[0] + d[1] * axis[1] + d[2] * axis[2]) / (len * axis_len);
        CHECK(std::acos(c) * 180.0f / 3.14159265f == doctest::Approx(20.0f).epsilon(1e-3));
        if (v % 3 == 1 && p[4] > 0.0f) {
            ++lit;
            CHECK(p[4] == doctest::Approx(100.0f / 255.0f));
            CHECK(p[6] == doctest::Approx(80.0f / 255.0f));
        }
        if (v % 3 != 1) {
            CHECK(p[4] == 0.0f);
        }
    }
    CHECK(lit == 20);
    CHECK(game::GodLightRays::indices().size() == game::GodLightRays::kRays * 12);
}
