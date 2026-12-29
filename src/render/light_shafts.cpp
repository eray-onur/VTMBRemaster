#include "openbl/render/light_shafts.hpp"

#include "openbl_light_shafts_centre_ps.h"
#include "openbl_light_shafts_composite_ps.h"
#include "openbl_light_shafts_march_ps.h"
#include "openbl_light_shafts_rows_ps.h"
#include "openbl_light_shafts_source_ps.h"
#include "openbl_light_shafts_vs.h"

#include <glm/geometric.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace openbl::render {

LightShafts::LightShafts(rhi::Device& device) : device_(device) {
    rhi::PipelineDesc fd;
    fd.vertex.spirv = openbl_light_shafts_vs;
    fd.pixel.spirv = openbl_light_shafts_source_ps;
    fd.pixel_entry = "ps_source";
    fd.vertex_stride = 2 * sizeof(float);
    fd.attributes = {{0, rhi::Format::RG32_Float, 0}};
    fd.texture_count = 4;
    fd.push_constant_size = sizeof(PushConstants);
    fd.shader_data = true;
    fd.cull = rhi::CullMode::None;
    fd.depth_test = false;
    fd.depth_write = false;
    source_ = device_.create_pipeline(fd);
    fd.pixel.spirv = openbl_light_shafts_rows_ps;
    fd.pixel_entry = "ps_rows";
    rows_ = device_.create_pipeline(fd);
    fd.pixel.spirv = openbl_light_shafts_centre_ps;
    fd.pixel_entry = "ps_centre";
    centre_pipeline_ = device_.create_pipeline(fd);
    fd.pixel.spirv = openbl_light_shafts_march_ps;
    fd.pixel_entry = "ps_march";
    march_ = device_.create_pipeline(fd);
    fd.shader_data = false;
    fd.pixel.spirv = openbl_light_shafts_composite_ps;
    fd.pixel_entry = "ps_composite";
    fd.blend = rhi::BlendMode::Additive;
    composite_ = device_.create_pipeline(fd);

    rhi::SamplerDesc sd; // Halving the scene, reading the fixtures between pixels, scaling the rays up.
    sd.filter = rhi::Filter::Linear;
    sd.address = rhi::AddressMode::Clamp;
    sd.max_anisotropy = 1.0f;
    sampler_ = device_.create_sampler(sd);
    const float corners[] = {0, 0, 1, 0, 1, 1, 0, 1};
    const std::uint32_t indices[] = {0, 1, 2, 0, 2, 3};
    corners_ = device_.create_buffer({sizeof(corners), rhi::BufferUsage::Vertex}, std::as_bytes(std::span(corners)));
    indices_ = device_.create_buffer({sizeof(indices), rhi::BufferUsage::Index}, std::as_bytes(std::span(indices)));
    const std::uint8_t black[4] = {0, 0, 0, 255}; // The textures a pass does not take.
    const std::span<const std::byte> mip = std::as_bytes(std::span(black));
    black_ = device_.create_texture({1, 1, 1, rhi::Format::RGBA8_UNorm}, std::span(&mip, 1));
    rows_target_ = device_.create_render_target(static_cast<std::uint32_t>(2 * kMaxLights), kMaxGrid, 1, false,
                                                rhi::Format::RGBA16_Float);
    // Three pixels a lamp; float, as the passes' other targets: a street
    // lamp's light is a few thousandths, and in 8 bits a step of it is a
    // third of its rays and tints them.
    for (auto& centres : centres_) {
        centres = device_.create_render_target(static_cast<std::uint32_t>(3 * kMaxLights), 1, 1, false,
                                               rhi::Format::RGBA16_Float);
    }
}

LightShafts::~LightShafts() = default;

const rhi::BindGroup& LightShafts::group(const rhi::Pipeline& pipeline, const rhi::Texture& input,
                                         const rhi::Texture* centres, const rhi::Texture* rows) {
    const std::array<const rhi::Texture*, 4> textures{depth_texture_, &input, centres ? centres : black_.get(),
                                                      rows ? rows : black_.get()};
    auto& g = groups_[{&pipeline, textures}];
    if (!g) {
        g = device_.create_bind_group(pipeline, *sampler_, textures);
    }
    return *g;
}

void LightShafts::fullscreen(rhi::CommandList& cmd, const rhi::Pipeline& pipeline, const rhi::BindGroup& group,
                             const PushConstants& pc, std::span<const float> data) {
    cmd.set_pipeline(pipeline);
    if (!data.empty()) {
        cmd.set_shader_data(data.data(), data.size() * sizeof(float));
    }
    cmd.set_bind_group(group);
    cmd.push_constants(&pc, sizeof(pc));
    cmd.set_vertex_buffer(*corners_);
    cmd.set_index_buffer(*indices_);
    cmd.draw_indexed(6);
}

void LightShafts::prepare(rhi::CommandList& cmd, const rhi::Texture& color, const rhi::Texture& depth,
                          const glm::mat4& projection,
                          const glm::mat4& view, const glm::vec3& eye, std::span<const Light> lights,
                          const Fog& fog, float seconds) {
    lit_ = false;
    const std::vector<std::size_t> last = std::exchange(last_lights_, {});
    if (fog.enabled && fog.water) {
        return; // Under water.
    }
    const float width = static_cast<float>(depth.desc().width), height = static_cast<float>(depth.desc().height);
    const glm::mat4 view_projection = projection * view;
    // How far this frame's reading of a lamp takes over from the last's: all
    // the way when no time has passed (a still picture from another place).
    const float ease = seconds > 0.0f ? 1.0f - std::exp(-seconds / kEaseSeconds) : 1.0f;
    // Each lamp's place on the screen, where its fixture is looked for and its rays' reach.
    std::vector<float> data;
    std::size_t count = 0;
    for (const Light& l : lights) {
        if (count >= kMaxLights) {
            break;
        }
        const glm::vec4 clip = view_projection * glm::vec4(l.origin, 1.0f);
        if (clip.w < 8.0f) {
            continue; // Behind the eye, or at it.
        }
        const float u = clip.x / clip.w * 0.5f + 0.5f, v = clip.y / clip.w * 0.5f + 0.5f;
        // Faded out past the screen's edge.
        const float out = std::max({-u, u - 1.0f, -v, v - 1.0f, 0.0f});
        float k = l.weight * std::clamp(1.0f - out / kOffScreen, 0.0f, 1.0f);
        // A spot shows its rays most to an eye in its cone, less from aside.
        if (l.spot) {
            const float facing = glm::dot(l.direction, glm::normalize(eye - l.origin));
            const float t = std::clamp((facing - (l.cos_outer - 0.3f)) / 0.4f, 0.0f, 1.0f);
            k *= 0.35f + 0.65f * t * t * (3.0f - 2.0f * t);
        }
        // Lost in the fog as it thickens.
        if (fog.enabled && fog.end > fog.start) {
            k *= 1.0f - std::clamp((clip.w - fog.start) / (fog.end - fog.start), 0.0f, 1.0f);
        }
        if (k <= 0.0f) {
            continue;
        }
        const float radius = std::clamp(kSourceRadius * std::abs(projection[1][1]) * 0.5f * height / clip.w, 3.0f,
                                        0.25f * height);
        const float fixture = std::max(radius * kFixtureRadius / kSourceRadius, 2.0f);
        const float reach = std::clamp(fixture * kRayLength, kMinRayLength * height, kMaxRayLength * height);
        // The fixture's own colour carries the hue; the lamp's strength scales it.
        const float strength = std::max({l.color.r, l.color.g, l.color.b});
        data.insert(data.end(), {u, v, clip.w, radius});
        // The rays' pattern: the same for the lamp from wherever it is seen.
        const float seed = std::fmod(std::abs(l.origin.x * 0.731f + l.origin.y * 0.417f + l.origin.z * 0.173f), 97.0f);
        data.insert(data.end(), {strength * k, fixture, seed, reach});
        const auto then = std::find(last.begin(), last.end(), l.id);
        data.insert(data.end(), {then == last.end() ? -1.0f : static_cast<float>(then - last.begin()),
                                 ease, 0.0f, 0.0f});
        last_lights_.push_back(l.id);
        ++count;
    }
    if (count == 0) {
        return;
    }
    if (depth_texture_ != &depth || samples_ != device_.msaa()) {
        groups_.clear(); // Another scene target, or one made again.
        depth_texture_ = &depth;
        samples_ = device_.msaa();
    }
    const std::uint32_t w = std::max(depth.desc().width / 2, 1u), h = std::max(depth.desc().height / 2, 1u);
    if (!shafts_ || shafts_->texture().desc().width != w || shafts_->texture().desc().height != h) {
        groups_.clear();
        source_target_ = device_.create_render_target(w, h, 1, false, rhi::Format::RGBA16_Float);
        shafts_ = device_.create_render_target(w, h, 1, false, rhi::Format::RGBA16_Float);
    }
    PushConstants pc;
    pc.depth_to_z[0] = projection[2][2];
    pc.depth_to_z[1] = projection[3][2];
    pc.size[0] = width;
    pc.size[1] = height;
    pc.count = static_cast<float>(count);
    pc.strength = kStrength;
    pc.threshold = kThreshold;
    const float clear[4] = {0, 0, 0, 1};
    cmd.begin_render_target(*source_target_, clear);
    fullscreen(cmd, *source_, group(*source_, color), pc, data);
    cmd.end_render_target();
    cmd.begin_render_target(*rows_target_, clear);
    fullscreen(cmd, *rows_, group(*rows_, source_target_->texture()), pc, data);
    cmd.end_render_target();
    const rhi::Texture& before = centres_[centre_]->texture();
    centre_ = 1 - centre_;
    const rhi::RenderTarget& centres = *centres_[centre_];
    cmd.begin_render_target(centres, clear);
    fullscreen(cmd, *centre_pipeline_,
               group(*centre_pipeline_, source_target_->texture(), &before, &rows_target_->texture()), pc, data);
    cmd.end_render_target();
    cmd.begin_render_target(*shafts_, clear);
    fullscreen(cmd, *march_, group(*march_, source_target_->texture(), &centres.texture()), pc, data);
    cmd.end_render_target();
    constants_ = pc;
    lit_ = true;
}

void LightShafts::apply(rhi::CommandList& cmd) {
    if (!lit_ || !shafts_ || !depth_texture_) {
        return;
    }
    fullscreen(cmd, *composite_, group(*composite_, shafts_->texture()), constants_);
    lit_ = false;
}

} // namespace openbl::render
