#include "openbl/game/melee.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>

using namespace openbl;
namespace buttons = game::buttons;

TEST_CASE("Melee integration: the fists' attacks, as the movement keys pick them, and their combos") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const game::MeleeMoves moves =
        game::MeleeMoves::load(fs, "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl", "FISTS");
    REQUIRE_FALSE(moves.empty());
    auto pick = [&](std::uint32_t held, bool air = false) {
        const game::MeleeAttack* a = moves.choose(held, air);
        return a ? a->label : std::string("none");
    };
    // No keys: the one for none; forward: W1; strafing right: the right jab;
    // back: the jump attack (its mask is the back button).
    CHECK(pick(0) == "fists_attack_JabLeft");
    CHECK(pick(buttons::Forward) == "Fists_attack_W1");
    CHECK(pick(buttons::MoveRight) == "fists_attack_JabRight");
    CHECK(pick(buttons::Back) == "fists_attack_jump");
    // Strafing left has none of its own: the one for none.
    CHECK(pick(buttons::MoveLeft) == "fists_attack_JabLeft");
    // Forward and right: forward wins over the side, and of the two forward
    // attacks the last (the original's loop keeps the last match).
    CHECK(pick(buttons::Forward | buttons::MoveRight) == "Fists_attack_W2");
    // In the air: the air attack.
    CHECK(pick(0, true) == "Fists_air");

    // The jab and its combo: a click in [0.65, 0.9] of it chains the long
    // right, which starts at 0.91.
    const game::MeleeAttack* jab = moves.find("fists_attack_JabLeft");
    REQUIRE(jab);
    CHECK(jab->next == "fists_attack_longright");
    CHECK(jab->window[0] == doctest::Approx(0.65f));
    CHECK(jab->duration == doctest::Approx(0.6f).epsilon(0.01));
    REQUIRE_FALSE(jab->hits.empty());
    CHECK(jab->hits[0].radius == 30.0f);

    const formats::Vec3 feet{0, 0, 0};
    game::MeleeFighter fighter;
    fighter.attack(moves, 0, false, 10.0f);
    REQUIRE(fighter.current() == jab);
    CHECK(fighter.count() == 1);
    // Too early for the window: ignored.
    fighter.attack(moves, 0, false, 10.0f + 0.3f * jab->duration);
    fighter.update(moves, 10.0f + 1.01f * jab->duration, feet, 0);
    CHECK(fighter.current() == nullptr);

    // Clicked in the window: the next starts at 0.91.
    fighter.attack(moves, 0, false, 11.0f);
    fighter.attack(moves, 0, false, 11.0f + 0.7f * jab->duration);
    fighter.update(moves, 11.0f + 0.8f * jab->duration, feet, 0);
    CHECK(fighter.current() == jab);
    fighter.update(moves, 11.0f + 0.92f * jab->duration, feet, 0);
    REQUIRE(fighter.current());
    CHECK(fighter.current()->label == "fists_attack_longright");
    CHECK(fighter.count() == 3);

    // The swing: in its hit window the right forearm is out in front, about
    // shoulder height (the body faces +x here).
    const game::MeleeAttack* right = fighter.current();
    const float t = fighter.started();
    const auto strikes = fighter.update(moves, t + 0.5f * right->duration, feet, 0);
    REQUIRE_FALSE(strikes.empty());
    CHECK(strikes[0].at[0] > 5.0f);
    CHECK(strikes[0].at[2] > 30.0f);
    CHECK(strikes[0].at[2] < 75.0f);
    CHECK(strikes[0].radius == 25.0f);
    // Facing +y, the same strike is out along +y.
    game::MeleeFighter turned;
    turned.attack(moves, 0, false, 0.0f);
    turned.attack(moves, 0, false, 0.7f * jab->duration);
    turned.update(moves, 0.92f * jab->duration, feet, 90);
    const auto side = turned.update(moves, turned.started() + 0.5f * right->duration, feet, 90);
    REQUIRE_FALSE(side.empty());
    CHECK(side[0].at[1] == doctest::Approx(strikes[0].at[0]).epsilon(0.01));
    CHECK(std::abs(side[0].at[0] + strikes[0].at[1]) < 0.1f);

    // The attacks' own motion carries the player: W1 lunges forward at about
    // its ground speed (172 units a second over the attack), facing +y
    // along +y; the long right steps in and back, ending where it began.
    game::MeleeFighter lunge;
    lunge.attack(moves, buttons::Forward, false, 0.0f);
    REQUIRE(lunge.current());
    REQUIRE(lunge.current()->label == "Fists_attack_W1");
    float travelled = 0;
    for (float when = 0; when < lunge.current()->duration - 1e-3f; when += 0.01f) {
        travelled += lunge.root_velocity(when, 90)[1] * 0.01f;
        CHECK(std::abs(lunge.root_velocity(when, 90)[0]) < 5.0f);
    }
    CHECK(travelled / lunge.current()->duration == doctest::Approx(171.8f).epsilon(0.05));
    CHECK(std::abs(right->duration) > 0);
    game::MeleeFighter still;
    still.attack(moves, 0, false, 0.0f);
    still.attack(moves, 0, false, 0.7f * jab->duration);
    still.update(moves, 0.92f * jab->duration, feet, 0);
    REQUIRE(still.current() == right);
    float net = 0;
    for (float when = 0; when < right->duration - 1e-3f; when += 0.005f) {
        net += still.root_velocity(still.started() + when, 0)[0] * 0.005f;
    }
    CHECK(std::abs(net) < 2.0f);

    // The attack rate: a new attack waits half a second from the last start.
    game::MeleeFighter quick;
    quick.attack(moves, buttons::Forward, false, 0.0f);
    const game::MeleeAttack* w1 = quick.current();
    REQUIRE(w1);
    quick.update(moves, w1->duration + 0.01f, feet, 0);
    REQUIRE(quick.current() == nullptr);
    quick.attack(moves, 0, false, 0.45f < w1->duration ? w1->duration + 0.02f : 0.45f);
    CHECK(quick.count() == (w1->duration + 0.02f >= 0.5f ? 2u : 1u));
}
