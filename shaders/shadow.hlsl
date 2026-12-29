// Character shadows (docs/RENDERING.md#character-shadows), drawn over the
// world and the static props around one character: the shadows it casts from
// up to three lights, each found from the character's depth as that light
// sees it, and a soft contact shadow at its feet. Each darkens what is
// behind it towards the shadow colour; the blend multiplies by 2 x the
// output, on encoded values, as the original's Shadow shader does
// (lerp(1, shadow colour, alpha)).

#include "color.hlsli"

struct PushConstants {
    float4x4 mvp;
    float4 params; // x: 0 soft, 1 hard (the options' Complex), 2 the blob (Simple); y: depth texels per side;
                   // z: 1 on another character or a prop entity (no contact shadow),
                   // -1 on the world's faces that glow in part (glowing);
                   // w: how many capsules the body's ambient shadow has (0: none).
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

// 0, 1: the fog (color.hlsli). 2: the feet (xyz) and how dark the contact
// shadow is (w; 0 none). From 3, five per light: its clip x, y and w rows;
// where the light is (xyz, w 1), or the way towards it (w 0); and (how dark
// its shadow is, 0 none; uv per unit across at unit depth; the distance to
// the character's centre; the blob's half height, in units).
[[vk::binding(0, 1)]] StructuredBuffer<float4> shader_data;

static const uint kLights = 3;
static const uint kLightBase = 3;
// Measured in the original (sm_hub_1, the barrel fire): a shadow's core keeps
// 0.28 / 0.37 / 0.41 of the encoded colour.
static const float3 kShadowColor = float3(0.285, 0.375, 0.415);
// OpenBL's. How wide a light is taken to be, in units: the penumbra grows
// with the gap between what casts the shadow and where it falls, so a
// shadow is sharp at the feet and softer at the head's end.
static const float kLightSize = 2.5;
// A shadow fades out over this many units past what casts it.
static const float kFade = 192.0;
// Receivers this much nearer the light than the character's surface are not in its shadow.
static const float kBias = 0.5;
// The blob (engine/simpleshadow) is stretched over the body as the light sees
// it: this many units to each side of its middle (up and down, the light's
// own: character_renderer.cpp's kBlobHalfHeight, foreshortened). Its encoded
// brightness, x kBlobGain, is the shadow: a fuller core, the edge as soft.
static const float kBlobHalfWidth = 24.0;
static const float kBlobGain = 1.5;
// The contact shadow: a disc this wide at the feet, gone this far above or below them.
static const float kContactRadius = 20.0;
static const float kContactHeight = 20.0;

// OpenBL's: the body's ambient shadow (render/body_shade.hpp, which has the
// same under the same names; docs/RENDERING.md#the-bodys-ambient-shadow), in
// the contact shadow's place. After the rows of the lights and a receiver's
// three: the middle of the body and how far from it any of this reaches;
// (how dark it is, 0, 0, 0); then two rows a capsule: an end and the radius,
// the other end.
static const uint kBodyBase = 3 + 3 * 5 + 3;
static const float kBodyGain = 2.5;
static const float kBodyReach = 48.0;

float capsule_hides(float3 p, float3 n, float4 a, float3 b) {
    const float3 v = a.xyz - p;
    const float len = max(length(b - a.xyz), 1e-3);
    const float3 u = (b - a.xyz) / len;
    const float r2 = a.w * a.w;
    const float along = dot(v, u);
    const float height = dot(n, v), rise = dot(n, u);
    const float3 w = v + u * clamp(-along, 0.0, len);
    const float d2 = dot(w, w), near2 = max(d2, r2);
    const float left = saturate(1.0 - sqrt(d2) / kBodyReach);
    if (left <= 0.0) {
        return 0.0;
    }
    const float ball = max(dot(n, w), 0.0) * r2 / (near2 * sqrt(near2));
    float s0 = 0.0, s1 = len;
    if (rise > 1e-4) {
        s0 = max(s0, -height / rise);
    } else if (rise < -1e-4) {
        s1 = min(s1, -height / rise);
    }
    float strip = 0.0;
    if (s1 > s0 && height + rise * 0.5 * (s0 + s1) > 0.0) {
        const float h2 = max(dot(v, v) - along * along, r2), h = sqrt(h2);
        const float at = height - rise * along;
        const float2 t = float2(s0, s1) + along;
        const float2 q = 1.0 / (t * t + h2);
        const float2 f = (at * (t * q + atan(t / h) / h) / h2 - rise * q) * 0.5;
        strip = 2.0 * a.w * h * 0.31830989 * (f.y - f.x);
    }
    return max(ball, strip) * left * left * (3.0 - 2.0 * left);
}

float body_shade(float3 p, float3 n, uint count) {
    const float4 bounds = shader_data[kBodyBase];
    const float3 off = p - bounds.xyz;
    if (dot(off, off) > bounds.w * bounds.w) {
        return 0.0;
    }
    float sum = 0.0;
    for (uint k = 0; k < count; ++k) {
        sum += capsule_hides(p, n, shader_data[kBodyBase + 2 + 2 * k], shader_data[kBodyBase + 3 + 2 * k].xyz);
    }
    return (1.0 - exp(-kBodyGain * sum)) * shader_data[kBodyBase + 1].x;
}

// A 16-tap Poisson disc, for the soft shadow's filter.
static const float2 kDisc[16] = {
    float2(-0.94201624, -0.39906216), float2(0.94558609, -0.76890725), float2(-0.09418410, -0.92938870),
    float2(0.34495938, 0.29387760),   float2(-0.91588581, 0.45771432), float2(-0.81544232, -0.87912464),
    float2(-0.38277543, 0.27676845),  float2(0.97484398, 0.75648379),  float2(0.44323325, -0.97511554),
    float2(0.53742981, -0.47373420),  float2(-0.26496911, -0.41893023), float2(0.79197514, 0.19090188),
    float2(-0.24188840, 0.99706507),  float2(-0.81409955, 0.91437590), float2(0.19984126, 0.78641367),
    float2(0.14383161, -0.14100790)};

struct VSInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
};

struct WorldInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float2 uv : TEXCOORD0;
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float3 world : TEXCOORD0;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float depth : TEXCOORD1;
    [[vk::location(3)]] float2 uv : TEXCOORD2; // The world's faces' alone.
};

// Where the view is seen from: the point whose x, y and w are all 0.
float3 eye_of(float4x4 m) {
    const float3 yw = cross(m[1].xyz, m[3].xyz), wx = cross(m[3].xyz, m[0].xyz), xy = cross(m[0].xyz, m[1].xyz);
    return -(m[0].w * yw + m[1].w * wx + m[3].w * xy) / dot(m[0].xyz, yw);
}

// A receiver is the surface drawn before, drawn again over itself: each of
// its points on the very pixel it is on, only its depth that of a point
// `share` of the way to the eye. (It was moved off its surface along its
// normal, by a quarter of a unit: close by, the swollen copy stood out past
// the outline and darkened what is behind it, and the edges of a nose or a
// lip drew lines.) One turned from the eye stays where it is, or it would
// show through what is thin.
float4 over_itself(float3 surface, float3 normal, float3 eye, float share) {
    const float4 at = mul(pc.mvp, float4(surface, 1.0));
    const float3 to_eye = eye - surface;
    const float facing = dot(normal, to_eye) / max(length(to_eye), 1e-3);
    share *= saturate(facing * 4.0 + 1.0);
    // Clip space is linear, and x, y and w are 0 at the eye.
    const float at_eye = mul(pc.mvp, float4(eye, 1.0)).z;
    return float4(at.xy, at.z + at_eye * share / (1.0 - share), at.w);
}
// Of the world's faces, which may reach from before the eye to behind it, one
// share for all their points, so that it holds between them; a body's and a
// prop's points are near each other, and take this many units.
static const float kWorldShare = 0.0025;
static const float kOffset = 0.25;
float share_of(float3 surface, float3 eye) {
    return min(kOffset / max(length(eye - surface), 1e-3), 0.05);
}

// OpenBL's: another character in the shadow (docs/RENDERING.md#character-shadows),
// skinned as skinned.hlsl skins it, its flexes and cloth with it, or a face
// that speaks would not lie on itself. After the five rows of each light: its
// model-to-world rows (3), then 3 rows per bone; then its flexes' and its
// cloth's rows, as skinned.hlsl has them: where they begin is in row 2, which
// is the feet's elsewhere (x: the flexes, y: the cloth, 0 none; z: the
// cloth's particles).
static const uint kReceiverRows = 3 + 3 * 5;
static const uint kReceiverBones = kReceiverRows + 3;

struct SkinnedInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(2)]] float3 normal : NORMAL;
    [[vk::location(3)]] uint4 bones : BLENDINDICES;
    [[vk::location(4)]] float4 weights : BLENDWEIGHT;
    [[vk::location(5)]] float flex_slot : TEXCOORD1;
    [[vk::location(6)]] float cloth : TEXCOORD2;
};

float3 bone_transform(uint bone, float4 p) {
    const uint b = kReceiverBones + bone * 3;
    return float3(dot(shader_data[b], p), dot(shader_data[b + 1], p), dot(shader_data[b + 2], p));
}

VSOutput vs_skinned(SkinnedInput input) {
    float3 bind_position = input.position;
    float3 bind_normal = input.normal;
    const uint flex_base = uint(shader_data[2].x), cloth_base = uint(shader_data[2].y);
    if (flex_base != 0 && input.flex_slot >= 0) {
        const uint slot = flex_base + uint(input.flex_slot) * 2;
        bind_position += shader_data[slot].xyz;
        bind_normal += shader_data[slot + 1].xyz;
    }
    float3 position = float3(0, 0, 0);
    float3 normal = float3(0, 0, 0);
    [unroll] for (uint k = 0; k < 4; ++k) {
        const float w = input.weights[k];
        if (w > 0) {
            position += w * bone_transform(input.bones[k], float4(bind_position, 1.0));
            normal += w * bone_transform(input.bones[k], float4(bind_normal, 0.0));
        }
    }
    if (cloth_base != 0 && input.cloth != 0) {
        const uint particle = uint(abs(input.cloth) - 0.5);
        position = shader_data[cloth_base + particle].xyz;
        const float3 c = shader_data[cloth_base + uint(shader_data[2].z) + particle].xyz;
        if (dot(c, c) > 1e-6) {
            normal = c * sign(input.cloth);
        }
    }
    const float4 r0 = shader_data[kReceiverRows], r1 = shader_data[kReceiverRows + 1],
                 r2 = shader_data[kReceiverRows + 2];
    const float4 p = float4(position, 1.0);
    const float3 n = normalize(float3(dot(r0.xyz, normal), dot(r1.xyz, normal), dot(r2.xyz, normal)) + 1e-6);
    const float3 world = float3(dot(r0, p), dot(r1, p), dot(r2, p));
    const float3 eye = eye_of(pc.mvp);
    VSOutput output;
    output.position = over_itself(world, n, eye, share_of(world, eye));
    output.world = world + n * kOffset; // (Off its surface, as its shade was tuned.)
    output.normal = n;
    output.depth = output.position.w;
    output.uv = float2(0.0, 0.0);
    return output;
}

// OpenBL's: a prop entity in the shadow, its model moved to where it is now
// by the rows at kReceiverRows.
VSOutput vs_model(VSInput input) {
    const float4 r0 = shader_data[kReceiverRows], r1 = shader_data[kReceiverRows + 1],
                 r2 = shader_data[kReceiverRows + 2];
    const float4 p = float4(input.position, 1.0);
    const float3 n =
        normalize(float3(dot(r0.xyz, input.normal), dot(r1.xyz, input.normal), dot(r2.xyz, input.normal)) + 1e-6);
    const float3 world = float3(dot(r0, p), dot(r1, p), dot(r2, p));
    const float3 eye = eye_of(pc.mvp);
    VSOutput output;
    output.position = over_itself(world, n, eye, share_of(world, eye));
    output.world = world + n * kOffset; // (Off its surface, as its shade was tuned.)
    output.normal = n;
    output.depth = output.position.w;
    output.uv = float2(0.0, 0.0);
    return output;
}

VSOutput vs_main(WorldInput input) {
    VSOutput output;
    // (Its points come kOffset off their surface: kShadowLift.)
    output.position = over_itself(input.position - input.normal * kOffset, input.normal, eye_of(pc.mvp), kWorldShare);
    output.world = input.position;
    output.normal = input.normal;
    output.depth = output.position.w;
    output.uv = input.uv;
    return output;
}

[[vk::binding(0, 0)]] SamplerState shadow_sampler; // Clamped.
[[vk::binding(1, 0)]] Texture2D depth0;           // Each light's view of the character (encode_shadow_depth).
[[vk::binding(2, 0)]] Texture2D depth1;
[[vk::binding(3, 0)]] Texture2D depth2;
[[vk::binding(4, 0)]] Texture2D blob; // engine/simpleshadow: its encoded brightness is the shadow.

[[vk::binding(5, 0)]] Texture2D glowing; // Such a face's own texture: how much of it glows is its alpha.

// Light `light`'s depths at the four texels around `uv` (Gather's order:
// (0, 1), (1, 1), (1, 0), (0, 0)).
float4 gather_depth(uint light, float2 uv) {
    if (light == 0) {
        return decode_shadow_depth(depth0.GatherRed(shadow_sampler, uv), depth0.GatherGreen(shadow_sampler, uv),
                                   depth0.GatherBlue(shadow_sampler, uv));
    }
    if (light == 1) {
        return decode_shadow_depth(depth1.GatherRed(shadow_sampler, uv), depth1.GatherGreen(shadow_sampler, uv),
                                   depth1.GatherBlue(shadow_sampler, uv));
    }
    return decode_shadow_depth(depth2.GatherRed(shadow_sampler, uv), depth2.GatherGreen(shadow_sampler, uv),
                               depth2.GatherBlue(shadow_sampler, uv));
}

// How much of a point at depth `depth` is shadowed at `uv`, blended between
// the four texels around it.
float shadow_tap(uint light, float2 uv, float depth, float texels) {
    const float2 st = uv * texels - 0.5;
    const float2 f = frac(st);
    const float4 d = gather_depth(light, (floor(st) + 1.0) / texels);
    const float4 shadowed = step(d, depth - kBias);
    return lerp(lerp(shadowed.w, shadowed.z, f.x), lerp(shadowed.x, shadowed.y, f.x), f.y);
}

// How dark light `light`'s shadow is at `world` (0 to 1).
float light_shadow(uint light, float3 world, float3 normal, float mode, float texels) {
    const uint b = kLightBase + light * 5;
    const float4 info = shader_data[b + 4];
    if (info.x <= 0.0) {
        return 0.0;
    }
    const float4 p = float4(world, 1.0);
    const float depth = dot(shader_data[b + 2], p);
    if (depth <= 1.0) {
        return 0.0; // Behind the light.
    }
    const float2 uv = float2(dot(shader_data[b], p), dot(shader_data[b + 1], p)) / depth * 0.5 + 0.5;
    if (any(uv < 0.0) || any(uv > 1.0)) {
        return 0.0;
    }
    // Only where the light reaches: a surface turned from it has none of its light to lose.
    const float4 at = shader_data[b + 3];
    const float3 to_light = at.w > 0.5 ? normalize(at.xyz - world) : at.xyz;
    const float facing = saturate(dot(normal, to_light) * 4.0);
    if (facing <= 0.0) {
        return 0.0;
    }
    float coverage = 0.0;
    float occluder = info.z; // The depth of what casts it.
    if (mode > 1.5) {
        // The blob, beyond the character's middle. The view spans half_view
        // units each way from its middle, at the character's centre.
        const float half_view = 0.5 * info.z / info.y;
        const float2 q = (uv - 0.5) * half_view / float2(kBlobHalfWidth, info.w) + 0.5;
        if (depth < info.z - 16.0 || any(q < 0.0) || any(q > 1.0)) {
            return 0.0;
        }
        coverage = saturate(blob.SampleLevel(shadow_sampler, q, 0).r * kBlobGain);
    } else {
        // The character's surfaces nearer the light, around where the point looks back at it.
        float sum = 0.0, count = 0.0;
        [unroll] for (int y = -1; y <= 1; ++y) {
            [unroll] for (int x = -1; x <= 1; ++x) {
                const float4 d = gather_depth(light, uv + float2(x, y) * (3.0 / texels));
                const float4 nearer = step(d, depth - kBias);
                sum += dot(nearer, d);
                count += dot(nearer, float4(1, 1, 1, 1));
            }
        }
        if (count <= 0.0) {
            return 0.0;
        }
        occluder = sum / count;
        if (mode > 0.5) {
            coverage = shadow_tap(light, uv, depth, texels);
        } else {
            // The penumbra a light kLightSize wide leaves past the occluder, in texels.
            const float penumbra = kLightSize * (depth - occluder) / max(occluder, 1.0);
            const float radius = clamp(penumbra * info.y / depth * texels, 1.0, 6.0);
            [unroll] for (uint k = 0; k < 16; ++k) {
                coverage += shadow_tap(light, uv + kDisc[k] * (radius / texels), depth, texels);
            }
            coverage /= 16.0;
        }
    }
    const float fade = 1.0 - saturate((depth - occluder) / kFade);
    return coverage * fade * facing * info.x;
}

float4 ps_main(VSOutput input) : SV_Target {
    const float3 n = normalize(input.normal);
    float3 factor = float3(1.0, 1.0, 1.0);
    // The contact shadow: on the ground round the feet, whatever the light.
    const float4 feet = shader_data[2];
    if (feet.w > 0.0 && pc.params.z < 0.5) {
        const float across = length(input.world.xy - feet.xy);
        const float below = feet.z - input.world.z;
        const float contact = (1.0 - smoothstep(kContactRadius * 0.25, kContactRadius, across)) *
                              saturate(1.0 - abs(below) / kContactHeight) * saturate(n.z * 2.0);
        factor *= lerp(float3(1.0, 1.0, 1.0), kShadowColor, contact * feet.w);
    }
    if (pc.params.w > 0.5) {
        factor *= lerp(float3(1.0, 1.0, 1.0), kShadowColor, body_shade(input.world, n, uint(pc.params.w)));
    }
    // Each light by name: glslang lost the shadows when this was a loop.
    const float s0 = light_shadow(0, input.world, n, pc.params.x, pc.params.y);
    const float s1 = light_shadow(1, input.world, n, pc.params.x, pc.params.y);
    const float s2 = light_shadow(2, input.world, n, pc.params.x, pc.params.y);
    factor *= lerp(float3(1.0, 1.0, 1.0), kShadowColor, s0);
    factor *= lerp(float3(1.0, 1.0, 1.0), kShadowColor, s1);
    factor *= lerp(float3(1.0, 1.0, 1.0), kShadowColor, s2);
    if (pc.params.z < -0.5) {
        // What glows keeps its glow. (The texture repeats, the sampler does not.)
        factor = lerp(factor, float3(1.0, 1.0, 1.0),
                      glowing.SampleGrad(shadow_sampler, frac(input.uv), ddx(input.uv), ddy(input.uv)).a);
    }
    // 0.5 is neutral for the x2 modulate blend; fog fades the shadow to it.
    const float fog = fog_amount(input.depth, input.world.z, shader_data[0], shader_data[1]);
    return float4(lerp(factor * 0.5, float3(0.5, 0.5, 0.5), fog), 1.0);
}
