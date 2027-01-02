#include "openbl/render/fire_air.hpp"

#include "openbl_fire_air_smoke_ps.h"
#include "openbl_fire_air_smoke_vs.h"
#include "openbl_fire_air_spark_ps.h"
#include "openbl_fire_air_spark_vs.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace openbl::render {

namespace {

constexpr std::size_t kHeader = 20; // float4s (shaders/fire_air.hlsl).
constexpr std::size_t kRows = 3;    // A spark's.

struct PushConstants {
    float view_projection[16];
    float eye[4];
};

} // namespace

FireAir::FireAir(rhi::Device& device) : device_(device) {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_fire_air_smoke_vs;
    pd.vertex_entry = "vs_smoke";
    pd.pixel.spirv = openbl_fire_air_smoke_ps;
    pd.pixel_entry = "ps_smoke";
    pd.vertex_stride = 3 * sizeof(float);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0}};
    pd.texture_count = 1;
    pd.push_constant_size = sizeof(PushConstants);
    pd.shader_data = true;
    pd.cull = rhi::CullMode::None;
    pd.depth_test = false;
    pd.depth_write = false;
    pd.blend = rhi::BlendMode::Premultiplied;
    smoke_ = device.create_pipeline(pd);
    pd.vertex.spirv = openbl_fire_air_spark_vs;
    pd.vertex_entry = "vs_spark";
    pd.pixel.spirv = openbl_fire_air_spark_ps;
    pd.pixel_entry = "ps_spark";
    pd.texture_count = 0;
    pd.depth_test = true;
    sparks_ = device.create_pipeline(pd);
    sampler_ = device.create_sampler({});
    sparks_group_ = device.create_bind_group(*sparks_, *sampler_, {});
    // One quad per index: corners (-1,-1), (1,-1), (1,1), (-1,1) and the index.
    std::vector<float> corners;
    std::vector<std::uint32_t> indices;
    static constexpr float kCorner[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (std::uint32_t i = 0; i < kMaxFireSparks; ++i) {
        for (const auto& c : kCorner) {
            corners.insert(corners.end(), {c[0], c[1], static_cast<float>(i)});
        }
        const std::uint32_t b = i * 4;
        indices.insert(indices.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
    }
    corners_ = device.create_buffer({corners.size() * sizeof(float), rhi::BufferUsage::Vertex},
                                    std::as_bytes(std::span(corners)));
    indices_ = device.create_buffer({indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                    std::as_bytes(std::span(indices)));
}

FireAir::~FireAir() = default;

void FireAir::draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                   const std::array<float, 3>& eye, const Fog& fog, const rhi::Texture& depth,
                   const FireAirFrame& frame) {
    if (frame.amount <= 0.0f) {
        return;
    }
    if (depth_ != &depth) {
        const rhi::Texture* textures[] = {&depth};
        smoke_group_ = device_.create_bind_group(*smoke_, *sampler_, textures);
        depth_ = &depth;
    }
    const std::size_t blazes = std::min(frame.blazes.size(), kMaxBlazes);
    const std::vector<Spark>& drift = frame.drift.sparks();
    const std::size_t sparks = std::min(drift.size(), kMaxFireSparks);
    data_.assign((kHeader + sparks * kRows) * 4, 0.0f);
    const auto row = [&](std::size_t r, float x, float y, float z, float w) {
        float* d = data_.data() + r * 4;
        d[0] = x, d[1] = y, d[2] = z, d[3] = w;
    };
    // The second row of the matrix: the view's up times the projection's scale.
    const auto& m = view_projection;
    const float scale = std::max(std::sqrt(m[1] * m[1] + m[5] * m[5] + m[9] * m[9]), 1e-3f);
    row(0, std::clamp(frame.amount, 0.0f, 1.0f), frame.time, frame.begins, static_cast<float>(blazes));
    row(1, frame.colour[0], frame.colour[1], frame.colour[2],
        2.0f / (scale * static_cast<float>(std::max(device_.frame_height(), 1u))));
    row(2, fog.start, fog.end, fog.water_z, fog.eye_z);
    row(3, fog.color[0], fog.color[1], fog.color[2], fog.mode());
    for (std::size_t i = 0; i < blazes; ++i) {
        const Blaze& b = frame.blazes[i];
        row(4 + i * 2, b.origin[0], b.origin[1], b.origin[2], b.size);
        row(5 + i * 2, b.strength, 0, 0, 0);
    }
    for (std::size_t i = 0; i < sparks; ++i) {
        const Spark& s = drift[i];
        const std::size_t r = kHeader + i * kRows;
        row(r, s.origin[0], s.origin[1], s.origin[2], s.size);
        row(r + 1, s.seed, s.strength, s.ash ? 1.0f : 0.0f, s.heat);
        if (s.ash) {
            row(r + 2, s.tilt, s.yaw, 0, 0);
        } else {
            row(r + 2, s.velocity[0], s.velocity[1], s.velocity[2], 0);
        }
    }
    PushConstants pc{};
    std::memcpy(pc.view_projection, view_projection.data(), sizeof(pc.view_projection));
    std::copy(eye.begin(), eye.end(), pc.eye);
    cmd.set_pipeline(*smoke_);
    cmd.set_vertex_buffer(*corners_);
    cmd.set_index_buffer(*indices_);
    cmd.push_constants(&pc, sizeof(pc));
    cmd.set_bind_group(*smoke_group_);
    const rhi::ShaderDataRef ref = cmd.set_shader_data(data_.data(), data_.size() * sizeof(float));
    cmd.draw_indexed(6, 0);
    if (sparks > 0) {
        cmd.set_pipeline(*sparks_);
        cmd.set_vertex_buffer(*corners_);
        cmd.set_index_buffer(*indices_);
        cmd.push_constants(&pc, sizeof(pc));
        cmd.set_bind_group(*sparks_group_);
        cmd.bind_shader_data(ref);
        cmd.draw_indexed(static_cast<std::uint32_t>(sparks * 6), 0);
    }
}

} // namespace openbl::render
