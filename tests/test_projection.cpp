#include "openbl/render/projection.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <random>

using namespace openbl;

namespace {

// A depth as the graphics card has it: the clip position's z over its w, as floats.
float depth(const glm::mat4& m, const glm::vec3& p) {
    const glm::vec4 c = m * glm::vec4(p, 1.0f);
    return c.z / c.w;
}

} // namespace

// docs/RENDERING.md#depth
TEST_CASE("Projection: the depth is 1 near and 0 far, and gives the distance back") {
    const glm::mat4 p = render::perspective(glm::radians(75.0f), 16.0f / 9.0f, 2.0f, 65536.0f);
    CHECK(depth(p, {0, 0, -2.0f}) == doctest::Approx(1.0f));
    CHECK(std::abs(depth(p, {0, 0, -65536.0f})) < 1e-6f);
    for (const float z : {3.0f, 50.0f, 700.0f, 9000.0f}) {
        CHECK(p[3][2] / (depth(p, {0, 0, -z}) + p[2][2]) == doctest::Approx(z).epsilon(0.001));
    }
}

TEST_CASE("Projection: what lies a tenth of a unit off a wall stays before it") {
    // Where bp_chase_1's graffiti are, the far end of whose maps the depth
    // was too coarse for before it was reversed: a decal's corner against the
    // wall's face, whose own corners are elsewhere (a point between them).
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> turn(-30.0f, 30.0f), side(-200.0f, 200.0f);
    int behind = 0;
    for (int i = 0; i < 4000; ++i) {
        const float away = 100.0f + static_cast<float>(i);
        const glm::vec3 on(-2886.0f + side(rng), -6624.0f, -72.0f);
        const glm::vec3 eye(-2886.0f, -6624.0f + away, -220.0f);
        const float yaw = glm::radians(-90.0f + turn(rng));
        const glm::mat4 m = render::perspective(glm::radians(75.0f), 16.0f / 9.0f, 2.0f, 65536.0f) *
                            glm::lookAt(eye, eye + glm::vec3(std::cos(yaw), std::sin(yaw), 0.0f), glm::vec3(0, 0, 1));
        const glm::vec4 a = m * glm::vec4(on.x - 300.0f, on.y, on.z, 1.0f), b = m * glm::vec4(on.x + 300.0f, on.y, on.z, 1.0f);
        const float wall = (a.z + b.z) / (a.w + b.w);
        behind += depth(m, on + glm::vec3(0, 0.1f, 0)) <= wall;
    }
    CHECK(behind == 0);
}

TEST_CASE("Projection: a near plane moved onto the water") {
    const glm::mat4 p = render::perspective(glm::radians(75.0f), 1.5f, 2.0f, 65536.0f);
    // Kept: what is 50 units or more under the eye.
    const glm::mat4 o = render::oblique_projection(p, {0.0f, -1.0f, 0.0f, -50.0f});
    CHECK(depth(o, {10, -50, -200}) == doctest::Approx(1.0f));
    CHECK(depth(o, {10, -40, -200}) > 1.0f); // Clipped.
    const float near = depth(o, {10, -60, -200}), farther = depth(o, {10, -90, -300});
    CHECK(near < 1.0f);
    CHECK(near > 0.0f);
    CHECK(farther < 1.0f);
    CHECK(farther > 0.0f);
    // Farther along one ray: less.
    CHECK(depth(o, {20, -120, -400}) < near);
}

// docs/RENDERING.md#water-water, "From below"
TEST_CASE("Projection: seen from under water, a sheet in the surface's own plane is not in its reflection") {
    // Prelude II's bp_sewer_1: black water laid on the real water, at -312.
    const float z = -312.0f;
    int kept = 0, lost = 0;
    for (int i = 0; i < 2000; ++i) {
        const glm::vec3 eye(500.0f, 1960.0f, -450.0f + 0.06f * static_cast<float>(i));
        const float yaw = glm::radians(270.0f + 0.09f * static_cast<float>(i));
        const glm::mat4 view = glm::lookAt(eye, eye + glm::vec3(std::cos(yaw), std::sin(yaw), 0.0f), glm::vec3(0, 0, 1));
        glm::mat4 mirror(1.0f);
        mirror[2][2] = -1.0f;
        mirror[3][2] = 2.0f * z;
        const glm::mat4 mirrored = view * mirror;
        const glm::vec4 plane = glm::transpose(glm::inverse(mirrored)) * render::reflected_side(z, false);
        const glm::mat4 m =
            render::oblique_projection(render::perspective(glm::radians(75.0f), 1.6f, 2.0f, 65536.0f), plane) * mirrored;
        const glm::vec3 ahead = eye + 400.0f * glm::vec3(std::cos(yaw), std::sin(yaw), 0.0f);
        kept += depth(m, {ahead.x, ahead.y, z}) <= 1.0f;        // The sheet: clipped.
        lost += depth(m, {ahead.x, ahead.y, z - 1.0f}) > 1.0f; // A unit under it: seen.
    }
    CHECK(kept == 0);
    CHECK(lost == 0);
}

TEST_CASE("Projection: an eye just over water sees all of its surface") {
    CHECK(render::near_over_water(300.0f) == render::kNear);
    const float up = glm::radians(51.0f); // Half the view, bottom to top: more than the game's widest.
    for (const float height : {0.3f, 1.0f, 1.99f, 3.1f, 4.0f, 5.0f, -2.0f}) {
        for (float pitch = 0.0f; pitch <= 90.0f; pitch += 5.0f) {
            // Along the view's lowest ray, how far ahead the surface is met.
            const float down = std::sin(glm::radians(pitch)) + std::tan(up) * std::cos(glm::radians(pitch));
            CHECK(std::abs(height) / down >= render::near_over_water(height));
        }
    }
}

TEST_CASE("Projection: the eye is never past the plane its view through the water is clipped at") {
    const auto side = [](const glm::vec4& plane, float z) { return plane.z * z + plane.w; };
    for (const float height : {0.01f, 0.5f, 1.0f, 2.0f, 60.0f, -0.01f, -1.0f, -60.0f}) {
        const float z = -2403.0f, eye = z + height;
        const glm::vec4 plane = render::refracted_side(z, eye);
        CHECK(side(plane, eye) < 0.0f);
        CHECK(side(plane, z) > 0.0f);                              // The shore at the surface: kept.
        CHECK(side(plane, height > 0 ? z - 9.0f : z + 9.0f) > 0.0f); // What lies past it: kept.
    }
}
