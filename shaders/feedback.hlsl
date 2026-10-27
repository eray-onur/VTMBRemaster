// The original's ScreenFeedback overlays (CViewRender::ScreenFeedbackOverlay
// in client.dll: Celerity's effects/motion_blur): the frame just drawn, with
// the last frame shown over it, zoomed in by `inset` at each edge, at
// `alpha`. Drawn back each frame, the trails build up. Alpha 0 copies the
// frame.

struct PushConstants {
    float inset;
    float alpha;
    float2 pad;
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

float4 ps_main(VSOutput input) : SV_Target {
    const float3 now = frame.Sample(texture_sampler, input.uv).rgb;
    const float2 zoomed = pc.inset + input.uv * (1.0 - 2.0 * pc.inset);
    const float3 before = previous.Sample(texture_sampler, zoomed).rgb;
    return float4(lerp(now, before, pc.alpha), 1.0);
}
