#pragma once

// Beams (env_beam; docs/scripting/beams.md): each a strip from its start to
// its end in segments, jagged by its noise (moved afresh each frame, as
// Source's beams redraw their noise), its texture tiled along it and
// scrolling, faded at the ends its flags shade, added to what is behind.

#include "openbl/render/material_system.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace openbl::render {

struct BeamDraw {
    std::array<float, 3> start{}, end{};
    float width = 0, noise = 0;
    std::array<float, 4> color{1, 1, 1, 1};
    std::string material;
    float scroll = 0;
    bool shade_start = false, shade_end = false;
};

class BeamRenderer {
public:
    BeamRenderer(rhi::Device& device, MaterialSystem& materials);
    ~BeamRenderer();

    // Before the translucent pass: depth-tested, not written; `time` seconds
    // for the scroll.
    void draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection, const std::array<float, 3>& eye,
              const std::vector<BeamDraw>& beams, float time);

private:
    const rhi::BindGroup* bind_group(const std::string& material);

    rhi::Device& device_;
    MaterialSystem& materials_;
    std::unique_ptr<rhi::Pipeline> pipeline_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> corners_, indices_;
    std::unordered_map<std::string, std::unique_ptr<rhi::BindGroup>> bind_groups_; // By material; null: missing.
    std::mt19937 noise_rng_{1234};
};

} // namespace openbl::render
