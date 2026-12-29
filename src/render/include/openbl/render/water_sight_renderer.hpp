#pragma once

// Puts WaterSight's question to the GPU (render/water_sight.hpp).

#include "openbl/render/world_renderer.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace openbl::render {

// Whether the planes can be asked about from this eye: not those a brush
// entity carries (their place is not known here), nor from close to one.
bool can_ask(std::span<const WaterPlane> planes, const std::vector<std::size_t>& in_view, const std::array<float, 3>& eye);

class WaterSightRenderer {
public:
    WaterSightRenderer(rhi::Device& device, std::span<const WaterPlane> planes);
    ~WaterSightRenderer();

    // After what is opaque, inside the main view: counts under `number`.
    void draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection, const std::array<float, 3>& eye,
              const std::vector<std::size_t>& planes, std::uint64_t number);

private:
    std::unique_ptr<rhi::Pipeline> pipeline_;
    std::unique_ptr<rhi::Buffer> vertices_, indices_;
    struct Range {
        std::uint32_t first = 0, count = 0;
    };
    std::vector<Range> ranges_; // By plane.
};

} // namespace openbl::render
