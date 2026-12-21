#pragma once

// OpenBL's ambient occlusion (docs/RENDERING.md#ambient-occlusion; the
// Visual page's Ambient Occlusion): corners, creases and the ground under
// characters and props darkened by how much of the sky over each pixel the
// geometry near it hides, worked out from the view's depth after its opaque
// pass and multiplied over it before what is translucent is drawn.

#include "openbl/render/fog.hpp"
#include "openbl/rhi/rhi.hpp"

#include <glm/mat4x4.hpp>

#include <map>
#include <memory>

namespace openbl::render {

class AmbientOcclusion {
public:
    explicit AmbientOcclusion(rhi::Device& device);
    ~AmbientOcclusion();

    // Between the opaque pass into a render target made with sampled depth
    // and its end: the occlusion of what `depth` (its depth_texture()) holds,
    // drawn with `projection`, worked out and blurred across into targets of
    // its own, outside any pass.
    void prepare(rhi::CommandList& cmd, const rhi::Texture& depth, const glm::mat4& projection, const Fog& fog);
    // Into the resumed target: the occlusion blurred down and multiplied over it.
    void apply(rhi::CommandList& cmd);

    static constexpr float kRadius = 32.0f;   // World units: under three feet.
    static constexpr float kStrength = 1.6f;
    static constexpr float kFadeStart = 1500.0f; // View distances where it fades out, unless fog comes sooner.
    static constexpr float kFadeEnd = 3000.0f;

private:
    struct PushConstants {
        float texel[2] = {0, 0};
        float depth_to_z[2] = {0, 0};
        float focal[2] = {0, 0};
        float radius = 0;
        float strength = 0;
        float fade_start = 0;
        float fade_end = 0;
        std::uint32_t mode = 0;
        float pad = 0;
    };
    void pass(rhi::CommandList& cmd, const rhi::Pipeline& pipeline, const rhi::Texture& occlusion,
              std::uint32_t mode);

    rhi::Device& device_;
    std::unique_ptr<rhi::Pipeline> opaque_, modulate_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> corners_, indices_;
    std::unique_ptr<rhi::RenderTarget> occlusion_, across_;
    const rhi::Texture* depth_ = nullptr;
    std::uint32_t samples_ = 0; // The scene target's when depth_ was bound.
    PushConstants constants_;
    std::map<std::pair<const rhi::Texture*, const rhi::Texture*>, std::unique_ptr<rhi::BindGroup>> groups_;
};

} // namespace openbl::render
