// The original's eye glint and mouth lighting as StudioRender.dll and the
// Eyes and Teeth shaders work them out (docs/RENDERING.md#eyes-eyes,
// #mouths-teeth). shaders/skinned.hlsl has the same arithmetic; this copy is
// what the tests reach.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace openbl::render {

// The glint texture: 32 x 32 texels laid across the eyeball as the view sees
// it, its middle on the eyeball's centre (0x2c051350, 0x2c0513f0).
inline constexpr float kGlintSize = 32.0f;
// The cornea is a ball of 8/12 of the eyeball's radius that meets it where
// the iris ends, 6/12 of the radius from the eye's axis (0x2c051690).
inline constexpr float kGlintCornea = 2.0f / 3.0f;
inline constexpr float kGlintIris = 0.5f;
// A light further off the eye's axis than this cosine glints on the white of
// the eye too: where the iris ends, seen from the eyeball's centre.
inline float glint_white_cosine() {
    return std::sqrt(1.0f - kGlintIris * kGlintIris);
}
// How far ahead of the eyeball's centre the cornea's lies, in eyeball radii.
inline float glint_cornea_ahead() {
    const float ratio = kGlintIris / kGlintCornea;
    return glint_white_cosine() - std::sqrt(1.0f - ratio * ratio) * kGlintCornea;
}

// R_AddGlint (0x2c050d70). A glint `x` to the view's right of the eyeball's
// centre and `y` above it, in units (the texture spans one unit: every
// eyeball of the game has a radius of 0.5), lands on the four texels round
// the nearest texel corner, each by its bilinear share less a quarter and
// not below nothing: three quarters of the light when it lies on a texel's
// middle, none of it on a corner. Nothing when that corner is on the
// texture's edge or outside.
struct GlintTexels {
    int x = 0, y = 0; // The corner: the texels are x - 1 and x, y - 1 and y.
    // The shares of (x - 1, y - 1), (x, y - 1), (x - 1, y), (x, y).
    std::array<float, 4> share{};
};
inline std::optional<GlintTexels> glint_texels(float x, float y) {
    const float px = (x + 0.5f) * kGlintSize, py = (y + 0.5f) * kGlintSize;
    const float cx = std::floor(px + 0.5f), cy = std::floor(py + 0.5f);
    if (cx <= 0.0f || cx >= kGlintSize || cy <= 0.0f || cy >= kGlintSize) {
        return std::nullopt;
    }
    const float dx = cx - px, dy = cy - py;
    const auto share = [](float a, float b) { return std::max(a * b - 0.25f, 0.0f); };
    return GlintTexels{static_cast<int>(cx),
                       static_cast<int>(cy),
                       {share(dx + 0.5f, dy + 0.5f), share(0.5f - dx, dy + 0.5f), share(dx + 0.5f, 0.5f - dy),
                        share(0.5f - dx, 0.5f - dy)}};
}

// OpenBL's steady glint (Skin and Eyes): the same dot wherever it lies
// between the texels, holding the share of the light the original's holds
// on average over every place (by its encoded sum).
inline constexpr float kGlintSteady = 0.53f;

// The Teeth shader (teeth.vsh): the light times `illum` times how far the
// unit normal faces `forward`, both in one space.
inline float teeth_light(const std::array<float, 3>& normal, const std::array<float, 3>& forward, float illum) {
    return illum * std::max(normal[0] * forward[0] + normal[1] * forward[1] + normal[2] * forward[2], 0.0f);
}

} // namespace openbl::render
