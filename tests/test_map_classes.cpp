// The smaller map classes, one or two entities each in the shipped maps
// (docs/scripting/unbuilt_classes.md had them before they were built).

#include "openbl/formats/bsp.hpp"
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
