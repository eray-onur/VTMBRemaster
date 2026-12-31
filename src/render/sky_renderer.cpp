#include "openbl/render/sky_renderer.hpp"

#include "half.hpp"
#include "openbl/core/jobs.hpp"
#include "openbl/render/sky_repair.hpp"
#include "openbl_sky_ps.h"
#include "openbl_sky_vs.h"
#include "openbl_textured_ps.h"
#include "openbl_textured_vs.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace openbl::render {

namespace {

struct Vertex {
    float position[3];
    float uv[2];
};

// The smooth sky's push constants (shaders/sky.hlsl).
struct SmoothConstants {
    float mvp[16];
    float face[4];
    float flash[4];
};

// A flash's colour at its strongest, as the flat flash's (shaders/rain.hlsl).
constexpr float kFlashColour[3] = {0.42f, 0.46f, 0.6f};

} // namespace

SkyRenderer::SkyRenderer(rhi::Device& device, MaterialSystem& materials, const std::string& sky_name, bool repaired) {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    for (const SkyFace& f : kSkyFaces) {
        const auto base = static_cast<std::uint32_t>(vertices.size());
        for (const auto [s, t] : {std::pair{-1.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, -1.0f}, {-1.0f, -1.0f}}) {
            Vertex v{};
            for (std::size_t k = 0; k < 3; ++k) {
                v.position[k] = (f.dir[k] + f.right[k] * s + f.up[k] * t) * 16.0f;
            }
            v.uv[0] = (s + 1.0f) * 0.5f;
            v.uv[1] = (1.0f - t) * 0.5f;
            vertices.push_back(v);
        }
        indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    vertices_ = device.create_buffer({vertices.size() * sizeof(Vertex), rhi::BufferUsage::Vertex},
                                     std::as_bytes(std::span(vertices)));
    indices_ = device.create_buffer({indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                    std::as_bytes(std::span(indices)));

    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_textured_vs;
    pd.pixel.spirv = openbl_textured_ps;
    pd.vertex_stride = sizeof(Vertex);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0}, {1, rhi::Format::RG32_Float, 12}};
    pd.cull = rhi::CullMode::None;
    pd.depth_test = true; // At the far end (draw): only where nothing is drawn yet.
    pd.depth_write = false;
    pipeline_ = device.create_pipeline(pd);
    // Clamp so that the edges of neighbouring faces do not bleed into each other.
    sampler_ = device.create_sampler({rhi::Filter::Linear, rhi::AddressMode::Clamp, 1.0f});

    std::size_t found = 0;
    for (std::size_t i = 0; i < 6; ++i) {
        const RenderMaterial& m = materials.material("skybox/" + sky_name + kSkyFaces[i].suffix);
        found += !m.missing;
        const rhi::Texture* textures[] = {m.base};
        faces_[i] = device.create_bind_group(*pipeline_, *sampler_, textures);
    }
    if (found == 0) {
        throw std::runtime_error("skybox not found: " + sky_name);
    }
    if (repaired && found == 6) {
        make_repaired(device, materials, sky_name);
    }
}

SkyRenderer::~SkyRenderer() = default;

// OpenBL's: the six pictures read again from their files, repaired
// (render/sky_repair.hpp) and kept as half floats, each with the ring the
// cubic filter reads past its edge. Left unmade, and the sky drawn as
// stored, unless all six are square pictures of one size.
void SkyRenderer::make_repaired(rhi::Device& device, MaterialSystem& materials, const std::string& sky_name) {
    const auto start = std::chrono::steady_clock::now();
    std::array<SkyPicture, 6> pictures;
    for (std::size_t i = 0; i < 6; ++i) {
        auto pixels = materials.base_pixels("skybox/" + sky_name + kSkyFaces[i].suffix);
        if (!pixels || pixels->width != pixels->height || pixels->width < 2) {
            return;
        }
        SkyPicture& picture = pictures[i];
        picture.size = pixels->width;
        picture.compressed = pixels->compressed;
        picture.rgb = std::move(pixels->rgb);
    }
    SkyRepairStats stats;
    core::JobPool& pool = core::JobPool::shared();
    if (!sky_repair(
            pictures, [&](std::size_t count, const auto& body) { pool.parallel_for(count, body); }, &stats)) {
        return;
    }
    const std::uint32_t size = pictures[0].size, whole = size + 2 * kSkyRing;
    const auto taps = detail::sky_taps(size, kSkyRing);

    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_sky_vs;
    pd.pixel.spirv = openbl_sky_ps;
    pd.vertex_stride = sizeof(Vertex);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0}, {1, rhi::Format::RG32_Float, 12}};
    pd.push_constant_size = sizeof(SmoothConstants);
    pd.cull = rhi::CullMode::None;
    pd.depth_test = true;
    pd.depth_write = false;
    smooth_pipeline_ = device.create_pipeline(pd);
    smooth_sampler_ = device.create_sampler({rhi::Filter::Linear, rhi::AddressMode::Clamp, 1.0f});
    std::array<std::vector<std::uint16_t>, 6> ringed;
    pool.parallel_for(6, [&](std::size_t i) {
        const std::vector<float> floats = sky_ringed(pictures, i, kSkyRing, taps[i]);
        ringed[i].resize(floats.size());
        for (std::size_t k = 0; k < floats.size(); ++k) {
            ringed[i][k] = detail::to_half(floats[k]);
        }
    });
    for (std::size_t i = 0; i < 6; ++i) {
        const std::span<const std::byte> mip = std::as_bytes(std::span(ringed[i]));
        smooth_textures_[i] = device.create_texture({whole, whole, 1, rhi::Format::RGBA16_Float}, std::span(&mip, 1));
        const rhi::Texture* textures[] = {smooth_textures_[i].get()};
        smooth_faces_[i] = device.create_bind_group(*smooth_pipeline_, *smooth_sampler_, textures);
    }
    repair_.made = true;
    repair_.size = size;
    repair_.mean_move = stats.mean_move;
    repair_.max_move = stats.max_move;
    repair_.mean_light = sky_mean_light(pictures) / 255.0f;
    repair_.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

void SkyRenderer::draw(rhi::CommandList& cmd, const std::array<float, 16>& rotation_projection, bool smooth,
                       float flash) {
    smooth = smooth && repair_.made;
    // Its depth is the far end's (0) everywhere, so it is drawn alike before
    // the view's solid things and, sparing the pixels they cover, after them.
    std::array<float, 16> at_far = rotation_projection;
    at_far[2] = at_far[6] = at_far[10] = at_far[14] = 0.0f;
    cmd.set_pipeline(smooth ? *smooth_pipeline_ : *pipeline_);
    cmd.set_vertex_buffer(*vertices_);
    cmd.set_index_buffer(*indices_);
    if (smooth) {
        SmoothConstants constants{};
        std::memcpy(constants.mvp, at_far.data(), sizeof(constants.mvp));
        constants.face[0] = static_cast<float>(repair_.size);
        constants.face[1] = static_cast<float>(kSkyRing);
        // The flash's shape: sky_flash_share's two numbers and the sky's mean.
        constants.face[2] = repair_.mean_light > 0.0f ? (1.0f - kSkyFlashLeast) / repair_.mean_light : 0.0f;
        constants.face[3] = repair_.mean_light > 0.0f ? kSkyFlashLeast : 1.0f;
        for (std::size_t k = 0; k < 3; ++k) {
            constants.flash[k] = kFlashColour[k] * std::clamp(flash, 0.0f, 1.0f);
        }
        constants.flash[3] = kSkyFlashMost;
        cmd.push_constants(&constants, sizeof(constants));
    } else {
        cmd.push_constants(at_far.data(), sizeof(at_far));
    }
    for (std::uint32_t i = 0; i < 6; ++i) {
        cmd.set_bind_group(smooth ? *smooth_faces_[i] : *faces_[i]);
        cmd.draw_indexed(6, i * 6);
    }
}

} // namespace openbl::render
