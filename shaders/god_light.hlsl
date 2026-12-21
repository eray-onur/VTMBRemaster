// Bach's holy light's cone of rays (render/god_light.hpp; client.dll's
// CGodLight): engine/vertexcoloradditive, the vertices' colours added to
// what is behind, no depth test. Per vertex, 2 float4 of shader data: the
// position, then the colour (as the frame holds colours).

struct PushConstants {
    float4x4 view_projection;
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

[[vk::binding(0, 1)]] StructuredBuffer<float4> vertices;

struct VSInput {
    [[vk::location(0)]] float slot : POSITION; // The vertex's number.
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float4 color : COLOR0;
};

VSOutput vs_main(VSInput input) {
    const uint i = (uint)input.slot * 2;
    VSOutput output;
    output.position = mul(pc.view_projection, float4(vertices[i].xyz, 1.0));
    output.color = vertices[i + 1];
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D base_texture; // White.

float4 ps_main(VSOutput input) : SV_Target {
    // Added whole (Source's $additive without $vertexalpha blends one, one).
    return float4(input.color.rgb, 1.0);
}
