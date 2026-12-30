#include "openbl/game/melee_aim.hpp"

#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <vector>

using namespace openbl;
namespace buttons = game::buttons;

namespace {

// One `away` units off at `degrees` from +x.
game::MeleeTarget at(std::uint32_t id, float degrees, float away, float up = 0.0f) {
    const float a = degrees / 57.29578f;
    return {id, {std::cos(a) * away, std::sin(a) * away, up}};
}

} // namespace

TEST_CASE("Melee aim: which way the strafe keys point") {
    CHECK_FALSE(game::steer_of(0));
    CHECK_FALSE(game::steer_of(buttons::Forward));
    CHECK(game::steer_of(buttons::MoveLeft) == 90.0f);
    CHECK(game::steer_of(buttons::MoveRight) == -90.0f);
    CHECK(game::steer_of(buttons::MoveLeft | buttons::Forward) == 45.0f);
    CHECK_FALSE(game::steer_of(buttons::MoveLeft | buttons::MoveRight));
    // Backing off is a leap ahead: it does not turn to the side.
    CHECK_FALSE(game::steer_of(buttons::MoveLeft | buttons::Back));
}

TEST_CASE("Melee aim: an attack goes for who is about where the view looks, or a strafe key points") {
    const formats::Vec3 feet{};
    SUBCASE("nobody in line, or too far, or on another floor: nobody") {
        CHECK_FALSE(game::melee_aim({}, feet, 0, {}, 100));
        CHECK_FALSE(game::melee_aim({at(1, 60, 50)}, feet, 0, {}, 100));
        CHECK_FALSE(game::melee_aim({at(1, 0, 120)}, feet, 0, {}, 100));
        CHECK_FALSE(game::melee_aim({at(1, 0, 50, 90)}, feet, 0, {}, 100));
    }
    SUBCASE("ahead, whoever is most in line") {
        const auto aim = game::melee_aim({at(1, 35, 50), at(2, -10, 60)}, feet, 0, {}, 100);
        REQUIRE(aim);
        CHECK(aim->id == 2);
        CHECK(aim->yaw == doctest::Approx(-10));
        CHECK(aim->distance == doctest::Approx(60));
        CHECK_FALSE(aim->steered);
    }
    SUBCASE("the nearer of two in line; one lying down last") {
        CHECK(game::melee_aim({at(1, 5, 90), at(2, -5, 40)}, feet, 0, {}, 100)->id == 2);
        auto down = at(2, -5, 40);
        down.down = true;
        CHECK(game::melee_aim({at(1, 5, 90), down}, feet, 0, {}, 100)->id == 1);
        CHECK(game::melee_aim({down}, feet, 0, {}, 100)->id == 2);
    }
    SUBCASE("a strafe key: the one to that side, though one stands ahead") {
        const std::vector<game::MeleeTarget> two{at(1, 0, 50), at(2, 100, 60)};
        const auto left = game::melee_aim(two, feet, 0, 90.0f, 100);
        REQUIRE(left);
        CHECK(left->id == 2);
        CHECK(left->steered);
        // Nobody on that side: the one ahead, as with no key.
        const auto right = game::melee_aim(two, feet, 0, -90.0f, 100);
        REQUIRE(right);
        CHECK(right->id == 1);
        CHECK_FALSE(right->steered);
    }
    SUBCASE("left and forward finds one nearly ahead without calling it steered") {
        const auto aim = game::melee_aim({at(1, 20, 50)}, feet, 0, 45.0f, 100);
        REQUIRE(aim);
        CHECK_FALSE(aim->steered);
    }
    SUBCASE("across the turn from 180 to -180") {
        const auto aim = game::melee_aim({at(1, -170, 50)}, feet, 175, {}, 100);
        REQUIRE(aim);
        CHECK(std::remainder(aim->yaw + 170.0f, 360.0f) == doctest::Approx(0).epsilon(0.01));
    }
}

TEST_CASE("Melee aim: a step is lengthened only to one just out of reach") {
    CHECK(game::melee_step(80, 40) == 0.0f);
    CHECK(game::melee_step(80, 85) == 0.0f);
    CHECK(game::melee_step(80, 100) == doctest::Approx(15));
    CHECK(game::melee_step(80, game::melee_aim_reach(80)) == doctest::Approx(game::kAimStep));
    CHECK(game::melee_step(80, game::melee_aim_reach(80) + 1) == 0.0f); // Still missed.
    CHECK(game::melee_step(0, 5) == 0.0f);
}

TEST_CASE("Melee aim integration: how far the player's attacks reach, held to their pace") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto moves =
        game::MeleeMoves::load(fs, "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl", "FISTS");
    const auto jab = game::melee_reach(*moves.choose(0, false), 208.0f);
    CHECK(jab.ahead == doctest::Approx(88).epsilon(0.05));
    CHECK(jab.when > 0.14f);
    CHECK(jab.when < 0.4f);
    // The lunge's animation goes 94 units; the player 48 of them.
    const game::MeleeAttack& lunge = *moves.choose(buttons::Forward, false);
    CHECK(game::melee_reach(lunge, 208.0f).ahead == doctest::Approx(86).epsilon(0.05));
    CHECK(game::melee_reach(lunge, 0.0f).ahead > 110.0f);
    // A reaction strikes nothing.
    const game::MeleeAttack* back = moves.reaction("ACT_BLOCK");
    REQUIRE(back);
    CHECK(game::melee_reach(*back, 208.0f).ahead == 0.0f);
}
