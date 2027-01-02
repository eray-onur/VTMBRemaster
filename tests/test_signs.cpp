#include "openbl/game/session.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/interesting_place.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/triggers.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/ui/menu_fade.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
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

TEST_CASE("Warehouse integration: use in the bomb site plants the astrolite over six seconds, then OnBombPlaced") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_warehouse_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    player.character()->items["item_g_astrolite"] = 1;
    const auto sites = w.find_by_class("trigger_bomb_site");
    REQUIRE(sites.size() == 1);
    const sim::EntityId site = sites.front();
    const auto timer_shown = [&] {
        for (const auto& t : sim::hud_timers(w)) {
            if (w.entity(t.id)->targetname() == "explosion_timer") {
                return t.shown;
            }
        }
        return false;
    };
    const formats::Vec3 nowhere{0, 0, 1}, ahead{1, 0, 0};
    // Outside it, use with nothing to use does nothing.
    CHECK(w.use(player.id(), player.eye(), nowhere) == sim::kNoEntity);
    // Standing in it (191 by 160 units about 112.5 560, from -63 to -22 up;
    // its middle is taken by crates): on its floor, where there is room.
    bool inside = false;
    for (float dx = -80; dx <= 80 && !inside; dx += 16) {
        for (float dy = -64; dy <= 64 && !inside; dy += 16) {
            inside = player.teleport(w, {112.5f + dx, 560.0f + dy, -63.0f}) && player.feet()[2] < -40.0f;
        }
    }
    REQUIRE(inside);
    w.update_touches();
    REQUIRE(w.bomb_site() == site);
    // Nothing aimed at, in the site: its icon (17, Use_Bomb).
    REQUIRE(w.use_icon(sim::kNoEntity));
    CHECK(w.use_icon(sim::kNoEntity)->material == "hud/context_icons/Use_Bomb");
    CHECK(w.use(player.id(), player.eye(), nowhere) == site);
    CHECK(w.planting() == site);
    w.advance(3.0);
    REQUIRE(w.progress_bar());
    CHECK(w.progress_bar()->flags == (sim::World::kBarExplosive | sim::World::kBarShown));
    CHECK(w.progress_bar()->percent == doctest::Approx(50).epsilon(0.05));
    // Use again stops it; begun again, the six seconds start over.
    CHECK(w.use(player.id(), player.eye(), ahead) == site);
    CHECK(w.planting() == sim::kNoEntity);
    CHECK(w.progress_bar()->flags == (sim::World::kBarExplosive | sim::World::kBarHidden));
    CHECK(w.use(player.id(), player.eye(), nowhere) == site);
    w.advance(5.5);
    CHECK(w.planting() == site);
    CHECK_FALSE(timer_shown());
    w.advance(1.0);
    CHECK(w.planting() == sim::kNoEntity);
    CHECK(w.progress_bar()->flags ==
          (sim::World::kBarExplosive | sim::World::kBarHidden | sim::World::kBarArmed));
    CHECK(w.bomb_site() == sim::kNoEntity);
    CHECK_FALSE(w.use_icon(sim::kNoEntity));
    CHECK(player.character()->items.count("item_g_astrolite") == 0);
    // The astrolite, 20 units ahead, can't be taken back; the timer runs.
    const auto bombs = w.find_by_class("item_g_astrolite");
    REQUIRE(bombs.size() == 1);
    const sim::Entity& bomb = *w.entity(bombs.front());
    const float dx = bomb.position()[0] - player.feet()[0], dy = bomb.position()[1] - player.feet()[1];
    CHECK(std::sqrt(dx * dx + dy * dy) == doctest::Approx(20.0f));
    CHECK_FALSE(w.entity(bombs.front())->can_use());
    w.advance(0.5);
    CHECK(timer_shown());
    // The site is spent.
    CHECK_FALSE(dynamic_cast<sim::Trigger*>(w.entity(site))->active());
}

TEST_CASE("Asylum integration: use on the dance floor dances; five minutes of it give a point of Humanity, once") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_asylum_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    const auto floors = w.find_by_class("trigger_electric_bugaloo");
    REQUIRE(floors.size() == 1);
    const sim::EntityId floor = floors.front();
    // The NPCs' dance spots (intersting_place, type Dance) the floor's
    // OnUseBegin and OnUseEnd swap.
    const auto spot_enabled = [&](std::string_view name) {
        const auto* place = dynamic_cast<const sim::InterestingPlace*>(w.entity(w.find(name).front()));
        REQUIRE(place);
        return place->enabled();
    };
    const auto stand = [&](double seconds) {
        for (double t = 0; t < seconds; t += 0.1) {
            player.move(w, {}, 0.1f);
            w.advance(0.1);
        }
    };
    const formats::Vec3 nowhere{0, 0, 1};
    CHECK(w.dance_floor() == sim::kNoEntity);
    // On it (60 by 52 units round -930 74, its foot at -273).
    REQUIRE(player.teleport(w, {-930.0f, 74.0f, -272.0f}));
    w.update_touches();
    REQUIRE(w.dance_floor() == floor);
    // Nothing aimed at, on the floor: the player's gender's dance icon.
    REQUIRE(w.use_icon(sim::kNoEntity));
    CHECK(w.use_icon(sim::kNoEntity)->material ==
          (player.character()->male() ? "hud/context_icons/dance_male" : "hud/context_icons/dance_female"));
    const int humanity = player.character()->current("Humanity");
    REQUIRE(humanity < 10);
    CHECK(w.use(player.id(), player.eye(), nowhere) == floor);
    CHECK(w.dancing() == floor);
    w.advance(0.1);
    CHECK(spot_enabled("dance_spot_player"));
    CHECK_FALSE(spot_enabled("dance_spot"));
    // Use again stops it; the five minutes start over with the next dance.
    stand(200.0);
    CHECK(w.use(player.id(), player.eye(), nowhere) == floor);
    CHECK(w.dancing() == sim::kNoEntity);
    w.advance(0.1);
    CHECK_FALSE(spot_enabled("dance_spot_player"));
    CHECK(spot_enabled("dance_spot"));
    CHECK(w.use(player.id(), player.eye(), nowhere) == floor);
    stand(200.0);
    CHECK(player.character()->current("Humanity") == humanity);
    stand(101.0);
    CHECK(w.dancing() == floor);
    CHECK(player.character()->current("Humanity") > humanity);
    const int rewarded = player.character()->current("Humanity");
    // Once ever: another five minutes give nothing more.
    CHECK(w.use(player.id(), player.eye(), nowhere) == floor);
    CHECK(w.use(player.id(), player.eye(), nowhere) == floor);
    stand(301.0);
    CHECK(player.character()->current("Humanity") == rewarded);
    // Disabled, it stops touching the player: the dance ends.
    w.fire_input(floor, "Disable", "", sim::kNoEntity, sim::kNoEntity);
    stand(0.2);
    CHECK(w.dancing() == sim::kNoEntity);
    CHECK(w.dance_floor() == sim::kNoEntity);
    CHECK_FALSE(w.use_icon(sim::kNoEntity));
    CHECK(w.use(player.id(), player.eye(), nowhere) == sim::kNoEntity);
    // Enabled again, then leaving the floor ends a dance too.
    w.fire_input(floor, "Enable", "", sim::kNoEntity, sim::kNoEntity);
    stand(0.2);
    REQUIRE(w.dance_floor() == floor);
    CHECK(w.use(player.id(), player.eye(), nowhere) == floor);
    REQUIRE(player.teleport(w, {-930.0f, 200.0f, -272.0f}));
    w.update_touches();
    CHECK(w.dance_floor() == sim::kNoEntity);
    CHECK(w.dancing() == sim::kNoEntity);
    // Saved on the floor and loaded: it is the player's still, and it has
    // not forgotten the point it gave.
    REQUIRE(player.teleport(w, {-930.0f, 74.0f, -272.0f}));
    w.update_touches();
    REQUIRE(w.dance_floor() == floor);
    session.load_game(session.save_game({0, 0}, "Asylum"));
    sim::World& v = session.world();
    sim::Player& again = *v.player();
    const auto on = [&](double seconds) {
        for (double t = 0; t < seconds; t += 0.1) {
            again.move(v, {}, 0.1f);
            v.advance(0.1);
        }
    };
    on(0.2);
    CHECK(v.dance_floor() == floor);
    CHECK(v.use(again.id(), again.eye(), nowhere) == floor);
    on(301.0);
    CHECK(v.dancing() == floor);
    CHECK(again.character()->current("Humanity") == rewarded);
}

TEST_CASE("Red Dragon integration: the elevator door's !player,Holster asks the game to put the weapon away, once") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("ch_dragon_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    player.take_holster_request();
    // dragonelevatordr2a's OnOpen sends it.
    const sim::EntityId door = w.find("dragonelevatordr2a").front();
    w.fire_input(door, "Open", "", player.id(), sim::kNoEntity);
    w.advance(0.5);
    CHECK(player.take_holster_request());
    CHECK_FALSE(player.take_holster_request());
}

TEST_CASE("The menu's fades: two seconds out of the dark, two back into it, and what was picked is done once, in the dark") {
    ui::MenuFade fade;
    CHECK(fade.level() == 1.0f); // Until it opens: there at once.
    CHECK_FALSE(fade.update(0.1f));
    fade.open(ui::MenuFade::kSeconds);
    CHECK(fade.level() == 0.0f);
    CHECK_FALSE(fade.update(0.0f)); // Dark, but coming.
    CHECK_FALSE(fade.update(1.0f));
    CHECK(fade.level() == doctest::Approx(0.5f));
    CHECK_FALSE(fade.update(1.5f));
    CHECK(fade.level() == 1.0f);
    fade.leave(ui::MenuFade::kSeconds);
    CHECK_FALSE(fade.update(1.9f));
    CHECK(fade.update(0.2f));
    CHECK(fade.level() == 0.0f);
    CHECK_FALSE(fade.update(0.1f)); // Once.
    // Picked as it comes up: back from where it is.
    fade.open(ui::MenuFade::kSeconds);
    CHECK_FALSE(fade.update(0.5f));
    fade.leave(ui::MenuFade::kSeconds);
    CHECK(fade.update(0.6f));
    // Picked before it has come up at all: done at the next frame.
    fade.open(ui::MenuFade::kSeconds);
    fade.leave(ui::MenuFade::kSeconds);
    CHECK(fade.update(0.01f));
}
