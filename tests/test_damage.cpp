#include "openbl/game/damage_floaters.hpp"
#include "openbl/game/session.hpp"
#include "openbl/render/burn_peel.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/triggers.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <optional>
#include <cmath>
#include <cstdlib>
#include <map>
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

TEST_CASE("Damage: Blood Healing costs blood, heals at once and evenly, and goes on for more blood") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    // A world for each: the player with `damage`, `aggravated` of it, and 10 blood.
    struct Play {
        World world;
        Player* player;
        Character* c;
        Play(const formats::BspFile& bsp, const Rules& rules, int damage, int aggravated) : world(bsp) {
            world.set_rules(&rules);
            Character made = Character::from_template(rules, "Player_Brujah", 1);
            made.set("Blood_Healing", 1);
            world.set_player_character(std::move(made));
            world.start();
            player = &world.spawn_player();
            world.advance(0.1);
            c = player->character();
            c->set("BloodPool", 10);
            c->set("Health", damage);
            c->set("Health_Aggravated_Dmg", aggravated);
            // As a last blow leaves it: the next point its whole time off.
            player->hurt(world, 0.0f, 0);
        }
        void run(double seconds, double frame) {
            for (int i = 0, n = static_cast<int>(seconds / frame + 0.5); i < n; ++i) {
                run_disciplines(*c, frame, false);
                player->discipline_sounds(world);
                world.advance(frame);
            }
        }
        int health() const { return c->current("Health"); }
        int blood() const { return c->current("BloodPool"); }
    };

    SUBCASE("vanilla's numbers, for a mod that gives the power: a blood point's health at once") {
        Play p(bsp, rules, 50, 0);
        CHECK(activate_discipline(*p.c, "Blood_Healing") == Activation::Activated);
        CHECK(p.blood() == 9);
        CHECK(p.health() == 40);
        CHECK_FALSE(healing_with_blood(*p.c));
    }

    // The Unofficial Patch's and the Preludes': 5 s, the slow healing at 8%.
    formats::StatDef* active = nullptr;
    for (auto& category : rules.stats) {
        for (auto& d : category.stats) {
            if (formats::iequals(d.internal_name, "Active_Blood_Healing")) {
                active = &d;
            }
        }
    }
    REQUIRE(active);
    active->initial_durations.assign(5, 5.0f);
    std::erase(active->inc_predependencies, "Health > 0");
    formats::TraitEffectGroup group;
    group.internal_name = "Discipline (Blood_Heal)";
    group.effects.push_back({"VampHeal_Type", "Duration 8%", {}, {}, {}});
    rules.trait_effects.push_back(group);

    SUBCASE("at once, evenly, the same at any frame rate and wherever the slow healing was") {
        for (const double frame : {1.0 / 30, 1.0 / 60, 1.0 / 240}) {
            Play p(bsp, rules, 80, 0);
            CHECK(activate_discipline(*p.c, "Blood_Healing") == Activation::Activated);
            CHECK(p.blood() == 9);
            CHECK(p.health() == 80); // No burst.
            p.run(0.1, frame);
            CHECK(p.health() == 79); // The first point at once.
            p.run(0.9, frame);
            CHECK(p.health() == doctest::Approx(73).epsilon(0.02)); // One each 0.16 s.
            p.run(4.1, frame);
            const int healed = 80 - p.health();
            CHECK(healed >= 31);
            CHECK(healed <= 33);
            CHECK(p.c->own("Active_Blood_Healing") == 0);
            CHECK(p.blood() == 9);
        }
    }
    SUBCASE("aggravated damage: two blood points, 2.2 times as slowly") {
        Play p(bsp, rules, 60, 60);
        CHECK(activate_discipline(*p.c, "Blood_Healing") == Activation::Activated);
        CHECK(p.blood() == 8);
        p.run(5.1, 1.0 / 60);
        CHECK(60 - p.health() >= 15);
        CHECK(60 - p.health() <= 16);
        CHECK(p.c->current("Health_Aggravated_Dmg") == p.health());
        // One left is not enough, and goes nowhere.
        p.c->set("BloodPool", 1);
        CHECK(activate_discipline(*p.c, "Blood_Healing") == Activation::Conditions);
        CHECK(p.blood() == 1);
        CHECK(p.c->own("Active_Blood_Healing") == 0);
    }
    SUBCASE("again while it lasts: as long again; unhurt, nothing") {
        Play p(bsp, rules, 90, 0);
        CHECK(activate_discipline(*p.c, "Blood_Healing") == Activation::Activated);
        p.run(2.0, 1.0 / 60);
        CHECK(activate_discipline(*p.c, "Blood_Healing") == Activation::Renewed);
        CHECK(p.blood() == 8);
        CHECK(p.c->discipline_time["Active_Blood_Healing"].remaining == doctest::Approx(8.0));
        p.run(8.1, 1.0 / 60);
        CHECK(90 - p.health() >= 62);
        CHECK(90 - p.health() <= 65);
        CHECK(p.c->own("Active_Blood_Healing") == 0);

        Play whole(bsp, rules, 0, 0);
        CHECK(activate_discipline(*whole.c, "Blood_Healing") == Activation::Silent);
        CHECK(whole.blood() == 10);
        CHECK(whole.c->own("Active_Blood_Healing") == 0);
    }
    SUBCASE("blows do not stop it") {
        Play p(bsp, rules, 60, 0);
        CHECK(activate_discipline(*p.c, "Blood_Healing") == Activation::Activated);
        for (int i = 0; i < 50; ++i) { // A blow each tenth of a second, sooner than each point.
            p.run(0.1, 1.0 / 60);
            p.player->hurt(p.world, 0.0f, 0);
        }
        CHECK(60 - p.health() >= 30);
    }
    SUBCASE("a power that takes blood of its own is not charged twice") {
        active->actions.push_back({});
        active->actions.back().triggers = "Inc";
        active->actions.back().value = ">0";
        active->actions.back().stat = "BloodPool -1";
        Play p(bsp, rules, 60, 0);
        CHECK(activate_discipline(*p.c, "Blood_Healing") == Activation::Activated);
        CHECK(p.blood() == 9);
        Play a(bsp, rules, 60, 60);
        CHECK(activate_discipline(*a.c, "Blood_Healing") == Activation::Activated);
        CHECK(a.blood() == 8);
    }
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

TEST_CASE("Damage: a blow on Fortitude shows and sounds, a Blood Shield struck shows brighter") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_files(&fs);
    world.set_player_character(Character::from_template(rules, "Player_Ventrue", 1));
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);
    Character& c = *player.character();
    using Flash = World::StruckFlash;
    const auto soaks = [&] {
        std::size_t n = 0;
        for (const auto& [id, s] : world.sounds()) {
            const std::string path = formats::normalize_game_path(s.path);
            n += path.find("disciplines/fortitude/soak_") != std::string::npos;
        }
        return n;
    };
    // Without Fortitude a blow shows nothing of it.
    player.hurt(world, 1.0f, 0);
    CHECK(world.struck_flash(player.id()) == Flash::None);
    CHECK(soaks() == 0);
    CHECK(world.struck_flashing().empty());

    // With it: the body hard for a fifth of a second, and one of the
    // discipline's three soak sounds, at the body (75 dB: attenuation 0.8).
    c.set("Fortitude", 2);
    c.set("BloodPool", 10);
    REQUIRE(activate_discipline(c, "Fortitude") == Activation::Activated);
    REQUIRE(impact_fortitude_soak(c));
    player.hurt(world, 1.0f, 0);
    CHECK(world.struck_flash(player.id()) == Flash::Fortitude);
    CHECK(world.struck_flashing() == std::vector<EntityId>{player.id()});
    REQUIRE(soaks() == 1);
    for (const auto& [id, s] : world.sounds()) {
        if (formats::normalize_game_path(s.path).find("soak_") != std::string::npos) {
            CHECK(s.source == player.id());
            CHECK(s.soundlevel == 75);
            CHECK(s.volume == doctest::Approx(1.0f));
        }
    }
    world.advance(0.15);
    CHECK(world.struck_flash(player.id()) == Flash::Fortitude);
    world.advance(0.1);
    CHECK(world.struck_flash(player.id()) == Flash::None);
    CHECK(world.struck_flashing().empty());
    // A blow of dice shows and sounds whatever the dice come to; no dice, nothing.
    const std::size_t before = soaks();
    player.hurt(world, DiceDamage{DamageKind::Bashing, 0, 0});
    CHECK(world.struck_flash(player.id()) == Flash::None);
    player.hurt(world, DiceDamage{DamageKind::Bashing, 1, 0});
    CHECK(world.struck_flash(player.id()) == Flash::Fortitude);
    CHECK(soaks() >= before); // (An earlier one may have ended.)
    // Fortitude ending takes the look with it at once.
    end_all_disciplines(c);
    CHECK(world.struck_flash(player.id()) == Flash::None);

    // A Blood Shield (a kindred's HealthBuffer): struck, brighter for as
    // long; Fortitude's goes before it.
    c.set("HealthBuffer", 80);
    player.hurt(world, 1.0f, 0);
    CHECK(world.struck_flash(player.id()) == Flash::BloodShield);
    world.advance(0.25);
    CHECK(world.struck_flash(player.id()) == Flash::None);
    c.set("BloodPool", 10);
    REQUIRE(activate_discipline(c, "Fortitude") == Activation::Activated);
    player.hurt(world, 1.0f, 0);
    CHECK(world.struck_flash(player.id()) == Flash::Fortitude);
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

TEST_CASE("Damage: melee blows, as the original rolls them") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const HealthRules& h = rules.health;
    CHECK(h.soak_difficulty_npc == 7);
    CHECK(h.defense_difficulty_pc == 3);
    CHECK(h.defense_difficulty_npc == 7);
    CHECK(h.defender_dodge_attack == -3);
    CHECK(h.defender_block_stagger == 4);

    // The fists: lethality 8, skill 1, two bashing dice of Unarmed.
    const auto fists = rules.item_defs.find("item_w_fists");
    REQUIRE(fists != rules.item_defs.end());
    CHECK(fists->second.knockback_chance == doctest::Approx(0.3f));
    REQUIRE(fists->second.activations.size() == 1);
    const MeleeWeapon weapon = MeleeWeapon::from_activation(fists->second.activations[0]);
    CHECK(weapon.base_lethality == 8);
    CHECK(weapon.skill_requirement == 1);
    CHECK(weapon.feat == "Close_Combat_Brawl");
    CHECK(weapon.damage.kind == DamageKind::Bashing);
    CHECK(weapon.damage.dice == 2);

    // A Brujah of Strength 2 and Brawl 1 attacks at 8 + 3 + 1 - 1, every
    // time: the clan's effect adds one to Close_Combat_Brawl. Without it
    // (the worked numbers below), 10.
    Character me = Character::from_template(rules, "Player_Brujah", 1);
    me.set("Strength", 2);
    me.set("Brawl", 1);
    CHECK(melee_attack_value(me, weapon) == 11);
    me.remove_effect("Clan (Brujah)");
    CHECK(melee_attack_value(me, weapon) == 10);
    me.add_effect("Discipline (Potence)"); // Strength +1.
    CHECK(melee_attack_value(me, weapon) == 11);
    me.remove_effect("Discipline (Potence)");

    // The tutorial's thug: a mortal, so mortals' soak feats.
    Character thug = Character::from_template(rules, "TutorialThug", 1);
    thug.npc = true;
    CHECK_FALSE(thug.kindred);
    CHECK(thug.current("Max_Health") == 20);
    CHECK(soak_feat(DamageKind::Bashing, 0, false) == "Soak_vs_Bashing");
    CHECK(soak_difficulty(thug) == 7);
    CHECK(defense_difficulty(me) == 3);

    // The margin's reactions: rules.txt's thresholds, each "this or less".
    CHECK(defender_reaction(h, -3) == DefenderReaction::DodgeAttack);
    CHECK(defender_reaction(h, -2) == DefenderReaction::Dodge);
    CHECK(defender_reaction(h, -1) == DefenderReaction::Dodge);
    CHECK(defender_reaction(h, 0) == DefenderReaction::Block);
    CHECK(defender_reaction(h, 1) == DefenderReaction::Block);
    CHECK(defender_reaction(h, 4) == DefenderReaction::BlockStagger);
    CHECK(defender_reaction(h, 5) == DefenderReaction::Hit);
    CHECK(attacker_reaction(h, -3) == AttackerReaction::BlockedMajor);
    CHECK(attacker_reaction(h, -1) == AttackerReaction::Blocked);
    CHECK(attacker_reaction(h, 0) == AttackerReaction::Hit);

    // Damage: the margin as hits, less the soak rolled (counted twice),
    // times the weapon's number, the fists' 2.
    CHECK(weapon_number(&me, weapon) == 2);
    CHECK(melee_damage(thug, {10, 1, 1}, weapon.damage) == 14.0f);
    CHECK(melee_damage(thug, {2, 3, 1}, weapon.damage) == 0.0f); // One hit, soaked.
    CHECK(melee_damage(thug, {2, 3, 0}, weapon.damage) == 2.0f);
    thug.damage_filter[0] = 0.5f;
    CHECK(melee_damage(thug, {10, 1, 1}, weapon.damage) == 7.0f);
    thug.damage_filter[0] = 1.0f;
    CHECK(melee_damage(thug, {10, 1, 1}, {DamageKind::Aggravated, 2, damage_bits::Burn}) == 16.0f);

    // Rolled: two defence dice (Dodge 0 + Wits 2) and one soak die (Stamina
    // 1) at 7. Nearly every blow lands, for about 16.7 of the thug's 20.
    std::mt19937 rng(7);
    int landed = 0;
    double total = 0;
    for (int i = 0; i < 4000; ++i) {
        const MeleeRoll roll = roll_melee(me, thug, weapon, rng);
        CHECK(roll.attack == 10);
        if (!avoids(defender_reaction(h, roll.margin()))) {
            ++landed;
        }
        total += melee_damage(thug, roll, weapon.damage);
    }
    CHECK(landed > 3900);
    CHECK(total / 4000 == doctest::Approx(16.68).epsilon(0.04));

    // In the tutorial: NPCs' sheets from their stattemplate.
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    world.spawn_player();
    world.advance(0.1);
    const auto one = [&](std::string_view name) {
        const auto ids = world.find_by_name(name);
        REQUIRE(ids.size() == 1);
        return ids[0];
    };
    const EntityId bat = one("thug_2"), gun = one("thug_3"), jack = one("Jack");
    REQUIRE(world.character(bat));
    CHECK(world.character(bat)->npc);
    CHECK(hit_points(*world.character(bat)) == 20);
    CHECK(world.character(jack)->current("Max_Health") > 20);
    CHECK_FALSE(world.character(world.player()->id()));
    for (const EntityId id : world.find_by_class("npc_maker")) {
        CHECK_FALSE(world.character(id));
    }
    // Only one holding a melee weapon, facing the blow, dodges or blocks.
    const auto ahead = [&](EntityId id, float distance) {
        const Entity* e = world.entity(id);
        const float yaw = e->yaw() * 3.14159265f / 180.0f;
        const formats::Vec3 at = e->position();
        return formats::Vec3{at[0] + distance * std::cos(yaw), at[1] + distance * std::sin(yaw), at[2]};
    };
    CHECK(world.can_block(bat, ahead(bat, 40)));
    CHECK_FALSE(world.can_block(bat, ahead(bat, -40)));
    CHECK_FALSE(world.can_block(gun, ahead(gun, 40)));
    CHECK_FALSE(world.can_block(jack, ahead(jack, 40)));
    // Killed, the thug fires OnDeath; then nothing more happens to it.
    std::vector<std::string> fired;
    world.set_trace([&](const TraceEntry& t) {
        if (t.caller == gun) {
            fired.emplace_back(t.input);
        }
    });
    CHECK_FALSE(world.hurt_npc(gun, 12.0f, 0, world.player()->id()));
    CHECK(world.hurt_npc(gun, 9.0f, 0, world.player()->id()));
    CHECK(dead(*world.character(gun)));
    CHECK_FALSE(world.can_block(gun, ahead(gun, 40)));
    CHECK_FALSE(world.hurt_npc(gun, 9.0f, 0, world.player()->id()));
    world.advance(1.0);
    CHECK_FALSE(fired.empty());

    // NPCs stand in the player's way: walking at Jack stops a hull's
    // width short of him, the dead thug lets the player through.
    Player& player = *world.player();
    const formats::Vec3 at = world.entity(jack)->position();
    REQUIRE(player.teleport(world, {at[0], at[1] + 80, at[2]}));
    for (int i = 0; i < 120; ++i) {
        player.move(world, {.forward = 1, .yaw = -90}, 1.0f / 60.0f);
    }
    CHECK(player.feet()[1] - at[1] == doctest::Approx(29).epsilon(0.05));
    CHECK(npc_solid_class("npc_VHumanCombatant"));
    CHECK_FALSE(npc_solid_class("npc_VRat"));
    CHECK_FALSE(npc_character_class("npc_VCamera"));
    const formats::Vec3 g = world.entity(gun)->position();
    const Trace through = world.trace({g[0] - 60, g[1], g[2] + 36}, {g[0] + 60, g[1], g[2] + 36}, {-16, -16, 0},
                                      {16, 16, 36}, contents::Monster);
    CHECK(through.fraction == 1.0f);
}

TEST_CASE("Damage: a throw is won by the weapon's chance, Strength against Stamina") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto chance = [&](const char* item) {
        const auto def = rules.item_defs.find(item);
        REQUIRE(def != rules.item_defs.end());
        return def->second.knockback_chance;
    };
    // The items' own, which the original reads and does not use.
    CHECK(chance("item_w_sledgehammer") == doctest::Approx(0.9f));
    CHECK(chance("item_w_bush_hook") == doctest::Approx(0.6f));
    CHECK(chance("item_w_baseball_bat") == doctest::Approx(0.4f));
    CHECK(chance("item_w_fists") == doctest::Approx(0.3f));
    CHECK(chance("item_w_tire_iron") == doctest::Approx(0.1f));
    CHECK(chance("item_w_fireaxe") == doctest::Approx(0.05f));
    CHECK(chance("item_w_katana") == 0.0f);
    CHECK(chance("item_w_knife") == 0.0f);

    Character a = Character::from_template(rules, "Player_Brujah", 1), v = Character::from_template(rules, "DowntownThug", 0);
    const auto with = [&](int strength, int stamina, const char* item) {
        a.set("Strength", strength);
        v.set("Stamina", stamina);
        return throw_chance(chance(item), a, v);
    };
    CHECK(with(3, 3, "item_w_fists") == doctest::Approx(0.3f));
    CHECK(with(5, 3, "item_w_fists") == doctest::Approx(0.5f));
    CHECK(with(2, 4, "item_w_fists") == doctest::Approx(0.1f));
    CHECK(with(1, 5, "item_w_fists") == 0.0f);
    CHECK(with(5, 1, "item_w_sledgehammer") == 1.0f);
    CHECK(with(3, 3, "item_w_katana") == doctest::Approx(0.1f)); // None of its own.

    // The game's NPCs, struck by a new character's Strength of 2: how
    // often the fists throw them.
    std::map<int, int> stamina;
    float sum = 0;
    int count = 0;
    a.set("Strength", 2);
    for (const auto& t : rules.templates) {
        const Character c = Character::from_template(rules, t.template_name, 0);
        ++stamina[c.current("Stamina")];
        sum += throw_chance(0.3f, a, c);
        ++count;
    }
    std::string spread;
    for (const auto& [value, n] : stamina) {
        spread += " " + std::to_string(value) + ": " + std::to_string(n);
    }
    MESSAGE("Stamina over " << count << " templates:" << spread << "; the fists at Strength 2 throw "
                            << 100.0f * sum / static_cast<float>(std::max(count, 1)) << "% on average");
}

TEST_CASE("Damage: a blast throws at its damage times 50, within 200 and 1000") {
    CHECK(sim::blast_throw_speed(1.0f) == doctest::Approx(200.0f));
    CHECK(sim::blast_throw_speed(4.0f) == doctest::Approx(200.0f));
    CHECK(sim::blast_throw_speed(10.0f) == doctest::Approx(500.0f));
    CHECK(sim::blast_throw_speed(30.0f) == doctest::Approx(1000.0f));
}

TEST_CASE("Damage floaters: the queue, the colours, the rise and the fade") {
    using game::DamageFloaters;
    // Yellow from 90 hundredths of health up; below it from red by the health.
    CHECK(DamageFloaters::colour(100) == std::array<float, 3>{1.0f, 200.0f / 255.0f, 0.0f});
    CHECK(DamageFloaters::colour(90) == std::array<float, 3>{1.0f, 200.0f / 255.0f, 0.0f});
    CHECK(DamageFloaters::colour(75) == std::array<float, 3>{1.0f, 150.0f / 255.0f, 0.0f});
    CHECK(DamageFloaters::colour(0) == std::array<float, 3>{1.0f, 0.0f, 0.0f});
    CHECK(DamageFloaters::distance_fraction(64.0f) == doctest::Approx(0.0f));
    CHECK(DamageFloaters::distance_fraction(800.0f) == doctest::Approx(1.0f));

    DamageFloaters floaters;
    int health = 95;
    const auto eyes = [](sim::EntityId id) -> std::optional<formats::Vec3> {
        return id == 9 ? std::nullopt : std::optional(formats::Vec3{0, 0, 64});
    };
    const auto left = [&](sim::EntityId) { return health; };
    const formats::Vec3 view{432.0f, 0, 64}; // 432 units off: half way between 64 and 800.
    // Two hits on one victim at once: the later goes first, the other 0.2 s on.
    floaters.hit(1, 13, 0.0);
    floaters.hit(1, 1600, 0.0); // More than three digits hold: 999.
    floaters.hit(9, 5, 0.0);    // A victim that is gone: nothing.
    floaters.update(0.0, eyes, left, view);
    auto drawn = floaters.drawn(0.0);
    REQUIRE(drawn.size() == 1);
    CHECK(drawn[0].amount == 999);
    CHECK(drawn[0].colour[1] == doctest::Approx(200.0f / 255.0f));
    CHECK(drawn[0].scale == doctest::Approx(0.6f));    // 0.3 + 0.6 t.
    CHECK(drawn[0].spacing == doctest::Approx(6.5f));  // 5 + 3 t.
    CHECK(drawn[0].position[2] == doctest::Approx(64.0f));
    health = 40;
    floaters.update(0.1, eyes, left, view);
    CHECK(floaters.drawn(0.1).size() == 1);
    floaters.update(0.2, eyes, left, view);
    drawn = floaters.drawn(0.2);
    REQUIRE(drawn.size() == 2);
    CHECK(drawn[1].amount == 13);
    CHECK(drawn[1].colour[1] == doctest::Approx(80.0f / 255.0f)); // The health as it is when it goes.
    // Straight up at 50 + 50 t a second; whole for half its 0.7 + 0.3 t s, then fading.
    CHECK(drawn[0].position[2] == doctest::Approx(64.0f + 75.0f * 0.2f));
    CHECK(drawn[0].alpha == 1.0f);
    floaters.update(0.6375, eyes, left, view);
    drawn = floaters.drawn(0.6375);
    REQUIRE(drawn.size() == 2);
    CHECK(drawn[0].alpha == doctest::Approx(0.5f)); // Three quarters through its 0.85 s.
    floaters.update(0.86, eyes, left, view);
    CHECK(floaters.drawn(0.86).size() == 1);
    floaters.update(1.2, eyes, left, view);
    CHECK(floaters.drawn(1.2).empty());
}

// Kindred burn to ash as they die (docs/scripting/damage.md#burning-death):
// the templates' Has_Burning_Death, or Kindred without Disallow_Kindred_Death
// (vampire.dll 0x10207df0); the body is the client's to burn, with a
// skeleton by its sex, the sound plays and the body goes 10 s later.
TEST_CASE("Damage integration: a kindred burns to ash as it dies, its body gone 10 s later") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    const Rules rules = Rules::load(gfs);
    CHECK(Character::from_template(rules, "TutorialShovelhead", 1).burning_death); // Kindred 1.
    CHECK_FALSE(Character::from_template(rules, "TutorialThug", 1).burning_death);  // Kindred 0.
    CHECK_FALSE(Character::from_template(rules, "NPCGeneric", 1).burning_death);
    CHECK(Character::from_template(rules, "Player_Brujah", 1).burning_death);

    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    World& w = session.world();
    (void)w.take_burnings();
    const EntityId sabbat = w.find("sabbat_redshirt_1").front();
    REQUIRE(w.hurt_npc(sabbat, 10000.0f, 0, kNoEntity));
    const auto burnings = w.take_burnings();
    REQUIRE(burnings.size() == 1);
    CHECK(burnings[0].body == sabbat);
    CHECK(burnings[0].skeleton == "models/character/npc/common/skeleton/skeleton_male.mdl");
    CHECK(w.take_burnings().empty());
    w.advance(9.9);
    CHECK_FALSE(w.entity(sabbat)->removed());
    w.advance(0.2);
    CHECK(w.entity(sabbat)->removed());
}

// The clan's template says it, not the sheet's stats, which are all a save
// holds: until 2026-12-29 a loaded player lay whole (the owner's report).
TEST_CASE("Damage integration: the player burns to ash after a load too") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::SessionOptions options;
    options.clan = "Gangrel";
    game::Session session(gfs, options);
    session.start("sp_tutorial_1");
    const std::string saved = session.save_game({0.0f, 0.0f}, "burning");
    session.load_game(saved);
    World& w = session.world();
    REQUIRE(w.player()->character());
    CHECK(w.player()->character()->clan() == "Gangrel");
    CHECK(w.player()->character()->kindred);
    CHECK(w.player()->character()->burning_death);
    (void)w.take_burnings();
    REQUIRE(w.player()->kill(w));
    const auto burnings = w.take_burnings();
    REQUIRE(burnings.size() == 1);
    CHECK(burnings[0].body == w.player()->id());
}

// BurnPeel's look as the body burns (render fx 27, client.dll 0x10092ddb;
// stdshader_dx8's BurnPeel): the fade 1 - t/2 over 2 s; a pixel the skin
// over alpha 0.5, the charred noise down to 0.35, nothing below.
TEST_CASE("Damage: a burning body's fade and BurnPeel's pixels") {
    CHECK(render::burn_fade(-1.0f) == 1.0f);
    CHECK(render::burn_fade(0.0f) == 1.0f);
    CHECK(render::burn_fade(1.0f) == doctest::Approx(0.5f));
    CHECK(render::burn_fade(2.0f) == 0.0f);
    CHECK(render::burn_fade(5.0f) == 0.0f);
    using P = render::BurnPixel;
    CHECK(render::burn_pixel(1.0f, 1.0f, 0.0f) == P::Skin);
    CHECK(render::burn_pixel(0.45f, 1.0f, 0.0f) == P::Charred);
    CHECK(render::burn_pixel(0.45f, 1.0f, 0.1f) == P::Skin);
    CHECK(render::burn_pixel(0.3f, 1.0f, 0.0f) == P::Gone);
    CHECK(render::burn_pixel(0.3f, 1.0f, 0.1f) == P::Charred);
    // Wholly faded, the noise alone (at most 33/255) never shows.
    CHECK(render::burn_pixel(0.0f, 1.0f, 33.0f / 255.0f) == P::Gone);
}

// DmgSpecialInfo (GetSpecialDamageModifier 0x1033d9d0, 0x1022fcda,
// ApplySpecialDamageModifier 0x1033db30).
TEST_CASE("Damage: Strauss's talisman halves what a gargoyle does, and nothing else's") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto& talisman = rules.item_defs.at("item_p_gargoyle_talisman").special_damage;
    CHECK(talisman.critter == "npc_VGargoyle");
    CHECK(talisman.percent == 50);
    CHECK_FALSE(talisman.sound.empty());

    Character me = Character::from_template(rules, "Player_Ventrue", 1);
    CHECK(sim::special_damage(me, "npc_VGargoyle") == 0);
    me.items["item_p_gargoyle_talisman"] = 1;
    CHECK(sim::special_damage(me, "npc_VGargoyle") == 50);
    CHECK(sim::special_damage(me, "npc_VHuman") == 0);

    // Of what is left after the soak, in whole points: 10 less 3 is 7, of
    // which 3.
    MeleeRoll roll;
    roll.attack = 10;
    roll.defense = 0;
    roll.soak = 3;
    const DiceDamage damage{DamageKind::Lethal, 1, 0};
    const float whole = melee_damage(me, roll, damage);
    REQUIRE(whole > 1.0f);
    CHECK(melee_damage(me, roll, damage, 1.0f, 100) == doctest::Approx(whole));
    CHECK(melee_damage(me, roll, damage, 1.0f, 50) ==
          doctest::Approx(static_cast<float>(static_cast<int>(whole) * 50 / 100)));

    // In a world: heard on the carrier, and marked for the impact, until a
    // blow it is no good against.
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_files(&fs);
    world.set_player_character(me);
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);
    Character& c = *player.character();
    const EntityId gargoyle = world.create({{"classname", "npc_VGargoyle"}, {"origin", "0 0 0"}});
    const EntityId other = world.create({{"classname", "npc_VHumanCombatant"}, {"origin", "0 0 0"}});
    REQUIRE(gargoyle != kNoEntity);
    REQUIRE(other != kNoEntity);
    const auto heard = [&] {
        std::size_t n = 0;
        for (const auto& [id, s] : world.sounds()) {
            n += formats::normalize_game_path(s.path).find("bloodhealing_activate") != std::string::npos &&
                 s.source == player.id();
        }
        return n;
    };
    CHECK(world.special_damage(player.id(), other) == 0);
    CHECK((c.misc_flags & Character::kSpecialHit) == 0);
    CHECK(heard() == 0);
    CHECK(world.special_damage(player.id(), gargoyle) == 50);
    CHECK((c.misc_flags & Character::kSpecialHit) != 0);
    CHECK(heard() == 1);
    CHECK(impact_material('F', ImpactOutcome::Crit, &c) == 'Q');
    CHECK(world.special_damage(player.id(), other) == 0);
    CHECK((c.misc_flags & Character::kSpecialHit) == 0);
    CHECK(impact_material('F', ImpactOutcome::Crit, &c) == 'F');
}

// DamageFlinch (0x103229d0), its three slots (0x10099690).
TEST_CASE("Damage: a character struck jerks, three times at once, but not the dead") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_files(&fs);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);
    const EntityId npc = world.create({{"classname", "npc_VHumanCombatant"},
                                       {"origin", "0 0 0"},
                                       {"angles", "0 90 0"},
                                       {"model", "models/character/npc/common/cop/cop.mdl"},
                                       {"stattemplate", "Nobody"}});
    REQUIRE(npc != kNoEntity);
    REQUIRE(world.character(npc));
    CHECK(world.flinches(npc).empty());
    // Struck from behind (it faces +y, the blow goes +y): 0 degrees, 30 off
    // at most; the head and the body about as often.
    int heads = 0;
    for (int k = 0; k < 200; ++k) {
        world.flinch(npc, {0.0f, 10.0f, 0.0f});
        const auto now = world.flinches(npc);
        REQUIRE_FALSE(now.empty());
        const auto last = std::max_element(now.begin(), now.end(),
                                           [](const auto& a, const auto& b) { return a.serial < b.serial; });
        CHECK(std::abs(last->yaw) <= 30.0f);
        heads += last->head;
    }
    CHECK(heads > 60);
    CHECK(heads < 140);
    CHECK(world.flinches(npc).size() == World::kFlinches);
    // From its left side to its right: -90.
    world.advance(0.5);
    CHECK(world.flinches(npc).empty()); // Over in 0.4 s.
    world.flinch(npc, {10.0f, 0.0f, 0.0f});
    REQUIRE(world.flinches(npc).size() == 1);
    CHECK(world.flinches(npc)[0].yaw == doctest::Approx(-90.0f).epsilon(0.34));
    // The player too; the dead no more.
    world.flinch(player.id(), {1.0f, 0.0f, 0.0f});
    CHECK(world.flinches(player.id()).size() == 1);
    world.advance(0.5);
    world.hurt_npc(npc, 1000.0f, 0, player.id());
    REQUIRE(dead(*world.character(npc)));
    world.flinch(npc, {10.0f, 0.0f, 0.0f});
    CHECK(world.flinches(npc).empty());
}

TEST_CASE("Damage: a Dmg naming a stat adds the attacker's value of it to a blow's dice") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    // CVDmg_t::Parse: "Strength 1 Aggravated Close_Combat_Brawl
    // DMG_SUPERCLAWBITE", a stat before the number.
    const auto head = rules.item_defs.find("item_w_wolf_head");
    REQUIRE(head != rules.item_defs.end());
    REQUIRE_FALSE(head->second.activations.empty());
    const MeleeWeapon w = MeleeWeapon::from_activation(head->second.activations[0]);
    CHECK(w.dice_stat == "Strength");
    CHECK(w.damage.dice == 1);
    CHECK(w.damage.kind == DamageKind::Aggravated);
    CHECK(w.feat == "Close_Combat_Brawl");
    CHECK(w.damage.bits == damage_bits::SuperClawBite);
    // SetSrc: the attacker's Strength onto the number.
    Character me = Character::from_template(rules, "Player_Brujah", 1);
    me.set("Strength", 3);
    CHECK(blow_dice(&me, w) == 4);
    CHECK(blow_dice(nullptr, w) == 1);
    CHECK(weapon_number(&me, w) == 7); // 1 and the Strength, and the Strength again.
    // The fists name none: their 2 whatever the Strength.
    const auto fists = rules.item_defs.find("item_w_fists");
    REQUIRE(fists != rules.item_defs.end());
    const MeleeWeapon f = MeleeWeapon::from_activation(fists->second.activations[0]);
    CHECK(f.dice_stat.empty());
    CHECK(blow_dice(&me, f) == 2);
    CHECK(weapon_number(&me, f) == 2);
    // At a thing: the number times itself, at least Potence's level times
    // it, a club's twice that at what CBreakableProp is under.
    CHECK(blow_points(&me, f, true) == 4.0f);
    const auto of = [&](const char* item) { return MeleeWeapon::from_activation(rules.item_defs.at(item).activations[0]); };
    CHECK(blow_points(&me, of("item_w_bush_hook"), true) == 16.0f);
    CHECK(blow_points(&me, of("item_w_baseball_bat"), true) == 8.0f);
    CHECK(blow_points(&me, of("item_w_baseball_bat"), false) == 4.0f);
    set_scripted_discipline(me, "potence", 5);
    CHECK(blow_points(&me, f, true) == 10.0f);
}

TEST_CASE("Damage: a blow does what goes through times its weapon's number, through a staggering block too") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    Character them = Character::from_template(rules, "NPCGeneric", 1);
    them.damage_filter = {1, 1, 1, 1};
    them.set("Automatic_Soak_Successes", 0);
    const auto of = [&](const char* item) { return MeleeWeapon::from_activation(rules.item_defs.at(item).activations[0]); };
    const MeleeRoll roll{10, 2, 1}; // 7 through the defence and the soak, 6 past the soak again.
    CHECK(melee_damage(them, roll, of("item_w_fists").damage) == 12.0f);
    CHECK(melee_damage(them, roll, of("item_w_katana").damage) == 18.0f);
    CHECK(melee_damage(them, roll, of("item_w_bush_hook").damage) == 24.0f);
    CHECK(melee_damage(them, roll, of("item_w_sheriff_sword").damage) == 7.0f); // 1, and aggravated.
    // Avoided: a margin over 0 still hurts, one of 0 or less does not.
    const DiceDamage hook = of("item_w_bush_hook").damage;
    REQUIRE(avoids(defender_reaction(rules.health, 4)));
    CHECK(avoided_damage(them, {6, 2, 0}, hook) == 16.0f);
    CHECK(avoided_damage(them, {2, 2, 0}, hook) == 0.0f);
    CHECK(avoided_damage(them, {2, 5, 0}, hook) == 0.0f);
    CHECK(avoided_damage(them, {2, 2, 0, 3}, hook) == 12.0f); // Potence's 3, through the block.
    CHECK(avoided_damage(them, {2, 5, 0, 3}, hook) == 0.0f);  // Dodged, it misses.
}

TEST_CASE("Damage integration: HurtNow, a second's worth at once from an enabled trigger_hurt, one strike from a disabled one") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto stay = [](World& world, Player& player, double seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            world.advance(1.0 / 60.0);
            player.move(world, {}, 1.0f / 60.0f);
        }
    };
    {
        // The tutorial's fire (5 a second, enabled): HurtAllTouchers(1.0)
        // (vampire.dll 0x101c6670, 0x101c6550).
        const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
        World world(bsp);
        world.set_rules(&rules);
        world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        Player& player = world.spawn_player();
        world.advance(0.1);
        const Entity* fire = nullptr;
        for (const EntityId id : world.find_by_class("trigger_hurt")) {
            const Entity* e = world.entity(id);
            if (e->number("damage") == 5 && dynamic_cast<const Trigger*>(e)->active()) {
                fire = e;
            }
        }
        REQUIRE(fire);
        REQUIRE(player.teleport(world, floor_centre(bsp, *fire)));
        stay(world, player, 1.0);
        const Character& c = *player.character();
        REQUIRE(c.current("Health") == 15);
        REQUIRE(world.fire_input(fire->id(), "HurtNow", "", kNoEntity, kNoEntity));
        CHECK(c.current("Health") == 20);
        // Fortitude 5 takes half of it (OpenBL's; test_fortitude.cpp): of 5
        // and 5, 2 and 3.
        Character& me = *player.character();
        me.set("Fortitude", 5);
        me.set("BloodPool", 10);
        REQUIRE(activate_discipline(me, "Fortitude") == Activation::Activated);
        REQUIRE(world.fire_input(fire->id(), "HurtNow", "", kNoEntity, kNoEntity));
        CHECK(c.current("Health") == 22);
        REQUIRE(world.fire_input(fire->id(), "HurtNow", "", kNoEntity, kNoEntity));
        CHECK(c.current("Health") == 25);
    }
    {
        // The Fu lab's lightning (strike_hurt: 2 a second, starts disabled):
        // enabled, a tenth of a second later three seconds' worth to those
        // inside, and disabled again (the think at 0x101c63d0).
        const auto bsp = formats::parse_bsp(*fs.read("maps/ch_fulab_1.bsp"));
        World world(bsp);
        world.set_rules(&rules);
        world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        Player& player = world.spawn_player();
        world.advance(0.1);
        const auto ids = world.find_by_name("strike_hurt");
        REQUIRE(ids.size() == 1);
        const Trigger* strike = dynamic_cast<const Trigger*>(world.entity(ids.front()));
        REQUIRE(strike);
        CHECK_FALSE(strike->active());
        REQUIRE(player.teleport(world, floor_centre(bsp, *strike)));
        const Character& c = *player.character();
        stay(world, player, 1.0);
        const int before = c.current("Health");
        REQUIRE(world.fire_input(strike->id(), "HurtNow", "", kNoEntity, kNoEntity));
        CHECK(strike->active());
        stay(world, player, 0.05);
        CHECK(c.current("Health") == before); // Entering it does not hurt: the strike does.
        stay(world, player, 0.2);
        const int struck = c.current("Health");
        MESSAGE("the strike: " << struck - before << " damage");
        CHECK(struck > before);
        CHECK_FALSE(strike->active());
        stay(world, player, 3.5);
        CHECK(c.current("Health") <= struck);
    }
}

TEST_CASE("Damage: an NPC defends better against a move it has just seen, and forgets it") {
    openbl::sim::MoveMemory m;
    CHECK(m.bonus("jab", 10.0) == 0); // Never seen.
    m.note("jab", 10.0);
    CHECK(m.bonus("jab", 10.5) == 0); // Once, as often as the least seen (none).
    m.note("jab", 10.5);
    CHECK(m.bonus("jab", 11.0) == 1); // The third.
    m.note("jab", 11.0);
    CHECK(m.bonus("jab", 11.5) == 2);
    CHECK(m.bonus("kick", 11.5) == 0);
    CHECK(m.bonus("jab", 13.99) == 2);
    CHECK(m.bonus("jab", 14.0) == 0); // Three seconds on.
    m.note("jab", 20.0);
    CHECK(m.bonus("jab", 20.5) == 3); // Not lost: once more is enough to bring it back.
    for (int i = 0; i < 20; ++i) {
        m.note("jab", 21.0);
    }
    CHECK(m.bonus("jab", 21.5) == 10); // At most.
    // Five others put it out, the one seen longest ago going first.
    for (const char* move : {"a", "b", "c", "d"}) {
        m.note(move, 22.0);
    }
    CHECK(m.bonus("jab", 22.5) == 10);
    m.note("e", 23.0);
    CHECK(m.bonus("jab", 23.5) == 0);
    CHECK(m.bonus("", 23.5) == 0);
}

TEST_CASE("Damage: a guard adds the defender's Dexterity to the defence's dice") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const openbl::vfs::GameFileSystem fs(*dir);
    const auto rules = openbl::sim::Rules::load(fs);
    const auto me = openbl::sim::Character::from_template(rules, "Player_Toreador", 1);
    const int dexterity = openbl::sim::guard_dice(me);
    CHECK(dexterity == me.trait("Dexterity").value_or(-1));
    REQUIRE(dexterity > 0);
    const openbl::sim::MeleeWeapon weapon{};
    double plain = 0, guarded = 0;
    std::mt19937 rng(3);
    for (int i = 0; i < 4000; ++i) {
        plain += openbl::sim::roll_melee(me, me, weapon, rng).defense;
        guarded += openbl::sim::roll_melee(me, me, weapon, rng, dexterity).defense;
    }
    CHECK(guarded / 4000 > plain / 4000 + 0.3 * dexterity);
}

TEST_CASE("Damage: Potence's points come through a guard and a soak, once") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const openbl::vfs::GameFileSystem fs(*dir);
    const auto rules = openbl::sim::Rules::load(fs);
    auto me = openbl::sim::Character::from_template(rules, "Player_Brujah", 1);
    auto them = openbl::sim::Character::from_template(rules, "NPCGeneric", 1);
    them.damage_filter = {1, 1, 1, 1};
    them.set("Automatic_Soak_Successes", 0);
    CHECK(openbl::sim::potence_points(me) == 0);
    const openbl::sim::DiceDamage fist{openbl::sim::DamageKind::Bashing, 2, 0};
    MeleeRoll roll;
    roll.attack = 12;
    roll.defense = 4;
    roll.soak = 5; // 3 past them, all soaked again.
    CHECK(openbl::sim::melee_damage(them, roll, fist) == 0.0f);
    CHECK(openbl::sim::blocked_damage(them, roll, fist) == 0.0f);
    roll.sure = 3;
    CHECK(openbl::sim::melee_damage(them, roll, fist) == 6.0f); // The least that goes through, times the 2.
    CHECK(openbl::sim::blocked_damage(them, roll, fist) == 6.0f);
    roll.soak = 0; // 8 past the defence: its Strength is among them already.
    CHECK(openbl::sim::melee_damage(them, roll, fist) == 16.0f);
    them.damage_filter = {0.5f, 0.5f, 0.5f, 0.5f}; // What it is made of still counts.
    roll.soak = 5;
    CHECK(openbl::sim::melee_damage(them, roll, fist) == 3.0f);
    them.damage_filter = {0.95f, 0.95f, 0.95f, 0.95f};
    roll.sure = 1;
    CHECK(openbl::sim::blocked_damage(them, roll, fist) == 2.0f);
    them.damage_filter = {0.05f, 0.05f, 0.05f, 0.05f};
    CHECK(openbl::sim::blocked_damage(them, roll, fist) == 0.0f);
    CHECK(openbl::sim::blocks(DefenderReaction::Block));
    CHECK(openbl::sim::blocks(DefenderReaction::BlockStagger));
    CHECK_FALSE(openbl::sim::blocks(DefenderReaction::Dodge));
    // The level in force is what counts.
    openbl::sim::set_scripted_discipline(me, "potence", 4);
    std::mt19937 rng(1);
    CHECK(openbl::sim::roll_melee(me, them, openbl::sim::MeleeWeapon{}, rng).sure == 4);
}
