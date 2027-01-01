#pragma once

// OpenBL's lamp shadows on models (docs/RENDERING.md#lamp-shadows). A prop
// or a character is lit by an ambient cube and by local lights its shader
// works out at each pixel (prop_lighting.hpp). Where one of those lights is
// one of the lamps that cast shadows this frame (render/lamp_shadows.hpp),
// the shader asks that lamp's depth map how much of the lamp's light
// something keeps from the pixel and takes that share out of that one
// light. The light is the shader's own and not a baked one, so nothing is
// estimated, as it is for the world's lightmaps. A casting lamp that lights
// the model through its ambient cube alone (ModelLighting::in_cube) has the
// share it brings there taken out of the cube. Header-only: what says
// which light is which lamp, and the rows the shaders read.

#include "openbl/formats/bsp.hpp"
#include "openbl/render/prop_lighting.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace openbl::render {

constexpr std::size_t kLampMaps = 4; // LampShadows::kMaps.
constexpr std::size_t kLampRows = 9; // LampShadows::kRows: float4 rows a lamp.
// LampShadows::rows(): a spot's view and projection (4 rows, row-major; a
// bulb's: the point from it along the world's axes, in the first, second and
// fourth), origin and reach, intensity and weight (0: it casts nothing), attenuation
// and inner cone (inner_cone in lamp_caster.hpp: over 1.5 for six views, a bulb's or a wide spot's), direction and outer cone, the projection's [2][2] and [3][2].
constexpr std::size_t kLampFloats = kLampMaps * kLampRows * 4;
using LampRows = std::array<float, kLampFloats>;

// How far a map's lamp reaches: its radius, or where its light falls to
// kReachCutoff (lightmap units; an unlit room's ambient is about 0.05),
// within kMinReach and kMaxReach.
constexpr float kMinReach = 160.0f;
constexpr float kMaxReach = 1400.0f;
constexpr float kReachCutoff = 0.08f;
inline float light_reach(const formats::BspWorldLight& light) {
    if (light.radius > 0.0f) {
        return std::clamp(light.radius, kMinReach, kMaxReach);
    }
    // Where its brightest channel over its attenuation falls to kReachCutoff.
    const float bright = std::max({light.intensity[0], light.intensity[1], light.intensity[2]}) / kReachCutoff;
    const float c = light.constant_attn, l = light.linear_attn, q = light.quadratic_attn;
    float d = kMaxReach;
    if (q > 0.0f) {
        const float disc = l * l - 4.0f * q * (c - bright);
        d = disc > 0.0f ? (std::sqrt(disc) - l) / (2.0f * q) : 0.0f;
    } else if (l > 0.0f) {
        d = (bright - c) / l;
    }
    return std::clamp(d, kMinReach, kMaxReach);
}

// How near a local light's place must be to a lamp's to be that lamp. Both
// are read from the map's same world light, so they are the same floats.
constexpr float kLampSamePlace = 0.5f;

// Which of the casting lamps is at a place; -1: none of them.
inline int lamp_at(const LampRows& rows, const formats::Vec3& position) {
    for (std::size_t j = 0; j < kLampMaps; ++j) {
        const float* r = rows.data() + j * kLampRows * 4;
        if (r[23] <= 0.0f) {
            continue;
        }
        const float dx = r[16] - position[0], dy = r[17] - position[1], dz = r[18] - position[2];
        if (dx * dx + dy * dy + dz * dz < kLampSamePlace * kLampSamePlace) {
            return static_cast<int>(j);
        }
    }
    return -1;
}

// Which of them a model's local light is.
inline int lamp_of(const LampRows& rows, const LocalLight& light) {
    return light.type == LocalLight::Type::Point || light.type == LocalLight::Type::Spot ? lamp_at(rows, light.position)
                                                                                         : -1;
}

// For each lamp, the first of `lights` that it is, or -1.
template <std::size_t N>
std::array<int, kLampMaps> lamps_lights(const LampRows& rows, const std::array<LocalLight, N>& lights) {
    std::array<int, kLampMaps> out;
    out.fill(-1);
    for (std::size_t l = 0; l < N; ++l) {
        const int lamp = lamp_of(rows, lights[l]);
        if (lamp >= 0 && out[static_cast<std::size_t>(lamp)] < 0) {
            out[static_cast<std::size_t>(lamp)] = static_cast<int>(l);
        }
    }
    return out;
}

// A prop's tag (shaders/prop.hlsl's lamp_keeps): two bits a lamp, 0 for
// a lamp whose light the prop has not, 1 or 2 which of its two local lights
// it is, 3 for one in its ambient cube.
inline std::uint32_t lamp_tag(const LampRows& rows, const ModelLighting& lighting) {
    const std::array<int, kLampMaps> of = lamps_lights(rows, lighting.lights);
    std::uint32_t tag = 0;
    for (std::size_t j = 0; j < kLampMaps; ++j) {
        tag |= static_cast<std::uint32_t>(of[j] + 1) << (2 * j);
    }
    for (const CubeLamp& l : lighting.in_cube) {
        const int lamp = l.used() ? lamp_at(rows, l.position) : -1;
        if (lamp >= 0 && of[static_cast<std::size_t>(lamp)] < 0) {
            tag |= 3u << (2 * lamp);
        }
    }
    return tag;
}

// What the props' tags depend on: each lamp's place, and whether it casts.
// The tags are kept from frame to frame and made again when this changes.
using LampPlaces = std::array<float, kLampMaps * 4>;
inline LampPlaces lamp_places(const LampRows* rows) {
    LampPlaces out{};
    if (rows) {
        for (std::size_t j = 0; j < kLampMaps; ++j) {
            const float* r = rows->data() + j * kLampRows * 4;
            if (r[23] > 0.0f) {
                out[j * 4] = r[16];
                out[j * 4 + 1] = r[17];
                out[j * 4 + 2] = r[18];
                out[j * 4 + 3] = 1.0f;
            }
        }
    }
    return out;
}

// A character's rows (shaders/skinned.hlsl's kLampRow): for each lamp four,
// a point's clip x, y and w in the lamp's view from the model's own space,
// then (the projection's [2][2] and [3][2], the lamp's reach, its weight);
// then one more: for each lamp 1 + which of the character's local lights it
// is, 0 for none; then for each lamp two: its place in the model's space and
// whether some of its light is in the character's ambient cube, and that
// light. `light_of`: lamps_lights' answer for those lights; `in_cube`: the
// cube's lamps, their light as the cube's faces are drawn. The reach is
// negative for a map of six views.
constexpr std::size_t kLampReceiverFloats = (kLampMaps * 4 + 1 + kLampMaps * 2) * 4;
inline std::array<float, kLampReceiverFloats> lamp_receiver_rows(const LampRows& rows,
                                                                 const std::array<float, 16>& model_to_world,
                                                                 const std::array<int, kLampMaps>& light_of,
                                                                 const CubeLampList& in_cube = {}) {
    std::array<float, kLampReceiverFloats> out{};
    std::array<const CubeLamp*, kLampMaps> cube_of{};
    for (const CubeLamp& l : in_cube) {
        const int lamp = l.used() ? lamp_at(rows, l.position) : -1;
        if (lamp >= 0 && !cube_of[static_cast<std::size_t>(lamp)]) {
            cube_of[static_cast<std::size_t>(lamp)] = &l;
        }
    }
    for (std::size_t j = 0; j < kLampMaps; ++j) {
        if (light_of[j] < 0 && !cube_of[j]) {
            continue;
        }
        const float* r = rows.data() + j * kLampRows * 4;
        float* o = out.data() + j * 16;
        // The lamp's row times the model's matrix (column-major).
        const std::size_t from[3] = {0, 1, 3};
        for (std::size_t k = 0; k < 3; ++k) {
            for (std::size_t c = 0; c < 4; ++c) {
                float sum = 0.0f;
                for (std::size_t i = 0; i < 4; ++i) {
                    sum += r[from[k] * 4 + i] * model_to_world[c * 4 + i];
                }
                o[k * 4 + c] = sum;
            }
        }
        o[12] = r[32];
        o[13] = r[33];
        o[14] = r[27] > 1.5f ? -r[19] : r[19];
        o[15] = r[23];
        out[kLampMaps * 16 + j] = static_cast<float>(light_of[j] + 1);
        float* c = out.data() + kLampMaps * 16 + 4 + j * 8;
        for (std::size_t k = 0; k < 3; ++k) { // (The transposed rotation: column k is model axis k.)
            for (std::size_t i = 0; i < 3; ++i) {
                c[k] += model_to_world[k * 4 + i] * (r[16 + i] - model_to_world[12 + i]);
            }
        }
        if (cube_of[j]) {
            c[3] = 1.0f;
            std::copy(cube_of[j]->arriving.begin(), cube_of[j]->arriving.end(), c + 4);
        }
    }
    return out;
}

} // namespace openbl::render
