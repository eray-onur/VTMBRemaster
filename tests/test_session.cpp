#include "character_rules.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/pickle.hpp"
#include "openbl/formats/sav.hpp"
#include "openbl/formats/save_state.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/formats/vpk.hpp"
#include "openbl/game/options.hpp"
#include "openbl/game/saves.hpp"
#include "openbl/game/wizard.hpp"
#include "openbl/game/session.hpp"
#include "openbl/game/travel.hpp"
#include "openbl/game/wall_cover.hpp"
#include "openbl/render/model_lod.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/scene.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <iostream>
#include <map>
#include <set>

using namespace openbl;
using namespace openbl::sim;

namespace {

formats::BspFile map_from(std::string_view entities) {
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(entities);
    return bsp;
}

} // namespace

TEST_CASE("Level changes: the trigger, the landmark offset, arriving, revisiting") {
    const Rules rules = test::character_rules();
    const auto from_bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "110 20 0" }
{ "classname" "info_landmark" "targetname" "door" "origin" "100 0 0" }
{ "classname" "trigger_changelevel" "targetname" "exit" "map" "next_map" "landmark" "door" "spawnflags" "2"
  "OnChangeLevel" ",,,0,-1,G.Left = 1," }
{ "classname" "trigger_changelevel" "targetname" "hidden_exit" "map" "next_map" "landmark" "door" "StartHidden" "1" }
)");
    const auto to_bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_landmark" "targetname" "door" "origin" "500 0 64" }
{ "classname" "logic_auto" "OnMapLoad" ",,,0,-1,loaded()," }
{ "classname" "logic_auto" "spawnflags" "1" "OnMapLoad" ",,,0,-1,first_load()," }
)");
    RecordingScriptHost scripts;
    World from(from_bsp, &scripts);
    from.set_rules(&rules);
    from.set_player_character(Character::from_template(rules, "Player_Malkavian", 1));
    from.start();
    Player& player = from.spawn_player();
    player.character()->money = 77;

    // Not touched (spawnflag 2), nor used: fired, by a door opening (ChangeNow).
    Entity& exit = *from.entity(from.find("exit").front());
    CHECK_FALSE(exit.can_use());
    CHECK_FALSE(exit.use(from, player.id()));
    CHECK_FALSE(from.take_level_change());
    CHECK(from.fire_input(exit.id(), "ChangeNow", {}, player.id(), kNoEntity));
    const auto change = from.take_level_change();
    REQUIRE(change);
    CHECK(change->map == "next_map");
    CHECK(change->landmark == "door");
    CHECK(change->offset[0] == doctest::Approx(10));
    CHECK(change->offset[1] == doctest::Approx(20));
    CHECK_FALSE(from.take_level_change());
    from.advance(0);
    REQUIRE(scripts.calls.size() == 1);
    CHECK(scripts.calls[0].statement == "G.Left = 1"); // OnChangeLevel.

    // Arriving: at the landmark plus the offset, with the character.
    World to(to_bsp, &scripts);
    to.set_rules(&rules);
    to.start(false);
    Player& arrived = to.arrive(*change, *player.character());
    CHECK(arrived.feet()[0] == doctest::Approx(510));
    CHECK(arrived.feet()[1] == doctest::Approx(20));
    CHECK(arrived.feet()[2] == doctest::Approx(64 + change->offset[2]));
    CHECK(arrived.character()->money == 77);
    CHECK(arrived.character()->current("Clan") == 4);
    CHECK_FALSE(arrived.crouched());
    to.advance(0);
    CHECK(scripts.calls.size() == 3); // loaded() and first_load().

    // Coming back: OnMapLoad fires again, but not from the logic_auto that
    // removed itself.
    to.revisit();
    to.advance(0);
    REQUIRE(scripts.calls.size() == 4);
    CHECK(scripts.calls[3].statement == "loaded()");

    // The ChangeLevel input, and a landmark named instead (scripts' ChangeMap).
    from.queue_input("exit", "ChangeLevel", "elsewhere", 0, kNoEntity, kNoEntity);
    from.advance(0);
    const auto scripted = from.take_level_change();
    REQUIRE(scripted);
    CHECK(scripted->landmark == "elsewhere");
}

TEST_CASE("Level changes: nobody acts before who speaks to the player as they arrive has spoken") {
    // Ming Xiao by Hallowbrook's door (la_hub_1), three seconds on.
    const Rules rules = test::character_rules();
    std::vector<std::unique_ptr<formats::BspFile>> maps; // The worlds keep to them.
    const auto arrive = [&](const char* delay, const char* hates) {
        maps.push_back(std::make_unique<formats::BspFile>(map_from(std::string(R"(
{ "classname" "worldspawn" }
{ "classname" "info_landmark" "targetname" "door" "origin" "0 0 0" "OnEnterMapHere" "ming,StartPlayerDialog,,)") +
                                                  delay + R"(,-1,," }
{ "classname" "npc_VHumanCombatant" "targetname" "ming" "origin" "100 0 0" "dialogname" "dlg/ming.dlg" "player_reaction" ")" +
                                                  hates + R"(" }
)")));
        auto w = std::make_unique<World>(*maps.back());
        w->set_rules(&rules);
        w->start(false);
        LevelChange c;
        c.landmark = "door";
        w->arrive(c, Character::from_template(rules, "Player_Malkavian", 1));
        return w;
    };
    const auto w = arrive("3", "D_NU 0");
    CHECK(w->awaits_talk());
    w->advance(2.9);
    CHECK(w->awaits_talk());
    w->advance(0.2);
    CHECK(w->take_dialogue_request());
    w->advance(1.0);
    CHECK_FALSE(w->awaits_talk());
    // Hurt meanwhile, the player is let go; one who will not speak, or only
    // much later, holds nobody.
    const auto hurt = arrive("3", "D_NU 0");
    Character& me = *hurt->player()->character();
    me.set("Health", me.current("Health") + 5);
    CHECK_FALSE(hurt->awaits_talk());
    CHECK_FALSE(arrive("3", "D_HT 5")->awaits_talk());
    CHECK_FALSE(arrive("9", "D_NU 0")->awaits_talk());
}

TEST_CASE("Level changes: a session walks out of the White Cloud and back") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    std::string out;
    game::Session session(fs, {"Malkavian", true, [&](std::string_view text) { out += text; }, {}});
    session.start("ch_cloud_1");
    CHECK(session.map() == "ch_cloud_1");
    session.world().player()->character()->money = 123;
    session.world().player()->notarget = true; // The cheats go along.
    // Something to find again on the way back: an entity killed before leaving.
    const auto doomed = session.world().find_by_class("prop_*");
    REQUIRE_FALSE(doomed.empty());
    session.world().remove(doomed.front());

    session.world().queue_input("trig_cloud", "ChangeLevel", "", 0, kNoEntity, kNoEntity);
    CHECK_FALSE(session.world().take_autosave()); // The first map asks for none.
    CHECK(session.advance(0.1));
    CHECK(session.map() == "ch_hub_1");
    CHECK(session.world().take_autosave()); // Arriving asks for an autosave, once.
    CHECK_FALSE(session.advance(0.1));
    CHECK_FALSE(session.world().take_autosave());
    CHECK(out.find("*** In Chinatown ***") != std::string::npos); // The hub's start-up scripts ran.
    const Player* player = session.world().player();
    REQUIRE(player);
    CHECK(player->character()->money == 123);
    CHECK(player->notarget);
    CHECK(player->character()->current("Clan") == 4);
    // Beside the hub's whitecloud landmark.
    const auto mark = session.world().landmark("whitecloud");
    REQUIRE(mark);
    const auto feet = player->feet();
    CHECK(std::hypot(feet[0] - (*mark)[0], feet[1] - (*mark)[1]) < 256.0f);

    // Back in through the hub's door to the White Cloud: the same world, as it was left.
    std::string back;
    for (EntityId id : session.world().find_by_class("trigger_changelevel")) {
        if (formats::iequals(session.world().entity(id)->value("map"), "ch_cloud_1")) {
            back = session.world().entity(id)->targetname();
        }
    }
    REQUIRE_FALSE(back.empty());
    session.world().queue_input(back, "ChangeLevel", "", 0, kNoEntity, kNoEntity);
    CHECK(session.advance(0.1));
    CHECK(session.map() == "ch_cloud_1");
    CHECK(session.maps_visited() == 2);
    CHECK(session.level_changes() == 2);
    CHECK(session.world().entity(doomed.front())->removed());
    CHECK(session.world().player()->character()->money == 123);
}

TEST_CASE("An ending's map starts over each time it is entered: no scene of another ending goes on there") {
    CHECK(game::starts_over("sp_endsequences_a"));
    CHECK(game::starts_over("maps/SP_Endsequences_B.bsp"));
    CHECK(game::starts_over("sp_epilogue"));
    CHECK_FALSE(game::starts_over("la_ventruetower_3"));
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sp_endsequences_b");
    const auto playing = [&](std::string_view scene) {
        sim::World& w = session.world();
        for (sim::EntityId id = 0; id < w.entity_count(); ++id) {
            const auto* s = dynamic_cast<const sim::SceneEntity*>(w.entity(id));
            if (s && !s->removed() && s->playing() && s->targetname().starts_with(scene)) {
                return true;
            }
        }
        return false;
    };
    const auto run = [&](double seconds) {
        for (double t = 0; t < seconds; t += 0.05) {
            session.advance(0.05);
        }
    };
    // The Camarilla's ending under way (the prince's talk starts it), and
    // the map entered again for the Kuei-jin's, by the console and by a door.
    for (const bool door : {false, true}) {
        CAPTURE(door);
        run(0.5);
        session.scripts().exec("__main__.G.Story_State=110");
        const auto start = session.world().find("Start_Prince_Beatdown");
        REQUIRE(start.size() == 1);
        session.world().fire_input(start[0], "Trigger", "", sim::kNoEntity, sim::kNoEntity);
        run(2.0);
        REQUIRE(playing("camarilla_part1"));
        session.scripts().exec("__main__.G.Story_State=100");
        if (door) {
            session.world().request_level_change("sp_endsequences_b", {});
            REQUIRE(session.change_level());
        } else {
            REQUIRE(session.travel("sp_endsequences_b"));
        }
        run(2.0);
        CHECK(playing("KueiJin_Part1"));
        CHECK_FALSE(playing("camarilla_part1"));
    }
}

TEST_CASE("The endings: the prince's monologue is heard in the Camarilla's only") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    // Regent_monologue: hidden, a one-shot, not marked silent. The Kuei-jin's
    // ending (100) never names it; the Camarilla's second part plays it.
    for (const bool camarilla : {false, true}) {
        CAPTURE(camarilla);
        game::Session session(fs, {});
        session.start("sp_endsequences_b");
        const auto heard = [&] {
            for (const auto& [id, s] : session.world().sounds()) {
                if (s.path.find("line1021_col_e") != std::string::npos) {
                    return true;
                }
            }
            return false;
        };
        session.advance(0.05);
        CHECK_FALSE(heard());
        session.scripts().exec(camarilla ? "__main__.G.Story_State=110" : "__main__.G.Story_State=100");
        if (camarilla) {
            const auto start = session.world().find("Start_Camarilla_Part_2");
            REQUIRE(start.size() == 1);
            session.world().fire_input(start[0], "Trigger", "", sim::kNoEntity, sim::kNoEntity);
        }
        bool ever = false;
        for (double t = 0; t < 5.0; t += 0.05) {
            session.advance(0.05);
            ever = ever || heard();
        }
        CHECK(ever == camarilla);
    }
}

TEST_CASE("The console's map: the game goes on in the map named, nothing lost") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Malkavian", true, [](std::string_view) {}, {}});
    session.start("ch_cloud_1");
    session.advance(0.1);
    // (The frenzy adds to it while it lasts.)
    const int strength = session.world().player()->character()->current("Strength");
    {
        sim::Player& p = *session.world().player();
        sim::Character& c = *p.character();
        c.money = 321;
        c.items["item_w_katana"] = 1;
        c.ammo["item_w_glock_17c"] = 40;
        c.set("Health", 30);
        c.hands.melee = "item_w_katana";
        REQUIRE(p.set_quest(session.world(), session.rules().quests.front().title, 1));
        p.god = p.buddha = p.notarget = true;
        REQUIRE(p.set_noclip(session.world(), true));
        session.scripts().exec("__main__.G.Story_State = 42");
        // In the midst of things: a scene's hold, a frenzy.
        p.immobile = true;
        REQUIRE(session.world().frenzy().trigger(session.world()));
    }
    const auto doomed = session.world().find_by_class("prop_*");
    REQUIRE_FALSE(doomed.empty());
    session.world().remove(doomed.front());

    const auto kept = [&] {
        const sim::Player& p = *session.world().player();
        const sim::Character& c = *p.character();
        CHECK(c.money == 321);
        CHECK(c.items.at("item_w_katana") == 1);
        CHECK(c.ammo.at("item_w_glock_17c") == 40);
        CHECK(c.current("Health") == 30);
        CHECK(c.current("Clan") == 4);
        CHECK(c.current("Strength") == strength);
        CHECK(c.hands.melee == "item_w_katana");
        CHECK(p.quest_state(session.rules().quests.front().title) == 1);
        CHECK(p.god);
        CHECK(p.buddha);
        CHECK(p.notarget);
        CHECK(p.noclip());
        CHECK_FALSE(p.immobile);
        CHECK_FALSE(session.world().frenzy().frenzying());
        CHECK(session.scripts().eval("G.Story_State") == "42");
    };
    const auto at_start = [&] {
        const auto starts = session.world().find_by_class("info_player_start");
        REQUIRE_FALSE(starts.empty());
        const auto at = session.world().entity(starts.front())->origin();
        const auto feet = session.world().player()->feet();
        CHECK(std::hypot(feet[0] - at[0], feet[1] - at[1]) < 40.0f);
    };
    CHECK_FALSE(session.travel("no_such_map"));
    CHECK(session.map() == "ch_cloud_1");
    CHECK(session.travel("maps/CH_HUB_1.bsp"));
    CHECK(session.map() == "ch_hub_1");
    CHECK_FALSE(session.world().new_game());
    CHECK_FALSE(session.world().take_autosave()); // None is asked for.
    kept();
    at_start();

    // Back: the map as it was left, the player at its start.
    CHECK(session.travel("ch_cloud_1"));
    CHECK(session.maps_visited() == 2);
    CHECK(session.world().entity(doomed.front())->removed());
    kept();
    at_start();

    // Anew, the map one is in: only it starts over.
    CHECK(session.travel("ch_cloud_1", true));
    CHECK(session.maps_visited() == 2);
    CHECK_FALSE(session.world().entity(doomed.front())->removed());
    kept();
    at_start();
    session.advance(0.1);
    CHECK(session.map() == "ch_cloud_1");

    // The dead get up.
    sim::Player& p = *session.world().player();
    p.god = p.buddha = false;
    REQUIRE(p.kill(session.world()));
    CHECK(session.travel("ch_hub_1"));
    CHECK_FALSE(session.world().player()->dead());
    CHECK(sim::hit_points(*session.world().player()->character()) ==
          session.world().player()->character()->max_health());
    CHECK(session.world().player()->character()->money == 321);

    // To a map a loaded save has, not entered since: as it was left, or anew.
    REQUIRE(session.travel("ch_cloud_1"));
    session.world().remove(doomed.front());
    REQUIRE(session.travel("ch_hub_1"));
    const std::string saved = session.save_game({0.0f, 0.0f}, "Travel");
    for (const bool anew : {false, true}) {
        CAPTURE(anew);
        session.load_game(saved);
        CHECK(session.maps_visited() == 2);
        CHECK(session.travel("ch_cloud_1", anew));
        CHECK(session.map() == "ch_cloud_1");
        CHECK(session.maps_visited() == 2);
        CHECK(session.world().entity(doomed.front())->removed() == !anew);
        CHECK(session.world().player()->character()->money == 321);
        CHECK(session.scripts().eval("G.Story_State") == "42");
        session.advance(0.1);
        CHECK(session.travel("ch_hub_1"));
        CHECK(session.map() == "ch_hub_1");
    }
}

TEST_CASE("Level scripts: a map's own _patch function runs as it is entered and as it is loaded") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    std::string out;
    game::Session session(fs, {"Malkavian", true, [&](std::string_view text) { out += text; }, {}});
    session.start("hw_warrens_5"); // warrens.py's hw_warrens_5_patch, the one vanilla has.
    CHECK(session.scripts().eval("G.patch_hw_warrens_5") == "1");
    REQUIRE(session.scripts().exec("G.patch_hw_warrens_5 = 0"));
    const std::string saved = session.save_game({0, 0}, "warrens");
    session.load_game(saved);
    CHECK(session.scripts().eval("G.patch_hw_warrens_5") == "1");
    out.clear();
    session.start("ch_cloud_1"); // None: nothing said of it.
    CHECK(out.find("_patch") == std::string::npos);
}

TEST_CASE("OpenBL saves: a game saved in one map and loaded, with the map left before") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    std::string text;
    EntityId doomed = kNoEntity, made = kNoEntity, door = kNoEntity;
    {
        game::Session session(fs, {"Malkavian", true, [](std::string_view) {}, {}});
        session.start("ch_cloud_1");
        Character& c = *session.world().player()->character();
        c.money = 123;
        c.set("Experience", 9);
        c.experience_hundredths = 42;
        c.quests["Arthur Knox"] = 2;
        // Auspex on (the Malkavian's Wits +1), selected.
        REQUIRE(activate_discipline(c, "Auspex") == Activation::Activated);
        c.selected_discipline = "Auspex";
        c.hands.now = {2, "item_w_glock_17c"};
        c.hands.last = {1, "item_w_katana"};
        c.hands.melee = "item_w_katana";
        c.hands.before = Character::InHand{2, "item_w_thirtyeight"};
        c.hands.melee_before = "item_w_knife";
        // G, with what a file must escape.
        CHECK(session.scripts().exec("G.Story_State = 7\nG.Odd = 'a \"q\" \\\\ {b}%\\n'\nG.Pairs = [1, (2, 'x')]"));
        // An entity killed, one created, a door opened.
        doomed = session.world().find_by_class("prop_*").front();
        session.world().remove(doomed);
        made = session.world().create({{"classname", "info_target"}, {"targetname", "made_here"}});
        session.world().spawn(made);
        const auto doors = session.world().find_by_class("func_door_rotating");
        REQUIRE_FALSE(doors.empty());
        door = doors.front();
        session.world().fire_input(door, "Open", "", kNoEntity, kNoEntity);
        session.advance(0.1); // Opening (fully open, it takes the player out: ChangeNow).
        REQUIRE(session.map() == "ch_cloud_1");
        REQUIRE(session.world().entity(door)->motion());
        // Out to the hub, and saved there.
        session.world().queue_input("trig_cloud", "ChangeLevel", "", 0, kNoEntity, kNoEntity);
        REQUIRE(session.advance(0.1));
        REQUIRE(session.map() == "ch_hub_1");
        text = session.save_game({-10.0f, 33.0f}, "In Chinatown");
    }
    CHECK(text.starts_with("\"OpenBLSave\""));

    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    const auto view = session.load_game(text);
    CHECK(view[0] == -10.0f);
    CHECK(view[1] == 33.0f);
    CHECK(session.map() == "ch_hub_1");
    CHECK(session.maps_visited() == 2);
    const Character& c = *session.world().player()->character();
    CHECK(c.current("Clan") == 4); // The save's Malkavian, not the session's Brujah.
    CHECK(c.money == 123);
    CHECK(c.current("Experience") == 9);
    CHECK(c.experience_hundredths == 42);
    CHECK(c.quests.at("Arthur Knox") == 2);
    CHECK(c.current("Active_Auspex") == 1);
    CHECK(c.selected_discipline == "Auspex");
    // The hands, through the level change and the save.
    CHECK(c.hands.now.kind == 2);
    CHECK(c.hands.now.item == "item_w_glock_17c");
    CHECK(c.hands.last.kind == 1);
    CHECK(c.hands.last.item == "item_w_katana");
    CHECK(c.hands.melee == "item_w_katana");
    REQUIRE(c.hands.before);
    CHECK(c.hands.before->kind == 2);
    CHECK(c.hands.before->item == "item_w_thirtyeight");
    CHECK(c.hands.melee_before == "item_w_knife");
    const int wits = c.stat("Wits")->base;
    CHECK(c.current("Wits") == wits + 1);
    REQUIRE(active_disciplines(c).size() == 1);
    CHECK(active_disciplines(c)[0].remaining == doctest::Approx(20 - 0.2).epsilon(0.01)); // 20 s, 0.2 s gone.
    CHECK(session.scripts().eval("G.Story_State") == "7");
    CHECK(session.scripts().test("G.Odd == 'a \"q\" \\\\ {b}%\\n'") == true);
    CHECK(session.scripts().test("G.Pairs == [1, (2, 'x')]") == true);
    CHECK(session.scripts().eval("G.NeverSet") == "0");

    // The White Cloud waits as the save has it, and goes into the next save so.
    const auto cloud = [](const std::string& save) {
        const auto root = formats::read_state_tree(save);
        REQUIRE(root);
        const formats::KvNode* maps = formats::block_of(*root, "maps");
        REQUIRE(maps);
        REQUIRE(maps->children.size() == 2);
        CHECK(maps->children[0].key == "ch_cloud_1");
        CHECK(maps->children[1].key == "ch_hub_1");
        return formats::write_state_tree(maps->children[0]);
    };
    const std::string again = session.save_game({0.0f, 0.0f}, "Again");
    CHECK(cloud(again) == cloud(text));
    session.load_game(again);

    // Back into the White Cloud: as it was left, the scripts' G as it is by now.
    CHECK(session.scripts().exec("G.Story_State = 8"));
    std::string back;
    for (EntityId id : session.world().find_by_class("trigger_changelevel")) {
        if (formats::iequals(session.world().entity(id)->value("map"), "ch_cloud_1")) {
            back = session.world().entity(id)->targetname();
        }
    }
    REQUIRE_FALSE(back.empty());
    session.world().queue_input(back, "ChangeLevel", "", 0, kNoEntity, kNoEntity);
    REQUIRE(session.advance(0.1));
    CHECK(session.map() == "ch_cloud_1");
    CHECK(session.maps_visited() == 2);
    CHECK(session.world().entity(doomed)->removed());
    REQUIRE(session.world().entity(made));
    CHECK(session.world().entity(made)->targetname() == "made_here");
    CHECK(session.world().find_by_name("made_here") == std::vector<EntityId>{made});
    CHECK(session.world().entity(door)->motion());
    CHECK(session.world().player()->character()->money == 123);
    CHECK(session.scripts().eval("G.Story_State") == "8");
    CHECK(session.scripts().test("G.Pairs == [1, (2, 'x')]") == true);
    // In the next save as it is now, in its place.
    (void)cloud(session.save_game({0.0f, 0.0f}, "Back"));
}

TEST_CASE("Travel: the cab's map, what it offers, and the ride") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("ch_hub_1");
    // The cab driver's line: what G opens is offered (Downtown, bit 6; Hollywood, bit 2).
    REQUIRE(session.scripts().exec("G.Downtown_Open = 1\nG.Hollywood_Open = 1\nFindPlayer().WorldMap(0)\n"));
    auto request = session.world().take_map_screen_request();
    REQUIRE(request);
    CHECK_FALSE(request->sewer);
    CHECK(session.scripts().flag_set("Downtown_Open"));
    CHECK(session.scripts().flag_set("Hollywood_Open"));
    CHECK_FALSE(session.scripts().flag_set("Museum_Open")); // Never set.
    REQUIRE(session.scripts().exec("G.Museum_Open = 'yes'\n"));
    CHECK_FALSE(session.scripts().flag_set("Museum_Open")); // No whole number.
    REQUIRE(session.scripts().exec("FindPlayer().SewerMap(0)\n"));
    request = session.world().take_map_screen_request();
    REQUIRE(request);
    CHECK(request->sewer);
    // The cab's own door (its map "taxi") brings the screen up instead of a level change.
    session.world().queue_input("taxi_trigger", "ChangeLevel", "", 0, kNoEntity, kNoEntity);
    CHECK_FALSE(session.advance(0.1));
    CHECK(session.map() == "ch_hub_1");
    CHECK(session.world().take_map_screen_request());
    // Downtown picked, standing at the cab: worldmap_transition taxi_landmark taxi_trigger la_hub_1.
    const auto cab = session.world().landmark("taxi_landmark");
    REQUIRE(cab);
    session.world().player()->teleport(session.world(), *cab);
    REQUIRE(session.world().map_transition("taxi_landmark", "taxi_trigger", "la_hub_1"));
    CHECK(session.advance(0.1));
    CHECK(session.map() == "la_hub_1");
    // At Downtown's taxi_landmark.
    const auto mark = session.world().landmark("taxi_landmark");
    REQUIRE(mark);
    const auto feet = session.world().player()->feet();
    CHECK(std::hypot(feet[0] - (*mark)[0], feet[1] - (*mark)[1]) < 256.0f);

    // The pictures and maps: client.dll's tables.
    const auto world = game::travel_destinations(false), sewer = game::travel_destinations(true);
    CHECK(world[0].map == "sm_hub_1");
    CHECK(world[3].world_picture == "groutmansion");
    CHECK(sewer[3].sewer_picture == "grout");
    CHECK(world[10].x == 386);
    CHECK(sewer[10].x == 377);
    for (const auto& d : world) {
        CHECK(fs.exists("materials/interface/worldmap/" + std::string(d.world_picture) + ".vmt"));
        CHECK(fs.exists("materials/interface/sewermap/" + std::string(d.sewer_picture) + "hl.vmt"));
    }
}

TEST_CASE("Travel: the loading screen's tips") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto data = fs.read("vdata/system/loadingtips.txt");
    REQUIRE(data);
    const auto tips = game::parse_loading_tips(
        formats::parse_keyvalues(std::string_view(reinterpret_cast<const char*>(data->data()), data->size())));
    MESSAGE(tips.size() << " tips");
    CHECK(tips.size() > 100);
    // A quotation in a tip (Prelude II's) does not end it.
    const auto quoted = game::parse_loading_tips(formats::parse_keyvalues(
        R"(LoadingTips { World { Tip { "Type" "World" "Text" "A prince does not \"rule\" a city." } } })",
        {.escaped_quotes = true}));
    REQUIRE(quoted.size() == 1);
    CHECK(quoted[0].text == R"(A prince does not "rule" a city.)");
    std::mt19937 rng(3);
    const auto first = game::pick_loading_tip(tips, -6, "Player_Brujah", rng);
    REQUIRE(first);
    CHECK(first->text.starts_with("The World of Darkness"));
    CHECK(first->type == "World");
    // Story states with tips for one clan only give that clan's or everyone's.
    for (const auto& t : tips) {
        if (!t.template_name.empty()) {
            for (int i = 0; i < 20; ++i) {
                const auto picked = game::pick_loading_tip(tips, t.story_state, "Player_Nobody", rng);
                CHECK((!picked || picked->template_name.empty()));
            }
            break;
        }
    }
    // A story state with no tips of its own gets one of state 0's
    // (client.dll 0x10151c9e).
    const auto fallback = game::pick_loading_tip(tips, 9999, "Player_Brujah", rng);
    REQUIRE(fallback);
    CHECK(fallback->story_state == 0);
}

TEST_CASE("Level changes: using the White Cloud's door") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("ch_cloud_1");
    World& world = session.world();
    // The volume about the door is fired, not used: E reaches the door (or its
    // knob), which opens, and fully open sends the volume ChangeNow.
    const EntityId volume = world.find("trig_cloud").front();
    CHECK_FALSE(world.entity(volume)->can_use());
    const EntityId door = world.find("clouddoor").front();
    const auto& model = session.bsp().models.at(1);
    const auto o = world.entity(door)->origin();
    const formats::Vec3 centre{o[0] + (model.mins[0] + model.maxs[0]) / 2, o[1] + (model.mins[1] + model.maxs[1]) / 2,
                               o[2] + (model.mins[2] + model.maxs[2]) / 2};
    EntityId used = kNoEntity;
    for (const auto& d : std::array<formats::Vec3, 4>{{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}}}) {
        const formats::Vec3 eye{centre[0] - d[0] * 48, centre[1] - d[1] * 48, centre[2]};
        if (world.trace(eye, eye, {0, 0, 0}, {0, 0, 0}).start_solid) {
            continue;
        }
        CHECK(world.use_target(world.player()->id(), eye, d) != volume);
        used = world.use(world.player()->id(), eye, d);
        if (used != kNoEntity) {
            break;
        }
    }
    REQUIRE(used != kNoEntity);
    CHECK((used == door || world.entity(used)->parent() == door));
    for (int i = 0; i < 50 && session.map() == "ch_cloud_1"; ++i) {
        session.advance(0.1);
    }
    CHECK(session.map() == "ch_hub_1");
}

TEST_CASE("Level changes: every door names a map and landmarks that exist") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    // Each map's landmarks.
    std::map<std::string, std::set<std::string>, ILess> landmarks;
    std::vector<std::pair<std::string, formats::BspEntityPairs>> doors;
    for (const std::string& path : fs.list_files()) {
        if (!path.starts_with("maps/") || !path.ends_with(".bsp")) {
            continue;
        }
        const std::string map = path.substr(5, path.size() - 9);
        auto& marks = landmarks[map];
        for (const auto& pairs : formats::parse_bsp(*fs.read(path)).entity_pairs) {
            std::string cls, name;
            for (const auto& [k, v] : pairs) {
                cls = formats::iequals(k, "classname") ? v : cls;
                name = formats::iequals(k, "targetname") ? v : name;
            }
            if (cls == "info_landmark") {
                marks.insert(name);
            } else if (cls == "trigger_changelevel") {
                doors.emplace_back(map, pairs);
            }
        }
    }
    std::size_t missing_map = 0, missing_here = 0, missing_there = 0, taxi = 0;
    for (const auto& [map, pairs] : doors) {
        std::string to, mark;
        for (const auto& [k, v] : pairs) {
            to = formats::iequals(k, "map") ? game::map_name(v) : to;
            mark = formats::iequals(k, "landmark") ? v : mark;
        }
        const auto target = landmarks.find(to);
        if (to == "taxi") { // The cab: travel by the world map.
            ++taxi;
            continue;
        }
        if (target == landmarks.end()) {
            ++missing_map;
            std::cout << "level changes: " << map << " leads to missing map " << to << "\n";
            continue;
        }
        missing_here += !landmarks[map].contains(mark);
        missing_there += !target->second.contains(mark);
    }
    CHECK(doors.size() == 331);
    std::cout << "level changes: " << doors.size() << " doors; " << taxi << " to the taxi, " << missing_map
              << " to missing maps, " << missing_here
              << " without their landmark, " << missing_there << " whose landmark the next map lacks\n";
}

TEST_CASE("Options: the keys as the Keyboard page lists them") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto keys = game::key_bindings(fs);
    REQUIRE(keys.size() == (game::kWallCover ? 41 : 40)); // scripts/kb_act.lst's 39, and OpenBL's own.
    // As footage of the original shows them: the higher key number first.
    auto find = [&](std::string_view command) {
        const auto it = std::find_if(keys.begin(), keys.end(), [&](const auto& k) { return k.command == command; });
        REQUIRE(it != keys.end());
        return *it;
    };
    CHECK(keys[0].action == "Move forward");
    CHECK(find("+forward").key == "UPARROW");
    CHECK(find("+forward").alternate == "w");
    CHECK(find("+moveleft").key == "a");
    CHECK(find("+moveleft").alternate == ",");
    CHECK(find("+moveup").key == "b");
    CHECK(find("+moveup").alternate == "'");
    CHECK(find("+left").alternate.empty());
    CHECK(find("+strafe").key.empty());
    // OpenBL's, after the camera's own switch.
    CHECK(find("swapshoulder").key == "x");
    const auto camera = std::find_if(keys.begin(), keys.end(), [](const auto& k) { return k.command == "togglecamera"; });
    REQUIRE(camera != keys.end());
    CHECK((camera + 1)->command == "swapshoulder");
    if (game::kWallCover) {
        CHECK((camera + 2)->command == "takecover");
        CHECK((camera + 2)->key == "y");
    }
    // The defaults: m_yaw 0.022 x sensitivity 3.
    CHECK(game::degrees_per_pixel(game::Settings{}) == doctest::Approx(0.066));
}

TEST_CASE("Options: a mod's own casting command takes the game's place") {
    // A folder of files standing for a mod over the game: its Keyboard page's
    // actions, and the config files it ships.
    const auto cast_of = [](const char* act, const char* defaults, const char* config, const char* saved) {
        const auto root = std::filesystem::temp_directory_path() / "openbl_mod_cast";
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root / "Vampire" / "cfg");
        std::filesystem::create_directories(root / "Vampire" / "scripts");
        const auto put = [&](const char* path, const char* text) {
            if (*text) {
                std::ofstream(root / "Vampire" / path) << text;
            }
        };
        put("scripts/kb_act.lst", act);
        put("cfg/default.cfg", defaults);
        put("cfg/config.cfg", config);
        formats::write_vpk(root / "Vampire" / "pack000.vpk", {});
        const vfs::GameFileSystem fs(root);
        game::Bindings b = game::Bindings::defaults(fs);
        b.run(saved, nullptr);
        b.use_cast(game::Bindings::mod_cast(fs));
        return b;
    };
    const char* kGame = "unbindall\nbind \"MOUSE2\" \"vdiscipline_last\"\nbind \"f\" \"+feed\"\n";
    const char* kOwn = "bind \"MOUSE2\" \"vm_discipline\"\n";
    const char* kOwnPage = "\"vm_discipline\" \"Use Discipline\"\n\"+feed\" \"Feed\"\n";
    // Clan Quest Mod's way (default.cfg) and The Final Nights' (config.cfg
    // alone), over a set that saved the game's cast; the rest stays.
    for (const auto& b : {cast_of(kOwnPage, kOwn, "", kGame), cast_of(kOwnPage, kGame, kOwn, kGame)}) {
        CHECK(b.command("MOUSE2") == "vm_discipline");
        CHECK(b.command("f") == "+feed");
    }
    // On a key of the player's own choice too; another command on MOUSE2 stays.
    const auto moved = cast_of(kOwnPage, kOwn, "", "unbindall\nbind \"g\" \"vdiscipline_last\"\nbind \"MOUSE2\" \"+jump\"\n");
    CHECK(moved.command("g") == "vm_discipline");
    CHECK(moved.command("MOUSE2") == "+jump");
    // The game itself, and a mod whose page keeps the game's cast: as they are.
    CHECK(cast_of("\"vdiscipline_last\" \"Use Discipline\"\n", kGame, "", kGame).command("MOUSE2") == "vdiscipline_last");
    CHECK(cast_of("\"vdiscipline_last\" \"Vampire Power\"\n", kGame, "bind \"MOUSE2\" \"m_cast\"\n", kGame).command("MOUSE2") ==
          "vdiscipline_last");
    // One that has something else than a cast there.
    CHECK(cast_of("\"+feed\" \"Feed\"\n", "bind \"MOUSE2\" \"+ironsights\"\n", "", kGame).command("MOUSE2") ==
          "vdiscipline_last");
}

TEST_CASE("Options: the key bindings, and config.cfg written and read back") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    // cfg/default.cfg's binds, by key, without case.
    game::Bindings b = game::Bindings::defaults(fs);
    CHECK(b.command("w") == "+forward");
    CHECK(b.command("W") == "+forward");
    CHECK(b.command("MOUSE1") == "+attack");
    CHECK(b.command("MWHEELDOWN") == "invnext");
    CHECK(b.command("F9") == "save quick");
    CHECK(b.command("MOUSE2") == "vdiscipline_last");
    CHECK(game::Bindings::mod_cast(fs).empty());
    const auto forward = b.keys("+forward");
    CHECK(std::find(forward.begin(), forward.end(), "UPARROW") != forward.end());
    CHECK(std::find(forward.begin(), forward.end(), "w") != forward.end());
    // A key moved to another command leaves the first.
    b.bind("w", "+jump");
    CHECK(b.command("w") == "+jump");
    CHECK(b.keys("+forward") == std::vector<std::string>{"UPARROW"});
    b.unbind("UPARROW");
    CHECK(b.keys("+forward").empty());
    // OpenBL's own key: added where the key and the command are free alone.
    game::Bindings own;
    own.add_own();
    CHECK(own.command("x") == "swapshoulder");
    CHECK(own.command("y") == (game::kWallCover ? "takecover" : ""));
    CHECK(own.command("q").empty());
    // Each on its own: one cleared on purpose is left so.
    game::Bindings cover_only;
    cover_only.add_own(false, true);
    CHECK(cover_only.keys("swapshoulder").empty());
    game::Bindings taken;
    taken.bind("X", "+use");
    taken.add_own();
    CHECK(taken.command("x") == "+use");
    CHECK(taken.keys("swapshoulder").empty());
    // The Keyboard page's rows follow the bindings.
    const auto rows = game::key_bindings(game::KeyTable::load(fs), b);
    const auto row = std::find_if(rows.begin(), rows.end(), [](const auto& k) { return k.command == "+jump"; });
    REQUIRE(row != rows.end());
    CHECK(row->key == "w"); // Above SPACE in kb_keys.lst.
    CHECK(row->alternate == "SPACE");

    // config.cfg: the binds and the options' cvars, read back the same.
    game::Settings s;
    s.reverse_mouse = true;
    s.sensitivity = 7.5f;
    s.volume = 0.25f;
    s.subtitles = true;
    s.shadows = 2;
    s.gamma = 2.0f;
    s.damage_floaters = false;
    s.third_person_crosshair_aim = false; // OpenBL's, on by default.
    s.shoulder_view = false;              // Likewise.
    s.third_person_ring = true;           // OpenBL's, off by default.
    s.alternative_balancing = false;      // OpenBL's, on by default.
    s.shoulder_left = true;
    s.wall_cover = !game::kWallCover;     // Written only with it built.
    s.auto_renew_disciplines = true;
    s.bump_mapping = false;
    s.geometric_detail = 2.5f;
    s.particles = 0.5f;
    // OpenBL's: the screen, the field of view and anti-aliasing.
    s.screen_width = 1280;
    s.screen_height = 720;
    s.windowed = false;
    s.fov = 90.0f;
    s.antialias = 3;
    s.fps_max = 144.0f;
    s.vsync = false;
    s.sharp_reflections = false;
    s.floor_reflections = false;
    s.lasting_blood = false;
    s.dust_in_light = false;
    s.bloom = false;
    s.ambient_occlusion = false;
    s.light_shafts = false;
    s.enhanced_water = false;
    s.enhanced_rain = false;
    s.tone_mapping = false;
    s.smooth_gradients = false;
    s.wet_reflections = false;
    s.puddles = false;
    s.lamp_shadows = false;
    s.model_lighting = false;
    s.skin_shading = false;
    s.conversation_face = false;
    s.wet_characters = false;
    s.smooth_lighting = false;
    s.soft_particles = false;
    s.wind = false;
    s.dialogue_ducking = false;
    s.sound_3d = false;
    s.room_reverb = false;
    s.distance_effects = false;
    s.even_voices = false;
    s.headphones = true;
    s.storm_sounds = false;
    s.balanced_mix = false;
    s.restored_sounds = false;
    s.music_on_beat = false;
    s.small_sounds = false;
    s.hunted_music = false;
    s.hungry_hearts = false;
    s.sky_flashes = false;
    s.wet_footsteps = false;
    s.realistic_glass = false;
    s.original_look = true;
    s.player_name = "Jack \"the\" Hunter"; // A quote cannot be kept.
    std::string text = game::config_text(b, s);
    CHECK(text.find("name \"Jack 'the' Hunter\"") != std::string::npos);
    s.player_name = "Jack";
    text = game::config_text(b, s);
    CHECK(text.find("unbindall") != std::string::npos);
    CHECK(text.find("bind \"w\" \"+jump\"") != std::string::npos);
    CHECK(text.find("m_pitch \"-0.022\"") != std::string::npos);
    CHECK(text.find("damage_floaters \"0\"") != std::string::npos);
    CHECK(text.find("cl_tp_crosshair_aim \"0\"") != std::string::npos);
    CHECK(text.find("cl_tp_shoulder \"0\"") != std::string::npos);
    CHECK(text.find("cl_tp_ring \"1\"") != std::string::npos);
    CHECK(text.find("sv_alternative_balancing \"0\"") != std::string::npos);
    CHECK(text.find("mat_antialias \"8\"") != std::string::npos);
    game::Bindings back = game::Bindings::defaults(fs);
    game::Settings read;
    back.run(text, &read);
    CHECK(back == b);
    CHECK(read == s);
    // Out of range: the sliders' ends.
    back.run("cl_v_geometric_detail \"9\"\nparticle_scale \"0\"\ndefault_fov \"200\"\n", &read);
    CHECK(read.geometric_detail == 5.0f);
    CHECK(read.particles == doctest::Approx(0.2f));
    CHECK(read.fov == game::kMaxFov);
    // A sample count between the choices: the highest it reaches.
    back.run("mat_antialias \"3\"", &read);
    CHECK(game::msaa_samples(read) == 2);
    back.run("mat_antialias \"16\"", &read);
    CHECK(game::msaa_samples(read) == 8);
    CHECK(game::msaa_samples(game::Settings{}) == 4);
    // The frame rate limit: the original's fps_max, 300 by default, held to
    // engine.dll's 0.1..1000; 0 (or below) is none.
    CHECK(text.find("fps_max \"144\"") != std::string::npos);
    CHECK(text.find("mat_vsync \"0\"") != std::string::npos);
    // Sharp reflections (OpenBL's): the cubemaps' size, 256 by default.
    CHECK(text.find("mat_sharp_reflections \"0\"") != std::string::npos);
    CHECK(game::cubemap_size(read) == 0);
    CHECK(game::cubemap_size(game::Settings{}) == 256);
    // Floor reflections (OpenBL's): on by default.
    CHECK(text.find("mat_floor_reflections \"0\"") != std::string::npos);
    CHECK(game::Settings{}.floor_reflections);
    CHECK(text.find("mat_lasting_blood \"0\"") != std::string::npos);
    CHECK(game::Settings{}.lasting_blood);
    CHECK(text.find("mat_dust_in_light \"0\"") != std::string::npos);
    CHECK(game::Settings{}.dust_in_light);
    // Bloom and lowering sounds under dialogue (OpenBL's): on by default.
    CHECK(text.find("mat_bloom \"0\"") != std::string::npos);
    CHECK(text.find("snd_duck_dialogue \"0\"") != std::string::npos);
    CHECK(game::Settings{}.bloom);
    CHECK(game::Settings{}.dialogue_ducking);
    // Ambient occlusion (OpenBL's): on by default.
    CHECK(text.find("mat_ambient_occlusion \"0\"") != std::string::npos);
    CHECK(game::Settings{}.ambient_occlusion);
    // Light shafts (OpenBL's): on by default.
    CHECK(text.find("mat_light_shafts \"0\"") != std::string::npos);
    CHECK(game::Settings{}.light_shafts);
    // Enhanced water (OpenBL's): on by default.
    CHECK(text.find("mat_enhanced_water \"0\"") != std::string::npos);
    CHECK(game::Settings{}.enhanced_water);
    // Enhanced rain (OpenBL's): on by default.
    CHECK(text.find("mat_enhanced_rain \"0\"") != std::string::npos);
    CHECK(game::Settings{}.enhanced_rain);
    // Tone mapping (OpenBL's): on by default.
    CHECK(text.find("mat_tone_mapping \"0\"") != std::string::npos);
    CHECK(game::Settings{}.tone_mapping);
    CHECK(text.find("mat_smooth_gradients \"0\"") != std::string::npos);
    CHECK(game::Settings{}.smooth_gradients);
    // Wet reflections (OpenBL's): on by default.
    CHECK(text.find("mat_wet_reflections \"0\"") != std::string::npos);
    CHECK(game::Settings{}.wet_reflections);
    // Puddles (OpenBL's): on by default.
    CHECK(text.find("mat_puddles \"0\"") != std::string::npos);
    CHECK(game::Settings{}.puddles);
    // Lamp shadows (OpenBL's): on by default.
    CHECK(text.find("mat_lamp_shadows \"0\"") != std::string::npos);
    CHECK(game::Settings{}.lamp_shadows);
    // Model lighting (OpenBL's): on by default.
    CHECK(text.find("mat_model_lighting \"0\"") != std::string::npos);
    CHECK(game::Settings{}.model_lighting);
    // Skin and eyes (OpenBL's): on by default.
    CHECK(text.find("mat_skin_shading \"0\"") != std::string::npos);
    CHECK(game::Settings{}.skin_shading);
    // The conversation face (OpenBL's): on by default.
    CHECK(text.find("mat_conversation_face \"0\"") != std::string::npos);
    CHECK(game::Settings{}.conversation_face);
    // Wet characters (OpenBL's): on by default.
    CHECK(text.find("mat_wet_characters \"0\"") != std::string::npos);
    CHECK(game::Settings{}.wet_characters);
    // Smooth lighting (OpenBL's): on by default.
    CHECK(text.find("mat_smooth_lightmaps \"0\"") != std::string::npos);
    CHECK(game::Settings{}.smooth_lighting);
    // Soft particles (OpenBL's): on by default.
    CHECK(text.find("mat_soft_particles \"0\"") != std::string::npos);
    CHECK(game::Settings{}.soft_particles);
    // Wind (OpenBL's): on by default.
    CHECK(text.find("mat_wind \"0\"") != std::string::npos);
    CHECK(game::Settings{}.wind);
    CHECK(text.find("snd_3d \"0\"") != std::string::npos);
    CHECK(game::Settings{}.sound_3d);
    // Room reverb, distance effects and even voices (OpenBL's): on by
    // default; headphones, off.
    CHECK(text.find("snd_room_reverb \"0\"") != std::string::npos);
    CHECK(text.find("snd_distance_effects \"0\"") != std::string::npos);
    CHECK(text.find("snd_even_voices \"0\"") != std::string::npos);
    CHECK(text.find("snd_headphones \"1\"") != std::string::npos);
    CHECK_FALSE(read.room_reverb);
    CHECK_FALSE(read.distance_effects);
    CHECK_FALSE(read.even_voices);
    CHECK(read.headphones);
    CHECK_FALSE(read.storm_sounds);
    CHECK_FALSE(read.balanced_mix);
    CHECK_FALSE(read.restored_sounds);
    CHECK_FALSE(read.music_on_beat);
    CHECK_FALSE(read.small_sounds);
    CHECK_FALSE(read.hunted_music);
    CHECK_FALSE(read.hungry_hearts);
    CHECK_FALSE(read.sky_flashes);
    CHECK_FALSE(read.wet_footsteps);
    CHECK_FALSE(read.realistic_glass);
    CHECK(game::Settings{}.room_reverb);
    CHECK(game::Settings{}.distance_effects);
    CHECK(game::Settings{}.even_voices);
    CHECK_FALSE(game::Settings{}.headphones);
    CHECK(game::Settings{}.storm_sounds);
    CHECK(game::Settings{}.balanced_mix);
    CHECK(game::Settings{}.restored_sounds);
    CHECK(game::Settings{}.music_on_beat);
    CHECK(game::Settings{}.small_sounds);
    CHECK(game::Settings{}.hunted_music);
    CHECK(game::Settings{}.hungry_hearts);
    CHECK(game::Settings{}.sky_flashes);
    CHECK(text.find("mat_wet_footsteps \"0\"") != std::string::npos);
    CHECK(game::Settings{}.wet_footsteps);
    CHECK(text.find("mat_realistic_glass \"0\"") != std::string::npos);
    CHECK(game::Settings{}.realistic_glass);
    // Original look (OpenBL's): off by default.
    CHECK(text.find("mat_original_look \"1\"") != std::string::npos);
    CHECK(read.original_look);
    CHECK_FALSE(game::Settings{}.original_look);
    CHECK(game::frame_interval(game::Settings{}) == doctest::Approx(1.0 / 300.0));
    back.run("fps_max \"5000\"", &read);
    CHECK(game::frame_interval(read) == doctest::Approx(0.001));
    back.run("fps_max \"0.01\"", &read);
    CHECK(game::frame_interval(read) == doctest::Approx(10.0));
    back.run("fps_max \"-1\"", &read);
    CHECK(game::frame_interval(read) == 0.0);

    // What they turn into: the gamma ramp's exponent (1 at the default), the
    // LOD metric's stretch (1 at High, 2 at Low).
    CHECK(game::output_gamma(game::Settings{}) == doctest::Approx(1.0f));
    s.gamma = 3.0f;
    CHECK(game::output_gamma(s) == doctest::Approx(1.45f / 2.2f));
    s.gamma = 1.0f;
    CHECK(game::output_gamma(s) == doctest::Approx(2.45f / 2.2f));
    CHECK(game::lod_scale(game::Settings{}) == doctest::Approx(1.0f));
    s.geometric_detail = 0.0f;
    CHECK(game::lod_scale(s) == doctest::Approx(2.0f));
}

TEST_CASE("Options: Original look draws none of OpenBL's own visual options") {
    // The Remaster page's boxes: 25 options, each once, each on by default.
    const game::Settings defaults;
    std::set<std::string> labels;
    for (const game::OwnVisualOption& option : game::kOwnVisualOptions) {
        CAPTURE(option.label);
        CHECK(defaults.*option.value);
        CHECK(labels.insert(option.label).second);
        std::size_t same = 0;
        for (const game::OwnVisualOption& other : game::kOwnVisualOptions) {
            same += other.value == option.value;
        }
        CHECK(same == 1);
    }
    CHECK(labels.size() == 25);
    // Without it, the settings are drawn as they are.
    game::Settings s;
    s.bloom = false;
    s.fov = 90.0f;
    CHECK(game::drawn_settings(s) == s);
    // With it, none of them is drawn, and nothing else changes: the
    // settings themselves keep each one for when it is cleared.
    s.original_look = true;
    const game::Settings drawn = game::drawn_settings(s);
    for (const game::OwnVisualOption& option : game::kOwnVisualOptions) {
        CAPTURE(option.label);
        CHECK_FALSE(drawn.*option.value);
    }
    CHECK(game::cubemap_size(drawn) == 0);
    CHECK(s.tone_mapping);
    CHECK_FALSE(s.bloom);
    game::Settings back = drawn;
    for (const game::OwnVisualOption& option : game::kOwnVisualOptions) {
        back.*option.value = s.*option.value;
    }
    CHECK(back == s);
}

TEST_CASE("Geometric detail: StudioRender's level of detail") {
    // A character's switch points (undead_femalepart1: LOD 0, then 15 ... 65).
    const std::vector<float> npc = {0.0f, 15.0f, 25.0f, 45.0f, 55.0f, 65.0f};
    CHECK(render::studio_lod(npc, 0.0f, 1.0f) == 0);
    CHECK(render::studio_lod(npc, 14.9f, 1.0f) == 0);
    CHECK(render::studio_lod(npc, 15.0f, 1.0f) == 1); // From the switch point on.
    CHECK(render::studio_lod(npc, 50.0f, 1.0f) == 3);
    CHECK(render::studio_lod(npc, 1000.0f, 1.0f) == 5);
    // Low (2): the metric past LOD 1's switch point doubled.
    CHECK(render::studio_lod(npc, 14.0f, 2.0f) == 0);
    CHECK(render::studio_lod(npc, 21.0f, 2.0f) == 2); // 15 + 6 x 2 = 27.
    CHECK(render::studio_lod(npc, 36.0f, 2.0f) == 4); // 57.
    // A last negative switch point is a shadow's LOD, never drawn.
    const std::vector<float> beast = {0.0f, 40.0f, 50.0f, 60.0f, 70.0f, 80.0f, -1.0f};
    CHECK(render::studio_lod(beast, 1000.0f, 1.0f) == 5);
    CHECK(render::studio_lod(std::vector<float>{0.0f, -1.0f}, 1000.0f, 2.0f) == 0);
    CHECK(render::studio_lod(std::vector<float>{0.0f}, 1000.0f, 2.0f) == 0);

    // The view: the metric is the distance to the model's box times the
    // view's scale; off (High), LOD 0 at any distance.
    render::LodView view;
    view.eye = {0.0f, 0.0f, 0.0f};
    view.metric_scale = 0.1f;
    view.factor = 1.0f;
    CHECK(render::studio_lod(view, npc, {300.0f, -10.0f, 0.0f}, {320.0f, 10.0f, 72.0f}) == 0);
    view.enabled = true;
    CHECK(render::box_distance(view.eye, {300.0f, -10.0f, 0.0f}, {320.0f, 10.0f, 72.0f}) == doctest::Approx(300.0f));
    CHECK(render::studio_lod(view, npc, {300.0f, -10.0f, 0.0f}, {320.0f, 10.0f, 72.0f}) == 2); // Metric 30.
    CHECK(render::box_distance(view.eye, {-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f}) == 0.0f);
}

TEST_CASE("Geometric detail: the next LOD blends in before each switch point (OpenBL's)") {
    // tree_mid.mdl's switch points.
    const std::vector<float> tree = {0.0f, 25.0f, 50.0f, 70.0f, 177.0f};
    const auto blend = [&](float metric, float factor) { return render::studio_lod_blend(tree, metric, factor); };
    // Before the band (a third of the switch point, 25 / 3): LOD 0 alone.
    CHECK(blend(10.0f, 1.0f).lod == 0);
    CHECK(blend(10.0f, 1.0f).next == 0.0f);
    // Halfway through it, half the samples are LOD 1's; whole at the
    // switch point, where LOD 1 is chosen as the original chooses it.
    CHECK(blend(25.0f - 25.0f / 6.0f, 1.0f).lod == 0);
    CHECK(blend(25.0f - 25.0f / 6.0f, 1.0f).next == doctest::Approx(0.5f));
    CHECK(blend(24.999f, 1.0f).next == doctest::Approx(1.0f).epsilon(0.001));
    CHECK(blend(25.0f, 1.0f).lod == 1);
    CHECK(blend(25.0f, 1.0f).next == 0.0f);
    // At most half the LOD's range: 50 / 3 is more than half of 25.
    CHECK(blend(37.4f, 1.0f).next == 0.0f);
    CHECK(blend(43.75f, 1.0f).next == doctest::Approx(0.5f));
    // The last LOD has nothing to turn into.
    CHECK(blend(500.0f, 1.0f).lod == 4);
    CHECK(blend(500.0f, 1.0f).next == 0.0f);
    // The factor stretches the metric first: at Low, 31 is 37 past LOD 1.
    CHECK(blend(31.0f, 2.0f).lod == 1);
    CHECK(blend(31.0f, 2.0f).next == 0.0f);
    CHECK(blend(34.0f, 2.0f).next == doctest::Approx(0.44f)); // 43: (43 - 37.5) / 12.5.
    // A shadow's LOD is never blended into.
    const std::vector<float> shadow = {0.0f, 10.0f, -1.0f};
    CHECK(render::studio_lod_blend(shadow, 9.0f, 1.0f).next > 0.0f); // LOD 1 is drawn.
    CHECK(render::studio_lod_blend(shadow, 20.0f, 1.0f).lod == 1);
    CHECK(render::studio_lod_blend(shadow, 20.0f, 1.0f).next == 0.0f);
    CHECK(render::studio_lod_blend(std::vector<float>{0.0f, -1.0f}, 100.0f, 1.0f).next == 0.0f);
    // Off (High): LOD 0 alone.
    render::LodView view;
    view.metric_scale = 0.1f;
    CHECK(render::studio_lod_blend(view, tree, {240.0f, 0.0f, 0.0f}, {250.0f, 1.0f, 1.0f}).next == 0.0f);
    view.enabled = true;
    CHECK(render::studio_lod_blend(view, tree, {240.0f, 0.0f, 0.0f}, {250.0f, 1.0f, 1.0f}).next > 0.0f); // Metric 24.
}

TEST_CASE("Saves as the load menu lists them") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto titles = game::map_titles(fs);
    CHECK(titles.at("hw_hub_1") == "HollyWood (Hub)");
    CHECK(titles.at("ch_hub_1") == "ChinaTown (Hub)");
    const char* saves = std::getenv("OPENBL_SAVE_DIR");
    if (!saves) {
        MESSAGE("OPENBL_SAVE_DIR not set; skipping the listing");
        return;
    }
    const auto list = game::list_saves(saves, titles);
    REQUIRE_FALSE(list.empty());
    for (std::size_t i = 0; i < list.size(); ++i) {
        const auto& s = list[i];
        CAPTURE(s.path.filename().string());
        CHECK_FALSE(s.name.empty());
        CHECK_FALSE(s.map.empty());
        CHECK(s.map.find('_') == std::string::npos); // A title, not a map name.
        REQUIRE(s.elapsed.size() == 5);              // "01:36".
        CHECK(s.elapsed[2] == ':');
        CHECK(s.stamp.size() == 24);                 // "Mon Oct 12 16:06:19 2026".
        if (i > 0) {
            CHECK(list[i - 1].written >= s.written); // The newest first.
        }
    }
}

TEST_CASE("Saves: why the game cannot be saved, in the original's order") {
    CHECK_FALSE(game::save_refusal({}));
    // vampire.dll 0x10174f80 asks in this order: with everything at once the
    // first is told, and each once those before it are over.
    game::PlayerHeld held{true, true, true, true, true, true, true};
    const auto next = [&](bool& over) {
        const auto why = game::save_refusal(held);
        over = false;
        return why ? std::pair(std::string(why->type), why->text) : std::pair(std::string(), 0);
    };
    const std::vector<std::pair<std::string, int>> told{next(held.talking),   next(held.grappling), next(held.in_use),
                                                        next(held.frenzying), next(held.cutscene),  next(held.window),
                                                        next(held.dead)};
    CHECK(told == std::vector<std::pair<std::string, int>>{{"NoSave_Dialog", 66},
                                                           {"NoSave_Grappling", 67},
                                                           {"NoSave_Using", 68},
                                                           {"NoSave_Cutscene", 70},
                                                           {"NoSave_Cutscene", 71},
                                                           {"Cannot_Save_Game", 55},
                                                           {"NoSave_Dead", 69}});
    CHECK_FALSE(game::save_refusal(held));

    const auto root = test::game_dir();
    if (!root) {
        return;
    }
    // Each has its line in the game's strings, and is shown at the top left.
    vfs::GameFileSystem fs(*root);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto& lines = rules.name_tables.at("Infobar_Strings");
    const char* const words[] = {"Dialog", "Grappling", "using", "frenzying", "cutscene", "at this time", "dead"};
    for (std::size_t i = 0; i < told.size(); ++i) {
        CAPTURE(told[i].first);
        CHECK(lines.at(static_cast<std::size_t>(told[i].second)).find(words[i]) != std::string::npos);
        const formats::InfobarType* type = rules.infobar_type(told[i].first);
        REQUIRE(type);
        CHECK(type->hud_msg);
        CHECK_FALSE(type->disabled);
    }
}

TEST_CASE("Saves: OpenBL's own in the lists, their play time and file names") {
    CHECK(game::elapsed_text(0) == "00:00");
    CHECK(game::elapsed_text(425.9) == "07:05");
    CHECK(game::elapsed_text(7500) == "125:00");
    const auto dir = std::filesystem::temp_directory_path() / "openbl_test_saves";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    CHECK(game::new_save_path(dir).filename() == "Vampire-000.oblsave");
    std::ofstream(dir / "Vampire-000.oblsave")
        << "\"OpenBLSave\"\n{\n\t\"version\" \"1\"\n\t\"title\" \"Haven %22test%22\"\n\t\"map\" \"sm_apartment_1\"\n"
           "\t\"play_time\" \"3725\"\n}\n";
    std::ofstream(dir / "broken.oblsave") << "not a save";
    CHECK(game::new_save_path(dir).filename() == "Vampire-001.oblsave");
    const auto list = game::list_saves(dir, {{"sm_apartment_1", "Santa Monica (Haven)"}});
    REQUIRE(list.size() == 1); // The broken one is left out.
    CHECK(list[0].openbl);
    CHECK(list[0].name == "Haven \"test\"");
    CHECK(list[0].map == "Santa Monica (Haven)");
    CHECK(list[0].elapsed == "62:05");
    std::filesystem::remove_all(dir);
}

TEST_CASE("Saves: autosaves, none soon after another save, nine older ones kept") {
    game::AutosaveClock clock;
    CHECK(clock.due(5.0)); // The first at once.
    clock.saved(5.0);
    CHECK_FALSE(clock.due(304.0));
    CHECK(clock.due(306.0));
    CHECK(clock.due(16.0, 10.0f)); // autosave_time_delay 10.

    const auto dir = std::filesystem::temp_directory_path() / "openbl_test_autosaves";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto read = [&](const char* name) {
        std::ifstream in(dir / name);
        std::string text;
        std::getline(in, text);
        return text;
    };
    game::roll_saves(dir, "autosave"); // None yet.
    for (int n = 1; n <= 12; ++n) {
        game::roll_saves(dir, "autosave");
        std::ofstream(dir / "autosave.oblsave") << "save " << n;
    }
    std::ofstream(dir / "quick.oblsave") << "quick";
    game::roll_saves(dir, "autosave");
    CHECK_FALSE(std::filesystem::exists(dir / "autosave.oblsave"));
    CHECK(read("autosave01.oblsave") == "save 12");
    CHECK(read("autosave09.oblsave") == "save 4");
    CHECK_FALSE(std::filesystem::exists(dir / "autosave10.oblsave"));
    CHECK(read("quick.oblsave") == "quick");
    std::filesystem::remove_all(dir);
}

TEST_CASE("Session: the save list's columns sort as gameui.dll's") {
    using game::SaveColumn;
    game::SaveSummary old_one, new_one;
    old_one.name = "quick Save";
    old_one.map = "Santa Monica (Haven)";
    old_one.elapsed = "125:00";
    old_one.written = std::filesystem::file_time_type::clock::now() - std::chrono::hours(2);
    new_one.name = "Auto Save";
    new_one.map = "santa monica (haven)";
    new_one.elapsed = "07:05";
    new_one.written = std::filesystem::file_time_type::clock::now();
    // The time stamp: the newer first (0x10017e10).
    CHECK(game::compare_saves(new_one, old_one, SaveColumn::Stamp) < 0);
    CHECK(game::compare_saves(old_one, new_one, SaveColumn::Stamp) > 0);
    // The rest as text, case ignored (stricmp): "07:05" before "125:00".
    CHECK(game::compare_saves(new_one, old_one, SaveColumn::Name) < 0);
    CHECK(game::compare_saves(new_one, old_one, SaveColumn::Map) == 0);
    CHECK(game::compare_saves(old_one, new_one, SaveColumn::Elapsed) > 0);
}

TEST_CASE("Session: loading the original's saves") {
    const char* saves = std::getenv("OPENBL_SAVE_DIR");
    if (!saves) {
        MESSAGE("OPENBL_SAVE_DIR not set; skipping");
        return;
    }
    // Over the maps they were made on: the install the save folder is in,
    // with its mod (<install>/Unofficial_Patch/save: the Unofficial Patch).
    const std::filesystem::path save_dir(saves);
    const std::filesystem::path mod_dir = save_dir.parent_path();
    const vfs::GameFileSystem fs(mod_dir.parent_path(), {mod_dir.filename().string()});
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    std::size_t loaded = 0;
    for (const auto& entry : std::filesystem::directory_iterator(saves)) {
        if (entry.path().extension() != ".sav" || entry.file_size() == 0) {
            continue;
        }
        CAPTURE(entry.path().filename().string());
        std::ifstream in(entry.path(), std::ios::binary);
        std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto data = std::as_bytes(std::span(bytes));
        // What the save holds, read directly.
        const auto sav = formats::parse_sav(data);
        const std::string map = game::map_name(sav.field("mapName")->as_string());
        formats::Vec3 origin{};
        int strength = -100;
        std::vector<std::pair<std::string, std::int64_t>> globals;
        std::vector<std::pair<formats::Vec3, std::string>> props; // Saved prop_physics places and models.
        int money = 0;
        std::string netname;                              // The player's name.
        int quest_area = 0;                               // m_iCurrQuestLogArea.
        std::set<std::string> dirty;                      // Quests saved new (bIsDirty).
        bool has_quests = false;
        std::vector<std::pair<std::string, int>> quests; // Titles with their idxState.
        std::map<std::string, int> quest_orders;          // Titles with their iOrder.
        std::map<std::string, int> magazines;             // The player's guns' rounds.
        std::vector<std::int32_t> spare;                  // m_iAmmo: rounds carried by ammo type.
        std::map<std::string, int> ammo_types;            // The player's guns' (m_iAmmoTypes' first).
        // prop_dynamics in a sequence (m_nSequence): name, model, index, cycle.
        struct Posed {
            std::string name, model;
            int index = 0;
            float cycle = 0;
        };
        std::vector<Posed> posed;
        std::int32_t player_id = -1;
        std::size_t events = 0;      // PEvents with a target and input, or a statement.
        std::set<std::string> other_maps; // The other maps the save holds.
        std::set<std::string> owned;      // The item classes the player owns.
        const auto text_of = [](std::span<const std::byte> bytes) {
            std::string s(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            s.resize(std::strlen(s.c_str()));
            return s;
        };
        for (const auto& f : sav.files) {
            if (f.name.size() > 4 && formats::iequals(f.name.substr(f.name.size() - 4), ".HL1") &&
                !formats::iequals(f.name, map + ".HL1")) {
                other_maps.insert(game::map_name(f.name.substr(0, f.name.size() - 4)));
            }
            if (!formats::iequals(f.name, map + ".HL1")) {
                continue;
            }
            const auto state = formats::parse_save_state(f.data);
            for (const auto& s : state.event_queue) {
                if (s.name == "PEvent" && ((s.field("m_iTarget") && s.field("m_iTargetInput")) || s.field("m_pPyObj"))) {
                    ++events;
                }
            }
            for (const auto& e : state.entities) {
                if (e.classname == "prop_physics") {
                    formats::Vec3 at{};
                    std::string model;
                    for (const auto& st : e.data) {
                        for (const auto& r : st.fields) {
                            if (r.name == "m_vecAbsOrigin") {
                                at = *r.as_vec3();
                            } else if (r.name == "m_ModelName") {
                                model = formats::normalize_game_path(r.as_string());
                            }
                        }
                    }
                    props.emplace_back(at, model);
                }
            }
            if (!state.python_pickles.empty()) {
                for (const auto& [k, v] : formats::parse_pickle(state.python_pickles.front()).dict) {
                    if (v.kind == formats::PickleValue::Kind::Int) {
                        globals.emplace_back(k.text, v.integer);
                    }
                }
            }
            for (const auto& e : state.entities) {
                if (e.classname != "player") {
                    continue;
                }
                player_id = e.id;
                for (const auto& s : e.data) {
                    for (const auto& r : s.fields) {
                        if (r.name == "m_vecAbsOrigin") {
                            origin = *r.as_vec3();
                        } else if (r.name == "m_iVAttributesCurrent[ v_attribute_strength ]") {
                            strength = *r.as_int();
                        } else if (r.name == "m_iMoney") {
                            money = *r.as_int();
                        } else if (r.name == "m_iCurrQuestLogArea") {
                            quest_area = *r.as_int();
                        } else if (r.name == "netname") {
                            netname = r.as_string();
                        } else if (r.name == "m_iAmmo") {
                            for (std::size_t k = 0; k + 4 <= r.data.size(); k += 4) {
                                std::int32_t n = 0;
                                std::memcpy(&n, r.data.data() + k, 4);
                                spare.push_back(n);
                            }
                        } else if (r.name == "m_QuestList" && r.data.size() > 4) {
                            has_quests = true;
                            const std::span<const std::byte> list(r.data);
                            for (const auto& [name, body] : formats::packed_records(list.subspan(4), state.tokens)) {
                                if (name != "elems") {
                                    continue;
                                }
                                std::string title;
                                std::int32_t index = 0;
                                for (const auto& [field, value] : formats::packed_records(body, state.tokens)) {
                                    if (field == "szTitle") {
                                        title = text_of(value);
                                    } else if (field == "idxState" && value.size() == 4) {
                                        std::memcpy(&index, value.data(), 4);
                                    } else if (field == "iOrder" && value.size() == 4) {
                                        std::int32_t order = 0;
                                        std::memcpy(&order, value.data(), 4);
                                        quest_orders[title] = order;
                                    } else if (field == "bIsDirty" && !value.empty() &&
                                               std::to_integer<int>(value[0]) != 0) {
                                        dirty.insert(title);
                                    }
                                }
                                quests.emplace_back(title, index);
                            }
                        }
                    }
                }
            }
            // What the player carries; the guns with the rounds in their magazines.
            for (const auto& e : state.entities) {
                const auto* owner = e.field("m_hOwnerEntity");
                const auto* mags = e.field("m_iMagazineCurAmts");
                if (e.classname.starts_with("item_") && owner && owner->as_int() == player_id) {
                    owned.insert(e.classname);
                    if (const auto* types = e.field("m_iAmmoTypes"); types && types->data.size() >= 4) {
                        std::int32_t type = -1;
                        std::memcpy(&type, types->data.data(), 4);
                        if (type >= 0) {
                            ammo_types[e.classname] = type;
                        }
                    }
                }
                if (e.classname == "prop_dynamic" && e.field("m_nSequence") && e.field("m_iName") && e.field("m_ModelName")) {
                    const auto* cycle = e.field("m_flCycle");
                    posed.push_back({e.field("m_iName")->as_string(), e.field("m_ModelName")->as_string(),
                                     *e.field("m_nSequence")->as_int(), cycle ? cycle->as_float().value_or(0) : 0.0f});
                }
                if (e.classname.starts_with("item_w_") && owner && owner->as_int() == player_id && mags &&
                    mags->data.size() >= 4) {
                    std::int32_t rounds = 0;
                    std::memcpy(&rounds, mags->data.data(), 4);
                    if (rounds >= 0) {
                        magazines[e.classname] = rounds;
                    }
                }
            }
        }

        session.load_save(data);
        ++loaded;
        CHECK(session.map() == map);
        const sim::Player* player = session.world().player();
        REQUIRE(player);
        for (int k = 0; k < 3; ++k) {
            CHECK(player->feet()[k] == doctest::Approx(origin[k]).epsilon(0.001));
        }
        REQUIRE(player->character());
        CHECK(player->character()->current("Strength") == strength);
        CHECK(player->character()->money == money);
        // The weapon in hand is one carried.
        CHECK((player->character()->hands.now.kind == 0 || owned.contains(player->character()->hands.now.item)));
        CHECK((player->character()->hands.last.kind == 0 || owned.contains(player->character()->hands.last.item)));
        MESSAGE("in hand: " << player->character()->hands.now.item << ", last: " << player->character()->hands.last.item);
        CHECK(player->character()->player_name == netname);
        for (const std::string& title : dirty) {
            CAPTURE(title);
            CHECK(player->character()->quests_new.contains(title));
        }
        CHECK(player->character()->quests.empty() == !has_quests);
        CHECK(player->character()->quest_region == formats::kQuestRegions.at(static_cast<std::size_t>(quest_area)));
        // The hotkeys from m_Local (docs/UI.md#hotkeys): a weapon by its
        // classname's CRC32 (each found among the items), a discipline by its
        // index in stats.txt (Blood_Healing 2, Corpus_Vampirus 4, ...).
        for (const auto& h : player->character()->hotkeys) {
            using T = sim::Character::HotkeyType;
            if (h.type == T::Melee || h.type == T::Ranged) {
                CHECK_FALSE(h.name.empty());
            }
        }
        CHECK(player->character()->hotkeys[0].name == "item_w_fists");
        // The discipline the right button uses (m_iLastDiscipline, and its
        // power, m_iLastDiscTgtMode): one the character has.
        if (const sim::Character& pc = *player->character(); !pc.selected_discipline.empty()) {
            CAPTURE(pc.selected_discipline);
            CHECK(pc.current(pc.selected_discipline) >= 1);
            CHECK(pc.selected_level >= 1);
            REQUIRE(pc.shown_discipline());
            CHECK(pc.shown_discipline()->discipline == pc.selected_discipline);
        }
        // Each quest at its saved state (idxState among the quest's states).
        for (const auto& [title, index] : quests) {
            CAPTURE(title);
            const formats::Quest* quest = session.rules().quest(title);
            if (!quest || quest->states.empty()) {
                continue;
            }
            const auto it = player->character()->quests.find(title);
            REQUIRE(it != player->character()->quests.end());
            CHECK(it->second == quest->states[std::min<std::size_t>(static_cast<std::size_t>(index), quest->states.size() - 1)].id);
            // And at its place in the journal (iOrder).
            if (const auto o = quest_orders.find(title); o != quest_orders.end() && o->second > 0) {
                const auto order = player->character()->quest_order.find(quest->title);
                REQUIRE(order != player->character()->quest_order.end());
                CHECK(order->second == o->second);
            }
        }
        // The guns' magazines as saved.
        for (const auto& [gun, rounds] : magazines) {
            CAPTURE(gun);
            const auto it = player->character()->magazines.find(gun);
            REQUIRE(it != player->character()->magazines.end());
            CHECK(it->second == rounds);
        }
        // The rounds carried for each gun: m_iAmmo by its ammo type (one
        // spare .38 round in the unpatched game's autosave01).
        for (const auto& [gun, type] : ammo_types) {
            CAPTURE(gun);
            const int want = static_cast<std::size_t>(type) < spare.size() ? spare[static_cast<std::size_t>(type)] : 0;
            const auto it = player->character()->ammo.find(gun);
            CHECK((it == player->character()->ammo.end() ? 0 : it->second) == want);
        }
        // The props an input set in a sequence before the save, in it again,
        // as far through as saved (sp_theatre's stakes at sire_post).
        for (const Posed& p : posed) {
            const auto ids = session.world().find_by_name(p.name);
            if (ids.size() != 1) {
                continue; // Several of a name: which is which is not asked here.
            }
            const sim::Entity* e = session.world().entity(ids.front());
            const auto label = session.world().sequence_label(p.model, p.index);
            if (!e || !label || e->classname() != "prop_dynamic") {
                continue;
            }
            CAPTURE(p.name);
            REQUIRE(e->animation());
            CHECK(formats::iequals(e->animation()->sequence, *label));
            const float seconds = e->animation()->seconds;
            if (seconds > 0 && !e->animation()->loops) {
                CHECK(session.world().time() - e->animation()->started ==
                      doctest::Approx(p.cycle * seconds).epsilon(0.001));
            }
        }
        // What the player carries (the wallet and the keyring past the
        // tutorial's first minute).
        for (const std::string& item : owned) {
            CAPTURE(item);
            CHECK(player->character()->items.contains(item));
        }
        // The map's entities: nearly all found in the save, a few gone; those
        // made while playing made again where OpenBL can, the rest named.
        const auto& entities = session.loaded_entities();
        CHECK(entities.restored > 0);
        CHECK(entities.removed < entities.restored / 10);
        CHECK(entities.created + entities.left_out.size() == entities.unmatched_saved);
        CHECK(entities.events == events);
        CHECK(session.world().pending_events() >= events);
        std::map<std::string, int> left_out;
        for (const std::string& line : entities.left_out) {
            ++left_out[line.substr(0, line.find(' '))];
        }
        std::string left;
        for (const auto& [classname, n] : left_out) {
            left += " " + classname + " " + std::to_string(n);
        }
        MESSAGE(map << ": " << entities.restored << " entities restored, " << entities.removed << " removed, "
                    << entities.unmatched_saved << " saved entities spawned while playing (" << entities.created
                    << " made again; left out:" << left << "), " << entities.events << " events queued");
        // Every physics prop is where the save has it (54 in the tutorial,
        // most knocked about).
        // (Props of models the map has: not the gibs of broken ones.)
        std::size_t placed = 0, expected = 0;
        for (const auto& [want, model] : props) {
            bool known = false;
            for (const sim::EntityId id : session.world().find_by_class("prop_physics")) {
                known = known || formats::normalize_game_path(session.world().entity(id)->value("model")) == model;
            }
            if (!known) {
                continue;
            }
            ++expected;
            bool found = false;
            for (const sim::EntityId id : session.world().find_by_class("prop_physics")) {
                const formats::Vec3 at = session.world().entity(id)->position();
                if (std::abs(at[0] - want[0]) < 0.5f && std::abs(at[1] - want[1]) < 0.5f &&
                    std::abs(at[2] - want[2]) < 0.5f) {
                    found = true;
                    break;
                }
            }
            placed += found;
            if (!found) {
                MESSAGE("prop not placed: " << want[0] << " " << want[1] << " " << want[2]);
            }
        }
        CHECK(placed == expected);
        // Where the save stood the player is solid ground (an elevator where
        // the save has it): a second later it is still there.
        for (int t = 0; t < 60; ++t) {
            session.world().player()->move(session.world(), sim::UserCommand{}, 1.0f / 60.0f);
        }
        CHECK(std::abs(session.world().player()->feet()[2] - origin[2]) < 2.0f);
        // The scripts' globals came back.
        for (const auto& [name, value] : globals) {
            CAPTURE(name);
            CHECK(session.scripts().eval("G." + name) == std::to_string(value));
        }
        // Into another map the save holds, through one of this map's level
        // changes: it comes back as saved.
        std::string trigger, other;
        for (const sim::EntityId id : session.world().find_by_class("trigger_changelevel")) {
            const sim::Entity* t = session.world().entity(id);
            const std::string to = game::map_name(t->value("map"));
            if (other_maps.contains(to) && !t->targetname().empty()) {
                trigger = t->targetname();
                other = to;
                break;
            }
        }
        if (!trigger.empty()) {
            session.world().queue_input(trigger, "ChangeLevel", "", 0, sim::kNoEntity, sim::kNoEntity);
            REQUIRE(session.advance(0.1));
            CHECK(session.map() == other);
            const auto& there = session.loaded_entities();
            CHECK(there.restored > 0);
            MESSAGE(other << " entered from " << map << ": " << there.restored << " entities restored, "
                          << there.created << " made again, " << there.events << " events queued");
        }
    }
    MESSAGE(loaded << " saves loaded");
}

TEST_CASE("Creation wizard: questions to a clan, then its help") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto data = fs.read("vdata/system/charcreatewizard.txt");
    REQUIRE(data);
    const auto doc = formats::parse_keyvalues(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()));
    for (const std::uint32_t seed : {1u, 2u, 3u}) {
        CAPTURE(seed);
        game::Wizard w(doc, seed);
        w.start();
        REQUIRE(w.running());
        CHECK(w.current()->name == "Help_Popup0");
        // Always the first answer: questions, male, the fighting ones.
        int steps = 0;
        std::vector<std::string> path;
        while (w.running() && steps < 40) {
            const auto shown = w.shown_actions();
            REQUIRE_FALSE(shown.empty());
            path.push_back(w.current()->name);
            // The one numbered 1 (an action shown in another's place when
            // its prerequisites hold, as the third of the Combat questions).
            std::size_t pick = shown.front();
            for (const std::size_t a : shown) {
                if (w.current()->actions[a].text.starts_with("1.")) {
                    pick = a;
                    break;
                }
            }
            w.choose(pick);
            ++steps;
        }
        CHECK_FALSE(w.running());
        CHECK(w.gender() == 1);
        CHECK(w.trait_count("Combat") >= 1);
        CHECK(w.trait_count("Unarmed") >= 1);
        // Footage of the original answering 1 throughout: the same questions,
        // then Brujah or Gangrel, Brujah, and his help.
        REQUIRE(path.size() >= 9);
        CHECK(std::vector<std::string>(path.begin(), path.begin() + 9) ==
              std::vector<std::string>{"Help_Popup0", "Trait_Male_vs_Female", "Trait_Combat_vs_Non-Combat",
                                       "Trait_Social_vs_Stealth_vs_Intellect", "Trait_Unarmed_vs_Armed_vs_Ranged",
                                       "Trait_Combat_vs_Non-Combat", "Trait_Unarmed_vs_Armed_vs_Ranged", "Clan_Chooser",
                                       "Help_Popup0b"});
        CHECK(w.picked_clans() == std::pair<std::string, std::string>{"Player_Brujah", "Player_Gangrel"});
        CHECK(w.clan() == "Player_Brujah");
    }
    // The other way: straight to the sheet, nothing decided.
    game::Wizard w(doc);
    w.start();
    w.choose(w.shown_actions().at(1));
    CHECK_FALSE(w.running());
    CHECK(w.clan().empty());
}

TEST_CASE("Creation wizard: where answers' regions overlap, a click is the later one's") {
    // As Prelude II's first question, whose second answer's words lie in the
    // end of the first's region.
    const auto doc = formats::parse_keyvalues(R"(CharCreateWizard { Strings { PopUpGroups { Name0 Help } } Help {
        InternalName G
        Popup { InternalName Help_Popup0 Text a
            Action { Text "1. Import" Next a Region { X 30 Y 500 Width 965 Height 70 } }
            Action { Text "2. Create" Next b Region { X 30 Y 550 Width 965 Height 70 } }
            Action { Text "" Next c Region { X 30 Y 550 Width 965 Height 70 } } }
    } })");
    game::Wizard w(doc);
    w.start();
    REQUIRE(w.running());
    CHECK(w.action_at(200, 520) == 0u);
    CHECK(w.action_at(200, 560) == 1u); // On its words; the one without text is not there.
    CHECK(w.action_at(200, 610) == 1u);
    CHECK_FALSE(w.action_at(200, 640));
    CHECK_FALSE(w.action_at(10, 560));
}

TEST_CASE("Creation wizard: a pop-up without an image keeps the last one's") {
    const auto doc = formats::parse_keyvalues(R"(CharCreateWizard { Strings { PopUpGroups { Name0 Help } } Help {
        InternalName G
        Popup { InternalName Help_Popup0 Bkg_Image one Text a Action { Text go Next second } }
        Popup { InternalName second Text b Action { Text go Next third } }
        Popup { InternalName third Bkg_Image three Text c Action { Text end EndCharGenWiz 1 } }
    } })");
    game::Wizard w(doc);
    w.start();
    REQUIRE(w.running());
    CHECK(w.background() == "one");
    w.choose(0);
    REQUIRE(w.running());
    CHECK(w.current()->background.empty());
    CHECK(w.background() == "one");
    w.choose(0);
    REQUIRE(w.running());
    CHECK(w.background() == "three");
}

TEST_CASE("Level changes: refusing Jack's help leaves the tutorial for Santa Monica") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    // As a new game starts it: the character made.
    session.start("sp_tutorial_1", sim::Character::from_template(session.rules(), "Player_Malkavian", 0));
    REQUIRE(session.map() == "sp_tutorial_1");
    // Jack's conversation: "I don't need anyone's help. I'm outta here...",
    // then "See ya." (whose action is LeaveTutorialShort()).
    const auto jack = session.world().find_by_name("Jack");
    REQUIRE(jack.size() == 1);
    REQUIRE(session.start_dialogue(jack.front()));
    std::vector<std::string> said;
    for (int step = 0; step < 20 && session.dialogue(); ++step) {
        game::Dialogue& d = *session.dialogue();
        said.push_back(d.npc_text());
        if (d.waits()) {
            d.continue_();
            continue;
        }
        std::size_t pick = 0;
        for (std::size_t i = 0; i < d.replies().size(); ++i) {
            const std::string& t = d.replies()[i].text;
            if (t.find("I don't need anyone's help") != std::string::npos || t.find("See ya") != std::string::npos ||
                t.find("Leave me") != std::string::npos || t.find("no longer here") != std::string::npos ||
                t.find("Farewell") != std::string::npos) {
                pick = i;
            }
        }
        d.choose(pick);
    }
    CHECK_FALSE(session.dialogue());
    for (int i = 0; i < 40 && session.map() == "sp_tutorial_1"; ++i) {
        session.advance(0.1);
    }
    CHECK(session.map() == "sm_pawnshop_1");
    // In the flat: on the "newgame" landmark (spawnflag 1), wherever the
    // tutorial was left (the player's arrival, 0x101707c0).
    sim::World& haven = session.world();
    const formats::Vec3 feet = haven.player()->feet();
    CHECK(feet[0] == doctest::Approx(-1970.0f).epsilon(0.001));
    CHECK(feet[1] == doctest::Approx(-2586.0f).epsilon(0.001));
    // The desk drawer holds the $100 envelope (a logic_auto's
    // AddEntityToContainer as the map loads); taking it is cash.
    session.advance(0.1);
    const auto drawers = haven.find_by_name("haven_desk_drawer");
    REQUIRE(drawers.size() == 1);
    sim::Entity& drawer = *haven.entity(drawers.front());
    REQUIRE(drawer.contents());
    CHECK(*drawer.contents() == std::vector<std::string>{"item_m_money_envelope"});
    const int before = haven.player()->character()->money;
    CHECK(drawer.take_item(haven, 0, haven.player()->id()));
    CHECK(haven.player()->character()->money == before + 100);
    CHECK(drawer.contents()->empty());
}

// The tutorial's office (sp_tutorial_1): the door's OnOpen hides the whole
// window and shows the broken one, sends Jack in (TeleportToEntity) and sets
// G.Tut_Officedoor; an unnamed trigger_once across the room then has him start
// the conversation, at "Uhh...shortcut." (jack_tutorial.dlg 341, for
// G.Tut_Jack 4 and G.Tut_Officedoor 1).
TEST_CASE("Tutorial integration: the office door breaks the window, and Jack talks once the player is in") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sp_tutorial_1", sim::Character::from_template(session.rules(), "Player_Malkavian", 0));
    World& world = session.world();
    Player* player = world.player();
    REQUIRE(player);
    const EntityId jack = world.find_by_name("Jack").at(0);
    const EntityId solid = world.find_by_name("chopwndwsolid").at(0);
    const EntityId broken = world.find_by_name("chopwndwbroken").at(0);
    // As the tutorial leaves it after "Dumb frenzied Sabbat bastards..."
    // (G.Tut_Jack 4), Jack talking again since the porch (WillTalk 1).
    REQUIRE(session.scripts().exec("G.Tut_Jack = 4"));
    for (int i = 0; i < 20; ++i) {
        session.advance(0.1);
    }
    world.fire_input(jack, "WillTalk", "1", kNoEntity, kNoEntity);
    CHECK_FALSE(world.entity(solid)->hidden());
    CHECK(world.entity(broken)->hidden());
    const EntityId door = world.find_by_name("tutchopdoorc").at(0);
    world.fire_input(door, "Unlock", "", kNoEntity, kNoEntity);
    world.fire_input(door, "Open", "", player->id(), kNoEntity);
    for (int i = 0; i < 10; ++i) {
        session.advance(0.1);
    }
    CHECK(world.entity(solid)->hidden());
    CHECK_FALSE(world.entity(broken)->hidden());
    CHECK(world.entity(jack)->position()[0] == doctest::Approx(136));
    CHECK(world.entity(jack)->position()[1] == doctest::Approx(184));
    CHECK_FALSE(session.dialogue());
    // Walked south across the room (the trigger: y 243.5, x 112 to 352).
    for (float y = 300; y > 200; y -= 5) {
        REQUIRE(player->teleport(world, {232, y, 113}));
        world.update_touches();
        session.advance(0.05);
        if (y > 260) {
            CHECK_FALSE(session.dialogue());
        }
    }
    REQUIRE(session.dialogue());
    CHECK(session.dialogue()->npc_text().starts_with("Uhh...shortcut."));
}

// The Embrace (sp_theatre, theatre.py's courtroomSire): the sire and the
// two stakers are dressed by the player's clan and sex, SetModel by SetModel;
// a model the game does not have changes nothing (PrecacheModel fails).
TEST_CASE("Scripts: the Embrace dresses the sire and the stakers by the player's clan") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("sp_theatre");
    World& world = session.world();
    world.spawn_player();
    const auto model_of = [&](const char* name) {
        return formats::normalize_game_path(std::string(world.entity(world.find_by_name(name).at(0))->value("model")));
    };
    CHECK(model_of("Sire2") == "models/character/npc/common/doppleganger/doppleganger_male.mdl");
    (void)world.take_model_changes();
    REQUIRE(session.scripts().exec("courtroomSire()"));
    // A Brujah man: a Brujah woman sired him; a Malkavian and a Toreador stake him.
    CHECK(model_of("Sire2") == "models/character/pc/female/brujah/armor3/brujah_female_armor_3.mdl");
    CHECK(model_of("Vampire1_2") == "models/character/pc/male/malkavian/armor0/malkavian_male_armor_0.mdl");
    CHECK(model_of("Vampire2_2") == "models/character/pc/male/toreador/armor0/toreador_male_armor_0.mdl");
    CHECK(world.take_model_changes().size() == 3);
    REQUIRE(session.scripts().exec("Find('Sire2').SetModel('models/no/such/model.mdl')"));
    CHECK(model_of("Sire2") == "models/character/pc/female/brujah/armor3/brujah_female_armor_3.mdl");
    CHECK(world.take_model_changes().empty());
}

// New Game (client.dll's "map sp_genesisdevice_1"): the player starts in the
// genesis box's trigger, which sets the story to -5 and runs
// ccmd.createplayer (character creation). Creation's Accept gives the player
// the character made and sends "teleport_player firetrans": the trigger
// under the box changes the level to sp_theatre at the newgame landmark,
// which stands in the Embrace's trigger.
TEST_CASE("New Game: sp_genesisdevice_1 runs creation, then takes the player into the Embrace") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("sp_genesisdevice_1");
    session.world().update_touches();
    session.advance(0.0);
    CHECK(session.scripts().eval("G.Story_State") == "-5");
    const auto lines = session.scripts().take_console_commands();
    REQUIRE(lines.size() == 1);
    CHECK(lines[0] == "createplayer");
    // The trigger fires once (newplayer Toggles itself off).
    session.world().update_touches();
    session.advance(0.1);
    CHECK(session.scripts().take_console_commands().empty());
    CHECK(session.map() == "sp_genesisdevice_1");

    // Accept: a Gangrel man.
    session.give_player_character(Character::from_template(session.rules(), "Player_Gangrel", 1));
    CHECK_FALSE(session.world().teleport_player("no_such_entity"));
    REQUIRE(session.world().teleport_player("firetrans"));
    CHECK(session.world().player()->feet()[2] == doctest::Approx(-4.5f));
    session.world().update_touches();
    CHECK(session.advance(0.05));
    REQUIRE(session.map() == "sp_theatre");
    World& world = session.world();
    const Player& player = *world.player();
    REQUIRE(player.character());
    CHECK(clan_name(player.character()->current("Clan")) == "Gangrel");
    // On the landmark (spawnflag 1), lifted out of the floor it sits in.
    CHECK(player.feet()[0] == doctest::Approx(-4173.72f));
    CHECK(player.feet()[1] == doctest::Approx(1240.0f));
    CHECK(std::abs(player.feet()[2] - -313.849f) < 8.0f);
    // The Embrace begins: the sire dressed for a Gangrel man, the story at -3.
    world.update_touches();
    session.advance(0.05);
    CHECK(session.scripts().eval("G.Story_State") == "-3");
    const auto sire = world.find_by_name("Sire");
    REQUIRE(sire.size() == 1);
    CHECK(formats::normalize_game_path(std::string(world.entity(sire.front())->value("model"))) ==
          "models/character/pc/female/gangrel/armor2/gangrel_female_armor_2.mdl");
    session.advance(1.5);
    CHECK(world.camera_override().has_value());
}

TEST_CASE("OpenBL saves: a loaded game does not fire logic_auto's OnMapLoad again") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    // The tutorial's logic_auto (spawnflags 0) silences Jack on OnMapLoad
    // ("Jack,WillTalk,0"); the story lets him talk again. Saved and loaded,
    // he still talks, as in the original (vampire.dll 0x10130d40: a loaded
    // game fires it only with spawnflag 2).
    std::string text;
    {
        game::Session session(fs, {"Malkavian", false, [](std::string_view) {}, {}});
        session.start("sp_tutorial_1");
        session.advance(0.5);
        const auto jack = session.world().find_by_name("Jack");
        REQUIRE(jack.size() == 1);
        CHECK_FALSE(session.world().entity(jack.front())->talks());
        REQUIRE(session.scripts().exec("G.Tut_Jack = 8"));
        session.world().fire_input(jack.front(), "WillTalk", "1", kNoEntity, kNoEntity);
        session.advance(0.1);
        REQUIRE(session.world().entity(jack.front())->talks());
        text = session.save_game({0.0f, 0.0f}, "Tutorial");
    }
    game::Session session(fs, {"Malkavian", false, [](std::string_view) {}, {}});
    session.load_game(text);
    session.advance(1.0);
    const auto jack = session.world().find_by_name("Jack");
    REQUIRE(jack.size() == 1);
    CHECK(session.world().entity(jack.front())->talks());
    CHECK(session.start_dialogue(jack.front()));
}

// Mercurio's door (sm_hub_1's apartment_door_left) names its linked door
// "func_door_rotating", a classname: the original's FindEntityByName finds
// no door of that name and links none. Opened, it takes the player to
// Mercurio's (sm_apartment_1), not through every rotating door in the hub.
TEST_CASE("Session: Mercurio's door leads to his apartment, and back to the hub") {
    auto game = test::game_dir();
    if (!game) {
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    session.advance(0.5);
    sim::World& hub = session.world();
    const sim::EntityId door = hub.find("apartment_door_left").front();
    hub.fire_input(door, "Open", "", hub.player()->id(), hub.player()->id());
    for (int i = 0; i < 60 && session.map() == "sm_hub_1"; ++i) {
        session.advance(0.1);
    }
    CHECK(session.map() == "sm_apartment_1");
    // Back out to the hub: it stays there (no door left swinging).
    session.world().fire_input(session.world().find("ApartmentTeleport1").front(), "ChangeNow", "",
                               session.world().player()->id(), sim::kNoEntity);
    for (int i = 0; i < 60 && session.map() == "sm_apartment_1"; ++i) {
        session.advance(0.1);
    }
    for (int i = 0; i < 40; ++i) {
        session.advance(0.1);
    }
    CHECK(session.map() == "sm_hub_1");
}

// la_hub_1's two doors into the Ventrue tower open together, and each sends
// ChangeNow to both trig_LA_to_1 (the lobby) and trig_LA_to_1b (the endgame's
// lobby, with its SWAT), the right one's to trig_LA_to_1b first. That one is
// hidden until the endgame, and a hidden entity takes no input but
// ScriptUnhide (CBaseEntity::AcceptInput, vampire.dll 0x100abc90). OpenBL
// delivered it, so the player always walked into la_ventruetower_1b.
TEST_CASE("Level changes: la_hub_1's doors into the Ventrue tower lead to its lobby, not the endgame's hidden one") {
    auto game = test::game_dir();
    if (!game) {
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    for (const char* name : {"VentrueTowerdrr", "VentrueTowerdrl"}) {
        CAPTURE(name);
        game::Session session(gfs, {});
        session.start("la_hub_1");
        sim::World& hub = session.world();
        REQUIRE(hub.entity(hub.find("trig_LA_to_1b").front())->script_hidden());
        hub.fire_input(hub.find(name).front(), "Open", "", hub.player()->id(), hub.player()->id());
        for (int i = 0; i < 60 && session.map() == "la_hub_1"; ++i) {
            session.advance(0.1);
        }
        CHECK(session.map() == "la_ventruetower_1");
    }

    // The sewer manhole's endgame way in, trigger_ventrue_combat: refused
    // while hidden (but handled, as the original's), taken once shown.
    game::Session session(gfs, {});
    session.start("la_hub_1");
    sim::World& hub = session.world();
    const EntityId endgame = hub.find("trigger_ventrue_combat").front();
    REQUIRE(hub.entity(endgame)->script_hidden());
    CHECK(hub.fire_input(endgame, "ChangeNow", "", hub.player()->id(), kNoEntity));
    CHECK_FALSE(hub.take_level_change());
    CHECK(hub.fire_input(endgame, "scriptunhide", "", kNoEntity, kNoEntity)); // Without case.
    CHECK_FALSE(hub.entity(endgame)->script_hidden());
    CHECK_FALSE(hub.entity(endgame)->hidden());
    hub.fire_input(endgame, "ChangeNow", "", hub.player()->id(), kNoEntity);
    const auto change = hub.take_level_change();
    REQUIRE(change);
    CHECK(change->map == "la_ventruetower_1b");
}

TEST_CASE("Level changes: who leaves crouched arrives crouched, and who was getting up arrives standing") {
    const Rules rules = test::character_rules();
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "info_landmark" "targetname" "door" "origin" "100 0 0" }
)");
    for (const bool crouched : {true, false}) {
        World to(bsp);
        to.set_rules(&rules);
        to.start(false);
        LevelChange change;
        change.map = "next_map";
        change.landmark = "door";
        const Player& arrived = to.arrive(change, Character::from_template(rules, "Player_Malkavian", 1), crouched);
        CHECK(arrived.crouched() == crouched);
        CHECK(arrived.going_crouched() == crouched);
        CHECK(arrived.maxs()[2] == (crouched ? 36.0f : 72.0f));
    }
}

TEST_CASE("Outputs: of one time, the last the map lists is sent first") {
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "logic_relay" "targetname" "relay" "OnTrigger" ",,,0,-1,first()," "OnTrigger" ",,,0,-1,second(),"
  "OnTrigger" ",,,0.5,-1,later()," "OnTrigger" ",,,0,1,once()," }
)");
    RecordingScriptHost scripts;
    World world(bsp, &scripts);
    world.start();
    world.queue_input("relay", "Trigger", "", 0, kNoEntity, kNoEntity);
    world.advance(1.0);
    REQUIRE(scripts.calls.size() == 4);
    CHECK(scripts.calls[0].statement == "once()");
    CHECK(scripts.calls[1].statement == "second()");
    CHECK(scripts.calls[2].statement == "first()");
    CHECK(scripts.calls[3].statement == "later()");
    world.queue_input("relay", "Trigger", "", 0, kNoEntity, kNoEntity);
    world.advance(1.0);
    REQUIRE(scripts.calls.size() == 7); // (Once, and gone.)
    CHECK(scripts.calls[4].statement == "second()");
}

// The owner's report: the Unofficial Patch's "press the skip button" had no
// button, for a new mod set starts from the settings of the game without mods.
TEST_CASE("Options: a mod's new commands come on the keys it gives them, over no key the player chose") {
    const auto root = std::filesystem::temp_directory_path() / "openbl_mod_keys";
    std::filesystem::remove_all(root);
    const auto put = [&](const char* path, const char* text) {
        std::filesystem::create_directories((root / path).parent_path());
        std::ofstream(root / path) << text;
    };
    put("Vampire/cfg/default.cfg", "unbindall\nbind \"p\" \"vphysicshand\"\nbind \"f\" \"+feed\"\nbind \"w\" \"+forward\"\n");
    put("Vampire/scripts/kb_act.lst", "\"+feed\" \"Feed\"\n\"+forward\" \"Forward\"\n\"+strafe\" \"Strafe\"\n");
    put("Mod/cfg/default.cfg", "unbindall\nbind \"p\" \"skip\"\nbind \"f\" \"vm_feed\"\nbind \"w\" \"+forward\"\n"
                               "bind \"g\" \"vm_passives\"\nbind \"END\" \"+strafe\"\nbind \"t\" \"toggleuiside\"\n");
    formats::write_vpk(root / "Vampire" / "pack000.vpk", {});
    const vfs::GameFileSystem fs(root, {"Mod"}), plain(root);
    const auto keys_over = [](const vfs::GameFileSystem& files, const char* saved) {
        game::Bindings b;
        b.run(saved, nullptr);
        b.add_mod_keys(files);
        return b;
    };
    const char* kGame = "unbindall\nbind \"p\" \"vphysicshand\"\nbind \"f\" \"+feed\"\nbind \"w\" \"+forward\"\n";
    const auto b = keys_over(fs, kGame);
    CHECK(b.command("p") == "skip");
    CHECK(b.command("g") == "vm_passives");
    CHECK(b.command("t") == "toggleuiside");
    CHECK(b.command("f") == "+feed"); // A key the game's own page lists stays the game's.
    CHECK(b.command("END").empty());  // So does a command of the game's without a key.
    // Keys of the player's own choice stay, and a command that has a key gets no other.
    const auto own = keys_over(fs, "unbindall\nbind \"p\" \"+jump\"\nbind \"k\" \"vm_passives\"\n");
    CHECK(own.command("p") == "+jump");
    CHECK(own.keys("skip").empty());
    CHECK(own.command("g").empty());
    // Without mods, nothing.
    CHECK(keys_over(plain, kGame).command("p") == "vphysicshand");
    // Marked in what is written, and read over like any comment.
    const std::string text = game::config_text(b, game::Settings{});
    CHECK(text.find(game::kModKeysMark) != std::string::npos);
    game::Bindings again;
    again.run(text, nullptr);
    CHECK(again == b);
}

// Clan Quest Mod Upgraded binds q at each start, and Antitribu y.
TEST_CASE("Options: cover is on Y, on Q where a mod has Y, and settings with it on Q move over") {
    if (!game::kWallCover) {
        return;
    }
    const auto root = std::filesystem::temp_directory_path() / "openbl_cover_key";
    std::filesystem::remove_all(root);
    const auto put = [&](const char* path, const char* text) {
        std::filesystem::create_directories((root / path).parent_path());
        std::ofstream(root / path) << text;
    };
    put("Vampire/cfg/default.cfg", "unbindall\nbind \"w\" \"+forward\"\n");
    put("HasQ/cfg/autoexec.cfg", "bind \"q\" \"-getbehindall\"\n");
    put("HasY/cfg/autoexec.cfg", "bind \"y\" \"cl_showpos 1\" \n");
    formats::write_vpk(root / "Vampire" / "pack000.vpk", {});
    const vfs::GameFileSystem plain(root), has_q(root, {"HasQ"}), has_y(root, {"HasY"});
    using Keys = std::vector<std::string>;
    CHECK(game::Bindings::defaults(plain).keys("takecover") == Keys{"y"});
    CHECK(game::Bindings::defaults(has_q).keys("takecover") == Keys{"y"});
    CHECK(game::Bindings::defaults(has_y).keys("takecover") == Keys{"q"});
    const auto moved = [](const vfs::GameFileSystem& files, const char* saved) {
        game::Bindings b;
        b.run(saved, nullptr);
        b.move_cover(files);
        return b;
    };
    const auto b = moved(plain, "bind \"q\" \"takecover\"\n");
    CHECK(b.keys("takecover") == Keys{"y"});
    CHECK(b.command("q").empty());
    CHECK(moved(has_y, "bind \"q\" \"takecover\"\n").keys("takecover") == Keys{"q"});
    // The mod had taken it.
    CHECK(moved(has_q, "bind \"q\" \"-getbehindall\"\n").keys("takecover") == Keys{"y"});
    // The player's choices stay: another key, none, and something else on y.
    CHECK(moved(plain, "bind \"g\" \"takecover\"\n").keys("takecover") == Keys{"g"});
    CHECK(moved(plain, "bind \"w\" \"+forward\"\n").keys("takecover").empty());
    const auto own = moved(plain, "bind \"q\" \"takecover\"\nbind \"y\" \"+jump\"\n");
    CHECK(own.command("y") == "+jump");
    CHECK(own.keys("takecover") == Keys{"q"});
    // Marked in what is written: done once.
    CHECK(game::config_text(b, game::Settings{}).find(game::kCoverKeyMark) != std::string::npos);
}

TEST_CASE("The load menu's list reads the beginning of a save, and the whole of one that tells less there") {
    using namespace openbl::formats;
    // The root's values before its first block, whatever follows.
    const auto head = read_state_head("\"OpenBLSave\"\n{\n\t\"title\" \"A %7Bb%7D\"\n\t\"map\" \"m\"\n\t\"mods\"\n\t{\n\t\t\"x");
    REQUIRE(head);
    CHECK(head->key == "OpenBLSave");
    REQUIRE(head->children.size() == 2);
    CHECK(value_of(*head, "title") == "A {b}");
    CHECK(value_of(*head, "map") == "m");
    CHECK(read_state_head("\"R\"\n{\n\t\"b\"\n\t{\n")->children.empty()); // A block first.
    CHECK(read_state_head("\"R\"\n{\n\t\"a\" \"1\"\n}\n")->children.size() == 1); // No block at all.
    CHECK_FALSE(read_state_head("\"R\"\n{\n\t\"a\" \"1\"\n")); // Cut short.
    CHECK_FALSE(read_state_head(""));

    const auto dir = std::filesystem::temp_directory_path() / "openbl_test_save_heads";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto write = [&](const char* name, bool early) {
        KvNode root;
        root.key = "OpenBLSave";
        root.is_block = true;
        add_value(root, "title", name);
        add_value(root, "map", "sm_apartment_1");
        if (early) {
            add_number(root, "play_time", 3720);
        }
        KvNode& maps = add_block(root, "maps");
        for (int i = 0; i < 3000; ++i) {
            add_value(maps, "title", "not this one");
        }
        if (!early) {
            add_number(root, "play_time", 3720);
        }
        std::ofstream(dir / (std::string(name) + ".oblsave"), std::ios::binary) << write_state_tree(root);
    };
    write("early", true);
    write("late", false);
    std::ofstream(dir / "broken.oblsave", std::ios::binary) << "nothing";
    const auto list = game::list_saves(dir, {{"sm_apartment_1", "Haven"}});
    REQUIRE(list.size() == 2);
    for (const auto& s : list) {
        CHECK(s.openbl);
        CHECK((s.name == "early" || s.name == "late"));
        CHECK(s.map == "Haven");
        CHECK(s.elapsed == "62:00"); // Minutes and seconds.
    }
    std::filesystem::remove_all(dir);
}
