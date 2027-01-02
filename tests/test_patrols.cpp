#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_patrols.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/patrol.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>

using namespace openbl;

namespace {

// The indices a path of four points walks, from its first to its end.
std::vector<int> walked(int type, int repeats) {
    sim::PatrolPath path{type, repeats, sim::PatrolKind::Walk, {10, 11, 12, 13}, -1};
    path.begin();
    std::vector<int> out{path.index};
    while (path.advance() && out.size() < 40) {
        out.push_back(path.index);
    }
    return out;
}

const sim::Npc& npc_of(const sim::World& world, sim::EntityId id) {
    return dynamic_cast<const sim::Npc&>(*world.entity(id));
}

} // namespace

TEST_CASE("Patrols: the setup string, and the order a path is walked in") {
    auto s = sim::parse_patrol_setup("9999 0 FOLLOW_PATROL_PATH_WALK");
    CHECK(s.ok);
    CHECK(s.repeats == 9999);
    CHECK(s.type == 0);
    CHECK(s.kind == sim::PatrolKind::Walk);
    s = sim::parse_patrol_setup("1000 2 Follow_Patrol_Path_Hunt");
    CHECK(s.type == 2);
    CHECK(s.kind == sim::PatrolKind::Hunt);
    CHECK(sim::parse_patrol_setup("0 0 SCHED_TROIKA_FOLLOW_PATROL_PATH").kind == sim::PatrolKind::Run);
    CHECK(sim::parse_patrol_setup("9999,0,FOLLOW_PATROL_PATH_WALK").kind == sim::PatrolKind::Walk);
    s = sim::parse_patrol_setup("0 4 FOLLOW_PATROL_PATH");
    CHECK(s.ok);
    CHECK(s.type == 0);
    REQUIRE(s.warnings.size() == 1);
    CHECK(s.warnings[0] == "Invalid Path Type String");
    CHECK_FALSE(sim::parse_patrol_setup("-1 0 FOLLOW_PATROL_PATH").ok);
    CHECK(sim::parse_patrol_setup("5 0 BOGUS").kind == sim::PatrolKind::None);

    // Forward and round; backward and round; forward then back, the end
    // point heading the way back; backward then forward.
    CHECK(walked(0, 0) == std::vector<int>{0, 1, 2, 3});
    CHECK(walked(0, 1) == std::vector<int>{0, 1, 2, 3, 0, 1, 2, 3});
    CHECK(walked(1, 1) == std::vector<int>{3, 2, 1, 0, 3, 2, 1, 0});
    CHECK(walked(2, 1) == std::vector<int>{0, 1, 2, 3, 3, 2, 1, 0});
    CHECK(walked(2, 2) == std::vector<int>{0, 1, 2, 3, 3, 2, 1, 0, 0, 1, 2, 3});
    CHECK(walked(3, 1) == std::vector<int>{3, 2, 1, 0, 0, 1, 2, 3});
    sim::PatrolPath empty;
    empty.begin();
    CHECK(empty.index == -1);
    CHECK_FALSE(empty.advance());
}

TEST_CASE("Patrols: the NPC inputs build the path from patrol points") {
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "info_node_patrol_point" "hinttype" "10000" "Group" "B1" "origin" "100 0 0" }
{ "classname" "info_node_patrol_point" "hinttype" "10000" "Group" "B2" "origin" "100 100 0" }
{ "classname" "info_node_hint" "hinttype" "800" "Group" "H" "origin" "0 100 0" }
{ "classname" "info_node_hint" "hinttype" "0" "Group" "X" "origin" "0 200 0" }
{ "classname" "info_node_patrol_point" "hinttype" "10000" "Group" "d1" "origin" "50 0 0" }
{ "classname" "info_node_patrol_point" "hinttype" "10000" "Group" "d1" "origin" "60 0 0" }
{ "classname" "npc_VVampire" "targetname" "guy" "origin" "0 0 0" }
{ "classname" "npc_VVampire" "targetname" "other" "origin" "0 50 0" }
)MAP");
    sim::World world(bsp);
    world.start();
    const sim::EntityId guy = world.find_by_name("guy").front(), other = world.find_by_name("other").front();
    const auto send = [&](sim::EntityId id, std::string_view input, std::string_view parameter) {
        return world.fire_input(id, input, parameter, sim::kNoEntity, sim::kNoEntity);
    };
    CHECK_FALSE(npc_of(world, guy).patrol());
    CHECK(send(guy, "SetupPatrolType", "9999 2 FOLLOW_PATROL_PATH_WALK"));
    REQUIRE(npc_of(world, guy).patrol());
    CHECK(npc_of(world, guy).patrol()->points.empty());
    CHECK(npc_of(world, guy).patrol()->index == -1);
    CHECK(send(guy, "FollowPatrolPath", "B1 B2"));
    const sim::PatrolPath& path = *npc_of(world, guy).patrol();
    CHECK(path.points == std::vector<sim::EntityId>{1, 2});
    CHECK(path.index == 0);
    CHECK(path.kind == sim::PatrolKind::Walk);
    CHECK(path.type == 2);
    // One group missing: the whole call is dropped. Names are exact.
    CHECK(send(guy, "FollowPatrolPath", "B1 B9"));
    CHECK(send(guy, "FollowPatrolPath", "b1"));
    CHECK(send(guy, "FollowPatrolPath", "X")); // Not a patrol point's hint type.
    CHECK(npc_of(world, guy).patrol()->points.size() == 2);
    auto& mutable_guy = dynamic_cast<sim::Npc&>(*world.entity(guy));
    const auto warnings = mutable_guy.take_patrol_warnings();
    REQUIRE(warnings.size() == 3);
    CHECK(warnings[0] == "Could not find node with id B9");
    // A hint of type 800 serves too; it is added to the path, which starts again.
    CHECK(send(guy, "FollowPatrolPath", "H"));
    CHECK(npc_of(world, guy).patrol()->points == std::vector<sim::EntityId>{1, 2, 3});
    // Two points of one group: the last made.
    CHECK(send(other, "FollowPatrolPath", "d1"));
    REQUIRE(npc_of(world, other).patrol());
    CHECK(npc_of(world, other).patrol()->points == std::vector<sim::EntityId>{6});
    CHECK(npc_of(world, other).patrol()->kind == sim::PatrolKind::None); // Followed, never set up.
    // Saved and loaded with the NPC.
    formats::KvNode saved;
    world.entity(guy)->save_state(saved);
    CHECK(send(guy, "ClearPatrolPath", ""));
    CHECK_FALSE(npc_of(world, guy).patrol());
    world.entity(guy)->load_state(world, saved);
    REQUIRE(npc_of(world, guy).patrol());
    CHECK(npc_of(world, guy).patrol()->points == std::vector<sim::EntityId>{1, 2, 3});
    CHECK(npc_of(world, guy).patrol()->type == 2);
    CHECK(npc_of(world, guy).patrol()->repeats == 9999);

}

TEST_CASE("Patrols integration: the Santa Monica cop walks his beat") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sm_hub_1");
    session.advance(0.1); // The level script's copPatrol() on map load.
    session.advance(0.1);
    sim::World& world = session.world();
    const sim::EntityId cop = world.find_by_name("patrol_cop").front();
    REQUIRE(npc_of(world, cop).patrol());
    const sim::PatrolPath& path = *npc_of(world, cop).patrol();
    CHECK(path.kind == sim::PatrolKind::Walk);
    CHECK(path.type == 0);
    CHECK(path.points.size() >= 12);
    CHECK(path.index == 0);
    CHECK(world.entity(path.points[0])->value("Group") == "s1");

    game::NpcActions actions(fs);
    const auto graph = game::NavGraph::load(fs, "sm_hub_1");
    REQUIRE(graph);
    game::NpcPatrols patrols;
    patrols.reset(&*graph);
    const formats::Vec3 start = world.entity(cop)->position();
    const formats::Vec3 s1 = world.entity(path.points[0])->position();
    const float distance = std::hypot(s1[0] - start[0], s1[1] - start[1]);
    CHECK(distance == doctest::Approx(159.5f).epsilon(0.02));
    float t = 0.0f;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 0.05f) {
            patrols.update(world, actions, t, 0.05f, {});
            actions.update(world, t);
        }
    };
    // His walk, forward: 53.8 units a second (the move_yaw blend's middle).
    CHECK(actions.ground_speed(world, cop, "ACT_WALK") == doctest::Approx(53.81f).epsilon(0.01));
    run(1.0f);
    CHECK(patrols.driving(cop));
    REQUIRE(actions.playing(cop));
    CHECK(actions.playing(cop)->activity == "ACT_WALK");
    // s1 less its 20 units is 140 away: under 3 seconds; then on to s2.
    run(1.0f);
    CHECK(npc_of(world, cop).patrol()->index == 0);
    run(2.0f);
    CHECK(npc_of(world, cop).patrol()->index == 1);
    const formats::Vec3 at = world.entity(cop)->position();
    CHECK(std::hypot(at[0] - s1[0], at[1] - s1[1]) < 100.0f);
    const auto log = patrols.take_log();
    REQUIRE_FALSE(log.empty());
    CHECK(log.front() == "patrol_cop -> s1");
    // Something else has him: he stops walking and keeps his place; let go, he walks on.
    patrols.update(world, actions, t, 0.05f, [&](sim::EntityId) { return game::NpcOwner::Reacting; });
    CHECK_FALSE(patrols.driving(cop));
    CHECK(npc_of(world, cop).patrol()->index == 1);
    run(6.0f);
    CHECK(npc_of(world, cop).patrol()->index == 2);
    // Cleared mid-way: he stands.
    world.fire_input(cop, "ClearPatrolPath", "", sim::kNoEntity, sim::kNoEntity);
    run(0.2f);
    CHECK_FALSE(patrols.driving(cop));
    CHECK_FALSE(actions.playing(cop));
}

TEST_CASE("Patrols integration: a point no link of the graph leads to is passed over") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    // The net cafe's szlachta at the foot of his drop, sent about the
    // basement by the map: his third point lies under a fallen bed, where
    // his hull does not fit.
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("hw_netcafe_1");
    sim::World& world = session.world();
    const sim::EntityId bob = world.find_by_name("BobInTheRafters").front();
    world.entity(bob)->place(world, {604, 1445, -180}, 12);
    world.fire_input(bob, "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity);
    world.fire_input(bob, "SetupPatrolType", "0 0 FOLLOW_PATROL_PATH", sim::kNoEntity, sim::kNoEntity);
    world.fire_input(bob, "FollowPatrolPath", "a1 a2 a3 a4 a5 a6 a7 a8", sim::kNoEntity, sim::kNoEntity);
    REQUIRE(npc_of(world, bob).patrol());
    REQUIRE(npc_of(world, bob).patrol()->points.size() == 8);
    const formats::Vec3 a8 = world.entity(npc_of(world, bob).patrol()->points[7])->position();
    game::NpcActions actions(fs);
    const auto graph = game::NavGraph::load(fs, "hw_netcafe_1");
    REQUIRE(graph);
    game::NpcPatrols patrols;
    patrols.reset(&*graph);
    for (float t = 0; t < 30 && npc_of(world, bob).patrol(); t += 1.0f / 30.0f) {
        world.advance(1.0 / 30.0);
        patrols.update(world, actions, t, 1.0f / 30.0f, [&](sim::EntityId id) {
            return id == bob ? game::NpcOwner::Patrolling : game::NpcOwner::Scripted;
        });
        actions.update(world, t);
    }
    CHECK_FALSE(npc_of(world, bob).patrol()); // Walked to its end.
    const formats::Vec3 p = world.entity(bob)->position();
    CHECK(std::hypot(p[0] - a8[0], p[1] - a8[1]) < 48.0f);
}
