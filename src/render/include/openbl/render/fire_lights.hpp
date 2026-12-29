#pragma once

// OpenBL's moving fire light (docs/RENDERING.md#moving-fire-light): the rows
// the shaders read (shaders/fire_light.hlsli) for the fires' lights that
// waver now, filled by FireLights: the maps' candles, torches and fires
// that stand in a light that never changes. The lights beside them waver a
// little up and as much down, each in its own time: the nearest
// kFireLights to the eye, fading in and out so that none starts or stops at
// once. A light the map flickers itself (its style) or switches is left alone.

#include "openbl/formats/bsp.hpp"
#include "openbl/render/prop_lighting.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <string_view>
#include <vector>

namespace openbl::render {

constexpr std::size_t kFireLights = 8;
// A light's four rows: origin and reach (0: none, and none after it),
// intensity and by how much it is up or down now (a share of itself),
// attenuation and inner cone (2: a bulb), direction and outer cone.
constexpr std::size_t kFireRows = 4;
constexpr std::size_t kFireFloats = kFireLights * kFireRows * 4;
using FireRows = std::array<float, kFireFloats>;

// By how much a model's local light is up or down now: 0 unless it is one
// of the fires' (both places are read from the map's same world light).
inline float fire_wave(const FireRows& rows, const LocalLight& light) {
    if (light.type != LocalLight::Type::Point && light.type != LocalLight::Type::Spot) {
        return 0.0f;
    }
    for (std::size_t i = 0; i < kFireLights; ++i) {
        const float* r = rows.data() + i * kFireRows * 4;
        if (r[3] <= 0.0f) {
            break;
        }
        if (std::abs(r[0] - light.position[0]) + std::abs(r[1] - light.position[1]) +
                std::abs(r[2] - light.position[2]) <
            0.5f) {
            return r[7];
        }
    }
    return 0.0f;
}

// How much the light of what an entity shows wavers, as a share of itself:
// a flame by its candle sprite, torch model or fire particles; 0 for
// anything else.
float fire_amount(std::string_view classname, std::string_view model, std::string_view particles);
// A fire's wave at `time` seconds, -1 to 1 and 0 in the mean.
float fire_waver(double time, float phase);

class FireLights {
public:
    struct Light {
        std::size_t light = 0;  // Its index in BspFile::world_lights,
        std::size_t entity = 0; // the nearest fire's in BspFile::entities,
        float amount = 0.0f;    // and fire_amount's.
        float weight = 0.0f;    // 0 to 1: faded in.
    };
    static constexpr float kNear = 64.0f;         // A light no farther from a fire is its light.
    static constexpr float kMaxDistance = 1500.0f; // From the eye.
    static constexpr float kFadeSeconds = 0.5f;

    FireLights() = default;
    explicit FireLights(const formats::BspFile& bsp);

    // `burning`: whether an entity's fire is there now. `seen`: whether a
    // light can be in the view (its PVS). `seconds`: since the last update.
    void update(const formats::BspFile& bsp, const std::array<float, 3>& eye, double time, float seconds,
                const std::function<bool(std::size_t entity)>& burning,
                const std::function<bool(const formats::BspWorldLight&)>& seen);
    const FireRows& rows() const { return rows_; }
    const std::vector<Light>& lights() const { return lights_; }

private:
    std::vector<Light> lights_; // Every steady light beside a fire.
    FireRows rows_{};
    bool fresh_ = true;
};

} // namespace openbl::render
