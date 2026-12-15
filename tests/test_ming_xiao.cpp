#include "openbl/formats/bsp.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/game/melee.hpp"
#include "openbl/game/ming_xiao.hpp"
#include "openbl/game/npc_actions.hpp"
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
#include <cmath>
#include <random>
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

TEST_CASE("Ming Xiao: which tentacle a blow strikes, by her last hit group") {
    MingXiaoRules rules; // The code's defaults.
    MingXiaoState ming;
    std::mt19937 rng(1);
    // A shot's (0x10395650): straight from the group, the tentacle on or not.
    const int shots[][2] = {{0, -1}, {1, -2}, {2, -1}, {3, -1}, {4, 1},  {5, 0},
                            {6, 5},  {7, 4},  {8, 3},  {9, 2},  {10, -1}};
    for (const auto& [group, tentacle] : shots) {
        ming.last_hit_group = group;
        CHECK(ming_xiao_struck_tentacle(rules, ming, false, rng) == tentacle);
    }
    ming.severed_mask = 1u << 1;
    ming.last_hit_group = 4;
    CHECK(ming_xiao_struck_tentacle(rules, ming, false, rng) == 1);
    // A melee weapon's (0x103952b0): an arm's group, back along its side to
    // the first still on.
    CHECK(ming_xiao_struck_tentacle(rules, ming, true, rng) == 3);
    ming.severed_mask |= 1u << 3;
    CHECK(ming_xiao_struck_tentacle(rules, ming, true, rng) == 5);
    ming.severed_mask |= 1u << 5;
    CHECK(ming_xiao_struck_tentacle(rules, ming, true, rng) == -1);
    ming.last_hit_group = 5;
    CHECK(ming_xiao_struck_tentacle(rules, ming, true, rng) == 0);
    ming.last_hit_group = 7;
    CHECK(ming_xiao_struck_tentacle(rules, ming, true, rng) == 4);
    ming.last_hit_group = 6;
    CHECK(ming_xiao_struck_tentacle(rules, ming, true, rng) == -1);
    ming.last_hit_group = 9;
    CHECK(ming_xiao_struck_tentacle(rules, ming, true, rng) == 2);
    ming.last_hit_group = 8;
    CHECK(ming_xiao_struck_tentacle(rules, ming, true, rng) == -1);
    ming.last_hit_group = 1;
    CHECK(ming_xiao_struck_tentacle(rules, ming, true, rng) == -2);
    // The body or no group: under MeleeTentacleHitPercent of 100, the first
    // still on of 1, 0, 3, 2, 5, 4.
    rules.melee_tentacle_hit_percent = 100;
    for (const int group : {0, 2, 3}) {
        ming.last_hit_group = group;
        CHECK(ming_xiao_struck_tentacle(rules, ming, true, rng) == 0);
    }
    ming.severed_mask = 0b111111;
    CHECK(ming_xiao_struck_tentacle(rules, ming, true, rng) == -1);
    ming.severed_mask = 0;
    rules.melee_tentacle_hit_percent = 0;
    CHECK(ming_xiao_struck_tentacle(rules, ming, true, rng) == -1);
    rules.melee_tentacle_hit_percent = 20;
    int tentacle_hits = 0;
    for (int n = 0; n < 1000; ++n) {
        tentacle_hits += ming_xiao_struck_tentacle(rules, ming, true, rng) == 1 ? 1 : 0;
    }
    CHECK(tentacle_hits > 150);
    CHECK(tentacle_hits < 250);

    // Her body's share (NohitDamageDivide 4): whole points over it, made
    // whole, at least 1.
    rules = {};
    CHECK(ming_xiao_body_damage(rules, 10) == 2);
    CHECK(ming_xiao_body_damage(rules, 9.9f) == 2);
    CHECK(ming_xiao_body_damage(rules, 8) == 2);
    CHECK(ming_xiao_body_damage(rules, 7) == 1);
    CHECK(ming_xiao_body_damage(rules, 4) == 1);
    CHECK(ming_xiao_body_damage(rules, 0) == 1);
    CHECK(ming_xiao_body_damage(rules, 400) == 100);
}

TEST_CASE("Ming Xiao: blows on her tentacles take their hit points and sever them; her body takes a share") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const MingXiaoRules& r = rules.ming_xiao;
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
    Character* sheet = world.character(id);
    REQUIRE(sheet);
    const auto health = [&] { return sheet->current("Health"); }; // The damage taken.
    world.take_floaters();
    using Kind = MingXiaoState::Event::Kind;

    // Plain damage on tentacle 0 (front right, hit group 5): its hit
    // points, her own floater of it, nothing on her health.
    const formats::Vec3 at{10, 20, 30};
    CHECK_FALSE(world.hurt_npc(id, 30, 0, kNoEntity, {false, false, 5, at}));
    CHECK(ming->hit_points[0] == r.tentacle_hp_initial - 30);
    CHECK(health() == 0);
    auto floaters = world.take_floaters();
    REQUIRE(floaters.size() == 1);
    CHECK(floaters[0].victim == id);
    CHECK(floaters[0].points == 30);
    REQUIRE(ming->events.size() == 1);
    CHECK(ming->events[0].kind == Kind::TentacleStruck);
    CHECK(ming->events[0].tentacle == 0);
    CHECK(ming->events[0].at == at);
    // Dice: the tentacle's hit points, and her health takes it all the
    // same (the base applies dice damage again).
    world.hurt_npc(id, 20, 0, kNoEntity, {true, false, 5, at});
    CHECK(ming->hit_points[0] == r.tentacle_hp_initial - 50);
    CHECK(health() == 20);
    CHECK(world.take_floaters().front().points == 20);
    // Plain on her body (hit group 2): a share, floated.
    world.hurt_npc(id, 30, 0, kNoEntity, {false, false, 2, at});
    CHECK(health() == 30);
    CHECK(world.take_floaters().front().points == 10);
    // Damage that traces nothing goes by the last group (her body).
    world.hurt_npc(id, 9, 0, kNoEntity, {});
    CHECK(health() == 33);
    // Her head, with more than two tentacles on: a share too.
    world.hurt_npc(id, 30, 0, kNoEntity, {false, false, 1, at});
    CHECK(health() == 43);
    // A melee weapon's plain damage is MeleeDamageScalar times (rules.txt's 1).
    world.hurt_npc(id, 30, 0, kNoEntity, {false, true, 1, at});
    CHECK(health() == 43 + static_cast<int>(ming_xiao_body_damage(r, 30 * r.melee_damage_scalar)));
    const int before_sever = health();

    // What is left of tentacle 0 severs it: gone from her mask, her count,
    // her body value and her ideal range.
    ming->events.clear();
    world.hurt_npc(id, r.tentacle_hp_initial - 50, 0, kNoEntity, {false, false, 5, at});
    CHECK(ming->hit_points[0] <= 0);
    CHECK(ming->severed_mask == 1);
    CHECK(ming->connected == 5);
    CHECK(npc->body() == 1);
    CHECK(ming->last_lost == 0);
    CHECK(ming->ideal_range == doctest::Approx(1000.0f / 6.0f));
    REQUIRE(ming->events.size() == 2);
    CHECK(ming->events[0].kind == Kind::Severed);
    CHECK(ming->events[0].made);
    CHECK(ming->events[0].tentacle == 0);
    CHECK(ming->events[1].kind == Kind::TentacleStruck);
    CHECK(health() == before_sever);

    // game::MingXiao makes the severed tentacle by her (with no pose, from
    // her middle) and plays the burst and the blow's effect.
    const std::size_t tentacles = world.find_by_class("npc_VMingXiaoTentacle").size();
    game::MingXiao fight;
    fight.update(world);
    CHECK(ming->events.empty());
    CHECK(world.find_by_class("npc_VMingXiaoTentacle").size() == tentacles + 1);
    const EntityId child = ming->severed[0];
    REQUIRE(child != kNoEntity);
    const auto* severed = dynamic_cast<const Npc*>(world.entity(child));
    REQUIRE(severed);
    REQUIRE(severed->ming_xiao_tentacle());
    CHECK(severed->ming_xiao_tentacle()->mother == id);
    CHECK(severed->ming_xiao_tentacle()->tentacle_id == 0);
    CHECK(model_of(*severed).ends_with("mingxiao_tenticle.mdl"));
    const formats::Vec3 her = npc->position(), its = severed->position();
    CHECK(std::hypot(its[0] - her[0], its[1] - her[1]) < 100.0f);
    const auto effects = fight.take_effects();
    REQUIRE(effects.size() == 2);
    CHECK(effects[0].name == "Ming_xiao_tentacle_burst_emitter");
    CHECK(effects[0].bone == "Bip01 R Forearm");
    CHECK_FALSE(effects[0].at);
    CHECK(effects[1].name == "Ming_xiao_tentacle_damage_emitter");
    REQUIRE(effects[1].at);
    CHECK(*effects[1].at == at);
    // Struck where it was: her body's share.
    world.hurt_npc(id, 30, 0, kNoEntity, {false, false, 5, at});
    CHECK(health() == before_sever + 10);

    // Two tentacles on at most: her head takes the whole blow.
    for (const int group : {4, 9, 8}) {
        world.hurt_npc(id, 1000, 0, kNoEntity, {false, false, group, at});
    }
    CHECK(ming->connected == 2);
    CHECK(ming->severed_mask == 0b1111);
    CHECK(ming->ideal_range == 300);
    ming->events.clear();
    const int before_head = health();
    world.hurt_npc(id, 30, 0, kNoEntity, {false, false, 1, at});
    CHECK(health() == before_head + 30);
    REQUIRE(ming->events.size() == 1);
    CHECK(ming->events[0].kind == Kind::HeadStruck);

    // Saved: her last hit group, and whose the severed tentacle is.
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
    REQUIRE(loaded->ming_xiao());
    CHECK(loaded->ming_xiao()->last_hit_group == 1);
    CHECK(loaded->ming_xiao()->severed[0] == child);
    const auto* kept = dynamic_cast<const Npc*>(again.entity(child));
    REQUIRE(kept);
    REQUIRE(kept->ming_xiao_tentacle());
    CHECK(kept->ming_xiao_tentacle()->mother == id);
    CHECK(kept->ming_xiao_tentacle()->tentacle_id == 0);
}

TEST_CASE("NPC playback rates: what plays faster ends, travels and strikes sooner") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/ch_temple_4.bsp"));
    World world(bsp);
    world.set_files(&fs);
    world.start();
    const auto found = world.find("MingXiao2");
    REQUIRE(found.size() == 1);
    const EntityId id = found.front();
    Entity* ming = world.entity(id);
    REQUIRE(ming);
    const std::string monster = "models/character/monster/mingxiao/mingxiao.mdl";
    ming->set_value("model", monster);
    game::NpcActions actions(fs);

    // Rear_Up (ACT_ROAR_SHORT): 35 frames at 30 fps, carrying her forward.
    const auto roar = actions.sequence(world, id, "ACT_ROAR_SHORT");
    REQUIRE(roar);
    const float d = roar->duration;
    CHECK(d == doctest::Approx(35.0f / 30.0f));
    const formats::Vec3 start = ming->position();
    const float yaw = ming->yaw();
    const auto moved = [&] {
        const formats::Vec3 p = ming->position();
        return std::hypot(p[0] - start[0], p[1] - start[1]);
    };
    REQUIRE(actions.play(world, id, {"ACT_ROAR_SHORT"}, 0.0f));
    CHECK(actions.playing(id)->rate == 1.0f);
    actions.update(world, d + 0.01f);
    CHECK_FALSE(actions.busy(id));
    const float own_pace = moved();
    CHECK(own_pace > 5.0f);
    ming->place(world, start, yaw);
    // At 1.5: over in two thirds of the time, as far.
    REQUIRE(actions.play(world, id, {"ACT_ROAR_SHORT"}, 10.0f, std::nullopt, true, 1.5f));
    CHECK(actions.playing(id)->rate == 1.5f);
    actions.update(world, 10.0f + d / 1.5f * 0.5f);
    CHECK(moved() < own_pace);
    actions.update(world, 10.0f + d / 1.5f - 0.01f);
    CHECK(actions.busy(id));
    actions.update(world, 10.0f + d / 1.5f + 0.01f);
    CHECK_FALSE(actions.busy(id));
    CHECK(moved() == doctest::Approx(own_pace).epsilon(0.02));
    ming->place(world, start, yaw);

    // A loop keeps the rate it started with while it goes on (the
    // original sets it as the activity changes).
    REQUIRE(actions.loop(world, id, "ACT_RUN", 20.0f, 1.6f));
    CHECK(actions.playing(id)->rate == 1.6f);
    REQUIRE(actions.loop(world, id, "ACT_RUN", 20.5f, 1.2f));
    CHECK(actions.playing(id)->rate == 1.6f);
    actions.stop(world, id);

    // Her swing at 1.5 (piercing_Tenticle_rAttack: 70 frames at 30 fps,
    // its tentacle striking from cycle 0.363): the strikes come at 0.363 x
    // 70 / 30 / 1.5 seconds, and it is over at 70 / 30 / 1.5.
    const game::MeleeMoves moves = game::MeleeMoves::load(fs, monster, "");
    const auto pierce = moves.of_activity("ACT_MELEE_ATTACK_MIDDLE_RIGHT");
    REQUIRE(pierce.size() == 1);
    const game::MeleeAttack& attack = *pierce.front();
    CHECK(attack.duration == doctest::Approx(70.0f / 30.0f));
    REQUIRE_FALSE(attack.hits.empty());
    float earliest = 1.0f;
    for (const game::MeleeHitWindow& h : attack.hits) {
        earliest = std::min(earliest, h.start);
    }
    CHECK(earliest == doctest::Approx(0.363f).epsilon(0.01));
    const float first = earliest * attack.duration / 1.5f;
    const formats::Vec3 feet = ming->position();
    game::MeleeFighter fast, slow;
    fast.start(attack, 0.0f, 1.5f);
    slow.start(attack, 0.0f);
    CHECK(fast.rate() == 1.5f);
    CHECK(fast.update(moves, first - 0.05f, feet, yaw).empty());
    CHECK(slow.update(moves, first - 0.05f, feet, yaw).empty());
    CHECK_FALSE(fast.update(moves, first + 0.05f, feet, yaw).empty());
    CHECK(slow.update(moves, first + 0.05f, feet, yaw).empty());
    fast.update(moves, attack.duration / 1.5f - 0.01f, feet, yaw);
    CHECK(fast.current() != nullptr);
    fast.update(moves, attack.duration / 1.5f + 0.01f, feet, yaw);
    CHECK(fast.current() == nullptr);
    CHECK(slow.current() != nullptr);
}
