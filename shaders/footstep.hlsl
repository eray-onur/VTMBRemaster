// Wet footprints and the splashes of feet (render/footstep_renderer.hpp;
// docs/RENDERING.md#wet-footsteps): quads with shapes drawn here, alpha
// blended, fogged. Shader data: the fog (2 float4; see color.hlsli), then
// per quad 4 float4: its middle and shape (0 a print, 1 a ring, 2 a drop),
// half its right edge, half its up edge, its colour and opacity.

#include "color.hlsli"

struct PushConstants {
    float4x4 view_projection;
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

[[vk::binding(0, 1)]] StructuredBuffer<float4> quads;

struct VSInput {
    [[vk::location(0)]] float3 corner : POSITION; // x along right, y along up (-1 or 1); z = its slot.
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float4 color : COLOR0;
    [[vk::location(2)]] float2 depth_z : TEXCOORD1; // View depth, world z (for fog).
    [[vk::location(3)]] nointerpolation float2 shape_seed : TEXCOORD2;
};

VSOutput vs_main(VSInput input) {
    const uint i = 2 + (uint)input.corner.z * 4;
    const float3 world = quads[i].xyz + quads[i + 1].xyz * input.corner.x + quads[i + 2].xyz * input.corner.y;
    VSOutput output;
    output.position = mul(pc.view_projection, float4(world, 1.0));
    output.uv = input.corner.xy;
    output.color = quads[i + 3];
    output.depth_z = float2(output.position.w, world.z);
    output.shape_seed = float2(quads[i].w, frac(dot(quads[i].xy, float2(0.137, 0.271))) * 64.0);
    return output;
}

float hash(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }

float noise(float2 p) {
    const float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(hash(i), hash(i + float2(1, 0)), f.x), lerp(hash(i + float2(0, 1)), hash(i + float2(1, 1)), f.x), f.y);
}

// Inside an ellipse: above 0, its middle 1.
float inside(float2 p, float2 centre, float2 radius) { return 1.0 - length((p - centre) / radius); }

// A sole and a heel, the toes up, the big toe's side to the left, with a
// patchy, uneven edge.
float print_shape(float2 p, float seed) {
    const float sole = inside(p, float2(-0.08, 0.36), float2(0.82, 0.6));
    const float waist = inside(p, float2(0.16, -0.18), float2(0.4, 0.5)) * 0.8;
    const float heel = inside(p, float2(0.04, -0.68), float2(0.6, 0.29));
    const float n = noise(p * float2(3.0, 7.0) + seed);
    const float edge = max(max(sole, waist), heel) + (n - 0.5) * 0.22;
    const float patches = 0.72 + 0.28 * noise(p * float2(5.0, 12.0) + seed + 9.0);
    return smoothstep(0.02, 0.16, edge) * patches;
}

float4 ps_main(VSOutput input) : SV_Target {
    const float fog = fog_amount(input.depth_z.x, input.depth_z.y, quads[0], quads[1]);
    float shape;
    if (input.shape_seed.x < 0.5) {
        // The ground darkened: the fog over it stays as it is.
        shape = print_shape(input.uv, input.shape_seed.y);
        return float4(0.0, 0.0, 0.0, input.color.a * shape * (1.0 - fog));
    }
    const float r = length(input.uv);
    if (input.shape_seed.x < 1.5) {
        // Two crests, the outer one brighter, broken round the ring.
        const float outer = saturate(1.0 - abs(r - 0.88) / 0.1);
        const float inner = saturate(1.0 - abs(r - 0.58) / 0.1) * 0.45;
        const float2 way = input.uv / max(r, 1e-3);
        shape = (outer * outer + inner * inner) * (0.45 + 0.55 * noise(way * 2.5 + input.shape_seed.y));
    } else {
        shape = saturate(1.0 - r);
        shape = shape * (2.0 - shape);
    }
    return float4(fogged(input.color.rgb, quads[0], fog), input.color.a * shape);
}
