#pragma once

// OpenBL's: a light seen to all sides, as six views a quarter turn wide each
// drawn into a square of a depth map: a bulb's (render/lamp_caster.hpp) and a
// flash's (render/flash_shadow.hpp). What the views are, and where a point
// lies in them; shaders/six_views.hlsli has the same arithmetic.

#include "openbl/formats/bsp.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace openbl::render {

struct SixViews {
    std::uint32_t face = 512; // A view's side, in texels.
    float rim = 4.0f;         // Texels a view shows past its quarter turn, for the filter.
    float near = 4.0f;        // Nothing nearer the light than this along a view is in it.
    float far = 1024.0f;
    constexpr float scale() const { return (static_cast<float>(face) - 2.0f * rim) / static_cast<float>(face); }
};

// The way view `face` looks (+x, -x, +y, -y, +z, -z), and its picture's
// right and down: right x down is the way it looks, so nothing is mirrored.
struct ViewFace {
    std::array<float, 3> along, right, down;
};
inline ViewFace view_face(std::size_t face) {
    const float s = (face & 1) ? -1.0f : 1.0f;
    switch (face >> 1) {
    case 0:
        return {{s, 0, 0}, {0, -s, 0}, {0, 0, -1}};
    case 1:
        return {{0, s, 0}, {s, 0, 0}, {0, 0, -1}};
    default:
        return {{0, 0, s}, {s, 0, 0}, {0, 1, 0}};
    }
}

// View `face` from `origin`: world to clip space, column-major, its depth
// reversed as every view's (render/projection.hpp), its picture over the
// whole of clip space.
inline std::array<float, 16> six_view(const SixViews& views, std::size_t face, const formats::Vec3& origin) {
    const ViewFace f = view_face(face);
    const auto dot = [&](const std::array<float, 3>& a) {
        return a[0] * origin[0] + a[1] * origin[1] + a[2] * origin[2];
    };
    const float scale = views.scale();
    const float a = -views.near / (views.far - views.near), b = -a * views.far;
    std::array<float, 16> m{};
    for (std::size_t k = 0; k < 3; ++k) {
        m[k * 4 + 0] = f.right[k] * scale;
        m[k * 4 + 1] = f.down[k] * scale;
        m[k * 4 + 2] = f.along[k] * a;
        m[k * 4 + 3] = f.along[k];
    }
    m[12] = -dot(f.right) * scale;
    m[13] = -dot(f.down) * scale;
    m[14] = -dot(f.along) * a + b;
    m[15] = -dot(f.along);
    return m;
}

// Whether a box can be seen by a view (its quarter turn and the rim).
inline bool six_sees(const SixViews& views, std::size_t face, const formats::Vec3& origin, const formats::Vec3& mins,
                     const formats::Vec3& maxs) {
    const ViewFace f = view_face(face);
    const float wide = 1.0f / views.scale();
    // The box's farthest reach along a direction from the light.
    const auto most = [&](const std::array<float, 3>& d) {
        float sum = 0.0f;
        for (std::size_t k = 0; k < 3; ++k) {
            sum += std::max(d[k] * (mins[k] - origin[k]), d[k] * (maxs[k] - origin[k]));
        }
        return sum;
    };
    if (most(f.along) <= 0.0f) {
        return false;
    }
    for (const auto* side : {&f.right, &f.down}) {
        for (const float s : {1.0f, -1.0f}) {
            std::array<float, 3> d{};
            for (std::size_t k = 0; k < 3; ++k) {
                d[k] = f.along[k] * wide - s * (*side)[k];
            }
            if (most(d) <= 0.0f) {
                return false;
            }
        }
    }
    return true;
}

// Where a point `v` from the light lies: its view, the texel in that view's
// picture (from the picture's own corner), and how far along the view.
struct SixPlace {
    std::size_t face = 0;
    float x = 0, y = 0, depth = 0;
};
inline SixPlace six_place(const SixViews& views, const std::array<float, 3>& v) {
    const float ax = std::abs(v[0]), ay = std::abs(v[1]), az = std::abs(v[2]);
    const std::size_t axis = ax >= ay && ax >= az ? 0 : ay >= az ? 1 : 2;
    SixPlace p;
    p.face = axis * 2 + (v[axis] < 0.0f ? 1 : 0);
    const ViewFace f = view_face(p.face);
    const auto dot = [&](const std::array<float, 3>& a) { return a[0] * v[0] + a[1] * v[1] + a[2] * v[2]; };
    p.depth = std::max(dot(f.along), 1e-3f);
    p.x = (dot(f.right) / p.depth * views.scale() * 0.5f + 0.5f) * static_cast<float>(views.face);
    p.y = (dot(f.down) / p.depth * views.scale() * 0.5f + 0.5f) * static_cast<float>(views.face);
    return p;
}

// How far along its view what a stored depth holds is.
inline float six_distance(const SixViews& views, float stored) {
    return views.far * views.near / (stored * (views.far - views.near) + views.near);
}

} // namespace openbl::render
