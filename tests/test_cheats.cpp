#include "openbl/formats/bsp.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <cstdio>

using namespace openbl;
using namespace openbl::sim;

// The console's cheats on the player (docs/UI.md#cheats).

TEST_CASE("Cheats integration: god takes nothing, buddha leaves a point, kill kills through both") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);
    player.unkillable = false; // The tutorial's MakePlayerUnkillable.
    Character& c = *player.character();
    REQUIRE(hit_points(c) == 100);

    // god: nothing taken, plain or in dice.
    player.god = true;
    CHECK(player.hurt(world, 500.0f, 0) == 0);
    CHECK(player.hurt(world, DiceDamage{DamageKind::Lethal, 40, 0}) == 0);
    CHECK(hit_points(c) == 100);
    player.god = false;

    // buddha: a blow short of death goes through; one that would kill
    // leaves a point and takes nothing more.
    player.buddha = true;
    CHECK(player.hurt(world, 30.0f, 0) == 30);
    CHECK(hit_points(c) == 70);
    CHECK(player.hurt(world, 70.0f, 0) == 0);
    CHECK(hit_points(c) == 1);
    CHECK_FALSE(player.dead());
    CHECK(player.hurt(world, 5.0f, 0) == 0);
    CHECK(hit_points(c) == 1);

    // kill: dead whatever stops damage, once.
    player.god = true;
    CHECK(player.kill(world));
    CHECK(player.dead());
    CHECK_FALSE(player.kill(world));
}

TEST_CASE("Cheats integration: noclip flies through the floor, and is put back where there is room") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);
    const auto in_solid = [&] {
        const auto f = player.feet();
        return world.trace(f, f, player.mins(), player.maxs(), contents::PlayerSolid, player.id()).start_solid;
    };
    const auto start = player.feet();
    REQUIRE_FALSE(in_solid());

    REQUIRE(player.set_noclip(world, true));
    // Forward at 400 units a second: each 60th of a second it accelerates
    // up to that (by at most 15 times it a second), then the friction takes
    // a quarter of 2000 times 4 a second (33.3), so it ends each step at
    // 366.7 units a second. No gravity holds it.
    UserCommand ahead;
    ahead.forward = 1;
    for (int i = 0; i < 60; ++i) {
        player.move(world, ahead, 1.0f / 60.0f);
    }
    CHECK(std::hypot(player.velocity()[0], player.velocity()[1]) == doctest::Approx(366.67f).epsilon(0.01));
    CHECK(player.velocity()[2] == doctest::Approx(0.0f));
    CHECK(player.feet()[2] == doctest::Approx(start[2]));
    // Let go: it slows to a stop.
    for (int i = 0; i < 120; ++i) {
        player.move(world, {}, 1.0f / 60.0f);
    }
    CHECK(player.velocity()[0] == 0.0f);
    CHECK(player.velocity()[1] == 0.0f);

    // Down through the floor where it started, looking straight down.
    REQUIRE(player.teleport(world, start));
    UserCommand down;
    down.forward = 1;
    down.pitch = 89.0f;
    const float before = player.feet()[2];
    for (int i = 0; i < 4; ++i) {
        player.move(world, down, 1.0f / 60.0f);
    }
    for (int i = 0; i < 120; ++i) {
        UserCommand still;
        still.pitch = -89.0f; // Looking up, so that its forward leads out.
        player.move(world, still, 1.0f / 60.0f);
    }
    CHECK(player.feet()[2] < before - 10.0f);
    MESSAGE("dived from " << before << " to " << player.feet()[2]);
    REQUIRE(in_solid());

    // Off: moved out of the floor, along the view's forward (up) first.
    CHECK(player.set_noclip(world, false));
    CHECK_FALSE(player.noclip());
    CHECK_FALSE(in_solid());
    CHECK(player.feet()[2] <= before + 1.0f);
}

TEST_CASE("Cheats integration: notarget hides the player from an NPC facing it, and its footsteps") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);
    const auto ids = world.find_by_name("thug_outback");
    REQUIRE(ids.size() == 1);
    const EntityId thug = ids[0];
    world.fire_input(thug, "ScriptUnhide", {}, kNoEntity, kNoEntity);
    world.advance(0.1);

    // The player 150 units off with nothing between, the thug facing it.
    const formats::Vec3 at = world.entity(thug)->position();
    float toward = -1;
    for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f}) {
        const float r = yaw / 57.29578f;
        const formats::Vec3 to{at[0] + 150.0f * std::cos(r), at[1] + 150.0f * std::sin(r), at[2]};
        const Trace clear = world.trace({at[0], at[1], at[2] + 64}, {to[0], to[1], to[2] + 64}, {0, 0, 0}, {0, 0, 0},
                                        contents::Solid, thug);
        if (clear.fraction == 1.0f && player.teleport(world, to)) {
            toward = yaw;
            break;
        }
    }
    REQUIRE(toward >= 0);
    char angles[64];
    std::snprintf(angles, sizeof(angles), "0 %g 0", toward);
    world.entity(thug)->set_value("angles", angles);
    world.perception().set_player_light(1.0f);
    CHECK(world.perception().sees_player(world, thug));

    player.notarget = true;
    CHECK_FALSE(world.perception().sees_player(world, thug));

    // Walking makes no noise.
    UserCommand walk;
    walk.forward = 1;
    walk.yaw = toward + 90.0f;
    for (int i = 0; i < 30; ++i) {
        player.move(world, walk, 1.0f / 60.0f);
        world.advance(1.0 / 60.0);
    }
    CHECK(world.perception().player_noise() == 0.0f);
    player.notarget = false;
    for (int i = 0; i < 30; ++i) {
        player.move(world, walk, 1.0f / 60.0f);
        world.advance(1.0 / 60.0);
    }
    CHECK(world.perception().player_noise() > 0.0f);
}
