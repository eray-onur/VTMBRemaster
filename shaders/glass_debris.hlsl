// OpenBL's realistic glass, broken out (docs/RENDERING.md#breaking-glass;
// render/glass_debris_renderer.hpp): thin pieces of it, flying or lying,
// over a copy of the view: what is behind each seen a little aside, its
// reflection by Fresnel's law from the nearest cubemap, and its cut edges
// bright with the light round it. Output premultiplied. Shader data: the
// fog (2 float4; see color.hlsli), then per piece 4 float4: its place in
// the world (3 rows), and how much of it shows.

#include "color.hlsli"

struct PushConstants {
    float4x4 view_projection;
    float4 eye;
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;
[[vk::binding(0, 1)]] StructuredBuffer<float4> pieces;

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D scene;
[[vk::binding(2, 0)]] Texture2D scene_softer; // An eighth of its size.
[[vk::binding(3, 0)]] TextureCube envmap;

struct VSInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float2 inside : TEXCOORD0; // From its side, units (below 0: a cut edge); the piece.
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float3 world : TEXCOORD0;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float2 inside : TEXCOORD1; // And how much of it shows.
};

VSOutput vs_main(VSInput input) {
    const uint i = 2 + (uint)input.inside.y * 4;
    const float4 at = float4(input.position, 1.0);
    VSOutput output;
    output.world = float3(dot(pieces[i], at), dot(pieces[i + 1], at), dot(pieces[i + 2], at));
    output.normal = float3(dot(pieces[i].xyz, input.normal), dot(pieces[i + 1].xyz, input.normal), dot(pieces[i + 2].xyz, input.normal));
    output.position = mul(pc.view_projection, float4(output.world, 1.0));
    output.inside = float2(input.inside.x, pieces[i + 3].x);
    if (output.inside.y <= 0.0) {
        output.position = 0.0; // Gone, or broken into others.
    }
    return output;
}

float4 ps_main(VSOutput input) : SV_Target {
    const float3 to_eye = pc.eye.xyz - input.world;
    const float3 v = normalize(to_eye);
    float3 n = normalize(input.normal);
    if (dot(n, v) < 0.0) {
        n = -n;
    }
    float2 size;
    scene.GetDimensions(size.x, size.y);
    const float2 here = input.position.xy / size;
    const float fog = fog_amount(length(to_eye), input.world.z, pieces[0], pieces[1]);
    const float3 round = scene_softer.SampleLevel(texture_sampler, here, 0).rgb;
    // The cubemap is the room's, not the place's: half of it, and half the light here.
    const float3 mirrored = lerp(envmap.SampleLevel(texture_sampler, reflect(-v, n), 0).rgb, round, 0.5);
    const float3 glint = saturate(max(round, mirrored * 0.7) * 1.7 + 0.1) * float3(0.86, 1.0, 0.95);
    float3 rgb;
    if (input.inside.x < -0.5) {
        rgb = glint;
    } else {
        rgb = scene.SampleLevel(texture_sampler, clamp(here + n.xy * 0.01, 0.001, 0.999), 0).rgb * float3(0.90, 0.96, 0.94) + round * 0.07;
        const float once = 0.04 + 0.96 * pow(1.0 - saturate(dot(n, v)), 5.0);
        const float3 shine = mirrored * (pow(2.0 * once / (1.0 + once), 1.0 / 2.2) * (1.0 - fog));
        rgb = rgb * (1.0 - saturate(dot(shine, float3(0.3, 0.59, 0.11)))) + shine;
        const float pixel = max(fwidth(input.inside.x), 0.01);
        const float2 off = float2(ddx(input.inside.x), ddy(input.inside.x));
        const float facet = 0.25 + 0.75 * abs(dot(off / max(length(off), 1e-5), float2(0.47, 0.88)));
        rgb = lerp(rgb, glint, saturate(1.0 - (input.inside.x - 0.1) / pixel) * 0.85 * facet * saturate(0.4 / pixel + 0.35));
    }
    return float4(rgb, 1.0) * input.inside.y;
}
