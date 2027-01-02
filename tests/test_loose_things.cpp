#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/cover_hint.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/loose_things.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/physics.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <random>
#include <string>
#include <vector>

using namespace openbl;
using namespace openbl::sim;

namespace {

constexpr float kFrame = 1.0f / 60.0f;

// sp_tutorial_1 with the player, an NPC before them over 200 units of open
// floor, and a crate of `mass` kilograms between them.
struct Scene {
    vfs::GameFileSystem fs;
    Rules rules;
    formats::BspFile bsp;
    std::unique_ptr<World> world;
    Player* player = nullptr;
    EntityId npc = kNoEntity, crate = kNoEntity;
    formats::Vec3 at{}, way{}; // The player's feet; to the NPC.
    UserCommand look;

    Scene(const std::filesystem::path& dir, int mass, const char* model = "models/scenery/trash/barrels/barrela.mdl",
          float far = 200.0f)
        : fs(dir), rules(Rules::load(fs)), bsp(formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"))) {
        world = std::make_unique<World>(bsp);
        world->set_rules(&rules);
        world->set_player_character(Character::from_template(rules, "Player_Brujah", 1));
        world->set_files(&fs);
        crate = world->create({{"classname", "prop_physics"},
                               {"model", model},
                               {"origin", "0 0 0"},
                               {"override_mass", std::to_string(mass)}});
        world->load_prop_collision(fs);
        world->start();
        player = &world->spawn_player();
        world->advance(0.1);
        npc = world->find_by_name("thug_3").at(0);
        world->fire_input(npc, "ScriptUnhide", {}, kNoEntity, kNoEntity);
        for (const char* name : {"thug_3", "thug_2", "sabbat_redshirt_3"}) {
            const formats::Vec3 p = world->entity(world->find_by_name(name).at(0))->position();
            for (int k = 0; k < 24; ++k) {
                const float r = static_cast<float>(k) * 15.0f / 57.29578f;
                const formats::Vec3 up{p[0], p[1], p[2] + 2.0f}, to{p[0] + std::cos(r) * far, p[1] + std::sin(r) * far, p[2] + 2.0f};
                if (world->trace(up, to, {-30, -30, 0}, {30, 30, 72}, contents::Solid | contents::Moveable, npc).fraction < 1.0f ||
                    world->trace(to, {to[0], to[1], to[2] - 20.0f}, kNpcHullMins, kNpcHullMaxs, contents::Solid, npc).fraction >= 1.0f ||
                    !player->teleport(*world, p)) {
                    continue;
                }
                at = p;
                way = {std::cos(r), std::sin(r), 0.0f};
                look.yaw = r * 57.29578f;
                world->entity(npc)->place(*world, {to[0], to[1], p[2]}, look.yaw + 180.0f);
                player->move(*world, look, kFrame);
                return;
            }
        }
    }
    PhysicsProps& physics() { return world->physics(); }
    const PhysicsProps::Body& body() { return *physics().body(crate); }
    // Its middle `along` units from the player, `up` above their feet.
    void put(float along, float up) {
        Entity* e = world->entity(crate);
        e->place(*world, {at[0] + way[0] * along, at[1] + way[1] * along, at[2] + up}, 0.0f);
        physics().sync(*world, crate);
        // (The origin is not the middle.)
        const formats::Vec3 x = body().x;
        const formats::Vec3 o = e->position();
        e->place(*world, {2 * o[0] - x[0], 2 * o[1] - x[1], 2 * o[2] - x[2]}, 0.0f);
        physics().sync(*world, crate);
        physics().wake(crate);
    }
    void step(bool fight = false) {
        if (fight) {
            world->note_combat();
        }
        player->move(*world, look, kFrame);
        world->advance(kFrame);
    }
};

} // namespace

TEST_CASE("Loose things: the numbers agreed") {
    // At full speed: a can, a bin, a barrel, a chair, a crate.
    CHECK(hurled_damage(1, 720, false) == doctest::Approx(5).epsilon(0.1));
    CHECK(hurled_damage(3, 720, false) == doctest::Approx(9).epsilon(0.05));
    CHECK(hurled_damage(7, 454, false) == doctest::Approx(11).epsilon(0.05));
    CHECK(hurled_damage(15, 212, false) == doctest::Approx(11).epsilon(0.05));
    CHECK(hurled_damage(100, 320, false) == doctest::Approx(36).epsilon(0.02));
    CHECK(hurled_damage(300, 1800, false) == 40.0f);
    CHECK(hurled_damage(7, 100, false) == 0.0f); // Rolling up to someone.
    CHECK(hurled_damage(50, 225, true) == doctest::Approx(0.5f * std::sqrt(50.0f * 225.0f) / 5.0f));

    CHECK(hurled_reaction(7.9f, false) == HurledReaction::Flinch);
    CHECK(hurled_reaction(8.0f, false) == HurledReaction::Stagger);
    CHECK(hurled_reaction(20.0f, false) == HurledReaction::Fall);
    CHECK(hurled_reaction(20.0f, true) == HurledReaction::Stagger);

    CHECK(shield_toughness(7, "metal_barrel") == 42.0f);
    CHECK(shield_toughness(20, "Cardboard") == 20.0f);
    CHECK(shield_toughness(20, "wood") == 60.0f);
    CHECK(shield_toughness(20, "") == 60.0f);
    CHECK(shield_toughness(1, "cardboard") == 10.0f);
    CHECK(shield_toughness(100, "metal") == 150.0f);
    CHECK(shield_half("cardboard"));
    CHECK_FALSE(shield_half("wood"));
    CHECK(shield_sized({0, 0, 0}, {5, 20, 24}));
    CHECK_FALSE(shield_sized({0, 0, 0}, {19, 19, 60}));
    CHECK_FALSE(shield_sized({0, 0, 0}, {40, 40, 23}));

    CHECK(landing_loudness(120) == 0);
    CHECK(landing_loudness(220) == 1);
    CHECK(landing_loudness(400) == 2);
}

TEST_CASE("Loose things integration: what is thrown meets someone once, told ahead") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Scene s(*dir, 7, "models/scenery/trash/barrels/barrela.mdl", 140.0f);
    s.put(50.0f, 50.0f);
    REQUIRE(s.physics().grab(*s.world, s.crate, s.body().x));
    for (int i = 0; i < 20; ++i) {
        s.step();
    }
    REQUIRE(s.physics().carried());
    CHECK(s.physics().take_hits().empty());
    s.physics().throw_carried(*s.world);
    std::vector<PhysicsProps::Hit> hits;
    std::vector<PhysicsProps::Incoming> told;
    int told_at = -1, hit_at = -1;
    for (int i = 0; i < 180; ++i) {
        s.step();
        for (const auto& in : s.physics().take_incoming()) {
            told.push_back(in);
            told_at = told_at < 0 ? i : told_at;
        }
        for (const auto& h : s.physics().take_hits()) {
            hits.push_back(h);
            hit_at = hit_at < 0 ? i : hit_at;
        }
    }
    REQUIRE(hits.size() == 1);
    CHECK(hits[0].victim == s.npc);
    CHECK(hits[0].by == s.player->id());
    CHECK(hits[0].mass == 7.0f);
    CHECK(hits[0].speed > 350.0f);
    CHECK_FALSE(hits[0].shoved);
    CHECK(hits[0].way[0] * s.way[0] + hits[0].way[1] * s.way[1] > 0.9f);
    REQUIRE(told.size() == 1);
    CHECK(told[0].victim == s.npc);
    CHECK(told_at < hit_at);
    CHECK(hit_at - told_at <= 20);
}

TEST_CASE("Loose things integration: thrown from before the chest, it goes where the player looks") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Scene s(*dir, 7, "models/scenery/trash/barrels/barrela.mdl", 140.0f);
    s.put(50.0f, 50.0f);
    REQUIRE(s.physics().grab(*s.world, s.crate, s.body().x));
    for (int i = 0; i < 60; ++i) {
        s.step(true);
    }
    REQUIRE(s.physics().shield(*s.world) != PhysicsProps::Shield::None);
    s.physics().throw_carried(*s.world);
    std::vector<PhysicsProps::Hit> hits;
    for (int i = 0; i < 90; ++i) {
        s.step(true);
        for (const auto& h : s.physics().take_hits()) {
            hits.push_back(h);
        }
    }
    REQUIRE(hits.size() == 1);
    CHECK(hits[0].victim == s.npc);
    CHECK(hits[0].speed > 350.0f);
    CHECK(hits[0].at[2] > s.at[2] + 24.0f); // Not along the ground.
}

TEST_CASE("Loose things integration: dodged, it flies on") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Scene s(*dir, 7, "models/scenery/trash/barrels/barrela.mdl", 140.0f);
    s.put(50.0f, 50.0f);
    REQUIRE(s.physics().grab(*s.world, s.crate, s.body().x));
    s.look.pitch = -12; // A little up, to come down past them.
    for (int i = 0; i < 20; ++i) {
        s.step();
    }
    s.physics().throw_carried(*s.world);
    float farthest = 0;
    int told = 0;
    for (int i = 0; i < 120; ++i) {
        s.step();
        for (const auto& in : s.physics().take_incoming()) {
            ++told;
            s.physics().ignore_collisions(in.prop, in.victim, s.world->time() + 1.0);
        }
        farthest = std::max(farthest, (s.body().x[0] - s.at[0]) * s.way[0] + (s.body().x[1] - s.at[1]) * s.way[1]);
    }
    MESSAGE("told " << told << ", got " << farthest << " units");
    CHECK(s.physics().take_hits().empty());
    CHECK(farthest > 150.0f);
}

TEST_CASE("Loose things integration: held in a fight, a barrel is a shield before the chest") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Scene s(*dir, 12);
    s.put(50.0f, 40.0f);
    REQUIRE(s.physics().grab(*s.world, s.crate, s.body().x));
    for (int i = 0; i < 30; ++i) {
        s.step();
    }
    CHECK(s.physics().shield(*s.world) == PhysicsProps::Shield::None); // Nobody fights them.
    CHECK_FALSE(s.physics().slows_carrier());
    for (int i = 0; i < 60; ++i) {
        s.step(true);
    }
    REQUIRE(s.physics().carried());
    REQUIRE(s.physics().shield(*s.world) == PhysicsProps::Shield::Whole);
    CHECK(s.physics().slows_carrier());
    formats::Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (std::size_t i = 0; i < s.body().points.size(); ++i) {
        const formats::Vec3 c = PhysicsProps::corner(s.body(), i);
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], c[k]);
            hi[k] = std::max(hi[k], c[k]);
        }
    }
    const float chest = s.at[2] + 40.0f;
    MESSAGE("held from " << lo[2] - s.at[2] << " to " << hi[2] - s.at[2] << " above their feet");
    CHECK(lo[2] < chest);
    CHECK(hi[2] > chest);
    CHECK(hi[2] < s.player->eye()[2]);
    CHECK(s.physics().shield_faces(*s.world, s.world->entity(s.npc)->position()));
    // The shots at the chest meet it.
    const formats::Vec3 m = s.world->entity(s.npc)->position();
    const Trace t = s.world->trace({m[0], m[1], m[2] + 56.0f}, {s.at[0], s.at[1], chest}, {0, 0, 0}, {0, 0, 0},
                                   contents::Solid | contents::Moveable | contents::LightProps, s.npc);
    CHECK(t.entity == static_cast<std::int32_t>(s.crate));

    SUBCASE("they cannot run with it, only walk") {
        const auto fast = [&](bool fight) {
            float most = 0;
            s.look.forward = -1; // (Room behind is not known: a few steps.)
            for (int i = 0; i < 20; ++i) {
                s.step(fight);
                most = std::max(most, std::hypot(s.player->velocity()[0], s.player->velocity()[1]));
            }
            s.look.forward = 0;
            for (int i = 0; i < 40; ++i) {
                s.step(fight);
            }
            return most;
        };
        const float held = fast(true);
        s.physics().drop(*s.world);
        const float free = fast(true);
        MESSAGE("at most " << held << " with it, " << free << " without");
        CHECK(held < free * 0.8f);
    }
    SUBCASE("used up it is knocked from the hands, and stops nothing taken up again") {
        CHECK_FALSE(s.physics().wear_shield(*s.world, 71.0f, m)); // 12 kg of metal: 72.
        CHECK(s.physics().carried());
        CHECK(s.physics().wear_shield(*s.world, 2.0f, m));
        CHECK_FALSE(s.physics().carried());
        CHECK_FALSE(s.world->entity(s.crate)->removed()); // It has no health to break by.
        CHECK(s.world->acts().criminal == 0);
        for (int i = 0; i < 60; ++i) {
            s.step(true);
        }
        REQUIRE(s.physics().grab(*s.world, s.crate, s.body().x));
        CHECK(s.physics().shield(*s.world) == PhysicsProps::Shield::None);
    }
    SUBCASE("a blast behind it does half") {
        World::Blast blast;
        blast.origin = {s.at[0] + s.way[0] * 90.0f, s.at[1] + s.way[1] * 90.0f, s.at[2] + 40.0f};
        blast.radius = 256;
        blast.dice = 60;
        blast.npcs = blast.breakables = false;
        const auto with = s.world->radius_damage(blast, false);
        s.physics().drop(*s.world);
        const auto without = s.world->radius_damage(blast, false);
        REQUIRE(with);
        REQUIRE(without);
        CHECK(*with < *without * 0.7f);
    }
}

TEST_CASE("Loose things integration: a gunman's shots at a shield wear it, and he goes round it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Scene s(*dir, 25, "models/scenery/trash/barrels/barrela.mdl", 240.0f); // 150 points.
    const EntityId gun = s.npc;
    for (EntityId id = 0; id < s.world->entity_count(); ++id) {
        if (dynamic_cast<const CoverHint*>(s.world->entity(id))) {
            s.world->fire_input(id, "DisableHint", {}, kNoEntity, kNoEntity);
        }
    }
    game::NpcCombat combat(s.fs);
    game::NpcActions actions(s.fs);
    std::mt19937 rng(5);
    REQUIRE(combat.armed(*s.world, gun));
    s.player->character()->set("Strength", 5);
    s.put(50.0f, 40.0f);
    REQUIRE(s.physics().grab(*s.world, s.crate, s.body().x));
    for (int i = 0; i < 40; ++i) {
        s.step(true);
    }
    REQUIRE(s.physics().shield(*s.world) == PhysicsProps::Shield::Whole);
    combat.provoke(*s.world, gun);
    int through = 0, shots = 0;
    float moved = -1;
    for (int i = 1; i <= 60 * 20 && moved < 0; ++i) {
        const float t = static_cast<float>(i) / 60.0f;
        s.step(true);
        for (const game::NpcBlow& b : combat.update(*s.world, actions, *s.player, t, rng)) {
            through += b.attacker == gun && b.victim == kNoEntity;
        }
        shots += static_cast<int>(combat.take_shooters().size());
        for (const std::string& line : combat.take_log()) {
            MESSAGE(t << " s: " << line);
        }
        actions.update(*s.world, t);
        if (combat.moves_for_shot(gun, t)) {
            moved = t;
        }
    }
    MESSAGE(shots << " shots, " << through << " past it, worn " << s.body().worn << ", moves at " << moved << " s");
    CHECK(shots > 0);
    CHECK(s.body().worn > 0.0f);
    CHECK(through <= shots / 2);
    REQUIRE(moved > 0);
    CHECK(moved >= kShieldPatience);
    CHECK(moved < kShieldPatience + 6.0f);
}

TEST_CASE("Loose things integration: running into a crate moves it the same in a fight, and it hurts whom it meets") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    // Somewhere else, no fight; here, one: the same way to the last unit.
    std::vector<formats::Vec3> quiet, fight;
    std::vector<PhysicsProps::Hit> quiet_hits, hits;
    for (const bool fighting : {false, true}) {
        Scene s(*dir, 30);
        s.put(60.0f, 24.0f);
        for (int i = 0; i < 90; ++i) {
            s.step(); // It comes to rest.
        }
        s.look.forward = 1;
        for (int i = 0; i < 90; ++i) {
            s.step(fighting);
            (fighting ? fight : quiet).push_back({s.body().x[0], s.body().x[1], s.body().x[2]});
            for (const auto& h : s.physics().take_hits()) {
                (fighting ? hits : quiet_hits).push_back(h);
            }
        }
    }
    CHECK(quiet_hits.empty());
    REQUIRE(quiet.size() == fight.size());
    float apart = 0;
    for (std::size_t i = 0; i < quiet.size(); ++i) {
        for (int k = 0; k < 3; ++k) {
            apart = std::max(apart, std::abs(quiet[i][k] - fight[i][k]));
        }
    }
    CHECK(apart == 0.0f);
    const float went = std::hypot(quiet.back()[0] - quiet.front()[0], quiet.back()[1] - quiet.front()[1]);
    MESSAGE("pushed " << went << " units, " << hits.size() << " hit");
    CHECK(went > 60.0f);
    REQUIRE_FALSE(hits.empty());
    CHECK(hits[0].shoved);
    CHECK(hurled_damage(hits[0].mass, hits[0].speed, true) > 4.0f);
}

TEST_CASE("Loose things integration: a melee blow sends a crate forward, but nothing the rules leave out") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    for (const int mass : {5, 30, 120}) {
        CAPTURE(mass);
        Scene s(*dir, mass);
        s.put(60.0f, 24.0f);
        for (int i = 0; i < 90; ++i) {
            s.step();
        }
        const formats::Vec3 was{s.body().x[0], s.body().x[1], s.body().x[2]};
        s.physics().shove_by_blow(*s.world, s.crate, s.player->id(), s.way, 1);
        std::vector<PhysicsProps::Hit> hits;
        for (int i = 0; i < 90; ++i) {
            s.step(true);
            for (const auto& h : s.physics().take_hits()) {
                hits.push_back(h);
            }
        }
        const float went = (s.body().x[0] - was[0]) * s.way[0] + (s.body().x[1] - was[1]) * s.way[1];
        MESSAGE(mass << " kg went " << went << " units, " << hits.size() << " hit");
        CHECK((went > 20.0f) == (mass == 30));
    }
    Scene s(*dir, 30);
    s.put(60.0f, 24.0f);
    s.physics().set_frozen(s.crate, true); // Held in place by the map.
    s.physics().shove_by_blow(*s.world, s.crate, s.player->id(), s.way, 5);
    CHECK(s.body().v[0] == 0.0f);
}

TEST_CASE("Loose things integration: a body thrown into a crate knocks it along, and nobody is hurt by it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    for (const int mass : {5, 30, 120}) {
        CAPTURE(mass);
        Scene s(*dir, mass);
        s.put(60.0f, 24.0f);
        for (int i = 0; i < 90; ++i) {
            s.step();
        }
        const formats::Vec3 was{s.body().x[0], s.body().x[1], s.body().x[2]};
        s.physics().knock_by_body(s.crate, s.way, 400.0f);
        bool hurt = false;
        for (int i = 0; i < 90; ++i) {
            s.step(true);
            hurt = hurt || !s.physics().take_hits().empty();
        }
        const float went = (s.body().x[0] - was[0]) * s.way[0] + (s.body().x[1] - was[1]) * s.way[1];
        MESSAGE(mass << " kg went " << went << " units");
        CHECK((went > 20.0f) == (mass != 120)); // Too heavy to go.
        CHECK_FALSE(hurt);
    }
}

TEST_CASE("Loose things integration: how loud one lands is by how hard") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Scene s(*dir, 7);
    const auto heard = [&](float drop) {
        s.put(60.0f, 24.0f + drop);
        REQUIRE(s.physics().grab(*s.world, s.crate, s.body().x));
        s.physics().drop(*s.world); // (The player let go of it.)
        std::optional<NoiseType> first;
        s.world->perception(); // Each noise is there until it is listened to.
        for (int i = 0; i < 90 && !first; ++i) {
            s.step();
            for (const auto& n : s.world->perception().noises()) {
                if (n.type == NoiseType::PhysicsSoft || n.type == NoiseType::PhysicsMedium || n.type == NoiseType::PhysicsLoud) {
                    first = n.type;
                }
            }
        }
        for (int i = 0; i < 120; ++i) {
            s.step();
        }
        return first;
    };
    const auto low = heard(12.0f), high = heard(40.0f);
    REQUIRE(low);
    REQUIRE(high);
    CHECK(*low == NoiseType::PhysicsSoft);
    CHECK(*high == NoiseType::PhysicsMedium);
}
