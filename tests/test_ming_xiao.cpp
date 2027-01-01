#include "openbl/formats/bsp.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/game/boss_bars.hpp"
#include "openbl/game/discipline_victims.hpp"
#include "openbl/game/melee.hpp"
#include "openbl/game/ming_xiao.hpp"
#include "openbl/game/ming_xiao_tentacle.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/render/entity_state.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/discipline_targets.hpp"
#include "openbl/sim/ming_xiao.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/script_host.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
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

    game::MingXiao fight(fs);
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
    game::MingXiao fight(fs);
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

TEST_CASE("Ming Xiao's fight: her rates, her tentacles' blows and their reach") {
    MingXiaoRules rules;
    rules.speed_general = {1.5f, -0.1f};
    rules.speed_attack = {1.4f, 0.05f};
    rules.speed_movement = {1.6f, 0.1f};
    MingXiaoState state;
    // Her SetActivity hook: the gaits at the movement rate, ACT_MELEE_ATTACK
    // at the attack rate, any other (her tentacles' own blows too) at the
    // general one; by the tentacles she has lost.
    CHECK(game::ming_xiao_rate(rules, state, "ACT_WALK") == doctest::Approx(1.6f));
    CHECK(game::ming_xiao_rate(rules, state, "ACT_RUN") == doctest::Approx(1.6f));
    CHECK(game::ming_xiao_rate(rules, state, "ACT_MELEE_ATTACK") == doctest::Approx(1.4f));
    CHECK(game::ming_xiao_rate(rules, state, "ACT_MELEE_ATTACK_FRONT_RIGHT") == doctest::Approx(1.5f));
    CHECK(game::ming_xiao_rate(rules, state, "ACT_CHARGE_ATTACK") == doctest::Approx(1.5f));
    state.connected = 2;
    CHECK(game::ming_xiao_rate(rules, state, "ACT_IDLE") == doctest::Approx(1.1f));
    CHECK(game::ming_xiao_rate(rules, state, "ACT_RUN") == doctest::Approx(2.0f));
    // At least 0.1.
    rules.speed_general = {0.5f, -0.2f};
    CHECK(game::ming_xiao_rate(rules, state, "ACT_IDLE") == doctest::Approx(0.1f));
    // A proxy's: ProxySpeedX*, as they are.
    MingXiaoState proxy;
    proxy.tentacle_id = 2;
    proxy.connected = 2;
    rules.proxy_speed_general = 0.05f;
    rules.proxy_speed_attack = 2.5f;
    rules.proxy_speed_movement = 3.0f;
    CHECK(game::ming_xiao_rate(rules, proxy, "ACT_RUN") == doctest::Approx(3.0f));
    CHECK(game::ming_xiao_rate(rules, proxy, "ACT_WALK") == doctest::Approx(3.0f));
    CHECK(game::ming_xiao_rate(rules, proxy, "ACT_MELEE_ATTACK") == doctest::Approx(2.5f));
    CHECK(game::ming_xiao_rate(rules, proxy, "ACT_MELEE_ATTACK_FRONT_LEFT") == doctest::Approx(0.05f));
    CHECK(game::ming_xiao_rate(rules, proxy, "ACT_IDLE") == doctest::Approx(0.05f));

    CHECK(game::ming_xiao_attack_activity(0) == "ACT_MELEE_ATTACK_FRONT_RIGHT");
    CHECK(game::ming_xiao_attack_activity(1) == "ACT_MELEE_ATTACK_FRONT_LEFT");
    CHECK(game::ming_xiao_attack_activity(2) == "ACT_MELEE_ATTACK_MIDDLE_RIGHT");
    CHECK(game::ming_xiao_attack_activity(3) == "ACT_MELEE_ATTACK_MIDDLE_LEFT");
    CHECK(game::ming_xiao_attack_activity(4).empty());
    // CanTentacleAttack's reach, origin to origin.
    CHECK_FALSE(game::ming_xiao_tentacle_range(0, 99.0f));
    CHECK(game::ming_xiao_tentacle_range(0, 100.0f));
    CHECK(game::ming_xiao_tentacle_range(1, 299.0f));
    CHECK_FALSE(game::ming_xiao_tentacle_range(1, 300.0f));
    CHECK(game::ming_xiao_tentacle_range(2, 150.0f));
    CHECK_FALSE(game::ming_xiao_tentacle_range(3, 200.0f));
    CHECK_FALSE(game::ming_xiao_tentacle_range(4, 149.0f));
    CHECK(game::ming_xiao_tentacle_range(5, 150.0f));
    CHECK_FALSE(game::ming_xiao_tentacle_range(6, 150.0f));
}

TEST_CASE("Ming Xiao's fight: once the monster she strikes with her tentacles, charges the near, keeps her "
          "distance and goes where she can see the player") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/ch_temple_4.bsp"));
    World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.start();
    Player& player = world.spawn_player();
    player.unkillable = true;
    const auto found = world.find("MingXiao2");
    REQUIRE(found.size() == 1);
    const EntityId id = found.front();
    auto* ming = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(ming);
    world.advance(0.1);

    game::NpcActions actions(fs);
    game::MingXiao fight(fs);
    fight.reset("ch_temple_4");
    // Her graph: the links her hull (15) walks.
    REQUIRE(fight.graph());
    CHECK(fight.graph()->size() > 0);
    std::mt19937 rng(7);
    float t = 1.0f;
    std::vector<std::string> log;
    int tentacle_blows = 0, charge_blows = 0;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            for (const game::NpcBlow& b :
                 fight.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr)) {
                if (!b.attack) {
                    CHECK(b.shot); // Her spit (the next case).
                    continue;
                }
                const sim::MeleeWeapon* w = fight.weapon(id);
                REQUIRE(w);
                if (b.attack->label == "charge_attack") {
                    ++charge_blows;
                    CHECK(fight.item(id) == "item_w_mingxiao_spit");
                } else {
                    ++tentacle_blows;
                    CHECK(fight.item(id) == "item_w_mingxiao_melee");
                }
            }
            actions.update(world, t);
            for (std::string& line : fight.take_log()) {
                log.push_back(std::move(line));
            }
        }
    };
    const auto said = [&](std::string_view what) {
        return std::count_if(log.begin(), log.end(),
                             [&](const std::string& l) { return l.find(what) != std::string::npos; });
    };
    const auto all = [&] {
        std::string s;
        for (const std::string& l : log) {
            s += l + "\n";
        }
        return s;
    };

    // Before her change, nothing of hers runs.
    run(0.5f);
    CHECK_FALSE(fight.driving(id));
    CHECK(fight.schedule(id) == game::MingXiao::Sched::None);
    // Her change: the monster's hull (MING_XIAO_HULL, 68 by 68 by 100).
    REQUIRE(world.fire_input(id, "StartTransformation", {}, kNoEntity, kNoEntity));
    world.advance(2.2);
    REQUIRE(ming->ming_transformed());
    const NpcHull hull = npc_hull(*ming);
    CHECK(hull.mins == kMingXiaoHullMins);
    CHECK(hull.maxs == kMingXiaoHullMaxs);

    // The way from her with the most room for her hull.
    constexpr std::int32_t kMask =
        contents::Solid | contents::Window | contents::Grate | contents::Moveable | contents::MonsterClip;
    const formats::Vec3 home = ming->position();
    float best = 0.0f, yaw = 0.0f;
    for (int i = 0; i < 16; ++i) {
        const float y = static_cast<float>(i) * 22.5f / 57.29577951308232f;
        const formats::Vec3 from{home[0], home[1], home[2] + 4.0f};
        const formats::Vec3 to{from[0] + std::cos(y) * 400.0f, from[1] + std::sin(y) * 400.0f, from[2]};
        const Trace tr = world.trace(from, to, kMingXiaoHullMins, kMingXiaoHullMaxs, kMask, id);
        if (!tr.start_solid && tr.fraction * 400.0f > best) {
            best = tr.fraction * 400.0f;
            yaw = y;
        }
    }
    CAPTURE(best);
    REQUIRE(best >= 260.0f);
    const auto ahead = [&](float d) {
        const formats::Vec3 at = ming->position();
        return formats::Vec3{at[0] + std::cos(yaw) * d, at[1] + std::sin(yaw) * d, at[2] + 2.0f};
    };
    ming->face(world, yaw * 57.29577951308232f);

    // The player 220 units off (her front tentacles' reach): she takes them
    // for her enemy and strikes, with her melee weapon's dice.
    REQUIRE(player.teleport(world, ahead(220.0f)));
    player.move(world, {}, 1.0f / 60.0f);
    run(5.0f);
    INFO(all());
    CHECK(said("sees the player") >= 1);
    CHECK(fight.state(id) == game::MingXiao::State::Combat);
    CHECK(fight.fighting(id));
    CHECK(fight.fighting_anyone());
    CHECK(said("strikes with tentacle") >= 1);
    CHECK(tentacle_blows >= 1);
    // Her tentacles waiting their next blows: she keeps her distance.
    run(3.0f);
    CHECK(said("keeps her distance") + said("no room to circle") >= 1);

    // Within 120: she charges (due at once), with her spit's dice.
    REQUIRE(player.teleport(world, ahead(100.0f)));
    player.move(world, {}, 1.0f / 60.0f);
    for (int i = 0; i < 4 && said("charges") == 0; ++i) {
        REQUIRE(player.teleport(world, ahead(100.0f)));
        player.move(world, {}, 1.0f / 60.0f);
        run(1.0f);
    }
    CHECK(said("charges") >= 1);
    // ChargeResetTimeNormal on before the next.
    CHECK(ming->ming_xiao()->charge_ready > world.time());
    // Her three passes, the player kept before her: one blow in all.
    for (int i = 0; i < 100 && fight.schedule(id) == game::MingXiao::Sched::Charge; ++i) {
        REQUIRE(player.teleport(world, ahead(70.0f)));
        player.move(world, {}, 1.0f / 60.0f);
        run(0.1f);
    }
    CHECK(fight.schedule(id) != game::MingXiao::Sched::Charge);
    CHECK(said("charges") == 1);
    CHECK(charge_blows == 1);

    // Struck in the head with two tentacles or fewer on: she reels.
    MingXiaoState* state = ming->ming_xiao();
    state->events.push_back({MingXiaoState::Event::Kind::HeadStruck});
    run(0.1f);
    CHECK(fight.schedule(id) == game::MingXiao::Sched::HitInHead);
    CHECK(said("reels from a blow to the head") == 1);
    REQUIRE(actions.playing(id));
    CHECK(std::any_of(actions.playing(id)->poses.begin(), actions.playing(id)->poses.end(),
                      [](const auto& p) { return p.first == "hit_yaw" && std::abs(p.second) <= 90.0f; }));
    run(4.0f);
    CHECK(fight.schedule(id) != game::MingXiao::Sched::HitInHead);

    // Her death: her death schedule, then dead.
    world.hurt_npc(id, 100000.0f, 0, player.id());
    run(0.5f);
    CHECK(fight.schedule(id) == game::MingXiao::Sched::Die);
    run(8.0f);
    CHECK(said("dies") == 1);
    CHECK_FALSE(fight.driving(id));
    CHECK_FALSE(fight.fighting_anyone());
}

TEST_CASE("Ming Xiao's fight: the line-of-sight node is the nearest to her with the shot clear, past the "
          "least distance") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/ch_temple_4.bsp"));
    World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.start();
    const EntityId id = world.find("MingXiao2").front();
    const auto graph = game::NavGraph::load(fs, "ch_temple_4", kMingXiaoHull);
    REQUIRE(graph);
    const formats::Vec3 at = world.entity(id)->position();
    const auto d2 = [](const formats::Vec3& a, const formats::Vec3& b) {
        const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
        return x * x + y * y + z * z;
    };
    // Every node shoots: the nearest of hers but her own, farther than the
    // least from the threat.
    const formats::Vec3 threat = at;
    const auto any = graph->los_node(
        world, id, threat, 65.0f, 1024.0f, [](std::size_t) { return false; },
        [](const formats::Vec3&) { return true; });
    REQUIRE(any);
    const auto start = graph->nearest_node(world, id, at);
    REQUIRE(start);
    CHECK(graph->nodes()[*any] != *start);
    CHECK(d2(graph->nodes()[*any], threat) > 65.0f * 65.0f);
    // Locked, it is passed over for the next.
    const std::size_t first = *any;
    const auto next = graph->los_node(
        world, id, threat, 65.0f, 1024.0f, [&](std::size_t n) { return n == first; },
        [](const formats::Vec3&) { return true; });
    REQUIRE(next);
    CHECK(*next != first);
    // None shoots: none.
    CHECK_FALSE(graph->los_node(
        world, id, threat, 65.0f, 1024.0f, [](std::size_t) { return false; },
        [](const formats::Vec3&) { return false; }));
}

TEST_CASE("Ming Xiao's fight: she spits at the player beyond her tentacles' reach, and her spit sticks on "
          "them and slows them for 7 s") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/ch_temple_4.bsp"));
    World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.start();
    Player& player = world.spawn_player();
    player.unkillable = true;
    const EntityId id = world.find("MingXiao2").front();
    auto* ming = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(ming);
    world.advance(0.1);
    REQUIRE(world.fire_input(id, "StartTransformation", {}, kNoEntity, kNoEntity));
    world.advance(2.2);
    REQUIRE(ming->ming_transformed());
    MingXiaoState* state = ming->ming_xiao();
    REQUIRE(state);
    // Her first spit not before SpitAttackTime (15 s with her six
    // tentacles) from her spawn.
    CHECK(state->spit_timer > world.time() + 10.0);
    state->spit_timer = world.time(); // (Due now.)

    game::NpcActions actions(fs);
    game::MingXiao fight(fs);
    fight.reset("ch_temple_4");
    // (A seed whose spit strikes: her aim, the body target 20 units up,
    // passes over a standing player's box on a high roll, as the original's.)
    std::mt19937 rng(13);
    float t = 1.0f;
    std::vector<std::string> log;
    std::vector<game::MingXiao::Effect> effects;
    int shots = 0, others = 0;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            for (const game::NpcBlow& b :
                 fight.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr)) {
                if (!b.attack && b.shot && b.victim == kNoEntity) {
                    ++shots;
                } else {
                    ++others;
                }
            }
            actions.update(world, t);
            for (std::string& line : fight.take_log()) {
                log.push_back(std::move(line));
            }
            for (game::MingXiao::Effect& fx : fight.take_effects()) {
                effects.push_back(std::move(fx));
            }
        }
    };
    const auto said = [&](std::string_view what) {
        return std::count_if(log.begin(), log.end(),
                             [&](const std::string& l) { return l.find(what) != std::string::npos; });
    };
    const auto all = [&] {
        std::string s;
        for (const std::string& l : log) {
            s += l + "\n";
        }
        return s;
    };
    const auto played = [&](std::string_view name) {
        return std::find_if(effects.begin(), effects.end(),
                            [&](const game::MingXiao::Effect& fx) { return fx.name == name; });
    };

    // The way from her with the most room: the player 350 units down it,
    // past her front tentacles' 300 (her back ones throw only what they
    // carry), with her lines of fire clear.
    constexpr std::int32_t kMask =
        contents::Solid | contents::Window | contents::Grate | contents::Moveable | contents::MonsterClip;
    const formats::Vec3 home = ming->position();
    float best = 0.0f, yaw = 0.0f;
    for (int i = 0; i < 32; ++i) {
        const float y = static_cast<float>(i) * 11.25f / 57.29577951308232f;
        const formats::Vec3 from{home[0], home[1], home[2] + 4.0f};
        const formats::Vec3 to{from[0] + std::cos(y) * 600.0f, from[1] + std::sin(y) * 600.0f, from[2]};
        const Trace tr = world.trace(from, to, {-16, -16, 0}, {16, 16, 72}, kMask, id);
        if (!tr.start_solid && tr.fraction * 600.0f > best) {
            best = tr.fraction * 600.0f;
            yaw = y;
        }
    }
    CAPTURE(best);
    REQUIRE(best >= 380.0f);
    ming->face(world, yaw * 57.29577951308232f);
    REQUIRE(player.teleport(
        world, {home[0] + std::cos(yaw) * 350.0f, home[1] + std::sin(yaw) * 350.0f, home[2] + 2.0f}));
    player.move(world, {}, 1.0f / 60.0f);
    Character* me = player.character();
    REQUIRE(me);
    const int encumbrance = me->current("Encumbrance");
    CHECK(encumbrance == 0);

    // She spits: Spit Attack (ACT_RANGE_ATTACK1), its 3031 the vomit at her
    // mouth and the shot; her next spit 15 s off.
    for (int i = 0; i < 40 && said("spits at the player") == 0; ++i) {
        run(0.1f);
    }
    INFO(all());
    REQUIRE(said("spits at the player") == 1);
    CHECK(said("strikes with tentacle") == 0);
    CHECK(state->spit_timer > world.time() + 13.0);
    const auto mouth = played("Ming_xiao_vomit_emitter");
    REQUIRE(mouth != effects.end());
    CHECK(mouth->on == id);
    CHECK(mouth->bone == "Bip01 MouthRoot");
    REQUIRE(fight.spits().size() == 1);
    const game::MingXiao::Spit spit = fight.spits().front();
    CHECK(spit.speed == doctest::Approx(750.0f));
    CHECK(spit.position[2] == doctest::Approx(home[2] + 55.0f).epsilon(0.02));
    CHECK(fight.spit_particles() == "Ming_xiao_vomit_projectile_emitter");

    // 350 units at 750 a second: it strikes the player and sticks on them,
    // its dice the spit's, its slow on them (Encumbrance 500 more), the
    // vomit over their body and in their view.
    run(1.0f);
    CHECK(shots == 1);
    CHECK(others == 0);
    CHECK(said("slows the player with her spit") == 1);
    CHECK(me->current("Encumbrance") == encumbrance + 500);
    REQUIRE(fight.spits().size() == 1);
    CHECK(fight.spits().front().stuck_on == player.id());
    const auto body = played("Ming_xiao_vomit_player_emitter");
    REQUIRE(body != effects.end());
    CHECK(body->on == player.id());
    CHECK(body->tree);
    const auto view = played("Ming_xiao_hud_vomit_emitter");
    REQUIRE(view != effects.end());
    CHECK(view->screen);
    REQUIRE(fight.spit_weapon());
    CHECK(fight.spit_item() == "item_w_mingxiao_spit");

    // Stuck, it goes where they go.
    REQUIRE(player.teleport(
        world, {home[0] + std::cos(yaw) * 330.0f, home[1] + std::sin(yaw) * 330.0f, home[2] + 2.0f}));
    run(0.1f);
    REQUIRE(fight.spits().size() == 1);
    const formats::Vec3 held = fight.spits().front().position;
    const formats::Vec3 feet = player.feet();
    CHECK(std::hypot(held[0] - feet[0], held[1] - feet[1]) < 40.0f);

    // 7 s after it struck, the slow is off and it is gone.
    run(7.0f);
    CHECK(fight.spits().empty());
    CHECK(me->current("Encumbrance") == encumbrance);
}

TEST_CASE("Invincible NPCs refuse all damage; MakeInvincible sets it from its parameter") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    // The tutorial's Jack is invincible ("invincible" 1): every NPC class's
    // OnTakeDamage refuses damage while m_bInvincible is set (0x102bed30).
    {
        const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
        World world(bsp);
        world.set_files(&fs);
        world.set_rules(&rules);
        world.start();
        const auto jack = world.find("Jack");
        REQUIRE_FALSE(jack.empty());
        REQUIRE(world.entity(jack.front())->number("invincible") != 0);
        const Character* sheet = world.character(jack.front());
        REQUIRE(sheet);
        world.take_floaters();
        CHECK_FALSE(world.hurt_npc(jack.front(), 1000.0f, 0, kNoEntity));
        CHECK(sheet->current("Health") == 0);
        CHECK(world.take_floaters().empty());
        // But his OnDamaged fires, once a moment, he the activator: two
        // blows in one moment run the map's logic_hit_jack once, and it one
        // of his two lines ("I'd be pissed if this wasn't so cute").
        int hits = 0;
        std::vector<std::string> scenes;
        world.set_trace([&](const TraceEntry& entry) {
            if (entry.target == "logic_hit_jack" && entry.input == "Trigger") {
                ++hits;
                CHECK(entry.caller == jack.front());
            }
            if (entry.target.starts_with("logic_jack_hit_")) {
                scenes.emplace_back(entry.target);
            }
        });
        CHECK_FALSE(world.hurt_npc(jack.front(), 1.0f, 0, kNoEntity));
        world.advance(0.1);
        CHECK(hits == 1);
        CHECK_FALSE(world.hurt_npc(jack.front(), 1.0f, 0, kNoEntity));
        world.advance(0.5);
        CHECK(hits == 2);
        REQUIRE_FALSE(scenes.empty());
        CHECK((scenes.front() == "logic_jack_hit_1001" || scenes.front() == "logic_jack_hit_1006"));
        // Nothing else comes of it, and a blow does not move him.
        CHECK_FALSE(sheet->knockbacks);
        world.set_trace({});
    }
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/ch_temple_4.bsp"));
    World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.start();
    const EntityId id = world.find("MingXiao2").front();
    auto* npc = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(npc);
    const Character* sheet = world.character(id);
    REQUIRE(sheet);
    CHECK(npc->number("invincible") == 0);
    // MakeInvincible (0x102c2a30): its FIELD_BOOLEAN parameter, a number
    // not 0 true.
    REQUIRE(world.fire_input(id, "MakeInvincible", "1", kNoEntity, kNoEntity));
    CHECK(npc->number("invincible") == 1);
    const std::uint32_t hits = npc->hits();
    world.take_floaters();
    CHECK_FALSE(world.hurt_npc(id, 1000.0f, 0, kNoEntity, {false, false, 2, std::nullopt}));
    CHECK(sheet->current("Health") == 0);
    CHECK(npc->hits() == hits); // Not struck at all.
    CHECK(world.take_floaters().empty());
    REQUIRE(world.fire_input(id, "MakeInvincible", "0", kNoEntity, kNoEntity));
    CHECK(npc->number("invincible") == 0);
    world.hurt_npc(id, 30.0f, 0, kNoEntity, {false, false, 2, std::nullopt});
    CHECK(sheet->current("Health") > 0);
    REQUIRE(world.fire_input(id, "MakeInvincible", "", kNoEntity, kNoEntity));
    CHECK(npc->number("invincible") == 0);
}

TEST_CASE("The pathfinder's short random path keeps on straight from the node nearest the NPC") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/ch_temple_4.bsp"));
    World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.start();
    const EntityId id = world.find("MingXiao2").front();
    const auto graph = game::NavGraph::load(fs, "ch_temple_4");
    REQUIRE(graph);
    std::mt19937 rng(3);
    const formats::Vec3 facing{1, 0, 0};
    const auto none = [](std::size_t) { return false; };
    const std::vector<formats::Vec3> path = graph->short_random_path(world, id, 256.0f, facing, none, rng);
    REQUIRE(path.size() >= 2);
    // From the node nearest it.
    const auto first = graph->nearest_node(world, id, world.entity(id)->position());
    REQUIRE(first);
    CHECK(path.front() == *first);
    // Its links add up to the length asked, unless it ran out of steps or
    // of neighbours first.
    float length = 0;
    for (std::size_t i = 1; i < path.size(); ++i) {
        const formats::Vec3 a = path[i - 1], b = path[i];
        length += std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) +
                            (b[2] - a[2]) * (b[2] - a[2]));
    }
    INFO("length " << length << " over " << path.size() << " nodes");
    CHECK(length > 0.0f);
    CHECK(path.size() <= 21);
    // No zero length: none, and no node twice.
    CHECK(graph->short_random_path(world, id, 0.0f, facing, none, rng).empty());
    for (std::size_t i = 0; i < path.size(); ++i) {
        for (std::size_t j = i + 1; j < path.size(); ++j) {
            CHECK_FALSE(path[i] == path[j]);
        }
    }
    // A zero direction picks at random, as long a way.
    const auto any = graph->short_random_path(world, id, 256.0f, {0, 0, 0}, none, rng);
    CHECK_FALSE(any.empty());
}

TEST_CASE("Ming Xiao's severed tentacle flops for 4 s, turns into a grub that keeps from the player, and its "
          "death loses her the tentacle for good") {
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
    Player& player = world.spawn_player();
    player.unkillable = true;
    const EntityId id = world.find("MingXiao2").front();
    auto* ming = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(ming);
    MingXiaoState* state = ming->ming_xiao();
    REQUIRE(state);
    world.advance(0.1);

    game::NpcActions actions(fs);
    game::MingXiao fight(fs);
    fight.reset("ch_temple_4");
    game::MingXiaoTentacle tentacles(fs);
    tentacles.reset("ch_temple_4");
    tentacles.link(fight);
    // The grub's graph: the links its hull (17) walks.
    REQUIRE(tentacles.graph());
    std::mt19937 rng(11);
    float t = 1.0f;
    std::vector<std::string> log;
    std::vector<game::MingXiao::Effect> effects;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            fight.update(world);
            tentacles.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
            actions.update(world, t);
            for (std::string& line : fight.take_log()) {
                log.push_back(std::move(line));
            }
            for (std::string& line : tentacles.take_log()) {
                log.push_back(std::move(line));
            }
            for (game::MingXiao::Effect& fx : tentacles.take_effects()) {
                effects.push_back(std::move(fx));
            }
        }
    };
    const auto said = [&](std::string_view what) {
        return std::count_if(log.begin(), log.end(),
                             [&](const std::string& l) { return l.find(what) != std::string::npos; });
    };
    const auto all = [&] {
        std::string s;
        for (const std::string& l : log) {
            s += l + "\n";
        }
        return s;
    };
    const formats::Vec3 home = ming->position();

    // Tentacle 2 severed: the flopping tentacle, invincible, the human hull.
    world.hurt_npc(id, r.tentacle_hp_initial, 0, kNoEntity, {false, false, 9, std::nullopt});
    REQUIRE(state->connected == 5);
    run(0.2f);
    INFO(all());
    const EntityId child = state->severed[2];
    REQUIRE(child != kNoEntity);
    auto* severed = dynamic_cast<Npc*>(world.entity(child));
    REQUIRE(severed);
    MingXiaoTentacleState* own = severed->ming_xiao_tentacle();
    REQUIRE(own);
    CHECK(own->phase == MingXiaoTentacleState::Tentacle);
    CHECK(severed->number("invincible") == 1);
    CHECK(npc_hull(*severed).maxs == kNpcHullMaxs);
    CHECK(own->hit_ground); // Its landing heard, its flopping started.
    CHECK(tentacles.schedule(child) == game::MingXiaoTentacle::Sched::Wriggle);
    CHECK(tentacles.driving(child));
    const Character* sheet = world.character(child);
    REQUIRE(sheet);
    world.take_floaters();
    CHECK_FALSE(world.hurt_npc(child, 100.0f, 0, player.id()));
    CHECK(sheet->current("Health") == 0);
    CHECK(world.take_floaters().empty());

    // 4 s on: the grub's model and hull, still invincible, the change's effect.
    run(4.0f);
    CHECK(said("turns into a grub") >= 1);
    CHECK(model_of(*severed).ends_with("mingxiao_baby.mdl"));
    const NpcHull grub = npc_hull(*severed);
    CHECK(grub.mins == kMingTentacleHullMins);
    CHECK(grub.maxs == kMingTentacleHullMaxs);
    CHECK(own->hull == kMingTentacleHull);
    CHECK(std::any_of(effects.begin(), effects.end(), [](const auto& fx) {
        return fx.name == "Ming_xiao_tentacle_transform_emitter" && fx.at;
    }));
    CHECK(severed->number("invincible") == 1);
    // Its idle played, half a second, and up to a second more: the grub,
    // open to damage.
    run(4.0f);
    CHECK(own->phase == MingXiaoTentacleState::Grub);
    CHECK(severed->number("invincible") == 0);
    CHECK(said("is a grub") == 1);

    // The player within 256 units of it, its enemy: it runs from them.
    const formats::Vec3 at = severed->position();
    float yaw = 0.0f, best = 0.0f;
    for (int i = 0; i < 16; ++i) {
        const float y = static_cast<float>(i) * 22.5f / 57.29577951308232f;
        const formats::Vec3 from{at[0], at[1], at[2] + 4.0f};
        const formats::Vec3 to{from[0] + std::cos(y) * 200.0f, from[1] + std::sin(y) * 200.0f, from[2]};
        const Trace tr =
            world.trace(from, to, kNpcHullMins, kNpcHullMaxs,
                        contents::Solid | contents::Window | contents::Grate | contents::Moveable, child);
        if (!tr.start_solid && tr.fraction * 200.0f > best) {
            best = tr.fraction * 200.0f;
            yaw = y;
        }
    }
    REQUIRE(best >= 150.0f);
    const formats::Vec3 near{at[0] + std::cos(yaw) * 150.0f, at[1] + std::sin(yaw) * 150.0f, at[2] + 2.0f};
    REQUIRE(player.teleport(world, near));
    player.move(world, {}, 1.0f / 60.0f);
    tentacles.hand_enemy(child, player.feet());
    run(0.3f);
    CHECK(said("is handed the player as its enemy") + said("sees the player") >= 1);
    CHECK(said("runs from the player") + said("nowhere to run") + said("no way to run") >= 1);
    if (const auto goal = tentacles.goal(child)) {
        const formats::Vec3 p = player.feet();
        CHECK(std::hypot((*goal)[0] - p[0], (*goal)[1] - p[1]) > std::hypot(at[0] - p[0], at[1] - p[1]));
    }

    // Struck: it flinches, ready to hide again at once.
    own->hide_ready = 1e9;
    CHECK_FALSE(world.hurt_npc(child, 1.0f, 0, player.id()));
    run(0.05f);
    CHECK(own->hide_ready == 0);
    CHECK(tentacles.schedule(child) == game::MingXiaoTentacle::Sched::TakeHit);
    CHECK(said("flinches") == 1);

    // Her CoordinateTroops: a grub ahead of her and within 128 units is
    // told to scatter from her place; one behind her is not.
    run(1.5f);
    const float her_yaw = ming->yaw() / 57.29577951308232f;
    severed->place(
        world, {home[0] - std::cos(her_yaw) * 100.0f, home[1] - std::sin(her_yaw) * 100.0f, home[2]}, 0.0f);
    own->scatter = false;
    tentacles.coordinate(world, id, child);
    CHECK_FALSE(own->scatter);
    severed->place(
        world, {home[0] + std::cos(her_yaw) * 100.0f, home[1] + std::sin(her_yaw) * 100.0f, home[2]}, 0.0f);
    if (tentacles.schedule(child) != game::MingXiaoTentacle::Sched::Hide &&
        tentacles.schedule(child) != game::MingXiaoTentacle::Sched::Scatter) {
        tentacles.coordinate(world, id, child);
        CHECK(own->scatter);
        CHECK(own->scatter_center == ming->position());
    }
    own->scatter = false;

    // Its killing blow: its full points float, but it keeps a point, dying
    // and invincible, until its delayed death ends.
    world.take_floaters();
    const int left = hit_points(*sheet);
    REQUIRE(left > 1);
    CHECK_FALSE(world.hurt_npc(child, 50.0f, 0, player.id()));
    CHECK(hit_points(*sheet) == 1);
    CHECK(own->dying);
    CHECK(own->played_death_anim);
    CHECK(own->killer == player.id());
    CHECK(severed->number("invincible") == 1);
    const auto floaters = world.take_floaters();
    REQUIRE(floaters.size() == 1);
    CHECK(floaters[0].points == 50);
    run(0.05f);
    CHECK(tentacles.schedule(child) == game::MingXiaoTentacle::Sched::DelayedDie);
    // Saved mid-death: its state comes back.
    {
        formats::KvNode saved;
        saved.is_block = true;
        world.save_state(saved);
        World again(bsp);
        again.set_files(&fs);
        again.set_rules(&rules);
        again.start();
        again.load_state(saved);
        const auto* kept = dynamic_cast<const Npc*>(again.entity(child));
        REQUIRE(kept);
        REQUIRE(kept->ming_xiao_tentacle());
        const MingXiaoTentacleState& k = *kept->ming_xiao_tentacle();
        CHECK(k.phase == MingXiaoTentacleState::Grub);
        CHECK(k.hull == kMingTentacleHull);
        CHECK(k.dying);
        CHECK(k.played_death_anim);
        CHECK(k.killer == player.id());
        CHECK(k.hit_ground);
        CHECK(kept->number("invincible") == 1);
        CHECK(npc_hull(*kept).maxs == kMingTentacleHullMaxs);
    }
    // 1 to 4 s idle, its death played, its burst, then dead: she has lost
    // the tentacle for good (its regrowth due a second on).
    run(6.5f);
    CHECK(sim::dead(*sheet));
    CHECK(said("is gone for good") == 1);
    CHECK(said("dies, a moment on") == 1);
    CHECK(std::count_if(log.begin(), log.end(), [](const std::string& l) { return l.ends_with(") dies"); }) ==
          1);
    CHECK_FALSE(tentacles.driving(child));
    CHECK(std::any_of(effects.begin(), effects.end(),
                      [](const auto& fx) { return fx.name == "Ming_xiao_baby_death_emitter" && fx.at; }));
    CHECK(state->severed[2] == kNoEntity);
    CHECK(state->proxies[2] == kNoEntity);
    CHECK_FALSE(state->proxy_registered[2]);
    CHECK(state->hit_points[2] == r.tentacle_hp_regrown);
    CHECK(state->regrow_timers[2] > world.time() - 6.5);
    CHECK(state->regrow_timers[2] < world.time());
    CHECK(state->attack_timers[2] > world.time());
}

TEST_CASE("Ming Xiao's fight hands her enemy to each severed tentacle and looks at one a think, by turns") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/ch_temple_4.bsp"));
    World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.start();
    Player& player = world.spawn_player();
    player.unkillable = true;
    const EntityId id = world.find("MingXiao2").front();
    auto* ming = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(ming);
    world.advance(0.1);
    game::NpcActions actions(fs);
    game::MingXiao fight(fs);
    fight.reset("ch_temple_4");
    game::MingXiaoTentacle tentacles(fs);
    tentacles.reset("ch_temple_4");
    tentacles.link(fight);
    std::mt19937 rng(5);
    float t = 1.0f;
    std::vector<std::string> log;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            fight.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
            tentacles.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
            actions.update(world, t);
            for (std::string& line : tentacles.take_log()) {
                log.push_back(std::move(line));
            }
        }
    };
    REQUIRE(world.fire_input(id, "StartTransformation", {}, kNoEntity, kNoEntity));
    world.advance(2.2);
    REQUIRE(ming->ming_transformed());
    // The player struck her: her enemy.
    world.hurt_npc(id, 1.0f, 0, player.id(), {false, false, 2, std::nullopt});
    run(0.5f);
    const int before = ming->ming_xiao()->coordinate_id;
    run(0.35f); // Three or four thinks of hers: as many turns on.
    CHECK(ming->ming_xiao()->coordinate_id != before);
    // Severed now: the tentacle made takes her enemy.
    world.hurt_npc(id, rules.ming_xiao.tentacle_hp_initial, 0, player.id(), {false, false, 5, std::nullopt});
    run(0.3f);
    CHECK(std::count_if(log.begin(), log.end(), [](const std::string& l) {
              return l.find("is handed the player as its enemy") != std::string::npos;
          }) == 1);
}

TEST_CASE("Ming Xiao's tentacle lost for good grows back a second on, its regrowth gesture played over her") {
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
    Player& player = world.spawn_player();
    player.unkillable = true;
    const EntityId id = world.find("MingXiao2").front();
    auto* ming = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(ming);
    MingXiaoState* state = ming->ming_xiao();
    REQUIRE(state);
    world.advance(0.1);
    game::NpcActions actions(fs);
    game::MingXiao fight(fs);
    fight.reset("ch_temple_4");
    game::MingXiaoTentacle tentacles(fs);
    tentacles.reset("ch_temple_4");
    tentacles.link(fight);
    std::mt19937 rng(5);
    float t = 1.0f;
    std::vector<std::string> log;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            fight.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
            tentacles.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
            actions.update(world, t);
            for (std::string& line : fight.take_log()) {
                log.push_back(std::move(line));
            }
        }
    };
    const auto said = [&](std::string_view what) {
        return std::count_if(log.begin(), log.end(),
                             [&](const std::string& l) { return l.find(what) != std::string::npos; });
    };
    REQUIRE(world.fire_input(id, "StartTransformation", {}, kNoEntity, kNoEntity));
    world.advance(2.2);
    REQUIRE(ming->ming_transformed());
    world.hurt_npc(id, 1.0f, 0, player.id(), {false, false, 2, std::nullopt});
    run(0.3f);
    // Tentacle 0 (hit group 5) severed: hidden, her count and range down.
    world.hurt_npc(id, r.tentacle_hp_initial, 0, player.id(), {false, false, 5, std::nullopt});
    run(0.3f);
    REQUIRE(state->severed_mask == 1u);
    CHECK(state->connected == 5);
    CHECK(ming->body() == 1);
    const float shorter = state->ideal_range;
    CHECK(shorter == doctest::Approx(sim::ming_xiao_ideal_range(*state)));
    CHECK(state->regrow_gestures[0] == MingXiaoState::kNever);

    // Lost for good (its grub's death, 0x10397930): its gesture begins now,
    // the tentacle still gone until its time has passed.
    const double lost = world.time();
    sim::ming_xiao_tentacle_lost(world, *ming, 0);
    CHECK(state->regrow_gestures[0] == lost);
    CHECK(state->regrow_timers[0] == doctest::Approx(lost + 1.0));
    CHECK(sim::ming_xiao_regrow_activity(0) == "ACT_TENTACLE_REGROW_FRONT_RIGHT");
    CHECK(sim::ming_xiao_regrow_activity(5) == "ACT_TENTACLE_REGROW_BACK_LEFT");
    run(0.8f);
    CHECK(state->severed_mask == 1u);
    CHECK(said("grows back") == 0);
    // A save keeps the gesture's start and the regrowth due.
    {
        formats::KvNode saved;
        saved.is_block = true;
        world.save_state(saved);
        World again(bsp);
        again.set_files(&fs);
        again.set_rules(&rules);
        again.start();
        again.load_state(saved);
        const auto* kept = dynamic_cast<const Npc*>(again.entity(id));
        REQUIRE(kept);
        REQUIRE(kept->ming_xiao());
        CHECK(kept->ming_xiao()->regrow_gestures[0] == doctest::Approx(lost));
        CHECK(kept->ming_xiao()->regrow_gestures[1] == MingXiaoState::kNever);
        CHECK(kept->ming_xiao()->regrow_timers[0] == doctest::Approx(lost + 1.0));
    }
    // Past its time, at her next think: on again, shown, her range back.
    run(0.4f);
    CHECK(state->severed_mask == 0u);
    CHECK(state->connected == 6);
    CHECK(ming->body() == 0);
    CHECK(state->regrow_timers[0] == MingXiaoState::kNever);
    CHECK(state->ideal_range == doctest::Approx(175.0f));
    CHECK(state->ideal_range != doctest::Approx(shorter));
    CHECK(said("tentacle 0 grows back") == 1);
    // The gesture plays on (39 frames at 4 fps: 9.5 s), then is forgotten.
    CHECK(state->regrow_gestures[0] == lost);
    run(8.0f);
    CHECK(state->regrow_gestures[0] == lost);
    run(1.2f);
    CHECK(state->regrow_gestures[0] == MingXiaoState::kNever);
}

TEST_CASE("Ming Xiao's throws: which back tentacle takes a prop, where she stands for it, how hard she throws") {
    // 0x103989b0: facing +y (yaw 90), her right is +x.
    const formats::Vec3 at{0, 0, 0};
    CHECK(game::ming_xiao_throw_tentacle(at, 90.0f, {200, 0, 0}, 0) == 4);
    CHECK(game::ming_xiao_throw_tentacle(at, 90.0f, {-200, 0, 0}, 0) == 5);
    CHECK(game::ming_xiao_throw_tentacle(at, 90.0f, {200, 40, 0}, 0) == 4);   // 0.196 ahead.
    CHECK_FALSE(game::ming_xiao_throw_tentacle(at, 90.0f, {0, 200, 0}, 0));   // Ahead.
    CHECK_FALSE(game::ming_xiao_throw_tentacle(at, 90.0f, {200, 150, 0}, 0)); // 0.6 ahead.
    CHECK_FALSE(game::ming_xiao_throw_tentacle(at, 90.0f, {200, -50, 0}, 0)); // -0.24: behind.
    CHECK_FALSE(game::ming_xiao_throw_tentacle(at, 90.0f, {200, 0, 70}, 0));  // Too high.
    CHECK(game::ming_xiao_throw_tentacle(at, 90.0f, {200, 0, -64}, 0) == 4);
    CHECK_FALSE(game::ming_xiao_throw_tentacle(at, 90.0f, {200, 0, 0}, 1u << 4)); // Tentacle 4 gone.
    CHECK(game::ming_xiao_throw_tentacle(at, 90.0f, {-200, 0, 0}, 1u << 4) == 5);
    // 0x10398890: 15 ahead of the prop, 70 to the side away from it, so it
    // ends at her side and a little behind.
    const formats::Vec3 spot = game::ming_xiao_pickup_spot({200, 0, 0}, 90.0f, 4);
    CHECK(spot[0] == doctest::Approx(130.0f));
    CHECK(spot[1] == doctest::Approx(15.0f));
    const formats::Vec3 left = game::ming_xiao_pickup_spot({-200, 0, 0}, 90.0f, 5);
    CHECK(left[0] == doctest::Approx(-130.0f));
    CHECK(left[1] == doctest::Approx(15.0f));
    // 0x103990c0: 150 + 0.004 x the squared distance, 1,000 at most, and
    // 0.0005 x the squared distance more upward.
    formats::Vec3 v = game::ming_xiao_throw_velocity({0, 0, 0}, {300, 0, 0}, 0.0f);
    CHECK(v[0] == doctest::Approx(510.0f));
    CHECK(v[1] == doctest::Approx(0.0f));
    CHECK(v[2] == doctest::Approx(45.0f));
    v = game::ming_xiao_throw_velocity({0, 0, 0}, {1000, 0, 0}, 0.0f);
    CHECK(v[0] == doctest::Approx(1000.0f));
    CHECK(v[2] == doctest::Approx(500.0f));
    // Held within 20 degrees of her facing: a unit across...
    v = game::ming_xiao_throw_velocity({0, 0, 0}, {0, 300, 0}, 0.0f);
    CHECK(std::atan2(v[1], v[0]) * 57.29578f == doctest::Approx(20.0f));
    CHECK(std::hypot(v[0], v[1]) == doctest::Approx(510.0f));
    // ...the height kept as it was, so a held throw at someone above goes
    // nearly straight up (as coded).
    v = game::ming_xiao_throw_velocity({0, 0, 0}, {0, 300, 100}, 0.0f);
    const float speed = 150.0f + 0.004f * 100000.0f;
    CHECK(v[2] > 0.99f * speed);
}

TEST_CASE("Ming Xiao's throws integration: she takes a pedestal at her side in a back tentacle, holds it there and "
          "throws it at the player") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    CHECK(rules.ming_xiao.throw_chance == 30);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/ch_temple_4.bsp"));
    World world(bsp);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.start();
    Player& player = world.spawn_player();
    player.unkillable = true;
    const EntityId id = world.find("MingXiao2").front();
    auto* ming = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(ming);
    MingXiaoState* state = ming->ming_xiao();
    REQUIRE(state);
    // The eight pedestals are physics props with bodies.
    const std::vector<EntityId> pedestals = world.find("Pedestal1");
    CHECK(pedestals.size() == 8);
    for (const EntityId p : pedestals) {
        CHECK(world.physics().body(p));
    }
    world.advance(0.1);
    game::NpcActions actions(fs);
    game::MingXiao fight(fs);
    fight.reset("ch_temple_4");
    std::mt19937 rng(11);
    float t = 1.0f;
    std::vector<std::string> log;
    std::vector<game::NpcBlow> thrown_blows; // Those of what she throws.
    // Her throwing tentacles' tips: 70 units to her side, 90 up (the
    // renderer's bones stand-in).
    const game::MingXiao::BonePosition bones = [&](EntityId who, std::string_view bone) -> std::optional<formats::Vec3> {
        const Entity* e = world.entity(who);
        if (!e) {
            return std::nullopt;
        }
        const float y = e->yaw() / 57.29578f;
        const float side = bone.find(" R ") != std::string_view::npos ? 70.0f : -70.0f;
        const formats::Vec3 o = e->position();
        return formats::Vec3{o[0] + std::sin(y) * side, o[1] - std::cos(y) * side, o[2] + 90.0f};
    };
    const auto run = [&](float seconds, const std::function<bool()>& until = {}) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            for (game::NpcBlow& b : fight.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr, bones)) {
                if (b.blast) {
                    thrown_blows.push_back(std::move(b));
                }
            }
            actions.update(world, t);
            for (std::string& line : fight.take_log()) {
                log.push_back(std::move(line));
            }
            if (until && until()) {
                return;
            }
        }
    };
    const auto said = [&](std::string_view what) {
        return std::count_if(log.begin(), log.end(),
                             [&](const std::string& l) { return l.find(what) != std::string::npos; });
    };
    const auto all = [&] {
        std::string s;
        for (const std::string& l : log) {
            s += l + "\n";
        }
        return s;
    };
    REQUIRE(world.fire_input(id, "StartTransformation", {}, kNoEntity, kNoEntity));
    world.advance(2.2);
    REQUIRE(ming->ming_transformed());
    // The player 350 units ahead of her (+y): beyond her tentacles' blows,
    // the pedestals at her sides (x 290 and -162 about her 64).
    ming->face(world, 90.0f);
    const formats::Vec3 home = ming->position();
    REQUIRE(player.teleport(world, {home[0], home[1] + 350.0f, home[2] + 2.0f}));
    player.move(world, {}, 1.0f / 60.0f);

    // Sooner or later (ThrowChance 30 each choice) she goes for one.
    run(20.0f, [&] { return state->throw_object != kNoEntity; });
    INFO(all());
    REQUIRE(state->throw_object != kNoEntity);
    const EntityId prop = state->throw_object;
    CHECK(std::find(pedestals.begin(), pedestals.end(), prop) != pedestals.end());
    CHECK((state->throwing_tentacle == 4 || state->throwing_tentacle == 5));
    CHECK(fight.schedule(id) == game::MingXiao::Sched::PickupThrowable);
    CHECK(state->throw_mode == MingXiaoState::ThrowPathing);
    // She passes through it from now on, until she lets go.
    CHECK(state->ignoring == prop);
    CHECK(state->ignoring_until == MingXiaoState::kNever);
    const formats::Vec3 where = world.entity(prop)->position();
    CHECK(state->pickup_target[2] == doctest::Approx(where[2]));
    CHECK(std::hypot(state->pickup_target[0] - where[0], state->pickup_target[1] - where[1]) ==
          doctest::Approx(std::hypot(70.0f, 15.0f)).epsilon(0.01));

    // She walks there (keeping her facing) and takes it in her tentacle:
    // held at the bone, off the floor.
    run(15.0f, [&] { return state->animlink != kNoEntity; });
    REQUIRE(state->animlink == prop);
    CHECK(said("picks up") == 1);
    CHECK(state->throw_mode == MingXiaoState::ThrowCarrying);
    CHECK(world.physics().linked(prop));
    run(0.5f);
    const auto tip = bones(id, state->throwing_tentacle == 4 ? "Bip01 R ThrowingTenticle5" : "Bip01 L ThrowingTenticle5");
    REQUIRE(tip);
    CHECK(world.entity(prop)->position()[2] > where[2] + 40.0f);
    CHECK(std::hypot(world.entity(prop)->position()[0] - (*tip)[0], world.entity(prop)->position()[1] - (*tip)[1]) <
          32.0f);
    // A save keeps what she holds and how.
    {
        formats::KvNode saved;
        saved.is_block = true;
        world.save_state(saved);
        World again(bsp);
        again.set_files(&fs);
        again.set_rules(&rules);
        again.start();
        again.load_state(saved);
        const auto* kept = dynamic_cast<const Npc*>(again.entity(id));
        REQUIRE(kept);
        REQUIRE(kept->ming_xiao());
        CHECK(kept->ming_xiao()->throw_object == prop);
        CHECK(kept->ming_xiao()->animlink == prop);
        CHECK(kept->ming_xiao()->throw_mode == state->throw_mode);
        CHECK(kept->ming_xiao()->throw_mode >= MingXiaoState::ThrowCarrying);
        CHECK(kept->ming_xiao()->throwing_tentacle == state->throwing_tentacle);
        CHECK(kept->ming_xiao()->ignoring_until == MingXiaoState::kNever);
    }

    // Her back tentacle's time come and the player 150 or more off: she
    // throws it at them.
    run(20.0f, [&] { return state->throw_object == kNoEntity; });
    CHECK(said("throws Pedestal1 at the player") == 1);
    CHECK(state->animlink == kNoEntity);
    CHECK_FALSE(world.physics().linked(prop));
    CHECK(state->throw_mode == MingXiaoState::ThrowNone);
    CHECK(state->ignoring_until == doctest::Approx(world.time() + 0.75).epsilon(0.05));
    const formats::Vec3 thrown = world.physics().body(prop)->v;
    CHECK(thrown[1] > 150.0f); // Toward the player (+y).
    // Her throw played out, both back tentacles wait their throw time
    // before the next.
    run(5.0f, [&] { return state->attack_timers[4] > 0.0; });
    CHECK(state->attack_timers[4] > world.time());
    CHECK(state->attack_timers[5] == state->attack_timers[4]);
    run(2.0f);
    CHECK(world.entity(prop)->position()[1] > where[1] + 60.0f);
    // OpenBL's: it strikes them, once, and throws them back.
    CHECK(said("strikes the player with what she threw") == 1);
    REQUIRE(thrown_blows.size() == 1);
    CHECK(thrown_blows[0].attacker == id);
    CHECK(thrown_blows[0].blast->dice == 24);
    CHECK_FALSE(thrown_blows[0].knockback.empty());
}

TEST_CASE("Ming Xiao's proxies: one at a time from her proxy time, made by her ProxyGenerator where the grub "
          "was, and each one's death loses her its tentacle for good") {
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
    Player& player = world.spawn_player();
    player.unkillable = true;
    const EntityId id = world.find("MingXiao2").front();
    auto* ming = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(ming);
    MingXiaoState* state = ming->ming_xiao();
    REQUIRE(state);
    world.advance(0.1);
    game::MingXiao fight(fs);
    fight.reset("ch_temple_4");
    // Tentacles 2 and 3 severed (her middle right and middle left).
    world.hurt_npc(id, r.tentacle_hp_initial, 0, kNoEntity, {false, false, 9, std::nullopt});
    world.hurt_npc(id, r.tentacle_hp_initial, 0, kNoEntity, {false, false, 8, std::nullopt});
    fight.update(world);
    const EntityId g2 = state->severed[2], g3 = state->severed[3];
    REQUIRE(g2 != kNoEntity);
    REQUIRE(g3 != kNoEntity);
    auto* grub2 = dynamic_cast<Npc*>(world.entity(g2));
    auto* grub3 = dynamic_cast<Npc*>(world.entity(g3));
    REQUIRE(grub2);
    REQUIRE(grub3);

    // RequestProxy: not before her proxy time; only her severed tentacle
    // for its tentacle; the first registered, the rest wait their turn, the
    // first asks again freely.
    state->proxy_ready = world.time() + 5.0;
    CHECK_FALSE(ming_xiao_request_proxy(world, *ming, g2));
    state->proxy_ready = 0;
    CHECK_FALSE(ming_xiao_request_proxy(world, *ming, id));
    CHECK(ming_xiao_request_proxy(world, *ming, g2));
    CHECK(state->proxy_registered[2]);
    CHECK_FALSE(ming_xiao_request_proxy(world, *ming, g3));
    CHECK_FALSE(state->proxy_registered[3]);
    CHECK(ming_xiao_request_proxy(world, *ming, g2));

    // SpawnProxy: the registered only; ProxyGenerator's npc_VMingXiao,
    // forced, where the grub is, facing its way, the monster at once.
    CHECK(ming_xiao_spawn_proxy(world, *ming, *grub3) == kNoEntity);
    grub2->face(world, 45.0f);
    const formats::Vec3 at = grub2->position();
    const EntityId p = ming_xiao_spawn_proxy(world, *ming, *grub2);
    REQUIRE(p != kNoEntity);
    auto* proxy = dynamic_cast<Npc*>(world.entity(p));
    REQUIRE(proxy);
    REQUIRE(proxy->ming_xiao());
    CHECK(proxy->classname() == "npc_VMingXiao");
    CHECK(proxy->targetname() == "Proxy");
    CHECK(model_of(*proxy).ends_with("/mingxiao.mdl"));
    CHECK(std::hypot(proxy->position()[0] - at[0], proxy->position()[1] - at[1]) < 1.0f);
    CHECK(std::remainder(proxy->yaw() - 45.0f, 360.0f) == doctest::Approx(0.0f).epsilon(0.001));
    CHECK(proxy->ming_transformed());
    CHECK(proxy->ming_xiao()->proxy());
    CHECK(proxy->ming_xiao()->tentacle_id == 2);
    CHECK(proxy->ming_xiao()->parent == id);
    CHECK(state->proxies[2] == p);
    const Character* sheet = world.character(p);
    REQUIRE(sheet);
    CHECK(hit_points(*sheet) == 325); // MingXiaoProxy's Max_Health.
    // One alive: the next still waits.
    CHECK_FALSE(ming_xiao_request_proxy(world, *ming, g3));

    // A proxy's damage is the base's; its killing blow leaves it dying and
    // invincible, a point kept.
    CHECK_FALSE(world.hurt_npc(p, 10.0f, 0, player.id()));
    CHECK(hit_points(*sheet) < 325);
    CHECK(hit_points(*sheet) > 1);
    CHECK_FALSE(proxy->ming_xiao()->dying);
    CHECK_FALSE(world.hurt_npc(p, 400.0f, 0, player.id()));
    CHECK(hit_points(*sheet) == 1);
    CHECK(proxy->ming_xiao()->dying);
    CHECK(proxy->ming_xiao()->played_death_anim);
    CHECK(proxy->ming_xiao()->killer == player.id());
    CHECK(proxy->number("invincible") == 1);
    CHECK_FALSE(world.hurt_npc(p, 400.0f, 0, player.id()));
    CHECK(hit_points(*sheet) == 1);
    // Saved mid-death: all of it comes back.
    {
        formats::KvNode saved;
        saved.is_block = true;
        world.save_state(saved);
        World again(bsp);
        again.set_files(&fs);
        again.set_rules(&rules);
        again.start();
        again.load_state(saved);
        const auto* kept = dynamic_cast<const Npc*>(again.entity(p));
        REQUIRE(kept);
        REQUIRE(kept->ming_xiao());
        CHECK(kept->ming_transformed());
        CHECK(kept->ming_xiao()->tentacle_id == 2);
        CHECK(kept->ming_xiao()->parent == id);
        CHECK(kept->ming_xiao()->dying);
        CHECK(kept->ming_xiao()->killer == player.id());
        CHECK(kept->number("invincible") == 1);
        const auto* her = dynamic_cast<const Npc*>(again.entity(id));
        REQUIRE(her);
        REQUIRE(her->ming_xiao());
        CHECK(her->ming_xiao()->proxies[2] == p);
        CHECK(her->ming_xiao()->proxy_registered[2]);
    }
    // Its second Event_Killed (OnProxyKilled): her next proxy not before
    // ProxyRespawnTime by the tentacles she has, the tentacle lost for good.
    const double now = world.time();
    ming_xiao_proxy_killed(world, *ming, p);
    CHECK(state->proxy_ready == doctest::Approx(now + std::max(r.proxy_respawn.at(state->connected), 0.0f)));
    CHECK(state->proxies[2] == kNoEntity);
    CHECK(state->severed[2] == kNoEntity);
    CHECK_FALSE(state->proxy_registered[2]);
    CHECK(state->hit_points[2] == r.tentacle_hp_regrown);
    // The other's turn, once her proxy time comes.
    state->proxy_ready = now + 1.0;
    CHECK_FALSE(ming_xiao_request_proxy(world, *ming, g3));
    state->proxy_ready = now;
    CHECK(ming_xiao_request_proxy(world, *ming, g3));
}

TEST_CASE("Ming Xiao's grub rises into a proxy where there is room for her, morphing for 4 s; the proxy "
          "closes in, blocks her way or is blocked by her, and dies its own death") {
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
    Player& player = world.spawn_player();
    player.unkillable = true;
    const EntityId id = world.find("MingXiao2").front();
    auto* ming = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(ming);
    MingXiaoState* state = ming->ming_xiao();
    REQUIRE(state);
    world.advance(0.1);
    REQUIRE(world.fire_input(id, "StartTransformation", {}, kNoEntity, kNoEntity));
    world.advance(2.2);
    REQUIRE(ming->ming_transformed());

    game::NpcActions actions(fs);
    game::MingXiao fight(fs);
    fight.reset("ch_temple_4");
    game::MingXiaoTentacle tentacles(fs);
    tentacles.reset("ch_temple_4");
    tentacles.link(fight);
    std::mt19937 rng(7);
    float t = 1.0f;
    std::vector<std::string> log;
    std::vector<game::MingXiao::Effect> effects;
    std::vector<EntityId> frozen;
    const auto taken = [&](EntityId e) { return std::find(frozen.begin(), frozen.end(), e) != frozen.end(); };
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            fight.update(world, actions, player, t, 1.0f / 60.0f, rng, taken);
            tentacles.update(world, actions, player, t, 1.0f / 60.0f, rng, taken);
            actions.update(world, t);
            for (std::string& line : fight.take_log()) {
                log.push_back(std::move(line));
            }
            for (std::string& line : tentacles.take_log()) {
                log.push_back(std::move(line));
            }
            for (game::MingXiao::Effect& fx : fight.take_effects()) {
                effects.push_back(std::move(fx));
            }
            for (game::MingXiao::Effect& fx : tentacles.take_effects()) {
                effects.push_back(std::move(fx));
            }
        }
    };
    const auto said = [&](std::string_view what) {
        return std::count_if(log.begin(), log.end(),
                             [&](const std::string& l) { return l.find(what) != std::string::npos; });
    };
    const auto all = [&] {
        std::string s;
        for (const std::string& l : log) {
            s += l + "\n";
        }
        return s;
    };

    // The player struck her (her enemy), then her tentacle 2 severed: the
    // grub takes her enemy too.
    world.hurt_npc(id, 1.0f, 0, player.id(), {false, false, 2, std::nullopt});
    world.hurt_npc(id, r.tentacle_hp_initial, 0, player.id(), {false, false, 9, std::nullopt});
    run(0.2f);
    const EntityId child = state->severed[2];
    REQUIRE(child != kNoEntity);
    auto* severed = dynamic_cast<Npc*>(world.entity(child));
    REQUIRE(severed);
    MingXiaoTentacleState* own = severed->ming_xiao_tentacle();
    REQUIRE(own);
    // Flopping 4 s, its turn played and waited out, then the grub.
    for (int i = 0; i < 120 && own->phase != MingXiaoTentacleState::Grub; ++i) {
        run(0.1f);
    }
    INFO(all());
    REQUIRE(own->phase == MingXiaoTentacleState::Grub);

    // Its grub time out: it asks her (RequestProxy) and rises where it is
    // if there is room for her, else first runs to a TransformHint that has it.
    own->phase_expire = world.time();
    bool rising = false, pre = false;
    for (int i = 0; i < 200 && !rising; ++i) {
        run(0.1f);
        const auto s = tentacles.schedule(child);
        pre = pre || s == game::MingXiaoTentacle::Sched::TransformToProxyPre;
        rising = s == game::MingXiaoTentacle::Sched::TransformToProxy;
    }
    REQUIRE(rising);
    CHECK(state->proxy_registered[2]);
    if (pre) {
        CHECK(said("runs to a hint with room to rise") >= 1);
    }
    CHECK(own->phase == MingXiaoTentacleState::GrubToProxy);
    CHECK(model_of(*severed).ends_with("mingxiao_transformation.mdl"));
    CHECK(own->hull == kMingXiaoHull);
    CHECK(severed->number("invincible") == 1);
    // Its morph: the transformation model's 20 controllers, F01 to F20, in
    // turn; at most two at once, their weights summing to 1.
    run(2.0f);
    const game::NpcActions::Playing* playing = actions.playing(child);
    REQUIRE(playing);
    REQUIRE(playing->flexes.size() == 20);
    CHECK(playing->flexes.front().first == "F01");
    CHECK(playing->flexes.back().first == "F20");
    float sum = 0.0f;
    int lit = 0;
    for (const auto& [name, w] : playing->flexes) {
        CHECK(w >= 0.0f);
        CHECK(w <= 1.0f);
        sum += w;
        lit += w > 0.0f ? 1 : 0;
    }
    CHECK(sum == doctest::Approx(1.0f).epsilon(0.001));
    CHECK(lit >= 1);
    CHECK(lit <= 2);
    // 4 s in: the grub gone, her proxy in its place with her enemy.
    const formats::Vec3 rose = severed->position();
    run(2.2f);
    CHECK(severed->removed());
    CHECK(said("rises as a proxy, and goes") == 1);
    const EntityId p = state->proxies[2];
    REQUIRE(p != kNoEntity);
    auto* proxy = dynamic_cast<Npc*>(world.entity(p));
    REQUIRE(proxy);
    REQUIRE(proxy->ming_xiao());
    CHECK(std::hypot(proxy->position()[0] - rose[0], proxy->position()[1] - rose[1]) < 200.0f);
    CHECK(said("Proxy is handed the player as its enemy") == 1);
    run(1.5f);
    CHECK(fight.fighting(p));
    CHECK(said("Proxy closes in on the player") + said("Proxy strikes") + said("Proxy spits") >= 1);
    // A proxy never charges nor keeps its distance.
    CHECK(said("Proxy charges") == 0);
    CHECK(said("Proxy keeps her distance") == 0);

    // CoordinateTroops' look at it, at her turn for its tentacle: it
    // between her and the player blocks her; she between it and the player
    // blocks it.
    const formats::Vec3 m = ming->position();
    float way = 0.0f, best = 0.0f;
    for (int i = 0; i < 16; ++i) {
        const float y = static_cast<float>(i) * 22.5f / 57.29577951308232f;
        const formats::Vec3 from{m[0], m[1], m[2] + 4.0f};
        const formats::Vec3 to{from[0] + std::cos(y) * 320.0f, from[1] + std::sin(y) * 320.0f, from[2]};
        const Trace tr = world.trace(from, to, player.mins(), player.maxs(),
                                     contents::Solid | contents::Window | contents::Grate, id);
        if (!tr.start_solid && tr.fraction * 320.0f > best) {
            best = tr.fraction * 320.0f;
            way = y;
        }
    }
    REQUIRE(best >= 300.0f);
    const formats::Vec3 d{std::cos(way), std::sin(way), 0.0f};
    frozen = {p};
    REQUIRE(player.teleport(world, {m[0] + d[0] * 300.0f, m[1] + d[1] * 300.0f, m[2] + 4.0f}));
    proxy->place(world, {m[0] + d[0] * 100.0f, m[1] + d[1] * 100.0f, m[2]}, 0.0f);
    state->coordinate_id = 2;
    run(0.12f);
    CHECK(state->blocked_by_friend);
    CHECK_FALSE(proxy->ming_xiao()->blocked_by_friend);
    proxy->place(world, {m[0] - d[0] * 100.0f, m[1] - d[1] * 100.0f, m[2]}, 0.0f);
    state->coordinate_id = 2;
    run(0.12f);
    CHECK_FALSE(state->blocked_by_friend);
    CHECK(proxy->ming_xiao()->blocked_by_friend);
    frozen.clear();

    // Its killing blow: its death schedule (its effects, its death played),
    // then dead; she loses tentacle 2 for good, her next proxy not before
    // ProxyRespawnTime by the tentacles she has.
    const Character* sheet = world.character(p);
    REQUIRE(sheet);
    CHECK_FALSE(world.hurt_npc(p, 1000.0f, 0, player.id()));
    run(0.05f);
    CHECK(fight.schedule(p) == game::MingXiao::Sched::DieProxy);
    CHECK(said("Proxy is dying") == 1);
    CHECK(std::any_of(effects.begin(), effects.end(), [&](const auto& fx) {
        return fx.name == "Ming_xiao_death_proxy_emitter" && fx.on == p && fx.tree;
    }));
    CHECK(std::any_of(effects.begin(), effects.end(), [&](const auto& fx) {
        return fx.name == "Ming_xiao_death_proxy_emitter2" && fx.on == p && fx.bone == "Bip01 Spine6";
    }));
    CHECK_FALSE(sim::dead(*sheet));
    run(4.0f);
    CHECK(sim::dead(*sheet));
    CHECK(said("Proxy dies") == 1);
    CHECK(said("has lost tentacle 2 for good") == 1);
    CHECK(state->proxies[2] == kNoEntity);
    CHECK(state->severed[2] == kNoEntity);
    CHECK_FALSE(state->proxy_registered[2]);
    CHECK(state->proxy_ready > world.time() - 4.0);
    CHECK(state->proxy_ready <= world.time() + std::max(r.proxy_respawn.at(state->connected), 0.0f));
    CHECK_FALSE(fight.driving(p));
}

TEST_CASE("Ming Xiao's death: her killing blow plays her death, its effects and two screen shakes; her grub dies "
          "with her, and her OnDeath shows the key") {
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
    Player& player = world.spawn_player();
    player.unkillable = true;
    const EntityId id = world.find("MingXiao2").front();
    auto* ming = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(ming);
    MingXiaoState* state = ming->ming_xiao();
    REQUIRE(state);
    const EntityId key = world.find("key").front();
    CHECK(world.entity(key)->hidden());
    world.advance(0.1);
    REQUIRE(world.fire_input(id, "StartTransformation", {}, kNoEntity, kNoEntity));
    world.advance(2.2);
    REQUIRE(ming->ming_transformed());

    game::NpcActions actions(fs);
    game::MingXiao fight(fs);
    fight.reset("ch_temple_4");
    game::MingXiaoTentacle tentacles(fs);
    tentacles.reset("ch_temple_4");
    tentacles.link(fight);
    std::mt19937 rng(7);
    float t = 1.0f;
    std::vector<std::string> log;
    std::vector<game::MingXiao::Effect> effects;
    std::vector<World::Shake> shakes;
    game::BossBars bars;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            fight.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
            tentacles.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
            actions.update(world, t);
            bars.update(world, t, [&](EntityId e) { return fight.fighting(e); });
            for (std::string& line : fight.take_log()) {
                log.push_back(std::move(line));
            }
            for (std::string& line : tentacles.take_log()) {
                log.push_back(std::move(line));
            }
            for (game::MingXiao::Effect& fx : fight.take_effects()) {
                effects.push_back(std::move(fx));
            }
            for (World::Shake& s : world.take_shakes()) {
                shakes.push_back(s);
            }
        }
    };
    const auto said = [&](std::string_view what) {
        return std::count_if(log.begin(), log.end(),
                             [&](const std::string& l) { return l.find(what) != std::string::npos; });
    };
    const auto all = [&] {
        std::string s;
        for (const std::string& l : log) {
            s += l + "\n";
        }
        return s;
    };

    // Her bar comes with her combat state (her change makes the player her
    // enemy, and she sees them).
    run(0.2f);
    CHECK(fight.fighting(id) == !bars.bars().empty());
    // Her tentacle 2 severed, its grub formed.
    world.hurt_npc(id, 1.0f, 0, player.id(), {false, false, 2, std::nullopt});
    world.hurt_npc(id, r.tentacle_hp_initial, 0, player.id(), {false, false, 9, std::nullopt});
    run(0.2f);
    const EntityId child = state->severed[2];
    REQUIRE(child != kNoEntity);
    auto* severed = dynamic_cast<Npc*>(world.entity(child));
    REQUIRE(severed);
    MingXiaoTentacleState* own = severed->ming_xiao_tentacle();
    REQUIRE(own);
    for (int i = 0; i < 120 && own->phase != MingXiaoTentacleState::Grub; ++i) {
        run(0.1f);
    }
    INFO(all());
    REQUIRE(own->phase == MingXiaoTentacleState::Grub);
    CHECK_FALSE(own->dying);
    // Fighting, her bar (is_bossmonster): her HealthToPercent, a tentacle
    // fewer.
    {
        const std::vector<game::BossBars::Bar> shown = bars.bars();
        REQUIRE(shown.size() == 1);
        CHECK(shown[0].npc == id);
        const Character* c = world.character(id);
        REQUIRE(c);
        const int expect = ming_xiao_health_percent(r, *state, c->current("Max_Health"), c->health());
        CHECK(shown[0].percent == expect);
        CHECK(expect < 100);
        CHECK(expect > 0);
    }

    // Her killing blow: alive, dying and invincible, her death schedule
    // (Ming_xiao_death_emitter over her, _emitter2 at Bip01 Spine6, her
    // death played).
    const Character* sheet = world.character(id);
    REQUIRE(sheet);
    CHECK_FALSE(world.hurt_npc(id, 100000.0f, 0, player.id()));
    CHECK(state->dying);
    CHECK(state->played_death_anim);
    CHECK(state->killer == player.id());
    CHECK(ming->number("invincible") == 1);
    run(0.05f);
    CHECK(fight.schedule(id) == game::MingXiao::Sched::Die);
    CHECK(said("MingXiao2 is dying") == 1);
    CHECK(bars.bars().empty()); // Dying: nothing left to show.
    CHECK(std::any_of(effects.begin(), effects.end(), [&](const auto& fx) {
        return fx.name == "Ming_xiao_death_emitter" && fx.on == id && fx.tree;
    }));
    CHECK(std::any_of(effects.begin(), effects.end(), [&](const auto& fx) {
        return fx.name == "Ming_xiao_death_emitter2" && fx.on == id && fx.bone == "Bip01 Spine6";
    }));
    REQUIRE(actions.playing(id));
    CHECK(sim::dead(*sheet) == false);
    CHECK_FALSE(world.hurt_npc(id, 100000.0f, 0, player.id())); // Invincible now.
    CHECK(said("dies") == 0);

    // Her death played (71 frames at 30 fps, at her general rate): its 2100
    // and 2101 shake the screen near its end; then dead, her OnDeath
    // (logic_key_spawn: the key shown), and her grub's death begun.
    for (int i = 0; i < 100 && !sim::dead(*sheet); ++i) {
        run(0.1f);
    }
    REQUIRE(sim::dead(*sheet));
    run(0.2f);
    CHECK(said("MingXiao2 dies") == 1);
    REQUIRE(shakes.size() == 2);
    CHECK(shakes[0].amplitude == doctest::Approx(5.0f));
    CHECK(shakes[0].frequency == doctest::Approx(0.6f));
    CHECK(shakes[0].duration == doctest::Approx(0.2f));
    CHECK(shakes[0].radius == doctest::Approx(512.0f));
    CHECK(shakes[1].amplitude == doctest::Approx(15.0f));
    CHECK(shakes[1].frequency == doctest::Approx(1.0f));
    CHECK(shakes[1].duration == doctest::Approx(1.5f));
    CHECK(shakes[1].radius == doctest::Approx(1024.0f));
    CHECK(std::hypot(shakes[1].origin[0] - ming->origin()[0], shakes[1].origin[1] - ming->origin()[1]) < 1.0f);
    CHECK_FALSE(fight.driving(id));
    CHECK_FALSE(world.entity(key)->hidden());
    CHECK(own->dying);
    // The grub's own death plays out (1 to 4 s, its Death), and it dies.
    const Character* grub = world.character(child);
    REQUIRE(grub);
    for (int i = 0; i < 100 && !sim::dead(*grub); ++i) {
        run(0.1f);
    }
    CHECK(sim::dead(*grub));
}

TEST_CASE("Ming Xiao's health bar: her body's share and her tentacles', blended by the body's health left") {
    MingXiaoRules r;
    r.tentacle_hp_initial = 100; // The whole of her tentacles' quarters: int(100 x 6 x 0.25) = 150.
    MingXiaoState s;
    s.hit_points.fill(100.0f);
    // Whole: all of it.
    CHECK(ming_xiao_health_percent(r, s, 1000, 0) == 100);
    // Two tentacles lost, her body whole: (1000 + 100) x 100 / 1150.
    MingXiaoState lost = s;
    lost.severed_mask = 0b11;
    CHECK(ming_xiao_health_percent(r, lost, 1000, 0) == 95);
    // Half her body: X 50, Y 56 (65000 / 1150), half each.
    CHECK(ming_xiao_health_percent(r, s, 1000, 500) == 53);
    CHECK(ming_xiao_health_percent(r, lost, 1000, 500) == 51);
    // A tentacle at 50: its quarter 12 (12.5 truncated).
    MingXiaoState hurt = s;
    hurt.hit_points[3] = 50.0f;
    CHECK(ming_xiao_health_percent(r, hurt, 1000, 0) == 98);
    // Her body gone: nothing, whatever her tentacles.
    CHECK(ming_xiao_health_percent(r, s, 1000, 1000) == 0);
    CHECK(ming_xiao_health_percent(r, s, 0, 0) == 0);
}

TEST_CASE("Ming Xiao's Blood Boil: a severed tentacle dies its own death at once; on her or a proxy she waits 3 to "
          "5 s, then dies hers. Her think leaves a slime trail along her tail") {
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
    Player& player = world.spawn_player();
    player.unkillable = true;
    const EntityId id = world.find("MingXiao2").front();
    auto* ming = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(ming);
    MingXiaoState* state = ming->ming_xiao();
    REQUIRE(state);
    world.advance(0.1);
    REQUIRE(world.fire_input(id, "StartTransformation", {}, kNoEntity, kNoEntity));
    world.advance(2.2);
    REQUIRE(ming->ming_transformed());

    game::NpcActions actions(fs);
    game::NpcCombat combat(fs);
    game::NpcReactions reactions;
    game::DisciplineVictims victims;
    game::MingXiao fight(fs);
    fight.reset("ch_temple_4");
    game::MingXiaoTentacle tentacles(fs);
    tentacles.reset("ch_temple_4");
    tentacles.link(fight);
    std::mt19937 rng(7);
    float t = 1.0f;
    std::vector<std::string> log;
    std::vector<game::MingXiao::Effect> effects;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            fight.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
            tentacles.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
            actions.update(world, t);
            for (std::string& line : fight.take_log()) {
                log.push_back(std::move(line));
            }
            for (std::string& line : tentacles.take_log()) {
                log.push_back(std::move(line));
            }
            for (std::string& line : victims.take_log()) {
                log.push_back(std::move(line));
            }
            for (game::MingXiao::Effect& fx : fight.take_effects()) {
                effects.push_back(std::move(fx));
            }
        }
    };
    const auto said = [&](std::string_view what) {
        return std::count_if(log.begin(), log.end(),
                             [&](const std::string& l) { return l.find(what) != std::string::npos; });
    };
    const auto all = [&] {
        std::string s;
        for (const std::string& l : log) {
            s += l + "\n";
        }
        return s;
    };

    // Her slime trail: some thinks (a tenth of them), each the root's
    // emitter at Bip01 TailRoot and _emitter2 at Bip01 Tail1 to Tail6, a
    // second each.
    run(10.0f);
    const auto root = std::count_if(effects.begin(), effects.end(), [&](const auto& fx) {
        return fx.name == "Ming_xiao_slimetrail_emitter" && fx.on == id && fx.bone == "Bip01 TailRoot";
    });
    const auto tail = std::count_if(effects.begin(), effects.end(), [&](const auto& fx) {
        return fx.name == "Ming_xiao_slimetrail_emitter2" && fx.on == id && fx.bone.starts_with("Bip01 Tail") &&
               fx.seconds == doctest::Approx(1.0f);
    });
    CHECK(root >= 2);
    CHECK(root <= 30); // About 10 of 100 thinks.
    CHECK(tail == 6 * root);

    // The hit tables Blood Boil deals them (disciplinetgt_004): Ming
    // herself (strata 6) Hit_Strata_6's damage and no schedule; a severed
    // tentacle (strata 1) the exploding death.
    const auto power = std::find_if(rules.discipline_targets.begin(), rules.discipline_targets.end(),
                                    [](const auto& p) { return p.name == "Blood Boil"; });
    REQUIRE(power != rules.discipline_targets.end());
    CHECK(sim::pick_hit(*power, sim::target_kind(world, id), 50) == "Hit_Strata_6");

    // Her tentacle 2 severed.
    world.hurt_npc(id, 1.0f, 0, player.id(), {false, false, 2, std::nullopt});
    world.hurt_npc(id, r.tentacle_hp_initial, 0, player.id(), {false, false, 9, std::nullopt});
    run(0.2f);
    const EntityId child = state->severed[2];
    REQUIRE(child != kNoEntity);
    auto* severed = dynamic_cast<Npc*>(world.entity(child));
    REQUIRE(severed);
    MingXiaoTentacleState* own = severed->ming_xiao_tentacle();
    REQUIRE(own);
    CHECK(sim::pick_hit(*power, sim::target_kind(world, child), 50) == "Hit_Strata_1");

    // On the tentacle: its death at once (its own, not the boil's burst).
    DisciplineHit hit;
    hit.name = "Blood Boil";
    hit.caster = player.id();
    hit.schedule = "SCHED_TROIKA_D_BLOODBOIL_EXPLODE";
    hit.target = child;
    victims.begin(world, actions, combat, reactions, hit, t);
    CHECK(own->dying);
    CHECK(own->played_death_anim);
    CHECK(severed->number("invincible") == 1);
    const Character* grub = world.character(child);
    REQUIRE(grub);
    for (int i = 0; i < 100 && !sim::dead(*grub); ++i) {
        run(0.1f);
    }
    INFO(all());
    CHECK(sim::dead(*grub));
    CHECK(said("boils (Blood Boil)") == 1);

    // On her (as on a proxy, strata 4): she boils, then her death.
    hit.target = id;
    victims.begin(world, actions, combat, reactions, hit, t);
    CHECK(state->blood_boil);
    CHECK_FALSE(state->dying);
    run(0.05f);
    CHECK(fight.schedule(id) == game::MingXiao::Sched::BloodBoil);
    CHECK(said("MingXiao2 boils (Blood Boil)") == 1); // DisciplineVictims'.
    CHECK(said("MingXiao2 boils") == 2);              // And her schedule's.
    run(2.9f);
    CHECK(fight.schedule(id) == game::MingXiao::Sched::BloodBoil);
    CHECK_FALSE(state->dying);
    run(2.1f);
    CHECK(state->dying);
    CHECK(state->played_death_anim);
    CHECK(fight.schedule(id) == game::MingXiao::Sched::Die);
    CHECK(said("MingXiao2 is dying") == 1);
    const Character* sheet = world.character(id);
    REQUIRE(sheet);
    for (int i = 0; i < 100 && !sim::dead(*sheet); ++i) {
        run(0.1f);
    }
    CHECK(sim::dead(*sheet));
}

TEST_CASE("World: something the player overlaps as they are thrown does not open the walls and the floor") {
    // Ming Xiao's knockbacks beside a pedestal took the player out of
    // ch_temple_4: the pedestal's trace, begun inside it, took the place of
    // the nearer wall's.
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/ch_temple_4.bsp"));
    World world(bsp);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.start();
    Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);
    const EntityId pedestal = world.find("Pedestal1").front();
    const formats::Vec3 at = world.entity(pedestal)->position();
    const auto solid = [&](const formats::Vec3& p, EntityId but) {
        return world.trace(p, p, player.mins(), player.maxs(), contents::PlayerSolid, player.id(), but).start_solid;
    };
    // The places by it that it alone is in the way at.
    int out = 0, inside = 0;
    for (float dx = -24.0f; dx <= 24.0f; dx += 8.0f) {
        for (float dy = -24.0f; dy <= 24.0f; dy += 8.0f) {
            for (float dz = -72.0f; dz <= 24.0f; dz += 12.0f) {
                const formats::Vec3 from{at[0] + dx, at[1] + dy, at[2] + dz};
                if (!solid(from, kNoEntity) || solid(from, pedestal)) {
                    continue;
                }
                ++inside;
                for (int n = 0; n < 24; ++n) {
                    const float a = static_cast<float>(n) * 15.0f / 57.29578f;
                    for (const float rise : {-400.0f, 0.0f, 200.0f}) {
                        const formats::Vec3 to{from[0] + std::cos(a) * 1500.0f, from[1] + std::sin(a) * 1500.0f,
                                               from[2] + rise};
                        const auto sweep = [&](EntityId but) {
                            return world.trace(from, to, player.mins(), player.maxs(), contents::PlayerSolid,
                                               player.id(), but);
                        };
                        out += sweep(kNoEntity).fraction > sweep(pedestal).fraction + 1e-4f ? 1 : 0;
                    }
                }
            }
        }
    }
    CHECK(inside > 0);
    CHECK(out == 0);
    // Thrown from beside it, whichever way: still in the hall at the end.
    int lost = 0, throws = 0;
    for (float dx = -24.0f; dx <= 24.0f; dx += 12.0f) {
        for (float dy = -24.0f; dy <= 24.0f; dy += 12.0f) {
            const formats::Vec3 from{at[0] + dx, at[1] + dy, at[2] + 1.0f};
            for (int n = 0; n < 12; ++n) {
                const float a = static_cast<float>(n) * 30.0f / 57.29578f;
                player.shove(world, from);
                player.launch({std::cos(a) * 600.0f, std::sin(a) * 600.0f, 250.0f});
                for (int i = 0; i < 90; ++i) {
                    player.move(world, {}, 1.0f / 60.0f);
                }
                ++throws;
                const formats::Vec3 p = player.feet();
                const formats::Vec3 below{p[0], p[1], p[2] - 300.0f};
                const Trace floor = world.collision().trace(0, p, below, player.mins(), player.maxs(), contents::PlayerSolid);
                lost += floor.all_solid || floor.fraction >= 1.0f || p[2] < -530.0f ? 1 : 0;
            }
        }
    }
    // A sweep told to pass an NPC by does, as an entity's second too (what
    // she throws met her own hull and fell at her feet).
    const EntityId ming = world.find("MingXiao2").front();
    const formats::Vec3 her = world.entity(ming)->position();
    const formats::Vec3 a{her[0], her[1] + 120.0f, her[2] + 40.0f}, b{her[0], her[1], her[2] + 40.0f};
    const auto across = [&](EntityId but) {
        return world.trace(a, b, {0, 0, 0}, {0, 0, 0}, contents::PlayerSolid, player.id(), but).entity;
    };
    CHECK(across(kNoEntity) == static_cast<std::int32_t>(ming));
    CHECK(across(ming) != static_cast<std::int32_t>(ming));
    CHECK(throws == 300);
    CHECK(lost == 0);
}

TEST_CASE("Projectiles: the item's projectile_impact_sound where one hits, once for a volley") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"({ "classname" "worldspawn" })");
    World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.start();
    CHECK(play_projectile_impact(world, "item_w_crossbow", {0, 0, 0}) == 0); // It has none.
    const SoundId id = play_projectile_impact(world, "item_w_mingxiao_spit", {10, 20, 30});
    REQUIRE(id != 0);
    const Sound& s = world.sounds().at(id);
    CHECK(s.path.ends_with("spit_ball_impact.wav"));
    CHECK(s.origin == formats::Vec3{10, 20, 30});
    CHECK(s.soundlevel == 75);
    CHECK(play_projectile_impact(world, "item_w_mingxiao_spit", {30, 20, 30}) == 0);  // The same volley's.
    CHECK(play_projectile_impact(world, "item_w_mingxiao_spit", {400, 20, 30}) != 0); // Elsewhere.
}
