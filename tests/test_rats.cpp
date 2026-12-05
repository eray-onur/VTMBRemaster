#include "openbl/formats/bsp.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_places.hpp"
#include "openbl/game/rats.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace openbl;

namespace {

float flat(const formats::Vec3& a, const formats::Vec3& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1]);
}

// A rat in the warrens with open floor 150 units ahead of it, and the
// player put there, in its view; with `graph`, one with a node to back
// away to, 512 units from the player.
sim::EntityId rat_facing_player(sim::World& w, sim::Player& player, const game::NavGraph* graph = nullptr) {
    for (const sim::EntityId id : w.find_by_class("npc_VRat")) {
        const sim::Entity* e = w.entity(id);
        if (e->hidden()) {
            continue;
        }
        const formats::Vec3 at = e->position();
        const float yaw = e->yaw() * 3.14159265f / 180.0f;
        const formats::Vec3 to{at[0] + 150.0f * std::cos(yaw), at[1] + 150.0f * std::sin(yaw), at[2] + 4.0f};
        const sim::Trace tr = w.trace({at[0], at[1], at[2] + 8}, {to[0], to[1], to[2] + 8}, {-16, -16, -4}, {16, 16, 4},
                                      sim::contents::Solid, id);
        if (tr.fraction >= 1.0f && player.teleport(w, to) &&
            (!graph || graph->back_away_node(w, id, player.feet(), 512.0f, [](const formats::Vec3&) { return true; }))) {
            return id;
        }
    }
    return sim::kNoEntity;
}

struct Run {
    sim::World& w;
    game::NpcActions& actions;
    game::Rats& rats;
    sim::Player& player;
    std::mt19937 rng{1};
    float t = 0;
    void step(float seconds) {
        for (float s = 0; s < seconds; s += 0.05f) {
            t += 0.05f;
            w.advance(0.05);
            rats.update(w, actions, player, t, 0.05f, rng, {});
            actions.update(w, t);
        }
    }
};

} // namespace

TEST_CASE("Rats: the warrens' graph has the rat hull's links") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto rat = game::NavGraph::load(fs, "hw_warrens_1", sim::kRatHull);
    const auto human = game::NavGraph::load(fs, "hw_warrens_1");
    REQUIRE(rat);
    REQUIRE(human);
    CHECK(rat->size() == human->size());
    CHECK(sim::npc_hull("npc_VRat").maxs[2] == 10.0f);
    CHECK(sim::npc_hull("npc_VHuman").maxs[2] == 72.0f);
}

TEST_CASE("Rats: one that sees the player within 256 units runs to a node far from them") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("hw_warrens_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    game::NpcActions actions(fs);
    game::Rats rats(fs);
    rats.reset("hw_warrens_1");
    REQUIRE(rats.graph());
    const sim::EntityId rat = rat_facing_player(w, player, rats.graph());
    REQUIRE(rat != sim::kNoEntity);
    Run run{w, actions, rats, player};
    run.step(0.5f);
    REQUIRE(rats.doing(rat) == game::Rats::Doing::Evade);
    const formats::Vec3 goal = *rats.evade_goal(rat);
    const float before = flat(w.entity(rat)->position(), player.feet());
    // A node at least twice the detection distance from the player (with
    // the jitter round it, 60 at most toward them, 80 aside).
    CHECK(flat(goal, player.feet()) > 512.0f - 110.0f);
    REQUIRE(actions.playing(rat));
    run.step(2.0f);
    CHECK(flat(w.entity(rat)->position(), player.feet()) > before + 60.0f);
}

TEST_CASE("Rats: a Nosferatu does not frighten them; a shot's impact does, for five seconds") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("hw_warrens_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    player.character()->set("Clan", *sim::clan_number("Nosferatu"));
    game::NpcActions actions(fs);
    game::Rats rats(fs);
    rats.reset("hw_warrens_1");
    const sim::EntityId rat = rat_facing_player(w, player);
    REQUIRE(rat != sim::kNoEntity);
    Run run{w, actions, rats, player};
    run.step(1.0f);
    CHECK(rats.doing(rat) != game::Rats::Doing::Evade);
    // A bullet strikes by it: it runs from the shooter.
    const formats::Vec3 at = w.entity(rat)->position();
    w.perception().make_noise(w, sim::NoiseType::BulletImpact, {at[0] + 20.0f, at[1], at[2] + 8.0f}, player.id());
    run.step(0.3f);
    CHECK(rats.doing(rat) == game::Rats::Doing::Evade);
}

TEST_CASE("Rats: without use_interesting it fidgets; with no graph it runs straight away") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "1000 0 0" }
{ "classname" "npc_VRat" "targetname" "rat" "origin" "0 0 0" "angles" "0 0 0" "use_interesting" "0"
  "model" "models/character/monster/rat/rat.mdl" "stattemplate" "Rat" }
)");
    sim::World w(std::move(bsp));
    w.set_files(&fs);
    w.set_rules(&rules);
    w.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    w.start();
    sim::Player& player = w.spawn_player();
    game::NpcActions actions(fs);
    game::Rats rats(fs);
    rats.reset(std::optional<game::NavGraph>());
    const sim::EntityId rat = w.find_by_name("rat").front();
    Run run{w, actions, rats, player};
    run.step(0.5f);
    CHECK(rats.doing(rat) == game::Rats::Doing::Loiter);
    REQUIRE(actions.playing(rat));
    // No node to back away to: along the line away from the threat.
    std::mt19937 rng(3);
    const auto point = rats.find_evade_point(w, rat, {-100.0f, 0.0f, 0.0f}, 300.0f, rng);
    REQUIRE(point);
    CHECK((*point)[0] == doctest::Approx(300.0f).epsilon(0.01));
    CHECK((*point)[1] == doctest::Approx(0.0f));
}

TEST_CASE("Rats: the Santa Monica sewer's rats go from place to place, and none is stranded") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    const auto graph = game::NavGraph::load(fs, "sm_hub_1");
    const auto rat_graph = game::NavGraph::load(fs, "sm_hub_1", sim::kRatHull);
    REQUIRE(graph);
    REQUIRE(rat_graph);
    game::NpcActions actions(fs);
    float t = 0;
    game::NpcPlaces places(fs);
    places.reset(&*graph, &*rat_graph);
    std::mt19937 rng{1};
    std::map<std::string, int> fails;
    for (int i = 0; i < 20 * 60; ++i) {
        t += 0.05f;
        w.advance(0.05);
        places.update(w, actions, t, 0.05f, rng, [](sim::EntityId) { return game::NpcOwner::Idle; });
        actions.update(w, t);
        for (const std::string& line : places.take_log()) {
            if (line.find("can't reach") != std::string::npos) {
                ++fails[line.substr(0, line.find(' '))];
            }
        }
    }
    // Each step ends on the floor, not a unit into it.
    for (const sim::EntityId id : w.find_by_class("npc_VRat")) {
        const formats::Vec3 at = w.entity(id)->position();
        const sim::NpcHull hull = sim::npc_hull(*w.entity(id));
        CHECK_FALSE(w.trace(at, at, hull.mins, hull.maxs, sim::contents::Solid, id).start_solid);
    }
    // A rat whose walk fails picks again at once: stranded, one failed
    // every other tick for good.
    for (const auto& [who, n] : fails) {
        INFO(who);
        CHECK(n < 10);
    }
}
