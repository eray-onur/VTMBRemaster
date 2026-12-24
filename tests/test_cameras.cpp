#include "openbl/formats/bsp.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/npc_camera.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/security_camera.hpp"
#include "openbl/sim/squads.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace openbl;

namespace {

formats::BspFile map_from(std::string_view entities) {
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(entities);
    return bsp;
}

sim::EntityId named(const sim::World& world, std::string_view name) {
    const auto ids = world.find(name);
    REQUIRE(ids.size() == 1);
    return ids[0];
}

} // namespace

TEST_CASE("Cameras: an NPC with no body, in its squad with the NPCs in id order, eyes at its origin") {
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "npc_VHumanCombatant" "targetname" "a" "squadname" "eyes" "origin" "0 0 0" }
{ "classname" "npc_VCamera" "targetname" "cam" "squadname" "EYES" "origin" "50 60 70" "angles" "0 90 0" }
{ "classname" "npc_VHumanCombatant" "targetname" "b" "squadname" "eyes" "origin" "100 0 0" }
{ "classname" "npc_VCamera" "targetname" "lone" "origin" "0 0 0" }
)");
    sim::World world(bsp);
    world.start();
    world.advance(0.1);
    const sim::EntityId a = named(world, "a"), cam = named(world, "cam"), b = named(world, "b"),
                        lone = named(world, "lone");
    REQUIRE(dynamic_cast<sim::NpcCamera*>(world.entity(cam)));
    CHECK(sim::camera_npc_class("npc_VCamera"));
    CHECK(sim::camera_npc_class("npc_vcamerasecurity"));
    // Not a character: no sheet, so nothing fights, hurts or feeds on it.
    CHECK_FALSE(sim::npc_character_class(world.entity(cam)->classname()));
    CHECK(world.character(cam) == nullptr);
    // Its class joins squads (bits_CAP_SQUAD), met in the map's order.
    CHECK(world.squads().listed("eyes") == std::vector<sim::EntityId>{a, cam, b});
    CHECK(world.squads().squad_of(lone).empty());
    // Its eyes are its origin (null.mdl, its hull never sized).
    const formats::Vec3 eye = sim::npc_eye(world, *world.entity(cam));
    CHECK(eye == formats::Vec3{50, 60, 70});
    // TweakParam, as every NPC's.
    world.fire_input(cam, "TweakParam", "SQUAD other", sim::kNoEntity, sim::kNoEntity);
    CHECK(world.squads().squad_of(cam) == "other");
    CHECK(world.squads().listed("eyes") == std::vector<sim::EntityId>{a, b});
    world.fire_input(cam, "TweakParam", "VISION 800", sim::kNoEntity, sim::kNoEntity);
    CHECK(world.entity(cam)->value("vision") == "800");
}

TEST_CASE("Cameras integration: the warehouse's camera finds the player, and its squad knows") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    sim::World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    std::vector<std::string> inputs;
    world.set_trace([&](const sim::TraceEntry& t) {
        if (!t.script) {
            inputs.push_back(std::string(t.target) + "." + std::string(t.input) + "(" +
                             std::string(t.parameter) + ")");
        }
    });
    const auto count = [&](std::string_view what) {
        return std::count(inputs.begin(), inputs.end(), std::string(what));
    };
    world.start();
    sim::Player& player = world.spawn_player();
    const formats::Vec3 start = player.feet();
    world.advance(0.1);
    const sim::EntityId cam = named(world, "ware1a cammera");
    auto* camera = dynamic_cast<sim::NpcCamera*>(world.entity(cam));
    REQUIRE(camera);
    CHECK(world.squads().squad_of(cam) == "ware1a");
    const auto thugs = world.find_by_name("Thugs_Inside_JDA");
    REQUIRE(thugs.size() == 2);
    CHECK(world.squads().same_squad(cam, thugs[0]));

    // The player before it, within its 500 units, nothing between.
    const formats::Vec3 at = world.entity(cam)->position();
    const float r = world.entity(cam)->yaw() / 57.29578f;
    bool placed = false;
    for (const float d : {300.0f, 250.0f, 350.0f, 200.0f, 400.0f, 150.0f}) {
        const formats::Vec3 over{at[0] + d * std::cos(r), at[1] + d * std::sin(r), at[2]};
        const sim::Trace floor = world.trace(over, {over[0], over[1], over[2] - 300}, {0, 0, 0}, {0, 0, 0},
                                             sim::contents::Solid, cam);
        if (floor.fraction >= 1.0f || floor.start_solid) {
            continue;
        }
        const formats::Vec3 feet{over[0], over[1], floor.end[2] + 1};
        const sim::Trace sight = world.trace(at, {feet[0], feet[1], feet[2] + 36}, {0, 0, 0}, {0, 0, 0},
                                             sim::contents::Solid, cam);
        if (sight.fraction >= 1.0f && player.teleport(world, feet)) {
            placed = true;
            MESSAGE("player " << d << " units before the camera");
            break;
        }
    }
    REQUIRE(placed);

    // Neutral, it sees the player and takes no enemy.
    world.fire_input(cam, "SetRelationship", "player D_NU 0", sim::kNoEntity, sim::kNoEntity);
    for (int i = 0; i < 5; ++i) {
        world.advance(0.1);
    }
    REQUIRE(world.perception().awareness(cam));
    CHECK(world.perception().awareness(cam)->sees);
    CHECK_FALSE(camera->has_enemy());
    CHECK(count("stealth failed.Trigger()") == 0);
    // Not the sneak HUD's threat.
    CHECK(world.perception().sneak_reading(world).threat != cam);

    // Its sight shortened (TweakParam VISION): the player out of it.
    world.fire_input(cam, "TweakParam", "VISION 100", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    world.advance(0.1);
    CHECK_FALSE(world.perception().awareness(cam)->sees);

    // Hating them, it finds the player: OnFoundPlayer's stealth failed, whose
    // relay gives the other cameras their sight.
    world.fire_input(cam, "TweakParam", "VISION 500", sim::kNoEntity, sim::kNoEntity);
    world.fire_input(cam, "SetRelationship", "player D_HT 5", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    world.advance(0.1);
    CHECK(world.perception().awareness(cam)->sees);
    CHECK(camera->has_enemy());
    world.advance(0.1);
    world.advance(0.1);
    CHECK(count("stealth failed.Trigger()") == 1);
    const auto teams = world.find_by_name("ware_cammera_teams");
    CHECK(teams.size() == 6);
    CHECK(count("ware_cammera_teams.TweakParam(VISION 950)") == 6); // Once each.
    for (const sim::EntityId id : teams) {
        CHECK(world.entity(id)->value("vision") == "950");
    }
    // Its squad knows where the player is: the thugs have them too.
    const sim::SquadEnemy* told = world.squads().recall(thugs[0], player.id());
    REQUIRE(told);
    CHECK(std::hypot(told->known[0] - player.feet()[0], told->known[1] - player.feet()[1]) < 1.0f);
    // Kept: found once while it has them.
    for (int i = 0; i < 20; ++i) {
        world.advance(0.1);
    }
    CHECK(count("stealth failed.Trigger()") == 1);

    // Saved and loaded, it still has them.
    formats::KvNode saved;
    camera->save_state(saved);
    sim::World again(bsp);
    again.set_rules(&rules);
    again.start();
    auto* loaded = dynamic_cast<sim::NpcCamera*>(again.entity(cam));
    REQUIRE(loaded);
    CHECK_FALSE(loaded->has_enemy());
    loaded->load_state(again, saved);
    CHECK(loaded->has_enemy());

    // A minute unseen, its squad forgets the player and so does it; seen
    // again, it finds them again.
    const formats::Vec3 there = player.feet();
    REQUIRE(player.teleport(world, start));
    world.advance(0.1);
    world.advance(0.1);
    CHECK_FALSE(world.perception().awareness(cam)->sees);
    for (int i = 0; i < 125; ++i) {
        world.advance(0.5);
    }
    CHECK_FALSE(world.squads().recall(cam, player.id()));
    CHECK_FALSE(camera->has_enemy());
    REQUIRE(player.teleport(world, there));
    for (int i = 0; i < 4; ++i) {
        world.advance(0.1);
    }
    CHECK(camera->has_enemy());
    CHECK(count("stealth failed.Trigger()") == 2);
}

TEST_CASE("Cameras: a security camera pans and pauses, zooms on the player, sounds its alarm, and breaks") {
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "-1000 0 0" }
{ "classname" "logic_relay" "targetname" "end" }
{ "classname" "logic_relay" "targetname" "start" }
{ "classname" "logic_relay" "targetname" "broke" }
{ "classname" "security_camera" "targetname" "cam" "origin" "0 0 100" "angles" "0 0 0" "turntime" "2"
  "pausetime" "1" "rotdegrees" "90" "radius" "500" "blindspot" "64" "fieldofview" "40" "zoom_time" "1.5"
  "pansnd" "pan.wav" "zoominsnd" "in.wav" "zoomoutsnd" "out.wav" "alarmsnd" "alarm.wav" "health" "10"
  "OnPanToEnd" "end,Trigger,,0,-1,," "OnPanToStart" "start,Trigger,,0,-1,,"
  "OnPlayerDiscovered" "!activator,FireUser1,,0,-1,," "OnBreak" "broke,Trigger,,0,-1,," }
{ "classname" "security_camera" "targetname" "blind" "origin" "0 0 100" "angles" "0 0 0" "turntime" "2"
  "pausetime" "1" "rotdegrees" "90" "radius" "500" "blindspot" "64" "fieldofview" "40" "spawnflags" "1" }
)");
    sim::World world(bsp);
    std::vector<std::pair<std::string, sim::EntityId>> inputs;
    world.set_trace([&](const sim::TraceEntry& t) {
        if (!t.script) {
            inputs.emplace_back(std::string(t.target) + "." + std::string(t.input), t.entity);
        }
    });
    const auto count = [&](std::string_view what) {
        return std::count_if(inputs.begin(), inputs.end(), [&](const auto& i) { return i.first == what; });
    };
    world.start();
    sim::Player& player = world.spawn_player();
    const sim::EntityId id = named(world, "cam");
    auto* cam = dynamic_cast<sim::SecurityCamera*>(world.entity(id));
    auto* blind = dynamic_cast<sim::SecurityCamera*>(world.entity(named(world, "blind")));
    REQUIRE(cam);
    REQUIRE(blind);
    // Spawned on, paused at its first angle; its first think, a tenth on,
    // pans it to its second (rotdegrees more yaw) over turntime.
    CHECK(cam->enabled());
    CHECK(cam->state() == 0);
    CHECK(cam->breakable());
    world.advance(0.1);
    CHECK(cam->state() == 2);
    world.advance(1.0); // 1.1 s: half way.
    CHECK(cam->angles_at(world.time())[1] == doctest::Approx(45.0f));
    world.advance(1.1); // 2.2: there at 2.1.
    CHECK(cam->state() == 1);
    CHECK(cam->angles_at(world.time())[1] == doctest::Approx(90.0f));
    CHECK(count("end.Trigger") == 1);
    CHECK(world.entity(id)->motion());
    // Paused pausetime, it pans back (3.1 to 5.1).
    world.advance(1.0);
    CHECK(cam->state() == 3);
    world.advance(2.0);
    CHECK(cam->state() == 0);
    CHECK(cam->angles_at(world.time())[1] == doctest::Approx(0.0f));
    CHECK(count("start.Trigger") == 1);
    CHECK_FALSE(world.entity(id)->motion()); // Back where the map has it.

    // The player before it: it stops and zooms in (skin 2).
    REQUIRE(player.teleport(world, {200, 0, 0}));
    CHECK(cam->looks_at_player(world));
    CHECK_FALSE(blind->looks_at_player(world)); // Spawnflag 1: it never looks.
    for (int i = 0; i < 4 && cam->state() != 4; ++i) {
        world.advance(0.1);
    }
    CHECK(cam->state() == 4);
    CHECK(world.entity(id)->skin() == 2);
    CHECK(blind->state() != 4);
    // Seen still when the zoom is done: the alarm, the player the activator
    // (skin 1, off, spotted).
    world.advance(1.5);
    world.advance(0.1);
    CHECK(cam->state() == 6);
    CHECK(cam->spotted());
    CHECK_FALSE(cam->enabled());
    CHECK(world.entity(id)->skin() == 1);
    REQUIRE(count("!activator.FireUser1") == 1);
    CHECK(std::find_if(inputs.begin(), inputs.end(), [](const auto& i) {
              return i.first == "!activator.FireUser1";
          })->second == player.id());
    CHECK(cam->watches_player(world));
    // In its blind spot, behind it, or past its radius, it does not see them.
    REQUIRE(player.teleport(world, {30, 0, 0}));
    CHECK_FALSE(cam->looks_at_player(world));
    REQUIRE(player.teleport(world, {-200, 0, 0}));
    CHECK_FALSE(cam->watches_player(world));
    REQUIRE(player.teleport(world, {600, 0, 0}));
    CHECK_FALSE(cam->looks_at_player(world));
    // Alarmed, it stays so.
    world.advance(3.0);
    CHECK(cam->state() == 6);

    // Disabled: off, skin 0, not spotted. Enabled: it pans to its second angle.
    world.fire_input(id, "Disable", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    CHECK(cam->state() == 7);
    CHECK_FALSE(cam->spotted());
    CHECK(world.entity(id)->skin() == 0);
    // The player before it again, enabled: it zooms in at its next look...
    REQUIRE(player.teleport(world, {200, 0, 0}));
    world.fire_input(id, "Toggle", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.05);
    CHECK(cam->enabled());
    CHECK(cam->state() == 8);
    for (int i = 0; i < 4 && cam->state() != 4; ++i) {
        world.advance(0.1);
    }
    CHECK(cam->state() == 4);
    // ...and the player gone when it is done, it zooms out, then pans on to
    // its second angle and pauses there (no OnPanToEnd).
    REQUIRE(player.teleport(world, {-1000, 0, 0}));
    world.advance(1.6);
    CHECK(cam->state() == 5);
    world.advance(1.6);
    CHECK(cam->state() == 8);
    world.advance(2.1);
    CHECK(cam->state() == 1);
    CHECK(cam->angles_at(world.time())[1] == doctest::Approx(90.0f));
    CHECK(count("end.Trigger") == 1);
    CHECK(count("!activator.FireUser1") == 1);

    // Saved and loaded, it carries on as it was.
    formats::KvNode saved;
    cam->save_state(saved);
    sim::World again(bsp);
    again.start();
    auto* loaded = dynamic_cast<sim::SecurityCamera*>(again.entity(id));
    REQUIRE(loaded);
    loaded->load_state(again, saved);
    CHECK(loaded->state() == 1);
    CHECK(loaded->angles_at(again.time())[1] == doctest::Approx(90.0f));

    // Struck for its health, it breaks: OnBreak, and it is gone.
    CHECK(world.damage(id, {5, 0, {}, player.id()}));
    world.advance(0.1);
    CHECK_FALSE(world.entity(id)->removed());
    CHECK(world.damage(id, {5, 0, {}, player.id()}));
    world.advance(0.1);
    CHECK(count("broke.Trigger") == 1);
    CHECK(world.entity(id)->removed());
}

TEST_CASE("Cameras integration: the museum's cameras zoom, alarm and break; unseen ones see through them") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/la_museum_1.bsp"));
    sim::World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.load_prop_collision(fs);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    std::vector<std::string> inputs;
    world.set_trace([&](const sim::TraceEntry& t) {
        if (!t.script) {
            inputs.push_back(std::string(t.target) + "." + std::string(t.input) + "(" +
                             std::string(t.parameter) + ")");
        }
    });
    const auto count = [&](std::string_view what) {
        return std::count(inputs.begin(), inputs.end(), std::string(what));
    };
    const auto sound = [&](sim::EntityId source, std::string_view path) -> const sim::Sound* {
        for (const auto& [sid, s] : world.sounds()) {
            if (s.source == source && s.path == path) {
                return &s;
            }
        }
        return nullptr;
    };
    world.start();
    sim::Player& player = world.spawn_player();
    const formats::Vec3 start = player.feet();
    const sim::EntityId id = named(world, "sec_cam_1"), npc = named(world, "sec_cam_1_npc");
    auto* cam = dynamic_cast<sim::SecurityCamera*>(world.entity(id));
    auto* eyes = dynamic_cast<sim::NpcCamera*>(world.entity(npc));
    REQUIRE(cam);
    REQUIRE(eyes);
    CHECK(eyes->linked_camera(world) == cam);
    // Solid by its model's .phy: shots and swings meet it.
    CHECK(world.prop_box(id));

    // The player on the floor before a camera, in its sight.
    const auto before = [&](sim::EntityId camera) {
        const formats::Vec3 at = world.entity(camera)->origin();
        const float r =
            static_cast<sim::SecurityCamera*>(world.entity(camera))->angles_at(world.time())[1] / 57.29578f;
        for (const float d : {250.0f, 300.0f, 200.0f, 350.0f, 150.0f, 400.0f, 450.0f, 500.0f, 100.0f}) {
            const formats::Vec3 over{at[0] + d * std::cos(r), at[1] + d * std::sin(r), at[2]};
            const sim::Trace floor = world.trace(over, {over[0], over[1], over[2] - 400}, {0, 0, 0},
                                                 {0, 0, 0}, sim::contents::Solid, camera);
            if (floor.fraction >= 1.0f || floor.start_solid) {
                continue;
            }
            if (player.teleport(world, {over[0], over[1], floor.end[2] + 1}) &&
                static_cast<sim::SecurityCamera*>(world.entity(camera))->looks_at_player(world)) {
                MESSAGE("player " << d << " units before " << world.entity(camera)->targetname());
                return true;
            }
        }
        return false;
    };
    REQUIRE(before(id));

    // Its first look: it stops and zooms in, its zoom_in played over
    // zoom_time, its zoom sound at 0.6 to 1.25 times its radius.
    world.advance(0.1);
    CHECK(world.squads().squad_of(npc) == "squad_basement");
    CHECK(cam->state() == 4);
    CHECK(world.entity(id)->skin() == 2);
    const sim::Sound* zoom = sound(id, "environmental/electronic/security_camera_zoom_in.wav");
    REQUIRE(zoom);
    CHECK(zoom->volume == doctest::Approx(0.6f));
    CHECK(zoom->soundlevel == sim::soundlevel_for_radius(1.25f * 512.0f));
    REQUIRE(world.entity(id)->animation());
    CHECK(world.entity(id)->animation()->sequence == "zoom_in");
    CHECK(world.entity(id)->animation()->held < 0);
    CHECK(world.entity(id)->animation()->seconds == doctest::Approx(1.5f));
    // Its unseen camera sees nothing through it yet.
    world.advance(0.1);
    REQUIRE(world.perception().awareness(npc));
    CHECK_FALSE(world.perception().awareness(npc)->sees);
    CHECK_FALSE(eyes->has_enemy());

    // Seen still when the zoom is done: the alarm (the guards' maker, the
    // museum's alert), at full volume to twice its radius; the zoom played
    // to its end, held zoomed in.
    for (int i = 0; i < 18 && cam->state() == 4; ++i) {
        world.advance(0.1);
    }
    CHECK(cam->state() == 6);
    CHECK(cam->spotted());
    CHECK(world.entity(id)->skin() == 1);
    CHECK(count("guard_maker_1.Enable()") == 1);
    CHECK(count("alert_event.Trigger()") >= 1);
    const sim::Sound* alarm = sound(id, "Environmental/Machines/Security_Alarm.wav");
    REQUIRE(alarm);
    CHECK(alarm->volume == doctest::Approx(1.0f));
    CHECK(alarm->soundlevel == sim::soundlevel_for_radius(2.0f * 512.0f));
    CHECK(world.entity(id)->animation()->sequence == "zoom_idle");

    // Now its unseen camera sees the player through it, takes them for its
    // enemy, and its squad knows: the basement's guard has them.
    world.advance(0.1);
    world.advance(0.1);
    CHECK(world.perception().awareness(npc)->sees);
    CHECK(eyes->has_enemy());
    CHECK(world.squads().recall(named(world, "npc_guard_b2"), player.id()));

    // Shot for its health: its alarm stops, OnBreak kills its unseen camera.
    const std::size_t entities = world.entity_count();
    CHECK(world.damage(id, {10, 2, player.eye(), player.id()}));
    world.advance(0.1);
    CHECK(world.entity(id)->removed());
    // Its model's four pieces, which its .phy names with their ".mdl", fall.
    std::vector<sim::EntityId> pieces;
    for (std::size_t i = entities; i < world.entity_count(); ++i) {
        const auto piece = static_cast<sim::EntityId>(i);
        if (world.entity(piece)->value("model").find("securityBlownUP") != std::string_view::npos) {
            CHECK(world.physics().has(piece));
            pieces.push_back(piece);
        }
    }
    CHECK(pieces.size() == 4);
    CHECK(count("sec_cam_1_npc.Kill()") == 1);
    world.advance(0.1);
    CHECK(world.entity(npc)->removed());
    CHECK_FALSE(sound(id, "Environmental/Machines/Security_Alarm.wav"));

    // Another's camera gone by other means (Kill: no OnBreak), its unseen
    // camera removes itself.
    const sim::EntityId cam2 = named(world, "sec_cam_2"), npc2 = named(world, "sec_cam_2_npc");
    world.fire_input(cam2, "Kill", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    world.advance(0.1);
    CHECK(world.entity(npc2)->removed());

    // A zoom the player slips away from: zoomed out, it pans on. The cycle
    // carried over, the zoom out was at its end at once (the idle's end),
    // and so is the next zoom in.
    const sim::EntityId id4 = named(world, "sec_cam_4");
    auto* cam4 = dynamic_cast<sim::SecurityCamera*>(world.entity(id4));
    REQUIRE(cam4);
    // (Once it faces where the player can stand.)
    const auto once_before = [&](sim::EntityId camera) {
        for (int i = 0; i < 24; ++i) {
            if (before(camera)) {
                return true;
            }
            REQUIRE(player.teleport(world, start));
            world.advance(0.5);
        }
        return false;
    };
    REQUIRE(once_before(id4));
    for (int i = 0; i < 4 && cam4->state() != 4; ++i) {
        world.advance(0.1);
    }
    REQUIRE(cam4->state() == 4);
    CHECK(world.entity(id4)->animation()->sequence == "zoom_in");
    REQUIRE(player.teleport(world, start));
    world.advance(1.6);
    CHECK(cam4->state() == 5);
    CHECK(world.entity(id4)->animation()->sequence == "idle");
    world.advance(1.6);
    CHECK(cam4->state() == 8);
    REQUIRE(world.entity(id4)->animation());
    CHECK(world.entity(id4)->animation()->held >= 0);
    REQUIRE(once_before(id4)); // Where it faces as it pans on.
    for (int i = 0; i < 4 && cam4->state() != 4; ++i) {
        world.advance(0.1);
    }
    REQUIRE(cam4->state() == 4);
    CHECK(world.entity(id4)->animation()->sequence == "zoom_idle");
    CHECK(count("guard_maker_2.Enable()") == 0);
}

TEST_CASE("Cameras integration: a security camera whose model lists no gibs leaves the museum camera's") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/la_ventruetower_1.bsp")); // Its cameras: cam.mdl.
    sim::World world(bsp);
    world.set_files(&fs);
    world.load_prop_collision(fs);
    world.start();
    const sim::EntityId id = named(world, "right_camera_cs");
    REQUIRE(id != sim::kNoEntity);
    const std::size_t entities = world.entity_count();
    CHECK(world.damage(id, {1, 2, world.entity(id)->origin(), sim::kNoEntity})); // Its health, 1.
    world.advance(0.1);
    CHECK(world.entity(id)->removed());
    int pieces = 0;
    for (std::size_t i = entities; i < world.entity_count(); ++i) {
        const auto piece = static_cast<sim::EntityId>(i);
        if (world.entity(piece)->value("model").find("securityBlownUP") != std::string_view::npos) {
            CHECK(world.physics().has(piece));
            ++pieces;
        }
    }
    CHECK(pieces == 4);
}
