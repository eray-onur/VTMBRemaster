#include "openbl/sim/character.hpp"
#include "openbl/sim/ranged.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>

using namespace openbl;

namespace {

// The Brokk 17c's primary activation's Crosshair* keys (item_w_glock_17c).
formats::VdataFields glock() {
    return {{"CrosshairMinSize", "12"},     {"CrosshairFireSize", "44"},     {"CrosshairFireSizeMin", "44"},
            {"CrosshairWalkSizeMin", "12"}, {"CrosshairWalkSizeMax", "12"},  {"CrosshairRunSizeMin", "34"},
            {"CrosshairRunSizeMax", "44"},  {"CrosshairIncSpeedMin", "42"}, {"CrosshairIncSpeedMax", "50"},
            {"CrosshairDecSpeedMin", "7"},  {"CrosshairDecSpeedMax", "16"}, {"CrosshairFirePercent", "0.65"}};
}

} // namespace

TEST_CASE("Ranged accuracy: an activation's crosshair sizes, with vampire.dll's defaults") {
    const sim::CrosshairSizes g = sim::CrosshairSizes::from_activation(glock());
    CHECK(g.min == 12.0f);
    CHECK(g.run_max == 44.0f);
    CHECK(g.dec_max == 16.0f);
    CHECK(g.fire_percent == doctest::Approx(0.65f));
    // The crossbow gives no CrosshairFireSizeMin: 0 (and so on).
    const sim::CrosshairSizes none = sim::CrosshairSizes::from_activation({});
    CHECK(none.fire == 85.0f);
    CHECK(none.fire_min == 0.0f);
    CHECK(none.walk_min == 50.0f);
    CHECK(none.dec_min == 3.0f);
    CHECK(none.fire_percent == 1.0f);
}

TEST_CASE("Ranged accuracy: it starts at the most and settles at rest, faster with the feat") {
    const sim::CrosshairSizes g = sim::CrosshairSizes::from_activation(glock());
    sim::RangedAccuracy a;
    a.reset(0, 90);
    CHECK(a.value() == 99.0f);
    CHECK(a.spread() == doctest::Approx(0.285f));
    // Feat 0: shrinking at the slowest, 7 x 3 a second.
    a.update(g, 0.0f, 0.0f, false, 0, 90, 1.0f);
    CHECK(a.value() == doctest::Approx(99.0f - 21.0f));
    // Feat 10: 16 x 3 a second; never below the smallest.
    sim::RangedAccuracy b;
    b.reset(0, 90);
    b.update(g, 10.0f, 0.0f, false, 0, 90, 1.0f);
    CHECK(b.value() == doctest::Approx(99.0f - 48.0f));
    for (int i = 0; i < 10; ++i) {
        b.update(g, 10.0f, 0.0f, false, 0, 90, 1.0f);
    }
    CHECK(b.value() == doctest::Approx(12.0f));
    CHECK(b.shown() == 12);
}

TEST_CASE("Ranged accuracy: running and turning spread it, a shot blooms it") {
    const sim::CrosshairSizes g = sim::CrosshairSizes::from_activation(glock());
    sim::RangedAccuracy a;
    a.reset(0, 0);
    for (int i = 0; i < 20; ++i) {
        a.update(g, 0.0f, 0.0f, false, 0, 0, 1.0f);
    }
    REQUIRE(a.value() == doctest::Approx(12.0f));
    // Running (a key held, 110 or faster): towards the running size, 44 at
    // feat 0, growing at 50 x 3 a second.
    a.update(g, 0.0f, 200.0f, true, 0, 0, 0.1f);
    CHECK(a.value() == doctest::Approx(12.0f + 15.0f));
    a.update(g, 0.0f, 200.0f, true, 0, 0, 1.0f);
    CHECK(a.value() == doctest::Approx(44.0f));
    // Moving without a key held (sliding): at rest.
    a.update(g, 0.0f, 200.0f, false, 0, 0, 0.1f);
    CHECK(a.value() < 44.0f);
    // A shot: (44 - 12) x 0.65 more.
    sim::RangedAccuracy b;
    b.reset(0, 0);
    for (int i = 0; i < 20; ++i) {
        b.update(g, 0.0f, 0.0f, false, 0, 0, 1.0f);
    }
    b.fired(g, 0.0f);
    CHECK(b.value() == doctest::Approx(12.0f + 32.0f * 0.65f));
    // Turning fast enough asks for the walking size (12 here: the smallest),
    // with the .38's sizes something more.
    const sim::CrosshairSizes t = sim::CrosshairSizes::from_activation(
        {{"CrosshairMinSize", "17"}, {"CrosshairWalkSizeMin", "25"}, {"CrosshairWalkSizeMax", "30"}});
    sim::RangedAccuracy c;
    c.reset(0, 0);
    for (int i = 0; i < 40; ++i) {
        c.update(t, 0.0f, 0.0f, false, 0, 0, 1.0f);
    }
    REQUIRE(c.value() == doctest::Approx(17.0f));
    float yaw = 0;
    for (int i = 0; i < 120; ++i) {
        yaw += 360.0f / 60.0f; // A turn a second.
        c.update(t, 0.0f, 0.0f, false, 0, yaw, 1.0f / 60.0f);
    }
    CHECK(c.value() == doctest::Approx(30.0f));
}

TEST_CASE("Ranged accuracy: a shot's scatter stays within the spread") {
    std::mt19937 rng(7);
    float most = 0;
    for (int i = 0; i < 2000; ++i) {
        const auto d = sim::spread_direction({1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 0.2f, rng);
        CHECK(d[0] == 1.0f);
        most = std::max(most, std::hypot(d[1], d[2]));
    }
    CHECK(most <= 0.2f + 1e-5f);
    CHECK(most > 0.15f);
}

TEST_CASE("Ranged accuracy: the crosshairs the items name") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    // Holstered: the ring; the fists and melee weapons: none (commented out).
    CHECK(rules.item_defs.at("item_w_unarmed").sprite_crosshair == "hud/crosshairs/unarmed");
    CHECK(rules.item_defs.at("item_w_unarmed").sprite_crosshair_lit == "hud/crosshairs/unarmed_lit");
    CHECK(rules.item_defs.at("item_w_fists").sprite_crosshair.empty());
    CHECK_FALSE(rules.item_defs.at("item_w_fists").uses_accuracy_cursors);
    CHECK(rules.item_defs.at("item_w_baseball_bat").sprite_crosshair.empty());
    // The guns: the accuracy crosshair, with the defaults.
    const formats::ItemDef& g = rules.item_defs.at("item_w_glock_17c");
    CHECK(g.uses_accuracy_cursors);
    CHECK(g.sprite_crosshair.empty());
    CHECK(g.crosshair_interactive == "hud/Crosshairs/Crosshair_Interactive");
    CHECK(g.crosshair_x == "hud/Crosshairs/Crosshair_X");
    CHECK(g.crosshair_zero == "hud/Crosshairs/Crosshair_09");
    const sim::CrosshairSizes s = sim::CrosshairSizes::from_activation(g.activations.front());
    CHECK(s.min == 12.0f);
    CHECK(s.fire_percent == doctest::Approx(0.65f));
}
