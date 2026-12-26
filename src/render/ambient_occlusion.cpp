#include "openbl/render/ambient_occlusion.hpp"

#include "openbl_ambient_occlusion_ps.h"
#include "openbl_ambient_occlusion_vs.h"

#include <algorithm>
#include <span>

namespace openbl::render {

AmbientOcclusion::AmbientOcclusion(rhi::Device& device) : device_(device) {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_ambient_occlusion_vs;
    pd.pixel.spirv = openbl_ambient_occlusion_ps;
    pd.vertex_stride = 2 * sizeof(float);
    pd.attributes = {{0, rhi::Format::RG32_Float, 0}};
    pd.texture_count = 3;
    pd.push_constant_size = sizeof(PushConstants);
    pd.cull = rhi::CullMode::None;
    pd.depth_test = false;
    pd.depth_write = false;
    opaque_ = device_.create_pipeline(pd);
    pd.blend = rhi::BlendMode::Modulate;
    modulate_ = device_.create_pipeline(pd);
    rhi::SamplerDesc sd; // Unused: the shader loads texels.
    sd.filter = rhi::Filter::Nearest;
    sd.address = rhi::AddressMode::Clamp;
    sd.max_anisotropy = 1.0f;
    sampler_ = device_.create_sampler(sd);
    const float corners[] = {0, 0, 1, 0, 1, 1, 0, 1};
    const std::uint32_t indices[] = {0, 1, 2, 0, 2, 3};
    corners_ = device_.create_buffer({sizeof(corners), rhi::BufferUsage::Vertex}, std::as_bytes(std::span(corners)));
    indices_ = device_.create_buffer({sizeof(indices), rhi::BufferUsage::Index}, std::as_bytes(std::span(indices)));
}

AmbientOcclusion::~AmbientOcclusion() = default;

void AmbientOcclusion::pass(rhi::CommandList& cmd, const rhi::Pipeline& pipeline, const rhi::Texture& occlusion,
                            const rhi::Texture& scene, std::uint32_t mode) {
    auto& group = groups_[{depth_, &occlusion, &scene}];
    if (!group) {
        const rhi::Texture* textures[] = {depth_, &occlusion, &scene};
        group = device_.create_bind_group(pipeline, *sampler_, textures);
    }
    cmd.set_pipeline(pipeline);
    cmd.set_bind_group(*group);
    PushConstants pc = constants_;
    pc.mode = mode;
    cmd.push_constants(&pc, sizeof(pc));
    cmd.set_vertex_buffer(*corners_);
    cmd.set_index_buffer(*indices_);
    cmd.draw_indexed(6);
}

void AmbientOcclusion::prepare(rhi::CommandList& cmd, const rhi::Texture& depth, const rhi::Texture& scene,
                               const glm::mat4& projection, const Fog& fog) {
    const std::uint32_t w = depth.desc().width, h = depth.desc().height;
    if (!occlusion_ || occlusion_->texture().desc().width != w || occlusion_->texture().desc().height != h) {
        groups_.clear();
        occlusion_ = device_.create_render_target(w, h);
        across_ = device_.create_render_target(w, h);
    }
    if (depth_ != &depth || samples_ != device_.msaa()) {
        groups_.clear(); // Another scene target, or one made again.
        depth_ = &depth;
        samples_ = device_.msaa();
    }
    PushConstants& pc = constants_;
    pc.texel[0] = 1.0f / static_cast<float>(w);
    pc.texel[1] = 1.0f / static_cast<float>(h);
    pc.depth_to_z[0] = projection[2][2];
    pc.depth_to_z[1] = projection[3][2];
    pc.focal[0] = projection[0][0];
    pc.focal[1] = projection[1][1];
    pc.radius = kRadius;
    pc.strength = kStrength;
    // Fogged distances lose it as the fog thickens: gone where it is half way.
    pc.fade_end = kFadeEnd;
    if (fog.enabled && !fog.water && fog.end > fog.start) {
        pc.fade_end = std::clamp(fog.start + 0.5f * (fog.end - fog.start), 64.0f, kFadeEnd);
    }
    pc.fade_start = std::min(kFadeStart, 0.5f * pc.fade_end);
    pc.lit_start = kLitStart;
    pc.lit_end = kLitEnd;
    const float clear[4] = {1, 1, 1, 1};
    cmd.begin_render_target(*occlusion_, clear);
    pass(cmd, *opaque_, depth, depth, 0u); // Neither the occlusion nor the scene texture is read here.
    cmd.end_render_target();
    // With how brightly the view is lit, for the last pass: that one is
    // drawn into the view, whose colour it cannot read.
    cmd.begin_render_target(*across_, clear);
    pass(cmd, *opaque_, occlusion_->texture(), scene, 1u);
    cmd.end_render_target();
}

void AmbientOcclusion::apply(rhi::CommandList& cmd) {
    if (across_ && depth_) {
        pass(cmd, *modulate_, across_->texture(), *depth_, 2u);
    }
}

} // namespace openbl::render
