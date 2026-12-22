#pragma once

// OpenBL's light shafts (docs/RENDERING.md#light-shafts; the Visual page's
// Light Shafts): which of the map's lights are drawn lit in the air. The
// nearest bright spot and point lights in view, up to four at a time, each
// fading in as it is picked and out as it is dropped, so none pops. Point
// lights only with a radius of at most kMaxPointRadius: a lamp's bulb, not
// the wide fill lights maps light whole streets and rooms with, which would
// haze the whole view.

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
    std::array<float, 3> color{}; // Its intensity times its style's brightness (linear, 1 full).
    std::array<float, 3> direction{}; // A spot's.
    bool spot = false;
    float cos_outer = -1.0f; // A spot's cones (its stopdot2 and stopdot) and their exponent.
    float cos_inner = -1.0f;
    float exponent = 1.0f;
    std::array<float, 3> attenuation{0.0f, 0.0f, 1.0f}; // Constant, linear, quadratic.
    float reach = 0.0f;  // How far it lights the air (shaft_reach).
    float weight = 0.0f; // 0 to 1: fading in, or out.
};

// How far a light lights the air: where its brightest channel over its
// attenuation falls to kShaftCutoff, no farther than its radius if it has
// one, and at most kMaxShaftReach.
inline constexpr float kShaftCutoff = 0.01f;
inline constexpr float kMaxShaftReach = 1024.0f;
float shaft_reach(const formats::BspWorldLight& light);

class ShaftLights {
public:
    static constexpr std::size_t kSlots = 4;
    static constexpr float kFadeSeconds = 0.5f;
    // Lights whose air is farther than this from the eye are not picked.
    static constexpr float kMaxDistance = 2048.0f;
    // Nor those dimmer than this 64 units off (their brightest channel).
    static constexpr float kMinBrightness = 0.05f;
    static constexpr float kMaxPointRadius = 384.0f;

    // `styles`: each light style's brightness this frame. `seen`: whether a
    // light's air (the sphere of its reach) is in the view. `seconds`: since
    // the last update (the first after reset() is taken as a whole fade).
    void update(const std::vector<formats::BspWorldLight>& lights, const std::array<float, 3>& eye,
                std::span<const float> styles,
                const std::function<bool(const formats::BspWorldLight&, float reach)>& seen, float seconds);
    // Those picked, and those still fading out.
    const std::vector<ShaftLight>& lights() const { return active_; }
    void reset();

private:
    std::vector<ShaftLight> active_;
    bool fresh_ = true;
};

} // namespace openbl::game
