// OpenBL's wet footprints and splashes (docs/RENDERING.md#wet-footsteps).
#include "openbl/game/wet_footsteps.hpp"

#include <doctest/doctest.h>

#include <cmath>

using namespace openbl;
using game::WetFootsteps;

namespace {

// Rain-wet up to x = 0, dry past it; a puddle about (-200, 0); water past x = 2000;
// an edge at x = 1000, the ground 8 lower beyond.
WetFootsteps::World street() {
    WetFootsteps::World w;
    w.ground = [](const formats::Vec3& at) -> std::optional<WetFootsteps::Ground> {
        WetFootsteps::Ground g;
        g.point = {at[0], at[1], at[0] > 1000.0f ? -8.0f : 0.0f};
        g.wet = at[0] < 0.0f ? 1.0f : 0.0f;
        g.puddle = std::abs(at[0] + 200.0f) < 30.0f ? 1.0f : 0.0f;
        g.water = at[0] > 2000.0f;
        return g;
    };
    w.light = [](const formats::Vec3&) { return 0.5f; };
    return w;
}

} // namespace

TEST_CASE("Wet footsteps: wet feet leave prints on dry ground, each fainter, until they are dry") {
    const auto world = street();
    WetFootsteps f;
    CHECK(f.step(1, {500, 0, 0}, 0, true, 1, world) == WetFootsteps::Landed::Dry);
    CHECK(f.prints().empty()); // Dry feet leave none.
    CHECK(f.step(1, {-100, 0, 0}, 0, true, 0.6f, world) == WetFootsteps::Landed::Wet);
    CHECK(f.prints().empty()); // Nor wet ones on wet ground.
    CHECK(f.rings().empty());
    CHECK(f.soak(1) > 0.8f);
    CHECK(f.soak(2) == 0.0f);
    bool left = false;
    for (int i = 0; i < 30; ++i, left = !left) {
        CHECK(f.step(1, {20.0f + static_cast<float>(i) * 30.0f, 0, 0}, 0, left, 0.6f, world) == WetFootsteps::Landed::Dry);
    }
    REQUIRE(f.prints().size() >= 10);
    CHECK(f.prints().size() <= 16);
    for (std::size_t i = 1; i < f.prints().size(); ++i) {
        CHECK(f.prints()[i].strength < f.prints()[i - 1].strength);
        CHECK(f.prints()[i].left != f.prints()[i - 1].left);
    }
    // Going along x, the left foot is on the +y side.
    CHECK(f.prints()[0].point[1] == doctest::Approx(-WetFootsteps::kFootSide));
    CHECK(f.prints()[1].point[1] == doctest::Approx(WetFootsteps::kFootSide));
    // They dry away.
    const float before = f.prints()[0].shown();
    f.update(WetFootsteps::kPrintSeconds * 0.6f);
    CHECK(f.prints()[0].shown() < before);
    f.update(WetFootsteps::kPrintSeconds * 0.5f);
    CHECK(f.prints().empty());
}

TEST_CASE("Wet footsteps: puddles and water splash and soak; no print hangs over an edge") {
    const auto world = street();
    WetFootsteps f;
    CHECK(f.step(1, {-205, 0, 0}, 0, true, 1, world) == WetFootsteps::Landed::Puddle);
    REQUIRE(f.rings().size() == 1);
    CHECK(f.rings()[0].puddle);
    CHECK_FALSE(f.drops().empty());
    CHECK(f.soak(1) == 1.0f);
    CHECK(f.step(1, {2100, 0, 0}, 0, false, 0.3f, world) == WetFootsteps::Landed::Water);
    REQUIRE(f.rings().size() == 2);
    CHECK_FALSE(f.rings()[1].puddle);
    for (int i = 0; i < 100; ++i) {
        f.update(0.01f);
    }
    CHECK(f.rings().empty());
    CHECK(f.drops().empty());
    // The middle of the foot just before the edge, its toe past it.
    f.step(1, {988, 0, 0}, 0, true, 1, world);
    CHECK(f.prints().empty());
    f.clear();
    CHECK(f.soak(1) == 0.0f);
}

TEST_CASE("Wet footsteps: a walker's steps come by the way it goes") {
    const auto world = street();
    WetFootsteps f;
    float x = -100.0f;
    for (int i = 0; i < 400; ++i, x += 1.5f) { // 90 units a second.
        f.walk(7, {x, 0, 0}, 1.0f / 60.0f, world);
    }
    CHECK(f.prints().size() >= 8);
    const std::size_t prints = f.prints().size();
    for (int i = 0; i < 100; ++i) {
        f.walk(7, {x, 0, 0}, 1.0f / 60.0f, world); // Standing.
    }
    CHECK(f.prints().size() == prints);
    f.walk(7, {-150, 0, 0}, 1.0f / 60.0f, world); // Put elsewhere.
    CHECK(f.prints().size() == prints);
}

TEST_CASE("Wet footsteps: puddles cover some of the ground, more of it the wetter") {
    int damp = 0, wet = 0, all = 0;
    for (float y = -3000; y < 3000; y += 40) {
        for (float x = -3000; x < 3000; x += 40, ++all) {
            const float a = game::puddle_at(x, y, 0.3f), b = game::puddle_at(x, y, 1.0f);
            CHECK(b >= a);
            damp += a > 0.5f;
            wet += b > 0.5f;
        }
    }
    CHECK(damp > 0);
    CHECK(wet > damp);
    CHECK(wet < all / 3);
}
