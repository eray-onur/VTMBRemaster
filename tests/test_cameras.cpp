#include "openbl/formats/bsp.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/npc_camera.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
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
