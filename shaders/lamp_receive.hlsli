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

#include "six_views.hlsli"

static const float kLampMapSize = 1024.0; // LampShadows::kSize.
static const float kBulbFace = 512.0;     // render/lamp_caster.hpp's bulb_views: a bulb's map is six of these,
static const float kBulbRim = 4.0;        // each with this many texels past its quarter turn.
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
// The cosine from a triangle's seen side to its normal below which the
// normal is on the other side of it.
static const float kLampOtherSide = -0.25;
// Nothing at the map's rim, coming in over this share of its width.
static const float kLampRim = 1.0 / 24.0;

// The share of a lamp's light that reaches `p` with unit normal `n`, 0 to 1.
// `rx`, `ry` and `rw` give a point's clip x, y and w in the lamp's view from
// the space `p`, `n` and `lamp` (the lamp's place) are in; `info`: the
// projection's [2][2] and [3][2], the lamp's reach (negative for a bulb or a wide spot, whose
// map is six views and whose three rows give the point from the lamp along
// the world's axes), its weight (0: none).
// `face`: across the triangle's own plane, of any length, towards the
// viewer: the cross product of the point's change across and down the
// screen (taken where every pixel of the triangle is still drawn).
float lamp_reaches(Texture2D<float> map, float4 rx, float4 ry, float4 rw, float4 info, float3 lamp, float3 p,
                   float3 n, float3 face) {
    if (info.w <= 0.0) {
        return 1.0;
    }
    float3 to = lamp - p;
    const float d = length(to);
    const float reach = abs(info.z);
    if (d >= reach || d < 1.0) {
        return 1.0;
    }
    to /= d;
    if (dot(n, to) <= 0.0) {
        return 1.0; // Turned from the lamp: it has none of its light to lose.
    }
    // The triangle's plane, on the side that is seen, unless the normal is
    // clearly on the other. (Until 2027-01-02 on the normal's side always:
    // the normals of a tram's window frames lie along their faces, and the
    // last digits said from pixel to pixel which side that was.) One turned from the
    // lamp while its smoothed normal still faces it (the far side of a
    // barrel's round) is left its light, which that normal brings to
    // nothing: in the map it lies behind the barrel's near side, and its
    // edge would show as a step.
    float3 g = n;
    const float g2 = dot(face, face);
    if (g2 > 1e-20) {
        g = face * rsqrt(g2);
        g = dot(g, n) < kLampOtherSide ? -g : g;
        if (dot(g, to) <= 0.0) {
            return 1.0;
        }
    }
    // Where it lies in the map: the picture's corner and side, the texel in
    // it, the depth along its view.
    float inside = 1.0;
    float2 corner = 0.0;
    float side = kLampMapSize;
    float2 texel_at;
    float depth;
    if (info.z < 0.0) {
        float3 v = float3(dot(rx, float4(p, 1.0)), dot(ry, float4(p, 1.0)), dot(rw, float4(p, 1.0)));
        const float3 turned = normalize(float3(dot(rx.xyz, g), dot(ry.xyz, g), dot(rw.xyz, g)));
        const float3 a = abs(v);
        const float deep = max(a.x, max(a.y, a.z));
        const float along = a.x >= deep ? turned.x : a.y >= deep ? turned.y : turned.z;
        v += turned * (2.0 * deep / (kBulbFace - 2.0 * kBulbRim) * kLampOffsetTexels * sqrt(saturate(1.0 - along * along)));
        const SixPlace place = six_place(v, kBulbFace, kBulbRim);
        side = kBulbFace;
        corner = float2((float)(place.view % 4u), (float)(place.view / 4u)) * kBulbFace;
        texel_at = place.texel;
        depth = place.depth;
        if (depth <= 4.0) {
            return 1.0;
        }
    } else {
        const float deep = dot(rw, float4(p, 1.0));
        if (deep <= 4.0) {
            return 1.0;
        }
        // A texel's width at that depth, in this space's units.
        const float texel = 2.0 * deep / (max(length(rx.xyz), 1e-6) * kLampMapSize);
        const float along = dot(g, rw.xyz) / max(length(rw.xyz), 1e-6);
        const float4 q = float4(p + g * (texel * kLampOffsetTexels * sqrt(saturate(1.0 - along * along))), 1.0);
        const float3 clip = float3(dot(rx, q), dot(ry, q), dot(rw, q));
        depth = clip.z;
        if (depth <= 4.0) {
            return 1.0;
        }
        const float2 uv = clip.xy / depth * 0.5 + 0.5;
        const float2 from_rim = min(uv, 1.0 - uv);
        inside = saturate(min(from_rim.x, from_rim.y) / kLampRim);
        if (inside <= 0.0) {
            return 1.0;
        }
        texel_at = uv * kLampMapSize;
    }
    // Percentage-closer filtering over 4 x 4 texels, tent-weighted, as the
    // world's (lamp_blocked): the cut-outs' pattern comes to its share.
    const float bias = kLampBias.x + depth * kLampBias.y;
    const float2 t = texel_at - 0.5;
    const float2 base = floor(t);
    const float2 f = t - base;
    const float wx[4] = {1.0 - f.x, 1.0, 1.0, f.x};
    const float wy[4] = {1.0 - f.y, 1.0, 1.0, f.y};
    float shadow = 0.0;
    [unroll] for (int y = 0; y < 4; ++y) {
        [unroll] for (int x = 0; x < 4; ++x) {
            const float2 at = corner + clamp(base + float2(x - 1, y - 1), 0.0, side - 1.0);
            const float stored = map.Load(int3((int2)at, 0));
            const float caster = stored <= 0.0 ? 1e9 : info.y / (stored + info.x);
            shadow += (caster < depth - bias ? 1.0 : 0.0) * wx[x] * wy[y];
        }
    }
    shadow /= 9.0;
    const float fade = 1.0 - smoothstep(reach * 0.75, reach, d);
    return 1.0 - shadow * fade * inside * info.w;
}

// The light of a lamp that lies in a model's ambient cube, for a unit normal
// and the unit direction to the lamp, both along the cube's axes: what of
// its colour the cube's faces give (prop_lighting.cpp's fold).
float in_cube(float3 n, float3 to) {
    return dot(n * n, n * to >= 0.0 ? abs(to) : 0.0);
}

// The share of the cube's light `cube` that is left with `blocked` of it kept
// from the point, a tenth at least; as the world's (lamp_shadowed): half
// taking the lamps' own colour out, half darkening by the same share.
float3 cube_kept(float3 cube, float3 blocked) {
    const float3 kLum = float3(0.3, 0.59, 0.11);
    const float share = min(dot(blocked, kLum) / max(dot(cube, kLum), 1e-5), 0.9);
    return lerp((1.0 - share).xxx, max(1.0 - blocked / max(cube, 1e-5), 0.1), 0.5);
}
