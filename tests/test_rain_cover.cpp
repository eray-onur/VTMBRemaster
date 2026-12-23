#include "openbl/game/rain_cover.hpp"
#include "openbl/render/wetness.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <optional>
#include <thread>

using openbl::game::RainCover;

namespace {

// A street at z 0 open to the sky; a house on x, y 0..200 whose roof is at
// z 300 (indoors under it); an arcade on x 400..500, y 0..200, open at the
// sides (its leaves outdoor, as the compiler may mark them) under a
// building that stands from z 200 to 2000; and a colonnade on x 600..700,
// y 0..200, whose roof the collision does not hold (a brush entity's): its
// leaves stop being outdoor under z 150.
bool in(float v, float lo, float hi) { return v >= lo && v < hi; }
bool house(const std::array<float, 3>& p) { return in(p[0], 0, 200) && in(p[1], 0, 200); }
bool arcade(const std::array<float, 3>& p) { return in(p[0], 400, 500) && in(p[1], 0, 200); }
bool colonnade(const std::array<float, 3>& p) { return in(p[0], 600, 700) && in(p[1], 0, 200); }

RainCover::World made_up_world() {
    RainCover::World w;
    w.outdoors = [](const std::array<float, 3>& p) {
        if (p[2] < 0) {
            return false; // Under the street.
        }
        if (house(p)) {
            return p[2] > 300;
        }
        if (arcade(p)) {
            return p[2] < 200 || p[2] > 2000;
        }
        if (colonnade(p)) {
            return p[2] > 150;
        }
        return true;
    };
    w.open_sky = [](const std::array<float, 3>& p) { return !(arcade(p) && p[2] < 2000); };
    w.floor = [](const std::array<float, 3>& from, float bottom) -> RainCover::Hit {
        if (house(from) && from[2] > 300) {
            return {std::max(300.0f, bottom), 0.5f}; // A tarred roof: half as glossy wet.
        }
        return std::max(0.0f, bottom);
    };
    return w;
}

} // namespace

TEST_CASE("Rain cover: rain stops on roofs, not under them, nor in an arcade under a building") {
    RainCover cover(made_up_world(), false);
    CHECK_FALSE(cover.floor_at(-300, -300)); // Nothing known before it follows anyone.
    cover.follow({-100, -100, 40});
    cover.fill();
    REQUIRE(cover.floor_at(-300, -300));
    CHECK(*cover.floor_at(-300, -300) == 0.0f);     // The street.
    CHECK(*cover.floor_at(100, 100) == 300.0f);     // The house's roof.
    CHECK(*cover.floor_at(450, 100) == RainCover::kNone); // The arcade: a building over it.
    CHECK(*cover.floor_at(450, 300) == 0.0f);       // Out of it.
    // The colonnade: the rain ends where its leaves stop being outdoor, and
    // does not splash there.
    REQUIRE(cover.floor_at(650, 100));
    CHECK(*cover.floor_at(650, 100) == doctest::Approx(150.0f).epsilon(0.01));
    CHECK(cover.surface_at(650, 100) == std::optional<bool>(false));
    CHECK(cover.surface_at(-300, -300) == std::optional<bool>(true));
    CHECK(cover.surface_at(100, 100) == std::optional<bool>(true));
    // How glossy each gets wet: the street fully, the roof half, the
    // colonnade's leaves' end (no surface) not at all.
    REQUIRE(cover.gloss_at(-300, -300));
    CHECK(*cover.gloss_at(-300, -300) == 1.0f);
    CHECK(*cover.gloss_at(100, 100) == doctest::Approx(0.5f).epsilon(0.01));
    CHECK(*cover.gloss_at(650, 100) == 0.0f);
    // Out of reach: the square is kCells x kCellSize about the eye.
    CHECK_FALSE(cover.floor_at(-100 + RainCover::kCells * RainCover::kCellSize, -100));

    // Moving on: the new columns are filled, those left behind are out of reach.
    cover.follow({3000, -100, 40});
    cover.fill();
    CHECK_FALSE(cover.floor_at(-300, -300));
    REQUIRE(cover.floor_at(3500, 100));
    CHECK(*cover.floor_at(3500, 100) == 0.0f);

    // The grid as the GPU reads it: kNone where unknown, half floats.
    RainCover::Grid g;
    REQUIRE(cover.take(g));
    CHECK(g.halves.size() == RainCover::kCells * RainCover::kCells / 2);
    CHECK(g.surfaces.size() == RainCover::kCells * RainCover::kCells / 32);
    CHECK_FALSE(cover.take(g)); // Nothing new since.
}

TEST_CASE("Rain cover: the worker fills the columns nearest the player first") {
    RainCover cover(made_up_world());
    cover.follow({100, 100, 400});
    std::optional<float> roof;
    // Shown as unknown (no rain) until its column is done.
    for (int i = 0; i < 500 && (!roof || *roof == RainCover::kNone); ++i) {
        roof = cover.floor_at(100, 100);
        if (!roof || *roof == RainCover::kNone) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    REQUIRE(roof);
    CHECK(*roof == 300.0f);
}

TEST_CASE("Rain cover: wet characters, skin wet and dry fast, cloth slowly") {
    using openbl::render::Wetness;
    Wetness w;
    w.step(4.0f, 1.0f); // Four seconds in full rain: skin half wet, cloth a tenth.
    CHECK(w.skin == doctest::Approx(0.5f));
    CHECK(w.cloth == doctest::Approx(0.1f));
    w.step(4.0f, 0.5f); // Half as hard, half as fast.
    CHECK(w.skin == doctest::Approx(0.75f));
    CHECK(w.cloth == doctest::Approx(0.15f));
    for (int i = 0; i < 100; ++i) {
        w.step(1.0f, 1.0f);
    }
    CHECK(w.skin == 1.0f); // Soaked, no more.
    CHECK(w.cloth == 1.0f);
    w.step(30.0f, 0.0f); // Under cover: skin half dry, cloth hardly.
    CHECK(w.skin == doctest::Approx(0.5f));
    CHECK(w.cloth == doctest::Approx(0.9f));
    w.step(60.0f, 0.0f);
    CHECK(w.skin == 0.0f);
    CHECK(w.cloth == doctest::Approx(0.7f));
    w.step(-1.0f, 1.0f); // Time going back: nothing.
    CHECK(w.cloth == doctest::Approx(0.7f));
}
