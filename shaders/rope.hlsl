// Ropes and cables (keyframe_rope, move_rope): a strip along the rope's
// curve, turned to face the camera about the rope's direction. Cable
// materials multiply the base texture by the light at the rope's nodes
// (encoded, clamped to $minlight-$maxlight) and by the normal map's facing,
// as the original's cable shader does (docs/RENDERING.md#ropes-and-cables).

#include "color.hlsli"
#include "wind.hlsli"

struct PushConstants {
    float4x4 view_projection;
    float4 eye;     // xyz: camera position; w: time, for the wind.
    uint flags;
    float alpha_ref;
    float2 wind;    // wind.hlsli's; 0: none (OpenBL's).
    float2 viewport; // The target's size in pixels where thin ropes are widened (below); 0: nowhere.
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

// Thin ropes (OpenBL's; docs/RENDERING.md#thin-things). A strip narrower
// than a pixel falls between the samples of the pixels it crosses, so a far
// cable breaks into dashes that crawl as the camera moves. Drawn
// multisampled, a rope narrower on the screen than kLeastRopePixels is drawn
// that wide and covers its pixels by the share its own width is of that
// (alpha to coverage): a strip one pixel wide always takes one pixel's worth
// of samples across the pixels it lies on, so the line is unbroken and as
// faint as the rope is thin.
static const float kLeastRopePixels = 1.0;

static const uint kAlphaTest = 1;
static const uint kUnlit = 2;
static const uint kShake = 4; // rope_shake: eye.w is the time.
static const uint kLive = 8;  // A rope that moves: its nodes follow the fog's two elements.

// The fog (2 elements; see color.hlsli), then a moving rope's nodes.
[[vk::binding(0, 1)]] StructuredBuffer<float4> fog_data;

struct VSInput {
    [[vk::location(0)]] float3 position : POSITION; // On the rope's centre line.
    [[vk::location(1)]] float3 tangent : TANGENT;   // Along the rope.
    [[vk::location(2)]] float2 uv : TEXCOORD0;      // u: 0 or 1 across the rope; v: along it.
    [[vk::location(3)]] float3 light : COLOR0;      // Encoded light, already clamped.
    [[vk::location(4)]] float width : TEXCOORD1;
    [[vk::location(5)]] float swing : TEXCOORD2; // How far this point swings in a light wind, units.
    [[vk::location(6)]] float2 node : TEXCOORD3; // Its place in nodes along the rope, plus 16 for each rope before; the last node's.
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float3 light : COLOR0;
    [[vk::location(2)]] float2 depth_z : TEXCOORD1; // View depth, world z (for fog).
    [[vk::location(3)]] float cover : TEXCOORD2;    // The share of its strip a thin rope covers; 1 otherwise.
};

// How far a node is thrown (rope_shake 1): anew 25 times a second, kShakeReach
// units each way at most; the ends are held.
static const float kShakeReach = 7.0;
float3 node_shake(float node, float last, float time) {
    if (node >= last || fmod(node, 16.0) < 0.5) {
        return 0.0;
    }
    const float frame = floor(time * 25.0);
    const float3 a = frac(sin(float3(node, node + 0.37, node + 0.71) * 12.9898 + fmod(frame, 1024.0) * 7.233) * 43758.5453);
    const float3 b = frac(sin(float3(node, node + 0.37, node + 0.71) * 12.9898 + fmod(frame + 1.0, 1024.0) * 7.233) * 43758.5453);
    return (lerp(a, b, frac(time * 25.0)) * 2.0 - 1.0) * kShakeReach;
}

// A moving rope's node; past either end, the end link mirrored (as anim::rope_curve).
float3 live_node(int i, int last) {
    if (i < 0) {
        return 2.0 * fog_data[2].xyz - fog_data[3].xyz;
    }
    if (i > last) {
        return 2.0 * fog_data[2 + last].xyz - fog_data[1 + last].xyz;
    }
    return fog_data[2 + i].xyz;
}

VSOutput vs_main(VSInput input) {
    if (pc.flags & kLive) {
        // On the Catmull-Rom curve through its nodes as they are now.
        const int last = int(fmod(input.node.y, 16.0) + 0.5);
        const float along = fmod(input.node.x, 16.0);
        const int i = min(int(along), last - 1);
        const float s = along - float(i);
        const float3 p0 = live_node(i - 1, last), p1 = live_node(i, last), p2 = live_node(i + 1, last), p3 = live_node(i + 2, last);
        const float3 c1 = p2 - p0, c2 = 2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3, c3 = 3.0 * p1 - p0 - 3.0 * p2 + p3;
        input.position = 0.5 * (2.0 * p1 + c1 * s + c2 * s * s + c3 * s * s * s);
        const float3 along_it = c1 + 2.0 * c2 * s + 3.0 * c3 * s * s;
        input.tangent = dot(along_it, along_it) > 1e-8 ? along_it : p2 - p1 + float3(0, 0, 1e-3);
        input.swing = 0.0;
    }
    const float3 t = normalize(input.tangent);
    // Swung across itself, its ends held; a little up as it goes.
    const float2 push = wind_push(input.position.xy, float3(pc.wind, pc.eye.w)) * input.swing;
    const float2 across = push - t.xy * dot(push, t.xy);
    input.position += float3(across, dot(across, across) * 0.02);
    if (pc.flags & kShake) {
        const float node = floor(input.node.x);
        const float along = smoothstep(0.0, 1.0, input.node.x - node);
        input.position += lerp(node_shake(node, input.node.y, pc.eye.w), node_shake(node + 1.0, input.node.y, pc.eye.w), along);
    }
    float3 side = cross(t, pc.eye.xyz - input.position);
    if (dot(side, side) < 1e-6) { // Looking straight along the rope.
        side = cross(t, abs(t.z) < 0.9 ? float3(0, 0, 1) : float3(1, 0, 0));
    }
    side = normalize(side);
    float width = input.width;
    float cover = 1.0;
    if (pc.viewport.x > 0.0) {
        // How wide the strip is on the screen here, from its two edges.
        const float4 a = mul(pc.view_projection, float4(input.position - side * 0.5 * width, 1.0));
        const float4 b = mul(pc.view_projection, float4(input.position + side * 0.5 * width, 1.0));
        if (a.w > 1e-3 && b.w > 1e-3) {
            const float pixels = length((b.xy / b.w - a.xy / a.w) * pc.viewport * 0.5);
            if (pixels < kLeastRopePixels) {
                cover = pixels / kLeastRopePixels;
                width *= kLeastRopePixels / max(pixels, 1e-4);
            }
        }
    }
    const float3 world = input.position + side * (input.uv.x - 0.5) * width;
    VSOutput output;
    output.position = mul(pc.view_projection, float4(world, 1.0));
    output.uv = input.uv;
    output.light = input.light;
    output.depth_z = float2(output.position.w, world.z);
    output.cover = cover;
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D base_texture;
[[vk::binding(2, 0)]] Texture2D bumpmap; // Raw values; white without one.

float4 ps_colour(VSOutput input) {
    const float4 base = base_texture.Sample(texture_sampler, input.uv);
    if (pc.flags & kAlphaTest) {
        alpha_test(base.a, pc.alpha_ref, minified(base_texture, input.uv));
    }
    float3 color = to_linear(base.rgb);
    if (!(pc.flags & kUnlit)) {
        // The strip faces the camera, so the normal map's facing is its z.
        const float facing = saturate(bumpmap.Sample(texture_sampler, input.uv).b * 2.0 - 1.0);
        color *= pow(input.light * facing, 2.2); // Encoded light x facing, in linear terms.
    }
    const float fog = fog_amount(input.depth_z.x, input.depth_z.y, fog_data[0], fog_data[1]);
    return float4(fogged(to_gamma(color), fog_data[0], fog), 1.0);
}

float4 ps_main(VSOutput input) : SV_Target {
    const float4 colour = ps_colour(input);
    g_coverage *= input.cover; // A thin rope's share of its widened strip.
    return with_coverage(colour);
}
