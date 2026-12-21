#include "openbl/game/god_light.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {

namespace {

constexpr float kPi = 3.14159265358979f;

} // namespace

GodLightRays::GodLightRays(std::uint32_t seed) {
    std::mt19937 rng(seed);
    const auto in = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); };
    rays_.resize(kRays);
    for (std::size_t i = 0; i < kRays; ++i) {
        GodLightRay& r = rays_[i];
        r.angle = in(0.0f, 360.0f);
        r.speed = in(-20.0f, 20.0f);
        r.inner = in(0.1f, 0.2f);
        r.outer = in(0.9f, 1.0f);
        r.slot = static_cast<std::uint32_t>(i);
    }
    sort();
}

void GodLightRays::sort() {
    // Insertion sort (0x100491c0): the rays move, their places keep their slots.
    std::vector<std::uint32_t> slots(rays_.size());
    for (std::size_t i = 0; i < rays_.size(); ++i) {
        slots[i] = rays_[i].slot;
    }
    std::stable_sort(rays_.begin(), rays_.end(),
                     [](const GodLightRay& a, const GodLightRay& b) { return a.angle < b.angle; });
    for (std::size_t i = 0; i < rays_.size(); ++i) {
        rays_[i].slot = slots[i];
    }
}

void GodLightRays::update(float seconds) {
    if (rays_.empty()) {
        return;
    }
    for (GodLightRay& r : rays_) {
        r.angle += seconds * r.speed;
    }
    sort();
    const auto wrap = [](float a) { return a - std::floor(a / 360.0f) * 360.0f; };
    bool wrapped = false;
    while (rays_.front().angle < 0.0f) {
        GodLightRay r = rays_.front();
        r.angle = wrap(r.angle);
        rays_.erase(rays_.begin());
        rays_.push_back(r);
        wrapped = true;
    }
    if (wrapped) {
        sort();
    }
    wrapped = false;
    while (rays_.back().angle >= 360.0f) {
        GodLightRay r = rays_.back();
        r.angle = wrap(r.angle);
        rays_.pop_back();
        rays_.insert(rays_.begin(), r);
        wrapped = true;
    }
    if (wrapped) {
        sort();
    }
}

std::vector<float> GodLightRays::mesh(const std::vector<GodLightRay>& rays, const std::array<float, 3>& eye) {
    const float apex[3] = {eye[0] - 17.0f, eye[1] - 97.0f, eye[2] + 10.0f};
    const float d[3] = {25.5f, 145.5f, -15.0f};
    const float length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    // Two axes across the cone, each tan(20) of its length (only the
    // angles' phase hangs on which: the original keeps them from frame to frame).
    float right[3] = {d[1], -d[0], 0.0f};
    float rl = std::sqrt(right[0] * right[0] + right[1] * right[1]);
    for (float& c : right) {
        c /= rl;
    }
    float up[3] = {right[1] * d[2] - right[2] * d[1], right[2] * d[0] - right[0] * d[2],
                   right[0] * d[1] - right[1] * d[0]};
    const float ul = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
    const float spread = length * std::tan(0.6981317f * 0.5f);
    for (int k = 0; k < 3; ++k) {
        right[k] *= spread;
        up[k] *= spread / ul;
    }
    std::vector<float> out;
    out.reserve(rays.size() * 3 * 8);
    for (const GodLightRay& r : rays) {
        const float a = r.angle * kPi / 180.0f;
        const float p[3] = {d[0] + right[0] * std::cos(a) + up[0] * std::sin(a),
                            d[1] + right[1] * std::cos(a) + up[1] * std::sin(a),
                            d[2] + right[2] * std::cos(a) + up[2] * std::sin(a)};
        const bool lit = r.slot % 3 == 0;
        const float at[3] = {r.inner, (r.inner + r.outer) * 0.5f, r.outer};
        for (int v = 0; v < 3; ++v) {
            out.insert(out.end(), {apex[0] + p[0] * at[v], apex[1] + p[1] * at[v], apex[2] + p[2] * at[v], 0.0f});
            if (v == 1 && lit) {
                out.insert(out.end(), {100.0f / 255.0f, 100.0f / 255.0f, 80.0f / 255.0f, 1.0f});
            } else {
                out.insert(out.end(), {0.0f, 0.0f, 0.0f, 0.0f});
            }
        }
    }
    return out;
}

std::vector<std::uint32_t> GodLightRays::indices() {
    std::vector<std::uint32_t> out;
    out.reserve(kRays * 12);
    for (std::uint32_t i = 0; i < kRays; ++i) {
        const std::uint32_t p = (i == 0 ? static_cast<std::uint32_t>(kRays) - 1 : i - 1) * 3, c = i * 3;
        // inner, middle, outer: +0, +1, +2.
        out.insert(out.end(), {p, c, c + 1, p, c + 1, p + 1, p + 1, c + 1, c + 2, p + 1, c + 2, p + 2});
    }
    return out;
}

} // namespace openbl::game
