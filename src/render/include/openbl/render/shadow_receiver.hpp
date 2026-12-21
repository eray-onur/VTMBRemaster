#pragma once

// What character shadows fall on besides the world's faces
// (docs/RENDERING.md#character-shadows): the static props, handed from the
// prop renderer to the character renderer once a map is loaded.

#include "openbl/formats/bsp.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace openbl {
namespace rhi {
class Buffer;
}
namespace render {

// One static prop: its model's triangles (LOD 0, shared by every prop of
// that model) and where it stands.
struct ShadowReceiverProp {
    std::shared_ptr<const std::vector<formats::Vec3>> positions; // Model space.
    std::shared_ptr<const std::vector<std::uint32_t>> indices;   // Three per triangle.
    std::array<float, 16> transform{};                          // Model to world, column-major.
    formats::Vec3 mins{}, maxs{};                               // Its box in the world.
};

// OpenBL's: a prop entity as drawn this frame (prop_physics, prop_dynamic...),
// for shadows to fall on as it moves: its model's buffers (PropRenderer's
// vertex layout: position at 0, normal at 20, 48 bytes), the index ranges
// of its opaque, lit, solid meshes at this frame's level of detail, and
// where it is.
struct MovingShadowReceiver {
    const rhi::Buffer* vertices = nullptr;
    const rhi::Buffer* indices = nullptr;
    std::vector<std::array<std::uint32_t, 2>> ranges; // First index, count.
    std::array<float, 16> transform{};                // Model to world, column-major.
    formats::Vec3 mins{}, maxs{};                     // Its box in the world.
    std::vector<std::uint32_t> leaves;                // The world leaves it touches.
};

} // namespace render
} // namespace openbl
