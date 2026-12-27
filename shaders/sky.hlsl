// OpenBL's: a face of the 2D sky from its repaired picture
// (render/sky_repair.hpp, docs/RENDERING.md#the-sky), read through a cubic
// B-spline over the 4 x 4 texels round the pixel where the original reads 2 x 2
// bilinearly: a sky texel is 5 to 10 pixels wide on the screen, and the
// bilinear filter's creases between texels show in its slow shades. The
// picture has a ring of two texels round it from the faces there, so the
// filter crosses from one face to the next without a seam. Encoded colour in
// and out, as the plain sky's (textured.hlsl).
//
// Lightning (Sky Flashes): the flash's light is added here, to each place in
// the sky by its own brightness against the sky's mean (render::
// sky_flash_share), so the clouds light up and the dark between them stays
// dark, where the flat flash (rain.hlsl, ps_flash) lifts the whole view.

struct PushConstants {
    float4x4 mvp;
    // x: the picture's texels a side without its ring; y: the ring's width;
    // z, w: a flash's share of a place is its brightness times z, plus w.
    float4 face;
    float4 flash; // rgb: the flash's light now; w: the most a place takes of it.
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

struct VSInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

VSOutput vs_main(VSInput input) {
    VSOutput output;
    output.position = mul(pc.mvp, float4(input.position, 1.0));
    output.uv = input.uv;
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D base_texture;

float4 ps_main(VSOutput input) : SV_Target {
    const float size = pc.face.x, ring = pc.face.y;
    const float whole = size + 2.0 * ring;
    // The pixel's place in the ringed picture, a texel's middle at a whole number.
    const float2 at = input.uv * size + ring - 0.5;
    const float2 base = floor(at);
    const float2 f = at - base;
    const float2 g = 1.0 - f;
    const float2 w0 = g * g * g / 6.0;
    const float2 w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0;
    const float2 w3 = f * f * f / 6.0;
    const float2 w2 = 1.0 - w0 - w1 - w3;
    // Four reads placed between texels, so that the bilinear filter does the rest.
    const float2 low = w0 + w1, high = w2 + w3;
    const float2 at_low = (base - 1.0 + w1 / low + 0.5) / whole;
    const float2 at_high = (base + 1.0 + w3 / high + 0.5) / whole;
    float3 c = base_texture.SampleLevel(texture_sampler, at_low, 0).rgb * (low.x * low.y);
    c += base_texture.SampleLevel(texture_sampler, float2(at_high.x, at_low.y), 0).rgb * (high.x * low.y);
    c += base_texture.SampleLevel(texture_sampler, float2(at_low.x, at_high.y), 0).rgb * (low.x * high.y);
    c += base_texture.SampleLevel(texture_sampler, at_high, 0).rgb * (high.x * high.y);
    const float light = dot(c, float3(0.299, 0.587, 0.114));
    c += pc.flash.rgb * min(light * pc.face.z + pc.face.w, pc.flash.w);
    return float4(c, 1.0);
}
