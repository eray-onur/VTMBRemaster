#include "openbl/render/beam_renderer.hpp"

#include "openbl_beam_ps.h"
#include "openbl_beam_vs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <span>

namespace openbl::render {

namespace {

constexpr std::size_t kMaxSegments = 4096; // Per draw.

struct PushConstants {
    float view_projection[16];
    float eye[4];
};

} // namespace

BeamRenderer::BeamRenderer(rhi::Device& device, MaterialSystem& materials) : device_(device), materials_(materials) {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_beam_vs;
    pd.pixel.spirv = openbl_beam_ps;
    pd.vertex_stride = 3 * sizeof(float);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0}};
    pd.texture_count = 1;
    pd.push_constant_size = sizeof(PushConstants);
    pd.shader_data = true;
    pd.cull = rhi::CullMode::None;
    pd.depth_write = false;
    pd.blend = rhi::BlendMode::Additive;
    pipeline_ = device.create_pipeline(pd);
    sampler_ = device.create_sampler({});
    // One quad per segment slot: corners (-1,-1), (1,-1), (1,1), (-1,1) and the slot index.
    std::vector<float> corners;
    std::vector<std::uint32_t> indices;
    static constexpr float kCorner[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (std::size_t i = 0; i < kMaxSegments; ++i) {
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

BeamRenderer::~BeamRenderer() = default;

const rhi::BindGroup* BeamRenderer::bind_group(const std::string& material) {
    auto it = bind_groups_.find(material);
    if (it == bind_groups_.end()) {
        std::unique_ptr<rhi::BindGroup> group;
        const RenderMaterial& m = materials_.material(material);
        if (!m.missing && !m.skip && m.base) {
            const rhi::Texture* textures[] = {m.base};
            group = device_.create_bind_group(*pipeline_, *sampler_, textures);
        }
        it = bind_groups_.emplace(material, std::move(group)).first;
    }
    return it->second.get();
}

void BeamRenderer::draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                        const std::array<float, 3>& eye, const std::vector<BeamDraw>& beams, float time) {
    if (beams.empty()) {
        return;
    }
    // By material.
    std::unordered_map<std::string, std::vector<float>> data;
    std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
    for (const BeamDraw& b : beams) {
        const float dx = b.end[0] - b.start[0], dy = b.end[1] - b.start[1], dz = b.end[2] - b.start[2];
        const float length = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (length < 1e-3f || b.width <= 0.0f) {
            continue;
        }
        // Segments: one every 16 units, 2 to 64 (OpenBL's: Source's DrawSegs
        // was not read in client.dll); a beam with no noise is one.
        const int count = b.noise > 0 ? std::clamp(static_cast<int>(length / 16.0f), 2, 64) : 1;
        // Two axes across it, for the noise.
        std::array<float, 3> axis{dx / length, dy / length, dz / length};
        std::array<float, 3> p1{-axis[1], axis[0], 0.0f};
        if (std::hypot(p1[0], p1[1]) < 1e-3f) {
            p1 = {1, 0, 0};
        }
        const float l1 = std::sqrt(p1[0] * p1[0] + p1[1] * p1[1] + p1[2] * p1[2]);
        for (float& v : p1) {
            v /= l1;
        }
        const std::array<float, 3> p2{axis[1] * p1[2] - axis[2] * p1[1], axis[2] * p1[0] - axis[0] * p1[2],
                                      axis[0] * p1[1] - axis[1] * p1[0]};
        // Noise: up to a tenth of a unit per point of NoiseAmplitude, none at
        // the ends (OpenBL's reading). The texture: once per 100 units,
        // scrolling a tenth of TextureScroll a second (OpenBL's).
        const float amplitude = b.noise * 0.1f;
        const float v0 = std::fmod(time * b.scroll * 0.1f, 1.0f);
        std::vector<std::array<float, 3>> points(static_cast<std::size_t>(count) + 1);
        for (int i = 0; i <= count; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(count);
            std::array<float, 3> p{b.start[0] + dx * t, b.start[1] + dy * t, b.start[2] + dz * t};
            if (i > 0 && i < count && amplitude > 0) {
                const float n1 = unit(noise_rng_) * amplitude, n2 = unit(noise_rng_) * amplitude;
                for (std::size_t k = 0; k < 3; ++k) {
                    p[k] += p1[k] * n1 + p2[k] * n2;
                }
            }
            points[static_cast<std::size_t>(i)] = p;
        }
        auto& out = data[b.material];
        for (int i = 0; i < count; ++i) {
            const float ta = static_cast<float>(i) / static_cast<float>(count);
            const float tb = static_cast<float>(i + 1) / static_cast<float>(count);
            const auto shade = [&](float t) {
                float s = 1.0f;
                if (b.shade_start) {
                    s *= t;
                }
                if (b.shade_end) {
                    s *= 1.0f - t;
                }
                return s * b.color[3];
            };
            const auto& a = points[static_cast<std::size_t>(i)];
            const auto& e = points[static_cast<std::size_t>(i) + 1];
            const float sa = shade(ta), se = shade(tb);
            out.insert(out.end(), {a[0], a[1], a[2], b.width, e[0], e[1], e[2], v0 + length * ta * 0.01f,
                                   b.color[0] * sa, b.color[1] * sa, b.color[2] * sa, v0 + length * tb * 0.01f,
                                   b.color[0] * se, b.color[1] * se, b.color[2] * se, 0.0f});
        }
    }
    bool bound = false;
    for (auto& [material, floats] : data) {
        const rhi::BindGroup* group = bind_group(material);
        if (!group || floats.empty()) {
            continue;
        }
        if (!bound) {
            cmd.set_pipeline(*pipeline_);
            cmd.set_vertex_buffer(*corners_);
            cmd.set_index_buffer(*indices_);
            PushConstants pc{};
            std::memcpy(pc.view_projection, view_projection.data(), sizeof(pc.view_projection));
            pc.eye[0] = eye[0];
            pc.eye[1] = eye[1];
            pc.eye[2] = eye[2];
            cmd.push_constants(&pc, sizeof(pc));
            bound = true;
        }
        cmd.set_bind_group(*group);
        const std::size_t segments = std::min(floats.size() / 16, kMaxSegments);
        cmd.set_shader_data(floats.data(), segments * 16 * sizeof(float));
        cmd.draw_indexed(static_cast<std::uint32_t>(segments * 6));
    }
}

} // namespace openbl::render
