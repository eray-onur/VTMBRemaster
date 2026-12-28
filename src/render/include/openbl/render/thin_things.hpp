#pragma once

// Thin things (OpenBL's; docs/RENDERING.md#thin-things): what keeps a rope, a
// fence's wires and a tree's leaves in the picture as they get small, in a
// view drawn multisampled. The shaders have the same arithmetic
// (shaders/rope.hlsl's vs_main, shaders/color.hlsli's alpha_test); it is
// here as well, header-only, so that the tests reach it.

#include <algorithm>

namespace openbl::render {

// Ropes. A rope narrower on the screen than kLeastRopePixels is drawn that
// wide and covers its pixels by the share its own width is of that, through
// alpha to coverage. A strip narrower than a pixel falls between the samples
// of the pixels it crosses; one a pixel wide always takes a pixel's worth of
// them.
constexpr float kLeastRopePixels = 1.0f;
struct ThinRope {
    float widen = 1.0f; // What the rope's width is multiplied by.
    float cover = 1.0f; // The share of its strip's samples it takes.
};
// `pixels`: how wide the rope is on the screen.
constexpr ThinRope thin_rope(float pixels) {
    if (pixels >= kLeastRopePixels) {
        return {};
    }
    return {kLeastRopePixels / (pixels > 1e-4f ? pixels : 1e-4f), pixels / kLeastRopePixels};
}

// Cut-outs. A cut-out's edge is where its texture's alpha passes the
// material's reference, and alpha to coverage draws it sharpened: the cover
// goes from none to whole over the width of a pixel (edge_cover). That is
// right while the picture resolves the edge. Drawn smaller than its texels,
// a pixel takes in several of them and the filtered alpha is the share of
// them that are solid; sharpened, a share under the reference is no cover at
// all, so a fence's wires go out together where the fence is seen along its
// length. There the pixel is covered by that share (share_cover), where the
// share is flat (flat_share): beside an edge the picture resolves the
// sharpened edge stands alone, and it is never taken from (cut_out_cover).

// How far a texture is drawn smaller than itself: `texels` is how many of
// its texels the longer side of a pixel's footprint takes in. 0 with a texel
// a pixel long or more, 1 from two texels a pixel on.
constexpr float minified(float texels) {
    return std::clamp(texels - 1.0f, 0.0f, 1.0f);
}
// The sharpened edge: `change` is how much the alpha changes over a pixel.
constexpr float edge_cover(float alpha, float reference, float change) {
    return std::clamp((alpha - reference) / std::max(change, 1e-4f) + 0.5f, 0.0f, 1.0f);
}
// The cover of texels finer than a pixel whose filtered alpha is `alpha`,
// under the reference: the share of the pixel they fill, counted so that the
// reference is half cover as on the sharpened edge, which is the alpha
// itself for a reference of a half. At the reference and over it stays that
// half, and the sharpened edge has as much.
constexpr float share_cover(float alpha, float reference) {
    return 0.5f * std::min(alpha, reference) / std::max(reference, 1e-4f);
}
// How flat a share is: `change` is how much it changes over a pixel. 0 where
// at that slope it is none within a pixel, beside an edge the picture
// resolves, and 1 from two pixels on.
constexpr float flat_share(float share, float change) {
    return std::clamp(share / std::max(change, 1e-4f) - 1.0f, 0.0f, 1.0f);
}
// A pixel's cover: the sharpened edge, and the share where that leaves it
// out. `change`: the alpha's over a pixel; `texels`: minified's.
constexpr float cut_out_cover(float alpha, float reference, float change, float texels) {
    const float share = share_cover(alpha, reference);
    const float share_change = alpha < reference ? 0.5f * change / std::max(reference, 1e-4f) : 0.0f;
    return std::max(edge_cover(alpha, reference, change), share * minified(texels) * flat_share(share, share_change));
}

// Which materials cover by share: the alpha-tested ones with a reference
// between none and all (at either end there is no edge).
constexpr bool covers_by_share(bool alpha_test, float reference) {
    return alpha_test && reference > 0.0f && reference < 1.0f;
}
// The reference a pixel shader is given: 1 more than the material's says
// that it covers by share. A reference under 1 is the sharpened edge alone,
// as before and as everything that sets none of this draws.
constexpr float shader_reference(float reference, bool by_share) {
    return by_share ? reference + 1.0f : reference;
}

} // namespace openbl::render
