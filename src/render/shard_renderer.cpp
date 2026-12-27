#include "openbl/render/shard_renderer.hpp"

#include "openbl_shard_ps.h"
#include "openbl_shard_vs.h"

#include <algorithm>
#include <cstring>
#include <span>

namespace openbl::render {

namespace {

constexpr std::size_t kFogFloats = 8;
constexpr std::size_t kShardFloats = 16;
// Per draw: 256 KB with the fog, within the shader data's size (rhi::kMaxShaderDataSize).
constexpr std::size_t kMaxShards = 4000;

struct PushConstants {
    float view_projection[16];
};

} // namespace

ShardRenderer::ShardRenderer(rhi::Device& device, MaterialSystem& materials) : device_(device), materials_(materials) {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_shard_vs;
    pd.pixel.spirv = openbl_shard_ps;
    pd.vertex_stride = 3 * sizeof(float);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0}};
    pd.texture_count = 1;
    pd.push_constant_size = sizeof(PushConstants);
    pd.shader_data = true;
    pd.cull = rhi::CullMode::None; // $nocull.
    pd.depth_write = false;
    pd.blend = rhi::BlendMode::Alpha; // $translucent.
    pipeline_ = device.create_pipeline(pd);
    sampler_ = device.create_sampler({});
    // One quad per shard slot: corners (0, 0), (1, 0), (1, 1), (0, 1) along
    // its right and up, and the slot.
    std::vector<float> corners;
    std::vector<std::uint32_t> indices;
    static constexpr float kCorner[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    for (std::size_t i = 0; i < kMaxShards; ++i) {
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

ShardRenderer::~ShardRenderer() = default;

const rhi::BindGroup* ShardRenderer::bind_group(std::string_view material) {
    auto it = bind_groups_.find(std::string(material));
    if (it == bind_groups_.end()) {
        std::unique_ptr<rhi::BindGroup> group;
        const RenderMaterial& m = materials_.material(std::string(material));
        if (!m.missing && !m.skip && m.base) {
            const rhi::Texture* textures[] = {m.base};
            group = device_.create_bind_group(*pipeline_, *sampler_, textures);
        }
        it = bind_groups_.emplace(std::string(material), std::move(group)).first;
    }
    return it->second.get();
}

void ShardRenderer::draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                         const std::array<float, 3>& eye, const Fog& fog, const std::vector<ShardDraw>& shards) {
    if (shards.empty()) {
        return;
    }
    // By material, each back to front (the original sorts its particles so).
    std::vector<std::string_view> order;
    for (const ShardDraw& s : shards) {
        if (std::find(order.begin(), order.end(), s.material) == order.end()) {
            order.push_back(s.material);
        }
    }
    const auto distance2 = [&](const ShardDraw& s) {
        const float dx = s.corner[0] - eye[0], dy = s.corner[1] - eye[1], dz = s.corner[2] - eye[2];
        return dx * dx + dy * dy + dz * dz;
    };
    bool bound = false;
    std::vector<const ShardDraw*> group;
    const auto fog_rows = fog.rows();
    for (const std::string_view material : order) {
        const rhi::BindGroup* bind = bind_group(material);
        if (!bind) {
            continue;
        }
        group.clear();
        for (const ShardDraw& s : shards) {
            if (s.material == material) {
                group.push_back(&s);
            }
        }
        std::sort(group.begin(), group.end(),
                  [&](const ShardDraw* a, const ShardDraw* b) { return distance2(*a) > distance2(*b); });
        if (!bound) {
            cmd.set_pipeline(*pipeline_);
            cmd.set_vertex_buffer(*corners_);
            cmd.set_index_buffer(*indices_);
            PushConstants pc{};
            std::memcpy(pc.view_projection, view_projection.data(), sizeof(pc.view_projection));
            cmd.push_constants(&pc, sizeof(pc));
            bound = true;
        }
        cmd.set_bind_group(*bind);
        for (std::size_t first = 0; first < group.size(); first += kMaxShards) {
            const std::size_t count = std::min(kMaxShards, group.size() - first);
            data_.assign(fog_rows.begin(), fog_rows.end());
            for (std::size_t i = first; i < first + count; ++i) {
                const ShardDraw& s = *group[i];
                data_.insert(data_.end(), {s.corner[0], s.corner[1], s.corner[2], 0.0f, s.right[0], s.right[1], s.right[2],
                                           0.0f, s.up[0], s.up[1], s.up[2], 0.0f, s.color[0], s.color[1], s.color[2],
                                           s.color[3]});
            }
            cmd.set_shader_data(data_.data(), data_.size() * sizeof(float));
            cmd.draw_indexed(static_cast<std::uint32_t>(count * 6));
        }
    }
    static_assert(kFogFloats + kMaxShards * kShardFloats <= rhi::kMaxShaderDataSize / sizeof(float));
}

} // namespace openbl::render
