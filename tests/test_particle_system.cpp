#include "openbl/particles/particle_system.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <map>

using namespace openbl;
using particles::ParticleLibrary;
using particles::ParticleQuad;
using particles::ParticleSystem;

namespace {

ParticleLibrary library(std::map<std::string, std::string> files) {
    return ParticleLibrary([files = std::move(files)](const std::string& path) -> std::optional<std::string> {
        auto it = files.find(path);
        return it == files.end() ? std::nullopt : std::optional(it->second);
    });
}

std::vector<ParticleQuad> quads(const ParticleSystem& s) {
    std::vector<ParticleQuad> out;
    s.collect(out);
    return out;
}

} // namespace

TEST_CASE("Particle library names") {
    CHECK(ParticleLibrary::path_of("Smoke1") == "particles/smoke1.txt");
    CHECK(ParticleLibrary::path_of("particles/Fire1_emitter.txt") == "particles/fire1_emitter.txt");
    auto lib = library({});
    CHECK_FALSE(lib.find("missing"));
}

TEST_CASE("A spawn block's timescale quickens its particles") {
    // engine.dll 0x200cdfa0 multiplies the rate a particle ages at by it. The
    // moths' wingbeats: 8 frames at 8 a second, at 8 times that an eighth of
    // a second each, and one is made every eighth: one or two at a time, not 64.
    auto lib = library({{"particles/path.txt",
                         R"(Particle { frames "3000" spawn { particle "beat" rate "8" timescale "8" } spawn { particle "slow" rate "8" } })"},
                        {"particles/beat.txt", R"(Particle { fps "8" sprite "a" frames "8" })"},
                        {"particles/slow.txt", R"(Particle { fps "8" sprite "b" frames "8" })"}});
    ParticleSystem s(lib, "path", {0, 0, 0});
    s.advance(5.0f);
    std::map<std::string, int> live;
    for (const ParticleQuad& q : quads(s)) {
        ++live[*q.sprite];
    }
    CHECK(live["a"] >= 1);
    CHECK(live["a"] <= 2);
    CHECK(live["b"] >= 7); // Without it, their second.
    CHECK(live["b"] <= 9);
}

TEST_CASE("Depth_offset: a particle drawn nearer the eye, or farther, along the line to it") {
    // Nearer by its offset, wherever it is from the eye: on the same line, so
    // at the same place on the screen.
    const particles::Vec3 eye{10, 0, 0};
    const particles::Vec3 near = particles::toward_eye({10, 30, 40}, eye, 10.0f); // 50 off.
    CHECK(near[0] == doctest::Approx(10.0f));
    CHECK(near[1] == doctest::Approx(24.0f));
    CHECK(near[2] == doctest::Approx(32.0f));
    const particles::Vec3 far = particles::toward_eye({10, 30, 40}, eye, -25.0f);
    CHECK(far[1] == doctest::Approx(45.0f));
    CHECK(far[2] == doctest::Approx(60.0f));
    // None, or a particle at the eye: where it is.
    CHECK(particles::toward_eye({10, 30, 40}, eye, 0.0f) == particles::Vec3{10, 30, 40});
    CHECK(particles::toward_eye(eye, eye, -25.0f) == eye);
}

TEST_CASE("Particle emission by rate and burst") {
    auto lib = library({
        {"particles/emitter.txt", R"(Particle { loop "1" spawn { particle "puff" rate "30" } spawn { particle "puff" burst "5" } })"},
        {"particles/puff.txt", R"(Particle { frames "30" sprite "furball" })"},
    });
    ParticleSystem s(lib, "Emitter", {0, 0, 0});
    REQUIRE(s.valid());
    s.advance(1.0f / 30.0f);
    CHECK(quads(s).size() >= 5); // The burst, plus the first rate particle.
    s.advance(3.0f);
    // Bursts are gone (one-second lives); the rate keeps about 30 alive.
    const auto n = quads(s).size();
    CHECK(n >= 28);
    CHECK(n <= 32);
}

TEST_CASE("A looping particle's ranged keys are drawn one by one: the stars twinkle, each on its own") {
    // The 3D skyboxes' stars as shipped (particles/starynight_stars.txt).
    auto lib = library({
        {"particles/emitter.txt", R"(Particle { loop "0" spawn { particle "star" burst "40" radius "1000" theta "0~360" phi "100~180" } })"},
        {"particles/star.txt",
         R"(Particle { loop "1" frames "30" fps "30" sprite "Ember" size "2~4" red "255" green "255" blue "255"
            color "255~100,255~100,255~100,255~100,255~100,255~100,255~100,255~100,255~100,255~100,255~100,255~100,255~100,255~100,255~100" mask "0" })"},
    });
    ParticleSystem s(lib, "Emitter", {0, 0, 0});
    REQUIRE(s.valid());
    s.advance(1.0f / 60.0f);
    auto before = quads(s);
    REQUIRE(before.size() == 40);
    // Each star's size is its own and stays; its brightness moves.
    std::size_t moved = 0, sizes = 0;
    float least = 1.0f, most = 0.0f;
    for (int step = 0; step < 240; ++step) {
        s.advance(1.0f / 60.0f);
        const auto now = quads(s);
        REQUIRE(now.size() == 40);
        for (std::size_t i = 0; i < now.size(); ++i) {
            CHECK(now[i].width == before[i].width);
            CHECK(now[i].color[0] >= 99.0f / 255.0f);
            CHECK(now[i].color[0] <= 1.0f);
            moved += now[i].color[0] != before[i].color[0];
            least = std::min(least, now[i].color[0]);
            most = std::max(most, now[i].color[0]);
        }
        before = now;
    }
    CHECK(moved > 240 * 40 * 9 / 10);
    CHECK(least < 120.0f / 255.0f);
    CHECK(most > 235.0f / 255.0f);
    // A star's size does not go by its brightness: both were one draw until 2026-12-27.
    double size_sum = 0.0, light_sum = 0.0, both = 0.0;
    for (const ParticleQuad& q : before) {
        size_sum += q.width;
        light_sum += q.color[0];
        sizes += q.width != before[0].width;
    }
    CHECK(sizes > 30);
    for (const ParticleQuad& q : before) {
        both += (q.width - size_sum / 40.0) * (q.color[0] - light_sum / 40.0);
    }
    // Sizes span 2 and brightnesses 155 levels of 255: one draw for both
    // gave -2 * 0.61 / 12, about -0.1.
    CHECK(std::abs(both / 40.0) < 0.05);
}

TEST_CASE("A spawn block's range is read at its parent's age, each child's draw its own") {
    auto lib = library({
        {"particles/emitter.txt",
         R"x(Particle { frames "60" spawn { particle "drop" rate "600" radius "0,0~50(30),0" size "1~3" } })x"},
        {"particles/drop.txt", R"(Particle { frames "600" sprite "furball" })"},
    });
    ParticleSystem s(lib, "Emitter", {0, 0, 0});
    REQUIRE(s.valid());
    // The first tenth of a second: the radius has hardly opened.
    s.advance(0.1f);
    float far = 0.0f;
    for (const ParticleQuad& q : quads(s)) {
        far = std::max(far, std::hypot(q.position[0], q.position[1], q.position[2]));
    }
    CHECK(far < 6.0f);
    // By a second it has been to 50 and back.
    for (int i = 0; i < 9; ++i) {
        s.advance(0.1f);
    }
    far = 0.0f;
    float small = 1e9f, large = 0.0f;
    for (const ParticleQuad& q : quads(s)) {
        far = std::max(far, std::hypot(q.position[0], q.position[1], q.position[2]));
        small = std::min(small, q.width);
        large = std::max(large, q.width);
    }
    CHECK(far > 40.0f);
    CHECK(far <= 50.01f);
    // The children's sizes differ: one parent's children shared a draw before.
    CHECK(small < 1.3f);
    CHECK(large > 2.7f);
}

TEST_CASE("A curve with a key past the particle's frames is refused whole") {
    // flameblur's z_speed as shipped, a key at frame 70 of 60: the original's
    // parser drops the curve, and the flame stays where it is.
    auto lib = library({
        {"particles/emitter.txt", R"(Particle { loop "1" spawn { particle "late" burst "1" } spawn { particle "fits" burst "1" x "50" } })"},
        {"particles/late.txt", R"x(Particle { frames "60" sprite "furball" z_speed "0(0),30(70)" })x"},
        {"particles/fits.txt", R"x(Particle { frames "60" sprite "furball" z_speed "0(0),30(60)" })x"},
    });
    ParticleSystem s(lib, "Emitter", {0, 0, 0});
    REQUIRE(s.valid());
    s.advance(1.0f);
    const auto q = quads(s);
    REQUIRE(q.size() == 2);
    const ParticleQuad& late = q[0].position[0] < 25.0f ? q[0] : q[1];
    const ParticleQuad& fits = q[0].position[0] < 25.0f ? q[1] : q[0];
    CHECK(late.position[2] == 0.0f);
    CHECK(fits.position[2] > 3.0f);
}

TEST_CASE("Particle colours over 255: clamped once the tint and the strength are multiplied") {
    auto lib = library({
        {"particles/emitter.txt", R"(Particle { loop "1" spawn { particle "glow" burst "1" } })"},
        {"particles/glow.txt", R"(Particle { frames "30" sprite "furball" red "3000" green "510" blue "100" color "128" })"},
    });
    ParticleSystem s(lib, "Emitter", {0, 0, 0});
    s.advance(0.1f);
    const auto q = quads(s);
    REQUIRE(q.size() == 1);
    CHECK(q[0].color[0] == 1.0f);
    CHECK(q[0].color[1] == 1.0f); // 510 x 128 / 255 is 256.
    CHECK(q[0].color[2] == doctest::Approx(50.0f / 255.0f)); // 50.2, rounded down.
}

TEST_CASE("Emitters within emitters: a second's life without frames, and no scales handed down") {
    // The Unofficial Patch's menu clouds in small: a new emitter each second.
    auto lib = library({
        {"particles/emitter.txt",
         R"(Particle { loop "1" spawn { particle "spot" burst "1" } spawn { particle "clouds" burst "1" color "51" } })"},
        {"particles/spot.txt", R"(Particle { frames "300" sprite "spot" })"},
        {"particles/clouds.txt", R"(Particle { spawn { particle "cloud" rate "10" } })"},
        {"particles/cloud.txt", R"(Particle { frames "300" sprite "cloud" })"},
    });
    ParticleSystem s(lib, "emitter", {0, 0, 0});
    openbl::particles::SystemPlacement placement;
    placement.color_scale = 0.2f;
    s.set_placement(placement, nullptr);
    for (int i = 0; i < 40; ++i) {
        s.advance(0.1f);
    }
    std::size_t clouds = 0;
    for (const auto& q : quads(s)) {
        if (*q.sprite == "cloud") {
            ++clouds;
            CHECK(q.color[0] == 1.0f); // Neither the placement's scale nor its emitter's.
        }
    }
    CHECK(clouds >= 8); // Ten a second, for one of the four seconds.
    CHECK(clouds <= 12);
}

TEST_CASE("An effect's root without frames gives off for a second, and what loops by itself stays") {
    auto lib = library({
        // Strauss and his three coming out of Obfuscate (D_ObfuscateBroke_Emitter,
        // sp_endsequences_b): never turned off, and it hung on them for good.
        {"particles/broke.txt", R"(Particle { fps "60" spawn { particle "haze" rate "40" } })"},
        {"particles/haze.txt", R"(Particle { frames "60" sprite "ember" })"},
        // Moth_Emitter in small: one burst of what loops.
        {"particles/moths.txt", R"(Particle { loop "0" fps "30" spawn { particle "moth" burst "2" } })"},
        {"particles/moth.txt", R"(Particle { loop "1" frames "60" sprite "moth" })"},
    });
    ParticleSystem broke(lib, "broke", {0, 0, 0});
    broke.advance(0.9f);
    CHECK(broke.particle_count() > 30);
    broke.advance(0.9f);
    CHECK(!quads(broke).empty()); // The last of them, two seconds long.
    broke.advance(1.4f);
    CHECK(broke.particle_count() == 0);
    ParticleSystem moths(lib, "moths", {0, 0, 0});
    moths.advance(20.0f);
    CHECK(quads(moths).size() == 2);
    moths.move_to({50, 0, 0}); // They go on following it.
    moths.advance(0.1f);
    for (const auto& q : quads(moths)) {
        CHECK(q.position[0] == doctest::Approx(50.0f));
    }
}

TEST_CASE("A particle without fps runs at 30, whatever its emitter's") {
    auto lib = library({
        {"particles/emitter.txt", R"(Particle { loop "1" fps "10" spawn { particle "glow" burst "1" } })"},
        {"particles/glow.txt", R"(Particle { frames "10" sprite "furball" })"},
    });
    ParticleSystem s(lib, "emitter", {0, 0, 0});
    s.advance(0.1f);
    CHECK(quads(s).size() == 1);
    s.advance(0.4f); // Ten frames at 30 are a third of a second; at 10, one.
    CHECK(quads(s).empty());
}

TEST_CASE("Refracting particles: a normal map, while refract is over the engine's least") {
    auto lib = library({
        {"particles/emitter.txt",
         R"(Particle { spawn { particle "haze" burst "1" } spawn { particle "glass" burst "1" } spawn { particle "plain" burst "1" } })"},
        // Obfuscate's broken cover (d_obfuscate_broken_fx1) in small.
        {"particles/haze.txt", R"(Particle { frames "300" sprite "ember" normal "bubbles_normal" size "10" refract "0,1,1,0" })"},
        {"particles/glass.txt", R"(Particle { frames "300" sprite "pane" normal "pane_normal" size "20" })"},
        {"particles/plain.txt", R"(Particle { frames "300" sprite "dot" size "30" refract "1" })"},
    });
    ParticleSystem s(lib, "emitter", {0, 0, 0});
    s.advance(1.0f / 30.0f);
    const auto of = [&](float size) {
        for (const auto& q : quads(s)) {
            if (q.width == doctest::Approx(size)) {
                return q;
            }
        }
        FAIL("no quad of that size");
        return ParticleQuad{};
    };
    REQUIRE(quads(s).size() == 3);
    // Just spawned, its refract is still under 0.01: an ordinary sprite.
    CHECK(of(10.0f).normal_map == nullptr);
    // Without the key a particle with a normal map refracts in full (the
    // key table's default, engine.dll 0x201a849c).
    REQUIRE(of(20.0f).normal_map != nullptr);
    CHECK(*of(20.0f).normal_map == "pane_normal");
    CHECK(of(20.0f).refract == doctest::Approx(1.0f));
    // Without a normal map there is nothing to refract through.
    CHECK(of(30.0f).normal_map == nullptr);

    s.advance(5.0f); // Half its ten seconds: the curve's flat top.
    REQUIRE(of(10.0f).normal_map != nullptr);
    CHECK(*of(10.0f).normal_map == "bubbles_normal");
    CHECK(of(10.0f).refract == doctest::Approx(1.0f).epsilon(0.02));
    CHECK(of(30.0f).normal_map == nullptr);
}

TEST_CASE("Particle motion and placement") {
    auto lib = library({
        {"particles/emitter.txt", R"(Particle { spawn { particle "riser" burst "1" radius "10" theta "90" phi "0" z "5" } })"},
        {"particles/riser.txt",
         R"(Particle { frames "300" sprite "dot" elevation_speed "10" size "0,10" color "255" red "255" green "0" blue "128" mask "51" })"},
    });
    ParticleSystem s(lib, "emitter", {100, 0, 0});
    s.advance(1.0f / 30.0f); // Spawned at the end of the first step.
    auto q = quads(s);
    REQUIRE(q.size() == 1);
    CHECK(q[0].position[0] == doctest::Approx(100.0f).epsilon(1e-4));
    CHECK(q[0].position[1] == doctest::Approx(10.0f));
    CHECK(q[0].position[2] == doctest::Approx(5.0f));
    s.advance(0.5f);
    q = quads(s);
    REQUIRE(q.size() == 1);
    CHECK(q[0].position[2] == doctest::Approx(10.0f).epsilon(0.02)); // 10 units per second for 0.5 s.
    // Half a second into a ten-second life: size 0 -> 10 spread over the life.
    CHECK(q[0].width == doctest::Approx(0.5f).epsilon(0.05));
    CHECK(q[0].color[1] == 0.0f);
    CHECK(q[0].color[2] == doctest::Approx(128.0f / 255.0f));
    CHECK(q[0].mask == doctest::Approx(0.2f));
}

TEST_CASE("Particle definitions made while running come before the files") {
    auto lib = library({{"particles/jet.txt", R"(Particle { frames "30" sprite "dot" })"}});
    lib.define("_made", R"(Particle { loop "1" spawn { particle "jet" burst "2" } })");
    lib.define("jet", R"(Particle { frames "60" sprite "other" })");
    ParticleSystem s(lib, "_made", {0, 0, 0});
    REQUIRE(s.valid());
    s.advance(1.0f / 30.0f);
    const auto q = quads(s);
    REQUIRE(q.size() == 2);
    CHECK(*q[0].sprite == "other");
}

TEST_CASE("Particle theta and phi turn with the system's angles") {
    // engine.dll 0x200cc960: the spherical way is measured from the
    // system's forward towards its left, phi towards its up. The Ocean
    // House's steam (SteamRelease_Constant: theta about 0, radius_speed)
    // jets out along its env_particle's yaw.
    auto lib = library({
        {"particles/jet.txt", R"(Particle { spawn { particle "puff" burst "1" theta "0" phi "0" } })"},
        {"particles/puff.txt", R"(Particle { frames "300" sprite "dot" radius_speed "100" })"},
    });
    ParticleSystem s(lib, "jet", {0, 0, 0}, 1, {0, 90, 0});
    s.advance(1.0f / 30.0f);
    s.advance(0.5f);
    auto q = quads(s);
    REQUIRE(q.size() == 1);
    CHECK(std::abs(q[0].position[0]) < 1.0f);
    CHECK(q[0].position[1] == doctest::Approx(50.0f).epsilon(0.05)); // Yaw 90: along +y.
    // Pitched down 90 (Source's pitch is down): forward is world down.
    ParticleSystem d(lib, "jet", {0, 0, 0}, 1, {90, 0, 0});
    d.advance(1.0f / 30.0f);
    d.advance(0.5f);
    q = quads(d);
    REQUIRE(q.size() == 1);
    CHECK(q[0].position[2] == doctest::Approx(-50.0f).epsilon(0.05));
}

TEST_CASE("Particle axes from an attachment turn the spray with it") {
    // client.dll 0x100b13d0: forward is the attachment's first column, left
    // its second (la_bradbury_3's sparks spray along the torch's head).
    auto lib = library({
        {"particles/jet.txt", R"(Particle { spawn { particle "puff" burst "1" theta "0" phi "0" } })"},
        {"particles/puff.txt", R"(Particle { frames "300" sprite "dot" radius_speed "100" })"},
    });
    ParticleSystem s(lib, "jet", {0, 0, 0});
    particles::SystemPlacement placement;
    placement.axes = std::array<particles::Vec3, 3>{{{0, 0, 1}, {0, 1, 0}, {-1, 0, 0}}}; // Forward is up.
    s.set_placement(placement, nullptr);
    s.advance(1.0f / 30.0f);
    s.advance(0.5f);
    const auto q = quads(s);
    REQUIRE(q.size() == 1);
    CHECK(std::abs(q[0].position[0]) < 1.0f);
    CHECK(q[0].position[2] == doctest::Approx(50.0f).epsilon(0.05));
}

namespace {

// A floor at z = 0 everywhere, open sky above it.
particles::ParticleWorld floor_world() {
    particles::ParticleWorld w;
    w.trace = [](const particles::Vec3& a, const particles::Vec3& b) -> std::optional<particles::ParticleHit> {
        if (a[2] < 0 || b[2] >= 0) {
            return std::nullopt;
        }
        const float t = a[2] / (a[2] - b[2]);
        return particles::ParticleHit{{a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, 0}, {0, 0, 1}};
    };
    w.open_sky = [](const particles::Vec3& p) { return p[2] >= 0; };
    return w;
}

} // namespace

TEST_CASE("Particle collisions: splash and flat decal where a drop lands") {
    // Curly quotes around a name, as some shipped definitions have.
    auto lib = library({
        {"particles/drip.txt", "Particle { sprite \"drop\" frames \"300\" elevation_speed \"-300\" collide { spawn "
                               "{ particle \x93splash\x94 } decal { particle \"ring\" } } }"},
        {"particles/splash.txt", R"(Particle { sprite "dot" frames "30" })"},
        {"particles/ring.txt", R"(Particle { sprite "ringlet" frames "30" })"},
    });
    const auto world = floor_world();
    ParticleSystem s(lib, "drip", {5, 0, 100});
    s.set_placement({}, &world);
    s.advance(0.2f); // 60 units down.
    REQUIRE(quads(s).size() == 1);
    s.advance(0.2f); // Lands at 1/3 s.
    const auto q = quads(s);
    REQUIRE(q.size() == 2);
    const auto& ring = q[0].normal[2] != 0 ? q[0] : q[1];
    const auto& splash = q[0].normal[2] != 0 ? q[1] : q[0];
    CHECK(ring.normal[2] == 1.0f);
    CHECK(ring.position[2] == doctest::Approx(0.5f)); // Lifted off the surface.
    CHECK(splash.position[0] == doctest::Approx(5.0f));
    CHECK(splash.position[2] == doctest::Approx(0.0f).epsilon(0.01));
}

TEST_CASE("Particle rings on the ground: flat ones hung under a walking character's bone stay just over the floor") {
    auto lib = library({
        {"particles/nova.txt", "Particle { loop \"1\" spawn { particle \"ring\" burst \"1\" z \"-40\" } spawn { particle "
                               "\"waist\" burst \"1\" z \"-5\" } spawn { particle \"dot\" burst \"1\" z \"-40\" } }"},
        {"particles/ring.txt", R"(Particle { sprite "presencering" frames "60" flat "1" size "400" })"},
        {"particles/waist.txt", R"(Particle { sprite "belt" frames "60" flat "1" size "30" })"},
        {"particles/dot.txt", R"(Particle { sprite "dots" frames "60" size "3" })"},
    });
    ParticleSystem s(lib, "nova", {0, 0, 41}, 3);
    openbl::particles::SystemPlacement on;
    // The spine 38 to 42 units over feet that go up a step half way.
    for (int i = 0; i < 40; ++i) {
        const float feet = i < 20 ? 0.0f : 8.0f, spine = feet + 40.0f + 2.0f * std::sin(static_cast<float>(i));
        on.feet_z = feet;
        s.move_to({static_cast<float>(i) * 5.0f, 0, spine});
        s.set_placement(on, nullptr);
        s.advance(1.0f / 30.0f);
        for (const auto& q : quads(s)) {
            if (*q.sprite == "presencering") {
                CHECK(q.position[2] == doctest::Approx(feet + 1.0f));
            } else if (*q.sprite == "belt") {
                CHECK(q.position[2] == doctest::Approx(spine - 5.0f).epsilon(0.001));
            } else {
                CHECK(q.position[2] == doctest::Approx(spine - 40.0f).epsilon(0.001));
            }
        }
    }
    CHECK(quads(s).size() == 3);
    // With nobody's feet (a map's own effect) the ring goes with its root.
    ParticleSystem alone(lib, "nova", {0, 0, 38}, 3);
    alone.set_placement({}, nullptr);
    alone.advance(1.0f / 30.0f);
    for (const auto& q : quads(alone)) {
        if (*q.sprite == "presencering") {
            CHECK(q.position[2] == doctest::Approx(-2.0f));
        }
    }
}

TEST_CASE("Particle precipitation, volumes and ramp scale") {
    auto lib = library({
        {"particles/rain.txt", R"(Particle { loop "1" precipitation "1" spawn { particle "drop" rate "300" } })"},
        {"particles/drop.txt", R"(Particle { sprite "drop" frames "300" z_speed "-200" precipitation "1" })"},
    });
    const auto world = floor_world();
    SUBCASE("rain falls in a box around the viewer and ends at the floor") {
        ParticleSystem s(lib, "rain", {0, 0, 0});
        particles::SystemPlacement placement;
        placement.precipitation_bounds = 100;
        s.set_placement(placement, &world);
        s.set_viewer({1000, 2000, 50});
        s.advance(2.0f);
        const auto q = quads(s);
        CHECK(q.size() > 100); // Lives end at the floor (at most 0.75 s), not after 10 s.
        CHECK(q.size() < 300);
        for (const auto& d : q) {
            CHECK(std::abs(d.position[0] - 1000) <= 100);
            CHECK(std::abs(d.position[1] - 2000) <= 100);
            CHECK(d.position[2] >= 0);
            CHECK(d.position[2] <= 150);
        }
    }
    SUBCASE("the box round the player: to every side, whatever the children are, and coming along") {
        auto stars = library({
            {"particles/stars.txt", R"(Particle { loop "1" spawn { particle "star" rate "1000" } })"},
            {"particles/star.txt", R"(Particle { sprite "star" frames "60" })"},
        });
        ParticleSystem s(stars, "stars", {-5000, 0, 0});
        particles::SystemPlacement placement;
        placement.precipitation_bounds = 128;
        placement.player_box = true;
        s.set_placement(placement, &world);
        const auto round = [&](float x) {
            s.set_viewer({x, 2000, 500});
            s.advance(0.5f);
            std::array<float, 3> lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
            const auto q = quads(s);
            REQUIRE(q.size() > 400);
            for (const auto& d : q) {
                for (std::size_t k = 0; k < 3; ++k) {
                    lo[k] = std::min(lo[k], d.position[k] - std::array<float, 3>{x, 2000, 500}[k]);
                    hi[k] = std::max(hi[k], d.position[k] - std::array<float, 3>{x, 2000, 500}[k]);
                }
            }
            for (std::size_t k = 0; k < 3; ++k) {
                CHECK(lo[k] >= -128.1f);
                CHECK(lo[k] < -100);
                CHECK(hi[k] <= 128.1f);
                CHECK(hi[k] > 100);
            }
        };
        round(1000);
        round(1060); // Walked on,
        round(4000); // and thrown across the map.
    }
    SUBCASE("ramp scale 0 emits nothing") {
        ParticleSystem s(lib, "rain", {0, 0, 0});
        particles::SystemPlacement placement;
        placement.precipitation_bounds = 100;
        placement.rate_scale = 0;
        s.set_placement(placement, &world);
        s.advance(2.0f);
        CHECK(quads(s).empty());
    }
    SUBCASE("a brush's volume scales the rate: a 128-unit cube's is 1, a small one's at least 0.01") {
        CHECK(particles::volume_rate({{{0, 0, 0}, {128, 128, 128}}}) == doctest::Approx(1.0f));
        CHECK(particles::volume_rate({{{-32, 0, 0}, {32, 16, 128}}}) == doctest::Approx(0.0625f));
        CHECK(particles::volume_rate({{{0, 0, 0}, {12, 6, 20}}}) == doctest::Approx(0.01f));
        CHECK(particles::volume_rate({{{0, 0, 0}, {4096, 4096, 4096}}}) == doctest::Approx(100.0f));
        const auto drops = [&](float rate) {
            ParticleSystem s(lib, "rain", {0, 0, 0});
            particles::SystemPlacement placement;
            placement.volume = std::array<particles::Vec3, 2>{{{-50, 10, 200}, {50, 20, 300}}};
            placement.volume_rate = rate;
            s.set_placement(placement, nullptr);
            s.advance(0.5f);
            return quads(s).size();
        };
        const auto full = drops(1.0f), tenth = drops(0.1f);
        CHECK(full > 50);
        CHECK(static_cast<float>(tenth) == doctest::Approx(static_cast<float>(full) * 0.1f).epsilon(0.1));
    }
    SUBCASE("only an effect whose root is precipitation keeps to the outdoor leaves (engine.dll 0x200ced9a)") {
        auto boxes = library({
            {"particles/box.txt", R"(Particle { loop "1" spawn { particle "drop" rate "300" } })"},
            {"particles/sky.txt", R"(Particle { loop "1" precipitation "1" spawn { particle "fog" rate "300" } })"},
            {"particles/drop.txt", R"(Particle { sprite "drop" frames "300" z_speed "-200" precipitation "1" })"},
            {"particles/fog.txt", R"(Particle { sprite "fog" frames "300" })"},
        });
        particles::ParticleWorld indoors;
        indoors.outdoors = [](const particles::Vec3&) { return false; };
        const auto left = [&](std::string_view name) {
            ParticleSystem s(boxes, name, {0, 0, 0});
            particles::SystemPlacement placement;
            placement.volume = std::array<particles::Vec3, 2>{{{-50, 10, 200}, {50, 20, 300}}};
            s.set_placement(placement, &indoors);
            s.advance(0.5f);
            return quads(s).size();
        };
        CHECK(left("box") > 100); // A rain box rains anywhere, its drops marked or not.
        CHECK(left("sky") < 20);  // Under a marked root what is not marked ends too.
    }
    SUBCASE("what loops for ever does not crowd out what comes and goes") {
        auto mixed = library({
            {"particles/box.txt", R"(Particle { loop "1" spawn { particle "mist" rate "3000" } spawn { particle "drop" rate "100" } })"},
            {"particles/mist.txt", R"(Particle { loop "1" frames "50" sprite "mist" })"},
            {"particles/drop.txt", R"(Particle { sprite "drop" frames "15" z_speed "-200" })"},
        });
        ParticleSystem s(mixed, "box", {0, 0, 0});
        s.advance(4.0f);
        std::size_t drops = 0;
        for (const auto& q : quads(s)) {
            drops += *q.sprite == "drop";
        }
        CHECK(drops > 30);
        CHECK(s.particle_count() <= particles::kMaxParticlesPerSystem + 200);
    }
    SUBCASE("a volume spreads the root's children through its box") {
        ParticleSystem s(lib, "rain", {0, 0, 0});
        particles::SystemPlacement placement;
        placement.volume = std::array<particles::Vec3, 2>{{{-50, 10, 200}, {50, 20, 300}}};
        s.set_placement(placement, nullptr);
        s.advance(0.1f);
        const auto q = quads(s);
        REQUIRE(q.size() > 10);
        float lo = 1e9f, hi = -1e9f;
        for (const auto& d : q) {
            CHECK(d.position[1] >= 10);
            CHECK(d.position[1] <= 20);
            lo = std::min(lo, d.position[0]);
            hi = std::max(hi, d.position[0]);
        }
        CHECK(hi - lo > 50);
    }
}

TEST_CASE("Particle placement for the main menu: an area, a colour scale and moving") {
    auto lib = library({
        {"particles/glow.txt", R"(Particle { loop "1" spawn { particle "spot" rate "300" } })"},
        {"particles/spot.txt", R"(Particle { frames "300" sprite "spot" red "9000" green "0" blue "0" color "255" parent_speed "1" })"},
    });
    SUBCASE("children start on the parallelogram, their colour scaled") {
        ParticleSystem s(lib, "glow", {0, 0, 0});
        particles::SystemPlacement placement;
        // A corner and two edges: a 2 x 1 rectangle standing in the y-z plane at x 3.
        placement.area = std::array<particles::Vec3, 3>{{{3, -1, 0}, {0, 2, 0}, {0, 0, 1}}};
        placement.color_scale = 0.01f;
        s.set_placement(placement, nullptr);
        s.advance(0.2f);
        const auto q = quads(s);
        REQUIRE(q.size() > 20);
        for (const auto& d : q) {
            CHECK(d.position[0] == doctest::Approx(3));
            CHECK(d.position[1] >= -1);
            CHECK(d.position[1] <= 1);
            CHECK(d.position[2] >= 0);
            CHECK(d.position[2] <= 1);
            // 9000 / 255 x 0.01, unclamped.
            CHECK(d.color[0] == doctest::Approx(9000.0f / 255.0f * 0.01f));
        }
    }
    SUBCASE("children start along a character's bones (attach type Tree), by their length") {
        ParticleSystem s(lib, "glow", {0, 0, 0});
        particles::SystemPlacement placement;
        // A bone 30 long along x, and one 10 long up z from its end.
        placement.segments = {{{{0, 0, 0}, {30, 0, 0}}}, {{{30, 0, 0}, {30, 0, 10}}}};
        s.set_placement(placement, nullptr);
        s.advance(0.2f);
        const auto q = quads(s);
        REQUIRE(q.size() > 40);
        int upper = 0;
        for (const auto& d : q) {
            const bool along_x = d.position[1] == doctest::Approx(0) && d.position[2] == doctest::Approx(0) &&
                                 d.position[0] >= -0.001f && d.position[0] <= 30.001f;
            const bool up_z = d.position[0] == doctest::Approx(30) && d.position[1] == doctest::Approx(0) &&
                              d.position[2] >= 0 && d.position[2] <= 10.001f;
            CHECK((along_x || up_z));
            upper += up_z && d.position[2] > 0.01f;
        }
        // A quarter of them on the shorter bone, give or take.
        CHECK(upper > static_cast<int>(q.size()) / 10);
        CHECK(upper < static_cast<int>(q.size()) / 2);
    }
    SUBCASE("moving the system carries its children along") {
        ParticleSystem s(lib, "glow", {0, 0, 0});
        s.advance(0.2f);
        s.move_to({0, 0, 100});
        s.advance(0.1f);
        for (const auto& d : quads(s)) {
            CHECK(d.position[2] == doctest::Approx(100));
        }
    }
}

TEST_CASE("Particle following: parent_speed 1 unless given, a body's points, stopping") {
    auto lib = library({
        {"particles/aura.txt", R"(Particle { loop "1" frames "30" spawn { particle "mote" rate "300" } spawn { particle "still" rate "300" } })"},
        // No parent_speed: the engine's default, 1 (engine.dll 0x201a849c).
        {"particles/mote.txt", R"(Particle { frames "300" sprite "mote" red "255" })"},
        {"particles/still.txt", R"(Particle { frames "300" sprite "still" red "0" parent_speed "0" })"},
    });
    SUBCASE("children follow the root unless their parent_speed is 0") {
        ParticleSystem s(lib, "aura", {0, 0, 0});
        s.advance(0.2f);
        s.move_to({0, 0, 100});
        s.advance(0.05f);
        int moved = 0, stayed = 0;
        for (const auto& d : quads(s)) {
            if (d.color[0] > 0.5f) {
                CHECK(d.position[2] == doctest::Approx(100));
                ++moved;
            } else if (d.position[2] < 50) {
                ++stayed; // Born before the move.
            }
        }
        CHECK(moved > 10);
        CHECK(stayed > 10);
    }
    SUBCASE("on a body, each child keeps its point along the bones as they move") {
        ParticleSystem s(lib, "aura", {0, 0, 0});
        particles::SystemPlacement placement;
        placement.segments = {{{{0, 0, 0}, {30, 0, 0}}}};
        s.set_placement(placement, nullptr);
        s.advance(0.2f);
        std::vector<float> before;
        for (const auto& d : quads(s)) {
            if (d.color[0] > 0.5f) {
                before.push_back(d.position[0]);
            }
        }
        REQUIRE(before.size() > 10);
        // The bone turns to stand up z from the origin: a point x along it
        // is now x up.
        placement.segments = {{{{0, 0, 0}, {0, 0, 30}}}};
        s.set_placement(placement, nullptr);
        s.advance(1.0f / 30.0f);
        std::size_t i = 0;
        for (const auto& d : quads(s)) {
            if (d.color[0] > 0.5f && i < before.size()) {
                CHECK(d.position[0] == doctest::Approx(0).epsilon(0.001));
                CHECK(d.position[2] == doctest::Approx(before[i]).epsilon(0.001));
                ++i;
            }
        }
        CHECK(i == before.size());
    }
    SUBCASE("on a model attachment that does not follow (17), each stays where it was born") {
        // client.dll 0x100b14c0 places a particle only on its first update
        // (the torch's flame: a swing leaves a trail).
        ParticleSystem s(lib, "aura", {0, 0, 0});
        particles::SystemPlacement placement;
        placement.children_follow = false;
        s.set_placement(placement, nullptr);
        s.advance(0.2f);
        s.move_to({0, 0, 100});
        s.advance(0.05f);
        int born_below = 0, born_above = 0;
        for (const auto& d : quads(s)) {
            if (d.color[0] > 0.5f) {
                (d.position[2] < 50 ? born_below : born_above) += 1;
            }
        }
        CHECK(born_below > 10); // parent_speed 1, yet left where they were born.
        CHECK(born_above > 0);  // Born since the move, at the new place.
    }
    SUBCASE("stopped, one that does not loop and has no frames gives off until its second is over") {
        // (The Dragon's Breath's fire, FlameThrowerFire_Emitter: it went on
        // for the ten seconds until its effect was removed.)
        auto fire = library({
            {"particles/fire.txt", R"(Particle { loop "0" fps "30" spawn { particle "flame" rate "100" } })"},
            {"particles/flame.txt", R"(Particle { frames "3" fps "30" sprite "mote" })"},
        });
        ParticleSystem s(fire, "fire", {0, 0, 0});
        s.advance(0.1f);
        s.stop_emitting();
        s.advance(0.6f);
        CHECK(s.particle_count() > 5);
        s.advance(0.6f);
        CHECK(s.particle_count() == 0);
    }
    SUBCASE("stopped, nothing more comes and the live ones finish") {
        ParticleSystem s(lib, "aura", {0, 0, 0});
        s.advance(0.5f);
        const std::size_t live = quads(s).size();
        REQUIRE(live > 100);
        s.stop_emitting();
        CHECK(s.stopped());
        s.advance(1.0f / 30.0f);
        CHECK(quads(s).size() <= live);
        CHECK(quads(s).size() > 100);
        s.advance(12.0f); // Their 10-second lives.
        CHECK(s.particle_count() == 0);
    }
}

TEST_CASE("Particle decals: a vdecal range, and a colliding particle's real decal where it lands") {
    CHECK(particles::decal_range("decals/stains/blooda", "decals/stains/bloodg") ==
          std::vector<std::string>{"decals/stains/blooda", "decals/stains/bloodb", "decals/stains/bloodc",
                                   "decals/stains/bloodd", "decals/stains/bloode", "decals/stains/bloodf",
                                   "decals/stains/bloodg"});
    CHECK(particles::decal_range("decals/stains/blooddripa", "decals/stains/blooddripd").size() == 4);
    CHECK(particles::decal_range("decals/a", "decals/a") == std::vector<std::string>{"decals/a"});
    CHECK(particles::decal_range("x/one", "y/two") == std::vector<std::string>{"x/one", "y/two"});
    auto lib = library({
        {"particles/burst.txt", R"(Particle { frames "30" spawn { particle "drop" burst "50" phi "-90" } })"},
        {"particles/drop.txt",
         R"(Particle { frames "30" z_speed "-300" collide { decal { vdecal_first "decals/stains/blooda" vdecal_last "decals/stains/bloodc" } } })"},
    });
    // A floor at z 0.
    particles::ParticleWorld world;
    world.trace = [](const particles::Vec3& from, const particles::Vec3& to) -> std::optional<particles::ParticleHit> {
        if (from[2] >= 0.0f && to[2] < 0.0f) {
            const float t = from[2] / (from[2] - to[2]);
            return particles::ParticleHit{{from[0] + (to[0] - from[0]) * t, from[1] + (to[1] - from[1]) * t, 0.0f},
                                          {0.0f, 0.0f, 1.0f}};
        }
        return std::nullopt;
    };
    std::vector<std::string> laid;
    world.decal = [&](const std::string& material, const particles::Vec3& at, const particles::Vec3& normal) {
        CHECK(at[2] == doctest::Approx(0.0f));
        CHECK(normal[2] == doctest::Approx(1.0f));
        laid.push_back(material);
    };
    ParticleSystem s(lib, "burst", {0, 0, 50});
    s.set_placement({}, &world);
    s.advance(1.0f);
    CHECK(laid.size() == 50); // One for each drop that landed.
    for (const std::string& m : laid) {
        CHECK((m == "decals/stains/blooda" || m == "decals/stains/bloodb" || m == "decals/stains/bloodc"));
    }
}

TEST_CASE("Particle integration: Blood Boil's burst leaves its stains about a room") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    ParticleLibrary lib([&](const std::string& path) -> std::optional<std::string> {
        auto data = gfs.read(path);
        if (!data) {
            return std::nullopt;
        }
        return std::string(reinterpret_cast<const char*>(data->data()), data->size());
    });
    // A room 300 units across, floor at 0, ceiling at 200; the burst 40 up in its middle.
    particles::ParticleWorld world;
    world.trace = [](const particles::Vec3& from, const particles::Vec3& to) -> std::optional<particles::ParticleHit> {
        float best = 2.0f;
        particles::Vec3 normal{};
        for (int axis = 0; axis < 3; ++axis) {
            const float lo = axis == 2 ? 0.0f : -150.0f, hi = axis == 2 ? 200.0f : 150.0f;
            const float d = to[axis] - from[axis];
            if (d == 0.0f) {
                continue;
            }
            for (const float plane : {lo, hi}) {
                const float t = (plane - from[axis]) / d;
                if (t >= 0.0f && t <= 1.0f && t < best && ((plane == lo && d < 0) || (plane == hi && d > 0))) {
                    best = t;
                    normal = {};
                    normal[axis] = plane == lo ? 1.0f : -1.0f;
                }
            }
        }
        if (best > 1.0f) {
            return std::nullopt;
        }
        return particles::ParticleHit{
            {from[0] + (to[0] - from[0]) * best, from[1] + (to[1] - from[1]) * best, from[2] + (to[2] - from[2]) * best},
            normal};
    };
    int floor = 0, walls = 0;
    world.decal = [&](const std::string&, const particles::Vec3&, const particles::Vec3& normal) { (normal[2] > 0.5f ? floor : walls) += 1; };
    ParticleSystem s(lib, "D_Thaum_Bld_Cauldron_Explode_Tgt_Emitter", {0, 0, 40}, 11);
    REQUIRE(s.valid());
    s.set_placement({}, &world);
    for (int i = 0; i < 120; ++i) {
        s.advance(1.0f / 60.0f);
    }
    MESSAGE("Blood Boil's burst in a room 300 across: " << floor << " stains on the floor, " << walls << " on the walls");
    CHECK(floor + walls > 100);
}

TEST_CASE("Particle integration: Dominate's crown lies flat under its victim's head") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    ParticleLibrary lib([&](const std::string& path) -> std::optional<std::string> {
        auto data = gfs.read(path);
        if (!data) {
            return std::nullopt;
        }
        return std::string(reinterpret_cast<const char*>(data->data()), data->size());
    });
    // At a head 100 units up: the crown (100 across, flat) 62 below it.
    ParticleSystem s(lib, "D_Dominate_Trance_Emitter", {50, 20, 100}, 3);
    REQUIRE(s.valid());
    for (int i = 0; i < 6; ++i) {
        s.advance(1.0f / 30.0f);
    }
    std::vector<ParticleQuad> q;
    s.collect(q);
    int flat = 0;
    for (const auto& d : q) {
        if (d.normal[2] > 0.9f && d.width > 50.0f) {
            ++flat;
            MESSAGE("crown at " << d.position[0] << " " << d.position[1] << " " << d.position[2] << " size " << d.width);
            CHECK(d.position[0] == doctest::Approx(49.5f).epsilon(0.02));
            CHECK(d.position[1] == doctest::Approx(20.0f).epsilon(0.02));
            CHECK(d.position[2] == doctest::Approx(38.0f).epsilon(0.02));
        }
    }
    CHECK(flat == 1);
}

TEST_CASE("Particle integration: a projectile's emitter flown along a line leaves its trail") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    ParticleLibrary lib([&](const std::string& path) -> std::optional<std::string> {
        auto data = gfs.read(path);
        if (!data) {
            return std::nullopt;
        }
        return std::string(reinterpret_cast<const char*>(data->data()), data->size());
    });
    for (const char* name : {"D_Thaumaturgy_Bloodshot_Emitter", "D_Thaumaturgy_Bloodshot_Return_Emitter"}) {
        // 650 units a second along x for 250 units, frame by frame at 60.
        ParticleSystem s(lib, name, {0, 0, 0}, 7);
        REQUIRE(s.valid());
        const float dt = 1.0f / 60.0f;
        float x = 0;
        while (x < 250.0f) {
            x += 650.0f * dt;
            s.move_to({x, 0, 0});
            s.advance(dt);
        }
        std::vector<ParticleQuad> q;
        s.collect(q);
        float lo = 1e9f, hi = -1e9f, biggest = 0;
        int behind = 0;
        for (const auto& d : q) {
            lo = std::min(lo, d.position[0]);
            hi = std::max(hi, d.position[0]);
            biggest = std::max(biggest, std::max(d.width, d.height));
            behind += d.position[0] < x - 30.0f;
        }
        // Its children with parent_speed 0 stay where they were given off:
        // a trail back along the way, most of it behind the emitter.
        INFO(name << ": " << q.size() << " quads, x from " << lo << " to " << hi << ", biggest " << biggest);
        CHECK(behind * 2 > static_cast<int>(q.size()));
        CHECK(lo < 100.0f);
    }
}

TEST_CASE("Particle integration: every effect in the real install runs") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    ParticleLibrary lib([&](const std::string& path) -> std::optional<std::string> {
        auto data = gfs.read(path);
        if (!data) {
            return std::nullopt;
        }
        return std::string(reinterpret_cast<const char*>(data->data()), data->size());
    });
    std::size_t effects = 0, visible = 0, non_finite = 0, capped = 0;
    std::uint32_t seed = 1;
    for (const auto& path : gfs.list_files()) {
        if (!path.starts_with("particles/") || !path.ends_with(".txt")) {
            continue;
        }
        ParticleSystem s(lib, path, {0, 0, 0}, seed++);
        if (!s.valid()) {
            continue;
        }
        ++effects;
        s.advance(2.0f);
        capped += s.particle_count() >= particles::kMaxParticlesPerSystem;
        std::vector<ParticleQuad> q;
        s.collect(q);
        visible += !q.empty();
        for (const auto& p : q) {
            for (float v : {p.position[0], p.position[1], p.position[2], p.width, p.height, p.color[0], p.mask}) {
                non_finite += !std::isfinite(v);
            }
        }
    }
    MESSAGE(effects << " effects, " << visible << " with visible particles after 2 s, " << capped
                    << " at the particle cap");
    CHECK(effects > 1500);
    CHECK(non_finite == 0);
}
