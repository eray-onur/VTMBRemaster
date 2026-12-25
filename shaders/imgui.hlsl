// The mod editor's interface (Dear ImGui): triangles from per-draw shader
// data, a vertex 5 words (position in pixels, texture coordinates, colour).
// Colours stay gamma-encoded, as the game's own UI draws them.

struct PushConstants {
    float4 screen; // xy: 2 / width, 2 / height; zw: the draw data's origin.
    float4 look;   // x: what the picture's alpha does: 0 blends, 1 nothing, 2 is shown as grey.
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

[[vk::binding(0, 1)]] StructuredBuffer<uint> words;

struct VSInput {
    [[vk::location(0)]] float index : POSITION; // The vertex's number in this draw.
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float4 color : COLOR0;
};

VSOutput vs_main(VSInput input) {
    const uint i = (uint)input.index * 5;
    const float2 pixel = float2(asfloat(words[i]), asfloat(words[i + 1])) - pc.screen.zw;
    const uint c = words[i + 4];
    VSOutput output;
    output.position = float4(pixel * pc.screen.xy - 1.0, 0.0, 1.0);
    output.uv = float2(asfloat(words[i + 2]), asfloat(words[i + 3]));
    output.color = float4(c & 0xff, (c >> 8) & 0xff, (c >> 16) & 0xff, c >> 24) / 255.0;
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D picture;

float4 ps_main(VSOutput input) : SV_Target {
    float4 texel = picture.Sample(texture_sampler, input.uv);
    if (pc.look.x > 0.5) {
        texel = float4(pc.look.x > 1.5 ? texel.aaa : texel.rgb, 1.0);
    }
    return texel * input.color;
}
