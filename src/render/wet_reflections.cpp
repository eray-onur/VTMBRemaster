#include "openbl/render/wet_reflections.hpp"

#include "openbl_wet_reflections_apply_ps.h"
#include "openbl_wet_reflections_march_ps.h"
#include "openbl_wet_reflections_streaks_ps.h"
#include "openbl_wet_reflections_vs.h"

#include <glm/matrix.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace openbl::render {

namespace {

constexpr std::size_t kStreakRow = 11 + WetReflections::kSteps;
constexpr std::size_t kHeader = kStreakRow + 1; // shaders/wet_reflections.hlsl's rows before the cover's.

std::uint32_t bits(float v) {
    std::uint32_t u;
    std::memcpy(&u, &v, sizeof(u));
    return u;
}

} // namespace

WetReflections::WetReflections(rhi::Device& device) : device_(device) {
    rhi::PipelineDesc fd;
    fd.vertex.spirv = openbl_wet_reflections_vs;
    fd.pixel.spirv = openbl_wet_reflections_march_ps;
    fd.pixel_entry = "ps_march";
    fd.vertex_stride = 2 * sizeof(float);
    fd.attributes = {{0, rhi::Format::RG32_Float, 0}};
    fd.texture_count = 4;
    fd.push_constant_size = sizeof(PushConstants);
    fd.shader_data = true;
    fd.cull = rhi::CullMode::None;
    fd.depth_test = false;
    fd.depth_write = false;
    march_ = device_.create_pipeline(fd);
    fd.pixel.spirv = openbl_wet_reflections_streaks_ps;
    fd.pixel_entry = "ps_streaks";
    streaks_ = device_.create_pipeline(fd);
    fd.pixel.spirv = openbl_wet_reflections_apply_ps;
    fd.pixel_entry = "ps_apply";
    fd.blend = rhi::BlendMode::Premultiplied;
    apply_ = device_.create_pipeline(fd);

    rhi::SamplerDesc sd; // Reading the scene between pixels, the reflections scaled up.
    sd.filter = rhi::Filter::Linear;
    sd.address = rhi::AddressMode::Clamp;
    sd.max_anisotropy = 1.0f;
    sampler_ = device_.create_sampler(sd);
    const float corners[] = {0, 0, 1, 0, 1, 1, 0, 1};
    const std::uint32_t indices[] = {0, 1, 2, 0, 2, 3};
    corners_ = device_.create_buffer({sizeof(corners), rhi::BufferUsage::Vertex}, std::as_bytes(std::span(corners)));
    indices_ = device_.create_buffer({sizeof(indices), rhi::BufferUsage::Index}, std::as_bytes(std::span(indices)));
    const std::array<std::uint8_t, 4> black{0, 0, 0, 255};
    const std::span<const std::byte> mip = std::as_bytes(std::span(black));
    black_ = device_.create_texture({1, 1, 1, rhi::Format::RGBA8_UNorm}, std::span(&mip, 1));
}

WetReflections::~WetReflections() = default;

const rhi::BindGroup& WetReflections::group(const rhi::Pipeline& pipeline, const rhi::Texture& input,
                                            const rhi::Texture* streaks) {
    const std::array<const rhi::Texture*, 4> textures{depth_texture_, &input, floors_ ? floors_ : black_.get(),
                                                      streaks ? streaks : black_.get()};
    auto& g = groups_[{&pipeline, textures}];
    if (!g) {
        g = device_.create_bind_group(pipeline, *sampler_, textures);
    }
    return *g;
}

void WetReflections::fullscreen(rhi::CommandList& cmd, const rhi::Pipeline& pipeline, const rhi::BindGroup& group) {
    cmd.set_pipeline(pipeline);
    cmd.bind_shader_data(data_ref_);
    cmd.set_bind_group(group);
    const PushConstants pc;
    cmd.push_constants(&pc, sizeof(pc));
    cmd.set_vertex_buffer(*corners_);
    cmd.set_index_buffer(*indices_);
    cmd.draw_indexed(6);
}

void WetReflections::prepare(rhi::CommandList& cmd, const rhi::Texture& color, const rhi::Texture& depth,
                             const glm::mat4& projection, const glm::mat4& view, const glm::vec3& eye,
                             const Fog& fog, const Cover& cover, const Settings& settings) {
    ready_ = false;
    const float wetness = std::clamp(settings.wetness, 0.0f, 1.0f);
    const bool wet = wetness > 0.0f && (settings.streets || settings.puddles) && !cover.halves.empty();
    if (!(wet || settings.floors) || (fog.enabled && fog.water)) {
        return; // Dry (or nothing known of where rain stops) with no polished floors, or under water.
    }
    floors_ = settings.floors;
    const auto cells = static_cast<std::int32_t>(std::lround(std::sqrt(static_cast<double>(cover.halves.size() * 2))));
    data_.assign(kHeader * 4 + cover.halves.size() + cover.surfaces.size() + cover.gloss.size(), 0);
    const auto set = [&](std::size_t row, std::size_t k, float v) { data_[row * 4 + k] = bits(v); };
    data_[0] = static_cast<std::uint32_t>(cover.corner[0]);
    data_[1] = static_cast<std::uint32_t>(cover.corner[1]);
    data_[2] = static_cast<std::uint32_t>(cells);
    set(0, 3, kCellSize);
    set(1, 0, projection[2][2]);
    set(1, 1, projection[3][2]);
    set(1, 2, projection[0][0]);
    set(1, 3, projection[1][1]);
    const float width = static_cast<float>(depth.desc().width), height = static_cast<float>(depth.desc().height);
    set(2, 0, 1.0f / width);
    set(2, 1, 1.0f / height);
    set(2, 2, wetness);
    set(2, 3, kDarkening);
    const glm::mat4 inverse = glm::inverse(view);
    for (std::size_t row = 0; row < 3; ++row) {
        for (std::size_t k = 0; k < 4; ++k) {
            set(3 + row, k, inverse[static_cast<glm::length_t>(k)][static_cast<glm::length_t>(row)]);
        }
    }
    set(6, 0, eye.x);
    set(6, 1, eye.y);
    set(6, 2, eye.z);
    // The grid's reach about the eye, less a few cells for its lag behind it.
    set(6, 3, static_cast<float>(cells / 2 - 8) * kCellSize);
    const std::array<float, 8> rows = fog.rows();
    for (std::size_t k = 0; k < 8; ++k) {
        set(7 + k / 4, k % 4, rows[k]);
    }
    set(9, 0, kStreak);
    set(9, 1, std::clamp(settings.rain, 0.0f, 1.0f));
    // The rings' clock, kept small enough for a float's precision.
    set(9, 2, static_cast<float>(std::fmod(static_cast<double>(settings.time), 3600.0)));
    set(9, 3, settings.puddles ? 1.0f : 0.0f);
    set(10, 0, settings.streets ? 1.0f : 0.0f);
    const auto steps = settings.steps.last(std::min(settings.steps.size(), kSteps));
    set(10, 1, static_cast<float>(steps.size()));
    set(10, 2, settings.floors ? 1.0f : 0.0f);
    set(10, 3, wet ? 1.0f : 0.0f);
    for (std::size_t i = 0; i < steps.size(); ++i) {
        for (std::size_t k = 0; k < 4; ++k) {
            set(11 + i, k, steps[i][k]);
        }
    }
    // The lamps' rows after the cover's words, and their tables of walls after those.
    const std::size_t lamps = wet ? std::min(settings.lamps.size(), kLamps) : 0;
    if (lamps > 0) {
        const std::size_t first = (data_.size() + 3) / 4;
        data_.resize((first + lamps * (2 + LightWalls::kRows)) * 4, 0);
        set(kStreakRow, 0, static_cast<float>(lamps));
        set(kStreakRow, 1, static_cast<float>(first));
        std::vector<float> walls;
        for (std::size_t i = 0; i < lamps; ++i) {
            const Lamp& l = settings.lamps[i];
            for (std::size_t k = 0; k < 3; ++k) {
                set(first + i * 2, k, l.origin[k]);
                set(first + i * 2 + 1, k, l.color[k]);
            }
            set(first + i * 2, 3, l.reach);
            if (l.walls) {
                const std::size_t table = first + lamps * 2 + i * LightWalls::kRows;
                set(first + i * 2 + 1, 3, static_cast<float>(table));
                walls.clear();
                append_light_walls(walls, *l.walls);
                std::memcpy(data_.data() + table * 4, walls.data(), walls.size() * sizeof(float));
            }
        }
    }
    auto out = data_.begin() + static_cast<std::ptrdiff_t>(kHeader * 4);
    out = std::copy(cover.halves.begin(), cover.halves.end(), out);
    out = std::copy(cover.surfaces.begin(), cover.surfaces.end(), out);
    std::copy(cover.gloss.begin(), cover.gloss.end(), out);

    if (depth_texture_ != &depth || samples_ != device_.msaa()) {
        groups_.clear(); // Another scene target, or one made again.
        depth_texture_ = &depth;
        samples_ = device_.msaa();
    }
    const std::uint32_t w = std::max(depth.desc().width / 2, 1u), h = std::max(depth.desc().height / 2, 1u);
    if (!mirrored_ || mirrored_->texture().desc().width != w || mirrored_->texture().desc().height != h) {
        groups_.clear();
        // Float: what it mirrors may be drawn past white (tone mapping).
        mirrored_ = device_.create_render_target(w, h, 1, false, rhi::Format::RGBA16_Float);
        streaked_.reset();
    }
    const float clear[4] = {0, 0, 0, 0};
    cmd.begin_render_target(*mirrored_, clear);
    cmd.set_pipeline(*march_);
    data_ref_ = cmd.set_shader_data(data_.data(), data_.size() * sizeof(std::uint32_t));
    fullscreen(cmd, *march_, group(*march_, color));
    cmd.end_render_target();
    streaking_ = lamps > 0;
    if (streaking_) {
        if (!streaked_) {
            streaked_ = device_.create_render_target(w, h, 1, false, rhi::Format::RGBA16_Float);
        }
        cmd.begin_render_target(*streaked_, clear);
        fullscreen(cmd, *streaks_, group(*streaks_, color));
        cmd.end_render_target();
    }
    ready_ = true;
}

void WetReflections::apply(rhi::CommandList& cmd) {
    if (!ready_ || !mirrored_ || !depth_texture_) {
        return;
    }
    fullscreen(cmd, *apply_, group(*apply_, mirrored_->texture(), streaking_ ? &streaked_->texture() : nullptr));
    ready_ = false;
}

} // namespace openbl::render
