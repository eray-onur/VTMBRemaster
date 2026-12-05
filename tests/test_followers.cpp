#include "openbl/game/followers.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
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
