#pragma once

// What OpenBL's realistic glass sees through itself and in its reflections
// (docs/RENDERING.md#realistic-glass): a copy of the view as drawn before
// the first pane, and two blurred ones, a quarter and an eighth of its size.

#include "openbl/rhi/rhi.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace openbl::render {

// A hit a pane has taken without breaking, drawn as cracks round it.
struct GlassHit {
    std::array<float, 3> at{}; // On the pane; of a brush entity, as the map places it.
    std::int32_t entity = -1;  // The brush entity (it may move); -1: the world.
    float seed = 0;            // Which cracks (any number from 0 to 100).
    float radius = 8;          // Units the longest crack reaches.
    float cracks = 12;         // How many run out of it.
    float hole = 0;            // The hole's radius; 0: none.
};
inline constexpr std::size_t kMaxGlassHits = 12; // Drawn at a time: the nearest (glass.hlsl).

// What the world and the props draw a view's glass with. The textures are
// null until the view reaches its first pane (GlassScene::copy).
struct GlassView {
    const rhi::Texture* scene = nullptr;
    const rhi::Texture* soft = nullptr;
    const rhi::Texture* softer = nullptr;
    const rhi::Texture* depth = nullptr;
    std::uint64_t version = 0;             // Changes with the textures.
    std::array<float, 2> depth_terms{};    // Distance = [1] / (depth + [0]).
    const std::vector<GlassHit>* hits = nullptr;
};

class GlassScene {
public:
    explicit GlassScene(rhi::Device& device);
    ~GlassScene();

    // Outside any pass, once `view` holds what is behind the glass (its
    // depth in `depth`): copies it, and gives `out` the textures.
    void copy(rhi::CommandList& cmd, const rhi::Texture& view, const rhi::Texture& depth, GlassView& out);

private:
    rhi::Device& device_;
    std::unique_ptr<rhi::Pipeline> pipeline_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> corners_, indices_;
    std::array<std::unique_ptr<rhi::RenderTarget>, 4> levels_; // Each half the one before.
    std::map<const rhi::Texture*, std::unique_ptr<rhi::BindGroup>> groups_;
    const rhi::Texture* view_ = nullptr; // The last copied, and its depth.
    const rhi::Texture* depth_ = nullptr;
    std::uint64_t version_ = 0;
};

} // namespace openbl::render
