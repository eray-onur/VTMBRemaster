#pragma once

// OpenBL's lamp shadows (docs/RENDERING.md#lamp-shadows; the Visual page's
// Lamp Shadows): the map's lamps near the eye cast the shadows of props
// (railings, benches, bins, cars, poles) onto the world. The lightmaps hold
// what the world's own brushes shadow, not what the props do. Each lamp's
// depth map holds the props as it sees them (a spot along its cone, a bulb
// looking down); the world's shader takes the light the props keep from a
// surface out of its lightmap's light, in the lightmaps' own terms (the
// lamp's intensity over its attenuation), so a shadow is as dark as that
// lamp's share of the light there, and none falls where the lightmap shows
// the lamp does not reach (behind a wall, under a roof).

#include "openbl/formats/bsp.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace openbl::render {

class LampShadows {
public:
    static constexpr std::size_t kMaps = 4;      // Lamps casting at once.
    static constexpr std::uint32_t kSize = 1024; // Each depth map's side.
    static constexpr std::size_t kRows = 9;      // shaders/world.hlsl's float4 rows a lamp.
    static constexpr float kMinReach = 160.0f;   // How far a lamp's shadows reach: its radius, or
    static constexpr float kMaxReach = 1400.0f;  // where its light falls to kReachCutoff, within these.
    static constexpr float kReachCutoff = 0.08f; // Lightmap units (an unlit room's ambient is about 0.05).
    static constexpr float kPointFov = 150.0f;   // Degrees: a bulb's view, straight down.
    static constexpr float kMaxSpotFov = 150.0f;

    struct Lamp {
        const formats::BspWorldLight* light = nullptr;
        float style = 1.0f;  // Its style's brightness now.
        float weight = 1.0f; // How far it has faded in, 0..1.
    };
    // Draws what casts shadows (PropRenderer::draw_shadow_casters) for a
    // lamp's view and projection, from `origin`, within `reach`.
    using Casters = std::function<void(rhi::CommandList&, const std::array<float, 16>& view_projection,
                                       const formats::Vec3& origin, float reach)>;

    // `maps`: the depth maps' targets (WorldRenderer::lamp_shadow_targets),
    // made with sampled depth.
    LampShadows(rhi::Device& device, std::array<rhi::RenderTarget*, kMaps> maps);
    ~LampShadows();

    // Before anything is drawn to the window: each of `lamps` (at most
    // kMaps) draws its casters into its map; the rows the world's shader
    // reads (kRows a lamp, kMaps lamps; a lamp of weight 0 casts none).
    void draw(rhi::CommandList& cmd, std::span<const Lamp> lamps, const Casters& casters);
    const std::array<float, kMaps * kRows * 4>& rows() const { return rows_; }

    // How far a lamp's shadows reach.
    static float reach(const formats::BspWorldLight& light);

private:
    rhi::Device& device_;
    std::array<rhi::RenderTarget*, kMaps> maps_;
    std::unique_ptr<rhi::Pipeline> pipeline_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Texture> white_;
    std::unique_ptr<rhi::BindGroup> group_;
    std::array<float, kMaps * kRows * 4> rows_{};
    bool cleared_ = false; // Every map drawn once, so each holds a depth to read.
};

} // namespace openbl::render
