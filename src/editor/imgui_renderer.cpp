#include "imgui_renderer.hpp"

#include "openbl_imgui_ps.h"
#include "openbl_imgui_vs.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <span>

namespace openbl::editor {

namespace {

static_assert(sizeof(ImDrawVert) == 20, "shaders/imgui.hlsl reads 5 words a vertex");
constexpr std::size_t kWords = 5;
// Whole triangles, as many as one block of shader data takes.
constexpr std::size_t kMaxVertices = rhi::kMaxShaderDataSize / sizeof(ImDrawVert) / 3 * 3;

} // namespace

ImGuiRenderer::ImGuiRenderer(rhi::Device& device) : device_(device) {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_imgui_vs;
    pd.pixel.spirv = openbl_imgui_ps;
    pd.vertex_stride = sizeof(float);
    pd.attributes = {{0, rhi::Format::R32_Float, 0}};
    pd.texture_count = 1;
    pd.push_constant_size = 8 * sizeof(float);
    pd.shader_data = true;
    pd.cull = rhi::CullMode::None;
    pd.depth_test = false;
    pd.depth_write = false;
    pd.blend = rhi::BlendMode::Alpha;
    pipeline_ = device.create_pipeline(pd);
    rhi::SamplerDesc sd;
    sd.address = rhi::AddressMode::Clamp;
    sd.max_anisotropy = 1.0f;
    sampler_ = device.create_sampler(sd);
    sd.address = rhi::AddressMode::Repeat;
    repeating_ = device.create_sampler(sd);

    std::vector<float> numbers(kMaxVertices);
    std::vector<std::uint32_t> indices(kMaxVertices);
    for (std::size_t i = 0; i < kMaxVertices; ++i) {
        numbers[i] = static_cast<float>(i);
        indices[i] = static_cast<std::uint32_t>(i);
    }
    numbers_ = device.create_buffer({numbers.size() * sizeof(float), rhi::BufferUsage::Vertex}, std::as_bytes(std::span(numbers)));
    indices_ = device.create_buffer({indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                    std::as_bytes(std::span(indices)));
}

ImGuiRenderer::~ImGuiRenderer() { device_.wait_idle(); }

std::unique_ptr<ImGuiRenderer::Picture> ImGuiRenderer::picture(const rhi::Texture& texture, Alpha alpha) {
    auto p = std::make_unique<Picture>();
    const rhi::Texture* textures[] = {&texture};
    p->group = device_.create_bind_group(*pipeline_, *repeating_, textures);
    p->alpha = alpha;
    return p;
}

std::unique_ptr<ImGuiRenderer::Picture> ImGuiRenderer::picture(std::uint32_t width, std::uint32_t height,
                                                               std::span<const std::uint8_t> rgba, Alpha alpha) {
    rhi::TextureDesc td;
    td.width = width;
    td.height = height;
    const auto pixels = std::as_bytes(rgba);
    auto texture = device_.create_texture(td, std::span(&pixels, 1));
    auto p = picture(*texture, alpha);
    p->texture = std::move(texture);
    return p;
}

void ImGuiRenderer::update_textures(ImDrawData& data) {
    if (!data.Textures) {
        return;
    }
    for (ImTextureData* t : *data.Textures) {
        if (t->Status == ImTextureStatus_OK || t->Status == ImTextureStatus_Destroyed) {
            continue;
        }
        // Rare past the first frames, so the frames under way are waited for.
        device_.wait_idle();
        auto* old = static_cast<Picture*>(t->BackendUserData);
        std::erase_if(pictures_, [&](const auto& p) { return p.get() == old; });
        t->BackendUserData = nullptr;
        if (t->Status == ImTextureStatus_WantDestroy) {
            t->SetTexID(ImTextureID_Invalid);
            t->SetStatus(ImTextureStatus_Destroyed);
            continue;
        }
        IM_ASSERT(t->Format == ImTextureFormat_RGBA32);
        auto p = std::make_unique<Picture>();
        const auto pixels = std::as_bytes(std::span(static_cast<const unsigned char*>(t->GetPixels()),
                                                    static_cast<std::size_t>(t->GetSizeInBytes())));
        rhi::TextureDesc td;
        td.width = static_cast<std::uint32_t>(t->Width);
        td.height = static_cast<std::uint32_t>(t->Height);
        p->texture = device_.create_texture(td, std::span(&pixels, 1));
        const rhi::Texture* textures[] = {p->texture.get()};
        p->group = device_.create_bind_group(*pipeline_, *sampler_, textures);
        t->BackendUserData = p.get();
        t->SetTexID(static_cast<ImTextureID>(p->id()));
        t->SetStatus(ImTextureStatus_OK);
        pictures_.push_back(std::move(p));
    }
}

void ImGuiRenderer::draw(rhi::CommandList& commands, const ImDrawData& data) {
    const float width = data.DisplaySize.x * data.FramebufferScale.x, height = data.DisplaySize.y * data.FramebufferScale.y;
    if (width < 1 || height < 1) {
        return;
    }
    commands.set_pipeline(*pipeline_);
    commands.set_vertex_buffer(*numbers_);
    commands.set_index_buffer(*indices_);
    std::array<float, 8> constants{2 / data.DisplaySize.x, 2 / data.DisplaySize.y, data.DisplayPos.x, data.DisplayPos.y};
    std::vector<ImDrawVert> vertices;
    for (const ImDrawList* list : data.CmdLists) {
        for (const ImDrawCmd& c : list->CmdBuffer) {
            if (c.UserCallback) {
                continue; // The editor uses none.
            }
            const auto edge = [](float at, float from, float scale, float most) {
                return std::clamp((at - from) * scale, 0.0f, most);
            };
            const float x0 = edge(c.ClipRect.x, data.DisplayPos.x, data.FramebufferScale.x, width);
            const float y0 = edge(c.ClipRect.y, data.DisplayPos.y, data.FramebufferScale.y, height);
            const float x1 = edge(c.ClipRect.z, data.DisplayPos.x, data.FramebufferScale.x, width);
            const float y1 = edge(c.ClipRect.w, data.DisplayPos.y, data.FramebufferScale.y, height);
            if (x1 <= x0 || y1 <= y0) {
                continue;
            }
            const auto* picture = reinterpret_cast<const Picture*>(static_cast<std::uintptr_t>(c.GetTexID()));
            if (!picture) {
                continue;
            }
            constants[4] = static_cast<float>(picture->alpha);
            commands.push_constants(constants.data(), sizeof constants);
            commands.set_scissor(static_cast<std::int32_t>(x0), static_cast<std::int32_t>(y0),
                                 static_cast<std::uint32_t>(x1) - static_cast<std::uint32_t>(x0),
                                 static_cast<std::uint32_t>(y1) - static_cast<std::uint32_t>(y0));
            commands.set_bind_group(*picture->group);
            for (std::size_t at = 0; at < c.ElemCount;) {
                const std::size_t count = std::min<std::size_t>(c.ElemCount - at, kMaxVertices);
                vertices.resize(count);
                for (std::size_t i = 0; i < count; ++i) {
                    vertices[i] = list->VtxBuffer[static_cast<int>(
                        c.VtxOffset + list->IdxBuffer[static_cast<int>(c.IdxOffset + at + i)])];
                }
                commands.set_shader_data(vertices.data(), vertices.size() * sizeof(ImDrawVert));
                commands.draw_indexed(static_cast<std::uint32_t>(count));
                at += count;
            }
        }
    }
}

} // namespace openbl::editor
