// The air of a burning forest (docs/RENDERING.md#fire-air): what the pictures
// of Griffith Park's fire stand for, and the embers and flakes made of them.

#include "openbl/render/fire_sparks.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <vector>

using namespace openbl;
using render::fire_picture;
using render::FirePicture;
using render::scatter_sparks;
using render::Spark;

TEST_CASE("Fire air: a wide filled picture is smoke, a wide one of a few dots a handful of ash, a small one an ember") {
    // SmokeyAir_test: 600 by 1800 units of fire-spritesmall, 29% filled.
    CHECK(fire_picture(1800.0f, 600.0f, 0.29f) == FirePicture::Smoke);
    // sp_observatory_2_ash_fx1: ashgroup, 0.3% filled.
    CHECK(fire_picture(160.0f, 320.0f, 0.003f) == FirePicture::Flakes);
    CHECK(fire_picture(4.0f, 4.0f, 0.11f) == FirePicture::Ember);
}

TEST_CASE("Fire air: embers and flakes keep their places for as long as their particle lives, and none is where none may be") {
    particles::ParticleQuad q;
    q.position = {100.0f, 200.0f, 300.0f};
    q.width = 160.0f;
    q.height = 200.0f;
    q.color = {0.5f, 0.2f, 0.1f};
    q.id = 7;
    std::vector<Spark> first, again, other, outside, none;
    scatter_sparks(q, FirePicture::Flakes, {}, first);
    REQUIRE(first.size() > 4);
    for (const Spark& s : first) {
        CHECK(s.ash);
        CHECK(s.strength == doctest::Approx(0.5f));
        for (std::size_t k = 0; k < 3; ++k) {
            CHECK(std::fabs(s.origin[k] - q.position[k]) <= 100.0f);
        }
    }
    q.position[2] -= 10.0f; // It fell: all of it fell.
    scatter_sparks(q, FirePicture::Flakes, {}, again);
    REQUIRE(again.size() == first.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        CHECK(again[i].origin[0] == doctest::Approx(first[i].origin[0]));
        CHECK(again[i].origin[2] == doctest::Approx(first[i].origin[2] - 10.0f));
        CHECK(again[i].seed == first[i].seed);
    }
    q.id = 8;
    scatter_sparks(q, FirePicture::Flakes, {}, other);
    CHECK(other.front().origin[0] != first.front().origin[0]);
    // None past a wall (x under 100).
    scatter_sparks(q, FirePicture::Flakes, [](const particles::Vec3& p) { return p[0] < 100.0f; }, outside);
    CHECK(outside.size() < other.size());
    for (const Spark& s : outside) {
        CHECK(s.origin[0] >= 100.0f);
    }
    // Smoke has none, nor what does not show.
    scatter_sparks(q, FirePicture::Smoke, {}, none);
    q.color = {};
    scatter_sparks(q, FirePicture::Ember, {}, none);
    CHECK(none.empty());
}
