// The original's ScreenFeedback overlays (CViewRender::ScreenFeedbackOverlay
// in client.dll: Celerity's effects/motion_blur): the frame just drawn, with
// the last frame shown over it, zoomed in by `inset` at each edge, at
// `alpha`; Obfuscate's (effects/Obfuscate_overlay) blurs it by `blur` of the
// screen and shows it through its $masktexture: the last frame times the
// mask's colour, at `alpha` times the mask's alpha (OpenBL's reading of the
// original's ScreenFeedback shader). Drawn back each frame, the trails build
// up. Alpha 0 copies the frame.

struct PushConstants {
    float inset;
    float alpha;
    float blur; // Radius of the last frame's blur, a fraction of the screen; 0: none.
    float pad;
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
[[vk::binding(1, 0)]] Texture2D frame;
[[vk::binding(2, 0)]] Texture2D previous;
[[vk::binding(3, 0)]] Texture2D mask; // White without one.

float4 ps_main(VSOutput input) : SV_Target {
    const float3 now = frame.Sample(texture_sampler, input.uv).rgb;
    const float2 zoomed = pc.inset + input.uv * (1.0 - 2.0 * pc.inset);
    float3 before = previous.Sample(texture_sampler, zoomed).rgb;
    if (pc.blur > 0.0) {
        before = (before + previous.Sample(texture_sampler, zoomed + float2(pc.blur, 0)).rgb +
                  previous.Sample(texture_sampler, zoomed - float2(pc.blur, 0)).rgb +
                  previous.Sample(texture_sampler, zoomed + float2(0, pc.blur)).rgb +
                  previous.Sample(texture_sampler, zoomed - float2(0, pc.blur)).rgb) / 5.0;
    }
    const float4 m = mask.Sample(texture_sampler, input.uv);
    return float4(lerp(now, before * m.rgb, pc.alpha * m.a), 1.0);
}
