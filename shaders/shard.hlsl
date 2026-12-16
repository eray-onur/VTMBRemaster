// Breaking glass's shards (render/shard_renderer.hpp): squares of
// UnlitGeneric, translucent, vertex-coloured materials, fogged. Shader
// data: the fog (2 float4; see color.hlsli), then per shard 4 float4: its
// corner, its right edge, its up edge, its colour and opacity.

#include "color.hlsli"

struct PushConstants {
    float4x4 view_projection;
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

[[vk::binding(0, 1)]] StructuredBuffer<float4> shards;

struct VSInput {
    [[vk::location(0)]] float3 corner : POSITION; // x along right, y along up (0 or 1); z = shard slot.
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float4 color : COLOR0;
    [[vk::location(2)]] float2 depth_z : TEXCOORD1; // View depth, world z (for fog).
};

VSOutput vs_main(VSInput input) {
    const uint i = 2 + (uint)input.corner.z * 4;
    const float3 world = shards[i].xyz + shards[i + 1].xyz * input.corner.x + shards[i + 2].xyz * input.corner.y;
    VSOutput output;
    output.position = mul(pc.view_projection, float4(world, 1.0));
    // (0, 1), (0, 0), (1, 0), (1, 1) at the corner, + right, + right + up, + up.
    output.uv = float2(input.corner.y, 1.0 - input.corner.x);
    output.color = shards[i + 3];
    output.depth_z = float2(output.position.w, world.z);
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D base_texture;

float4 ps_main(VSOutput input) : SV_Target {
    const float4 t = base_texture.Sample(texture_sampler, input.uv);
    const float fog = fog_amount(input.depth_z.x, input.depth_z.y, shards[0], shards[1]);
    return float4(fogged(t.rgb * input.color.rgb, shards[0], fog), t.a * input.color.a);
}
