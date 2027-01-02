#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/discipline_victims.hpp"
#include "openbl/game/feed_animation.hpp"
#include "openbl/game/payphone_call.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/player_body.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/triggers.hpp"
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

    // A victim: the first NPC that can be fed on. Hungry and hurt, the
    // player begins.
    sim::EntityId victim = sim::kNoEntity;
    int blood = 0;
    me.set("BloodPool", 1);
    me.set("Health", 40); // Damage taken.
    const auto first_victim = [&](sim::EntityId not_this) {
        for (sim::EntityId id = 0; id < w.entity_count(); ++id) {
            const sim::Entity* e = w.entity(id);
            if (id == not_this || !e || !sim::npc_character_class(e->classname()) || e->hidden() || !w.character(id)) {
                continue;
            }
            const int had = w.character(id)->current("BloodPool");
            if (sim::attempt_feed(w, player, id, false, rng) == sim::FeedAttempt::Fed) {
                blood = had;
                return id;
            }
        }
        return sim::kNoEntity;
    };
    victim = first_victim(sim::kNoEntity);
    REQUIRE(victim != sim::kNoEntity);
    sim::Character& them = *w.character(victim);
    MESSAGE(w.entity(victim)->value("model") << ", " << w.entity(victim)->value("stattemplate") << ": blood " << blood);
    REQUIRE(blood > 0);
    CHECK(player.feeding() == victim);
    // Held only: nothing is drunk until the teeth are in.
    CHECK_FALSE(player.feed_bitten());
    CHECK(player.feed_interval() == 0.0f);
    w.advance(5.0);
    CHECK(them.current("BloodPool") == blood);
    CHECK(me.current("BloodPool") == 1);
    player.bite(w);
    CHECK(player.feed_bitten());
    // The first pulse after (blood + 1) x 0.15 + 0.3 s.
    const double first = (blood + 1) * 0.15 + 0.3;
    CHECK(player.feed_interval() == doctest::Approx(first));
    w.advance(first - 0.05);
    CHECK(them.current("BloodPool") == blood);
    w.advance(0.1);
    CHECK(them.current("BloodPool") == blood - 1);
    CHECK(me.current("BloodPool") == 2);
    CHECK(me.current("Health") == 30); // Healed by a point's 10.
    // Its health falls with its blood.
    CHECK(them.current("Health") >= them.current("Max_Health") / blood);
    // Fed on until dry: held on to, alive, no more drunk; dead as it is let go.
    for (int i = 0; i < 200 && !player.fed_dry(w); ++i) {
        w.advance(0.1);
    }
    CHECK(player.fed_dry(w));
    w.advance(1.0);
    CHECK(player.feeding() == victim);
    CHECK_FALSE(sim::dead(them));
    CHECK(them.current("BloodPool") == 0);
    player.stop_feeding(w);
    CHECK(player.feeding() == sim::kNoEntity);
    CHECK(sim::dead(them));
    CHECK(me.current("BloodPool") == std::min(1 + blood, 15)); // Up to the pool's Max, 15.
    // A dead one is no victim.
    CHECK(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::NotFeedable);
    // Full, the player still feeds (the original refuses nothing): the
    // victim loses its blood, the player's stays at 15.
    me.set("BloodPool", 15);
    const sim::EntityId second = first_victim(victim);
    REQUIRE(second != sim::kNoEntity);
    player.bite(w);
    for (int i = 0; i < 30 && w.character(second)->current("BloodPool") == blood; ++i) {
        w.advance(0.1);
    }
    CHECK(w.character(second)->current("BloodPool") == blood - 1);
    CHECK(me.current("BloodPool") == 15);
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
    // Behind it (it faces +x), touching, and at a run.
    player.teleport(w, {-953.0f, -2267.35f, -106.0f});
    CHECK(sim::find_feed_victim(w, player, 15.0f, 0.0f) == victim);
    // OpenBL's: looking steeply down at them too, where the sweep along the
    // view ends short of them.
    CHECK(sim::find_feed_victim(w, player, 45.0f, 0.0f) == victim);
    CHECK(sim::find_feed_victim(w, player, 70.0f, 0.0f) == victim);
    player.set_velocity({193.0f, 0.0f, 0.0f});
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
    // It stays there: neither the run that brought it, nor the Beast's, nor
    // the keys carry it past the one it holds.
    const formats::Vec3 put = player.feet();
    sim::UserCommand run;
    run.forward = 1.0f;
    run.driven = std::array<float, 2>{193.0f, 0.0f};
    for (int i = 0; i < 20; ++i) {
        player.move(w, run, 0.05f);
    }
    CHECK(std::hypot(player.feet()[0] - put[0], player.feet()[1] - put[1]) < 0.1f);
    // Engage, bite, the feed loop: from behind, a man on a man. The teeth
    // are in near the bite's end (event 4007), a second after the hold.
    std::vector<std::string> phases;
    float bitten = -1;
    for (float t = 0.0f; t < 3.0f; t += 0.05f) {
        const auto b = feed.update(w, actions, true, t);
        REQUIRE(b);
        if (player.feed_bitten() && bitten < 0) {
            bitten = t;
            CHECK(b->sequence == "feeding_attacker_tallvictim_back_bite");
        }
        if (phases.empty() || phases.back() != b->sequence) {
            phases.push_back(b->sequence);
        }
    }
    REQUIRE(phases.size() >= 3);
    CHECK(phases[0] == "feeding_attacker_tallvictim_back_engage");
    CHECK(phases[1] == "feeding_attacker_tallvictim_back_bite");
    CHECK(phases[2] == "feeding_attacker_tallvictim_back_feed_loop");
    MESSAGE("from behind, bitten at " << bitten << " s");
    CHECK(bitten > 0.9f);
    CHECK(bitten < 1.2f);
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
    CHECK_FALSE(sim::dead(*w.character(victim)));
}

TEST_CASE("Seduction integration: SeductiveFeed's embrace, face to face, no acts, the victim left standing") {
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
    player.character()->set("BloodPool", 1);
    const int criminal = w.acts().criminal_count, supernatural = w.acts().supernatural_count;
    // A conversation's last reply: pc.SeductiveFeed(npc). The player feeds,
    // the seductive way; no second embrace meanwhile.
    session.scripts().set_entity("npc", victim);
    session.scripts().set_entity("pc", player.id());
    REQUIRE(session.scripts().exec("pc.SeductiveFeed(npc)"));
    REQUIRE(player.feeding() == victim);
    CHECK(player.feeding_seductively());
    CHECK(sim::seductive_feed(w, player, victim) == sim::FeedAttempt::NotFeedable);
    // The embrace (ACT_SEDUCTIVE_...): face to face, the models having no
    // other side; the grab, then the loop while the player feeds. The teeth
    // are in at the grab's event 4007 (0.95 of its 166 frames), 5.2 s in: no
    // blood before that, and none in the first pulse's time after it.
    const int blood = w.character(victim)->current("BloodPool");
    game::NpcActions actions(gfs);
    game::FeedAnimation feed(actions);
    const std::string body = game::player_body_model(*w.rules(), *player.character());
    REQUIRE(feed.start(w, actions, player, body, victim, 0.0f, true));
    CHECK(feed.seductive());
    std::vector<std::string> phases;
    float t = 0.0f, bitten = -1, drank = -1;
    for (; t < 9.0f; t += 0.05f) {
        w.advance(0.05);
        const auto b = feed.update(w, actions, player.feeding() != sim::kNoEntity, t);
        REQUIRE(b);
        if (phases.empty() || phases.back() != b->sequence) {
            phases.push_back(b->sequence);
        }
        if (player.feed_bitten() && bitten < 0) {
            bitten = t;
            CHECK(b->sequence == "seductive_attacker_tallvictim_front_engage");
        }
        if (w.character(victim)->current("BloodPool") < blood && drank < 0) {
            drank = t;
        }
    }
    MESSAGE("bitten at " << bitten << " s, the first blood at " << drank << " s");
    CHECK(bitten > 5.1f);
    CHECK(bitten < 5.4f);
    CHECK(drank == doctest::Approx(bitten + static_cast<float>(blood + 1) * 0.15f + 0.3f).epsilon(0.03));
    REQUIRE(phases.size() == 2);
    CHECK(phases[0] == "seductive_attacker_tallvictim_front_engage");
    CHECK(phases[1] == "seductive_attacker_tallvictim_front_feed_loop");
    // Its pulses give blood and commit no acts.
    CHECK(player.character()->current("BloodPool") > 1);
    CHECK(w.acts().criminal_count == criminal);
    CHECK(w.acts().supernatural_count == supernatural);
    // Let go with blood left in the victim: the loop's round, then the
    // release to the mesmerized stance (release_standing); it lives.
    player.stop_feeding(w);
    std::string released;
    for (std::optional<game::FeedAnimation::Body> b = feed.update(w, actions, false, t); b && t < 20.0f; t += 0.05f) {
        b = feed.update(w, actions, false, t);
        if (b && b->sequence != "seductive_attacker_tallvictim_front_feed_loop") {
            released = b->sequence;
        }
    }
    CHECK(released == "seductive_attacker_tallvictim_front_release_standing");
    CHECK_FALSE(feed.active());
    CHECK_FALSE(sim::dead(*w.character(victim)));
}

TEST_CASE("Feeding integration: the one let go of stands dazed for half a minute to two and a half, or until hurt") {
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
    me.set("BloodPool", 1);
    std::mt19937 rng(5);
    player.teleport(w, {-953.0f, -2267.35f, -106.0f});
    const sim::EntityId victim = w.find("pedestrian_male").front();
    auto& npc = dynamic_cast<sim::Npc&>(*w.entity(victim));
    sim::Character& them = *w.character(victim);
    game::NpcActions actions(gfs);
    game::FeedAnimation feed(actions);
    game::NpcCombat combat(gfs);
    game::DisciplineVictims victims;
    victims.set_grappled([&](sim::EntityId id) { return feed.victim() == id; });
    const std::string body = game::player_body_model(*w.rules(), me);
    // What the program does each frame: those let go, then the chains.
    const auto step = [&](float t) {
        for (const sim::EntityId id : w.take_let_go()) {
            victims.let_go(w, combat, id);
        }
        for (const sim::World::DamageEvent& d : w.take_damage_events()) {
            victims.hurt(w, actions, d.victim);
        }
        victims.update(w, actions, combat, t);
    };
    const auto dazed = [&] {
        const auto* playing = actions.playing(victim);
        return playing && playing->activity == "ACT_DISPOSITION_MESMERIZED";
    };
    // A bite and a point of blood, then let go: held all through the
    // release, in its stance only once that is over.
    float t = 0.0f;
    const auto feed_and_let_go = [&](bool seductive) {
        const int blood = them.current("BloodPool");
        REQUIRE(blood > 1);
        if (seductive) {
            REQUIRE(sim::seductive_feed(w, player, victim) == sim::FeedAttempt::Fed);
        } else {
            REQUIRE(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::Fed);
        }
        REQUIRE(feed.start(w, actions, player, body, victim, t, seductive));
        bool early = false, unheld = false;
        for (int i = 0; i < 600 && feed.active(); ++i) {
            w.advance(0.05);
            t += 0.05f;
            if (player.feeding() != sim::kNoEntity && them.current("BloodPool") < blood) {
                player.stop_feeding(w);
                CHECK_FALSE(victims.held(victim)); // (The program asks the embrace till now.)
            }
            feed.update(w, actions, player.feeding() != sim::kNoEntity, t);
            step(t);
            early = early || (feed.active() && dazed());
            unheld = unheld || (player.feeding() == sim::kNoEntity && !victims.held(victim));
        }
        CHECK_FALSE(feed.active());
        CHECK_FALSE(early);
        CHECK_FALSE(unheld);
    };
    feed_and_let_go(false);
    CHECK(dazed());
    CHECK(npc.oblivious());
    const float began = t;
    for (; t < began + 200.0f && victims.held(victim); t += 0.1f) {
        step(t);
    }
    MESSAGE("dazed for " << t - began << " s");
    CHECK(t - began > 29.9f);
    CHECK(t - began < 150.3f);
    // Nothing after it: back to its idle, no disoriented end.
    CHECK_FALSE(npc.oblivious());
    CHECK(actions.playing(victim) == nullptr);

    // The seductive embrace ends the same way. A blow wakes it, one soaked
    // to nothing does not.
    feed_and_let_go(true);
    CHECK(dazed());
    w.hurt_npc(victim, 0.0f, 0, player.id());
    step(t += 1.0f);
    CHECK(victims.held(victim));
    w.hurt_npc(victim, 1.0f, 0, player.id());
    step(t += 1.0f);
    CHECK_FALSE(victims.held(victim));
    CHECK_FALSE(npc.oblivious());
    CHECK_FALSE(dazed());

    // A script's schedule in its place (ForceScheduleChange).
    w.note_let_go(victim);
    step(t += 1.0f);
    REQUIRE(victims.held(victim));
    victims.replaced(victim);
    step(t += 1.0f);
    CHECK_FALSE(victims.held(victim));
    CHECK_FALSE(npc.oblivious());

    // One that hates the player is not dazed: it goes on fighting.
    npc.set_value("player_reaction", "D_HT 5");
    REQUIRE(combat.hates_player(w, victim));
    REQUIRE(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::Fed);
    player.bite(w);
    player.stop_feeding(w);
    step(t += 1.0f);
    CHECK_FALSE(victims.held(victim));
    npc.set_value("player_reaction", "D_NU 0");

    // Let go before the teeth are in, it has nothing to be dazed by.
    REQUIRE(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::Fed);
    player.stop_feeding(w);
    step(t += 1.0f);
    CHECK_FALSE(victims.held(victim));

    // Drained to death, there is no one to daze.
    REQUIRE(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::Fed);
    player.bite(w);
    for (int i = 0; i < 400 && !player.fed_dry(w); ++i) {
        w.advance(0.1);
    }
    player.stop_feeding(w);
    CHECK(sim::dead(them));
    CHECK(w.take_let_go().empty());
}

TEST_CASE("The seduction camera, as client.dll's camseduct_ ConVars move it") {
    const formats::Vec3 eye{0, 0, 64};
    // At first: 40 units back along the level view, the player's yaw.
    game::CameraView v = game::seduction_view(eye, 30.0f, 0.0f);
    CHECK(v.yaw == doctest::Approx(30.0f));
    CHECK(v.pitch == doctest::Approx(0.0f));
    CHECK(v.position[2] == doctest::Approx(64.0f));
    CHECK(std::hypot(v.position[0], v.position[1]) == doctest::Approx(40.0f));
    // After 2 s: turned 58 x 2^1.2 = 133.2 degrees the other way, still level.
    v = game::seduction_view(eye, 30.0f, 2.0f);
    CHECK(v.yaw == doctest::Approx(30.0f - 58.0f * std::pow(2.0f, 1.2f)));
    CHECK(v.pitch == doctest::Approx(0.0f));
    // After 11 s: 30 degrees down, 40 x sqrt(4) = 80 units back; the pitch
    // stops at 60.
    v = game::seduction_view(eye, 0.0f, 11.0f);
    CHECK(v.pitch == doctest::Approx(-30.0f));
    const float dx = v.position[0] - eye[0], dy = v.position[1] - eye[1], dz = v.position[2] - eye[2];
    CHECK(std::sqrt(dx * dx + dy * dy + dz * dz) == doctest::Approx(80.0f));
    CHECK(game::seduction_view(eye, 0.0f, 30.0f).pitch == doctest::Approx(-60.0f));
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

TEST_CASE("The feeding and the death camera stay out of the walls, and do not jump") {
    // A low room, the pair in its corner.
    const formats::Vec3 lo{-45, -40, 0}, hi{300, 200, 112}, eye{0, 0, 64};
    const game::CameraTrace trace = [&](const formats::Vec3& from, const formats::Vec3& to, float r) {
        game::CameraHit hit;
        for (std::size_t k = 0; k < 3; ++k) {
            const float d = to[k] - from[k], edge = d > 0 ? hi[k] - r : lo[k] + r;
            if (std::abs(d) > 1e-4f) {
                hit.fraction = std::min(hit.fraction, std::max((edge - from[k]) / d, 0.0f));
            }
        }
        return hit;
    };
    for (const auto view : {game::feeding_view, game::seduction_view, game::death_view}) {
        for (float yaw = 0.0f; yaw < 360.0f; yaw += 45.0f) {
            CAPTURE(yaw);
            game::CircleRoom room;
            formats::Vec3 last = eye;
            float leap = 0.0f, out = 0.0f;
            bool inside = true;
            for (float t = 0.0f; t < 9.0f; t += 1.0f / 30.0f) {
                const game::CameraView v =
                    room.hold(eye, view(eye, yaw, t), [&](float s) { return view(eye, yaw, t + s).position; }, 1.0f / 30.0f, trace);
                for (std::size_t k = 0; k < 3; ++k) {
                    inside = inside && v.position[k] >= lo[k] + 5.9f && v.position[k] <= hi[k] - 5.9f;
                }
                const auto far = [](const formats::Vec3& a, const formats::Vec3& b) {
                    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
                };
                if (t > 0.1f) {
                    leap = std::max(leap, far(v.position, last));
                }
                last = v.position;
                out = std::max(out, far(v.position, eye));
            }
            CHECK(inside);
            CHECK(leap < 15.0f); // At 30 frames a second.
            CHECK(out > 39.0f);
        }
    }
    // With room all round it is the original's.
    game::CircleRoom room;
    const game::CameraTrace open = [](const formats::Vec3&, const formats::Vec3&, float) { return game::CameraHit{}; };
    for (const float t : {0.0f, 1.0f, 4.0f}) {
        const game::CameraView v = game::feeding_view(eye, 30.0f, t);
        const game::CameraView held =
            room.hold(eye, v, [&](float s) { return game::feeding_view(eye, 30.0f, t + s).position; }, 0.02f, open);
        CHECK(held.position == v.position);
    }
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

TEST_CASE("Feeding: the histories' bonus, gated by sex and tramps; the clans' rat flags") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    const sim::Rules rules = sim::Rules::load(gfs);
    // The clan's trait effects come with the character.
    const sim::Character nosferatu = sim::Character::from_template(rules, "Player_Nosferatu", 1);
    CHECK(nosferatu.fx("FX_Increased_Rat_Feed") == 1);
    CHECK(nosferatu.current("Appearance") <= 0);
    CHECK(sim::Character::from_template(rules, "Player_Ventrue", 1).fx("Fx_Cannot_Rat_Feed") == 1);
    const sim::Character tremere = sim::Character::from_template(rules, "Player_Tremere", 0);
    CHECK(tremere.fx("Fx_Cannot_Rat_Feed") == 0);

    sim::Character me = sim::Character::from_template(rules, "Player_Toreador", 1);
    sim::Character bum = sim::Character::from_template(rules, "Bum", 1);
    sim::Character woman = sim::Character::from_template(rules, "NPCGeneric", 0);
    const auto bum_template = formats::resolve_char_template(rules.templates, "Bum");
    const auto generic = formats::resolve_char_template(rules.templates, "NPCGeneric");
    bum.set("BloodPool", 5);
    woman.set("BloodPool", 5);
    // No history: nothing over the pulse's point.
    CHECK(sim::feed_bonus(me, bum, bum_template) == 0);
    CHECK(sim::feed_bonus(me, woman, generic) == 0);
    // Lowborn: "Damage 2" on BloodPool, for tramps only.
    me.add_effect("History (Lowborn)");
    CHECK(me.damage_mod("BloodPool") == 2);
    CHECK(sim::feed_bonus(me, bum, bum_template) == 2);
    CHECK(sim::feed_bonus(me, woman, generic) == 0);
    me.remove_effect("History (Lowborn)");
    // Perv: the other sex's gate over no bonus; OpenBL's point.
    me.add_effect("History (Perv)");
    CHECK(me.damage_mod("BloodPool") == 0);
    CHECK(sim::feed_bonus(me, woman, generic) == 1);
    CHECK(sim::feed_bonus(me, bum, bum_template) == 0); // A man on a man.
    me.remove_effect("History (Perv)");
    // Blunt Fangs: a penalty of 2, never past the victim's last point.
    me.add_effect("History (Blunt Fangs)");
    CHECK(sim::feed_bonus(me, woman, generic) == -2);
    woman.set("BloodPool", 2);
    CHECK(sim::feed_bonus(me, woman, generic) == -1);
    woman.set("BloodPool", 1);
    CHECK(sim::feed_bonus(me, woman, generic) == 0);
}

namespace {

// A rat put down `ahead` units from the player along `yaw`, spawned.
sim::EntityId make_rat(sim::World& w, const sim::Player& player, float yaw, float ahead) {
    const formats::Vec3 feet = player.feet();
    const float r = yaw * 3.14159265f / 180.0f;
    const std::string origin = std::to_string(feet[0] + std::cos(r) * ahead) + " " +
                               std::to_string(feet[1] + std::sin(r) * ahead) + " " + std::to_string(feet[2]);
    const sim::EntityId rat = w.create({{"classname", "npc_VRat"},
                                        {"origin", origin},
                                        {"angles", "0 0 0"},
                                        {"model", "models/character/monster/rat/rat.mdl"},
                                        {"stattemplate", "Rat"}});
    w.spawn(rat);
    return rat;
}

} // namespace

TEST_CASE("Feeding integration: rats in the cone, one pulse each; the Nosferatu's three points, the Ventrue's none") {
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
    std::mt19937 rng(3);
    player.teleport(w, {-953.0f, -2267.35f, -106.0f});
    // Facing away from the pedestrian (+x): a rat 60 units ahead.
    const sim::EntityId rat = make_rat(w, player, 180.0f, 60.0f);
    REQUIRE(w.character(rat));
    CHECK(w.character(rat)->current("BloodPool") == 1);
    CHECK(sim::rat_victim(w, rat));
    // An animal is no innocent, in a hub either: its death costs no Humanity.
    CHECK_FALSE(sim::innocent(w, rat));
    const int humanity = me.current("Humanity");
    // Looked at: taken; looked away from (outside the 90 degree arc): not.
    CHECK(sim::find_feed_victim(w, player, 0.0f, 180.0f) == rat);
    CHECK(sim::find_feed_victim(w, player, 0.0f, 150.0f) == rat);
    CHECK(sim::find_feed_victim(w, player, 0.0f, 90.0f) == sim::kNoEntity);
    // Its one point of blood: one pulse at (1 + 1) x 0.15 + 0.3 s, and it
    // is dead.
    me.set("BloodPool", 1);
    REQUIRE(sim::attempt_feed(w, player, rat, false, rng) == sim::FeedAttempt::Fed);
    player.bite(w);
    w.advance(0.55);
    CHECK(me.current("BloodPool") == 1);
    w.advance(0.1);
    CHECK(me.current("BloodPool") == 2);
    CHECK(player.fed_dry(w));
    player.stop_feeding(w);
    CHECK(sim::dead(*w.character(rat)));
    CHECK(me.current("Humanity") == humanity);
    CHECK(player.feeding() == sim::kNoEntity);
    // A Nosferatu: three points from one.
    me.add_effect("Clan (Nosferatu)");
    const sim::EntityId second = make_rat(w, player, 180.0f, 50.0f);
    me.set("BloodPool", 1);
    REQUIRE(sim::attempt_feed(w, player, second, false, rng) == sim::FeedAttempt::Fed);
    player.bite(w);
    w.advance(0.7);
    CHECK(me.current("BloodPool") == 4);
    player.stop_feeding(w);
    CHECK(sim::dead(*w.character(second)));
    me.remove_effect("Clan (Nosferatu)");
    // Fx_Cannot_Rat_Feed (the Ventrue's clan effect): the rat is taken, its
    // pulse gives nothing, and as the feed ends that is said.
    me.add_effect("Clan (Ventrue)");
    const sim::EntityId third = make_rat(w, player, 180.0f, 50.0f);
    me.set("BloodPool", 1);
    w.take_infobars();
    REQUIRE(sim::attempt_feed(w, player, third, false, rng) == sim::FeedAttempt::Fed);
    player.bite(w);
    w.advance(0.7);
    CHECK(me.current("BloodPool") == 1);
    player.stop_feeding(w);
    CHECK(sim::dead(*w.character(third)));
    CHECK(player.feeding() == sim::kNoEntity);
    CHECK(w.take_infobars().empty()); // Not before the embrace is over.
    player.end_feed(w);
    const auto bars = w.take_infobars();
    CHECK(std::any_of(bars.begin(), bars.end(),
                      [](const sim::World::InfobarMessage& m) { return formats::iequals(m.type, "Feed_Failed_Cannot_Rat_Feed"); }));
    CHECK_FALSE(player.vomiting());
    me.remove_effect("Clan (Ventrue)");
    // The embrace on a rat: the grab, the loop, the release, no bite.
    const sim::EntityId fourth = make_rat(w, player, 180.0f, 50.0f);
    me.set("BloodPool", 1);
    REQUIRE(sim::attempt_feed(w, player, fourth, false, rng) == sim::FeedAttempt::Fed);
    game::NpcActions actions(gfs);
    game::FeedAnimation feed(actions);
    REQUIRE(feed.start(w, actions, player, game::player_body_model(*w.rules(), me), fourth, 0.0f));
    CHECK(feed.rat());
    // The teeth in late in the grab (event 4007, 0.82 of 34 frames), its one
    // point drunk in the loop, whose round is played out; then the release,
    // where the rat dies at the event that lets go of it (4006, 0.63 of 58).
    const sim::Character& small = *w.character(fourth);
    std::vector<std::string> phases;
    std::vector<float> began;
    float t = 0.0f, bitten = -1, drank = -1, died = -1;
    std::string bitten_in, drank_in, died_in;
    for (; t < 8.0f; t += 0.05f) {
        w.advance(0.05);
        const auto b = feed.update(w, actions, player.feeding() != sim::kNoEntity, t);
        if (!b) {
            break;
        }
        if (phases.empty() || phases.back() != b->sequence) {
            phases.push_back(b->sequence);
            began.push_back(t);
        }
        if (player.feed_bitten() && bitten < 0) {
            bitten = t;
            bitten_in = b->sequence;
        }
        if (me.current("BloodPool") == 2 && drank < 0) {
            drank = t;
            drank_in = b->sequence;
        }
        if (sim::dead(small) && died < 0) {
            died = t;
            died_in = b->sequence;
        }
    }
    MESSAGE("a rat bitten at " << bitten << " s, drunk at " << drank << " s, dead at " << died << " s, over at " << t << " s");
    REQUIRE(phases.size() == 3);
    CHECK(phases[0].starts_with("rat_feed_attacker_"));
    CHECK(phases[0].ends_with("_engage"));
    CHECK(phases[1].ends_with("_loop"));
    CHECK(phases[2].ends_with("_release"));
    CHECK(bitten_in == phases[0]);
    CHECK(bitten == doctest::Approx(0.93f).epsilon(0.1));
    CHECK(drank_in == phases[1]);
    CHECK(drank == doctest::Approx(bitten + 0.6f).epsilon(0.05));
    CHECK(began[2] - began[1] > 1.5f); // A whole round of the loop.
    CHECK(died_in == phases[2]);
    CHECK(died - began[2] == doctest::Approx(0.632f * 58.0f / 30.0f).epsilon(0.08));
    CHECK_FALSE(feed.active());
    CHECK(player.feeding() == sim::kNoEntity);
}

TEST_CASE("Feeding integration: a blow ends a feed or the seduction, not a rat's; the drained die in the release") {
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
    std::mt19937 rng(5);
    player.teleport(w, {-953.0f, -2267.35f, -106.0f});
    const sim::EntityId victim = w.find("pedestrian_male").front();
    // OnTakeDamage (0x10163020): any blow that lands ends the feed, its dice
    // not yet rolled: plain damage, then dice.
    me.set("BloodPool", 1);
    REQUIRE(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::Fed);
    player.hurt(w, 3.0f, 0, sim::kNoEntity);
    CHECK(player.feeding() == sim::kNoEntity);
    REQUIRE(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::Fed);
    player.hurt(w, sim::DiceDamage{sim::DamageKind::Bashing, 1, 0}, sim::kNoEntity);
    CHECK(player.feeding() == sim::kNoEntity);
    // No blow, no end.
    REQUIRE(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::Fed);
    player.hurt(w, 0.0f, 0, sim::kNoEntity);
    CHECK(player.feeding() == victim);
    player.stop_feeding(w);
    // The seductive embrace (type 2) too.
    player.begin_feeding(w, victim, 0, true);
    REQUIRE(player.feeding_seductively());
    player.hurt(w, 3.0f, 0, sim::kNoEntity);
    CHECK(player.feeding() == sim::kNoEntity);
    // A rat's (type 6) goes on.
    const sim::EntityId rat = make_rat(w, player, 180.0f, 50.0f);
    me.set("Health", 0); // (Damage taken: unhurt.)
    REQUIRE(sim::attempt_feed(w, player, rat, false, rng) == sim::FeedAttempt::Fed);
    CHECK(player.feeding_rat());
    game::NpcActions actions(gfs);
    game::FeedAnimation feed(actions);
    REQUIRE(feed.start(w, actions, player, game::player_body_model(*w.rules(), me), rat, 0.0f));
    player.hurt(w, 3.0f, 0, sim::kNoEntity);
    CHECK(player.feeding() == rat);
    // Drained, a victim plays its side of the release in the player's hands
    // and dies partway through, at the event that lets go of it: a rat, then
    // a man.
    float t = 0.0f;
    const auto drain = [&](sim::EntityId id) {
        std::string release;
        float released = -1, died = -1;
        for (const float until = t + 40.0f; t < until; t += 0.05f) {
            w.advance(0.05);
            const auto b = feed.update(w, actions, player.feeding() != sim::kNoEntity, t);
            if (!b) {
                break;
            }
            const bool dead = sim::dead(*w.character(id));
            if (b->sequence.ends_with("_release") && release.empty()) {
                CHECK_FALSE(dead);
                CHECK(w.character(id)->current("BloodPool") == 0);
                const auto* playing = actions.playing(id);
                REQUIRE(playing);
                release = playing->sequence;
                released = t;
            }
            if (dead && died < 0) {
                died = t;
            }
        }
        MESSAGE(release << ": dead " << died - released << " s into it");
        CHECK(sim::dead(*w.character(id)));
        CHECK(release.find("victim") != std::string::npos);
        CHECK(release.ends_with("_release"));
        CHECK(released > 0);
        CHECK(died > released + 0.4f);
        CHECK(died < t - 0.4f);
        CHECK_FALSE(feed.active());
        CHECK(player.feeding() == sim::kNoEntity);
    };
    drain(rat);
    w.take_deaths();
    player.teleport(w, {-953.0f, -2267.35f, -106.0f});
    w.character(victim)->set("BloodPool", 2);
    REQUIRE(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::Fed);
    REQUIRE(feed.start(w, actions, player, game::player_body_model(*w.rules(), me), victim, t));
    drain(victim);
    const auto deaths = w.take_deaths();
    CHECK(std::find(deaths.begin(), deaths.end(), victim) != deaths.end()); // For the ragdoll.
}

TEST_CASE("Feeding integration: bad blood is drunk, then vomited; a Ventrue drinks a commoner") {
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
    player.set_value("model", game::player_body_model(*w.rules(), me)); // Its vomit_ sequences.
    std::mt19937 rng(5);
    const formats::Vec3 at = w.entity(w.find("pedestrian_male").front())->position();
    int made = 0;
    const auto victim = [&](const char* stattemplate) {
        char origin[96];
        std::snprintf(origin, sizeof origin, "%g %g %g", at[0], at[1] + 80.0f * static_cast<float>(++made), at[2]);
        const sim::EntityId id = w.create({{"classname", "npc_VPedestrian"},
                                           {"origin", origin},
                                           {"angles", "0 0 0"},
                                           {"model", "models/character/npc/common/citizen/male/male_citizen_1.mdl"},
                                           {"stattemplate", stattemplate}});
        w.spawn(id);
        return id;
    };

    // Nobody feeds on a zombie.
    const auto of_class = [&](const char* classname, const char* stattemplate) {
        const sim::EntityId id = w.create({{"classname", classname},
                                           {"origin", "0 0 0"},
                                           {"angles", "0 0 0"},
                                           {"model", "models/character/monster/undead/male/undead_Male.mdl"},
                                           {"stattemplate", stattemplate}});
        w.spawn(id);
        return id;
    };
    CHECK(sim::attempt_feed(w, player, of_class("npc_VZombie", "Zombie"), false, rng) == sim::FeedAttempt::NotFeedable);

    // One with a zombie's blood (Has_Badblood): not refused; three pulses drunk, then let go.
    const sim::EntityId zombie = victim("Zombie");
    REQUIRE(w.character(zombie));
    me.set("BloodPool", 5);
    w.take_infobars();
    REQUIRE(sim::attempt_feed(w, player, zombie, false, rng) == sim::FeedAttempt::Fed);
    player.bite(w);
    for (int i = 0; i < 200 && me.current("BloodPool") < 8 && player.feeding() != sim::kNoEntity; ++i) {
        w.advance(0.05);
    }
    REQUIRE(me.current("BloodPool") == 8);
    player.stop_feeding(w);
    CHECK_FALSE(player.vomiting()); // Not before the embrace is over.
    CHECK(w.take_infobars().empty());
    player.end_feed(w);
    // As it ends: Feed_Failed_BadBlood, and the three points vomited, two a
    // loop of vomit_idle after vomit_into, one loop more, then vomit_getout.
    const auto bars = w.take_infobars();
    CHECK(std::any_of(bars.begin(), bars.end(),
                      [](const sim::World::InfobarMessage& m) { return formats::iequals(m.type, "Feed_Failed_BadBlood"); }));
    REQUIRE(player.vomiting());
    CHECK(player.vomiting()->phase == sim::Player::Vomit::Phase::Into);
    CHECK(me.current("BloodPool") == 8);
    // The ventrue_male_armor_0 / brujah sequences: vomit_into 65/30 s, vomit_idle 85/30 s.
    w.advance(65.0 / 30.0 + 85.0 / 30.0 + 0.05);
    CHECK(me.current("BloodPool") == 6);
    CHECK(player.vomiting()->phase == sim::Player::Vomit::Phase::Idle);
    CHECK(sim::attempt_feed(w, player, victim("CivilianGeneric"), false, rng) == sim::FeedAttempt::NotFeedable);
    w.advance(85.0 / 30.0);
    CHECK(me.current("BloodPool") == 5);
    for (int i = 0; i < 200 && player.vomiting(); ++i) {
        w.advance(0.1);
    }
    CHECK_FALSE(player.vomiting());
    CHECK(me.current("BloodPool") == 5);

    // A Ventrue (Is_Blueblood): a commoner is drunk, nothing said or vomited.
    me.set("Clan", 8);
    REQUIRE(formats::vdata_field(sim::template_of(w, player.id()).general, "Is_BlueBlood") == "1");
    const sim::EntityId citizen = victim("CivilianGeneric");
    me.set("BloodPool", 5);
    w.take_infobars();
    REQUIRE(sim::attempt_feed(w, player, citizen, false, rng) == sim::FeedAttempt::Fed);
    player.bite(w);
    for (int i = 0; i < 200 && me.current("BloodPool") < 7; ++i) {
        w.advance(0.05);
    }
    player.stop_feeding(w);
    player.end_feed(w);
    CHECK(me.current("BloodPool") == 7);
    CHECK(w.take_infobars().empty());
    CHECK_FALSE(player.vomiting());
}

TEST_CASE("Blood packs: drunk for their points up to a full pool, healing; none while full and unhurt") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Character& me = *w.player()->character();
    CHECK(me.rules().item_defs.at("item_g_bloodpack").blood_points == 3);
    me.items["item_g_bloodpack"] = 2;
    me.set("BloodPool", 10);
    me.set("Health", 50); // Hurt.
    // Three points, each healing BloodToHealthRatio (10).
    REQUIRE(sim::drink_blood_pack(w, me, "item_g_bloodpack"));
    CHECK(me.current("BloodPool") == 13);
    CHECK(me.current("Health") == 20);
    CHECK(me.items["item_g_bloodpack"] == 1);
    // Two more fill the pool (15): the rest of the pack is lost with it.
    REQUIRE(sim::drink_blood_pack(w, me, "item_g_bloodpack"));
    CHECK(me.current("BloodPool") == 15);
    CHECK(me.current("Health") == 0);
    CHECK_FALSE(me.items.contains("item_g_bloodpack"));
    // Full and unhurt: none can be drunk; hurt, one gives its healing.
    me.items["item_g_bloodpack"] = 1;
    CHECK_FALSE(sim::can_drink_blood_pack(me));
    CHECK_FALSE(sim::drink_blood_pack(w, me, "item_g_bloodpack"));
    CHECK(me.items["item_g_bloodpack"] == 1);
    me.set("Health", 30);
    CHECK(sim::can_drink_blood_pack(me));
    REQUIRE(sim::drink_blood_pack(w, me, "item_g_bloodpack"));
    CHECK(me.current("BloodPool") == 15);
    CHECK(me.current("Health") == 20);
    // Elder Vitae: the whole pool and all the damage, aggravated too, whatever is missing.
    CHECK(me.rules().item_defs.at("item_g_eldervitaepack").blood_points == 0);
    me.items["item_g_eldervitaepack"] = 3;
    me.set("BloodPool", 1);
    me.set("Health", 90);
    me.set("Health_Aggravated_Dmg", 40);
    REQUIRE(sim::drink_blood_pack(w, me, "item_g_eldervitaepack"));
    CHECK(me.current("BloodPool") == 15);
    CHECK(me.current("Health") == 0);
    CHECK(me.current("Health_Aggravated_Dmg") == 0);
    CHECK(me.items["item_g_eldervitaepack"] == 2);
    CHECK_FALSE(sim::drink_blood_pack(w, me, "item_g_eldervitaepack")); // Full and unhurt.
    me.set("Health", 30); // Hurt with a full pool.
    REQUIRE(sim::drink_blood_pack(w, me, "item_g_eldervitaepack"));
    CHECK(me.current("Health") == 0);
    me.set("BloodPool", 0); // Unhurt with an empty one.
    REQUIRE(sim::drink_blood_pack(w, me, "item_g_eldervitaepack"));
    CHECK(me.current("BloodPool") == 15);
    CHECK_FALSE(me.items.contains("item_g_eldervitaepack"));
    // Not a blood pack: nothing.
    me.items["item_w_knife"] = 1;
    CHECK_FALSE(sim::drink_blood_pack(w, me, "item_w_knife"));
}

TEST_CASE("The Odious Chalice: kills fill it, a point every five, ten at most; drunk as blood that heals") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Character& me = *w.player()->character();
    CHECK(me.rules().health.occult_regen_kill_count == 5);
    CHECK(me.rules().health.occult_regen_max_blood == 10);
    CHECK(me.rules().item_defs.at("item_p_occult_regen").occult_power == "regen");
    // Not carried: kills count for nothing.
    sim::chalice_kill(me);
    CHECK(me.chalice_blood == 0);
    CHECK(me.chalice_kills == 0);
    me.items["item_p_occult_regen"] = 1;
    // A kill by the player's hand (World::die): the first fills a point.
    const auto bums = w.find_by_name("haven_bum_male");
    REQUIRE_FALSE(bums.empty());
    REQUIRE(w.kill_npc(bums.front(), w.player()->id()));
    CHECK(me.chalice_blood == 1);
    CHECK(me.chalice_kills == 5);
    // Then one every five, up to ten.
    for (int i = 0; i < 4; ++i) {
        sim::chalice_kill(me);
    }
    CHECK(me.chalice_blood == 1);
    sim::chalice_kill(me);
    CHECK(me.chalice_blood == 2);
    for (int i = 0; i < 100; ++i) {
        sim::chalice_kill(me);
    }
    CHECK(me.chalice_blood == 10);
    // Drunk: a point of blood each, healing 10, while the pool takes it or
    // the player is hurt; the rest stays in it.
    me.set("BloodPool", 10);
    me.set("Health", 20);
    REQUIRE(sim::can_drink_chalice(me));
    REQUIRE(sim::drink_chalice(w, me));
    CHECK(me.current("BloodPool") == 15);
    CHECK(me.current("Health") == 0);
    CHECK(me.chalice_blood == 5);
    // Full and unhurt: nothing taken.
    CHECK_FALSE(sim::can_drink_chalice(me));
    CHECK_FALSE(sim::drink_chalice(w, me));
    CHECK(me.chalice_blood == 5);
    // Kept in saves.
    formats::KvNode saved;
    me.save_state(saved);
    sim::Character other = sim::Character::from_template(me.rules(), "Player_Brujah", 1);
    other.load_state(saved);
    CHECK(other.chalice_blood == 5);
    CHECK(other.chalice_kills == me.chalice_kills);
    // Empty, or not carried: nothing.
    me.set("BloodPool", 3);
    me.items.erase("item_p_occult_regen");
    CHECK_FALSE(sim::can_drink_chalice(me));
    me.items["item_p_occult_regen"] = 1;
    me.chalice_blood = 0;
    CHECK_FALSE(sim::can_drink_chalice(me));
}

TEST_CASE("Feeding integration: a victim with its back to a wall throws the player off") {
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
    sim::Entity* e = w.entity(victim);
    REQUIRE(e);
    // A wall to the -x of where it stands: it is put 30 units from it.
    const formats::Vec3 pos = e->position();
    const sim::Trace wall = w.trace(pos, {pos[0] - 600.0f, pos[1], pos[2]}, sim::kNpcHullMins, sim::kNpcHullMaxs,
                                    sim::contents::PlayerSolid, victim);
    REQUIRE(wall.fraction < 1.0f);
    REQUIRE(pos[0] - wall.end[0] > 160.0f);
    const formats::Vec3 near{wall.end[0] + 30.0f, pos[1], pos[2]};
    // Facing +x, the wall behind it: thrown. Facing the wall, open behind: not.
    e->place(w, near, 0.0f);
    CHECK(sim::thrown_back(w, victim, player.id()));
    e->place(w, near, 180.0f);
    CHECK_FALSE(sim::thrown_back(w, victim, player.id()));
    // The embrace from the front (the player at +x facing it), let go at
    // once: the fly-back release, and the player's feet follow the body.
    e->place(w, near, 0.0f);
    player.teleport(w, {near[0] + 24.0f, near[1], near[2]});
    std::mt19937 rng(1);
    player.character()->set("BloodPool", 1);
    REQUIRE(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::Fed);
    game::NpcActions actions(gfs);
    game::FeedAnimation feed(actions);
    REQUIRE(feed.start(w, actions, player, game::player_body_model(*w.rules(), *player.character()), victim, 0.0f));
    const formats::Vec3 held = player.feet();
    player.stop_feeding(w);
    std::vector<std::string> phases;
    for (float t = 0.0f; t < 8.0f; t += 0.05f) {
        const auto b = feed.update(w, actions, false, t);
        if (!b) {
            break;
        }
        if (phases.empty() || phases.back() != b->sequence) {
            phases.push_back(b->sequence);
        }
    }
    REQUIRE(phases.size() == 2);
    CHECK(phases[0] == "feeding_attacker_tallvictim_front_engage");
    CHECK(phases[1] == "feeding_attacker_tallvictim_front_release_pc_flyback");
    CHECK(feed.thrown());
    CHECK_FALSE(feed.active());
    const formats::Vec3 after = player.feet();
    MESSAGE("thrown from " << held[0] << "," << held[1] << " to " << after[0] << "," << after[1]);
    CHECK(std::abs(after[0] - held[0]) + std::abs(after[1] - held[1]) > 8.0f);
}

TEST_CASE("Feeding integration: the victim's OnFedUponBegin and OnFedUponEnd (the tutorial's civilian)") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    // The civilian Jack has the player feed on: blueblood_maker's child,
    // whose OnFedUponEnd sets G.Tutorial_Blueblood = 1 (the line he says
    // next asks for it) and enables trig_dialog_outside_chopshop.
    if (w.find("blueblood").empty()) {
        w.fire_input(w.find("blueblood_maker").front(), "Spawn", "", sim::kNoEntity, sim::kNoEntity);
        w.advance(0.1);
    }
    REQUIRE_FALSE(w.find("blueblood").empty());
    const sim::EntityId victim = w.find("blueblood").front();
    CHECK(session.scripts().eval("G.Tutorial_Blueblood") == "0");
    player.begin_feeding(w, victim, 0, false);
    REQUIRE(player.feeding() == victim);
    player.bite(w);
    w.advance(0.1);
    CHECK(session.scripts().eval("G.Tutorial_Blueblood") == "0");
    player.stop_feeding(w);
    w.advance(0.1);
    CHECK(session.scripts().eval("G.Tutorial_Blueblood") == "1");
    CHECK_FALSE(sim::dead(*w.character(victim)));
}

TEST_CASE("Tutorial integration: the warehouse elevator's button takes it up, its doors and G.Tut_Elev with it") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& w = session.world();
    const sim::EntityId lift = w.find("tutelev").front();
    CHECK(session.scripts().eval("G.Tut_Elev") == "0");
    // The car's "2" button: the doors close, then the case sends it up the
    // 199 units from floor 1 (-135) to floor 2 (64) at 100 a second.
    REQUIRE(w.entity(w.find("elev_button_2").front())->use(w, w.player()->id()));
    for (int i = 0; i < 150 && session.scripts().eval("G.Tut_Elev") != "1"; ++i) {
        w.advance(0.1);
    }
    CHECK(session.scripts().eval("G.Tut_Elev") == "1");
    const auto t = w.render_transform(lift);
    REQUIRE(t);
    CHECK(t->translation[2] == doctest::Approx(199.0));
}

TEST_CASE("Tutorial integration: the tire iron check fires OnPlayerHasItem only for one carrying it") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    // trig_popup_tireiron_check (trigger_inventory_check, itemname
    // item_w_tire_iron): its OnPlayerHasItem disables it and, half a second
    // on, trig_popup_tireiron, and opens popup_35.
    const sim::EntityId check = w.find("trig_popup_tireiron_check").front();
    const sim::EntityId outer = w.find("trig_popup_tireiron").front();
    w.fire_input(check, "Enable", "", sim::kNoEntity, sim::kNoEntity);
    w.fire_input(outer, "Enable", "", sim::kNoEntity, sim::kNoEntity);
    w.advance(0.1);
    auto* trigger = dynamic_cast<sim::Trigger*>(w.entity(check));
    REQUIRE(trigger);
    REQUIRE(trigger->active());
    player.character()->items.erase("item_w_tire_iron");
    trigger->start_touch(w, player.id());
    w.advance(1.0);
    CHECK(trigger->active());
    CHECK(dynamic_cast<sim::Trigger*>(w.entity(outer))->active());
    trigger->end_touch(w, player.id());
    ++player.character()->items["item_w_tire_iron"];
    trigger->start_touch(w, player.id());
    w.advance(1.0);
    CHECK_FALSE(trigger->active());
    CHECK_FALSE(dynamic_cast<sim::Trigger*>(w.entity(outer))->active());
}

TEST_CASE("Tutorial integration: the sneaking lesson's thug fires its maker's OnFoundPlayer as he finds the player") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& w = session.world();
    // thug_maker's child, thug_1, carries "OnFoundPlayer logic_failed_thug"
    // (the lesson failed). To see it fire, it also enables trig_diversion.
    const sim::EntityId maker = w.find("thug_maker").front();
    w.fire_input(maker, "Enable", "", sim::kNoEntity, sim::kNoEntity);
    w.fire_input(maker, "Spawn", "", sim::kNoEntity, sim::kNoEntity);
    w.advance(0.1);
    REQUIRE_FALSE(w.find("thug_1").empty());
    const sim::EntityId thug = w.find("thug_1").front();
    CHECK(w.entity(thug)->output_connections("OnFoundPlayer") == 1);
    const sim::EntityId diversion = w.find("trig_diversion").front();
    w.fire_input(diversion, "Disable", "", sim::kNoEntity, sim::kNoEntity);
    w.fire_input(thug, "AddOutput", "OnFoundPlayer trig_diversion:Enable::0:-1", sim::kNoEntity, sim::kNoEntity);
    w.advance(0.1);
    auto* trigger = dynamic_cast<sim::Trigger*>(w.entity(diversion));
    REQUIRE(trigger);
    REQUIRE_FALSE(trigger->active());
    game::NpcCombat combat(gfs);
    REQUIRE(combat.armed(w, thug));
    combat.provoke(w, thug);
    w.advance(0.1);
    CHECK(trigger->active());
    // Already on the player, struck again: no new enemy, no output.
    w.fire_input(diversion, "Disable", "", sim::kNoEntity, sim::kNoEntity);
    w.advance(0.1);
    combat.provoke(w, thug);
    w.advance(0.1);
    CHECK_FALSE(trigger->active());
}

TEST_CASE("Tutorial integration: the blood pool emptied, events_world fires OnPlayerHasNoBlood") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& w = session.world();
    sim::Character& me = *w.player()->character();
    // "world" (events_world): OnPlayerHasNoBlood triggers logic_noblood. To
    // see it fire, it also enables trig_diversion.
    const sim::EntityId events = w.find("world").front();
    CHECK(w.entity(events)->output_connections("OnPlayerHasNoBlood") == 2);
    const sim::EntityId diversion = w.find("trig_diversion").front();
    auto* trigger = dynamic_cast<sim::Trigger*>(w.entity(diversion));
    REQUIRE(trigger);
    w.fire_input(events, "AddOutput", "OnPlayerHasNoBlood trig_diversion:Enable::0:-1", sim::kNoEntity, sim::kNoEntity);
    // The lesson itself stays out of it: logic_noblood opens popup_7 twice
    // in a tick (directly and through case_noblood), and the second opening
    // ends the first, whose OnUseEnd runs resetState(), refilling the pool.
    w.fire_input(w.find("logic_noblood").front(), "Disable", "", sim::kNoEntity, sim::kNoEntity);
    const auto reset = [&] {
        w.fire_input(diversion, "Disable", "", sim::kNoEntity, sim::kNoEntity);
        w.advance(0.1);
        REQUIRE_FALSE(trigger->active());
    };
    const auto fired = [&] {
        // (Taken on the player's tick, after that tick's inputs: one more.)
        w.advance(0.1);
        w.advance(0.1);
        return trigger->active();
    };
    // Lowered but not to 0: nothing.
    me.set("BloodPool", 3);
    reset();
    me.add("BloodPool", -2);
    CHECK_FALSE(fired());
    // Lowered to 0: it fires.
    reset();
    me.add("BloodPool", -1);
    CHECK(fired());
    // Already empty, set to 0 again: not lowered, nothing.
    reset();
    me.set("BloodPool", 0);
    CHECK_FALSE(fired());
    // Refilled and spent at once: again.
    me.set("BloodPool", 2);
    reset();
    me.set("BloodPool", 0);
    CHECK(fired());
}

TEST_CASE("Tutorial integration: the lift's doors, closing on the player between them, reopen (OnBlockedClosing)") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    // The lower doorway's two halves, tutwareelevdra and _b, slide shut
    // toward each other at x -1088; each one's OnBlockedClosing opens both.
    const sim::EntityId a = w.find("tutwareelevdra").front();
    const sim::EntityId b = w.find("tutwareelevdrb").front();
    // (The car's own pair, _e and _f, 4 units in, open too: the doorway.)
    for (const char* door : {"tutwareelevdra", "tutwareelevdrb", "tutwareelevdre", "tutwareelevdrf"}) {
        w.fire_input(w.find(door).front(), "Open", "", sim::kNoEntity, sim::kNoEntity);
    }
    for (int i = 0; i < 40; ++i) {
        w.advance(0.1);
    }
    const auto open_by = [&](sim::EntityId door) {
        const auto t = w.render_transform(door);
        return t ? std::abs(t->translation[0]) : 0.0f;
    };
    const float fully = open_by(a);
    REQUIRE(fully > 10.0f);
    // The player in the doorway, on the floor.
    const formats::Vec3 above{-1088.0f, 171.5f, -150.0f};
    const sim::Trace down = w.trace(above, {above[0], above[1], above[2] - 200.0f}, player.mins(), player.maxs());
    REQUIRE(down.fraction < 1.0f);
    REQUIRE(player.teleport(w, down.end));
    w.fire_input(a, "Close", "", sim::kNoEntity, sim::kNoEntity);
    w.fire_input(b, "Close", "", sim::kNoEntity, sim::kNoEntity);
    float least = fully;
    for (int i = 0; i < 80; ++i) {
        w.advance(0.05);
        least = std::min(least, open_by(a));
    }
    // They met the player, stopped short and went back open.
    CHECK(least > 1.0f);
    CHECK(open_by(a) > least);
    CHECK(open_by(b) > 1.0f);

    // One with "dmg" hurts whom it pins, here the player (this door has 0),
    // and an NPC in the doorway stops them too.
    const auto health = [&](sim::EntityId id) {
        const sim::Character* c = id == player.id() ? player.character() : w.character(id);
        REQUIRE(c);
        return c->current("Health");
    };
    const auto shut_on = [&](sim::EntityId who) {
        for (int i = 0; i < 40; ++i) {
            w.advance(0.1);
        }
        const auto before = health(who);
        w.fire_input(a, "Close", "", sim::kNoEntity, sim::kNoEntity);
        w.fire_input(b, "Close", "", sim::kNoEntity, sim::kNoEntity);
        least = fully;
        for (int i = 0; i < 40; ++i) {
            w.advance(0.05);
            least = std::min(least, open_by(a));
        }
        CHECK(least > 1.0f);
        CHECK(least < fully - 1.0f);
        CHECK(open_by(a) > least);
        return health(who) - before;
    };
    CHECK(shut_on(player.id()) == 0);
    w.entity(a)->set_value("dmg", "10");
    CHECK(shut_on(player.id()) > 0);
    sim::EntityId other = sim::kNoEntity;
    for (const sim::EntityId n : w.npc_solids()) {
        const sim::Character* c = w.character(n);
        if (c && !sim::dead(*c) && !w.entity(n)->hidden() && w.entity(n)->parent() == sim::kNoEntity &&
            w.entity(n)->number("invincible") == 0) { // (Not Jack.)
            other = n;
            break;
        }
    }
    REQUIRE(other != sim::kNoEntity);
    REQUIRE(player.teleport(w, {down.end[0], down.end[1] - 80.0f, down.end[2]}));
    w.entity(other)->place(w, down.end, 0.0f);
    CHECK(shut_on(other) > 0);
}

// The unarmed lesson's shovelhead (thug_maker's thug_1, additionalequipment
// item_w_tire_iron) drops his tire iron as he dies, for Jack's "Go get the
// tire iron that shovelhead dropped": it falls, and lies flat on the ground.
TEST_CASE("Tutorial integration: the shovelhead drops his tire iron on the ground as he dies") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& w = session.world();
    const sim::EntityId maker = w.find("thug_maker").front();
    w.fire_input(maker, "Enable", "", sim::kNoEntity, sim::kNoEntity);
    w.fire_input(maker, "Spawn", "", sim::kNoEntity, sim::kNoEntity);
    w.advance(0.1);
    REQUIRE_FALSE(w.find("thug_1").empty());
    const sim::EntityId thug = w.find("thug_1").front();
    CHECK(w.entity(thug)->value("additionalequipment") == "item_w_tire_iron");
    CHECK(w.find_by_class("item_w_tire_iron").empty());
    const formats::Vec3 feet = w.entity(thug)->position();
    REQUIRE(w.hurt_npc(thug, 10000.0f, 0, w.player()->id()));
    const auto dropped = w.find_by_class("item_w_tire_iron");
    REQUIRE(dropped.size() == 1);
    // From 35 units over his feet (CBaseCombatWeapon's OnDrop, 0x10252910),
    // falling and turning, then lying flat on the ground (its hull is 2.4
    // units thick, 11 wide and 23 long).
    const formats::Vec3 at = w.entity(dropped.front())->position();
    CHECK(at[2] == doctest::Approx(feet[2] + 35.0f).epsilon(0.05));
    w.advance(3.0);
    REQUIRE(w.physics().has(dropped.front()));
    const auto& b = *w.physics().body(dropped.front());
    CHECK(b.asleep);
    CHECK(b.x[2] > feet[2] + 0.5f);
    CHECK(b.x[2] < feet[2] + 4.0f);
    for (std::size_t i = 0; i < b.points.size(); ++i) {
        CHECK(sim::PhysicsProps::corner(b, i)[2] > feet[2] - 0.5f);
    }
    CHECK(std::hypot(b.x[0] - feet[0], b.x[1] - feet[1]) < 40.0f);
}

TEST_CASE("Payphone integration: a call picks up, talks while the conversation lasts, then hangs up") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_diner_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    const sim::EntityId phone = w.find("SMphone").front();
    REQUIRE(game::payphone_class(w.entity(phone)->classname()));
    game::NpcActions actions(gfs);
    game::PayphoneCall call(actions);
    const std::string body = game::player_body_model(*w.rules(), *player.character());
    REQUIRE(call.start(w, actions, player, body, phone, 0.0f));
    // On the receiver's origin, facing along its yaw (45).
    CHECK(std::abs(player.feet()[0] - w.entity(phone)->position()[0]) < 1.0f);
    CHECK(std::abs(player.feet()[1] - w.entity(phone)->position()[1]) < 1.0f);
    CHECK(call.yaw() == doctest::Approx(45.0f));
    // The pickup (51 frames at 30 fps), then the idle while talking; the
    // receiver plays its side.
    // The receiver is an NPC: it plays its side as the NPCs do (drawn by the
    // character renderer, which an entity's prop animation never reached).
    auto b = call.update(w, actions, true, 0.1f);
    REQUIRE(b);
    CHECK(b->sequence == "ACT_PAYPHONE_PICKUP_ATTACKER_TALLVICTIM_FRONT");
    REQUIRE(actions.playing(phone));
    CHECK(actions.playing(phone)->sequence == "payphone_pickup_male");
    CHECK_FALSE(w.entity(phone)->animation());
    // Played out, it stays in the hand until the idle takes over.
    actions.update(w, 1.79f);
    REQUIRE(actions.playing(phone));
    CHECK(actions.playing(phone)->sequence == "payphone_pickup_male");
    b = call.update(w, actions, true, 1.8f);
    REQUIRE(b);
    CHECK(b->sequence == "ACT_PAYPHONE_IDLE_ATTACKER_TALLVICTIM_FRONT");
    REQUIRE(actions.playing(phone));
    CHECK(actions.playing(phone)->sequence == "payphone_idle_male");
    actions.update(w, 5.0f);
    REQUIRE(actions.playing(phone)); // Looped while the call lasts.
    CHECK(actions.playing(phone)->sequence == "payphone_idle_male");
    CHECK(call.update(w, actions, true, 10.0f)); // Still talking.
    // Over: the hangup (41 frames), the receiver back at rest on its hook after.
    b = call.update(w, actions, false, 10.1f);
    REQUIRE(b);
    CHECK(b->sequence == "ACT_PAYPHONE_HANGUP_ATTACKER_TALLVICTIM_FRONT");
    REQUIRE(actions.playing(phone));
    CHECK(actions.playing(phone)->sequence == "payphone_hangup_male");
    CHECK(call.update(w, actions, false, 11.0f));
    CHECK_FALSE(call.update(w, actions, false, 11.6f));
    CHECK_FALSE(call.active());
    CHECK_FALSE(actions.playing(phone)); // Its idle: payphone_idle.
}

// A rat stands closer to a wall than the player fits, and its feed puts the
// player on its spot: they are left clear of the wall as it ends, and come
// away (the owner's report of 2026-12-30: stuck after a rat by a gate).
TEST_CASE("Feeding integration: a rat fed on against a wall leaves the player clear of it") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("hw_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    const sim::EntityId rat = w.find_by_class("npc_VRat").front();
    sim::Entity* e = w.entity(rat);
    REQUIRE(e);
    // The nearest wall to the rat, and the rat against it.
    const sim::NpcHull hull = sim::npc_hull(e->classname());
    const formats::Vec3 pos = e->position();
    const formats::Vec3 up{pos[0], pos[1], pos[2] + 2.0f};
    float best = 1e9f;
    formats::Vec3 against{}, way{};
    for (int i = 0; i < 8; ++i) {
        const float a = static_cast<float>(i) * 0.7853982f;
        const formats::Vec3 d{std::cos(a), std::sin(a), 0};
        const sim::Trace t = w.trace(up, {up[0] + d[0] * 2000, up[1] + d[1] * 2000, up[2]}, hull.mins, hull.maxs,
                                     sim::contents::PlayerSolid, rat);
        const float far_off = t.fraction * 2000.0f;
        const formats::Vec3 back{t.end[0] - d[0] * 40, t.end[1] - d[1] * 40, t.end[2]};
        if (t.fraction < 1 && std::abs(t.normal[2]) < 0.1f && far_off > 60 && far_off < best && player.teleport(w, back) &&
            std::hypot(player.feet()[0] - back[0], player.feet()[1] - back[1]) < 2.0f) {
            best = far_off;
            against = t.end;
            way = d;
        }
    }
    REQUIRE(best < 1e9f);
    e->place(w, against, 0.0f);
    REQUIRE(player.teleport(w, {against[0] - way[0] * 40, against[1] - way[1] * 40, against[2]}));
    const formats::Vec3 stood = player.feet();
    const auto fits = [&] {
        return !w.trace(player.feet(), player.feet(), player.mins(), player.maxs(), sim::contents::PlayerSolid, player.id())
                    .start_solid;
    };
    REQUIRE(fits());
    std::mt19937 rng(1);
    player.character()->set("BloodPool", 1);
    REQUIRE(sim::attempt_feed(w, player, rat, false, rng) == sim::FeedAttempt::Fed);
    game::NpcActions actions(gfs);
    game::FeedAnimation feed(actions);
    REQUIRE(feed.start(w, actions, player, game::player_body_model(*w.rules(), *player.character()), rat, 0.0f));
    CHECK(feed.rat());
    CHECK_FALSE(fits()); // On the rat's spot, in the wall.
    CHECK(std::hypot(player.feet()[0] - against[0], player.feet()[1] - against[1]) < 2.0f);
    float t = 0.0f;
    for (; t < 10.0f && feed.active(); t += 0.05f) {
        w.advance(0.05);
        feed.update(w, actions, player.feeding() != sim::kNoEntity, t);
    }
    CHECK_FALSE(feed.active());
    CHECK(sim::dead(*w.character(rat)));
    CHECK(fits());
    MESSAGE("stood " << stood[0] << "," << stood[1] << "," << stood[2] << " left at " << player.feet()[0] << ","
                     << player.feet()[1] << "," << player.feet()[2] << " rat " << against[0] << "," << against[1]);
    CHECK(std::hypot(player.feet()[0] - against[0], player.feet()[1] - against[1]) < 41.0f);
    // And away from the wall.
    sim::UserCommand cmd;
    cmd.yaw = std::atan2(-way[1], -way[0]) * 57.29578f;
    cmd.forward = 1.0f;
    const formats::Vec3 left = player.feet();
    for (int i = 0; i < 20; ++i) {
        player.move(w, cmd, 0.05f);
    }
    CHECK(std::hypot(player.feet()[0] - left[0], player.feet()[1] - left[1]) > 20.0f);
}
