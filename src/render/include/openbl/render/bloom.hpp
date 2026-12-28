#pragma once

// OpenBL's bloom (docs/RENDERING.md#bloom; the Visual page's Bloom): the
// view's bright parts, neon, lamps and sprites' glows, spread into a soft
// glow added over it. From the view drawn into a target (scene(), or the
// screen feedback's), its bright parts at half size, blurred down a chain
// of smaller targets and back up, then added over the window before the
// HUD. It also puts the view on the window (present_scene): the one step
// between a view's target and the screen.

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
    // asked; a float target for tone mapping if `float_target`); made again
    // when those change.
    const rhi::RenderTarget& scene(bool sampled_depth = false, bool float_target = false);
    // The glow of `frame` (the view as drawn, the window's size): its
    // brightest channel past `threshold` (0..1, with a soft knee to 1)
    // blurred down and up the chain. Before the window's pass. `held`: the
    // share kept back, in a float frame, of the brightness of what only gives
    // back the light on it (docs/RENDERING.md#what-glows).
    void prepare(rhi::CommandList& cmd, const rhi::Texture& frame, float threshold, float held = 0.0f);
    // Onto the window: scene() as drawn, before anything over it, with the
    // glow prepare() made added at `glow` (0: none; add_glow is not used
    // then). If `tone` (OpenBL's: docs/RENDERING.md#tone-mapping), tone
    // mapped, the glow added before the curve; if `dither` (OpenBL's:
    // docs/RENDERING.md#smooth-gradients), brought to the window's levels
    // through a noise of one level, which only a float scene() gains by.
    void present_scene(rhi::CommandList& cmd, bool tone = false, float glow = 0.0f, bool dither = false);
    // The glow prepare() made (half the window's size), if it was.
    const rhi::Texture* glow() const { return levels_[0] ? &levels_[0]->texture() : nullptr; }
    // Onto the window: the glow prepare() made, added at `strength`.
    void add_glow(rhi::CommandList& cmd, float strength);
    // The target to draw the feeding view into (docs/RENDERING.md#feeding-view),
    // the window's size and samples, and that view put over the window: the
    // window darkened by `amount`, the view blended over it by as much; all
    // of it at 1.
    const rhi::RenderTarget& feeding_view();
    void present_feeding_view(rhi::CommandList& cmd, float amount);

    static constexpr std::size_t kLevels = 5; // Half the window's size down to a 32nd.

private:
    void pass(rhi::CommandList& cmd, const rhi::Pipeline& pipeline, const rhi::Texture& source, std::uint32_t mode,
              float threshold, float strength);

    rhi::Device& device_;
    std::unique_ptr<rhi::Pipeline> opaque_, additive_, premultiplied_;
    std::unique_ptr<rhi::Pipeline> present_; // shaders/present.hlsl: the scene and the glow.
    std::map<std::pair<const rhi::Texture*, const rhi::Texture*>, std::unique_ptr<rhi::BindGroup>> present_groups_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> corners_, indices_;
    std::unique_ptr<rhi::RenderTarget> scene_, feeding_;
    std::uint32_t scene_samples_ = 0, feeding_samples_ = 0;
    bool scene_sampled_depth_ = false;
    bool scene_float_ = false;
    std::array<std::unique_ptr<rhi::RenderTarget>, kLevels> levels_;
    std::map<std::pair<const rhi::Pipeline*, const rhi::Texture*>, std::unique_ptr<rhi::BindGroup>> groups_;
};

} // namespace openbl::render
