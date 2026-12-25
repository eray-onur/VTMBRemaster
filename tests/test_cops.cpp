#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/cops.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/script_host.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <string>

using namespace openbl;

namespace {

std::size_t cops_in(const sim::World& w) {
    return w.find_by_class("npc_VCop").size();
}

bool hidden(const sim::World& w, std::string_view name) {
    const auto ids = w.find_by_name(name);
    REQUIRE_FALSE(ids.empty());
    return w.entity(ids.front())->hidden();
}

} // namespace

TEST_CASE("Cops: how many a level brings") {
    CHECK(sim::CopResponse::cops_for(1) == 1);
    CHECK(sim::CopResponse::cops_for(2) == 1);
    CHECK(sim::CopResponse::cops_for(3) == 2);
    CHECK(sim::CopResponse::cops_for(5) == 4);
}

TEST_CASE("Cops integration: a crime seen in the hub brings the CopGenerator's cops after a few seconds") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    sim::CopResponse& cops = w.cops();
    // Santa Monica: a safe area with a CopGenerator maker and an events_world
    // whose pursuit outputs unhide the backup cop timer.
    REQUIRE_FALSE(w.find_by_name("CopGenerator").empty());
    REQUIRE_FALSE(w.find_by_class("events_world").empty());
    const auto worldspawn = w.find_by_class("worldspawn");
    REQUIRE(w.entity(worldspawn.front())->number("safearea") == 1);
    const std::size_t before = cops_in(w);
    w.take_infobars();
    // A pedestrian saw a knife drawn (criminal 3): the Criminal_Violation
    // line, and a response due in 5 to 7.5 s.
    const sim::EntityId witness = w.find("pedestrian_male").front();
    const formats::Vec3 scene = player.feet();
    cops.witnessed(w, 3, witness, scene);
    REQUIRE(cops.due() >= w.time() + 5.0);
    CHECK(cops.due() <= w.time() + 7.5);
    CHECK(cops.due_level() == 3);
    CHECK_FALSE(w.take_infobars().empty());
    // A lesser act meanwhile changes nothing; a worse one raises it.
    cops.witnessed(w, 2, witness, scene);
    CHECK(cops.due_level() == 3);
    cops.witnessed(w, 4, witness, scene);
    CHECK(cops.due_level() == 4);
    w.advance(4.9);
    CHECK(cops_in(w) == before);
    w.advance(3.0);
    // Level 4: three cops, hating the player, sent to the scene.
    CHECK(cops.due() < 0);
    CHECK(cops_in(w) == before + 3);
    const auto spawned = cops.take_spawned();
    REQUIRE(spawned.size() == 3);
    for (const auto& s : spawned) {
        const sim::Entity* e = w.entity(s.cop);
        REQUIRE(e);
        CHECK(e->classname() == "npc_VCop");
        CHECK(std::string_view(e->value("player_reaction")).starts_with("D_HT"));
        CHECK(s.where[0] == scene[0]);
    }
    // Within the grace, another act of the same level brings nothing; a
    // higher one only the difference (level 6: five less three).
    cops.witnessed(w, 4, witness, scene);
    w.advance(8.0);
    CHECK(cops_in(w) == before + 3);
    cops.witnessed(w, 6, witness, scene);
    w.advance(8.0);
    CHECK(cops_in(w) == before + 5);
    CHECK(cops.take_spawned().size() == 2);
    // The grace over, a level 2 act brings its one.
    w.advance(31.0);
    cops.witnessed(w, 2, witness, scene);
    w.advance(8.0);
    CHECK(cops_in(w) == before + 6);
    // A cop sent to the scene runs there, heightened.
    game::NpcActions actions(gfs);
    game::NpcCombat combat(gfs);
    combat.reset(game::NavGraph::load(gfs, "sm_hub_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    const sim::EntityId cop = cops.take_spawned().front().cop;
    reactions.send(w, actions, cop, scene, 0.0f);
    CHECK(reactions.state(cop) == game::NpcReactions::State::Investigating);
    CHECK(reactions.alert_level(cop) == game::NpcReactions::kHeightened);
    CHECK(reactions.take_log().back().ends_with(" is sent to the scene"));
}

TEST_CASE("Cops integration: the pursuit mode's outputs and the heightened alert after it") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::CopResponse& cops = w.cops();
    // The map wires OnStartCopPursuitMode to unhide the backup cop timer and
    // OnEndCopPursuitMode to hide it again.
    REQUIRE(hidden(w, "backup_cop_timer"));
    using Mood = sim::SoundSchemes::Mood;
    CHECK(w.sound_schemes().mood() == Mood::Calm);
    cops.set_pursuing(w, 1);
    w.advance(0.1);
    CHECK_FALSE(hidden(w, "backup_cop_timer"));
    CHECK(cops.pursuing() == 1);
    CHECK_FALSE(cops.heightened());
    CHECK(w.sound_schemes().mood() == Mood::Combat); // The chase's music.
    cops.set_pursuing(w, 2);
    w.advance(0.1);
    CHECK_FALSE(hidden(w, "backup_cop_timer"));
    w.take_infobars();
    // The last cop gives up: the heightened alert, told, for 40 seconds.
    cops.set_pursuing(w, 0);
    w.advance(0.1);
    CHECK(hidden(w, "backup_cop_timer"));
    CHECK(cops.heightened());
    CHECK_FALSE(w.take_infobars().empty());
    CHECK(w.sound_schemes().mood() == Mood::Alert); // The alert's music.
    w.advance(39.0);
    CHECK(cops.heightened());
    w.advance(1.5);
    CHECK_FALSE(cops.heightened());
    CHECK_FALSE(w.take_infobars().empty());
    CHECK(w.sound_schemes().mood() == Mood::Calm);
    // Taken up again within the alert, the alert yields to the pursuit.
    cops.set_pursuing(w, 1);
    cops.set_pursuing(w, 0);
    CHECK(cops.heightened());
    cops.set_pursuing(w, 1);
    CHECK_FALSE(cops.heightened());
    // The hunters' pursuit is counted apart, with no alert of its own.
    cops.set_pursuing(w, 0);
    w.advance(45.0);
    CHECK_FALSE(cops.heightened());
    cops.set_hunting(w, 2);
    CHECK(cops.hunting() == 2);
    cops.set_hunting(w, 0);
    CHECK(cops.hunting() == 0);
    CHECK_FALSE(cops.heightened());
}

TEST_CASE("Cops integration: a wait area's cops come by the map's own hand; events_world's inputs") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    sim::CopResponse& cops = w.cops();
    const sim::EntityId events = w.find_by_class("events_world").front();
    const sim::EntityId witness = w.find("pedestrian_male").front();
    const std::size_t before = cops_in(w);
    // SetCopWaitArea and SetCopGrace, as the scripts call them.
    REQUIRE(w.fire_input(events, "SetCopWaitArea", "1", witness, witness));
    REQUIRE(w.fire_input(events, "SetCopGrace", "20", witness, witness));
    CHECK(w.entity(events)->number("copwaitarea") == 1);
    CHECK(w.entity(events)->number("copwaitgrace") == 20);
    cops.witnessed(w, 3, witness, player.feet());
    w.advance(8.0);
    CHECK(cops_in(w) == before); // Nothing made here: OnCopsOutside and OnCopsComing told the map.
    CHECK(cops.coming());
    // SetSafeArea 0 makes a combat area: no law.
    REQUIRE(w.fire_input(events, "SetSafeArea", "0", witness, witness));
    CHECK(w.entity(w.find_by_class("worldspawn").front())->number("safearea") == 0);
    cops.witnessed(w, 5, witness, player.feet());
    CHECK(cops.due() < 0);
    REQUIRE(w.fire_input(events, "SetSafeArea", "2", witness, witness));
    CHECK(w.entity(w.find_by_class("worldspawn").front())->number("safearea") == 2);
    REQUIRE(w.fire_input(events, "SetNosferatuTolerant", "1", witness, witness));
    CHECK(w.entity(w.find_by_class("worldspawn").front())->number("nosferatu_tolerrant") == 1);
    CHECK(w.fire_input(events, "AIEnable", "1", witness, witness));
    // PlayEndCredits, the file in quotes as sp_epilogue gives it.
    CHECK_FALSE(w.take_credits());
    REQUIRE(w.fire_input(events, "PlayEndCredits", "\"vdata/System/credits.txt\"", witness, witness));
    CHECK(w.take_credits() == "vdata/System/credits.txt");
    CHECK_FALSE(w.take_credits());
}

TEST_CASE("End credits integration: the epilogue's camera plays them") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_epilogue");
    sim::World& w = session.world();
    sim::Entity* camera = w.entity(w.find("explosion_cam_a").front());
    REQUIRE(camera);
    camera->fire_output(w, "OnReachedKeyframe", camera->id());
    w.advance(5.0); // It plays them 4 s after.
    const auto file = w.take_credits();
    REQUIRE(file);
    REQUIRE(gfs.read(*file));
}

TEST_CASE("Cops integration: the cops left waiting outside come along to the next map's landmark") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    sim::CopResponse& cops = w.cops();
    const sim::EntityId events = w.find_by_class("events_world").front();
    const sim::EntityId witness = w.find("pedestrian_male").front();
    // A level 3 crime answered in a cop wait area: its two cops wait outside
    // (m_nCopsOutside, vampire.dll 0x1017ee80).
    REQUIRE(w.fire_input(events, "SetCopWaitArea", "1", witness, witness));
    cops.witnessed(w, 3, witness, player.feet());
    w.advance(8.0);
    REQUIRE(cops.coming());
    CHECK(cops.outside() == 2);
    w.request_level_change("sm_pawnshop_1", "nowhere");
    auto change = w.take_level_change();
    REQUIRE(change);
    CHECK(change->cops_outside == 2);
    CHECK_FALSE(change->cops_pursuing);
    CHECK(change->cop_alert_left < 0);

    // The landmark the player comes in by is told (0x1017f170).
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"(
{ "classname" "worldspawn" "safearea" "1" }
{ "classname" "info_landmark" "targetname" "mark" "origin" "0 0 0"
  "OnEnterMapHere" ",,,0,-1,here()," "OnSpawnNoCopCars" ",,,0,-1,none()," "OnSpawnOneCopCar" ",,,0,-1,one(),"
  "OnSpawnTwoCopCars" ",,,0,-1,two()," "OnCopsInPursuit" ",,,0,-1,pursuit()," "OnHeightenedAlert" ",,,0,-1,alert()," }
)");
    bool alert = false;
    const auto arrive = [&](sim::LevelChange c) {
        sim::RecordingScriptHost scripts;
        sim::World to(bsp, &scripts);
        to.set_rules(&session.rules());
        to.start(false);
        c.landmark = "mark";
        to.arrive(c, *player.character());
        to.advance(0);
        alert = to.cops().heightened();
        std::string out;
        for (const auto& call : scripts.calls) {
            out += call.statement + ";";
        }
        return out;
    };
    // One car for one or two cops, two for three or four.
    CHECK(arrive(*change) == "here();one();");
    CHECK_FALSE(alert);
    change->cops_outside = 3;
    CHECK(arrive(*change) == "here();two();");
    change->cops_outside = 5; // More than two cars' worth: none, as the original's switch has it.
    CHECK(arrive(*change) == "here();none();");
    // Cops that chased, and the alert that was on: both told, the alert kept.
    change->cops_outside = 0;
    change->cops_pursuing = true;
    change->cop_alert_left = 12;
    CHECK(arrive(*change) == "here();none();pursuit();alert();");
    CHECK(alert);
}
