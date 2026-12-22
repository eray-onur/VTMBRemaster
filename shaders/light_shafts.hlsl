// OpenBL's light shafts (render/light_shafts.hpp; docs/RENDERING.md#light-shafts):
// screen-space god rays. ps_march: at half the view's size, each pixel
// steps along the line to each lamp's place on the screen, summing the glow
// round the lamp where the scene is no nearer than it. ps_blur: that
// blurred across or down. ps_composite: that added over the view.

#include "color.hlsli"

struct PushConstants {
    float2 depth_to_z; // The projection's [2][2] and [3][2]: view distance = y / (depth + x).
    float2 size;       // The full view's size in pixels.
    float count;       // Lamps.
    float strength;
    float way;         // ps_blur's: 0 across, 1 down.
    float pad;
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

// Two rows a lamp: its place on the screen (uv), its view distance and its
// glow's radius in full-size pixels; its colour and how far its rays reach
// in full-size pixels.
[[vk::binding(0, 1)]] StructuredBuffer<float4> data;

[[vk::binding(0, 0)]] SamplerState linear_sampler;
[[vk::binding(1, 0)]] Texture2D<float> depth_texture;
[[vk::binding(2, 0)]] Texture2D shafts_texture; // ps_blur's and ps_composite's: the rays so far.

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
    output.uv = input.corner;
    return output;
}

static const uint kSteps = 32;
static const float kBehind = 24.0; // LightShafts::kBehind.

// The view distance drawn at uv (the sky: far).
float distance_at(float2 uv) {
    const int2 p = clamp(int2(uv * pc.size), int2(0, 0), int2(pc.size) - 1);
    const float depth = depth_texture.Load(int3(p, 0));
    return depth >= 0.999999 ? 1e9 : pc.depth_to_z.y / (depth + pc.depth_to_z.x);
}

float4 ps_march(VSOutput input) : SV_Target {
    const float2 uv = input.uv;
    // Interleaved gradient noise (Jimenez 2014): each pixel's steps start
    // at a different fraction, so the blur hides the banding. Fixed per
    // pixel: nothing in it changes from frame to frame.
    const float2 p = input.position.xy;
    const float jitter = frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
    float3 sum = 0.0;
    const uint count = (uint)pc.count;
    for (uint i = 0; i < count; ++i) {
        const float4 a = data[i * 2], b = data[i * 2 + 1];
        const float2 light = a.xy;
        const float radius = a.w;
        const float2 to_light = (light - uv) * pc.size; // Full-size pixels.
        const float d = length(to_light);
        const float reach = b.w;
        if (d >= reach) {
            continue;
        }
        // The glow round the lamp along the line to it, where nothing
        // nearer stands in front: the steps spread over the line's last
        // four glow radii (past them the glow is gone).
        const float span = min(d, 4.0 * radius);
        float seen = 0.0;
        for (uint k = 0; k < kSteps; ++k) {
            const float t = (float(k) + jitter) / float(kSteps);
            const float2 q = light + (uv - light) * (span / max(d, 0.001)) * t;
            const float2 off = (q - light) * pc.size;
            const float g = exp(-dot(off, off) / (radius * radius));
            if (g > 0.01 && distance_at(q) > a.z - kBehind) {
                seen += g;
            }
        }
        // How much of the glow's width shows along this line (1: all), so
        // a ray keeps its brightness along its length but for the fall-off.
        const float step = span / float(kSteps);
        float coverage = saturate(seen * step / (1.77 * radius));
        coverage *= coverage; // Gaps darker: streaks, not a halo.
        const float core = exp(-d * d / (radius * radius));
        if (distance_at(uv) > a.z - kBehind) {
            coverage = max(coverage, core);
        }
        const float fall = 1.0 - d / reach;
        sum += b.rgb * coverage * fall * fall;
    }
    // Rolled off so it never goes white, and encoded, as the view is.
    return float4(pow(1.0 - exp(-sum * pc.strength), 1.0 / 2.2), 1.0);
}

float4 ps_blur(VSOutput input) : SV_Target {
    static const float kWeights[5] = {0.2270, 0.1945, 0.1216, 0.0541, 0.0162};
    uint hw, hh;
    shafts_texture.GetDimensions(hw, hh);
    const int2 p = int2(input.position.xy);
    const int2 step = pc.way > 0.5 ? int2(0, 1) : int2(1, 0);
    float3 sum = shafts_texture.Load(int3(p, 0)).rgb * kWeights[0];
    [unroll] for (int i = 1; i < 5; ++i) {
        [unroll] for (int s = -1; s <= 1; s += 2) {
            const int2 q = clamp(p + step * (i * s), int2(0, 0), int2(hw - 1, hh - 1));
            sum += shafts_texture.Load(int3(q, 0)).rgb * kWeights[i];
        }
    }
    return float4(sum, 1.0);
}

float4 ps_composite(VSOutput input) : SV_Target {
    return float4(shafts_texture.SampleLevel(linear_sampler, input.uv, 0).rgb, 1.0);
}
