#include "openbl/render/body_shade.hpp"

#include <doctest/doctest.h>

#include <cmath>

using namespace openbl;

namespace {

const glm::vec3 kUp{0.0f, 0.0f, 1.0f};

// What of the half sphere over `p` the capsule hides, counted over many directions.
float counted(const glm::vec3& p, const glm::vec3& n, const render::BodyCapsule& c) {
    const glm::vec3 side = glm::normalize(glm::cross(n, std::abs(n.z) < 0.9f ? kUp : glm::vec3(1, 0, 0)));
    const glm::vec3 other = glm::cross(n, side);
    int hit = 0;
    constexpr int kRings = 200, kTurns = 400;
    for (int i = 0; i < kRings; ++i) {
        for (int j = 0; j < kTurns; ++j) {
            const float r = std::sqrt((static_cast<float>(i) + 0.5f) / kRings);
            const float a = 6.2831853f * (static_cast<float>(j) + 0.5f) / kTurns;
            const glm::vec3 d = side * (r * std::cos(a)) + other * (r * std::sin(a)) + n * std::sqrt(1.0f - r * r);
            // The least distance between the ray and the axis.
            const glm::vec3 u = c.b - c.a, w = p - c.a;
            const float uu = glm::dot(u, u), du = glm::dot(d, u), dw = glm::dot(d, w), uw = glm::dot(u, w);
            float least = 1e30f;
            const auto take = [&](float s) {
                s = std::clamp(s, 0.0f, 1.0f);
                const float t = std::max(glm::dot(c.a + u * s - p, d), 0.0f);
                least = std::min(least, glm::length(p + d * t - c.a - u * s));
            };
            const float det = uu - du * du;
            if (det > 1e-6f) {
                take((uw - du * dw) / det);
            }
            take(0.0f);
            take(1.0f);
            hit += least < c.radius;
        }
    }
    return static_cast<float>(hit) / (kRings * kTurns);
}

// Without the fade over the reach.
float whole(const glm::vec3& p, const glm::vec3& n, const render::BodyCapsule& c) {
    const glm::vec3 u = c.b - c.a;
    const float s = std::clamp(glm::dot(p - c.a, u) / glm::dot(u, u), 0.0f, 1.0f);
    const float t = 1.0f - glm::length(p - c.a - u * s) / render::kBodyReach;
    return render::capsule_hides(p, n, c) / (t * t * (3.0f - 2.0f * t));
}

} // namespace

TEST_CASE("a body's ambient shadow: a hitbox is a capsule along its longest side") {
    const auto c = render::body_capsule({10, 0, 5}, {glm::vec3(0, 4, 0), glm::vec3(12, 0, 0), glm::vec3(0, 0, 4)});
    CHECK(c.radius == doctest::Approx(4.0f));
    CHECK(std::abs(c.b.x - c.a.x) == doctest::Approx(16.0f));
    CHECK(c.a.z == doctest::Approx(5.0f));
    // A cube is a ball, not a broken axis.
    const auto ball = render::body_capsule({0, 0, 0}, {glm::vec3(3, 0, 0), glm::vec3(0, 3, 0), glm::vec3(0, 0, 3)});
    CHECK(ball.radius == doctest::Approx(3.0f));
    CHECK(glm::length(ball.b - ball.a) < 0.1f);
}

TEST_CASE("a body's ambient shadow: what a capsule hides is near what counting finds") {
    const render::BodyCapsule lying{{-20, 0, 8}, {20, 0, 8}, 5.0f}, standing{{0, 0, 6}, {0, 0, 66}, 6.0f},
        leaning{{0, 0, 10}, {15, 5, 45}, 4.0f};
    const struct {
        render::BodyCapsule c;
        glm::vec3 p, n;
    } cases[] = {
        {lying, {0, 0, 0}, kUp},       {lying, {0, 12, 0}, kUp},          {lying, {24, 0, 0}, kUp},
        {standing, {14, 0, 0}, kUp},   {standing, {24, 0, 0}, kUp},       {standing, {12, 0, 30}, {-1, 0, 0}},
        {leaning, {12, -8, 0}, kUp},   {leaning, {20, 0, 20}, {-1, 0, 0}},
    };
    for (const auto& k : cases) {
        const float want = counted(k.p, k.n, k.c), got = whole(k.p, k.n, k.c);
        INFO(k.p.x, " ", k.p.y, " ", k.p.z, ": ", got, " of ", want);
        CHECK(std::abs(got - want) < std::max(0.05f, 0.35f * want));
    }
}

TEST_CASE("a body's ambient shadow: nothing behind a surface, nothing far off, never whole, no steps") {
    const std::vector<render::BodyCapsule> body{
        {{0, 0, 12}, {0, 0, 60}, 7.0f}, {{4, 4, 3}, {4, 4, 30}, 4.0f}, {{-4, 4, 3}, {-4, 4, 30}, 4.0f}};
    // The ceiling of the room below, and the far side of a wall beside it, look away.
    CHECK(render::body_hides({0, 0, -8}, {0, 0, -1}, body) == 0.0f);
    CHECK(render::body_hides({20, 0, 30}, {1, 0, 0}, body) == 0.0f);
    CHECK(render::body_hides({80, 0, 0}, kUp, body) == 0.0f);
    CHECK(render::body_hides({0, 0, 0}, kUp, body) > 0.6f);
    float last = render::body_hides({-70, 1.3f, 0}, kUp, body), most = 0.0f;
    for (float x = -70.0f; x < 70.0f; x += 0.25f) { // Across the floor, under the body and out again.
        const float now = render::body_hides({x, 1.3f, 0}, kUp, body);
        CHECK(now < 1.0f);
        CHECK(now >= 0.0f);
        most = std::max(most, std::abs(now - last));
        last = now;
    }
    CHECK(most < 0.05f);
}
