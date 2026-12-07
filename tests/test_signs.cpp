#include "openbl/game/session.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/triggers.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <string>

using namespace openbl;

TEST_CASE("Tutorial integration: a game_sign opens its window, pauses, and chains the next on OnUseEnd") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& w = session.world();
    w.take_sign_requests();
    // popup_35 (tutorial_popup_tireiron1.txt, spawnflags 5, pause 1): its
    // OnUseEnd opens popup_56. Its OnUseBegin is watched through a trigger
    // that starts disabled.
    const sim::EntityId popup = w.find("popup_35").front();
    const sim::EntityId next = w.find("popup_56").front();
    const sim::EntityId seen = w.find("trig_popup_tireiron").front();
    auto* trigger = dynamic_cast<sim::Trigger*>(w.entity(seen));
    REQUIRE(trigger);
    REQUIRE_FALSE(trigger->active());
    w.fire_input(popup, "AddOutput", "OnUseBegin trig_popup_tireiron:Enable::0:-1", sim::kNoEntity, sim::kNoEntity);
    w.advance(0.05);
    w.fire_input(popup, "OpenWindow", "", sim::kNoEntity, sim::kNoEntity);
    w.advance(0.05);
    auto requests = w.take_sign_requests();
    REQUIRE(requests.size() == 1);
    CHECK(requests[0].show);
    CHECK(requests[0].sign == popup);
    CHECK(requests[0].file == "vdata/Signs/tutorial_popup_tireiron1.txt");
    CHECK(requests[0].pause);
    CHECK(requests[0].fade == doctest::Approx(0.5f));
    // Spawnflag 1 (5 = 1 + 4): attack closes it from fade_in + 2 s.
    REQUIRE(requests[0].close_on_attack_after);
    CHECK(*requests[0].close_on_attack_after == doctest::Approx(2.5f));
    CHECK_FALSE(requests[0].close_on_press);
    CHECK(w.sign_in_use() == popup);
    w.advance(0.05);
    CHECK(trigger->active());

    // Closed (the window clicked away): OnUseEnd, the window fades out, the
    // sign stays (spawnflag 4), and popup_56 opens.
    w.stop_sign_use();
    CHECK(w.sign_in_use() == sim::kNoEntity);
    requests = w.take_sign_requests();
    REQUIRE(requests.size() == 1);
    CHECK_FALSE(requests[0].show);
    CHECK(requests[0].sign == popup);
    CHECK(requests[0].fade == doctest::Approx(0.5f));
    CHECK_FALSE(w.entity(popup)->removed());
    w.advance(0.05);
    requests = w.take_sign_requests();
    REQUIRE(requests.size() == 1);
    CHECK(requests[0].show);
    CHECK(requests[0].sign == next);
    CHECK(w.sign_in_use() == next);

    // CloseWindow on a sign the player is not reading does nothing; on the
    // one read, it ends the use.
    w.fire_input(popup, "CloseWindow", "", sim::kNoEntity, sim::kNoEntity);
    w.advance(0.05);
    CHECK(w.sign_in_use() == next);
    w.fire_input(next, "CloseWindow", "", sim::kNoEntity, sim::kNoEntity);
    w.advance(0.05);
    CHECK(w.sign_in_use() == sim::kNoEntity);

    // OpenWindow while another is read closes that one first (and here
    // popup_35's OnUseEnd opens popup_56 once more after).
    w.take_sign_requests();
    w.fire_input(popup, "OpenWindow", "", sim::kNoEntity, sim::kNoEntity);
    w.advance(0.01);
    w.fire_input(next, "ChangeFile", "vdata/signs/death.txt", sim::kNoEntity, sim::kNoEntity);
    w.fire_input(next, "OpenWindow", "", sim::kNoEntity, sim::kNoEntity);
    w.advance(0.01);
    requests = w.take_sign_requests();
    REQUIRE(requests.size() >= 3);
    CHECK(requests[0].sign == popup);
    CHECK(requests[0].show);
    CHECK(requests[1].sign == popup);
    CHECK_FALSE(requests[1].show);
    CHECK(requests[2].sign == next);
    CHECK(requests[2].show);
    CHECK(requests[2].file == "vdata/signs/death.txt");
    CHECK(requests.back().sign == next);
    CHECK(w.sign_in_use() == next);
}

TEST_CASE("Signs integration: a game_sign without spawnflag 4 is gone once read; spawnflag 1 closes on attack") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_pawnshop_1");
    sim::World& w = session.world();
    // start_game_popup: spawnflags 1, fades 0.5.
    const sim::EntityId popup = w.find("start_game_popup").front();
    w.take_sign_requests();
    w.fire_input(popup, "OpenWindow", "", sim::kNoEntity, sim::kNoEntity);
    w.advance(0.05);
    const auto requests = w.take_sign_requests();
    REQUIRE(requests.size() == 1);
    REQUIRE(requests[0].close_on_attack_after);
    CHECK(*requests[0].close_on_attack_after == doctest::Approx(2.5f));
    w.stop_sign_use();
    CHECK((w.entity(popup) == nullptr || w.entity(popup)->removed()));
}

TEST_CASE("Signs integration: a newspaper prop_sign shows the story's paper and fires OnReadBegin") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::EntityId paper = sim::kNoEntity;
    for (const sim::EntityId id : w.find_by_class("prop_sign")) {
        if (w.entity(id)->value("definition_file") == "vdata/Signs/Newspaper_ALL.txt") {
            paper = id;
        }
    }
    REQUIRE(paper != sim::kNoEntity);
    // Newspaper_ALL.txt picks by G.Story_State: 0 to 4, the serial killer's.
    REQUIRE(session.scripts().eval("G.Story_State") == "0");
    w.take_sign_requests();
    sim::Entity* e = w.entity(paper);
    CHECK(e->can_use());
    REQUIRE(e->use(w, w.player()->id()));
    auto requests = w.take_sign_requests();
    REQUIRE(requests.size() == 1);
    CHECK(requests[0].show);
    CHECK(requests[0].file == "vdata/signs/Newspaper_Serial_Killer.txt");
    CHECK_FALSE(requests[0].pause);
    CHECK(requests[0].close_on_press);
    CHECK(w.sign_in_use() == paper);
    w.stop_sign_use();
    requests = w.take_sign_requests();
    REQUIRE(requests.size() == 1);
    CHECK_FALSE(requests[0].show);
    CHECK_FALSE(w.entity(paper)->removed()); // A prop_sign stays.
}

TEST_CASE("Tutorial integration: the lockpicks' camera shot gives the camera back as it ends, then opens popup_9") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& w = session.world();
    w.advance(0.1);
    w.stop_sign_use(); // popup_1, the map's first.
    w.advance(0.1);
    while (w.sign_in_use() != sim::kNoEntity) {
        w.stop_sign_use();
        w.advance(0.1);
    }
    w.take_sign_requests();
    // trigger_3 plays focusc1 as the camera's target and trackc1 as its place.
    w.fire_input(w.find("focusc1").front(), "PlayAsCameraTarget", "", sim::kNoEntity, sim::kNoEntity);
    w.fire_input(w.find("trackc1").front(), "PlayAsCameraPosition", "", sim::kNoEntity, sim::kNoEntity);
    const sim::EntityId popup = w.find("popup_9").front();
    w.advance(0.5);
    CHECK(w.camera_override().has_value());
    // focusc1, the target track, is not held at its end (trackc1 is): its
    // end gives the camera back (0x100cc98c), and popup_9 opens 0.5 s on.
    // (The map's RestoreCameraToPlayerControl to focusc1 does nothing: it
    // is not the position track.)
    for (double t = 0; t < 10 && w.sign_in_use() != popup; t += 0.05) {
        w.advance(0.05);
    }
    REQUIRE(w.sign_in_use() == popup);
    CHECK_FALSE(w.camera_override().has_value());
    CHECK(w.entity(w.find("lockpicks_brush").front())->hidden());
}
