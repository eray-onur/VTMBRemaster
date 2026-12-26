// The view onto the window (render::Bloom::present_scene), in one step: the
// view as drawn into its target, the bloom's glow added at `glow`
// (docs/RENDERING.md#bloom), then, of a float view, OpenBL's tone mapping
// (`tone`; docs/RENDERING.md#tone-mapping, tone.hlsli: the glow goes in
// before the curve, so it rolls off with what it glows over instead of
// clipping it) and OpenBL's Smooth Gradients (`dither`;
// docs/RENDERING.md#smooth-gradients, output.hlsli). With neither, an 8-bit
// view comes out as it was drawn, the glow added over it and clipped at
// white.

#include "tone.hlsli"
#include "output.hlsli"

struct PushConstants {
    float glow;   // The glow's strength; 0: none.
    float tone;   // 1: tone mapped.
    float dither; // How much of the noise before the window's levels; 0: none.
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

struct VSInput {
    [[vk::location(0)]] float2 corner : POSITION; // 0..1.
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

VSOutput vs_main(VSInput input) {
    VSOutput output;
    output.position = float4(input.corner * 2.0 - 1.0, 0.0, 1.0);
    output.uv = input.corner; // Vulkan clip space has +Y down: the top row samples the top.
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D scene;
[[vk::binding(2, 0)]] Texture2D glow; // The scene again when there is none (at strength 0).

float4 ps_main(VSOutput input) : SV_Target {
    float3 c = scene.Sample(texture_sampler, input.uv).rgb + glow.Sample(texture_sampler, input.uv).rgb * pc.glow;
    if (pc.tone > 0.0) {
        c = tone_map(c);
    }
    if (pc.dither > 0.0) {
        c = dithered(saturate(c), input.position.xy, pc.dither);
    }
    return float4(c, 1.0);
}
