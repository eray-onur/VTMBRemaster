#include "openbl/render/bloom.hpp"

#include "openbl_bloom_ps.h"
#include "openbl_bloom_vs.h"

#include <algorithm>
#include <span>

namespace openbl::render {
namespace {

struct PushConstants {
    float texel[2] = {0, 0};
    float threshold = 0;
    float strength = 0;
    std::uint32_t mode = 0;
};

} // namespace

Bloom::Bloom(rhi::Device& device) : device_(device) {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_bloom_vs;
    pd.pixel.spirv = openbl_bloom_ps;
    pd.vertex_stride = 2 * sizeof(float);
    pd.attributes = {{0, rhi::Format::RG32_Float, 0}};
    pd.texture_count = 1;
    pd.push_constant_size = sizeof(PushConstants);
    pd.cull = rhi::CullMode::None;
    pd.depth_test = false;
    pd.depth_write = false;
    opaque_ = device_.create_pipeline(pd);
    pd.blend = rhi::BlendMode::Additive;
    additive_ = device_.create_pipeline(pd);
    rhi::SamplerDesc sd;
    sd.address = rhi::AddressMode::Clamp;
    sd.max_anisotropy = 1.0f;
    sampler_ = device_.create_sampler(sd);
    const float corners[] = {0, 0, 1, 0, 1, 1, 0, 1};
    const std::uint32_t indices[] = {0, 1, 2, 0, 2, 3};
    corners_ = device_.create_buffer({sizeof(corners), rhi::BufferUsage::Vertex}, std::as_bytes(std::span(corners)));
    indices_ = device_.create_buffer({sizeof(indices), rhi::BufferUsage::Index}, std::as_bytes(std::span(indices)));
}

Bloom::~Bloom() = default;

const rhi::RenderTarget& Bloom::scene(bool sampled_depth) {
    const std::uint32_t w = device_.frame_width(), h = device_.frame_height(), samples = device_.msaa();
    if (!scene_ || scene_->texture().desc().width != w || scene_->texture().desc().height != h ||
        scene_samples_ != samples || scene_sampled_depth_ != sampled_depth) {
        groups_.clear();
        scene_ = device_.create_render_target(w, h, samples, sampled_depth);
        scene_samples_ = samples;
        scene_sampled_depth_ = sampled_depth;
    }
    return *scene_;
}

void Bloom::pass(rhi::CommandList& cmd, const rhi::Pipeline& pipeline, const rhi::Texture& source,
                 std::uint32_t mode, float threshold, float strength) {
    auto& group = groups_[{&pipeline, &source}];
    if (!group) {
        const rhi::Texture* textures[] = {&source};
        group = device_.create_bind_group(pipeline, *sampler_, textures);
    }
    cmd.set_pipeline(pipeline);
    cmd.set_bind_group(*group);
    PushConstants pc;
    pc.texel[0] = 1.0f / static_cast<float>(source.desc().width);
    pc.texel[1] = 1.0f / static_cast<float>(source.desc().height);
    pc.threshold = threshold;
    pc.strength = strength;
    pc.mode = mode;
    cmd.push_constants(&pc, sizeof(pc));
    cmd.set_vertex_buffer(*corners_);
    cmd.set_index_buffer(*indices_);
    cmd.draw_indexed(6);
}

void Bloom::prepare(rhi::CommandList& cmd, const rhi::Texture& frame, float threshold) {
    std::uint32_t w = std::max(frame.desc().width / 2, 1u), h = std::max(frame.desc().height / 2, 1u);
    for (std::size_t i = 0; i < kLevels; ++i) {
        auto& level = levels_[i];
        if (!level || level->texture().desc().width != w || level->texture().desc().height != h) {
            groups_.clear();
            level = device_.create_render_target(w, h);
        }
        w = std::max(w / 2, 1u);
        h = std::max(h / 2, 1u);
    }
    const float black[4] = {0, 0, 0, 1};
    // Down: the bright parts at half size, then each level from the one above.
    for (std::size_t i = 0; i < kLevels; ++i) {
        cmd.begin_render_target(*levels_[i], black);
        pass(cmd, *opaque_, i == 0 ? frame : levels_[i - 1]->texture(), i == 0 ? 0u : 1u, threshold, 0.0f);
        cmd.end_render_target();
    }
    // Up: each level added into the one above it, which keeps its own.
    for (std::size_t i = kLevels - 1; i > 0; --i) {
        cmd.resume_render_target(*levels_[i - 1]);
        pass(cmd, *additive_, levels_[i]->texture(), 2u, 0.0f, 0.0f);
        cmd.end_render_target();
    }
}

void Bloom::present_scene(rhi::CommandList& cmd) { pass(cmd, *opaque_, scene_->texture(), 3u, 0.0f, 0.0f); }

void Bloom::add_glow(rhi::CommandList& cmd, float strength) {
    if (levels_[0]) {
        pass(cmd, *additive_, levels_[0]->texture(), 4u, 0.0f, strength);
    }
}

} // namespace openbl::render
