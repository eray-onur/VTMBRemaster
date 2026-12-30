#include "openbl/anim/animation.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_places.hpp"
#include "openbl/game/ragdoll.hpp"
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

// The rats and the cat ship no .phy, so nothing made them fall and they went
// on with what they played (the owner's report of 2026-12-30: a rat fed on
// still moving, a cat that never died). A body of their hitboxes does.
TEST_CASE("Rats integration: a dead rat or cat falls over and lies there") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.start();
    const formats::Vec3 at = world.entity(world.find_by_name("thug_2").at(0))->position();
    struct Case {
        const char* model;
        const char* sequence;
        float cycle, lift;
        formats::Vec3 thrown;
        bool stands;
    };
    const Case cases[] = {
        {"rat/rat", "rat_idle", 0, 0, {0, 0, 0}, true},
        {"rat/rat", "rat_run", 0.4f, 0, {0, 0, 0}, true},
        {"rat/rat", "rat_run", 0.7f, 0, {120, 0, 40}, true},
        {"rat/rat", "rat_run", 0.7f, 0, {0, 120, 40}, true},
        // Out of the player's hand (event 4006 of the feed's release).
        {"rat/rat", "rat_feed_victim_tallvictim_front_release", 0.63f, 0, {0, 0, 0}, false},
        {"rat/rat", "rat_feed_victim_shortvictim_back_release", 0.63f, 0, {0, 0, 0}, false},
        {"cat/cat", "cat_idle", 0, 0, {0, 0, 0}, true},
        {"cat/cat", "cat_run", 0.3f, 0, {0, -120, 40}, true},
        {"cat/cat", "cat_walk", 0.6f, 0, {-120, 0, 40}, true},
    };
    for (const Case& c : cases) {
        CAPTURE(c.model);
        CAPTURE(c.sequence);
        const std::string path = std::string("models/character/monster/") + c.model + ".mdl";
        CHECK_FALSE(fs.read(path.substr(0, path.size() - 4) + ".phy"));
        const auto mdl = formats::parse_mdl(*fs.read(path));
        std::size_t s = 0;
        while (s < mdl.sequences.size() && !formats::iequals(mdl.sequences[s].label, c.sequence)) {
            ++s;
        }
        REQUIRE(s < mdl.sequences.size());
        auto pose = formats::mdl_world_transforms(mdl.bones, anim::sample_sequence(mdl, s, c.cycle, {}));
        for (auto& m : pose) {
            for (std::size_t k = 0; k < 3; ++k) {
                m[k][3] += at[k];
            }
        }
        const auto phy = game::hitbox_ragdoll(mdl, pose);
        REQUIRE(phy);
        formats::Vec3 thrown = c.thrown;
        const formats::Vec3 spin = game::topple_spin(mdl, pose, thrown);
        CHECK((spin != formats::Vec3{}) == c.stands);
        auto body = game::Ragdoll::make(mdl, *phy, pose, thrown, spin);
        REQUIRE(body);
        int frames = 0;
        for (; frames < 60 * 8 && !body->asleep(); ++frames) {
            body->step(world, 1.0f / 60.0f);
        }
        CHECK(body->asleep());
        const auto lying = body->pose();
        const auto bone = [&](const char* name) {
            for (std::size_t b = 0; b < mdl.bones.size(); ++b) {
                if (formats::iequals(mdl.bones[b].name, name)) {
                    return b;
                }
            }
            return std::size_t{0};
        };
        const auto &l = lying[bone("Bip01 L Thigh")], &r = lying[bone("Bip01 R Thigh")];
        // Which way its back is: the hips' line from left to right, crossed
        // with the spine's from hips to shoulders.
        const auto &hips = lying[bone("Bip01 Pelvis")], &chest = lying[bone("Bip01 Spine2")];
        const float across[3] = {r[0][3] - l[0][3], r[1][3] - l[1][3], r[2][3] - l[2][3]};
        const float along[3] = {chest[0][3] - hips[0][3], chest[1][3] - hips[1][3], chest[2][3] - hips[2][3]};
        const float back[3] = {across[1] * along[2] - across[2] * along[1], across[2] * along[0] - across[0] * along[2],
                               across[0] * along[1] - across[1] * along[0]};
        const float up = back[2] / std::sqrt(back[0] * back[0] + back[1] * back[1] + back[2] * back[2]);
        float lowest = 1e9f, highest = -1e9f, farthest = 0;
        for (const auto& m : lying) {
            lowest = std::min(lowest, m[2][3] - at[2]);
            highest = std::max(highest, m[2][3] - at[2]);
            farthest = std::max(farthest, std::hypot(m[0][3] - l[0][3], m[1][3] - l[1][3]));
        }
        MESSAGE(std::string(c.sequence) << ": asleep after " << frames << " frames, its back up by " << up
                           << ", bones " << lowest << " to " << highest << " over the floor, reach " << farthest);
        CHECK(up < 0.5f); // On its side, or its back.
        CHECK(lowest > -2.0f);
        CHECK(farthest < 40.0f); // In one piece.
    }
    // A pack of rats in one model is no body: it is held still.
    const auto pack = formats::parse_mdl(*fs.read("models/character/monster/rat/crowd/rat_crowd.mdl"));
    CHECK_FALSE(game::hitbox_ragdoll(pack, formats::mdl_bind_transforms(pack.bones)));
}
