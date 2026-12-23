#pragma once

// Wet footprints and the splashes of feet (OpenBL's;
// docs/RENDERING.md#wet-footsteps): quads whose shapes the shader draws
// itself (a sole's print, a ring, a drop), fogged, depth-tested, not
// written.

#include "openbl/render/fog.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <memory>
#include <vector>

namespace openbl::render {

struct FootstepQuad {
    enum class Shape { Print, Ring, Drop };
    std::array<float, 3> center{}, right{}, up{}; // right and up: half its width and height.
    std::array<float, 4> color{0, 0, 0, 1};       // rgb (encoded 0-1), and its opacity.
    Shape shape = Shape::Print;
};

class FootstepRenderer {
public:
    static constexpr std::size_t kMaxQuads = 1024; // A draw's; the rest are left out.

    explicit FootstepRenderer(rhi::Device& device);
    ~FootstepRenderer();

    void draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection, const Fog& fog,
              const std::vector<FootstepQuad>& quads);

private:
    std::unique_ptr<rhi::Pipeline> pipeline_;
    std::unique_ptr<rhi::Buffer> corners_, indices_;
    std::vector<float> data_;
};

} // namespace openbl::render
