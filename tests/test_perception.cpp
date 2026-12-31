#include "openbl/formats/bsp.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>

using namespace openbl;

TEST_CASE("Perception: the view cone, from behind the eye, narrowed by stealth") {
    const formats::Vec3 eye{0, 0, 64}, ahead{1, 0, 0};
    CHECK(sim::in_view_cone(eye, ahead, {100, 0, 64}, 0.2f));
    CHECK_FALSE(sim::in_view_cone(eye, ahead, {-10, 0, 64}, 0.2f)); // Behind.
    // 45 degrees off at the eye is less from 40 units behind it (dot 0.81).
    CHECK(sim::in_view_cone(eye, ahead, {100, 100, 64}, 0.2f));
    CHECK(sim::in_view_cone(eye, ahead, {100, 100, 64}, 0.2f, 0.5f));
    CHECK_FALSE(sim::in_view_cone(eye, ahead, {100, 100, 64}, 0.2f, 0.2f));
    // Just in front, well to the side: from behind the eye still narrow.
    CHECK_FALSE(sim::in_view_cone(eye, ahead, {5, 100, 64}, 0.5f));
}

TEST_CASE("Perception: what breaks Obfuscate's cover at each level") {
    using namespace sim;
    for (int level = 1; level <= 5; ++level) {
        // Standing still, crouched or not, never does.
        CHECK((obfuscate_breaking(level) & (kObfuscateCrouching | kObfuscateStanding)) == 0);
        // Being seen, feeding and bumping into something always do.
        CHECK((obfuscate_breaking(level) & kObfuscateSeen) != 0);
        CHECK((obfuscate_breaking(level) & kObfuscateFeeding) != 0);
        CHECK((obfuscate_breaking(level) & kObfuscateBumped) != 0);
    }
    // 1: not even moving crouched.
    CHECK((obfuscate_breaking(1) & kObfuscateCrawling) != 0);
    // 2 and 3: moving crouched, but not walking, running or jumping.
    for (int level : {2, 3}) {
        CHECK((obfuscate_breaking(level) & kObfuscateCrawling) == 0);
        CHECK((obfuscate_breaking(level) & kObfuscateWalking) != 0);
        CHECK((obfuscate_breaking(level) & kObfuscateRunning) != 0);
        CHECK((obfuscate_breaking(level) & kObfuscateJumping) != 0);
    }
    // Attacking breaks 1 and 2; from 3 only attacks that are not stealth kills.
    CHECK((obfuscate_breaking(2) & kObfuscateAttacking) != 0);
    for (int level : {3, 4, 5}) {
        CHECK((obfuscate_breaking(level) & kObfuscateAttacking) == 0);
        CHECK((obfuscate_breaking(level) & kObfuscateAttackingNotStealth) != 0);
    }
    // 4: moving freely; using things still breaks it, until 5.
    CHECK((obfuscate_breaking(4) & (kObfuscateWalking | kObfuscateRunning | kObfuscateJumping)) == 0);
    CHECK((obfuscate_breaking(4) & kObfuscateUsing) != 0);
    CHECK((obfuscate_breaking(5) & kObfuscateUsing) == 0);
    // The timer runs on moving, using, attacking and feeding; not on standing still.
    CHECK((kObfuscateTimerRuns & (kObfuscateCrouching | kObfuscateStanding | kObfuscateSeen)) == 0);
    CHECK((kObfuscateTimerRuns & (kObfuscateCrawling | kObfuscateWalking | kObfuscateFeeding)) ==
          (kObfuscateCrawling | kObfuscateWalking | kObfuscateFeeding));
}

TEST_CASE("Perception: the shipped noise, stealth and Inspection tables") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    using sim::NoiseType;
    const auto level = [&](NoiseType t) { return sim::noise_level(rules.sound_volumes, t); };
    CHECK(level(NoiseType::PlayerFootstepSneak).volume == 180);
    CHECK(level(NoiseType::PlayerFootstepWalk).volume == 240);
    CHECK(level(NoiseType::PlayerFootstepWalk).occludable);
    CHECK(level(NoiseType::PlayerAggressiveFeed).volume == 240);
    CHECK(level(NoiseType::PlayerGunshotPistol).volume == 1200);
    CHECK_FALSE(level(NoiseType::PlayerGunshotPistol).occludable);
    CHECK(level(NoiseType::DoorNormal).volume == 500);
    CHECK(rules.sound_volumes.player_run_speed == 128);

    // Sneaking 5: in the dark seen at 0.28 of the distance, in a cone 0.64
    // as wide, heard 40 units less; in full light only the cone narrows.
    const auto dark = sim::player_stealth(rules.stealth, 0.0f, 5, true);
    CHECK(dark.light == 10);
    CHECK(dark.vision == doctest::Approx(0.28f));
    CHECK(dark.cone == doctest::Approx(0.64f));
    CHECK(dark.hearing == 40);
    const auto lit = sim::player_stealth(rules.stealth, 1.0f, 5, true);
    CHECK(lit.light == 0);
    CHECK(lit.vision == 1.0f);
    CHECK(lit.cone == doctest::Approx(0.89f));
    CHECK(sim::player_stealth(rules.stealth, 0.5f, 5, true).light == 5); // Above 0.42.
    CHECK(sim::player_stealth(rules.stealth, 0.5f, 5, true).vision == doctest::Approx(0.67f));
    const auto standing = sim::player_stealth(rules.stealth, 0.0f, 5, false);
    CHECK(standing.vision == 1.0f);
    CHECK(standing.hearing == 0);
    CHECK(sim::player_stealth(rules.stealth, 0.0f, 5, true, true).light == 0); // A torch.

    // An average NPC (npc_perception 3) seeks 440 units off and hears as the
    // table says; a keen one 2400 and twice as well; "vision" sets its own.
    const auto senses = [&](const char* perception, const char* vision, const char* hearing) {
        const sim::Entity e(0, {{"classname", "npc_VHuman"}, {"npc_perception", perception}, {"vision", vision},
                                {"hearing", hearing}});
        return sim::npc_senses(rules, e);
    };
    CHECK(senses("3", "-1", "-1.00").seek == 440);
    CHECK(senses("3", "-1", "-1.00").hearing == doctest::Approx(1.0f));
    CHECK(senses("10", "-1", "-1").seek == 2400);
    CHECK(senses("10", "-1", "-1").hearing == doctest::Approx(2.0f));
    CHECK(senses("0", "-1", "-1").seek == 290); // Clamped to 1.
    CHECK(senses("3", "1500", "0").seek == 1500);
    CHECK(senses("3", "1500", "0").hearing == 0);
}

TEST_CASE("Perception: the sneak HUD's threat reading by distance") {
    using R = sim::ThreatReading;
    // Standing (vision 1) before an NPC seeing 440 units: red within 308
    // (0.7 of it), nothing beyond 440, between them the percent of the way
    // in from 440 to 308; orange all the way, within 1.14 of 440.
    CHECK_FALSE(sim::threat_reading(440, 1, 14, 500).within);
    R r = sim::threat_reading(440, 1, 14, 300);
    CHECK(r.within);
    CHECK(r.percent == 100);
    CHECK(r.colour == R::Colour::Red);
    r = sim::threat_reading(440, 1, 14, 374);
    CHECK(r.within);
    CHECK(r.percent == 50);
    CHECK(r.colour == R::Colour::Orange);
    r = sim::threat_reading(440, 1, 14, 440);
    CHECK(r.within);
    CHECK(r.percent == 0);
    // Sneaking in the dark (vision 0.25): what is left is 110, red within
    // 77, orange within 125.4; 100 units off reads (440 - 100) / (440 - 77),
    // 130 green.
    r = sim::threat_reading(440, 0.25f, 14, 100);
    CHECK(r.percent == 93);
    CHECK(r.colour == R::Colour::Orange);
    r = sim::threat_reading(440, 0.25f, 14, 130);
    CHECK(r.percent == 85);
    CHECK(r.colour == R::Colour::Green);
    // The tutorial's alley: a thug seeing 540, the player in the dark
    // (Sneaking 1: vision 0.5, so orange within 307.8) 320 units off reads
    // green at 62, 304 off orange at 67; in light level 9 (vision 0.82)
    // 330 units off, orange at 91.
    r = sim::threat_reading(540, 0.5f, 14, 320);
    CHECK(r.percent == 62);
    CHECK(r.colour == R::Colour::Green);
    r = sim::threat_reading(540, 0.5f, 14, 304);
    CHECK(r.percent == 67);
    CHECK(r.colour == R::Colour::Orange);
    r = sim::threat_reading(540, 0.82f, 14, 330);
    CHECK(r.percent == 91);
    CHECK(r.colour == R::Colour::Orange);
    // No floor on what is left: at vision 0.1, red within 30.8.
    CHECK(sim::threat_reading(440, 0.1f, 14, 30).percent == 100);
    CHECK(sim::threat_reading(440, 0.1f, 14, 31).percent < 100);
    // Blind: nothing.
    CHECK_FALSE(sim::threat_reading(0, 1, 14, 10).within);
}

TEST_CASE("Perception integration: the sneak HUD's reading before the warehouse thug") {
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
    sim::Character me = sim::Character::from_template(rules, "Player_Brujah", 1);
    me.set("Obfuscate", 4);
    me.set("BloodPool", me.current("BloodPool_Max"));
    world.set_player_character(std::move(me));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    const auto ids = world.find_by_name("thug_outback");
    REQUIRE(ids.size() == 1);
    const sim::EntityId thug = ids[0];
    world.fire_input(thug, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    world.entity(thug)->set_value("player_reaction", "D_HT 5");
    world.advance(0.1);
    const sim::NpcSenses senses = sim::npc_senses(rules, *world.entity(thug));
    const formats::Vec3 at = world.entity(thug)->position();
    float toward = -1;
    for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f}) {
        const float r = yaw / 57.29578f;
        const formats::Vec3 to{at[0] + 150.0f * std::cos(r), at[1] + 150.0f * std::sin(r), at[2]};
        const sim::Trace clear = world.trace({at[0], at[1], at[2] + 64}, {to[0], to[1], to[2] + 64}, {0, 0, 0},
                                             {0, 0, 0}, sim::contents::Solid, thug);
        if (clear.fraction == 1.0f && player.teleport(world, to)) {
            toward = yaw;
            break;
        }
    }
    REQUIRE(toward >= 0);
    const auto face = [&](float yaw) {
        char angles[64];
        std::snprintf(angles, sizeof(angles), "0 %g 0", yaw);
        world.entity(thug)->set_value("angles", angles);
    };
    const auto settle = [&](const sim::UserCommand& cmd, float seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            player.move(world, cmd, 1.0f / 60.0f);
            world.advance(1.0 / 60.0);
        }
    };
    world.perception().set_player_light(1.0f);
    face(toward);
    settle({}, 0.3f);
    // Standing in its sight: no gauge, and "spotted" wants sneaking; the
    // thug, hating the player and not fighting it, is the threat, 150 units
    // into its seek distance.
    sim::SneakReading r = world.perception().sneak_reading(world);
    CHECK_FALSE(r.sneaking);
    CHECK_FALSE(r.spotted);
    CHECK_FALSE(r.hidden);
    CHECK(r.threat == thug);
    CHECK(r.reading.within);
    if (0.7f * senses.seek >= 170) {
        CHECK(r.reading.percent == 100);
        CHECK(r.reading.colour == sim::ThreatReading::Colour::Red);
    }
    // Crouched in the light: the gauge full (level 0), and spotted. (The
    // sneak key's press takes 0.4 s to get down.)
    sim::UserCommand duck;
    duck.crouch = true;
    settle(duck, 0.3f);
    CHECK_FALSE(world.perception().sneak_reading(world).sneaking);
    settle(duck, 0.3f);
    r = world.perception().sneak_reading(world);
    CHECK(r.sneaking);
    CHECK(r.light == 0);
    CHECK(r.spotted);
    // Turned away, in the dark: not spotted, the gauge empty (level 10),
    // and the thug reads the player by what its stealth leaves of the seek
    // distance.
    face(toward + 180);
    world.perception().set_player_light(0.0f);
    settle(duck, 0.5f);
    r = world.perception().sneak_reading(world);
    CHECK(r.sneaking);
    CHECK_FALSE(r.spotted);
    CHECK(r.light == 10);
    CHECK(r.threat == thug);
    const float vision = world.perception().stealth().vision;
    CHECK(vision < 1);
    if (0.7f * senses.seek * vision < 140) {
        CHECK(r.reading.percent < 100);
    }
    // A thug fighting is past the meter: the next hostile, if any (the
    // warehouse has a dozen), is the threat. Only alerted, it is not.
    world.perception().set_alert(thug, true);
    CHECK(world.perception().sneak_reading(world).threat == thug);
    world.perception().set_fighting(thug, true);
    CHECK(world.perception().sneak_reading(world).threat != thug);
    world.perception().set_fighting(thug, false);
    // Obfuscate up, unseen: hidden, the mask; standing too (the key let go
    // changes nothing: a second press stands).
    settle({}, 0.2f);
    CHECK(world.perception().sneak_reading(world).sneaking);
    settle(duck, 0.4f);
    settle({}, 5.0f);
    REQUIRE(sim::activate_discipline(*player.character(), "Obfuscate", 4) == sim::Activation::Activated);
    settle({}, 0.2f);
    r = world.perception().sneak_reading(world);
    CHECK_FALSE(r.sneaking);
    CHECK(r.hidden);
    CHECK_FALSE(r.spotted);
    // Facing the hidden player, the thug (no true sight) does not spot it.
    face(toward);
    settle({}, 0.3f);
    r = world.perception().sneak_reading(world);
    if (!senses.true_sight) {
        CHECK(r.hidden);
        CHECK_FALSE(r.spotted);
    }
}

TEST_CASE("Perception integration: an NPC sees the player in front, hears it behind; Obfuscate hides it") {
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
    sim::Character me = sim::Character::from_template(rules, "Player_Brujah", 1);
    me.set("Obfuscate", 4);
    me.set("BloodPool", me.current("BloodPool_Max"));
    world.set_player_character(std::move(me));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    const auto ids = world.find_by_name("thug_outback");
    REQUIRE(ids.size() == 1);
    const sim::EntityId thug = ids[0];
    world.fire_input(thug, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    const sim::NpcSenses senses = sim::npc_senses(rules, *world.entity(thug));
    MESSAGE("thug: perception " << senses.perception << ", seeks " << senses.seek << ", hears x" << senses.hearing);

    // The player 150 units off, where he can see (nothing between).
    const formats::Vec3 at = world.entity(thug)->position();
    float toward = -1;
    for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f}) {
        const float r = yaw / 57.29578f;
        const formats::Vec3 to{at[0] + 150.0f * std::cos(r), at[1] + 150.0f * std::sin(r), at[2]};
        const sim::Trace clear = world.trace({at[0], at[1], at[2] + 64}, {to[0], to[1], to[2] + 64}, {0, 0, 0},
                                             {0, 0, 0}, sim::contents::Solid, thug);
        if (clear.fraction == 1.0f && player.teleport(world, to)) {
            toward = yaw;
            break;
        }
    }
    REQUIRE(toward >= 0);
    const auto face = [&](float yaw) {
        char angles[64];
        std::snprintf(angles, sizeof(angles), "0 %g 0", yaw);
        world.entity(thug)->set_value("angles", angles);
    };
    const auto settle = [&](const sim::UserCommand& cmd, float seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            player.move(world, cmd, 1.0f / 60.0f);
            world.advance(1.0 / 60.0);
        }
    };
    world.perception().set_player_light(1.0f);

    // Facing the player: seen.
    face(toward);
    settle({}, 0.3f);
    REQUIRE(world.perception().awareness(thug));
    CHECK(world.perception().awareness(thug)->sees);
    CHECK(world.perception().player_seen());
    CHECK((player.character()->obfuscate_actions & sim::kObfuscateSeen) != 0);
    // Seen, Obfuscate will not start: starting it is the cover's own test
    // at that level, and what fails it is said as a break is.
    world.perception().take_cover_broken();
    CHECK(sim::activate_discipline(*player.character(), "Obfuscate", 4) == sim::Activation::Silent);
    settle({}, 0.1f);
    const auto refused = world.perception().take_cover_broken();
    REQUIRE(refused);
    CHECK(refused->level == 4);
    CHECK(refused->reason == sim::kObfuscateSeen);
    CHECK(player.character()->current("Active_Obfuscate") == 0);

    // TweakParam (as ch_temple_1's guards fall asleep and wake): VISION sets
    // its seek distance, here short of the player; -1 gives back its
    // Inspection's. NPCPERCEPTION is held to 1..10; HEARING sets its scale.
    sim::Entity& t = *world.entity(thug);
    t.input(world, "TweakParam", "VISION 100", sim::kNoEntity, sim::kNoEntity);
    settle({}, 0.3f);
    CHECK_FALSE(world.perception().awareness(thug)->sees);
    t.input(world, "TweakParam", "vision,-1", sim::kNoEntity, sim::kNoEntity);
    settle({}, 0.3f);
    CHECK(world.perception().awareness(thug)->sees);
    t.input(world, "TweakParam", "NPCPERCEPTION 0", sim::kNoEntity, sim::kNoEntity);
    CHECK(t.value("npc_perception") == "1");
    CHECK(sim::npc_senses(rules, t).seek ==
          doctest::Approx(rules.table("Inspection_Vision_Distances", 1, 0)));
    t.input(world, "TweakParam", "HEARING .6", sim::kNoEntity, sim::kNoEntity);
    CHECK(sim::npc_senses(rules, t).hearing == doctest::Approx(0.6f));
    t.input(world, "TweakParam", "NPCPERCEPTION " + std::to_string(senses.perception), sim::kNoEntity,
            sim::kNoEntity);
    t.input(world, "TweakParam", "HEARING -1", sim::kNoEntity, sim::kNoEntity);
    CHECK(sim::npc_senses(rules, t).seek == doctest::Approx(senses.seek));
    CHECK(sim::npc_senses(rules, t).hearing == doctest::Approx(senses.hearing));

    // Oblivious (held by a power or a script), it does not look: what it
    // saw last stands, its sight cut short or not; back, it looks again.
    auto& npc = dynamic_cast<sim::Npc&>(t);
    npc.make_oblivious(world);
    CHECK(npc.oblivious());
    t.input(world, "TweakParam", "VISION 100", sim::kNoEntity, sim::kNoEntity);
    settle({}, 0.3f);
    CHECK(world.perception().awareness(thug)->sees);
    npc.make_not_oblivious(world);
    CHECK_FALSE(npc.oblivious());
    settle({}, 0.3f);
    CHECK_FALSE(world.perception().awareness(thug)->sees);
    npc.make_not_oblivious(world); // Held at 0.
    CHECK_FALSE(npc.oblivious());
    t.input(world, "TweakParam", "VISION -1", sim::kNoEntity, sim::kNoEntity);
    settle({}, 0.3f);
    CHECK(world.perception().awareness(thug)->sees);

    // Turned away: not seen; standing still, not heard either.
    face(toward + 180);
    settle({}, 1.5f);
    CHECK_FALSE(world.perception().awareness(thug)->sees);
    CHECK_FALSE(world.perception().player_seen());
    const double before = world.perception().awareness(thug)->heard_player_at;
    // Walking (along the circle, so the distance stays): heard.
    sim::UserCommand walk;
    walk.forward = 1;
    walk.walk = true;
    walk.yaw = toward + 90;
    settle(walk, 0.3f);
    CHECK(world.perception().player_noise() == 240);
    CHECK(world.perception().awareness(thug)->heard_player_at > before);
    CHECK(world.perception().awareness(thug)->heard == sim::NoiseType::PlayerFootstepWalk);
    // (The player takes half a second to stop at Bloodlines' sv_stopspeed
    // 16, its steps sounding until then.)
    settle({}, 2.0f);
    CHECK(world.perception().player_noise() == 0); // 250 a second down.

    // Unseen (for 5 seconds, or being seen breaks it at once), Obfuscate
    // starts; the thug, turned back, does not see through it.
    settle({}, 4.0f);
    CHECK(sim::activate_discipline(*player.character(), "Obfuscate", 4) == sim::Activation::Activated);
    settle({}, 0.2f);
    CHECK(world.perception().obfuscated(world));
    face(toward);
    settle({}, 0.3f);
    if (!senses.true_sight) {
        CHECK_FALSE(world.perception().awareness(thug)->sees);
    }
    // Using something breaks level 4's cover: seen at once. It comes back
    // 2.5 seconds after no one has seen the player for 5.
    world.perception().take_cover_broken();
    world.perception().note_player_action(sim::kObfuscateUsing);
    settle({}, 0.2f);
    CHECK_FALSE(world.perception().cover());
    const auto broke = world.perception().take_cover_broken();
    REQUIRE(broke);
    CHECK(broke->level == 4);
    CHECK(broke->reason == sim::kObfuscateUsing);
    CHECK(sim::cover_break_message(rules, *broke) == "Level Four Obfuscate Failed: Using");
    CHECK(world.perception().awareness(thug)->sees);
    settle({}, 3.0f);
    CHECK_FALSE(world.perception().cover()); // Still watched.
    face(toward + 180);
    settle({}, 8.0f); // 5 unseen, then 2.5.
    CHECK(world.perception().cover());
    CHECK(world.perception().take_cover_regained());
    face(toward);
    settle({}, 0.3f);
    if (!senses.true_sight) {
        CHECK_FALSE(world.perception().awareness(thug)->sees);
    }

    // Level 4: walking holds. Its timer runs while the player moves and
    // stops while it keeps still.
    sim::Character& me2 = *player.character();
    const double unheard = world.perception().awareness(thug)->heard_player_at;
    settle(walk, 0.5f);
    CHECK(world.perception().cover());
    CHECK_FALSE(me2.lurking);
    // Hidden from the thug, its steps go unheard too.
    if (!senses.true_sight) {
        CHECK(world.perception().awareness(thug)->heard_player_at == unheard);
    }
    settle({}, 1.0f); // Stopped (half a second), then still.
    CHECK(me2.lurking);
    const double kept = me2.discipline_time["Active_Obfuscate"].remaining;
    settle({}, 2.0f);
    CHECK(me2.discipline_time["Active_Obfuscate"].remaining == doctest::Approx(kept));

    // Level 2: crouched it holds as the player moves; walking breaks it.
    face(toward + 180);
    sim::end_discipline(me2, "Obfuscate");
    settle({}, 6.0f);
    REQUIRE(sim::activate_discipline(me2, "Obfuscate", 2) == sim::Activation::Activated);
    world.perception().take_cover_broken();
    sim::UserCommand duck;
    duck.crouch = true;
    settle(duck, 0.6f); // Down first: the press takes 0.4 s.
    CHECK(world.perception().cover());
    settle(walk, 1.0f); // The key let go: still crouched.
    CHECK(world.perception().cover());
    settle({}, 0.5f);
    settle(duck, 0.4f); // A second press stands, in 0.2 s.
    settle({}, 0.2f);
    CHECK(world.perception().cover());
    settle(walk, 0.5f);
    CHECK_FALSE(world.perception().cover());
    const auto walked = world.perception().take_cover_broken();
    REQUIRE(walked);
    CHECK(sim::cover_break_message(rules, *walked) == "Level Two Obfuscate Failed: Walking");
}

TEST_CASE("Perception integration: alerted, an NPC still sees by stealth; fighting, through it until the player slips away") {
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
    const sim::EntityId thug = world.find_by_name("thug_outback").at(0);
    world.fire_input(thug, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    const sim::NpcSenses senses = sim::npc_senses(rules, *world.entity(thug));

    // The player crouched in the dark, within the thug's seek distance but
    // past what stealth leaves of it, in clear sight.
    const formats::Vec3 at = world.entity(thug)->position();
    const float off = 0.8f * senses.seek;
    float toward = -1;
    for (int k = 0; k < 16 && toward < 0; ++k) {
        const float yaw = 22.5f * static_cast<float>(k), r = yaw / 57.29578f;
        const formats::Vec3 to{at[0] + off * std::cos(r), at[1] + off * std::sin(r), at[2]};
        const sim::Trace clear = world.trace({at[0], at[1], at[2] + 64}, {to[0], to[1], to[2] + 40}, {0, 0, 0},
                                             {0, 0, 0}, sim::contents::Solid, thug);
        if (clear.fraction == 1.0f && player.teleport(world, to)) {
            toward = yaw;
        }
    }
    REQUIRE(toward >= 0);
    const auto face = [&](float yaw) {
        char angles[64];
        std::snprintf(angles, sizeof(angles), "0 %g 0", yaw);
        world.entity(thug)->set_value("angles", angles);
    };
    sim::UserCommand duck;
    duck.crouch = true;
    const auto settle = [&](float seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            player.move(world, duck, 1.0f / 60.0f);
            world.advance(1.0 / 60.0);
        }
    };
    const auto sees = [&] { return world.perception().awareness(thug) && world.perception().awareness(thug)->sees; };
    world.perception().set_player_light(0.0f);
    face(toward);
    settle(0.5f);
    REQUIRE(senses.seek * world.perception().stealth().vision < off);
    CHECK_FALSE(sees());
    // Alerted (by a noise, say), it sees no further (QuerySeeEntity: only
    // the Combat state looks past stealth).
    world.perception().set_alert(thug, true);
    settle(0.3f);
    CHECK_FALSE(sees());
    // Fighting, it does.
    world.perception().set_fighting(thug, true);
    settle(0.3f);
    CHECK(sees());
    // Out of its sight (turned away), the player crawls more than 64 units
    // (towards it, still past what stealth leaves): slipped away, it sees by
    // stealth again.
    face(toward + 180);
    settle(0.3f);
    CHECK_FALSE(sees());
    const float r = toward / 57.29578f;
    REQUIRE(player.teleport(world, {at[0] + (off - 80) * std::cos(r), at[1] + (off - 80) * std::sin(r), at[2]}));
    settle(0.3f);
    const formats::Vec3 f = player.feet();
    face(std::atan2(f[1] - at[1], f[0] - at[0]) * 57.29578f);
    settle(0.3f);
    if (std::hypot(f[0] - at[0], f[1] - at[1]) > senses.seek * world.perception().stealth().vision + 16) {
        CHECK_FALSE(sees());
    }
    // Struck by the player, fighting or not: it sees through stealth for 5
    // seconds (seen again meanwhile, a fight holds on to the player).
    world.perception().set_fighting(thug, false);
    CHECK_FALSE(world.perception().fighting(thug));
    world.hurt_npc(thug, 1.0f, 0, player.id());
    settle(0.3f);
    CHECK(sees());
    settle(5.0f);
    CHECK_FALSE(sees());
}

TEST_CASE("Perception integration: the light at a point, as the engine has it: the alley's crate shades the sneaking player") {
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
    world.start();
    std::array<float, 64> styles{};
    for (std::size_t s = 0; s < styles.size(); ++s) {
        styles[s] = s < sim::kFirstSwitchableStyle ? 1.0f : world.light_style_value(s, 0);
    }
    // The stealth's reading where a crouched player stands (the program's:
    // three points of its 36-unit box, summed over 12).
    const auto reading = [&](float x, float y) {
        const sim::Trace down = world.trace({x, y, 40}, {x, y, -200}, {0, 0, 0}, {0, 0, 0}, sim::contents::Solid);
        const float z = down.end[2];
        float sum = 0;
        for (const float h : {31.5f, 4.5f, 18.0f}) {
            sum += sim::light_at(world, {x, y, z + h}, styles);
        }
        return sum * 0.083325f;
    };
    // Behind the crate south of the yard: the pier's spotlight above is
    // stopped by the crate, a detail brush (solid | 0x8000000), so the
    // player is in the dark (level 10: half the seek distance for the
    // tutorial's Sneaking 1). OpenBL's leaf test missed such brushes and
    // read 0.3 here (level 6).
    const float crate = reading(-701, 145);
    CHECK(crate < 0.03f);
    CHECK(sim::stealth_light_level(rules.stealth, crate) == 10);
    const sim::Trace to_spot = world.collision().trace(0, {-701, 145, -22}, {-691.945f, 4, 189.933f}, {0, 0, 0},
                                                       {0, 0, 0}, sim::contents::Solid);
    CHECK(to_spot.fraction < 1);
    CHECK((to_spot.contents & 0x8000000) != 0);
    // The faintest lights left out untraced (OpenBL's): never more light than
    // with them, and less by no more than the slack.
    for (int i = 0; i < 60; ++i) {
        const formats::Vec3 at{-1100.0f + 20.0f * static_cast<float>(i % 30), i < 30 ? 145.0f : -6.0f, -20.0f};
        const float every = sim::light_at(world, at, styles, 0.0f), quick = sim::light_at(world, at, styles);
        CHECK(quick <= every + 1e-5f);
        CHECK(quick >= every - sim::kLightSlack - 1e-5f);
    }
    // Under the pier light by the steps: lit.
    const float lit = reading(-797, -6);
    CHECK(lit > 0.28f);
    CHECK(sim::stealth_light_level(rules.stealth, lit) <= 6);
    // A static prop casting no shadow (flag 0x10: the yard's small pallet)
    // stops traces but not the light's; one casting shadows (a post) both.
    const formats::Vec3 pallet{-614.982f, 320.053f, -33.8499f}, post{-795.231f, 156, -40.247f};
    const auto across = [&](const formats::Vec3& at, float up, std::int32_t mask) {
        return world.collision()
            .trace(0, {at[0] - 40, at[1], at[2] + up}, {at[0] + 40, at[1], at[2] + up}, {0, 0, 0}, {0, 0, 0}, mask)
            .fraction;
    };
    CHECK(across(pallet, 3, sim::contents::Solid) < 1);
    CHECK(across(pallet, 3, sim::contents::Solid | sim::contents::SkipShadowless) == 1);
    CHECK(across(post, 30, sim::contents::Solid | sim::contents::SkipShadowless) < 1);
}

TEST_CASE("Perception integration: the tutorial's sneaking yard adds 2 to Sneaking while the player is in it") {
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
    const int sneaking = player.character()->shown_trait("Sneaking").value_or(-1);
    REQUIRE(sneaking >= 0);
    // The yard (trigger_stealth_mod *58, stealth_modifier 2) spans the alley
    // crates to the back door; the alley to its north is outside it.
    const auto at = [&](float x, float y) {
        REQUIRE(player.teleport(world, {x, y, -40}));
        world.update_touches();
    };
    at(-807, 737);
    CHECK(player.character()->stealth_bonus == 0);
    CHECK(player.character()->trait("Sneaking") == sneaking);
    at(-701, 145); // Behind the crates.
    CHECK(player.character()->stealth_bonus == 2);
    CHECK(player.character()->trait("Sneaking") == sneaking + 2);
    CHECK(player.character()->shown_trait("Sneaking") == sneaking); // The sheet's, as the client's.
    // Crouched, the stealth tables read that column.
    sim::UserCommand duck;
    duck.crouch = true;
    for (int i = 0; i < 20; ++i) {
        player.move(world, duck, 1.0f / 60.0f);
        world.advance(1.0 / 60.0);
    }
    CHECK(world.perception().stealth().sneaking == sneaking + 2);
    at(-888, -47); // The back door: still in it, counted once.
    CHECK(player.character()->stealth_bonus == 2);
    // Kept in OpenBL's saves, as the world keeps the volume touched.
    formats::KvNode node;
    player.character()->save_state(node);
    sim::Character back = sim::Character::from_template(rules, "Player_Brujah", 1);
    back.load_state(node);
    CHECK(back.stealth_bonus == 2);
    at(-807, 737); // Out again.
    CHECK(player.character()->stealth_bonus == 0);
    CHECK(player.character()->trait("Sneaking") == sneaking);
}

TEST_CASE("Perception integration: Obfuscate 1 breaks as the player walks, and the HUD says why") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Malkavian", false, [](std::string_view) {}, {}});
    session.start("sp_tutorial_1");
    session.advance(0.5);
    sim::World& world = session.world();
    sim::Player& player = *world.player();
    sim::Character& c = *player.character();
    c.set("Obfuscate", 1);
    c.set("BloodPool", c.current("BloodPool_Max"));
    REQUIRE(player.teleport(world, {-807, 737, -40}));
    world.update_touches();
    session.advance(0.5);
    world.take_infobars();
    const auto lines = [&] {
        std::vector<std::string> out;
        for (const auto& m : world.take_infobars()) {
            if (m.hud) {
                out.push_back(m.text);
            }
        }
        return out;
    };
    const auto has = [](const std::vector<std::string>& in, std::string_view line) {
        return std::find(in.begin(), in.end(), line) != in.end();
    };
    // Straight along `yaw`, or with `turn` degrees a frame in a small
    // circle, to stay where no one looks without ever stopping. (Turning
    // gains a little speed, as Source's ground move does: over the walk's
    // pace it is a run.)
    const auto pace = [&](sim::UserCommand cmd, float seconds, float yaw = 0, float turn = 0) {
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            cmd.yaw = std::fmod(yaw + static_cast<float>(i) * turn, 360.0f);
            player.move(world, cmd, 1.0f / 60.0f);
            session.advance(1.0 / 60.0);
        }
    };
    sim::UserCommand walk;
    walk.forward = 1;
    walk.walk = true;
    // Walking, level 1 will not start: the cover's test fails, the HUD says
    // why, and no blood is spent.
    pace(walk, 0.4f);
    const int blood = c.current("BloodPool");
    CHECK(sim::activate_discipline(c, "Obfuscate", 1) == sim::Activation::Silent);
    pace(walk, 0.1f);
    CHECK(c.current("Active_Obfuscate") == 0);
    CHECK(c.current("BloodPool") == blood);
    CHECK(has(lines(), "Level One Obfuscate Failed: Walking"));
    CHECK(world.perception().take_cover_broken());
    // Nor within the reset delay of that (2.5 s), though standing still.
    pace({}, 1.0f);
    CHECK(sim::activate_discipline(c, "Obfuscate", 1) == sim::Activation::Silent);
    pace({}, 2.0f);
    world.take_infobars();
    REQUIRE(sim::activate_discipline(c, "Obfuscate", 1) == sim::Activation::Activated);
    // Standing still: hidden, the timer paused.
    for (int i = 0; i < 30; ++i) {
        session.advance(1.0 / 30.0);
    }
    CHECK(world.perception().obfuscated(world));
    // The power's loop (stats.txt's Snd_MaintainUI) is heard while the cover
    // holds, once, and not while it is broken.
    const auto loops = [&] {
        return std::count_if(world.sounds().begin(), world.sounds().end(), [](const auto& s) {
            return s.second.loop && formats::normalize_game_path(s.second.path).find("obfuscate/maintain") != std::string::npos;
        });
    };
    CHECK(loops() == 1);
    const auto still = lines();
    CHECK(std::find(still.begin(), still.end(), "Lurking: Obfuscate Timer Paused") != still.end());
    // Walking: broken at once, the line on the HUD (Obfuscate_Failed_Walking),
    // and the timer running.
    pace(walk, 0.5f, 180);
    CHECK_FALSE(world.perception().obfuscated(world));
    CHECK(loops() == 0);
    const auto said = lines();
    CHECK(has(said, "Level One Obfuscate Failed: Walking"));
    CHECK(has(said, "Obfuscate Timer Running"));
    // It stays broken while the walk goes on, and is back the moment the
    // player has stopped: the reset delay ran from when it broke.
    pace(walk, 2.5f, 180, 3.0f);
    CHECK_FALSE(world.perception().obfuscated(world));
    pace({}, 1.0f);
    CHECK(world.perception().obfuscated(world));
    CHECK(world.perception().take_cover_regained());
    CHECK(loops() == 1);
    // Broken for a moment only, it is back when the delay has passed.
    world.perception().note_player_action(sim::kObfuscateUsing);
    pace({}, 1.0f);
    CHECK_FALSE(world.perception().obfuscated(world));
    pace({}, 2.0f);
    CHECK(world.perception().obfuscated(world));
    // A conversation is using (its dialogue partner, +0xfe8): broken while
    // it lasts, back the delay after.
    player.set_talking(true);
    pace({}, 1.0f);
    CHECK_FALSE(world.perception().obfuscated(world));
    pace({}, 3.0f);
    CHECK_FALSE(world.perception().obfuscated(world));
    player.set_talking(false);
    pace({}, 3.0f);
    CHECK(world.perception().obfuscated(world));
    // With the run key it runs from the first step, however slowly yet.
    sim::UserCommand run;
    run.forward = 1;
    lines();
    pace(run, 0.2f);
    CHECK(has(lines(), "Level One Obfuscate Failed: Running"));

    // Level 3: a stealth kill keeps the cover; any other attack breaks it,
    // landed or not.
    sim::end_discipline(c, "Obfuscate");
    c.set("Obfuscate", 3);
    c.set("BloodPool", c.current("BloodPool_Max"));
    pace({}, 3.0f);
    REQUIRE(sim::activate_discipline(c, "Obfuscate", 3) == sim::Activation::Activated);
    pace({}, 0.2f);
    world.perception().take_cover_broken();
    world.perception().note_player_action(sim::kObfuscateAttacking);
    world.perception().note_stealth_kill();
    pace({}, 0.1f);
    CHECK(world.perception().obfuscated(world));
    world.perception().note_player_action(sim::kObfuscateAttacking);
    pace({}, 0.1f);
    CHECK_FALSE(world.perception().obfuscated(world));
    const auto struck = world.perception().take_cover_broken();
    REQUIRE(struck);
    CHECK(struck->reason == sim::kObfuscateAttackingNotStealth);

    // Level 5: a conversation breaks it all the same (OpenBL's); as in the
    // original, with the rule off, it does not.
    sim::end_discipline(c, "Obfuscate");
    pace({}, 3.0f);
    CHECK(loops() == 0);
    c.set("Obfuscate", 5);
    c.set("BloodPool", c.current("BloodPool_Max"));
    REQUIRE(sim::activate_discipline(c, "Obfuscate", 5) == sim::Activation::Activated);
    pace({}, 0.2f);
    REQUIRE(world.perception().obfuscated(world));
    world.perception().talking_breaks_cover = false;
    player.set_talking(true);
    pace({}, 0.2f);
    CHECK(world.perception().obfuscated(world));
    world.perception().talking_breaks_cover = true;
    lines();
    pace({}, 0.2f);
    CHECK_FALSE(world.perception().obfuscated(world));
    CHECK(loops() == 0);
    const auto talked = lines();
    CHECK(std::any_of(talked.begin(), talked.end(),
                      [](const std::string& l) { return l.starts_with("Level Five Obfuscate Failed: "); }));
    player.set_talking(false);
    pace({}, 3.0f);
    CHECK(world.perception().obfuscated(world));
    CHECK(loops() == 1);
}

TEST_CASE("Perception integration: an NPC's eyes are its model's, or three quarters up its hull") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    sim::World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    world.spawn_player();
    world.advance(0.1);
    const auto ids = world.find_by_name("thug_outback");
    REQUIRE(ids.size() == 1);
    const sim::Entity& thug = *world.entity(ids[0]);
    // The header's eye position (SetDefaultEyeOffset, 0x10274ca0), added
    // where it stands.
    const std::string model = formats::normalize_game_path(thug.value("model"));
    const auto mdl = formats::parse_mdl(*fs.read(model));
    REQUIRE(mdl.eye_position[2] > 60.0f);
    const formats::Vec3 at = thug.position(), eye = sim::npc_eye(world, thug);
    MESSAGE(model << ": eyes " << mdl.eye_position[2] << " up");
    for (int k = 0; k < 3; ++k) {
        CHECK(eye[k] == doctest::Approx(at[k] + mdl.eye_position[k]));
    }
    // A model with none (zero): three quarters of the way up its class's hull.
    CHECK_FALSE(world.model_eye("models/character/monster/tzimisce/creation3/tzim3.mdl"));
    CHECK_FALSE(world.model_eye("models/no/such.mdl"));
    CHECK(world.model_eye("models/character/monster/tzimisce/creation1/creation1_full.mdl")->at(2) ==
          doctest::Approx(100.0f));
    CHECK(world.model_eye("models/character/monster/tzimisce/creation2/creation2_full.mdl")->at(2) ==
          doctest::Approx(65.0f).epsilon(0.01));
}

TEST_CASE("Perception integration: an ambient_generic's sound_event is a noise NPCs hear, from its owner, while it lasts") {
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
    world.set_files(&fs);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.5);
    const auto heard = [&](sim::EntityId id) {
        const sim::Awareness* a = world.perception().awareness(id);
        return a ? a->heard_at : -1.0;
    };
    // The NPCs within force_noise's 1200 units (sound_event 2, WORLD; level
    // 3; owner !Player), not occluded.
    const auto noise = world.find_by_name("force_noise");
    REQUIRE(noise.size() == 1);
    const formats::Vec3 at = world.entity(noise[0])->position();
    std::vector<sim::EntityId> near;
    for (sim::EntityId id = 0; id < static_cast<sim::EntityId>(world.entity_count()); ++id) {
        const sim::Entity* e = world.entity(id);
        if (e && !e->removed() && !e->hidden() && dynamic_cast<const sim::Npc*>(e) && world.character(id) &&
            !sim::dead(*world.character(id))) {
            const formats::Vec3 p = e->position();
            if (std::hypot(p[0] - at[0], p[1] - at[1]) < 900.0f) {
                near.push_back(id);
            }
        }
    }
    REQUIRE_FALSE(near.empty());
    // An owner-less PLAYER noise (fakesnd_conversation_1) is refused.
    const double before = world.time();
    world.fire_input(world.find_by_name("fakesnd_conversation_1").at(0), "PlaySound", {}, sim::kNoEntity,
                     sim::kNoEntity);
    world.advance(0.3);
    for (const sim::EntityId id : near) {
        CHECK(heard(id) < before);
    }
    // What each tells the map as it listens (CAI_BaseNPC::OnListened,
    // vampire.dll 0x1026a6be): one output for each kind of noise heard.
    std::map<std::string, int> told;
    world.set_trace([&](const sim::TraceEntry& t) {
        if (t.target.starts_with("probe_")) {
            ++told[std::string(t.target.substr(6))];
        }
    });
    for (const sim::EntityId id : near) {
        for (const char* output : {"OnHearWorld", "OnHearPlayer", "OnHearCombat"}) {
            world.fire_input(id, "AddOutput", std::string(output) + " probe_" + output + ":Trigger::0:-1", sim::kNoEntity,
                             sim::kNoEntity);
        }
    }
    const double fired = world.time();
    world.fire_input(noise[0], "PlaySound", {}, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.3);
    int heard_it = 0;
    for (const sim::EntityId id : near) {
        const sim::Awareness* a = world.perception().awareness(id);
        if (a && a->heard_at >= fired) {
            ++heard_it;
            CHECK(a->heard_class == sim::NoiseClass::World);
            CHECK(a->heard_owner == player.id());
            CHECK(a->heard_player_at >= fired);
        }
    }
    MESSAGE(heard_it << " of " << near.size() << " NPCs heard it");
    REQUIRE(heard_it > 0);
    world.advance(0.05); // (An output fired in a step runs in the next.)
    CHECK(told["OnHearWorld"] >= heard_it);
    CHECK(told["OnHearCombat"] == 0);
    // null.wav lasts less than a second: the noise is heard for 1 s.
    world.advance(0.5);
    int still = 0;
    for (const sim::EntityId id : near) {
        still += heard(id) >= fired + 0.6 ? 1 : 0;
    }
    CHECK(still > 0);
    world.advance(0.7);
    const double later = world.time();
    world.advance(0.3);
    for (const sim::EntityId id : near) {
        CHECK(heard(id) < later);
    }
    // A fight's noise is the third output's.
    const int world_noises = told["OnHearWorld"];
    world.perception().insert_noise(world, sim::NoiseClass::Combat, at, 1200.0f, 0.2, false, player.id());
    world.advance(0.3);
    world.advance(0.05);
    CHECK(told["OnHearCombat"] > 0);
    CHECK(told["OnHearWorld"] == world_noises);
}

TEST_CASE("Perception integration: a swing that breaks Obfuscate's cover is a stealth attack, its bonus by the level") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Malkavian", false, [](std::string_view) {}, {}});
    session.start("sp_tutorial_1");
    session.advance(0.5);
    sim::World& world = session.world();
    sim::Player& player = *world.player();
    sim::Character& c = *player.character();
    // rules.txt's Obf_StealthAtk_Bonus_Percent1..5: 0, 0, 150, 200, 300.
    // A 0 is no change (OpenBL's: the original's blow would do nothing).
    const sim::HealthRules& rules = c.rules().health;
    CHECK(sim::stealth_attack_scale(rules, 1) == doctest::Approx(1.0f));
    CHECK(sim::stealth_attack_scale(rules, 2) == doctest::Approx(1.0f));
    CHECK(sim::stealth_attack_scale(rules, 3) == doctest::Approx(1.5f));
    CHECK(sim::stealth_attack_scale(rules, 4) == doctest::Approx(2.0f));
    CHECK(sim::stealth_attack_scale(rules, 5) == doctest::Approx(3.0f));
    CHECK(sim::stealth_attack_scale(rules, 0) == doctest::Approx(1.0f));
    c.set("Obfuscate", 3);
    c.set("BloodPool", c.current("BloodPool_Max"));
    REQUIRE(player.teleport(world, {-807, 737, -40}));
    world.update_touches();
    session.advance(3.0);
    REQUIRE(sim::activate_discipline(c, "Obfuscate", 3) == sim::Activation::Activated);
    session.advance(0.5);
    REQUIRE(world.perception().obfuscated(world));
    sim::Perception& senses = world.perception();
    CHECK_FALSE(senses.take_stealth_attack());
    // A swing (an attack that is no stealth kill) breaks level 3: the swing
    // is a stealth attack for as long as it goes on.
    senses.note_player_action(sim::kObfuscateAttacking);
    session.advance(1.0 / 60.0);
    CHECK_FALSE(senses.obfuscated(world));
    senses.note_player_action(sim::kObfuscateAttacking);
    session.advance(1.0 / 60.0);
    CHECK(senses.take_stealth_attack());
    CHECK_FALSE(senses.take_stealth_attack()); // One blow takes it.
    // Broken already, another swing is none; nor is the first one once it
    // has ended before a blow landed.
    senses.note_player_action(sim::kObfuscateAttacking);
    session.advance(1.0 / 60.0);
    CHECK_FALSE(senses.take_stealth_attack());
    session.advance(3.5);
    REQUIRE(senses.obfuscated(world));
    senses.note_player_action(sim::kObfuscateAttacking);
    session.advance(1.0 / 60.0);
    session.advance(1.0 / 60.0); // The swing over.
    CHECK_FALSE(senses.take_stealth_attack());
}
