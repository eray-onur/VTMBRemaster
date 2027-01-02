// OpenBL's: what the player's Fortitude does beyond the original's
// (docs/scripting/disciplines.md#fortitude-beyond), and its sheen. The
// original's soak, flash and sounds are in test_damage.cpp.

#include "openbl/game/fortitude_sheen.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <random>
#include <string>

using namespace openbl;

TEST_CASE("Fortitude: a tenth a level off what nothing soaks, half at the most") {
    CHECK(sim::unsoaked_share(0) == doctest::Approx(1.0f));
    CHECK(sim::unsoaked_share(1) == doctest::Approx(0.9f));
    CHECK(sim::unsoaked_share(5) == doctest::Approx(0.5f));
    CHECK(sim::unsoaked_share(9) == doctest::Approx(0.5f)); // A mod's.
}

TEST_CASE("Fortitude's sheen goes between a tenth and three in two seconds") {
    float least = 1, most = 0;
    for (float t = 0; t < 2.0f; t += 0.01f) {
        const float a = game::fortitude_sheen_alpha(t);
        least = std::min(least, a);
        most = std::max(most, a);
        CHECK(game::fortitude_sheen_alpha(t + 2.0f) == doctest::Approx(a).epsilon(0.001));
    }
    CHECK(least == doctest::Approx(0.1f).epsilon(0.01));
    CHECK(most == doctest::Approx(0.3f).epsilon(0.01));
}

TEST_CASE("Fortitude integration: less of fires and bites, never of what is meant to kill") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    sim::Character& me = *player.character();
    player.unkillable = false;
    const auto taken = [&](float points) {
        me.set("Health", 0);
        return player.hurt_unsoaked(w, points, sim::damage_bits::Burn);
    };
    const auto fortitude = [&](int level) {
        sim::end_all_disciplines(me);
        me.set("Fortitude", level);
        me.set("BloodPool", 10);
        REQUIRE(sim::activate_discipline(me, "Fortitude") == sim::Activation::Activated);
        REQUIRE(player.braced(w) == level);
    };
    CHECK(player.braced(w) == 0);
    CHECK(taken(15.0f) == 15);

    fortitude(1);
    CHECK(taken(10.0f) == 9);
    fortitude(5);
    CHECK(taken(10.0f) == 5);
    // Half a point over is not lost: two fifteens come to fifteen.
    const int first = taken(15.0f), second = taken(15.0f);
    CHECK(first + second == 15);
    // Nor is a bite of one point, one after another, nothing at all; and one
    // that takes nothing shows all the same.
    int bites = 0;
    for (int i = 0; i < 20; ++i) {
        w.advance(0.25);
        const int one = taken(1.0f);
        bites += one;
        CHECK(w.struck_flash(player.id()) == sim::World::StruckFlash::Fortitude);
    }
    CHECK(bites == 10);
    // What is already soaked (a blow, a shot) is not lessened again.
    me.set("Health", 0);
    CHECK(player.hurt(w, 10.0f, 0) == 10);
    // (A map's fire goes the same way: test_damage.cpp's HurtNow case.)

    // Meant to kill: the whole of the health at once. (The tutorial's script
    // has made the player unkillable again meanwhile.)
    player.unkillable = false;
    me.set("Health", 0);
    CHECK(player.hurt_unsoaked(w, static_cast<float>(me.current("Max_Health")), sim::damage_bits::Crush) ==
          me.current("Max_Health"));
    CHECK(player.dead());
    me.set("Health", 0);

    // Off: the original's.
    w.discipline_hits().fortitude_beyond = false;
    CHECK(player.braced(w) == 0);
    CHECK(taken(15.0f) == 15);
}

TEST_CASE("Fortitude integration: harder to throw, and a feed a soaked blow does not end") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    sim::Character& me = *player.character();

    sim::Character strong = me;
    strong.set("Strength", 5);
    me.set("Stamina", 2);
    CHECK(sim::throw_chance(0.3f, strong, me) == doctest::Approx(0.6f));
    CHECK(sim::throw_chance(0.3f, strong, me, 2) == doctest::Approx(0.4f));
    CHECK(sim::throw_chance(0.3f, strong, me, 5) == doctest::Approx(0.1f));

    std::mt19937 rng(5);
    player.teleport(w, {-953.0f, -2267.35f, -106.0f});
    const sim::EntityId victim = w.find("pedestrian_male").front();
    me.set("Fortitude", 5);
    me.set("BloodPool", 5);
    REQUIRE(sim::activate_discipline(me, "Fortitude") == sim::Activation::Activated);
    const auto feed = [&] {
        me.set("Health", 0);
        me.set("BloodPool", 1);
        REQUIRE(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::Fed);
    };
    // One die, five off it: nothing comes through.
    const sim::DiceDamage light{sim::DamageKind::Bashing, 1, 0};
    feed();
    CHECK(player.hurt(w, light) == 0);
    CHECK(player.feeding() == victim);
    // What comes through ends it as ever.
    player.hurt(w, sim::DiceDamage{sim::DamageKind::Bashing, 100, 0});
    CHECK(player.feeding() == sim::kNoEntity);
    // So does a blast, soaked or not, and any blow with the rule off.
    feed();
    player.hurt(w, sim::DiceDamage{sim::DamageKind::Bashing, 1, sim::damage_bits::Blast});
    CHECK(player.feeding() == sim::kNoEntity);
    w.discipline_hits().fortitude_beyond = false;
    feed();
    player.hurt(w, light);
    CHECK(player.feeding() == sim::kNoEntity);
}

TEST_CASE("Fortitude's sheen: a vampire's with it at work, no hunter's, no corpse's") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    const sim::Rules rules = sim::Rules::load(gfs);
    sim::Character c = sim::Character::from_template(rules, "Player_Ventrue", 1);
    REQUIRE(c.kindred);
    CHECK_FALSE(sim::fortitude_sheen(c));
    c.set("Fortitude", 1);
    c.set("BloodPool", 5);
    REQUIRE(sim::activate_discipline(c, "Fortitude") == sim::Activation::Activated);
    CHECK(sim::fortitude_sheen(c));
    c.kindred = false;
    CHECK_FALSE(sim::fortitude_sheen(c));
    c.kindred = true;
    c.set("Health", c.current("Max_Health"));
    CHECK_FALSE(sim::fortitude_sheen(c));
}
