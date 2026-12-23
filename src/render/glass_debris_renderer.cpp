#include "openbl/render/glass_debris_renderer.hpp"

#include "openbl_glass_debris_ps.h"
#include "openbl_glass_debris_vs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
#include <span>

namespace openbl::render {

namespace {

constexpr std::size_t kVertexFloats = 8;
constexpr std::size_t kPoseFloats = 16;
constexpr std::uint64_t kRetireAfter = 64; // Draws before a mesh no longer drawn goes.

struct PushConstants {
    float view_projection[16];
    float eye[4];
};

} // namespace

bool glass_debris_in_view(const GlassDebrisDraw& debris, const std::array<float, 16>& view_projection) {
    constexpr float kReach = 24.0f;    // Units: more than a piece goes from its middle.
    constexpr float kFarthest = 3000.0f; // Where one is less than a pixel or so.
    return std::any_of(debris.poses.begin(), debris.poses.end(), [&](const GlassDebrisDraw::Pose& p) {
        const float x = p.rows[3], y = p.rows[7], z = p.rows[11];
        const auto row = [&](std::size_t r) {
            return view_projection[r] * x + view_projection[4 + r] * y + view_projection[8 + r] * z + view_projection[12 + r];
        };
        const auto grows = [&](std::size_t r) { // How fast that row changes, a unit.
            return std::sqrt(view_projection[r] * view_projection[r] + view_projection[4 + r] * view_projection[4 + r] +
                             view_projection[8 + r] * view_projection[8 + r]);
        };
        const float w = row(3);
        return p.fade > 0.0f && w > -kReach && w < kFarthest && std::abs(row(0)) <= w + kReach * (1.0f + grows(0)) &&
               std::abs(row(1)) <= w + kReach * (1.0f + grows(1));
    });
}

GlassDebrisRenderer::GlassDebrisRenderer(rhi::Device& device, MaterialSystem& materials)
    : device_(device), materials_(materials) {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_glass_debris_vs;
    pd.pixel.spirv = openbl_glass_debris_ps;
    pd.vertex_stride = kVertexFloats * sizeof(float);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0}, {1, rhi::Format::RGB32_Float, 12}, {2, rhi::Format::RG32_Float, 24}};
    pd.texture_count = 3;
    pd.push_constant_size = sizeof(PushConstants);
    pd.shader_data = true;
    pd.cull = rhi::CullMode::None;
    pd.depth_write = false;
    pd.blend = rhi::BlendMode::Premultiplied;
    pipeline_ = device.create_pipeline(pd);
    sampler_ = device.create_sampler({});
}

GlassDebrisRenderer::~GlassDebrisRenderer() = default;

void GlassDebrisRenderer::draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                               const std::array<float, 3>& eye, const Fog& fog, const GlassView& glass,
                               const std::vector<GlassDebrisDraw>& debris) {
    ++draws_;
    std::erase_if(meshes_, [&](const auto& m) { return draws_ - m.second.seen > kRetireAfter; });
    if (debris.empty() || !glass.scene) {
        return;
    }
    if (version_ != glass.version) {
        groups_.clear();
        version_ = glass.version;
    }
    cmd.set_pipeline(*pipeline_);
    PushConstants pc{};
    std::memcpy(pc.view_projection, view_projection.data(), sizeof(pc.view_projection));
    std::copy(eye.begin(), eye.end(), pc.eye);
    const auto fog_rows = fog.rows();
    for (const GlassDebrisDraw& d : debris) {
        if (!d.mesh || d.mesh->empty() || d.poses.empty()) {
            continue;
        }
        Mesh& mesh = meshes_[d.id];
        mesh.seen = draws_;
        if (!mesh.vertices) {
            mesh.count = static_cast<std::uint32_t>(d.mesh->size() / kVertexFloats);
            std::vector<std::uint32_t> indices(mesh.count);
            std::iota(indices.begin(), indices.end(), 0u);
            mesh.vertices = device_.create_buffer({d.mesh->size() * sizeof(float), rhi::BufferUsage::Vertex},
                                                  std::as_bytes(std::span(*d.mesh)));
            mesh.indices = device_.create_buffer({indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                                 std::as_bytes(std::span(indices)));
            mesh.envmap = materials_.nearest_cubemap(d.origin);
        }
        auto& group = groups_[mesh.envmap];
        if (!group) {
            const rhi::Texture* textures[] = {glass.scene, glass.softer, mesh.envmap ? mesh.envmap : materials_.black_cube()};
            group = device_.create_bind_group(*pipeline_, *sampler_, textures);
        }
        data_.assign(fog_rows.begin(), fog_rows.end());
        for (const GlassDebrisDraw::Pose& p : d.poses) {
            data_.insert(data_.end(), p.rows.begin(), p.rows.end());
            data_.insert(data_.end(), {p.fade, 0.0f, 0.0f, 0.0f});
        }
        if (data_.size() * sizeof(float) > rhi::kMaxShaderDataSize) {
            continue; // (Never: game::GlassDebris::kMost pieces fit.)
        }
        cmd.set_shader_data(data_.data(), data_.size() * sizeof(float));
        cmd.set_bind_group(*group);
        cmd.push_constants(&pc, sizeof(pc));
        cmd.set_vertex_buffer(*mesh.vertices);
        cmd.set_index_buffer(*mesh.indices);
        cmd.draw_indexed(mesh.count);
    }
    static_assert(kPoseFloats * 3000 + 8 <= rhi::kMaxShaderDataSize / sizeof(float));
}

} // namespace openbl::render
