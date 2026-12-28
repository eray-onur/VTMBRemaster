#include "openbl/formats/bsp.hpp"
#include "openbl/game/andrei_blood.hpp"
#include "openbl/game/boss_bars.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace openbl;
using game::AndreiBlood;

TEST_CASE("Andrei in 609 King's Way: the node he comes back at") {
    // Of the nodes 100 units or more from the player, from him and from his
    // last, the nearest the player, or the farthest.
    const std::vector<formats::Vec3> nodes{{0, 50, 0}, {300, 0, 0}, {0, 600, 0}, {-200, 0, 0}};
    const formats::Vec3 player{0, 0, 0}, self{1000, 1000, 0}, none{5000, 5000, 0};
    CHECK(AndreiBlood::teleport_node(nodes, player, self, none, false) ==
          3u); // (0 50 is too near the player.)
    CHECK(AndreiBlood::teleport_node(nodes, player, self, none, true) == 2u);
    // Not the one he came back at last, nor one by him.
    CHECK(AndreiBlood::teleport_node(nodes, player, self, {-200, 0, 0}, false) == 1u);
    CHECK(AndreiBlood::teleport_node(nodes, player, {-250, 0, 0}, none, false) == 1u);
    // Of equals the first.
    CHECK(AndreiBlood::teleport_node({{200, 0, 0}, {0, 200, 0}}, player, self, none, false) == 0u);
    // None far enough: none.
    CHECK(!AndreiBlood::teleport_node({{0, 50, 0}}, player, self, none, false));
    CHECK(!AndreiBlood::teleport_node({}, player, self, none, true));
}

TEST_CASE("Andrei in 609 King's Way integration: he vanishes, summons runners, and dies at last") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/hw_609_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_files(&fs);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);
    const auto found = world.find("Andrei");
    REQUIRE(found.size() == 1);
    const sim::EntityId id = found.front();
    game::NpcCombat combat(fs);
    combat.reset(game::NavGraph::load(fs, "hw_609_1"));
    game::NpcActions actions(fs);
    AndreiBlood blood(fs);
    combat.set_busy([&](sim::EntityId e) { return blood.busy(e); });
    std::mt19937 rng(7);
    float t = 1.0f;

    // The player in the basement, clear of its pillars and its clip.
    REQUIRE(player.teleport(world, {-100.0f, -100.0f, -255.0f}));
    player.move(world, {}, 1.0f / 60.0f);

    std::vector<std::string> log, runner_log;
    std::set<sim::SoundId> grunts;
    int runner_blows = 0, most_runners = 0;
    bool tried_hidden = false;
    std::vector<sim::EntityId> runners;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            for (const game::NpcBlow& b : combat.update(world, actions, player, t, rng)) {
                const sim::Entity* a = world.entity(b.attacker);
                if (b.attack && a && sim::tzimisce_runner_class(a->classname())) {
                    ++runner_blows;
                }
            }
            blood.update(
                world, actions, player, t, 1.0f / 60.0f, rng, [](sim::EntityId) { return false; },
                [](sim::EntityId) { return true; });
            actions.update(world, t);
            for (std::string& line : blood.take_log()) {
                log.push_back(std::move(line));
            }
            blood.take_effects();
            for (std::string& line : combat.take_log()) {
                if (line.starts_with("npc_VTzimisceRunner")) {
                    runner_log.push_back(std::move(line));
                }
            }
            for (const auto& [sound, s] : world.sounds()) {
                if (s.path.find("TC_Runner/Exert_Heavy_") != std::string::npos) {
                    grunts.insert(sound);
                }
            }
            most_runners = std::max(most_runners, sim::fleshpile_runners(world));
            for (const sim::EntityId r : world.find_by_class("npc_VTzimisceRunner")) {
                if (std::find(runners.begin(), runners.end(), r) == runners.end()) {
                    runners.push_back(r);
                }
            }
            // Hidden, he is out of reach: no blow counts.
            const sim::Entity* e = world.entity(id);
            if (!tried_hidden && e && !e->removed() && e->hidden()) {
                tried_hidden = true;
                const auto* npc = dynamic_cast<const sim::Npc*>(e);
                const int hits = npc->blood_boss().hits, health = world.character(id)->health();
                CHECK(!world.hurt_npc(id, 50.0f, 0, player.id()));
                CHECK(npc->blood_boss().hits == hits);
                CHECK(world.character(id)->health() == health);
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

    // Before his fight he waits, neutral to the player, and no blow hurts
    // him.
    run(1.0f);
    INFO(all());
    auto* andrei = dynamic_cast<sim::Npc*>(world.entity(id));
    REQUIRE(andrei);
    CHECK(blood.schedule(id) == AndreiBlood::Sched::WaitForActivation);
    CHECK(andrei->value("player_reaction").starts_with("D_NU"));
    const int before = world.character(id)->health();
    world.hurt_npc(id, 50.0f, 0, player.id());
    CHECK(world.character(id)->health() == before);
    CHECK(!andrei->blood_boss().activated);
    // His boss bar: flagged by his conversation's end (SetBossMonster 1),
    // listed only once his fight begins, though NpcCombat never fights for him.
    game::BossBars bars;
    const auto in_fight = [&](sim::EntityId e) { return combat.fighting(e) || AndreiBlood::fighting(world, e); };
    REQUIRE(world.fire_input(id, "SetBossMonster", "1", player.id(), player.id()));
    bars.update(world, 1.0, in_fight);
    CHECK(bars.bars().empty());

    // His conversation's end: TriggerCombat (and the map's other inputs,
    // the fire across the stairs among them).
    world.fire_input(world.find("flames_blockade").front(), "ScriptUnhide", {}, player.id(), player.id());
    REQUIRE(world.fire_input(id, "TriggerCombat", {}, player.id(), player.id()));
    CHECK(andrei->blood_boss().activated);
    bars.update(world, 1.1, in_fight);
    REQUIRE(bars.bars().size() == 1);
    CHECK(bars.bars().front().npc == id);
    CHECK(bars.bars().front().percent == 100);
    // Struck, or seeing a crime, he never runs: NpcCombat knows no weapon of
    // his, but his fight is his own.
    {
        REQUIRE(!combat.armed(world, id));
        game::NpcReactions reactions;
        reactions.struck(world, actions, combat, id, player.id(), t);
        CHECK(reactions.state(id) == game::NpcReactions::State::None);
    }
    run(15.0f);
    CHECK(said("vanishes") >= 2);
    CHECK(said("comes back") >= 2);
    CHECK(said("summons a runner") >= 1);
    CHECK(tried_hidden);
    // Never more than two runners of the piles' about; each fights with its
    // claws (item_w_tzimisce3_claw, the template's kit) and reaches the
    // player.
    CHECK(most_runners >= 1);
    CHECK(most_runners <= 2);
    REQUIRE(!runners.empty());
    for (const sim::EntityId r : runners) {
        CHECK(world.entity(r)->value("additionalequipment") == "item_w_tzimisce3_claw");
        CHECK(combat.armed(world, r));
    }
    CHECK(runner_blows >= 1);
    // Their own choice in the melee: no step back, no leaving it, no
    // circling (they stand where the others circle); a grunt with each
    // attack.
    {
        std::string lines;
        for (const std::string& l : runner_log) {
            lines += l + "\n";
        }
        INFO(lines);
        const auto runners_said = [&](std::string_view what) {
            return std::count_if(runner_log.begin(), runner_log.end(),
                                 [&](const std::string& l) { return l.find(what) != std::string::npos; });
        };
        CHECK(runners_said("attacks from") >= 1);
        CHECK(runners_said("steps back") == 0);
        CHECK(runners_said("leaves the melee") == 0);
        CHECK(runners_said("circling") == 0);
        CHECK(runners_said("moves about the player") == 0);
        CHECK(runners_said("goes round a friend") == 0);
        CHECK(!grunts.empty());
    }

    // The blow that would kill him: once he is back in sight, he only
    // starts dying; his next schedule is his death, a last vanishing, and
    // he is gone. OnDeath puts out the fire and unlocks the doors.
    for (int i = 0; i < 600 && (andrei->hidden() || andrei->blood_boss().untouchable); ++i) {
        run(1.0f / 60.0f);
    }
    REQUIRE(!andrei->hidden());
    CHECK(!world.hurt_npc(id, 1000.0f, 0, player.id()));
    CHECK(andrei->blood_boss().dying);
    const auto door = world.find("andrei_doora");
    REQUIRE(door.size() == 1);
    CHECK(world.entity(door.front())->is_locked(world));
    run(12.0f);
    CHECK(said("starts DEATH") == 1);
    CHECK(said("is gone for good") == 1);
    const sim::Entity* gone = world.entity(id);
    CHECK((gone == nullptr || gone->removed()));
    CHECK(world.entity(world.find("flames_blockade").front())->hidden());
    CHECK(!world.entity(door.front())->is_locked(world));
}
