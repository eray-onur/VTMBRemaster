#pragma once

#include <algorithm>
#include <string_view>

namespace openbl::render {

// OpenBL's see-through hair in two parts (docs/RENDERING.md#hair-in-two-parts).
//
// The original draws a $translucent material blended, without writing depth,
// its triangles in the order the model holds them (stdshader_dx8.dll
// 0x10016af0: blending on, the blend's two factors, depth writes off). Hair
// drawn so is behind nothing of its own: a far lock goes over a near one, and
// smoke, rain and glass drawn later do not know it is there.
//
// With Skin and Eyes on such hair is drawn twice. Its solid part, the texels
// whose alpha is kHairCore or more, goes through the opaque pass as a
// cut-out, writing depth; the rest, the strands' soft ends, is blended after
// it as before, tested against that depth. header-only, for the tests.

// What counts as solid. The hair textures' alpha is nearly two-valued (of 55
// see-through hair textures the visible texels' median alpha is 1.0 in 43
// and 0.94 or more in 49), so this takes the painted body of the hair and
// leaves its feathered ends; a sheer veil (the male Malkavian's, 0.46) has
// next to no solid part and stays as it was.
inline constexpr float kHairCore = 0.9f;

// A character's hair or beard, by its material's name (lower case, forward
// slashes, from materials/): the .vmt says nothing of it.
inline bool hair_name(std::string_view lower) {
    return lower.rfind("models/character/", 0) == 0 &&
           (lower.find("hair") != std::string_view::npos || lower.find("beard") != std::string_view::npos);
}

// The solid part's share of a pixel's samples (shaders/color.hlsli's
// alpha_test under alpha to coverage): `width` is how much the alpha changes
// across the pixel. Without anti-aliasing it is all or nothing at kHairCore.
inline float hair_core_cover(float alpha, float width, bool to_coverage = true) {
    if (!to_coverage) {
        return alpha >= kHairCore ? 1.0f : 0.0f;
    }
    return std::clamp((alpha - kHairCore) / std::max(width, 1e-4f) + 0.5f, 0.0f, 1.0f);
}

// Whether the blended part draws the pixel (fringe_test): wherever the solid
// part's cover may not be whole, so that the two leave no gap between them.
// Where both draw, the blend lies over its own colour.
inline bool hair_fringe_draws(float alpha, float width) {
    return alpha <= kHairCore + 0.5f * std::max(width, 1e-4f);
}

} // namespace openbl::render
