#include "particle.hlsl"

// A refracting particle (a definition with `normal`), as the engine's
// RefractParticle pixel shader draws it (shaders/psh/refractparticle.vcs,
// blended one, source alpha): the sprite's light added, and under it the
// frame behind, bent by the normal map's red and green where its alpha is
// high and left as it is where it is low; the sprite's mask darkens both.
// The normal map is as the engine stores it (ParticleRenderer::sprite): red
// and green signed about 128, alpha how much of the bent frame shows.
[[vk::binding(2, 0)]] Texture2D normal_map;
[[vk::binding(3, 0)]] Texture2D behind; // A copy of the frame so far.

float4 ps_refract(VSOutput input) : SV_Target {
    const float4 t = sprite.Sample(texture_sampler, input.uv);
    const float4 n = normal_map.Sample(texture_sampler, input.uv);
    const float2 value = clamp((n.rg * 255.0 - 128.0) / 127.0, -1.0, 1.0);
    const float2 screen = input.clip.xy / input.clip.z * 0.5 + 0.5 + input.bend.xy * value.x + input.bend.zw * value.y;
    const float3 refracted = behind.Sample(texture_sampler, saturate(screen)).rgb;
    const float fog = fog_amount(input.depth_z.x, input.depth_z.y, pc.fog, float4(pc.right.w, pc.up.w, pc.eye.w, pc.eye.z));
    const float mask = t.a * input.color.a;
    const float3 added = t.rgb * input.color.rgb * (1.0 - fog);
    const float through = (1.0 - mask) * n.a;
    return float4(added + pc.fog.rgb * mask * fog + refracted * through, 1.0 - (1.0 - mask) * (1.0 - n.a));
}
