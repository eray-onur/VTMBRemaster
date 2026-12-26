// Water surfaces, as the original's DX9 water draws them (docs/RENDERING.md):
// the refraction (the scene below the surface, in the water's fog) times the
// refraction tint, plus the reflection (the scene mirrored about the surface)
// weighted by a Fresnel term. Both render targets are sampled at the pixel's
// screen position, pushed by the dudv map: its offset is a displacement along
// the surface, in world units times the material's amount, projected to the
// screen. Colours combine on encoded values, as in the original.
//
// Cheap water (far away, or $forcecheap): the material's fog colour plus its
// environment map, reflected about the normal-mapped normal and weighted by
// (1 - cos)^2, as the original's WaterCheap shader does.
//
// Enhanced water (OpenBL's; docs/RENDERING.md#enhanced-water, the Visual
// page's Enhanced Water): a second layer of the water's own waves, at
// another scale and heading, breaks up the tiling; where the water is
// shallow (the refraction's depth against the surface's) the warp, the tint
// and the reflection fade out, with a faint rim at the shore; and the lamps
// above the water glint off its waves. $forcecheap water is drawn as the other
// kind, with its $bottommaterial's reflection and refraction.

#include "color.hlsli"

struct PushConstants {
    float4 refract; // Tint (encoded), amount.
    float4 reflect; // Tint (encoded; the original's DX9 shader does not apply it), amount.
    float4 bump_u;  // dudv and normal map transform, u row; w: flags.
    float4 bump_v;  // v row.
    float4 cheap;   // Fog colour (encoded); w: unused.
    float4 cheap_range; // $cheapwaterstartdistance, $cheapwaterenddistance (world units from the eye).
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

static const uint kReflect = 1;
static const uint kRefract = 2;
static const uint kCheap = 4;      // Blends to cheap water over cheap_range.
static const uint kForceCheap = 8; // Cheap water only.
static const uint kUnderside = 16; // Seen from below (with the $bottommaterial): the normal points down.
static const uint kEnhanced = 32;  // OpenBL's enhanced water.
static const uint kShore = 64;     // ...with the refraction's depth for its shores.

// Camera position and time, the world fog (2 elements; see color.hlsli), then
// the view-projection matrix (4 columns); then, for enhanced water, the lamps'
// count (x), the refraction's projection's depth row (a, b, c, d: depth times
// w = a x + b y + c z + d in view space) and its [0][0] and [1][1], and two
// rows a lamp: its place and reach, its colour.
[[vk::binding(0, 1)]] StructuredBuffer<float4> water_data;

float4 project(float4 v) {
    return water_data[3] * v.x + water_data[4] * v.y + water_data[5] * v.z + water_data[6] * v.w;
}

struct VSInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;      // Surface texture coordinates.
    [[vk::location(1)]] float2 bump_uv : TEXCOORD1; // dudv and normal map coordinates.
    [[vk::location(2)]] float3 world : TEXCOORD2;
    [[vk::location(3)]] float4 clip : TEXCOORD3;
};

VSOutput vs_main(VSInput input) {
    VSOutput output;
    output.position = project(float4(input.position, 1.0));
    output.uv = input.uv;
    output.bump_uv = float2(dot(pc.bump_u.xyz, float3(input.uv, 1.0)), dot(pc.bump_v.xyz, float3(input.uv, 1.0)));
    output.world = input.position;
    output.clip = output.position;
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D dudv_map;
[[vk::binding(2, 0)]] Texture2D normal_map;
[[vk::binding(3, 0)]] Texture2D reflection; // Drawn mirrored left to right (keeps the triangle winding).
[[vk::binding(4, 0)]] Texture2D refraction;
[[vk::binding(5, 0)]] TextureCube envmap;   // For cheap water.
[[vk::binding(6, 0)]] Texture2D<float> refraction_depth; // Enhanced water's shores: the refraction's depth.

static const float kShoreDepth = 16.0; // Water shallower than this (world units, along the view) fades out.
static const float kGlintSharpness = 600.0;
static const float kGlintStrength = 4.0;

// The refraction's view distance at a screen position (ndc), from its depth
// (its projection is oblique: clipped at the water).
float refraction_distance(float2 ndc, float depth) {
    const float4 row = water_data[8];
    const float2 p = water_data[9].xy;
    // Both terms are positive (the depth is reversed, render/projection.hpp):
    // keep the divisor away from zero.
    const float divisor = depth - row.x * ndc.x / p.x - row.y * ndc.y / p.y + row.z;
    return row.w / max(divisor, 1e-7);
}

// Where a warped lookup of the reflection or the refraction reads when the
// warp pushes it past the picture's edge. The original reads the edge's own
// texel: its pixel shaders pass the warped coordinate straight to the lookup
// and its targets clamp (docs/RENDERING.md#water-water), so every pixel
// within the warp's reach of the screen's side shows the side's column,
// drawn out in streaks. Enhanced water folds the picture back at the edge
// instead, so the waves there show what lies just inside it.
float2 warped(float2 uv, bool enhanced) {
    return saturate(enhanced ? 1.0 - abs(1.0 - abs(uv)) : uv);
}

float4 ps_main(VSOutput input) : SV_Target {
    const uint flags = (uint)pc.bump_u.w;
    const float3 to_eye = water_data[0].xyz - input.world;

    // The surface's tangent frame: directions of increasing u and v, from the
    // screen-space derivatives (exact on a flat face), and its normal.
    const float3 dpdx = ddx(input.world), dpdy = ddy(input.world);
    const float2 dudx = ddx(input.uv), dudy = ddy(input.uv);
    const float det = dudx.x * dudy.y - dudx.y * dudy.x;
    float3 t = (dpdx * dudy.y - dpdy * dudx.y) * sign(det);
    float3 b = (dpdy * dudx.x - dpdx * dudy.x) * sign(det);
    t = dot(t, t) > 1e-12 ? normalize(t) : float3(1, 0, 0);
    b = dot(b, b) > 1e-12 ? normalize(b) : float3(0, 1, 0);
    const float3 n = float3(0, 0, (flags & kUnderside) ? -1.0 : 1.0);
    float3 nm = normal_map.Sample(texture_sampler, input.bump_uv).xyz * 2.0 - 1.0;
    float2 dudv = dudv_map.Sample(texture_sampler, input.bump_uv).rg * 2.0 - 1.0;
    const bool enhanced = (flags & kEnhanced) != 0;
    if (enhanced) {
        // A second layer of the same waves: larger, turned 50 degrees and
        // drifting its own way, blended with the first.
        const float2 c = float2(0.6428, 0.7660);
        const float2 uv = input.bump_uv * 0.57;
        const float2 uv2 = float2(c.x * uv.x - c.y * uv.y, c.y * uv.x + c.x * uv.y) +
                           water_data[0].w * float2(-0.011, 0.017);
        const float3 nm2 = normal_map.Sample(texture_sampler, uv2).xyz * 2.0 - 1.0;
        nm = normalize(float3(nm.xy + nm2.xy, nm.z * nm2.z));
        dudv = (dudv + (dudv_map.Sample(texture_sampler, uv2).rg * 2.0 - 1.0)) * 0.6;
    }
    const float3 normal = t * nm.x + b * nm.y + n * nm.z;
    const float cos_view = max(dot(normalize(to_eye), normal), 0.0);

    // How far into cheap water this pixel is.
    float cheapness = (flags & kForceCheap) ? 1.0 : 0.0;
    if ((flags & kCheap) && !(flags & kForceCheap)) {
        const float range = max(pc.cheap_range.y - pc.cheap_range.x, 1e-3);
        cheapness = saturate((length(to_eye) - pc.cheap_range.x) / range);
    }

    float3 expensive = float3(0, 0, 0);
    float3 reflected = float3(0, 0, 0); // Added on top; fades out (not to the fog colour) in fog.
    float rim = 0.0;
    if (cheapness < 1.0) {
        const float3 displacement = dudv.x * t + dudv.y * b;
        // Screen position (0-1, y down) and the displacement's screen offset.
        const float2 ndc = input.clip.xy / input.clip.w;
        const float2 screen = ndc * 0.5 + 0.5;
        float2 shift = project(float4(displacement, 0.0)).xy / input.clip.w;
        // How deep the water is here (1: deeper than kShoreDepth), from what
        // the refraction drew below the surface.
        float deep = 1.0;
        if ((flags & kShore) && !(flags & kUnderside)) {
            // Loaded, not filtered: a depth format's texels are not blended.
            uint width, height;
            refraction_depth.GetDimensions(width, height);
            const int2 texel = int2(min(screen * float2(width, height), float2(width - 1, height - 1)));
            const float depth = refraction_depth.Load(int3(texel, 0));
            if (depth > 0.000001) {
                const float thickness = refraction_distance(ndc, depth) - input.clip.w;
                deep = saturate(thickness / kShoreDepth);
                rim = smoothstep(0.0, 2.0, thickness) * (1.0 - smoothstep(2.0, 10.0, thickness));
            }
        }
        shift *= deep;
        expensive = pc.refract.rgb; // The fog colour when there is no refraction.
        if (flags & kRefract) {
            const float2 uv = warped(screen + shift * pc.refract.a, enhanced);
            expensive = refraction.Sample(texture_sampler, uv).rgb * lerp(float3(1, 1, 1), pc.refract.rgb, deep);
        }
        // Fresnel: (1 - cos)^4 between the view direction and the normal-mapped normal.
        if (flags & kReflect) {
            const float c = 1.0 - cos_view;
            float2 uv = warped(screen + shift * pc.reflect.a, enhanced);
            uv.x = 1.0 - uv.x;
            reflected = reflection.Sample(texture_sampler, uv).rgb * (c * c) * (c * c) * deep;
        }
        // The lamps above the water glinting off its waves: a sharp highlight
        // where a wave turns a lamp towards the eye.
        if (enhanced && !(flags & kUnderside)) {
            const float3 v = normalize(to_eye);
            const float3 g = normalize(t * nm.x * 1.6 + b * nm.y * 1.6 + n * nm.z);
            const uint lamps = (uint)water_data[7].x;
            for (uint i = 0; i < lamps; ++i) {
                const float4 at = water_data[10 + i * 2], color = water_data[11 + i * 2];
                const float3 to_lamp = at.xyz - input.world;
                const float d = length(to_lamp);
                if (d >= at.w || to_lamp.z <= 0.0) {
                    continue;
                }
                const float3 h = normalize(to_lamp / d + v);
                const float fall = 1.0 - d / at.w;
                reflected += color.rgb * pow(saturate(dot(g, h)), kGlintSharpness) * kGlintStrength * fall * fall * deep;
            }
        }
    }
    float3 cheap = pc.cheap.rgb;
    if (cheapness > 0.0) {
        const float3 r = 2.0 * dot(normal, to_eye) * normal - dot(normal, normal) * to_eye;
        const float c = 1.0 - cos_view;
        cheap += envmap.Sample(texture_sampler, r).rgb * (c * c);
    }
    const float4 fog_color = water_data[1];
    const float fog = fog_amount(input.clip.w, input.world.z, fog_color, water_data[2]);
    expensive = fogged(expensive, fog_color, fog) + (reflected + rim * 0.05) * (1.0 - fog);
    cheap = fogged(saturate(cheap), fog_color, fog);
    return float4(saturate(lerp(expensive, cheap, cheapness)), 1.0);
}
