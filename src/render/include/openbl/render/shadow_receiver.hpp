#pragma once

// What character shadows fall on besides the world's faces
// (docs/RENDERING.md#character-shadows): the static props, handed from the
// prop renderer to the character renderer once a map is loaded.

#include "openbl/formats/bsp.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace openbl::render {

// One static prop: its model's triangles (LOD 0, shared by every prop of
// that model) and where it stands.
struct ShadowReceiverProp {
    std::shared_ptr<const std::vector<formats::Vec3>> positions; // Model space.
    std::shared_ptr<const std::vector<std::uint32_t>> indices;   // Three per triangle.
    std::array<float, 16> transform{};                          // Model to world, column-major.
    formats::Vec3 mins{}, maxs{};                               // Its box in the world.
};

} // namespace openbl::render
