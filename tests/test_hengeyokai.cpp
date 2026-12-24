#include "openbl/formats/bsp.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/hengeyokai.hpp"
#include "openbl/game/melee.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <random>
#include <string>
#include <vector>

using namespace openbl;
using game::Hengeyokai;

TEST_CASE("Hengeyokai: the fish's throw comes down on the enemy; running or walking to a swing") {
    // Let go 100 units up at an enemy 300 off: 52 units over the 48 it is
    // aimed at, 0.36 s of falling.
    const formats::Vec3 v = Hengeyokai::throw_velocity({0, 0, 100}, {300, 0, 0}, 800.0f);
    const float t = std::sqrt(2.0f * 52.0f / 800.0f);
    CHECK(v[0] * t == doctest::Approx(300.0f));
    CHECK(v[1] == 0.0f);
    CHECK(v[2] == 0.0f);
    // From no higher than that: no speed.
    CHECK(Hengeyokai::throw_velocity({0, 0, 40}, {300, 0, 0}, 800.0f)[0] == 0.0f);

    CHECK(Hengeyokai::runs_to_attack(500.0f, 69));
    CHECK_FALSE(Hengeyokai::runs_to_attack(500.0f, 70));
    CHECK(Hengeyokai::runs_to_attack(300.0f, 39));
    CHECK_FALSE(Hengeyokai::runs_to_attack(300.0f, 40));
    CHECK_FALSE(Hengeyokai::runs_to_attack(150.0f, 0));
}

TEST_CASE("Melee: the middle distance of an NPC's attacks") {
    game::MeleeAttack claw, charge;
    claw.sweep = {{20, -10, 0, 100, 10, 50}};
    charge.sweep = {{300, -10, 0, 340, 10, 50}, {360, -10, 0, 400, 10, 50}};
    CHECK(game::melee_middle({&claw, &charge}, 50.0f, 432.0f) == doctest::Approx((60.0f + 320.0f + 380.0f) / 3.0f));
    CHECK(game::melee_middle({&claw}, 80.0f, 128.0f) == 80.0f);
    CHECK(game::melee_middle({&charge}, 50.0f, 128.0f) == 128.0f);
    CHECK(game::melee_middle({}, 50.0f, 128.0f) == 0.0f);
}

TEST_CASE("Hengeyokai integration: Zygaena changes, throws fish at the player, and a coolant tank freezes him") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/ch_fishmarket_1.bsp"));
    sim::World world(bsp);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);
    const sim::EntityId id = world.find("Zygaena").front(), yukie = world.find("Yukie").front();
    auto* zygaena = dynamic_cast<sim::Npc*>(world.entity(id));
    auto* hunter = dynamic_cast<sim::Npc*>(world.entity(yukie));
    REQUIRE(zygaena);
    REQUIRE(hunter);
    CHECK(sim::npc_hull(*zygaena).maxs[0] == 13.0f);

    game::NpcCombat combat(fs);
    combat.reset(game::NavGraph::load(fs, "ch_fishmarket_1"));
    game::NpcActions actions(fs);
    Hengeyokai fight(fs);
    fight.reset("ch_fishmarket_1");
    std::mt19937 rng(5);
    float t = 1.0f;
    combat.set_busy([&](sim::EntityId e) {
        const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(e));
        return fight.busy(e) || (npc && npc->transform_start() >= 0);
    });
    combat.set_chooser([&](sim::EntityId e) { return fight.choose(world, actions, combat, player, e, t, rng); });
    std::vector<std::string> log;
    int blows = 0;
    const auto run = [&](float seconds, const std::function<bool()>& until = {}) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            combat.update(world, actions, player, t, rng);
            blows += static_cast<int>(fight.update(world, actions, combat, player, t, 1.0f / 60.0f, rng).size());
            actions.update(world, t);
            for (std::string& line : fight.take_log()) {
                log.push_back(std::move(line));
            }
            if (until && until()) {
                return true;
            }
        }
        return false;
    };
    const auto all = [&] {
        std::string s;
        for (const std::string& l : log) {
            s += l + "\n";
        }
        return s;
    };

    // His hatreds as the map gives them: he and Yukie hate each other.
    world.fire_input(id, "SetRelationship", "Yukie D_HT 6", sim::kNoEntity, sim::kNoEntity);
    world.fire_input(yukie, "SetRelationship", "Zygaena D_HT 5", sim::kNoEntity, sim::kNoEntity);
    CHECK(zygaena->hates(yukie));
    CHECK(hunter->hates(id));
    CHECK(combat.hates(world, id, yukie));
    CHECK(combat.hates(world, yukie, id));
    CHECK_FALSE(combat.hates(world, yukie, player.id()));
    // Saved with them; another disposition ends it.
    formats::KvNode saved;
    zygaena->save_state(saved);
    world.fire_input(id, "SetRelationship", "Yukie D_NU 0", sim::kNoEntity, sim::kNoEntity);
    CHECK_FALSE(zygaena->hates(yukie));
    zygaena->load_state(world, saved);
    CHECK(zygaena->hates(yukie));
    // (The rest is his fight with the player alone.)
    world.fire_input(id, "SetRelationship", "Yukie D_NU 0", sim::kNoEntity, sim::kNoEntity);
    world.fire_input(yukie, "Kill", {}, sim::kNoEntity, sim::kNoEntity);

    // The man has no fight of his own; then the change, two seconds long.
    const formats::Vec3 home = zygaena->position();
    REQUIRE(player.teleport(world, {home[0] + 350.0f, home[1] - 100.0f, home[2] + 4.0f}));
    player.move(world, {}, 1.0f / 60.0f);
    run(0.5f);
    CHECK(log.empty());
    world.fire_input(id, "SetRelationship", "player D_HT 6", sim::kNoEntity, sim::kNoEntity);
    REQUIRE(world.fire_input(id, "StartTransformation", {}, sim::kNoEntity, sim::kNoEntity));
    CHECK(sim::npc_hull(*zygaena).maxs[0] == 30.0f);
    run(2.3f);
    INFO(all());
    CHECK(zygaena->transform_start() < 0);
    CHECK(std::string(zygaena->value("model")).find("engeyokai") != std::string::npos);
    CHECK(combat.fighting(id));

    // He goes for a fish, takes it and throws it.
    REQUIRE(run(60.0f, [&] { return fight.carrying(id) != sim::kNoEntity; }));
    const sim::EntityId fish = fight.carrying(id);
    CHECK(world.entity(fish)->targetname() == "fish");
    run(0.1f);
    CHECK(world.physics().linked(fish));
    CHECK(world.entity(fish)->position()[2] > zygaena->position()[2] + 60.0f);
    REQUIRE(run(20.0f, [&] { return fight.carrying(id) == sim::kNoEntity; }));
    CHECK_FALSE(world.physics().linked(fish));

    // A tank going off by him: frozen for ten seconds, then his own again.
    const formats::Vec3 at = zygaena->position();
    const sim::EntityId blast = world.find("Cold_Explosion1").front();
    REQUIRE(world.explode("coolant_explode_params", {at[0] + 40.0f, at[1], at[2] + 50.0f}, blast));
    run(0.1f);
    CHECK(fight.schedule(id) == Hengeyokai::Sched::Stunned);
    CHECK(zygaena->skin() == 1);
    CHECK(fight.refuses_knockback(id, rng));
    const formats::Vec3 stood = zygaena->position();
    run(9.5f);
    CHECK(fight.schedule(id) == Hengeyokai::Sched::Stunned);
    CHECK(std::hypot(zygaena->position()[0] - stood[0], zygaena->position()[1] - stood[1]) < 1.0f);
    run(1.0f);
    CHECK(fight.schedule(id) != Hengeyokai::Sched::Stunned);
    CHECK(zygaena->skin() == 0);
    const auto effects = fight.take_effects();
    REQUIRE(effects.size() == 1);
    CHECK(effects[0].name == "Hengeyokai_freeze_emitter");
    // On he fights, and lands a blow sooner or later.
    CHECK(run(90.0f, [&] { return blows > 0; }));

    // Between the claw's distances and the charge's he comes nearer.
    REQUIRE(run(20.0f, [&] { return !fight.busy(id); }));
    combat.take_log();
    bool ran_up = false;
    CHECK(run(60.0f, [&] {
        for (const std::string& line : combat.take_log()) {
            ran_up = ran_up || line.find("runs up") != std::string::npos;
        }
        return ran_up;
    }));
}
