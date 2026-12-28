#include "openbl/anim/animation.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/game/session.hpp"
#include "openbl/game/weapon_stances.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/ranged.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>

using namespace openbl;

namespace {

// The Brokk 17c's primary activation's Crosshair* keys (item_w_glock_17c).
formats::VdataFields glock() {
    return {{"CrosshairMinSize", "12"},     {"CrosshairFireSize", "44"},     {"CrosshairFireSizeMin", "44"},
            {"CrosshairWalkSizeMin", "12"}, {"CrosshairWalkSizeMax", "12"},  {"CrosshairRunSizeMin", "34"},
            {"CrosshairRunSizeMax", "44"},  {"CrosshairIncSpeedMin", "42"}, {"CrosshairIncSpeedMax", "50"},
            {"CrosshairDecSpeedMin", "7"},  {"CrosshairDecSpeedMax", "16"}, {"CrosshairFirePercent", "0.65"}};
}

} // namespace

TEST_CASE("Ranged accuracy: an activation's crosshair sizes, with vampire.dll's defaults") {
    const sim::CrosshairSizes g = sim::CrosshairSizes::from_activation(glock());
    CHECK(g.min == 12.0f);
    CHECK(g.run_max == 44.0f);
    CHECK(g.dec_max == 16.0f);
    CHECK(g.fire_percent == doctest::Approx(0.65f));
    // The crossbow gives no CrosshairFireSizeMin: 0 (and so on).
    const sim::CrosshairSizes none = sim::CrosshairSizes::from_activation({});
    CHECK(none.fire == 85.0f);
    CHECK(none.fire_min == 0.0f);
    CHECK(none.walk_min == 50.0f);
    CHECK(none.dec_min == 3.0f);
    CHECK(none.fire_percent == 1.0f);
}

TEST_CASE("Ranged accuracy: it starts at the most and settles at rest, faster with the feat") {
    const sim::CrosshairSizes g = sim::CrosshairSizes::from_activation(glock());
    sim::RangedAccuracy a;
    a.reset(0, 90);
    CHECK(a.value() == 99.0f);
    CHECK(a.spread() == doctest::Approx(0.285f));
    // Feat 0: shrinking at the slowest, 7 x 3 a second.
    a.update(g, 0.0f, 0.0f, false, 0, 90, 1.0f);
    CHECK(a.value() == doctest::Approx(99.0f - 21.0f));
    // Feat 10: 16 x 3 a second; never below the smallest.
    sim::RangedAccuracy b;
    b.reset(0, 90);
    b.update(g, 10.0f, 0.0f, false, 0, 90, 1.0f);
    CHECK(b.value() == doctest::Approx(99.0f - 48.0f));
    for (int i = 0; i < 10; ++i) {
        b.update(g, 10.0f, 0.0f, false, 0, 90, 1.0f);
    }
    CHECK(b.value() == doctest::Approx(12.0f));
    CHECK(b.shown() == 12);
}

TEST_CASE("Ranged accuracy: running and turning spread it, a shot blooms it") {
    const sim::CrosshairSizes g = sim::CrosshairSizes::from_activation(glock());
    sim::RangedAccuracy a;
    a.reset(0, 0);
    for (int i = 0; i < 20; ++i) {
        a.update(g, 0.0f, 0.0f, false, 0, 0, 1.0f);
    }
    REQUIRE(a.value() == doctest::Approx(12.0f));
    // Running (a key held, 110 or faster): towards the running size, 44 at
    // feat 0, growing at 50 x 3 a second.
    a.update(g, 0.0f, 200.0f, true, 0, 0, 0.1f);
    CHECK(a.value() == doctest::Approx(12.0f + 15.0f));
    a.update(g, 0.0f, 200.0f, true, 0, 0, 1.0f);
    CHECK(a.value() == doctest::Approx(44.0f));
    // Moving without a key held (sliding): at rest.
    a.update(g, 0.0f, 200.0f, false, 0, 0, 0.1f);
    CHECK(a.value() < 44.0f);
    // A shot: (44 - 12) x 0.65 more.
    sim::RangedAccuracy b;
    b.reset(0, 0);
    for (int i = 0; i < 20; ++i) {
        b.update(g, 0.0f, 0.0f, false, 0, 0, 1.0f);
    }
    b.fired(g, 0.0f);
    CHECK(b.value() == doctest::Approx(12.0f + 32.0f * 0.65f));
    // Turning fast enough asks for the walking size (12 here: the smallest),
    // with the .38's sizes something more.
    const sim::CrosshairSizes t = sim::CrosshairSizes::from_activation(
        {{"CrosshairMinSize", "17"}, {"CrosshairWalkSizeMin", "25"}, {"CrosshairWalkSizeMax", "30"}});
    sim::RangedAccuracy c;
    c.reset(0, 0);
    for (int i = 0; i < 40; ++i) {
        c.update(t, 0.0f, 0.0f, false, 0, 0, 1.0f);
    }
    REQUIRE(c.value() == doctest::Approx(17.0f));
    float yaw = 0;
    for (int i = 0; i < 120; ++i) {
        yaw += 360.0f / 60.0f; // A turn a second.
        c.update(t, 0.0f, 0.0f, false, 0, yaw, 1.0f / 60.0f);
    }
    CHECK(c.value() == doctest::Approx(30.0f));
}

TEST_CASE("Ranged accuracy: a shot's scatter stays within the spread") {
    std::mt19937 rng(7);
    float most = 0;
    for (int i = 0; i < 2000; ++i) {
        const auto d = sim::spread_direction({1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 0.2f, rng);
        CHECK(d[0] == 1.0f);
        most = std::max(most, std::hypot(d[1], d[2]));
    }
    CHECK(most <= 0.2f + 1e-5f);
    CHECK(most > 0.15f);
}

TEST_CASE("Ranged accuracy: the crosshairs the items name") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    // Holstered: the ring; the fists and melee weapons: none (commented out).
    CHECK(rules.item_defs.at("item_w_unarmed").sprite_crosshair == "hud/crosshairs/unarmed");
    CHECK(rules.item_defs.at("item_w_unarmed").sprite_crosshair_lit == "hud/crosshairs/unarmed_lit");
    CHECK(rules.item_defs.at("item_w_fists").sprite_crosshair.empty());
    CHECK_FALSE(rules.item_defs.at("item_w_fists").uses_accuracy_cursors);
    CHECK(rules.item_defs.at("item_w_baseball_bat").sprite_crosshair.empty());
    // The guns: the accuracy crosshair, with the defaults.
    const formats::ItemDef& g = rules.item_defs.at("item_w_glock_17c");
    CHECK(g.uses_accuracy_cursors);
    CHECK(g.sprite_crosshair.empty());
    CHECK(g.crosshair_interactive == "hud/Crosshairs/Crosshair_Interactive");
    CHECK(g.crosshair_x == "hud/Crosshairs/Crosshair_X");
    CHECK(g.crosshair_zero == "hud/Crosshairs/Crosshair_09");
    const sim::CrosshairSizes s = sim::CrosshairSizes::from_activation(g.activations.front());
    CHECK(s.min == 12.0f);
    CHECK(s.fire_percent == doctest::Approx(0.65f));
}

TEST_CASE("Recoil: an activation's kick, with vampire.dll's defaults, less with the feat") {
    const sim::GunKick none = sim::GunKick::from_activation({});
    CHECK(none.pitch_min == doctest::Approx(-0.75f));
    CHECK(none.pitch_max == doctest::Approx(-10.0f));
    CHECK(none.pitch_deviation_max == doctest::Approx(3.0f));
    CHECK(none.yaw_deviation_min == doctest::Approx(0.1f));
    // The Brokk's, without its deviations: feat 0 kicks by the Max keys,
    // feat 10 by the Min ones, feat 5 a quarter of the way (t²).
    sim::GunKick g = sim::GunKick::from_activation(
        {{"KickPitchMax", "-7.50"}, {"KickPitchMin", "-1.75"}, {"KickYawMax", "-0.75"}, {"KickYawMin", "-0.0"}});
    g.pitch_deviation_min = g.pitch_deviation_max = g.yaw_deviation_min = g.yaw_deviation_max = 0.0f;
    std::mt19937 rng(3);
    CHECK(g.roll(0.0f, rng)[0] == doctest::Approx(-7.5f));
    CHECK(g.roll(0.0f, rng)[1] == doctest::Approx(-0.75f));
    CHECK(g.roll(10.0f, rng)[0] == doctest::Approx(-1.75f));
    CHECK(g.roll(15.0f, rng)[0] == doctest::Approx(-1.75f));
    CHECK(g.roll(5.0f, rng)[0] == doctest::Approx(-7.5f + 5.75f * 0.25f));
    // The deviations: within them, either way.
    float low = 0, high = 0;
    for (int i = 0; i < 500; ++i) {
        const float p = none.roll(0.0f, rng)[0];
        CHECK(p >= -13.0f);
        CHECK(p <= -7.0f);
        low = std::min(low, p);
        high = std::max(high, p);
    }
    CHECK(low < -12.0f);
}

TEST_CASE("Recoil: the view punch springs up and back to rest") {
    sim::ViewPunch punch;
    punch.kick(-7.5f, -0.75f);
    float most = 0;
    for (int i = 0; i < 6; ++i) {
        punch.update(1.0f / 60.0f);
        most = std::min(most, punch.pitch());
    }
    CHECK(most < -1.0f);         // Up (Source's pitch: down positive).
    CHECK(punch.yaw() < 0.0f);   // And to the right.
    for (int i = 0; i < 120; ++i) {
        punch.update(1.0f / 60.0f);
    }
    CHECK(punch.pitch() == 0.0f); // At rest within two seconds.
    CHECK(punch.yaw() == 0.0f);
    // A step of 0.1 s: velocity 20 x -10 = -200 a second moves it -20,
    // then the damping (1 - 0.9) leaves -20 a second and the spring (6.5,
    // at most 2, x -20) adds 40.
    sim::ViewPunch big;
    big.kick(-10.0f, 0.0f);
    big.update(0.1f);
    CHECK(big.pitch() == doctest::Approx(-20.0f));
    big.update(0.1f);
    CHECK(big.pitch() == doctest::Approx(-20.0f + (-200.0f * 0.1f + 20.0f * 2.0f) * 0.1f));
}

TEST_CASE("Reloading: the guns' keys, and how long their view models reload") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const formats::ItemDef& ithaca = rules.item_defs.at("item_w_ithaca_m_37");
    const formats::ItemDef& glock = rules.item_defs.at("item_w_glock_17c");
    CHECK(ithaca.reload_single);
    CHECK_FALSE(glock.reload_single);
    CHECK_FALSE(rules.item_defs.at("item_w_thirtyeight").reload_single); // "0"
    CHECK(glock.item_flags == 0); // Reloads by itself when empty.
    // The reload lasts the view model's sequence (ReloadTime, 3.5, only
    // names it in the item's description): the Brokk's 70 frames at 30.
    const auto seconds = [&](const std::string& model, std::string_view activity) {
        const auto data = fs.read(model);
        REQUIRE(data);
        const formats::MdlFile mdl = formats::parse_mdl(*data);
        for (const formats::MdlSequence& seq : mdl.sequences) {
            if (formats::iequals(seq.activity_name, activity)) {
                return anim::sequence_duration(mdl, seq);
            }
        }
        return -1.0f;
    };
    CHECK(seconds(glock.view_model, "ACT_VM_RELOAD") == doctest::Approx(69.0f / 30.0f).epsilon(0.02));
    // The Ithaca: begin, a shell each, complete.
    CHECK(seconds(ithaca.view_model, "ACT_VM_RELOAD_BEGIN") > 0.0f);
    CHECK(seconds(ithaca.view_model, "ACT_VM_RELOAD") > 0.0f);
    CHECK(seconds(ithaca.view_model, "ACT_VM_RELOAD_COMPLETE") > 0.0f);
}

TEST_CASE("Shots: a gun's damage, as RangedDamage reckons it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const sim::Character player = sim::Character::from_template(rules, "Player_Brujah", 1);
    sim::Character thug = sim::Character::from_template(rules, "TutorialThug", 1);
    thug.npc = true;
    const sim::MeleeWeapon glock = sim::MeleeWeapon::from_activation(rules.item_defs.at("item_w_glock_17c").activations.front());
    CHECK(glock.damage.dice == 2); // "2 Lethal Ranged_Combat DMG_BULLET": the base damage.
    CHECK(glock.base_lethality == 9);
    CHECK(glock.skill_requirement == 5);
    const int lethality = std::max(1, sim::melee_attack_value(player, glock));
    // The thug: a mortal (no defence roll) with nothing to soak a lethal hit.
    REQUIRE_FALSE(thug.kindred);
    REQUIRE(thug.trait(sim::soak_feat(sim::DamageKind::Lethal, glock.damage.bits, false)).value_or(0) == 0);
    REQUIRE(thug.current("Automatic_Soak_Successes") == 0);
    std::mt19937 rng(7);
    const float lethal_filter = sim::damage_filter(thug, sim::DamageKind::Lethal, glock.damage.bits);
    const sim::RangedHit h = sim::ranged_damage(player, thug, glock, 1.0f, rng);
    MESSAGE("lethality " << h.lethality << ", damage " << h.damage);
    CHECK(h.kind == sim::DamageKind::Lethal);
    CHECK(h.lethality == lethality);
    CHECK(h.soak == 0);
    CHECK(h.defense == 0);
    CHECK(h.through == lethality);
    // Lethality that went through × BaseDamage × Multiplier.
    CHECK(h.damage == doctest::Approx(static_cast<float>(lethality * 2) * lethal_filter));
    // A volley's share: 3 of 8 pellets.
    CHECK(sim::ranged_damage(player, thug, glock, 3.0f / 8.0f, rng).damage == doctest::Approx(h.damage * 3.0f / 8.0f));
    // A kindred takes a gun's lethal damage as bashing, soaks it so, and
    // rolls its defence; a template may disallow the change.
    const sim::Character kindred = sim::Character::from_template(rules, "Player_Brujah", 1);
    for (int n = 0; n < 20; ++n) {
        const sim::RangedHit k = sim::ranged_damage(player, kindred, glock, 1.0f, rng);
        CHECK(k.kind == sim::DamageKind::Bashing);
        CHECK(k.soak <= k.lethality);
        CHECK(k.defense >= 0);
        CHECK(k.through == std::max(0, k.lethality - k.soak - k.defense));
        CHECK(k.damage == doctest::Approx(static_cast<float>(k.through * 2) *
                                          sim::damage_filter(kindred, sim::DamageKind::Bashing, glock.damage.bits)));
    }
    sim::Character gargoyle = sim::Character::from_template(rules, "Gargoyle", 1);
    gargoyle.npc = true;
    CHECK_FALSE(gargoyle.firearms_to_bashing);
    CHECK(sim::ranged_damage(player, gargoyle, glock, 1.0f, rng).kind == sim::DamageKind::Lethal);
    // A prop: the lethality times the base damage, by the share.
    CHECK(sim::ranged_damage(player, glock, 0.5f) == doctest::Approx(static_cast<float>(lethality)));
    // The shotguns fire 8 pellets a shot; the other guns one, at a round each.
    CHECK(formats::vdata_field(rules.item_defs.at("item_w_ithaca_m_37").activations.front(), "Ammo_Fired") == "8");
    CHECK(formats::vdata_field(rules.item_defs.at("item_w_glock_17c").activations.front(), "Ammo_Cost") == "1");
}

TEST_CASE("Shots: a gun's damage falls with distance by its DamageRange") {
    // Full as far as the first distance, half from the second, evenly between.
    const sim::DamageRange r{750.0f, 1200.0f};
    CHECK(r.share(0.0f) == 1.0f);
    CHECK(r.share(750.0f) == 1.0f);
    CHECK(r.share(975.0f) == doctest::Approx(0.75f));
    CHECK(r.share(1200.0f) == doctest::Approx(0.5f));
    CHECK(r.share(9000.0f) == doctest::Approx(0.5f));
    CHECK(sim::DamageRange{}.share(50000.0f) == 1.0f); // None given: no less.
    const auto read = [](const char* text) {
        return sim::MeleeWeapon::from_activation({{"DamageRange", text}}).range;
    };
    CHECK(read("600 1200").full == 600.0f);
    CHECK(read("600 1200").half == 1200.0f);
    CHECK(read("0 400").share(200.0f) == doctest::Approx(0.75f)); // From the muzzle on.
    for (const char* none : {"", "0 0", "600", "600 600", "1200 600", "-5 600", "far"}) {
        CAPTURE(none);
        CHECK(read(none).half == 0.0f);
    }

    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto range = [&](const char* item, std::size_t activation) {
        return sim::MeleeWeapon::from_activation(rules.item_defs.at(item).activations.at(activation)).range;
    };
    struct Gun {
        const char* item;
        float full, half;
    };
    for (const Gun& g : {Gun{"item_w_thirtyeight", 750, 1200}, Gun{"item_w_colt_anaconda", 700, 1500},
                         Gun{"item_w_glock_17c", 600, 1200}, Gun{"item_w_deserteagle", 600, 1200},
                         Gun{"item_w_mac_10", 500, 1000}, Gun{"item_w_uzi", 500, 1000},
                         Gun{"item_w_steyr_aug", 1600, 3200}}) {
        CAPTURE(g.item);
        for (std::size_t a = 0; a < rules.item_defs.at(g.item).activations.size(); ++a) { // Each of its modes.
            CHECK(range(g.item, a).full == g.full);
            CHECK(range(g.item, a).half == g.half);
        }
    }
    // The rifle, the bows, the shotguns (their pellets spread) and the
    // flamethrower lose nothing; nor does a blade.
    for (const char* item : {"item_w_remington_m_700", "item_w_crossbow", "item_w_crossbow_flaming",
                             "item_w_ithaca_m_37", "item_w_supershotgun", "item_w_flamethrower", "item_w_katana"}) {
        CAPTURE(item);
        for (std::size_t a = 0; a < rules.item_defs.at(item).activations.size(); ++a) {
            CHECK(range(item, a).half == 0.0f);
        }
    }
}

TEST_CASE("Shots: a mod's gun has its own DamageRange, and may take the game's away") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const auto root = std::filesystem::temp_directory_path() / "openbl_test_damage_range";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "vdata" / "items");
    // The game's own file, each activation given the line.
    const auto item = [&](const std::string& name, const std::string& line) {
        const vfs::GameFileSystem game(*dir);
        const auto data = game.read("vdata/items/" + name + ".txt");
        REQUIRE(data);
        std::string text(reinterpret_cast<const char*>(data->data()), data->size());
        int activations = 0;
        for (std::size_t at = 0; (at = text.find("\"Dmg\"", at)) != std::string::npos; at += line.size() + 5) {
            text.insert(at, line);
            ++activations;
        }
        REQUIRE(activations > 0);
        std::ofstream(root / "vdata" / "items" / (name + ".txt"), std::ios::binary) << text;
    };
    item("item_w_glock_17c", "\"DamageRange\" \"300 900\"\n");
    item("item_w_uzi", "\"DamageRange\" \"0 0\"\n");
    item("item_w_remington_m_700", "\"DamageRange\" \"4000 8000\"\n");
    const sim::Rules rules = sim::Rules::load(vfs::GameFileSystem(*dir, {root.string()}));
    const auto range = [&](const char* name) {
        return sim::MeleeWeapon::from_activation(rules.item_defs.at(name).activations.front()).range;
    };
    CHECK(range("item_w_glock_17c").full == 300.0f);
    CHECK(range("item_w_glock_17c").half == 900.0f);
    CHECK(range("item_w_uzi").half == 0.0f);
    CHECK(range("item_w_remington_m_700").full == 4000.0f);
    CHECK(range("item_w_thirtyeight").full == 750.0f); // Not the mod's: OpenBL's.
    std::filesystem::remove_all(root);
}

TEST_CASE("Shots: a headshot counts for more, by what the victim is") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto scale = [&](const char* name) { return sim::headshot_scale(sim::Character::from_template(rules, name, 1)); };
    CHECK(scale("TutorialThug") == 2.0f);   // A mortal.
    CHECK(scale("Tutorial_Jack") == 1.5f);  // A Kindred.
    CHECK(scale("Gargoyle") == 1.25f);      // A boss (its template's Boss), supernatural too.
    // Bach's and Andrei's templates do not say Boss; their maps mark them
    // (is_bossmonster).
    const sim::Character bach = sim::Character::from_template(rules, "Bach", 1);
    CHECK_FALSE(bach.boss);
    CHECK(sim::headshot_scale(bach, true) == 1.25f);
    const auto gun = [&](const char* name) {
        return sim::MeleeWeapon::from_activation(rules.item_defs.at(name).activations.front());
    };
    CHECK(sim::headshots(gun("item_w_thirtyeight")));
    CHECK(sim::headshots(gun("item_w_ithaca_m_37")));
    CHECK(sim::headshots(gun("item_w_crossbow")));
    CHECK_FALSE(sim::headshots(gun("item_w_flamethrower")));
}

TEST_CASE("Shots: knocked back by how near they came from, as the template allows") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto distances = [&](const char* item) {
        return sim::KnockbackDistances::from_activation(rules.item_defs.at(item).activations.front());
    };
    // The Ithaca: flying within 105 units, small within 250, none beyond.
    const sim::KnockbackDistances ithaca = distances("item_w_ithaca_m_37");
    CHECK(ithaca.major == doctest::Approx(105.0f));
    CHECK(ithaca.minor == doctest::Approx(250.0f));
    CHECK(ithaca.at(80.0f) == sim::ShotKnockback::Flying);
    CHECK(ithaca.at(200.0f) == sim::ShotKnockback::Small);
    CHECK(ithaca.at(300.0f) == sim::ShotKnockback::None);
    // The Anaconda, a small one within 400; the Glock, none at any distance.
    CHECK(distances("item_w_colt_anaconda").at(380.0f) == sim::ShotKnockback::Small);
    CHECK(distances("item_w_colt_anaconda").at(80.0f) == sim::ShotKnockback::Small);
    CHECK(distances("item_w_glock_17c").at(40.0f) == sim::ShotKnockback::None);
    // The Remington, only in its second activation (the scope's): small
    // within 1500.
    const formats::ItemDef& remington = rules.item_defs.at("item_w_remington_m_700");
    CHECK(distances("item_w_remington_m_700").at(40.0f) == sim::ShotKnockback::None);
    REQUIRE(remington.activations.size() >= 2);
    CHECK(sim::KnockbackDistances::from_activation(remington.activations[1]).minor == doctest::Approx(1500.0f));
    CHECK(sim::knockback_activity(sim::ShotKnockback::Flying) == "ACT_KNOCKBACK_FLYING_INTO_");
    CHECK(sim::knockback_activity(sim::ShotKnockback::Small) == "ACT_KNOCKBACK_SMALL_HIGH_");
    CHECK(sim::knockback_activity(sim::ShotKnockback::None).empty());
    // Disallow_Knockbacks: Jack never; KnockbackRangedPlayer: the werewolf
    // knocks back a player with a gun in hand, a thug does not.
    CHECK_FALSE(sim::Character::from_template(rules, "Tutorial_Jack", 1).knockbacks);
    CHECK(sim::Character::from_template(rules, "TutorialThug", 1).knockbacks);
    CHECK(sim::Character::from_template(rules, "Werewolf", 1).knockback_ranged_player);
    CHECK_FALSE(sim::Character::from_template(rules, "TutorialThug", 1).knockback_ranged_player);
}

TEST_CASE("Fire modes: the guns' attacks by Tag, autofire, and the mode kept in a save") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto field = [](const formats::ItemDef& item, std::size_t i, std::string_view key) {
        return std::string(formats::vdata_field(item.activations.at(i), key));
    };
    // The Uzi's blocks run PrimaryMode2, Primary, Secondary: its Primary
    // is the second, the autofire one at 0.10 s; mode 2 the single shot.
    const formats::ItemDef& uzi = rules.item_defs.at("item_w_uzi");
    CHECK(uzi.primary() == 1);
    CHECK(field(uzi, uzi.primary(), "allow_autofire") == "1");
    CHECK(field(uzi, uzi.primary(), "Attack_Rate") == "0.10");
    CHECK(uzi.primary(1) == 0);
    CHECK(field(uzi, uzi.primary(1), "allow_autofire").empty());
    const std::size_t toggle = uzi.activation_index("secondary");
    REQUIRE(toggle == 2);
    CHECK(field(uzi, toggle, "Type") == "Toggle_Primary_Mode");
    CHECK(uzi.sound("to_mode2", toggle) != nullptr);
    CHECK(uzi.sound("attack", uzi.primary(1)) != nullptr); // Each mode's own.
    CHECK(uzi.ammo_type == "UziRound");
    // Its view model's second set, played in mode 2 (it has no
    // ACT_VM_TOPRIMARY1/2, which the toggle asks for).
    const auto has = [&](const std::string& model, std::string_view activity) {
        const auto data = fs.read(model);
        REQUIRE(data);
        const formats::MdlFile mdl = formats::parse_mdl(*data);
        return std::any_of(mdl.sequences.begin(), mdl.sequences.end(),
                           [&](const formats::MdlSequence& s) { return formats::iequals(s.activity_name, activity); });
    };
    CHECK(has(uzi.view_model, "ACT_VM_FIRE2"));
    CHECK(has(uzi.view_model, "ACT_VM_IDLE2_EMPTY"));
    CHECK(has(uzi.view_model, "ACT_VM_DRYFIRE2"));
    CHECK_FALSE(has(uzi.view_model, "ACT_VM_TOPRIMARY2"));
    // The Anaconda the other way: one shot a press, its mode 2 held.
    const formats::ItemDef& anaconda = rules.item_defs.at("item_w_colt_anaconda");
    CHECK(field(anaconda, anaconda.primary(), "allow_autofire").empty());
    CHECK(field(anaconda, anaconda.primary(1), "allow_autofire") == "1");
    // A gun with one attack, and an item with no tags: the first block.
    CHECK(field(rules.item_defs.at("item_w_mac_10"), rules.item_defs.at("item_w_mac_10").primary(), "allow_autofire") ==
          "1");
    CHECK(rules.item_defs.at("item_w_unarmed").primary(1) == 0);

    sim::Character c = sim::Character::from_template(rules, "Player_Malkavian", 1);
    c.fire_modes["item_w_uzi"] = 1;
    formats::KvNode saved;
    c.save_state(saved);
    sim::Character back = sim::Character::from_template(rules, "Player_Malkavian", 1);
    back.load_state(saved);
    CHECK(back.fire_modes["item_w_uzi"] == 1);
}

TEST_CASE("Zoom: the scoped guns' ranges, and the sway by the weapon feat") {
    formats::ItemDef rifle;
    rifle.zoom_sway_speed_min = 0.6f;
    rifle.zoom_sway_speed_max = 3.0f;
    rifle.zoom_sway_timer_min = 0.3f;
    rifle.zoom_sway_timer_max = 1.6f;
    sim::ScopeSway sway;
    std::mt19937 rng(7);
    float most = 0;
    for (int i = 0; i < 600; ++i) {
        sway.update(rifle, 1.0f / 60.0f, rng);
        const auto [pitch, yaw] = sway.offset(0.0f);
        most = std::max({most, std::fabs(pitch), std::fabs(yaw)});
        CHECK(std::fabs(pitch) <= 6.0f);
        // Half as far at a feat of 5; not at all from 10.
        CHECK(sway.offset(5.0f)[0] == doctest::Approx(pitch * 0.5f));
        CHECK(sway.offset(10.0f)[1] == 0.0f);
    }
    CHECK(most > 3.0f); // Ten seconds at 0.6 to 3 radians a second: it wanders far.
    // The punch is held at least at the sway, never pulled in by it.
    sim::ViewPunch punch;
    punch.kick(-5.0f, 0.0f);
    punch.update(0.05f);
    const float kicked = punch.pitch();
    punch.at_least(-1.0f, 2.0f);
    CHECK(punch.pitch() == kicked);
    CHECK(punch.yaw() == 2.0f);

    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const formats::ItemDef& remington = rules.item_defs.at("item_w_remington_m_700");
    CHECK(remington.scope_ranges == std::vector<int>{0, 5});
    CHECK(remington.zoom_sway_timer_min == doctest::Approx(0.3f));
    const std::size_t zoom = remington.activation_index("Secondary");
    REQUIRE(zoom != std::string_view::npos);
    CHECK(formats::vdata_field(remington.activations[zoom], "Type") == "Zoom_Out_Loop");
    // The zoomed shot's dice are the zoom block's: five times the number.
    CHECK(sim::MeleeWeapon::from_activation(remington.activations[zoom]).damage.dice == 15);
    CHECK(sim::MeleeWeapon::from_activation(remington.activations[remington.primary()]).damage.dice == 3);
    CHECK(rules.item_defs.at("item_w_steyr_aug").scope_ranges == std::vector<int>{0, 15});
    CHECK(rules.item_defs.at("item_w_steyr_aug").zoom_sway_speed_max == doctest::Approx(3.0f)); // The default.
    CHECK(rules.item_defs.at("item_w_glock_17c").scope_ranges.empty());
}

TEST_CASE("Throwing stars: the cut weapon readied and thrown as a gun, on the model that was shipped") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const formats::ItemDef& star = rules.item_defs.at("item_w_throwing_star");
    // A gun to the player: a weapon_thrown that fires projectiles (OpenBL's;
    // vampire.dll has no class for it). The grenade, thrown without
    // projectiles, is none; the guns are.
    CHECK(sim::ranged_item(star));
    CHECK_FALSE(sim::melee_item(star));
    CHECK_FALSE(sim::ranged_item(rules.item_defs.at("item_w_grenade_frag")));
    CHECK(sim::ranged_item(rules.item_defs.at("item_w_thirtyeight")));
    CHECK(sim::ranged_item(rules.item_defs.at("item_w_crossbow")));
    // Its projectile sticks, at 550 units a second, ten to a hand, ten more
    // carried (skill1.cfg's sk_max_throwing_star, which vampire.dll reads
    // nowhere: OpenBL's).
    CHECK(star.fires_projectile);
    CHECK(star.projectile_sticks);
    CHECK(star.projectile_velocity == doctest::Approx(550.0f));
    CHECK(star.magazine == 10);
    CHECK(rules.ammo_cap("item_w_throwing_star") == 10);
    // Its models name no .mdl and only the projectile's was shipped: that
    // one stands for all of them, and no view model is drawn.
    const std::string shipped = "models/weapons/projectile/star_proj.mdl";
    CHECK(fs.exists(shipped));
    CHECK(star.projectile_model == shipped);
    CHECK(star.world_model == shipped);
    CHECK(star.wield_model_m == shipped);
    CHECK(star.wield_model_f == shipped);
    CHECK(star.info_model == shipped);
    CHECK(star.view_model.empty());
    // The body's stance: the player models' THROWING_STAR set.
    CHECK(game::player_weapon_activities("item_w_throwing_star", "ACT_AIM").front() == "ACT_AIM_THROWING_STAR");
    CHECK(game::player_weapon_activities("item_w_throwing_star", "ACT_RANGE_ATTACK1_LAYER").front() ==
          "ACT_RANGE_ATTACK_LAYER_THROWING_STAR");
}

TEST_CASE("Crosshair: the props a gun's interactive crosshair takes, by their class and spawnflag 0x2000") {
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "prop_destructable" "targetname" "tank" "model" "models/tank.mdl" "spawnflags" "8192" }
{ "classname" "prop_dynamic" "targetname" "emitter" "model" "models/emitter.mdl" "spawnflags" "8448" }
{ "classname" "prop_physics" "targetname" "can" "model" "models/can.mdl" "spawnflags" "8192" }
{ "classname" "prop_destructable" "targetname" "extinguisher" "model" "models/fire.mdl" "spawnflags" "0" }
{ "classname" "prop_switch" "targetname" "switch" "model" "models/switch.mdl" "spawnflags" "8192" }
)MAP");
    sim::World world(bsp);
    world.start();
    const auto shootable = [&](std::string_view name) {
        return sim::shootable_prop(*world.entity(world.find_by_name(name).front()));
    };
    CHECK(shootable("tank"));
    CHECK(shootable("emitter"));
    CHECK(shootable("can"));
    CHECK_FALSE(shootable("extinguisher")); // Not marked.
    CHECK_FALSE(shootable("switch"));       // A CBaseProp, not a CBreakableProp.
}

TEST_CASE("Crosshair integration: a gun's target is a gas tank of the Fu Syndicate lab, not the floor") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("ch_fulab_1");
    sim::World& world = session.world();
    sim::Player& player = world.spawn_player();
    session.advance(0.5);
    const auto found = world.find_by_name("tank_1");
    REQUIRE(found.size() == 1);
    const sim::EntityId tank = found.front();
    CHECK(sim::shootable_prop(*world.entity(tank)));
    // tank_1 stands against the room's east wall at (1872.81, 1464, 236),
    // behind something low; looked at from 140 units west, 32 over its
    // foot, at 44 over it (its model is 54 high).
    const std::array<float, 3> eye{1732.81f, 1464.0f, 268.0f};
    std::array<float, 3> aim{140.0f, 0.0f, 12.0f};
    const float length = std::sqrt(aim[0] * aim[0] + aim[2] * aim[2]);
    aim = {aim[0] / length, 0.0f, aim[2] / length};
    CHECK(sim::gun_target(world, player.id(), eye, aim) == tank);
    CHECK(sim::gun_target(world, player.id(), eye, {0.0f, 0.0f, -1.0f}) == sim::kNoEntity);
    // Broken (it explodes), it is no target.
    world.fire_input(tank, "Break", {}, sim::kNoEntity, sim::kNoEntity);
    session.advance(0.5);
    CHECK(sim::gun_target(world, player.id(), eye, aim) != tank);
}
