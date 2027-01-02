// Studio models (props), lit per vertex from a Source-style ambient cube:
// six colours for +X, -X, +Y, -Y, +Z, -Z in model space, blended by the
// squared components of the vertex normal, plus up to two local lights
// (local_light in color.hlsli). With a $bumpmap both are evaluated per pixel
// with the bumped normal instead, and with OpenBL's Model Lighting
// (kPixelLight) per pixel on every lit material.

#include "color.hlsli"
#include "wind.hlsli"

struct PushConstants {
    float4x4 mvp;
    uint4 cube_a;   // 18 half-floats: rgb for +X, -X, +Y, -Y, +Z, -Z (with kLights: without the local lights) ...
    uint4 cube_b;
    uint cube_c;
    float alpha_ref;
    uint flags;
    uint params_index; // Row of the material params table; bits 16-31: the instance's block.
    float4 model_z;    // Model-to-world z row (world z = dot(model_z, (position, 1))), for water fog.
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

static const uint kAlphaTest = 1;
static const uint kPixelLight = 2;      // OpenBL's Model Lighting: lit at each pixel, the lights' ranges eased.
static const uint kUnlit = 4;
static const uint kSelfIllum = 8;
static const uint kTranslucent = 16;
static const uint kModulate = 32;       // DecalModulate: the blend makes 2 x texture x what is there.
static const uint kMultiplyLayers = 64;
static const uint kAdditive = 128;
static const uint kEnvmap = 256;
static const uint kEnvmapMaskShift = 9; // 2 bits, as for the world.
static const uint kBump = 2048;         // $bumpmap: light and reflect about the bumped normal.
static const uint kDetail = 8192;       // $detail, at the untransformed coordinates times $detailscale.
static const uint kLights = 4096;       // The instance's block holds its local lights.
static const uint kSkinned = 16384;     // Moved by its bones, after the instance's block (see below).
static const uint kWind = 32768;        // Moved by the wind (OpenBL's), as the instance's block says.
// OpenBL's realistic glass (docs/RENDERING.md#refract-glass): a Refract
// material: the dudv map in the base slot, a copy of what is behind in the
// second; alpha_ref the amount (a share of the view), the cube's first three
// the tint.
static const uint kRefract = 65536;
static const uint kFadeShift = 24;      // 8 bits: 255 - the static prop fade's opacity.
// The LOD blend (OpenBL's; render/model_lod.hpp's LodBlend): 6 bits, the
// next LOD's share of the samples in 64ths (0: no blend); kLodNext: this
// draw is the next LOD, else the one it turns from.
static const uint kLodBlendShift = 17;
static const uint kLodNext = 1u << 23;

// The fog (2 elements; see color.hlsli), the eye (xyz; w: element where the
// instance blocks start), the dynamic lights (4 x 4 elements, world space,
// colours scaled; the third's w: where the light's table of walls starts,
// after the blocks), the wind, the lamps that cast shadows (4 x 9 elements,
// LampShadows::rows), the fires' lights that waver (8 x 4 elements;
// fire_light.hlsli), then the material params table: 8 elements per row
// (MaterialParams), then one block per instance: its local lights (8
// elements), then its model-to-world rows (3 elements), its bend in the wind
// and its tint (its rendercolor; the cube and the local lights come tinted,
// the dynamic lights are tinted here; the fourth float: which of the lamps
// its local lights are, lamp_keeps). A skinned instance's
// block is followed by its bones' skinning matrices (3 elements each),
// padded to whole blocks; its vertices' tangent w is the binormal's sign
// times 1 + the bone each follows.
[[vk::binding(0, 1)]] StructuredBuffer<float4> material_params;
static const uint kEye = 2;
static const uint kDynamicLights = 3;
static const uint kWindNow = 19;    // The wind (wind.hlsli); w: how much of the contact shade is laid on.
static const uint kLampRows = 20;   // OpenBL's lamp shadows: the casting lamps, nine rows each.
static const uint kFires = 56;
static const uint kParamsStart = 88;
static const uint kBlockSize = 13;  // The last two: its bend (render/wind.hpp's WindBend), its tint.
// How much of each of the two local lights the lamps' depth maps let
// through to the pixel (lamp_keeps): set by the pixel shader before it
// lights the pixel; all of it in the vertex shader.
static float2 g_lamp_keep = float2(1.0, 1.0);
// And of the ambient cube, for those of the lamps that light the prop through it alone.
static float3 g_cube_keep = float3(1.0, 1.0, 1.0);
// And of each dynamic light, a flash's own depth map (flash_keeps).
static float4 g_flash_keep = float4(1.0, 1.0, 1.0, 1.0);

// OpenBL's contact shade (docs/RENDERING.md#contact-shade): the share of the
// light from all round that reaches the vertex or the pixel, and of the
// lamps', past what is close by.
static float g_open = 1.0;
static float g_open_lamps = 1.0;
void opened(float open) {
    const float shade = material_params[kWindNow].w;
    g_open = contact_shade(open, shade);
    g_open_lamps = lerp(1.0, smoothstep(0.0, 0.6, open), saturate(shade));
}

float4 material_param(uint k) {
    return material_params[kParamsStart + (pc.params_index & 0xFFFF) * 8 + k];
}

// OpenBL's: what stops a dynamic light (light_walls.hlsli). A light's table
// lies in this buffer, after the instances' blocks; the light's third row's
// w says where (0: it has none).
float4 light_wall_row(uint i) {
    return material_params[i];
}
#include "light_walls.hlsli"
float4 fire_row(uint i) {
    return material_params[kFires + i];
}
#include "fire_light.hlsli"

// Dynamic light `d` at a world point, by what the walls let it reach.
float3 prop_dynamic_light(uint d, float3 world, float3 n, bool eased) {
    const float3 lit = dynamic_model_light(material_params[kDynamicLights + d * 4],
                                           material_params[kDynamicLights + d * 4 + 1],
                                           material_params[kDynamicLights + d * 4 + 2],
                                           material_params[kDynamicLights + d * 4 + 3], world, n, eased);
    if (lit.x + lit.y + lit.z <= 0.0) {
        return lit;
    }
    return lit * (light_walls_reach((uint)material_params[kDynamicLights + d * 4 + 2].w, world) * g_flash_keep[d]);
}

struct VSInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
    [[vk::location(2)]] float3 normal : NORMAL;
    [[vk::location(3)]] float4 tangent : TANGENT; // Texture u axis; w: binormal = cross(normal, tangent) * w.
    [[vk::location(4)]] float4 open : COLOR0;     // How open it is (render/openness.hpp).
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float3 light : COLOR0;
    [[vk::location(2)]] float2 uv2 : TEXCOORD1;
    [[vk::location(3)]] float2 depth_z : TEXCOORD2; // View depth, world z (for fog).
    [[vk::location(4)]] float3 world : TEXCOORD3;      // World position and normal (instances with a block).
    [[vk::location(5)]] float3 world_normal : NORMAL;
    [[vk::location(6)]] float3 model_normal : TEXCOORD4; // For bump-mapped materials.
    [[vk::location(7)]] float4 model_tangent : TANGENT;
    [[vk::location(8)]] float3 model_position : TEXCOORD5; // For bump-mapped materials.
    [[vk::location(9)]] float2 detail_uv : TEXCOORD6;
    [[vk::location(10)]] float open : TEXCOORD7;
};

float cube_half(uint i) {
    uint words[9] = {pc.cube_a.x, pc.cube_a.y, pc.cube_a.z, pc.cube_a.w,
                     pc.cube_b.x, pc.cube_b.y, pc.cube_b.z, pc.cube_b.w, pc.cube_c};
    const uint w = words[i >> 1];
    return f16tof32((i & 1) ? (w >> 16) : (w & 0xFFFF));
}

float3 cube_color(uint face) {
    return float3(cube_half(face * 3), cube_half(face * 3 + 1), cube_half(face * 3 + 2));
}

// The ambient cube's light for a unit model-space normal.
float3 cube_light(float3 n) {
    const float3 n2 = n * n;
    return (n2.x * cube_color(n.x >= 0 ? 0 : 1) + n2.y * cube_color(n.y >= 0 ? 2 : 3) +
            n2.z * cube_color(n.z >= 0 ? 4 : 5)) * g_cube_keep;
}

uint instance_block() {
    return (uint)material_params[kEye].w + (pc.params_index >> 16) * kBlockSize;
}

// The instance's model-to-world rows (envmapped instances only).
float3x4 model_to_world() {
    const uint block = instance_block() + 8;
    return float3x4(material_params[block], material_params[block + 1], material_params[block + 2]);
}

// The ambient cube and the local lights at a model-space point, unit normal;
// `eased`: within_range's.
float3 model_light(float3 position, float3 n, bool eased) {
    float3 light = cube_light(n) * g_open;
    if (pc.flags & kLights) {
        const uint b = instance_block();
        light += local_light(material_params[b], material_params[b + 1], material_params[b + 2], material_params[b + 3],
                             position, n, eased) * min(g_lamp_keep.x, g_open_lamps);
        light += local_light(material_params[b + 4], material_params[b + 5], material_params[b + 6],
                             material_params[b + 7], position, n, eased) * min(g_lamp_keep.y, g_open_lamps);
        // Dynamic lights, in the world.
        const float3x4 m = model_to_world();
        const float3 world = mul(m, float4(position, 1.0));
        const float3 world_n = normalize(mul(m, float4(n, 0.0)));
        // (Each written out: glslang has lost calls made in an unrolled loop.)
        float3 dynamic = prop_dynamic_light(0, world, world_n, eased);
        dynamic += prop_dynamic_light(1, world, world_n, eased);
        dynamic += prop_dynamic_light(2, world, world_n, eased);
        dynamic += prop_dynamic_light(3, world, world_n, eased);
        light = fire_moved(world, world_n, light); // OpenBL's.
        light += dynamic * material_params[b + 12].rgb;
    }
    return held_model_light(light);
}

VSOutput vs_main(VSInput input) {
    VSOutput output;
    if (pc.flags & kSkinned) {
        const uint bone = instance_block() + kBlockSize + ((uint)abs(input.tangent.w) - 1) * 3;
        const float3x4 s = float3x4(material_params[bone], material_params[bone + 1], material_params[bone + 2]);
        input.position = mul(s, float4(input.position, 1.0));
        input.normal = mul(s, float4(input.normal, 0.0));
        input.tangent = float4(mul(s, float4(input.tangent.xyz, 0.0)), sign(input.tangent.w));
    }
    if (pc.flags & kWind) {
        const float3x4 m = model_to_world();
        const float4 bend = material_params[instance_block() + 11]; // Pivot, per height, bend, flutter.
        const float3 now = material_params[kWindNow].xyz;
        const float h = saturate((input.position.z - bend.x) * bend.y);
        const float2 push = wind_push(float2(m[0].w, m[1].w), now);
        float3 by = float3(push * bend.z * (bend.y > 0.0 ? h * h : h), 0.0);
        if (pc.flags & (kAlphaTest | kTranslucent)) {
            // Leaves, each shaking in its own time.
            const float3 at = input.position / max(bend.w, 1e-3) * 0.06;
            const float t = now.z * 5.0;
            by += float3(sin(t + at.x + at.z), sin(t * 1.17 + at.y + at.z), 0.6 * sin(t * 0.83 + at.x + at.y)) *
                  bend.w * h * length(now.xy);
        }
        // The world's offset in the model's space (its own turn undone).
        input.position += mul(by, (float3x3)m) / max(dot(m[2].xyz, m[2].xyz), 1e-6);
    }
    output.position = mul(pc.mvp, float4(input.position, 1.0));
    output.depth_z = float2(output.position.w, dot(pc.model_z, float4(input.position, 1.0)));
    output.world = float3(0, 0, 0);
    output.world_normal = float3(0, 0, 1);
    // (kLights: the instance has a block, so its rows. For the environment
    // maps, the feeding view and the lamps' shadows.)
    if (pc.flags & (kEnvmap | kLights)) {
        const float3x4 m = model_to_world();
        output.world =mul(m, float4(input.position, 1.0));
        output.world_normal = mul(m, float4(input.normal, 0.0));
    }
    output.model_normal = input.normal;
    output.model_tangent = input.tangent;
    output.model_position = input.position;
    const float4 tu = material_param(0);
    const float4 tv = material_param(1);
    output.uv = float2(dot(tu.xyz, float3(input.uv, 1.0)), dot(tv.xyz, float3(input.uv, 1.0)));
    output.detail_uv = input.uv * material_param(7).y;
    output.uv2 = float2(dot(material_param(4).xyz, float3(input.uv, 1.0)), dot(material_param(5).xyz, float3(input.uv, 1.0)));
    output.open = input.open.r;
    opened(input.open.r);
    output.light = model_light(input.position, normalize(input.normal), false);
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D base_texture;
[[vk::binding(2, 0)]] Texture2D base_texture2; // UnlitTwoTexture's second layer; the base otherwise.
[[vk::binding(3, 0)]] TextureCube envmap;
[[vk::binding(4, 0)]] Texture2D envmap_mask; // Raw values.
[[vk::binding(5, 0)]] Texture2D bumpmap;     // Tangent-space normal map, raw values.
[[vk::binding(6, 0)]] Texture2D detail;      // Raw values.

#include "lamp_receive.hlsli"

// OpenBL's lamp shadows on props (docs/RENDERING.md#lamp-shadows): what
// lamp `lamp` lets through to a world point of each of the two local
// lights, and how much of its light in the ambient cube it does not;
// `light`: 0 the prop has none of that lamp's, 1 or 2 which of the two it
// is, 3 it is in the cube.
float3 lamp_share(Texture2D<float> map, uint lamp, uint light, float3 world, float3 n, float3 face) {
    if (light == 0u) {
        return float3(1.0, 1.0, 0.0);
    }
    const uint r = kLampRows + lamp * 9;
    const float kept = lamp_reaches(map, material_params[r], material_params[r + 1], material_params[r + 3],
                                    float4(material_params[r + 8].xy,
                                           material_params[r + 6].w > 1.5 ? -material_params[r + 4].w : material_params[r + 4].w,
                                           material_params[r + 5].w),
                                    material_params[r + 4].xyz, world, n, face);
    return light == 1u ? float3(kept, 1.0, 0.0) : light == 2u ? float3(1.0, kept, 0.0) : float3(1.0, 1.0, 1.0 - kept);
}

// What lamp `lamp`, one of those in the cube, gives a world point of its
// light through the cube (the prop's own axes: `m`), in the cube's terms.
// (Reckoned at the pixel; the cube holds what came to the prop's one point.)
float3 lamp_in_cube(uint lamp, float3 world, float3 n, float3x4 m) {
    const uint r = kLampRows + lamp * 9;
    float3 to = material_params[r + 4].xyz - world;
    const float d = max(length(to), 1.0);
    to /= d;
    const float4 attenuation = material_params[r + 6];
    const float4 spot = material_params[r + 7];
    const float cone = attenuation.w > 1.5 ? 1.0
                                           : saturate((dot(-to, spot.xyz) - spot.w) / max(attenuation.w - spot.w, 1e-3));
    const float3 turned = mul(to, (float3x3)m); // Its turn undone.
    return material_params[r + 5].rgb *
           (cone * in_cube(n, turned / max(length(turned), 1e-6)) /
            max(attenuation.x + attenuation.y * d + attenuation.z * d * d, 1.0));
}

// g_lamp_keep for a pixel: the instance's tint row says, two bits a lamp,
// which of its local lights each casting lamp is (render/lamp_receiver.hpp).
// And g_cube_keep, for the lamps in its cube.
void lamp_keeps(float3 world, float3 normal, float3 face) {
    const uint tag = (uint)material_params[instance_block() + 12].w;
    if (tag == 0u) {
        return;
    }
    const float3 n = direction_of(normal);
    // (Written out: glslang drops calls made in an [unroll] loop.)
    const float3 s0 = lamp_share(lamp_map0, 0, tag & 3u, world, n, face);
    const float3 s1 = lamp_share(lamp_map1, 1, (tag >> 2) & 3u, world, n, face);
    const float3 s2 = lamp_share(lamp_map2, 2, (tag >> 4) & 3u, world, n, face);
    const float3 s3 = lamp_share(lamp_map3, 3, (tag >> 6) & 3u, world, n, face);
    g_lamp_keep = s0.xy * s1.xy * s2.xy * s3.xy;
    if (s0.z + s1.z + s2.z + s3.z > 0.0) {
        const float3x4 m = model_to_world();
        const float3 turned = direction_of(mul(n, (float3x3)m));
        float3 blocked = 0.0;
        if (s0.z > 0.0) {
            blocked += lamp_in_cube(0, world, turned, m) * s0.z;
        }
        if (s1.z > 0.0) {
            blocked += lamp_in_cube(1, world, turned, m) * s1.z;
        }
        if (s2.z > 0.0) {
            blocked += lamp_in_cube(2, world, turned, m) * s2.z;
        }
        if (s3.z > 0.0) {
            blocked += lamp_in_cube(3, world, turned, m) * s3.z;
        }
        g_cube_keep = cube_kept(cube_light(turned), blocked * material_params[instance_block() + 12].rgb);
    }
}

#include "flash_shadow.hlsli"

// g_flash_keep for a pixel.
float flash_keep(Texture2D<float> map, uint d, float3 world, float3 n, float3 face) {
    return d > 3u ? 1.0 : flash_reaches(map, world - material_params[kDynamicLights + d * 4].xyz, n, face);
}
void flash_keeps(float3 world, float3 normal, float3 face) {
    const float4 which = float4(material_params[kDynamicLights + 3].w, material_params[kDynamicLights + 7].w,
                                material_params[kDynamicLights + 11].w, material_params[kDynamicLights + 15].w);
    if (all(which < 0.5)) {
        return;
    }
    const float3 n = direction_of(normal);
    const float first = flash_keep(lamp_map0, flash_of(which, 1.0), world, n, face);
    const float second = flash_keep(lamp_map1, flash_of(which, 2.0), world, n, face);
    g_flash_keep = flash_shares(which, first, second);
}

float4 ps_colour(VSOutput input) {
    // Across the triangle's own plane, for the lamps' shadows (here, before anything is cut out).
    // Towards the eye: the side of it that is seen.
    float3 lamp_face = cross(ddx(input.world), ddy(input.world));
    lamp_face = dot(lamp_face, material_params[2].xyz - input.world) < 0.0 ? -lamp_face : lamp_face;
    float4 base = base_texture.Sample(texture_sampler, input.uv);
    if (pc.flags & kMultiplyLayers) {
        base *= base_texture2.Sample(texture_sampler, input.uv2);
    }
    if (pc.flags & kAlphaTest) {
        alpha_test(base.a, pc.alpha_ref, minified(base_texture, input.uv));
    }
    if (pc.flags & kModulate) {
        // As the world's modulating decals: 2 * src * dst on encoded values;
        // fog and the prop's fade take it to neutral (0.5).
        const float fog = fog_amount(input.depth_z.x, input.depth_z.y, material_params[0], material_params[1]);
        const float fade = 1.0 - (float)(pc.flags >> kFadeShift) / 255.0;
        return float4(lerp(base.rgb, float3(0.5, 0.5, 0.5), max(fog, 1.0 - fade)), 1.0);
    }
    if (feeding_view(material_params[0])) {
        const float shown = 1.0 - (float)(pc.flags >> kFadeShift) / 255.0;
        return float4(feeding_light(base.rgb, material_params[0], material_params[0].xyz - input.world,
                                    input.world_normal, float3(0, 0, 1)),
                      ((pc.flags & kTranslucent) ? base.a * material_param(2).a : 1.0) * shown);
    }
    float3 light = input.light;
    float4 bump = float4(0.0, 0.0, 1.0, 1.0);
    float3 bumped = float3(0.0, 0.0, 1.0);
    if (pc.flags & kBump) {
        bump = bumpmap.Sample(texture_sampler, input.uv);
        bumped = bumped_normal(bump.xyz * 2.0 - 1.0, input.model_normal, input.model_tangent);
    }
    if (pc.flags & (kBump | kPixelLight)) {
        opened(input.open);
        // The lamps' shadows on it (a cut-out, which is in the lamps' maps
        // as a pattern, takes none, as the world's cut-outs take none).
        if ((pc.flags & kLights) && !(pc.flags & (kAlphaTest | kUnlit))) {
            lamp_keeps(input.world, input.world_normal, lamp_face);
        }
        if ((pc.flags & kLights) && !(pc.flags & kUnlit)) {
            flash_keeps(input.world, input.world_normal, lamp_face);
        }
        light = model_light(input.model_position, (pc.flags & kBump) ? bumped : direction_of(input.model_normal),
                            (pc.flags & kPixelLight) != 0);
    }
    const float4 tint = material_param(2); // $color, $alpha.
    const float3 albedo = to_linear(base.rgb);
    float3 color = albedo * tint.rgb * ((pc.flags & kUnlit) ? float3(1, 1, 1) : light);
    if (pc.flags & kSelfIllum) {
        color = lerp(color, albedo * material_param(3).rgb, base.a);
    }
    const float fog = fog_amount(input.depth_z.x, input.depth_z.y, material_params[0], material_params[1]) *
                      (1.0 - material_param(7).w); // $nofog.
    float3 encoded = to_gamma(color);
    if (pc.flags & kDetail) {
        encoded = apply_detail(encoded, detail.Sample(texture_sampler, input.detail_uv).rgb);
    }
    if ((pc.flags & kEnvmap) && (pc.flags & kBump)) {
        // About the bumped normal, masked by the normal map's alpha before the
        // tint and contrast, as for bump-mapped world surfaces.
        const float3 normal = mul(model_to_world(), float4(bumped, 0.0));
        const float4 tone = material_param(6);
        const float blur = envmap_blur(envmap, material_param(7).z, saturate(bump.a * max(tone.r, max(tone.g, tone.b))));
        const float3 env = envmap_reflection(normal, material_params[kEye].xyz - input.world, envmap, texture_sampler, blur);
        encoded = saturate(encoded + envmap_term(env * bump.a, tone, material_param(7).x));
    } else if (pc.flags & kEnvmap) {
        encoded = add_envmap(encoded, input.world_normal, material_params[kEye].xyz - input.world, envmap, envmap_mask,
                             texture_sampler, input.uv, base.a, (pc.flags >> kEnvmapMaskShift) & 3, material_param(6),
                             material_param(7).x, material_param(7).z);
    }
    const float3 result = (pc.flags & kAdditive) ? encoded * (1.0 - fog) : fogged(encoded, material_params[0], fog);
    const float fade = 1.0 - (float)(pc.flags >> kFadeShift) / 255.0;
    if (!(pc.flags & (kTranslucent | kAdditive | kUnlit)) && fade >= 1.0) {
        gives_back(result, (pc.flags & kSelfIllum) ? base.a : 0.0);
    }
    return float4(result, ((pc.flags & kTranslucent) ? base.a * tint.a : 1.0) * fade);
}

float4 ps_refract(VSOutput input) {
    const float2 dudv = base_texture.Sample(texture_sampler, input.uv).rg * 2.0 - 1.0;
    float2 size;
    base_texture2.GetDimensions(size.x, size.y);
    const float2 at = clamp(input.position.xy / size + dudv * pc.alpha_ref, 0.001, 0.999);
    float3 seen = base_texture2.SampleLevel(texture_sampler, at, 0).rgb * asfloat(pc.cube_a.xyz);
    if (pc.flags & kEnvmap) {
        const float3 to_eye = material_params[kEye].xyz - input.world;
        const float fog = fog_amount(input.depth_z.x, input.depth_z.y, material_params[0], material_params[1]);
        // At full strength, as the original adds it.
        const float3 env = envmap_reflection(input.world_normal, to_eye, envmap, texture_sampler, 0.0);
        seen = saturate(seen + envmap_term(env, material_param(6), material_param(7).x) * (1.0 - fog));
    }
    return float4(seen, 1.0 - (float)(pc.flags >> kFadeShift) / 255.0);
}

// The samples this draw covers in a LOD blend (color.hlsli's lod_samples).
uint lod_blend_mask(float2 position) {
    return lod_samples(position, (pc.flags >> kLodBlendShift) & 63u, (pc.flags & kLodNext) != 0);
}

struct PSOutput {
    float4 colour : SV_Target;
    uint coverage : SV_Coverage;
};

PSOutput ps_main(VSOutput input) {
    PSOutput output;
    output.coverage = lod_blend_mask(input.position.xy);
    if (output.coverage == 0) {
        discard;
    }
    if (pc.flags & kRefract) {
        output.colour = ps_refract(input);
        return output;
    }
    output.colour = with_coverage(ps_colour(input));
    return output;
}
