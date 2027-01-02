#include "openbl/game/shaft_lights.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {

namespace {

float luminance(const formats::Vec3& c) {
    return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
}

bool lamp(const formats::BspWorldLight& l, bool any_bulb) {
    return l.type == formats::BspLightType::Spot ||
           (l.type == formats::BspLightType::Point &&
            (any_bulb || (l.radius > 0.0f && l.radius <= ShaftLights::kMaxPointRadius)));
}

// A bulb straight under a spot light that shines down is no lamp of its own
// but that one's light on the ground (hw_cemetery_1 has one 12 units over the
// grass under each street lamp): the ground it lights passed for its fixture,
// and the rays came out of the grass.
bool lights_ground(const std::vector<formats::BspWorldLight>& lights, const formats::BspWorldLight& l) {
    constexpr float kBeside = 8.0f, kAbove = 400.0f, kBelow = 48.0f;
    return l.type == formats::BspLightType::Point &&
           std::any_of(lights.begin(), lights.end(), [&](const formats::BspWorldLight& s) {
               const float up = s.origin[2] - l.origin[2];
               return s.type == formats::BspLightType::Spot && up > kBelow && up < kAbove && s.normal[2] < -0.9f &&
                      std::hypot(s.origin[0] - l.origin[0], s.origin[1] - l.origin[1]) < kBeside;
           });
}

} // namespace

float shaft_strength(const formats::Vec3& intensity) {
    return std::sqrt(std::clamp(luminance(intensity) / kFullIntensity, 0.0f, 1.0f));
}

void ShaftLights::reset() {
    active_.clear();
    fresh_ = true;
}

void ShaftLights::update(const std::vector<formats::BspWorldLight>& lights, const std::array<float, 3>& eye,
                         std::span<const float> styles, const std::function<bool(const formats::BspWorldLight&)>& seen,
                         float seconds) {
    const auto style_of = [&](const formats::BspWorldLight& l) {
        return l.style >= 0 && static_cast<std::size_t>(l.style) < styles.size()
                   ? styles[static_cast<std::size_t>(l.style)]
                   : (l.style == 0 ? 1.0f : 0.0f);
    };
    struct Candidate {
        std::size_t index;
        float score;
    };
    std::vector<Candidate> candidates;
    for (std::size_t i = 0; i < lights.size(); ++i) {
        const formats::BspWorldLight& l = lights[i];
        if (!lamp(l, any_bulb_) || luminance(l.intensity) * style_of(l) < kMinIntensity) {
            continue;
        }
        const float dx = l.origin[0] - eye[0], dy = l.origin[1] - eye[1], dz = l.origin[2] - eye[2];
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance > kMaxDistance || !seen(l) || (!any_bulb_ && lights_ground(lights, l))) {
            continue;
        }
        // Stronger and nearer first (within 128 units, by strength alone).
        candidates.push_back({i, shaft_strength(l.intensity) / std::max(distance, 128.0f)});
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        return a.score != b.score ? a.score > b.score : a.index < b.index;
    });
    if (candidates.size() > kSlots) {
        candidates.resize(kSlots);
    }
    const float step = fresh_ ? 1.0f : std::max(seconds, 0.0f) / kFadeSeconds;
    fresh_ = false;
    const auto wanted = [&](std::size_t index) {
        return std::any_of(candidates.begin(), candidates.end(), [&](const Candidate& c) { return c.index == index; });
    };
    for (ShaftLight& s : active_) {
        s.weight = std::clamp(s.weight + (wanted(s.light) ? step : -step), 0.0f, 1.0f);
    }
    std::erase_if(active_, [](const ShaftLight& s) { return s.weight <= 0.0f; });
    for (const Candidate& c : candidates) {
        if (active_.size() >= kSlots) {
            break;
        }
        if (std::none_of(active_.begin(), active_.end(), [&](const ShaftLight& s) { return s.light == c.index; })) {
            ShaftLight s;
            s.light = c.index;
            s.weight = std::min(step, 1.0f);
            active_.push_back(s);
        }
    }
    // Each one's light as it is now (its style may flicker).
    for (ShaftLight& s : active_) {
        const formats::BspWorldLight& l = lights[s.light];
        const float brightest = std::max({l.intensity[0], l.intensity[1], l.intensity[2], 1e-6f});
        const float k = shaft_strength(l.intensity) * style_of(l) / brightest;
        s.origin = {l.origin[0], l.origin[1], l.origin[2]};
        s.color = {l.intensity[0] * k, l.intensity[1] * k, l.intensity[2] * k};
        s.direction = {l.normal[0], l.normal[1], l.normal[2]};
        s.spot = l.type == formats::BspLightType::Spot;
        s.cos_outer = s.spot ? l.stopdot2 : -1.0f;
    }
}

} // namespace openbl::game
