// The smaller map classes, one or two entities each in the shipped maps
// (docs/scripting/unbuilt_classes.md had them before they were built).

#include "openbl/formats/bsp.hpp"
#include "openbl/game/screen_shake.hpp"
#include "openbl/sim/env_particle.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <map>
#include <memory>
#include <string>

using namespace openbl;

namespace {

// A map running, the player in it, and the inputs sent.
struct MapRun {
    vfs::GameFileSystem fs;
    sim::Rules rules;
    formats::BspFile bsp;
    std::unique_ptr<sim::World> world;
    std::map<std::string, int> sent;

    MapRun(const std::filesystem::path& dir, const std::string& map)
        : fs(dir), rules(sim::Rules::load(fs)), bsp(formats::parse_bsp(*fs.read("maps/" + map + ".bsp"))) {
        world = std::make_unique<sim::World>(bsp);
        world->set_files(&fs);
        world->set_rules(&rules);
        world->set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world->start();
        world->spawn_player();
        world->advance(0.1);
        world->set_trace([this](const sim::TraceEntry& t) {
            if (!t.script) {
                ++sent[std::string(t.target) + "." + std::string(t.input)];
            }
        });
    }
    sim::EntityId only(const char* name) const {
        const auto ids = world->find_by_name(name);
        REQUIRE(ids.size() == 1);
        return ids[0];
    }
    int take(const std::string& key) {
        const int n = sent[key];
        sent.erase(key);
        return n;
    }
    void send(sim::EntityId to, const char* input, const char* parameter = "") {
        world->fire_input(to, input, parameter, sim::kNoEntity, sim::kNoEntity);
        world->advance(0.01);
    }
};

} // namespace

TEST_CASE("trigger_checkvolume: the warehouse blast whites the screen of a player inside") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    MapRun run(*dir, "sm_warehouse_1");
    const sim::EntityId volume = run.only("explosion_playervolume");
    const auto box = run.world->entity_box(volume);
    REQUIRE(box);
    sim::Player& player = *run.world->player();
    // Outside it (where the player starts): nothing.
    run.send(volume, "CheckNow");
    CHECK(run.take("explosion_fade.Fade") == 0);
    // Inside: once per check.
    // On the floor below the box's middle.
    const float x = (box->first[0] + box->second[0]) / 2, y = (box->first[1] + box->second[1]) / 2;
    const sim::Trace down = run.world->trace({x, y, box->second[2] - 1}, {x, y, box->first[2] - 512}, {-16, -16, 0},
                                             {16, 16, 72}, sim::contents::PlayerSolid);
    INFO("box " << box->first[0] << " " << box->first[1] << " " << box->first[2] << " .. " << box->second[0] << " "
                << box->second[1] << " " << box->second[2] << " floor " << down.end[2]);
    REQUIRE(player.teleport(*run.world, {x, y, down.end[2] + 1}));
    run.send(volume, "CheckNow");
    CHECK(run.take("explosion_fade.Fade") == 1);
    // Disabled: nothing.
    run.send(volume, "Disable");
    run.send(volume, "CheckNow");
    CHECK(run.take("explosion_fade.Fade") == 0);
}

TEST_CASE("trigger_autosave: the player walking in saves the game, once") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    MapRun run(*dir, "sp_tutorial_1");
    const sim::EntityId volume = run.only("trig_autosave");
    const auto box = run.world->entity_box(volume);
    REQUIRE(box);
    CHECK_FALSE(run.world->take_autosave());
    const float x = (box->first[0] + box->second[0]) / 2, y = (box->first[1] + box->second[1]) / 2;
    bool in = false;
    for (float z = box->first[2]; z < box->second[2] && !in; z += 4) {
        in = run.world->player()->teleport(*run.world, {x, y, z});
    }
    REQUIRE(in);
    run.world->update_touches(); // As the player's move does.
    CHECK(run.world->take_autosave());
    CHECK(run.world->entity(volume)->removed());
    run.world->update_touches();
    run.world->advance(0.1);
    CHECK_FALSE(run.world->take_autosave());
}

TEST_CASE("game_text: DisplayWindow opens the player's info window with its message, closed after its hold") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    MapRun run(*dir, "sm_warehouse_1");
    sim::World& world = *run.world;
    const sim::EntityId text = run.only("explosion_event_text");
    world.take_info_windows();
    // Not for anyone but the player.
    world.fire_input(text, "DisplayWindow", {}, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.01);
    CHECK(world.take_info_windows().empty());
    world.fire_input(text, "DisplayWindow", {}, world.player()->id(), sim::kNoEntity);
    world.advance(0.01);
    auto shown = world.take_info_windows();
    REQUIRE(shown.size() == 1);
    CHECK(shown[0].open);
    CHECK(shown[0].text == "This lever will set off the explosion event");
    // Its holdtime, 6 s: then closed.
    for (int i = 0; i < 58; ++i) {
        world.advance(0.1);
    }
    CHECK(world.take_info_windows().empty());
    for (int i = 0; i < 4; ++i) {
        world.advance(0.1);
    }
    shown = world.take_info_windows();
    REQUIRE(shown.size() == 1);
    CHECK_FALSE(shown[0].open);
}

TEST_CASE("env_particle_hud: TurnOn puts the Ocean House's flash on the player's screen") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    MapRun run(*dir, "sm_oceanhouse_2");
    sim::World& world = *run.world;
    const sim::EntityId flash = run.only("Teleport_Effect");
    const auto* e = dynamic_cast<const sim::EnvParticle*>(world.entity(flash));
    REQUIRE(e);
    CHECK(e->hud());
    CHECK(e->on_screen()); // ScreenCenter, 14.
    CHECK(e->hud_draw_third());
    CHECK_FALSE(e->on());
    run.send(flash, "TurnOn");
    CHECK(e->on());
    CHECK(e->starts() == 1);
    CHECK(e->attached() == world.player()->id());
    // One with a world attach type is removed as it spawns.
    formats::BspEntityPairs pairs{{"classname", "env_particle_hud"},
                                  {"targetname", "bad_hud"},
                                  {"attach_type", "0"},
                                  {"particle_definition", "particles/Ethereal_HUD_boom-emitter.txt"}};
    const sim::EntityId bad = world.create(pairs);
    world.spawn(bad);
    CHECK((world.entity(bad) == nullptr || world.entity(bad)->removed()));
}

TEST_CASE("env_spark: the forklift's spark is registered and takes its inputs") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    MapRun run(*dir, "sm_warehouse_1");
    sim::Entity* spark = run.world->entity(run.only("forky_spark"));
    REQUIRE(spark);
    CHECK((spark->spawnflags() & 64) == 0); // Not started: it never sparks in vanilla.
    CHECK(spark->input(*run.world, "StartSpark", "", sim::kNoEntity, sim::kNoEntity));
    CHECK(spark->input(*run.world, "SparkOnce", "", sim::kNoEntity, sim::kNoEntity));
    CHECK(spark->input(*run.world, "StopSpark", "", sim::kNoEntity, sim::kNoEntity));
}

// docs/scripting/triggers.md#a-teleports-crossfade.
TEST_CASE("trigger_teleport: past a landmark the player keeps their place, facing and speed, and the place left fades out") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    // The Warrens' shaft: from about SewerPoint1A, in the upper sewer, to
    // SewerPoint1B in the lower one, in 2 seconds.
    MapRun run(*dir, "hw_warrens_2");
    sim::World& world = *run.world;
    sim::Player& player = *world.player();
    CHECK_FALSE(world.crossfade());
    const formats::Vec3 above = world.entity(run.only("SewerPoint1A"))->position();
    const formats::Vec3 below = world.entity(run.only("SewerPoint1B"))->position();
    sim::EntityId shaft = sim::kNoEntity;
    for (const sim::EntityId id : world.find_by_class("trigger_teleport")) {
        if (world.entity(id)->value("target") == "SewerPoint1B") {
            shaft = id;
        }
    }
    REQUIRE(shaft != sim::kNoEntity);
    const auto box = world.entity_box(shaft);
    REQUIRE(box);
    const formats::Vec3 at{(box->first[0] + box->second[0]) / 2, (box->first[1] + box->second[1]) / 2, box->second[2] - 1};
    player.teleport(world, at);
    const formats::Vec3 in = player.feet();
    player.set_velocity({30, 0, -300});
    world.update_touches();
    const formats::Vec3 out = player.feet();
    for (std::size_t k = 0; k < 2; ++k) {
        CHECK(std::abs((out[k] - below[k]) - (in[k] - above[k])) <= 1.0f);
    }
    CHECK(std::abs((out[2] - below[2]) - (in[2] - above[2])) <= 64.0f); // (Lifted out of what is solid.)
    CHECK(player.velocity()[0] == doctest::Approx(30.0f));
    CHECK(player.velocity()[2] == doctest::Approx(-300.0f));
    CHECK_FALSE(player.take_view_yaw()); // The two points face alike.
    auto cross = world.crossfade();
    REQUIRE(cross);
    CHECK(cross->share == doctest::Approx(1.0f));
    CHECK(cross->from == above);
    CHECK(cross->to == below);
    CHECK(cross->yaw == doctest::Approx(0.0f));
    world.advance(1.0);
    cross = world.crossfade();
    REQUIRE(cross);
    CHECK(cross->share == doctest::Approx(0.5f).epsilon(0.05));
    CHECK(player.feet()[2] < below[2] + 100.0f); // Not sent back up by the trigger down there.
    world.advance(1.1);
    CHECK_FALSE(world.crossfade());
}

TEST_CASE("trigger_impact: the Malkavian teleport's blast kicks the view of a player inside") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    MapRun run(*dir, "la_malkavian_4");
    const sim::EntityId impact = run.only("teleport_explosion_impact");
    const auto box = run.world->entity_box(impact);
    REQUIRE(box);
    sim::Player& player = *run.world->player();
    // Outside it (where the player starts): no kick.
    run.send(impact, "Impact");
    CHECK(run.world->take_view_kicks().empty());
    // Inside (where burningroomteleportb sends the player): angles 0 270 0
    // (forward -Y), magnitude 500, viewkick 0.05: 2.5 degrees down.
    const float x = (box->first[0] + box->second[0]) / 2, y = (box->first[1] + box->second[1]) / 2;
    const sim::Trace down = run.world->trace({x, y, box->second[2] - 1}, {x, y, box->first[2] - 512}, {-16, -16, 0},
                                             {16, 16, 72}, sim::contents::PlayerSolid);
    REQUIRE(player.teleport(*run.world, {x, y, down.end[2] + 1}));
    run.send(impact, "Impact");
    const auto kicks = run.world->take_view_kicks();
    REQUIRE(kicks.size() == 1);
    CHECK(kicks[0][0] == doctest::Approx(2.5f));
    CHECK(kicks[0][1] == 0.0f);
    // No magnitude: none.
    run.send(impact, "SetMagnitude", "0");
    run.send(impact, "Impact");
    CHECK(run.world->take_view_kicks().empty());
}

TEST_CASE("game_ui: the downtown placeholder's pc_control opens its sign and closes it on attack") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    MapRun run(*dir, "la_hub_1");
    const sim::EntityId ui = run.only("pc_control");
    const sim::EntityId player = run.world->player()->id();
    // Only the player activates it.
    run.send(ui, "Activate");
    CHECK(run.take("popup.OpenWindow") == 0);
    run.world->fire_input(ui, "Activate", "", player, sim::kNoEntity);
    run.world->advance(0.01);
    CHECK(run.take("popup.OpenWindow") == 1);
    // Buttons held but none pressed: nothing.
    run.world->set_player_buttons(sim::World::kButtonAttack, 0);
    run.world->advance(0.05);
    CHECK(run.take("popup.CloseWindow") == 0);
    // Attack pressed: PressedAttack, once.
    run.world->set_player_buttons(sim::World::kButtonAttack, sim::World::kButtonAttack);
    run.world->advance(0.05);
    run.world->advance(0.05);
    CHECK(run.take("popup.CloseWindow") == 1);
    // Deactivated half a second later: attack does nothing more.
    run.world->advance(0.6);
    CHECK(run.take("pc_control.Deactivate") == 1);
    run.world->set_player_buttons(sim::World::kButtonAttack, sim::World::kButtonAttack);
    run.world->advance(0.05);
    CHECK(run.take("popup.CloseWindow") == 0);
    // Deactivate from anyone but its player is ignored; Activate again works.
    run.world->fire_input(ui, "Activate", "", player, sim::kNoEntity);
    run.world->advance(0.01);
    CHECK(run.take("popup.OpenWindow") == 1);
    run.send(ui, "Deactivate");
    run.world->set_player_buttons(0, sim::World::kButtonAttack);
    run.world->advance(0.05);
    CHECK(run.take("popup.CloseWindow") == 1);
}

TEST_CASE("env_floating_camera: the Elizabeth Dane's waves raise and roll the view") {
    // Ship_Float's keys: amplitude 3, frequency 3, duration 2, yaw 195.
    // A quarter turn in (since = pi): risen 3 units, not rolled.
    const game::ShakeOffset top = game::floating_camera(3, 3, 2, 195, 3.14159265f, 0);
    CHECK(top.offset[2] == doctest::Approx(3.0f));
    CHECK(top.roll == doctest::Approx(0.0f).epsilon(0.001));
    // At the start, looking 90 degrees past the ship's yaw: the whole roll.
    CHECK(game::floating_camera(3, 3, 2, 195, 0, 255).roll == doctest::Approx(3.0f).epsilon(0.001));
    // Looking along it: none; looking the other way: rolled back.
    CHECK(game::floating_camera(3, 3, 2, 195, 0, 165).roll == doctest::Approx(0.0f).epsilon(0.001));
    CHECK(game::floating_camera(3, 3, 2, 195, 0, 75).roll == doctest::Approx(-3.0f).epsilon(0.001));
    // A key at 0: still.
    CHECK(game::floating_camera(3, 0, 2, 195, 1, 255).roll == 0.0f);

    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    MapRun run(*dir, "la_dane_1");
    // The map's logic_auto starts them as it loads.
    const auto& waves = run.world->floating_camera();
    REQUIRE(waves);
    CHECK(waves->amplitude == 3.0f);
    CHECK(waves->frequency == 3.0f);
    CHECK(waves->duration == 2.0f);
    CHECK(waves->yaw == 195.0f);
    run.send(run.only("Ship_Float"), "StopWaves");
    CHECK_FALSE(run.world->floating_camera());
    run.send(run.only("Ship_Float"), "StartWaves");
    REQUIRE(run.world->floating_camera());
    CHECK(run.world->floating_camera()->start == doctest::Approx(run.world->time()).epsilon(0.05));
}

TEST_CASE("prop_physics_contested: the rusted handrail holds until someone strong enough pulls it free") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    MapRun run(*dir, "sm_hub_1");
    run.world->load_prop_collision(run.fs); // Where the bodies of props are made.
    const auto rails = run.world->find_by_name("breakable_rail");
    REQUIRE(rails.size() == 2);
    const sim::EntityId rail = rails[0];
    REQUIRE(run.world->physics().has(rail));
    CHECK(run.world->physics().body(rail)->frozen); // Held from the start.
    sim::Player& player = *run.world->player();
    sim::Character& me = *player.character();
    run.world->take_infobars();
    run.world->take_view_kicks();
    // Strength 1 (required_strength 2): too heavy, still held.
    me.set("Strength", 1);
    CHECK(run.world->entity(rail)->use(*run.world, player.id()));
    run.world->advance(0.01);
    const auto said = run.world->take_infobars();
    REQUIRE(said.size() == 1);
    CHECK(said[0].type == "Physics_Hand_Object_Too_Heavy");
    CHECK(run.world->physics().body(rail)->frozen);
    CHECK(run.take("broken_bar_inspection.Kill") == 0);
    // Strength 3: pulled free. OnBreakConstraint kills the inspection
    // glint; the view is punched and the player pushed back.
    me.set("Strength", 3);
    run.world->entity(rail)->use(*run.world, player.id());
    run.world->advance(0.01);
    CHECK_FALSE(run.world->physics().body(rail)->frozen);
    CHECK(run.take("broken_bar_inspection.Kill") == 1);
    CHECK(run.world->take_view_kicks().size() == 1);
    // Once free it is a physics prop like any: no second pull.
    run.world->physics().drop(*run.world);
    run.world->entity(rail)->use(*run.world, player.id());
    run.world->advance(0.01);
    CHECK(run.take("broken_bar_inspection.Kill") == 0);
    CHECK(run.world->take_view_kicks().empty());
}
