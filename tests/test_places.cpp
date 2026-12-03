#include "openbl/formats/bsp.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_places.hpp"
#include "openbl/sim/interesting_place.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <map>
#include <random>

using namespace openbl;

TEST_CASE("Interesting places: groups, types and the pick by frequency") {
    CHECK(sim::place_groups("1") == 1u);
    CHECK(sim::place_groups("19") == (1u << 18));
    CHECK(sim::place_groups("1 10 32") == (1u | (1u << 9) | (1u << 31)));
    CHECK(sim::place_groups("0") == 0u);
    CHECK(sim::place_groups("  3  33 x") == (1u << 2));

    const game::PlaceTypes types = game::PlaceTypes::parse(R"(InterestingPlaceTypeList {
        InterestingPlaceType {
            Identifiers { "Name" "wall_lean" }
            Into_Activities { "ACT_WALL_LEAN_INTO" "100.0" }
            Activities { "ACT_WALL_LEAN_IDLE" "100.0" }
            Outof_Activities { "ACT_WALL_LEAN_OUTOF" "100.0" }
        }
        InterestingPlaceType {
            Identifiers { "Name" "Doorknock" }
            Activities { "ACT_IDLE" "5.0" "ACT_DOORKNOCK" "1.0" }
        }
    })");
    REQUIRE(types.size() == 2);
    const game::PlaceType* lean = types.find("WALL_LEAN");
    REQUIRE(lean);
    CHECK(lean->into.size() == 1);
    CHECK(lean->outof.front().first == "ACT_WALL_LEAN_OUTOF");
    // The frequencies are out of a hundred: what they leave over is ACT_IDLE.
    const game::PlaceType* knock = types.find("Doorknock");
    REQUIRE(knock);
    std::mt19937 rng(1);
    int knocks = 0;
    for (int i = 0; i < 10000; ++i) {
        knocks += game::PlaceType::pick(knock->activities, rng) == "ACT_DOORKNOCK";
    }
    CHECK(knocks > 50);
    CHECK(knocks < 160); // One in a hundred.
    CHECK(game::PlaceType::pick(lean->activities, rng) == "ACT_WALL_LEAN_IDLE");
}

TEST_CASE("Interesting places integration: the types of the game, and Doris at her register") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    game::NpcPlaces places(fs);
    CHECK(places.types().size() == 47);
    REQUIRE(places.types().find("operate_panel"));
    REQUIRE(places.types().find("conversation_normal"));
    CHECK_FALSE(places.types().find("conversation_normal")->talker.empty());

    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_diner_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    world.spawn_player();
    world.advance(0.1);
    const auto doris = world.find_by_name("Doris");
    REQUIRE(doris.size() == 1);
    const auto spots = world.find_by_name("register_spot");
    REQUIRE(spots.size() == 1);
    const auto* spot = dynamic_cast<const sim::InterestingPlace*>(world.entity(spots[0]));
    REQUIRE(spot);
    CHECK(spot->enabled());
    CHECK(spot->group() == (1u << 12)); // group_id 13: hers.
    CHECK(spot->rating() == 5);
    // Her other places are switched off until scripts turn them on.
    const auto coffee = world.find_by_name("coffee_spot");
    REQUIRE(coffee.size() == 1);
    CHECK_FALSE(dynamic_cast<const sim::InterestingPlace*>(world.entity(coffee[0]))->enabled());

    const auto graph = game::NavGraph::load(fs, "sm_diner_1");
    places.reset(graph ? &*graph : nullptr);
    game::NpcActions actions(fs);
    std::mt19937 rng(7);
    float t = 0;
    const auto run = [&](float seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            t += 1.0f / 60.0f;
            world.advance(1.0 / 60.0);
            places.update(world, actions, t, 1.0f / 60.0f, rng, {});
            actions.update(world, t);
        }
    };
    run(20.0f);
    for (const std::string& line : places.take_log()) {
        MESSAGE(line);
    }
    // She walks to the register, turns as it faces and works it.
    CHECK(places.place(doris[0]) == spots[0]);
    CHECK(places.stage(doris[0]) == game::NpcPlaces::Stage::Stay);
    const formats::Vec3 at = world.entity(doris[0])->position();
    const formats::Vec3 to = spot->position();
    CHECK(std::hypot(at[0] - to[0], at[1] - to[1]) < 8.0f);
    CHECK(std::abs(std::remainder(world.entity(doris[0])->yaw() - 270.0f, 360.0f)) < 2.0f);
    CHECK(spot->visitors().size() == 1);
    CHECK(spot->arrived(doris[0]));
    if (const auto* playing = actions.playing(doris[0])) {
        MESSAGE("Doris plays " << playing->activity << " / " << playing->sequence);
    }

    // The coffee spot switched on, and she told to stop: she gives the
    // register up; told to go on, she picks the coffee spot (the place she
    // was last at is left out).
    world.fire_input(doris[0], "UseInteresting", "0", sim::kNoEntity, sim::kNoEntity);
    run(0.5f);
    CHECK(places.place(doris[0]) == sim::kNoEntity);
    CHECK(spot->visitors().empty());
    world.fire_input(coffee[0], "Enable", {}, sim::kNoEntity, sim::kNoEntity);
    CHECK(world.entity(coffee[0])->hidden()); // It starts hidden, which does not keep her from it.
    world.fire_input(doris[0], "UseInteresting", "1", sim::kNoEntity, sim::kNoEntity);
    run(1.0f);
    for (const std::string& line : places.take_log()) {
        MESSAGE(line);
    }
    CHECK(places.place(doris[0]) == coffee[0]);
}

TEST_CASE("Interesting places integration: Jack leans on a wall, and leaves it for a fight") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    world.spawn_player();
    world.advance(0.1);
    const auto jack = world.find_by_name("Jack");
    REQUIRE(jack.size() == 1);
    game::NpcPlaces places(fs);
    const auto graph = game::NavGraph::load(fs, "sp_tutorial_1");
    places.reset(graph ? &*graph : nullptr);
    game::NpcActions actions(fs);
    std::mt19937 rng(2);
    game::NpcOwner owned = game::NpcOwner::Idle;
    float t = 0;
    std::map<game::NpcPlaces::Stage, int> seen;
    const auto run = [&](float seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            t += 1.0f / 60.0f;
            world.advance(1.0 / 60.0);
            places.update(world, actions, t, 1.0f / 60.0f, rng, [&](sim::EntityId id) {
                return id == jack[0] && owned != game::NpcOwner::Idle ? owned
                       : places.driving(id)                           ? game::NpcOwner::Visiting
                                                                      : game::NpcOwner::Idle;
            });
            actions.update(world, t);
            ++seen[places.stage(jack[0])];
        }
    };
    run(40.0f);
    for (const std::string& line : places.take_log()) {
        MESSAGE(line);
    }
    // One of the two wall leans of his group (32), the way into it played first.
    const auto* place = dynamic_cast<const sim::InterestingPlace*>(world.entity(places.place(jack[0])));
    REQUIRE(place);
    CHECK(place->type() == "wall_lean");
    CHECK(place->group() == (1u << 31));
    CHECK(seen[game::NpcPlaces::Stage::Into] > 10);
    CHECK(places.stage(jack[0]) == game::NpcPlaces::Stage::Stay);
    REQUIRE(actions.playing(jack[0]));
    CHECK(actions.playing(jack[0])->activity == "ACT_WALL_LEAN_IDLE");
    CHECK(place->arrived(jack[0]));
    // Something else takes him: the place is free again.
    owned = game::NpcOwner::Fighting;
    run(0.2f);
    CHECK(places.place(jack[0]) == sim::kNoEntity);
    CHECK(place->visitors().empty());
    CHECK_FALSE(places.driving(jack[0]));
}
