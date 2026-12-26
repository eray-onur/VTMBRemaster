// The options' Gamma, as the original's hardware gamma ramp: every encoded
// value of the finished frame (HUD and menus too) raised to an exponent
// (shaderapidx9.dll 0x2a023260: (i / 255) ^ (monitor gamma / 2.2);
// docs/UI.md#options). Drawn by the RHI as the frame's last pass, from a copy
// of the frame, with a triangle covering the screen.
//
// OpenBL's Smooth Gradients (docs/RENDERING.md#smooth-gradients;
// rhi::Device::show_output_view): the frame's values are the window's 256
// levels already, and the exponent spreads the dark ones apart (at the
// options' brightest Gamma the first step up from black comes out 7 levels
// high), so the view's bands grow. With `dither`, `view` holds the view
// finer than those levels, as it was put under the HUD: where the frame
// still holds the view's level, nothing was drawn over it, and the pixel is
// worked out from the finer value and brought to the window's levels
// through the noise (output.hlsli); the HUD and the menus go as before.

#include "output.hlsli"

struct PushConstants {
    float exponent;
    float dither; // The noise's amount where the frame is the view; 0: no view given.
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

VSOutput vs_main(uint id : SV_VertexID) {
    const float2 p = float2((id << 1) & 2, id & 2); // (0, 0), (2, 0), (0, 2).
    VSOutput output;
    output.position = float4(p * 2.0 - 1.0, 0.0, 1.0);
    output.uv = p;
    return output;
}

[[vk::binding(0, 0)]] SamplerState frame_sampler;
[[vk::binding(1, 0)]] Texture2D frame; // The frame as drawn: encoded values.
[[vk::binding(2, 0)]] Texture2D view;  // The view under it, finer (a float target); the frame again without one.

// How far a level of the frame lies from the finer value it was rounded
// from, at most: half a level, and what a 16-bit float loses of the value.
static const float kSameLevel = 0.6 / 255.0;

float4 ps_main(VSOutput input) : SV_Target {
    const float4 c = frame.SampleLevel(frame_sampler, input.uv, 0);
    float3 shown = pow(saturate(c.rgb), pc.exponent);
    if (pc.dither > 0.0) {
        const float3 fine = saturate(view.SampleLevel(frame_sampler, input.uv, 0).rgb);
        const float3 off = abs(fine - c.rgb);
        if (max(off.r, max(off.g, off.b)) <= kSameLevel) {
            shown = dithered(pow(fine, pc.exponent), input.position.xy, pc.dither);
        }
    }
    return float4(shown, c.a);
}
