#include "openbl/render/bloom.hpp"

#include "openbl_bloom_ps.h"
#include "openbl_bloom_vs.h"
#include "openbl_present_ps.h"
#include "openbl_present_vs.h"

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

struct PresentConstants {
    float glow = 0;
    float tone = 0;
    float dither = 0;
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
    pd.blend = rhi::BlendMode::Premultiplied;
    premultiplied_ = device_.create_pipeline(pd);
    rhi::PipelineDesc td = pd;
    td.vertex.spirv = openbl_present_vs;
    td.pixel.spirv = openbl_present_ps;
    td.texture_count = 2;
    td.push_constant_size = sizeof(PresentConstants);
    td.blend = rhi::BlendMode::Opaque;
    present_ = device_.create_pipeline(td);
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

const rhi::RenderTarget& Bloom::scene(bool sampled_depth, bool float_target) {
    const std::uint32_t w = device_.frame_width(), h = device_.frame_height(), samples = device_.msaa();
    if (!scene_ || scene_->texture().desc().width != w || scene_->texture().desc().height != h ||
        scene_samples_ != samples || scene_sampled_depth_ != sampled_depth || scene_float_ != float_target) {
        groups_.clear();
        present_groups_.clear();
        scene_ = device_.create_render_target(w, h, samples, sampled_depth,
                                              float_target ? rhi::Format::RGBA16_Float : rhi::Format::Undefined);
        scene_samples_ = samples;
        scene_sampled_depth_ = sampled_depth;
        scene_float_ = float_target;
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

void Bloom::prepare(rhi::CommandList& cmd, const rhi::Texture& frame, float threshold, float held) {
    std::uint32_t w = std::max(frame.desc().width / 2, 1u), h = std::max(frame.desc().height / 2, 1u);
    for (std::size_t i = 0; i < kLevels; ++i) {
        auto& level = levels_[i];
        if (!level || level->texture().desc().width != w || level->texture().desc().height != h) {
            groups_.clear();
            present_groups_.clear();
            level = device_.create_render_target(w, h);
        }
        w = std::max(w / 2, 1u);
        h = std::max(h / 2, 1u);
    }
    const float black[4] = {0, 0, 0, 1};
    // Down: the bright parts at half size, then each level from the one above.
    for (std::size_t i = 0; i < kLevels; ++i) {
        cmd.begin_render_target(*levels_[i], black);
        pass(cmd, *opaque_, i == 0 ? frame : levels_[i - 1]->texture(), i == 0 ? 0u : 1u, threshold, held);
        cmd.end_render_target();
    }
    // Up: each level added into the one above it, which keeps its own.
    for (std::size_t i = kLevels - 1; i > 0; --i) {
        cmd.resume_render_target(*levels_[i - 1]);
        pass(cmd, *additive_, levels_[i]->texture(), 2u, 0.0f, 0.0f);
        cmd.end_render_target();
    }
}

void Bloom::present_scene(rhi::CommandList& cmd, bool tone, float glow, bool dither) {
    // No glow: the scene read twice, the second time at nothing.
    const rhi::Texture& scene = scene_->texture();
    const rhi::Texture* const made = glow > 0.0f ? this->glow() : nullptr;
    const rhi::Texture& second = made ? *made : scene;
    auto& group = present_groups_[{&scene, &second}];
    if (!group) {
        const rhi::Texture* textures[] = {&scene, &second};
        group = device_.create_bind_group(*present_, *sampler_, textures);
    }
    cmd.set_pipeline(*present_);
    cmd.set_bind_group(*group);
    const PresentConstants pc{made ? glow : 0.0f, tone ? 1.0f : 0.0f, dither ? 1.0f : 0.0f};
    cmd.push_constants(&pc, sizeof(pc));
    cmd.set_vertex_buffer(*corners_);
    cmd.set_index_buffer(*indices_);
    cmd.draw_indexed(6);
}

void Bloom::add_glow(rhi::CommandList& cmd, float strength) {
    if (levels_[0]) {
        pass(cmd, *additive_, levels_[0]->texture(), 4u, 0.0f, strength);
    }
}

const rhi::RenderTarget& Bloom::feeding_view() {
    const std::uint32_t w = device_.frame_width(), h = device_.frame_height(), samples = device_.msaa();
    if (!feeding_ || feeding_->texture().desc().width != w || feeding_->texture().desc().height != h ||
        feeding_samples_ != samples) {
        groups_.clear();
        feeding_ = device_.create_render_target(w, h, samples);
        feeding_samples_ = samples;
    }
    return *feeding_;
}

void Bloom::present_feeding_view(rhi::CommandList& cmd, float amount) {
    pass(cmd, *premultiplied_, feeding_->texture(), 5u, 0.0f, std::clamp(amount, 0.0f, 1.0f));
}

} // namespace openbl::render
