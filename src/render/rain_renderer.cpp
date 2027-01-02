#include "openbl/render/rain_renderer.hpp"

#include "openbl_rain_curtain_ps.h"
#include "openbl_rain_curtain_vs.h"
#include "openbl_rain_drop_ps.h"
#include "openbl_rain_drop_vs.h"
#include "openbl_rain_flash_ps.h"
#include "openbl_rain_flash_vs.h"
#include "openbl_rain_splash_ps.h"
#include "openbl_rain_splash_vs.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace openbl::render {

namespace {

constexpr std::size_t kHeader = 32; // uint4s (shaders/rain.hlsl).
constexpr std::uint32_t kQuads = RainRenderer::kMaxDrops;

struct PushConstants {
    float view_projection[16];
    float eye[4];
};

std::uint32_t bits(float f) {
    std::uint32_t u = 0;
    std::memcpy(&u, &f, sizeof u);
    return u;
}

} // namespace

RainRenderer::RainRenderer(rhi::Device& device) : device_(device) {
    rhi::PipelineDesc pd;
    pd.vertex_stride = 3 * sizeof(float);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0}};
    pd.texture_count = 0;
    pd.push_constant_size = sizeof(PushConstants);
    pd.shader_data = true;
    pd.cull = rhi::CullMode::None;
    pd.depth_write = false;
    pd.blend = rhi::BlendMode::Premultiplied;
    const auto make = [&](std::span<const std::uint32_t> vs, const char* vs_entry, std::span<const std::uint32_t> ps,
                          const char* ps_entry) {
        pd.vertex.spirv = vs;
        pd.vertex_entry = vs_entry;
        pd.pixel.spirv = ps;
        pd.pixel_entry = ps_entry;
        return device.create_pipeline(pd);
    };
    drops_ = make(openbl_rain_drop_vs, "vs_drop", openbl_rain_drop_ps, "ps_drop");
    splashes_ = make(openbl_rain_splash_vs, "vs_splash", openbl_rain_splash_ps, "ps_splash");
    curtains_ = make(openbl_rain_curtain_vs, "vs_curtain", openbl_rain_curtain_ps, "ps_curtain");
    pd.depth_test = false;
    flash_ = make(openbl_rain_flash_vs, "vs_flash", openbl_rain_flash_ps, "ps_flash");
    sampler_ = device.create_sampler({});
    group_ = device.create_bind_group(*drops_, *sampler_, {});
    // One quad per index: corners (-1,-1), (1,-1), (1,1), (-1,1) and the index.
    std::vector<float> corners;
    std::vector<std::uint32_t> indices;
    corners.reserve(static_cast<std::size_t>(kQuads) * 12);
    indices.reserve(static_cast<std::size_t>(kQuads) * 6);
    static constexpr float kCorner[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (std::uint32_t i = 0; i < kQuads; ++i) {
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

RainRenderer::~RainRenderer() = default;

void RainRenderer::bind(rhi::CommandList& cmd, const rhi::Pipeline& pipeline,
                        const std::array<float, 16>& view_projection, const std::array<float, 3>& eye) {
    cmd.set_pipeline(pipeline);
    cmd.set_bind_group(*group_);
    cmd.set_vertex_buffer(*corners_);
    cmd.set_index_buffer(*indices_);
    PushConstants pc{};
    std::memcpy(pc.view_projection, view_projection.data(), sizeof(pc.view_projection));
    pc.eye[0] = eye[0];
    pc.eye[1] = eye[1];
    pc.eye[2] = eye[2];
    cmd.push_constants(&pc, sizeof(pc));
}

void RainRenderer::draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                        const std::array<float, 3>& eye, float pixel_scale, const Fog& fog, const RainFrame& frame) {
    const float intensity = std::clamp(frame.intensity, 0.0f, 1.0f);
    if (intensity <= 0.0f || frame.halves.empty()) {
        return;
    }
    data_.assign(kHeader * 4 + frame.halves.size() + frame.surfaces.size(), 0);
    const auto set = [&](std::size_t row, std::size_t k, float v) { data_[row * 4 + k] = bits(v); };
    data_[0] = static_cast<std::uint32_t>(frame.corner[0]);
    data_[1] = static_cast<std::uint32_t>(frame.corner[1]);
    data_[2] = static_cast<std::uint32_t>(std::lround(std::sqrt(static_cast<double>(frame.halves.size() * 2))));
    set(0, 3, 16.0f); // game::RainCover::kCellSize.
    set(1, 0, intensity);
    set(1, 1, frame.flash);
    set(1, 2, frame.time);
    set(1, 3, kExposure);
    set(2, 0, frame.wind[0]);
    set(2, 1, frame.wind[1]);
    set(2, 2, kFallSpeed);
    set(2, 3, std::max(frame.slowed, 1.0f));
    const std::size_t passed = std::min(frame.passed.size(), kMaxPassed);
    data_[7 * 4 + 3] = static_cast<std::uint32_t>(passed);
    for (std::size_t i = 0; i < passed; ++i) {
        for (std::size_t k = 0; k < 4; ++k) {
            set(24 + i, k, frame.passed[i][k]);
        }
    }
    for (std::size_t k = 0; k < 3; ++k) {
        set(3, k, frame.camera_velocity[k]);
    }
    const std::size_t lights = std::min(frame.lights.size(), kMaxLights);
    data_[3 * 4 + 3] = static_cast<std::uint32_t>(lights);
    // The night's own light on the rain: dim and cold.
    set(4, 0, 0.035f);
    set(4, 1, 0.04f);
    set(4, 2, 0.055f);
    set(4, 3, 0.22f * intensity); // The curtains' strength.
    for (std::size_t k = 0; k < 3; ++k) {
        set(5, k, fog.color[k]);
    }
    set(5, 3, fog.mode());
    set(6, 0, fog.start);
    set(6, 1, fog.end);
    set(6, 2, fog.water_z);
    set(6, 3, fog.eye_z);
    set(7, 0, pixel_scale);
    set(7, 1, frame.drift[0]);
    set(7, 2, frame.drift[1]);
    for (std::size_t i = 0; i < lights; ++i) {
        const RainLight& l = frame.lights[i];
        for (std::size_t k = 0; k < 3; ++k) {
            set(8 + i * 2, k, l.origin[k]);
            set(9 + i * 2, k, l.color[k]);
        }
        set(8 + i * 2, 3, l.reach);
    }
    std::copy(frame.halves.begin(), frame.halves.end(), data_.begin() + kHeader * 4);
    std::copy(frame.surfaces.begin(), frame.surfaces.end(),
              data_.begin() + static_cast<std::ptrdiff_t>(kHeader * 4 + frame.halves.size()));
    const std::size_t bytes = data_.size() * sizeof(std::uint32_t);

    // The curtains furthest, then the drops, then the splashes.
    bind(cmd, *curtains_, view_projection, eye);
    const rhi::ShaderDataRef ref = cmd.set_shader_data(data_.data(), bytes);
    cmd.draw_indexed(kCurtainQuads * 6);
    bind(cmd, *drops_, view_projection, eye);
    cmd.bind_shader_data(ref);
    const auto drops = static_cast<std::uint32_t>(static_cast<float>(kMaxDrops) * intensity);
    cmd.draw_indexed(drops * 6);
    bind(cmd, *splashes_, view_projection, eye);
    cmd.bind_shader_data(ref);
    const auto splashes = static_cast<std::uint32_t>(static_cast<float>(kSplashes) * intensity);
    cmd.draw_indexed(splashes * 6);
}

void RainRenderer::draw_flash(rhi::CommandList& cmd, float flash) {
    if (flash <= 0.0f) {
        return;
    }
    data_.assign(kHeader * 4, 0);
    data_[1 * 4 + 1] = bits(flash);
    bind(cmd, *flash_, {}, {});
    cmd.set_shader_data(data_.data(), data_.size() * sizeof(std::uint32_t));
    cmd.draw_indexed(6);
}

} // namespace openbl::render
