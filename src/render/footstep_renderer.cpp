#include "openbl/render/footstep_renderer.hpp"

#include "openbl_footstep_ps.h"
#include "openbl_footstep_vs.h"

#include <algorithm>
#include <cstring>
#include <span>

namespace openbl::render {

namespace {

constexpr std::size_t kFogFloats = 8;
constexpr std::size_t kQuadFloats = 16;
static_assert((kFogFloats + FootstepRenderer::kMaxQuads * kQuadFloats) * sizeof(float) <= rhi::kMaxShaderDataSize);

struct PushConstants {
    float view_projection[16];
};

} // namespace

FootstepRenderer::FootstepRenderer(rhi::Device& device) {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_footstep_vs;
    pd.pixel.spirv = openbl_footstep_ps;
    pd.vertex_stride = 3 * sizeof(float);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0}};
    pd.push_constant_size = sizeof(PushConstants);
    pd.shader_data = true;
    pd.cull = rhi::CullMode::None;
    pd.depth_write = false;
    pd.blend = rhi::BlendMode::Alpha;
    pipeline_ = device.create_pipeline(pd);
    // One quad a slot: corners -1..1 along its right and up, and the slot.
    std::vector<float> corners;
    std::vector<std::uint32_t> indices;
    static constexpr float kCorner[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (std::size_t i = 0; i < kMaxQuads; ++i) {
        for (const auto& c : kCorner) {
            corners.insert(corners.end(), {c[0], c[1], static_cast<float>(i)});
        }
        const auto b = static_cast<std::uint32_t>(i * 4);
        indices.insert(indices.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
    }
    corners_ = device.create_buffer({corners.size() * sizeof(float), rhi::BufferUsage::Vertex},
                                    std::as_bytes(std::span(corners)));
    indices_ = device.create_buffer({indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                    std::as_bytes(std::span(indices)));
}

FootstepRenderer::~FootstepRenderer() = default;

void FootstepRenderer::draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection, const Fog& fog,
                            const std::vector<FootstepQuad>& quads) {
    if (quads.empty()) {
        return;
    }
    const std::size_t count = std::min(quads.size(), kMaxQuads);
    const auto fog_rows = fog.rows();
    data_.assign(fog_rows.begin(), fog_rows.end());
    for (std::size_t i = 0; i < count; ++i) {
        const FootstepQuad& q = quads[i];
        data_.insert(data_.end(), {q.center[0], q.center[1], q.center[2], static_cast<float>(q.shape), q.right[0],
                                   q.right[1], q.right[2], 0.0f, q.up[0], q.up[1], q.up[2], 0.0f, q.color[0],
                                   q.color[1], q.color[2], q.color[3]});
    }
    cmd.set_pipeline(*pipeline_);
    cmd.set_vertex_buffer(*corners_);
    cmd.set_index_buffer(*indices_);
    PushConstants pc{};
    std::memcpy(pc.view_projection, view_projection.data(), sizeof(pc.view_projection));
    cmd.push_constants(&pc, sizeof(pc));
    cmd.set_shader_data(data_.data(), data_.size() * sizeof(float));
    cmd.draw_indexed(static_cast<std::uint32_t>(count * 6));
}

} // namespace openbl::render
