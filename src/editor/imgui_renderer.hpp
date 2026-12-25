#pragma once

// Draws Dear ImGui's draw lists through OpenBL's renderer.

#include "openbl/rhi/rhi.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

struct ImDrawData;

namespace openbl::editor {

class ImGuiRenderer {
public:
    explicit ImGuiRenderer(rhi::Device& device);
    ~ImGuiRenderer();

    // Makes and changes the textures (the fonts') a frame asks for: before
    // the frame begins.
    void update_textures(ImDrawData& data);
    void draw(rhi::CommandList& commands, const ImDrawData& data);

    // What a picture's alpha does: see through it, nothing, or shown itself, as grey.
    enum class Alpha { Blend, Ignore, Only };
    struct Picture {
        std::unique_ptr<rhi::Texture> texture; // Its own; none for another's.
        std::unique_ptr<rhi::BindGroup> group;
        Alpha alpha = Alpha::Blend;
        // For ImGui::Image, as an ImTextureID, while this lives and until
        // what was drawn with it is on the screen.
        std::uintptr_t id() const { return reinterpret_cast<std::uintptr_t>(this); }
    };
    std::unique_ptr<Picture> picture(const rhi::Texture& texture, Alpha alpha);
    // One of its own, RGBA8 with the top row first.
    std::unique_ptr<Picture> picture(std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> rgba, Alpha alpha);

private:
    rhi::Device& device_;
    std::unique_ptr<rhi::Pipeline> pipeline_;
    std::unique_ptr<rhi::Sampler> sampler_, repeating_;
    std::unique_ptr<rhi::Buffer> numbers_, indices_;
    std::vector<std::unique_ptr<Picture>> pictures_;
};

} // namespace openbl::editor
