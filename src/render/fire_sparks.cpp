#include "openbl/render/fire_sparks.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace openbl::render {

namespace {

constexpr int kFlakes = 9;          // In a handful of ash.
constexpr int kEmbers = 5;          // For each of the effect's.

float number_of(std::uint32_t id, std::uint32_t k) {
    std::uint32_t x = id * 0x9e3779b9u + k * 0x85ebca6bu;
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return static_cast<float>(x & 0xffffffu) / 16777216.0f;
}

} // namespace

FirePicture fire_picture(float width, float height, float filled) {
    if (std::min(std::fabs(width), std::fabs(height)) < 64.0f) {
        return FirePicture::Ember;
    }
    return filled < 0.03f ? FirePicture::Flakes : FirePicture::Smoke;
}

void scatter_sparks(const particles::ParticleQuad& q, FirePicture picture,
                    const std::function<bool(const particles::Vec3&)>& inside, std::vector<Spark>& out) {
    if (picture == FirePicture::Smoke) {
        return;
    }
    const bool ash = picture == FirePicture::Flakes;
    const float strength = std::clamp(std::max({q.color[0], q.color[1], q.color[2]}) + q.mask, 0.0f, 1.0f);
    if (strength <= 0.0f) {
        return;
    }
    // About its place in the world, not across the picture, which turns with
    // the eye: a handful's flakes hang through a box as wide as it is.
    const float reach = ash ? 0.5f * std::max(std::fabs(q.width), std::fabs(q.height)) : 48.0f;
    for (int i = 0; i < (ash ? kFlakes : kEmbers) && out.size() < kMaxFireSparks; ++i) {
        const auto k = static_cast<std::uint32_t>(i) * 5u;
        Spark s;
        s.origin = q.position;
        if (ash || i > 0) {
            for (std::size_t a = 0; a < 3; ++a) {
                s.origin[a] += (number_of(q.id, k + static_cast<std::uint32_t>(a)) * 2.0f - 1.0f) * reach;
            }
            if (inside && inside(s.origin)) {
                continue;
            }
        }
        const float pick = number_of(q.id, k + 3u);
        s.size = ash ? 0.35f + 0.55f * pick * pick : 0.30f + 0.65f * pick * pick;
        s.seed = number_of(q.id, k + 4u);
        s.strength = strength;
        s.ash = ash;
        out.push_back(s);
    }
}

} // namespace openbl::render
