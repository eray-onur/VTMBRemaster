#include "openbl/formats/bsp.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/game/ming_xiao.hpp"
#include "openbl/render/entity_state.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/ming_xiao.hpp"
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

TEST_CASE("Ming Xiao's monster: bit i of the body value hides tentacle i") {
    // Source's body decode (StudioRender 0x2c0149b9): body / base % count.
    CHECK(render::body_part_model(0, 1, 1) == 0);
    CHECK(render::body_part_model(5, 1, 3) == 2);
    CHECK(render::body_part_model(5, 3, 2) == 1);
    CHECK(render::body_part_model(7, 0, 2) == 0); // A broken part: its first model.
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto data = fs.read("models/character/monster/MingXiao/MingXiao.mdl");
    REQUIRE(data);
    const formats::MdlFile mdl = formats::parse_mdl(*data);
    // Her body, then a part per tentacle: the tentacle and an empty model.
    REQUIRE(mdl.body_parts.size() == 7);
    CHECK(mdl.body_parts[0].models.size() == 1);
    for (std::size_t i = 1; i < 7; ++i) {
        CHECK(mdl.body_parts[i].models.size() == 2);
        CHECK(mdl.body_parts[i].base == 1 << (i - 1));
    }
    // Tentacles 0 and 2 severed: the mask 0b101 shows the empty model there.
    const std::int32_t body = 0b101;
    for (std::size_t i = 1; i < 7; ++i) {
        const auto& part = mdl.body_parts[i];
        const auto shown = render::body_part_model(body, part.base, static_cast<std::int32_t>(part.models.size()));
        CHECK(shown == ((i == 1 || i == 3) ? 1 : 0));
    }
    CHECK(render::body_part_model(body, mdl.body_parts[0].base, 1) == 0);
}

TEST_CASE("Ming Xiao: her tentacles' times by how many she has left (Ming_Xiao_Info's code defaults)") {
    // The code's defaults (0x101e72dd), the shipped file's commented-out values.
    const MingXiaoRules rules;
    MingXiaoState ming;
    CHECK(ming_xiao_ideal_range(ming) == doctest::Approx(175)); // (400 + 400 + 300 + 300) / 8.
    // Front: Medium (5) over 150, else Short (8); middle: Medium (4), Short (1.5).
    CHECK(ming_xiao_attack_delay(rules, ming, 0, 151) == doctest::Approx(5));
    CHECK(ming_xiao_attack_delay(rules, ming, 1, 150) == doctest::Approx(8));
    CHECK(ming_xiao_attack_delay(rules, ming, 2, 300) == doctest::Approx(4));
    CHECK(ming_xiao_attack_delay(rules, ming, 3, 100) == doctest::Approx(1.5));
    // Back: the throws, far over 200 (16), near (30).
    CHECK(ming_xiao_attack_delay(rules, ming, 4, 201) == doctest::Approx(16));
    CHECK(ming_xiao_attack_delay(rules, ming, 5, 200) == doctest::Approx(30));
    CHECK(ming_xiao_attack_delay(rules, ming, 6, 100) == doctest::Approx(20));
    CHECK(ming_xiao_spit_delay(rules, ming) == doctest::Approx(15));
    // Both front tentacles gone: two lost.
    ming.severed_mask = 0b11;
    ming.connected = 4;
    CHECK_FALSE(ming.connected_tentacle(0));
    CHECK(ming.connected_tentacle(2));
    CHECK(ming.body() == 3);
    CHECK(ming_xiao_ideal_range(ming) == doctest::Approx(150)); // 600 / 4.
    CHECK(ming_xiao_attack_delay(rules, ming, 3, 100) == doctest::Approx(1.5 * 0.6));
    CHECK(ming_xiao_attack_delay(rules, ming, 4, 300) == doctest::Approx(10)); // 16 - 3 * 2.
    CHECK(ming_xiao_attack_delay(rules, ming, 5, 100) == doctest::Approx(16)); // 30 - 7 * 2.
    CHECK(ming_xiao_spit_delay(rules, ming) == doctest::Approx(13));
    // The four that strike gone: 300.
    ming.severed_mask = 0b1111;
    ming.connected = 2;
    CHECK(ming_xiao_ideal_range(ming) == doctest::Approx(300));
    // All six: the scalar and the throw times held at 0.
    ming.severed_mask = 0b111111;
    ming.connected = 0;
    CHECK(ming_xiao_attack_delay(rules, ming, 2, 100) == doctest::Approx(0));
    CHECK(ming_xiao_attack_delay(rules, ming, 4, 100) == doctest::Approx(0));
    CHECK(ming_xiao_spit_delay(rules, ming) == doctest::Approx(9));
    // A proxy's spit: ProxySpitAttackTime.
    ming.tentacle_id = 2;
    CHECK(ming.proxy());
    CHECK(ming_xiao_spit_delay(rules, ming) == doctest::Approx(16));
}

TEST_CASE("Ming Xiao: she spawns with six tentacles of TentacleHPInitial, kept in saves") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    // rules.txt's Ming_Xiao_Info, as shipped.
    const MingXiaoRules& r = rules.ming_xiao;
    CHECK(r.tentacle_hp_initial == 100);
    CHECK(r.tentacle_hp_regrown == 80);
    CHECK(r.throw_chance == 30);
    CHECK(r.charge_reset_desperate == 2);
    CHECK(r.nohit_damage_divide == 3);
    CHECK(r.melee_tentacle_hit_percent == 35);
    CHECK(r.front_time_short == 6);
    CHECK(r.middle_time_short == doctest::Approx(2.5));
    CHECK(r.speed_general.base == doctest::Approx(1.5));
    CHECK(r.speed_general.delta == doctest::Approx(-0.1));
    CHECK(r.proxy_respawn.base == 8);
    CHECK(r.throw_near.delta == -5);

    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/ch_temple_4.bsp"));
    World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.start();
    const auto found = world.find("MingXiao2");
    REQUIRE(found.size() == 1);
    const EntityId id = found.front();
    auto* npc = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(npc);
    MingXiaoState* ming = npc->ming_xiao();
    REQUIRE(ming);
    // Her Spawn (0x103927a0).
    CHECK_FALSE(ming->proxy());
    CHECK(ming->connected == 6);
    CHECK(ming->severed_mask == 0);
    CHECK(npc->body() == 0);
    for (int i = 0; i < kMingTentacles; ++i) {
        CHECK(ming->hit_points[static_cast<std::size_t>(i)] == 100);
        CHECK(ming->severed[static_cast<std::size_t>(i)] == kNoEntity);
        CHECK(ming->regrow_timers[static_cast<std::size_t>(i)] == MingXiaoState::kNever);
    }
    CHECK(ming->spit_timer == doctest::Approx(world.time() + 15));
    CHECK(ming->ideal_range == doctest::Approx(175));
    // No other NPC has her state.
    for (const EntityId other : world.ids_of<Npc>()) {
        const auto* o = static_cast<const Npc*>(world.entity(other));
        CHECK((o->ming_xiao() != nullptr) == formats::iequals(o->classname(), "npc_VMingXiao"));
    }

    // Two tentacles gone; her body value follows her mask.
    ming->severed_mask = 0b100100;
    ming->connected = 4;
    ming->hit_points[2] = -5;
    ming->hit_points[3] = 42.5f;
    ming->regrow_timers[5] = 61.25;
    ming->severed[2] = 1234;
    ming->proxy_registered[2] = true;
    ming->last_lost = 5;
    ming->charge_ready = 12.5;
    npc->ming_xiao_body(world);
    CHECK(npc->body() == 0b100100);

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
    const MingXiaoState* m = loaded->ming_xiao();
    REQUIRE(m);
    CHECK(m->severed_mask == 0b100100);
    CHECK(m->connected == 4);
    CHECK(loaded->body() == 0b100100);
    CHECK(m->hit_points[2] == -5);
    CHECK(m->hit_points[3] == 42.5f);
    CHECK(m->hit_points[0] == 100);
    CHECK(m->regrow_timers[5] == 61.25);
    CHECK(m->regrow_timers[0] == MingXiaoState::kNever);
    CHECK(m->severed[2] == 1234);
    CHECK(m->severed[1] == kNoEntity);
    CHECK(m->proxies[2] == kNoEntity);
    CHECK(m->proxy_registered[2]);
    CHECK_FALSE(m->proxy_registered[1]);
    CHECK(m->last_lost == 5);
    CHECK(m->charge_ready == 12.5);
    CHECK(m->spit_timer == doctest::Approx(ming->spit_timer));
    CHECK(m->tentacle_id == -1);
}
