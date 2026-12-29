#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include "openbl/render/projection.hpp"
#include "openbl/render/prop_lighting.hpp"

namespace openbl::render {

// OpenBL's conversation face (docs/RENDERING.md#the-conversation-face); the
// original has none of it. The one the player talks to is seen close up, and
// a head lit by the ambient cube and two lights with nothing in their way is
// lit under its chin, beside its nose and under its hair as on its brow. With
// the Remaster page's Conversation Face on, that one character's head is
// drawn into a depth map as its key light sees it, and the key light is
// taken off what lies behind something in that map, softly; its eyes are
// shaded under the upper lid and round the iris, and its lenses give light
// back as glass does. Header-only, for the tests; shaders/skinned.hlsl has
// the shader's side under the same names.

inline constexpr float kFaceRadius = 13.0f;        // Units round the head's middle the key light's map holds.
inline constexpr std::uint32_t kFaceMapSize = 288; // Its texels per side (about an eleventh of a unit each).
inline constexpr float kFaceHeadDrop = 1.5f;       // The head's middle lies this far under its eyes.
inline constexpr float kFaceEase = 0.3f;           // Seconds: how quickly the face's shading comes and goes.
inline constexpr float kFaceSunDistance = 512.0f;  // A directional light is seen from this far along it.
// The key light's shadow by its share of all the light at the character: none
// under the first share, whole from the second; and how much of the key
// light a wholly shadowed pixel loses then.
inline constexpr float kFaceShareStart = 0.12f;
inline constexpr float kFaceShareFull = 0.35f;
inline constexpr float kFaceShade = 0.85f;
// The lookup (the shader's): the point looked up lies kFaceOffset off the
// surface along its normal; what is nearer the light than the surface's own
// plane by the first of kFaceBias shades it a little, by the second wholly
// (a step there drew the triangles of a face into its shade); the answers are weighed by a tent 2 x
// kFaceTent texels wide; a surface takes none of the shadow where the
// cosine to the light is under the first of kFaceFacing and all of it from
// the second.
inline constexpr float kFaceOffset = 0.15f;
inline constexpr float kFaceBias[2] = {0.12f, 0.6f};
inline constexpr int kFaceTent = 3;
inline constexpr float kFaceFacing[2] = {0.05f, 0.4f};
// A tent's weight for the texel `texel` texels from the point (whole
// numbers apart; over all texels the weights add up to kFaceTent).
inline float face_tent(float texel) {
    return std::max(1.0f - std::abs(texel) / static_cast<float>(kFaceTent), 0.0f);
}
// A lens: what its two faces give back head on (the shader's kLensMirror).
inline constexpr float kLensMirror = 0.08f;
// The eye (the shader's kLid*, kLimbal*): the upper lid's shade begins this
// far up the eyeball from its middle (in radii, along the model's up) and is
// whole by there, taking that much of the eye's light; the ring round the
// iris darkens the iris's own colour by that much from the first share of
// the iris texture's half width to the second (the game's irises are painted
// out to 0.7 of it, a light rim at their edge, and fade out by 0.84).
inline constexpr float kLidFrom = 0.05f;
inline constexpr float kLidTo = 0.55f;
inline constexpr float kLidShade = 0.45f;
inline constexpr float kLimbalFrom = 0.46f;
inline constexpr float kLimbalTo = 0.72f;
inline constexpr float kLimbalShade = 0.4f;

inline float face_luminance(const std::array<float, 3>& c) {
    return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
}

// The face's key light: the local light that brings the most to the
// character, and how dark its shadow is.
struct FaceKey {
    int light = -1;     // Which of the lighting's local lights; -1: none casts.
    float shade = 0.0f; // The share of that light a wholly shadowed pixel loses.
};
inline FaceKey face_key(const ModelLighting& lit) {
    float sum = 0.0f;
    for (const auto& c : lit.cube.color) {
        sum += face_luminance(c) / 6.0f;
    }
    FaceKey key;
    float best = 0.0f;
    for (std::size_t j = 0; j < lit.lights.size(); ++j) {
        if (lit.lights[j].type == LocalLight::Type::None) {
            continue;
        }
        const float a = face_luminance(lit.arriving[j]);
        sum += a;
        if (a > best) {
            best = a;
            key.light = static_cast<int>(j);
        }
    }
    if (key.light < 0 || sum <= 1e-6f) {
        return {};
    }
    const float t = std::clamp((best / sum - kFaceShareStart) / (kFaceShareFull - kFaceShareStart), 0.0f, 1.0f);
    key.shade = kFaceShade * t * t * (3.0f - 2.0f * t);
    return key.shade > 0.0f ? key : FaceKey{};
}

// The key light's view of the head: a perspective view from where the light
// is (a directional one from far along it; one inside the head's reach from
// just outside it) that just holds kFaceRadius round `centre`. Clip space's
// +Y is down, as the other views'; a point's depth from the light is its clip w.
struct FaceView {
    glm::mat4 view_projection{1.0f};
    float distance = 0.0f; // From the view's eye to the head's middle.
    float span = 0.0f;     // Texture coordinates per unit across, at unit depth.
};
inline FaceView face_view(const LocalLight& light, const glm::vec3& centre) {
    glm::vec3 from;
    if (light.type == LocalLight::Type::Directional) {
        from = centre - glm::vec3(light.direction[0], light.direction[1], light.direction[2]) * kFaceSunDistance;
    } else {
        from = glm::vec3(light.position[0], light.position[1], light.position[2]);
    }
    glm::vec3 along = centre - from;
    float distance = glm::length(along);
    along = distance > 1e-3f ? along / distance : glm::vec3(0.0f, 0.0f, -1.0f);
    if (distance < kFaceRadius + 6.0f) {
        distance = kFaceRadius + 6.0f;
        from = centre - along * distance;
    }
    const glm::vec3 up = std::abs(along.z) < 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
    glm::mat4 projection = perspective(2.0f * std::asin(kFaceRadius / distance), 1.0f, distance - kFaceRadius,
                                       distance + kFaceRadius);
    projection[1][1] *= -1.0f;
    FaceView v;
    v.view_projection = projection * glm::lookAt(from, centre, up);
    v.distance = distance;
    v.span = 0.5f * projection[0][0];
    return v;
}

// How much of the eye's light the upper lid leaves at a point `height` up
// the eyeball from its middle (in radii), the face shown by `weight`.
inline float lid_light(float height, float weight) {
    const float t = std::clamp((height - kLidFrom) / (kLidTo - kLidFrom), 0.0f, 1.0f);
    return 1.0f - kLidShade * weight * t * t * (3.0f - 2.0f * t);
}

// How much of the iris's colour the ring round it leaves at `r`, the
// distance from the iris texture's middle in half widths.
inline float limbal_light(float r, float weight) {
    const float t = std::clamp((r - kLimbalFrom) / (kLimbalTo - kLimbalFrom), 0.0f, 1.0f);
    return 1.0f - kLimbalShade * weight * t * t * (3.0f - 2.0f * t);
}

// A character material that is a lens: named so, or a pair of shades or a
// visor; a pair of glasses only when it is see-through (the others are the
// frames).
inline bool lens_name(std::string_view lower, bool translucent) {
    if (lower.rfind("models/character/", 0) != 0) {
        return false;
    }
    const std::size_t slash = lower.rfind('/');
    const std::string_view file = lower.substr(slash + 1);
    if (file.find("spec") != std::string_view::npos) {
        return false; // A specular mask's own material.
    }
    return file.find("lens") != std::string_view::npos || file.find("shades") != std::string_view::npos ||
           file.find("visor") != std::string_view::npos ||
           (translucent && file.find("glasses") != std::string_view::npos);
}

} // namespace openbl::render
