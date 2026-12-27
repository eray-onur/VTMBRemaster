// OpenBL's lamp shadows (render/lamp_shadows.hpp; docs/RENDERING.md#lamp-shadows):
// what casts them, drawn into a lamp's depth map as the lamp sees it. Only
// the depth is read; the colour is unused.

struct PushConstants {
    float4x4 mvp; // The lamp's view and projection times the caster's model matrix.
    // Cut-outs alone (LampShadows::Constants). x: what the texture's alpha
    // is multiplied by to give the share of a pixel the material covers;
    // y: nothing nearer the lamp than this along its view is drawn; z and
    // w: how far the caster is moved away from the lamp along the lamp's
    // rays, z units and w of its distance.
    float4 cut;
    float4 transform_u; // The material's texture transform: u' = x u + y v + z.
    float4 transform_v;
    float4 lamp; // The lamp, in the caster's own space.
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

struct VSInput {
    [[vk::location(0)]] float3 position : POSITION;
};

float4 vs_main(VSInput input) : SV_Position {
    return mul(pc.mvp, float4(input.position, 1.0));
}

float4 ps_main() : SV_Target {
    return float4(1.0, 1.0, 1.0, 1.0);
}

// A cut-out caster (a fence, a railing, a grate, a tree's leaves): drawn
// where its texture covers it. PropRenderer's and WorldRenderer's vertices
// both hold the texture coordinate at 12 bytes.
struct CutInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
};

struct CutOutput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float depth : TEXCOORD1; // Along the lamp's view.
};

CutOutput vs_cutout(CutInput input) {
    CutOutput output;
    // Moved back along the lamp's ray, which leaves its shadow where it
    // falls: a face that casts is drawn by the world too, and what lies on
    // it (a poster on a fence) must not find it in front of itself.
    const float3 from_lamp = input.position - pc.lamp.xyz;
    const float away = max(length(from_lamp), 1e-3);
    const float3 position = pc.lamp.xyz + from_lamp * ((away + pc.cut.z + pc.cut.w * away) / away);
    output.position = mul(pc.mvp, float4(position, 1.0));
    output.uv = float2(dot(pc.transform_u.xyz, float3(input.uv, 1.0)), dot(pc.transform_v.xyz, float3(input.uv, 1.0)));
    output.depth = output.position.w;
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D base_texture;

// The share of the texel the material covers there (its alpha, read
// through the texture's mips, so a mesh too fine for the map comes to its
// average) decides how many of each 3 x 3 texels of the map hold it: the
// texel is kept where the share passes its place's threshold. The world's
// shader reads the map over whole 3 x 3 blocks (lamp_blocked's filter is
// the mean of four of them), each of which holds every threshold once, so
// what it finds is the share itself, in ninths, with no pattern left.
float4 ps_cutout(CutOutput input) : SV_Target {
    static const float kThresholds[9] = {0.5 / 9.0, 7.5 / 9.0, 3.5 / 9.0,
                                         6.5 / 9.0, 5.5 / 9.0, 2.5 / 9.0,
                                         4.5 / 9.0, 1.5 / 9.0, 8.5 / 9.0};
    const float cover = saturate(base_texture.Sample(texture_sampler, input.uv).a * pc.cut.x);
    const uint2 at = (uint2)input.position.xy % 3;
    clip(min(cover - kThresholds[at.y * 3 + at.x], input.depth - pc.cut.y));
    return float4(1.0, 1.0, 1.0, 1.0);
}
