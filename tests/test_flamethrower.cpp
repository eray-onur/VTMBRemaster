#include "openbl/game/flamethrower.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

using openbl::game::Flamethrower;
using Vec3 = openbl::formats::Vec3;

namespace {

// Fires for `seconds` at `fps`, the attack held for `held` of them: the
// links given off and the rounds taken.
struct Fired {
    int links = 0, rounds = 0;
    int lit = 0, out = 0, empty = 0;
    float firing = 0.0f; // For how long.
};
Fired fire(Flamethrower& f, int magazine, float held, float seconds, float fps) {
    Fired r;
    const float dt = 1.0f / fps;
    for (int i = 0; i < static_cast<int>(std::lround(seconds * fps)); ++i) {
        const float now = 10.0f + static_cast<float>(i) * dt;
        const Flamethrower::Beat b = f.trigger(static_cast<float>(i) * dt < held, magazine - r.rounds, now, dt);
        r.links += b.links;
        r.rounds += b.rounds;
        r.lit += b.lit;
        r.out += b.out;
        r.empty += b.empty;
        r.firing += f.firing() ? dt : 0.0f;
    }
    return r;
}

} // namespace

TEST_CASE("Flamethrower: the trigger, its least fire, the rounds and the empty tank") {
    SUBCASE("a tap fires three quarters of a second") {
        Flamethrower f;
        const Fired r = fire(f, 150, 0.05f, 2.0f, 60.0f);
        CHECK(r.lit == 1);
        CHECK(r.out == 1);
        CHECK(r.empty == 0);
        CHECK(r.firing == doctest::Approx(0.75f).epsilon(0.05));
    }
    SUBCASE("held, the same at any frame rate") {
        for (const float fps : {20.0f, 30.0f, 60.0f, 144.0f}) {
            CAPTURE(fps);
            Flamethrower f;
            const Fired r = fire(f, 150, 2.0f, 2.0f, fps);
            CHECK(std::abs(r.links - 100) <= 3);
            CHECK(std::abs(r.rounds - 60) <= 3);
        }
    }
    SUBCASE("dry, it goes out and says so once, till it is pressed again") {
        Flamethrower f;
        const Fired r = fire(f, 30, 3.0f, 3.0f, 60.0f);
        CHECK(r.rounds == 30);
        CHECK(r.firing == doctest::Approx(1.0f).epsilon(0.06));
        CHECK(r.lit == 1);
        CHECK(r.out == 1);
        CHECK(r.empty == 1);
        CHECK_FALSE(f.trigger(false, 0, 20.0f, 0.02f).empty);
        const Flamethrower::Beat b = f.trigger(true, 0, 20.1f, 0.02f);
        CHECK(b.empty);
        CHECK_FALSE(b.lit);
    }
    SUBCASE("put away") {
        Flamethrower f;
        f.trigger(true, 100, 1.0f, 0.02f);
        CHECK(f.firing());
        CHECK(f.put_away());
        CHECK_FALSE(f.firing());
        CHECK_FALSE(f.put_away());
    }
}

TEST_CASE("Flamethrower: the links slow, rise and end after a second or at what they meet") {
    for (const float fps : {30.0f, 120.0f}) {
        CAPTURE(fps);
        Flamethrower f;
        const float dt = 1.0f / fps;
        f.add({0, 0, 50}, {1, 0, 0}, {0, 0, 0}, dt);
        float x = 0.0f, z = 0.0f;
        int steps = 0;
        while (!f.links().empty() && steps < 1000) {
            x = f.links()[0].position[0];
            z = f.links()[0].position[2];
            f.fly(dt, {});
            ++steps;
        }
        // 800 * (1 - 0.1) / ln 10: 313 units, a little less by the steps.
        CHECK(x > 285.0f);
        CHECK(x < 315.0f);
        CHECK(z > 60.0f); // Risen.
        CHECK(static_cast<float>(steps) * dt == doctest::Approx(1.0f).epsilon(0.05));
    }
    Flamethrower f;
    f.add({0, 0, 0}, {1, 0, 0}, {0, 0, 0}, 0.02f);
    const std::uint32_t number = f.links()[0].number;
    for (int i = 0; i < 20; ++i) {
        f.fly(0.02f, [](const auto&, const Vec3&, const Vec3& to) { return to[0] >= 100.0f; });
    }
    CHECK(f.links().empty());
    CHECK(f.take_struck() == std::vector<std::uint32_t>{number});
    CHECK(f.take_struck().empty());
    // No more than fifty: the oldest goes.
    for (int i = 0; i < 70; ++i) {
        f.add({static_cast<float>(i), 0, 0}, {1, 0, 0}, {0, 0, 0}, 0.0f);
    }
    CHECK(f.links().size() == Flamethrower::kLinks);
}

TEST_CASE("Flamethrower: whom it burns, and wood that burns on") {
    Flamethrower f;
    f.add({100, 0, 40}, {1, 0, 0}, {0, 0, 0}, 0.0f);
    CHECK(f.near({110, -16, 0}, {142, 16, 72}) != nullptr);  // 10 units off.
    CHECK(f.near({113, -16, 0}, {145, 16, 72}) == nullptr);  // 13.
    CHECK(f.burns(5, 1.0f));
    CHECK_FALSE(f.burns(5, 1.4f));
    CHECK(f.burns(6, 1.4f));
    CHECK(f.burns(5, 1.5f));

    CHECK_FALSE(f.wood_due(2.0f));
    CHECK(f.light_wood({0, 0, 0}, 2.0f));
    CHECK_FALSE(f.light_wood({5, 0, 0}, 2.1f)); // The same fire.
    CHECK(f.light_wood({20, 0, 0}, 2.1f));
    CHECK(f.wood_at({10, 0, 0}) == 2);
    CHECK(f.wood_at({-10, 0, 0}) == 1);
    CHECK(f.wood_at({100, 0, 0}) == 0);
    int due = 0;
    for (float t = 2.1f; t < 7.0f; t += 0.05f) {
        due += f.wood_due(t);
    }
    CHECK(due >= 5); // Every half second for three.
    CHECK(due <= 7);
    CHECK(f.wood_at({10, 0, 0}) == 0);
}
