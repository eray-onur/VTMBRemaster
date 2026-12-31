// OpenBL's: the ways sound goes round walls (docs/AUDIO.md#round-walls).
#include "openbl/formats/bsp.hpp"
#include "openbl/game/session.hpp"
#include "openbl/game/sound_player.hpp"
#include "openbl/game/sound_ways.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <thread>

using namespace openbl;

namespace {

// Two rooms side by side, 512 units square and 128 high, a wall 16 thick
// between them at x = 512, open for its first 64 units of y.
game::SoundWays::Tree two_rooms() {
    game::SoundWays::Tree t;
    const auto plane = [&](int axis, float at) {
        formats::BspPlane p;
        p.normal[static_cast<std::size_t>(axis)] = 1.0f;
        p.dist = at;
        t.planes.push_back(p);
        return static_cast<std::int32_t>(t.planes.size() - 1);
    };
    const auto node = [&](std::int32_t p, std::int32_t front, std::int32_t back) {
        formats::BspNode n;
        n.plane = p;
        n.children = {front, back};
        t.nodes.push_back(n);
    };
    // Leaves: 0 solid, 1 the first room, 2 the second, 3 the doorway.
    t.solid = {true, false, false, false};
    constexpr std::int32_t kSolid = -1, kFirst = -2, kSecond = -3, kDoor = -4;
    node(plane(0, 0), 1, kSolid);
    node(plane(0, 1040), kSolid, 2);
    node(plane(1, 0), 3, kSolid);
    node(plane(1, 512), kSolid, 4);
    node(plane(2, 0), 5, kSolid);
    node(plane(2, 128), kSolid, 6);
    node(plane(0, 512), 7, kFirst);
    node(plane(0, 528), kSecond, 8);
    node(plane(1, 64), kSolid, kDoor);
    t.lo = {0, 0, 0};
    t.hi = {1040, 512, 128};
    return t;
}

} // namespace

TEST_CASE("Ways round walls: from the next room by its doorway") {
    game::SoundWays ways(two_rooms());
    CHECK(ways.openings() == 2);
    const formats::BspFile none;
    const sim::Collision collision(none);
    const formats::Vec3 ear{400, 400, 64};
    ways.flood(ear, {}, collision);
    CHECK(ways.reached() == 2);
    // Straight across the wall: round its end at y = 64.
    const formats::Vec3 there{640, 400, 64};
    const auto way = ways.way(ear, there);
    REQUIRE(way);
    const float length = std::hypot(112.0f, 336.0f) * 2.0f + 16.0f;
    CHECK(way->length == doctest::Approx(length).epsilon(0.01));
    CHECK(way->corner[0] == doctest::Approx(512).epsilon(0.01));
    CHECK(way->corner[1] == doctest::Approx(64).epsilon(0.05));
    CHECK(way->corner[2] == doctest::Approx(64).epsilon(0.05));
    // Turned nearly right round.
    CHECK(way->bend == doctest::Approx(2.0f * std::atan2(336.0f, 112.0f)).epsilon(0.02));
    CHECK(way->through == 1.0f);
    // The same room: the straight line.
    const auto near = ways.way(ear, {100, 100, 64});
    REQUIRE(near);
    CHECK(near->length == doctest::Approx(std::hypot(300.0f, 300.0f)));
    CHECK(near->bend == 0.0f);
    // Seen through the doorway: no corner.
    ways.flood({400, 32, 64}, {}, collision);
    const auto seen = ways.way({400, 32, 64}, {800, 32, 64});
    REQUIRE(seen);
    CHECK(seen->length == doctest::Approx(400).epsilon(0.001));
    CHECK(seen->bend < 0.05f);
    CHECK(seen->corner[0] == 800.0f);
    // Walked into the doorway since, without a new search.
    const auto past = ways.way({520, 32, 64}, there);
    REQUIRE(past);
    CHECK(past->length < std::hypot(120.0f, 368.0f) * 1.05f);
    // A piece at a time: the last search's answers until the next is done.
    ways.begin({900, 400, 64}, {}, collision);
    CHECK(ways.searching());
    CHECK_FALSE(ways.step(1));
    CHECK(ways.way({400, 32, 64}, {800, 32, 64})->length == doctest::Approx(400).epsilon(0.001));
    while (!ways.step(1)) {
    }
    CHECK_FALSE(ways.searching());
    CHECK(ways.way({900, 400, 64}, {400, 400, 64})->length > 600.0f);
    ways.flood({400, 32, 64}, {}, collision);
    // One in the wall itself is heard from the open space by it; one outside, not at all.
    CHECK(ways.way({400, 32, 64}, {515, 300, 64}));
    CHECK_FALSE(ways.way({400, 32, 64}, {5000, 300, 64}));
}

TEST_CASE("Ways round walls: a blocked sound is never quieter, duller or louder than it could be") {
    auto game = test::game_dir();
    if (!game) {
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("la_hospital_1");
    sim::World& w = session.world();
    REQUIRE(w.player());
    const formats::Vec3 eye = w.player()->eye();
    const game::Listener ear{eye, {0, -1, 0}, {1, 0, 0}};
    sim::Sound s;
    s.soundlevel = 75;
    s.origin = {eye[0] + 300, eye[1], eye[2]};
    game::SoundWays::Way way;
    way.length = 320;
    way.bend = 1.5707963f;
    way.toward = {0, 1, 0};
    // Every line blocked, a corner on the way: from there, 6 dB down and duller than in the open.
    const auto round = game::heard_past(w, s, ear, 5, way);
    CHECK(round.share > 0.9f);
    CHECK(round.aside[1] == doctest::Approx(round.share));
    CHECK(round.aside[0] == doctest::Approx(-round.share));
    CHECK(round.gain > game::obscured_gain(5));
    CHECK(round.gain < 0.65f);
    CHECK(round.muffle < 0.4f);
    CHECK(round.muffle > 0.2f);
    const auto left = game::sound_gains(w, s, ear), turned = game::sound_gains(w, s, ear, round.aside);
    CHECK(left.left == doctest::Approx(left.right));
    CHECK(turned.left > 2.0f * turned.right); // The listener's right is -y.
    // By a shut door on the way: hardly louder than through the wall.
    way.through = game::SoundWays::kThroughShut;
    const auto shut = game::heard_past(w, s, ear, 5, way);
    CHECK(shut.gain < 1.05f * game::obscured_gain(5));
    CHECK(shut.muffle <= 1.0f);
    // None, a far one, a clear line: as it was.
    CHECK(game::heard_past(w, s, ear, 5, std::nullopt).gain == game::obscured_gain(5));
    way.through = 1.0f;
    way.length = 2900;
    way.bend = 9.0f;
    const auto far = game::heard_past(w, s, ear, 5, way);
    CHECK(far.gain < 1.01f * game::obscured_gain(5));
    CHECK(far.share < 0.1f);
    const auto clear = game::heard_past(w, s, ear, 0, way);
    CHECK(clear.gain == 1.0f);
    CHECK(clear.muffle == 0.0f);
    CHECK(clear.aside == formats::Vec3{});
}

TEST_CASE("Ways round walls: a door lets more by the wider it stands") {
    auto game = test::game_dir();
    if (!game) {
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    int doors = 0, tried = 0;
    for (const char* map : {"la_hospital_1", "la_skyline_1", "sm_medical_1"}) {
        game::Session session(gfs, {});
        session.start(map);
        sim::World& w = session.world();
        game::SoundWays ways(game::SoundWays::tree(w.bsp()));
        for (const sim::EntityId id : w.find("func_door_rotating")) {
            const auto door = w.entity(id)->doorway();
            const auto box = w.entity_box(id);
            REQUIRE(door);
            if (door->open != 0.0f || !box) {
                continue;
            }
            const auto& [lo, hi] = *box;
            const int thin = hi[0] - lo[0] < hi[1] - lo[1] ? 0 : 1;
            if (hi[thin] - lo[thin] > 12.0f) {
                continue; // One turned.
            }
            formats::Vec3 a{(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2}, b = a;
            a[thin] -= 40.0f;
            b[thin] += 40.0f;
            const std::int32_t mask = sim::contents::Solid | sim::contents::Moveable | sim::contents::SkipProps;
            if (w.collision().trace(0, a, b, {0, 0, 0}, {0, 0, 0}, mask).fraction < 1.0f) {
                continue;
            }
            ++tried;
            ways.flood(a, w.sound_blockers(), w.collision());
            const auto shut = ways.way(a, b);
            REQUIRE(shut);
            // Through it, or round by another way.
            CHECK((shut->through <= game::SoundWays::kThroughShut + 1e-4f || shut->length > 90.0f));
            if (shut->length > 90.0f) {
                continue;
            }
            float last = shut->through;
            w.fire_input(id, "Open", "", sim::kNoEntity, sim::kNoEntity);
            for (int k = 0; k < 40 && last < 1.0f; ++k) {
                w.advance(0.1);
                ways.flood(a, w.sound_blockers(), w.collision());
                const auto now = ways.way(a, b);
                REQUIRE(now);
                CHECK(now->through >= last - 1e-4f);
                last = now->through;
            }
            CHECK(last > 0.99f);
            if (last > 0.99f && ++doors % 4 == 0) {
                break;
            }
        }
    }
    MESSAGE(doors << " doors opened of " << tried);
    CHECK(doors >= 4);
}

TEST_CASE("Ways round walls: heard from the corner, clearer and no quieter, as it is played") {
    auto game = test::game_dir();
    if (!game) {
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("la_hospital_1");
    sim::World& w = session.world();
    REQUIRE(w.player());
    const auto there = w.find("poor_sap_1");
    REQUIRE_FALSE(there.empty());
    const formats::Vec3 eye = w.player()->eye();
    // Levels, left and right, of a fire burning down the next corridor: all
    // of it, and its highs (each sample less the one before).
    struct Heard {
        double left = 0, right = 0, high = 0;
    };
    // The way out is to the east, the man lies to the south; facing north
    // with the east at the right.
    const game::Listener ear{eye, {1, 0, 0}, {0, 1, 0}};
    const auto play = [&](bool round) {
        audio::Mixer mixer(false);
        game::SoundPlayer player(mixer, gfs);
        player.set_room_reverb(false);
        player.set_distance_effects(round);
        std::vector<sim::SoundId> others;
        const sim::SoundId fire = w.play_sound(there.front(), "Environmental/Fire/Fire Loop.wav", 1.0f, 75);
        Heard out;
        for (int i = 0; i < 150; ++i) {
            others.clear();
            for (const auto& [id, s] : w.sounds()) {
                if (id != fire) {
                    others.push_back(id);
                }
            }
            for (const sim::SoundId id : others) {
                w.stop_sound(id);
            }
            player.update(&w, ear, false, 0.01f);
            std::vector<float> b(882);
            mixer.render(b.data(), 441);
            // Its file is decoded and the map's openings found meanwhile.
            std::this_thread::sleep_for(std::chrono::milliseconds(i < 50 ? 5 : 0));
            if (i >= 90) {
                for (std::size_t k = 2; k < b.size(); k += 2) {
                    out.left += static_cast<double>(b[k]) * b[k];
                    out.right += static_cast<double>(b[k + 1]) * b[k + 1];
                    const double d = static_cast<double>(b[k + 1]) - b[k - 1];
                    out.high += d * d;
                }
            }
        }
        const auto past = player.past(fire);
        REQUIRE(past);
        CHECK((past->farther > 0.0f) == round);
        w.stop_sound(fire);
        return out;
    };
    const Heard wall = play(false), corner = play(true);
    REQUIRE(wall.right > 0.0);
    const auto db = [](double a, double b) { return 10.0 * std::log10(a / b); };
    MESSAGE("right over left " << db(wall.right, wall.left) << " -> " << db(corner.right, corner.left) << " dB; louder by "
                               << db(corner.left + corner.right, wall.left + wall.right) << " dB; highs by "
                               << db(corner.high, wall.high) << " dB");
    CHECK(db(corner.right, corner.left) > db(wall.right, wall.left) + 3.0);
    CHECK(db(corner.left + corner.right, wall.left + wall.right) > 0.0);
    CHECK(db(corner.left + corner.right, wall.left + wall.right) < 12.0);
    CHECK(db(corner.high, wall.high) > db(corner.right, wall.right));
}

TEST_CASE("Balanced Mix: the broken fluorescent tube is turned down and dulled, the others are not") {
    const auto broken = game::softened("Environmental\\Machines\\Floresent Light2.wav");
    CHECK(broken.gain == 0.4f);
    CHECK(broken.muffle == 0.6f);
    CHECK(audio::Mixer::muffle_cutoff(broken.muffle) == doctest::Approx(3314.0f).epsilon(0.01));
    for (const char* path : {"Environmental/Machines/Floresent Light.wav", "Environmental/Machines/transformer_hum.wav", ""}) {
        CHECK(game::softened(path).gain == 1.0f);
        CHECK(game::softened(path).muffle == 0.0f);
    }
}

TEST_CASE("Ways round walls: every map's (a survey)" * doctest::skip()) {
    auto game = test::game_dir();
    if (!game) {
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    const char* maps = std::getenv("OPENBL_WAYS_MAPS");
    std::istringstream list(maps ? maps : "sp_tutorial_1 la_hub_1 hw_vesuvius_1 sm_asylum_1 la_hospital_1 sp_giovanni_4");
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::time_point a) { return std::chrono::duration<double, std::milli>(Clock::now() - a).count(); };
    for (std::string map; list >> map;) {
        game::Session session(gfs, {});
        session.start(map);
        sim::World& w = session.world();
        REQUIRE(w.player());
        auto t = Clock::now();
        game::SoundWays ways(game::SoundWays::tree(w.bsp()));
        const double built = ms(t);
        const formats::Vec3 eye = w.player()->eye();
        t = Clock::now();
        const auto blockers = w.sound_blockers();
        const double gathered = ms(t);
        t = Clock::now();
        ways.flood(eye, blockers, w.collision());
        const double flooded = ms(t);
        double piece = 0;
        ways.begin(eye, blockers, w.collision());
        for (bool done = false; !done;) {
            t = Clock::now();
            done = ways.step(200);
            piece = std::max(piece, ms(t));
        }
        std::cout << "  piece " << piece << " ms\n" << map << ": " << ways.cells() << " cells, " << ways.openings() << " openings, " << built << " ms; "
                  << blockers.size() << " brushes " << gathered << " ms; flood " << flooded << " ms, " << ways.reached()
                  << " reached\n";
        const game::Listener ear{eye, {0, -1, 0}, {1, 0, 0}};
        int asked = 0, found = 0;
        double worst = 0;
        for (sim::EntityId id = 0; id < w.entity_count(); ++id) {
            const sim::Entity* e = w.entity(id);
            if (!e || (e->classname() != "ambient_generic" && !e->classname().starts_with("npc_"))) {
                continue;
            }
            sim::Sound s;
            s.soundlevel = 75;
            s.origin = e->origin();
            const float d = std::hypot(s.origin[0] - eye[0], s.origin[1] - eye[1], s.origin[2] - eye[2]);
            const int traces = game::obscured_traces(w, s, ear);
            if (d > 1500 || traces == 0) {
                continue;
            }
            ++asked;
            t = Clock::now();
            const auto way = ways.way(eye, s.origin);
            worst = std::max(worst, ms(t));
            const auto past = game::heard_past(w, s, ear, traces, way);
            if (way) {
                ++found;
            }
            std::cout << "  " << e->classname() << " " << e->targetname() << " d " << d << " traces " << traces;
            if (way) {
                std::cout << " way " << way->length << " bend " << way->bend * 57.3f << " through " << way->through << " corner "
                          << way->corner[0] - eye[0] << " " << way->corner[1] - eye[1] << " " << way->corner[2] - eye[2];
            }
            std::cout << " | gain " << game::obscured_gain(traces) << " -> " << past.gain << ", muffle "
                      << game::obscured_muffle(traces) << " -> " << past.muffle << ", share " << past.share << "\n";
        }
        std::cout << "  " << found << " of " << asked << " blocked have a way; worst " << worst << " ms\n";
    }
}
