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
#include "openbl/sim/sound.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <optional>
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

TEST_CASE("NpcCombat: a gunman's pause goes by the root of his distance") {
    // The .38: Attack_Rate 0.8, 1.0 to 2.5 at 120 units.
    CHECK(game::npc_shot_pause(0.8f, 1.75f, 120.0f, 120.0f) == doctest::Approx(1.75f));
    CHECK(game::npc_shot_pause(0.8f, 1.75f, 480.0f, 120.0f) == doctest::Approx(2.7f));
    CHECK(game::npc_shot_pause(0.8f, 1.75f, 0.0f, 120.0f) == doctest::Approx(0.8f));
    CHECK(game::npc_shot_pause(0.8f, 1.75f, 500.0f, 0.0f) == doctest::Approx(1.75f));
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
    // Nor do his steps shake the ground, or sound, before it.
    (void)world.take_shakes();
    CHECK(sim::play_npc_footstep(world, id, 2050) == 0);
    CHECK(world.take_shakes().empty());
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
    int stomps = 0; // His way to it shook the ground.
    for (const sim::World::Shake& shake : world.take_shakes()) {
        stomps += shake.amplitude == 2.0f && shake.radius == 1024.0f;
    }
    CHECK(stomps > 0);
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
    // (Fish after fish may keep him busy for a while first.)
    REQUIRE(run(150.0f, [&] { return !fight.busy(id); }));
    combat.take_log();
    bool ran_up = false;
    CHECK(run(150.0f, [&] {
        for (const std::string& line : combat.take_log()) {
            ran_up = ran_up || line.find("runs up") != std::string::npos;
        }
        return ran_up;
    }));
}

namespace {

// His fight with a player who stands still at `at` (or, without, where
// nothing lies between them), each blow knocking them down 1.6 s as the
// program has it: the blows of his swings, and of what he throws.
void fight_standing(unsigned seed, float seconds, std::optional<formats::Vec3> at, int& struck, int& thrown) {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/ch_fishmarket_1.bsp"));
    {
        sim::World world(bsp);
        world.load_prop_collision(fs);
        world.set_files(&fs);
        world.set_rules(&rules);
        world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        sim::Player& player = world.spawn_player();
        player.unkillable = true;
        world.advance(0.1);
        // The scene that opens the map holds the player: over with it.
        for (const char* name : {"Relay_Start_Cut_Scene", "Sequence_Yukie_Start_Combat_1x"}) {
            for (const sim::EntityId e : world.find_by_name(name)) {
                world.fire_input(e, "Kill", {}, sim::kNoEntity, sim::kNoEntity);
            }
        }
        for (int i = 0; i < 60; ++i) {
            world.advance(1.0 / 60.0);
        }
        for (const sim::EntityId e : world.find_by_name("PlayerEvents")) {
            world.fire_input(e, "RemoveControllerNPC", {}, sim::kNoEntity, sim::kNoEntity);
        }
        world.advance(0.1);
        const sim::EntityId id = world.find("Zygaena").front();
        world.fire_input(world.find("Yukie").front(), "Kill", {}, sim::kNoEntity, sim::kNoEntity);
        game::NpcCombat combat(fs);
        combat.reset(game::NavGraph::load(fs, "ch_fishmarket_1"));
        game::NpcActions actions(fs);
        Hengeyokai fight(fs);
        fight.reset("ch_fishmarket_1");
        std::mt19937 rng(seed);
        float t = 1.0f;
        combat.set_busy([&](sim::EntityId e) {
            const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(e));
            return fight.busy(e) || (npc && npc->transform_start() >= 0);
        });
        combat.set_chooser([&](sim::EntityId e) { return fight.choose(world, actions, combat, player, e, t, rng); });
        // On the open floor among the pallets.
        world.set_origin(id, {674.0f, 436.0f, 9.0f});
        // The player where nothing stands between them, 200 to 400 units off.
        const auto graph = game::NavGraph::load(fs, "ch_fishmarket_1");
        REQUIRE(graph);
        std::optional<formats::Vec3> open = at;
        for (const formats::Vec3& n : graph->nodes()) {
            if (open) {
                break;
            }
            const formats::Vec3 here = world.entity(id)->position();
            const float d = std::hypot(n[0] - here[0], n[1] - here[1]);
            const formats::Vec3 eyes{here[0], here[1], here[2] + 90.0f}, chest{n[0], n[1], n[2] + 36.0f};
            if (d > 200.0f && d < 400.0f && std::abs(n[2] - here[2]) < 32.0f && game::NavGraph::clear(world, id, here, n) &&
                world.trace(eyes, chest, {-4, -4, -4}, {4, 4, 4}, sim::contents::Solid | sim::contents::Moveable, id)
                        .fraction >= 1.0f) {
                open = formats::Vec3{n[0], n[1], n[2] + 4.0f};
                break;
            }
        }
        REQUIRE(open);
        REQUIRE(player.teleport(world, *open));
        player.move(world, {}, 1.0f / 60.0f);
        world.fire_input(id, "SetRelationship", "player D_HT 6", sim::kNoEntity, sim::kNoEntity);
        REQUIRE(world.fire_input(id, "StartTransformation", {}, sim::kNoEntity, sim::kNoEntity));
        std::string log;
        const auto note = [&](const std::string& line) { log += std::to_string(t) + " " + line + "\n"; };
        const auto spot = [](const formats::Vec3& p) {
            return std::to_string(static_cast<int>(p[0])) + " " + std::to_string(static_cast<int>(p[1])) + " " +
                   std::to_string(static_cast<int>(p[2]));
        };
        for (const float end = t + 2.0f + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            player.move(world, {}, 1.0f / 60.0f);
            std::vector<game::NpcBlow> blows = combat.update(world, actions, player, t, rng);
            for (game::NpcBlow& b : fight.update(world, actions, combat, player, t, 1.0f / 60.0f, rng)) {
                blows.push_back(std::move(b));
            }
            actions.update(world, t);
            for (const game::NpcBlow& b : blows) {
                note(b.blast ? "THROWN OBJECT HITS" : "BLOW");
                (b.blast ? thrown : struck) += 1;
                combat.player_knocked(t + 1.6f);
            }
            REQUIRE(player.feet()[0] < 1400.0f);
            for (const std::string& line : fight.take_log()) {
                note(line + " (" + spot(world.entity(id)->position()) + ", player " + spot(player.feet()) + ")");
            }
            for (const std::string& line : combat.take_log()) {
                note(line + " (" + spot(world.entity(id)->position()) + ", yaw " +
                     std::to_string(static_cast<int>(world.entity(id)->yaw())) + ", player " + spot(player.feet()) + ")");
            }
        }
        if (std::getenv("OPENBL_FIGHT_LOG")) {
            MESSAGE(log);
        }
    }
}

} // namespace

TEST_CASE("Hengeyokai integration: Yukie shoots the coolant tank he stands by") {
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
    game::NpcCombat combat(fs);
    combat.reset(game::NavGraph::load(fs, "ch_fishmarket_1"));
    game::NpcActions actions(fs);
    std::mt19937 rng(7);
    float t = 1.0f;
    std::string said;
    const auto run = [&](float seconds, const std::function<bool()>& until = {}) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            combat.update(world, actions, player, t, rng);
            actions.update(world, t);
            for (const std::string& line : combat.take_log()) {
                said += line + "\n";
            }
            if (until && until()) {
                return true;
            }
        }
        return false;
    };

    // The tanks' hints start hidden: disabled, and deaf to EnableHint
    // (a hidden entity hears nothing but ScriptUnhide).
    const sim::EntityId target = world.find("Coolant_Target1").front();
    const sim::EntityId tank = world.find("Coolant_MDL1").front();
    const auto* hint = dynamic_cast<const sim::ShootAtHint*>(world.entity(target));
    REQUIRE(hint);
    CHECK(hint->disabled());
    world.fire_input(target, "EnableHint", {}, sim::kNoEntity, sim::kNoEntity);
    CHECK(hint->disabled());
    // She hates him, and he stands by the tank, far across the hall: she
    // runs at him with her katana, and some seconds on takes her crossbow
    // out. No hint, no shot at it.
    const formats::Vec3 by_tank{576.0f, 450.0f, 9.0f};
    world.set_origin(id, by_tank);
    const formats::Vec3 from = world.entity(yukie)->position();
    world.entity(yukie)->face(world, std::atan2(by_tank[1] - from[1], by_tank[0] - from[0]) * 57.29578f);
    world.fire_input(yukie, "SetRelationship", "Zygaena D_HT 5", sim::kNoEntity, sim::kNoEntity);
    run(3.0f);
    CHECK(combat.fighting(yukie));
    REQUIRE(run(20.0f, [&] { return world.entity(yukie)->value("additionalequipment") == "item_w_crossbow"; }));
    run(4.0f);
    CHECK(said.find("shoots at") == std::string::npos);
    // The fight's start enables the tanks' triggers: with him in the first
    // one's box its hint is shown, for Yukie alone, wherever he stands.
    for (const sim::EntityId trigger : world.find("Coolant_Trigger1")) {
        world.fire_input(trigger, "Enable", {}, sim::kNoEntity, sim::kNoEntity);
    }
    world.set_origin(id, {by_tank[0] + 8.0f, by_tank[1], by_tank[2]});
    // (She stops as far from him as her crossbow reaches, the hint a little
    // further: put nearer, as the fight would bring her, and before the
    // tank: it is round, and a bolt from far to one side goes by it.)
    world.set_origin(yukie, {600.0f, 150.0f, 9.0f});
    world.advance(0.1);
    INFO(said);
    REQUIRE_FALSE(hint->disabled());
    CHECK(hint->open_to("Yukie", by_tank, false));
    CHECK(hint->open_to("yukie", {0.0f, 0.0f, 0.0f}, false));
    CHECK_FALSE(hint->open_to("Zygaena", by_tank, false));
    // She shoots at it: the tank breaks, which takes the hint away and
    // sets the cold off.
    CHECK(run(30.0f, [&] {
        const sim::Entity* whole = world.entity(tank);
        return !whole || whole->removed();
    }));
    INFO(said);
    CHECK(said.find("Yukie shoots at Coolant_Target1") != std::string::npos);
    const sim::Entity* gone = world.entity(target);
    CHECK((!gone || gone->removed()));
}

TEST_CASE("Hengeyokai integration: his blows come often enough") {
    int struck = 0, thrown = 0;
    fight_standing(5, 60.0f, std::nullopt, struck, thrown);
    if (!test::game_dir()) {
        return;
    }
    MESSAGE("blows in a minute: ", struck);
    CHECK(struck >= 14); // (11 with his step back, before 2026-12-24.)
}

TEST_CASE("Hengeyokai integration: what he throws hurts") {
    int struck = 0, thrown = 0;
    fight_standing(5, 6.0f, formats::Vec3{900.0f, 300.0f, 4.0f}, struck, thrown);
    if (!test::game_dir()) {
        return;
    }
    CHECK(thrown == 1);
}

TEST_CASE("Hengeyokai integration: the monster from the start fights once he sees the player, not before") {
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
    const sim::EntityId id = world.find("Zygaena").front();
    world.fire_input(world.find("Yukie").front(), "Kill", {}, sim::kNoEntity, sim::kNoEntity);
    // The Preludes place him changed and hating the player.
    sim::Entity* e = world.entity(id);
    e->set_value("model", "models/character/monster/hengeyokai/hengeyokai.mdl");
    world.fire_input(id, "SetRelationship", "player D_HT 6", sim::kNoEntity, sim::kNoEntity);
    game::NpcCombat combat(fs);
    combat.reset(game::NavGraph::load(fs, "ch_fishmarket_1"));
    game::NpcActions actions(fs);
    Hengeyokai fight(fs);
    fight.reset("ch_fishmarket_1");
    std::mt19937 rng(5);
    float t = 1.0f;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            combat.update(world, actions, player, t, rng);
            fight.update(world, actions, combat, player, t, 1.0f / 60.0f, rng);
            actions.update(world, t);
        }
    };
    // The player far under the map: he does not know of them.
    const formats::Vec3 home = e->position();
    player.teleport(world, {home[0], home[1], home[2] - 4000.0f});
    run(1.0f);
    bool active = false;
    for (const std::string& line : fight.take_log()) {
        active = active || line.find("is the monster") != std::string::npos;
    }
    CHECK(active);
    CHECK_FALSE(combat.fighting(id));
    // Struck, he fights at once.
    combat.provoke(world, id);
    CHECK(combat.fighting(id));
}
