#pragma once

// A body burning to ash (render fx 27; docs/scripting/damage.md#burning-death):
// how it fades, and what BurnPeel draws of each pixel. CharacterRenderer
// draws it so (set_burn, shaders/skinned.hlsl's kBurn).

#include <algorithm>

namespace openbl::render {

// How far the body still shows `seconds` after its burn began: client.dll's
// render blend for render fx 27, 1 - (seconds x 0.5) within 0 and 1
// (C_BaseAnimating's DrawModel, 0x10092df4).
inline float burn_fade(float seconds) {
    return 1.0f - std::clamp(seconds * 0.5f, 0.0f, 1.0f);
}

// A pixel of a burning body, as stdshader_dx8's BurnPeel pixel shader
// (ps_1_1) and its alpha test (greater than 0.35) choose: alpha = fade x the
// base texture's alpha + the burn noise's alpha (materials/effects/burnpeel,
// at most 33/255); over 0.5 the skin, else the noise's charred colour; at
// 0.35 or less nothing.
enum class BurnPixel { Skin, Charred, Gone };
inline BurnPixel burn_pixel(float fade, float base_alpha, float noise_alpha) {
    const float a = fade * base_alpha + noise_alpha;
    return a <= 0.35f ? BurnPixel::Gone : a > 0.5f ? BurnPixel::Skin : BurnPixel::Charred;
}

} // namespace openbl::render
