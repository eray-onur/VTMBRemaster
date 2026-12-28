#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace openbl::render {

// OpenBL's: a body's ambient shadow (docs/RENDERING.md#the-bodys-ambient-shadow);
// the original has none of it. What a body hides of the light from all round
// darkens what is near it: the floor under it, the seat it sits on, the wall
// it leans against. The body is its posed hitboxes, each a capsule, so it is
// shaped as the body lies, sits or stands. Header-only, for the tests;
// shaders/shadow.hlsl has the shader's side under the same names.

// At most so many capsules a body (people have 15 to 20 hitboxes); the largest are kept.
inline constexpr std::size_t kBodyCapsules = 24;
// How much of the light from all round what is hidden counts for: more than
// its part of the half sphere, as a room's light comes from above more than
// from the sides, where a standing body hides little.
inline constexpr float kBodyGain = 2.5f;
// Gone this far from a capsule's axis.
inline constexpr float kBodyReach = 48.0f;

struct BodyCapsule {
    glm::vec3 a{0.0f}, b{0.0f}; // Its axis' ends, in the world.
    float radius = 0.0f;
};

// The capsule in a box given by its middle and its three half edges as
// vectors: along the longest, as thick as the other two are on average.
inline BodyCapsule body_capsule(const glm::vec3& centre, const std::array<glm::vec3, 3>& half) {
    std::array<float, 3> size{glm::length(half[0]), glm::length(half[1]), glm::length(half[2])};
    std::size_t axis = 0;
    for (std::size_t k = 1; k < 3; ++k) {
        axis = size[k] > size[axis] ? k : axis;
    }
    const float r = std::sqrt(std::max(size[(axis + 1) % 3] * size[(axis + 2) % 3], 1e-4f));
    const glm::vec3 along = size[axis] > 1e-4f ? half[axis] / size[axis] : glm::vec3(0.0f, 0.0f, 1.0f);
    const float reach = std::max(size[axis] - r, 0.01f);
    return {centre - along * reach, centre + along * reach, r};
}

// How much of the half sphere over a surface at `p`, facing `n`, the capsule
// hides, by the cosine to the surface: the larger of its axis seen as a thin
// strip as wide as it is (exact for one far off), over the part of it above
// the surface, and of the ball at the axis' nearest point.
inline float capsule_hides(const glm::vec3& p, const glm::vec3& n, const BodyCapsule& c) {
    const glm::vec3 v = c.a - p;
    const float length = std::max(glm::length(c.b - c.a), 1e-3f);
    const glm::vec3 u = (c.b - c.a) / length;
    const float r2 = c.radius * c.radius;
    const float along = glm::dot(v, u);
    const float height = glm::dot(n, v), rise = glm::dot(n, u); // Over the surface at s along it: height + rise s.
    const glm::vec3 w = v + u * std::clamp(-along, 0.0f, length);
    const float d2 = glm::dot(w, w), near2 = std::max(d2, r2);
    const float ball = std::max(glm::dot(n, w), 0.0f) * r2 / (near2 * std::sqrt(near2));
    float s0 = 0.0f, s1 = length;
    if (rise > 1e-4f) {
        s0 = std::max(s0, -height / rise);
    } else if (rise < -1e-4f) {
        s1 = std::min(s1, -height / rise);
    }
    float strip = 0.0f;
    if (s1 > s0 && height + rise * 0.5f * (s0 + s1) > 0.0f) {
        const float h2 = std::max(glm::dot(v, v) - along * along, r2), h = std::sqrt(h2);
        const float at = height - rise * along; // The height at the axis' nearest point to p.
        const auto f = [&](float t) {
            const float q = 1.0f / (t * t + h2);
            return (at * (t * q + std::atan(t / h) / h) / h2 - rise * q) * 0.5f;
        };
        strip = 2.0f * c.radius * h * 0.31830989f * (f(s1 + along) - f(s0 + along));
    }
    const float left = std::clamp(1.0f - std::sqrt(d2) / kBodyReach, 0.0f, 1.0f);
    return std::max(ball, strip) * left * left * (3.0f - 2.0f * left);
}

// And a whole body, 0 to under 1.
inline float body_hides(const glm::vec3& p, const glm::vec3& n, const std::vector<BodyCapsule>& body) {
    float sum = 0.0f;
    for (const BodyCapsule& c : body) {
        sum += capsule_hides(p, n, c);
    }
    return 1.0f - std::exp(-kBodyGain * sum);
}

} // namespace openbl::render
