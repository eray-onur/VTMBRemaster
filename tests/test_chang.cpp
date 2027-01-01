#include "openbl/formats/bsp.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/boss_bars.hpp"
#include "openbl/game/chang_brothers.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/player.hpp"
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
using game::ChangBrothers;

TEST_CASE("Chang brothers: the arena's sectors, the jump's rise, the way's width") {
    const std::optional<formats::Vec3> centre{{-72.0f, 75.0f, 5.6f}};
    CHECK(ChangBrothers::sector(std::nullopt, {0, 0, 0}) == 0);
    // The pit: 1 only within the square root of 270 (16.4 units), 2 out to 370.
    CHECK(ChangBrothers::sector(centre, {-72, 75, 6}) == 1);
    CHECK(ChangBrothers::sector(centre, {-72, 91, 6}) == 1);
    CHECK(ChangBrothers::sector(centre, {-72, 92, 6}) == 2);
    CHECK(ChangBrothers::sector(centre, {-72 + 369, 75, 6}) == 2);
    CHECK(ChangBrothers::sector(centre, {-72 + 371, 75, 6}) == 4);
    // The gallery: 200 units up, out to 525.
    CHECK(ChangBrothers::sector(centre, {-72 + 371, 75, 261}) == 3);
    CHECK(ChangBrothers::sector(centre, {-72 + 524, 75, 261}) == 3);
    CHECK(ChangBrothers::sector(centre, {-72 + 526, 75, 261}) == 4);
    CHECK(ChangBrothers::sector(centre, {940, -89, 298}) == 4); // Where the player comes in.
    // On the level a jump rises 150; up to a ledge, 50 over it; down from one, 150.
    CHECK(ChangBrothers::jump_apex(5.6f, 5.6f) == doctest::Approx(150.0f));
    CHECK(ChangBrothers::jump_apex(5.6f, 40.0f) == doctest::Approx(184.4f));
    CHECK(ChangBrothers::jump_apex(5.6f, 261.0f) == doctest::Approx(305.4f));
    CHECK(ChangBrothers::jump_apex(261.0f, 5.6f) == doctest::Approx(150.0f));
    // The way's width is measured to the stretch jumped, not the line beyond it.
    CHECK(ChangBrothers::distance_to_line({50, 30, 0}, {0, 0, 0}, {100, 0, 0}) == doctest::Approx(30.0f));
    CHECK(ChangBrothers::distance_to_line({-30, 40, 0}, {0, 0, 0}, {100, 0, 0}) == doctest::Approx(50.0f));
    CHECK(ChangBrothers::distance_to_line({130, 40, 99}, {0, 0, 0}, {100, 0, 0}) == doctest::Approx(50.0f));
}

TEST_CASE("Chang brothers integration: the leap, the ledge and its ball, the united attack") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_giovanni_5.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_files(&fs);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);
    const sim::EntityId blade = world.find_by_name("ChangBrosBlade").at(0);
    const sim::EntityId claw = world.find_by_name("Chang").at(0);
    game::NpcCombat combat(fs);
    game::NpcActions actions(fs);
    ChangBrothers brothers;
    combat.set_throws_elsewhere(true);
    combat.set_busy([&](sim::EntityId id) { return brothers.busy(id); });
    std::mt19937 rng(7);
    REQUIRE(combat.armed(world, blade));
    REQUIRE(combat.armed(world, claw));
    for (const sim::EntityId relay : world.find_by_name("Relay_Start_Combat")) {
        world.fire_input(relay, "Trigger", {}, sim::kNoEntity, sim::kNoEntity);
    }
    world.advance(0.1);
    // The player on the arena's floor, a good way from the brothers.
    REQUIRE(player.teleport(world, {150.0f, 60.0f, 8.0f}));
    player.move(world, {}, 1.0f / 60.0f);
    const int health_before = player.character()->current("Health");

    std::vector<std::string> log;
    float t = 20.0f; // The fight's clock: past the brothers' first pauses.
    // Their SelectSchedule comes before the melee's choice (as the program's).
    combat.set_chooser(
        [&](sim::EntityId id) { return brothers.choose(world, actions, combat, player, id, t); });
    bool vanished = false, in_air = false;
    std::size_t balls = 0;
    float highest = 0;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            combat.update(world, actions, player, t, rng);
            brothers.update(world, actions, combat, player, t, 1.0f / 60.0f, rng);
            actions.update(world, t);
            for (std::string& line : brothers.take_log()) {
                log.push_back(std::move(line));
            }
            balls = std::max(balls, combat.balls().size());
            brothers.take_effects();
            for (const game::NpcBlow& b : brothers.take_blows()) {
                // The united blast: 40 lethal dice, and a knockback.
                CHECK(b.blast);
                CHECK(b.blast->dice == ChangBrothers::kUnitedDice);
                CHECK(b.knockback.starts_with("ACT_KNOCKBACK_BIGUPPERCUT"));
                player.hurt(world, *b.blast, b.attacker);
            }
            vanished = vanished || world.entity(blade)->hidden();
            for (const sim::EntityId id : {blade, claw}) {
                highest = std::max(highest, world.entity(id)->position()[2]);
                in_air = in_air || (brothers.busy(id) && world.entity(id)->position()[2] > 60.0f);
            }
        }
    };
    const auto said = [&](std::string_view what) {
        return std::count_if(log.begin(), log.end(), [&](const std::string& l) { return l.find(what) != std::string::npos; });
    };
    // The blade's brother does not close in: it leaps about the player, or
    // teleports where no leap is clear. The claw's fights hand to hand.
    run(6.0f);
    const auto moves = said("ChangBrosBlade leaps") + said("ChangBrosBlade teleports");
    CHECK(moves >= 1);
    CHECK(said("Chang leaps") == 0);
    CHECK(combat.fighting(claw));
    // A throw falls due with the player a good way off (the player crosses
    // the arena every 2 s here): one of them jumps to a ledge of the
    // gallery, charges a second and a half and throws.
    for (int i = 0; i < 9; ++i) {
        REQUIRE(player.teleport(world, i % 2 ? formats::Vec3{213.0f, 100.0f, 8.0f} : formats::Vec3{-335.0f, -75.0f, 8.0f}));
        run(2.0f);
    }
    REQUIRE(player.teleport(world, {150.0f, 60.0f, 8.0f}));
    CHECK(said("jumps to a ledge") >= 1);
    CHECK(said("charges an energy ball") >= 1);
    CHECK(said("throws an energy ball") >= 1);
    CHECK(balls >= 1);
    CHECK(balls <= 2); // One a throw: never the two brothers' worth from one.
    CHECK(highest > 250.0f); // Up on the gallery, 255 units over the floor.
    CHECK(in_air);

    // Half its health gone, the brothers join for the united attack: both
    // vanish to the column, and four seconds on the blast hits the player
    // anywhere in the arena for 40.
    sim::Character& c = *world.character(blade);
    c.set("Health", c.current("Max_Health") * 6 / 10);
    const int before = static_cast<int>(said("united attack hits you"));
    run(30.0f);
    CHECK(vanished);
    CHECK(said("goes to join its brother") >= 2);
    CHECK(said("begins the united attack") >= 2);
    CHECK(said("united attack hits you") == before + 1);
    CHECK(player.character()->current("Health") > health_before);
    // Not again for 30 s.
    const float after = t;
    run(10.0f);
    CHECK(said("united attack hits you") == before + 1);
    CHECK(t - after == doctest::Approx(10.0f).epsilon(0.01));
    const bool lost = world.entity(blade)->hidden() && !brothers.busy(blade);
    CHECK_FALSE(lost); // Never left hidden.
}

TEST_CASE("Boss bars integration: the Chang brothers listed as they enter combat, their health, their going") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_giovanni_5.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_files(&fs);
    world.start();
    sim::Player& player = world.spawn_player();
    const sim::EntityId blade = world.find_by_name("ChangBrosBlade").at(0);
    const sim::EntityId claw = world.find_by_name("Chang").at(0);
    game::BossBars bars;
    std::vector<sim::EntityId> fighting;
    const auto fights = [&](sim::EntityId id) { return std::find(fighting.begin(), fighting.end(), id) != fighting.end(); };
    // Flagged, but not fighting yet: no bar.
    bars.update(world, 0.0, fights);
    CHECK(bars.bars().empty());
    // The claw's brother enters combat first: his bar is on top, by his
    // template's name; the blade's joins under it.
    fighting.push_back(claw);
    bars.update(world, 1.0, fights);
    REQUIRE(bars.bars().size() == 1);
    CHECK(bars.bars()[0].npc == claw);
    CHECK(bars.bars()[0].name == "Claw Brother");
    CHECK(bars.bars()[0].percent == 100);
    fighting.push_back(blade);
    bars.update(world, 2.0, fights);
    REQUIRE(bars.bars().size() == 2);
    CHECK(bars.bars()[1].name == "Blade Brother");
    // Hidden by a script, he has none (the Unofficial Patch's two Bachs).
    CHECK(world.fire_input(blade, "ScriptHide", "", sim::kNoEntity, sim::kNoEntity));
    bars.update(world, 2.1, fights);
    CHECK(bars.bars().size() == 1);
    CHECK(world.fire_input(blade, "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity));
    bars.update(world, 2.2, fights);
    REQUIRE(bars.bars().size() == 2);
    // Health in hundredths of the whole, rounded down.
    const sim::Character& sheet = *world.character(blade);
    const int whole = sheet.current("Max_Health");
    world.hurt_npc(blade, static_cast<float>(whole) / 3.0f, 0, player.id());
    bars.update(world, 3.0, fights);
    CHECK(bars.bars()[1].percent == sim::hit_points(sheet) * 100 / whole);
    CHECK(bars.bars()[1].percent < 100);
    CHECK(bars.bars()[1].percent > 50);
    // Dead, his bar stays, empty, for a while; then the other's is alone.
    world.hurt_npc(claw, 100000.0f, 0, player.id());
    bars.update(world, 4.0, fights);
    REQUIRE(bars.bars().size() == 2);
    CHECK(bars.bars()[0].percent == 0);
    bars.update(world, 4.0 + game::BossBars::kDeadSeconds - 0.1, fights);
    CHECK(bars.bars().size() == 2);
    bars.update(world, 4.0 + game::BossBars::kDeadSeconds + 0.1, fights);
    REQUIRE(bars.bars().size() == 1);
    CHECK(bars.bars()[0].npc == blade);
    // The last one dead: nothing is shown at once.
    world.hurt_npc(blade, 100000.0f, 0, player.id());
    bars.update(world, 30.0, fights);
    CHECK(bars.bars().empty());
    // SetBossMonster flags and unflags.
    CHECK(world.fire_input(blade, "SetBossMonster", "0", sim::kNoEntity, sim::kNoEntity));
    CHECK(world.entity(blade)->number("is_bossmonster") == 0);
}

TEST_CASE("Armed NPCs integration: what an NPC plays is its weapon's") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    // How the items' activities are named.
    CHECK(game::NpcCombat::weapon_suffix(rules, "item_w_knife") == "KNIFE");
    CHECK(game::NpcCombat::weapon_suffix(rules, "item_w_katana") == "KATANA");
    CHECK(game::NpcCombat::weapon_suffix(rules, "item_w_glock_17c") == "GLOCK");
    CHECK(game::NpcCombat::weapon_suffix(rules, "item_g_lockpick").empty());
    CHECK(game::NpcCombat::weapon_suffix(rules, "no_such_item").empty());

    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "npc_VHumanCombatant" "targetname" "guard" "origin" "0 0 0" "model" "models/character/npc/unique/Chinatown/Temple_Guard/Temple_Guard.mdl" }
{ "classname" "npc_VHumanCombatant" "targetname" "other" "origin" "100 0 0" "model" "models/character/npc/unique/Chinatown/Temple_Guard/Temple_Guard.mdl" }
)MAP");
    sim::World world(bsp);
    world.start();
    const sim::EntityId guard = world.find_by_name("guard").front(), other = world.find_by_name("other").front();
    game::NpcActions actions(fs);
    const auto plain = actions.sequence(world, guard, "ACT_IDLE");
    REQUIRE(plain);
    CHECK(actions.weapon_activity(world, guard, "ACT_IDLE").empty());
    actions.arm(guard, "KNIFE");
    // Its idle, its gaits, its ready stance: the knife's.
    const auto idle = actions.sequence(world, guard, "ACT_IDLE");
    REQUIRE(idle);
    CHECK(idle->label == "knife_idle");
    CHECK(idle->label != plain->label);
    CHECK(actions.weapon_activity(world, guard, "ACT_IDLE") == "ACT_IDLE_KNIFE");
    CHECK(actions.sequence(world, guard, "ACT_WALK")->label == "knife_aggressive_walk");
    CHECK(actions.sequence(world, guard, "ACT_WALK_RELAXED")->label == "knife_relaxed_walk");
    CHECK(actions.sequence(world, guard, "ACT_RUN_RELAXED")->label == "knife_relaxed_run");
    CHECK(actions.sequence(world, guard, "ACT_AIM")->label == "knife_ready");
    // One that names a weapon already, a label, or an activity the weapon has none of: as asked.
    CHECK(actions.sequence(world, guard, "ACT_IDLE_KATANA")->label == "katana_idle");
    CHECK(actions.sequence(world, guard, "knife_ready")->label == "knife_ready");
    CHECK(actions.weapon_activity(world, guard, "ACT_COWER").empty());
    // The NPC beside him holds nothing.
    CHECK(actions.sequence(world, other, "ACT_IDLE")->label == plain->label);
    // It walks at its weapon's gait, and loops it.
    REQUIRE(actions.loop(world, guard, "ACT_WALK", 0.0f));
    REQUIRE(actions.playing(guard));
    CHECK(actions.playing(guard)->sequence == "knife_aggressive_walk");
    CHECK(actions.playing(guard)->activity == "ACT_WALK_KNIFE");
    actions.arm(guard, {});
    CHECK(actions.sequence(world, guard, "ACT_IDLE")->label == plain->label);
    // The tables a weapon falls back on, in vampire.dll's order: a Glock's
    // cover crouch the model has only as the pistols' (ACT_MIDCRUNCH_IDLE_PISTOL).
    CHECK(game::weapon_tables("BASEBALLBAT") ==
          std::vector<std::string>{"BASEBALLBAT", "MELEESHARED_ONEHAND", "KATANA"});
    CHECK(game::weapon_tables("GLOCK") == std::vector<std::string>{"GLOCK", "PISTOL"});
    CHECK(game::weapon_tables("SUBMACHINEGUN") == std::vector<std::string>{"SUBMACHINEGUN"});
    actions.arm(guard, "GLOCK");
    CHECK(actions.weapon_activity(world, guard, "ACT_MIDCRUNCH_IDLE") == "ACT_MIDCRUNCH_IDLE_PISTOL");
    CHECK(actions.weapon_activity(world, guard, "ACT_IDLE") == "ACT_IDLE_GLOCK"); // Its own first.
}
