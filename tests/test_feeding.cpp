#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/feed_animation.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/player_body.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <random>

using namespace openbl;

TEST_CASE("Feeding integration: a citizen drained, pulses as vampire.dll times them") {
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
    sim::Character& me = *player.character();
    std::mt19937 rng(7);

    // A victim: the first NPC that can be fed on.
    sim::EntityId victim = sim::kNoEntity;
    me.set("BloodPool", me.current("BloodPool_Max"));
    for (sim::EntityId id = 0; id < w.entity_count() && victim == sim::kNoEntity; ++id) {
        const sim::Entity* e = w.entity(id);
        if (!e || !sim::npc_character_class(e->classname()) || e->hidden() || !w.character(id)) {
            continue;
        }
        // Full, the player is refused as sated.
        const sim::FeedAttempt a = sim::attempt_feed(w, player, id, false, rng);
        if (a == sim::FeedAttempt::Sated) {
            victim = id;
        }
    }
    REQUIRE(victim != sim::kNoEntity);
    sim::Character& them = *w.character(victim);
    const int blood = them.current("BloodPool");
    MESSAGE(w.entity(victim)->value("model") << ", " << w.entity(victim)->value("stattemplate") << ": blood " << blood);
    REQUIRE(blood > 0);

    // Hungry and hurt: it begins.
    me.set("BloodPool", 1);
    me.set("Health", 40); // Damage taken.
    REQUIRE(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::Fed);
    CHECK(player.feeding() == victim);
    // The first pulse after (blood + 1) x 0.15 + 0.3 s.
    const double first = (blood + 1) * 0.15 + 0.3;
    w.advance(first - 0.05);
    CHECK(them.current("BloodPool") == blood);
    w.advance(0.1);
    CHECK(them.current("BloodPool") == blood - 1);
    CHECK(me.current("BloodPool") == 2);
    CHECK(me.current("Health") == 30); // Healed by a point's 10.
    // Its health falls with its blood.
    CHECK(them.current("Health") >= them.current("Max_Health") / blood);
    // Fed on until dry: dead, the feeding over.
    for (int i = 0; i < 200 && player.feeding() != sim::kNoEntity; ++i) {
        w.advance(0.1);
    }
    CHECK(player.feeding() == sim::kNoEntity);
    CHECK(sim::dead(them));
    CHECK(them.current("BloodPool") == 0);
    CHECK(me.current("BloodPool") == std::min(1 + blood, me.current("BloodPool_Max")));
    // A dead one is no victim.
    CHECK(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::NotFeedable);
}

TEST_CASE("Feeding integration: the embrace from behind, its phases and release") {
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
    sim::EntityId victim = w.find("pedestrian_male").front();
    // Behind it (it faces +x), touching.
    player.teleport(w, {-953.0f, -2267.35f, -106.0f});
    CHECK(sim::find_feed_victim(w, player, 15.0f, 0.0f) == victim);
    std::mt19937 rng(1);
    player.character()->set("BloodPool", 1);
    REQUIRE(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::Fed);
    game::NpcActions actions(gfs);
    game::FeedAnimation feed(actions);
    const std::string body = game::player_body_model(*w.rules(), *player.character());
    MESSAGE("body " << body);
    REQUIRE(feed.start(w, actions, player, body, victim, 0.0f));
    // Turned to it, on one origin, the victim facing away.
    CHECK(feed.yaw() == doctest::Approx(0.0f).epsilon(0.01));
    CHECK(std::abs(player.feet()[0] - w.entity(victim)->position()[0]) < 1.0f);
    CHECK(w.entity(victim)->yaw() == doctest::Approx(0.0f).epsilon(0.01));
    // Engage, bite, the feed loop: from behind, a man on a man.
    std::vector<std::string> phases;
    for (float t = 0.0f; t < 3.0f; t += 0.05f) {
        const auto b = feed.update(w, actions, true, t);
        REQUIRE(b);
        if (phases.empty() || phases.back() != b->sequence) {
            phases.push_back(b->sequence);
        }
    }
    REQUIRE(phases.size() >= 3);
    CHECK(phases[0] == "feeding_attacker_tallvictim_back_engage");
    CHECK(phases[1] == "feeding_attacker_tallvictim_back_bite");
    CHECK(phases[2] == "feeding_attacker_tallvictim_back_feed_loop");
    // Let go: the loop's round ends first (61 frames at 30 fps), then the
    // feed release, then it is over, the victim alive.
    player.stop_feeding(w);
    std::optional<game::FeedAnimation::Body> b = feed.update(w, actions, false, 3.0f);
    REQUIRE(b);
    CHECK(b->sequence == "feeding_attacker_tallvictim_back_feed_loop");
    float released = -1;
    for (float t = 3.0f; t < 10.0f && b; t += 0.05f) {
        b = feed.update(w, actions, false, t);
        if (b && released < 0 && b->sequence == "feeding_attacker_tallvictim_back_feed_release") {
            released = t;
        }
    }
    CHECK(released > 3.0f);
    CHECK(released < 3.0f + 61.0f / 30.0f + 0.1f);
    CHECK_FALSE(feed.active());
    CHECK(feed.take_drained() == sim::kNoEntity);
    CHECK_FALSE(sim::dead(*w.character(victim)));
}

TEST_CASE("The feeding camera, as client.dll's camfeed_ ConVars move it") {
    const formats::Vec3 eye{0, 0, 64};
    // At the start: at the eyes, level, the player's yaw.
    game::CameraView v = game::feeding_view(eye, 30.0f, 0.0f);
    CHECK(v.position[2] == doctest::Approx(64.0f));
    CHECK(v.pitch == doctest::Approx(0.0f));
    CHECK(v.yaw == doctest::Approx(30.0f));
    // After 2 s: turned 100 degrees, looking 80 (1 - 2^-0.7) = 30.7 degrees
    // down from 50 sqrt(2) = 70.7 units back along the view.
    v = game::feeding_view(eye, 30.0f, 2.0f);
    CHECK(v.yaw == doctest::Approx(130.0f));
    CHECK(v.pitch == doctest::Approx(-30.75f).epsilon(0.01));
    const float dx = v.position[0] - eye[0], dy = v.position[1] - eye[1], dz = v.position[2] - eye[2];
    CHECK(std::sqrt(dx * dx + dy * dy + dz * dz) == doctest::Approx(70.71f).epsilon(0.01));
    CHECK(dz > 0.0f); // Above the eyes, looking down at them.
    // Later the pitch stops at camfeed_pitch_max.
    CHECK(game::feeding_view(eye, 0.0f, 20.0f).pitch == doctest::Approx(-60.0f));
}

TEST_CASE("The death camera: the feeding camera's angles, drawn back camdead_forward_base x t") {
    const formats::Vec3 eye{0, 0, 64};
    for (const float t : {0.0f, 2.0f, 6.0f}) {
        const game::CameraView feed = game::feeding_view(eye, 30.0f, t), dead = game::death_view(eye, 30.0f, t);
        CHECK(dead.yaw == doctest::Approx(feed.yaw));
        CHECK(dead.pitch == doctest::Approx(feed.pitch));
        const float dx = dead.position[0] - eye[0], dy = dead.position[1] - eye[1], dz = dead.position[2] - eye[2];
        CHECK(std::sqrt(dx * dx + dy * dy + dz * dz) == doctest::Approx(50.0f * t).epsilon(0.001));
    }
}

TEST_CASE("The feeding camera eases in and out as the client's views do") {
    const formats::Vec3 eye{0, 0, 64};
    game::CameraView behind; // 100 units behind the eyes, looking along +x.
    behind.position = {-100, 0, 64};
    behind.yaw = 0;
    game::CameraView side; // 100 units to the left (+y), looking along -y.
    side.position = {0, 100, 64};
    side.yaw = -90;
    // The ends.
    game::CameraView v = game::blend_views(eye, behind, side, 0.0f);
    CHECK(v.position[0] == doctest::Approx(-100.0f));
    v = game::blend_views(eye, behind, side, 1.0f);
    CHECK(v.position[1] == doctest::Approx(100.0f));
    // Halfway (smoothstep 0.5): turned 45 degrees round the eyes, at the
    // same distance (not cut across), the yaw the short way.
    v = game::blend_views(eye, behind, side, 0.5f);
    CHECK(std::hypot(v.position[0], v.position[1]) == doctest::Approx(100.0f));
    CHECK(v.position[0] == doctest::Approx(-70.71f).epsilon(0.01));
    CHECK(v.position[1] == doctest::Approx(70.71f).epsilon(0.01));
    CHECK(v.yaw == doctest::Approx(-45.0f));
    // A quarter of the way in: smoothstep 0.156.
    v = game::blend_views(eye, behind, side, 0.25f);
    CHECK(std::atan2(v.position[1], -v.position[0]) * 57.2958f == doctest::Approx(0.15625f * 90.0f).epsilon(0.01));
}

TEST_CASE("Feeding integration: let go during the grab, a plain release") {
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
    player.teleport(w, {-953.0f, -2267.35f, -106.0f});
    std::mt19937 rng(1);
    player.character()->set("BloodPool", 1);
    REQUIRE(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::Fed);
    game::NpcActions actions(gfs);
    game::FeedAnimation feed(actions);
    REQUIRE(feed.start(w, actions, player, game::player_body_model(*w.rules(), *player.character()), victim, 0.0f));
    player.stop_feeding(w);
    std::vector<std::string> phases;
    for (float t = 0.0f; t < 6.0f; t += 0.05f) {
        const auto b = feed.update(w, actions, false, t);
        if (!b) {
            break;
        }
        if (phases.empty() || phases.back() != b->sequence) {
            phases.push_back(b->sequence);
        }
    }
    REQUIRE(phases.size() == 2);
    CHECK(phases[0] == "feeding_attacker_tallvictim_back_engage");
    CHECK(phases[1] == "feeding_attacker_tallvictim_back_release");
    CHECK_FALSE(feed.active());
}
