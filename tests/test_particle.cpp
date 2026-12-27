#include "openbl/formats/particle.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>

using namespace openbl;
using namespace openbl::formats;

TEST_CASE("Particle curves") {
    const auto c = parse_particle_curve("0,200(10),0(60)");
    REQUIRE(c);
    REQUIRE(c->keys.size() == 3);
    CHECK(c->keys[1].time == 10.0f);
    CHECK(c->at(0, 60) == 0.0f);
    CHECK(c->at(5, 60) == doctest::Approx(100.0f));
    CHECK(c->at(10, 60) == doctest::Approx(200.0f));
    CHECK(c->at(35, 60) == doctest::Approx(100.0f));
    CHECK(c->at(100, 60) == 0.0f);

    const auto even = parse_particle_curve("-4,-4,4");
    REQUIRE(even);
    CHECK(even->at(15, 20) == doctest::Approx(0.0f)); // Keys at frames 0, 10, 20.

    const auto range = parse_particle_curve("0~360");
    REQUIRE(range);
    CHECK(range->at(0, 10, 0.0f) == 0.0f);
    CHECK(range->at(0, 10, 1.0f) == 360.0f);

    const auto hold = parse_particle_curve("255!,0!,255!,0!");
    REQUIRE(hold);
    CHECK(hold->at(1, 30) == 255.0f); // Steps, no blending.

    CHECK(parse_particle_curve("30,0(15)!,")); // Trailing comma.
    CHECK(parse_particle_curve(".5~1.5"));
    CHECK_FALSE(parse_particle_curve("Dominatedots"));
    CHECK_FALSE(parse_particle_curve("1~"));
    CHECK_FALSE(parse_particle_curve("5(3"));
}

TEST_CASE("Particle curves: a key stepped to, and the keys between two times") {
    // "!": the value keeps the key before's until this key's time and steps
    // to it there (engine.dll 0x200c994c), so Blood Healing's ring is not
    // there for 20 frames, comes whole and shrinks away in 5.
    const auto ring = parse_particle_curve("0,20(20)!,0(25)");
    REQUIRE(ring);
    CHECK(ring->at(10, 30) == 0.0f);
    CHECK(ring->at(19.9f, 30) == 0.0f);
    CHECK(ring->at(20, 30) == 20.0f);
    CHECK(ring->at(22.5f, 30) == doctest::Approx(10.0f));
    CHECK(ring->at(25, 30) == 0.0f);
    // The same key keeps a blend from starting before its time.
    const auto late = parse_particle_curve("0,0(20)!,30(25)");
    REQUIRE(late);
    CHECK(late->at(10, 30) == 0.0f);
    CHECK(late->at(22.5f, 30) == doctest::Approx(15.0f));
    CHECK(late->at(30, 30) == 30.0f);
    const auto drop = parse_particle_curve("40,0(15)!");
    REQUIRE(drop);
    CHECK(drop->at(14, 30) == 40.0f);
    CHECK(drop->at(15, 30) == 0.0f);
    // A key after a stepped one blends from it.
    const auto after = parse_particle_curve("3!,-2!,10");
    REQUIRE(after);
    CHECK(after->at(14, 30) == 3.0f);
    CHECK(after->at(15, 30) == -2.0f);
    CHECK(after->at(22.5f, 30) == doctest::Approx(4.0f));

    // Keys without a time lie evenly between the times on either side, the
    // last at the end (0x200c9850): here at 0, 5, 25 and 45.
    const auto spread = parse_particle_curve("0,155(5),155,0");
    REQUIRE(spread);
    CHECK(spread->at(2.5f, 45) == doctest::Approx(77.5f));
    CHECK(spread->at(15, 45) == doctest::Approx(155.0f));
    CHECK(spread->at(35, 45) == doctest::Approx(77.5f));
    // A time under 0 counts back from the end (0x200c959e).
    const auto back = parse_particle_curve("0,10(-5),0");
    REQUIRE(back);
    CHECK(back->at(15, 20) == doctest::Approx(10.0f));
    CHECK(back->at(7.5f, 20) == doctest::Approx(5.0f));
}

TEST_CASE("Particle curves: a draw at every key, the loop's end, the shorter way round") {
    // The stars over Hollywood: the same range fifteen times. Each key has a
    // draw of its own (engine.dll 0x200ce5f2), so the value wanders in the range.
    std::string text;
    for (int i = 0; i < 15; ++i) {
        text += i ? ",255~100" : "255~100";
    }
    const auto stars = parse_particle_curve(text);
    REQUIRE(stars);
    ParticleDraws star;
    star.seed = 7;
    star.loops = true;
    float low = 255.0f, high = 100.0f;
    for (int i = 0; i <= 300; ++i) {
        const float v = stars->at(static_cast<float>(i) * 0.1f, 30.0f, star);
        CHECK(v >= 100.0f);
        CHECK(v <= 255.0f);
        low = std::min(low, v);
        high = std::max(high, v);
        // It blends from one draw to the next: no step but at the loop's end.
        if (i > 0 && i < 300) {
            CHECK(std::abs(v - stars->at(static_cast<float>(i - 1) * 0.1f, 30.0f, star)) < 155.0f * 0.1f / 2.0f + 0.01f);
        }
    }
    CHECK(high - low > 60.0f);
    // The same particle reads the same value again; another reads another.
    CHECK(stars->at(11.0f, 30.0f, star) == stars->at(11.0f, 30.0f, star));
    ParticleDraws other = star;
    other.seed = 8;
    CHECK(stars->at(11.0f, 30.0f, star) != stars->at(11.0f, 30.0f, other));
    // The draws are even over the range.
    const auto range = parse_particle_curve("0~1");
    REQUIRE(range);
    double sum = 0.0;
    for (std::uint32_t seed = 0; seed < 4000; ++seed) {
        ParticleDraws d;
        d.seed = seed * 2654435761u;
        const float v = range->at(0.0f, 1.0f, d);
        CHECK(v >= 0.0f);
        CHECK(v < 1.0f);
        sum += v;
    }
    CHECK(sum / 4000.0 == doctest::Approx(0.5).epsilon(0.05));

    // A looping particle's curve that does not end at the end has its first
    // key again there (0x200c97ed): up over the first half, back over the second.
    const auto wave = parse_particle_curve("0,90");
    REQUIRE(wave);
    ParticleDraws loop;
    loop.loops = true;
    loop.pick = 0.5f;
    CHECK(wave->at(5, 10, loop) == doctest::Approx(90.0f));
    CHECK(wave->at(7.5f, 10, loop) == doctest::Approx(45.0f));
    CHECK(wave->at(7.5f, 10) == doctest::Approx(67.5f)); // Not looping: to 90 at the end.
    // One that ends at the end already is left as it is.
    const auto closed = parse_particle_curve("0,90(10)");
    REQUIRE(closed);
    CHECK(closed->at(7.5f, 10, loop) == doctest::Approx(67.5f));

    // An angle blends the shorter way round (0x200ce66c): 350 to 10 goes on
    // through 360, and "0,360" turns nothing.
    ParticleDraws angle;
    angle.angle = true;
    angle.pick = 0.5f;
    const auto over = parse_particle_curve("350,10");
    REQUIRE(over);
    CHECK(over->at(5, 10, angle) == doctest::Approx(360.0f));
    CHECK(over->at(5, 10) == doctest::Approx(180.0f));
    const auto round = parse_particle_curve("0,360");
    REQUIRE(round);
    CHECK(round->at(5, 10, angle) == doctest::Approx(0.0f));
    const auto half = parse_particle_curve("0,90,180");
    REQUIRE(half);
    CHECK(half->at(2.5f, 10, angle) == doctest::Approx(45.0f));

    // A spawn block's range: its two ends blend each on its own, and a child
    // takes a share of what lies between them then (0x200cdfe0).
    const auto radius = parse_particle_curve("0,0~50,0");
    REQUIRE(radius);
    CHECK(radius->between(0, 20, 0.7f, false, false) == 0.0f);
    CHECK(radius->between(10, 20, 0.0f, false, false) == 0.0f);
    CHECK(radius->between(10, 20, 1.0f, false, false) == doctest::Approx(50.0f));
    CHECK(radius->between(5, 20, 1.0f, false, false) == doctest::Approx(25.0f));
    CHECK(radius->between(5, 20, 0.5f, false, false) == doctest::Approx(12.5f));
}

TEST_CASE("Particle blocks") {
    const auto f = parse_particle(R"(Particle {
        "sprite" "Dominatedots" "frames" "30" "Radius_speed" "60,0(15),0"
        spawn { "particle" "D_dominate_cast_fx" "rate" "40" "theta" "0~360" }
        collide { self { "bounce" ".2~.8" } decal { "vdecal_first" "decals/stains/blood1" } }
    })");
    CHECK(f.diagnostics.empty());
    CHECK(f.root.name == "Particle");
    CHECK(f.root.text("SPRITE") == "Dominatedots");
    REQUIRE(f.root.curve("radius_speed"));
    CHECK(f.root.curve("radius_speed")->keys.size() == 3);
    REQUIRE(f.root.child("spawn"));
    CHECK(f.root.child("spawn")->text("particle") == "D_dominate_cast_fx");
    REQUIRE(f.root.child("collide"));
    CHECK(f.root.child("collide")->child("self")->curve("bounce")->keys[0].max == 0.8f);
}

TEST_CASE("Particle integration: every effect parses") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    std::size_t files = 0, malformed = 0, spawns = 0, missing_children = 0, missing_sprites = 0, sprites = 0;
    std::map<std::string, std::size_t> roots;
    std::string first_bad, empty_roots;
    auto exists = [&](const std::string& name) {
        return gfs.exists("particles/" + name + ".txt");
    };
    for (const auto& path : gfs.list_files()) {
        if (!path.starts_with("particles/") || !path.ends_with(".txt")) {
            continue;
        }
        const auto data = gfs.read(path);
        const auto f = parse_particle({reinterpret_cast<const char*>(data->data()), data->size()});
        ++files;
        ++roots[f.root.name];
        if (f.root.name.empty()) {
            empty_roots += path + " ";
        }
        for (const auto& d : f.diagnostics) {
            if (d.message.starts_with("malformed value")) {
                ++malformed;
                if (first_bad.empty()) {
                    first_bad = path + ": " + d.message;
                }
            }
        }
        if (const auto s = f.root.text("sprite"); !s.empty()) {
            ++sprites;
            // Sprites are images next to the definitions: particles/<sprite>.tga.
            std::string lower(s);
            for (char& ch : lower) {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            missing_sprites += !gfs.exists("particles/" + lower + ".tga");
        }
        // Child emitters name other particle files.
        auto visit = [&](auto&& self, const ParticleBlock& b) -> void {
            if (const auto p = b.text("particle"); !p.empty()) {
                ++spawns;
                missing_children += !exists(std::string(p));
            }
            for (const auto& c : b.children) {
                self(self, c);
            }
        };
        visit(visit, f.root);
    }
    std::string root_names;
    for (const auto& [n, c] : roots) {
        root_names += n + " x" + std::to_string(c) + ", ";
    }
    MESSAGE(files << " particle files; roots: " << root_names << malformed << " malformed values " << first_bad
                  << "; " << spawns << " child emitters (" << missing_children << " name a missing file); " << sprites
                  << " sprites (" << missing_sprites << " not found); empty roots: " << empty_roots);
    CHECK(files == 1594);
    // Two shipped typos: smoke2 "Rotation" "0,~180~180,360" and
    // d_potence_1bp_bodyglow2-normal "refract" "0,~1,0" (each also in a copy).
    CHECK(malformed <= 4);
}
