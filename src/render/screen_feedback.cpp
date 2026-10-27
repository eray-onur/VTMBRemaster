#include "openbl/render/screen_feedback.hpp"

#include "openbl_feedback_ps.h"
#include "openbl_feedback_vs.h"

#include <span>

namespace openbl::render {
namespace {

struct PushConstants {
    float inset = 0;
    float alpha = 0;
    float pad[2]{};
};

} // namespace

ScreenFeedback::ScreenFeedback(rhi::Device& device) : device_(device) {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_feedback_vs;
    pd.pixel.spirv = openbl_feedback_ps;
    pd.vertex_stride = 2 * sizeof(float);
    pd.attributes = {{0, rhi::Format::RG32_Float, 0}};
    pd.texture_count = 2;
    pd.push_constant_size = sizeof(PushConstants);
    pd.cull = rhi::CullMode::None;
    pd.depth_test = false;
    pd.depth_write = false;
    pipeline_ = device_.create_pipeline(pd);
    rhi::SamplerDesc sd;
    sd.address = rhi::AddressMode::Clamp;
    sampler_ = device_.create_sampler(sd);
    const float corners[] = {0, 0, 1, 0, 1, 1, 0, 1};
    const std::uint32_t indices[] = {0, 1, 2, 0, 2, 3};
    corners_ = device_.create_buffer({sizeof(corners), rhi::BufferUsage::Vertex}, std::as_bytes(std::span(corners)));
    indices_ = device_.create_buffer({sizeof(indices), rhi::BufferUsage::Index}, std::as_bytes(std::span(indices)));
}

ScreenFeedback::~ScreenFeedback() = default;

const rhi::RenderTarget& ScreenFeedback::scene() {
    const std::uint32_t w = device_.frame_width(), h = device_.frame_height();
    if (!scene_ || scene_->texture().desc().width != w || scene_->texture().desc().height != h) {
        groups_.clear();
        scene_ = device_.create_render_target(w, h);
        for (auto& c : combined_) {
            c = device_.create_render_target(w, h);
        }
        fresh_ = true;
    }
    return *scene_;
}

void ScreenFeedback::draw(rhi::CommandList& cmd, const rhi::Texture& frame, const rhi::Texture& previous, float inset,
                          float alpha) {
    auto& group = groups_[{&frame, &previous}];
    if (!group) {
        const rhi::Texture* textures[] = {&frame, &previous};
        group = device_.create_bind_group(*pipeline_, *sampler_, textures);
    }
    cmd.set_pipeline(*pipeline_);
    cmd.set_bind_group(*group);
    const PushConstants pc{inset, alpha, {}};
    cmd.push_constants(&pc, sizeof(pc));
    cmd.set_vertex_buffer(*corners_);
    cmd.set_index_buffer(*indices_);
    cmd.draw_indexed(6);
}

void ScreenFeedback::combine(rhi::CommandList& cmd, float inset, float alpha) {
    const std::size_t next = 1 - current_;
    const float black[4] = {0, 0, 0, 1};
    cmd.begin_render_target(*combined_[next], black);
    // Starting clean: the frame alone.
    draw(cmd, scene_->texture(), combined_[current_]->texture(), inset, fresh_ ? 0.0f : alpha);
    cmd.end_render_target();
    current_ = next;
    fresh_ = false;
}

void ScreenFeedback::present(rhi::CommandList& cmd) {
    const rhi::Texture& t = combined_[current_]->texture();
    draw(cmd, t, t, 0.0f, 0.0f);
}

} // namespace openbl::render
