#include "openbl/render/screen_feedback.hpp"

#include "openbl_celerity_trails_ps.h"
#include "openbl_celerity_trails_vs.h"
#include "openbl_feedback_ps.h"
#include "openbl_feedback_vs.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace openbl::render {

struct ScreenFeedback::PushConstants {
    float inset = 0;
    float alpha = 0;
    float blur = 0;
    float red = 0;  // 1: the RedVision shader's colours.
    float tone = 0; // 1: tone mapped (a float frame shown).
    float glow = 0; // The glow's strength (`previous` is the glow then).
    float dither = 0; // 1: through the noise of Smooth Gradients, onto the window.
    float focus = 0;  // Sharp up to this view distance (focus()).
    float depth_to_z[2] = {0, 0};
    float aspect = 1;
};

struct ScreenFeedback::TrailConstants {
    glm::vec4 before[3];
    glm::vec4 rect{0, 0, 1, 1};
    glm::vec4 who{0, 0, 0, 0};
    float depth_to_z[2] = {0, 0};
    float projection[2] = {1, 1};
    float projected[2] = {1, 1};
    float keep = 0;
    float start = 0;
    float gain = 1;
};

ScreenFeedback::ScreenFeedback(rhi::Device& device) : device_(device) {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_feedback_vs;
    pd.pixel.spirv = openbl_feedback_ps;
    pd.vertex_stride = 2 * sizeof(float);
    pd.attributes = {{0, rhi::Format::RG32_Float, 0}};
    pd.texture_count = 3;
    pd.push_constant_size = sizeof(PushConstants);
    pd.cull = rhi::CullMode::None;
    pd.depth_test = false;
    pd.depth_write = false;
    pipeline_ = device_.create_pipeline(pd);
    rhi::PipelineDesc td = pd;
    td.vertex.spirv = openbl_celerity_trails_vs;
    td.pixel.spirv = openbl_celerity_trails_ps;
    td.push_constant_size = sizeof(TrailConstants);
    trail_pipeline_ = device_.create_pipeline(td);
    rhi::SamplerDesc sd;
    sd.address = rhi::AddressMode::Clamp;
    sampler_ = device_.create_sampler(sd);
    const float corners[] = {0, 0, 1, 0, 1, 1, 0, 1};
    const std::uint32_t indices[] = {0, 1, 2, 0, 2, 3};
    corners_ = device_.create_buffer({sizeof(corners), rhi::BufferUsage::Vertex}, std::as_bytes(std::span(corners)));
    indices_ = device_.create_buffer({sizeof(indices), rhi::BufferUsage::Index}, std::as_bytes(std::span(indices)));
    const std::uint8_t white[4] = {255, 255, 255, 255};
    const std::span<const std::byte> mip = std::as_bytes(std::span(white));
    white_ = device_.create_texture({1, 1, 1, rhi::Format::RGBA8_UNorm}, std::span(&mip, 1));
}

ScreenFeedback::~ScreenFeedback() = default;

const rhi::RenderTarget& ScreenFeedback::scene(bool sampled_depth, bool float_target) {
    const std::uint32_t w = device_.frame_width(), h = device_.frame_height();
    // The view drawn as the window is (anti-aliased as it is).
    const std::uint32_t samples = device_.msaa();
    if (!scene_ || scene_->texture().desc().width != w || scene_->texture().desc().height != h ||
        scene_samples_ != samples || scene_sampled_depth_ != sampled_depth || scene_float_ != float_target) {
        groups_.clear();
        const rhi::Format format = float_target ? rhi::Format::RGBA16_Float : rhi::Format::Undefined;
        scene_ = device_.create_render_target(w, h, samples, sampled_depth, format);
        scene_samples_ = samples;
        scene_sampled_depth_ = sampled_depth;
        scene_float_ = float_target;
        refracted_ = device_.create_render_target(w, h, 1, false, format);
        for (auto& c : combined_) {
            c = device_.create_render_target(w, h, 1, false, rhi::Format::RGBA16_Float);
        }
        fresh_ = true;
    }
    return *scene_;
}

void ScreenFeedback::draw(rhi::CommandList& cmd, const rhi::Texture& frame, const rhi::Texture& previous,
                          const rhi::Texture& mask, float inset, float alpha, float blur, bool red, bool tone, float glow,
                          bool dither) {
    PushConstants pc;
    pc.inset = inset;
    pc.alpha = alpha;
    pc.blur = blur;
    pc.red = red ? 1.0f : 0.0f;
    pc.tone = tone ? 1.0f : 0.0f;
    pc.glow = glow;
    pc.dither = dither ? 1.0f : 0.0f;
    draw(cmd, frame, previous, mask, pc);
}

void ScreenFeedback::draw(rhi::CommandList& cmd, const rhi::Texture& frame, const rhi::Texture& previous,
                          const rhi::Texture& mask, const PushConstants& pc) {
    auto& group = groups_[{&frame, &previous, &mask}];
    if (!group) {
        const rhi::Texture* textures[] = {&frame, &previous, &mask};
        group = device_.create_bind_group(*pipeline_, *sampler_, textures);
    }
    cmd.set_pipeline(*pipeline_);
    cmd.set_bind_group(*group);
    cmd.push_constants(&pc, sizeof(pc));
    cmd.set_vertex_buffer(*corners_);
    cmd.set_index_buffer(*indices_);
    cmd.draw_indexed(6);
}

const rhi::Texture& ScreenFeedback::copy_scene(rhi::CommandList& cmd) {
    const float black[4] = {0, 0, 0, 1};
    cmd.begin_render_target(*refracted_, black);
    draw(cmd, scene_->texture(), scene_->texture(), *white_, 0.0f, 0.0f, 0.0f);
    cmd.end_render_target();
    return refracted_->texture();
}

void ScreenFeedback::combine(rhi::CommandList& cmd, float inset, float alpha, float blur, const rhi::Texture* mask) {
    const std::size_t next = 1 - current_;
    const float black[4] = {0, 0, 0, 1};
    const rhi::Texture& view = scene_->texture();
    cmd.begin_render_target(*combined_[next], black);
    // Starting clean: the frame alone.
    draw(cmd, view, combined_[current_]->texture(), mask ? *mask : *white_, inset, fresh_ ? 0.0f : alpha, blur);
    cmd.end_render_target();
    current_ = next;
    fresh_ = trailing_ = false;
}

void ScreenFeedback::trails(rhi::CommandList& cmd, const glm::mat4& projection, const glm::mat4& view,
                            const Trails& t) {
    const rhi::Texture* const depth = scene_->depth_texture();
    if (!depth) {
        combine(cmd, 0.0f, 0.0f);
        return;
    }
    // Another effect's frame: none to go on from.
    const bool known = trailing_ && !fresh_;
    const std::size_t next = 1 - current_;
    const rhi::Texture& frame = scene_->texture();
    const rhi::Texture& previous = combined_[current_]->texture();
    auto& group = groups_[{&frame, &previous, depth}];
    if (!group) {
        const rhi::Texture* textures[] = {&frame, &previous, depth};
        group = device_.create_bind_group(*trail_pipeline_, *sampler_, textures);
    }
    TrailConstants pc;
    const glm::mat4 back = trail_view_ * glm::inverse(view);
    for (int row = 0; row < 3; ++row) {
        pc.before[row] = {back[0][row], back[1][row], back[2][row], back[3][row]};
    }
    pc.depth_to_z[0] = projection[2][2];
    pc.depth_to_z[1] = projection[3][2];
    pc.projection[0] = projection[0][0];
    pc.projection[1] = projection[1][1];
    pc.projected[0] = trail_projection_[0][0];
    pc.projected[1] = trail_projection_[1][1];
    pc.keep = known ? std::exp(-std::max(t.seconds, 0.0f) / std::max(t.lasts, 1e-3f)) : 0.0f;
    const float black[4] = {0, 0, 0, 1};
    cmd.begin_render_target(*combined_[next], black);
    cmd.set_pipeline(*trail_pipeline_);
    cmd.set_bind_group(*group);
    cmd.set_vertex_buffer(*corners_);
    cmd.set_index_buffer(*indices_);
    cmd.push_constants(&pc, sizeof(pc));
    cmd.draw_indexed(6);
    for (const Mover& m : t.movers) {
        if (!known) {
            break;
        }
        // Where their ball is on the screen; from within it, all of it.
        const glm::vec3 c = view * glm::vec4(m.centre, 1.0f);
        const float ahead = -c.z;
        if (ahead < -m.radius) {
            continue;
        }
        pc.rect = {0, 0, 1, 1};
        if (ahead > m.radius * 1.5f) {
            const float nearest = ahead - m.radius;
            const float x = c.x * projection[0][0] / ahead, y = c.y * projection[1][1] / ahead;
            const float rx = m.radius * 1.5f * std::abs(projection[0][0]) / nearest;
            const float ry = m.radius * 1.5f * std::abs(projection[1][1]) / nearest;
            pc.rect = glm::clamp(glm::vec4(x - rx, y - ry, x + rx, y + ry) * 0.5f + 0.5f, 0.0f, 1.0f);
            if (pc.rect.x >= pc.rect.z || pc.rect.y >= pc.rect.w) {
                continue;
            }
        }
        pc.who = glm::vec4(glm::vec3(trail_view_ * glm::vec4(m.centre, 1.0f)), m.radius);
        pc.start = m.start;
        pc.gain = m.gain;
        cmd.push_constants(&pc, sizeof(pc));
        cmd.draw_indexed(6);
    }
    for (const Wake& k : t.wakes) {
        const glm::vec3 head = view * glm::vec4(k.head, 1.0f), tail = view * glm::vec4(k.tail, 1.0f);
        const float nearest = std::min(-head.z, -tail.z) - k.radius;
        if (std::max(-head.z, -tail.z) < 4.0f) {
            continue;
        }
        pc.rect = {0, 0, 1, 1};
        if (nearest > 4.0f) { // Else it passes the eye: anywhere on the screen.
            glm::vec2 low(1e9f), high(-1e9f);
            for (const glm::vec3& c : {head, tail}) {
                const glm::vec2 at = glm::vec2(c.x * projection[0][0], c.y * projection[1][1]) / -c.z;
                const glm::vec2 r = glm::vec2(std::abs(projection[0][0]), std::abs(projection[1][1])) * k.radius * 1.5f / (-c.z - k.radius);
                low = glm::min(low, at - r);
                high = glm::max(high, at + r);
            }
            pc.rect = glm::clamp(glm::vec4(low, high) * 0.5f + 0.5f, 0.0f, 1.0f);
            if (pc.rect.x >= pc.rect.z || pc.rect.y >= pc.rect.w) {
                continue;
            }
        }
        pc.who = glm::vec4(head, -k.radius);
        pc.before[0] = glm::vec4(tail, 0.0f);
        // (Along the wake the rings are measured from where the bullet started.)
        const glm::vec3 back = glm::normalize(tail - head);
        pc.before[1].x = glm::dot(head, back) + k.flown;
        pc.gain = k.strength;
        cmd.push_constants(&pc, sizeof(pc));
        cmd.draw_indexed(6);
    }
    cmd.end_render_target();
    current_ = next;
    fresh_ = false;
    trailing_ = true;
    trail_projection_ = projection;
    trail_view_ = view;
}

void ScreenFeedback::focus(rhi::CommandList& cmd, const glm::mat4& projection, float distance, float radius) {
    const rhi::Texture* const depth = scene_->depth_texture();
    if (!depth) {
        combine(cmd, 0.0f, 0.0f);
        return;
    }
    const std::size_t next = 1 - current_;
    const float black[4] = {0, 0, 0, 1};
    const rhi::Texture& view = scene_->texture();
    PushConstants pc;
    pc.blur = radius;
    pc.focus = std::max(distance, 1.0f);
    pc.depth_to_z[0] = projection[2][2];
    pc.depth_to_z[1] = projection[3][2];
    pc.aspect = static_cast<float>(view.desc().width) / static_cast<float>(std::max(view.desc().height, 1u));
    cmd.begin_render_target(*combined_[next], black);
    draw(cmd, view, view, *depth, pc);
    cmd.end_render_target();
    current_ = next;
    fresh_ = trailing_ = false;
}

void ScreenFeedback::present(rhi::CommandList& cmd, bool red, const rhi::Texture* glow, float glow_strength,
                             bool dither) {
    const rhi::Texture& t = combined_[current_]->texture();
    const bool glowing = scene_float_ && glow && glow_strength > 0.0f;
    draw(cmd, t, glowing ? *glow : t, *white_, 0.0f, 0.0f, 0.0f, red, scene_float_, glowing ? glow_strength : 0.0f,
         dither && scene_float_);
}

} // namespace openbl::render
