// The original's ScreenFeedback overlays (CViewRender::ScreenFeedbackOverlay
// in client.dll: Celerity's effects/motion_blur): the frame just drawn, with
// the last frame shown over it, zoomed in by `inset` at each edge, at
// `alpha`; Obfuscate's (effects/Obfuscate_overlay) blurs it by `blur` of the
// screen and shows it through its $masktexture: the last frame times the
// mask's colour, at `alpha` times the mask's alpha (OpenBL's reading of the
// original's ScreenFeedback shader). Drawn back each frame, the trails build
// up. Alpha 0 copies the frame. `red`: the frame through the RedVision
// shader's colours (redvision_ps20, CViewRender::DrawRedVision; drawn over
// the frame with its alpha 1, so in its place). `tone`: the frame is a float
// view, tone mapped as it is shown, with `glow` of the bloom's glow (passed
// as `previous`, unused then) added before the curve (OpenBL's:
// docs/RENDERING.md#tone-mapping). `dither`: shown on the window through the
// noise of OpenBL's Smooth Gradients (docs/RENDERING.md#smooth-gradients,
// output.hlsli), as render::Bloom::present_scene shows a view.

#include "tone.hlsli"
#include "output.hlsli"

struct PushConstants {
    float inset;
    float alpha;
    float blur; // Radius of the last frame's blur, a fraction of the screen; 0: none.
    float red;
    float tone;
    float glow;
    float dither; // How much of the noise before the window's levels; 0: none.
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
    float3 c = lerp(now, before * m.rgb, pc.alpha * m.a);
    if (pc.tone > 0.0) {
        c = tone_map(c + previous.Sample(texture_sampler, input.uv).rgb * pc.glow);
    }
    if (pc.red > 0.0) {
        // redvision_ps20: s = c^2 (3 - 2c) for each channel (smoothstep);
        // red s (2 - r^3), green and blue s^2. Greys go red, black and
        // white stay.
        const float3 s = c * c * (3.0 - 2.0 * c);
        c = float3(s.r * (2.0 - c.r * c.r * c.r), s.g * s.g, s.b * s.b);
    }
    if (pc.dither > 0.0) {
        c = dithered(saturate(c), input.position.xy, pc.dither);
    }
    return float4(c, 1.0);
}
