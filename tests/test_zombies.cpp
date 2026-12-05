#include "openbl/formats/bsp.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace openbl;
using namespace openbl::sim;

namespace {

formats::BspFile map_from(std::string_view entities) {
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(entities);
    return bsp;
}

// The living NPCs of a name.
std::vector<EntityId> living(World& world, std::string_view name) {
    std::vector<EntityId> out;
    for (const EntityId id : world.find_by_name(name)) {
        const Entity* e = world.entity(id);
        const Character* c = world.character(id);
        if (e && !e->removed() && c && !dead(*c)) {
            out.push_back(id);
        }
    }
    return out;
}

int count(const RecordingScriptHost& scripts, std::string_view statement) {
    return static_cast<int>(std::count_if(scripts.calls.begin(), scripts.calls.end(),
                                          [&](const auto& c) { return c.statement == statement; }));
}

// A zombie maker's keys, as the cemetery's have them.
const char* kMaker = R"("NPCType" "npc_VZombie" "model" "models/character/monster/undead/male/undead_Male.mdl"
  "stattemplate" "Zombie" "additionalequipment" "item_w_fists_zombie" "StartHidden" "1" "player_reaction" "D_HT 0"
  "should_ragdoll" "1" "Flag_ZombieAIType" "1" "Flag_NPCClip" "0" "Flag_Fade" "0" "Flag_NoDrop" "0")";

} // namespace

TEST_CASE("Zombie makers: Spawn whatever MaxNPCCount says, nobody on the spot, the player near, what the zombie is given") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    RecordingScriptHost scripts;
    World world(map_from(std::string(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "npc_maker_zombie" "targetname" "near" "NPCTargetname" "zed" "origin" "300 0 0" "angles" "0 90 0"
  "MaxNPCCount" "1" "SpawnFrequency" "0" "MaxLiveChildren" "0" "Flag_StartDisabled" "1" "Flag_InfChild" "0"
  "remove_distance" "1024.0" "OnSpawnNPC" ",,,0,-1,made(),"
  )") + kMaker + R"( }
{ "classname" "npc_maker_zombie" "targetname" "far" "NPCTargetname" "nobody" "origin" "900 300 0"
  "MaxNPCCount" "8" "SpawnFrequency" "20" "MaxLiveChildren" "1" "Flag_StartDisabled" "1" "remove_distance" "1024.0"
  )" + kMaker + R"( }
)"),
                &scripts);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    world.spawn_player();
    world.advance(0.1);
    CHECK(world.find_by_name("zed").empty()); // Start disabled.

    // Spawn: one, its fists whatever the map names, attacking the player,
    // shown, fallen to the ground; a burst of earth where it comes up.
    world.take_explosion_effects();
    world.queue_input("near", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    REQUIRE(living(world, "zed").size() == 1);
    const EntityId first = living(world, "zed")[0];
    const Entity* z = world.entity(first);
    CHECK(z->classname() == "npc_VZombie");
    CHECK(z->value("additionalequipment") == "item_w_zombie_fists");
    CHECK(z->value("ZombieAIType") == "1");
    CHECK(z->value("spawnflags") == "4");
    CHECK_FALSE(z->hidden());
    CHECK(z->position()[0] == doctest::Approx(300.0f));
    CHECK(z->yaw() == doctest::Approx(90.0f));
    REQUIRE(world.character(first));
    CHECK(hit_points(*world.character(first)) == 50); // The Zombie template's Max_Health.
    CHECK(count(scripts, "made()") == 1);
    const auto fx = world.take_explosion_effects();
    REQUIRE(fx.size() == 1);
    CHECK(fx[0].particle == "Zombies_spawning_emitter");
    CHECK(fx[0].particle_seconds == doctest::Approx(15.0f));

    // Someone stands on the spot: nothing.
    world.queue_input("near", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "zed").size() == 1);
    // Out of the way, Spawn makes more, past MaxNPCCount (1) and with
    // MaxLiveChildren 0 any number alive (the Giovanni mansion's makers).
    world.entity(first)->place(world, {300, 200, 0}, 0);
    world.queue_input("near", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    REQUIRE(living(world, "zed").size() == 2);
    world.entity(living(world, "zed")[1])->place(world, {300, -200, 0}, 0);
    world.queue_input("near", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "zed").size() == 3);

    // A zombie maker farther from the player than its remove_distance (the
    // three distances summed, times 0.9: 1080 here) makes nothing.
    world.queue_input("far", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(world.find_by_name("nobody").empty());
    REQUIRE(world.player()->teleport(world, {200, 0, 0}));
    world.queue_input("far", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "nobody").size() == 1);
}

TEST_CASE("Makers: Enable makes one at once, MaxLiveChildren, MaxNPCCount, OnNPCDied, a child removed gives its place back") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    RecordingScriptHost scripts;
    World world(map_from(std::string(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "npc_maker_zombie" "targetname" "mk" "NPCTargetname" "zed" "origin" "300 0 0"
  "MaxNPCCount" "2" "SpawnFrequency" "5" "MaxLiveChildren" "1" "Flag_StartDisabled" "1" "Flag_InfChild" "0"
  "remove_distance" "1024.0" "OnNPCDied" ",,,0,-1,died()," "OnLastNPCDied" ",,,0,-1,last(),"
  )") + kMaker + R"( }
{ "classname" "npc_maker_zombie" "targetname" "one" "NPCTargetname" "solo" "origin" "0 300 0"
  "MaxNPCCount" "1" "SpawnFrequency" "5" "MaxLiveChildren" "1" "Flag_StartDisabled" "1" "Flag_InfChild" "0"
  "remove_distance" "1024.0"
  )" + kMaker + R"( }
{ "classname" "npc_maker_zombie" "targetname" "cone" "NPCTargetname" "seen" "origin" "0 -300 0"
  "MaxNPCCount" "5" "SpawnFrequency" "5" "MaxLiveChildren" "0" "Flag_StartDisabled" "1" "Flag_InfChild" "0"
  "Flag_ViewCone" "1" "remove_distance" "1024.0"
  )" + kMaker + R"( }
)"),
                &scripts);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);

    // Enable: one at once. Five seconds on it has all it may have alive.
    world.queue_input("mk", "Enable", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    REQUIRE(living(world, "zed").size() == 1);
    world.entity(living(world, "zed")[0])->place(world, {300, 200, 0}, 0);
    world.advance(5.5);
    CHECK(living(world, "zed").size() == 1);
    // It dies: OnNPCDied; the next comes with the next think, and is the
    // last (MaxNPCCount 2): the maker thinks no more.
    CHECK(world.hurt_npc(living(world, "zed")[0], 500.0f, 0, player.id()));
    world.advance(0.05);
    CHECK(count(scripts, "died()") == 1);
    CHECK(count(scripts, "last()") == 0);
    world.advance(5.0);
    REQUIRE(living(world, "zed").size() == 1);
    world.entity(living(world, "zed")[0])->place(world, {300, 200, 0}, 0);
    // TakeDamage (the cemetery's shot zombies): plain damage that kills.
    world.queue_input("zed", "TakeDamage", "500", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "zed").empty());
    CHECK(count(scripts, "died()") == 2);
    CHECK(count(scripts, "last()") == 1);
    world.advance(12.0);
    CHECK(living(world, "zed").empty());
    // Enabled again it stays spent.
    world.queue_input("mk", "Enable", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "zed").empty());

    // A child removed while it lives gives its place back: another comes.
    world.queue_input("one", "Enable", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    REQUIRE(living(world, "solo").size() == 1);
    world.queue_input("solo", "Kill", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "solo").empty());
    // (Spent, the maker thinks no more; enabled again it has one to make.)
    world.queue_input("one", "Enable", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "solo").size() == 1);

    // Flag_ViewCone: its first may come in view; after that only while the
    // player looks away.
    sim::UserCommand look;
    look.yaw = -90.0f; // At the maker.
    player.move(world, look, 0.01f);
    world.queue_input("cone", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    REQUIRE(living(world, "seen").size() == 1);
    world.entity(living(world, "seen")[0])->place(world, {200, -300, 0}, 0);
    world.queue_input("cone", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "seen").size() == 1);
    look.yaw = 90.0f; // Away.
    player.move(world, look, 0.01f);
    world.queue_input("cone", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "seen").size() == 2);

    // DisableThink holds an NPC; 0 lets it go on.
    const EntityId held = living(world, "seen")[0];
    world.queue_input("seen", "DisableThink", "1", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(world.entity(held)->think_disabled());
    world.queue_input("seen", "DisableThink", "0", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK_FALSE(world.entity(held)->think_disabled());
}
