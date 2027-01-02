#include "openbl/formats/bsp.hpp"
#include "openbl/game/discipline_victims.hpp"
#include "openbl/game/followers.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <random>

using namespace openbl;

namespace {

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

} // namespace

TEST_CASE("Followers: the types of rules.txt, and a boss's name") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    bool known = false;
    const sim::FollowerType standard = rules.followers.find("Default", &known);
    CHECK(known);
    CHECK(standard.backaway == 64.0f);
    CHECK(standard.walk_to == 100.0f);
    CHECK(standard.run_to == 150.0f);
    const sim::FollowerType far = rules.followers.find("combatnoncombatant");
    CHECK(far.backaway == 384.0f);
    CHECK(far.run_to == 550.0f);
    // An unknown type: the first, Default.
    CHECK(rules.followers.find("Nonsense", &known).walk_to == 100.0f);
    CHECK_FALSE(known);
}

TEST_CASE("Followers: Ash follows the player through the sewer, and backs away when crowded") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("hw_ash_sewer_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    const auto graph = game::NavGraph::load(fs, "hw_ash_sewer_1");
    REQUIRE(graph);
    const auto found = w.find_by_name("Ash");
    REQUIRE(found.size() == 1);
    const sim::EntityId ash = found.front();
    const auto* npc = dynamic_cast<const sim::Npc*>(w.entity(ash));
    REQUIRE(npc);
    // His follower_boss key names the player.
    CHECK(npc->follower_boss(w) == player.id());
    game::NpcActions actions(fs);
    game::Followers followers;
    followers.reset(&*graph);
    std::mt19937 rng(1);
    float t = 0;
    const auto run = [&](float seconds) {
        for (float s = 0; s < seconds; s += 0.05f) {
            t += 0.05f;
            w.advance(0.05);
            followers.update(w, actions, t, 0.05f, rng, [](sim::EntityId) { return game::NpcOwner::Idle; });
            actions.update(w, t);
        }
    };
    for (int i = 0; i < 40; ++i) {
        player.move(w, {}, 0.05f); // Down to the floor from the start, 46 units up.
    }
    // About 120 units off (the player up on the ledge of the start): beyond
    // walk_to, short of run_to, he walks (the way round to the steps).
    run(0.5f);
    CHECK(followers.doing(ash) == game::Followers::Doing::Walk);
    CHECK(followers.driving(ash));
    // The player well away, at a node he can reach: he runs, then walks, and
    // comes within walk_to + 10 (110) of them.
    std::optional<formats::Vec3> away;
    for (const formats::Vec3& n : graph->nodes()) {
        const float d = distance(n, w.entity(ash)->position());
        if (d > 400.0f && d < 700.0f && !graph->path(w, ash, w.entity(ash)->position(), n).empty() &&
            player.teleport(w, {n[0], n[1], n[2] - 30.0f})) {
            away = n;
            break;
        }
    }
    REQUIRE(away);
    player.move(w, {}, 0.05f);
    run(0.5f);
    CHECK(followers.doing(ash) == game::Followers::Doing::Run);
    run(25.0f);
    CHECK(distance(w.entity(ash)->position(), player.feet()) < 130.0f);
    // Crowded (within backaway, 64): he backs away.
    const formats::Vec3 a = w.entity(ash)->position();
    for (const float angle : {0.0f, 1.57f, 3.14f, 4.71f}) {
        if (player.teleport(w, {a[0] + 30.0f * std::cos(angle), a[1] + 30.0f * std::sin(angle), a[2]})) {
            break;
        }
    }
    player.move(w, {}, 0.05f);
    REQUIRE(distance(w.entity(ash)->position(), player.feet()) < 64.0f);
    run(0.2f);
    CHECK(followers.doing(ash) == game::Followers::Doing::BackAway);
    run(4.0f);
    CHECK(distance(w.entity(ash)->position(), player.feet()) > 64.0f);
}

TEST_CASE("Followers: where no way is known, Johansen goes the way the player went") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sp_soc_4");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    const auto graph = game::NavGraph::load(fs, "sp_soc_4");
    REQUIRE(graph);
    const sim::EntityId man = w.find_by_name("Johansen").at(0);
    // The map's graph has no link through the door of the rooms he is held in.
    const formats::Vec3 cavern{-4991.0f, 2633.0f, -187.0f};
    REQUIRE(graph->path(w, man, w.entity(man)->position(), cavern).empty());
    w.queue_input("Bach", "Kill", "", 0, sim::kNoEntity, sim::kNoEntity); // He stands at the head of the stairs.
    w.queue_input("trigger_start_cine", "Kill", "", 0, sim::kNoEntity, sim::kNoEntity); // Not the map's opening scene.
    w.queue_input("bachdoor", "Unlock", "", 0, sim::kNoEntity, sim::kNoEntity);
    w.call_input(man, "SetFollowerBoss", "!player", sim::kNoEntity, sim::kNoEntity);

    game::NpcActions actions(fs);
    game::Followers followers;
    followers.reset(&*graph);
    std::mt19937 rng(1);
    float t = 0;
    const auto frame = [&] {
        t += 0.05f;
        w.advance(0.05);
        player.move(w, {}, 0.05f);
        followers.update(w, actions, t, 0.05f, rng, [](sim::EntityId) { return game::NpcOwner::Idle; });
        actions.update(w, t);
    };
    // The player out of the rooms, along the ledge and down the stairs to
    // the cavern, faster than he runs. (They open the door and wait for it.)
    const std::vector<formats::Vec3> way{{-4787, 3800, 326}, {-4816, 3701, 326},  {-4918, 3704, 326}, {-5026, 3611, 326},
                                         {-5028, 3495, 326}, {-4890, 3475, 326},  {-4850, 3453, 322}, {-4739, 3453, 275},
                                         {-4626, 3453, 200}, {-4496, 3453, 142},  {-4497, 3385, 142}, {-4615, 3380, 90},
                                         {-4705, 3383, 42},  {-4870, 3386, -62},  {-4871, 3299, -85}, {-4870, 3221, -140},
                                         {-4870, 3100, -187}, {-4991, 2885, -187}, cavern};
    formats::Vec3 at = way[0];
    for (std::size_t k = 1; k < way.size(); ++k) {
        const float length = distance(at, way[k]);
        for (float gone = 0; gone < length; gone += 20.0f) {
            const float f = gone / length;
            formats::Vec3 p;
            for (int i = 0; i < 3; ++i) {
                p[i] = at[i] + (way[k][i] - at[i]) * f;
            }
            // (Onto the floor there, a step above the line at most.)
            const sim::Trace down = w.trace({p[0], p[1], p[2] + 40}, {p[0], p[1], p[2] - 60}, {-16, -16, 0}, {16, 16, 0},
                                            sim::contents::Solid | sim::contents::PlayerClip, player.id());
            INFO("to ", p[0], " ", p[1], " ", p[2], ", floor ", down.end[2]);
            REQUIRE(player.teleport(w, {p[0], p[1], down.end[2] + 1.0f}));
            frame();
        }
        at = way[k];
        if (k == 4) {
            CHECK(w.entity(w.find_by_name("bachdoor").at(0))->open_for(w, player.id()));
            for (int i = 0; i < 30; ++i) {
                frame();
            }
        }
    }
    INFO("the player at ", player.feet()[0], " ", player.feet()[1], " ", player.feet()[2], " after ", t, " s");
    REQUIRE(distance(player.feet(), cavern) < 60.0f);
    while (t < 60.0f && distance(w.entity(man)->position(), player.feet()) > 130.0f) {
        frame();
    }
    const formats::Vec3 now = w.entity(man)->position();
    INFO("he is at ", now[0], " ", now[1], " ", now[2]);
    CHECK(distance(now, player.feet()) <= 130.0f);
    CHECK(t < 30.0f);
    bool said = false;
    for (const std::string& line : followers.take_log()) {
        said |= line == "Johansen goes the way its boss went";
    }
    CHECK(said);
}

TEST_CASE("Followers: a possessed NPC and its boss's enemy fight each other") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    game::NpcCombat combat(fs);
    game::NpcActions actions(fs);
    std::mt19937 rng(7);
    const auto thugs = world.find_by_name("thug_outback");
    REQUIRE(thugs.size() == 1);
    const sim::EntityId thug = thugs[0];
    world.fire_input(thug, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    REQUIRE(world.entity(thug)->hates_player());
    // Another man of the map, neither hating the player nor following.
    sim::EntityId man = sim::kNoEntity, other = sim::kNoEntity;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (id == thug || !e || !world.character(id) || !sim::npc_character_class(e->classname()) ||
            e->hates_player() || std::string_view(e->classname()).find("Rat") != std::string_view::npos) {
            continue;
        }
        (man == sim::kNoEntity ? man : other) = id;
        if (other != sim::kNoEntity) {
            break;
        }
    }
    REQUIRE(man != sim::kNoEntity);
    CHECK_FALSE(combat.hates(world, man, thug));
    CHECK(combat.hates(world, thug, player.id()));

    // Possessed by the player: the player its boss (Combat), liked; the
    // thug hates it as a follower of the player, and it hates the thug.
    game::possess(world, combat, man, player.id());
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(man));
    REQUIRE(npc);
    CHECK(npc->follower_boss(world) == player.id());
    CHECK(npc->value("follower_type") == "Combat");
    CHECK_FALSE(combat.hates_player(world, man));
    CHECK(combat.hates(world, man, thug));
    CHECK(combat.hates(world, thug, man));
    CHECK_FALSE(combat.hates(world, man, player.id()));
    if (other != sim::kNoEntity) {
        CHECK_FALSE(combat.hates(world, man, other));
    }
    REQUIRE(combat.armed(world, man)); // Its weapon, or the fists it was given.
    // Struck by the player, it does not turn on them.
    combat.provoke(world, man);
    CHECK_FALSE(combat.fighting(man));

    // Put 150 units in front of the thug, the player far off: they fight.
    world.entity(thug)->set_value("angles", "0 0 0");
    const formats::Vec3 at = world.entity(thug)->position();
    bool placed = false;
    for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f}) {
        const float r = yaw / 57.29578f;
        const formats::Vec3 to{at[0] + 150.0f * std::cos(r), at[1] + 150.0f * std::sin(r), at[2]};
        const sim::Trace clear = world.trace({at[0], at[1], at[2] + 64}, {to[0], to[1], to[2] + 64}, {0, 0, 0},
                                             {0, 0, 0}, sim::contents::Solid, thug);
        if (clear.fraction == 1.0f) {
            world.entity(man)->place(world, to, yaw + 180.0f);
            world.entity(thug)->set_value("angles", "0 " + std::to_string(yaw) + " 0");
            placed = true;
            break;
        }
    }
    REQUIRE(placed);
    int on_man = 0, on_thug = 0, on_player = 0;
    for (int i = 1; i <= 60 * 15; ++i) {
        const float t = i / 60.0f;
        world.advance(1.0 / 60.0);
        for (const game::NpcBlow& b : combat.update(world, actions, player, t, rng)) {
            (b.victim == man ? on_man : b.victim == thug ? on_thug : on_player) += 1;
        }
        actions.update(world, t);
    }
    CHECK(combat.fighting(man));
    CHECK(combat.foe(man) == thug);
    CHECK(combat.fighting(thug));
    CHECK(combat.foe(thug) == man);
    CHECK(on_thug >= 1);
    CHECK(on_man >= 1);
    CHECK(on_player == 0);
}
