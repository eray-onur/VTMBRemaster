#include "openbl/game/melee_weight.hpp"
#include "openbl/game/potence_feel.hpp"

#include <doctest/doctest.h>

#include <array>
#include <optional>

using namespace openbl;

TEST_CASE("Potence felt: a killing blow throws farther with each level, and as before without it") {
    CHECK(game::killing_launch(7.0f, false, 0).out == doctest::Approx(120.0f));
    CHECK(game::killing_launch(7.0f, false, 0).up == doctest::Approx(40.0f));
    CHECK(game::killing_launch(7.0f, true, 0).out == doctest::Approx(220.0f + 180.0f * 0.7f));
    CHECK(game::killing_launch(7.0f, true, 0).up == doctest::Approx(200.0f + 110.0f * 0.7f));
    for (int level = 1; level <= 5; ++level) {
        CAPTURE(level);
        for (const bool flying : {false, true}) {
            const auto less = game::killing_launch(7.0f, flying, level - 1), more = game::killing_launch(7.0f, flying, level);
            CHECK(more.out > less.out);
            CHECK(more.up > less.up);
        }
        // One made to throw never throws less than one that is not.
        CHECK(game::killing_launch(0.0f, true, level).out >= game::killing_launch(0.0f, false, level).out);
    }
    CHECK(game::killing_launch(7.0f, false, 9).out == game::killing_launch(7.0f, false, 5).out);
}

TEST_CASE("Potence felt: fists at level 5 land like a sledgehammer, within the bounds") {
    const float fists = game::weapon_heaviness(8, 0.3f), hammer = game::weapon_heaviness(10, 0.9f);
    const auto blow = [](float heavy, int level) {
        return game::landed_weight(game::potence_heaviness(heavy, level), false, false, false);
    };
    CHECK(blow(fists, 0).hold == game::landed_weight(fists, false, false, false).hold);
    CHECK(blow(fists, 5).hold >= blow(hammer, 0).hold);
    CHECK(blow(fists, 5).jolt >= blow(hammer, 0).jolt);
    CHECK(blow(hammer, 5).jolt > blow(hammer, 0).jolt);
    const auto most = game::landed_weight(game::potence_heaviness(1.0f, 5), true, true, false);
    CHECK(most.hold <= game::kMostHold);
    CHECK(most.jolt <= game::kMostJolt);
    CHECK(game::potence_pitch(0) == 1.0f);
    CHECK(game::potence_pitch(5) < game::potence_pitch(1));
}

TEST_CASE("Potence felt: what is hard is marked, and larger with each level") {
    CHECK(game::wall_mark('C', "brick") == game::WallMark::Stone);
    CHECK(game::wall_mark('T', "tile") == game::WallMark::Stone);
    CHECK(game::wall_mark('W', "wood") == game::WallMark::Wood);
    CHECK(game::wall_mark('M', "metalpanel") == game::WallMark::Metal);
    CHECK(game::wall_mark('C', "Carpet") == game::WallMark::None);
    CHECK(game::wall_mark_decal(game::WallMark::Stone, 1) == "decals/hits/concrete/impact1");
    CHECK(game::wall_mark_decal(game::WallMark::Wood, 9) == "decals/hits/wood/shot5");
    CHECK(game::wall_mark_decal(game::WallMark::None, 1).empty());
    for (const char soft : {'Y', 'F', 'D', 'S', 'G', 'X'}) {
        CHECK(game::wall_mark(soft, "") == game::WallMark::None);
    }
    CHECK(game::wall_mark_size(0, false) == 0.0f);
    CHECK(game::wall_dust(0) == 0);
    for (int level = 1; level <= 5; ++level) {
        CHECK(game::wall_mark_size(level, false) > game::wall_mark_size(level - 1, false));
        CHECK(game::wall_mark_size(level, true) < game::wall_mark_size(level, false));
        CHECK(game::wall_dust(level) >= game::wall_dust(level - 1));
    }
}

TEST_CASE("Potence felt: a bare hand's mark is where the drawn hand comes to the wall") {
    // A wall at x 100, facing the striker, who stands at x 80; the swing's own hit is far to the side.
    const formats::Vec3 hit{100, 42, 50}, normal{-1, 0, 0};
    for (const float dt : {1.0f / 200.0f, 1.0f / 30.0f}) {
        CAPTURE(dt);
        game::HandMark mark;
        CHECK_FALSE(mark.update(dt, {}).has_value());
        mark.start(hit, normal);
        std::optional<formats::Vec3> at;
        for (float t = 0; t < 0.3f && !at; t += dt) {
            const std::array<formats::Vec3, 2> hands{{{82, 8, 48}, {84.0f + 70.0f * t, -6, 55}}};
            at = mark.update(dt, hands);
        }
        REQUIRE(at.has_value());
        CHECK((*at)[0] == doctest::Approx(100.0f));
        CHECK((*at)[1] == doctest::Approx(-6.0f));
        CHECK((*at)[2] == doctest::Approx(55.0f));
        CHECK_FALSE(mark.waiting());
    }
    // Hands that never come near leave none.
    game::HandMark mark;
    mark.start(hit, normal);
    const std::array<formats::Vec3, 1> far{{{82, 0, 50}}};
    for (int i = 0; i < 60; ++i) {
        CHECK_FALSE(mark.update(0.01f, far).has_value());
    }
    CHECK_FALSE(mark.waiting());
}

TEST_CASE("Potence felt: blows at one spot do not pile their marks up") {
    game::WallMarks marks;
    CHECK(marks.add({0, 0, 50}, 20.0f));
    CHECK_FALSE(marks.add({2, 0, 50}, 20.0f));
    CHECK(marks.add({2, 0, 50}, 40.0f)); // A larger one shows over it.
    CHECK(marks.add({60, 0, 50}, 20.0f));
    marks.clear();
    CHECK(marks.add({2, 0, 50}, 20.0f));
}
