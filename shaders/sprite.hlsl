// Sprites (env_sprite): one textured quad each, its axes built on the CPU from
// the material's orientation mode. Drawn with premultiplied blending, so one
// pipeline covers additive sprites (colour added, nothing masked) and
// alpha-blended ones (colour times alpha, background masked by alpha).

#include "color.hlsli"

struct PushConstants {
    float4x4 view_projection;
    float4 center; // World position of the sprite's origin point; w: 1 = additive, 0 = alpha-blended.
    float4 right;  // Full width along the quad, world units; w: the origin's u in the texture.
    float4 up;     // Full height (world up of the picture); w: the origin's v.
    float4 color;  // rgb: render colour (encoded 0-1); a: brightness or opacity (renderamt / 255, faded).
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

// The fog (2 elements; see color.hlsli).
[[vk::binding(0, 1)]] StructuredBuffer<float4> fog_data;

struct VSInput {
    [[vk::location(0)]] float3 corner : POSITION; // x, y in 0..1 (u, v of the picture).
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float2 depth_z : TEXCOORD1; // View depth, world z (for fog).
};

VSOutput vs_main(VSInput input) {
    const float2 uv = input.corner.xy;
    const float3 world = pc.center.xyz + pc.right.xyz * (uv.x - pc.right.w) - pc.up.xyz * (uv.y - pc.up.w);
    VSOutput output;
    output.position = mul(pc.view_projection, float4(world, 1.0));
    output.uv = uv;
    output.depth_z = float2(output.position.w, world.z);
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D sprite;

float4 ps_main(VSOutput input) : SV_Target {
    const float4 t = sprite.Sample(texture_sampler, input.uv);
    const float fog = fog_amount(input.depth_z.x, input.depth_z.y, fog_data[0], fog_data[1]);
    const float a = t.a * pc.color.a;
    const float3 colour = t.rgb * pc.color.rgb;
    if (pc.center.w > 0.5) {
        // Additive (SRC_ALPHA, ONE in the original): fades out in fog.
        return float4(colour * a * (1.0 - fog), 0.0);
    }
    // Alpha-blended: towards the fog colour.
    return float4(fogged(colour, fog_data[0], fog) * a, a);
}

// OpenBL's soft edge (docs/RENDERING.md#soft-particles): a sprite that adds
// light (a glow, a beam) fades out over the last stretch before what stands
// behind it, where the original cuts it in a line along the wall or floor it
// passes through. The stretch is a quarter of its larger side, 32 units at
// most, and no longer than the room there is behind the sprite itself: the
// least distance from it to what is seen behind its middle and behind four
// points a quarter of its size from there. So a glow close before its wall is
// not dimmed, and one with nothing seen behind it at any of the five (each
// covered by something nearer) is left as it was. Nor does it fade against
// its own fixture: a glow sits on its lamp, and the bulb, globe or wick just
// behind its middle would get a dark rim. Within 8 units of the sprite's
// origin, measured across the picture, nothing fades, and the fade is whole
// from 16 (the original allows a fixture 12 to 16 units: its glow proxy's
// pull toward the eye).

struct SoftOutput {
    VSOutput base;
    // The depth buffer's value at view distance z is x + y / z.
    [[vk::location(2)]] nointerpolation float3 soft : TEXCOORD2; // x, y; the longest stretch.
    // The five points: where on the screen (0..1; outside: none) and how far.
    [[vk::location(3)]] nointerpolation float3 points[5] : TEXCOORD3;
};

SoftOutput vs_soft(VSInput input) {
    SoftOutput output;
    output.base = vs_main(input);
    // Read back from the matrix: its z row is its w row times x, plus y in
    // the last column (a plain perspective, not clipped at a water surface).
    const float4 z = pc.view_projection[2], w = pc.view_projection[3];
    const float x = dot(z.xyz, w.xyz) / dot(w.xyz, w.xyz);
    output.soft = float3(x, z.w - x * w.w, min(0.25 * max(length(pc.right.xyz), length(pc.up.xyz)), 32.0));
    const float2 offsets[5] = {float2(0, 0), float2(0.25, 0), float2(-0.25, 0), float2(0, 0.25), float2(0, -0.25)};
    for (uint i = 0; i < 5; ++i) {
        const float3 world = pc.center.xyz + pc.right.xyz * offsets[i].x + pc.up.xyz * offsets[i].y;
        const float4 clip = mul(pc.view_projection, float4(world, 1.0));
        output.points[i] = clip.w > 0.0 ? float3(clip.xy / clip.w * 0.5 + 0.5, clip.w) : float3(-1.0, -1.0, 0.0);
    }
    return output;
}

[[vk::binding(2, 0)]] Texture2D<float> depth_texture; // Of what is opaque, as drawn before the translucent pass.

float4 ps_soft(SoftOutput input) : SV_Target {
    const float4 colour = ps_main(input.base);
    if (pc.center.w < 0.5) {
        return colour; // A picture, not light: it ends where it meets the wall.
    }
    uint width, height;
    depth_texture.GetDimensions(width, height);
    float room = 1e30;
    for (uint i = 0; i < 5; ++i) {
        const float3 p = input.points[i];
        if (all(p.xy >= 0.0) && all(p.xy < 1.0)) {
            const float depth = depth_texture.Load(int3(p.xy * float2(width, height), 0));
            const float behind = input.soft.y / max(depth - input.soft.x, 1e-7) - p.z;
            if (behind > 0.0) {
                room = min(room, behind);
            }
        }
    }
    if (room > 1e29) {
        return colour;
    }
    const float depth = depth_texture.Load(int3(input.base.position.xy, 0));
    const float behind = input.soft.y / max(depth - input.soft.x, 1e-7) - input.base.depth_z.x;
    const float near = saturate(behind / max(min(input.soft.z, room), 1e-3));
    // How far across the picture from the sprite's origin, in world units.
    const float2 from_origin = float2(input.base.uv.x - pc.right.w, input.base.uv.y - pc.up.w);
    const float across = length(pc.right.xyz * from_origin.x - pc.up.xyz * from_origin.y);
    // Eased at both ends.
    return colour * lerp(1.0, near * near * (3.0 - 2.0 * near), smoothstep(8.0, 16.0, across));
}
