#include "openbl/formats/bsp.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_patrols.hpp"
#include "openbl/game/npc_places.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/cover_hint.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/interesting_place.hpp"
#include "openbl/sim/npc.hpp"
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
    // Hidden (StartHidden), it takes no input but ScriptUnhide, as every
    // entity (CBaseEntity::AcceptInput): Enable alone does nothing.
    auto* coffee_place = dynamic_cast<const sim::InterestingPlace*>(world.entity(coffee[0]));
    world.fire_input(coffee[0], "Enable", {}, sim::kNoEntity, sim::kNoEntity);
    CHECK_FALSE(coffee_place->enabled());
    world.fire_input(coffee[0], "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    world.fire_input(coffee[0], "Enable", {}, sim::kNoEntity, sim::kNoEntity);
    CHECK(coffee_place->enabled());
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

namespace {

// A map run with its NPCs going about their places.
struct PlacesRun {
    PlacesRun(const vfs::GameFileSystem& fs, const sim::Rules& rules, const char* map)
        : bsp(formats::parse_bsp(*fs.read(std::string("maps/") + map + ".bsp"))), world(bsp), places(fs),
          actions(fs), graph(game::NavGraph::load(fs, map)) {
        world.set_files(&fs);
        world.set_rules(&rules);
        world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        world.spawn_player();
        world.advance(0.1);
        places.reset(graph ? &*graph : nullptr);
    }
    void run(float seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            t += 1.0f / 60.0f;
            world.advance(1.0 / 60.0);
            places.update(world, actions, t, 1.0f / 60.0f, rng, {});
            actions.update(world, t);
        }
        for (const std::string& line : places.take_log()) {
            MESSAGE(line);
        }
    }
    const sim::PlaceConversation* conversation(const char* name) {
        for (const sim::EntityId id : world.find_by_name(name)) {
            if (const auto* c = dynamic_cast<const sim::PlaceConversation*>(world.entity(id))) {
                return c;
            }
        }
        return nullptr;
    }

    formats::BspFile bsp;
    sim::World world;
    game::NpcPlaces places;
    game::NpcActions actions;
    std::optional<game::NavGraph> graph;
    std::mt19937 rng{5};
    float t = 0;
};

} // namespace

TEST_CASE("Interesting places integration: a fight cuts the way into a place short") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    PlacesRun run(fs, rules, "sp_tutorial_1");
    const sim::EntityId jack = run.world.find_by_name("Jack").at(0);
    for (int i = 0; i < 40 && run.places.stage(jack) != game::NpcPlaces::Stage::Into; ++i) {
        run.run(1.0f / 4.0f);
    }
    REQUIRE(run.places.stage(jack) == game::NpcPlaces::Stage::Into);
    REQUIRE(run.actions.reacting(jack));
    // Held at its end, it would keep him from the fight for good.
    run.places.update(run.world, run.actions, run.t, 1.0f / 60.0f, run.rng,
                      [](sim::EntityId) { return game::NpcOwner::Fighting; });
    CHECK_FALSE(run.actions.reacting(jack));
    CHECK(run.places.place(jack) == sim::kNoEntity);
}

TEST_CASE("Interesting places integration: the parking garage's gang members talk, and are overheard") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    PlacesRun m(fs, rules, "la_parkinggarage_1");
    const sim::PlaceConversation* talk = m.conversation("conversation_1");
    REQUIRE(talk);
    CHECK(talk->enabled());
    CHECK_FALSE(talk->talking());
    m.run(12.0f);
    // Its two places each hold a gang member: the conversation runs, one
    // the talker and one the listener.
    REQUIRE(talk->places().size() == 2);
    CHECK(talk->talking());
    const sim::EntityId talker = talk->talker(m.world);
    REQUIRE(talker != sim::kNoEntity);
    sim::EntityId listener = sim::kNoEntity;
    int talkers = 0, listeners = 0;
    for (const sim::EntityId p : talk->places()) {
        const auto* place = dynamic_cast<const sim::InterestingPlace*>(m.world.entity(p));
        REQUIRE(place);
        CHECK(place->conversation() == talk->id());
        REQUIRE(place->arrivals().size() == 1);
        talkers += place->talk_mode() == sim::TalkMode::Talker;
        listeners += place->talk_mode() == sim::TalkMode::Listener;
        if (place->arrivals().front() != talker) {
            listener = place->arrivals().front();
        }
    }
    CHECK(talkers == 1);
    CHECK(listeners == 1);
    REQUIRE(listener != sim::kNoEntity);
    CHECK(m.places.listening_to(m.world, listener) == talker);
    CHECK(m.places.listening_to(m.world, talker) == sim::kNoEntity);
    // Each plays its part, and the listener has turned to the talker.
    REQUIRE(m.actions.playing(talker));
    CHECK(m.actions.playing(talker)->activity == "ACT_CONVERSE_NORMAL_TALK");
    REQUIRE(m.actions.playing(listener));
    CHECK(m.actions.playing(listener)->activity == "ACT_CONVERSE_NORMAL_LISTEN");
    const formats::Vec3 a = m.world.entity(listener)->position(), b = m.world.entity(talker)->position();
    const float to_talker = std::atan2(b[1] - a[1], b[0] - a[0]) * 57.29578f;
    CHECK(std::abs(std::remainder(m.world.entity(listener)->yaw() - to_talker, 360.0f)) < 5.0f);
    // No loop here, and nothing plays until the player crosses the trigger.
    CHECK(talk->sound() == 0);

    // The part changes hands within its 5 to 10 s.
    float waited = 0;
    for (; waited < 11.0f && talk->talker(m.world) == talker; waited += 0.25f) {
        m.run(0.25f);
    }
    CHECK(talk->talker(m.world) == listener);
    CHECK(waited < 10.5f);
    REQUIRE(m.actions.playing(talker));
    CHECK(m.actions.playing(talker)->activity == "ACT_CONVERSE_NORMAL_LISTEN");
    REQUIRE(m.actions.playing(listener));
    CHECK(m.actions.playing(listener)->activity == "ACT_CONVERSE_NORMAL_TALK");

    // The trigger's PlayOneOffSound: the lines the player overhears, from
    // the conversation, and at their end its places are switched off (the
    // map's OnOneOffSoundComplete): the two leave and it is over.
    m.world.fire_input(talk->id(), "PlayOneOffSound", {}, sim::kNoEntity, sim::kNoEntity);
    m.run(0.5f);
    REQUIRE(talk->sound() != 0);
    CHECK(talk->playing_once());
    const sim::Sound& heard = m.world.sounds().at(talk->sound());
    CHECK(heard.path == "Character/CONVERSATIONS/Parking Garage/Elevator1.wav");
    CHECK(heard.source == talk->id());
    CHECK(heard.soundlevel == sim::soundlevel_for_radius(2500.0f));
    const auto file = m.world.sound_file(heard.path);
    REQUIRE(file);
    MESSAGE("Elevator1.wav: " << file->seconds << " s");
    CHECK(file->seconds > 5.0f);
    m.run(file->seconds + 1.0f);
    CHECK_FALSE(talk->talking());
    CHECK(talk->sound() == 0);
    for (const sim::EntityId p : talk->places()) {
        const auto* place = dynamic_cast<const sim::InterestingPlace*>(m.world.entity(p));
        CHECK_FALSE(place->enabled());
        CHECK(place->arrivals().empty());
        CHECK(place->talk_mode() == sim::TalkMode::None);
    }
    CHECK(m.places.place(talker) == sim::kNoEntity);
}

TEST_CASE("Interesting places integration: the warehouse's thugs stop talking as the player comes close") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    PlacesRun m(fs, rules, "sm_warehouse_1");
    const sim::PlaceConversation* talk = m.conversation("intp_conversation_1");
    REQUIRE(talk);
    m.run(15.0f);
    REQUIRE(talk->talking());
    // Its murmur loops from the conversation, heard 1,500 units away.
    REQUIRE(talk->sound() != 0);
    CHECK(m.world.sounds().at(talk->sound()).path == "Environmental/People/Conversation1.wav");
    CHECK(m.world.sounds().at(talk->sound()).loop);
    CHECK_FALSE(talk->playing_once());
    const sim::EntityId thug = talk->talker(m.world);
    REQUIRE(thug != sim::kNoEntity);

    // The player within player_dist (176): over, its places off, the thugs
    // done there.
    const formats::Vec3 at = talk->position();
    REQUIRE(m.world.player());
    m.world.player()->teleport(m.world, {at[0] + 100.0f, at[1], at[2] - 38.0f});
    m.run(1.0f);
    CHECK_FALSE(talk->talking());
    CHECK(talk->places_off());
    CHECK(talk->sound() == 0);
    CHECK(m.places.place(thug) == sim::kNoEntity);
    for (const sim::EntityId p : talk->places()) {
        CHECK_FALSE(dynamic_cast<const sim::InterestingPlace*>(m.world.entity(p))->enabled());
    }
    // Still within 176 + 120: off.
    m.world.player()->teleport(m.world, {at[0] + 250.0f, at[1], at[2] - 38.0f});
    m.run(1.0f);
    CHECK(talk->places_off());
    // Away: the places are back, the thugs return to them and talk again.
    m.world.player()->teleport(m.world, {at[0] + 600.0f, at[1], at[2] - 38.0f});
    m.run(1.0f);
    CHECK_FALSE(talk->places_off());
    m.run(25.0f);
    CHECK(talk->talking());
}

TEST_CASE("Interesting places integration: a pedestrian walking into a pole does not climb it") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    PlacesRun m(fs, rules, "hw_hub_1");
    m.world.load_prop_collision(fs); // The street light is a static prop.
    sim::Entity* walker = nullptr;
    for (const sim::EntityId id : m.world.find_by_name("male_citizen")) {
        walker = m.world.entity(id);
        break;
    }
    REQUIRE(walker);
    // Where a thug on his way to a place went up a street light, a step
    // with each move (seen in the program): blocked, the step up got a hair
    // further against its tapering side and stood him on it.
    walker->place(m.world, {-2034.7f, -2115.2f, -112.0f}, 210.0f);
    for (int i = 0; i < 120; ++i) {
        game::npc_step(m.world, *walker, -0.87f * 1.25f, -0.49f * 1.25f);
    }
    CHECK(walker->position()[2] < -112.0f + 18.0f);
}

TEST_CASE("Interesting places integration: a patrol stops at its points' places, as the points face") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    PlacesRun m(fs, rules, "sp_tutorial_1");
    game::NpcPatrols patrols;
    patrols.reset(m.graph ? &*m.graph : nullptr);
    patrols.set_places(&m.places);
    // The tutorial's points A2 and A3 name the places pt2 and pt3 (Idle,
    // 3 to 6 s; pt2 does not match orientations, pt3 does; both disabled,
    // which a stop pays no heed), each with ip_percent 100. No map patrol
    // walks them (Chinatown's guards walk points of the same names), so Jack
    // is set down beside A2 and told to.
    const auto jack = m.world.find_by_name("Jack");
    REQUIRE(jack.size() == 1);
    auto* npc = dynamic_cast<sim::Npc*>(m.world.entity(jack[0]));
    REQUIRE(npc);
    npc->place(m.world, {-531.0f, 150.0f, -40.0f}, 0.0f);
    npc->input(m.world, "SetupPatrolType", "9999 0 FOLLOW_PATROL_PATH_WALK", sim::kNoEntity, sim::kNoEntity);
    npc->input(m.world, "FollowPatrolPath", "A2 A3", sim::kNoEntity, sim::kNoEntity);
    REQUIRE(npc->patrol());
    const sim::EntityId pt2 = m.world.find_by_name("pt2").at(0), pt3 = m.world.find_by_name("pt3").at(0);
    const auto owner = [&](sim::EntityId id) {
        return patrols.driving(id) ? game::NpcOwner::Patrolling
               : m.places.driving(id) ? game::NpcOwner::Visiting
                                      : game::NpcOwner::Idle;
    };
    std::map<sim::EntityId, float> stopped; // Place -> seconds stopped there.
    float yaw_at_pt3 = 1000;
    for (int i = 0; i < 60 * 60 && stopped[pt3] < 2.0f; ++i) {
        m.t += 1.0f / 60.0f;
        m.world.advance(1.0 / 60.0);
        patrols.update(m.world, m.actions, m.t, 1.0f / 60.0f, owner);
        m.places.update(m.world, m.actions, m.t, 1.0f / 60.0f, m.rng, owner);
        m.actions.update(m.world, m.t);
        if (m.places.stopping(jack[0])) {
            stopped[m.places.place(jack[0])] += 1.0f / 60.0f;
            if (m.places.place(jack[0]) == pt3 && m.places.stage(jack[0]) == game::NpcPlaces::Stage::Stay) {
                yaw_at_pt3 = npc->yaw();
            }
            // It takes no slot there.
            CHECK(dynamic_cast<const sim::InterestingPlace*>(m.world.entity(m.places.place(jack[0])))->visitors().empty());
            CHECK(owner(jack[0]) == game::NpcOwner::Patrolling);
        }
    }
    for (const std::string& line : patrols.take_log()) {
        MESSAGE(line);
    }
    for (const std::string& line : m.places.take_log()) {
        MESSAGE(line);
    }
    // At pt2 the place's 3 to 6 s, then on to A3 and a stop at pt3, turned
    // as A3 faces (90).
    CHECK(stopped[pt2] >= 3.0f);
    CHECK(stopped[pt2] <= 6.5f);
    CHECK(stopped[pt3] >= 2.0f);
    CHECK(std::fabs(std::remainder(yaw_at_pt3 - 90.0f, 360.0f)) < 2.0f);
}

TEST_CASE("Interesting places integration: a card player puts its weapon away, and a blow is its death there") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    PlacesRun m(fs, rules, "sm_warehouse_1");
    std::vector<std::pair<sim::EntityId, bool>> holsters;
    m.places.set_holster([&](sim::EntityId id, bool away) { holsters.emplace_back(id, away); });
    // The card game: two places of one name (cards_forward_left and
    // _right, holster_weapon 1, each with its Death_Activities:
    // ACT_SITFORWARD_UPFAST_LEFT or _RIGHT, 100).
    const auto tables = m.world.find_by_name("Node_Conversation_Card_Game");
    REQUIRE(tables.size() == 2);
    const sim::EntityId player_id = m.world.player()->id();
    sim::EntityId thug = sim::kNoEntity;
    const sim::InterestingPlace* place = nullptr;
    for (int i = 0; i < 40 && thug == sim::kNoEntity; ++i) {
        m.run(1.0f);
        for (const sim::EntityId t : tables) {
            const auto* p = dynamic_cast<const sim::InterestingPlace*>(m.world.entity(t));
            REQUIRE(p);
            CHECK(p->holster_weapon());
            for (const sim::EntityId id : p->arrivals()) {
                if (thug == sim::kNoEntity && m.places.stage(id) == game::NpcPlaces::Stage::Stay) {
                    thug = id;
                    place = p;
                }
            }
        }
    }
    REQUIRE(thug != sim::kNoEntity);
    const std::string death =
        place->type() == "cards_forward_left" ? "ACT_SITFORWARD_UPFAST_LEFT" : "ACT_SITFORWARD_UPFAST_RIGHT";
    // Its weapon away as it turned to the table, and only that.
    const auto count = [&](bool away) {
        return std::count(holsters.begin(), holsters.end(), std::pair<sim::EntityId, bool>{thug, away});
    };
    CHECK(count(true) == 1);
    CHECK(count(false) == 0);
    auto* npc = dynamic_cast<sim::Npc*>(m.world.entity(thug));
    REQUIRE(npc);
    CHECK(npc->place_death());

    // A blow of a point: it springs up from the table, then dies.
    const sim::Character* c = m.world.character(thug);
    REQUIRE(c);
    m.world.hurt_npc(thug, 1.0f, 0, player_id);
    CHECK_FALSE(sim::dead(*c));
    m.run(0.1f);
    CHECK(m.places.stage(thug) == game::NpcPlaces::Stage::Dying);
    REQUIRE(m.actions.playing(thug));
    CHECK(m.actions.playing(thug)->activity == death);
    CHECK_FALSE(sim::dead(*c));
    m.run(5.0f);
    CHECK(sim::dead(*c));
    CHECK(m.places.stage(thug) == game::NpcPlaces::Stage::None);
    CHECK_FALSE(place->arrived(thug));
    // Its weapon out again as it left the table, before its death; and
    // dead, it goes back to no place.
    CHECK(count(false) == 1);
    m.run(10.0f);
    CHECK(m.places.place(thug) == sim::kNoEntity);
}

TEST_CASE("Interesting places: the weapon put away, and the types that prefer a death of their own") {
    // 0x102ae310: an enemy has it out; a place that says so puts it away;
    // else idle, scripted, talking or oblivious put it away unless the
    // player is hated (or not there yet); any other state has it out.
    using S = sim::NpcState;
    const auto away = [](bool enemy, bool place, S state, bool known, bool hates) {
        return game::npc_weapon_away({enemy, place, state, known, hates});
    };
    CHECK(away(false, false, S::Idle, true, false));
    CHECK(away(false, false, S::Script, true, false));
    CHECK(away(false, false, S::Dialog, true, false));
    CHECK(away(false, false, S::Oblivious, true, false));
    CHECK_FALSE(away(false, false, S::Idle, true, true));
    CHECK_FALSE(away(false, false, S::Idle, false, false));
    CHECK_FALSE(away(false, false, S::Alert, true, false));
    CHECK_FALSE(away(false, false, S::Combat, true, false));
    CHECK(away(false, true, S::Idle, true, true)); // The gang guard at a holster_weapon place.
    CHECK(away(false, true, S::Alert, true, true));
    CHECK_FALSE(away(true, true, S::Idle, true, false)); // An enemy: out, whatever the place says.

    // InstantDeathPreference: its Flags' value, else whether it has a way in.
    const game::PlaceTypes types = game::PlaceTypes::parse(R"(InterestingPlaceTypeList {
        InterestingPlaceType {
            Identifiers { "Name" "diner_booth_back_left" }
            Into_Activities { "ACT_SITBACK_LEFT" "100.0" }
            Activities { "ACT_SITBACK_IDLE_LEFT" "100.0" }
            Death_Activities { "ACT_SITBACK_UPFAST_LEFT" "100.0" }
        }
        InterestingPlaceType {
            Identifiers { "Name" "cigarette" }
            Into_Activities { "ACT_CIGARETTE_INTO" "100.0" }
            Activities { "ACT_CIGARETTE_IDLE" "100.0" }
            Flags { "InstantDeathPreference" "0" }
        }
        InterestingPlaceType {
            Identifiers { "Name" "Idle" }
            Activities { "ACT_IDLE" "100.0" }
        }
    })");
    REQUIRE(types.size() == 3);
    CHECK(types.find("diner_booth_back_left")->instant_death);
    CHECK_FALSE(types.find("cigarette")->instant_death);
    CHECK_FALSE(types.find("Idle")->instant_death);
    std::mt19937 rng(3);
    CHECK(game::PlaceType::pick(types.find("diner_booth_back_left")->death, rng, "") == "ACT_SITBACK_UPFAST_LEFT");
    CHECK(game::PlaceType::pick({}, rng, "").empty()); // No death list: none, so at once.
}

TEST_CASE("Interesting places integration: struck at a place with no death of its own, Jack dies at once") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    PlacesRun m(fs, rules, "sp_tutorial_1");
    const sim::EntityId jack = m.world.find_by_name("Jack").at(0);
    m.world.entity(jack)->set_value("invincible", "0");
    auto* npc = dynamic_cast<sim::Npc*>(m.world.entity(jack));
    REQUIRE(npc);
    // Until he is at a place whose type prefers an instant death and has
    // no Death_Activities (wall_lean and the like: a way in, no Flags).
    const game::PlaceType* type = nullptr;
    for (int i = 0; i < 180 * 10 && !type; ++i) {
        m.run(0.1f);
        const auto* p = dynamic_cast<const sim::InterestingPlace*>(m.world.entity(m.places.place(jack)));
        const game::PlaceType* t = p ? m.places.types().find(p->type()) : nullptr;
        if (t && t->instant_death && t->death.empty() && m.places.stage(jack) == game::NpcPlaces::Stage::Stay) {
            type = t;
        } else if (m.places.stage(jack) == game::NpcPlaces::Stage::Walk) {
            CHECK_FALSE(npc->place_death()); // Not on his way.
        }
    }
    REQUIRE(type);
    MESSAGE("Jack at a " << type->name);
    CHECK(npc->place_death());
    const sim::Character* c = m.world.character(jack);
    REQUIRE(c);
    REQUIRE(sim::hit_points(*c) > 1);
    // A blow of a point: dead at his next update, with nothing played.
    m.world.hurt_npc(jack, 1.0f, 0, m.world.player()->id());
    CHECK_FALSE(sim::dead(*c));
    m.run(0.1f);
    CHECK(sim::dead(*c));
    CHECK(m.places.stage(jack) != game::NpcPlaces::Stage::Dying);
}

TEST_CASE("Crossings integration: a walker waits at a crossing the map has told DontWalk, facing across, and "
          "crosses when told Walk; the last told of a crossing's two ends holds, and a save keeps it") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/hw_hub_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    world.spawn_player();
    world.advance(0.1);
    const auto graph = game::NavGraph::load(fs, "hw_hub_1");
    REQUIRE(graph);
    const std::vector<sim::EntityId> nodes = world.find_by_class("info_node_crosswalk");
    REQUIRE(nodes.size() == 6);
    const auto node = [&](sim::EntityId id) { return dynamic_cast<const sim::Crosswalk*>(world.entity(id)); };
    for (const sim::EntityId id : nodes) {
        REQUIRE(node(id));
        CHECK(node(id)->told() == 0);
    }
    // Nothing told: every crossing is walked.
    CHECK_FALSE(sim::crossing_shut(*node(nodes[0]), *node(nodes[1])));
    // A walker of the map, and a crossing: two crosswalk nodes it can walk
    // straight between, and a node beyond that is not in a straight line
    // from the first (else it would walk straight there, by no node).
    sim::EntityId walker = sim::kNoEntity;
    for (const sim::EntityId id : world.find_by_class("npc_VPedestrian")) {
        const sim::Entity* e = world.entity(id);
        if (walker == sim::kNoEntity && e && !e->hidden() && !e->removed()) {
            walker = id;
        }
    }
    REQUIRE(walker != sim::kNoEntity);
    sim::EntityId a = sim::kNoEntity, b = sim::kNoEntity;
    formats::Vec3 beyond{};
    for (const sim::EntityId x : nodes) {
        for (const sim::EntityId y : nodes) {
            if (a != sim::kNoEntity || x == y) {
                continue;
            }
            const formats::Vec3 from = world.entity(x)->position(), to = world.entity(y)->position();
            if (!game::NavGraph::clear(world, walker, from, to)) {
                continue;
            }
            for (const formats::Vec3& n : graph->nodes()) {
                if (std::hypot(n[0] - to[0], n[1] - to[1]) > 64.0f && game::NavGraph::clear(world, walker, to, n) &&
                    !game::NavGraph::clear(world, walker, from, n)) {
                    a = x;
                    b = y;
                    beyond = n;
                    break;
                }
            }
        }
    }
    REQUIRE(a != sim::kNoEntity);
    const formats::Vec3 pa = world.entity(a)->position(), pb = world.entity(b)->position();
    CHECK(sim::crosswalk_at(world, nodes, pa) == node(a));
    CHECK(sim::crosswalk_at(world, nodes, {pa[0] + 40.0f, pa[1], pa[2]}) == nullptr);

    // The inputs: DontWalk at one end shuts the crossing, Walk at the other opens it (the later telling).
    world.fire_input(a, "DontWalk", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.01);
    CHECK(node(a)->dont_walk());
    CHECK(sim::crossing_shut(*node(a), *node(b)));
    world.fire_input(b, "Walk", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.01);
    CHECK_FALSE(sim::crossing_shut(*node(a), *node(b)));
    CHECK(node(b)->told() > node(a)->told());
    world.fire_input(b, "DontWalk", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.01);
    CHECK(sim::crossing_shut(*node(a), *node(b)));
    // A save keeps what they were told.
    {
        formats::KvNode saved;
        saved.is_block = true;
        world.save_state(saved);
        sim::World again(bsp);
        again.set_rules(&rules);
        again.start();
        again.load_state(saved);
        const auto* a2 = dynamic_cast<const sim::Crosswalk*>(again.entity(a));
        const auto* b2 = dynamic_cast<const sim::Crosswalk*>(again.entity(b));
        REQUIRE(a2);
        REQUIRE(b2);
        CHECK(a2->told() == node(a)->told());
        CHECK(b2->dont_walk());
        CHECK(sim::crossing_shut(*a2, *b2));
    }

    // The walker at the near end, its way over the crossing and on: it stands and turns to the far end.
    sim::Entity& e = *world.entity(walker);
    e.place(world, pa, 0.0f);
    world.advance(0.1);
    game::NpcActions actions(fs);
    game::NpcWalk walk;
    walk.path = {pa, pb, beyond};
    walk.planned_for = beyond;
    walk.crosswalks = &nodes;
    float t = 0;
    const auto step = [&](float seconds) {
        std::optional<bool> last = false;
        for (int i = 0; i < static_cast<int>(seconds * 60) && last && !*last; ++i) {
            t += 1.0f / 60.0f;
            world.advance(1.0 / 60.0);
            last = game::npc_walk_to(world, actions, &*graph, e, walk, beyond, "ACT_WALK", 4.0f, t, 1.0f / 60.0f);
            actions.update(world, t);
        }
        return last;
    };
    const auto away = [&](const formats::Vec3& p) {
        const formats::Vec3 at = e.position();
        return std::hypot(at[0] - p[0], at[1] - p[1]);
    };
    REQUIRE(step(3.0f) == std::optional<bool>(false));
    CHECK(walk.waiting);
    CHECK(away(pa) < 16.0f);
    const float across = std::atan2(pb[1] - e.position()[1], pb[0] - e.position()[0]) * 57.29578f;
    CHECK(std::abs(std::remainder(e.yaw() - across, 360.0f)) < 1.0f);
    CHECK_FALSE(actions.playing(walker)); // Standing, not walking on the spot.
    // Told Walk, it crosses: no more waiting, and past the far end to the node beyond.
    world.fire_input(a, "Walk", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.01);
    const float crossing = std::hypot(pb[0] - pa[0], pb[1] - pa[1]);
    bool waited = false, came = false;
    for (int i = 0; i < 60 * 60 && !came; ++i) {
        const auto there = step(1.0f / 60.0f);
        REQUIRE(there);
        waited = waited || walk.waiting;
        came = *there;
    }
    CHECK_FALSE(waited);
    CHECK(came);
    CHECK(away(beyond) < 24.0f);
    CHECK(crossing > 32.0f);
    // One with no crosswalks given (anyone not on its way to a place) does not wait.
    world.fire_input(a, "DontWalk", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.01);
    e.place(world, pa, 0.0f);
    world.advance(0.1);
    game::NpcWalk other;
    other.path = {pa, pb, beyond};
    other.planned_for = beyond;
    t += 1.0f;
    for (int i = 0; i < 120; ++i) {
        t += 1.0f / 60.0f;
        world.advance(1.0 / 60.0);
        REQUIRE(game::npc_walk_to(world, actions, &*graph, e, other, beyond, "ACT_WALK", 4.0f, t, 1.0f / 60.0f));
        actions.update(world, t);
    }
    CHECK_FALSE(other.waiting);
    CHECK(away(pa) > 32.0f);
}
