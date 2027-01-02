#include "openbl/formats/bsp.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/phy.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/ragdoll.hpp"
#include "openbl/game/session.hpp"
#include "openbl/game/tzimisce.hpp"
#include "openbl/game/tzimisce_headclaw.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <vector>

using namespace openbl;
using game::Tzimisce;

TEST_CASE("Tzimisce: the melee's choice of run, walk or swing; the pounce's distances") {
    using S = Tzimisce::Sched;
    // An attack it can make now: swung where it stands, whatever else.
    CHECK(Tzimisce::melee_choice(true, true, 500.0f, 0) == S::Swing);
    // A walk's time up: the run.
    CHECK(Tzimisce::melee_choice(false, true, 50.0f, 99) == S::MeleeAttack1);
    // Beyond 400 units, the run seven times in ten.
    CHECK(Tzimisce::melee_choice(false, false, 401.0f, 69) == S::MeleeAttack1);
    CHECK(Tzimisce::melee_choice(false, false, 401.0f, 70) == S::MeleeAttack1Walk);
    // Beyond 200, four in ten.
    CHECK(Tzimisce::melee_choice(false, false, 300.0f, 39) == S::MeleeAttack1);
    CHECK(Tzimisce::melee_choice(false, false, 300.0f, 40) == S::MeleeAttack1Walk);
    // Nearer, always the walk.
    CHECK(Tzimisce::melee_choice(false, false, 200.0f, 0) == S::MeleeAttack1Walk);

    // 200 to 600 units, in three dimensions.
    CHECK(Tzimisce::pounce_distance({0, 0, 0}, {200, 0, 0}));
    CHECK(Tzimisce::pounce_distance({0, 0, 0}, {0, 600, 0}));
    CHECK(!Tzimisce::pounce_distance({0, 0, 0}, {199, 0, 0}));
    CHECK(!Tzimisce::pounce_distance({0, 0, 0}, {600, 0, 10}));
    CHECK(Tzimisce::pounce_distance({0, 0, 0}, {150, 0, 150}));

    // The throw: 0.007 times the distance squared (300 units: 630), and
    // 0.0008 times it more upward (72); at most 1000.
    const formats::Vec3 v = Tzimisce::throw_velocity({0, 0, 0}, {300, 0, 0}, 0.0f);
    CHECK(v[0] == doctest::Approx(630.0f));
    CHECK(v[1] == doctest::Approx(0.0f));
    CHECK(v[2] == doctest::Approx(72.0f));
    const formats::Vec3 far = Tzimisce::throw_velocity({0, 0, 0}, {400, 0, 0}, 0.0f);
    CHECK(far[0] == doctest::Approx(1000.0f));
    CHECK(far[2] == doctest::Approx(128.0f));
    // No more than 20 degrees off its facing: the player square to its left,
    // the body thrown 20 degrees left.
    const formats::Vec3 side = Tzimisce::throw_velocity({0, 0, 0}, {0, 300, 0}, 0.0f);
    CHECK(std::atan2(side[1], side[0]) * 57.29577951308232f == doctest::Approx(20.0f));
    CHECK(std::hypot(side[0], side[1]) == doctest::Approx(630.0f));
}

// A body carried (the phys_animlink of PickupBody, 0x103bef20): held by a
// forearm where the hand is, the rest hanging from it, in one piece; thrown,
// all of it moving at the throw's velocity.
TEST_CASE("Tzimisce integration: a ragdoll held by a bone, then thrown") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/hw_warrens_3.bsp"));
    sim::World world(bsp);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    sim::EntityId id = sim::kNoEntity;
    for (sim::EntityId i = 0; i < world.entity_count() && id == sim::kNoEntity; ++i) {
        const sim::Entity* e = world.entity(i);
        if (e && e->classname() == "prop_ragdoll" &&
            e->value("model").find("sg_corpse_full") != std::string_view::npos) {
            id = i;
        }
    }
    REQUIRE(id != sim::kNoEntity);
    const sim::Entity& e = *world.entity(id);
    const std::string model = formats::normalize_game_path(std::string(e.value("model")));
    std::string phy_path = model;
    phy_path.replace(phy_path.size() - 4, 4, ".phy");
    const auto mdl = formats::parse_mdl(*fs.read(model));
    const auto phy = formats::parse_phy(*fs.read(phy_path));
    formats::Vec3 angles{};
    std::sscanf(std::string(e.value("angles")).c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
    auto ragdoll =
        game::Ragdoll::make(mdl, phy, game::Ragdoll::placed_pose(mdl, e.origin(), angles), {0, 0, 0});
    REQUIRE(ragdoll);
    for (int i = 0; i < 60 * 8 && !ragdoll->asleep(); ++i) {
        ragdoll->step(world, 1.0f / 60.0f, id);
    }
    REQUIRE(ragdoll->asleep());
    // Its four grab bones each have a body of their own.
    for (const char* bone : Tzimisce::kGrabBones) {
        CAPTURE(bone);
        CHECK(ragdoll->bone_origin(bone));
    }
    CHECK(!ragdoll->bone_origin("Bip01 Nothing"));
    CHECK(!ragdoll->hold("Bip01 Nothing", {0, 0, 0}));

    // Lifted by its right forearm 60 units over a second, then held there.
    const formats::Vec3 from = *ragdoll->bone_origin("Bip01 R Forearm");
    const formats::Vec3 to{from[0], from[1], from[2] + 60.0f};
    for (int i = 1; i <= 90; ++i) {
        const float k = std::min(i / 60.0f, 1.0f);
        REQUIRE(ragdoll->hold("Bip01 R Forearm", {from[0], from[1], from[2] + 60.0f * k}));
        ragdoll->step(world, 1.0f / 60.0f, id);
    }
    CHECK(ragdoll->held());
    CHECK(!ragdoll->asleep());
    const formats::Vec3 now = *ragdoll->bone_origin("Bip01 R Forearm");
    CHECK(std::hypot(now[0] - to[0], now[1] - to[1], now[2] - to[2]) < 1.0f);
    const auto pose = ragdoll->pose();
    const auto bind = formats::mdl_bind_transforms(mdl.bones);
    int stretched = 0;
    for (std::size_t b = 0; b < pose.size(); ++b) {
        if (const std::int32_t p = mdl.bones[b].parent; p >= 0) {
            const auto length = [&](const std::vector<formats::MdlMatrix>& m) {
                const auto& a = m[b];
                const auto& q = m[static_cast<std::size_t>(p)];
                return std::hypot(a[0][3] - q[0][3], a[1][3] - q[1][3], a[2][3] - q[2][3]);
            };
            stretched += length(pose) > length(bind) + 2.0f ? 1 : 0;
        }
    }
    CHECK(stretched == 0);

    // Thrown: let go, every body on its way.
    const formats::Vec3 c = ragdoll->centre();
    ragdoll->launch({400.0f, 0.0f, 100.0f});
    CHECK(!ragdoll->held());
    for (int i = 0; i < 15; ++i) {
        ragdoll->step(world, 1.0f / 60.0f, id);
    }
    CHECK(ragdoll->centre()[0] > c[0] + 50.0f);
}

namespace {

struct Warrens {
    vfs::GameFileSystem fs;
    sim::Rules rules;
    formats::BspFile bsp;
    sim::World world;
    std::vector<sim::EntityId> creations;

    explicit Warrens(const std::filesystem::path& dir)
        : fs(dir), rules(sim::Rules::load(fs)), bsp(formats::parse_bsp(*fs.read("maps/hw_warrens_4.bsp"))),
          world(bsp) {
        world.set_rules(&rules);
        world.set_files(&fs);
        world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
            const sim::Entity* e = world.entity(id);
            if (e && !e->removed() && sim::tzimisce_creation_class(e->classname())) {
                creations.push_back(id);
            }
        }
    }
};

} // namespace

TEST_CASE("Tzimisce integration: a player who stands against a wall can be got at") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    // The first creation's room in hw_warrens_3: its box is 70 units wide,
    // and there is no room for it where a player stands by a wall.
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("hw_warrens_3");
    sim::World& w = session.world();
    w.advance(0.1);
    const sim::EntityId id = w.find_by_name("tzimisce").front();
    w.fire_input(id, "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity);
    const auto graph = game::NavGraph::load(fs, "hw_warrens_3");
    REQUIRE(graph);
    const formats::Vec3 from{1267.0f, 2916.0f, -729.0f};
    w.entity(id)->place(w, from, 0.0f);
    sim::Player& player = *w.player();
    int walls = 0, before = 0, now = 0;
    for (float y = 2400.0f; y <= 3080.0f; y += 40.0f) {
        for (float x = 560.0f; x <= 1560.0f; x += 40.0f) {
            if (!player.teleport(w, {x, y, -724.0f}) || std::abs(player.feet()[0] - x) > 4.0f) {
                continue;
            }
            const formats::Vec3 at = player.feet(), room = game::Tzimisce::room_near(w, id, at);
            if (room == at) {
                continue; // It fits there itself.
            }
            ++walls;
            before += game::NavGraph::clear(w, id, from, at) || !graph->path(w, id, from, at).empty();
            now += game::NavGraph::clear(w, id, from, room) || !graph->path(w, id, from, room).empty();
        }
    }
    MESSAGE(walls << " places by the walls, a way to " << before << " of them, near them to " << now);
    CHECK(walls > 20);
    CHECK(before * 2 < walls);
    CHECK(now * 10 > walls * 9);
}

TEST_CASE("Tzimisce integration: the spider chick's sentences; its steps shake the screen, its swishes") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Warrens m(*dir);
    REQUIRE(m.creations.size() == 6);
    const sim::EntityId id = m.creations.front();
    // Its hull (TZIMISCE1_HULL) and its template's kit.
    const sim::NpcHull hull = sim::npc_hull(*m.world.entity(id));
    CHECK(hull.maxs[0] == 35.0f);
    CHECK(hull.maxs[2] == 100.0f);
    CHECK(m.world.entity(id)->value("player_reaction") == "D_HT 10");

    // scripts/sentences.txt, by group: SPI_DIES0 and SPI_DIES1.
    const auto& groups = m.world.sentence_groups();
    REQUIRE(groups.count("SPI_DIES") == 1);
    CHECK(groups.at("SPI_DIES").size() == 2);
    CHECK(groups.count("spi_take_damage") == 1); // (By any case.)
    const auto own = [&] {
        std::vector<std::string> out;
        for (const auto& [sid, s] : m.world.sounds()) {
            if (s.source == id) {
                out.push_back(s.path);
            }
        }
        return out;
    };
    CHECK(sim::play_sentence(m.world, id, "SPI_AGGRO", Tzimisce::kVoiceVolume, Tzimisce::kVoiceLevel) != 0);
    REQUIRE(own().size() == 1);
    CHECK(own()[0].find("spiderchick/Scream") != std::string::npos);
    CHECK(sim::play_sentence(m.world, id, "SPI_NOTHING", 1.0f, 65) == 0);

    // A step (2050 or 2051): the screen shakes within 1024 units, and one of
    // its six steps.
    m.world.take_shakes();
    sim::play_npc_footstep(m.world, id, 2051);
    const auto shakes = m.world.take_shakes();
    REQUIRE(shakes.size() == 1);
    CHECK(shakes[0].amplitude == 2.0f);
    CHECK(shakes[0].radius == 1024.0f);
    bool step = false;
    for (const std::string& path : own()) {
        step = step || path.find("spi_footstep_indiv_") != std::string::npos;
    }
    CHECK(step);
}

TEST_CASE(
    "Tzimisce integration: a hw_warrens_4 creation comes at the player, claws, pounces from afar, and dies") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Warrens m(*dir);
    sim::World& world = m.world;
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);
    REQUIRE(m.creations.size() == 6);

    // The creation with the longest clear run ahead of it.
    constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                   sim::contents::Moveable | sim::contents::MonsterClip;
    sim::EntityId id = sim::kNoEntity;
    float best = 0.0f, yaw = 0.0f;
    for (const sim::EntityId c : m.creations) {
        const sim::Entity* e = world.entity(c);
        const float y = e->yaw() / 57.29577951308232f;
        const formats::Vec3 from{e->position()[0], e->position()[1], e->position()[2] + 4.0f};
        const formats::Vec3 to{from[0] + std::cos(y) * 700.0f, from[1] + std::sin(y) * 700.0f, from[2]};
        const sim::Trace t = world.trace(from, to, {-35, -35, 0}, {35, 35, 100}, kMask, c);
        if (!t.start_solid && t.fraction * 700.0f > best) {
            best = t.fraction * 700.0f;
            id = c;
            yaw = y;
        }
    }
    REQUIRE(id != sim::kNoEntity);
    CAPTURE(best);
    REQUIRE(best >= 450.0f);
    const formats::Vec3 home = world.entity(id)->position();
    const auto ahead = [&](float d) {
        return formats::Vec3{home[0] + std::cos(yaw) * d, home[1] + std::sin(yaw) * d, home[2] + 2.0f};
    };

    game::NpcActions actions(m.fs);
    Tzimisce tz(m.fs);
    tz.reset("hw_warrens_4");
    REQUIRE(tz.graph());
    std::mt19937 rng(5);
    float t = 1.0f;
    std::vector<std::string> log;
    int blows = 0;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            for (const game::NpcBlow& b : tz.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr)) {
                if (b.attacker == id && b.attack) {
                    ++blows;
                }
            }
            actions.update(world, t);
            for (std::string& line : tz.take_log()) {
                log.push_back(std::move(line));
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

    // Near, in front of it: it takes the player for its enemy, comes at
    // them and claws them (its claws' dice, item_w_tzimisce_melee).
    REQUIRE(player.teleport(world, ahead(150.0f)));
    player.move(world, {}, 1.0f / 60.0f);
    run(8.0f);
    INFO(all());
    CHECK(said("sees the player") >= 1);
    CHECK(tz.state(id) == Tzimisce::State::Combat);
    CHECK(tz.fighting(id));
    CHECK(tz.driving(id));
    CHECK(said("attacks from") >= 1);
    CHECK(blows >= 1);
    REQUIRE(tz.weapon());
    CHECK(tz.weapon_item() == "item_w_tzimisce_melee");

    // Farther than it reaches, with nothing between: it pounces.
    for (int i = 0; i < 4 && said("pounces") == 0; ++i) {
        const formats::Vec3 at = world.entity(id)->position();
        const float back = std::hypot(at[0] - home[0], at[1] - home[1]);
        REQUIRE(player.teleport(world, ahead(std::min(back + 420.0f, best))));
        player.move(world, {}, 1.0f / 60.0f);
        run(6.0f);
    }
    CHECK(said("pounces") >= 1);

    // Its death: its voice's last, and nothing more of its own.
    world.hurt_npc(id, 10000.0f, 0, player.id());
    run(0.5f);
    CHECK(said("dies") == 1);
    CHECK(!tz.driving(id));
    CHECK(!tz.fighting_anyone());
}

TEST_CASE(
    "Tzimisce integration: a creation fetches a body between it and the player, and throws it at them") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Warrens m(*dir);
    sim::World& world = m.world;
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);
    REQUIRE(m.creations.size() == 6);

    // The creation with the longest clear run ahead of it.
    constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                   sim::contents::Moveable | sim::contents::MonsterClip;
    sim::EntityId id = sim::kNoEntity;
    float best = 0.0f, yaw = 0.0f;
    for (const sim::EntityId c : m.creations) {
        const sim::Entity* e = world.entity(c);
        const float y = e->yaw() / 57.29577951308232f;
        const formats::Vec3 from{e->position()[0], e->position()[1], e->position()[2] + 4.0f};
        const formats::Vec3 to{from[0] + std::cos(y) * 700.0f, from[1] + std::sin(y) * 700.0f, from[2]};
        const sim::Trace t = world.trace(from, to, {-35, -35, 0}, {35, 35, 100}, kMask, c);
        if (!t.start_solid && t.fraction * 700.0f > best) {
            best = t.fraction * 700.0f;
            id = c;
            yaw = y;
        }
    }
    REQUIRE(id != sim::kNoEntity);
    REQUIRE(best >= 450.0f);
    const formats::Vec3 home = world.entity(id)->position();
    const auto ahead = [&](float d) {
        return formats::Vec3{home[0] + std::cos(yaw) * d, home[1] + std::sin(yaw) * d, home[2] + 2.0f};
    };

    game::NpcActions actions(m.fs);
    Tzimisce tz(m.fs);
    tz.reset("hw_warrens_4");
    std::mt19937 rng(3);
    float t = 1.0f;
    std::vector<std::string> log;
    std::vector<Tzimisce::BodyEvent> events;
    // A body lying 100 units ahead of it (the program's prop_ragdolls; here
    // one of no ragdoll, its grab bones about it), carried with the hand.
    constexpr sim::EntityId kBody = 100000;
    Tzimisce::Body body;
    body.id = kBody;
    body.origin = ahead(100.0f);
    body.resting = true;
    for (int i = 0; i < 4; ++i) {
        const float s = i % 2 == 0 ? -1.0f : 1.0f;
        body.grab[static_cast<std::size_t>(i)] =
            formats::Vec3{body.origin[0] - std::sin(yaw) * 10.0f * s,
                          body.origin[1] + std::cos(yaw) * 10.0f * s, body.origin[2]};
    }
    bool thrown = false;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            if (tz.carrying(id)) {
                body.origin = world.entity(id)->position();
                body.resting = false;
            }
            if (!thrown) {
                tz.set_bodies({body});
            } else {
                tz.set_bodies({});
            }
            tz.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
            actions.update(world, t);
            for (const Tzimisce::BodyEvent& ev : tz.take_body_events()) {
                thrown = thrown || ev.kind == Tzimisce::BodyEvent::Kind::Throw;
                events.push_back(ev);
            }
            for (std::string& line : tz.take_log()) {
                log.push_back(std::move(line));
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

    // The player too far for its claws, the body on its way to them: it
    // goes for the body, picks it up, and throws it at them.
    REQUIRE(player.teleport(world, ahead(450.0f)));
    player.move(world, {}, 1.0f / 60.0f);
    for (int i = 0; i < 20 && !thrown; ++i) {
        run(1.0f);
    }
    INFO(all());
    CHECK(said("goes for a body") >= 1);
    CHECK(said("picks up a body") == 1);
    REQUIRE(thrown);
    const Tzimisce::BodyEvent& ev =
        *std::find_if(events.begin(), events.end(), [](const Tzimisce::BodyEvent& e) {
            return e.kind == Tzimisce::BodyEvent::Kind::Throw;
        });
    CHECK(ev.body == kBody);
    // At the player, ahead of it, and upward.
    CHECK(ev.velocity[0] * std::cos(yaw) + ev.velocity[1] * std::sin(yaw) > 300.0f);
    CHECK(ev.velocity[2] > 0.0f);
    CHECK(!tz.carrying(id));

    // Its death removes the ragdolls within 150 units, no farther.
    Tzimisce::Body near = body, far = body;
    near.id = kBody + 1;
    near.origin = world.entity(id)->position();
    far.id = kBody + 2;
    far.origin = {near.origin[0] + 300.0f, near.origin[1], near.origin[2]};
    events.clear();
    tz.set_bodies({near, far});
    world.hurt_npc(id, 10000.0f, 0, player.id());
    tz.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
    const auto removed = tz.take_body_events();
    REQUIRE(removed.size() == 1);
    CHECK(removed[0].kind == Tzimisce::BodyEvent::Kind::Remove);
    CHECK(removed[0].body == kBody + 1);
}

// The second creation (npc_VTzimisceHeadClaw, docs/scripting/tzimisce.md#the-second-creation).
TEST_CASE("Tzimisce: the second creation's choice with its head out") {
    using H = game::TzimisceHeadClaw;
    using S = H::Sched;
    // Holding its place in the melee: the claw.
    CHECK(H::ranged_choice(true, 500.0f, false, false, 99, true) == S::SwitchToMelee);
    // Within 100 units, a place to be had: the claw; none: within 150, the
    // claw and up to the player a quarter of the time, else a shot.
    CHECK(H::ranged_choice(false, 90.0f, false, false, 99, true) == S::SwitchToMelee);
    CHECK(H::ranged_choice(false, 90.0f, false, false, 0, false) == S::RangeAttack);
    CHECK(H::ranged_choice(false, 140.0f, false, false, 24, true) == S::AdvanceForMelee);
    CHECK(H::ranged_choice(false, 140.0f, false, false, 25, true) == S::RangeAttack);
    // ... that is, when the step back's test fails (its own roll, 75 or
    // more): it passes for a model without ACT_WALKB, and its step back's
    // shot is the shot.
    CHECK(H::ranged_choice(false, 140.0f, false, false, 0, true, false, false, 74) == S::RangeAttack);
    CHECK(H::ranged_choice(false, 140.0f, false, false, 0, true, false, false, 75) == S::AdvanceForMelee);
    // Waiting for its next shot: it backs away when the test passes; else
    // the claw if a place is to be had (no roll), else it runs away.
    CHECK(H::ranged_choice(false, 140.0f, false, false, 99, true, false, true, 74) == S::BackAway);
    CHECK(H::ranged_choice(false, 140.0f, false, false, 99, true, false, true, 75) == S::AdvanceForMelee);
    CHECK(H::ranged_choice(false, 140.0f, false, false, 0, false, false, true, 75) == S::RunAway);
    CHECK(H::ranged_choice(false, 500.0f, false, false, 0, false, false, true, 0) == S::RangeAttack);
    // Unseen: after the player (the nearness unknown), out of reach too, a wait.
    CHECK(H::ranged_choice(false, 90.0f, true, false, 0, true) == S::ChaseLkp);
    CHECK(H::ranged_choice(false, 500.0f, true, true, 0, true) == S::WaitForOccluded);
    // Beyond the head's 1024 units, after them; between, the shot.
    CHECK(H::ranged_choice(false, 1100.0f, false, false, 0, true) == S::ChaseEnemy);
    CHECK(H::ranged_choice(false, 500.0f, false, false, 0, true) == S::RangeAttack);
    // Its shots spent: after the melee's two, the fake reload before the rest.
    CHECK(H::ranged_choice(true, 500.0f, false, false, 99, true, true) == S::SwitchToMelee);
    CHECK(H::ranged_choice(false, 90.0f, false, false, 99, true, true) == S::SwitchToMelee);
    CHECK(H::ranged_choice(false, 90.0f, false, false, 0, false, true) == S::FakeReload);
    CHECK(H::ranged_choice(false, 140.0f, false, false, 0, true, true) == S::FakeReload);
    CHECK(H::ranged_choice(false, 500.0f, true, true, 0, true, true) == S::FakeReload);
    CHECK(H::ranged_choice(false, 1100.0f, false, false, 0, true, true) == S::FakeReload);
    CHECK(H::ranged_choice(false, 500.0f, false, false, 0, true, true) == S::FakeReload);
}

// hw_warrens_4's second creation with the longest clear run ahead of it
// (its yaw, radians), the others gone.
struct Lane {
    sim::EntityId id = sim::kNoEntity;
    float length = 0.0f, yaw = 0.0f;
};

Lane longest_lane(sim::World& world) {
    std::vector<sim::EntityId> claws;
    for (sim::EntityId i = 0; i < world.entity_count(); ++i) {
        const sim::Entity* e = world.entity(i);
        if (e && !e->removed() && sim::tzimisce_headclaw_class(e->classname())) {
            claws.push_back(i);
        }
    }
    REQUIRE(claws.size() == 4);
    constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                   sim::contents::Moveable | sim::contents::MonsterClip;
    Lane lane;
    for (const sim::EntityId c : claws) {
        const sim::Entity* e = world.entity(c);
        const float y = e->yaw() / 57.29577951308232f;
        const formats::Vec3 from{e->position()[0], e->position()[1], e->position()[2] + 4.0f};
        const formats::Vec3 to{from[0] + std::cos(y) * 700.0f, from[1] + std::sin(y) * 700.0f, from[2]};
        const sim::Trace t = world.trace(from, to, {-25, -25, 0}, {25, 25, 100}, kMask, c);
        if (!t.start_solid && t.fraction * 700.0f > lane.length) {
            lane = {c, t.fraction * 700.0f, y};
        }
    }
    REQUIRE(lane.id != sim::kNoEntity);
    for (const sim::EntityId c : claws) {
        if (c != lane.id) {
            world.remove(c);
        }
    }
    return lane;
}

TEST_CASE("Tzimisce integration: the second creation's hull and steps; the player slowed") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Warrens m(*dir);
    std::vector<sim::EntityId> claws;
    for (sim::EntityId id = 0; id < m.world.entity_count(); ++id) {
        const sim::Entity* e = m.world.entity(id);
        if (e && !e->removed() && sim::tzimisce_headclaw_class(e->classname())) {
            claws.push_back(id);
        }
    }
    REQUIRE(claws.size() == 4);
    const sim::EntityId id = claws.front();
    const sim::NpcHull hull = sim::npc_hull(*m.world.entity(id));
    CHECK(hull.maxs[0] == 25.0f);
    CHECK(hull.maxs[2] == 100.0f);

    // A step: the screen shakes (1.3 within 1024 units), and for 2050 one
    // of its Foot_Step3 and 4.
    m.world.take_shakes();
    sim::play_npc_footstep(m.world, id, 2050);
    const auto shakes = m.world.take_shakes();
    REQUIRE(shakes.size() == 1);
    CHECK(shakes[0].amplitude == doctest::Approx(1.3f));
    CHECK(shakes[0].radius == 1024.0f);
    bool step = false;
    for (const auto& [sid, s] : m.world.sounds()) {
        step = step || (s.source == id && (s.path.find("Foot_Step3") != std::string::npos ||
                                           s.path.find("Foot_Step4") != std::string::npos));
    }
    CHECK(step);

    // Slowed: Encumbrance 500 over the encumbranceMod of the player's
    // Strength, a whole number, divides their run.
    sim::World& world = m.world;
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    const formats::Vec3 start = player.feet();
    const auto run = [&] {
        REQUIRE(player.teleport(world, start));
        for (int i = 0; i < 60; ++i) {
            sim::UserCommand cmd;
            cmd.forward = 1.0f;
            cmd.yaw = 0.0f;
            player.move(world, cmd, 1.0f / 60.0f);
        }
        return std::hypot(player.feet()[0] - start[0], player.feet()[1] - start[1]);
    };
    const float free = run();
    REQUIRE(player.character());
    player.character()->add("Encumbrance", 500);
    const float slowed = run();
    const int strength = player.character()->current("Strength");
    const int divisor = 500 / static_cast<int>(m.rules.hand.row(strength).encumbrance);
    CAPTURE(strength);
    CAPTURE(free);
    REQUIRE(divisor > 1);
    CHECK(slowed < free / static_cast<float>(divisor) * 1.3f);
    CHECK(slowed > free / static_cast<float>(divisor) * 0.5f);
}

TEST_CASE("Tzimisce integration: a hw_warrens_4 second creation shoots, slows, charges, claws, and dies") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Warrens m(*dir);
    sim::World& world = m.world;
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);
    const Lane lane = longest_lane(world);
    const sim::EntityId id = lane.id;
    const float best = lane.length, yaw = lane.yaw;
    CAPTURE(best);
    REQUIRE(best >= 400.0f);
    const formats::Vec3 home = world.entity(id)->position();
    const auto ahead = [&](float d) {
        return formats::Vec3{home[0] + std::cos(yaw) * d, home[1] + std::sin(yaw) * d, home[2] + 2.0f};
    };

    game::NpcActions actions(m.fs);
    game::TzimisceHeadClaw hc(m.fs);
    hc.reset("hw_warrens_4");
    REQUIRE(hc.graph());
    std::mt19937 rng(7);
    float t = 1.0f;
    std::vector<std::string> log;
    int bolts = 0, swings = 0, charges = 0;
    const auto run = [&](float seconds, const std::function<bool()>& until,
                         const std::function<void()>& each = nullptr) {
        for (const float end = t + seconds; t < end && !(until && until()); t += 1.0f / 60.0f) {
            if (each) {
                each();
            }
            world.advance(1.0 / 60.0);
            for (const game::NpcBlow& b : hc.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr)) {
                if (b.attacker == id && b.shot) {
                    ++bolts;
                }
                if (b.attacker == id && b.attack && hc.claw_out(id)) {
                    ++swings;
                }
                if (b.attacker == id && b.attack && b.attack->label == "ChargeAttack") {
                    ++charges;
                }
            }
            actions.update(world, t);
            for (std::string& line : hc.take_log()) {
                log.push_back(std::move(line));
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
    const auto encumbrance = [&] { return player.character()->current("Encumbrance"); };

    // 380 units ahead of it: it takes the player for its enemy, its head
    // out, and shoots it (its event 3031); the bolt strikes them and slows
    // them for 5 to 8 s; struck from 240 units off or farther, it charges.
    // (Four times in ten it walks at them instead: until it has fired, it is
    // put back where it stood whenever it comes within 300 units.)
    REQUIRE(player.teleport(world, ahead(std::min(best - 20.0f, 380.0f))));
    player.move(world, {}, 1.0f / 60.0f);
    REQUIRE(player.character());
    player.character()->add("Encumbrance", 300); // A new map's first update clears it (OpenBL's).
    const float home_yaw = world.entity(id)->yaw();
    run(
        30.0f, [&] { return said("charges from") > 0; },
        [&] {
            sim::Entity* e = world.entity(id);
            if (said("fires its head") == 0 && std::hypot(e->position()[0] - player.feet()[0],
                                                          e->position()[1] - player.feet()[1]) < 300.0f) {
                e->place(world, home, home_yaw);
            }
        });
    INFO(all());
    CHECK(said("sees the player") >= 1);
    CHECK(hc.state(id) == game::TzimisceHeadClaw::State::Combat);
    CHECK(hc.fighting(id));
    REQUIRE(said("fires its head") >= 1);
    CHECK(bolts >= 1);
    // Each shot one off its eight before a fake reload (NPCGeneric's).
    CHECK(hc.shots_to_reload(id) == 8 - static_cast<int>(said("fires its head")));
    CHECK(said("slows the player") >= 1);
    CHECK(said("charges from") >= 1);
    REQUIRE(hc.head());
    CHECK(hc.head_item() == "item_w_tzimisce2_head");
    if (said("slows the player") > 0 && !hc.slowing().empty()) {
        CHECK(encumbrance() == 500);
    }

    // The charge's blow, with the head out (its dice, then the claw).
    run(3.0f, [&] { return hc.claw_out(id); });
    CHECK(charges == 1);

    // After the charge, its claw: it comes at the player and swings.
    run(15.0f, [&] { return swings > 0; });
    CHECK(hc.claw_out(id));
    CHECK(said("attacks from") >= 1);
    CHECK(swings >= 1);
    REQUIRE(hc.claw());

    // Out of the slow in 8 s at most.
    run(9.0f, [&] { return hc.slowing().empty(); });
    CHECK(hc.slowing().empty());
    CHECK(encumbrance() == 0);

    // Its death ends its slow at once.
    player.character()->set("Encumbrance", 0);
    hc.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
    world.hurt_npc(id, 10000.0f, 0, player.id());
    run(0.5f, nullptr);
    CHECK(said("dies") == 1);
    CHECK(!hc.driving(id));
    CHECK(!hc.fighting_anyone());
    CHECK(hc.slowing().empty());
    CHECK(encumbrance() == 0);
}

TEST_CASE("Tzimisce integration: a second creation with its shots spent runs for cover and fakes a reload") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Warrens m(*dir);
    sim::World& world = m.world;
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);
    const Lane lane = longest_lane(world);
    const sim::EntityId id = lane.id;
    REQUIRE(lane.length >= 400.0f);
    const formats::Vec3 home = world.entity(id)->position();
    const float home_yaw = world.entity(id)->yaw();

    game::NpcActions actions(m.fs);
    game::TzimisceHeadClaw hc(m.fs);
    hc.reset("hw_warrens_4");
    std::mt19937 rng(7);
    float t = 1.0f;
    std::vector<std::string> log;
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
    const auto run = [&](float seconds, const std::function<bool()>& until) {
        for (const float end = t + seconds; t < end && !until(); t += 1.0f / 60.0f) {
            // Put back where it stood whenever it walks at the player.
            if (hc.schedule(id) == game::TzimisceHeadClaw::Sched::MeleeAdvance) {
                world.entity(id)->place(world, home, home_yaw);
            }
            world.advance(1.0 / 60.0);
            hc.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
            actions.update(world, t);
            for (std::string& line : hc.take_log()) {
                log.push_back(std::move(line));
            }
        }
    };

    // Its eight shots (NPCGeneric's NpcFakeReloadCountMin) taken as spent.
    hc.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
    REQUIRE(hc.shots_to_reload(id) == 8);
    hc.set_shots_to_reload(id, 0);

    // In sight 380 units off, in its arena: no shot, but a look for cover.
    // There is none it can reach that the player cannot see, so the reload
    // where it stands (none in its model: over at once), its shots counted
    // again.
    REQUIRE(player.teleport(world, {home[0] + std::cos(lane.yaw) * 380.0f,
                                    home[1] + std::sin(lane.yaw) * 380.0f, home[2] + 2.0f}));
    player.move(world, {}, 1.0f / 60.0f);
    REQUIRE(!hc.graph()->cover_node(world, id, home, player.feet(), player.eye(),
                                    game::TzimisceHeadClaw::kCoverReach));
    run(20.0f, [&] { return said("fakes a reload") > 0; });
    INFO(all());
    CHECK(said("sees the player") == 1);
    CHECK(said("runs for cover to reload") == 1);
    REQUIRE(said("fakes a reload") == 1);
    CHECK(said("fires its head") == 0);
    CHECK(hc.shots_to_reload(id) == 8);
    const auto from_home = [&] {
        const formats::Vec3 at = world.entity(id)->position();
        return std::hypot(at[0] - home[0], at[1] - home[1]);
    };
    CHECK(from_home() < 8.0f);

    // Its shots spent again, the player out of its sight where cover is to
    // be had: it runs there, then fakes the reload.
    hc.set_shots_to_reload(id, 0);
    std::optional<formats::Vec3> cover;
    for (const formats::Vec3& n : hc.graph()->nodes()) {
        if (std::hypot(n[0] - home[0], n[1] - home[1]) > 1500.0f ||
            !player.teleport(world, {n[0], n[1], n[2] + 2.0f})) {
            continue;
        }
        cover = hc.graph()->cover_node(world, id, world.entity(id)->position(), player.feet(), player.eye(),
                                       game::TzimisceHeadClaw::kCoverReach);
        if (cover) {
            break;
        }
    }
    REQUIRE(cover);
    player.move(world, {}, 1.0f / 60.0f);
    run(20.0f, [&] { return said("fakes a reload") > 1; });
    CHECK(said("runs for cover to reload") == 2);
    REQUIRE(said("fakes a reload") == 2);
    const formats::Vec3 at = world.entity(id)->position();
    CHECK(std::hypot(at[0] - (*cover)[0], at[1] - (*cover)[1]) <
          2.0f * game::TzimisceHeadClaw::kAdvanceTolerance);
    const sim::Trace seen = world.trace(player.eye(), {at[0], at[1], at[2] + 48.0f}, {0, 0, 0}, {0, 0, 0},
                                        sim::contents::Solid, id);
    CHECK(seen.fraction < 1.0f);
    CHECK(hc.shots_to_reload(id) == 8);
}

TEST_CASE("Tzimisce integration: a creation pushes the physics prop in its way aside and up") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Warrens m(*dir);
    sim::World& world = m.world;
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);

    // The creation with the longest clear run ahead of it, alone.
    constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                   sim::contents::Moveable | sim::contents::MonsterClip;
    sim::EntityId id = sim::kNoEntity;
    float best = 0.0f, yaw = 0.0f;
    for (const sim::EntityId c : m.creations) {
        const sim::Entity* e = world.entity(c);
        const float y = e->yaw() / 57.29577951308232f;
        const formats::Vec3 from{e->position()[0], e->position()[1], e->position()[2] + 4.0f};
        const formats::Vec3 to{from[0] + std::cos(y) * 300.0f, from[1] + std::sin(y) * 300.0f, from[2]};
        const sim::Trace t = world.trace(from, to, {-35, -35, 0}, {35, 35, 100}, kMask, c);
        if (!t.start_solid && t.fraction * 300.0f > best) {
            best = t.fraction * 300.0f;
            id = c;
            yaw = y;
        }
    }
    REQUIRE(id != sim::kNoEntity);
    REQUIRE(best >= 150.0f);
    for (const sim::EntityId c : m.creations) {
        if (c != id) {
            world.remove(c);
        }
    }
    const formats::Vec3 home = world.entity(id)->position();
    const float facing = world.entity(id)->yaw();
    const formats::Vec3 forward{std::cos(yaw), std::sin(yaw), 0.0f};

    // A barrel (a physics prop) on the floor just ahead of it, settled.
    const sim::NpcHull hull = sim::npc_hull(*world.entity(id));
    const float ahead = hull.maxs[0] * 1.42f + 22.0f; // Past its box's corner, within the 24-unit sweep.
    char origin[96];
    std::snprintf(origin, sizeof origin, "%g %g %g", home[0] + forward[0] * ahead,
                  home[1] + forward[1] * ahead, home[2] + 26.0f);
    const sim::EntityId barrel = world.create({{"classname", "prop_physics"},
                                               {"model", "models/scenery/trash/barrels/barreld.mdl"},
                                               {"origin", origin},
                                               {"solid", "6"}});
    world.spawn(barrel);
    world.add_prop_collision(barrel);
    REQUIRE(world.physics().body(barrel));
    for (int i = 0; i < 120; ++i) {
        world.advance(1.0 / 60.0);
    }
    const sim::PhysicsProps::Body* b = world.physics().body(barrel);
    const sim::Trace sweep =
        world.trace({home[0], home[1], home[2] + 4.0f},
                    {home[0] + forward[0] * 24.0f, home[1] + forward[1] * 24.0f, home[2] + 4.0f}, hull.mins,
                    hull.maxs, kMask | sim::contents::Monster, sim::kNoEntity, id);
    REQUIRE(sweep.entity == static_cast<std::int32_t>(barrel));

    // It walks at it (15 units in its think's tenth of a second): pushed to
    // its right, at its velocity times 5 (750 a second), and 75 up (each
    // added to what the barrel had).
    game::NpcActions actions(m.fs);
    Tzimisce tz(m.fs);
    tz.reset("hw_warrens_4");
    std::mt19937 rng(5);
    world.entity(id)->place(world, {home[0] - forward[0] * 15.0f, home[1] - forward[1] * 15.0f, home[2]},
                            facing);
    tz.update(world, actions, player, 1.0f, 0.1f, rng, nullptr);
    world.entity(id)->place(world, home, facing);
    const formats::Vec3 before = b->v;
    tz.update(world, actions, player, 1.1f, 0.1f, rng, nullptr);
    const formats::Vec3 right{forward[1], -forward[0], 0.0f};
    const float side = (b->v[0] - before[0]) * right[0] + (b->v[1] - before[1]) * right[1];
    CHECK(std::abs(side) == doctest::Approx(750.0f).epsilon(0.02));
    CHECK(b->v[2] - before[2] == doctest::Approx(75.0f).epsilon(0.02));
    CHECK(!b->asleep);

    // Standing still, facing it: only the lift.
    world.entity(id)->place(world, home, facing);
    const formats::Vec3 again = b->v;
    tz.update(world, actions, player, 1.2f, 0.1f, rng, nullptr);
    CHECK(std::hypot(b->v[0] - again[0], b->v[1] - again[1]) < 1.0f);
    CHECK(b->v[2] - again[2] == doctest::Approx(75.0f).epsilon(0.02));
}

TEST_CASE("Tzimisce integration: the directed chase's point, on where the player was going") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Warrens m(*dir);
    sim::World& world = m.world;
    world.spawn_player();
    world.advance(0.1);
    const Lane lane = longest_lane(world);
    const sim::EntityId id = lane.id;
    game::TzimisceHeadClaw hc(m.fs);
    hc.reset("hw_warrens_4");
    REQUIRE(hc.graph());
    const game::NavGraph& graph = *hc.graph();
    const formats::Vec3 lkp = world.entity(id)->position();
    const auto near = graph.nearest_node(world, id, lkp);
    REQUIRE(near);
    const formats::Vec3 to{(*near)[0] - lkp[0], (*near)[1] - lkp[1], (*near)[2] - lkp[2]};
    const float first = std::hypot(to[0], to[1], to[2]);
    REQUIRE(first > 20.0f);
    const formats::Vec3 toward{to[0] / first, to[1] / first, to[2] / first};

    // Still: where it was seen.
    const auto still = graph.directed_point(world, id, lkp, {0, 0, 0}, 2.0f);
    REQUIRE(still);
    CHECK((*still)[0] == lkp[0]);
    CHECK((*still)[1] == lkp[1]);

    // Going toward the nearest node, too slowly to reach it: a point on the
    // way there, its speed times the time off.
    const float slow = first * 0.5f;
    const auto part =
        graph.directed_point(world, id, lkp, {toward[0] * slow, toward[1] * slow, toward[2] * slow}, 1.0f);
    REQUIRE(part);
    CHECK((*part)[0] == doctest::Approx(lkp[0] + to[0] * 0.5f).epsilon(0.001));
    CHECK((*part)[1] == doctest::Approx(lkp[1] + to[1] * 0.5f).epsilon(0.001));

    // Going away from it: the node behind is walked back past, and the
    // point lies on along the way the player went, or at that node if no
    // link leads on.
    const float fast = 300.0f;
    const formats::Vec3 back{-toward[0] * fast, -toward[1] * fast, 0.0f};
    const auto on = graph.directed_point(world, id, lkp, back, 2.0f);
    REQUIRE(on);
    const float ahead = ((*on)[0] - lkp[0]) * back[0] + ((*on)[1] - lkp[1]) * back[1];
    const bool at_node = std::hypot((*on)[0] - (*near)[0], (*on)[1] - (*near)[1]) < 1.0f;
    CHECK((ahead > 0.0f || at_node));

    // Nowhere near the graph: nothing.
    CHECK(!graph.directed_point(world, id, {lkp[0] + 20000.0f, lkp[1], lkp[2]}, back, 2.0f));
}

TEST_CASE("Tzimisce integration: a second creation too close to shoot backs away between its shots") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Warrens m(*dir);
    sim::World& world = m.world;
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);
    const Lane lane = longest_lane(world);
    const sim::EntityId id = lane.id;
    REQUIRE(lane.length >= 400.0f);
    // Turned about, its lane behind it.
    const formats::Vec3 home = world.entity(id)->position();
    const float home_yaw = world.entity(id)->yaw() + 180.0f;
    world.entity(id)->place(world, home, home_yaw);

    game::NpcActions actions(m.fs);
    game::TzimisceHeadClaw hc(m.fs);
    hc.reset("hw_warrens_4");
    std::mt19937 rng(11);
    float t = 1.0f;
    std::vector<std::string> log;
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
    const auto off = [&] {
        const formats::Vec3 at = world.entity(id)->position();
        return std::hypot(at[0] - player.feet()[0], at[1] - player.feet()[1]);
    };

    // In sight 120 units before it, so it backs away down its lane. Put
    // back whenever it walks or goes at the player, so the head's too-close
    // choices come up. Its head not ready for 30 s: it chooses while
    // waiting for its next shot (in a fight, its shot's schedule waits that
    // out; a bolt that strikes the player slows them, and while they are
    // slowed it walks at them instead).
    REQUIRE(player.teleport(world, {home[0] - std::cos(lane.yaw) * 120.0f,
                                    home[1] - std::sin(lane.yaw) * 120.0f, home[2] + 2.0f}));
    player.move(world, {}, 1.0f / 60.0f);
    hc.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
    hc.set_next_shot(id, t + 30.0f);
    using S = game::TzimisceHeadClaw::Sched;
    float before = 0.0f, after = 0.0f;
    bool backing = false;
    for (const float end = t + 30.0f; t < end; t += 1.0f / 60.0f) {
        const S s = hc.schedule(id);
        if (s == S::MeleeAdvance || s == S::AdvanceForMelee || s == S::MeleeAttack1 ||
            s == S::SwitchToMelee) {
            world.entity(id)->place(world, home, home_yaw);
        }
        if (s == S::BackAway && !backing) {
            backing = true;
            before = off();
        }
        if (backing && s != S::BackAway) {
            after = off();
            break;
        }
        world.advance(1.0 / 60.0);
        hc.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
        actions.update(world, t);
        for (std::string& line : hc.take_log()) {
            log.push_back(std::move(line));
        }
    }
    INFO(all());
    REQUIRE(said("backs away from the player") == 1);
    CHECK(said("fires its head") == 0);
    // Faced about, it walked away from them, 1.5 to 3 s.
    CHECK(after > before + 30.0f);
}

TEST_CASE("Tzimisce integration: a second creation that cannot reach the player out of sight waits, then "
          "looks about") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Warrens m(*dir);
    sim::World& world = m.world;
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);
    const Lane lane = longest_lane(world);
    const sim::EntityId id = lane.id;
    REQUIRE(lane.length >= 400.0f);
    const formats::Vec3 home = world.entity(id)->position();

    game::NpcActions actions(m.fs);
    game::TzimisceHeadClaw hc(m.fs);
    hc.reset("hw_warrens_4");
    std::mt19937 rng(3);
    float t = 1.0f;
    std::vector<std::pair<float, std::string>> log;
    const auto when = [&](std::string_view what) {
        for (const auto& [at, l] : log) {
            if (l.find(what) != std::string::npos) {
                return at;
            }
        }
        return -1.0f;
    };
    const auto all = [&] {
        std::string s;
        for (const auto& [at, l] : log) {
            s += std::to_string(at) + " " + l + "\n";
        }
        return s;
    };
    const auto run = [&](float seconds, const std::function<bool()>& until) {
        for (const float end = t + seconds; t < end && !until(); t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            hc.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
            actions.update(world, t);
            for (std::string& line : hc.take_log()) {
                log.emplace_back(t, std::move(line));
            }
        }
    };

    // Seen in its lane.
    REQUIRE(player.teleport(world, {home[0] + std::cos(lane.yaw) * 380.0f,
                                    home[1] + std::sin(lane.yaw) * 380.0f, home[2] + 2.0f}));
    player.move(world, {}, 1.0f / 60.0f);
    run(5.0f, [&] { return when("sees the player") >= 0.0f; });
    REQUIRE(when("sees the player") >= 0.0f);

    // Then far off, out of its sight and its arena: no way there.
    const formats::Vec3 eye = sim::npc_eye(world, *world.entity(id));
    bool placed = false;
    for (const formats::Vec3& n : hc.graph()->nodes()) {
        if (std::hypot(n[0] - home[0], n[1] - home[1]) < 1200.0f ||
            !player.teleport(world, {n[0], n[1], n[2] + 2.0f})) {
            continue;
        }
        if (world.trace(eye, player.eye(), {0, 0, 0}, {0, 0, 0}, sim::contents::Solid, id).fraction < 1.0f) {
            placed = true;
            break;
        }
    }
    REQUIRE(placed);
    player.move(world, {}, 1.0f / 60.0f);
    run(60.0f, [&] { return when("looks about for the player") >= 0.0f; });
    INFO(all());
    const float looks = when("looks about for the player");
    REQUIRE(looks >= 0.0f);
    // Its ways fail (its walks at the player, four times in ten it
    // chooses), and while it remembers so, the wait is chosen again each
    // think; a walk at them chosen then fails at once, not renewing it.
    float last_fail = -1.0f;
    for (const auto& [at, l] : log) {
        if (at < looks && l.find("finds no way") != std::string::npos) {
            last_fail = at;
        }
    }
    REQUIRE(last_fail >= 0.0f);
    CHECK(when("waits for the player to show") > last_fail - 3.0f);
    // Forgotten 3 s after the last, the wait then runs on: 3 to 7 s, 1 to
    // 4 s of its lookaround, up to 1 s more, the step back and up to 4 s.
    CHECK(looks - last_fail >= 3.0f + 3.0f + 1.0f - 0.2f);
    CHECK(looks - last_fail <= 3.0f + 7.0f + 4.0f + 1.0f + 1.0f + 4.0f + 0.5f);
}

TEST_CASE(
    "Tzimisce integration: a creation with no way to where it saw the player gives the chase up for 3 s") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Warrens m(*dir);
    sim::World& world = m.world;
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);
    REQUIRE(m.creations.size() == 6);
    const sim::EntityId id = m.creations.front();
    for (const sim::EntityId c : m.creations) {
        if (c != id) {
            world.remove(c);
        }
    }
    const formats::Vec3 home = world.entity(id)->position();
    const float yaw = world.entity(id)->yaw() / 57.29577951308232f;

    game::NpcActions actions(m.fs);
    Tzimisce tz(m.fs);
    tz.reset("hw_warrens_4");
    REQUIRE(tz.graph());
    std::mt19937 rng(9);
    float t = 1.0f;
    std::vector<std::pair<float, std::string>> log;
    const auto run = [&](float seconds, const std::function<bool()>& until) {
        for (const float end = t + seconds; t < end && !until(); t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            tz.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
            actions.update(world, t);
            for (std::string& line : tz.take_log()) {
                log.emplace_back(t, std::move(line));
            }
        }
    };
    const auto when = [&](std::string_view what, float after = 0.0f) {
        for (const auto& [at, l] : log) {
            if (at >= after && l.find(what) != std::string::npos) {
                return at;
            }
        }
        return -1.0f;
    };
    const auto all = [&] {
        std::string s;
        for (const auto& [at, l] : log) {
            s += std::to_string(at) + " " + l + "\n";
        }
        return s;
    };

    // Seen just in front of it.
    REQUIRE(player.teleport(
        world, {home[0] + std::cos(yaw) * 120.0f, home[1] + std::sin(yaw) * 120.0f, home[2] + 2.0f}));
    player.move(world, {}, 1.0f / 60.0f);
    run(3.0f, [&] { return when("sees the player") >= 0.0f; });
    REQUIRE(when("sees the player") >= 0.0f);

    // Then, standing still, out of its sight at a node no way leads to.
    const formats::Vec3 at = world.entity(id)->position();
    const formats::Vec3 eye = sim::npc_eye(world, *world.entity(id));
    bool placed = false;
    for (const formats::Vec3& n : tz.graph()->nodes()) {
        if (std::hypot(n[0] - at[0], n[1] - at[1]) < 600.0f || !tz.graph()->path(world, id, at, n).empty() ||
            !player.teleport(world, {n[0], n[1], n[2] + 2.0f})) {
            continue;
        }
        if (world.trace(eye, player.eye(), {0, 0, 0}, {0, 0, 0}, sim::contents::Solid, id).fraction < 1.0f) {
            placed = true;
            break;
        }
    }
    REQUIRE(placed);
    player.move(world, {}, 1.0f / 60.0f);
    run(20.0f, [&] { return when("runs off to hide") >= 0.0f || when("stands off") >= 0.0f; });
    INFO(all());
    // Its chase to where it saw them (the player still: that place) finds
    // no way; out of its reach, it hides or stands off.
    const float no_way = when("finds no way to where it saw the player");
    REQUIRE(no_way >= 0.0f);
    const float hides = std::max(when("runs off to hide", no_way), when("stands off", no_way));
    REQUIRE(hides >= no_way);
    CHECK(hides - no_way < 1.0f);

    // Forgotten 3 s later (the player has not moved), it chases again.
    const auto chases = [&] { return when("chases where it last saw the player", no_way + 0.1f); };
    run(20.0f, [&] { return chases() >= 0.0f; });
    INFO(all());
    REQUIRE(chases() >= 0.0f);
    CHECK(chases() - no_way >= game::Tzimisce::kUnreachableTime - 0.2f);
}

TEST_CASE("Tzimisce integration: a second creation with an NPC in its line of fire waits for a clear shot") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Warrens m(*dir);
    sim::World& world = m.world;
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);
    const Lane lane = longest_lane(world);
    const sim::EntityId id = lane.id;
    REQUIRE(lane.length >= 400.0f);
    const formats::Vec3 home = world.entity(id)->position();
    const float home_yaw = world.entity(id)->yaw();
    const formats::Vec3 forward{std::cos(lane.yaw), std::sin(lane.yaw), 0.0f};

    for (const sim::EntityId c : m.creations) {
        world.remove(c);
    }
    REQUIRE(player.teleport(world,
                            {home[0] + forward[0] * 380.0f, home[1] + forward[1] * 380.0f, home[2] + 2.0f}));
    player.move(world, {}, 1.0f / 60.0f);

    // A man (nothing moves him) just ahead of it, on a step below: his head
    // under its eyes' line to the player, so that it still sees them, but
    // over its muzzle's line to their chest. (Standing level, a man's box
    // or a creation's is over both.)
    const float ahead = 45.0f; // Its half-width and his, and a little.
    const float f = ahead / 380.0f;
    const float eye = sim::npc_eye(world, *world.entity(id))[2];
    const float sight = eye + (player.feet()[2] + player.maxs()[2] / 2 - eye) * f;
    const float fire = home[2] + 56.0f + (player.feet()[2] + 40.0f - home[2] - 56.0f) * f;
    REQUIRE(sight - fire >= 4.0f);
    const float step = (sight + fire) / 2 - sim::kNpcHullMaxs[2];
    const sim::EntityId blocker =
        world.create({{"classname", "npc_VHuman"},
                      {"angles", "0 0 0"},
                      {"model", "models/character/npc/common/citizen/male/male_citizen_1.mdl"}});
    world.spawn(blocker);
    const formats::Vec3 below{home[0] + forward[0] * ahead, home[1] + forward[1] * ahead, step};
    world.entity(blocker)->place(world, below, home_yaw);

    game::NpcActions actions(m.fs);
    game::TzimisceHeadClaw hc(m.fs);
    hc.reset("hw_warrens_4");
    std::mt19937 rng(4);
    float t = 1.0f;
    std::vector<std::pair<float, std::string>> log;
    const auto when = [&](std::string_view what, float after = 0.0f) {
        for (const auto& [at, l] : log) {
            if (at >= after && l.find(what) != std::string::npos) {
                return at;
            }
        }
        return -1.0f;
    };
    const auto all = [&] {
        std::string s;
        for (const auto& [at, l] : log) {
            s += std::to_string(at) + " " + l + "\n";
        }
        return s;
    };
    const auto run = [&](float seconds, const std::function<bool()>& until) {
        for (const float end = t + seconds; t < end && !until(); t += 1.0f / 60.0f) {
            // Put back whenever it walks at the player.
            if (hc.schedule(id) == game::TzimisceHeadClaw::Sched::MeleeAdvance) {
                world.entity(id)->place(world, home, home_yaw);
            }
            world.advance(1.0 / 60.0);
            hc.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
            actions.update(world, t);
            for (std::string& line : hc.take_log()) {
                log.emplace_back(t, std::move(line));
            }
        }
    };

    // Blocked from the first look, its shots for 2.5 s are those it is
    // forced to (the ranged choice's last), and its head strikes the man;
    // then (between its walks at the player, four choices in ten) it waits
    // for a clear shot.
    run(20.0f, [&] { return when("waits for a clear shot") >= 0.0f; });
    INFO(all());
    REQUIRE(world.entity(blocker)->position()[2] == doctest::Approx(step));
    const float sees = when("sees the player");
    REQUIRE(sees >= 0.0f);
    const float waits = when("waits for a clear shot");
    REQUIRE(waits >= 0.0f);
    CHECK(waits - sees >= game::TzimisceHeadClaw::kBlockedExtended - 0.2f);
    const float struck = when("hits a character in its way");
    CHECK((struck >= 0.0f && struck < waits));
    CHECK(when("slows the player") < 0.0f);

    // It keeps waiting, not shooting, while the blocker stands there.
    const float from = t;
    run(3.0f, [] { return false; });
    CHECK(when("aims its head", from) < 0.0f);

    // Out of the way: blocked 1.5 s more, then it shoots again.
    world.remove(blocker);
    const float gone = t;
    run(6.0f, [&] { return when("aims its head", gone) >= 0.0f; });
    const float aims = when("aims its head", gone);
    REQUIRE(aims >= 0.0f);
    CHECK(aims - gone >= game::TzimisceHeadClaw::kBlockedHold - 0.2f);
}
