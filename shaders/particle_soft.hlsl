#include "particle.hlsl"

// Soft particles (OpenBL's; docs/RENDERING.md#soft-particles): a particle
// fades out over the last stretch before what stands behind it, so that
// smoke and steam sink into a wall or floor instead of ending on it in a
// line. d3.w is how long that stretch is, in units (0: none). Water is not in
// the depth: d4.x is the height of the water under the particle.
//
// A bank of haze about the player (d3.w negative; docs/RENDERING.md#haze) is
// weighed as a fog is, by how far away what stands behind it is, whether
// the picture itself stands before or behind that: -d3.w is the distance
// that takes 63 parts of it in a hundred. d4.y is how much so: 1 with the player
// outdoors, 0 indoors, where it is a picture like any other.

struct SoftOutput {
    VSOutput base;
    // The depth buffer's value at view distance z is x + y / z.
    [[vk::location(5)]] nointerpolation float4 soft : TEXCOORD4; // x, y; the stretch; the water's height (haze: d4.y).
};

SoftOutput vs_soft(VSInput input) {
    SoftOutput output;
    output.base = vs_main(input);
    // Read back from the matrix: its z row is its w row times x, plus y in
    // the last column (a plain perspective, not clipped at a water surface).
    const float4 z = pc.view_projection[2], w = pc.view_projection[3];
    const float x = dot(z.xyz, w.xyz) / dot(w.xyz, w.xyz);
    const uint i = (uint)input.corner.z * kStride;
    output.soft = float4(x, z.w - x * w.w, particles[i + 3].w, particles[i + 4].x);
    if (output.soft.z < 0.0) {
        output.soft.w = particles[i + 4].y;
        output.base.position.z = output.base.position.w * 0.999; // Before all: ps_soft looks at the depth.
    }
    return output;
}

[[vk::binding(2, 0)]] Texture2D<float> depth_texture; // Of what is opaque, as drawn before the translucent pass.

float4 ps_soft(SoftOutput input) : SV_Target {
    const float4 colour = ps_main(input.base);
    if (input.soft.z == 0.0) {
        return colour;
    }
    const float depth = depth_texture.Load(int3(input.base.position.xy, 0));
    const float behind = input.soft.y / max(depth - input.soft.x, 1e-7);
    if (input.soft.z < 0.0) {
        const float reach = -input.soft.z;
        const float picture = saturate((behind - input.base.depth_z.x) / (0.375 * reach));
        return colour * lerp(picture * picture * (3.0 - 2.0 * picture), 1.0 - exp(-behind / reach), input.soft.w);
    }
    // Over water in half the stretch: mist keeps low on it.
    const float over = (input.base.depth_z.y - input.soft.w) * 2.0;
    const float near = saturate(min(behind - input.base.depth_z.x, over) / input.soft.z);
    // Eased at both ends. Premultiplied: light and mask go together.
    return colour * (near * near * (3.0 - 2.0 * near));
}
