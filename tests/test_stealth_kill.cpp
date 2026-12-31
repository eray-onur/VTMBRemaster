#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/player_body.hpp"
#include "openbl/game/session.hpp"
#include "openbl/game/stealth_kill.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/stealth_kill.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace openbl;

TEST_CASE("Stealth kill rules: the deaf arc by Sneaking, the depth by hearing") {
    const formats::KvDocument doc = formats::parse_keyvalues(R"(
StealthKillRules
{
	DeafZoneArc
	{
		"1"	"25"
		"2"	"36"
		"3"	"46"
	}
	StatInfo
	{
		"StealthFeatMin"	"1"
		"StealthFeatMax"	"10"
		"HearingScalarMin"	"0.0"
		"HearingScalarMax"	"2.5"
		"StealthKillDistMax"	"95"
	}
}
)");
    const formats::StealthKillRules rules = formats::parse_stealth_kill_rules(doc);
    REQUIRE(rules.deaf_arc.size() == 3);
    CHECK(rules.dist_max == 95.0f);
    CHECK(rules.hearing_max == 2.5f);
    // Feat 1 on; a short table's last entry serves the rest, and feat 0 the first.
    CHECK(sim::deaf_arc_degrees(rules, 1) == 25.0f);
    CHECK(sim::deaf_arc_degrees(rules, 3) == 46.0f);
    CHECK(sim::deaf_arc_degrees(rules, 10) == 46.0f);
    CHECK(sim::deaf_arc_degrees(rules, 0) == 25.0f);

    // A victim at the origin facing +x: behind it is -x. At Sneaking 1 the
    // arc is 25 degrees in all (12.5 each side).
    const formats::Vec3 victim{0, 0, 0};
    const auto behind_at = [&](float degrees) {
        const float r = degrees * 3.14159265f / 180.0f;
        return formats::Vec3{-50.0f * std::cos(r), 50.0f * std::sin(r), 0};
    };
    CHECK(sim::in_deaf_arc(rules, 1, behind_at(0), victim, 0));
    CHECK(sim::in_deaf_arc(rules, 1, behind_at(12), victim, 0));
    CHECK_FALSE(sim::in_deaf_arc(rules, 1, behind_at(13), victim, 0));
    CHECK(sim::in_deaf_arc(rules, 3, behind_at(22), victim, 0));
    CHECK_FALSE(sim::in_deaf_arc(rules, 3, behind_at(24), victim, 0));
    CHECK_FALSE(sim::in_deaf_arc(rules, 3, {50, 0, 0}, victim, 0)); // In front.
    // The victim turned to face -y: behind it is +y.
    CHECK(sim::in_deaf_arc(rules, 1, {0, 50, 0}, victim, -90));
    CHECK_FALSE(sim::in_deaf_arc(rules, 1, {0, -50, 0}, victim, -90));

    // ComputeMinDepth: a deaf NPC leaves the whole 95; an average ear (1.0)
    // 95 - 95 / 2.5 = 57; the keenest none.
    CHECK(sim::deaf_zone_depth(rules, 0.0f) == doctest::Approx(95.0f));
    CHECK(sim::deaf_zone_depth(rules, 1.0f) == doctest::Approx(57.0f));
    CHECK(sim::deaf_zone_depth(rules, 2.5f) == doctest::Approx(0.0f));
    CHECK(sim::deaf_zone_depth(rules, 9.0f) == doctest::Approx(0.0f));
    CHECK(sim::in_deaf_zone(rules, 1, 1.0f, behind_at(0), victim, 0));
    CHECK_FALSE(sim::in_deaf_zone(rules, 1, 1.0f, {-60, 0, 0}, victim, 0));
    CHECK(sim::in_deaf_zone(rules, 1, 0.0f, {-90, 0, 0}, victim, 0));
}

TEST_CASE("Stealth kill integration: the victim found, the move, the kill") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    const sim::EntityId victim = w.find("pedestrian_male").front();
    CHECK(w.rules()->stealth_kill.dist_max == 95.0f);
    CHECK(w.rules()->stealth_kill.deaf_arc.size() == 10);
    // Behind it (it faces +x), 40 units off, standing.
    const formats::Vec3 at = w.entity(victim)->position();
    REQUIRE(player.teleport(w, {at[0] - 40.0f, at[1], at[2]}));
    CHECK(sim::find_stealth_victim(w, player, 0.0f, true).refusal == sim::StealthKillRefusal::NotSneaking);
    // Crouched: a few commands get it down.
    sim::UserCommand cmd;
    cmd.crouch = true;
    for (int i = 0; i < 10; ++i) {
        player.move(w, cmd, 0.05f);
    }
    REQUIRE(player.crouched());
    CHECK(sim::find_stealth_victim(w, player, 0.0f, false).refusal == sim::StealthKillRefusal::NoWeapon);
    // Looking away from it: nothing in reach.
    CHECK(sim::find_stealth_victim(w, player, 180.0f, true).refusal == sim::StealthKillRefusal::NoVictim);
    sim::StealthKillTarget found = sim::find_stealth_victim(w, player, 0.0f, true);
    CHECK(found.victim == victim);
    CHECK(found.refusal == sim::StealthKillRefusal::None);
    // In a conversation: not now.
    found = sim::find_stealth_victim(w, player, 0.0f, true, [&](sim::EntityId id) { return id == victim; });
    CHECK(found.refusal == sim::StealthKillRefusal::Aware);
    // Alerted, but neither seeing nor hearing the player: it can be killed
    // (debug_allow_non_idle_auto_sk, 1).
    w.perception().set_alert(victim, true);
    CHECK(sim::find_stealth_victim(w, player, 0.0f, true).refusal == sim::StealthKillRefusal::None);
    w.perception().set_alert(victim, false);
    // As far as StealthKillDistMax, and no farther.
    REQUIRE(player.teleport(w, {at[0] - 90.0f, at[1], at[2]}));
    CHECK(sim::find_stealth_victim(w, player, 0.0f, true).refusal == sim::StealthKillRefusal::None);
    // A step it hears stops the player only until its next think: a tenth
    // of a second, not a second.
    w.perception().make_noise(w, sim::NoiseType::PlayerFootstepWalk, {at[0] + 20.0f, at[1], at[2]}, player.id());
    w.advance(0.1);
    REQUIRE(w.perception().awareness(victim));
    if (w.perception().awareness(victim)->heard_player_at == w.time()) {
        CHECK(sim::find_stealth_victim(w, player, 0.0f, true).refusal == sim::StealthKillRefusal::Aware);
    }
    w.advance(0.1);
    w.advance(0.1);
    REQUIRE(player.teleport(w, {at[0] - 90.0f, at[1], at[2]}));
    w.entity(victim)->place(w, at, 0.0f);
    CHECK(sim::find_stealth_victim(w, player, 0.0f, true).refusal == sim::StealthKillRefusal::None);
    // In front of it (facing it): outside the deaf arc.
    REQUIRE(player.teleport(w, {at[0] + 40.0f, at[1], at[2]}));
    found = sim::find_stealth_victim(w, player, 180.0f, true);
    CHECK(found.victim == victim);
    CHECK(found.refusal == sim::StealthKillRefusal::NotBehind);
    // Oblivious (held by a power or a script): from in front too.
    auto& npc = dynamic_cast<sim::Npc&>(*w.entity(victim));
    npc.make_oblivious(w);
    CHECK(sim::find_stealth_victim(w, player, 180.0f, true).refusal == sim::StealthKillRefusal::None);
    npc.make_not_oblivious(w);
    CHECK(sim::find_stealth_victim(w, player, 180.0f, true).refusal ==
          sim::StealthKillRefusal::NotBehind);

    // Back behind it: the move. The player (a man, fists) and the victim (a
    // man) play the tall sides of the fists' pair, on one origin.
    REQUIRE(player.teleport(w, {at[0] - 40.0f, at[1], at[2]}));
    game::NpcActions actions(gfs);
    game::StealthKillAnimation kill(actions);
    const std::string body = game::player_body_model(*w.rules(), *player.character());
    player.set_velocity({200.0f, 0.0f, 0.0f}); // At a run: the move holds it where it is put.
    REQUIRE(kill.start(w, actions, player, body, victim, "FISTS", 0.0f));
    CHECK(kill.active());
    CHECK(player.velocity()[0] == 0.0f);
    CHECK(kill.attacker_sequence() == "stealth_success_attacker_tallvictim");
    CHECK(kill.victim_sequence() == "stealth_success_victim_tallattacker");
    CHECK(kill.yaw() == doctest::Approx(0.0f).epsilon(0.01));
    CHECK(std::abs(player.feet()[0] - w.entity(victim)->position()[0]) < 1.0f);
    CHECK(w.entity(victim)->yaw() == doctest::Approx(0.0f).epsilon(0.01));
    // The fists' move: 91 frames at 30 fps; the camera shot from its event
    // 4050 (frame 13) to 4051 (frame 80); the victim playing its side,
    // alive until the move ends, then given over to be killed.
    CHECK_FALSE(kill.shot(0.1f));
    CHECK(kill.shot(1.0f));
    CHECK_FALSE(kill.shot(2.9f));
    const game::NpcActions::Playing* theirs = actions.playing(victim);
    REQUIRE(theirs);
    CHECK(theirs->sequence == "stealth_success_victim_tallattacker");
    CHECK(theirs->activity == "ACT_SNEAKATTACK_SUCCESS_VICTIM_TALLATTACKER_FISTS");
    auto b = kill.update(w, 1.0f);
    REQUIRE(b);
    CHECK(b->sequence == "ACT_SNEAKATTACK_SUCCESS_ATTACKER_TALLVICTIM_FISTS");
    CHECK(kill.take_killed() == sim::kNoEntity);
    CHECK_FALSE(sim::dead(*w.character(victim)));
    b = kill.update(w, 3.1f);
    CHECK_FALSE(b);
    CHECK_FALSE(kill.active());
    CHECK(kill.take_killed() == victim);
    CHECK(kill.take_killed() == sim::kNoEntity);
}

TEST_CASE("Stealth kill integration: the player dead before the blow lands, the victim lives; after it, they die together") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    struct Case {
        const char* weapon;
        float before, after; // Seconds in, either side of the blow.
    };
    // The knife's blood at 0.62 of 101 frames, 2.07 s; the fists have none:
    // halfway through 91 frames, 1.5 s.
    for (const Case& c : {Case{"KNIFE", 1.9f, 2.2f}, Case{"FISTS", 1.4f, 1.6f}}) {
        for (const bool landed : {false, true}) {
            CAPTURE(c.weapon);
            CAPTURE(landed);
            game::Session session(gfs, {});
            session.start("sm_hub_1");
            sim::World& w = session.world();
            sim::Player& player = *w.player();
            const sim::EntityId victim = w.find("pedestrian_male").front();
            const formats::Vec3 at = w.entity(victim)->position();
            REQUIRE(player.teleport(w, {at[0] - 40.0f, at[1], at[2]}));
            game::NpcActions actions(gfs);
            game::StealthKillAnimation kill(actions);
            const std::string body = game::player_body_model(*w.rules(), *player.character());
            REQUIRE(kill.start(w, actions, player, body, victim, c.weapon, 0.0f));
            CHECK(player.stealth_victim() == victim);
            const float time = landed ? c.after : c.before;
            CHECK(kill.landed(time) == landed);
            CHECK(kill.update(w, time)); // Alive, it goes on.
            sim::take_damage(*player.character(), 1000.0f, 0);
            REQUIRE(player.dead());
            CHECK_FALSE(kill.update(w, time));
            CHECK_FALSE(kill.active());
            CHECK(player.stealth_victim() == sim::kNoEntity);
            CHECK(kill.take_killed() == (landed ? victim : sim::kNoEntity));
            if (!landed) {
                CHECK_FALSE(actions.playing(victim));
                const formats::Vec3 now = w.entity(victim)->position();
                CHECK(std::hypot(now[0] - at[0], now[1] - at[1]) < 1.0f);
            }
        }
    }
}

TEST_CASE("Stealth kill integration: NPCs do not hear the player sneaking in their deaf zone") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    const sim::EntityId victim = w.find("pedestrian_male").front();
    const formats::Vec3 at = w.entity(victim)->position();
    sim::UserCommand cmd;
    cmd.crouch = true;
    // A loud noise the player makes 30 units behind it: in the zone,
    // unheard while it sneaks; the same in front of it, heard.
    sim::Noise noise;
    noise.type = sim::NoiseType::PlayerFootstepWalk;
    noise.volume = 400;
    noise.owner = player.id();
    noise.player = true;
    noise.time = w.time();
    REQUIRE(player.teleport(w, {at[0] - 30.0f, at[1], at[2]}));
    for (int i = 0; i < 10; ++i) {
        player.move(w, cmd, 0.05f);
    }
    REQUIRE(player.crouched());
    noise.origin = player.feet();
    CHECK_FALSE(w.perception().hears(w, victim, noise));
    REQUIRE(player.teleport(w, {at[0] + 30.0f, at[1], at[2]}));
    noise.origin = player.feet();
    CHECK(w.perception().hears(w, victim, noise));
}

// The kill itself (CBasePlayer 0x10165d90): Event_Killed and Event_Dying,
// never TakeDamage. The tutorial's guard (guard_maker's guard_1) takes the
// failed path on OnDamaged and OnFoundPlayer (popup_50, "detected") and the
// way on on OnDeath (logic_on_stealth_dead), so a kill that hurt it would
// lock the player in the tutorial.
TEST_CASE("Stealth kill integration: the victim dies without being hurt") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& w = session.world();
    w.queue_input("guard_maker", "Spawn", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    w.advance(0.1);
    const auto guards = w.find("guard_1");
    REQUIRE(guards.size() == 1);
    const sim::EntityId guard = guards.front();
    (void)w.take_damage_events();
    std::vector<std::string> inputs;
    w.set_trace([&](const sim::TraceEntry& t) {
        if (!t.script) {
            inputs.push_back(std::string(t.target) + "," + std::string(t.input));
        }
    });
    REQUIRE(w.kill_npc(guard, w.player()->id()));
    CHECK(sim::dead(*w.character(guard)));
    CHECK_FALSE(w.kill_npc(guard, w.player()->id())); // Dead already.
    CHECK(w.take_damage_events().empty());
    w.advance(1.0);
    const auto has = [&](std::string_view s) { return std::find(inputs.begin(), inputs.end(), s) != inputs.end(); };
    CHECK(has("logic_on_stealth_dead,Trigger"));
    CHECK_FALSE(has("logic_on_stealth_dead,Disable"));
    CHECK_FALSE(has("popup_50,OpenWindow"));
    w.set_trace({});
}
