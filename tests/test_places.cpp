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
#include <functional>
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
    // The frequencies are weights, whatever they add up to.
    const game::PlaceType* knock = types.find("Doorknock");
    REQUIRE(knock);
    std::mt19937 rng(1);
    int knocks = 0;
    for (int i = 0; i < 10000; ++i) {
        knocks += game::PlaceType::pick(knock->activities, rng) == "ACT_DOORKNOCK";
    }
    CHECK(knocks > 1500);
    CHECK(knocks < 1850); // One in six.
    CHECK(knock->activities.front().second == doctest::Approx(83.333f));
    CHECK(game::PlaceType::pick({}, rng) == "ACT_IDLE");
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
    // Where given: whether a picture may show an NPC (NpcPlaces::update).
    std::function<bool(sim::EntityId)> may_show;
    void run(float seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            t += 1.0f / 60.0f;
            world.advance(1.0 / 60.0);
            places.update(world, actions, t, 1.0f / 60.0f, rng, {}, {}, may_show);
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

TEST_CASE("Walkers integration: a walker goes to a node itself where the next is not straight ahead, and two "
          "who meet head-on, each with where it heads close behind the other, pass each other") {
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
    std::vector<sim::EntityId> walkers;
    for (const sim::EntityId id : world.find_by_class("npc_VPedestrian")) {
        const sim::Entity* e = world.entity(id);
        if (walkers.size() < 2 && e && !e->hidden() && !e->removed()) {
            walkers.push_back(id);
        }
    }
    REQUIRE(walkers.size() == 2);
    sim::Entity& first = *world.entity(walkers[0]);
    sim::Entity& second = *world.entity(walkers[1]);
    const sim::NpcHull hull = sim::npc_hull(first);
    // Nobody else's hull between two points.
    const auto nobody = [&](const formats::Vec3& a, const formats::Vec3& b) {
        const sim::Trace t = world.trace({a[0], a[1], a[2] + 1.0f}, {b[0], b[1], b[2] + 1.0f}, hull.mins, hull.maxs,
                                         sim::contents::Monster, walkers[0], walkers[1]);
        return !t.start_solid && t.fraction >= 1.0f;
    };
    const auto clear = [&](const formats::Vec3& a, const formats::Vec3& b) {
        return game::NavGraph::clear(world, walkers[0], a, b) && nobody(a, b);
    };
    const auto apart = [](const formats::Vec3& a, const formats::Vec3& b) {
        return std::hypot(a[0] - b[0], a[1] - b[1]);
    };
    game::NpcActions actions(fs);
    float t = 0;

    SUBCASE("a node whose next is not straight ahead is come by at the node") {
        // Two nodes with something between them, and a start 12 units
        // beside the first from where the second is no more straight ahead.
        std::optional<formats::Vec3> node, next, start;
        const std::pair<float, float> beside[] = {{12.0f, 0.0f}, {-12.0f, 0.0f}, {0.0f, 12.0f}, {0.0f, -12.0f}};
        for (const formats::Vec3& a : graph->nodes()) {
            for (const formats::Vec3& b : graph->nodes()) {
                const float d = apart(a, b);
                if (start || d < 96.0f || d > 400.0f || game::NavGraph::clear(world, walkers[0], a, b)) {
                    continue;
                }
                for (const auto& [x, y] : beside) {
                    const formats::Vec3 s{a[0] + x, a[1] + y, a[2]}, mid{a[0] + x * 0.5f, a[1] + y * 0.5f, a[2]};
                    if (!start && clear(s, a) && !game::NavGraph::clear(world, walkers[0], s, b) &&
                        !game::NavGraph::clear(world, walkers[0], mid, b)) {
                        node = a;
                        next = b;
                        start = s;
                    }
                }
            }
        }
        REQUIRE(start);
        first.place(world, *start, std::atan2((*node)[1] - (*start)[1], (*node)[0] - (*start)[0]) * 57.29578f);
        world.advance(0.1);
        game::NpcWalk walk;
        walk.path = {*node, *next};
        walk.planned_for = *next;
        std::optional<float> left_at; // How far from the node it was when it went on to the next.
        for (int i = 0; i < 120 && !left_at; ++i) {
            t += 1.0f / 60.0f;
            world.advance(1.0 / 60.0);
            REQUIRE(game::npc_walk_to(world, actions, &*graph, first, walk, *next, "ACT_WALK", 4.0f, t, 1.0f / 60.0f));
            actions.update(world, t);
            if (walk.path.empty() || walk.path.front() != *node) {
                left_at = apart(first.position(), *node);
            }
        }
        REQUIRE(left_at);
        CHECK(*left_at < 2.5f);
    }

    SUBCASE("two who meet head-on pass each other") {
        // Open ground: from a node, 140 units along the map's x with 48
        // units of room to either side all along. (Along an axis: the
        // hulls are boxes along the map's axes, and two set 30 units apart
        // on a diagonal are in each other from the start, where nothing
        // stops either.)
        std::optional<formats::Vec3> from;
        const formats::Vec3 u{1, 0, 0}, v{0, 1, 0};
        for (const formats::Vec3& a : graph->nodes()) {
            const formats::Vec3 b{a[0] + 140.0f, a[1], a[2]};
            const auto off = [&](const formats::Vec3& p, float s) { return formats::Vec3{p[0], p[1] + s, p[2]}; };
            if (!from && clear(a, b) && clear(off(a, 48.0f), off(b, 48.0f)) && clear(off(a, -48.0f), off(b, -48.0f)) &&
                clear(a, off(a, 48.0f)) && clear(a, off(a, -48.0f)) && clear(b, off(b, 48.0f)) && clear(b, off(b, -48.0f))) {
                from = a;
            }
        }
        REQUIRE(from);
        const auto at = [&](float along, float side) {
            return formats::Vec3{(*from)[0] + u[0] * along + v[0] * side, (*from)[1] + u[1] * along + v[1] * side,
                                 (*from)[2]};
        };
        // Face to face 30 units apart, 15 units out of line (their hulls
        // 26 across) and then middle to middle, each bound for a point 60
        // units straight ahead of it: 30 units behind the other.
        const float yaw = std::atan2(u[1], u[0]) * 57.29578f;
        for (const float side : {15.0f, 0.0f}) {
            first.place(world, at(20.0f, 0.0f), yaw);
            second.place(world, at(50.0f, side), yaw + 180.0f);
            world.advance(0.1);
            const formats::Vec3 goals[2] = {at(80.0f, 0.0f), at(-10.0f, side)};
            game::NpcWalk walks[2];
            sim::Entity* const who[2] = {&first, &second};
            bool there[2] = {false, false};
            const float start = t;
            for (int i = 0; i < 60 * 10 && !(there[0] && there[1]); ++i) {
                t += 1.0f / 60.0f;
                world.advance(1.0 / 60.0);
                for (int k = 0; k < 2; ++k) {
                    if (!there[k]) {
                        const auto came = game::npc_walk_to(world, actions, &*graph, *who[k], walks[k], goals[k],
                                                            "ACT_WALK", 4.0f, t, 1.0f / 60.0f);
                        REQUIRE(came); // Neither finds no way.
                        there[k] = *came;
                    }
                }
                actions.update(world, t);
            }
            CAPTURE(side);
            CHECK(there[0]);
            CHECK(there[1]);
            CHECK(t - start < 6.0f); // A walk of 60 units, and a few steps aside.
        }
    }

    SUBCASE("held up by someone standing in a narrow place, one that gets on all the same goes through them, or round by the graph") {
        // Two nodes in a straight line from each other, with a place
        // between them too narrow to pass someone standing in it (no room
        // for a hull 26 units to either side of it), and another way from
        // the one to the other without that link.
        std::optional<formats::Vec3> from, to, plug;
        for (const formats::Vec3& a : graph->nodes()) {
            for (const formats::Vec3& b : graph->nodes()) {
                const float d = apart(a, b);
                if (plug || d < 120.0f || d > 320.0f || std::abs(a[2] - b[2]) > 24.0f || !clear(a, b)) {
                    continue;
                }
                const formats::Vec3 along{(b[0] - a[0]) / d, (b[1] - a[1]) / d, 0}, side{-along[1], along[0], 0};
                const formats::Vec3 mid{(a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f, (a[2] + b[2]) * 0.5f};
                const auto beside = [&](float s) {
                    const formats::Vec3 p{mid[0] + side[0] * s, mid[1] + side[1] * s, mid[2]};
                    return game::NavGraph::clear(world, walkers[0], {p[0] - along[0] * 4.0f, p[1] - along[1] * 4.0f, p[2]},
                                                 {p[0] + along[0] * 4.0f, p[1] + along[1] * 4.0f, p[2]});
                };
                if (beside(26.0f) || beside(-26.0f) || beside(40.0f) || beside(-40.0f)) {
                    continue;
                }
                game::NavGraph::Avoid without;
                without.spots.push_back({mid, 30.0f});
                const auto way = graph->path(world, walkers[0], a, b);
                const auto round = graph->path(world, walkers[0], a, b, &without);
                if (way.size() == 3 && way[0] == a && way[1] == b && round.size() > 3) {
                    from = a;
                    to = b;
                    plug = mid;
                }
            }
        }
        REQUIRE(plug);
        const float yaw = std::atan2((*to)[1] - (*from)[1], (*to)[0] - (*from)[0]) * 57.29578f;
        const float length = apart(*from, *to);
        // The walk from the one node to the other with `second` in the
        // narrow place; `set` readies the walker. How long it took, and
        // what came of it (nullopt: no way).
        struct Walked {
            std::optional<bool> came;
            float seconds;
            game::NpcWalk walk;
        };
        const auto walked = [&](const formats::Vec3& goal, float limit, const std::function<void(game::NpcWalk&)>& set) {
            second.place(world, *plug, 0.0f);
            first.place(world, *from, yaw);
            world.advance(0.1);
            Walked w{false, 0, {}};
            set(w.walk);
            const float start = t;
            while (t - start < limit && w.came && !*w.came) {
                t += 1.0f / 60.0f;
                world.advance(1.0 / 60.0);
                w.came = game::npc_walk_to(world, actions, &*graph, first, w.walk, goal, "ACT_WALK", 4.0f, t, 1.0f / 60.0f);
                actions.update(world, t);
            }
            w.seconds = t - start;
            return w;
        };
        {
            // A walker that does not: no way, as before.
            const Walked w = walked(*to, 20.0f, [](game::NpcWalk&) {});
            CHECK_FALSE(w.came);
            CHECK(w.seconds < 8.0f);
        }
        {
            // One that does, the other way round much longer: through them
            // after its three seconds, and on to its goal; who stood there
            // has not moved, and nobody is gone through once it is there.
            const Walked w = walked(*to, 30.0f, [](game::NpcWalk& walk) { walk.reroute = true; });
            REQUIRE(w.came);
            CHECK(*w.came);
            CHECK(w.walk.throughs == 1);
            CHECK(w.walk.reroutes == 0);
            CHECK(w.walk.pass.through == sim::kNoEntity);
            CHECK(apart(first.position(), *to) < 4.5f);
            CHECK(apart(second.position(), *plug) < 0.5f);
            CHECK(w.seconds > 3.0f);
            CHECK(w.seconds < 3.0f + length / 40.0f + 3.0f); // (A walk is some 70 units a second.)
        }
        {
            // Not through one who stands where it is going: no way.
            const Walked w = walked(*plug, 20.0f, [](game::NpcWalk& walk) { walk.reroute = true; });
            CHECK_FALSE(w.came);
            CHECK(w.walk.throughs == 0);
            CHECK(apart(first.position(), *plug) > 25.0f);
        }
        {
            // Not through the player, who stands there with them.
            REQUIRE(world.player()->teleport(world, {(*plug)[0], (*plug)[1], (*plug)[2] + 2.0f}));
            const formats::Vec3 stood = world.player()->position();
            const Walked w = walked(*to, 20.0f, [&](game::NpcWalk& walk) {
                second.place(world, {(*to)[0], (*to)[1] + 400.0f, (*to)[2]}, 0.0f); // (Out of the way.)
                walk.reroute = true;
            });
            CHECK_FALSE(w.came);
            CHECK(w.walk.throughs == 0);
            CHECK(apart(world.player()->position(), stood) < 1.0f);
            world.player()->teleport(world, {(*from)[0], (*from)[1] - 2000.0f, (*from)[2] + 2.0f});
            world.advance(0.1);
        }
        {
            // One whose scripted sequence says no character stops it
            // (spawnflag 4096) does not stop at all.
            const Walked w = walked(*to, 20.0f, [](game::NpcWalk& walk) { walk.pass.through_all = true; });
            REQUIRE(w.came);
            CHECK(*w.came);
            CHECK(w.walk.throughs == 0);
            CHECK(w.seconds < length / 40.0f + 1.0f);
            CHECK(apart(second.position(), *plug) < 0.5f);
        }
        {
            // With any way round taken, however long: round by the graph,
            // the place it was held at kept off its way.
            const Walked w = walked(*to, 300.0f, [](game::NpcWalk& walk) {
                walk.reroute = true;
                walk.round_about = 1e9f;
            });
            REQUIRE(w.came);
            CHECK(*w.came);
            CHECK(w.walk.reroutes >= 1);
            CHECK(w.walk.throughs == 0);
            CHECK(apart(first.position(), *to) < 17.0f); // (A way by the graph ends within 16 units of its end.)
        }
    }
}

TEST_CASE("Walkers integration: a link through a prop the graph's builder passes through counts as longer, a "
          "walker goes round the bums' barrel, and one pressed against it has a way on") {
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
    world.load_prop_collision(fs); // The barrel is a static prop.
    world.start();
    world.spawn_player();
    world.advance(0.1);
    const auto graph = game::NavGraph::load(fs, "hw_hub_1");
    const auto rat_graph = game::NavGraph::load(fs, "hw_hub_1", sim::kRatHull);
    REQUIRE(graph);
    REQUIRE(rat_graph);
    const auto apart = [](const formats::Vec3& a, const formats::Vec3& b) {
        return std::hypot(a[0] - b[0], a[1] - b[1]);
    };
    // The alley of the bums' fire: the barrel (barrelf.mdl, SOLID_VPHYSICS
    // in the lump and no collision model, so a box) stands on the link
    // between the nodes south and north of it.
    const formats::BspStaticProp* barrel = nullptr;
    for (const formats::BspStaticProp& prop : bsp.static_props) {
        if (apart(prop.origin, {-1915.4f, -1744.6f, 0.0f}) < 4.0f) {
            barrel = &prop;
        }
    }
    REQUIRE(barrel);
    CHECK(barrel->solid == 6);
    CHECK_FALSE(fs.read("models/scenery/trash/barrels/barrelf.phy"));
    const auto node = [&](const game::NavGraph& g, const formats::Vec3& near) {
        std::optional<formats::Vec3> best;
        for (const formats::Vec3& n : g.nodes()) {
            if (apart(n, near) < 4.0f) {
                best = n;
            }
        }
        return best;
    };
    const auto south = node(*graph, {-1904.0f, -1920.0f, 0.0f}), north = node(*graph, {-1888.0f, -1510.0f, 0.0f});
    REQUIRE(south);
    REQUIRE(north);
    // A pedestrian from elsewhere, and a rat.
    sim::Entity* walker = nullptr;
    for (const sim::EntityId id : world.find_by_class("npc_VPedestrian")) {
        sim::Entity* e = world.entity(id);
        if (!walker && e && !e->hidden() && !e->removed() && apart(e->position(), barrel->origin) > 400.0f) {
            walker = e;
        }
    }
    REQUIRE(walker);
    const sim::NpcHull hull = sim::npc_hull(*walker);

    // The builder's test (the original's mask, which a box prop is not
    // in) passes along the link; a walker's own does not.
    CHECK(game::NavGraph::clear(world, hull, sim::contents::MonsterClip, sim::kNoEntity, *south, *north,
                                sim::contents::SkipBoxProps));
    CHECK_FALSE(game::NavGraph::clear(world, hull, sim::contents::MonsterClip, sim::kNoEntity, *south, *north));
    // So the way from the one node to the other is not the link (it would
    // be: the two are linked), but round by the alley's west side.
    const auto way = graph->path(world, walker->id(), *south, *north);
    REQUIRE(way.size() >= 3);
    bool round = false;
    for (const formats::Vec3& p : way) {
        round = round || p[0] < barrel->origin[0] - 40.0f;
    }
    CHECK(round);
    // A rat's, by its own graph and its own hull, likewise where its link
    // runs through the barrel.
    sim::Entity* rat = nullptr;
    for (const sim::EntityId id : world.find_by_class("npc_VRat")) {
        if (sim::Entity* e = world.entity(id); !rat && e && !e->hidden() && !e->removed()) {
            rat = e;
        }
    }
    REQUIRE(rat);
    const sim::NpcHull small = sim::npc_hull(*rat);
    const auto rat_south = node(*rat_graph, *south), rat_north = node(*rat_graph, *north);
    if (rat_south && rat_north &&
        !game::NavGraph::clear(world, small, sim::contents::MonsterClip, sim::kNoEntity, *rat_south, *rat_north)) {
        const auto rat_way = rat_graph->path(world, rat->id(), *rat_south, *rat_north);
        CHECK(rat_way.size() != 2); // (Not the two nodes and nothing between: empty, or round.)
        MESSAGE("the rat's way past the barrel has " << rat_way.size() << " points");
    }

    // The walk, both ways: it arrives without standing against the barrel
    // and without going through anyone. (The three bums stand round the
    // fire. Until 2026-12-28 the walker went up the link, was held between
    // a bum and the barrel for three seconds, went through the bum and
    // ended against the barrel with no way.)
    game::NpcActions actions(fs);
    float t = 0;
    for (const bool up : {true, false}) {
        const formats::Vec3 from = up ? *south : *north, to = up ? *north : *south;
        // (Whoever stands at the far node is put aside: it is not what is asked here.)
        for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
            sim::Entity* e = world.entity(id);
            if (e && e != walker && e->classname().starts_with("npc_") && apart(e->position(), to) < 40.0f) {
                e->place(world, {to[0] + 600.0f, to[1], to[2]}, 0.0f);
            }
        }
        walker->place(world, from, up ? 90.0f : -90.0f);
        world.advance(0.1);
        game::NpcWalk walk;
        walk.reroute = true;
        std::optional<bool> came = false;
        float longest = 0;
        const float start = t;
        while (t - start < 30.0f && came && !*came) {
            t += 1.0f / 60.0f;
            world.advance(1.0 / 60.0);
            came = game::npc_walk_to(world, actions, &*graph, *walker, walk, to, "ACT_WALK", 4.0f, t, 1.0f / 60.0f);
            actions.update(world, t);
            longest = std::max(longest, walk.blocked);
        }
        CAPTURE(up);
        REQUIRE(came);
        CHECK(*came);
        CHECK(t - start < 16.0f); // (Some 450 units round, at 40 a second.)
        CHECK(longest < 1.5f);
        CHECK(walk.throughs == 0);
    }

    // Pressed against the barrel's side: stopped by it within a unit, a
    // line along that side that leans half a unit into it is no way by the
    // plain test, and is one for a walker, asked from a unit and a half off.
    const formats::Vec3 below{barrel->origin[0], barrel->origin[1] - 80.0f, (*south)[2]};
    const std::int32_t mask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                              sim::contents::Moveable | sim::contents::MonsterClip;
    const sim::Trace met = world.trace({below[0], below[1], below[2] + 1.0f},
                                       {barrel->origin[0], barrel->origin[1], below[2] + 1.0f}, hull.mins, hull.maxs,
                                       mask, walker->id());
    REQUIRE(met.fraction < 1.0f);
    REQUIRE(std::hypot(met.normal[0], met.normal[1]) > 0.7f);
    const formats::Vec3 pressed{met.end[0], met.end[1], below[2]};
    float ax = -met.normal[1], ay = met.normal[0]; // Along the side, to the west.
    if (ax > 0) {
        ax = -ax;
        ay = -ay;
    }
    const formats::Vec3 on{pressed[0] + ax * 62.0f - met.normal[0] * 0.5f, pressed[1] + ay * 62.0f - met.normal[1] * 0.5f,
                           pressed[2]};
    CHECK_FALSE(game::NavGraph::clear(world, hull, sim::contents::MonsterClip, walker->id(), pressed, on));
    CHECK(game::NavGraph::clear(world, walker->id(), pressed, on));
}

TEST_CASE("Walkers integration: a sign stops nobody who walks, a walker slides along a side that leans, and the "
          "point it goes round someone by is not in them") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/ch_hub_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.load_prop_collision(fs);
    world.start();
    world.spawn_player();
    world.advance(0.1);
    const auto graph = game::NavGraph::load(fs, "ch_hub_1");
    REQUIRE(graph);
    const auto apart = [](const formats::Vec3& a, const formats::Vec3& b) {
        return std::hypot(a[0] - b[0], a[1] - b[1]);
    };
    // The pavement before the Red Dragon: a bench with a newspaper on it
    // (a prop_sign set down at a tilt, 19 units over the ground), and a bus
    // stop's sign.
    sim::EntityId paper = sim::kNoEntity, bus_stop = sim::kNoEntity;
    for (const sim::EntityId id : world.find_by_class("prop_sign")) {
        const formats::Vec3 o = world.entity(id)->position();
        if (apart(o, {-213.4f, 1128.0f, 0.0f}) < 2.0f) {
            paper = id;
        } else if (apart(o, {-134.0f, 1147.0f, 0.0f}) < 2.0f) {
            bus_stop = id;
        }
    }
    REQUIRE(paper != sim::kNoEntity);
    REQUIRE(bus_stop != sim::kNoEntity);
    // In the original's debris group: what a shot or the use search
    // traces with meets them, what the player or an NPC moves with does not.
    CHECK(world.physics().debris(paper));
    CHECK(world.physics().debris(bus_stop));
    // (A line straight down on the newspaper, into the bench under it.)
    const formats::Vec3 over{-213.371f, 1128.0f, -220.0f}, under{-213.371f, 1128.0f, -252.0f};
    const std::int32_t npc_mask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                  sim::contents::Moveable | sim::contents::MonsterClip | sim::contents::Monster;
    const sim::Trace shot = world.trace(over, under, {0, 0, 0}, {0, 0, 0}, sim::contents::Shot);
    CHECK(shot.fraction < 1.0f);
    CHECK(shot.entity == static_cast<std::int32_t>(paper));
    CHECK(world.trace(over, under, {0, 0, 0}, {0, 0, 0}, sim::contents::Use).entity == static_cast<std::int32_t>(paper));
    const sim::Trace player_move = world.trace(over, under, {0, 0, 0}, {0, 0, 0}, sim::contents::PlayerSolid);
    CHECK(player_move.entity != static_cast<std::int32_t>(paper));
    CHECK(player_move.fraction > shot.fraction);
    CHECK(world.trace(over, under, {0, 0, 0}, {0, 0, 0}, npc_mask).entity != static_cast<std::int32_t>(paper));

    sim::Entity* cop = nullptr;
    for (const sim::EntityId id : world.find_by_class("npc_VCop")) {
        cop = world.entity(id);
    }
    REQUIRE(cop);
    sim::Entity* other = nullptr;
    for (const sim::EntityId id : world.find_by_class("npc_VPedestrian")) {
        if (sim::Entity* e = world.entity(id); !other && e && !e->hidden() && !e->removed()) {
            other = e;
        }
    }
    REQUIRE(other);
    // Nobody else about.
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        sim::Entity* e = world.entity(id);
        if (e && e != cop && e->classname().starts_with("npc_") && apart(e->position(), {-190.0f, 1150.0f, 0.0f}) < 300.0f) {
            e->place(world, {e->position()[0] + 900.0f, e->position()[1], e->position()[2]}, 0.0f);
        }
    }
    game::NpcActions actions(fs);
    float t = 0;
    const formats::Vec3 point{-192.0f, 1259.0f, -256.0f}; // The beat cop's patrol point.
    struct Walked {
        std::optional<bool> came;
        float seconds;
    };
    const auto walked = [&](const formats::Vec3& from, float limit) {
        cop->place(world, from, 90.0f);
        world.advance(0.1);
        game::NpcWalk walk;
        Walked w{false, 0};
        const float start = t;
        while (t - start < limit && w.came && !*w.came) {
            t += 1.0f / 60.0f;
            world.advance(1.0 / 60.0);
            w.came = game::npc_walk_to(world, actions, &*graph, *cop, walk, point, "ACT_WALK", 4.0f, t, 1.0f / 60.0f);
            actions.update(world, t);
        }
        w.seconds = t - start;
        return w;
    };

    SUBCASE("along a side that leans") {
        // The newspaper made solid to it, as it was until 2026-12-28: the
        // cop's way up the pavement meets its side, which leans 4 degrees,
        // and slides along it. (He stood against it then, for as long as
        // his way led into it: the slide kept a little of the move into
        // the side, and the sweep along it was stopped at once.)
        world.physics().set_debris_entity(paper, false);
        for (const float x : {-194.0f, -190.0f, -186.0f}) {
            const Walked w = walked({x, 1096.0f, -256.0f}, 12.0f);
            CAPTURE(x);
            REQUIRE(w.came);
            CHECK(*w.came);
            CHECK(w.seconds < 6.0f); // (163 units.)
        }
        world.physics().set_debris_entity(paper, true);
        const Walked w = walked({-194.0f, 1096.0f, -256.0f}, 12.0f);
        REQUIRE(w.came);
        CHECK(*w.came);
        CHECK(w.seconds < 4.5f); // Straight through where it lies.
    }

    SUBCASE("round one who stands in the way") {
        // A pedestrian at the pavement's waiting place, the bench to the
        // cop's left: the only way past is to the right, by a point clear
        // of them. (Until 2026-12-28 a point 24 units to the side, in the
        // pedestrian, was taken, since a sweep from inside a character
        // meets nobody: the cop walked at them and had no way after four
        // seconds, at every try of his patrol.)
        const formats::Vec3 waits{-180.0f, 1096.0f, -256.0f};
        other->place(world, waits, 0.0f);
        world.advance(0.1);
        CHECK(game::npc_standing_at(world, *cop, {-168.0f, 1087.0f, -256.0f}) == other);
        CHECK(game::npc_standing_at(world, *cop, {-140.0f, 1087.0f, -256.0f}) == nullptr);
        CHECK(game::npc_standing_at(world, *cop, {-140.0f, 1087.0f, -256.0f}, 16.0f) == other);
        const Walked w = walked({-192.0f, 1055.0f, -256.0f}, 20.0f);
        REQUIRE(w.came);
        CHECK(*w.came);
        CHECK(w.seconds < 9.0f); // (204 units, and the way round.)
        CHECK(apart(other->position(), waits) < 0.5f);
    }
}

TEST_CASE("Interesting places integration: Andrei's szlachta go about the warrens' places") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    PlacesRun m(fs, rules, "hw_warrens_1");
    std::map<sim::EntityId, formats::Vec3> from;
    for (const sim::EntityId id : m.world.find_by_class("npc_VTzimisceRunner")) {
        const sim::Entity* e = m.world.entity(id);
        if (e && !e->hidden() && e->number("use_interesting") != 0) {
            from[id] = e->position();
        }
    }
    REQUIRE(from.size() >= 4);
    std::map<sim::EntityId, float> furthest;
    for (int i = 0; i < 60; ++i) {
        m.run(0.5f);
        for (const auto& [id, at] : from) {
            const formats::Vec3 p = m.world.entity(id)->position();
            furthest[id] = std::max(furthest[id], std::hypot(p[0] - at[0], p[1] - at[1]));
        }
    }
    int roam = 0;
    for (const auto& [id, far] : furthest) {
        roam += far > 64.0f;
    }
    CHECK(roam * 2 > static_cast<int>(from.size()));
}

TEST_CASE("Interesting places integration: a place someone stands on is left out while another is to be had") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    // The first picks of a run: a pedestrian bound for a place for one,
    // with another place of that rating open to it.
    sim::EntityId who = sim::kNoEntity, place = sim::kNoEntity;
    {
        PlacesRun m(fs, rules, "hw_hub_1");
        m.run(0.25f);
        for (const sim::EntityId id : m.world.find_by_class("npc_VPedestrian")) {
            const sim::Entity* e = m.world.entity(id);
            const auto* p = dynamic_cast<const sim::InterestingPlace*>(m.world.entity(m.places.place(id)));
            if (who != sim::kNoEntity || !e || !p || p->capacity() != 1 || m.places.stage(id) != game::NpcPlaces::Stage::Walk ||
                game::npc_standing_at(m.world, *e, p->position())) {
                continue;
            }
            const std::uint32_t groups = sim::place_groups(e->value("interesting_place_groups"));
            int others = 0;
            for (sim::EntityId k = 0; k < m.world.entity_count(); ++k) {
                const auto* q = dynamic_cast<const sim::InterestingPlace*>(m.world.entity(k));
                others += q && q != p && q->rating() == p->rating() && m.places.types().find(q->type()) &&
                          q->open_to(groups, e->position());
            }
            if (others > 0) {
                who = id;
                place = m.places.place(id);
            }
        }
    }
    REQUIRE(who != sim::kNoEntity);
    // The same run with someone standing on that place: the pedestrian
    // picks another.
    PlacesRun m(fs, rules, "hw_hub_1");
    sim::Entity* stander = nullptr;
    for (const sim::EntityId id : m.world.find_by_class("npc_VHumanCombatant")) {
        if (sim::Entity* e = m.world.entity(id); !stander && e && !e->hidden() && !e->removed()) {
            stander = e;
        }
    }
    REQUIRE(stander);
    stander->place(m.world, m.world.entity(place)->position(), 0.0f);
    m.run(0.25f);
    CHECK(m.places.stage(who) == game::NpcPlaces::Stage::Walk);
    CHECK(m.places.place(who) != sim::kNoEntity);
    CHECK(m.places.place(who) != place);
}

TEST_CASE("Interesting places integration: the Asylum's dancers come to the ring about the player who dances") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    PlacesRun m(fs, rules, "sm_asylum_1");
    const auto dancers = [&](std::string_view spots) {
        int n = 0;
        for (const sim::EntityId id : m.world.find_by_class("npc_VPedestrian")) {
            const sim::Entity* place = m.world.entity(m.places.place(id));
            const auto* playing = m.actions.playing(id);
            n += place && place->targetname() == spots && m.places.stage(id) == game::NpcPlaces::Stage::Stay && playing &&
                 playing->activity == "ACT_DANCE";
        }
        return n;
    };
    // The club as it goes on by itself: some dance, none in the ring.
    m.run(25.0f);
    const int before = dancers("dance_spot");
    CHECK(before >= 2);
    CHECK(dancers("dance_spot_player") == 0);
    // What the floor's OnUseBegin does. Who dances goes to the ring at once.
    for (const sim::EntityId id : m.world.find_by_name("dance_spot")) {
        m.world.fire_input(id, "Disable", "", sim::kNoEntity, sim::kNoEntity);
    }
    for (const sim::EntityId id : m.world.find_by_name("dance_spot_player")) {
        m.world.fire_input(id, "Enable", "", sim::kNoEntity, sim::kNoEntity);
    }
    m.run(12.0f);
    CHECK(dancers("dance_spot") == 0);
    CHECK(dancers("dance_spot_player") >= before);
}

TEST_CASE("Walkers integration: a place inside a bench is come to before the bench, not walked to and from for ever") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_hub_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.load_prop_collision(fs);
    world.start();
    world.spawn_player();
    world.advance(0.1);
    const auto graph = game::NavGraph::load(fs, "sm_hub_1");
    REQUIRE(graph);
    const auto apart = [](const formats::Vec3& a, const formats::Vec3& b) {
        return std::hypot(a[0] - b[0], a[1] - b[1]);
    };
    // The bus stop by the diner: its place is in its bench, whose front
    // leans a little and whose seat is 22 units up.
    std::optional<formats::Vec3> place;
    for (const sim::EntityId id : world.find_by_class("intersting_place")) {
        if (const formats::Vec3 o = world.entity(id)->position(); apart(o, {-1330.0f, 1051.0f, 0.0f}) < 2.0f) {
            place = o;
        }
    }
    REQUIRE(place);
    sim::Entity* walker = nullptr;
    for (const sim::EntityId id : world.find_by_class("npc_VPedestrian")) {
        if (sim::Entity* e = world.entity(id); !walker && e && !e->hidden() && !e->removed()) {
            walker = e;
        }
    }
    REQUIRE(walker);
    // Nobody else about.
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        sim::Entity* e = world.entity(id);
        if (e && e != walker && e->classname().starts_with("npc_") && apart(e->position(), *place) < 500.0f) {
            e->place(world, {e->position()[0], e->position()[1], 3000.0f}, 0.0f);
        }
    }
    const sim::NpcHull hull = sim::npc_hull(*walker);
    const float width = hull.maxs[0] - hull.mins[0];
    constexpr float kPavement = -112.0f;
    game::NpcActions actions(fs);
    float t = 0;
    for (const bool stops_short : {true, false}) {
        for (const formats::Vec3 from : {formats::Vec3{-1345.0f, 940.0f, kPavement}, formats::Vec3{-1330.0f, 1200.0f, kPavement}}) {
            walker->place(world, from, 0.0f);
            game::NpcWalk walk;
            walk.reroute = true;
            walk.stops_short = stops_short ? width : 0.0f;
            std::optional<bool> came = false;
            float highest = -1e9f;
            const float start = t;
            while (t - start < 40.0f && came && !*came) {
                t += 1.0f / 60.0f;
                came = game::npc_walk_to(world, actions, &*graph, *walker, walk, *place, "ACT_WALK", 4.0f, t, 1.0f / 60.0f);
                highest = std::max(highest, walker->position()[2]);
            }
            CAPTURE(stops_short);
            CAPTURE(from[1]);
            // Never up the bench's front (it rose a unit with every step
            // against it, and stood on the seat).
            CHECK(highest < kPavement + 1.0f);
            if (stops_short) {
                // As near as the bench lets it, within its hull's width.
                REQUIRE(came);
                CHECK(*came);
                CHECK(t - start < 12.0f);
                CHECK(apart(walker->position(), *place) <= width);
            } else {
                // A walker that has to be at the goal itself says there is
                // no way. (Until 2026-12-30 it went at the bench and turned
                // round before it for as long as one cared to look.)
                CHECK_FALSE(came);
            }
        }
    }
}

TEST_CASE("Walkers integration: one that no picture shows walks a think at a time, and as far") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    PlacesRun seen(fs, rules, "hw_hub_1"), unseen(fs, rules, "hw_hub_1");
    seen.may_show = [](sim::EntityId) { return true; };
    unseen.may_show = [](sim::EntityId) { return false; };
    std::map<sim::EntityId, formats::Vec3> from;
    for (const sim::EntityId id : seen.world.find_by_class("npc_VPedestrian")) {
        from[id] = seen.world.entity(id)->position();
    }
    seen.run(2.0f);
    // Unseen, it moves in one frame of six.
    unseen.run(1.5f);
    std::map<sim::EntityId, int> moved;
    for (int i = 0; i < 30; ++i) {
        std::map<sim::EntityId, formats::Vec3> before;
        for (const auto& [id, at] : from) {
            before[id] = unseen.world.entity(id)->position();
        }
        unseen.run(1.0f / 60.0f + 0.001f);
        for (const auto& [id, at] : before) {
            const formats::Vec3 now = unseen.world.entity(id)->position();
            moved[id] += std::hypot(now[0] - at[0], now[1] - at[1]) > 0.01f;
        }
    }
    int walkers = 0, alike = 0;
    for (const auto& [id, at] : from) {
        const formats::Vec3 a = seen.world.entity(id)->position(), b = unseen.world.entity(id)->position();
        const float far = std::hypot(a[0] - at[0], a[1] - at[1]);
        if (far < 60.0f || seen.places.place(id) != unseen.places.place(id)) {
            continue; // It stands, or the two runs' picks parted.
        }
        ++walkers;
        CHECK(moved[id] <= 6);
        // (A think's walk is some ten units.)
        alike += std::hypot(a[0] - b[0], a[1] - b[1]) < 16.0f;
        MESSAGE(id << ": " << far << " units, " << std::hypot(a[0] - b[0], a[1] - b[1]) << " apart, moved in " << moved[id]);
    }
    CHECK(walkers >= 3);
    CHECK(alike * 4 >= walkers * 3);
}
