#pragma once

// OpenBL's wet reflections (docs/RENDERING.md#wet-reflections; the Visual
// page's Wet Reflections): ground the rain falls on, once wet, mirrors what
// is drawn above it, by screen-space reflections. Which ground is where
// game::RainCover's columns say the rain stops on a surface, facing up, at
// that height (not under a roof, an awning or a colonnade), as glossy as its
// material gets wet (none on water, which has reflections of its own; little
// on grass or dirt; most on concrete, tile or asphalt). Marched at half the
// view's size from its colour and depth once its translucent pass is drawn
// (so the lamps' glows and the signs are in it), then over the view blurred
// down the screen into the streaks of a rough wet street, by Fresnel's law,
// the wet ground darkened a little. Puddles (the Visual page's Puddles):
// on flat ground that holds water, patches from a noise fixed in the world
// that spread as it gets wetter, mirroring sharply and darker, broken by
// the rings of the rain's drops landing in them.

#include "openbl/render/fog.hpp"
#include "openbl/render/light_walls.hpp"
#include "openbl/rhi/rhi.hpp"

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace openbl::render {

class WetReflections {
public:
    // Where rain stops: game::RainCover::Grid's.
    struct Cover {
        std::array<std::int32_t, 2> corner{};
        std::span<const std::uint32_t> halves;
        std::span<const std::uint32_t> surfaces;
        std::span<const std::uint32_t> gloss;
    };
    // A lamp that leaves a streak (OpenBL's; docs/RENDERING.md#lamp-streaks):
    // where its glow is, how far from it the ground may be, its colour as it
    // is now, and what of the ground the walls round it hide from it.
    struct Lamp {
        std::array<float, 3> origin{};
        float reach = 0;
        std::array<float, 3> color{};
        std::shared_ptr<const LightWalls> walls;
    };
    struct Settings {
        float wetness = 0; // 0..1.
        float rain = 0;    // How hard it rains, 0..1: the drops' rings.
        float time = 0;    // Seconds, for the rings.
        bool streets = true; // Wet ground mirrors (Wet Reflections).
        bool puddles = true; // Puddles on it (Puddles).
        // Rings spreading in the puddles where feet stepped (Wet Footsteps):
        // x, y, seconds since, strength 0..1; the last kSteps of them.
        std::span<const std::array<float, 4>> steps{};
        // Floor reflections (OpenBL's; docs/RENDERING.md#floor-reflections):
        // how much each pixel of a polished floor mirrors, wet or not
        // (WorldRenderer::draw_floor_gloss); null: none.
        const rhi::Texture* floors = nullptr;
        std::span<const Lamp> lamps{}; // At most kLamps of them.
    };

    explicit WetReflections(rhi::Device& device);
    ~WetReflections();

    // Outside any pass, once the view's translucent pass is drawn into a
    // target made with sampled depth (`color`, its texture(); `depth`, its
    // depth_texture()) with `projection` and `view` from `eye`: the
    // reflections of the wet ground and its puddles, as `settings` has
    // them, marched into a target of their own.
    void prepare(rhi::CommandList& cmd, const rhi::Texture& color, const rhi::Texture& depth,
                 const glm::mat4& projection, const glm::mat4& view, const glm::vec3& eye, const Fog& fog,
                 const Cover& cover, const Settings& settings);
    // Into the resumed target: the reflections over it (nothing if prepare had none).
    void apply(rhi::CommandList& cmd);

    static constexpr std::size_t kSteps = 8;   // wet_reflections.hlsl's kFootsteps.
    static constexpr std::size_t kLamps = 8;
    static constexpr float kCellSize = 16.0f;  // game::RainCover::kCellSize.
    static constexpr float kDarkening = 0.12f; // How much darker wet ground gets, fully wet.
    static constexpr float kStreak = 0.035f;   // How far down the screen the blur reaches (of its height).

private:
    struct PushConstants {
        std::uint32_t mode = 0;
        float pad[3] = {};
    };
    const rhi::BindGroup& group(const rhi::Pipeline& pipeline, const rhi::Texture& input,
                                const rhi::Texture* streaks = nullptr);
    void fullscreen(rhi::CommandList& cmd, const rhi::Pipeline& pipeline, const rhi::BindGroup& group);

    rhi::Device& device_;
    std::unique_ptr<rhi::Pipeline> march_, streaks_, apply_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> corners_, indices_;
    std::unique_ptr<rhi::RenderTarget> mirrored_, streaked_;
    std::map<std::pair<const rhi::Pipeline*, std::array<const rhi::Texture*, 4>>, std::unique_ptr<rhi::BindGroup>>
        groups_;
    std::unique_ptr<rhi::Texture> black_; // Stands in for the floors' gloss without floors.
    const rhi::Texture* floors_ = nullptr; // This frame's (Settings::floors).
    const rhi::Texture* depth_texture_ = nullptr;
    std::uint32_t samples_ = 0;
    std::vector<std::uint32_t> data_;
    rhi::ShaderDataRef data_ref_;
    bool streaking_ = false; // It has lamps' streaks too.
    bool ready_ = false; // prepare marched some.
};

} // namespace openbl::render
