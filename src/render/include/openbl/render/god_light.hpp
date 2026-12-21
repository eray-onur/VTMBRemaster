#pragma once

// Draws Bach's holy light's cone of rays (game::GodLightRays; client.dll's
// CGodLight): engine/vertexcoloradditive (UnlitGeneric, $additive,
// $vertexcolor, $ignorez): added, no depth test, no texture.

#include "openbl/rhi/rhi.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace openbl::render {

class GodLightRenderer {
public:
    // `indices` over the mesh's vertices (game::GodLightRays::indices()), `vertices` of them.
    GodLightRenderer(rhi::Device& device, std::span<const std::uint32_t> indices, std::uint32_t vertices);
    ~GodLightRenderer();
    // `mesh`: 8 floats a vertex (position, then colour), as game::GodLightRays::mesh().
    void draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection, const std::vector<float>& mesh);

private:
    std::unique_ptr<rhi::Pipeline> pipeline_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Texture> white_;
    std::unique_ptr<rhi::BindGroup> group_;
    std::unique_ptr<rhi::Buffer> slots_, indices_;
    std::uint32_t index_count_ = 0, vertex_count_ = 0;
};

} // namespace openbl::render
