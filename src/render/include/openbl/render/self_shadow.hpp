#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace openbl::render {

// OpenBL's: characters shade themselves (docs/RENDERING.md#characters-shade-themselves);
// the original has none of it. A character is lit by the ambient cube and
// its local lights with nothing in their way, so an arm held before the
// chest is lit as the chest behind it, and a neck as the chin over it. Each
// light a character casts a shadow from already has a depth map of the
// character as that light sees it (docs/RENDERING.md#character-shadows);
// with Model Lighting on, the character's own draw asks those maps, and
// what lies behind something in one loses a part of that one light, softly.
// The ambient cube and the other lights are not touched. Header-only, for
// the tests; shaders/skinned.hlsl has the shader's side under the same names.

// A character's shadow lights (CharacterRenderer::kShadowLights): a map each.
inline constexpr std::size_t kSelfMaps = 3;
// A light shades the body by its share of all the light at the character
// (the lighting's two lights and the ambient cube's mean), as the
// conversation face's key light does, and not by how bright it is, as the
// shadow on the floor goes: none under the first share, whole from the
// second, and then a wholly shadowed pixel loses kSelfShade of that light.
// So in a room of even light nobody shades themselves, as there.
inline constexpr float kSelfShareStart = 0.12f;
inline constexpr float kSelfShareFull = 0.35f;
inline constexpr float kSelfShade = 0.8f;
inline float self_strength(float share) {
    const float t = std::clamp((share - kSelfShareStart) / (kSelfShareFull - kSelfShareStart), 0.0f, 1.0f);
    return kSelfShade * t * t * (3.0f - 2.0f * t);
}
// And by how far the body is from the eye: whole to kSelfNear, none from
// kSelfFar, where a limb's shadow is a few pixels of a body a fifth of the
// picture tall; a map is drawn for the body's own sake only within that.
// The distances are a view's that is 60 degrees tall: a view zoomed in
// (self_zoom over 1, from its projection's y scale) reaches as much
// further, a wider one less far.
inline constexpr float kSelfNear = 300.0f;
inline constexpr float kSelfFar = 500.0f;
inline constexpr float kSelfZoomOne = 1.7320508f; // The y scale of a projection 60 degrees tall.
inline float self_zoom(float projection_y) {
    return std::max(std::abs(projection_y), 0.01f) / kSelfZoomOne;
}
inline float self_reach(float distance, float zoom = 1.0f) {
    const float t = std::clamp((kSelfFar - distance / zoom) / (kSelfFar - kSelfNear), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
// The lookup (the shader's): the point looked up lies kSelfOffset off the
// surface along its normal; what is nearer the light than the surface's own
// plane by the first of kSelfBias shades it a little, by the second wholly
// (a step there drew the triangles of a low-poly face into its shade, whole
// ones lying behind their neighbours; the owner's report, 2026-12-29); the
// plane is the smooth normal's (self_slope), not the triangle's (a texel of the map is about three eighths of
// a unit, and a limb's roundness within the filter must not shade itself);
// the answers are weighed by a tent 2 x kSelfTent texels wide; the surface's
// own depth is taken to change by kSelfSlope a texel at most; a surface
// takes none of the shadow where the cosine to the light is under the first
// of kSelfFacing and all of it from the second.
inline constexpr float kSelfOffset = 0.2f;
inline constexpr float kSelfBias[2] = {0.35f, 1.6f};
inline constexpr int kSelfTent = 2;
inline constexpr float kSelfSlope = 2.5f;
inline constexpr float kSelfFacing[2] = {0.1f, 0.5f};

// The shader's rows for one map: a point's clip x, y and w in the light's
// view from the model's space, then (how much of the light a wholly shadowed
// pixel loses, 0 for none; which of the local lights it is; 0; the map's
// texels a side).
inline constexpr std::size_t kSelfRowFloats = 16;
inline constexpr std::size_t kSelfFloats = kSelfMaps * kSelfRowFloats;
inline std::array<float, kSelfRowFloats> self_rows(const glm::mat4& to_light, float strength, int light,
                                                   std::uint32_t texels) {
    std::array<float, kSelfRowFloats> rows{};
    for (int k = 0; k < 4; ++k) {
        rows[static_cast<std::size_t>(k)] = to_light[k][0];
        rows[4 + static_cast<std::size_t>(k)] = to_light[k][1];
        rows[8 + static_cast<std::size_t>(k)] = to_light[k][3];
    }
    rows[12] = strength;
    rows[13] = static_cast<float>(light);
    rows[15] = static_cast<float>(texels);
    return rows;
}

// How the depth of the plane the normal `n` stands on changes from a texel
// of the map to the next, across and down, at a point `uv` and `depth` in it
// (the shader's smooth_slope; `rows` a map's, self_rows).
inline glm::vec2 self_slope(const std::array<float, kSelfRowFloats>& rows, const glm::vec3& n, const glm::vec2& uv,
                            float depth) {
    const glm::vec3 a =
        glm::normalize(glm::cross(n, std::abs(n.z) < 0.7f ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0)));
    const glm::vec3 b = glm::cross(n, a);
    const auto along = [&](std::size_t row, const glm::vec3& v) {
        return rows[row * 4] * v.x + rows[row * 4 + 1] * v.y + rows[row * 4 + 2] * v.z;
    };
    const glm::vec2 ndc = uv * 2.0f - 1.0f;
    const float depth_a = along(2, a), depth_b = along(2, b);
    const glm::vec2 uv_a = glm::vec2(along(0, a), along(1, a)) - ndc * depth_a;
    const glm::vec2 uv_b = glm::vec2(along(0, b), along(1, b)) - ndc * depth_b;
    const float det = uv_a.x * uv_b.y - uv_a.y * uv_b.x;
    if (std::abs(det) < 1e-9f) {
        return {0.0f, 0.0f};
    }
    return glm::vec2(uv_b.y * depth_a - uv_a.y * depth_b, uv_a.x * depth_b - uv_b.x * depth_a) *
           (2.0f * depth / (det * rows[15]));
}

// A tent's weight for the texel `texel` texels from the point.
inline float self_tent(float texel) {
    return std::max(1.0f - std::abs(texel) / static_cast<float>(kSelfTent), 0.0f);
}

// How much of the light's way to a point the map shuts, 0 to 1, as the
// shader works it out: `at` the point in the map's texels (a texel's middle
// at a whole number and a half), `depth` its depth from the light, `slope`
// the change of the surface's own depth from a texel to the next across and
// down; `map(x, y)` a texel's depth.
template <typename Map>
float self_shadow_share(const Map& map, const glm::vec2& at, float depth, glm::vec2 slope) {
    slope = glm::clamp(slope, glm::vec2(-kSelfSlope), glm::vec2(kSelfSlope));
    const glm::vec2 st = at - 0.5f;
    const glm::vec2 first = glm::floor(st);
    const glm::vec2 f = st - first;
    float sum = 0.0f;
    for (int j = 1 - kSelfTent; j <= kSelfTent; ++j) {
        for (int i = 1 - kSelfTent; i <= kSelfTent; ++i) {
            const glm::vec2 o = glm::vec2(static_cast<float>(i), static_cast<float>(j)) - f;
            const float own = depth - kSelfBias[0] + slope.x * o.x + slope.y * o.y;
            const float nearer = own - map(static_cast<int>(first.x) + i, static_cast<int>(first.y) + j);
            sum += std::clamp(nearer / (kSelfBias[1] - kSelfBias[0]), 0.0f, 1.0f) * self_tent(o.x) * self_tent(o.y);
        }
    }
    return sum / static_cast<float>(kSelfTent * kSelfTent);
}

} // namespace openbl::render
