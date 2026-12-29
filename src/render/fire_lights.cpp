#include "openbl/render/fire_lights.hpp"

#include "openbl/render/lamp_receiver.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>

namespace openbl::render {

namespace {

constexpr float kCandle = 0.10f;
constexpr float kFire = 0.16f;

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

float distance2(const formats::Vec3& a, const std::array<float, 3>& b) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}

} // namespace

float fire_amount(std::string_view classname, std::string_view model, std::string_view particles) {
    const std::string m = lower(model), p = lower(particles);
    if (classname == "env_sprite") {
        return m.find("sprites/candle") != std::string::npos ? kCandle : 0.0f;
    }
    if (classname == "env_particle") {
        for (const std::string_view fire : {"fire1_emitter", "fire2_emitter", "fire3_emitter", "barrelfire", "torch_emitter",
                                            "fireplace_emitter", "stovefire"}) {
            if (p.find(fire) != std::string::npos) {
                return kFire;
            }
        }
        return 0.0f;
    }
    if (classname.starts_with("prop_")) {
        return m.ends_with("skulltorch.mdl") ? kFire : (m.ends_with("candelabra_candles.mdl") ? kCandle : 0.0f);
    }
    return 0.0f;
}

float fire_waver(double time, float phase) {
    constexpr double kTurn = 6.283185307179586;
    const auto wave = [&](double hertz, double shift) {
        return static_cast<float>(std::sin(kTurn * std::fmod(time * hertz, 1.0) + shift * phase));
    };
    return 0.45f * wave(0.9, 1.0) + 0.3f * wave(2.3, 1.7) + 0.25f * wave(4.1, 2.9);
}

FireLights::FireLights(const formats::BspFile& bsp) {
    struct Fire {
        std::size_t entity;
        std::array<float, 3> at;
        float amount;
    };
    std::vector<Fire> fires;
    for (std::size_t i = 0; i < bsp.entities.size(); ++i) {
        const auto& e = bsp.entities[i];
        const auto value = [&](const char* key) {
            const auto it = e.find(key);
            return it == e.end() ? std::string_view() : std::string_view(it->second);
        };
        const float amount = fire_amount(value("classname"), value("model"), value("particle_definition"));
        Fire f{i, {}, amount};
        if (amount > 0.0f &&
            std::sscanf(std::string(value("origin")).c_str(), "%f %f %f", &f.at[0], &f.at[1], &f.at[2]) == 3) {
            fires.push_back(f);
        }
    }
    for (std::size_t i = 0; i < bsp.world_lights.size(); ++i) {
        const formats::BspWorldLight& l = bsp.world_lights[i];
        // A steady lamp of a fire's colour: a blue or white one beside a
        // candle is another light.
        if ((l.type != formats::BspLightType::Point && l.type != formats::BspLightType::Spot) || l.style != 0 ||
            l.intensity[0] <= 0.0f || l.intensity[1] > l.intensity[0] || l.intensity[2] > 0.85f * l.intensity[0]) {
            continue;
        }
        const Fire* nearest = nullptr;
        float best = kNear * kNear;
        for (const Fire& f : fires) {
            if (const float d = distance2(l.origin, f.at); d < best) {
                best = d;
                nearest = &f;
            }
        }
        if (nearest) {
            lights_.push_back({i, nearest->entity, nearest->amount, 0.0f});
        }
    }
}

void FireLights::update(const formats::BspFile& bsp, const std::array<float, 3>& eye, double time, float seconds,
                        const std::function<bool(std::size_t)>& burning,
                        const std::function<bool(const formats::BspWorldLight&)>& seen) {
    rows_.fill(0.0f);
    struct Near {
        float distance;
        std::size_t index;
    };
    std::vector<Near> wanted;
    for (std::size_t i = 0; i < lights_.size(); ++i) {
        const formats::BspWorldLight& l = bsp.world_lights[lights_[i].light];
        const float d2 = distance2(l.origin, eye);
        if (d2 < kMaxDistance * kMaxDistance && burning(lights_[i].entity) && seen(l)) {
            wanted.push_back({std::sqrt(d2), i});
        }
    }
    std::sort(wanted.begin(), wanted.end(), [](const Near& a, const Near& b) {
        return a.distance != b.distance ? a.distance < b.distance : a.index < b.index;
    });
    wanted.resize(std::min(wanted.size(), kFireLights));
    std::vector<bool> keep(lights_.size(), false);
    for (const Near& n : wanted) {
        keep[n.index] = true;
    }
    const float step = fresh_ ? 1.0f : std::clamp(seconds, 0.0f, 0.25f) / kFadeSeconds;
    fresh_ = false;
    std::size_t shown = 0;
    for (std::size_t i = 0; i < lights_.size(); ++i) {
        if (!keep[i] && lights_[i].weight > 0.0f) {
            lights_[i].weight = std::max(lights_[i].weight - step, 0.0f);
        }
        shown += lights_[i].weight > 0.0f;
    }
    for (const Near& n : wanted) {
        // One starts only where a slot is free: those going out keep theirs.
        Light& l = lights_[n.index];
        if (l.weight > 0.0f || shown < kFireLights) {
            shown += l.weight <= 0.0f;
            l.weight = std::min(l.weight + step, 1.0f);
        }
    }
    std::size_t slot = 0;
    for (const Light& f : lights_) {
        if (f.weight <= 0.0f || slot == kFireLights) {
            continue;
        }
        const formats::BspWorldLight& l = bsp.world_lights[f.light];
        const bool spot = l.type == formats::BspLightType::Spot;
        float* r = rows_.data() + slot++ * kFireRows * 4;
        r[0] = l.origin[0];
        r[1] = l.origin[1];
        r[2] = l.origin[2];
        r[3] = light_reach(l);
        r[4] = l.intensity[0];
        r[5] = l.intensity[1];
        r[6] = l.intensity[2];
        // (By the fire and not the light: two lights of one fire go together.)
        r[7] = f.amount * f.weight * fire_waver(time, static_cast<float>(f.entity % 97) * 0.7f);
        r[8] = l.constant_attn;
        r[9] = l.linear_attn;
        r[10] = l.quadratic_attn;
        r[11] = spot ? std::max(std::min(l.stopdot, 1.0f), l.stopdot2 + 0.001f) : 2.0f;
        r[12] = l.normal[0];
        r[13] = l.normal[1];
        r[14] = l.normal[2];
        r[15] = spot ? l.stopdot2 : -2.0f;
    }
}

} // namespace openbl::render
