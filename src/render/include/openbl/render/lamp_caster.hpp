#pragma once

// OpenBL's lamp shadows (render/lamp_shadows.hpp; docs/RENDERING.md#lamp-shadows):
// what a caster is drawn into a lamp's map by, apart from the renderer so
// that the tests reach it.

namespace openbl::render {

// The casters' push constants (shaders/lamp_shadow.hlsl). The solid
// pipeline reads the first 64 bytes alone.
struct LampCasterConstants {
    float mvp[16] = {};
    float cover = 1.0f;   // What the texture's alpha is multiplied by: lamp_cutout_cover().
    float nearest = 0.0f; // Nothing nearer the lamp than this along its view is drawn.
    // The caster is drawn this far behind where it is, along the lamp's
    // rays: `push` units and `push_share` of its distance from the lamp.
    float push = 0.0f;
    float push_share = 0.0f;
    float transform_u[4] = {1, 0, 0, 0}; // The material's texture transform (MaterialParams).
    float transform_v[4] = {0, 1, 0, 0};
    float lamp[4] = {}; // The lamp's place in the caster's own space (for the push).
};
static_assert(sizeof(LampCasterConstants) == 128);

// LampCasterConstants::cover for a material. The map keeps a share of its
// texels for a share of cover (the shader's ps_cutout), so the edge of what
// is drawn must come out as a half: an alpha-tested material is drawn where
// its alpha is at least `alpha_ref`, which is brought to a half (held to
// 0.05 and 1); a translucent one covers by its alpha as it is. `alpha`: the
// material's own ($alpha).
inline float lamp_cutout_cover(bool alpha_test, float alpha_ref, float alpha) {
    return alpha * (alpha_test ? 0.5f / (alpha_ref < 0.05f ? 0.05f : alpha_ref > 1.0f ? 1.0f : alpha_ref) : 1.0f);
}

} // namespace openbl::render
