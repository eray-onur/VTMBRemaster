#include "openbl/render/glass_scene.hpp"

#include "openbl_bloom_ps.h"
#include "openbl_bloom_vs.h"

#include <algorithm>
#include <atomic>
#include <span>

namespace openbl::render {
namespace {

// bloom.hlsl's: its plain copy and its half-size blur. The two numbers
// below are that shader's modes; it keeps them for this file.
struct PushConstants {
    float texel[2] = {0, 0};
    float threshold = 0;
    float strength = 0;
    std::uint32_t mode = 0;
};
constexpr std::uint32_t kHalve = 1, kCopy = 3;

// Never the same twice, whichever GlassScene gives it.
std::uint64_t next_version() {
    static std::atomic<std::uint64_t> last{0};
    return ++last;
}

} // namespace

GlassScene::GlassScene(rhi::Device& device) : device_(device) {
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
    pipeline_ = device_.create_pipeline(pd);
    rhi::SamplerDesc sd;
    sd.address = rhi::AddressMode::Clamp;
    sd.max_anisotropy = 1.0f;
    sampler_ = device_.create_sampler(sd);
    const float corners[] = {0, 0, 1, 0, 1, 1, 0, 1};
    const std::uint32_t indices[] = {0, 1, 2, 0, 2, 3};
    corners_ = device_.create_buffer({sizeof(corners), rhi::BufferUsage::Vertex}, std::as_bytes(std::span(corners)));
    indices_ = device_.create_buffer({sizeof(indices), rhi::BufferUsage::Index}, std::as_bytes(std::span(indices)));
}

GlassScene::~GlassScene() = default;

void GlassScene::copy(rhi::CommandList& cmd, const rhi::Texture& view, const rhi::Texture& depth,
                      GlassView& out) {
    const auto& d = view.desc();
    if (!levels_[0] || levels_[0]->texture().desc().width != d.width || levels_[0]->texture().desc().height != d.height ||
        levels_[0]->texture().desc().format != d.format || view_ != &view || depth_ != &depth) {
        view_ = &view;
        depth_ = &depth;
        version_ = next_version();
        groups_.clear();
        std::uint32_t w = d.width, h = d.height;
        for (auto& level : levels_) {
            level = device_.create_render_target(w, h, 1, false,
                                                 d.format == rhi::Format::RGBA16_Float ? d.format : rhi::Format::Undefined);
            w = std::max(w / 2, 1u);
            h = std::max(h / 2, 1u);
        }
    }
    const float black[4] = {0, 0, 0, 1};
    for (std::size_t i = 0; i < levels_.size(); ++i) {
        const rhi::Texture& source = i == 0 ? view : levels_[i - 1]->texture();
        auto& group = groups_[&source];
        if (!group) {
            const rhi::Texture* textures[] = {&source};
            group = device_.create_bind_group(*pipeline_, *sampler_, textures);
        }
        cmd.begin_render_target(*levels_[i], black);
        cmd.set_pipeline(*pipeline_);
        cmd.set_bind_group(*group);
        PushConstants pc;
        pc.texel[0] = 1.0f / static_cast<float>(source.desc().width);
        pc.texel[1] = 1.0f / static_cast<float>(source.desc().height);
        pc.mode = i == 0 ? kCopy : kHalve;
        cmd.push_constants(&pc, sizeof(pc));
        cmd.set_vertex_buffer(*corners_);
        cmd.set_index_buffer(*indices_);
        cmd.draw_indexed(6);
        cmd.end_render_target();
    }
    out.scene = &levels_[0]->texture();
    out.soft = &levels_[2]->texture();
    out.softer = &levels_[3]->texture();
    out.depth = &depth;
    out.version = version_;
}

} // namespace openbl::render
