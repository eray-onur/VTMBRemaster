#include "openbl/render/water_sight_renderer.hpp"

#include "openbl_water_sight_ps.h"
#include "openbl_water_sight_vs.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace openbl::render {

namespace {

// The patches are asked about this much wider and nearer than the water is,
// so that it is in sight a little before it can be seen.
constexpr float kWider = 32.0f;
constexpr float kNearer = 16.0f;
// Nearer to a surface than this the near plane may cut the raised patch.
constexpr float kClose = 48.0f;

struct PushConstants {
    float view_projection[16];
    float eye_z;
    float raise;
};

} // namespace

bool can_ask(std::span<const WaterPlane> planes, const std::vector<std::size_t>& in_view,
             const std::array<float, 3>& eye) {
    return !in_view.empty() && std::all_of(in_view.begin(), in_view.end(), [&](std::size_t p) {
        return p < planes.size() && !planes[p].carried && !planes[p].patches.empty() &&
               std::abs(eye[2] - planes[p].z) >= kClose;
    });
}

WaterSightRenderer::WaterSightRenderer(rhi::Device& device, std::span<const WaterPlane> planes) {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_water_sight_vs;
    pd.pixel.spirv = openbl_water_sight_ps;
    pd.vertex_stride = 3 * sizeof(float);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0}};
    pd.texture_count = 0;
    pd.push_constant_size = sizeof(PushConstants);
    pd.cull = rhi::CullMode::None;
    pd.depth_write = false;
    pd.blend = rhi::BlendMode::Premultiplied;
    pipeline_ = device.create_pipeline(pd);
    std::vector<float> vertices;
    std::vector<std::uint32_t> indices;
    for (const WaterPlane& plane : planes) {
        Range range{static_cast<std::uint32_t>(indices.size()), 0};
        for (const auto& [x0, y0, x1, y1] : plane.patches) {
            const auto b = static_cast<std::uint32_t>(vertices.size() / 3);
            vertices.insert(vertices.end(), {x0 - kWider, y0 - kWider, plane.z, x1 + kWider, y0 - kWider, plane.z,
                                             x1 + kWider, y1 + kWider, plane.z, x0 - kWider, y1 + kWider, plane.z});
            indices.insert(indices.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
        }
        range.count = static_cast<std::uint32_t>(indices.size()) - range.first;
        ranges_.push_back(range);
    }
    if (!indices.empty()) {
        vertices_ = device.create_buffer({vertices.size() * sizeof(float), rhi::BufferUsage::Vertex},
                                         std::as_bytes(std::span(vertices)));
        indices_ = device.create_buffer({indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                        std::as_bytes(std::span(indices)));
    }
}

WaterSightRenderer::~WaterSightRenderer() = default;

void WaterSightRenderer::draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                              const std::array<float, 3>& eye, const std::vector<std::size_t>& planes,
                              std::uint64_t number) {
    if (!indices_) {
        return;
    }
    cmd.set_pipeline(*pipeline_);
    cmd.set_vertex_buffer(*vertices_);
    cmd.set_index_buffer(*indices_);
    PushConstants pc{};
    std::memcpy(pc.view_projection, view_projection.data(), sizeof(pc.view_projection));
    pc.eye_z = eye[2];
    pc.raise = kNearer;
    cmd.push_constants(&pc, sizeof(pc));
    cmd.begin_sample_query(number);
    for (const std::size_t p : planes) {
        if (p < ranges_.size() && ranges_[p].count > 0) {
            cmd.draw_indexed(ranges_[p].count, ranges_[p].first);
        }
    }
    cmd.end_sample_query();
}

} // namespace openbl::render
