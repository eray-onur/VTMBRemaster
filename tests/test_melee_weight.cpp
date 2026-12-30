#include "openbl/game/melee_weight.hpp"

#include "openbl/game/npc_actions.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <random>

using namespace openbl;

TEST_CASE("Melee weight: heavier blows are felt more, within bounds") {
    const float tire_iron = game::weapon_heaviness(7, 0.1f), fists = game::weapon_heaviness(8, 0.3f),
                katana = game::weapon_heaviness(12, 0.0f), hammer = game::weapon_heaviness(10, 0.9f);
    CHECK(tire_iron < fists);
    CHECK(fists < katana);
    CHECK(katana < hammer);
    const auto more = [](const game::BlowWeight& a, const game::BlowWeight& b) { return a.hold > b.hold && a.jolt > b.jolt; };
    const auto light = game::landed_weight(fists, false, false, false);
    CHECK(more(light, game::landed_weight(fists, false, false, true)));
    CHECK(more(game::landed_weight(hammer, false, false, false), light));
    CHECK(more(game::landed_weight(fists, true, false, false), light));
    CHECK(more(game::landed_weight(fists, false, true, false), light));
    CHECK(more(game::guard_weight(true), game::guard_weight(false)));
    CHECK(game::guard_weight(true).hold == game::kMostHold); // The most there is.
    const auto most = game::landed_weight(1.0f, true, true, false);
    CHECK(most.hold <= game::kMostHold);
    CHECK(most.jolt <= game::kMostJolt);
    CHECK(more(game::taken_weight(0.3f), game::taken_weight(0.02f)));
}

TEST_CASE("Melee weight: the swing stands still for the hold, whatever the frames, and the view comes back") {
    for (const float dt : {1.0f / 200.0f, 1.0f / 60.0f, 1.0f / 25.0f}) {
        CAPTURE(dt);
        game::BlowFeel feel;
        CHECK(feel.step(dt) == dt);
        feel.land({0.06f, 1.0f}, 1.0f, 0.0f);
        CHECK(feel.holding());
        CHECK(feel.yaw() == doctest::Approx(1.0f));
        CHECK(feel.pitch() == doctest::Approx(0.0f));
        float gone = 0, moved = 0;
        while (gone < 0.6f) {
            gone += dt;
            moved += feel.step(dt);
        }
        CHECK(gone - moved == doctest::Approx(0.06f).epsilon(0.01));
        CHECK_FALSE(feel.holding());
        CHECK(feel.yaw() == 0.0f);
    }
}

TEST_CASE("Melee weight: a swing through three is felt once, as its heaviest") {
    game::BlowFeel feel;
    feel.land({0.05f, 0.5f}, -1.0f, 0.0f);
    feel.land({0.08f, 1.0f}, 0.0f, 1.0f);
    feel.land({0.05f, 0.5f}, -1.0f, 0.0f);
    CHECK(feel.pitch() == doctest::Approx(-1.0f)); // Downwards.
    CHECK(feel.yaw() == doctest::Approx(0.0f));
    CHECK(feel.step(1.0f) == doctest::Approx(0.92f));
}

TEST_CASE("Melee weight integration: one struck stands still for the hold, then goes as far as ever") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    // How far Jack is carried by a small knockback, and how long it takes.
    const auto knock = [&](float hold, bool twice) {
        sim::World world(bsp);
        world.start();
        world.advance(0.1);
        const auto ids = world.find_by_name("Jack");
        REQUIRE(ids.size() == 1);
        const sim::EntityId jack = ids[0];
        world.entity(jack)->face(world, 10);
        const formats::Vec3 at = world.entity(jack)->position();
        game::NpcActions actions(fs);
        std::mt19937 rng(1);
        actions.hold(jack, 1.0f, 0.0f); // Playing nothing: nothing.
        CHECK_FALSE(actions.held(jack, 0.0f));
        REQUIRE_FALSE(actions
                          .react(world, jack, {at[0] + 50, at[1], at[2]}, sim::DefenderReaction::Hit, nullptr, {}, false,
                                 3.0f, 0.0f, rng)
                          .empty());
        actions.hold(jack, hold, 0.0f);
        if (twice) {
            actions.hold(jack, hold * 0.5f, 0.0f); // Shorter than what is left: no longer for it.
        }
        float t = 0;
        while (actions.playing(jack) && t < 5.0f) {
            t += 0.01f;
            actions.update(world, t);
            if (t < hold - 0.001f) {
                CHECK(actions.held(jack, t));
                CHECK(world.entity(jack)->position()[0] == at[0]);
            }
        }
        CHECK_FALSE(actions.held(jack, t));
        return std::array<float, 2>{at[0] - world.entity(jack)->position()[0], t};
    };
    const auto plain = knock(0.0f, false);
    const auto held = knock(0.1f, true);
    CHECK(plain[0] > 10.0f);
    CHECK(held[0] == doctest::Approx(plain[0]).epsilon(0.02));
    CHECK(held[1] == doctest::Approx(plain[1] + 0.1f).epsilon(0.03));
}
