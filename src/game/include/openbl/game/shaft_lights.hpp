#pragma once

// OpenBL's light shafts (docs/RENDERING.md#light-shafts; the Visual page's
// Light Shafts): which of the map's lamps send rays across the screen. The
// brighter and nearer lamps in view, up to kSlots at a time, each fading in
// as it is picked and out as it is dropped, so none pops. Lamps are spot
// lights, and point lights with a radius of at most kMaxPointRadius (a
// bulb): the wide fill lights maps light whole streets and rooms with stand
// in the air with nothing to see there.

#include "openbl/formats/bsp.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <span>
#include <vector>

namespace openbl::game {

struct ShaftLight {
    std::size_t light = 0; // Its index in BspFile::world_lights.
    std::array<float, 3> origin{};
    // Its hue (brightest channel 1) times its strength (shaft_strength),
    // with its style's brightness.
    std::array<float, 3> color{};
    std::array<float, 3> direction{}; // A spot's.
    bool spot = false;
    float cos_outer = -1.0f; // A spot's outer cone (its stopdot2).
    float weight = 0.0f;     // 0 to 1: fading in, or out.
};

// How strongly a lamp's rays show, 0 to 1: the square root of its
// luminance over kFullIntensity, at most 1, so the maps' street lamps
// (37 000 to 123 000) are no brighter than a shop's (3 000 to 5 000), and a
// candle (1 500) is a little dimmer.
inline constexpr float kFullIntensity = 4000.0f;
float shaft_strength(const formats::Vec3& intensity);

class ShaftLights {
public:
    static constexpr std::size_t kSlots = 8;
    static constexpr float kFadeSeconds = 0.5f;
    static constexpr float kMaxDistance = 3000.0f;  // Lamps farther from the eye are not picked.
    static constexpr float kMinIntensity = 300.0f;  // Nor those dimmer (luminance, with the style).
    static constexpr float kMaxPointRadius = 384.0f;

    // Whether any bulb counts, whatever its radius: for a caller that knows
    // a lamp by its glow (docs/RENDERING.md#lamp-streaks).
    explicit ShaftLights(bool any_bulb = false) : any_bulb_(any_bulb) {}

    // `styles`: each light style's brightness this frame. `seen`: whether a
    // lamp is in the view (on the screen or near its edge, in its PVS).
    // `seconds`: since the last update (the first after reset() is taken as
    // a whole fade).
    void update(const std::vector<formats::BspWorldLight>& lights, const std::array<float, 3>& eye,
                std::span<const float> styles, const std::function<bool(const formats::BspWorldLight&)>& seen,
                float seconds);
    // Those picked, and those still fading out.
    const std::vector<ShaftLight>& lights() const { return active_; }
    void reset();

private:
    std::vector<ShaftLight> active_;
    bool any_bulb_ = false;
    bool fresh_ = true;
};

} // namespace openbl::game
