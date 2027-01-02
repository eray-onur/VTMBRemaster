#include "openbl/anim/animation.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/game/melee.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/hitboxes.hpp"
#include "openbl/game/ragdoll.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/cover_hint.hpp"
#include "openbl/sim/transform.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>

using namespace openbl;
namespace buttons = game::buttons;

TEST_CASE("Melee integration: the fists' attacks, as the movement keys pick them, and their combos") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const game::MeleeMoves moves =
        game::MeleeMoves::load(fs, "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl", "FISTS");
    REQUIRE_FALSE(moves.empty());
    auto pick = [&](std::uint32_t held, bool air = false) {
        const game::MeleeAttack* a = moves.choose(held, air);
        return a ? a->label : std::string("none");
    };
    // No keys: the one for none; forward: W1; strafing right: the right jab;
    // back: the jump attack (its mask is the back button).
    CHECK(pick(0) == "fists_attack_JabLeft");
    CHECK(pick(buttons::Forward) == "Fists_attack_W1");
    CHECK(pick(buttons::MoveRight) == "fists_attack_JabRight");
    CHECK(pick(buttons::Back) == "fists_attack_jump");
    // Strafing left has none of its own: the one for none.
    CHECK(pick(buttons::MoveLeft) == "fists_attack_JabLeft");
    // Forward and right: forward wins over the side, and of the two forward
    // attacks the last (the original's loop keeps the last match).
    CHECK(pick(buttons::Forward | buttons::MoveRight) == "Fists_attack_W2");
    // In the air: the air attack.
    CHECK(pick(0, true) == "Fists_air");

    // The jab and its combo: a click in [0.65, 0.9] of it chains the long
    // right, which starts at 0.91.
    const game::MeleeAttack* jab = moves.find("fists_attack_JabLeft");
    REQUIRE(jab);
    CHECK(jab->next == "fists_attack_longright");
    CHECK(jab->window[0] == doctest::Approx(0.65f));
    CHECK(jab->duration == doctest::Approx(0.6f).epsilon(0.01));
    REQUIRE_FALSE(jab->hits.empty());
    // Its hit records: segments in their bones' space, forearms along x
    // (to the bone), fingers a point at the bone ((1, 1, 1) to (-1, -1, -1)).
    bool forearm = false, finger = false;
    for (const game::MeleeHitWindow& h : jab->hits) {
        forearm = forearm || (h.a[0] >= 15.0f && h.a[1] == 0.0f && h.b == formats::Vec3{0, 0, 0});
        finger = finger || (h.a == formats::Vec3{1, 1, 1} && h.b == formats::Vec3{-1, -1, -1});
    }
    CHECK(forearm);
    CHECK(finger);

    const formats::Vec3 feet{0, 0, 0};
    game::MeleeFighter fighter;
    fighter.attack(moves, 0, false, 10.0f);
    REQUIRE(fighter.current() == jab);
    CHECK(fighter.count() == 1);
    // Too early for the window: ignored.
    fighter.attack(moves, 0, false, 10.0f + 0.3f * jab->duration);
    fighter.update(moves, 10.0f + 1.01f * jab->duration, feet, 0);
    CHECK(fighter.current() == nullptr);

    // Clicked in the window: the next starts at 0.91.
    fighter.attack(moves, 0, false, 11.0f);
    fighter.attack(moves, 0, false, 11.0f + 0.7f * jab->duration);
    fighter.update(moves, 11.0f + 0.8f * jab->duration, feet, 0);
    CHECK(fighter.current() == jab);
    fighter.update(moves, 11.0f + 0.92f * jab->duration, feet, 0);
    REQUIRE(fighter.current());
    CHECK(fighter.current()->label == "fists_attack_longright");
    CHECK(fighter.count() == 3);

    // The swing: in its hit window the right forearm is out in front, about
    // shoulder height (the body faces +x here). It is stepped every 10 ms
    // at most: a frame of 1/60 s holds two steps.
    const game::MeleeAttack* right = fighter.current();
    const float t = fighter.started();
    fighter.update(moves, t + 0.5f * right->duration - 1.0f / 60.0f, feet, 0);
    const auto strikes = fighter.update(moves, t + 0.5f * right->duration, feet, 0);
    REQUIRE_FALSE(strikes.empty());
    const game::MeleeStrike* arm = nullptr;
    for (const game::MeleeStrike& k : strikes) {
        if (!arm && k.hit->a[0] == 25.0f) {
            arm = &k;
        }
    }
    REQUIRE(arm);
    CHECK(arm->at()[0] > 5.0f);
    CHECK(arm->at()[2] > 30.0f);
    CHECK(arm->at()[2] < 75.0f);
    // 25 units: five points (ceil(25 / 6)), the bone's end first, each
    // moved from where it was a step before; the box holds them all.
    CHECK(arm->rays.size() == 5);
    CHECK(std::hypot(arm->rays[0][1][0] - arm->at()[0], arm->rays[0][1][1] - arm->at()[1],
                     arm->rays[0][1][2] - arm->at()[2]) == doctest::Approx(25.0f).epsilon(0.02));
    for (const auto& [from, to] : arm->rays) {
        for (std::size_t k = 0; k < 3; ++k) {
            CHECK(from[k] >= arm->mins[k] - 1e-3f);
            CHECK(to[k] <= arm->maxs[k] + 1e-3f);
        }
    }
    std::size_t steps = 0;
    for (const game::MeleeStrike& k : strikes) {
        steps += k.record == arm->record ? 1 : 0;
    }
    CHECK(steps == 2);
    // A finger's record is a point: one ray.
    for (const game::MeleeStrike& k : strikes) {
        if (k.hit->a == formats::Vec3{1, 1, 1}) {
            CHECK(k.rays.size() == 1);
        }
    }
    // Facing +y, the same strike is out along +y.
    game::MeleeFighter turned;
    turned.attack(moves, 0, false, 0.0f);
    turned.attack(moves, 0, false, 0.7f * jab->duration);
    turned.update(moves, 0.92f * jab->duration, feet, 90);
    turned.update(moves, turned.started() + 0.5f * right->duration - 1.0f / 60.0f, feet, 90);
    const auto side = turned.update(moves, turned.started() + 0.5f * right->duration, feet, 90);
    const game::MeleeStrike* side_arm = nullptr;
    for (const game::MeleeStrike& k : side) {
        if (!side_arm && k.record == arm->record) {
            side_arm = &k;
        }
    }
    REQUIRE(side_arm);
    CHECK(side_arm->at()[1] == doctest::Approx(arm->at()[0]).epsilon(0.01));
    CHECK(std::abs(side_arm->at()[0] + arm->at()[1]) < 0.1f);

    // What it strikes: a ray through a box (or starting in it), not one
    // beside it; a victim struck once for the records whose stretches
    // overlap the striking one's.
    const formats::Vec3 tip = arm->at();
    CHECK(game::strike_meets_box(*arm, {tip[0] - 2, tip[1] - 2, tip[2] - 2}, {tip[0] + 2, tip[1] + 2, tip[2] + 2}));
    CHECK_FALSE(game::strike_meets_box(*arm, {tip[0] + 100, tip[1] - 2, tip[2] - 2}, {tip[0] + 104, tip[1] + 2, tip[2] + 2}));
    CHECK(game::strike_overlaps(*arm, arm->mins, arm->maxs));
    CHECK_FALSE(game::strike_overlaps(*arm, {arm->maxs[0] + 1, arm->mins[1], arm->mins[2]},
                                      {arm->maxs[0] + 5, arm->maxs[1], arm->maxs[2]}));
    CHECK_FALSE(fighter.struck(*arm, 7));
    fighter.mark_struck(*arm, 7);
    CHECK(fighter.struck(*arm, 7));
    for (const game::MeleeStrike& k : strikes) {
        const bool overlaps = k.hit->start <= arm->hit->end && k.hit->end >= arm->hit->start;
        CHECK(fighter.struck(k, 7) == overlaps);
    }

    // The attacks' own motion carries the player: W1 lunges forward at about
    // its ground speed (172 units a second over the attack), facing +y
    // along +y; the long right steps in and back, ending where it began.
    game::MeleeFighter lunge;
    lunge.attack(moves, buttons::Forward, false, 0.0f);
    REQUIRE(lunge.current());
    REQUIRE(lunge.current()->label == "Fists_attack_W1");
    float travelled = 0;
    for (float when = 0; when < lunge.current()->duration - 1e-3f; when += 0.01f) {
        travelled += lunge.root_velocity(when, 90)[1] * 0.01f;
        CHECK(std::abs(lunge.root_velocity(when, 90)[0]) < 5.0f);
    }
    CHECK(travelled / lunge.current()->duration == doctest::Approx(171.8f).epsilon(0.05));
    CHECK(std::abs(right->duration) > 0);
    game::MeleeFighter still;
    still.attack(moves, 0, false, 0.0f);
    still.attack(moves, 0, false, 0.7f * jab->duration);
    still.update(moves, 0.92f * jab->duration, feet, 0);
    REQUIRE(still.current() == right);
    float net = 0;
    for (float when = 0; when < right->duration - 1e-3f; when += 0.005f) {
        net += still.root_velocity(still.started() + when, 0)[0] * 0.005f;
    }
    CHECK(std::abs(net) < 2.0f);

    // The attack rate: a new attack waits half a second from the last start.
    game::MeleeFighter quick;
    quick.attack(moves, buttons::Forward, false, 0.0f);
    const game::MeleeAttack* w1 = quick.current();
    REQUIRE(w1);
    quick.update(moves, w1->duration + 0.01f, feet, 0);
    REQUIRE(quick.current() == nullptr);
    quick.attack(moves, 0, false, 0.45f < w1->duration ? w1->duration + 0.02f : 0.45f);
    CHECK(quick.count() == (w1->duration + 0.02f >= 0.5f ? 2u : 1u));
}

TEST_CASE("Melee integration: slow weapons swing again as the last swing ends, and an early click is kept") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const formats::Vec3 feet{0, 0, 0};
    for (const auto& [weapon, rate] : {std::pair{"SLEDGEHAMMER", 2.0f}, std::pair{"KATANA", 1.0f}}) {
        CAPTURE(weapon);
        const game::MeleeMoves moves =
            game::MeleeMoves::load(fs, "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl", weapon);
        const game::MeleeAttack* swing = moves.choose(0, false);
        REQUIRE(swing);
        const float length = swing->duration;
        REQUIRE(length < rate); // Attack_Rate would hold the next back.
        REQUIRE_FALSE(swing->next.empty());

        // Over, the next click swings at once, whatever the item's Attack_Rate.
        game::MeleeFighter f;
        f.attack_rate = rate;
        f.press(moves, 0, false, 10.0f);
        REQUIRE(f.current() == swing);
        f.update(moves, 10.0f + length * 1.01f, feet, 0);
        REQUIRE(f.current() == nullptr);
        f.press(moves, 0, false, 10.0f + length * 1.02f);
        CHECK(f.current() == swing);
        CHECK(f.count() == 2);

        // Clicked just before the combo window: the combo goes on.
        const float t = 20.0f;
        game::MeleeFighter early;
        early.press(moves, 0, false, t);
        early.press(moves, 0, false, t + length * swing->window[0] - 0.1f);
        early.update(moves, t + length * swing->window[0] + 0.01f, feet, 0);
        CHECK(early.current() == swing);
        early.update(moves, t + length * (swing->window[2] + 0.01f), feet, 0);
        CHECK(early.current() == moves.find(swing->next));
        CHECK(early.count() == 2);

        // Clicked after it: a new attack once this one is over.
        game::MeleeFighter late;
        late.press(moves, 0, false, t);
        late.press(moves, 0, false, t + length * 0.95f);
        late.update(moves, t + length * 1.01f, feet, 0);
        late.update(moves, t + length * 1.02f, feet, 0);
        CHECK(late.current() == swing);
        CHECK(late.count() == 2);

        // Clicked long before: forgotten. Struck out of it: forgotten too.
        game::MeleeFighter lost;
        lost.press(moves, 0, false, t);
        lost.press(moves, 0, false, t + 0.01f);
        lost.update(moves, t + 0.01f + game::MeleeFighter::kPressKept + 0.01f, feet, 0);
        lost.update(moves, t + length * 1.01f, feet, 0);
        lost.update(moves, t + length * 1.02f, feet, 0);
        CHECK(lost.current() == nullptr);
        lost.press(moves, 0, false, t + 5.0f);
        lost.press(moves, 0, false, t + 5.0f + length * 0.95f);
        lost.stop();
        lost.update(moves, t + 5.0f + length * 0.96f, feet, 0);
        CHECK(lost.current() == nullptr);
    }
}

TEST_CASE("Melee integration: the claws' attacks, and how far an attack's motion carries a player") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const std::string body = "models/character/pc/male/gangrel/armor_0/gangrel_male_armor_0.mdl";
    const game::MeleeMoves moves = game::MeleeMoves::load(fs, body, "CLAWS");
    REQUIRE_FALSE(moves.empty());
    auto pick = [&](std::uint32_t held, bool air = false) {
        const game::MeleeAttack* a = moves.choose(held, air);
        return a ? a->label : std::string("none");
    };
    // The claws (item_w_claws' anim_prefix "claw": ACT_MELEE_ATTACK_CLAWS):
    // a swipe with no keys, its mirror strafing right, the pounce backing;
    // nothing of their own forward or to the left.
    CHECK(pick(0) == "claws_attack_med");
    CHECK(pick(buttons::MoveRight) == "claws_attack_med_right");
    CHECK(pick(buttons::Back) == "claws_attack_jump");
    CHECK(pick(buttons::Forward) == "claws_attack_med");
    CHECK(pick(buttons::MoveLeft) == "claws_attack_med");
    CHECK(pick(0, true) == "Claws_air");
    // The combos: the swipe, the leap, the heavy blow.
    const game::MeleeAttack* med = moves.find("claws_attack_med");
    const game::MeleeAttack* far = moves.find("claws_attack_far");
    const game::MeleeAttack* heavy = moves.find("claws_attack_heavy");
    REQUIRE(med);
    REQUIRE(far);
    REQUIRE(heavy);
    CHECK(med->next == "claws_attack_far");
    CHECK(med->window[0] == doctest::Approx(0.5f));
    CHECK(med->window[2] == doctest::Approx(0.91f));
    CHECK(far->next == "claws_attack_heavy");
    CHECK(heavy->next.empty());
    REQUIRE(moves.find("claws_attack_med_right"));
    CHECK(moves.find("claws_attack_med_right")->next == "claws_attack_far_left");
    REQUIRE(moves.find("claws_attack_jump"));
    CHECK(moves.find("claws_attack_jump")->next == "claws_attack_heavy");
    // Their root motion: the swipe steps in 100 units, the leap 227 (an NPC
    // makes it from 210 to 268 units away).
    CHECK(med->travel == doctest::Approx(100.78f).epsilon(0.001));
    CHECK(far->travel == doctest::Approx(226.85f).epsilon(0.001));
    CHECK(far->range[0] == doctest::Approx(210.26f).epsilon(0.001));

    // The Unofficial Patch's own claws, where it is installed: a chain for
    // each way walked, whose later steps have no activity of their own.
    if (std::filesystem::is_directory(std::filesystem::path(*dir) / "Unofficial_Patch")) {
        const vfs::GameFileSystem patched(*dir, {"unofficial_patch"});
        const game::MeleeMoves chains = game::MeleeMoves::load(patched, body, "CLAWS");
        const auto chain = [&](std::uint32_t held) {
            std::string out;
            for (const game::MeleeAttack* a = chains.choose(held, false); a; a = chains.find(a->next)) {
                CHECK_FALSE(a->hits.empty());
                out += a->label + " ";
                if (a->next.empty()) {
                    break;
                }
            }
            return out;
        };
        CHECK(chain(0) == "claws_chain_still_pi4_1_med_right claws_chain_still_pi4_2_far_left "
                          "claws_chain_still_pi4_3_far claws_chain_still_pi4_4_med ");
        CHECK(chain(buttons::MoveLeft) ==
              "claws_chain_left1_attack_med claws_chain_left2_attack_far claws_chain_left3_heavy_fast30 ");
        CHECK(chain(buttons::MoveRight) == "claws_chain_right1_attack_med_right claws_chain_right2_attack_far_left "
                                           "claws_chain_right3_heavy_fast30 ");
        CHECK(chain(buttons::Forward) == "claws_chain_forward1_attack_far_left claws_chain_forward2_attack_far "
                                         "claws_chain_forward3_heavy_fast30 ");
        CHECK(chain(buttons::Back) == "claws_chain_back_jump claws_chain_back_heavy_fast30 ");
        CHECK(chain(buttons::Forward | buttons::MoveLeft) ==
              "claws_diagonal_left_forward1_attack_med claws_diagonal_left_forward2_attack_far "
              "claws_diagonal_left_forward3_heavy_fast30 ");
    }

    // The motion between two moments, facing +y: the whole of the leap is
    // its travel; its first two frames (the first movement piece, 88.8
    // units, its speed rising from 53.7 to 124 units a piece) are covered
    // unevenly, as Studio_AnimPosition has it: v0 f + (v1 - v0) f^2 / 2.
    game::MeleeFighter leap;
    leap.start(*far, 10.0f);
    const auto whole = leap.root_motion(10.0f, 10.0f + far->duration, 90);
    CHECK(whole[1] == doctest::Approx(226.85f).epsilon(0.001));
    CHECK(std::abs(whole[0]) < 0.01f);
    CHECK(whole[2] == doctest::Approx(0.0f));
    const float frame = far->duration / 20.0f; // 21 frames.
    CHECK(leap.root_motion(10.0f, 10.0f + 2 * frame, 90)[1] == doctest::Approx(88.84f).epsilon(0.001));
    CHECK(leap.root_motion(10.0f, 10.0f + frame, 90)[1] ==
          doctest::Approx(53.7205f * 0.5f + 0.5f * (123.952f - 53.7205f) * 0.25f).epsilon(0.001));
    // Before it began and after it ended: nothing; and none under way.
    CHECK(leap.root_motion(9.0f, 10.0f, 90)[1] == doctest::Approx(0.0f));
    CHECK(leap.root_motion(10.0f + far->duration, 12.0f, 90)[1] == doctest::Approx(0.0f));
    CHECK(game::MeleeFighter().root_motion(0.0f, 1.0f, 0)[0] == 0.0f);

    // A player is carried by it no faster than their fastest pace (the
    // original moves a player by an attack's motion through the player's
    // movement, which keeps it within maxspeed): the leap, which an NPC
    // makes whole, is some 41 units for a player, the swipe 56 of its 100,
    // the fists' lunge about half of its 94.
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_hub_1.bsp"));
    sim::World world(bsp);
    world.set_files(&fs);
    world.start();
    sim::Player& player = world.spawn_player();
    player.set_value("model", body);
    const auto carried = [&](const game::MeleeAttack& attack, bool as_player) {
        // The street by the pier's gate, facing down it (400 units clear).
        REQUIRE(player.teleport(world, {300, -2300, -100}));
        for (int i = 0; i < 30; ++i) {
            player.move(world, {}, 1.0f / 60.0f);
        }
        const formats::Vec3 from = player.feet();
        game::MeleeFighter f;
        f.start(attack, 0.0f);
        const float dt = 1.0f / 60.0f;
        for (float t = dt; t < attack.duration + dt; t += dt) {
            const auto step = f.root_motion(t - dt, t, 270);
            sim::UserCommand cmd;
            cmd.yaw = 270;
            cmd.driven = std::array<float, 2>{step[0] / dt, step[1] / dt};
            if (as_player) {
                cmd.driven_up = step[2] / dt;
            }
            player.move(world, cmd, dt);
        }
        return std::hypot(player.feet()[0] - from[0], player.feet()[1] - from[1]);
    };
    REQUIRE(player.teleport(world, {300, -2300, -100}));
    player.move(world, {}, 1.0f / 60.0f);
    REQUIRE(player.settings.paces);
    const float pace = player.settings.paces->max;
    CHECK(pace == doctest::Approx(207.99f).epsilon(0.001));
    CHECK(carried(*far, false) == doctest::Approx(226.85f).epsilon(0.01));
    const float leapt = carried(*far, true);
    MESSAGE("a player's claws_attack_far: " << leapt << " units; claws_attack_med: " << carried(*med, true));
    CHECK(leapt == doctest::Approx(41.0f).epsilon(0.03));
    CHECK(carried(*med, true) == doctest::Approx(56.4f).epsilon(0.03));
    const game::MeleeMoves fists = game::MeleeMoves::load(fs, body, "FISTS");
    const game::MeleeAttack* w1 = fists.find("Fists_attack_W1");
    REQUIRE(w1);
    CHECK(w1->travel == doctest::Approx(91.6f).epsilon(0.01));
    const float lunged = carried(*w1, true);
    MESSAGE("a player's Fists_attack_W1: " << lunged << " units");
    CHECK(lunged == doctest::Approx(47.8f).epsilon(0.03));
    // The heavy blow's slow step is all there.
    CHECK(carried(*heavy, true) == doctest::Approx(heavy->travel).epsilon(0.02));
}

TEST_CASE("Melee: the side a blow comes from") {
    const formats::Vec3 at{0, 0, 0};
    // Facing +x: in front, at its right (-y), behind, at its left.
    CHECK(game::struck_side(at, 0, {50, 10, 0}) == game::StruckSide::Front);
    CHECK(game::struck_side(at, 0, {0, -50, 0}) == game::StruckSide::Right);
    CHECK(game::struck_side(at, 0, {-50, 0, 0}) == game::StruckSide::Back);
    CHECK(game::struck_side(at, 0, {0, 50, 0}) == game::StruckSide::Left);
    CHECK(game::struck_side(at, 90, {0, 50, 0}) == game::StruckSide::Front);
    // Turned square to it: facing the blow, it at the right, behind, at the left.
    CHECK(std::remainder(game::struck_yaw(at, {50, 0, 0}, game::StruckSide::Front), 360.0f) == doctest::Approx(0));
    CHECK(std::remainder(game::struck_yaw(at, {0, -50, 0}, game::StruckSide::Right), 360.0f) == doctest::Approx(0));
    CHECK(std::remainder(game::struck_yaw(at, {-50, 0, 0}, game::StruckSide::Back), 360.0f) == doctest::Approx(0));
    CHECK(std::remainder(game::struck_yaw(at, {0, 50, 0}, game::StruckSide::Left), 360.0f) == doctest::Approx(0));
    CHECK(game::knockback_direction("ACT_KNOCKBACK_SMALL_HIGH_BACK") == "BACK");
    CHECK(game::knockback_direction("ACT_KNOCKBACK_FLYING_INTO_RIGHT") == "RIGHT");
    CHECK(game::knockback_direction("ACT_KNOCKBACK_SMALLDAZED_MELEESHARED_ONEHAND").empty());
}

TEST_CASE("Melee integration: NPCs knocked back, blocking and falling dead") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.start();
    world.advance(0.1);
    const auto one = [&](std::string_view name) {
        const auto ids = world.find_by_name(name);
        REQUIRE(ids.size() == 1);
        return ids[0];
    };
    const game::MeleeMoves moves =
        game::MeleeMoves::load(fs, "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl", "FISTS");
    const game::MeleeAttack* jab = moves.find("fists_attack_JabLeft");
    REQUIRE(jab);
    REQUIRE_FALSE(jab->hits.empty());
    CHECK(jab->blocked == "ACT_BLOCKED_REACTION_LEFT");
    // The attacker's recoil: the fists' own.
    const game::MeleeAttack* recoil = moves.recoil(jab->blocked);
    REQUIRE(recoil);
    CHECK(recoil->label.find("fists") != std::string::npos);
    // Thrown: the gut family of flying knockbacks (what the original shows).
    REQUIRE(moves.reaction("ACT_KNOCKBACK_FLYING_LAND"));
    CHECK(moves.reaction("ACT_KNOCKBACK_FLYING_LAND")->label == "knockback_flyinggut_land_back");
    CHECK(moves.reaction("ACT_KNOCKBACK_FLYING_INTO_FORWARD")->label == "knockback_flyinggut_into_front");
    CHECK(moves.reaction("ACT_KNOCKBACK_SMALL_HIGH_BACK")->label == "knockback_small_high_back");

    game::NpcActions actions(fs);
    std::mt19937 rng(1);
    // Jack, struck from in front: the jab's knockback for the front, which
    // carries him back, then his idle again.
    const sim::EntityId jack = one("Jack");
    const formats::Vec3 at = world.entity(jack)->position();
    const formats::Vec3 from{at[0] + 50, at[1], at[2]};
    world.entity(jack)->face(world, 10);
    CHECK(actions.react(world, jack, from, sim::DefenderReaction::Hit, &jab->hits[0].reactions, {}, false, 3.0f, 0.0f, rng) ==
          "knockback_small_high_back");
    CHECK(std::remainder(world.entity(jack)->yaw(), 360.0f) == doctest::Approx(0).epsilon(0.01)); // Square to it.
    REQUIRE(actions.playing(jack));
    for (int i = 1; i <= 60; ++i) {
        actions.update(world, i / 60.0f);
    }
    CHECK(world.entity(jack)->position()[0] - at[0] == doctest::Approx(-32.7).epsilon(0.1));
    CHECK_FALSE(actions.playing(jack));

    // The thug with the baseball bat blocks with it, the clawed shovelhead
    // with its claws (ACT_BLOCK_claws for anim_prefix "claw").
    const sim::EntityId bat = one("thug_2"), claws = one("sabbat_redshirt_3");
    CHECK(actions.react(world, bat, from, sim::DefenderReaction::Block, nullptr, "baseballbat", false, 3.0f, 0.0f, rng) ==
          "baseballbat_block");
    CHECK(actions.react(world, bat, from, sim::DefenderReaction::BlockStagger, nullptr, "baseballbat", false, 3.0f,
                        0.0f, rng) == "baseballbat_block_heavy");
    CHECK_FALSE(actions.react(world, claws, from, sim::DefenderReaction::Block, nullptr, "claw", false, 3.0f, 0.0f, rng).empty());

    // Thrown (0x102a0290): harder the higher the attack value.
    CHECK(game::NpcActions::launch_speed(3)[0] == doctest::Approx(274));
    CHECK(game::NpcActions::launch_speed(3)[1] == doctest::Approx(233));
    CHECK(game::NpcActions::launch_speed(10)[0] == doctest::Approx(400));

    // Killed: thrown away from the blow, and held where it lands.
    const sim::EntityId gun = one("thug_3");
    const formats::Vec3 g = world.entity(gun)->position();
    const formats::Vec3 behind{g[0] - 50, g[1], g[2]};
    CHECK_FALSE(actions.react(world, gun, behind, sim::DefenderReaction::Hit, &jab->hits[0].reactions, {}, true, 3.0f,
                              0.0f, rng)
                    .empty());
    bool flew = false;
    for (int i = 1; i <= 600; ++i) {
        actions.update(world, i / 60.0f);
        flew = flew || world.entity(gun)->position()[2] > g[2] + 20;
    }
    CHECK(flew);
    CHECK(world.entity(gun)->position()[0] > g[0] + 30);
    REQUIRE(actions.playing(gun));
    CHECK(actions.playing(gun)->sequence == "knockback_flyinggut_land_back");
    CHECK(actions.playing(gun)->hold.has_value());
}

TEST_CASE("Melee integration: after three blows with no swing of its own since, an NPC stands a light one") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    // The blows that throw: the fists' W2, not the jab.
    const game::MeleeMoves moves =
        game::MeleeMoves::load(fs, "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl", "FISTS");
    const game::MeleeAttack *jab = moves.find("fists_attack_JabLeft"), *throws = moves.find("Fists_attack_W2");
    REQUIRE(jab);
    REQUIRE(throws);
    REQUIRE_FALSE(jab->hits.empty());
    REQUIRE_FALSE(throws->hits.empty());
    const auto& light = jab->hits[0].reactions;
    const auto& heavy = throws->hits[0].reactions;
    CHECK_FALSE(game::blow_throws(light));
    CHECK(game::blow_throws(heavy));

    game::NpcCombat combat(fs);
    game::NpcActions actions(fs);
    std::mt19937 rng(3);
    const sim::EntityId bat = world.find_by_name("thug_2").front(), gun = world.find_by_name("thug_3").front();
    // The first, the second and the third knock back; the fourth, light, not.
    for (int i = 0; i < 3; ++i) {
        CHECK(combat.may_knock_back(bat, &light));
        combat.count_blow(bat);
    }
    CHECK_FALSE(combat.may_knock_back(bat, &light));
    CHECK_FALSE(combat.may_knock_back(bat, nullptr));
    CHECK(combat.may_knock_back(bat, &heavy));
    CHECK(combat.may_knock_back(gun, &light)); // Each its own count.

    // He fights, and his first swing starts the count anew: not as it lands,
    // but once it is four fifths through.
    world.fire_input(bat, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    const formats::Vec3 at = world.entity(bat)->position();
    REQUIRE(player.teleport(world, {at[0], at[1] - 100, at[2]}));
    player.move(world, {}, 1.0f / 60.0f);
    combat.provoke(world, bat);
    float landed = -1, anew = -1;
    for (int i = 1; i <= 60 * 15 && anew < 0; ++i) {
        const float t = i / 60.0f;
        world.advance(1.0 / 60.0);
        const auto blows = combat.update(world, actions, player, t, rng);
        if (!blows.empty() && landed < 0) {
            landed = t;
            CHECK_FALSE(combat.may_knock_back(bat, &light));
        }
        if (combat.may_knock_back(bat, &light)) {
            anew = t;
        }
        actions.update(world, t);
    }
    MESSAGE("his blow lands at " << landed << " s, the count starts anew at " << anew << " s");
    CHECK(landed > 0);
    CHECK(anew > landed);
    // A new map: none counted.
    for (int i = 0; i < 3; ++i) {
        combat.count_blow(bat);
    }
    CHECK_FALSE(combat.may_knock_back(bat, &light));
    combat.reset(std::nullopt);
    CHECK(combat.may_knock_back(bat, &light));
}

TEST_CASE("Melee integration: a throw that does not come off is a stagger on the ground") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    CHECK(game::stagger_for("ACT_KNOCKBACK_FLYING_INTO_BACK") == "ACT_KNOCKBACK_NORMAL_HIGH_BACK");
    CHECK(game::stagger_for("ACT_KNOCKBACK_FLYING_INTO_LEFT") == "ACT_KNOCKBACK_NORMAL_HIGH_LEFT");
    CHECK(game::stagger_for("ACT_KNOCKBACK_SMALL_HIGH_BACK") == "ACT_KNOCKBACK_SMALL_HIGH_BACK");
    CHECK(game::stagger_for("ACT_KNOCKBACK_FLYING_LAND") == "ACT_KNOCKBACK_FLYING_LAND");
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.start();
    world.advance(0.1);
    game::NpcActions actions(fs);
    std::mt19937 rng(1);
    // Every throwing blow of every weapon, from each side: NPCs, men and
    // women, and the player have its stagger, which stays on the ground.
    const sim::EntityId id = world.find_by_name("thug_2").front();
    int blows = 0;
    for (const char* sex : {"male/brujah/armor0/brujah_male_armor_0", "female/brujah/armor0/brujah_female_armor_0"}) {
        for (const char* weapon : {"FISTS", "KNIFE", "KATANA", "BASEBALLBAT", "TIREIRON", "BUSHHOOK", "SLEDGEHAMMER", "CLAWS"}) {
            const game::MeleeMoves moves =
                game::MeleeMoves::load(fs, std::string("models/character/pc/") + sex + ".mdl", weapon);
            for (const game::MeleeAttack& attack : moves.ground()) {
                for (const game::MeleeHitWindow& hit : attack.hits) {
                    if (!game::blow_throws(hit.reactions)) {
                        continue;
                    }
                    ++blows;
                    const auto staggered = game::staggers(hit.reactions);
                    CHECK_FALSE(game::blow_throws(staggered));
                    for (const auto& side : staggered) {
                        for (const std::string& activity : side) {
                            CAPTURE(activity);
                            CHECK(moves.reaction(activity)); // The player's.
                            CHECK(actions.has(world, id, activity));
                        }
                    }
                }
            }
        }
    }
    MESSAGE(blows << " throwing hit records among the attacks a key begins");
    CHECK(blows > 0);
    const std::array<std::vector<std::string>, 4> heavy{{{"ACT_KNOCKBACK_FLYING_INTO_BACK"},
                                                         {"ACT_KNOCKBACK_FLYING_INTO_LEFT"},
                                                         {"ACT_KNOCKBACK_FLYING_INTO_FORWARD"},
                                                         {"ACT_KNOCKBACK_FLYING_INTO_RIGHT"}}};
    const auto staggered = game::staggers(heavy);
    const formats::Vec3 at = world.entity(id)->position();
    const formats::Vec3 from{at[0] + 50, at[1], at[2]};
    world.entity(id)->face(world, 0);
    const std::string played =
        actions.react(world, id, from, sim::DefenderReaction::Hit, &staggered, {}, false, 3.0f, 1.0f, rng);
    CHECK(played.find("normal_high") != std::string::npos);
    CHECK(actions.knocked(id));
    CHECK_FALSE(actions.thrown(id));
    CHECK_FALSE(actions.last_thrown(id));
    for (int i = 1; i <= 120; ++i) {
        actions.update(world, 1.0f + i / 60.0f);
        CHECK(std::abs(world.entity(id)->position()[2] - at[2]) < 1.0f);
    }
    // Thrown, the moment is kept, for the seconds it is not thrown again.
    REQUIRE_FALSE(actions.react(world, id, from, sim::DefenderReaction::Hit, &heavy, {}, false, 3.0f, 7.0f, rng).empty());
    CHECK(actions.thrown(id));
    REQUIRE(actions.last_thrown(id));
    CHECK(*actions.last_thrown(id) == 7.0f);
}

TEST_CASE("Melee integration: staggering over sloping ground, an NPC stays on it") {
    // The thin-bloods' beach: a displacement, 30 units over a flat floor of
    // brushes, falling to the sea.
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_pier_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.start();
    world.advance(0.1);
    game::NpcActions actions(fs);
    std::mt19937 rng(1);
    const sim::EntityId id = world.find_by_name("Copper").front();
    sim::Entity& e = *world.entity(id);
    // The ground under it, looked for from over its head.
    const sim::NpcHull hull = sim::npc_hull(e);
    const auto ground = [&](const formats::Vec3& p) {
        return world.trace({p[0], p[1], p[2] + 60}, {p[0], p[1], p[2] - 200}, hull.mins, hull.maxs, sim::contents::Solid, id)
            .end[2];
    };
    const std::array<std::vector<std::string>, 4> blow{{{"ACT_KNOCKBACK_NORMAL_HIGH_BACK"},
                                                        {"ACT_KNOCKBACK_NORMAL_HIGH_LEFT"},
                                                        {"ACT_KNOCKBACK_NORMAL_HIGH_FORWARD"},
                                                        {"ACT_KNOCKBACK_NORMAL_HIGH_RIGHT"}}};
    float t = 1.0f, lowest = 0.0f, highest = 0.0f, climbed = 0.0f;
    int falls = 0;
    // At 60 frames a second and at 240: a move less than the lift it is
    // swept with went into the ground, unseen by the sweep.
    for (const auto& [spot, frames] : {std::pair{formats::Vec3{2930, -1160, -560}, 60}, {formats::Vec3{3000, -1210, -560}, 240},
                                       {formats::Vec3{2860, -1050, -560}, 240}, {formats::Vec3{3100, -1100, -560}, 60}}) {
        for (int side = 0; side < 8; ++side) {
            const float a = static_cast<float>(side) * 0.7853982f;
            e.place(world, {spot[0], spot[1], ground(spot)}, 0.0f);
            // Three blows, a second apart, from the one side, and a few
            // steps on the same way.
            for (int k = 0; k < 3; ++k) {
                const formats::Vec3 p = e.position();
                const formats::Vec3 from{p[0] + 50 * std::cos(a), p[1] + 50 * std::sin(a), p[2]};
                REQUIRE_FALSE(actions.react(world, id, from, sim::DefenderReaction::Hit, &blow, {}, false, 3.0f, t, rng).empty());
                for (int i = 0; i < frames; ++i) {
                    t += 1.0f / static_cast<float>(frames);
                    actions.update(world, t);
                    const float off = e.position()[2] - ground(e.position());
                    lowest = std::min(lowest, off);
                    highest = std::max(highest, off);
                }
                climbed = std::max(climbed, e.position()[2] - p[2]);
            }
            actions.stop(world, id);
            for (int i = 0; i < 10; ++i) {
                game::npc_step(world, e, -2.0f * std::cos(a), -2.0f * std::sin(a));
            }
            falls += e.position()[2] - ground(e.position()) < -3.0f;
        }
    }
    MESSAGE("off the ground by " << lowest << " to " << highest << ", " << climbed << " up in one stagger, " << falls << " fell");
    CHECK(lowest > -0.5f);
    CHECK(highest < 0.5f);
    CHECK(climbed > 3.0f); // It did go up the slope.
    CHECK(falls == 0);
    // One already on the flat floor under the sand (a game saved before)
    // comes up out of it as it walks.
    e.place(world, {2930, -1160, -655.9f}, 0.0f);
    const float deep = ground(e.position()) - e.position()[2];
    CHECK(deep > 25.0f);
    for (int i = 0; i < 80; ++i) {
        game::npc_step(world, e, i % 40 < 20 ? 2.0f : -2.0f, 0.0f);
    }
    CHECK(e.position()[2] == doctest::Approx(ground(e.position())).epsilon(0.0005));
}

TEST_CASE("Melee integration: a thrown NPC sends whom it flies into flying") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    const auto one = [&](std::string_view name) {
        const auto ids = world.find_by_name(name);
        REQUIRE(ids.size() == 1);
        world.fire_input(ids[0], "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
        return ids[0];
    };
    const sim::EntityId a = one("thug_2"), b = one("thug_3"), c = one("sabbat_redshirt_3");
    // Room for it: from the thug's place, the way a man's box goes 420
    // units, over ground.
    const formats::Vec3 home = world.entity(a)->position();
    std::optional<formats::Vec3> way;
    for (int k = 0; k < 24 && !way; ++k) {
        const float yaw = static_cast<float>(k) * 15.0f / 57.29578f;
        const formats::Vec3 d{std::cos(yaw), std::sin(yaw), 0.0f};
        const formats::Vec3 up{home[0], home[1], home[2] + 24.0f};
        const formats::Vec3 far{up[0] + d[0] * 420, up[1] + d[1] * 420, up[2]};
        bool clear = world.trace(up, far, sim::kNpcHullMins, sim::kNpcHullMaxs, sim::contents::Solid, a).fraction >= 1.0f;
        for (float s = 0; clear && s <= 420; s += 30) {
            const formats::Vec3 p{up[0] + d[0] * s, up[1] + d[1] * s, up[2]};
            const sim::Trace down = world.trace(p, {p[0], p[1], p[2] - 80}, sim::kNpcHullMins, sim::kNpcHullMaxs,
                                                sim::contents::Solid, a);
            clear = down.fraction < 1.0f && std::abs(down.end[2] - home[2]) < 8.0f;
        }
        if (clear) {
            way = d;
        }
    }
    REQUIRE(way);
    const auto put = [&](sim::EntityId id, float along, float yaw) {
        world.entity(id)->place(world, {home[0] + (*way)[0] * along, home[1] + (*way)[1] * along, home[2] + 1.0f}, yaw);
    };
    const auto along = [&](sim::EntityId id) {
        const formats::Vec3 p = world.entity(id)->position();
        return (p[0] - home[0]) * (*way)[0] + (p[1] - home[1]) * (*way)[1];
    };
    game::NpcActions actions(fs);
    std::mt19937 rng(1);
    float t = 0;
    const formats::Vec3 behind{home[0] - (*way)[0] * 50, home[1] - (*way)[1] * 50, home[2]};
    const std::array<std::vector<std::string>, 4> heavy{{{"ACT_KNOCKBACK_FLYING_INTO_BACK"},
                                                         {"ACT_KNOCKBACK_FLYING_INTO_LEFT"},
                                                         {"ACT_KNOCKBACK_FLYING_INTO_FORWARD"},
                                                         {"ACT_KNOCKBACK_FLYING_INTO_RIGHT"}}};
    const auto throw_a = [&](bool killed) {
        return actions.react(world, a, behind, sim::DefenderReaction::Hit, &heavy, {}, killed, 3.0f, t, rng);
    };
    // Runs until nobody is in the air or lying, taking whom they flew into.
    struct Hit {
        sim::EntityId thrown, struck;
        float at;
    };
    std::vector<Hit> hits;
    bool walled = false;
    const auto run = [&](bool bowl) {
        hits.clear();
        walled = false;
        const float until = t + 8.0f;
        while (t < until && (actions.thrown(a) || actions.thrown(b) || actions.thrown(c))) {
            t += 1.0f / 60.0f;
            actions.update(world, t);
            for (const auto& x : actions.take_bowled()) {
                hits.push_back({x.thrown, x.struck, t});
                CHECK(x.way[0] == doctest::Approx((*way)[0]).epsilon(0.02));
                CHECK(x.way[1] == doctest::Approx((*way)[1]).epsilon(0.02));
                if (bowl) {
                    CHECK_FALSE(actions.bowl(world, x.struck, world.entity(x.thrown)->position(), x.way, t).empty());
                    CHECK(actions.thrown(x.struck));
                    // In the air: not again, no dodge, and no light
                    // knockback cuts it short.
                    CHECK(actions.bowl(world, x.struck, behind, x.way, t).empty());
                    CHECK(actions.react(world, x.struck, behind, sim::DefenderReaction::Dodge, nullptr, "fists", false,
                                        3.0f, t, rng)
                              .empty());
                    CHECK(actions.react(world, x.struck, behind, sim::DefenderReaction::Hit, nullptr, {}, false, 3.0f,
                                        t, rng)
                              .empty());
                }
            }
            if (const auto* p = actions.playing(a)) {
                walled = walled || p->sequence.find("wall") != std::string::npos;
            }
        }
    };
    const float yaw = std::atan2((*way)[1], (*way)[0]) * 57.29578f;

    // One man 70 units on, his back to it: he flies the same way, turned to
    // the one that struck him, at 238 and 211 units a second, some 125 units;
    // the thrown one meets no wall in him.
    put(a, 0, yaw + 180);
    put(b, 70, yaw);
    put(c, 400, yaw);
    const int health = sim::hit_points(*world.character(b));
    REQUIRE_FALSE(throw_a(false).empty());
    CHECK(actions.thrown(a));
    CHECK(actions.knocked(a));
    run(true);
    REQUIRE(hits.size() == 1);
    CHECK(hits[0].thrown == a);
    CHECK(hits[0].struck == b);
    CHECK_FALSE(walled);
    MESSAGE("thrown to " << along(a) << ", the one 70 units on to " << along(b));
    CHECK(along(b) > 170.0f);
    CHECK(along(b) < 240.0f);
    CHECK(along(a) < along(b));
    CHECK(std::abs(std::remainder(world.entity(b)->yaw() - (yaw + 180), 360.0f)) < 5.0f);
    CHECK(sim::hit_points(*world.character(b)) == health); // Unhurt.
    CHECK_FALSE(actions.thrown(b));                         // Up again.
    CHECK(std::abs(world.entity(b)->position()[2] - home[2]) < 4.0f);

    // One behind another: the second is thrown by the first, not by the one
    // struck.
    put(a, 0, yaw + 180);
    put(b, 70, yaw + 180);
    put(c, 160, yaw + 90);
    REQUIRE_FALSE(throw_a(false).empty());
    run(true);
    REQUIRE(hits.size() == 2);
    CHECK(hits[0].struck == b);
    CHECK(hits[1].thrown == b);
    CHECK(hits[1].struck == c);
    CHECK(along(c) > 250.0f);

    // One who is not moved by it is told of once, and is still no wall: the
    // thrown one comes down before him.
    put(a, 0, yaw + 180);
    put(b, 70, yaw);
    put(c, 400, yaw);
    REQUIRE_FALSE(throw_a(false).empty());
    run(false);
    CHECK(hits.size() == 1);
    CHECK_FALSE(walled);
    CHECK(along(a) < 50.0f);
    CHECK(along(b) == doctest::Approx(70).epsilon(0.02));
    CHECK(std::abs(world.entity(a)->position()[2] - home[2]) < 4.0f);

    // A dead one's flight throws nobody, nor is the player ever thrown by one.
    put(a, 0, yaw + 180);
    REQUIRE(player.teleport(world, {home[0] + (*way)[0] * 70, home[1] + (*way)[1] * 70, home[2] + 2}));
    put(b, 300, yaw);
    REQUIRE_FALSE(throw_a(false).empty());
    run(true);
    CHECK(hits.empty());
    CHECK_FALSE(walled);
    REQUIRE(player.teleport(world, {home[0] - (*way)[0] * 100, home[1] - (*way)[1] * 100, home[2] + 2}));
    put(a, 0, yaw + 180);
    put(b, 70, yaw);
    REQUIRE_FALSE(throw_a(true).empty());
    run(true);
    CHECK(hits.empty());
}

TEST_CASE("Melee integration: an NPC with a melee weapon fights the player") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    const auto one = [&](std::string_view name) {
        const auto ids = world.find_by_name(name);
        REQUIRE(ids.size() == 1);
        return ids[0];
    };
    game::NpcCombat combat(fs);
    game::NpcActions actions(fs);
    std::mt19937 rng(3);
    // Armed: the thug with the baseball bat, the clawed shovelhead, the
    // thug with the .38 (a gun); not Jack.
    const sim::EntityId bat = one("thug_2");
    CHECK(combat.armed(world, bat));
    CHECK_FALSE(combat.shoots(bat));
    CHECK(combat.armed(world, one("sabbat_redshirt_3")));
    CHECK(combat.armed(world, one("thug_3")));
    CHECK(combat.shoots(one("thug_3")));
    CHECK_FALSE(combat.armed(world, one("Jack")));
    REQUIRE(combat.weapon(bat));
    CHECK(combat.weapon(bat)->feat == "Close_Combat_Melee");

    // Struck, he comes at the player standing 250 units off and swings, his
    // blows landing now and then; he never passes into the player.
    world.fire_input(bat, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    REQUIRE_FALSE(world.entity(bat)->hidden());
    const formats::Vec3 at = world.entity(bat)->position();
    REQUIRE(player.teleport(world, {at[0], at[1] - 250, at[2]}));
    player.move(world, {}, 1.0f / 60.0f);
    combat.provoke(world, bat);
    CHECK(combat.fighting(bat));
    // Each blow knocks the player back for half a second, and no attack
    // begins until that is over and a second more: between his attacks he
    // moves about them.
    int blows = 0, moved = 0;
    float nearest = 1e9f, first = -1, farthest = 0;
    for (int i = 1; i <= 60 * 15; ++i) {
        const float t = i / 60.0f;
        world.advance(1.0 / 60.0); // His senses run with the world.
        const auto landed = combat.update(world, actions, player, t, rng);
        if (!landed.empty()) {
            combat.player_knocked(t + 0.5f);
            if (first < 0) {
                first = std::hypot(world.entity(bat)->position()[0] - player.feet()[0],
                                   world.entity(bat)->position()[1] - player.feet()[1]);
            }
        }
        blows += static_cast<int>(landed.size());
        moved += combat.brawl(bat) == game::NpcCombat::Brawl::Idle;
        actions.update(world, t);
        const formats::Vec3 p = world.entity(bat)->position();
        nearest = std::min(nearest, std::hypot(p[0] - player.feet()[0], p[1] - player.feet()[1]));
        if (first >= 0) {
            farthest = std::max(farthest, std::hypot(p[0] - player.feet()[0], p[1] - player.feet()[1]));
        }
    }
    MESSAGE(blows << " blows in 15 s, the first landing " << first << " units off; " << moved << " frames moving about; "
                  << nearest << " to " << farthest << " units off after it");
    for (const std::string& line : combat.take_log()) {
        MESSAGE(line);
    }
    CHECK(blows >= 3);
    CHECK(blows <= 8); // A swing, then a second and a half at the least.
    CHECK(moved > 60);
    CHECK(nearest >= 28.0f);
    CHECK(combat.places().member(bat));
    CHECK(combat.choices(bat) > 3);
}

TEST_CASE("Melee integration: warned of a blow, an NPC dodges it or raises its guard, blocks it, and counters") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    // The player's blows as they call for a dodge: most for none (a step
    // back), katana_attack_Left_Right2 for ACT_DODGE_DUCK.
    game::MeleeAttack plain, duck;
    plain.label = "plain";
    duck.label = "duck";
    duck.dodge = "ACT_DODGE_DUCK";
    struct Run {
        sim::World world;
        sim::Player* player = nullptr;
        game::NpcCombat combat;
        game::NpcActions actions;
        std::mt19937 rng{5};
        sim::EntityId npc = sim::kNoEntity;
        float t = 0;
        int blows = 0;
        Run(const vfs::GameFileSystem& fs, const sim::Rules& rules, const formats::BspFile& bsp, std::string_view name)
            : world(bsp), combat(fs), actions(fs) {
            world.set_rules(&rules);
            world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
            world.start();
            player = &world.spawn_player();
            world.advance(0.1);
            npc = world.find_by_name(name).at(0);
            world.fire_input(npc, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
            // The player 90 units in front of it, where its counter reaches.
            const formats::Vec3 at = world.entity(npc)->position();
            REQUIRE(player->teleport(world, {at[0], at[1] - 90, at[2]}));
            world.entity(npc)->face(world, -90);
            player->move(world, {}, 1.0f / 60.0f);
            combat.provoke(world, npc);
        }
        void run(float seconds) {
            for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
                t += 1.0f / 60.0f;
                world.advance(1.0 / 60.0);
                blows += static_cast<int>(combat.update(world, actions, *player, t, rng).size());
                actions.update(world, t);
            }
        }
        std::vector<std::string> lines;
        void clear() {
            combat.take_log();
            lines.clear();
        }
        bool logged(std::string_view what) {
            for (std::string& line : combat.take_log()) {
                MESSAGE(line);
                lines.push_back(std::move(line));
            }
            return std::any_of(lines.begin(), lines.end(),
                               [&](const std::string& line) { return line.find(what) != std::string::npos; });
        }
    };
    using Brawl = game::NpcCombat::Brawl;

    SUBCASE("The shovelhead steps back from a blow at once, then counters with its claws, which strike") {
        Run r(fs, rules, bsp, "sabbat_redshirt_3");
        r.run(0.2f);
        REQUIRE(r.combat.fighting(r.npc));
        r.clear();
        const formats::Vec3 from = r.player->feet();
        REQUIRE(r.combat.warn_dodge(r.world, r.actions, r.npc, from, &plain, r.t + 1.0f, true, r.t));
        CHECK(r.combat.brawl(r.npc) == Brawl::Dodge);
        REQUIRE(r.actions.playing(r.npc));
        CHECK(r.actions.playing(r.npc)->sequence.find("stepback") != std::string::npos);
        // At half its step back, the swing still on: the counter.
        r.blows = 0;
        r.run(0.7f);
        CHECK(r.logged("counters (claws_dodge_attack)"));
        r.run(0.6f);
        CHECK(r.blows >= 1);
    }
    SUBCASE("A blow calling for a duck is ducked, until its swing is over, and never countered") {
        Run r(fs, rules, bsp, "sabbat_redshirt_3");
        r.run(0.2f);
        r.clear();
        REQUIRE(r.combat.warn_dodge(r.world, r.actions, r.npc, r.player->feet(), &duck, r.t + 0.6f, true, r.t));
        CHECK(r.combat.brawl(r.npc) == Brawl::Dodge);
        REQUIRE(r.actions.playing(r.npc));
        CHECK(r.actions.playing(r.npc)->sequence.find("duck") != std::string::npos);
        r.run(0.5f);
        CHECK(r.combat.brawl(r.npc) == Brawl::Dodge); // The swing goes on.
        r.run(0.3f);
        CHECK(r.combat.brawl(r.npc) != Brawl::Dodge);
        CHECK_FALSE(r.logged("counters"));
    }
    SUBCASE("Blocking when warned, it dodges once the block is over; the bat has no counter") {
        Run r(fs, rules, bsp, "thug_2");
        r.run(0.2f);
        REQUIRE(r.combat.fighting(r.npc));
        r.clear();
        r.combat.interrupt(r.npc); // (As the program's block: its attack cut short.)
        REQUIRE_FALSE(r.actions.react(r.world, r.npc, r.player->feet(), sim::DefenderReaction::Block, nullptr,
                                      "baseballbat", false, 3.0f, r.t, r.rng)
                          .empty());
        REQUIRE(r.combat.warn_dodge(r.world, r.actions, r.npc, r.player->feet(), &plain, r.t + 1.5f, true, r.t));
        CHECK(r.combat.brawl(r.npc) != Brawl::Dodge); // A block is not cut into.
        bool dodged = false;
        for (int i = 0; i < 60 && !dodged; ++i) {
            r.run(1.0f / 60.0f);
            dodged = r.combat.brawl(r.npc) == Brawl::Dodge;
        }
        CHECK(dodged);
        r.run(1.5f);
        CHECK(r.logged("dodges"));
        CHECK_FALSE(r.logged("counters")); // baseballbat_dodge_attack has no activity.
    }
    // A blow whose hit windows open at 0.2 and 0.4 of its swing.
    game::MeleeAttack swing;
    swing.label = "swing";
    swing.hits.resize(2);
    swing.hits[0].start = 0.2f;
    swing.hits[1].start = 0.4f;
    SUBCASE("Warned of a blow it blocks, it raises its guard until the blow's hit windows open") {
        Run r(fs, rules, bsp, "sabbat_redshirt_3");
        r.run(0.2f);
        REQUIRE(r.combat.fighting(r.npc));
        r.clear();
        REQUIRE(r.combat.warn_block(r.world, r.npc, r.player->feet(), &swing, r.t, r.t + 1.0f, r.t));
        // Within a tenth of a second (COND_SHOULD_BLOCK cuts short what it does).
        bool guard = false;
        for (int i = 0; i < 12 && !guard; ++i) {
            r.run(1.0f / 60.0f);
            guard = r.combat.brawl(r.npc) == Brawl::Guard;
        }
        REQUIRE(guard);
        REQUIRE(r.actions.playing(r.npc));
        CHECK(r.actions.playing(r.npc)->sequence.find("preblock") != std::string::npos);
        const float raised = r.t;
        while (r.combat.brawl(r.npc) == Brawl::Guard && r.t < raised + 2.0f) {
            r.run(1.0f / 60.0f);
        }
        // Held to 0.4 of the swing, which began just before it was raised.
        CHECK(r.t - raised == doctest::Approx(0.4f).epsilon(0.3));
        CHECK(r.logged("raises its guard"));
        // The task complete, its next choice at once: the guard's sequence cut off.
        const auto* now = r.actions.playing(r.npc);
        CHECK((!now || now->sequence.find("preblock") == std::string::npos));
    }
    SUBCASE("A warning waits for its next choice; a schedule begun otherwise (struck) clears it") {
        Run r(fs, rules, bsp, "sabbat_redshirt_3");
        r.run(0.2f);
        REQUIRE(r.combat.fighting(r.npc));
        r.clear();
        REQUIRE(r.combat.warn_block(r.world, r.npc, r.player->feet(), &swing, r.t, r.t + 1.0f, r.t));
        r.combat.interrupt(r.npc);
        r.run(0.5f);
        CHECK_FALSE(r.logged("raises its guard"));
    }
    SUBCASE("A blow it avoids reaching it, it blocks; a staggering block is heavy, then it counters") {
        Run r(fs, rules, bsp, "sabbat_redshirt_3");
        r.run(0.2f);
        r.clear();
        REQUIRE(r.combat.blocked(r.world, r.actions, r.npc, r.player->feet(), sim::DefenderReaction::Block, r.t));
        CHECK(r.combat.brawl(r.npc) == Brawl::Block);
        r.run(0.35f); // 0.3 s at the most.
        CHECK(r.combat.brawl(r.npc) != Brawl::Block);
        CHECK(r.logged("blocks (ACT_BLOCK_CLAWS)"));
        CHECK_FALSE(r.logged("counters"));
        r.clear();
        r.run(1.5f);
        r.clear();
        REQUIRE(r.combat.blocked(r.world, r.actions, r.npc, r.player->feet(), sim::DefenderReaction::BlockStagger, r.t));
        r.run(0.35f);
        CHECK(r.logged("blocks heavily"));
        CHECK(r.logged("counters (claws_dodge_attack)"));
    }
    SUBCASE("Dodging, the blow still reaching it is blocked") {
        Run r(fs, rules, bsp, "sabbat_redshirt_3");
        r.run(0.2f);
        REQUIRE(r.combat.warn_dodge(r.world, r.actions, r.npc, r.player->feet(), &plain, r.t + 1.0f, true, r.t));
        CHECK(r.combat.brawl(r.npc) == Brawl::Dodge);
        r.run(0.2f);
        REQUIRE(r.combat.blocked(r.world, r.actions, r.npc, r.player->feet(), sim::DefenderReaction::DodgeAttack, r.t));
        CHECK(r.combat.brawl(r.npc) == Brawl::Block);
    }
}

TEST_CASE("Melee integration: an NPC with fists fights the player on sight") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    const auto ids = world.find_by_name("thug_outback");
    REQUIRE(ids.size() == 1);
    const sim::EntityId thug = ids[0];
    game::NpcCombat combat(fs);
    game::NpcActions actions(fs);
    std::mt19937 rng(5);
    REQUIRE(combat.armed(world, thug));
    REQUIRE(combat.weapon(thug));
    CHECK(combat.weapon(thug)->feat == "Close_Combat_Brawl");

    // He hates the player: seen 150 units off (in front of him), he comes
    // and punches.
    world.fire_input(thug, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    const formats::Vec3 at = world.entity(thug)->position();
    bool placed = false;
    for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f}) {
        const float r = yaw / 57.29578f;
        const formats::Vec3 to{at[0] + 150.0f * std::cos(r), at[1] + 150.0f * std::sin(r), at[2]};
        const sim::Trace clear = world.trace({at[0], at[1], at[2] + 64}, {to[0], to[1], to[2] + 64}, {0, 0, 0},
                                             {0, 0, 0}, sim::contents::Solid, thug);
        if (clear.fraction == 1.0f && player.teleport(world, to)) {
            world.entity(thug)->set_value("angles", "0 " + std::to_string(yaw) + " 0");
            placed = true;
            break;
        }
    }
    REQUIRE(placed);
    player.move(world, {}, 1.0f / 60.0f);
    int blows = 0;
    float quickest = 0;
    const auto fight = [&](int from, int seconds) {
        blows = 0;
        quickest = 0;
        for (int i = from * 60 + 1; i <= (from + seconds) * 60; ++i) {
            const float t = i / 60.0f;
            world.advance(1.0 / 60.0); // His senses run with the world.
            blows += static_cast<int>(combat.update(world, actions, player, t, rng).size());
            actions.update(world, t);
            if (const auto* p = actions.playing(thug)) {
                quickest = std::max(quickest, p->rate);
            }
        }
    };
    fight(0, 15);
    CHECK(combat.fighting(thug));
    CHECK(blows >= 2);
    CHECK(quickest == doctest::Approx(1.0f));
    // Celerity by a script: his attacks 2.5 times as fast at level 5, his
    // walk as before (docs/scripting/disciplines.md#scripted-disciplines).
    const float walk = actions.ground_speed(world, thug, "ACT_RUN");
    world.fire_input(thug, "SetScriptedDiscipline", "celerity 5", sim::kNoEntity, sim::kNoEntity);
    fight(15, 15);
    CHECK(blows >= 2);
    CHECK(quickest == doctest::Approx(2.5f));
    CHECK(actions.ground_speed(world, thug, "ACT_RUN") == doctest::Approx(walk));
}

TEST_CASE("Melee integration: an NPC whose way is blocked kicks a kickable prop at the player") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_hub_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.load_prop_collision(fs);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    // A thug with his fists who hates the player, in the street.
    const formats::Vec3 street = world.entity(world.find("pedestrian_male").front())->position();
    char spot[96];
    std::snprintf(spot, sizeof spot, "%g %g %g", street[0], street[1] + 200.0f, street[2]);
    const sim::EntityId thug = world.create({{"classname", "npc_VHumanCombatant"},
                                             {"targetname", "kicker"},
                                             {"origin", spot},
                                             {"angles", "0 0 0"},
                                             {"model", "models/character/npc/common/gangmember_male_2/gangmember_male_2.mdl"},
                                             {"stattemplate", "NPCGeneric"},
                                             {"player_reaction", "D_HT 0"},
                                             {"additionalequipment", "item_w_fists"},
                                             {"allow_kick_hint_use", "1"}});
    world.spawn(thug);
    world.advance(0.1);
    const formats::Vec3 at = world.entity(thug)->position();
    // A clear run ahead of him: the player 500 units off, a kickable barrel
    // 250 units off in the way, and above and beside the way (25 to the
    // side, 55 to 105 up) a barrel hung in the air 230 off, in the way of
    // his way to the player (a box twice his width at his eyes) but not of
    // his sight of them nor of the barrel's line. (Nearer, the barrel's
    // middle 26 units up turns the two ways more than 10 degrees apart: the
    // original compares them normalized with their rises.)
    const std::string barrel = "models/scenery/trash/barrels/barreld.mdl";
    float yaw = -1;
    for (int k = 0; k < 16; ++k) {
        const float y = 22.5f * static_cast<float>(k);
        const float r = y / 57.29578f;
        const formats::Vec3 to{at[0] + 520.0f * std::cos(r), at[1] + 520.0f * std::sin(r), at[2] + 1};
        const sim::Trace clear = world.trace({at[0], at[1], at[2] + 1}, to, sim::kNpcHullMins, sim::kNpcHullMaxs,
                                             sim::contents::Solid, thug);
        if (clear.fraction == 1.0f && !clear.start_solid &&
            player.teleport(world, {at[0] + 500.0f * std::cos(r), at[1] + 500.0f * std::sin(r), at[2]})) {
            yaw = y;
            break;
        }
    }
    REQUIRE(yaw >= 0);
    world.entity(thug)->face(world, yaw);
    const float r = yaw / 57.29578f, c = std::cos(r), s = std::sin(r);
    const auto place = [&](const char* cls, float along, float aside, float up, const char* kickable) {
        char origin[96];
        std::snprintf(origin, sizeof origin, "%g %g %g", at[0] + along * c - aside * s, at[1] + along * s + aside * c,
                      at[2] + up);
        const sim::EntityId id = world.create(
            {{"classname", cls}, {"model", barrel}, {"origin", origin}, {"solid", "6"}, {"npc_kickable", kickable}});
        world.spawn(id);
        world.add_prop_collision(id);
        return id;
    };
    const sim::EntityId kicked = place("prop_physics", 250, 0, 26, "1");
    REQUIRE(world.physics().body(kicked));
    // In the way and kickable: the one he would kick; not one 40 degrees aside,
    // nor one not kickable.
    CHECK(game::kick_prop_for(world, thug, at, player) == kicked);
    world.fire_input(kicked, "Kill", {}, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.01);
    const sim::EntityId aside = place("prop_physics", 250.0f * std::cos(0.7f), 250.0f * std::sin(0.7f), 26, "1");
    const sim::EntityId dull = place("prop_physics", 250, 0, 26, "0");
    CHECK(game::kick_prop_for(world, thug, at, player) == sim::kNoEntity);
    world.fire_input(aside, "Kill", {}, sim::kNoEntity, sim::kNoEntity);
    world.fire_input(dull, "Kill", {}, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.01);
    const sim::EntityId target = place("prop_physics", 250, 0, 26, "1");
    place("prop_dynamic", 230, 25, 80, "0"); // The hung barrel.
    REQUIRE(game::kick_prop_for(world, thug, at, player) == target);

    game::NpcCombat combat(fs);
    game::NpcActions actions(fs);
    std::mt19937 rng(5);
    REQUIRE(combat.armed(world, thug));
    combat.provoke(world, thug);
    player.move(world, {}, 1.0f / 60.0f);
    bool kicked_it = false;
    formats::Vec3 v{};
    for (int i = 1; i <= 60 * 10 && !kicked_it; ++i) {
        const float t = i / 60.0f;
        world.advance(1.0 / 60.0);
        combat.update(world, actions, player, t, rng);
        for (const std::string& line : combat.take_log()) {
            if (line.find("kicks a prop") != std::string::npos) {
                kicked_it = true;
                const auto* b = world.physics().body(target);
                REQUIRE(b);
                v = {b->v[0], b->v[1], b->v[2]};
            }
        }
        actions.update(world, t);
    }
    // He went behind it and kicked it: at the player, as fast as its mass
    // times 100 (at most 1000), and 150 up besides.
    REQUIRE(kicked_it);
    const auto* b = world.physics().body(target);
    REQUIRE(b);
    const float speed = std::min(b->mass * 100.0f, 1000.0f);
    const formats::Vec3 to{player.feet()[0] - b->x[0], player.feet()[1] - b->x[1], 0};
    const float flat = std::hypot(v[0], v[1]);
    MESSAGE("kicked at " << flat << " across, " << v[2] << " up; the barrel's mass " << b->mass);
    CHECK((v[0] * to[0] + v[1] * to[1]) / (flat * std::hypot(to[0], to[1])) > std::cos(20.5f / 57.29578f));
    CHECK(std::hypot(flat, v[2] - 150.0f) == doctest::Approx(speed).epsilon(0.01));
    CHECK(v[2] > 150.0f - speed * 0.2f);
}

TEST_CASE("Melee integration: an NPC that loses sight of the player hunts where they were, then gives up") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    const auto ids = world.find_by_name("thug_outback");
    REQUIRE(ids.size() == 1);
    const sim::EntityId thug = ids[0];
    game::NpcCombat combat(fs);
    game::NpcActions actions(fs);
    std::mt19937 rng(7);
    REQUIRE(combat.armed(world, thug));
    // His gun put away: with one he turns to it when he cannot see or reach
    // the player (docs/scripting/melee.md#the-second-weapon).
    world.entity(thug)->set_value("alternateequipment", "");
    world.fire_input(thug, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    // What he tells the map of it (vampire.dll 0x10270c15, 0x1027a0bf).
    std::map<std::string, int> told;
    world.set_trace([&](const sim::TraceEntry& t) {
        if (t.target.starts_with("probe_")) {
            ++told[std::string(t.target.substr(6))];
        }
    });
    for (const char* output : {"OnLostPlayerLOS", "OnLostEnemyLOS", "OnLostPlayer", "OnLostEnemy"}) {
        world.fire_input(thug, "AddOutput", std::string(output) + " probe_" + output + ":Trigger::0:-1", sim::kNoEntity,
                         sim::kNoEntity);
    }
    const formats::Vec3 at = world.entity(thug)->position();
    float facing = -1;
    formats::Vec3 before{};
    for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f}) {
        const float r = yaw / 57.29578f;
        const formats::Vec3 to{at[0] + 150.0f * std::cos(r), at[1] + 150.0f * std::sin(r), at[2]};
        const sim::Trace clear = world.trace({at[0], at[1], at[2] + 64}, {to[0], to[1], to[2] + 64}, {0, 0, 0},
                                             {0, 0, 0}, sim::contents::Solid, thug);
        if (clear.fraction == 1.0f && player.teleport(world, to)) {
            world.entity(thug)->set_value("angles", "0 " + std::to_string(yaw) + " 0");
            facing = yaw;
            before = to;
            break;
        }
    }
    REQUIRE(facing >= 0);
    const auto run = [&](float seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            world.advance(1.0 / 60.0);
            combat.update(world, actions, player, static_cast<float>(world.time()), rng);
            actions.update(world, static_cast<float>(world.time()));
        }
    };
    // Seen, he comes at the player.
    const formats::Vec3 home = world.player()->feet();
    player.move(world, {}, 1.0f / 60.0f);
    run(3.0f);
    REQUIRE(combat.fighting(thug));
    CHECK_FALSE(combat.hunting(thug));
    combat.take_log();
    // The player gone from his sight to behind him (out of his view cone):
    // for 2.5 s he still knows where they are (the free knowledge), runs
    // there, and seeing them again fights on.
    bool behind = false;
    for (const float d : {300.0f, 200.0f, 150.0f}) {
        const float r = facing / 57.29578f;
        const formats::Vec3 to{at[0] - d * std::cos(r), at[1] - d * std::sin(r), at[2]};
        const sim::Trace clear = world.trace({at[0], at[1], at[2] + 64}, {to[0], to[1], to[2] + 64}, {0, 0, 0},
                                             {0, 0, 0}, sim::contents::Solid, thug);
        if (clear.fraction == 1.0f && player.teleport(world, to)) {
            behind = true;
            break;
        }
    }
    REQUIRE(behind);
    run(4.0f);
    CHECK(combat.fighting(thug));
    CHECK_FALSE(combat.hunting(thug));
    auto log = combat.take_log();
    REQUIRE(log.size() >= 2);
    CHECK(log.front().ends_with(" loses sight of the player"));
    CHECK(std::any_of(log.begin(), log.end(),
                      [](const std::string& line) { return line.ends_with(" sees the player again"); }));
    // The sight lost: OnLostPlayerLOS and OnLostEnemyLOS, each time; the
    // player is not given up yet.
    CHECK(told["OnLostPlayerLOS"] >= 1);
    CHECK(told["OnLostEnemyLOS"] == told["OnLostPlayerLOS"]);
    CHECK(told["OnLostPlayer"] == 0);
    // Gone for good (far off, out of his sight, by the node graph): he hunts
    // where he last knew them and looks about there.
    const formats::Vec3 known = player.feet();
    const auto graph = game::NavGraph::load(fs, "sm_warehouse_1");
    REQUIRE(graph);
    bool away = false;
    for (const formats::Vec3& n : graph->nodes()) {
        const formats::Vec3 here = world.entity(thug)->position();
        if (std::hypot(n[0] - here[0], n[1] - here[1]) < 700 || game::NavGraph::clear(world, thug, here, n)) {
            continue;
        }
        if (player.teleport(world, {n[0], n[1], n[2] + 8})) {
            away = true;
            break;
        }
    }
    REQUIRE(away);
    (void)home;
    run(1.0f);
    REQUIRE_FALSE(world.perception().awareness(thug)->sees);
    run(6.0f);
    CHECK(combat.fighting(thug));
    CHECK(combat.hunting(thug));
    log = combat.take_log();
    REQUIRE_FALSE(log.empty());
    CHECK(log.front().ends_with(" loses sight of the player"));
    CHECK(log.back().ends_with(" looks about where the player was"));
    const formats::Vec3 where = world.entity(thug)->position();
    MESSAGE("hunting " << std::hypot(where[0] - known[0], where[1] - known[1]) << " units from where the player was");
    // A minute unseen, he gives up: no longer fighting, nor alert.
    run(55.0f);
    CHECK_FALSE(combat.fighting(thug));
    CHECK_FALSE(combat.hunting(thug));
    CHECK_FALSE(world.perception().alert(thug));
    log = combat.take_log();
    REQUIRE_FALSE(log.empty());
    CHECK(log.back().ends_with(" gives up the hunt"));
    // Given up: OnLostPlayer, once, and not OnLostEnemy (that is for an NPC).
    world.advance(0.1);
    CHECK(told["OnLostPlayer"] == 1);
    CHECK(told["OnLostEnemy"] == 0);
    // Back in his sight (before him where he stands now: he sees from
    // there, not from where the map put him), he fights again.
    {
        sim::Entity& e = *world.entity(thug);
        const formats::Vec3 here = e.position();
        bool placed = false;
        for (int k = 0; k < 16 && !placed; ++k) {
            const float yaw = static_cast<float>(k) * 22.5f / 57.29578f;
            for (const float away : {80.0f, 50.0f, 120.0f}) {
                const formats::Vec3 to{here[0] + away * std::cos(yaw), here[1] + away * std::sin(yaw), here[2] + 2.0f};
                if (game::NavGraph::clear(world, thug, here, to) && player.teleport(world, to)) {
                    e.face(world, yaw * 57.29578f); // And he looks that way.
                    placed = true;
                    break;
                }
            }
        }
        (void)before;
        REQUIRE(placed);
    }
    run(1.5f);
    CHECK(combat.fighting(thug));
}

TEST_CASE("Out of sight: the shares a gunman's percent_occluded keys make") {
    // Spawn's thresholds (0x102990f3): each share over their sum, added up.
    CHECK(game::occluded_thresholds(10, 30, 10, 20, 30) == std::array<int, 4>{10, 40, 50, 70});
    CHECK(game::occluded_thresholds(0, 0, 0, 0, 100) == std::array<int, 4>{0, 0, 0, 0});
    CHECK(game::occluded_thresholds(100, 0, 0, 0, 0) == std::array<int, 4>{100, 100, 100, 100});
    CHECK(game::occluded_thresholds(1, 1, 1, 1, 0) == std::array<int, 4>{25, 50, 75, 100});
    CHECK(game::occluded_thresholds(1, 1, 1, 0, 0) == std::array<int, 4>{33, 66, 99, 99});
    // None given (or adding to nothing): the defaults, 10, 30, 10, 20, 30.
    CHECK(game::occluded_thresholds(0, 0, 0, 0, 0) == std::array<int, 4>{10, 40, 50, 70});
}

TEST_CASE("Melee integration: a gunman that loses sight of the player waits, takes cover, walks, flanks or runs") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    const auto graph = game::NavGraph::load(fs, "sm_warehouse_1");
    REQUIRE(graph);
    // Out of his squad; in it, its memory holding only his own sighting;
    // in it, a squadmate seeing the player.
    enum class Squad { Out, Alone, Sees };
    struct Case {
        const char* key;
        Squad squad;
        std::vector<std::string> lines; // One of these is what he does.
    };
    const std::string squad = " (its squad sees the player)";
    const std::vector<Case> cases = {
        {"percent_occluded_wait", Squad::Out, {" waits for the player to show"}},
        {"percent_occluded_cover", Squad::Out, {" takes cover from where the player was"}},
        {"percent_occluded_walk", Squad::Out, {" walks to where the player was"}},
        {"percent_occluded_flank", Squad::Out,
         {" flanks the player", " finds no way round: runs to where the player was"}},
        {"percent_occluded_chase", Squad::Out, {" runs to where the player was"}},
        // His own sighting, still in his squad's memory, is not his squad
        // seeing them (OpenBL's): the lone choices.
        {"percent_occluded_cover", Squad::Alone, {" takes cover from where the player was"}},
        {"percent_occluded_walk", Squad::Alone, {" walks to where the player was"}},
        // A squadmate seeing them: its variants (..._WAIT_FOR_OCCLUDED_ENEMY_SQUAD,
        // _COVER_FROM_OCCLUDED_ENEMY_SQUAD, _CHASE_ENEMY_WALK_SQUAD, and
        // _CHASE_ENEMY_SQUAD for the flank and the chase alike).
        {"percent_occluded_wait", Squad::Sees, {" waits for the player to show" + squad}},
        {"percent_occluded_cover", Squad::Sees, {" takes cover from where the player was" + squad}},
        {"percent_occluded_walk", Squad::Sees, {" walks at the player" + squad}},
        {"percent_occluded_flank", Squad::Sees, {" runs at the player" + squad}},
        {"percent_occluded_chase", Squad::Sees, {" runs at the player" + squad}},
    };
    for (const Case& c : cases) {
        CAPTURE(c.key);
        CAPTURE(static_cast<int>(c.squad));
        sim::World world(bsp);
        world.set_rules(&rules);
        world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        sim::Player& player = world.spawn_player();
        world.advance(0.1);
        const sim::EntityId thug = world.find_by_name("thug_outback").at(0);
        sim::Entity& e = *world.entity(thug);
        REQUIRE(world.squads().same_squad(thug, thug));
        if (c.squad == Squad::Out) {
            world.squads().leave(thug);
        }
        // A squadmate of his (he has none: another NPC joins him) to see the
        // player once he no longer does.
        sim::EntityId mate = sim::kNoEntity;
        if (c.squad == Squad::Sees) {
            for (std::size_t i = 0; i < world.entity_count() && mate == sim::kNoEntity; ++i) {
                const auto m = static_cast<sim::EntityId>(i);
                const sim::Entity* other = world.entity(m);
                if (m != thug && other && !other->removed() && other->classname().starts_with("npc_V")) {
                    mate = m;
                }
            }
            REQUIRE(mate != sim::kNoEntity);
            world.squads().join(mate, world.squads().squad_of(thug));
            REQUIRE(world.squads().same_squad(thug, mate));
        }
        bool mate_sees = false;
        // thug_outback with a .38 and this share alone.
        e.set_value("additionalequipment", "item_w_thirtyeight");
        for (const char* key : {"percent_occluded_wait", "percent_occluded_cover", "percent_occluded_walk",
                                "percent_occluded_flank", "percent_occluded_chase"}) {
            e.set_value(key, std::string_view(key) == c.key ? "100" : "0");
        }
        game::NpcCombat combat(fs);
        combat.reset(graph);
        game::NpcActions actions(fs);
        std::mt19937 rng(7);
        REQUIRE(combat.armed(world, thug));
        world.fire_input(thug, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
        const formats::Vec3 at = e.position();
        bool seen = false;
        for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f}) {
            const float r = yaw / 57.29578f;
            const formats::Vec3 to{at[0] + 150.0f * std::cos(r), at[1] + 150.0f * std::sin(r), at[2]};
            const sim::Trace clear = world.trace({at[0], at[1], at[2] + 64}, {to[0], to[1], to[2] + 64}, {0, 0, 0},
                                                 {0, 0, 0}, sim::contents::Solid, thug);
            if (clear.fraction == 1.0f && player.teleport(world, to)) {
                e.set_value("angles", "0 " + std::to_string(yaw) + " 0");
                seen = true;
                break;
            }
        }
        REQUIRE(seen);
        const auto run = [&](float seconds) {
            for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
                if (mate_sees) {
                    world.squads().report_seen(mate, player.id(), player.position(), {}, world.time());
                }
                world.advance(1.0 / 60.0);
                combat.update(world, actions, player, static_cast<float>(world.time()), rng);
                actions.update(world, static_cast<float>(world.time()));
            }
        };
        player.move(world, {}, 1.0f / 60.0f);
        run(2.0f);
        REQUIRE(combat.fighting(thug));
        combat.take_log();
        // Gone far off, out of his sight: what his share has him do.
        bool away = false;
        for (const formats::Vec3& n : graph->nodes()) {
            const formats::Vec3 here = e.position();
            if (std::hypot(n[0] - here[0], n[1] - here[1]) < 700 || game::NavGraph::clear(world, thug, here, n)) {
                continue;
            }
            if (player.teleport(world, {n[0], n[1], n[2] + 8})) {
                away = true;
                break;
            }
        }
        REQUIRE(away);
        mate_sees = c.squad == Squad::Sees;
        const formats::Vec3 left = e.position();
        run(4.0f);
        const auto log = combat.take_log();
        REQUIRE_FALSE(log.empty());
        CHECK(log.front().ends_with(" loses sight of the player"));
        const bool did = std::any_of(log.begin(), log.end(), [&](const std::string& line) {
            return std::any_of(c.lines.begin(), c.lines.end(), [&](const std::string& l) { return line.ends_with(l); });
        });
        CHECK(did);
        for (const std::string& line : log) {
            MESSAGE(line);
        }
        const formats::Vec3 now = e.position();
        const float moved = std::hypot(now[0] - left[0], now[1] - left[1]);
        MESSAGE("moved " << moved << " units in 4 s");
        if (std::string_view(c.key) == "percent_occluded_wait") {
            CHECK(moved < 8.0f); // Idling and looking about where he stood.
        } else if (std::string_view(c.key) != "percent_occluded_cover") {
            CHECK(moved > 40.0f);
        }
        CHECK(combat.hunting(thug));
    }
}

TEST_CASE("Melee integration: a gunman turns to his melee weapon up close, and back to his gun") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    const auto graph = game::NavGraph::load(fs, "sm_warehouse_1");
    REQUIRE(graph);
    // What he holds, what he carries, how far the player stands, and
    // whether both places in the melee are taken by two nearer.
    struct Case {
        const char *held, *carried;
        float away;
        bool taken, changes;
        bool vick = false; // Bishop Vick, who keeps his gun.
    };
    const Case cases[] = {
        {"item_w_thirtyeight", "item_w_tire_iron", 70.0f, false, true},
        {"item_w_thirtyeight", "item_w_tire_iron", 150.0f, false, false}, // Not too close for his gun.
        {"item_w_thirtyeight", "", 70.0f, false, false},                  // Nothing else to turn to.
        {"item_w_thirtyeight", "item_w_uzi", 70.0f, false, false},        // Another gun is no melee weapon.
        {"item_w_thirtyeight", "item_w_tire_iron", 70.0f, true, false},   // No place in the melee.
        {"item_w_thirtyeight", "item_w_tire_iron", 70.0f, false, false, true},
    };
    for (const Case& c : cases) {
        CAPTURE(c.vick);
        CAPTURE(c.carried);
        CAPTURE(c.away);
        CAPTURE(c.taken);
        formats::BspFile map = bsp;
        auto entities = bsp.entity_pairs;
        for (auto& pairs : entities) {
            const bool his = std::any_of(pairs.begin(), pairs.end(), [](const auto& p) { return p.second == "thug_outback"; });
            for (auto& [key, value] : pairs) {
                if (c.vick && his && key == "classname") {
                    value = "npc_VSabbatGunman";
                }
            }
        }
        map.set_entities(std::move(entities));
        sim::World world(map);
        world.set_rules(&rules);
        world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        sim::Player& player = world.spawn_player();
        world.advance(0.1);
        const sim::EntityId thug = world.find_by_name("thug_outback").at(0);
        sim::Entity& e = *world.entity(thug);
        e.set_value("additionalequipment", c.held);
        e.set_value("alternateequipment", c.carried);
        if (c.vick) {
            e.set_value("stattemplate", "BishopVick");
        }
        game::NpcCombat combat(fs);
        combat.reset(graph);
        game::NpcActions actions(fs);
        std::mt19937 rng(7);
        REQUIRE(combat.armed(world, thug));
        world.fire_input(thug, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
        const formats::Vec3 at = e.position();
        bool there = false;
        for (float yaw = 0.0f; yaw < 360.0f && !there; yaw += 45.0f) {
            const float r = yaw / 57.29578f;
            const formats::Vec3 to{at[0] + c.away * std::cos(r), at[1] + c.away * std::sin(r), at[2]};
            const sim::Trace clear = world.trace({at[0], at[1], at[2] + 40}, {to[0], to[1], to[2] + 40}, {-16, -16, -20},
                                                 {16, 16, 20}, sim::contents::Solid, thug);
            if (clear.fraction == 1.0f && player.teleport(world, to)) {
                e.set_value("angles", "0 " + std::to_string(yaw) + " 0");
                there = true;
            }
        }
        REQUIRE(there);
        if (c.taken) {
            // Two others in them, at the player's own feet as far as is known.
            std::vector<sim::EntityId> others;
            for (sim::EntityId id = 0; id < world.entity_count() && others.size() < 2; ++id) {
                sim::Entity* o = world.entity(id);
                if (id != thug && o && o->classname().starts_with("npc_V") && world.character(id)) {
                    o->place(world, player.feet(), 0.0f);
                    others.push_back(id);
                    combat.places().add(id, [](sim::EntityId) { return 0.0f; });
                }
            }
            REQUIRE(others.size() == 2);
        }
        std::optional<float> drew, back;
        std::string held_then;
        std::vector<std::string> lines;
        // No blow of his is resolved: the player stands there unhurt.
        for (int i = 0; i < 60 * 24 && !back; ++i) {
            world.advance(1.0 / 60.0);
            const float now = static_cast<float>(world.time());
            combat.update(world, actions, player, now, rng);
            actions.update(world, now);
            for (std::string& l : combat.take_log()) {
                lines.push_back(std::to_string(now) + ": " + l);
            }
            for (const sim::EntityId id : combat.take_rearmed()) {
                REQUIRE(id == thug);
                if (!drew) {
                    drew = now;
                    held_then = std::string(e.value("additionalequipment"));
                    CHECK_FALSE(combat.shoots(thug));
                    CHECK(combat.places().member(thug));
                    CHECK(combat.fighting(thug));
                } else {
                    back = now;
                }
            }
            if (!c.changes && i > 60 * 6) {
                break;
            }
        }
        CHECK(drew.has_value() == c.changes);
        if (!c.changes) {
            CHECK(e.value("additionalequipment") == c.held);
            CHECK(e.value("alternateequipment") == c.carried);
            continue;
        }
        for (const std::string& l : lines) {
            INFO(l);
        }
        CHECK(held_then == c.carried);
        // 7.5 to 15 s in the melee, then his gun (at the choice after).
        REQUIRE(back);
        CHECK(*back - *drew >= game::NpcCombat::kMeleeForMin);
        CHECK(*back - *drew < game::NpcCombat::kMeleeForMax + 4.0f);
        CHECK(e.value("additionalequipment") == c.held);
        CHECK(e.value("alternateequipment") == c.carried);
        CHECK(combat.shoots(thug));
        CHECK_FALSE(combat.places().member(thug));
        // Not again for 5 s, however close.
        const float until = static_cast<float>(world.time()) + game::NpcCombat::kMeleeAgainMin - 0.1f;
        while (world.time() < until) {
            world.advance(1.0 / 60.0);
            combat.update(world, actions, player, static_cast<float>(world.time()), rng);
            actions.update(world, static_cast<float>(world.time()));
        }
        CHECK(combat.take_rearmed().empty());
    }
}

TEST_CASE("Melee integration: an NPC finds its way to the player by the node graph") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    auto graph = game::NavGraph::load(fs, "sm_warehouse_1");
    REQUIRE(graph);
    const sim::EntityId thug = world.find_by_name("thug_outback").at(0);
    // His gun put away: with one he turns to it when he cannot see or reach
    // the player (docs/scripting/melee.md#the-second-weapon).
    world.entity(thug)->set_value("alternateequipment", "");
    world.fire_input(thug, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    const formats::Vec3 at = world.entity(thug)->position();
    // The doors' knobs unlocked: a door is as locked to an NPC as its nearer
    // knob, as to the player (CBaseDoor's lock test, 0x100eec70, from the
    // NPC's door handling and its move probe), and some here are locked
    // (officedoor3's difficulty 1 and 4, halfdoor's 3), which would hold
    // him where the original's would be held too.
    for (const sim::EntityId knob : world.find_by_class("prop_doorknob")) {
        world.fire_input(knob, "Unlock", {}, sim::kNoEntity, sim::kNoEntity);
    }

    // The player at a node 150 to 1000 units off that the thug cannot go
    // to in a straight line, the way there a detour (half again as long):
    // up the stairs, through an office door he opens and past a patrolling
    // thug he steps around. Without the graph he stops 141 units short.
    // (The links he could only jump are not his: the way is the long one
    // round by the offices, some 1,300 units. The graph also links across
    // the stairs' side, which he cannot walk: each such link is found so
    // and left as he comes to it, and he climbs the stairs from their foot
    // and reaches the player on their floor in about 10 s. Until
    // 2026-12-20 he walked into each until stuck, some 12 s at the stairs,
    // and took 28 s.)
    const auto length = [](const std::vector<formats::Vec3>& way, formats::Vec3 from) {
        float sum = 0;
        for (const formats::Vec3& p : way) {
            sum += std::hypot(p[0] - from[0], p[1] - from[1]);
            from = p;
        }
        return sum;
    };
    std::optional<formats::Vec3> spot;
    for (const formats::Vec3& n : graph->nodes()) {
        const float d = std::hypot(n[0] - at[0], n[1] - at[1]);
        if (d < 150 || d > 1000 || game::NavGraph::clear(world, thug, at, n)) {
            continue;
        }
        const auto way = graph->path(world, thug, at, n);
        if (way.empty() || length(way, at) < 1.6f * d || !player.teleport(world, {n[0], n[1], n[2] + 8})) {
            continue;
        }
        spot = n;
        break;
    }
    REQUIRE(spot);
    player.move(world, {}, 1.0f / 60.0f);
    const auto way = graph->path(world, thug, at, player.feet());
    CHECK(way.size() >= 2);

    game::NpcCombat combat(fs);
    combat.reset(std::move(graph));
    game::NpcActions actions(fs);
    std::mt19937 rng(7);
    combat.provoke(world, thug);
    float nearest = 1e9f;
    for (int i = 1; i <= 60 * 15; ++i) {
        const float t = i / 60.0f;
        combat.update(world, actions, player, t, rng);
        world.advance(1.0 / 60.0); // Doors swing.
        actions.update(world, t);
        const formats::Vec3 p = world.entity(thug)->position();
        if (std::abs(p[2] - player.feet()[2]) < 24.0f) { // On the player's floor.
            nearest = std::min(nearest, std::hypot(p[0] - player.feet()[0], p[1] - player.feet()[1]));
        }
    }
    CHECK(nearest <= game::NpcCombat::kReach + 12.0f);
}

TEST_CASE("Melee integration: the dead drop their weapons, which the player picks up") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    const sim::EntityId bat = world.find_by_name("thug_2").at(0);
    world.fire_input(bat, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    const formats::Vec3 at = world.entity(bat)->position();
    const std::size_t before = world.entity_count();
    REQUIRE(world.hurt_npc(bat, 1000, 1, player.id()));
    // The baseball bat on the floor by him.
    REQUIRE(world.entity_count() == before + 1);
    const sim::EntityId dropped = static_cast<sim::EntityId>(before);
    const sim::Entity* item = world.entity(dropped);
    CHECK(item->classname() == "item_w_baseball_bat");
    CHECK(std::hypot(item->position()[0] - at[0], item->position()[1] - at[1]) < 24.0f);
    CHECK(std::abs(item->position()[2] - at[2]) < 4.0f);
    CHECK(item->can_use());
    // Killed again: nothing more.
    CHECK_FALSE(world.hurt_npc(bat, 1000, 1, player.id()));
    CHECK(world.entity_count() == before + 1);
    // Picked up: in the inventory, gone from the floor.
    REQUIRE(world.entity(dropped)->use(world, player.id()));
    CHECK(player.character()->items["item_w_baseball_bat"] == 1);
    CHECK(world.entity(dropped)->removed());
    // Fists, claws and guns' holders: the shovelhead's claws are hidden, kept.
    const sim::EntityId claws = world.find_by_name("sabbat_redshirt_3").at(0);
    world.hurt_npc(claws, 1000, 1, player.id());
    CHECK(world.entity_count() == before + 1);
}

TEST_CASE("Melee integration: a dead thug falls limp as a ragdoll") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.start();
    const sim::EntityId id = world.find_by_name("thug_2").at(0);
    const std::string model = formats::normalize_game_path(world.entity(id)->value("model"));
    const auto mdl = formats::parse_mdl(*fs.read(model));
    std::string phy_path = model;
    phy_path.replace(phy_path.size() - 4, 4, ".phy");
    const auto phy_data = fs.read(phy_path);
    REQUIRE(phy_data);
    const auto phy = formats::parse_phy(*phy_data);

    // Standing where he stands, in his bind pose, pushed back.
    const formats::Vec3 at = world.entity(id)->position();
    auto pose = formats::mdl_bind_transforms(mdl.bones);
    for (auto& m : pose) {
        m[0][3] += at[0];
        m[1][3] += at[1];
        m[2][3] += at[2];
    }
    auto ragdoll = game::Ragdoll::make(mdl, phy, pose, {0, 60, 0});
    REQUIRE(ragdoll);
    const float floor = at[2];
    for (int i = 0; i < 60 * 6 && !ragdoll->asleep(); ++i) {
        ragdoll->step(world, 1.0f / 60.0f, id);
    }
    CHECK(ragdoll->asleep());
    // Down on the floor, every bone above it, and in one piece: no bone
    // further from its parent than in the bind pose (a little give).
    const auto lying = ragdoll->pose();
    const auto bind = formats::mdl_bind_transforms(mdl.bones);
    CHECK(ragdoll->centre()[2] < floor + 16.0f);
    int below = 0, stretched = 0;
    for (std::size_t b = 0; b < lying.size(); ++b) {
        below += lying[b][2][3] < floor - 4.0f ? 1 : 0;
        if (const std::int32_t p = mdl.bones[b].parent; p >= 0) {
            const auto length = [&](const std::vector<formats::MdlMatrix>& m) {
                const auto& a = m[b];
                const auto& c = m[static_cast<std::size_t>(p)];
                return std::hypot(a[0][3] - c[0][3], a[1][3] - c[1][3], a[2][3] - c[2][3]);
            };
            stretched += length(lying) > length(bind) + 2.0f ? 1 : 0;
        }
    }
    CHECK(below == 0);
    CHECK(stretched == 0);
}

// A step is cut into substeps of 1/480 s (eight at most), and the program
// steps a frame's ragdolls with the world's traces focused on each
// (docs/scripting/melee.md#what-a-step-costs): at 240 steps a second, two
// substeps each, the thug falls as he does at 60.
TEST_CASE("Melee integration: a ragdoll stepped 240 times a second falls limp as at 60") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.start();
    const sim::EntityId id = world.find_by_name("thug_2").at(0);
    const std::string model = formats::normalize_game_path(world.entity(id)->value("model"));
    const auto mdl = formats::parse_mdl(*fs.read(model));
    std::string phy_path = model;
    phy_path.replace(phy_path.size() - 4, 4, ".phy");
    const auto phy_data = fs.read(phy_path);
    REQUIRE(phy_data);
    const auto phy = formats::parse_phy(*phy_data);
    const formats::Vec3 at = world.entity(id)->position();
    auto pose = formats::mdl_bind_transforms(mdl.bones);
    for (auto& m : pose) {
        m[0][3] += at[0];
        m[1][3] += at[1];
        m[2][3] += at[2];
    }
    auto ragdoll = game::Ragdoll::make(mdl, phy, pose, {0, 60, 0});
    REQUIRE(ragdoll);
    const float floor = at[2];
    for (int i = 0; i < 240 * 6 && !ragdoll->asleep(); ++i) {
        world.begin_trace_focus();
        ragdoll->step(world, 1.0f / 240.0f, id);
        world.end_trace_focus();
    }
    CHECK(ragdoll->asleep());
    const auto lying = ragdoll->pose();
    const auto bind = formats::mdl_bind_transforms(mdl.bones);
    CHECK(ragdoll->centre()[2] < floor + 16.0f);
    int below = 0, stretched = 0;
    for (std::size_t b = 0; b < lying.size(); ++b) {
        below += lying[b][2][3] < floor - 4.0f ? 1 : 0;
        if (const std::int32_t p = mdl.bones[b].parent; p >= 0) {
            const auto length = [&](const std::vector<formats::MdlMatrix>& m) {
                const auto& a = m[b];
                const auto& c = m[static_cast<std::size_t>(p)];
                return std::hypot(a[0][3] - c[0][3], a[1][3] - c[1][3], a[2][3] - c[2][3]);
            };
            stretched += length(lying) > length(bind) + 2.0f ? 1 : 0;
        }
    }
    CHECK(below == 0);
    CHECK(stretched == 0);
}

// A map's ragdoll (prop_ragdoll, CRagdollProp's Spawn, vampire.dll
// 0x10154e40): posed by its first sequence's first frame where the map
// places it, then its physics takes it: it falls limp onto the floor, in one
// piece. It has no rigid body of its own in the world's traces.
TEST_CASE("Melee integration: a map's ragdoll falls limp from where it is placed") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/hw_netcafe_1.bsp"));
    sim::World world(bsp);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    const sim::EntityId id = world.find_by_name("PrissyMcButterjizzles").at(0);
    const sim::Entity& e = *world.entity(id);
    REQUIRE(e.classname() == "prop_ragdoll");
    const formats::Vec3 o = e.origin();
    CHECK(world.trace_prop(id, {o[0], o[1], o[2] + 100}, {o[0], o[1], o[2] - 100}).fraction == 1.0f);
    const std::string model = formats::normalize_game_path(std::string(e.value("model")));
    std::string phy_path = model;
    phy_path.replace(phy_path.size() - 4, 4, ".phy");
    const auto mdl = formats::parse_mdl(*fs.read(model));
    const auto phy = formats::parse_phy(*fs.read(phy_path));
    formats::Vec3 angles{};
    std::sscanf(std::string(e.value("angles")).c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
    auto ragdoll = game::Ragdoll::make(mdl, phy, game::Ragdoll::placed_pose(mdl, o, angles), {0, 0, 0});
    REQUIRE(ragdoll);
    const float start = ragdoll->centre()[2];
    for (int i = 0; i < 60 * 8 && !ragdoll->asleep(); ++i) {
        ragdoll->step(world, 1.0f / 60.0f, id);
    }
    CHECK(ragdoll->asleep());
    const formats::Vec3 c = ragdoll->centre();
    MESSAGE("the pelvis from " << start << " to " << c[2]);
    CHECK(c[2] <= start + 1.0f);
    // On the floor: close below its pelvis.
    CHECK(world.trace(c, {c[0], c[1], c[2] - 48.0f}, {0, 0, 0}, {0, 0, 0}, sim::contents::Solid).fraction < 1.0f);
    const auto lying = ragdoll->pose();
    const auto bind = formats::mdl_bind_transforms(mdl.bones);
    int stretched = 0;
    for (std::size_t b = 0; b < lying.size(); ++b) {
        if (const std::int32_t p = mdl.bones[b].parent; p >= 0) {
            const auto length = [&](const std::vector<formats::MdlMatrix>& m) {
                const auto& a = m[b];
                const auto& q = m[static_cast<std::size_t>(p)];
                return std::hypot(a[0][3] - q[0][3], a[1][3] - q[1][3], a[2][3] - q[2][3]);
            };
            stretched += length(lying) > length(bind) + 2.0f ? 1 : 0;
        }
    }
    CHECK(stretched == 0);
    // Shot (CRagdollBulletEnumerator's 4000 along the line, on its root body
    // where it is struck): woken, and moved the way it was pushed.
    ragdoll->push(c, {4000.0f, 0.0f, 0.0f});
    CHECK_FALSE(ragdoll->asleep());
    for (int i = 0; i < 15; ++i) {
        ragdoll->step(world, 1.0f / 60.0f, id);
    }
    CHECK(ragdoll->centre()[0] > c[0] + 4.0f);
}

// Hitboxes (docs/scripting/damage.md#hit-groups): a shot's line through
// the gang member's head meets his head's hitbox (group 1), one above him
// nothing; the head doubles a shot's hits before the soak (vampire.dll's
// TraceAttack, 0x10266780: sk_npc_head 2), gear makes them a hundredth.
TEST_CASE("Melee integration: shots meet the hitboxes and their groups") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto mdl = formats::parse_mdl(*fs.read("models/character/npc/common/gangmember_male_2/gangmember_male_2.mdl"));
    REQUIRE_FALSE(mdl.hitbox_sets.empty());
    const auto bones = formats::mdl_bind_transforms(mdl.bones);
    const formats::MdlHitbox* head = nullptr;
    for (const auto& box : mdl.hitbox_sets.front().hitboxes) {
        head = box.group == 1 ? &box : head;
    }
    REQUIRE(head != nullptr);
    const auto& m = bones[static_cast<std::size_t>(head->bone)];
    formats::Vec3 c{};
    for (std::size_t r = 0; r < 3; ++r) {
        c[r] = m[r][3];
        for (std::size_t k = 0; k < 3; ++k) {
            c[r] += m[r][k] * (head->min[k] + head->max[k]) * 0.5f;
        }
    }
    const auto hit = game::trace_hitboxes(mdl, bones, {c[0] - 100, c[1], c[2]}, {c[0] + 100, c[1], c[2]});
    REQUIRE(hit);
    CHECK(hit->group == 1);
    CHECK(hit->fraction > 0.3f);
    CHECK(hit->fraction < 0.5f);
    CHECK_FALSE(game::trace_hitboxes(mdl, bones, {c[0] - 100, c[1], c[2] + 60}, {c[0] + 100, c[1], c[2] + 60}));
    CHECK(game::npc_hit_group_scale(1) == 2.0f);
    CHECK(game::npc_hit_group_scale(2) == 1.0f);
    CHECK(game::npc_hit_group_scale(7) == 1.0f);
    CHECK(game::npc_hit_group_scale(10) == doctest::Approx(0.01f));
    CHECK(game::player_hit_group_scale(1) == 2.0f);
    CHECK(game::player_hit_group_scale(2) == 1.0f);
    CHECK(game::player_hit_group_scale(10) == 1.0f);
    // (The scales do not reach a gun's damage: sim::ranged_damage,
    // tests/test_ranged.cpp.)
}

TEST_CASE("Melee integration: an NPC with a gun shoots the player from where he sees them") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    const sim::EntityId gun = world.find_by_name("thug_3").at(0);
    CHECK(game::gun_class("item_w_thirtyeight", "thirtyeight") == "SMITH");
    game::NpcCombat combat(fs);
    game::NpcActions actions(fs);
    std::mt19937 rng(11);
    REQUIRE(combat.shoots(gun) == false); // Not looked at yet.
    REQUIRE(combat.armed(world, gun));
    CHECK(combat.weapon(gun)->feat == "Ranged_Combat");
    world.fire_input(gun, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    // The player in the open 200 units off, in sight.
    const formats::Vec3 at = world.entity(gun)->position();
    bool placed = false;
    for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f}) {
        const float r = yaw / 57.29578f;
        const formats::Vec3 to{at[0] + 200.0f * std::cos(r), at[1] + 200.0f * std::sin(r), at[2]};
        const sim::Trace clear = world.trace({at[0], at[1], at[2] + 56}, {to[0], to[1], to[2] + 56}, {-16, -16, -16},
                                             {16, 16, 16}, sim::contents::Solid, gun);
        if (clear.fraction == 1.0f && player.teleport(world, to)) {
            placed = true;
            break;
        }
    }
    REQUIRE(placed);
    player.move(world, {}, 1.0f / 60.0f);
    combat.provoke(world, gun);
    int shots = 0, reloads = 0, tracers = 0;
    float nearest = 1e9f;
    for (int i = 1; i <= 60 * 30; ++i) {
        const float t = i / 60.0f;
        world.advance(1.0 / 60.0); // His senses run with the world.
        for (const game::NpcBlow& b : combat.update(world, actions, player, t, rng)) {
            if (i <= 60 * 15) {
                shots += b.attack == nullptr ? 1 : 0;
                CHECK(b.shot.has_value()); // Its line, for the player's hitboxes.
            }
        }
        for (const std::string& line : combat.take_log()) {
            reloads += line.find("reload") != std::string::npos ? 1 : 0;
        }
        for (const auto& [shooter, from, to] : combat.take_tracers()) {
            // A tracer every shot, hit or miss, from his muzzle to what it
            // met: the player's box, else the world, before 8192 units.
            if (i <= 60 * 15) {
                ++tracers;
            }
            const float d = std::hypot(to[0] - from[0], to[1] - from[1]);
            CHECK(shooter == gun);
            CHECK(d > 0.0f);
            CHECK(d < 8192.0f);
        }
        actions.update(world, t);
        const formats::Vec3 p = world.entity(gun)->position();
        nearest = std::min(nearest, std::hypot(p[0] - player.feet()[0], p[1] - player.feet()[1]));
    }
    // He stays where he stands and hits now and then (a pause of 1 to 2.5 s
    // at 120 units, longer further off; some shots miss); his six rounds
    // spent, he reloads: a fake reload first, as his template's six shots
    // to one are spent with them, then his gun's (ACT_RELOAD_SMITH).
    MESSAGE(shots << " shots hit in 15 s, " << reloads << " reloads in 30 s");
    CHECK(nearest > 150.0f);
    CHECK(shots >= 2);
    CHECK(shots <= 12);
    CHECK(tracers >= shots);
    CHECK(reloads >= 1);
    // The player walks round him close by: between shots he holds his gun up
    // (ACT_AIM), and it points at them through his shots too, his body
    // turning and his aim dials the rest (0x102ab1e5, 0x102bf070).
    int raised = 0, firing = 0, hip = 0, aside = 0, seen = 0;
    float most_pitch = 0;
    const float from = std::atan2(player.feet()[1] - at[1], player.feet()[0] - at[0]);
    for (int i = 1; i <= 60 * 12; ++i) {
        const float t = 30.0f + i / 60.0f, r = from + t * 1.0f;
        player.teleport(world, {at[0] + 72.0f * std::cos(r), at[1] + 72.0f * std::sin(r), at[2]});
        player.move(world, {}, 1.0f / 60.0f);
        world.advance(1.0 / 60.0);
        combat.update(world, actions, player, t, rng);
        combat.take_tracers();
        actions.update(world, t);
        const auto* p = actions.playing(gun);
        if (!p || i < 60) {
            continue;
        }
        raised += p->activity == "ACT_AIM_SMITH" ? 1 : 0;
        hip += p->activity == "ACT_IDLE_SMITH" ? 1 : 0;
        const bool shot = p->activity == "ACT_RANGE_ATTACK_SMITH";
        firing += shot ? 1 : 0;
        if (!shot && p->activity != "ACT_AIM_SMITH") {
            continue;
        }
        float yaw = 0;
        for (const auto& [name, value] : p->poses) {
            yaw = name == "aim_yaw" ? value : yaw;
            most_pitch = name == "aim_pitch" ? std::max(most_pitch, std::abs(value)) : most_pitch;
        }
        const formats::Vec3 stood = world.entity(gun)->position();
        const float to = std::atan2(player.feet()[1] - stood[1], player.feet()[0] - stood[0]) * 57.29578f;
        ++seen;
        aside += std::abs(std::remainder(world.entity(gun)->yaw() + yaw - 7.5f - to, 360.0f)) > 10.0f ? 1 : 0;
    }
    MESSAGE(raised << " frames with the gun up, " << hip << " at the hip, " << firing << " firing; " << aside << " of "
                   << seen << " off the player; pitch to " << most_pitch);
    CHECK(raised > 0);
    CHECK(firing > 0);
    CHECK(hip == 0);
    CHECK(aside * 20 < seen);
    CHECK(most_pitch > 3.0f);
    CHECK(most_pitch <= 45.0f);
}

TEST_CASE("Melee integration: a friend in a gunman's way holds his fire, then sends him round for a clear shot") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    const sim::EntityId gun = world.find_by_name("thug_3").at(0), mate = world.find_by_name("thug_2").at(0);
    for (const sim::EntityId id : {gun, mate}) {
        world.fire_input(id, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    }
    // An open place: 300 units clear to the player, and room to either side
    // of the way for the longest of his moves.
    formats::Vec3 at{};
    std::optional<formats::Vec3> way;
    for (const char* name : {"thug_3", "thug_2", "sabbat_redshirt_3"}) {
        at = world.entity(world.find_by_name(name).at(0))->position();
        for (int k = 0; k < 24 && !way; ++k) {
            const float r = static_cast<float>(k) * 15.0f / 57.29578f;
            const formats::Vec3 d{std::cos(r), std::sin(r), 0.0f}, up{at[0], at[1], at[2] + 2.0f};
            const auto open = [&](float ahead, float side) {
                const formats::Vec3 to{up[0] + d[0] * ahead - d[1] * side, up[1] + d[1] * ahead + d[0] * side, up[2]};
                return world.trace(up, to, sim::kNpcHullMins, sim::kNpcHullMaxs, sim::contents::Solid, gun).fraction >= 1.0f &&
                       world.trace(to, {to[0], to[1], to[2] - 30}, sim::kNpcHullMins, sim::kNpcHullMaxs,
                                   sim::contents::Solid, gun).fraction < 1.0f;
            };
            if (open(300, 0) && open(105, 96) && open(105, -96) && open(85, 136) && open(85, -136) &&
                player.teleport(world, {at[0] + d[0] * 300, at[1] + d[1] * 300, at[2]})) {
                way = d;
            }
        }
        if (way) {
            break;
        }
    }
    REQUIRE(way);
    player.move(world, {}, 1.0f / 60.0f);
    const float yaw = std::atan2((*way)[1], (*way)[0]) * 57.29578f;
    const auto stand = [&](sim::EntityId id, float along) {
        world.entity(id)->place(world, {at[0] + (*way)[0] * along, at[1] + (*way)[1] * along, at[2]}, yaw);
    };
    // No cover to go to: his fight in the open alone.
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        if (dynamic_cast<const sim::CoverHint*>(world.entity(id))) {
            world.fire_input(id, "DisableHint", {}, sim::kNoEntity, sim::kNoEntity);
        }
    }

    SUBCASE("he waits, moves round, and shoots once it is clear") {
        game::NpcCombat combat(fs);
        game::NpcActions actions(fs);
        std::mt19937 rng(11);
        REQUIRE(combat.armed(world, gun));
        stand(gun, 0.0f);
        stand(mate, 60.0f);
        combat.provoke(world, gun);
        float held = -1, moved = -1, shot = -1, travelled = 0;
        for (int i = 1; i <= 60 * 40 && shot < 0; ++i) {
            const float t = i / 60.0f;
            stand(mate, 60.0f); // Pinned there, whatever he would do.
            world.advance(1.0 / 60.0);
            if (moved < 0) {
                // The one in his way hides the player from his eyes as well,
                // and he would run to see them: struck, he knows where they are.
                combat.provoke(world, gun);
            }
            for (const game::NpcBlow& b : combat.update(world, actions, player, t, rng)) {
                if (b.attacker == gun) {
                    CHECK(b.victim != mate);
                }
            }
            const bool fired = [&] {
                const auto shooters = combat.take_shooters();
                return std::find(shooters.begin(), shooters.end(), gun) != shooters.end();
            }();
            actions.update(world, t);
            for (const std::string& line : combat.take_log()) {
                if (line.starts_with("thug_3")) {
                    MESSAGE(t << " s: " << line);
                }
            }
            if (held < 0 && combat.holds_fire(gun, t)) {
                held = t;
            }
            if (moved < 0 && combat.moves_for_shot(gun, t)) {
                moved = t;
            }
            if (fired) {
                CHECK_FALSE(combat.holds_fire(gun, t));
                shot = t;
            }
            const formats::Vec3 p = world.entity(gun)->position();
            travelled = std::max(travelled, std::hypot(p[0] - at[0], p[1] - at[1]));
        }
        MESSAGE("held from " << held << " s, moving from " << moved << " s, shot at " << shot << " s, " << travelled
                             << " units off");
        REQUIRE(held >= 0);
        REQUIRE(moved >= 0);
        CHECK(moved - held == doctest::Approx(2.5f).epsilon(0.1));
        REQUIRE(shot >= 0);
        // Clear for as long as a blocked look holds.
        CHECK(shot >= moved + 1.0f);
        CHECK(travelled > 10.0f);
    }

    SUBCASE("a shot stops at whoever it meets first, who makes no enemy of him") {
        for (const float slow : {0.0f, 1.1f}) { // At once, and as a bullet in flight.
            CAPTURE(slow);
            game::NpcCombat combat(fs);
            game::NpcActions actions(fs);
            std::mt19937 rng(11);
            REQUIRE(combat.armed(world, gun));
            stand(gun, 0.0f);
            stand(mate, 40.0f);
            combat.provoke(world, gun);
            combat.set_slow_bullets(slow);
            std::vector<game::NpcBlow> blows;
            for (int n = 0; n < 6; ++n) {
                for (game::NpcBlow& b : combat.fire(world, actions, gun, 0.0f, rng)) {
                    blows.push_back(std::move(b));
                }
            }
            // (Only the bullets move: the world's clock stands.)
            for (int i = 1; i <= 60 && !combat.bullets().empty(); ++i) {
                stand(gun, 0.0f);
                stand(mate, 40.0f);
                for (game::NpcBlow& b : combat.update(world, actions, player, i / 60.0f, rng)) {
                    if (b.shot && b.attacker == gun) {
                        blows.push_back(std::move(b));
                    }
                }
            }
            CHECK(combat.bullets().empty());
            int on_mate = 0;
            for (const game::NpcBlow& b : blows) {
                CHECK(b.victim == mate); // None on to the player behind him.
                CHECK(b.stray);
                ++on_mate;
            }
            CHECK(on_mate >= 5);
            combat.struck(world, mate, gun);
            CHECK(combat.foe(mate) != gun);
            // Between his limbs, as the program's hitboxes may have it: on to
            // the player, for whom it was meant.
            combat.set_body_test([&](sim::EntityId id, const formats::Vec3&, const formats::Vec3&, float enters) {
                return id == mate ? std::nullopt : std::optional(enters);
            });
            combat.set_slow_bullets(0.0f);
            int on_player = 0;
            for (int n = 0; n < 6; ++n) {
                for (const game::NpcBlow& b : combat.fire(world, actions, gun, 2.0f, rng)) {
                    CHECK(b.victim == sim::kNoEntity);
                    CHECK_FALSE(b.stray);
                    ++on_player;
                }
            }
            CHECK(on_player >= 1);
        }
    }
}

TEST_CASE("Melee integration: a gunman whose shots to a fake reload are spent fakes one, his gun untouched") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    const sim::EntityId gun = world.find_by_name("thug_3").at(0);
    game::NpcCombat combat(fs);
    game::NpcActions actions(fs);
    std::mt19937 rng(11);
    REQUIRE(combat.armed(world, gun));
    world.fire_input(gun, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    const formats::Vec3 at = world.entity(gun)->position();
    bool placed = false;
    for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f}) {
        const float r = yaw / 57.29578f;
        const formats::Vec3 to{at[0] + 200.0f * std::cos(r), at[1] + 200.0f * std::sin(r), at[2]};
        const sim::Trace clear = world.trace({at[0], at[1], at[2] + 56}, {to[0], to[1], to[2] + 56}, {-16, -16, -16},
                                             {16, 16, 16}, sim::contents::Solid, gun);
        if (clear.fraction == 1.0f && player.teleport(world, to)) {
            placed = true;
            break;
        }
    }
    REQUIRE(placed);
    player.move(world, {}, 1.0f / 60.0f);
    combat.provoke(world, gun);
    const auto step = [&](int i) {
        const float t = i / 60.0f;
        world.advance(1.0 / 60.0);
        combat.update(world, actions, player, t, rng);
        actions.update(world, t);
        return combat.take_log();
    };
    // His count drawn at his first look (his template's
    // NpcFakeReloadCountMin, 6, with no Max); each shot one off it.
    int i = 1;
    for (; i <= 60 * 10 && combat.rounds(gun) == 6; ++i) {
        step(i);
    }
    REQUIRE(combat.rounds(gun) == 5);
    CHECK(combat.shots_to_fake_reload(gun) == 5);
    // Spent: he fakes one (ACT_RELOAD_FAST where his model has it), with
    // nothing put in his gun, and draws the count again.
    combat.set_shots_to_fake_reload(gun, 0);
    int fakes = 0, real = 0;
    for (const int stop = i + 60 * 10; i <= stop && fakes == 0; ++i) {
        for (const std::string& line : step(i)) {
            fakes += line.find("fakes a reload") != std::string::npos ? 1 : 0;
            real += line.find(" reloads") != std::string::npos ? 1 : 0;
        }
    }
    REQUIRE(fakes == 1);
    CHECK(real == 0);
    CHECK(combat.shots_to_fake_reload(gun) == 6);
    // It holds him while it plays (his model has no ACT_RELOAD_FAST: his
    // gun's reload), and no round is put in his gun.
    int held = 0;
    bool other = false;
    for (const int stop = i + 60 * 5; i <= stop && !other; ++i) {
        other = !step(i).empty();
        ++held;
        CHECK(combat.rounds(gun) == 5);
    }
    MESSAGE("held " << held / 60.0f << " s");
    CHECK(held > 60);
}

TEST_CASE("Melee integration: an NPC's shot that meets a prop strikes it, unsoaked: the lethality x the Dmg's "
          "number x the share") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_files(&fs);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    world.spawn_player();
    world.advance(0.1);
    const sim::EntityId gun = world.find_by_name("thug_3").at(0);
    game::NpcCombat combat(fs);
    REQUIRE(combat.armed(world, gun));
    const sim::MeleeWeapon* weapon = combat.weapon(gun);
    REQUIRE(weapon);
    REQUIRE(world.character(gun));
    // FireBullets strikes a thing once by its share of the volley's pellets;
    // CBaseEntity::TraceAttack does not soak (sim::ranged_damage).
    const float points = sim::ranged_damage(*world.character(gun), *weapon, 1.0f);
    MESSAGE("the .38's shot does " << points << " to a prop");
    REQUIRE(points >= 1.0f);
    const formats::Vec3 at = world.entity(gun)->position();
    const auto crate = [&](int health) {
        const sim::EntityId id =
            world.create({{"classname", "prop_dynamic"},
                          {"model", "models/scenery/structural/warehouse/break_crate_small.mdl"},
                          {"solid", "6"},
                          {"health", std::to_string(health)},
                          {"origin", std::to_string(at[0] + 100.0f) + " " + std::to_string(at[1]) + " " +
                                         std::to_string(at[2])}});
        world.spawn(id);
        return id;
    };
    const std::array<formats::Vec3, 2> line{formats::Vec3{at[0], at[1], at[2] + 56.0f},
                                            formats::Vec3{at[0] + 100.0f, at[1], at[2] + 20.0f}};
    // Health of the whole shot's points: one shot breaks it.
    const sim::EntityId weak = crate(static_cast<int>(points));
    CHECK(combat.shoot_thing(world, gun, weak, 1.0f, line));
    world.advance(0.1);
    CHECK(world.entity(weak)->removed());
    // One more: it stands.
    const sim::EntityId strong = crate(static_cast<int>(points) + 1);
    CHECK(combat.shoot_thing(world, gun, strong, 1.0f, line));
    world.advance(0.1);
    CHECK_FALSE(world.entity(strong)->removed());
    // Not the world, nor a character (a character's is its own blow).
    CHECK_FALSE(combat.shoot_thing(world, gun, 0, 1.0f, line));
    CHECK_FALSE(combat.shoot_thing(world, gun, gun, 1.0f, line));
}

TEST_CASE("Melee integration: an NPC's swing strikes a breakable prop in its box for its weapon's points") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    world.spawn_player();
    world.advance(1.0);
    game::NpcCombat combat(fs);
    const sim::EntityId bat = world.find_by_name("thug_2").at(0);
    REQUIRE(combat.armed(world, bat));
    const sim::MeleeWeapon* weapon = combat.weapon(bat);
    REQUIRE(weapon);
    // The bat's 2 times itself, and twice that, for it is a club.
    const int points = static_cast<int>(sim::blow_points(world.character(bat), *weapon, true));
    REQUIRE(points == 8);
    // A bottle (a physics body), its health set to the bat's points.
    sim::EntityId bottle = sim::kNoEntity;
    for (const sim::EntityId id : world.find_by_class("prop_physics")) {
        if (bottle == sim::kNoEntity && world.entity(id)->value("model").ends_with("bottle.mdl") &&
            !world.entity(id)->hidden() && world.physics().body(id)) {
            bottle = id;
        }
    }
    REQUIRE(bottle != sim::kNoEntity);
    REQUIRE(world.fire_input(bottle, "SetHealth", std::to_string(points), sim::kNoEntity, sim::kNoEntity));
    const sim::PhysicsProps::Body& b = *world.physics().body(bottle);
    formats::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (std::size_t c = 0; c < b.points.size(); ++c) {
        const formats::Vec3 v = sim::PhysicsProps::corner(b, c);
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], v[k]);
            hi[k] = std::max(hi[k], v[k]);
        }
    }
    // A strike whose box lies beside it: nothing.
    game::MeleeStrike miss;
    miss.mins = {hi[0] + 10.0f, hi[1] + 10.0f, lo[2]};
    miss.maxs = {hi[0] + 30.0f, hi[1] + 30.0f, hi[2]};
    miss.rays = {{miss.mins, miss.maxs}};
    combat.swing_at_things(world, bat, miss);
    world.advance(0.1);
    CHECK_FALSE(world.entity(bottle)->removed());
    // One whose box overlaps it: struck for the points, and broken.
    game::MeleeStrike strike;
    strike.mins = {lo[0] - 4.0f, lo[1] - 4.0f, lo[2]};
    strike.maxs = {hi[0] + 4.0f, hi[1] + 4.0f, hi[2]};
    strike.rays = {{strike.mins, strike.maxs}};
    combat.swing_at_things(world, bat, strike);
    world.advance(0.1);
    CHECK(world.entity(bottle)->removed());
    bool logged = false;
    for (const std::string& l : combat.take_log()) {
        logged = logged || l.find("strikes prop_physics for " + std::to_string(points)) != std::string::npos;
    }
    CHECK(logged);
}

TEST_CASE("Cover hints: their defaults, the test a hint must pass, where an NPC stands at one") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.start();
    // The tutorial's: 8 corners and 4 low ones, all of group 1, 60 degrees,
    // 256 to 32000 units, rated 3.
    int corners = 0, lows = 0;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        if (const auto* h = dynamic_cast<const sim::CoverHint*>(world.entity(id))) {
            corners += h->kind() == sim::CoverHint::Kind::Corner ? 1 : 0;
            lows += h->kind() == sim::CoverHint::Kind::Low ? 1 : 0;
            CHECK(h->group() == 1u);
            CHECK(h->rating() == 3);
            CHECK(h->dist_min() == doctest::Approx(256));
            CHECK(h->dist_max() == doctest::Approx(32000));
            // A corner's 60 plus 43 degrees; a low one's half of 60.
            CHECK(h->facing_dot() ==
                  doctest::Approx(std::cos((h->kind() == sim::CoverHint::Kind::Corner ? 103.0 : 30.0) / 57.29578))
                      .epsilon(1e-4));
            CHECK_FALSE(h->disabled());
        }
    }
    CHECK(corners == 8);
    CHECK(lows == 4);
    // A hint the map leaves at 0 takes CAI_Hint::Spawn's defaults: a corner
    // 17 + 43 degrees, a med one 60 / 2; 256 units at least, any distance
    // at most; rated 3; every group.
    const auto make = [&](const char* cls, const char* angles, bool disabled) {
        return world.create({{"classname", cls}, {"origin", "0 0 0"}, {"angles", angles},
                             {"target_angle_range", "0"}, {"target_dist_min", "0"}, {"target_dist_max", "0"},
                             {"hint_rating", "0"}, {"group_id", "0"}, {"StartHintDisabled", disabled ? "1" : "0"}});
    };
    const sim::EntityId med_id = make("info_node_cover_med", "0 0 0", true);
    const sim::EntityId corner_id = make("info_node_cover_corner", "0 0 0", false);
    const auto& med = *dynamic_cast<const sim::CoverHint*>(world.entity(med_id));
    const auto& corner = *dynamic_cast<const sim::CoverHint*>(world.entity(corner_id));
    CHECK(med.kind() == sim::CoverHint::Kind::Med);
    CHECK(med.facing_dot() == doctest::Approx(std::cos(30.0 / 57.29578)).epsilon(1e-4));
    CHECK(corner.facing_dot() == doctest::Approx(0.5).epsilon(1e-4));
    CHECK(med.dist_min() == doctest::Approx(256));
    CHECK(med.dist_max() > 1e30f);
    CHECK(med.rating() == 3);
    CHECK(med.group() == 0xffffffffu);
    CHECK(med.disabled());
    world.fire_input(med_id, "EnableHint", {}, sim::kNoEntity, sim::kNoEntity);
    CHECK_FALSE(med.disabled());

    // The test (no line of sight asked): the hints at the origin facing +x,
    // the NPC just behind, its .38 reaching 1400 units.
    const formats::Vec3 o{0, 0, 0}, npc{-50, 0, 0};
    const auto valid = [&](const sim::CoverHint& h, formats::Vec3 at, formats::Vec3 enemy, float range = 1400.0f,
                           std::uint32_t groups = 0xffffffffu, bool current = false, bool entrenched = false) {
        return game::cover_hint_valid(world, sim::kNoEntity, groups, at, range, h, o, enemy,
                                      {enemy[0], enemy[1], enemy[2] + 64}, current, entrenched, false);
    };
    const float c45 = 400.0f * std::cos(0.7853982f);
    // Straight ahead 400 units: a med hint's; a corner's enemy is too near its facing.
    CHECK(valid(med, npc, {400, 0, 0}));
    CHECK_FALSE(valid(corner, npc, {400, 0, 0}));
    // 45 degrees off: past the med hint's 30, within the corner's 43 to 60.
    CHECK_FALSE(valid(med, npc, {c45, c45, 0}));
    CHECK(valid(corner, npc, {c45, c45, 0}));
    CHECK(valid(corner, npc, {c45, -c45, 0}));
    // Nearer than 256; out of the gun's reach (which an entrenched NPC minds not).
    CHECK_FALSE(valid(med, npc, {200, 0, 0}));
    CHECK_FALSE(valid(med, npc, {400, 0, 0}, 300.0f));
    CHECK(valid(med, npc, {400, 0, 0}, 300.0f, 0xffffffffu, false, true));
    // The NPC on the far side of the enemy: not a hint to run to, but the
    // one it holds stays good.
    CHECK_FALSE(valid(med, {800, 0, 0}, {400, 0, 0}));
    CHECK(valid(med, {800, 0, 0}, {400, 0, 0}, 1400.0f, 0xffffffffu, true));
    // 64 units up or down at most.
    CHECK(valid(med, {-50, 0, 60}, {400, 0, 0}));
    CHECK_FALSE(valid(med, {-50, 0, 70}, {400, 0, 0}));
    // A group in common: the tutorial's are of group 1.
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        if (const auto* h = dynamic_cast<const sim::CoverHint*>(world.entity(id)); h && id != med_id && id != corner_id) {
            const formats::Vec3 p = h->position();
            const float yaw = h->yaw() / 57.29578f;
            const formats::Vec3 ahead{p[0] + 400 * std::cos(yaw), p[1] + 400 * std::sin(yaw), p[2]};
            const formats::Vec3 behind{p[0] - 30 * std::cos(yaw), p[1] - 30 * std::sin(yaw), p[2]};
            if (h->kind() == sim::CoverHint::Kind::Low) {
                CHECK(game::cover_hint_valid(world, sim::kNoEntity, 1, behind, 1400, *h, p, ahead,
                                             {ahead[0], ahead[1], ahead[2] + 64}, false, false, false));
                CHECK_FALSE(game::cover_hint_valid(world, sim::kNoEntity, 2, behind, 1400, *h, p, ahead,
                                                   {ahead[0], ahead[1], ahead[2] + 64}, false, false, false));
            }
        }
    }
    // A disabled hint is no cover.
    world.fire_input(med_id, "DisableHint", {}, sim::kNoEntity, sim::kNoEntity);
    CHECK_FALSE(valid(med, npc, {400, 0, 0}));

    // Where it stands: on a med or low hint; at a corner 1.4 hull half
    // widths (18.2 units) off, 45 degrees right of its facing when it leans
    // out to the left.
    const formats::Vec3 left = game::cover_stand(corner, o, true), right = game::cover_stand(corner, o, false);
    CHECK(left[0] == doctest::Approx(12.869).epsilon(1e-3));
    CHECK(left[1] == doctest::Approx(-12.869).epsilon(1e-3));
    CHECK(right[1] == doctest::Approx(12.869).epsilon(1e-3));
    CHECK(game::cover_stand(med, o, true)[0] == doctest::Approx(0));
    // A gun's activities fall back on its family's (the guns' second tables).
    CHECK(game::gun_activity("ACT_CROUCH", "SMITH") ==
          std::vector<std::string>{"ACT_CROUCH_SMITH", "ACT_CROUCH_PISTOL", "ACT_CROUCH"});
    CHECK(game::gun_family("M37") == "TWOHANDED");
    CHECK(game::gun_family("SUBMACHINEGUN").empty());
}

TEST_CASE("Cover hints integration: a hidden hint is disabled, and hears only ScriptUnhide") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/la_hub_1.bsp"));
    sim::World world(bsp);
    world.start();
    // The hub's cover nodes start hidden: none is to be used.
    sim::EntityId hidden = sim::kNoEntity, shown = sim::kNoEntity;
    int hints = 0, disabled = 0;
    for (const char* cls : {"info_node_cover_med", "info_node_cover_low", "info_node_cover_corner"}) {
        for (const sim::EntityId id : world.find_by_class(cls)) {
            const auto* h = dynamic_cast<const sim::CoverHint*>(world.entity(id));
            REQUIRE(h);
            ++hints;
            disabled += h->disabled() ? 1 : 0;
            CHECK(h->disabled() == (h->value("StartHidden") == "1" || h->number("StartHintDisabled") != 0));
            (h->value("StartHidden") == "1" ? hidden : shown) = id;
        }
    }
    MESSAGE(disabled << " of la_hub_1's " << hints << " cover hints are disabled");
    REQUIRE(hidden != sim::kNoEntity);
    const auto& h = *dynamic_cast<const sim::CoverHint*>(world.entity(hidden));
    world.fire_input(hidden, "EnableHint", {}, sim::kNoEntity, sim::kNoEntity);
    CHECK(h.disabled());
    world.fire_input(hidden, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    CHECK_FALSE(h.disabled());
    world.fire_input(hidden, "ScriptHide", {}, sim::kNoEntity, sim::kNoEntity);
    CHECK(h.disabled());
    // Hidden with StartHintDisabled set, it is enabled once shown.
    world.fire_input(hidden, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    world.fire_input(hidden, "DisableHint", {}, sim::kNoEntity, sim::kNoEntity);
    CHECK(h.disabled());
    // (OpenBL's: EnableHint brings back what DisableHint took.)
    world.fire_input(hidden, "EnableHint", {}, sim::kNoEntity, sim::kNoEntity);
    CHECK_FALSE(h.disabled());
    // Saved hidden or shown, it is the same again.
    world.fire_input(hidden, "ScriptHide", {}, sim::kNoEntity, sim::kNoEntity);
    formats::KvNode saved;
    saved.is_block = true;
    world.save_state(saved);
    sim::World again(bsp);
    again.start();
    again.load_state(saved);
    CHECK(dynamic_cast<const sim::CoverHint*>(again.entity(hidden))->disabled());
}

TEST_CASE("Melee integration: a gunman kicks the beach house's table over at its kick hint") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_beachhouse_1.bsp"));
    sim::World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    const sim::EntityId carl = world.find_by_name("Carl").at(0);
    const sim::EntityId spot = world.find_by_name("kick_spot").at(0);
    const sim::EntityId table = world.find_by_name("table").at(0);
    const auto* hint = dynamic_cast<const sim::CoverHint*>(world.entity(spot));
    REQUIRE(hint);
    CHECK(hint->kind() == sim::CoverHint::Kind::KickOver);
    CHECK(world.entity(carl)->value("allow_kick_hint_use") == "1");
    CHECK_FALSE(world.render_transform(table));
    // The player in front of the hint, where it sees him and Carl does.
    const formats::Vec3 h = hint->position(), at = world.entity(carl)->position();
    bool placed = false;
    for (float r = 300.0f; r <= 800.0f && !placed; r += 50.0f) {
        for (float yaw = 70.0f; yaw <= 110.0f && !placed; yaw += 5.0f) {
            const float a = yaw / 57.29578f;
            const formats::Vec3 to{h[0] + r * std::cos(a), h[1] + r * std::sin(a), at[2]};
            const sim::Trace seen = world.trace({at[0], at[1], at[2] + 56}, {to[0], to[1], to[2] + 56}, {0, 0, 0},
                                                {0, 0, 0}, sim::contents::Solid, carl);
            placed = seen.fraction >= 1.0f &&
                     game::kick_hint_valid(world, carl, 0xffffffffu, at, *hint, h, to, {to[0], to[1], to[2] + 64}, false) &&
                     player.teleport(world, to);
        }
    }
    REQUIRE(placed);
    player.move(world, {}, 1.0f / 60.0f);
    game::NpcCombat combat(fs);
    combat.reset(game::NavGraph::load(fs, "sm_beachhouse_1"));
    game::NpcActions actions(fs);
    combat.set_player_gun(true);
    std::mt19937 rng(5);
    REQUIRE(combat.armed(world, carl));
    combat.provoke(world, carl);
    std::map<std::string, int> said;
    float kicked_at = -1;
    for (int i = 1; i <= 60 * 15; ++i) {
        const float t = i / 60.0f;
        world.advance(1.0 / 60.0);
        combat.update(world, actions, player, t, rng);
        for (const std::string& line : combat.take_log()) {
            for (const char* what : {"goes to kick something over", "kicks something over", "takes cover"}) {
                if (line.find(what) != std::string::npos) {
                    ++said[what];
                    if (std::string_view(what) == "kicks something over" && kicked_at < 0) {
                        kicked_at = t;
                    }
                    break;
                }
            }
        }
        actions.update(world, t);
    }
    for (const auto& [what, n] : said) {
        MESSAGE(what << ": " << n);
    }
    MESSAGE("kicked at " << kicked_at << " s");
    // He runs to the hint (64 units off), faces its way and kicks: the hint
    // fires OnNPCKicked, the table turns over (RotateToDest: 90 degrees on
    // its pitch at 90 a second), and the hint is done with.
    CHECK(said["goes to kick something over"] == 1);
    CHECK(said["kicks something over"] == 1);
    CHECK(kicked_at >= 1.0f);
    CHECK(hint->disabled());
    const auto turned = world.render_transform(table);
    REQUIRE(turned);
    const formats::Vec3 o = world.entity(table)->origin();
    const formats::Vec3 up = turned->apply({o[0], o[1], o[2] + 10.0f});
    CHECK(std::abs(up[2] - o[2]) < 1.0f); // Its top now faces sideways.
    // And its brush (func_brush, parented to it) with it.
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        if (const sim::Entity* e = world.entity(id); e && e->classname() == "func_brush" && e->value("parentname") == "table") {
            CHECK(world.render_transform(id));
        }
    }
}

TEST_CASE("Melee integration: a gunman takes cover at a hint and fights from it") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    for (const bool gun : {false, true}) {
        CAPTURE(gun);
        sim::World world(bsp);
        world.set_rules(&rules);
        world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        sim::Player& player = world.spawn_player();
        world.advance(0.1);
        const sim::EntityId thug = world.find_by_name("thug_3").at(0);
        world.fire_input(thug, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
        const formats::Vec3 at = world.entity(thug)->position();
        // The player where he sees them and a hint near him is cover from
        // them: 300 to 600 units off, in a clear line.
        std::vector<std::pair<sim::EntityId, formats::Vec3>> hints;
        for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
            if (const auto* h = dynamic_cast<const sim::CoverHint*>(world.entity(id))) {
                hints.emplace_back(id, h->position());
            }
        }
        bool placed = false;
        for (float r = 300.0f; r <= 600.0f && !placed; r += 50.0f) {
            for (float yaw = 0.0f; yaw < 360.0f && !placed; yaw += 15.0f) {
                const float a = yaw / 57.29578f;
                const formats::Vec3 to{at[0] + r * std::cos(a), at[1] + r * std::sin(a), at[2]};
                const sim::Trace clear = world.trace({at[0], at[1], at[2] + 56}, {to[0], to[1], to[2] + 56}, {-16, -16, -16},
                                                     {16, 16, 16}, sim::contents::Solid, thug);
                if (clear.fraction < 1.0f) {
                    continue;
                }
                bool cover = false;
                for (const auto& [id, p] : hints) {
                    const auto* h = dynamic_cast<const sim::CoverHint*>(world.entity(id));
                    cover = cover || (std::hypot(p[0] - at[0], p[1] - at[1]) < 1000.0f &&
                                      game::cover_hint_valid(world, thug, 0xffffffffu, at, 1400.0f, *h, p, to,
                                                             {to[0], to[1], to[2] + 64}, false, false, true));
                }
                placed = cover && player.teleport(world, to);
            }
        }
        REQUIRE(placed);
        player.move(world, {}, 1.0f / 60.0f);
        game::NpcCombat combat(fs);
        combat.reset(game::NavGraph::load(fs, "sp_tutorial_1"));
        game::NpcActions actions(fs);
        combat.set_player_gun(gun);
        std::mt19937 rng(5);
        REQUIRE(combat.armed(world, thug));
        combat.provoke(world, thug);
        std::map<std::string, int> said;
        int hits = 0, out = 0, hidden = 0;
        float took_at = -1, in_at = -1;
        for (int i = 1; i <= 60 * 30; ++i) {
            const float t = i / 60.0f;
            world.advance(1.0 / 60.0);
            hits += static_cast<int>(combat.update(world, actions, player, t, rng).size());
            for (const std::string& line : combat.take_log()) {
                for (const char* what : {"takes cover", "is in cover", "fires from cover", "peeks out", "leaves its cover",
                                         "reloads in cover", "reloads"}) {
                    if (line.find(what) != std::string::npos) {
                        ++said[what];
                        if (std::string_view(what) == "takes cover" && took_at < 0) {
                            took_at = t;
                        }
                        if (std::string_view(what) == "is in cover" && in_at < 0) {
                            in_at = t;
                        }
                        break;
                    }
                }
            }
            actions.update(world, t);
            if (combat.in_cover(thug)) {
                (combat.out_of_cover(thug) ? out : hidden) += 1;
            }
        }
        for (const auto& [what, n] : said) {
            MESSAGE(what << ": " << n);
        }
        MESSAGE("took cover at " << took_at << " s, in it at " << in_at << " s; frames out " << out << ", hidden "
                                 << hidden << "; " << hits << " shots hit");
        // He fires in the open a while (1 to 3 s after he sees the player,
        // m_flCanSeekCoverTimer), runs to a hint and fights from it.
        CHECK(said["takes cover"] >= 1);
        CHECK(said["is in cover"] >= 1);
        CHECK(took_at >= 1.0f);
        CHECK(said["fires from cover"] >= 2);
        CHECK(out > 0);
        if (gun) {
            // Against a player with a gun he ducks back in between shots.
            CHECK(hidden > 0);
        }
        // Standing on the hint's spot.
        const sim::EntityId h = combat.cover_hint(thug);
        if (h != sim::kNoEntity && combat.in_cover(thug)) {
            const auto* hint = dynamic_cast<const sim::CoverHint*>(world.entity(h));
            REQUIRE(hint);
            const formats::Vec3 p = world.entity(thug)->position(), q = hint->position();
            CHECK(std::hypot(p[0] - q[0], p[1] - q[1]) < 24.0f);
        }
    }
}

TEST_CASE("Melee integration: a gunman in cover shoots at a hint") {
    // SCHED_TROIKA_TAKE_COVER_HINT_SHOOT_AT_HINT (docs/scripting/melee.md#shooting-at-a-hint):
    // the first choice of one at its cover hint. No map of the game has both,
    // so the tutorial's thug gets a shoot-at hint over his head once he is in cover.
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    const sim::EntityId thug = world.find_by_name("thug_3").at(0);
    world.fire_input(thug, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    const formats::Vec3 at = world.entity(thug)->position();
    std::vector<std::pair<sim::EntityId, formats::Vec3>> hints;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        if (const auto* h = dynamic_cast<const sim::CoverHint*>(world.entity(id))) {
            hints.emplace_back(id, h->position());
        }
    }
    bool placed = false;
    for (float r = 300.0f; r <= 600.0f && !placed; r += 50.0f) {
        for (float yaw = 0.0f; yaw < 360.0f && !placed; yaw += 15.0f) {
            const float a = yaw / 57.29578f;
            const formats::Vec3 to{at[0] + r * std::cos(a), at[1] + r * std::sin(a), at[2]};
            const sim::Trace clear = world.trace({at[0], at[1], at[2] + 56}, {to[0], to[1], to[2] + 56}, {-16, -16, -16},
                                                 {16, 16, 16}, sim::contents::Solid, thug);
            if (clear.fraction < 1.0f) {
                continue;
            }
            bool cover = false;
            for (const auto& [id, p] : hints) {
                const auto* h = dynamic_cast<const sim::CoverHint*>(world.entity(id));
                cover = cover || (std::hypot(p[0] - at[0], p[1] - at[1]) < 1000.0f &&
                                  game::cover_hint_valid(world, thug, 0xffffffffu, at, 1400.0f, *h, p, to,
                                                         {to[0], to[1], to[2] + 64}, false, false, true));
            }
            placed = cover && player.teleport(world, to);
        }
    }
    REQUIRE(placed);
    player.move(world, {}, 1.0f / 60.0f);
    game::NpcCombat combat(fs);
    combat.reset(game::NavGraph::load(fs, "sp_tutorial_1"));
    game::NpcActions actions(fs);
    combat.set_player_gun(true);
    std::mt19937 rng(5);
    REQUIRE(combat.armed(world, thug));
    combat.provoke(world, thug);
    sim::EntityId mark = sim::kNoEntity;
    int at_hint = 0, at_player = 0, found = 0;
    float gone_at = -1;
    for (int i = 1; i <= 60 * 40; ++i) {
        const float t = i / 60.0f;
        world.advance(1.0 / 60.0);
        combat.update(world, actions, player, t, rng);
        for (const std::string& line : combat.take_log()) {
            if (line.find("fires from cover at mark") != std::string::npos) {
                ++at_hint;
            } else if (line.find("fires from cover") != std::string::npos) {
                ++at_player;
            } else if (line.find("shoots at mark") != std::string::npos) {
                ++found;
            }
        }
        actions.update(world, t);
        if (mark == sim::kNoEntity && combat.in_cover(thug) && !combat.out_of_cover(thug)) {
            // Open while the player is anywhere round it.
            const formats::Vec3 p = world.entity(thug)->position();
            const formats::Vec3 q = player.position();
            char origin[96], angles[64];
            std::snprintf(origin, sizeof origin, "%g %g %g", p[0], p[1], p[2] + 110.0f);
            std::snprintf(angles, sizeof angles, "0 %g 0", std::atan2(q[1] - p[1], q[0] - p[0]) * 57.29578f);
            mark = world.create({{"classname", "info_node_shoot_at"},
                                 {"targetname", "mark"},
                                 {"origin", origin},
                                 {"angles", angles},
                                 {"target_angle_range", "360"}});
            world.spawn(mark);
            at_player = 0;
        }
        if (mark != sim::kNoEntity && gone_at < 0 && at_hint >= 3) {
            world.fire_input(mark, "DisableHint", {}, sim::kNoEntity, sim::kNoEntity);
            gone_at = t;
            at_player = 0;
        }
    }
    MESSAGE("found " << found << ", shots at the hint " << at_hint << ", at the player after it went " << at_player);
    REQUIRE(mark != sim::kNoEntity);
    // He finds it from his cover and shoots at it from there, not at the
    // player; with the hint gone the fight from cover goes on.
    CHECK(found >= 1);
    CHECK(at_hint >= 3);
    REQUIRE(gone_at > 0);
    CHECK(at_hint <= 4);
    CHECK(at_player >= 1);
}

TEST_CASE("Melee integration: a Chang brother throws energy balls at the player from afar") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_giovanni_5.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    const sim::EntityId blade = world.find_by_name("ChangBrosBlade").at(0);
    game::NpcCombat combat(fs);
    game::NpcActions actions(fs);
    std::mt19937 rng(7);
    // The blade brother fights with his blade (item_w_chang_blade) by his
    // model's CHANG_BLADE attacks, and throws.
    REQUIRE(combat.armed(world, blade));
    CHECK(combat.throws(blade));
    CHECK(combat.weapon(blade)->feat == "Close_Combat_Melee");
    CHECK(combat.weapon(blade)->base_lethality == 16);
    // The fight's relay turns both brothers on the player (SetRelationship
    // !player D_HT 6); the player stands 400 units off, in sight.
    for (const sim::EntityId relay : world.find_by_name("Relay_Start_Combat")) {
        world.fire_input(relay, "Trigger", {}, sim::kNoEntity, sim::kNoEntity);
    }
    world.advance(0.1);
    CHECK(std::string_view(world.entity(blade)->value("player_reaction")).starts_with("D_HT"));
    const formats::Vec3 at = world.entity(blade)->position();
    bool placed = false;
    for (const float yaw : {0.0f, 45.0f, 90.0f, 135.0f, 180.0f, 225.0f, 270.0f, 315.0f}) {
        const float r = yaw / 57.29578f;
        const formats::Vec3 to{at[0] + 400.0f * std::cos(r), at[1] + 400.0f * std::sin(r), at[2]};
        const sim::Trace clear = world.trace({at[0], at[1], at[2] + 56}, {to[0], to[1], to[2] + 56}, {-16, -16, -16},
                                             {16, 16, 16}, sim::contents::Solid, blade);
        if (clear.fraction == 1.0f && player.teleport(world, to)) {
            placed = true;
            break;
        }
    }
    REQUIRE(placed);
    player.move(world, {}, 1.0f / 60.0f);
    // The dialogue before the fight leaves him facing the player.
    {
        const formats::Vec3 to = player.feet();
        world.entity(blade)->face(world, std::atan2(to[1] - at[1], to[0] - at[0]) * 57.29578f);
    }
    int bursts_on_me = 0;
    sim::EntityId first_thrower = sim::kNoEntity;
    bool launched = false, charged = false;
    float top_speed = 0, least_speed = 1e9f;
    std::size_t bursts = 0;
    int blows = 0;
    for (int i = 1; i <= 60 * 12; ++i) {
        const float t = i / 60.0f;
        world.advance(1.0 / 60.0);
        for (const game::NpcBlow& b : combat.update(world, actions, player, t, rng)) {
            if (b.blast) {
                ++bursts_on_me;
                // The ball item's Dmg: 10 aggravated dice, a blast, less its
                // falloff (at least 1).
                CHECK(b.blast->dice >= 1);
                CHECK(b.blast->dice <= 10);
                CHECK(b.blast->kind == sim::DamageKind::Aggravated);
                CHECK((b.blast->bits & sim::damage_bits::Blast) != 0);
            } else {
                ++blows; // Closing in between throws, he fights hand to hand.
            }
        }
        actions.update(world, t);
        charged = charged || combat.charging(blade);
        for (const auto& ball : combat.balls()) {
            launched = true;
            // Either brother's: the claw's, on the floor as he is now, sees
            // the player too and throws (up where the map has him he never
            // caught sight of them, and the blade's fought alone).
            CHECK((ball.attacker == blade || ball.attacker == world.find_by_name("Chang").at(0)));
            first_thrower = first_thrower == sim::kNoEntity ? ball.attacker : first_thrower;
            if (!ball.touched) {
                const auto& v = ball.velocity;
                const float speed = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                top_speed = std::max(top_speed, speed);
                least_speed = std::min(least_speed, speed);
            }
        }
        bursts += combat.take_bursts().size();
    }
    for (const std::string& line : combat.take_log()) {
        MESSAGE(line);
    }
    CHECK(charged);
    CHECK(launched);
    CHECK(first_thrower == blade); // Facing the player from the start, he is first.
    // Held between 800 and 1400 units a second.
    CHECK(top_speed <= game::NpcCombat::kBallMaxSpeed + 1.0f);
    CHECK(least_speed >= game::NpcCombat::kBallSpeed - 1.0f);
    CHECK(bursts >= 1);
    // The player 80 units from the arena's wall: the ball, too fast to turn
    // onto them, detonates on the wall behind, within its 256 units.
    CHECK(bursts_on_me >= 1);
    MESSAGE(bursts << " detonations, " << bursts_on_me << " catching the player, " << blows
                   << " blows hand to hand, in 12 s");
}

TEST_CASE("Melee integration: a blast's falloff, its line, the NPCs it hurts, and the reliefs a ball breaks") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_giovanni_5.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    world.load_prop_collision(fs);
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    for (const sim::EntityId relay : world.find_by_name("Relay_Start_Combat")) {
        world.fire_input(relay, "Trigger", {}, sim::kNoEntity, sim::kNoEntity);
    }
    world.advance(0.1);
    // The player in the arena, somewhere with a way open for 260 units at
    // their middle.
    const float view = player.eye()[2] - player.feet()[2];
    std::optional<formats::Vec3> open;
    const formats::Vec3 arena = world.entity(world.find_by_name("ChangBrosBlade").at(0))->position();
    for (int p = 0; p < 32 && !open; ++p) {
        const float pr = static_cast<float>(p % 8) * 45.0f / 57.29578f, reach = 100.0f + 60.0f * (p / 8);
        if (!player.teleport(world, {arena[0] + reach * std::cos(pr), arena[1] + reach * std::sin(pr), arena[2]})) {
            continue;
        }
        player.move(world, {}, 1.0f / 60.0f);
        const formats::Vec3 at = player.feet();
        for (int k = 0; k < 16 && !open; ++k) {
            const float r = static_cast<float>(k) * 22.5f / 57.29578f;
            const formats::Vec3 d{std::cos(r), std::sin(r), 0};
            const formats::Vec3 from{at[0], at[1], at[2] + view * 0.75f};
            const sim::Trace t = world.collision().trace(0, from, {from[0] + d[0] * 260, from[1] + d[1] * 260, from[2]},
                                                         {-8, -8, -8}, {8, 8, 8}, sim::contents::Solid);
            if (t.fraction == 1.0f) {
                open = d;
            }
        }
    }
    REQUIRE(open);
    const formats::Vec3 feet = player.feet();
    const auto blast_at = [&](const formats::Vec3& at, float dice) {
        sim::World::Blast b;
        b.origin = at;
        b.radius = 256.0f;
        b.dice = dice;
        b.kind = sim::DamageKind::Aggravated;
        b.bits = sim::damage_bits::Blast;
        return b;
    };
    const auto ahead = [&](float units) {
        return formats::Vec3{feet[0] + (*open)[0] * units, feet[1] + (*open)[1] * units, feet[2] + view * 0.75f};
    };
    // 128 units off at three quarters of their height: the body target is
    // half to all the way up (0x10174e60), so 128 to 129 units away: 10
    // less 128 * 10 / 256, truncated, 5 (or 4 at the farthest).
    for (int i = 0; i < 8; ++i) {
        const auto dice = world.radius_damage(blast_at(ahead(128), 10), false);
        REQUIRE(dice);
        CHECK(*dice >= 4);
        CHECK(*dice <= 5);
    }
    // At the edge, the box in reach and the target not: at least 1.
    {
        const auto dice = world.radius_damage(blast_at(ahead(250), 10), false);
        REQUIRE(dice);
        CHECK(*dice == 1);
    }
    // Beyond reach of the box: nothing.
    CHECK_FALSE(world.radius_damage(blast_at(ahead(280), 10), false));
    // A blast the world stands between misses them, unless it goes through
    // walls; one inside the player's box, right on them, is whole.
    {
        const auto dice = world.radius_damage(blast_at({feet[0], feet[1], feet[2] + view * 0.75f}, 10), false);
        REQUIRE(dice);
        CHECK(*dice >= 9);
    }
    // (Wherever in the arena a wall of the map stands between the player's
    // middle, from half to all their height, and a blast in reach: the
    // map's brushes, not its static props, which a line through the world
    // alone passes, CEngineTrace::TraceRay, engine.dll 0x2006a8b9.)
    constexpr std::int32_t kWorld = sim::contents::Solid | sim::contents::SkipProps;
    bool walled = false;
    for (int p = 0; p < 48 && !walled; ++p) {
        const float pr = static_cast<float>(p % 8) * 45.0f / 57.29578f, reach = 100.0f + 60.0f * (p / 8);
        if (!player.teleport(world, {arena[0] + reach * std::cos(pr), arena[1] + reach * std::sin(pr), arena[2]})) {
            continue;
        }
        player.move(world, {}, 1.0f / 60.0f);
        const formats::Vec3 here = player.feet();
        const auto blocked = [&](const formats::Vec3& at, float share) {
            const formats::Vec3 to{here[0], here[1], here[2] + view * share};
            return world.collision().trace(0, at, to, {0, 0, 0}, {0, 0, 0}, kWorld).fraction < 1.0f;
        };
        for (int k = 0; k < 16 && !walled; ++k) {
            const float r = static_cast<float>(k) * 22.5f / 57.29578f;
            const formats::Vec3 d{std::cos(r), std::sin(r), 0};
            const formats::Vec3 from{here[0], here[1], here[2] + view * 0.75f};
            const sim::Trace t = world.collision().trace(
                0, from, {from[0] + d[0] * 150, from[1] + d[1] * 150, from[2]}, {0, 0, 0}, {0, 0, 0}, kWorld);
            if (t.fraction == 1.0f) {
                continue;
            }
            for (float beyond = 8; beyond <= 96 && !walled; beyond += 8) {
                const formats::Vec3 at{t.end[0] + d[0] * beyond, t.end[1] + d[1] * beyond, t.end[2]};
                if (world.collision().trace(0, at, at, {0, 0, 0}, {0, 0, 0}, kWorld).start_solid ||
                    !blocked(at, 0.5f) || !blocked(at, 0.75f) || !blocked(at, 1.0f)) {
                    continue;
                }
                CHECK_FALSE(world.radius_damage(blast_at(at, 10), false));
                sim::World::Blast through = blast_at(at, 10);
                through.through_walls = true;
                CHECK(world.radius_damage(through, false));
                walled = true;
            }
        }
    }
    CHECK(walled);
    // NPCs in reach are hurt, the blast's own attacker too.
    const sim::EntityId blade = world.find_by_name("ChangBrosBlade").at(0);
    const sim::Character* brother = world.character(blade);
    REQUIRE(brother);
    const int before = sim::hit_points(*brother);
    {
        const formats::Vec3 at = world.entity(blade)->position();
        for (int i = 0; i < 4; ++i) {
            sim::World::Blast b = blast_at({at[0] + 30, at[1], at[2] + 40}, 20);
            b.attacker = blade;
            b.players = false;
            world.radius_damage(b);
        }
    }
    CHECK(sim::hit_points(*brother) < before);
    // A ball touching by a relief breaks it, the nearest by origin among
    // those within 80 units, and no ball breaks it again.
    const std::vector<sim::EntityId> reliefs = world.find_by_name("changcoffin*");
    CHECK(reliefs.size() == 10);
    REQUIRE_FALSE(reliefs.empty());
    const sim::EntityId relief = reliefs.front();
    REQUIRE(world.prop_box(relief));
    const formats::Vec3 o = world.entity(relief)->origin();
    std::mt19937 rng(3);
    CHECK(game::break_relief(world, {o[0], o[1], o[2] + 40}, rng) == relief);
    CHECK(std::string_view(world.entity(relief)->value("model")).starts_with("models/scenery/misc/relief/relief_damaged"));
    CHECK(game::break_relief(world, {o[0], o[1], o[2] + 40}, rng) == sim::kNoEntity);
    // Nowhere near one, none.
    CHECK(game::break_relief(world, ahead(0), rng) == sim::kNoEntity);
}

TEST_CASE("Melee integration: under Celerity, bullets fly slowly enough to step out of their way") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    CHECK(rules.item_defs.at("item_w_thirtyeight").projectile_velocity == 1000.0f); // vampire.dll's default.
    CHECK(rules.item_defs.at("item_w_crossbow").fires_projectile);
    CHECK(rules.item_defs.at("item_w_crossbow").projectile_velocity == 850.0f);
    // The projectile's keys as KeyValues::GetString reads them: the
    // default for a key not given, and an empty one as given (0x1025a4bf).
    CHECK(rules.item_defs.at("item_w_thirtyeight").projectile_particles == "BulletTrail_Emitter");
    CHECK(rules.item_defs.at("item_w_crossbow").projectile_particles.empty());
    CHECK(rules.item_defs.at("item_w_crossbow_flaming").projectile_particles == "crossbow_flame_emitter");
    CHECK(rules.item_defs.at("item_w_crossbow").projectile_model == "models/weapons/projectile/bolt.mdl");
    // projectile_sticks: the throwing star and Ming Xiao's spit, not the crossbows.
    CHECK(rules.item_defs.at("item_w_throwing_star").projectile_sticks);
    CHECK(rules.item_defs.at("item_w_mingxiao_spit").projectile_sticks);
    CHECK_FALSE(rules.item_defs.at("item_w_crossbow").projectile_sticks);
    CHECK_FALSE(rules.item_defs.at("item_w_thirtyeight").projectile_sticks);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    for (const bool dodge : {false, true}) {
        sim::World world(bsp);
        world.set_rules(&rules);
        world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        sim::Player& player = world.spawn_player();
        world.advance(0.1);
        const sim::EntityId gun = world.find_by_name("thug_3").at(0);
        game::NpcCombat combat(fs);
        game::NpcActions actions(fs);
        std::mt19937 rng(11);
        REQUIRE(combat.armed(world, gun));
        world.fire_input(gun, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
        const formats::Vec3 at = world.entity(gun)->position();
        formats::Vec3 side{};
        bool placed = false;
        for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f}) {
            const float r = yaw / 57.29578f;
            const formats::Vec3 to{at[0] + 300.0f * std::cos(r), at[1] + 300.0f * std::sin(r), at[2]};
            const sim::Trace clear = world.trace({at[0], at[1], at[2] + 56}, {to[0], to[1], to[2] + 56},
                                                 {-16, -16, -16}, {16, 16, 16}, sim::contents::Solid, gun);
            if (clear.fraction == 1.0f && player.teleport(world, to)) {
                side = {-std::sin(r), std::cos(r), 0};
                placed = true;
                break;
            }
        }
        REQUIRE(placed);
        player.move(world, {}, 1.0f / 60.0f);
        combat.provoke(world, gun);
        combat.set_slow_bullets(1.5f); // Celerity 5.
        int hits = 0;
        bool seen = false;
        int step = 0;
        while (++step <= 60 * 6 && !seen) {
            const float t = step / 60.0f;
            world.advance(1.0 / 60.0); // His senses run with the world.
            for (const game::NpcBlow& b : combat.update(world, actions, player, t, rng)) {
                hits += b.attack == nullptr ? 1 : 0;
            }
            actions.update(world, t);
            if (!combat.bullets().empty()) {
                seen = true;
                CHECK(combat.bullets()[0].speed == doctest::Approx(1000.0f / 1.5f));
                CHECK(combat.bullets()[0].model == "models/weapons/projectile/bullet01.mdl"); // The default.
            }
        }
        REQUIRE(seen); // A bullet in the air.
        CHECK(hits == 0);
        if (dodge) {
            // A step aside of 48 units, out of its line.
            const formats::Vec3 f = player.feet();
            REQUIRE(player.teleport(world, {f[0] + side[0] * 48, f[1] + side[1] * 48, f[2]}));
        }
        // Let the bullet arrive.
        const std::uint32_t first = combat.bullets()[0].number;
        int walls = 0;
        for (int i = 1; i <= 60; ++i) {
            const float t = ++step / 60.0f;
            const bool flying = std::any_of(combat.bullets().begin(), combat.bullets().end(),
                                            [&](const auto& b) { return b.number == first; });
            if (!flying) {
                break;
            }
            world.advance(1.0 / 60.0);
            for (const game::NpcBlow& b : combat.update(world, actions, player, t, rng)) {
                hits += b.attack == nullptr ? 1 : 0;
            }
            for (const game::NpcCombat::WorldHit& h : combat.take_world_hits()) {
                CHECK(h.attacker == gun); // Past the player, into the wall: its impact and hole.
                ++walls;
            }
        }
        MESSAGE(std::string(dodge ? "dodging: " : "standing: ") << hits << " hit");
        CHECK(hits == (dodge ? 0 : 1));
        if (dodge) {
            CHECK(walls == 1);
        }
    }
}

TEST_CASE("Melee integration: a crossbow's bolts fly at its speed, slowed under Celerity as bullets are") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    // FireBullets (0x10268900): a projectile weapon's speed over the
    // player's Celerity's divisor, 1 below level 3.
    for (const float divisor : {0.0f, 1.5f}) {
        CAPTURE(divisor);
        sim::World world(bsp);
        world.set_rules(&rules);
        world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        sim::Player& player = world.spawn_player();
        world.advance(0.1);
        const sim::EntityId gun = world.find_by_name("thug_3").at(0);
        world.entity(gun)->set_value("additionalequipment", "item_w_crossbow");
        game::NpcCombat combat(fs);
        game::NpcActions actions(fs);
        std::mt19937 rng(11);
        REQUIRE(combat.armed(world, gun));
        world.fire_input(gun, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
        const formats::Vec3 at = world.entity(gun)->position();
        bool placed = false;
        for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f}) {
            const float r = yaw / 57.29578f;
            const formats::Vec3 to{at[0] + 300.0f * std::cos(r), at[1] + 300.0f * std::sin(r), at[2]};
            const sim::Trace clear = world.trace({at[0], at[1], at[2] + 56}, {to[0], to[1], to[2] + 56},
                                                 {-16, -16, -16}, {16, 16, 16}, sim::contents::Solid, gun);
            if (clear.fraction == 1.0f && player.teleport(world, to)) {
                placed = true;
                break;
            }
        }
        REQUIRE(placed);
        player.move(world, {}, 1.0f / 60.0f);
        combat.provoke(world, gun);
        combat.set_slow_bullets(divisor);
        bool seen = false;
        for (int step = 1; step <= 60 * 8 && !seen; ++step) {
            const float t = step / 60.0f;
            world.advance(1.0 / 60.0);
            combat.update(world, actions, player, t, rng);
            actions.update(world, t);
            if (!combat.bullets().empty()) {
                seen = true;
                CHECK(combat.bullets()[0].speed == doctest::Approx(850.0f / std::max(divisor, 1.0f)));
                CHECK(combat.bullets()[0].model == "models/weapons/projectile/bolt.mdl");
            }
        }
        CHECK(seen);
    }
}

TEST_CASE("Melee integration: an NPC's attacks name the distances they are made from") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const game::MeleeMoves blade = game::MeleeMoves::load(
        fs, "models/character/npc/unique/giovanni_mansion/chang_brothers/chang1.mdl", "CHANG_BLADE");
    const game::MeleeAttack* jump = blade.find("attack_jump");
    REQUIRE(jump);
    CHECK(jump->directions == -1); // An NPC's: it answers no movement key.
    CHECK(jump->range[0] == doctest::Approx(205.0f));
    CHECK(jump->range[1] == doctest::Approx(233.3f).epsilon(0.01));
    CHECK(jump->travel > 150.0f); // It carries him most of the way.
    CHECK(jump->weight == 2);
    REQUIRE_FALSE(jump->sweep.empty());
    const game::MeleeAttack* kick = blade.find("attack_FlipKick");
    REQUIRE(kick);
    CHECK(kick->range[0] == doctest::Approx(33.0f));
    CHECK(kick->travel < 10.0f);
    // The tire iron's slash comes twice: the player's answers a key, the NPCs' none.
    const game::MeleeMoves iron = game::MeleeMoves::load(
        fs, "models/character/npc/unique/giovanni_mansion/chang_brothers/chang1.mdl", "TIREIRON");
    REQUIRE(iron.find("tireiron_attack_slash"));
    REQUIRE(iron.find("tireiron_attack_slash2"));
    CHECK(iron.find("tireiron_attack_slash")->directions == -1);
    CHECK(iron.find("tireiron_attack_slash2")->directions == 512);
    CHECK(iron.find("tireiron_attack_slash")->range[1] == doctest::Approx(83.76f).epsilon(0.01));
    // The knockbacks the brothers' attacks name are the player's only under
    // the shared weapon names: found all the same, so their blows knock back.
    const game::MeleeMoves fists =
        game::MeleeMoves::load(fs, "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl", "FISTS");
    for (const char* name : {"ACT_Knockback_biguppercutleft", "ACT_Knockback_smallhighleft", "ACT_KNOCKBACK_SMALLHIGH"}) {
        CAPTURE(name);
        CHECK(fists.reaction(name));
    }
}

TEST_CASE("Melee places: two fight, a nearer one takes the farthest's place") {
    game::MeleePlaces places;
    std::map<sim::EntityId, float> far{{1, 80.0f}, {2, 120.0f}, {3, 150.0f}, {4, 60.0f}};
    const auto distance = [&](sim::EntityId id) { return far.at(id); };
    CHECK(places.add(1, distance));
    CHECK(places.add(2, distance));
    CHECK_FALSE(places.has_room());
    // A third, farther than both, gets none; nearer than the farthest, it
    // takes that one's.
    CHECK_FALSE(places.add(3, distance));
    CHECK(places.add(4, distance));
    CHECK(places.member(1));
    CHECK(places.member(4));
    CHECK_FALSE(places.member(2));
    // Asked for outright, the farthest gives way to anyone.
    CHECK(places.take(3, false, distance));
    CHECK(places.member(3));
    CHECK_FALSE(places.member(1));
    places.remove(3);
    CHECK(places.has_room());
    // Round the enemy: each keeps to its own side of the other.
    places.clear();
    places.add(1, distance);
    const auto where = [](sim::EntityId id) {
        return id == 1 ? formats::Vec3{100, 10, 0} : formats::Vec3{100, -10, 0};
    };
    CHECK(places.spread(1, {0, 0, 0}, where) == 0);
    places.add(2, distance);
    CHECK(places.spread(1, {0, 0, 0}, where) == 1);
    CHECK(places.spread(2, {0, 0, 0}, where) == -1);
}

TEST_CASE("Melee integration: of three NPCs at the player two fight and one waits its turn") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    game::NpcCombat combat(fs);
    game::NpcActions actions(fs);
    std::mt19937 rng(11);
    // Three that fight hand to hand: the thug outside and two more of the
    // map's, stood by him, the player 250 units off in the open.
    const auto first = world.find_by_name("thug_outback");
    REQUIRE(first.size() == 1);
    std::vector<sim::EntityId> three{first[0]};
    for (sim::EntityId id = 0; id < world.entity_count() && three.size() < 3; ++id) {
        const sim::Entity* e = world.entity(id);
        if (e && id != first[0] && sim::npc_character_class(e->classname()) && combat.armed(world, id) &&
            !combat.shoots(id)) {
            three.push_back(id);
        }
    }
    REQUIRE(three.size() == 3);
    const formats::Vec3 at = world.entity(three[0])->position();
    constexpr std::int32_t solid = sim::contents::Solid | sim::contents::Moveable | sim::contents::MonsterClip;
    float toward = -1;
    for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f}) {
        const float r = yaw / 57.29578f;
        const formats::Vec3 to{at[0] + 250.0f * std::cos(r), at[1] + 250.0f * std::sin(r), at[2]};
        const sim::Trace clear = world.trace({at[0], at[1], at[2] + 2}, {to[0], to[1], to[2] + 2}, sim::kNpcHullMins,
                                             sim::kNpcHullMaxs, solid, three[0]);
        if (clear.fraction == 1.0f && player.teleport(world, to)) {
            toward = yaw;
            break;
        }
    }
    REQUIRE(toward >= 0);
    player.move(world, {}, 1.0f / 60.0f);
    std::size_t stood = 1;
    for (const auto& [ahead, side] : {std::pair{20.0f, 60.0f}, {20.0f, -60.0f}, {-50.0f, 0.0f}, {-50.0f, 70.0f},
                                      {-50.0f, -70.0f}, {70.0f, 70.0f}, {70.0f, -70.0f}}) {
        if (stood == three.size()) {
            break;
        }
        const float r = toward / 57.29578f;
        const formats::Vec3 spot{at[0] + std::cos(r) * ahead - std::sin(r) * side,
                                 at[1] + std::sin(r) * ahead + std::cos(r) * side, at[2] + 2};
        if (world.trace(spot, spot, sim::kNpcHullMins, sim::kNpcHullMaxs, solid, three[stood]).start_solid) {
            continue;
        }
        world.fire_input(three[stood], "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
        world.entity(three[stood])->place(world, {spot[0], spot[1], at[2]}, toward);
        ++stood;
    }
    REQUIRE(stood == three.size());
    world.fire_input(three[0], "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    for (const sim::EntityId id : three) {
        combat.provoke(world, id);
    }
    const auto waiting = [&](sim::EntityId id) {
        const game::NpcCombat::Brawl b = combat.brawl(id);
        return b == game::NpcCombat::Brawl::WaitCircle || b == game::NpcCombat::Brawl::WaitCheer ||
               b == game::NpcCombat::Brawl::WaitAdvance;
    };
    int waited = 0, stood_by = 0, crowded = 0;
    float t = 0;
    const auto run = [&](float seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            t += 1.0f / 60.0f;
            world.advance(1.0 / 60.0);
            if (!combat.update(world, actions, player, t, rng).empty()) {
                combat.player_knocked(t + 0.5f);
            }
            actions.update(world, t);
            int out = 0, by = 0;
            for (const sim::EntityId id : three) {
                out += !combat.places().member(id);
                by += waiting(id);
            }
            waited += out == 1;
            stood_by += by == 1;
            crowded += combat.places().members().size() > game::MeleePlaces::kPlaces;
        }
    };
    run(12.0f);
    for (const std::string& line : combat.take_log()) {
        MESSAGE(line);
    }
    CHECK(combat.places().members().size() == 2);
    CHECK(crowded == 0);
    CHECK(waited > 60 * 8);   // One of them has no place, most of the time,
    CHECK(stood_by > 60 * 3); // and stands by or circles (when the two do not hide the player from it).
    // One of the two goes (hidden away): the one waiting takes its place.
    const sim::EntityId gone = combat.places().members().front();
    world.fire_input(gone, "ScriptHide", {}, sim::kNoEntity, sim::kNoEntity);
    run(6.0f);
    CHECK(combat.places().members().size() == 2);
    CHECK_FALSE(combat.places().member(gone));
    for (const sim::EntityId id : three) {
        if (id != gone) {
            CHECK(combat.places().member(id));
        }
    }
}

// A ragdoll made from a pose its joints do not allow lies where it was
// posed: hw_netcafe_1's Razor, killed as razor_hit leaves him lying (the end
// of scripted_getting_attacked), turned his joints past their limits, and
// the steps took setting them right for speed: at 200 frames a second he
// flew to the ceiling.
TEST_CASE("Melee integration: a ragdoll made past its joints' limits lies where it was posed (the net cafe's Razor)") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/hw_netcafe_1.bsp"));
    sim::World world(bsp);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    const sim::EntityId razor = world.find_by_name("Razor").at(0);
    const std::string model = "models/character/npc/unique/hollywood/razor/razor";
    const auto mdl = formats::parse_mdl(*fs.read(model + ".mdl"));
    const auto phy = formats::parse_phy(*fs.read(model + ".phy"));
    std::size_t seq = mdl.sequences.size();
    for (std::size_t i = 0; i < mdl.sequences.size(); ++i) {
        if (formats::iequals(mdl.sequences[i].label, "scripted_getting_attacked")) {
            seq = i;
        }
    }
    REQUIRE(seq < mdl.sequences.size());
    // Its last frame, on razor_hit's mark as he faces it.
    std::vector<formats::MdlMatrix> pose = formats::mdl_world_transforms(mdl.bones, anim::sample_sequence(mdl, seq, 1.0f, {}));
    const sim::Transform place = sim::angle_pose({-195.0f, 837.0f, -192.0f}, {0.0f, 32.0f, 0.0f});
    for (formats::MdlMatrix& m : pose) {
        formats::MdlMatrix out{};
        for (std::size_t r = 0; r < 3; ++r) {
            for (std::size_t c = 0; c < 4; ++c) {
                float v = c == 3 ? place.translation[r] : 0.0f;
                for (std::size_t k = 0; k < 3; ++k) {
                    v += place.rotation[r * 3 + k] * m[k][c];
                }
                out[r][c] = v;
            }
        }
        m = out;
    }
    for (const float dt : {1.0f / 60.0f, 1.0f / 200.0f}) {
        auto ragdoll = game::Ragdoll::make(mdl, phy, pose, {0, 0, 0});
        REQUIRE(ragdoll);
        const formats::Vec3 start = ragdoll->centre();
        CHECK(start[2] < -180.0f); // Lying.
        float highest = start[2];
        for (int i = 0; i < static_cast<int>(3.0f / dt) && !ragdoll->asleep(); ++i) {
            ragdoll->step(world, dt, razor);
            highest = std::max(highest, ragdoll->centre()[2]);
        }
        INFO("dt " << dt);
        CHECK(ragdoll->asleep());
        CHECK(highest < start[2] + 4.0f);
        const formats::Vec3 end = ragdoll->centre();
        CHECK(std::hypot(end[0] - start[0], end[1] - start[1]) < 8.0f);
    }
}


TEST_CASE("Melee integration: a fighter that sees the player but cannot reach them takes cover") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    world.load_prop_collision(fs);
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    game::NpcCombat combat(fs);
    combat.reset(game::NavGraph::load(fs, "sm_warehouse_1"));
    game::NpcActions actions(fs);
    std::mt19937 rng(7);
    const sim::EntityId thug = world.find_by_name("thug_outback").at(0);
    REQUIRE(combat.armed(world, thug));
    // His gun put away: with one he turns to it when he cannot reach the
    // player (docs/scripting/melee.md#the-second-weapon).
    world.entity(thug)->set_value("alternateequipment", "");
    world.fire_input(thug, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    // The player up on a ledge 214 units over him, 149 off, in his sight,
    // where no way of the graph leads.
    REQUIRE(player.teleport(world, {514, 1764, -104}));
    const formats::Vec3 at = world.entity(thug)->position();
    world.entity(thug)->face(world, std::atan2(1764 - at[1], 514 - at[0]) * 57.29578f);
    const auto run = [&](float seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            world.advance(1.0 / 60.0);
            combat.update(world, actions, player, static_cast<float>(world.time()), rng);
            actions.update(world, static_cast<float>(world.time()));
        }
    };
    run(6.0f);
    REQUIRE(combat.fighting(thug));
    const auto log = combat.take_log();
    for (const std::string& line : log) {
        MESSAGE(line);
    }
    CHECK(std::any_of(log.begin(), log.end(),
                      [](const std::string& line) { return line.ends_with(" cannot reach the player: takes cover"); }));
    // Where he ends up, the player's eyes do not see his.
    const formats::Vec3 now = world.entity(thug)->position();
    const sim::Trace seen = world.trace(player.eye(), {now[0], now[1], now[2] + 64}, {0, 0, 0}, {0, 0, 0},
                                        sim::contents::Solid | sim::contents::Moveable, thug);
    MESSAGE("he went " << std::hypot(now[0] - at[0], now[1] - at[1]) << " units");
    CHECK(seen.fraction < 1.0f);
}

TEST_CASE("Melee integration: zombie fists strike as fists whatever their file says, and half health fires its output") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    sim::Rules rules = sim::Rules::load(fs);
    // Bloodlines Prelude's item_w_zombie_fists (Ash's) has a blank anim_prefix.
    const auto item = rules.item_defs.find("item_w_zombie_fists");
    REQUIRE(item != rules.item_defs.end());
    item->second.anim_prefix = " ";
    auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    bool found = false;
    for (formats::BspEntityPairs& e : bsp.entity_pairs) {
        if (std::find(e.begin(), e.end(), std::pair<std::string, std::string>("targetname", "thug_outback")) != e.end()) {
            e.emplace_back("OnHalfHealth", "thug_outback,SetRelationship,player D_LI 3,0,-1,");
            found = true;
        }
    }
    REQUIRE(found);
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    const sim::Player& player = world.spawn_player();
    world.advance(0.1);
    const sim::EntityId thug = world.find_by_name("thug_outback").at(0);
    world.fire_input(thug, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    world.entity(thug)->set_value("additionalequipment", "item_w_zombie_fists");
    game::NpcCombat combat(fs);
    CHECK(combat.armed(world, thug));

    // CAI_BaseNPC::OnTakeDamage_Alive (0x10265f2b): not over half, then under it.
    const sim::Character& c = *world.character(thug);
    const int most = c.max_health();
    world.hurt_npc(thug, static_cast<float>(most / 4), 0, player.id());
    world.advance(0.1);
    REQUIRE(sim::hit_points(c) > most / 2);
    CHECK(!world.entity(thug)->value("player_reaction").starts_with("D_LI"));
    world.hurt_npc(thug, static_cast<float>(sim::hit_points(c) - most / 2), 0, player.id());
    world.advance(0.1);
    REQUIRE(!sim::dead(c));
    CHECK(world.entity(thug)->value("player_reaction").starts_with("D_LI"));
}

TEST_CASE("Melee: a guard is on time only when just raised, and not when the key is hammered") {
    openbl::game::Guard g;
    CHECK_FALSE(g.timed(0.0f));
    g.update(true, 1.0f);
    CHECK(g.timed(1.0f));
    CHECK(g.timed(1.25f));
    CHECK_FALSE(g.timed(1.3f)); // Held: the dice's again.
    g.update(false, 2.0f);
    g.update(true, 2.2f); // Let go only 0.2 s ago.
    CHECK_FALSE(g.timed(2.2f));
    g.update(false, 2.3f);
    g.update(true, 2.8f);
    CHECK(g.timed(2.9f));
}

TEST_CASE("Melee: what a guard makes of a blow") {
    using openbl::sim::DefenderReaction;
    using openbl::game::guard_blow;
    // By the dice.
    CHECK_FALSE(guard_blow(DefenderReaction::Hit, false, false, false).avoided);
    CHECK(guard_blow(DefenderReaction::BlockStagger, false, false, false).avoided);
    CHECK_FALSE(guard_blow(DefenderReaction::BlockStagger, false, false, false).staggers);
    CHECK(guard_blow(DefenderReaction::Dodge, false, false, false).reaction == DefenderReaction::Dodge);
    // On time: always, and the attacker is thrown off, unless it stands firm.
    CHECK(guard_blow(DefenderReaction::Hit, true, false, false).avoided);
    CHECK(guard_blow(DefenderReaction::Hit, true, false, false).staggers);
    CHECK(guard_blow(DefenderReaction::Hit, true, false, false).reaction == DefenderReaction::Block);
    CHECK(guard_blow(DefenderReaction::Hit, true, false, true).avoided);
    CHECK_FALSE(guard_blow(DefenderReaction::Hit, true, false, true).staggers);
    // A giant's never.
    CHECK_FALSE(guard_blow(DefenderReaction::Block, true, true, false).avoided);
    CHECK_FALSE(guard_blow(DefenderReaction::DodgeAttack, false, true, false).staggers);
    for (const char* giant : {"npc_VWerewolf", "npc_VGargoyle", "npc_VManBat", "npc_VMingXiao"}) {
        CAPTURE(giant);
        CHECK(openbl::game::strikes_through_guards(giant));
    }
    for (const char* other : {"npc_VVampire", "npc_VHumanCombatant", "npc_VSheriff", "npc_VBach", "npc_VZombie"}) {
        CAPTURE(other);
        CHECK_FALSE(openbl::game::strikes_through_guards(other));
    }
}
