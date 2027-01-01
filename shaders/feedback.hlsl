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
// `focus`: Auspex's focus, OpenBL's (docs/scripting/disciplines.md#auspex-focus):
// the frame alone, soft beyond that distance and sharp up to it; `mask` is
// the frame's depth then, `blur` the widest radius, of the screen's height.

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
    float focus;  // Sharp up to this view distance; 0: no focus.
    float2 depth_to_z; // The projection's [2][2] and [3][2]: view distance = y / (depth + x).
    float aspect; // The screen's width over its height.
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

// How far beyond the focus what a point shows lies, 0 to 1.
float beyond(float2 uv) {
    float w, h;
    mask.GetDimensions(w, h);
    const int2 p = clamp(int2(uv * float2(w, h)), int2(0, 0), int2(w, h) - 1);
    const float depth = mask.Load(int3(p, 0)).r;
    const float z = depth <= 0.000001 ? 1e9 : pc.depth_to_z.y / (depth + pc.depth_to_z.x);
    const float from = pc.focus + 48.0; // The target's own depth, and a step behind it.
    return smoothstep(0.0, 1.0, saturate((z - from) / (from * 0.75 + 200.0)));
}

// The frame, soft beyond the focus: a disc of 24 points, of which those of
// what is sharp are left out, so nothing near smears into what is behind it.
float3 focused(float2 uv) {
    const float3 now = frame.Sample(texture_sampler, uv).rgb;
    const float own = beyond(uv);
    if (own <= 0.0) {
        return now;
    }
    float3 sum = now * own;
    float total = own;
    for (int i = 0; i < 24; ++i) {
        const float r = sqrt((float(i) + 0.5) / 24.0) * pc.blur * own;
        const float a = float(i) * 2.39996323; // The golden angle.
        const float2 at = clamp(uv + float2(cos(a) / pc.aspect, sin(a)) * r, 0.0, 1.0);
        const float share = beyond(at);
        sum += frame.Sample(texture_sampler, at).rgb * share;
        total += share;
    }
    return sum / total;
}

float4 ps_main(VSOutput input) : SV_Target {
    if (pc.focus > 0.0) {
        return float4(focused(input.uv), 1.0);
    }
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
