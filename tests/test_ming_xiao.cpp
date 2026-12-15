#include "openbl/formats/bsp.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/game/ming_xiao.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/script_host.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace openbl;
using namespace openbl::sim;

namespace {

std::string model_of(const Entity& e) {
    return formats::normalize_game_path(std::string(e.value("model")));
}

} // namespace

TEST_CASE("Ming Xiao: StartTransformation changes her into the monster over two seconds, healed whole") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    // ch_temple_4's Ming Xiao: her conversation's end has logic_switch_mx
    // send her StartTransformation (CNPC_VMingXiao's, 0x1039a700).
    formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/ch_temple_4.bsp"));
    // (An output of the vampire boss's, to see that hers fires nothing.)
    for (auto& entity : bsp.entity_pairs) {
        const auto name = std::find_if(entity.begin(), entity.end(), [](const auto& kv) {
            return kv.first == "targetname" && kv.second == "MingXiao2";
        });
        if (name != entity.end()) {
            entity.emplace_back("OnTransformComplete", ",,,0,-1,transformed(),");
        }
    }
    RecordingScriptHost scripts;
    World world(bsp, &scripts);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.start();
    const auto found = world.find("MingXiao2");
    REQUIRE(found.size() == 1);
    const EntityId id = found.front();
    auto* ming = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(ming);
    world.advance(0.1);
    const std::string human = model_of(*ming);
    CHECK(human.ends_with("ming_xiao/mingxiao.mdl"));
    CHECK_FALSE(ming->ming_transformed());
    const std::size_t before = world.find_by_class("npc_VMingXiao").size();
    // Hurt before (her sheet's Health counts the damage taken).
    Character* sheet = world.character(id);
    REQUIRE(sheet);
    sheet->set("Health", 200);

    game::MingXiao fight;
    fight.update(world);
    CHECK(fight.take_effects().empty());
    CHECK(world.fire_input(id, "StartTransformation", {}, kNoEntity, kNoEntity));
    // She hates the player (AddClassRelationship: CLASS_PLAYER, D_HT, 10);
    // her double is an npc_VMingXiao of the monster where she stands.
    CHECK(ming->value("player_reaction") == "D_HT 10");
    REQUIRE(ming->transform_partner() != kNoEntity);
    const EntityId twin = ming->transform_partner();
    const auto* other = dynamic_cast<const Npc*>(world.entity(twin));
    REQUIRE(other);
    CHECK(world.find_by_class("npc_VMingXiao").size() == before + 1);
    CHECK(other->transform_double());
    CHECK(other->think_disabled());
    CHECK(model_of(*other) == "models/character/monster/mingxiao/mingxiao.mdl");
    CHECK(other->position()[0] == doctest::Approx(ming->position()[0]));
    CHECK(other->position()[1] == doctest::Approx(ming->position()[1]));
    // Her change's two effects, once.
    fight.update(world);
    const auto effects = fight.take_effects();
    REQUIRE(effects.size() == 2);
    CHECK(effects[0].name == "Ming_xiao_transform_emitter");
    CHECK(effects[0].on == id);
    CHECK(effects[0].tree);
    CHECK(effects[1].name == "Ming_xiao_transform_emitter2");
    CHECK_FALSE(effects[1].tree);
    fight.update(world);
    CHECK(fight.take_effects().empty());
    // A second input meanwhile starts nothing more.
    world.fire_input(id, "StartTransformation", {}, kNoEntity, kNoEntity);
    CHECK(ming->transform_partner() == twin);

    world.advance(1.8);
    CHECK(model_of(*ming) == human);
    CHECK_FALSE(other->removed());
    // Two seconds on: the monster, healed whole, the double gone, no output.
    world.advance(0.3);
    CHECK(model_of(*ming) == "models/character/monster/mingxiao/mingxiao.mdl");
    CHECK(ming->transform_start() < 0);
    CHECK(ming->ming_transformed());
    CHECK(world.entity(twin)->removed());
    CHECK(sheet->current("Health") == 0);
    world.advance(0.1);
    CHECK(std::none_of(scripts.calls.begin(), scripts.calls.end(),
                       [](const auto& c) { return c.statement == "transformed()"; }));

    // Saved and loaded: changed.
    formats::KvNode saved;
    saved.is_block = true;
    world.save_state(saved);
    World again(bsp);
    again.set_files(&fs);
    again.set_rules(&rules);
    again.start();
    again.load_state(saved);
    const auto* loaded = dynamic_cast<const Npc*>(again.entity(id));
    REQUIRE(loaded);
    CHECK(loaded->ming_transformed());
}
