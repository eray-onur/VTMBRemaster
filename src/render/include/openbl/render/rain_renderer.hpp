#pragma once

// Enhanced rain (OpenBL's; docs/RENDERING.md#enhanced-rain), in place of
// the maps' rain that follows the player (attach type 11): thin streaks
// lined up with each drop's motion past the camera, lit by the lamps near
// them (brightest with a lamp behind them) and by lightning, splashes where
// they land, and curtains of rain further off; all of it stops where
// game::RainCover's columns say rain stops (roofs, awnings, indoors). And
// the sky's flash while lightning strikes. Drawn from each quad's index on
// the GPU (shaders/rain.hlsl).

#include "openbl/render/fog.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace openbl::render {

struct RainLight {
    std::array<float, 3> origin{};
    float reach = 0;              // Nothing of it past this far.
    std::array<float, 3> color{}; // Linear.
};

struct RainFrame {
    float intensity = 0; // 0 to 1: how much of the rain falls (the emitters' rate).
    float flash = 0;     // Lightning, 0 to 1.
    float time = 0;      // Seconds.
    std::array<float, 3> camera_velocity{}; // Units a second.
    std::array<float, 2> wind{};            // Units a second.
    // How far the wind has carried the rain since `time`'s last whole hour
    // (units): where the drops are across. The wind gusts, so this is its
    // sum over the time, not the wind now times the time.
    std::array<float, 2> drift{};
    std::vector<RainLight> lights;          // At most kMaxLights.
    // Under the player's Celerity (docs/scripting/disciplines.md#celeritys-feel):
    // how much faster than the rain the one who sees it is, and where their
    // feet were, with the seconds since: no drop has come through them.
    float slowed = 1;
    std::vector<std::array<float, 4>> passed; // At most kMaxPassed.
    // game::RainCover::Grid's: the columns' corner cell and their halves.
    std::array<std::int32_t, 2> corner{};
    std::span<const std::uint32_t> halves;
    std::span<const std::uint32_t> surfaces; // A bit a column: it ends on a surface (splashes).
};

class RainRenderer {
public:
    static constexpr std::size_t kMaxLights = 8, kMaxPassed = 8;
    static constexpr std::uint32_t kMaxDrops = 16000;
    static constexpr std::uint32_t kSplashes = 2500;
    static constexpr std::uint32_t kCurtainQuads = 3 * 64;
    static constexpr float kFallSpeed = 560.0f;
    static constexpr float kExposure = 0.022f; // A streak shows this many seconds of its motion.

    explicit RainRenderer(rhi::Device& device);
    ~RainRenderer();

    // Over the view, after its translucent pass (depth-tested, not written):
    // `pixel_scale`: a pixel's width at view depth 1 (2 / (projection's
    // [1][1] x the view's height in pixels)).
    void draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection, const std::array<float, 3>& eye,
              float pixel_scale, const Fog& fog, const RainFrame& frame);
    // Over the sky, before anything else is drawn on it: added light.
    void draw_flash(rhi::CommandList& cmd, float flash);

private:
    void bind(rhi::CommandList& cmd, const rhi::Pipeline& pipeline, const std::array<float, 16>& view_projection,
              const std::array<float, 3>& eye);

    rhi::Device& device_;
    std::unique_ptr<rhi::Pipeline> drops_, splashes_, curtains_, flash_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::BindGroup> group_;
    std::unique_ptr<rhi::Buffer> corners_, indices_;
    std::vector<std::uint32_t> data_; // The shader data, made each draw.
};

} // namespace openbl::render
