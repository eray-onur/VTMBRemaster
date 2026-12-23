#pragma once

// The luxels one step outside each face's lightmap, for filtering wider than
// bilinear (docs/RENDERING.md#smooth-lighting; OpenBL's). The map's compiler
// splits a floor or wall into many faces, each with a lightmap of its own, so
// a cubic filter that stopped at each lightmap's edge would show every split.
// Where a touching face in the same plane goes on past the edge, its lightmap
// is what lies there.

#include "openbl/formats/bsp.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace openbl::formats {

// A luxel of a face's ring and where another face's lightmap has it.
struct LightmapRingSource {
    std::int32_t x = 0, y = 0; // -1 .. the face's lightmap_size + 1.
    std::uint32_t face = 0;    // The face whose lightmap holds it, ...
    float s = 0, t = 0;        // ... at this luxel position there (between luxels where the grids do not line up).
    bool same_frame = false;   // The two faces' textures lie the same way, so their directional lightmaps agree.
};

// For each face, the ring luxels a touching face in its plane (of the same
// brush model) holds, by position; none for displacements and faces without a
// lightmap.
std::vector<std::vector<LightmapRingSource>> lightmap_ring_sources(const BspFile& bsp);

// Fills what is left of a block's ring. `block` is (w + 2) x (h + 2) luxels,
// the w x h lightmap in its middle; `known` says which are set already. The
// rest go on in a straight line from the two luxels inside them, which makes
// a cubic B-spline pass through the edge luxels, as bilinear filtering does:
// they may be below 0, though what the filter makes of them is not.
void extend_lightmap_ring(std::span<std::array<float, 3>> block, std::span<std::uint8_t> known, std::size_t w,
                          std::size_t h);

} // namespace openbl::formats
