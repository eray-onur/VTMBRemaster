#include "openbl/formats/bsp.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/tzimisce.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"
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
