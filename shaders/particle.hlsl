// Particles: quads built from per-particle shader data (kStride float4 per particle:
// position and width; height, roll, orientation and refract; additive colour and mask;
// velocity, or the surface normal of a collision decal, and what soft
// particles take: particle_soft.hlsl). Orientation 0 faces
// the camera, 1 stretches along the motion (movealign), 2 lies flat. Drawn with premultiplied blending, so a particle
// both adds light (colour) and darkens what is behind it (mask).

#include "color.hlsli"

struct PushConstants {
    float4x4 view_projection;
    float4 right; // Camera right, world space; w: fog start.
    float4 up;    // Camera up, world space; w: fog end.
    float4 eye;   // Camera position; w: water z (water fog).
    float4 fog;   // rgb: fog colour (encoded), a: mode (color.hlsli).
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

[[vk::binding(0, 1)]] StructuredBuffer<float4> particles;

static const uint kStride = 5;

struct VSInput {
    [[vk::location(0)]] float3 corner : POSITION; // x, y in -1..1; z = particle index in this draw.
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] nointerpolation float4 color : COLOR0; // rgb additive, a mask.
    [[vk::location(2)]] float2 depth_z : TEXCOORD1; // View depth, world z (for fog).
    // A refracting particle's: where a whole normal-map value along its
    // texture's u (xy) and v (zw) moves the lookup of the frame behind.
    [[vk::location(3)]] nointerpolation float4 bend : TEXCOORD2;
    [[vk::location(4)]] float3 clip : TEXCOORD3; // Clip x, y and w: where on the frame the pixel is.
};

VSOutput vs_main(VSInput input) {
    const uint i = (uint)input.corner.z * kStride;
    const float4 d0 = particles[i], d1 = particles[i + 1], d2 = particles[i + 2], d3 = particles[i + 3];
    const float3 center = d0.xyz;
    const float half_w = d0.w * 0.5, half_h = d1.x * 0.5;
    float3 world;
    float3 along_u, along_v; // The quad's texture axes in the world, unit.
    const float s = sin(radians(d1.y)), c = cos(radians(d1.y));
    // Width and height are the sprite's own (scaled, then rolled): a flame
    // turned upright by its rotation stretches upward by its width
    // (Dominate's trance flame: rotation 90, width 1 to 3, height 1 to -1).
    // Rolling first and scaling along the view's axes made it a wide blob.
    const float2 local = float2(input.corner.x * half_w, input.corner.y * half_h);
    const float2 r = float2(c * local.x - s * local.y, s * local.x + c * local.y);
    if (d1.z > 1.5) {
        // Flat on the surface the particle landed on, rolled about its normal.
        const float3 n = normalize(d3.xyz);
        const float3 t = normalize(cross(n, abs(n.z) < 0.9 ? float3(0, 0, 1) : float3(1, 0, 0)));
        const float3 b = cross(n, t);
        world = center + t * r.x + b * r.y;
        along_u = t * c + b * s;
        along_v = t * s - b * c;
    } else if (d1.z > 0.5 && dot(d3.xyz, d3.xyz) > 1e-6) {
        // movealign: the quad's height runs along the motion, its width
        // across the view, the texture's bottom leading (the airplane
        // sprite's nose is at its bottom; top first, the planes flew tail
        // first).
        const float3 axis = normalize(d3.xyz);
        float3 side = cross(axis, normalize(pc.eye.xyz - center));
        side = dot(side, side) > 1e-8 ? normalize(side) : pc.right.xyz;
        world = center + side * (input.corner.x * half_w) - axis * (input.corner.y * half_h);
        along_u = side;
        along_v = axis;
    } else {
        world = center + pc.right.xyz * r.x + pc.up.xyz * r.y;
        along_u = pc.right.xyz * c + pc.up.xyz * s;
        along_v = pc.right.xyz * s - pc.up.xyz * c;
    }
    VSOutput output;
    output.position = mul(pc.view_projection, float4(world, 1.0));
    // The engine's RefractParticle vertex shader (shaders/vsh/refractparticle.vcs):
    // the tangent and binormal through the view-projection, over w, times
    // the particle's refract; used as an offset in the frame's own size.
    output.clip = output.position.xyw;
    const float amount = d1.w / max(output.position.w, 1e-3);
    output.bend = float4(mul(pc.view_projection, float4(along_u, 0.0)).xy, mul(pc.view_projection, float4(along_v, 0.0)).xy) * amount;
    output.uv = float2(input.corner.x * 0.5 + 0.5, 0.5 - input.corner.y * 0.5);
    output.color = d2;
    output.depth_z = float2(output.position.w, world.z);
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D sprite;

float4 ps_main(VSOutput input) : SV_Target {
    const float4 t = sprite.Sample(texture_sampler, input.uv);
    // The sprite's colour (already dark where it is transparent) adds light,
    // scaled on encoded values as in the original; its alpha only drives the
    // masking of the background (particles/000_template.txt).
    // In fog the added light fades out and the masking turns towards the fog colour.
    const float fog = fog_amount(input.depth_z.x, input.depth_z.y, pc.fog, float4(pc.right.w, pc.up.w, pc.eye.w, pc.eye.z));
    const float mask = t.a * input.color.a;
    const float3 added = t.rgb * input.color.rgb * (1.0 - fog);
    return float4(added + pc.fog.rgb * mask * fog, mask);
}
