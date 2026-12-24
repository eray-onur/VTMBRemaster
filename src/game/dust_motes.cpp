#include "openbl/game/dust_motes.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {

namespace {

float hash(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return static_cast<float>(x & 0xffffffu) / 16777216.0f;
}

formats::Vec3 cross(const formats::Vec3& a, const formats::Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

formats::Vec3 normalized(const formats::Vec3& v) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return l > 1e-6f ? formats::Vec3{v[0] / l, v[1] / l, v[2] / l} : formats::Vec3{0, 0, 1};
}

float smoothstep(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

void dust_motes(const DustLamp& lamp, float time, const formats::Vec3& eye, float pixel, std::vector<DustMote>& out) {
    if (lamp.weight <= 0.0f) {
        return;
    }
    constexpr float kTau = 6.2831853f;
    // A spot's frame: down its cone, and two across it.
    const formats::Vec3 axis = normalized(lamp.direction);
    const formats::Vec3 across1 = normalized(cross(axis, std::abs(axis[2]) < 0.9f ? formats::Vec3{0, 0, 1}
                                                                                    : formats::Vec3{1, 0, 0}));
    const formats::Vec3 across2 = cross(axis, across1);
    const float cos_outer = std::clamp(lamp.cos_outer, 0.2f, 0.995f);
    const float spread = std::min(std::sqrt(1.0f - cos_outer * cos_outer) / cos_outer, 1.2f); // tan of its cone.
    for (int i = 0; i < kMotesPerLamp; ++i) {
        const std::uint32_t k = lamp.seed * 7919u + static_cast<std::uint32_t>(i) * 104729u;
        // Its place in the light (0..1 each way), creeping slowly through
        // it and coming round again, and a wander of a few units about it.
        const float creep = 0.004f + 0.008f * hash(k + 1);
        float p[3];
        for (int a = 0; a < 3; ++a) {
            const float v = hash(k + 2 + static_cast<std::uint32_t>(a)) + creep * time * (a == 2 ? -1.0f : 0.5f);
            p[a] = v - std::floor(v);
        }
        // Where its lamp hardly lights it, it is not seen.
        const float dimmest = 0.02f / (3.0f * lamp.weight);
        const auto wandering = [&](int a) {
            const float f1 = 0.05f + 0.1f * hash(k + 10 + static_cast<std::uint32_t>(a));
            const float f2 = 0.13f + 0.2f * hash(k + 20 + static_cast<std::uint32_t>(a));
            return 3.0f * std::sin(kTau * (f1 * time + hash(k + 30 + static_cast<std::uint32_t>(a)))) +
                   1.5f * std::sin(kTau * (f2 * time + hash(k + 40 + static_cast<std::uint32_t>(a))));
        };
        formats::Vec3 at{};
        float lit = 0.0f;
        if (lamp.spot) {
            // Down the cone (more of them near the lamp) and across it.
            const float along = p[0] * p[0] * kDustSpotReach;
            const float angle = p[1] * kTau, r = std::sqrt(p[2]);
            const float width = along * spread;
            const float u = along / kDustSpotReach;
            lit = std::pow(1.0f - u, 1.5f) * smoothstep(0.0f, 0.06f, u) * (1.0f - smoothstep(0.65f, 1.0f, r));
            if (lit < dimmest) {
                continue;
            }
            for (int a = 0; a < 3; ++a) {
                at[a] = lamp.origin[a] + axis[a] * along +
                        (across1[a] * std::cos(angle) + across2[a] * std::sin(angle)) * r * width + wandering(a);
            }
        } else {
            // In a ball about the bulb, but not at it.
            const float z = p[0] * 2.0f - 1.0f, angle = p[1] * kTau, r = std::cbrt(p[2]);
            lit = (1.0f - r) * (1.0f - r) * smoothstep(0.06f, 0.2f, r);
            if (lit < dimmest) {
                continue;
            }
            const float s = std::sqrt(std::max(0.0f, 1.0f - z * z));
            const formats::Vec3 dir{s * std::cos(angle), s * std::sin(angle), z};
            for (int a = 0; a < 3; ++a) {
                at[a] = lamp.origin[a] + dir[a] * r * kDustBulbReach + wandering(a);
            }
        }
        const formats::Vec3 to_eye{eye[0] - at[0], eye[1] - at[1], eye[2] - at[2]};
        const float distance = std::sqrt(to_eye[0] * to_eye[0] + to_eye[1] * to_eye[1] + to_eye[2] * to_eye[2]);
        const float near = 1.0f - smoothstep(kDustSeen * 0.5f, kDustSeen, distance);
        // It glints as it turns.
        const float glint = 0.35f + 0.65f * std::pow(0.5f + 0.5f * std::sin(kTau * (0.3f + 0.5f * hash(k + 50)) * time +
                                                                           kTau * hash(k + 51)),
                                                       2.0f);
        const float opacity = std::min(1.0f, lit * near * glint * lamp.weight * 3.0f) * (distance > 6.0f ? 1.0f : 0.0f);
        if (opacity < 0.02f) {
            continue;
        }
        // Mostly fine specks with a few larger flecks among them, and never
        // so small on the screen that they flicker between its pixels.
        const float speck = hash(k + 60);
        const float half = std::max(kDustFinest + (kDustLargest - kDustFinest) * speck * speck * speck * speck,
                                    distance * pixel * kDustPixels * (0.85f + 0.3f * speck));
        const formats::Vec3 view = normalized(to_eye);
        const formats::Vec3 right = normalized(cross(view, std::abs(view[2]) < 0.99f ? formats::Vec3{0, 0, 1}
                                                                                       : formats::Vec3{1, 0, 0}));
        const formats::Vec3 up = cross(right, view);
        DustMote m;
        m.at = at;
        m.right = {right[0] * half, right[1] * half, right[2] * half};
        m.up = {up[0] * half, up[1] * half, up[2] * half};
        // Its lamp's hue, paled a little (dust scatters every colour).
        for (int a = 0; a < 3; ++a) {
            m.color[a] = 0.75f * lamp.color[a] + 0.25f;
        }
        m.opacity = opacity;
        out.push_back(m);
    }
}

} // namespace openbl::game
