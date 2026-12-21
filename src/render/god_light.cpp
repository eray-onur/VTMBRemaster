#include "openbl/render/god_light.hpp"

#include "openbl_god_light_ps.h"
#include "openbl_god_light_vs.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace openbl::render {

namespace {

struct PushConstants {
    float view_projection[16];
};

} // namespace

GodLightRenderer::GodLightRenderer(rhi::Device& device, std::span<const std::uint32_t> indices,
                                   std::uint32_t vertices)
    : vertex_count_(vertices) {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_god_light_vs;
    pd.pixel.spirv = openbl_god_light_ps;
    pd.vertex_stride = sizeof(float);
    pd.attributes = {{0, rhi::Format::R32_Float, 0}};
    pd.texture_count = 1;
    pd.push_constant_size = sizeof(PushConstants);
    pd.shader_data = true;
    pd.cull = rhi::CullMode::None;
    pd.depth_test = false;
    pd.depth_write = false;
    pd.blend = rhi::BlendMode::Additive;
    pipeline_ = device.create_pipeline(pd);
    sampler_ = device.create_sampler({});
    const std::uint8_t white[4] = {255, 255, 255, 255};
    const std::span<const std::byte> mip = std::as_bytes(std::span(white));
    white_ = device.create_texture({1, 1, 1, rhi::Format::RGBA8_UNorm}, std::span(&mip, 1));
    const rhi::Texture* textures[] = {white_.get()};
    group_ = device.create_bind_group(*pipeline_, *sampler_, textures);
    std::vector<float> slots(vertices);
    for (std::size_t i = 0; i < slots.size(); ++i) {
        slots[i] = static_cast<float>(i);
    }
    slots_ = device.create_buffer({slots.size() * sizeof(float), rhi::BufferUsage::Vertex},
                                  std::as_bytes(std::span(slots)));
    index_count_ = static_cast<std::uint32_t>(indices.size());
    indices_ = device.create_buffer({indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                    std::as_bytes(indices));
}

GodLightRenderer::~GodLightRenderer() = default;

void GodLightRenderer::draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                            const std::vector<float>& mesh) {
    if (mesh.size() < std::size_t{vertex_count_} * 8) {
        return;
    }
    cmd.set_pipeline(*pipeline_);
    cmd.set_bind_group(*group_);
    PushConstants pc;
    std::copy(view_projection.begin(), view_projection.end(), pc.view_projection);
    cmd.push_constants(&pc, sizeof(pc));
    cmd.set_shader_data(mesh.data(), mesh.size() * sizeof(float));
    cmd.set_vertex_buffer(*slots_);
    cmd.set_index_buffer(*indices_);
    cmd.draw_indexed(index_count_);
}

} // namespace openbl::render
