#include "openbl/game/shaft_lights.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {

namespace {

float attenuate(const formats::BspWorldLight& l, float d) {
    return std::max(l.constant_attn + l.linear_attn * d + l.quadratic_attn * d * d, 1.0f);
}

float brightest(const formats::Vec3& c) {
    return std::max({c[0], c[1], c[2]});
}

float luminance(const formats::Vec3& c) {
    return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
}

} // namespace

float shaft_reach(const formats::BspWorldLight& light) {
    // Where brightest / (c + l d + q d^2) = kShaftCutoff.
    const float at = brightest(light.intensity) / kShaftCutoff;
    const float c = light.constant_attn, l = light.linear_attn, q = light.quadratic_attn;
    float reach = kMaxShaftReach;
    if (q > 0.0f) {
        const float disc = l * l - 4.0f * q * (c - at);
        reach = disc > 0.0f ? std::max((std::sqrt(disc) - l) / (2.0f * q), 0.0f) : 0.0f;
    } else if (l > 0.0f) {
        reach = std::max((at - c) / l, 0.0f);
    }
    if (light.radius > 0.0f) {
        reach = std::min(reach, light.radius);
    }
    return std::min(reach, kMaxShaftReach);
}

void ShaftLights::reset() {
    active_.clear();
    fresh_ = true;
}

void ShaftLights::update(const std::vector<formats::BspWorldLight>& lights, const std::array<float, 3>& eye,
                         std::span<const float> styles,
                         const std::function<bool(const formats::BspWorldLight&, float)>& seen, float seconds) {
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
        if (l.type != formats::BspLightType::Spot &&
            (l.type != formats::BspLightType::Point || l.radius <= 0.0f || l.radius > kMaxPointRadius)) {
            continue;
        }
        const float style = style_of(l);
        if (style <= 0.0f || brightest(l.intensity) * style / attenuate(l, 64.0f) < kMinBrightness) {
            continue;
        }
        const float reach = shaft_reach(l);
        const float dx = l.origin[0] - eye[0], dy = l.origin[1] - eye[1], dz = l.origin[2] - eye[2];
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (reach <= 0.0f || distance - reach > kMaxDistance || !seen(l, reach)) {
            continue;
        }
        // Brighter and nearer first: its light as it reaches the eye, or 64
        // units off if the eye is nearer.
        candidates.push_back({i, luminance(l.intensity) * style / attenuate(l, std::max(distance, 64.0f))});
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
        const float style = style_of(l);
        s.origin = {l.origin[0], l.origin[1], l.origin[2]};
        s.color = {l.intensity[0] * style, l.intensity[1] * style, l.intensity[2] * style};
        s.direction = {l.normal[0], l.normal[1], l.normal[2]};
        s.spot = l.type == formats::BspLightType::Spot;
        s.cos_outer = s.spot ? l.stopdot2 : -1.0f;
        s.cos_inner = s.spot ? std::max(l.stopdot, l.stopdot2 + 0.001f) : -1.0f;
        s.exponent = l.exponent != 0.0f ? l.exponent : 1.0f;
        s.attenuation = {l.constant_attn, l.linear_attn, l.quadratic_attn};
        s.reach = shaft_reach(l);
    }
}

} // namespace openbl::game
