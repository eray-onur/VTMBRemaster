#include "openbl/render/light_shafts.hpp"

#include "openbl/render/world_renderer.hpp"

#include "openbl_light_shafts_blur_ps.h"
#include "openbl_light_shafts_composite_ps.h"
#include "openbl_light_shafts_depth_ps.h"
#include "openbl_light_shafts_depth_vs.h"
#include "openbl_light_shafts_march_ps.h"
#include "openbl_light_shafts_vs.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/mat3x3.hpp>

#include <algorithm>
#include <cstring>
#include <vector>

namespace openbl::render {

namespace {

// Each face looks along its axis, its up the opposite of the axis its rows
// run along (the cube faces' convention: +X, -X, +Y, -Y, +Z, -Z), as the
// viewer draws the map's cubemaps.
constexpr std::array<std::array<glm::vec3, 2>, 6> kFaces{{{glm::vec3(1, 0, 0), glm::vec3(0, 1, 0)},
                                                          {glm::vec3(-1, 0, 0), glm::vec3(0, 1, 0)},
                                                          {glm::vec3(0, 1, 0), glm::vec3(0, 0, -1)},
                                                          {glm::vec3(0, -1, 0), glm::vec3(0, 0, 1)},
                                                          {glm::vec3(0, 0, 1), glm::vec3(0, 1, 0)},
                                                          {glm::vec3(0, 0, -1), glm::vec3(0, 1, 0)}}};
constexpr std::uint32_t kModeComposite = 1;

} // namespace

LightShafts::LightShafts(rhi::Device& device) : device_(device) {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_light_shafts_depth_vs;
    pd.pixel.spirv = openbl_light_shafts_depth_ps;
    pd.vertex_entry = "vs_depth";
    pd.pixel_entry = "ps_depth";
    pd.vertex_stride = WorldRenderer::kVertexStride;
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0}};
    pd.texture_count = 1;
    pd.push_constant_size = sizeof(PushConstants);
    pd.cull = rhi::CullMode::None; // Both sides of a brush cast.
    depth_ = device_.create_pipeline(pd);

    rhi::PipelineDesc fd;
    fd.vertex.spirv = openbl_light_shafts_vs;
    fd.pixel.spirv = openbl_light_shafts_march_ps;
    fd.pixel_entry = "ps_march";
    fd.vertex_stride = 2 * sizeof(float);
    fd.attributes = {{0, rhi::Format::RG32_Float, 0}};
    fd.texture_count = 6;
    fd.push_constant_size = sizeof(PushConstants);
    fd.shader_data = true;
    fd.cull = rhi::CullMode::None;
    fd.depth_test = false;
    fd.depth_write = false;
    march_ = device_.create_pipeline(fd);
    fd.shader_data = false;
    fd.pixel.spirv = openbl_light_shafts_blur_ps;
    fd.pixel_entry = "ps_blur";
    blur_ = device_.create_pipeline(fd);
    fd.pixel.spirv = openbl_light_shafts_composite_ps;
    fd.pixel_entry = "ps_composite";
    fd.blend = rhi::BlendMode::Additive;
    composite_ = device_.create_pipeline(fd);

    rhi::SamplerDesc sd; // The shadows hold distances: never blended.
    sd.filter = rhi::Filter::Nearest;
    sd.address = rhi::AddressMode::Clamp;
    sd.max_anisotropy = 1.0f;
    sampler_ = device_.create_sampler(sd);
    const float corners[] = {0, 0, 1, 0, 1, 1, 0, 1};
    const std::uint32_t indices[] = {0, 1, 2, 0, 2, 3};
    corners_ = device_.create_buffer({sizeof(corners), rhi::BufferUsage::Vertex}, std::as_bytes(std::span(corners)));
    indices_ = device_.create_buffer({sizeof(indices), rhi::BufferUsage::Index}, std::as_bytes(std::span(indices)));

    const std::uint8_t white[4 * 6] = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
                                       255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
    const std::uint8_t black[4] = {0, 0, 0, 255};
    {
        const std::span<const std::byte> mip = std::as_bytes(std::span(white).first(4));
        white_ = device_.create_texture({1, 1, 1, rhi::Format::RGBA8_UNorm}, std::span(&mip, 1));
    }
    {
        // Every distance the farthest: no shadow (stands in for lights not drawn).
        rhi::TextureDesc cd{1, 1, 1, rhi::Format::RGBA8_UNorm};
        cd.cube = true;
        const std::span<const std::byte> mip = std::as_bytes(std::span(white));
        far_cube_ = device_.create_texture(cd, std::span(&mip, 1));
    }
    {
        const std::span<const std::byte> mip = std::as_bytes(std::span(black));
        black_ = device_.create_texture({1, 1, 1, rhi::Format::RGBA8_UNorm}, std::span(&mip, 1));
    }
    const rhi::Texture* textures[] = {white_.get()};
    depth_group_ = device_.create_bind_group(*depth_, *sampler_, textures);
}

LightShafts::~LightShafts() = default;

void LightShafts::clear() {
    groups_.clear();
    shadows_.clear();
}

const rhi::Texture* LightShafts::shadow(std::size_t key) {
    for (auto it = shadows_.begin(); it != shadows_.end(); ++it) {
        if (it->key == key) {
            shadows_.splice(shadows_.begin(), shadows_, it);
            return shadows_.front().cube.get();
        }
    }
    return nullptr;
}

void LightShafts::draw_shadow(rhi::CommandList& cmd, const WorldRenderer& world, const Light& light,
                              const rhi::Texture& cube) {
    if (!face_) {
        face_ = device_.create_render_target(kShadowSize, kShadowSize);
    }
    glm::mat4 projection = glm::perspective(glm::radians(90.0f), 1.0f, 1.0f, light.reach + 16.0f);
    projection[1][1] *= -1.0f; // Vulkan clip space has +Y down.
    const glm::vec3 r(light.reach);
    const formats::Vec3 lo{light.origin.x - r.x, light.origin.y - r.y, light.origin.z - r.z};
    const formats::Vec3 hi{light.origin.x + r.x, light.origin.y + r.y, light.origin.z + r.z};
    for (std::uint32_t f = 0; f < 6; ++f) {
        const float far[4] = {1, 1, 1, 1};
        cmd.begin_render_target(*face_, far);
        cmd.set_pipeline(*depth_);
        cmd.set_bind_group(*depth_group_);
        PushConstants pc;
        const glm::mat4 vp = projection * glm::lookAt(light.origin, light.origin + kFaces[f][0], kFaces[f][1]);
        std::memcpy(pc.matrix, &vp[0][0], sizeof(pc.matrix));
        pc.eye[0] = light.origin.x;
        pc.eye[1] = light.origin.y;
        pc.eye[2] = light.origin.z;
        pc.eye[3] = kClearance;
        cmd.push_constants(&pc, sizeof(pc));
        world.draw_static_geometry(cmd, lo, hi);
        cmd.end_render_target();
        cmd.copy_to_cube_face(*face_, cube, f);
    }
}

const rhi::BindGroup& LightShafts::group(const rhi::Pipeline& pipeline,
                                         const std::array<const rhi::Texture*, 6>& textures) {
    auto& g = groups_[{&pipeline, textures}];
    if (!g) {
        if (groups_.size() > 256) {
            groups_.clear(); // Old lights' sets.
            return group(pipeline, textures);
        }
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

void LightShafts::prepare(rhi::CommandList& cmd, const WorldRenderer& world, const rhi::Texture& depth,
                          const glm::mat4& view_projection, const glm::vec3& eye, std::span<const Light> lights,
                          const Fog& fog) {
    lit_ = false;
    if (fog.enabled && fog.water) {
        return; // Under water.
    }
    if (depth_texture_ != &depth || samples_ != device_.msaa()) {
        groups_.clear(); // Another scene target, or one made again.
        depth_texture_ = &depth;
        samples_ = device_.msaa();
    }
    // The shadows: those kept, and one more drawn.
    std::array<const rhi::Texture*, kMaxLights> cubes{};
    std::vector<std::size_t> drawn;
    bool made = false;
    for (const Light& light : lights) {
        if (drawn.size() >= kMaxLights) {
            break;
        }
        const rhi::Texture* cube = shadow(light.key);
        if (!cube && !made) {
            made = true;
            if (shadows_.size() >= kKeptShadows) {
                groups_.clear();
                shadows_.pop_back();
            }
            rhi::TextureDesc cd{kShadowSize, kShadowSize, 1, rhi::Format::RGBA8_UNorm};
            cd.cube = true;
            cd.updatable = true;
            std::vector<std::byte> blank(std::size_t{kShadowSize} * kShadowSize * 4 * 6, std::byte{255});
            const std::span<const std::byte> mip(blank);
            shadows_.push_front({light.key, device_.create_texture(cd, std::span(&mip, 1))});
            draw_shadow(cmd, world, light, *shadows_.front().cube);
            cube = shadows_.front().cube.get();
        }
        if (cube) {
            cubes[drawn.size()] = cube;
            drawn.push_back(static_cast<std::size_t>(&light - lights.data()));
        }
    }
    if (drawn.empty()) {
        return;
    }
    const std::uint32_t w = std::max(depth.desc().width / 2, 1u), h = std::max(depth.desc().height / 2, 1u);
    if (!shafts_ || shafts_->texture().desc().width != w || shafts_->texture().desc().height != h) {
        groups_.clear();
        shafts_ = device_.create_render_target(w, h);
        across_ = device_.create_render_target(w, h);
    }
    // The fog thins the shafts out as it thickens; they are gone where it
    // is whole, or past kFadeEnd.
    std::vector<float> data;
    const float fade_end = fog.enabled ? std::clamp(fog.end, 64.0f, kFadeEnd) : kFadeEnd;
    data.insert(data.end(), {fog.start, fog.end, fog.enabled ? 1.0f : 0.0f, std::min(kFadeStart, 0.5f * fade_end)});
    data.insert(data.end(), {fade_end, 0.0f, 0.0f, 0.0f});
    for (const std::size_t i : drawn) {
        const Light& l = lights[i];
        data.insert(data.end(), {l.origin.x, l.origin.y, l.origin.z, l.reach});
        data.insert(data.end(), {l.color.r, l.color.g, l.color.b, l.spot ? 1.0f : 0.0f});
        data.insert(data.end(), {l.direction.x, l.direction.y, l.direction.z, l.cos_outer});
        data.insert(data.end(), {1.0f / std::max(l.cos_inner - l.cos_outer, 0.001f), l.exponent, l.weight, 0.0f});
        data.insert(data.end(), {l.attenuation.x, l.attenuation.y, l.attenuation.z, 0.0f});
    }
    PushConstants pc;
    const glm::mat4 inverse = glm::inverse(view_projection);
    std::memcpy(pc.matrix, &inverse[0][0], sizeof(pc.matrix));
    pc.eye[0] = eye.x;
    pc.eye[1] = eye.y;
    pc.eye[2] = eye.z;
    pc.eye[3] = static_cast<float>(drawn.size());
    pc.params[0] = 1.0f / static_cast<float>(w);
    pc.params[1] = 1.0f / static_cast<float>(h);
    pc.params[2] = kDensity;
    for (const rhi::Texture*& c : cubes) {
        if (!c) {
            c = far_cube_.get();
        }
    }
    const float clear[4] = {0, 0, 0, 1};
    cmd.begin_render_target(*shafts_, clear);
    fullscreen(cmd, *march_, group(*march_, {&depth, cubes[0], cubes[1], cubes[2], cubes[3], black_.get()}), pc,
               data);
    cmd.end_render_target();
    // Blurred across into across_, then down back into shafts_.
    const rhi::Texture* f = far_cube_.get();
    cmd.begin_render_target(*across_, clear);
    pc.params[3] = 0.0f;
    fullscreen(cmd, *blur_, group(*blur_, {&depth, f, f, f, f, &shafts_->texture()}), pc);
    cmd.end_render_target();
    cmd.begin_render_target(*shafts_, clear);
    pc.params[3] = 1.0f;
    fullscreen(cmd, *blur_, group(*blur_, {&depth, f, f, f, f, &across_->texture()}), pc);
    cmd.end_render_target();
    pc.params[3] = static_cast<float>(kModeComposite);
    composite_constants_ = pc;
    lit_ = true;
}

void LightShafts::apply(rhi::CommandList& cmd) {
    if (!lit_ || !shafts_ || !depth_texture_) {
        return;
    }
    const rhi::Texture* f = far_cube_.get();
    fullscreen(cmd, *composite_,
               group(*composite_, {depth_texture_, f, f, f, f, &shafts_->texture()}), composite_constants_);
    lit_ = false;
}

} // namespace openbl::render
