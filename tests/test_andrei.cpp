#include "openbl/formats/bsp.hpp"
#include "openbl/game/andrei.hpp"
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
#include <random>
#include <string>
#include <vector>

using namespace openbl;
using game::Andrei;

TEST_CASE("Andrei: the arch behind the player, the dive's nodes, the nojump strips") {
    // The teleport: the arch most directly behind the player (facing +x),
    // none within 24 units of them.
    const std::vector<formats::Vec3> arches{{-10, 0, 0}, {100, 0, 0}, {0, -100, 0}, {-100, 5, 0}};
    CHECK(Andrei::teleport_arch(arches, {0, 0, 0}, 0.0f) == 3u);
    CHECK(Andrei::teleport_arch(arches, {0, 0, 0}, 180.0f) == 1u);
    CHECK(Andrei::teleport_arch(arches, {0, 0, 0}, 90.0f) == 2u);
    CHECK(!Andrei::teleport_arch({{10, 10, 0}}, {0, 0, 0}, 0.0f));

    // The dive in: on his side away from the player, 40 units or more from
    // them, by the angle off their facing plus the distance.
    const std::vector<formats::Vec3> dives{{-200, 0, 0}, {300, 0, 0}, {420, 0, 0}, {500, 300, 0}};
    const formats::Vec3 self{200, 0, 0}, player{0, 0, 0};
    // The node at -200 is on the player's side of him. Of those beyond him,
    // all ahead of the player (facing +x), the nearest them wins.
    CHECK(Andrei::dive_in_point(dives, self, player, 0.0f) == 1u);
    // A degree off their facing counts as a unit: facing +y, a node farther
    // off but more nearly behind them wins.
    CHECK(Andrei::dive_in_point({{-200, 0, 0}, {300, 0, 0}, {250, -200, 0}}, self, player, 90.0f) == 2u);
    // None with him within 45 units of the player.
    CHECK(!Andrei::dive_in_point(dives, {30, 0, 0}, player, 0.0f));
    // None beyond him: none at all.
    CHECK(!Andrei::dive_in_point({{-200, 0, 0}}, self, player, 0.0f));
    // The dive out has no side: the nearest the player is facing away from.
    CHECK(Andrei::dive_out_point(dives, player, 0.0f) == 0u);
    CHECK(Andrei::dive_out_point(dives, player, 180.0f) == 1u);
    CHECK(!Andrei::dive_out_point({{30, 0, 0}}, player, 0.0f));

    // A nojump node (la_bradbury_3's at 2000 440, facing 90): both within
    // 100 units of the line along its facing.
    const std::vector<Andrei::NoJump> lines{{{2000, 440, -312}, 90.0f}};
    CHECK(Andrei::in_no_jump_zone(lines, {1950, 900, -180}, {2050, 0, -330}));
    CHECK(!Andrei::in_no_jump_zone(lines, {1850, 900, -180}, {2050, 0, -330}));
    CHECK(!Andrei::in_no_jump_zone(lines, {1950, 900, -180}, {1411, 543, -330}));
}

TEST_CASE("Andrei: the leaps' speeds, the blast's knockback, the player's facing") {
    // Aimed 25 units short of the player on his side.
    const formats::Vec3 t = Andrei::jump_target({0, 0, 0}, {100, 0, -50});
    CHECK(t[0] == doctest::Approx(75.0f));
    CHECK(t[2] == doctest::Approx(-50.0f));
    const formats::Vec3 near = Andrei::jump_target({0, 0, 0}, {10, 0, 0});
    CHECK(near[0] == doctest::Approx(10.0f));
    // The leap down: thrown to rise 35 units; on the level it is back down
    // over the target after twice the rise's time.
    const formats::Vec3 v = Andrei::jump_velocity({0, 0, 0}, {200, 0, 0}, 35.0f, 800.0f);
    CHECK(v[2] == doctest::Approx(std::sqrt(2.0f * 800.0f * 35.0f)));
    CHECK(v[0] == doctest::Approx(200.0f / (2.0f * v[2] / 800.0f)));
    CHECK(v[1] == doctest::Approx(0.0f));
    // The leap up to the walkway, 150 units over the pit's floor: rising
    // 200, coming down onto it.
    const formats::Vec3 up = Andrei::jump_velocity({0, 0, -330}, {300, 0, -180}, 200.0f, 800.0f);
    const float flight = (up[2] + std::sqrt(up[2] * up[2] - 2.0f * 800.0f * 150.0f)) / 800.0f;
    CHECK(up[0] * flight == doctest::Approx(300.0f));
    CHECK(up[2] * flight - 400.0f * flight * flight == doctest::Approx(150.0f).epsilon(0.001));

    // The blast's knockback by the side it comes from, as the player faces.
    CHECK(Andrei::blast_knockback({100, 0, 0}, 180.0f, {0, 0, 80}) == "ACT_KNOCKBACK_BIGUPPERCUT");
    CHECK(Andrei::blast_knockback({100, 0, 0}, 0.0f, {0, 0, 80}) == "ACT_KNOCKBACK_BIGUPPERCUT");
    CHECK(Andrei::blast_knockback({100, 0, 0}, 90.0f, {0, 0, 80}) == "ACT_KNOCKBACK_BIGUPPERCUTRIGHT");
    CHECK(Andrei::blast_knockback({100, 0, 0}, 270.0f, {0, 0, 80}) == "ACT_KNOCKBACK_BIGUPPERCUTLEFT");

    // Facing him: within 70 degrees of the player's facing.
    CHECK(Andrei::faced({0, 0, 0}, 0.0f, {100, 0, 0}));
    CHECK(Andrei::faced({0, 0, 0}, 0.0f, {100, 270, 0}));
    CHECK(!Andrei::faced({0, 0, 0}, 0.0f, {100, 280, 0}));
    CHECK(!Andrei::faced({0, 0, 0}, 0.0f, {-100, 0, 0}));
}

TEST_CASE("Andrei integration: the beast runs up, leaps at the player, and picks his own moves") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/la_bradbury_3.bsp"));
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
    combat.reset(game::NavGraph::load(fs, "la_bradbury_3"));
    game::NpcActions actions(fs);
    Andrei andrei(fs);
    std::mt19937 rng(11);
    float t = 1.0f;
    combat.set_busy([&](sim::EntityId e) {
        const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(e));
        return andrei.busy(e) || (npc && npc->transform_start() >= 0);
    });
    combat.set_chooser([&](sim::EntityId e) { return andrei.choose(world, actions, combat, player, e, t, rng); });

    // The player in the pit, by the dive nodes; Andrei on the walkway
    // where his conversation ends, changing.
    const formats::Vec3 pit{1411.86f, 543.28f, -327.0f};
    REQUIRE(player.teleport(world, pit));
    player.move(world, {}, 1.0f / 60.0f);
    world.fire_input(id, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    REQUIRE(world.fire_input(id, "StartTransformation", {}, sim::kNoEntity, sim::kNoEntity));

    std::vector<std::string> log;
    int blows = 0, blasts = 0;
    float lowest = 1e9f;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            // Each blow that reaches the player hurts them a point here.
            for (const game::NpcBlow& b : combat.update(world, actions, player, t, rng)) {
                if (b.attacker == id && b.attack) {
                    ++blows;
                    andrei.landed(id);
                    player.hurt(world, 1.0f, 0);
                }
            }
            for (const game::NpcBlow& b : andrei.update(world, actions, combat, player, t, 1.0f / 60.0f, rng)) {
                if (b.blast) {
                    // The blast's dice, and its knockback throws the player
                    // clear of him (here: 150 units away at once).
                    ++blasts;
                    CHECK(!b.knockback.empty());
                    player.hurt(world, *b.blast, id);
                    const formats::Vec3 a = world.entity(id)->position(), p = player.feet();
                    const float d = std::max(std::hypot(p[0] - a[0], p[1] - a[1]), 1.0f);
                    if (!player.teleport(world, {a[0] + (p[0] - a[0]) / d * 150.0f, a[1] + (p[1] - a[1]) / d * 150.0f,
                                                 p[2] + 2.0f})) {
                        player.teleport(world, pit);
                    }
                } else if (b.attack) {
                    ++blows;
                    andrei.landed(id);
                    player.hurt(world, 1.0f, 0);
                }
            }
            actions.update(world, t);
            for (std::string& line : andrei.take_log()) {
                log.push_back(std::move(line));
            }
            andrei.take_effects();
            lowest = std::min(lowest, world.entity(id)->position()[2]);
        }
    };
    const auto said = [&](std::string_view what) {
        return std::count_if(log.begin(), log.end(), [&](const std::string& l) { return l.find(what) != std::string::npos; });
    };
    const auto all = [&] {
        std::string s;
        for (const std::string& l : log) {
            s += l + "\n";
        }
        return s;
    };

    // The change takes two seconds; then the beast runs to the walkway's
    // nearest top node and leaps down at the player.
    run(2.5f);
    INFO(all());
    CHECK(said("is the beast") == 1);
    CHECK(andrei.schedule(id) != Andrei::Sched::None);
    CHECK(combat.armed(world, id));
    run(10.0f);
    CHECK(said("starts RUN_TO_TOP") >= 1);
    CHECK(said("leaps at the player") >= 1);
    CHECK(lowest < -300.0f); // Down in the pit.

    // Fighting on: the player hurt 2 points more, or he a fifteenth of his
    // health (the player's blows, a round each here), sends him off on his
    // own moves: the dive, the run to the pit's bottom and the leap up, the
    // charge. Every third blow he lands, he roars.
    sim::Character& beast = *world.character(id);
    for (int i = 0; i < 10; ++i) {
        REQUIRE(player.teleport(world, pit));
        player.character()->set("Health", 0);
        beast.set("Health", std::min(beast.current("Health") + beast.current("Max_Health") / 15 + 1,
                                     beast.current("Max_Health") / 2));
        run(10.0f);
    }
    const auto own = said("starts DIVE_IN") + said("starts RUN_TO_BOTTOM") + said("starts CHARGE_ATTACK");
    CHECK(own >= 2);
    CHECK(blows >= 1);
    if (blows >= Andrei::kRoarHits) {
        CHECK(said("roars") >= 1);
    }
    CHECK(said("starts CHARGE_ATTACK") >= 1);
    CHECK(said("releases his power: the blast catches the player") >= 1);
    CHECK(blasts >= 1);
    // The run to the bottom ends in the leap up, the run to an arch and to
    // a hiding place, and the teleport behind the player.
    CHECK(said("leaps up to the walkway") >= 1);
    CHECK(said("appears behind the player") >= 1);
    // Thrown clear by the blast, the player is far enough off for the dive.
    CHECK(said("dives into the blood") >= 1);
    CHECK(said("bursts out of the blood") == said("dives into the blood"));
    MESSAGE(all());
}
