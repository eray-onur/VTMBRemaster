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
