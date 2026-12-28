// OpenBL's bloom (docs/RENDERING.md#bloom): the view's bright parts (neon,
// lamps, sprites' glows), blurred over a chain of smaller targets by the
// dual filter (four taps and the middle going down, eight going up), added
// over the view. Colours stay encoded as the frame holds them.

// The most a pixel's brightest channel gives the glow past the threshold:
// a float view (tone mapping) holds lights far past white, whose glow would
// otherwise swamp the view; an 8-bit one gives at most 1 - threshold.
static const float kBloomCap = 0.6;

struct PushConstants {
    float2 texel;    // One texel of the texture read, in its uv.
    float threshold; // Mode 0: where the soft knee starts (the brightest channel, 0..1).
    float strength;  // Mode 4: how much of the glow is added; 5: how far the view has come;
                     // 0: how much is held back of what only gives back light (color.hlsli's gives_back).
    uint mode;       // 0 bright parts, 1 down, 2 up, 3 copy, 4 glow, 5 the feeding view.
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
[[vk::binding(1, 0)]] Texture2D source;

float3 at(float2 uv) { return source.Sample(texture_sampler, uv).rgb; }

float4 ps_main(VSOutput input) : SV_Target {
    const float2 uv = input.uv;
    const float2 t = pc.texel;
    if (pc.mode == 0) {
        // Half size: a 4 x 4 box of the frame through four bilinear taps,
        // only what its brightest channel has past the threshold (the
        // colour kept), so a light-coloured surface adds little and only
        // what is near white glows.
        const float4 c = (source.Sample(texture_sampler, uv + float2(-t.x, -t.y)) +
                          source.Sample(texture_sampler, uv + float2(t.x, -t.y)) +
                          source.Sample(texture_sampler, uv + float2(-t.x, t.y)) +
                          source.Sample(texture_sampler, uv + float2(t.x, t.y))) * 0.25;
        const float m = max(c.r, max(c.g, c.b));
        const float held = max(c.a - 1.0, 0.0) * pc.strength;
        return float4(c.rgb * (max(clamp(m - pc.threshold, 0.0, kBloomCap) - held, 0.0) / max(m, 1e-4)), 1.0);
    }
    if (pc.mode == 1) {
        // Down (half size): the middle and four diagonal half texels.
        const float3 c = at(uv) * 4.0 + at(uv + float2(-t.x, -t.y)) + at(uv + float2(t.x, -t.y)) +
                         at(uv + float2(-t.x, t.y)) + at(uv + float2(t.x, t.y));
        return float4(c / 8.0, 1.0);
    }
    if (pc.mode == 2) {
        // Up (twice the size), added to what the larger target holds.
        const float3 c = at(uv + float2(-2.0 * t.x, 0)) + at(uv + float2(2.0 * t.x, 0)) + at(uv + float2(0, -2.0 * t.y)) +
                         at(uv + float2(0, 2.0 * t.y)) +
                         (at(uv + float2(-t.x, -t.y)) + at(uv + float2(t.x, -t.y)) + at(uv + float2(-t.x, t.y)) +
                          at(uv + float2(t.x, t.y))) * 2.0;
        return float4(c / 12.0, 1.0);
    }
    if (pc.mode == 3) {
        // The texture as it is. Not the bloom's own: realistic glass's copy
        // of the view (render/glass_scene.cpp) is made with this shader, by
        // this mode and by mode 1. Taken out on 2026-12-27 as unused, it left
        // that copy black, and every pane that reads it with nothing behind it.
        return float4(at(uv), 1.0);
    }
    if (pc.mode == 5) {
        // A view over the window (a premultiplied pipeline), `strength` of
        // it there: the window darkened by that much, then the view blended
        // over it by as much again.
        const float left = 1.0 - pc.strength;
        return float4(at(uv) * pc.strength, 1.0 - left * left);
    }
    // The glow over the window (an additive pipeline).
    return float4(at(uv) * pc.strength, 1.0);
}
