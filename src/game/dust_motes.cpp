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
    constexpr float kPi = 3.14159265f, kTau = 6.2831853f;
    // A spot's frame: down its cone, and two across it.
    const formats::Vec3 axis = normalized(lamp.direction);
    const formats::Vec3 across1 = normalized(cross(axis, std::abs(axis[2]) < 0.9f ? formats::Vec3{0, 0, 1}
                                                                                    : formats::Vec3{1, 0, 0}));
    const formats::Vec3 across2 = cross(axis, across1);
    const float cos_outer = std::clamp(lamp.cos_outer, 0.2f, 0.995f);
    const float spread = std::min(std::sqrt(1.0f - cos_outer * cos_outer) / cos_outer, 1.2f); // tan of its cone.
    for (int i = 0; i < kMotesPerLamp; ++i) {
        const std::uint32_t k = lamp.seed * 7919u + static_cast<std::uint32_t>(i) * 104729u;
        // Its lives, one after another, each as long as the first and at
        // a place of its own: over a life it fades in and out once, as
        // the original's motes do.
        const float life = kDustLifeMin + (kDustLifeMax - kDustLifeMin) * hash(k + 1);
        const float lived = time / life + hash(k + 2);
        const float which = std::floor(lived);
        const float age = lived - which; // 0 to 1 over this life.
        const float fade = std::sin(kPi * age) * std::sin(kPi * age);
        const std::uint32_t n = k ^ (static_cast<std::uint32_t>(static_cast<std::int64_t>(which)) * 0x9e3779b9u);
        const float p[3] = {hash(n + 3), hash(n + 4), hash(n + 5)};
        // Where its lamp hardly lights it, it is not seen.
        const float dimmest = kDustFaintest / (kDustOpacity * kDustLit * lamp.weight);
        // Its drift from where it is at its life's middle: so fast each
        // way at the most.
        const auto drifted = [&](int a) {
            return (hash(n + 6 + static_cast<std::uint32_t>(a)) * 2.0f - 1.0f) * kDustSpeed * (age - 0.5f) * life;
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
                        (across1[a] * std::cos(angle) + across2[a] * std::sin(angle)) * r * width + drifted(a);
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
                at[a] = lamp.origin[a] + dir[a] * r * kDustBulbReach + drifted(a);
            }
        }
        const formats::Vec3 to_eye{eye[0] - at[0], eye[1] - at[1], eye[2] - at[2]};
        const float distance = std::sqrt(to_eye[0] * to_eye[0] + to_eye[1] * to_eye[1] + to_eye[2] * to_eye[2]);
        const float near = 1.0f - smoothstep(kDustSeen * 0.5f, kDustSeen, distance);
        // As clear as its lamp lights it, and never clearer than the
        // original's motes are.
        const float opacity = kDustOpacity * std::min(1.0f, lit * lamp.weight * kDustLit) * near * fade *
                              (distance > 6.0f ? 1.0f : 0.0f);
        if (opacity < kDustFaintest) {
            continue;
        }
        // As large on the screen wherever it is, and never so small there
        // that it flickers between its pixels.
        const float half = distance * std::max(kDustSizeMin + (kDustSizeMax - kDustSizeMin) * hash(k + 60),
                                               pixel * kDustPixels);
        const formats::Vec3 view = normalized(to_eye);
        const formats::Vec3 right = normalized(cross(view, std::abs(view[2]) < 0.99f ? formats::Vec3{0, 0, 1}
                                                                                       : formats::Vec3{1, 0, 0}));
        const formats::Vec3 up = cross(right, view);
        DustMote m;
        m.at = at;
        m.right = {right[0] * half, right[1] * half, right[2] * half};
        m.up = {up[0] * half, up[1] * half, up[2] * half};
        // The maps' dust colour in its lamp's hue, paled by half (dust
        // scatters every colour).
        for (int a = 0; a < 3; ++a) {
            m.color[a] = kDustColour[static_cast<std::size_t>(a)] * (0.5f * lamp.color[a] + 0.5f);
        }
        m.opacity = opacity;
        out.push_back(m);
    }
}

} // namespace openbl::game
