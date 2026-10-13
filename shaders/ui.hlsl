// The in-game UI: screen-space quads from per-draw shader data (3 float4 per
// quad: the rectangle in pixels, its texture coordinates, and the colour the
// texture is multiplied by). Colours stay gamma-encoded, as the original's UI
// draws them; alpha blending.

struct PushConstants {
    float4 screen; // xy: 2 / width, 2 / height.
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

[[vk::binding(0, 1)]] StructuredBuffer<float4> quads;

struct VSInput {
    [[vk::location(0)]] float3 corner : POSITION; // x, y in 0..1; z = quad index in this draw.
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float4 color : COLOR0;
};

VSOutput vs_main(VSInput input) {
    const uint i = (uint)input.corner.z * 3;
    const float4 rect = quads[i], uv = quads[i + 1];
    const float2 pixel = lerp(rect.xy, rect.zw, input.corner.xy);
    VSOutput output;
    output.position = float4(pixel * pc.screen.xy - 1.0, 0.0, 1.0);
    output.uv = lerp(uv.xy, uv.zw, input.corner.xy);
    output.color = quads[i + 2];
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D picture;

float4 ps_main(VSOutput input) : SV_Target {
    return picture.Sample(texture_sampler, input.uv) * input.color;
}
