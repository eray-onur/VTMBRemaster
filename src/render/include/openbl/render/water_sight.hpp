#pragma once

// Is any of the water in view in sight? (OpenBL's;
// docs/RENDERING.md#what-the-two-views-cost.) A map's PVS says only what may
// be seen from a cluster: from the street of Prelude II's bp_hub_1 it holds
// the sewer under it, and the water's two views were drawn for a surface
// nobody could see. So the GPU is asked each frame how much of the water's
// patches passes the opaque world's depth, and the views are left out once
// it has long said none.

#include <array>
#include <cstdint>
#include <deque>
#include <vector>

namespace openbl::render {

// What the answers add up to. They come some frames late, so "none" counts
// only near the view it was given for.
class WaterSight {
public:
    struct Look {
        std::array<float, 3> eye{}, ahead{}; // `ahead`: a unit vector.
        std::vector<std::size_t> planes;     // Whose water is in view (WorldRenderer::water_planes).
    };
    // A question put to the GPU from here; returns its number, unlike any
    // other's (a map before this one may have asked the same device).
    std::uint64_t ask(Look look);
    // Its answer; one already heard is passed over.
    void told(std::uint64_t number, bool any);
    // None of the water in view from here is in sight.
    bool hidden(const Look& now) const;

private:
    struct Asked {
        std::uint64_t number;
        Look look;
    };
    std::deque<Asked> asked_;
    std::uint64_t heard_ = 0;
    int none_ = 0; // Answers in a row that said none.
    Look last_;    // The last of those answered.
};

} // namespace openbl::render
