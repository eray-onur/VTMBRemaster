#include "openbl/formats/bsp.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/triggers.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <cstdlib>
#include <string>

using namespace openbl;
using namespace openbl::sim;

TEST_CASE("Damage: rules.txt, plain and aggravated damage, healing, death") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const HealthRules& h = rules.health;
    CHECK(h.safe_fall_dist == 240);
    CHECK(h.fall_dist_per_dmg == 20);
    CHECK(h.heal_rate == 2.0f);
    CHECK(h.heal_percent == 1); // "1%".
    CHECK(h.aggravated_heal_delay_percent == 220);
    CHECK(h.blood_to_health == 10);
    CHECK(h.soak_difficulty_pc == 3);

    Character c = Character::from_template(rules, "Player_Brujah", 1);
    CHECK(hit_points(c) == 100);
    CHECK_FALSE(dead(c));
    // Whole points onto Health, which counts damage.
    CHECK(take_damage(c, 12.7f, 0) == 12);
    CHECK(c.current("Health") == 12);
    CHECK(c.current("Health_Aggravated_Dmg") == 0);
    CHECK(take_damage(c, 0.9f, 0) == 0);
    // A burn is aggravated.
    CHECK(take_damage(c, 5, damage_bits::Burn) == 5);
    CHECK(c.current("Health") == 17);
    CHECK(c.current("Health_Aggravated_Dmg") == 5);
    CHECK(hit_points(c) == 83);
    // Healing takes the rest first, then the aggravated part with it.
    CHECK(heal(c, 3) == 3);
    CHECK(c.current("Health_Aggravated_Dmg") == 5);
    CHECK(heal(c, 10) == 10);
    CHECK(c.current("Health") == 4);
    CHECK(c.current("Health_Aggravated_Dmg") == 4);
    // The slow healing: a point (1% of 100) every 2 s, 4.4 s while
    // aggravated damage is left, a look every 15 s when unhurt.
    CHECK(heal_amount(c) == 1);
    CHECK(heal_delay(c) == doctest::Approx(4.4));
    c.set("Health_Aggravated_Dmg", 0);
    CHECK(heal_delay(c) == doctest::Approx(2.0));
    CHECK(heal(c, 50) == 4);
    CHECK(heal_delay(c) == doctest::Approx(15.0));

    // MakePlayerUnkillable stops damage at 75; otherwise Max_Health kills.
    CHECK(take_damage(c, 500, 0, true) == 75);
    CHECK_FALSE(dead(c));
    CHECK(take_damage(c, 500, 0) == 25);
    CHECK(dead(c));
    CHECK(hit_points(c) == 0);
    CHECK(heal(c, 5) == 0); // The dead do not heal.
}

TEST_CASE("Damage: dice, soak feats and falls") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);

    // d10s: a die succeeds on 6 or more at difficulty 6 (a 10 rolls again),
    // a 1 counts against: per die 0.5/0.9 successes and 0.1/0.9 ones.
    std::mt19937 rng(1);
    double successes = 0, ones = 0;
    constexpr int kRolls = 20000;
    for (int i = 0; i < kRolls; ++i) {
        const DiceRoll r = roll_dice(10, 6, rng);
        successes += r.successes;
        ones += r.ones;
    }
    CHECK(successes / kRolls == doctest::Approx(10 * 0.5 / 0.9).epsilon(0.02));
    CHECK(ones / kRolls == doctest::Approx(10 * 0.1 / 0.9).epsilon(0.03));
    CHECK(roll_dice(0, 6, rng).successes == 0);
    CHECK(DiceRoll{0, 2}.botched());
    CHECK(DiceRoll{3, 5}.net() == 0);

    // Which feat soaks what (Kindred's), and a divided base.
    CHECK(soak_feat(DamageKind::Bashing, 0) == "Soak_vs_Bashing_Kindred");
    CHECK(soak_feat(DamageKind::Lethal, damage_bits::Fall) == "Soak_vs_Lethal_Falling_Kindred");
    CHECK(soak_feat(DamageKind::Aggravated, 0) == "Soak_vs_Aggravated_Kindred");
    Character c = Character::from_template(rules, "Player_Brujah", 1);
    const int stamina = c.current("Stamina");
    c.set("Armor_Rating", 3);
    CHECK(c.trait("Soak_vs_Bashing_Kindred") == 3 + stamina);
    CHECK(c.trait("Soak_vs_Lethal_Falling_Kindred") == 1 + stamina); // Armor_Rating / 2.

    // Falls: speed from a height h is sqrt(2 g h); past 240 units, a die per 20.
    const auto speed = [](float height) { return std::sqrt(2 * 800 * height); };
    CHECK(fall_dice(rules.health, speed(200), 800) <= 0);
    CHECK(fall_dice(rules.health, speed(500.5f), 800) == 13);
    CHECK(fall_damage(5).kind == DamageKind::Bashing);
    CHECK(fall_damage(5).bits == 0);
    CHECK(fall_damage(13).kind == DamageKind::Lethal);
    CHECK(fall_damage(13).bits == damage_bits::Fall);

    // Soak: Fortitude's automatic successes take whole hits away, even of
    // aggravated damage; with enough of them nothing goes through.
    double total = 0;
    for (int i = 0; i < 2000; ++i) {
        const int d = roll_damage(c, {DamageKind::Lethal, 13, damage_bits::Fall}, rng);
        CHECK(d >= 0);
        total += d;
    }
    MESSAGE("a 500-unit fall: " << total / 2000 << " damage on average");
    CHECK(total / 2000 > 2);
    c.set("Automatic_Soak_Successes", 50);
    CHECK(roll_damage(c, {DamageKind::Lethal, 13, damage_bits::Fall}, rng) == 0);
    CHECK(roll_damage(c, {DamageKind::Aggravated, 13, damage_bits::Burn}, rng) == 0);
}

namespace {

// A trigger's brush model's floor centre, in the world.
formats::Vec3 floor_centre(const formats::BspFile& bsp, const Entity& e) {
    const auto& m = bsp.models[std::strtoul(std::string(e.value("model").substr(1)).c_str(), nullptr, 10)];
    const auto o = e.origin();
    return {o[0] + (m.mins[0] + m.maxs[0]) * 0.5f, o[1] + (m.mins[1] + m.maxs[1]) * 0.5f, o[2] + m.mins[2]};
}

} // namespace

TEST_CASE("Damage: the tutorial's fire, healing after it, and falling") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);
    CHECK(player.unkillable); // OnMapLoad: pc_0, MakePlayerUnkillable.
    const formats::Vec3 start = player.feet();

    // The fire by the start: 5 a second, a burn.
    const Entity* fire = nullptr;
    for (const EntityId id : world.find_by_class("trigger_hurt")) {
        const Entity* e = world.entity(id);
        if (e->number("damage") == 5 && dynamic_cast<const Trigger*>(e)->active()) {
            fire = e;
        }
    }
    REQUIRE(fire);
    REQUIRE(player.teleport(world, floor_centre(bsp, *fire)));
    const Character& c = *player.character();
    // Three seconds' worth (15) on entering and every 3 s after, as the
    // original takes it (captured: 15 a hit, 3.0 s apart).
    const auto stay = [&](double seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            world.advance(1.0 / 60.0);
            player.move(world, {}, 1.0f / 60.0f);
        }
    };
    stay(2.0);
    CHECK(c.current("Health") == 15);
    stay(1.2);
    const int burnt = c.current("Health");
    CHECK(burnt == 30);
    CHECK(c.current("Health_Aggravated_Dmg") == burnt);

    // Out of it, a point heals every 4.4 s (aggravated).
    REQUIRE(player.teleport(world, start));
    player.move(world, {}, 1.0f / 60.0f);
    world.advance(22.1);
    CHECK(c.current("Health") == burnt - 5);

}

TEST_CASE("Damage: falling onto a map's floor") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    // The first map (by name) with 800 units of room above its start.
    for (const std::string& path : fs.list_files()) {
        if (!path.starts_with("maps/") || !path.ends_with(".bsp")) {
            continue;
        }
        const auto bsp = formats::parse_bsp(*fs.read(path));
        World world(bsp);
        world.set_rules(&rules);
        world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        Player& player = world.spawn_player();
        const formats::Vec3 start = player.feet();
        const Trace up = world.trace(start, {start[0], start[1], start[2] + 800}, player.mins(), player.maxs());
        if (up.fraction < 1) {
            continue;
        }
        MESSAGE("falling in " << path);
        const Character& c = *player.character();
        const auto drop = [&](float height) {
            REQUIRE(player.teleport(world, {start[0], start[1], start[2] + height}));
            const int before = c.current("Health");
            for (int i = 0; i < 300 && !(i > 2 && player.on_ground()); ++i) {
                player.move(world, {}, 1.0f / 60.0f);
            }
            CHECK(player.on_ground());
            return c.current("Health") - before;
        };
        // 200 units hurts nothing; 790 (27 dice, lethal) hurts, soaked by
        // Stamina and Soak_Pool.
        CHECK(drop(200) == 0);
        int hurt = 0;
        for (int i = 0; i < 5; ++i) {
            hurt += drop(790);
        }
        MESSAGE("five falls of 790 units: " << hurt << " damage");
        CHECK(hurt > 0);
        CHECK_FALSE(player.dead());
        return;
    }
    FAIL("no map with room to fall");
}
