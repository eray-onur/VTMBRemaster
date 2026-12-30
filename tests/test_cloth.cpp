#include "openbl/anim/cloth.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace openbl;
using anim::ClothCapsule;
using anim::ClothSettings;
using anim::ClothSimulation;
using anim::ClothSphere;
using anim::Vec3;

namespace {

// A pendulum: particle 0 attached, particle 1 free, 4 units apart, as the
// model files store it (attached end weight 0, the other -2); gravity scale 1.
formats::MdlCloth pendulum() {
    formats::MdlCloth cloth;
    cloth.parameter = 1.0f;
    cloth.particles = {0, 1};
    cloth.attached_particles = 1;
    cloth.constraints.push_back({0, 1, 0.0f, -2.0f, 16.0f});
    cloth.primary_constraints = 1;
    return cloth;
}

// One free triangle, no constraints, no gravity: only collisions move it.
formats::MdlCloth triangle() {
    formats::MdlCloth cloth;
    cloth.particles = {0, 1, 2};
    cloth.triangles.push_back({0, 1, 2});
    return cloth;
}

float distance(const Vec3& a, const Vec3& b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

void run(ClothSimulation& sim, float seconds, float fps, std::span<const Vec3> skinned) {
    for (int i = 0; i < static_cast<int>(seconds * fps + 0.5f); ++i) {
        sim.update(1.0f / fps, skinned, {}, {});
    }
}

} // namespace

TEST_CASE("Cloth: a free particle hangs below its attached neighbour at the rest length") {
    // Starts sideways; gravity swings it down and the damping settles it.
    const std::vector<Vec3> skinned{{0, 0, 0}, {4, 0, 0}};
    ClothSimulation sim(pendulum(), skinned);
    run(sim, 3.0f, 60.0f, skinned);
    const auto& p = sim.positions();
    CHECK(p[0] == Vec3{0, 0, 0});
    CHECK(distance(p[0], p[1]) == doctest::Approx(4.0f).epsilon(0.01));
    CHECK(p[1][2] < -3.95f);
    CHECK(std::abs(p[1][0]) < 0.1f);
}

TEST_CASE("Cloth: gravity is 384 units/s² times the piece's scale, motion kept 0.97 a substep") {
    formats::MdlCloth cloth;
    cloth.particles = {0};
    cloth.parameter = 2.0f;
    const std::vector<Vec3> skinned{{0, 0, 0}};
    ClothSimulation sim(cloth, skinned);
    // One substep from rest: 768 × (1/300)² down.
    sim.update(1.0f / 300.0f, skinned, {}, {});
    CHECK(sim.positions()[0][2] == doctest::Approx(-768.0f / 90000.0f));
    // Falling on, each substep's drop tends to g h² / (1 - 0.97).
    run(sim, 2.0f, 300.0f, skinned);
    const float before = sim.positions()[0][2];
    sim.update(1.0f / 300.0f, skinned, {}, {});
    CHECK(before - sim.positions()[0][2] == doctest::Approx(768.0f / 90000.0f / 0.03f).epsilon(0.001));
}

TEST_CASE("Cloth: the original's frame takes ceil(300 dt) substeps, at most 30") {
    const std::vector<Vec3> skinned{{0, 0, 0}, {4, 0, 0}};
    ClothSettings original;
    original.whole_substeps = false;
    // 15 ms is ceil(4.5) = 5 substeps of 3 ms: as five frames of 3 ms (each
    // ceil(0.9) = 1). (A float 1/60 is a hair over 5/300: six substeps.)
    ClothSimulation a(pendulum(), skinned, original);
    ClothSimulation b(pendulum(), skinned, original);
    a.update(0.015f, skinned, {}, {});
    for (int i = 0; i < 5; ++i) {
        b.update(0.003f, skinned, {}, {});
    }
    CHECK(a.positions()[1][0] == doctest::Approx(b.positions()[1][0]).epsilon(1e-5));
    CHECK(a.positions()[1][2] == doctest::Approx(b.positions()[1][2]).epsilon(1e-5));
    // A fifth of a second is 30 substeps of 1/150, not 60 of 1/300: as 30
    // frames of 1/150 at 150 substeps a second (whole substeps or not).
    ClothSettings slow;
    slow.substep_rate = 150.0f;
    ClothSimulation c(pendulum(), skinned);
    ClothSimulation d(pendulum(), skinned, slow);
    c.update(0.2f, skinned, {}, {});
    run(d, 0.2f, 150.0f, skinned);
    CHECK(c.positions()[1][2] == doctest::Approx(d.positions()[1][2]).epsilon(1e-4));
}

TEST_CASE("Cloth: whole substeps make the cloth the same at any frame rate (OpenBL's)") {
    // A pendulum let go sideways while its skeleton walks along y: drawn at
    // 60 frames a second (five substeps of 1/300 a frame, as the original's)
    // and at an uneven 250 to 1000, it swings the same.
    const auto walk = [](float t) { return std::vector<Vec3>{{0, 60.0f * t, 0}, {4, 60.0f * t, 0}}; };
    ClothSimulation steady(pendulum(), walk(0));
    ClothSimulation fast(pendulum(), walk(0));
    ClothSimulation fast_original(pendulum(), walk(0), [] {
        ClothSettings s;
        s.whole_substeps = false;
        return s;
    }());
    for (int i = 1; i <= 30; ++i) {
        const float t = static_cast<float>(i) / 60.0f;
        steady.update(1.0f / 60.0f, walk(t), {}, {});
    }
    const float frames[] = {0.001f, 0.004f, 0.0025f, 0.0012f, 0.0033f};
    float t = 0.0f;
    for (int i = 0; t < 0.5f - 1e-6f; ++i) {
        const float dt = std::min(frames[i % 5], 0.5f - t);
        t += dt;
        fast.update(dt, walk(t), {}, {});
        fast_original.update(dt, walk(t), {}, {});
    }
    const Vec3 a = steady.positions()[1], b = fast.positions()[1], c = fast_original.positions()[1];
    CHECK(distance(a, b) < 0.05f);
    // The original's rule at those rates swings otherwise.
    CHECK(distance(a, c) > 0.5f);
    // Drawn on the skeleton however many substeps the frame took.
    CHECK(fast.positions()[0][1] == doctest::Approx(30.0f));
    fast.update(0.001f, walk(0.501f), {}, {}); // Too short for a substep.
    CHECK(fast.positions()[0][1] == doctest::Approx(30.06f));
}

TEST_CASE("Cloth: attached particles move with the skeleton through the frame") {
    std::vector<Vec3> skinned{{0, 0, 0}, {0, 0, -4}};
    ClothSimulation sim(pendulum(), skinned);
    skinned[0] = {10, 0, 0};
    sim.update(1.0f / 60.0f, skinned, {}, {});
    CHECK(sim.positions()[0] == Vec3{10, 0, 0});
    // The free end is dragged along, still 4 from it.
    CHECK(sim.positions()[1][0] > 5.0f);
    CHECK(distance(sim.positions()[0], sim.positions()[1]) == doctest::Approx(4.0f).epsilon(0.01));
}

TEST_CASE("Cloth: a moving body leaves its cloth trailing") {
    // The world-space part: the skeleton walks along x at 100 units/s; the
    // free end hangs behind it, then swings back under once it stops.
    std::vector<Vec3> skinned{{0, 0, 0}, {0, 0, -4}};
    ClothSimulation sim(pendulum(), skinned);
    for (int i = 0; i < 30; ++i) {
        skinned[0][0] += 100.0f / 60.0f;
        skinned[1][0] += 100.0f / 60.0f;
        sim.update(1.0f / 60.0f, skinned, {}, {});
    }
    CHECK(sim.positions()[1][0] < skinned[0][0] - 1.0f);
    run(sim, 2.0f, 60.0f, skinned);
    CHECK(sim.positions()[1][0] == doctest::Approx(skinned[0][0]).epsilon(0.01));
}

TEST_CASE("Cloth: the second constraint group only keeps particles apart") {
    // Free particles 1 and 2 hang from attached 0; the second-group pair (1, 2)
    // may not come closer than 2 units (rest 4 squared) but may move apart.
    formats::MdlCloth cloth;
    cloth.parameter = 1.0f;
    cloth.particles = {0, 1, 2};
    cloth.attached_particles = 1;
    cloth.constraints = {{0, 1, 0.0f, -2.0f, 4.0f}, {0, 2, 0.0f, -2.0f, 4.0f}, {1, 2, 1.0f, -1.0f, 4.0f}};
    cloth.primary_constraints = 2;
    // Starts spread 4 apart: gravity brings them together until 2 apart.
    const std::vector<Vec3> skinned{{0, 0, 0}, {-2, 0, 0}, {2, 0, 0}};
    ClothSimulation sim(cloth, skinned);
    run(sim, 3.0f, 60.0f, skinned);
    CHECK(distance(sim.positions()[1], sim.positions()[2]) == doctest::Approx(2.0f).epsilon(0.05));
    // Without gravity, spread apart it stays apart (no pull together).
    cloth.parameter = 0.0f;
    ClothSimulation spread(cloth, skinned);
    spread.update(1.0f / 60.0f, skinned, {}, {});
    CHECK(distance(spread.positions()[1], spread.positions()[2]) == doctest::Approx(4.0f).epsilon(1e-4));
}

TEST_CASE("Cloth: a triangle's other corners are pushed out to the collider's plane under its first") {
    // A capsule along x at z 0, radius 2; the first corner 1 unit above it.
    // The plane touching the capsule under it is z = 2: the corner behind it
    // comes out to it, the one in front stays, and the first never moves.
    const std::vector<Vec3> skinned{{0, 0, 3}, {1, 0, 1.5f}, {-1, 0, 2.5f}};
    const ClothCapsule capsule{{-5, 0, 0}, {5, 0, 0}, 2.0f};
    ClothSimulation sim(triangle(), skinned);
    sim.update(1.0f / 300.0f, skinned, std::span(&capsule, 1), {});
    CHECK(sim.positions()[0][2] == doctest::Approx(3.0f));
    CHECK(sim.positions()[1][2] == doctest::Approx(2.0f));
    CHECK(sim.positions()[2][2] == doctest::Approx(2.5f));
    // Past the capsule's end its round cap does the same; and a sphere.
    const std::vector<Vec3> beyond{{8, 0, 0}, {6.5f, 0, 0.5f}, {8, 0, 2}};
    const ClothCapsule short_capsule{{-5, 0, 0}, {5, 0, 0}, 2.0f};
    ClothSimulation cap(triangle(), beyond);
    cap.update(1.0f / 300.0f, beyond, std::span(&short_capsule, 1), {});
    CHECK(cap.positions()[1][0] == doctest::Approx(7.0f)); // The plane x = 5 + 2.
    const ClothSphere sphere{{0, 0, 0}, 2.0f};
    ClothSimulation ball(triangle(), skinned);
    ball.update(1.0f / 300.0f, skinned, {}, std::span(&sphere, 1));
    CHECK(ball.positions()[1][2] == doctest::Approx(2.0f));
}

TEST_CASE("Cloth: colliders sweep from last frame's place over the substeps") {
    // A capsule along y crosses the triangle between two frames: at the
    // middle substep it stands under the first corner and lifts the others.
    const std::vector<Vec3> skinned{{0, 0, 1}, {0.5f, 0, 0.2f}, {-0.5f, 0, 0.2f}};
    const ClothCapsule before{{-10, -5, 0}, {-10, 5, 0}, 1.0f};
    const ClothCapsule after{{10, -5, 0}, {10, 5, 0}, 1.0f};
    ClothSettings original; // Two even substeps in the 1.5/300 frame.
    original.whole_substeps = false;
    ClothSimulation swept(triangle(), skinned, original);
    swept.update(1.0f / 300.0f, skinned, std::span(&before, 1), {});
    swept.update(1.5f / 300.0f, skinned, std::span(&after, 1), {}); // Two substeps: half way, then there.
    // Lifted to z 1 at the first, then carried on up by the push's motion.
    CHECK(swept.positions()[1][2] > 1.0f);
    CHECK(swept.positions()[2][2] > 1.0f);
    // Seen first where it ends, it touches nothing.
    ClothSimulation sudden(triangle(), skinned, original);
    sudden.update(1.5f / 300.0f, skinned, std::span(&after, 1), {});
    CHECK(sudden.positions()[1][2] == doctest::Approx(0.2f));
}

TEST_CASE("Cloth: a long frame or a teleport starts the piece again from its skinned shape") {
    std::vector<Vec3> skinned{{0, 0, 0}, {4, 0, 0}};
    // A frame over a quarter of a second: as a new piece given that frame.
    ClothSimulation a(pendulum(), skinned);
    run(a, 0.5f, 60.0f, skinned);
    a.update(0.3f, skinned, {}, {});
    ClothSimulation b(pendulum(), skinned);
    b.update(0.3f, skinned, {}, {});
    CHECK(a.positions()[1] == b.positions()[1]);
    // OpenBL's: the skeleton jumping 100 units does not drag the cloth across.
    formats::MdlCloth still = pendulum();
    still.parameter = 0.0f;
    skinned = {{0, 0, 0}, {0, 0, -4}};
    ClothSimulation c(still, skinned);
    skinned = {{100, 0, 0}, {100, 0, -4}};
    c.update(1.0f / 60.0f, skinned, {}, {});
    CHECK(c.positions()[1][0] == doctest::Approx(100.0f));
    CHECK(c.positions()[1][2] == doctest::Approx(-4.0f));
    // restart(): made anew where the skeleton is.
    skinned = {{-50, 0, 0}, {-50, 0, -4}};
    c.restart(skinned);
    CHECK(c.positions()[1][0] == doctest::Approx(-50.0f));
}

TEST_CASE("Cloth: normals per particle, from the edge triangles and not the collisions' triangles") {
    formats::MdlCloth cloth;
    cloth.particles = {0, 1, 2, 3, 4};
    cloth.edges = {{0, 1}, {0, 2}, {1, 3}};
    cloth.edge_triangles.push_back({0, 1, 0, 1, 2}); // The floor: up.
    cloth.edge_triangles.push_back({1, 2, 1, 3, 2}); // A wall on its far edge: facing +x.
    cloth.edge_triangles.push_back({0, 9, 0, 1, 2}); // No such edge: left out.
    cloth.triangles.push_back({0, 2, 1});            // Turned the other way: takes no part.
    const std::vector<Vec3> skinned{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 0, 1}, {5, 5, 5}};
    ClothSimulation sim(cloth, skinned);
    const auto n = sim.normals();
    CHECK(n[0][2] == doctest::Approx(1.0f));
    CHECK(n[3][0] == doctest::Approx(1.0f));
    CHECK(n[1][0] == doctest::Approx(std::sqrt(0.5f)));
    CHECK(n[1][2] == doctest::Approx(std::sqrt(0.5f)));
    CHECK(n[4] == Vec3{}); // In no triangle.
}
