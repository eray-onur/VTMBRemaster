#pragma once

// OpenBL's light shafts (docs/RENDERING.md#light-shafts; the Visual page's
// Light Shafts): screen-space god rays (volumetric light scattering as a
// post-process, Mitchell, GPU Gems 3 ch. 13). Rays stream across the screen
// from the lamps game::ShaftLights picks: each pixel looks along the line to
// each lamp's place on the screen for a small glow round it, which shows
// only where the scene there is no nearer than the lamp, so poles, railings,
// people and the lamps' own housings cut dark streaks into the rays. Summed
// at half the view's size from its depth after the opaque pass, blurred, and
// added over the view after its translucent pass.

#include "openbl/render/fog.hpp"
#include "openbl/rhi/rhi.hpp"

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <map>
#include <memory>
#include <span>
#include <utility>

namespace openbl::render {

class LightShafts {
public:
    struct Light {
        glm::vec3 origin{0.0f};
        glm::vec3 color{0.0f}; // Hue times strength (game::ShaftLight::color).
        float weight = 1.0f;   // How far it has faded in.
        glm::vec3 direction{0.0f, 0.0f, -1.0f};
        bool spot = false;
        float cos_outer = -1.0f;
    };
    static constexpr std::size_t kMaxLights = 8;

    explicit LightShafts(rhi::Device& device);
    ~LightShafts();

    // Outside any pass, after the opaque pass into a target made with
    // sampled depth (`depth`, its depth_texture()), drawn with `projection`
    // and `view` from `eye`: the rays summed and blurred into targets of its own.
    void prepare(rhi::CommandList& cmd, const rhi::Texture& depth, const glm::mat4& projection, const glm::mat4& view,
                 const glm::vec3& eye, std::span<const Light> lights, const Fog& fog);
    // Into the resumed target: the rays added over it (nothing if prepare had none).
    void apply(rhi::CommandList& cmd);

    static constexpr float kGlowRadius = 20.0f; // World units round a lamp that its rays come from.
    static constexpr float kRayLength = 8.0f;   // How far they reach on the screen, in glow radii...
    static constexpr float kMinRayLength = 0.05f; // ...at least this much of the screen's height,
    static constexpr float kMaxRayLength = 0.35f; // and at most this.
    static constexpr float kStrength = 0.35f;
    static constexpr float kOffScreen = 0.25f; // A lamp this far past the screen's edge (of its size) has faded out.
    static constexpr float kBehind = 24.0f;    // The scene this much nearer than a lamp still lets its glow through.

private:
    struct PushConstants {
        float depth_to_z[2] = {}; // The projection's [2][2] and [3][2].
        float size[2] = {};       // The full view's size in pixels.
        float count = 0;
        float strength = 0;
        float way = 0; // The blur's: 0 across, 1 down.
        float pad = 0;
    };
    const rhi::BindGroup& group(const rhi::Pipeline& pipeline, const rhi::Texture& shafts);
    void fullscreen(rhi::CommandList& cmd, const rhi::Pipeline& pipeline, const rhi::BindGroup& group,
                    const PushConstants& pc, std::span<const float> data = {});

    rhi::Device& device_;
    std::unique_ptr<rhi::Pipeline> march_, blur_, composite_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> corners_, indices_;
    std::unique_ptr<rhi::Texture> black_;
    std::unique_ptr<rhi::RenderTarget> shafts_, across_;
    std::map<std::pair<const rhi::Pipeline*, std::array<const rhi::Texture*, 2>>, std::unique_ptr<rhi::BindGroup>>
        groups_;
    const rhi::Texture* depth_texture_ = nullptr;
    std::uint32_t samples_ = 0;
    bool lit_ = false; // prepare summed some light.
    PushConstants constants_;
};

} // namespace openbl::render
