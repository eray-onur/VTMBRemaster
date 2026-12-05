// Beams (env_beam): strips along each beam's segments, turned to face the
// camera about the segment, added to what is behind (the beam materials are
// $additive). Per segment, 4 float4 of shader data: its start and width;
// its end and the texture's v at the start; the start's colour (rgb, with
// alpha applied) and v at the end; the end's colour.

#include "color.hlsli"

struct PushConstants {
    float4x4 view_projection;
    float4 eye; // xyz: camera position.
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

[[vk::binding(0, 1)]] StructuredBuffer<float4> segments;

struct VSInput {
    [[vk::location(0)]] float3 corner : POSITION; // x across (-1, 1), y along (-1 start, 1 end); z = segment index.
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float3 color : COLOR0;
};

VSOutput vs_main(VSInput input) {
    const uint i = (uint)input.corner.z * 4;
    const float4 d0 = segments[i], d1 = segments[i + 1], d2 = segments[i + 2], d3 = segments[i + 3];
    const bool at_end = input.corner.y > 0.0;
    const float3 p = at_end ? d1.xyz : d0.xyz;
    const float3 axis = d1.xyz - d0.xyz;
    float3 side = cross(axis, pc.eye.xyz - p);
    if (dot(side, side) < 1e-8) {
        side = cross(axis, abs(normalize(axis).z) < 0.9 ? float3(0, 0, 1) : float3(1, 0, 0));
    }
    side = normalize(side);
    const float3 world = p + side * (input.corner.x * d0.w * 0.5);
    VSOutput output;
    output.position = mul(pc.view_projection, float4(world, 1.0));
    output.uv = float2(input.corner.x * 0.5 + 0.5, at_end ? d2.w : d1.w);
    output.color = at_end ? d3.rgb : d2.rgb;
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D base_texture;

float4 ps_main(VSOutput input) : SV_Target {
    const float4 t = base_texture.Sample(texture_sampler, input.uv);
    // Added on encoded values, as the original's additive materials blend.
    return float4(t.rgb * input.color, 1.0);
}
