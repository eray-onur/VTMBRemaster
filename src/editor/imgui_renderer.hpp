#pragma once

// Draws Dear ImGui's draw lists through OpenBL's renderer.

#include "openbl/rhi/rhi.hpp"

#include <memory>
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

private:
    struct Picture;
    rhi::Device& device_;
    std::unique_ptr<rhi::Pipeline> pipeline_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> numbers_, indices_;
    std::vector<std::unique_ptr<Picture>> pictures_;
};

} // namespace openbl::editor
