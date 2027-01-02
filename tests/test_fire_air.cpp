// The air of a burning forest (docs/RENDERING.md#fire-air): what the pictures
// of Griffith Park's fire stand for, and the ash and the sparks that drift in it.

#include "openbl/render/fire_sparks.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace openbl;
using render::fire_picture;
using render::FirePicture;
using render::FireDrift;
using render::Spark;

TEST_CASE("Fire air: a wide filled picture is smoke, a wide one of a few dots a handful of ash, a small one an ember") {
    // SmokeyAir_test: 600 by 1800 units of fire-spritesmall, 29% filled.
    CHECK(fire_picture(1800.0f, 600.0f, 0.29f) == FirePicture::Smoke);
    // sp_observatory_2_ash_fx1: ashgroup, 0.3% filled.
    CHECK(fire_picture(160.0f, 320.0f, 0.003f) == FirePicture::Flakes);
    CHECK(fire_picture(4.0f, 4.0f, 0.11f) == FirePicture::Ember);
}

TEST_CASE("Fire air: ash falls, sparks fly up and cool, both stay about the player, and none is under a roof") {
    FireDrift drift;
    particles::Vec3 eye{100.0f, 200.0f, 300.0f};
    const float dt = 1.0f / 60.0f;
    double fall = 0, rise = 0;
    std::size_t flakes = 0, sparks = 0;
    for (int i = 0; i < 300; ++i) {
        eye[0] += 200.0f * dt; // At a run.
        drift.update(eye, dt, {}, {});
        for (const Spark& s : drift.sparks()) {
            (s.ash ? fall : rise) += s.velocity[2];
            ++(s.ash ? flakes : sparks);
            REQUIRE(std::fabs(s.origin[0] - eye[0]) <= 761.0f);
            REQUIRE(std::fabs(s.origin[2] - eye[2]) <= 421.0f);
            REQUIRE(s.strength <= 1.0f);
            REQUIRE(s.heat >= 0.0f);
        }
    }
    CHECK(fall / flakes < -12.0);
    CHECK(fall / flakes > -45.0);
    CHECK(rise / sparks > 20.0);
    CHECK(flakes / 300 > 900); // As many at a run as standing.
    CHECK(sparks / 300 > 200);
    CHECK(drift.sparks().size() <= FireDrift::kCount);

    // None past a wall (x under the eye's), once each has been looked at.
    const float wall = eye[0];
    for (int i = 0; i < 60; ++i) {
        drift.update(eye, dt, {}, [&](const particles::Vec3& p) { return p[0] < wall; });
    }
    for (const Spark& s : drift.sparks()) {
        CHECK(s.origin[0] >= wall - 25.0f); // (On its way out of sight.)
    }
    // Everything indoors: nothing at all. And it stands still with the clock.
    for (int i = 0; i < 60; ++i) {
        drift.update(eye, dt, {}, [](const particles::Vec3&) { return true; });
    }
    CHECK(drift.sparks().empty());
}

TEST_CASE("Fire air: nothing moves while the clock stands, and a fire carries the ash near it up") {
    FireDrift drift;
    const particles::Vec3 eye{};
    drift.update(eye, 1.0f / 60.0f, {}, {});
    const std::vector<Spark> before = drift.sparks();
    drift.update(eye, 0.0f, {}, {});
    REQUIRE(drift.sparks().size() == before.size());
    for (std::size_t i = 0; i < before.size(); ++i) {
        CHECK(drift.sparks()[i].origin == before[i].origin);
    }
    const render::Blaze fire{{0.0f, 0.0f, 0.0f}, 130.0f, 1.0f};
    drift.update(eye, 1.0f / 60.0f, std::span(&fire, 1), {});
    double by_it = 0;
    int n = 0;
    for (const Spark& s : drift.sparks()) {
        if (s.ash && std::hypot(s.origin[0], s.origin[1], s.origin[2]) < 100.0f) {
            by_it += s.velocity[2];
            ++n;
        }
    }
    REQUIRE(n > 5);
    CHECK(by_it / n > 15.0);
}
