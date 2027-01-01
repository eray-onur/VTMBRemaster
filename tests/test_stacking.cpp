// Stacking items (docs/scripting/containers.md#stacks): the data keys, the
// limit, a container's stack taken one at a time.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

using namespace openbl;
using namespace openbl::sim;

TEST_CASE("Stacking: stack_limit read (10 by default; stacklimit is no key); a full stack takes no more") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto& pack = rules.item_defs.at("item_g_bloodpack");
    CHECK(pack.stackable);
    CHECK(pack.stack_limit == 10);
    CHECK(rules.item_defs.at("item_g_eldervitaepack").stack_limit == 4);
    CHECK(rules.item_defs.at("item_g_drugs_pill_bottle").stackable);
    CHECK(rules.item_defs.at("item_g_drugs_pill_bottle").stack_limit == 10); // Its "stacklimit" 100 is read by nothing.
    CHECK_FALSE(pack.sprite_ammo.empty());
    CHECK_FALSE(rules.item_defs.at("item_w_knife").stackable);

    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "item_container" "targetname" "fridge" "origin" "40 0 0"
  "equip0" "item_g_bloodpack" "equip1" "item_g_bloodpack" "equip2" "item_g_bloodpack" }
)");
    World world(std::move(bsp));
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    Character& c = *player.character();
    CHECK(c.can_carry_one_more("item_g_bloodpack"));
    CHECK(c.can_carry_one_more("item_w_knife"));
    c.items["item_g_bloodpack"] = 9;
    Entity* fridge = world.entity(world.find_by_name("fridge").front());
    REQUIRE(fridge->contents());
    CHECK(fridge->contents()->size() == 3);
    // One at a time: the tenth fits, the eleventh is refused and stays.
    CHECK(fridge->take_item(world, 0, player.id()));
    CHECK(c.items["item_g_bloodpack"] == 10);
    // Taken, its pickup sound plays (the loot screen's Take is the pickup).
    bool picked_sound = false;
    for (const auto& [id, sound] : world.sounds()) {
        picked_sound = picked_sound || sound.path.find("bloodpack_reload") != std::string::npos;
    }
    CHECK(picked_sound);
    CHECK_FALSE(c.can_carry_one_more("item_g_bloodpack"));
    CHECK_FALSE(fridge->take_item(world, 0, player.id()));
    CHECK(fridge->contents()->size() == 2);
    CHECK(c.items["item_g_bloodpack"] == 10);
}

// The owner's report: the Unofficial Patch's stacking melee weapons could not
// be taken a second time.
TEST_CASE("Stacking: a melee weapon a mod makes stackable is taken up to its limit, and the game's own only once") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    Rules rules = Rules::load(fs);
    for (const auto& [name, def] : rules.item_defs) {
        INFO(name);
        CHECK_FALSE((def.stackable && def.type.starts_with("weapon_melee"))); // None in the game itself.
    }
    rules.item_defs.at("item_w_katana").stackable = true;
    rules.item_defs.at("item_w_katana").stack_limit = 3;
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "item_container" "targetname" "chest" "origin" "40 0 0"
  "equip0" "item_w_katana" "equip1" "item_w_katana" "equip2" "item_w_knife" "equip3" "item_w_knife" }
{ "classname" "item_w_katana" "targetname" "first" "origin" "20 0 0" }
{ "classname" "item_w_katana" "targetname" "second" "origin" "20 10 0" }
)");
    World world(std::move(bsp));
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    Character& c = *player.character();
    c.items.erase("item_w_katana");
    c.items.erase("item_w_knife");
    const auto told = [&] {
        bool any = false;
        for (const auto& m : world.take_infobars()) {
            any = any || m.type == "Cant_Get_Weapon";
        }
        return any;
    };
    Entity* chest = world.entity(world.find_by_name("chest").front());
    const EntityId first = world.find_by_name("first").front(), second = world.find_by_name("second").front();
    CHECK(world.entity(first)->use(world, player.id()));
    CHECK(c.items["item_w_katana"] == 1);
    CHECK(chest->take_item(world, 0, player.id()));
    CHECK(c.items["item_w_katana"] == 2);
    CHECK(world.entity(second)->use(world, player.id()));
    CHECK(c.items["item_w_katana"] == 3);
    // The fourth is over the limit: it stays, and nothing is said.
    CHECK_FALSE(chest->take_item(world, 0, player.id()));
    CHECK(c.items["item_w_katana"] == 3);
    CHECK_FALSE(told());
    // The knife, as the game has it: one alone.
    CHECK(chest->take_item(world, 1, player.id()));
    CHECK_FALSE(chest->take_item(world, 1, player.id()));
    CHECK(c.items["item_w_knife"] == 1);
    CHECK(told());
}
