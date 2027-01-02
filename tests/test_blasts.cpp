// Blasts throw whoever they strike (docs/scripting/damage.md#thrown-by-a-blast).
#include "openbl/formats/bsp.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <random>
#include <string>

using namespace openbl;

TEST_CASE("Blasts: the player leaves the ground, wherever the blast is") {
    // Level with their middle, over it and under it.
    const formats::Vec3 middle{0, 0, 36}, still{0, 0, 0};
    for (const float height : {36.0f, 80.0f, 0.0f}) {
        const formats::Vec3 v = sim::blast_throw(middle, {-60, 0, height}, still, 24.0f);
        CHECK(v[0] > 600.0f);
        CHECK(v[1] == doctest::Approx(0.0f));
        CHECK(v[2] >= sim::kBlastLift);
    }
    // From below, as the original: the vertical share tripled, onto what
    // they had.
    const formats::Vec3 up = sim::blast_throw(middle, {0, 0, 0}, {10, 0, 50}, 10.0f);
    CHECK(up[0] == doctest::Approx(10.0f));
    CHECK(up[2] == doctest::Approx(50.0f + 500.0f * 3.0f));
}

TEST_CASE("Blasts integration: the beach house's water heater throws the player, and whoever stands by it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/sm_beachhouse_1.bsp"));
    sim::World world(bsp);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);

    sim::EntityId heater = sim::kNoEntity;
    for (const sim::EntityId id : world.find_by_class("prop_dynamic")) {
        if (world.entity(id)->value("model").find("water_heater") != std::string_view::npos) {
            heater = id;
        }
    }
    REQUIRE(heater != sim::kNoEntity);
    const formats::Vec3 at = world.world_center(heater);
    REQUIRE(player.teleport(world, {at[0] + 80.0f, at[1], -111.0f}));
    const sim::EntityId brian = world.find("Brian").front();
    world.entity(brian)->place(world, {at[0] - 80.0f, at[1], player.feet()[2]}, 0.0f);
    (void)world.take_blast_throws();

    world.fire_input(heater, "Break", "", player.id(), player.id());
    world.advance(0.05);
    bool me = false, him = false;
    for (const sim::World::BlastThrow& b : world.take_blast_throws()) {
        REQUIRE(b.from);
        CHECK((*b.from)[0] == doctest::Approx(at[0]));
        CHECK(b.points > 15.0f); // Of its 30 dice: not what was left after the soak.
        me = me || b.victim == player.id();
        him = him || b.victim == brian;
    }
    CHECK(me);
    CHECK(him);

    // Bach's grenade: one die, mostly soaked to nothing. It throws all the
    // same, away from the grenade.
    int unhurt = 0;
    for (int k = 0; k < 40; ++k) {
        player.character()->set("Health", 0);
        const formats::Vec3 grenade{player.feet()[0] + 100.0f, player.feet()[1], player.feet()[2]};
        unhurt += player.hurt(world, sim::DiceDamage{sim::DamageKind::Lethal, 1, sim::damage_bits::Blast}, brian, grenade) == 0;
        const auto thrown = world.take_blast_throws();
        REQUIRE(thrown.size() == 1);
        CHECK(*thrown[0].from == grenade);
    }
    CHECK(unhurt > 0);
    // Anything but a blast throws no one.
    player.hurt(world, sim::DiceDamage{sim::DamageKind::Lethal, 5, sim::damage_bits::Club}, brian);
    CHECK(world.take_blast_throws().empty());
}

TEST_CASE("Damage: armour and Fortitude soak a discipline's, the damage filter does not touch it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    std::mt19937 rng(7);
    const auto mean = [&](const sim::Character& c, float points) {
        float sum = 0;
        for (int k = 0; k < 2000; ++k) {
            const float left = sim::soaked_discipline(c, points, rng);
            CHECK(left >= 0.0f);
            CHECK(left <= points);
            sum += left;
        }
        return sum / 2000.0f;
    };
    sim::Character c = sim::Character::from_template(rules, "Player_Brujah", 1);
    c.set("Armor_Rating", 0);
    c.set("Soak_Pool", 0);
    c.set("Automatic_Soak_Successes", 0);
    CHECK(mean(c, 40.0f) == doctest::Approx(40.0f));
    c.damage_filter = {0.5f, 0.5f, 0.5f, 0.5f};
    CHECK(mean(c, 40.0f) == doctest::Approx(40.0f));
    c.set("Automatic_Soak_Successes", 3); // Fortitude 3.
    CHECK(mean(c, 40.0f) == doctest::Approx(37.0f));
    c.set("Armor_Rating", 5); // The player's dice at 3: about 0.8 each.
    const float armoured = mean(c, 40.0f);
    CHECK(armoured < 34.5f);
    CHECK(armoured > 31.0f);
    CHECK(mean(c, 2.0f) == 0.0f); // Never below nothing.
}
