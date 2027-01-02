// BSP world surfaces: base texture(s) modulated by the baked lightmap.

#include "color.hlsli"

struct PushConstants {
    float4x4 mvp;
    float alpha_ref;
    float light_scale;
    uint flags;
    uint params_index; // Row of the material params table (after the light styles).
    float opacity;     // Scales the output alpha (area portal windows); 1 otherwise.
    // A moved brush entity (door, fan): the element of style_values holding its
    // 3x4 transform rows; 0: in its map pose.
    uint transform_row;
    // A brush entity's rendercolor, in place of the material's $color: the
    // three bytes, red lowest, and kTinted over them; 0: none.
    uint entity_color;
    float pad;
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

static const uint kAlphaTest = 1;
static const uint kBlendLayers = 2;
static const uint kUnlit = 4;
static const uint kSelfIllum = 8;
static const uint kTranslucent = 16;
static const uint kModulate = 32;
static const uint kMultiplyLayers = 64;
static const uint kAdditive = 128;
static const uint kEnvmap = 256;
// Envmap mask, bits 9-10: 0 none, 1 mask texture colour, 2 1 - base alpha, 3 mask texture alpha.
static const uint kEnvmapMaskShift = 9;
// $bumpmap: lit by the face's three directional lightmaps (where it has them)
// and bending the envmap reflection.
static const uint kBump = 2048;
static const uint kOpacityOnly = 16384; // Alpha is the opacity alone (an opaque material fading).
static const uint kDetail = 8192; // $detail, at the untransformed coordinates times $detailscale.
// A broken func_breakable_surf's pieces, drawn with its ShatteredGlass
// $crackmaterial (stdshader_dx8.dll's psh/shatteredglass_envmap): the
// piece's texture times the crack texture (the detail, at the brush's own
// texture coordinates: the vertex's tangent_s) times 0.7 of the lightmap
// and 0.3 of full light ($unlitfactor's default, 0.3), on encoded values;
// its alpha times the crack's.
static const uint kShattered = 32768;
static const uint kSmoothLight = 65536; // OpenBL's: the lightmap filtered by a cubic B-spline.
// OpenBL's lamp shadows: a face that casts in the lamps' maps through its
// texture's holes (a fence, a railing). It would find itself there, so it
// takes none.
static const uint kLampCaster = 4096;
// OpenBL's: a translucent face whose solid part the opaque pass has drawn
// (docs/RENDERING.md#the-solid-part-of-the-translucent); only the rest is
// drawn here, so that what lies on the solid part (its corners' shade, the
// shadows and the decals) stays.
static const uint kSolidDrawn = 262144;
static const float kSolidAlpha = 0.99; // WorldRenderer's.
// OpenBL's surface detail (docs/RENDERING.md#surface-detail): the texture
// drawn larger than itself is read by a smoother filter (magnified_texel);
// a decal's edges are drawn crisp by it as well, and its texture does not
// repeat; the detail slot holds the texture's grain (render/surface_grain.hpp).
static const uint kMagnify = 524288;
static const uint kMagnifyDecal = 1048576;
static const uint kGrain = 2097152;

// A face's light styles: the eight a Bloodlines face stores, all summed as
// the original sums them (engine.dll 0x200704d0).
static const uint kFaceStyles = 8;

struct VSInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
    [[vk::location(2)]] float2 lightmap_uv : TEXCOORD1;
    [[vk::location(3)]] float blend : TEXCOORD2;
    [[vk::location(4)]] uint4 styles : TEXCOORD3;
    [[vk::location(5)]] float style_step : TEXCOORD4;
    [[vk::location(6)]] float3 normal : NORMAL;
    [[vk::location(7)]] float bump_step : TEXCOORD5; // 0 unless the face has directional lightmaps.
    [[vk::location(8)]] float3 tangent_s : TANGENT;  // Texture u axis, perpendicular to the normal.
    [[vk::location(9)]] float3 tangent_t : BINORMAL; // Texture v axis.
    [[vk::location(10)]] uint4 more_styles : TEXCOORD6; // The face's fifth to eighth styles.
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float2 lightmap_uv : TEXCOORD1;
    [[vk::location(2)]] float blend : TEXCOORD2;
    [[vk::location(3)]] nointerpolation uint4 styles : TEXCOORD3;
    [[vk::location(4)]] nointerpolation float style_step : TEXCOORD4;
    [[vk::location(5)]] float2 uv2 : TEXCOORD5;
    [[vk::location(6)]] float2 depth_z : TEXCOORD6; // View depth, world z (for fog).
    [[vk::location(7)]] float3 world : TEXCOORD7;
    [[vk::location(8)]] float3 normal : NORMAL;
    [[vk::location(9)]] nointerpolation float bump_step : TEXCOORD8;
    [[vk::location(10)]] float2 bump_uv : TEXCOORD9; // Untransformed, as the original's bump coordinates.
    [[vk::location(11)]] float3 tangent_s : TANGENT;
    [[vk::location(12)]] float3 tangent_t : BINORMAL;
    [[vk::location(13)]] nointerpolation uint4 more_styles : TEXCOORD10;
};

// Brightness of each of the 64 light styles (4 per element), the fog (2
// elements; see color.hlsli), the eye position (its w: the night vision,
// docs/RENDERING.md#night-vision), the dynamic lights (4 x 4
// elements; dynamic_world_light in color.hlsli, add_bumped_dynamic_lights;
// OpenBL's two more: the third row's w, where the light's table of walls
// starts, and the fourth's z, where its rim starts: smooth_world_light),
// the lamp shadows (4 x 9 elements; lamp_blocked), the fires' lights that
// waver (8 x 4 elements; fire_light.hlsli), what the glass is drawn
// with (29 elements; glass.hlsl), then the material params
// table: 8 elements per row (MaterialParams: texture transform u and v rows,
// colour and alpha, self-illumination tint, second-texture transform u and v
// rows, envmap tint and contrast, envmap saturation and detail scale).
[[vk::binding(0, 1)]] StructuredBuffer<float4> style_values;
static const uint kFogStart = 16;
static const uint kEye = 18;
static const uint kDynamicLights = 19;
static const uint kLampShadows = 35;
static const uint kFires = 71;
static const uint kGlass = 103; // OpenBL's realistic glass: glass.hlsl.
static const uint kContactShade = 107; // OpenBL's, in w: how much of the contact shade is laid on.
static const uint kParamsStart = 132;

float style_value(uint style) {
    return style_values[style >> 2][style & 3];
}

float4 material_param(uint k) {
    return style_values[kParamsStart + pc.params_index * 8 + k];
}

// OpenBL's room reflections (room_direction in color.hlsli): `direction`
// from `world` as this material's cubemap has it; its box lies in this
// buffer where the self-illumination tint's fourth says (0: it has none).
float3 in_room(float3 world, float3 direction) {
    const uint at = (uint)material_param(3).w;
    return at ? room_direction(world, direction, style_values[at], style_values[at + 1], style_values[at + 2]) : direction;
}

// OpenBL's: what stops a dynamic light (light_walls.hlsli). A light's table
// lies in this buffer, after everything else; the light's third row's w
// says where (0: it has none).
float4 light_wall_row(uint i) {
    return style_values[i];
}
#include "light_walls.hlsli"
float4 fire_row(uint i) {
    return style_values[kFires + i];
}
#include "fire_light.hlsli"

// Night vision, as the original's engine builds its lightmaps under it
// (engine.dll 0x200702e7): each luxel's colour moves away from its own mean
// by n / 30 of the way and gains n / 500, and is no less than 0.
float3 night_vision(float3 luxel) {
    const float n = style_values[kEye].w;
    const float mean = (luxel.r + luxel.g + luxel.b) / 3.0;
    return max(luxel + (luxel - mean) * (n / 30.0) + n / 500.0, 0.0);
}

VSOutput vs_main(VSInput input) {
    VSOutput output;
    output.position = mul(pc.mvp, float4(input.position, 1.0));
    // World-space position and frame (mvp already includes a moved entity's transform).
    float3 world = input.position;
    float3 normal = input.normal;
    float3 tangent_s = input.tangent_s;
    float3 tangent_t = input.tangent_t;
    if (pc.transform_row != 0) {
        const float4 r0 = style_values[pc.transform_row];
        const float4 r1 = style_values[pc.transform_row + 1];
        const float4 r2 = style_values[pc.transform_row + 2];
        world = float3(dot(r0.xyz, world) + r0.w, dot(r1.xyz, world) + r1.w, dot(r2.xyz, world) + r2.w);
        normal = float3(dot(r0.xyz, normal), dot(r1.xyz, normal), dot(r2.xyz, normal));
        tangent_s = float3(dot(r0.xyz, tangent_s), dot(r1.xyz, tangent_s), dot(r2.xyz, tangent_s));
        tangent_t = float3(dot(r0.xyz, tangent_t), dot(r1.xyz, tangent_t), dot(r2.xyz, tangent_t));
    }
    const float4 tu = material_param(0);
    const float4 tv = material_param(1);
    output.uv = float2(dot(tu.xyz, float3(input.uv, 1.0)), dot(tv.xyz, float3(input.uv, 1.0)));
    output.uv2 = float2(dot(material_param(4).xyz, float3(input.uv, 1.0)), dot(material_param(5).xyz, float3(input.uv, 1.0)));
    output.lightmap_uv = input.lightmap_uv;
    output.depth_z = float2(output.position.w, world.z);
    output.world = world;
    output.normal = normal;
    output.blend = input.blend;
    output.styles = input.styles;
    output.more_styles = input.more_styles;
    output.style_step = input.style_step;
    output.bump_step = input.bump_step;
    output.bump_uv = (pc.flags & kShattered) ? input.tangent_s.xy : input.uv;
    output.tangent_s = tangent_s;
    output.tangent_t = tangent_t;
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D base_texture;
[[vk::binding(2, 0)]] Texture2D base_texture2;
[[vk::binding(3, 0)]] Texture2D lightmap;
[[vk::binding(4, 0)]] TextureCube envmap;
[[vk::binding(5, 0)]] Texture2D envmap_mask; // Raw values.
[[vk::binding(6, 0)]] Texture2D bumpmap;     // Tangent-space normal map, raw values.
[[vk::binding(7, 0)]] Texture2D detail;      // Raw values.
// OpenBL's lamp shadows (render/lamp_shadows.hpp): each casting lamp's
// depth map of the props, as it sees them.
[[vk::binding(8, 0)]] Texture2D<float> lamp_map0;
[[vk::binding(9, 0)]] Texture2D<float> lamp_map1;
[[vk::binding(10, 0)]] Texture2D<float> lamp_map2;
[[vk::binding(11, 0)]] Texture2D<float> lamp_map3;

#include "six_views.hlsli"

static const float kLampMapSize = 1024.0; // LampShadows::kSize.
static const float kBulbFace = 512.0;     // render/lamp_caster.hpp's bulb_views and bulb_corner:
static const float kBulbRim = 4.0;        // a bulb's map is six views to a layer, four in a row.

// The light lamp `i` brings to `world` (normal `n`) that props and doors keep from
// it, in the lightmaps' terms, if the lightmap's `light` there shows the
// lamp reaches it (OpenBL's: docs/RENDERING.md#lamp-shadows). Each lamp's
// nine rows: a spot's view and projection (4), origin and reach, intensity
// times its style and its fade, attenuation and inner cone (2 for a bulb),
// direction and outer cone, the projection's [2][2] and [3][2] and the
// texel (a bulb: the picture) at which the map without what the lightmaps
// hold already begins (LampShadows::Layer) and the row at which its table of
// walls does (0: it has none).
float3 lamp_blocked(uint i, Texture2D<float> map, float3 world, float3 n, float3 light) {
    const uint r = kLampShadows + i * 9;
    const float4 color = style_values[r + 5];
    if (color.w <= 0.0) {
        return 0.0;
    }
    const float4 origin = style_values[r + 4];
    float3 to = origin.xyz - world;
    const float d = length(to);
    if (d > origin.w || d < 1.0) {
        return 0.0;
    }
    to /= d;
    const float facing = dot(n, to);
    if (facing <= 0.0) {
        return 0.0;
    }
    const float4 attenuation = style_values[r + 6];
    const float4 spot = style_values[r + 7];
    float cone = 1.0;
    // (render::inner_cone: 2 is a bulb, which has none, and 4 more a wide
    // spot, whose map is six views as a bulb's.)
    if (attenuation.w != 2.0) {
        const float inner = attenuation.w > 2.5 ? attenuation.w - 4.0 : attenuation.w;
        // (The maps' compiler weighs a spot's light by the cosine from its
        // axis too, read from the lightmaps: render::spot_share.)
        const float axis = dot(-to, spot.xyz);
        cone = saturate((axis - spot.w) / max(inner - spot.w, 1e-3)) * saturate(axis);
        if (cone <= 0.0) {
            return 0.0;
        }
    }
    const float4 p = float4(world, 1.0);
    // Where it lies in the map: the picture's corner and side, the texel in
    // it, the depth along its view.
    const uint layer = (uint)style_values[r + 8].z;
    float2 corner;
    float side;
    float2 texel;
    float along;
    if (attenuation.w > 1.5) {
        const SixPlace place = six_place(world - origin.xyz, kBulbFace, kBulbRim);
        const uint picture = layer + place.view;
        corner = float2((float)(picture % 4u), (float)(picture / 4u)) * kBulbFace;
        side = kBulbFace;
        texel = place.texel;
        along = place.depth;
    } else {
        const float3 clip = float3(dot(style_values[r], p), dot(style_values[r + 1], p), dot(style_values[r + 3], p));
        const float2 uv = clip.xy / max(clip.z, 1e-3) * 0.5 + 0.5;
        if (any(uv <= 0.0) || any(uv >= 1.0)) {
            return 0.0;
        }
        corner = float2((float)layer, 0.0);
        side = kLampMapSize;
        texel = uv * kLampMapSize;
        along = clip.z;
    }
    if (along <= 4.0) {
        return 0.0;
    }
    // What the lamp brings unblocked; a lightmap well short of it means the
    // lamp does not reach here (the world's own shadow), so no prop can
    // block it. Told by the colour it falls shortest in, of those the lamp
    // has a fair part of: light only adds up, so where an orange lamp
    // reaches there is at least its red, however bright a white one beside
    // it makes the place (render::reached_share).
    const float3 full = color.rgb * (facing * cone / max(attenuation.x + attenuation.y * d + attenuation.z * d * d, 1.0));
    const float most = max(full.r, max(full.g, full.b));
    const float3 share = full >= most * 0.25 ? light / max(full, 1e-5) : 1e9;
    const float reached = smoothstep(0.5, 0.85, min(share.r, min(share.g, share.b)));
    if (reached <= 0.0) {
        return 0.0;
    }
    // Percentage-closer filtering over 4 x 4 texels, tent-weighted: what of
    // the area round the point the props are nearer the lamp than.
    const float2 depth_to_z = style_values[r + 8].xy;
    const float bias = 1.0 + along * 0.006;
    const float2 t = texel - 0.5;
    const float2 base = floor(t);
    const float2 f = t - base;
    const float wx[4] = {1.0 - f.x, 1.0, 1.0, f.x};
    const float wy[4] = {1.0 - f.y, 1.0, 1.0, f.y};
    float shadow = 0.0;
    [unroll] for (int y = 0; y < 4; ++y) {
        [unroll] for (int x = 0; x < 4; ++x) {
            const float2 q = corner + clamp(base + float2(x - 1, y - 1), 0.0, side - 1.0);
            const float depth = map.Load(int3((int2)q, 0));
            const float caster = depth <= 0.0 ? 1e9 : depth_to_z.y / (depth + depth_to_z.x);
            shadow += (caster < along - bias ? 1.0 : 0.0) * wx[x] * wy[y];
        }
    }
    shadow /= 9.0;
    if (shadow <= 0.0) {
        return 0.0;
    }
    // Behind a wall the lamp does not reach at all: there the props' shadows
    // would fall through it, wherever other lamps make the place as bright as
    // this one would (the lightmap alone cannot tell them apart).
    shadow *= light_walls_reach((uint)style_values[r + 8].w, world);
    const float fade = 1.0 - smoothstep(origin.w * 0.75, origin.w, d);
    return full * (shadow * reached * fade * color.w);
}

// How much of its baked light a surface still has the lamps of: all at its
// place in the map, and none once it has gone far from it (a cable car, a
// lift), for its light is that of where it was baked, whatever lamps it
// passes. A door stays near enough.
float light_at_home(float3 world) {
    if (pc.transform_row == 0) {
        return 1.0;
    }
    const float4 r0 = style_values[pc.transform_row];
    const float4 r1 = style_values[pc.transform_row + 1];
    const float4 r2 = style_values[pc.transform_row + 2];
    const float3 off = world - float3(r0.w, r1.w, r2.w);
    const float3 home = off.x * r0.xyz + off.y * r1.xyz + off.z * r2.xyz;
    return 1.0 - smoothstep(128.0, 192.0, distance(world, home));
}

// What the casting lamps' props keep from a surface's `light` (lightmap
// terms), left with at least a tenth of it (the light it gathers from
// everywhere else).
float3 lamp_shadowed(float3 world, float3 n, float3 light) {
    if ((pc.flags & kLampCaster) ||
        (style_values[kLampShadows + 5].w <= 0.0 && style_values[kLampShadows + 14].w <= 0.0 &&
         style_values[kLampShadows + 23].w <= 0.0 && style_values[kLampShadows + 32].w <= 0.0)) {
        return light;
    }
    // Written out: glslang drops calls made in an [unroll] loop (as shadow.hlsl found).
    float3 blocked = lamp_blocked(0, lamp_map0, world, n, light);
    blocked += lamp_blocked(1, lamp_map1, world, n, light);
    blocked += lamp_blocked(2, lamp_map2, world, n, light);
    blocked += lamp_blocked(3, lamp_map3, world, n, light);
    if (all(blocked <= 0.0)) {
        return light;
    }
    blocked *= light_at_home(world);
    // Half taking the lamps' own colour out (a warm lamp's shadow left in
    // the cool light), half darkening what is there by the same share: the
    // lamps' light is an estimate of the bake's, and where it runs over in
    // one channel the colour alone would swing to that channel's opposite.
    const float3 kLum = float3(0.3, 0.59, 0.11);
    const float share = min(dot(blocked, kLum) / max(dot(light, kLum), 1e-5), 0.9);
    return lerp(light * (1.0 - share), max(light - blocked, light * 0.1), 0.5);
}

// Where to read the lightmap for a pixel at `lm` (texels, a luxel's centre
// at a whole number) and how much each read counts: once, there, as the
// original; or OpenBL's smooth lighting (docs/RENDERING.md#smooth-lighting):
// a cubic B-spline over the 4 x 4 luxels round it, as four reads placed
// between luxels so that the bilinear filtering does the rest. Offsets from
// `lm`, in texels.
struct LightmapReads {
    float2 at[4];
    float weight[4];
};
LightmapReads lightmap_reads(float2 lm, bool cubic) {
    LightmapReads r;
    const float2 base = floor(lm);
    const float2 f = lm - base;
    const float2 g = 1.0 - f;
    const float2 w0 = g * g * g / 6.0;
    const float2 w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0;
    const float2 w3 = f * f * f / 6.0;
    const float2 w2 = 1.0 - w0 - w1 - w3;
    const float2 low = w0 + w1, high = w2 + w3;
    const float2 at_low = w1 / low - 1.0 - f, at_high = w3 / high + 1.0 - f;
    r.at[0] = cubic ? at_low : float2(0, 0);
    r.at[1] = float2(at_high.x, at_low.y);
    r.at[2] = float2(at_low.x, at_high.y);
    r.at[3] = at_high;
    r.weight[0] = cubic ? low.x * low.y : 1.0;
    r.weight[1] = cubic ? high.x * low.y : 0.0;
    r.weight[2] = cubic ? low.x * high.y : 0.0;
    r.weight[3] = cubic ? high.x * high.y : 0.0;
    return r;
}

// The original's bump basis: three directions in
// tangent space, one per directional lightmap.
static const float3 kBumpBasis[3] = {
    float3(0.816497, 0.0, 0.57735),
    float3(-0.408248, 0.707107, 0.57735),
    float3(-0.408248, -0.707107, 0.57735),
};

// The four luxels around a pixel: their world points and the bilinear
// weights the lightmap's filtering blends them by. The original works a
// dynamic light out at each luxel of the face (engine.dll 0x2006ee20) and
// the texture's filtering blends them, so its edge is soft over a luxel.
// From the pixel's lightmap texel and world derivatives (`lm`: texels, a
// luxel's centre at a whole number), a face's lightmap being an affine map
// of its plane.
struct Luxels {
    float3 at[4];
    float weight[4];
};
Luxels luxels_around(float3 world, float2 lm, float2 lm_dx, float2 lm_dy, float3 world_dx, float3 world_dy) {
    Luxels l;
    const float2 base = floor(lm);
    const float2 f = lm - base;
    const float det = lm_dx.x * lm_dy.y - lm_dx.y * lm_dy.x;
    [unroll] for (uint k = 0; k < 4; ++k) {
        const float2 corner = float2(k & 1, k >> 1);
        // The screen step reaching the luxel (lm_dx * x + lm_dy * y = d).
        const float2 d = base + corner - lm;
        const float2 step = abs(det) > 1e-12 ? float2(d.x * lm_dy.y - d.y * lm_dy.x, lm_dx.x * d.y - lm_dx.y * d.x) / det
                                             : float2(0, 0);
        l.at[k] = world + world_dx * step.x + world_dy * step.y;
        l.weight[k] = (corner.x > 0.0 ? f.x : 1.0 - f.x) * (corner.y > 0.0 ? f.y : 1.0 - f.y);
    }
    return l;
}

// The dynamic lights on a face with directional lightmaps, added to its
// luxels before they are combined, as the original's engine adds them
// (engine.dll 0x2006f3e0): each reaches its radius less its distance from
// the face's plane (r) and falls off as Quake's, 1 - d / r, d Quake's
// in-plane distance (along the face's axes, the longer plus half the
// shorter), times mat_overbright (2). The flat lightmap takes that; each
// direction that over how much the face's normal faces the light (at least
// 0.001), times how much the direction faces it (nothing when away).
// `s`, `t`, `n`: the face's unit axes and normal.
void add_bumped_dynamic_lights(Luxels lux, float3 s, float3 t, float3 n, inout float3 flat_light,
                               inout float3 direction[3]) {
    [unroll] for (uint k = 0; k < 4; ++k) {
        [unroll] for (uint d = 0; d < 4; ++d) {
            const float4 r0 = style_values[kDynamicLights + d * 4];
            if (r0.w <= 0.0 || ((uint)style_values[kDynamicLights + d * 4 + 1].w & 1u) != 0u) {
                continue;
            }
            const float3 to_light = r0.xyz - lux.at[k];
            const float above = dot(to_light, n);
            const float reach = r0.w - abs(above);
            if (reach <= 0.0) {
                continue;
            }
            const float3 along = to_light - above * n;
            const float sd = abs(dot(along, s));
            const float td = abs(dot(along, t));
            const float distance = max(sd, td) + min(sd, td) * 0.5;
            if (distance >= reach) {
                continue;
            }
            const float3 lit =
                style_values[kDynamicLights + d * 4 + 1].rgb * (2.0 * (1.0 - distance / reach) * lux.weight[k]);
            flat_light += lit;
            const float3 l = to_light * rsqrt(max(dot(to_light, to_light), 1e-6));
            const float3 facing = float3(dot(l, s), dot(l, t), dot(l, n));
            const float over = 1.0 / max(facing.z, 0.001);
            [unroll] for (uint b = 0; b < 3; ++b) {
                direction[b] += lit * (max(dot(facing, kBumpBasis[b]), 0.0) * over);
            }
        }
    }
}

// OpenBL's, with Smooth Lighting (a light's fourth row has its z over 0:
// where its rim starts, as a share of its radius; render/dynamic_light.hpp's
// kDynamicLightRim). The original's arithmetic for each kind of face, worked
// out at the pixel and not at the four luxels round it, which showed a
// bright light's end as squares of a luxel's size. A light is held to the
// most the lightmap holds (the original's 8-bit texture does that to each
// luxel) times a rim that falls from 1 where it starts to 0 at the light's
// reach, so a muzzle flash, hundreds of times past that ceiling out to its
// radius, ends in a soft round edge; a dim light is under the rim all the
// way and stays as it was. Through the rim that most turns from white to
// the light's own colour: a flash whitens what is near it and ends orange,
// as the original's does on a plain face, where its colour falls under the
// ceiling a channel at a time. It lights a face only from in front (the
// original lights both sides), and what the walls round it let it reach
// (light_walls_reach).
// The brightest a lightmap's luxel gets: the original turns light into its
// 8-bit texel by a table of 1024 steps to 1, and stops at the 4091st
// (MaterialSystem.dll 0x1000c4b7).
static const float kLightCeiling = 4091.0 / 1024.0;
// A light this far behind a face's plane still lights it (one just inside a wall).
static const float kDynamicBehind = 8.0;

#include "flash_shadow.hlsli"

// What stands round each light, a flash, lets through to the pixel
// (flash_keeps).
static float4 g_flash_keep = float4(1.0, 1.0, 1.0, 1.0);
float flash_keep(Texture2D<float> map, uint d, float3 p, float3 n) {
    return d > 3u ? 1.0 : flash_reaches(map, p - style_values[kDynamicLights + d * 4].xyz, n, n);
}
void flash_keeps(float3 p, float3 n) {
    const float4 which = float4(style_values[kDynamicLights + 3].w, style_values[kDynamicLights + 7].w,
                                style_values[kDynamicLights + 11].w, style_values[kDynamicLights + 15].w);
    if (all(which < 0.5)) {
        return;
    }
    const float first = flash_keep(lamp_map0, flash_of(which, 1.0), p, n);
    const float second = flash_keep(lamp_map1, flash_of(which, 2.0), p, n);
    g_flash_keep = flash_shares(which, first, second);
}

// The most a light of `colour` adds at `x` of its reach, its rim from `start`.
float3 dynamic_most(float3 colour, float x, float start) {
    const float rim = 1.0 - smoothstep(start, 1.0, x);
    const float most = max(colour.r, max(colour.g, colour.b));
    const float3 hue = most > 0.0 ? colour / most : float3(1, 1, 1);
    return kLightCeiling * rim * lerp(hue, float3(1, 1, 1), rim);
}

// Light `d` on a face without directional lightmaps (dynamic_world_light's
// arithmetic), at the world point `p` of a face with unit normal `n`.
float3 smooth_world_light(uint d, float3 p, float3 n) {
    const float4 r0 = style_values[kDynamicLights + d * 4];
    const float4 r1 = style_values[kDynamicLights + d * 4 + 1];
    if (r0.w <= 0.0 || ((uint)r1.w & 1u) != 0u) {
        return float3(0, 0, 0);
    }
    const float3 to_light = r0.xyz - p;
    const float d2 = dot(to_light, to_light);
    const float radius2 = r0.w * r0.w;
    if (d2 >= radius2 || dot(to_light, n) < -kDynamicBehind) {
        return float3(0, 0, 0);
    }
    if (steady_light(r1)) { // A torch: by how much the face is turned to it.
        return steady_given(r1.rgb, d2, radius2) *
               (saturate(dot(to_light, n) * rsqrt(max(d2, 1e-6))) *
                light_walls_reach((uint)style_values[kDynamicLights + d * 4 + 2].w, p) * g_flash_keep[d]);
    }
    const float x = sqrt(d2) / r0.w;
    const float3 full = r1.rgb * (d2 > 0.0 ? min(radius2 / (256.0 * d2), 2.0) : 1.0);
    // (Its last tenth fades whatever its strength: the original's ends at a step.)
    const float3 lit = min(full, dynamic_most(r1.rgb, x, style_values[kDynamicLights + d * 4 + 3].z)) *
                       saturate((1.0 - x) * 10.0);
    return lit * (light_walls_reach((uint)style_values[kDynamicLights + d * 4 + 2].w, p) * g_flash_keep[d]);
}

// Light `d` on a face with directional lightmaps (add_bumped_dynamic_lights'
// arithmetic, the distance in the face's plane the straight one and not
// Quake's, which made the pool an octagon along the face's axes).
void add_bumped_smooth_light(uint d, float3 p, float3 s, float3 t, float3 n, inout float3 flat_light,
                             inout float3 direction[3]) {
    const float4 r0 = style_values[kDynamicLights + d * 4];
    const float4 r1 = style_values[kDynamicLights + d * 4 + 1];
    if (r0.w <= 0.0 || ((uint)r1.w & 1u) != 0u) {
        return;
    }
    const float3 to_light = r0.xyz - p;
    if (steady_light(r1)) { // A torch, as on a plain face; each direction by how much it faces it.
        const float d2 = dot(to_light, to_light);
        const float3 given = steady_given(r1.rgb, d2, r0.w * r0.w);
        if (given.r <= 0.0 || dot(to_light, n) <= 0.0) {
            return;
        }
        const float3 whole = given * (light_walls_reach((uint)style_values[kDynamicLights + d * 4 + 2].w, p) * g_flash_keep[d]);
        const float3 to = to_light * rsqrt(max(d2, 1e-6));
        const float3 turned = float3(dot(to, s), dot(to, t), dot(to, n));
        flat_light += whole * turned.z;
        direction[0] += whole * max(dot(turned, kBumpBasis[0]), 0.0);
        direction[1] += whole * max(dot(turned, kBumpBasis[1]), 0.0);
        direction[2] += whole * max(dot(turned, kBumpBasis[2]), 0.0);
        return;
    }
    const float above = dot(to_light, n);
    const float reach = r0.w - abs(above);
    if (reach <= 0.0 || above < -kDynamicBehind) {
        return;
    }
    const float distance = length(to_light - above * n);
    if (distance >= reach) {
        return;
    }
    const float x = distance / reach;
    const float3 lit = min(r1.rgb * (2.0 * (1.0 - x)), dynamic_most(r1.rgb, x, style_values[kDynamicLights + d * 4 + 3].z)) *
                       (light_walls_reach((uint)style_values[kDynamicLights + d * 4 + 2].w, p) * g_flash_keep[d]);
    flat_light += lit;
    const float3 l = to_light * rsqrt(max(dot(to_light, to_light), 1e-6));
    const float3 facing = float3(dot(l, s), dot(l, t), dot(l, n));
    const float over = 1.0 / max(facing.z, 0.001);
    direction[0] += lit * (max(dot(facing, kBumpBasis[0]), 0.0) * over);
    direction[1] += lit * (max(dot(facing, kBumpBasis[1]), 0.0) * over);
    direction[2] += lit * (max(dot(facing, kBumpBasis[2]), 0.0) * over);
}

// OpenBL's surface detail: `picture` at `uv` where it is drawn larger than
// itself; `plain`, the sampler's own reading, where its texels are a pixel
// or smaller, and a blend of the two up to texels of two pixels. The
// sampler joins four texels by straight lines, which shows each as a small
// diamond and a slanting line as steps. A cubic B-spline over 16 texels has
// no such corners but is soft; a wider curve over the same texels taken from
// it gives the sharpness back (`sharpen`), kept within the texels' own range
// so that no edge gets a halo.
// `decal`: the texture ends at its sides and has an alpha that cuts. Its
// colours are read weighted by their alpha (what lies under a clear texel is
// not the picture's), and where the alpha goes from none to whole within a
// texel or two the edge is drawn that is there, seven tenths of a texel wide
// or a pixel and a half; a stain's soft rim, which takes more texels, stays soft.
float4 magnified_texel(Texture2D picture, float2 uv, float4 plain, float sharpen, bool decal) {
    float2 size;
    picture.GetDimensions(size.x, size.y);
    const float2 t = uv * size;
    const float2 across = ddx(t), down = ddy(t);
    // Texels a pixel, along the longer side of its footprint.
    const float texels = sqrt(max(dot(across, across), dot(down, down)));
    const float share = saturate(2.0 - 2.0 * texels);
    [branch] if (share <= 0.0) {
        return plain;
    }
    const float2 at = t - 0.5;
    const float2 base = floor(at);
    const float2 f = at - base;
    const int2 whole = (int2)size;
    float4 spline = 0.0, wide = 0.0, low = 1e9, high = -1e9;
    float2 slope = 0.0; // The spline's alpha's, a texel.
    float wide_sum = 0.0;
    [unroll] for (int y = -1; y < 3; ++y) {
        const float dy = (float)y - f.y, ay = abs(dy);
        const float wy = ay < 1.0 ? 2.0 / 3.0 - ay * ay + 0.5 * ay * ay * ay : pow(max(2.0 - ay, 0.0), 3.0) / 6.0;
        const float sy = sign(dy) * (ay < 1.0 ? 2.0 * ay - 1.5 * ay * ay : 0.5 * pow(max(2.0 - ay, 0.0), 2.0));
        const float qy = pow(max(1.0 - 0.25 * dy * dy, 0.0), 2.0);
        [unroll] for (int x = -1; x < 3; ++x) {
            const float dx = (float)x - f.x, ax = abs(dx);
            const float wx = ax < 1.0 ? 2.0 / 3.0 - ax * ax + 0.5 * ax * ax * ax : pow(max(2.0 - ax, 0.0), 3.0) / 6.0;
            const float sx = sign(dx) * (ax < 1.0 ? 2.0 * ax - 1.5 * ax * ax : 0.5 * pow(max(2.0 - ax, 0.0), 2.0));
            const float qx = pow(max(1.0 - 0.25 * dx * dx, 0.0), 2.0);
            int2 q = (int2)base + int2(x, y);
            q = decal ? clamp(q, int2(0, 0), whole - 1) : ((q % whole) + whole) % whole;
            float4 c = picture.Load(int3(q, 0));
            if (decal) {
                c.rgb *= c.a;
            }
            spline += c * (wx * wy);
            wide += c * (qx * qy);
            wide_sum += qx * qy;
            slope += float2(sx * wy, wx * sy) * c.a;
            low = min(low, c);
            high = max(high, c);
        }
    }
    float4 c = clamp(spline + sharpen * (spline - wide / wide_sum), low, high);
    if (decal) {
        const float3 colour = c.a > 1e-3 ? saturate(c.rgb / c.a) : plain.rgb;
        // The edge is where the alpha passes a half; how far off it is, in
        // pixels, by the alpha's slope.
        const float steep = length(slope);
        const float edge = saturate(0.5 + (c.a - 0.5) / max(steep * max(texels * 1.5, 0.7), 1e-4));
        c = float4(colour, lerp(c.a, edge, smoothstep(0.25, 0.5, steep)));
        return float4(lerp(plain.rgb, c.rgb, share), lerp(plain.a, c.a, share));
    }
    return lerp(plain, c, share);
}

// The grain of `picture` at `uv` (the tile's channels `rg`, or `ba` for a
// blend's second layer): twice, about four and fifteen times finer than the
// texture, the two channels unlike, so that they never line up. The tile's
// smaller mips are even, so each fades out by itself as its texels get
// smaller than a pixel: from the first texel over two pixels wide, all of it
// at four.
static const float kGrainFine = 4.0;
static const float kGrainFiner = 14.7;
static const float kGrainStrength = 0.6;
static const float kGrainFinerStrength = 0.3;
float surface_grain(Texture2D picture, float2 uv, bool second) {
    float2 size, tile;
    picture.GetDimensions(size.x, size.y);
    detail.GetDimensions(tile.x, tile.y);
    const float2 at = uv * size / tile;
    const float4 fine = detail.Sample(texture_sampler, at * kGrainFine) - 0.5;
    const float4 finer = detail.Sample(texture_sampler, at * kGrainFiner + 0.37) - 0.5;
    return second ? fine.b * kGrainStrength + finer.a * kGrainFinerStrength
                  : fine.r * kGrainStrength + finer.g * kGrainFinerStrength;
}

// `flags`: pc.flags (glass.hlsl leaves some out).
float4 ps_colour(VSOutput input, uint flags) {
    float4 base = base_texture.Sample(texture_sampler, input.uv);
    if (flags & kMagnify) {
        const bool decal = (flags & kMagnifyDecal) != 0;
        const float4 near = magnified_texel(base_texture, input.uv, base, 2.0, decal);
        // (A cut-out's edge is anti-aliasing's: alpha_test has it.)
        base = float4(near.rgb, decal ? near.a : base.a);
    }
    if (flags & kBlendLayers) {
        float4 other = base_texture2.Sample(texture_sampler, input.uv);
        if (flags & kMagnify) {
            other.rgb = magnified_texel(base_texture2, input.uv, other, 2.0, false).rgb;
        }
        if (flags & kGrain) {
            other.rgb *= 1.0 + surface_grain(base_texture2, input.uv, true);
            base.rgb *= 1.0 + surface_grain(base_texture, input.uv, false);
        }
        base = lerp(base, other, input.blend);
    } else if (flags & kGrain) {
        base.rgb *= 1.0 + surface_grain(base_texture, input.uv, false);
    }
    if (flags & kMultiplyLayers) {
        base *= base_texture2.Sample(texture_sampler, input.uv2);
    }
    if (flags & kAlphaTest) {
        alpha_test(base.a, pc.alpha_ref, minified(base_texture, input.uv));
    }
    if (flags & kSolidDrawn) {
        // Where the opaque pass covered the pixel whole (alpha_test).
        clip(0.5 * fwidth(base.a) + kSolidAlpha - base.a);
    }
    const float4 fog_color = style_values[kFogStart];
    const float fog = fog_amount(input.depth_z.x, input.depth_z.y, fog_color, style_values[kFogStart + 1]) *
                      (1.0 - material_param(7).w); // $nofog.
    if (flags & kModulate) {
        // The blend computes 2 * src * dst on encoded values: the original's
        // "2 x texture" in gamma space, exactly. Fog fades it to neutral (0.5).
        return float4(lerp(base.rgb, float3(0.5, 0.5, 0.5), fog), 1.0);
    }
    if (feeding_view(fog_color)) {
        return float4(feeding_light(base.rgb, fog_color, fog_color.xyz - input.world, input.normal, float3(0, 0, 1)),
                      (flags & kTranslucent) ? base.a * material_param(2).a : 1.0);
    }
    // The normal map's texel × 2 − 1, not renormalised; its alpha masks the
    // envmap. Two-layer blends use the one normal map for both layers.
    float4 bump = float4(0.0, 0.0, 1.0, 1.0);
    if (flags & kBump) {
        bump = bumpmap.Sample(texture_sampler, input.bump_uv);
        bump.xyz = bump.xyz * 2.0 - 1.0;
    }
    float3 light = float3(1.0, 1.0, 1.0);
    if (!(flags & kUnlit)) {
        // The original stores the combined lightmap in an 8-bit texture as
        // luxel^(1/2.2) / 2 and doubles it in the shader, so anything above
        // 2^2.2 saturates (docs/RENDERING.md).
        // The luxels around the pixel, for the dynamic lights (luxels_around;
        // the derivatives taken here, where every pixel of the draw is).
        float2 lightmap_size;
        lightmap.GetDimensions(lightmap_size.x, lightmap_size.y);
        const float2 lm = input.lightmap_uv * lightmap_size - 0.5;
        const float2 lm_dx = ddx(lm), lm_dy = ddy(lm);
        // The reads step from luxel to luxel, so the filtering is given the
        // coordinates' own derivatives.
        const float2 uv_dx = lm_dx / lightmap_size, uv_dy = lm_dy / lightmap_size;
        const bool cubic = (flags & kSmoothLight) != 0;
        const LightmapReads reads = lightmap_reads(lm, cubic);
        const uint read_count = cubic ? 4 : 1;
        const float3 world_dx = ddx(input.world), world_dy = ddy(input.world);
        const bool dynamic_lights = style_values[kDynamicLights].w > 0.0;
        const bool smooth_dynamic = style_values[kDynamicLights + 3].z > 0.0; // OpenBL's: at the pixel.
        const float3 face_normal = normalize(input.normal);
        if (dynamic_lights && smooth_dynamic) {
            flash_keeps(input.world, face_normal);
        }
        const bool directional = (flags & kBump) && input.bump_step > 0.0;
        float3 flat_light = float3(0, 0, 0);
        // OpenBL's contact shade: how open the place is, in the first style's alpha.
        float open = (input.styles.x < 64) ? 0.0 : 1.0;
        float3 direction[3] = {float3(0, 0, 0), float3(0, 0, 0), float3(0, 0, 0)};
        if (directional) {
            // The flat lightmap and each direction's, combined over the
            // styles. The original's lightmap textures hold the directions
            // scaled so that the three average the flat one's encoded value
            // (MaterialSystem.dll 0x1000a0d0, Source's LinearToBumpedLightmap):
            // the flat lightmap says how bright, the directions only from
            // where. Then weighted by how much the normal faces each
            // direction (clamped at 0) and averaged, on the encoded values
            // as the original's shader does.
            [unroll] for (uint k = 0; k < kFaceStyles; ++k) {
                const uint style = k < 4 ? input.styles[k] : input.more_styles[k - 4];
                if (style < 64) {
                    const float value = style_value(style);
                    const float2 uv = input.lightmap_uv + float2(input.style_step * k, 0);
                    for (uint q = 0; q < read_count; ++q) {
                        const float2 at = uv + reads.at[q] / lightmap_size;
                        const float share = value * reads.weight[q];
                        const float4 luxel = lightmap.SampleGrad(texture_sampler, at, uv_dx, uv_dy);
                        flat_light += luxel.rgb * share;
                        open += k == 0 ? luxel.a * reads.weight[q] : 0.0;
                        [unroll] for (uint b = 0; b < 3; ++b) {
                            direction[b] += lightmap.SampleGrad(texture_sampler, at + float2(input.bump_step * (b + 1), 0),
                                                                uv_dx, uv_dy).rgb * share;
                        }
                    }
                }
            }
            if (dynamic_lights && smooth_dynamic) {
                // (Each written out: glslang has lost calls made in an unrolled loop.)
                const float3 ds = normalize(input.tangent_s), dt = normalize(input.tangent_t);
                const float3 dn = face_normal;
                add_bumped_smooth_light(0, input.world, ds, dt, dn, flat_light, direction);
                add_bumped_smooth_light(1, input.world, ds, dt, dn, flat_light, direction);
                add_bumped_smooth_light(2, input.world, ds, dt, dn, flat_light, direction);
                add_bumped_smooth_light(3, input.world, ds, dt, dn, flat_light, direction);
            } else if (dynamic_lights) {
                add_bumped_dynamic_lights(luxels_around(input.world, lm, lm_dx, lm_dy, world_dx, world_dy),
                                          normalize(input.tangent_s), normalize(input.tangent_t),
                                          face_normal, flat_light, direction);
            }
        } else {
            [unroll] for (uint k = 0; k < kFaceStyles; ++k) {
                const uint style = k < 4 ? input.styles[k] : input.more_styles[k - 4];
                if (style < 64) {
                    const float2 uv = input.lightmap_uv + float2(input.style_step * k, 0);
                    const float value = style_value(style);
                    for (uint q = 0; q < read_count; ++q) {
                        const float4 luxel = lightmap.SampleGrad(texture_sampler, uv + reads.at[q] / lightmap_size, uv_dx, uv_dy);
                        flat_light += luxel.rgb * (value * reads.weight[q]);
                        open += k == 0 ? luxel.a * reads.weight[q] : 0.0;
                    }
                }
            }
            // The dynamic lights, on the luxels before the night vision and
            // the 8-bit texture's ceiling, as the original adds them.
            if (dynamic_lights && smooth_dynamic) {
                const float3 dn = face_normal;
                flat_light += smooth_world_light(0, input.world, dn);
                flat_light += smooth_world_light(1, input.world, dn);
                flat_light += smooth_world_light(2, input.world, dn);
                flat_light += smooth_world_light(3, input.world, dn);
            } else if (dynamic_lights) {
                const Luxels lux = luxels_around(input.world, lm, lm_dx, lm_dy, world_dx, world_dy);
                [unroll] for (uint k = 0; k < 4; ++k) {
                    [unroll] for (uint d = 0; d < 4; ++d) {
                        flat_light += lux.weight[k] * dynamic_world_light(style_values[kDynamicLights + d * 4],
                                                                     style_values[kDynamicLights + d * 4 + 1], lux.at[k]);
                    }
                }
            }
        }
        // The fires' wavering and the lamps' prop shadows (OpenBL's), on the
        // flat lightmap, any directions scaled with it. (Here for both kinds
        // of face: it is long, and written twice the driver's compiling took
        // seconds more.)
        const float3 shadowed = lamp_shadowed(input.world, face_normal, fire_moved(input.world, face_normal, flat_light)) *
                                contact_shade(open, style_values[kContactShade].w);
        if (directional) {
            const float3 k = float3(flat_light.x > 0.0 ? shadowed.x / flat_light.x : 1.0,
                                    flat_light.y > 0.0 ? shadowed.y / flat_light.y : 1.0,
                                    flat_light.z > 0.0 ? shadowed.z / flat_light.z : 1.0);
            flat_light = shadowed;
            direction[0] *= k;
            direction[1] *= k;
            direction[2] *= k;
            const float3 n = bump.xyz;
            const float3 w = saturate(float3(dot(n, kBumpBasis[0]), dot(n, kBumpBasis[1]), dot(n, kBumpBasis[2])));
            const float3 goal = pow(min(night_vision(flat_light), kLightCeiling), 1.0 / 2.2);
            const float3 mean = (direction[0] + direction[1] + direction[2]) / 3.0;
            // A channel none of the three has is left dark, as the original leaves it.
            const float3 correction = float3(mean.x > 0.0 ? goal.x / mean.x : 0.0, mean.y > 0.0 ? goal.y / mean.y : 0.0,
                                             mean.z > 0.0 ? goal.z / mean.z : 0.0);
            float3 encoded_light = float3(0, 0, 0);
            [unroll] for (uint b = 0; b < 3; ++b) {
                encoded_light += w[b] * min(direction[b] * correction, 2.0);
            }
            light = pow(encoded_light / max(w.x + w.y + w.z, 1e-4), 2.2) * pc.light_scale;
        } else {
            light = min(night_vision(shadowed), kLightCeiling) * pc.light_scale;
        }
        light = max(light, 0.0);
    }
    float4 tint = material_param(2); // $color, $alpha.
    if (pc.entity_color != 0) {
        tint.rgb = to_linear(float3(pc.entity_color & 255, (pc.entity_color >> 8) & 255, (pc.entity_color >> 16) & 255) / 255.0);
    }
    const float3 albedo = to_linear(base.rgb);
    float3 color = albedo * tint.rgb * light;
    if (flags & kSelfIllum) {
        color = lerp(color, albedo * material_param(3).rgb, base.a);
    }
    float3 encoded = to_gamma(color);
    float crack_alpha = 1.0;
    if (flags & kShattered) {
        // lrp r1, c3 (0.3), c1 (0.5), t1 on the lightmap stored at half, then x2.
        const float4 crack = detail.Sample(texture_sampler, input.bump_uv);
        const float3 lit = pow(max(light, 0.0), 1.0 / 2.2) * 0.7 + 0.3;
        encoded = saturate(to_gamma(albedo * tint.rgb) * crack.rgb * lit);
        crack_alpha = crack.a;
    } else if (flags & kDetail) {
        encoded = apply_detail(encoded, detail.Sample(texture_sampler, input.bump_uv * material_param(7).y).rgb);
    }
    // The environment map is added after lighting (so dark rooms still shine),
    // reflected about the surface normal.
    if ((flags & kEnvmap) && (flags & kBump)) {
        // About the bumped normal, in the face's tangent frame (texture u, v,
        // normal). The normal map's alpha is the mask, whatever the material
        // names, applied before the tint and contrast.
        const float3 normal = bump.x * input.tangent_s + bump.y * input.tangent_t + bump.z * normalize(input.normal);
        const float4 tone = material_param(6);
        const float blur = envmap_blur(envmap, material_param(7).z, saturate(bump.a * max(tone.r, max(tone.g, tone.b))));
        const float3 n = normalize(normal), to_eye = style_values[kEye].xyz - input.world;
        const float3 env =
            envmap.SampleBias(texture_sampler, in_room(input.world, 2.0 * dot(n, to_eye) * n - to_eye), blur).rgb;
        encoded = saturate(encoded + envmap_term(env * bump.a, tone, material_param(7).x));
    } else if (flags & kEnvmap) {
        const float3 n = normalize(input.normal), to_eye = style_values[kEye].xyz - input.world;
        encoded = add_envmap_along(encoded, in_room(input.world, 2.0 * dot(n, to_eye) * n - to_eye), envmap, envmap_mask,
                                   texture_sampler, input.uv, base.a, (flags >> kEnvmapMaskShift) & 3, material_param(6),
                                   material_param(7).x, material_param(7).z);
    }
    // Additive surfaces fade out in fog; the rest blend towards its colour.
    const float3 result = (flags & kAdditive) ? encoded * (1.0 - fog) : fogged(encoded, fog_color, fog);
    if (!(flags & (kTranslucent | kAdditive | kUnlit))) {
        gives_back(result, (flags & kSelfIllum) ? base.a : 0.0);
    }
    // Opaque materials drawn translucent (area portal windows) fade by opacity alone.
    const float alpha = (flags & kOpacityOnly) ? 1.0 : base.a * tint.a * crack_alpha;
    return float4(result, (flags & kTranslucent) ? alpha * pc.opacity : 1.0);
}

float4 ps_main(VSOutput input) : SV_Target {
    return with_coverage(ps_colour(input, pc.flags));
}
