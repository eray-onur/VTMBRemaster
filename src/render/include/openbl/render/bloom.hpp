#pragma once

// OpenBL's bloom (docs/RENDERING.md#bloom; the Visual page's Bloom): the
// view's bright parts, neon, lamps and sprites' glows, spread into a soft
// glow added over it. From the view drawn into a target (scene(), or the
// screen feedback's), its bright parts at half size, blurred down a chain
// of smaller targets and back up, then added over the window before the
// HUD.

#include "openbl/rhi/rhi.hpp"

#include <array>
#include <map>
#include <memory>

namespace openbl::render {

class Bloom {
public:
    explicit Bloom(rhi::Device& device);
    ~Bloom();

    // The target to draw the view into when nothing else takes it (the
    // window's size and samples, its depth sampled for ambient occlusion if
    // asked); made again when those change.
    const rhi::RenderTarget& scene(bool sampled_depth = false);
    // The glow of `frame` (the view as drawn, the window's size): its
    // brightest channel past `threshold` (0..1, with a soft knee to 1)
    // blurred down and up the chain. Before the window's pass.
    void prepare(rhi::CommandList& cmd, const rhi::Texture& frame, float threshold);
    // Onto the window: scene() as drawn, before anything over it.
    void present_scene(rhi::CommandList& cmd);
    // Onto the window: the glow prepare() made, added at `strength`.
    void add_glow(rhi::CommandList& cmd, float strength);

    static constexpr std::size_t kLevels = 5; // Half the window's size down to a 32nd.

private:
    void pass(rhi::CommandList& cmd, const rhi::Pipeline& pipeline, const rhi::Texture& source, std::uint32_t mode,
              float threshold, float strength);

    rhi::Device& device_;
    std::unique_ptr<rhi::Pipeline> opaque_, additive_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> corners_, indices_;
    std::unique_ptr<rhi::RenderTarget> scene_;
    std::uint32_t scene_samples_ = 0;
    bool scene_sampled_depth_ = false;
    std::array<std::unique_ptr<rhi::RenderTarget>, kLevels> levels_;
    std::map<std::pair<const rhi::Pipeline*, const rhi::Texture*>, std::unique_ptr<rhi::BindGroup>> groups_;
};

} // namespace openbl::render
