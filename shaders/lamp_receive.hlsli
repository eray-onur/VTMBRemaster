// OpenBL's lamp shadows on models (docs/RENDERING.md#lamp-shadows;
// render/lamp_receiver.hpp): how much of a casting lamp's light reaches a
// point of a prop or a character, by the lamp's depth map of the props and
// of the world's cut-outs (render/lamp_shadows.hpp). The caller takes the
// rest out of that one lamp's light, which is one of its local lights.
// For prop.hlsl and skinned.hlsl, after their own textures.

[[vk::binding(7, 0)]] Texture2D<float> lamp_map0;
[[vk::binding(8, 0)]] Texture2D<float> lamp_map1;
[[vk::binding(9, 0)]] Texture2D<float> lamp_map2;
[[vk::binding(10, 0)]] Texture2D<float> lamp_map3;

static const float kLampMapSize = 1024.0; // LampShadows::kSize.
// A solid prop is in the map where it is, so a point of it is looked up off
// its surface: by this many of the map's texels there (the filter reaches
// that far), times how far the surface is turned from facing along the
// lamp's view. Across the filter the surface's own depth in the map changes
// by a texel's width times that turn, and no more. The surface is the
// triangle's own plane (lamp_reaches' `face`): the map holds the triangles
// as they are, whatever the normals a mesh was smoothed with say (by those,
// a table top's rim was looked up half under the top).
static const float kLampOffsetTexels = 2.0;
// And what is nearer the lamp by less than this is not in the way: units,
// and a share of the depth (world.hlsl's lamp_blocked has the same two).
static const float2 kLampBias = float2(1.0, 0.006);
// Nothing at the map's rim, coming in over this share of its width.
static const float kLampRim = 1.0 / 24.0;

// The share of a lamp's light that reaches `p` with unit normal `n`, 0 to 1.
// `rx`, `ry` and `rw` give a point's clip x, y and w in the lamp's view from
// the space `p`, `n` and `lamp` (the lamp's place) are in; `info`: the
// projection's [2][2] and [3][2], the lamp's reach, its weight (0: none).
// `face`: across the triangle's own plane, of any length and either way
// round: the cross product of the point's change across and down the
// screen (taken where every pixel of the triangle is still drawn).
float lamp_reaches(Texture2D<float> map, float4 rx, float4 ry, float4 rw, float4 info, float3 lamp, float3 p,
                   float3 n, float3 face) {
    if (info.w <= 0.0) {
        return 1.0;
    }
    float3 to = lamp - p;
    const float d = length(to);
    if (d >= info.z || d < 1.0) {
        return 1.0;
    }
    to /= d;
    if (dot(n, to) <= 0.0) {
        return 1.0; // Turned from the lamp: it has none of its light to lose.
    }
    // The triangle's plane, on the side the normal is. One turned from the
    // lamp while its smoothed normal still faces it (the far side of a
    // barrel's round) is left its light, which that normal brings to
    // nothing: in the map it lies behind the barrel's near side, and its
    // edge would show as a step.
    float3 g = n;
    const float g2 = dot(face, face);
    if (g2 > 1e-20) {
        g = face * rsqrt(g2);
        g = dot(g, n) < 0.0 ? -g : g;
        if (dot(g, to) <= 0.0) {
            return 1.0;
        }
    }
    const float depth = dot(rw, float4(p, 1.0));
    if (depth <= 4.0) {
        return 1.0;
    }
    // A texel's width at that depth, in this space's units.
    const float texel = 2.0 * depth / (max(length(rx.xyz), 1e-6) * kLampMapSize);
    const float along = dot(g, rw.xyz) / max(length(rw.xyz), 1e-6);
    const float4 q = float4(p + g * (texel * kLampOffsetTexels * sqrt(saturate(1.0 - along * along))), 1.0);
    const float3 clip = float3(dot(rx, q), dot(ry, q), dot(rw, q));
    if (clip.z <= 4.0) {
        return 1.0;
    }
    const float2 uv = clip.xy / clip.z * 0.5 + 0.5;
    const float2 from_rim = min(uv, 1.0 - uv);
    const float inside = saturate(min(from_rim.x, from_rim.y) / kLampRim);
    if (inside <= 0.0) {
        return 1.0;
    }
    // Percentage-closer filtering over 4 x 4 texels, tent-weighted, as the
    // world's (lamp_blocked): the cut-outs' pattern comes to its share.
    const float bias = kLampBias.x + clip.z * kLampBias.y;
    const float2 t = uv * kLampMapSize - 0.5;
    const int2 base = (int2)floor(t);
    const float2 f = t - (float2)base;
    const float wx[4] = {1.0 - f.x, 1.0, 1.0, f.x};
    const float wy[4] = {1.0 - f.y, 1.0, 1.0, f.y};
    float shadow = 0.0;
    [unroll] for (int y = 0; y < 4; ++y) {
        [unroll] for (int x = 0; x < 4; ++x) {
            const int2 at = clamp(base + int2(x - 1, y - 1), int2(0, 0), int2(1023, 1023));
            const float stored = map.Load(int3(at, 0));
            const float caster = stored <= 0.0 ? 1e9 : info.y / (stored + info.x);
            shadow += (caster < clip.z - bias ? 1.0 : 0.0) * wx[x] * wy[y];
        }
    }
    shadow /= 9.0;
    const float fade = 1.0 - smoothstep(info.z * 0.75, info.z, d);
    return 1.0 - shadow * fade * inside * info.w;
}
