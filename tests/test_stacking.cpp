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
