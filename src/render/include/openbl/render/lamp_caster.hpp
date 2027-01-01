#pragma once

// OpenBL's lamp shadows (render/lamp_shadows.hpp; docs/RENDERING.md#lamp-shadows):
// what a caster is drawn into a lamp's map by, apart from the renderer so
// that the tests reach it.

#include "openbl/render/six_views.hpp"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>

namespace openbl::render {

// From a point to the nearest point of a triangle (on its face, an edge or a corner).
inline glm::vec3 to_triangle(const glm::vec3& p, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
    const glm::vec3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) {
        return a - p;
    }
    const glm::vec3 bp = p - b;
    const float d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) {
        return b - p;
    }
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f && d1 > d3) {
        return a + ab * (d1 / (d1 - d3)) - p;
    }
    const glm::vec3 cp = p - c;
    const float d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) {
        return c - p;
    }
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f && d2 > d6) {
        return a + ac * (d2 / (d2 - d6)) - p;
    }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && d4 >= d3 && d5 >= d6 && (d4 - d3) + (d5 - d6) > 0.0f) {
        return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6))) - p;
    }
    const float sum = va + vb + vc;
    if (sum <= 0.0f) {
        return a - p; // No area.
    }
    return a + ab * (vb / sum) + ac * (vc / sum) - p;
}

// The way a lamp shines: a spot along its cone, a bulb down.
inline glm::vec3 lamp_along(const formats::BspWorldLight& lamp) {
    const glm::vec3 n(lamp.normal[0], lamp.normal[1], lamp.normal[2]);
    const float length = glm::length(n);
    return lamp.type == formats::BspLightType::Spot && length > 1e-3f ? n / length : glm::vec3(0.0f, 0.0f, -1.0f);
}

// Whether a prop belongs to the lamp and casts nothing from it, by where
// the prop's nearest point lies from the lamp (`nearest`) and which way the
// lamp shines (`along`, unit; down for a bulb): its fixture, within kLampFixture units;
// or what stands beside it within kLampBeside, the nearest point 60 degrees
// or more off that way: a street lamp's own post, the telegraph pole it
// hangs by. So near the lamp such a thing would lay a fan of shadow over
// half the street, and the maps' own light has none. What lies before the
// lamp, a table under its bulb, casts however near it is.
inline constexpr float kLampFixture = 16.0f;
inline constexpr float kLampBeside = 48.0f;
inline bool lamps_own(const glm::vec3& nearest, const glm::vec3& along) {
    const float d = glm::length(nearest);
    return d < kLampFixture || (d < kLampBeside && glm::dot(nearest, along) <= 0.5f * d);
}

// A bulb's map: six views, for it shines to all sides (render/six_views.hpp).
// The two layers' twelve pictures (LampLayer) lie four in a row.
inline constexpr std::uint32_t kBulbFace = 512;
inline constexpr std::uint32_t kBulbAcross = 4;
constexpr SixViews bulb_views(float reach) {
    return {kBulbFace, 4.0f, 4.0f, reach};
}
// Where view `face`'s picture lies, in layer 0 or 1: its first texel.
constexpr std::array<std::uint32_t, 2> bulb_corner(std::size_t layer, std::size_t face) {
    const auto tile = static_cast<std::uint32_t>(layer * 6 + face);
    return {tile % kBulbAcross * kBulbFace, tile / kBulbAcross * kBulbFace};
}

// What a scene's actor holds: a sword, a stake, a cigar, a wineglass, each a
// prop of its own that a choreographed scene's animation carries about in
// the actor's hand. The actor is not in the lamps' maps, so such a prop
// would cast alone: sp_theatre's courtroom had the Sheriff's sword, as tall
// as the curtain and with nobody holding it. It is known by its size, the
// middle one of its three (a sword is long, not broad; a taxi, a cart and a
// sarcophagus are: of what the scenes move, the held are 25 units at most
// and the others 69 at least), and by touching the box round an actor.
inline constexpr float kHeldBreadth = 40.0f;
inline bool held_size(const std::array<float, 3>& half_extent) {
    std::array<float, 3> e = half_extent;
    std::sort(e.begin(), e.end());
    return 2.0f * e[1] <= kHeldBreadth;
}
// The box round one of a scene's actors, as it is posed.
struct ActorBox {
    std::array<float, 3> mins{}, maxs{};
};
inline bool touches_actor(const std::array<float, 3>& mins, const std::array<float, 3>& maxs,
                          std::span<const ActorBox> actors) {
    return std::any_of(actors.begin(), actors.end(), [&](const ActorBox& a) {
        for (std::size_t k = 0; k < 3; ++k) {
            if (mins[k] > a.maxs[k] || maxs[k] < a.mins[k]) {
                return false;
            }
        }
        return true;
    });
}

// What a lamp's map is drawn of. All: every caster, for the props and the
// characters, which the lightmaps do not light. Unbaked: without the static
// props whose shadow from this lamp the lightmaps already hold
// (render/baked_props.hpp), for the world.
enum class LampLayer : std::uint8_t { All, Unbaked };

// The widest one picture of a spot is, in degrees. A spot whose cone needs a
// wider one has a bulb's six views: its picture's edge would cut its shadows
// off in mid-wall (the observatory's ceiling lamps, 160 degrees wide).
constexpr float kMaxSpotFov = 150.0f;
// How wide a spot's picture must be: its outer cone and 10 degrees.
inline float spot_fov(const formats::BspWorldLight& spot) {
    return 2.0f * 57.29578f * std::acos(std::clamp(spot.stopdot2, -1.0f, 1.0f)) + 10.0f;
}
// Whether a lamp's map is six views and not one picture.
inline bool six_pictures(const formats::BspWorldLight& lamp) {
    return lamp.type != formats::BspLightType::Spot || spot_fov(lamp) > kMaxSpotFov;
}
// What a lamp's row says of its inner cone (shaders/world.hlsl's
// lamp_blocked): a spot's cosine; a bulb has none, 2; a wide spot's is 4
// more, so over 1.5 is six views and only 2 has no cone.
constexpr float kBulbCone = 2.0f, kWideCone = 4.0f;
inline float inner_cone(const formats::BspWorldLight& lamp) {
    if (lamp.type != formats::BspLightType::Spot) {
        return kBulbCone;
    }
    return std::max(std::min(lamp.stopdot, 1.0f), lamp.stopdot2 + 0.001f) + (six_pictures(lamp) ? kWideCone : 0.0f);
}

// One picture of a lamp's map: a spot's whole cone, or one of the six views
// of a bulb or a wide spot.
struct LampView {
    std::array<float, 16> view_projection{}; // Column-major, laid where the picture is in the target.
    std::array<std::uint32_t, 2> corner{};   // The picture's first texel there,
    std::uint32_t size = 0;                  // and its side.
    int face = -1;                           // Which of the six; -1: a spot's one.
    // Whether a box can be in it, seen from the lamp's place.
    bool sees(const std::array<float, 3>& lamp, const std::array<float, 3>& mins, const std::array<float, 3>& maxs) const {
        return face < 0 || six_sees(bulb_views(1024.0f), static_cast<std::size_t>(face), lamp, mins, maxs);
    }
};

// The casters' push constants (shaders/lamp_shadow.hlsl). The solid
// pipeline reads the first 64 bytes alone.
struct LampCasterConstants {
    float mvp[16] = {};
    float cover = 1.0f;   // What the texture's alpha is multiplied by: lamp_cutout_cover().
    float nearest = 0.0f; // Nothing nearer the lamp than this along its view is drawn.
    // The caster is drawn this far behind where it is, along the lamp's
    // rays: `push` units and `push_share` of its distance from the lamp.
    float push = 0.0f;
    float push_share = 0.0f;
    float transform_u[4] = {1, 0, 0, 0}; // The material's texture transform (MaterialParams).
    float transform_v[4] = {0, 1, 0, 0};
    float lamp[4] = {}; // The lamp's place in the caster's own space (for the push).
};
static_assert(sizeof(LampCasterConstants) == 128);

// LampCasterConstants::cover for a material. The map keeps a share of its
// texels for a share of cover (the shader's ps_cutout), so the edge of what
// is drawn must come out as a half: an alpha-tested material is drawn where
// its alpha is at least `alpha_ref`, which is brought to a half (held to
// 0.05 and 1); a translucent one covers by its alpha as it is. `alpha`: the
// material's own ($alpha).
inline float lamp_cutout_cover(bool alpha_test, float alpha_ref, float alpha) {
    return alpha * (alpha_test ? 0.5f / (alpha_ref < 0.05f ? 0.05f : alpha_ref > 1.0f ? 1.0f : alpha_ref) : 1.0f);
}

// How much of a door casts from the lamps, 0 to 1 (its share of
// LampCasterConstants::cover). The map's light was made with none of its
// doors in it, so what lies behind one shines through it, shut: a shut
// door's shadow would cut that light out of the floor before it, and only
// near the player, where lamps cast (the owner saw the wedge come in as they
// walked up to one). So one where the map has it casts nothing, and one
// opened casts by how far it went: `t` its transform (rows; from where the
// map has it), `mins` and `maxs` its box there. Its middle moved a tenth of
// its lesser side (its width, but for a low broad one that goes up) counts
// for nothing yet, six tenths for all: swung open, it has moved seven.
inline float door_share(const std::array<float, 12>& t, const std::array<float, 3>& mins,
                        const std::array<float, 3>& maxs) {
    const glm::vec3 mid{(mins[0] + maxs[0]) * 0.5f, (mins[1] + maxs[1]) * 0.5f, (mins[2] + maxs[2]) * 0.5f};
    const glm::vec3 now{t[0] * mid.x + t[1] * mid.y + t[2] * mid.z + t[3],
                        t[4] * mid.x + t[5] * mid.y + t[6] * mid.z + t[7],
                        t[8] * mid.x + t[9] * mid.y + t[10] * mid.z + t[11]};
    const float side = std::max(std::min(std::max(maxs[0] - mins[0], maxs[1] - mins[1]), maxs[2] - mins[2]), 1.0f);
    const float x = std::clamp((glm::length(now - mid) / side - 0.1f) / 0.5f, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

} // namespace openbl::render
