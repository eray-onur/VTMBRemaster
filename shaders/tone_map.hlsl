// OpenBL's tone mapping (docs/RENDERING.md#tone-mapping): the view, drawn
// into a float target, with the bloom's glow added at `strength`, brought
// into the window's range (tone.hlsli). The glow goes in before the curve,
// so it rolls off with what it glows over instead of clipping it.

#include "tone.hlsli"

struct PushConstants {
    float strength; // The glow's; 0: none.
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
    output.uv = input.corner;
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D scene;
[[vk::binding(2, 0)]] Texture2D glow;

float4 ps_main(VSOutput input) : SV_Target {
    const float3 c = scene.Sample(texture_sampler, input.uv).rgb + glow.Sample(texture_sampler, input.uv).rgb * pc.strength;
    return float4(tone_map(c), 1.0);
}
