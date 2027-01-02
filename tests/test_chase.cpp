#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <map>
#include <random>

using namespace openbl;

// A player who is somewhere else every 15 seconds, 250 to 700 units from
// one of the map's fighters, by a way the graph has; and the fighters after
// them, at 30 frames a second. For how long any of them
// ran on the spot after the first three seconds of it: within 24 units,
// away from the player, a run or a walk playing.
static float runs_on_the_spot(const vfs::GameFileSystem& fs, const char* map, const char* classname, unsigned seed,
                            float seconds) {
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start(map);
    sim::World& world = session.world();
    REQUIRE(world.player());
    sim::Player& player = *world.player();
    player.unkillable = true;
    world.advance(0.1);
    const auto graph = game::NavGraph::load(fs, map);
    REQUIRE(graph);
    game::NpcCombat combat(fs);
    combat.reset(game::NavGraph::load(fs, map));
    game::NpcActions actions(fs);
    std::mt19937 rng(seed);
    const auto fighters = world.find_by_class(classname);
    REQUIRE(!fighters.empty());
    struct Stay {
        formats::Vec3 at{};
        float since = 0;
    };
    std::map<sim::EntityId, Stay> stays;
    const float dt = 1.0f / 30.0f;
    float held = 0;
    float next = 0;
    for (float time = 1; time < 1 + seconds; time += dt) {
        for (int tries = 0; time >= next && tries < 400; ++tries) {
            const sim::EntityId id = fighters[rng() % fighters.size()];
            const formats::Vec3 node = graph->nodes()[rng() % graph->nodes().size()];
            const sim::Entity* e = world.entity(id);
            if (!e || e->removed() || e->hidden()) {
                continue;
            }
            const formats::Vec3 p = e->position();
            const float d = std::hypot(node[0] - p[0], node[1] - p[1]);
            if (d < 250 || d > 700 || std::abs(node[2] - p[2]) > 120 || graph->path(world, id, p, node).empty() ||
                !player.teleport(world, {node[0], node[1], node[2] - 15})) {
                continue;
            }
            next = time + 15.0f;
            for (auto& [who, stay] : stays) {
                stay.since = time;
            }
        }
        world.advance(dt);
        player.move(world, {}, dt);
        combat.update(world, actions, player, time, rng);
        actions.update(world, time);
        const formats::Vec3 feet = player.feet();
        for (const sim::EntityId id : fighters) {
            const sim::Entity* e = world.entity(id);
            if (!e || e->removed() || e->hidden()) {
                continue;
            }
            Stay& stay = stays[id];
            const formats::Vec3 p = e->position();
            const auto* playing = actions.playing(id);
            if (!combat.fighting(id) || !playing || (playing->activity.find("ACT_RUN") == std::string::npos &&
                                                       playing->activity.find("ACT_WALK") == std::string::npos) ||
                std::hypot(p[0] - stay.at[0], p[1] - stay.at[1]) > 24 ||
                std::hypot(p[0] - feet[0], p[1] - feet[1]) < 330) {
                stay = {p, time};
            } else if (time - stay.since > 3) {
                held += dt;
            }
        }
    }
    return held;
}

TEST_CASE("Chase integration: fighters who run after the player get on, at 30 frames a second and among friends") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    // Before 2027-01-02 a run's step went over a node and back for ever, and
    // two who met stepped aside before each other and slid back for ever.
    const vfs::GameFileSystem fs(*dir);
    // (2.9 s in the warehouse and 2.2 s in the museum then.)
    CHECK(runs_on_the_spot(fs, "sm_warehouse_1", "npc_VHumanCombatant", 2, 90) < 0.5f);
    CHECK(runs_on_the_spot(fs, "la_museum_1", "npc_VHumanCombatant", 3, 90) < 1.0f);
}

TEST_CASE("Chase integration: an NPC the map stands inside the floor walks out of it: hw_warrens_4's Nosferatu") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("hw_warrens_4");
    sim::World& world = session.world();
    world.advance(0.1);
    const auto found = world.find_by_name("scene_nos");
    REQUIRE(!found.empty());
    sim::Entity& e = *world.entity(found.front());
    const formats::Vec3 from = e.position();
    for (int i = 0; i < 60; ++i) { // Towards the creature he is to fight, 1,070 units west.
        game::npc_step(world, e, -3.0f, 0.0f);
    }
    CHECK(e.position()[0] < from[0] - 120.0f);
    CHECK(std::abs(e.position()[2] - from[2]) < 40.0f);
}
