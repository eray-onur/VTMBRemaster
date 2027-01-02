// Colour encoding: pure gamma 2.2, as the original's shaders use. Textures,
// the window and render targets are plain 8-bit formats holding encoded
// values, so filtering and blending happen on encoded values, as in the
// original game. Shaders decode a texture's colour with to_linear where it is
// lit (light is linear), and write to_gamma of the result (docs/RENDERING.md).

// Distance fog (worldspawn fogenable/fogcolor/fogstart/fogend, or the
// sky_camera's own for the 3D skybox): linear in view depth, blended on
// encoded colour like the original's fixed-function fog. Settings come as
// two float4: (colour rgb encoded 0-1, mode) and (start, end, water z, eye z).
// Mode 0: no fog; 1: distance fog; 2: water fog, for what lies below a water
// surface seen from above, and for everything seen from below it: the
// distance counts only the part of the view ray below the water (z < water
// z), as in the original's vertex shaders.
float fog_amount(float view_depth, float world_z, float4 fog_color, float4 fog_range) {
    if (fog_color.a < 0.5 || fog_range.y <= fog_range.x) {
        return 0.0;
    }
    if (fog_color.a > 1.5) {
        // The fraction of the ray from the eye (z = fog_range.w) to the point below the surface.
        const float under = (fog_range.z - min(world_z, fog_range.w)) / max(abs(fog_range.w - world_z), 1e-3);
        return saturate((view_depth * saturate(under) - fog_range.x) / (fog_range.y - fog_range.x));
    }
    // One straight line, a start behind the eye included: measured in the
    // original on every pixel of ch_hub_1's street (docs/RENDERING.md#fog-from-behind-the-eye).
    return saturate((view_depth - fog_range.x) / (fog_range.y - fog_range.x));
}

// The feeding view (docs/RENDERING.md#feeding-view): in place of the fog,
// mode 3 (in grey) or 4 (in colour), its colour the light's origin and its
// range zero, so that nothing is fogged.
bool feeding_view(float4 fog_color) {
    return fog_color.a > 2.5;
}

// The original's desaturatespotlight and colorspotlight shaders
// (stdshader_dx8.dll), on encoded values: the texture, or its brightness,
// by how much the surface's normal `n` faces the light and by the
// effects/spotlight texture cast down from it, 1.2 units wide for each unit
// below. `to_light`: from the point to the light's origin; `up`: the
// world's, in the same space.
float3 feeding_light(float3 encoded, float4 fog_color, float3 to_light, float3 n, float3 up) {
    // effects/spotlight's brightness from its middle to its edge, 1/16 of
    // the way each (it is round).
    static const float kSpot[17] = {1.0,   1.0,   1.0,   1.0,   1.0,   1.0,   0.976, 0.937, 0.878,
                                    0.788, 0.678, 0.541, 0.373, 0.204, 0.063, 0.008, 0.0};
    const float below = dot(to_light, up);
    if (below <= 0.0) {
        return float3(0, 0, 0);
    }
    const float r = length(to_light - up * below) / (0.6 * below) * 16.0;
    if (r >= 16.0) {
        return float3(0, 0, 0);
    }
    const uint k = (uint)r;
    const float spot = lerp(kSpot[k], kSpot[k + 1], r - (float)k);
    const float grey = dot(encoded, float3(0.299, 0.587, 0.114));
    const float3 c = fog_color.a > 3.5 ? encoded : float3(grey, grey, grey);
    return c * (max(dot(normalize(n), normalize(to_light)), 0.0) * spot);
}

// Drawn into a float target (OpenBL's tone mapping: rhi::Device::
// create_render_target, docs/RENDERING.md#tone-mapping): what is written may
// be brighter than white, so it is not clamped; the tone mapping pass brings
// it into the window's range.
[[vk::constant_id(1)]] const bool kFloatTarget = false;

float3 to_gamma(float3 c) {
    return pow(kFloatTarget ? max(c, 0.0) : saturate(c), 1.0 / 2.2);
}

float3 to_linear(float3 encoded) {
    return pow(saturate(encoded), 2.2);
}

// Opaque and alpha-blended output: towards the fog colour.
float3 fogged(float3 encoded, float4 fog_color, float amount) {
    return lerp(encoded, fog_color.rgb, amount);
}

// Environment map term, on encoded colour as in the original: the cube map's
// colour times $envmaptint, then $envmapcontrast (towards its square) and
// $envmapsaturation (from grey). `tint_contrast`: tint rgb, contrast.
float3 envmap_term(float3 encoded_env, float4 tint_contrast, float saturation) {
    float3 c = encoded_env * tint_contrast.rgb;
    c += tint_contrast.a * (c * c - c);
    const float grey = dot(c, float3(1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0));
    return lerp(float3(grey, grey, grey), c, saturation);
}

// OpenBL's alpha to coverage (rhi::PipelineDesc::alpha_to_coverage): true
// in an opaque pipeline drawn multisampled. Alpha-tested texels then cover
// as many of a pixel's samples as their alpha is past the reference, over
// the width of a pixel (sharpened, so a texture's edge stays where the
// test puts it), in place of all or none; ps_main returns coverage() as
// its alpha.
[[vk::constant_id(0)]] const bool kAlphaToCoverage = false;
static float g_coverage = 1.0;
// How far `picture` is drawn smaller than itself at this pixel: 0 with a
// texel a pixel long or more, 1 from two texels a pixel on, along the longer
// side of the pixel's footprint (render/thin_things.hpp's minified).
float minified(Texture2D picture, float2 uv) {
    float2 texels;
    picture.GetDimensions(texels.x, texels.y);
    const float2 across = ddx(uv) * texels, down = ddy(uv) * texels;
    return saturate(sqrt(max(dot(across, across), dot(down, down))) - 1.0);
}
// `reference` of 1 or more: the reference is that less 1 and the cut-out
// covers by share as well (OpenBL's thin things; docs/RENDERING.md#thin-things,
// render/thin_things.hpp has the same arithmetic). Where its texture is drawn
// smaller than itself (`minify`, minified's) a pixel takes in several texels
// and the filtered alpha is the share of them that are solid; the sharpened
// edge gives a share under the reference no cover at all, so a fence's wires
// seen along the fence go out together. There the pixel is covered by that
// share (half cover at the reference, so the alpha itself at a reference of
// a half), where it is flat: beside an edge the picture resolves, where at
// its slope the share is none within a pixel, the sharpened edge is right
// and stands alone. The sharpened edge is never taken from.
void alpha_test(float alpha, float reference, float minify) {
    const bool by_share = reference >= 1.0;
    const float at = by_share ? reference - 1.0 : reference;
    if (kAlphaToCoverage) {
        g_coverage = saturate((alpha - at) / max(fwidth(alpha), 1e-4) + 0.5);
        if (by_share) {
            const float share = 0.5 * min(alpha, at) / max(at, 1e-4);
            const float flat = saturate(share / max(fwidth(share), 1e-4) - 1.0);
            g_coverage = max(g_coverage, share * minify * flat);
        }
        clip(g_coverage - 1.0 / 255.0);
    } else {
        clip(alpha - at);
    }
}
// The rest of a material whose solid part alpha_test drew at `reference`
// (OpenBL's hair in two parts; render/hair_parts.hpp): every pixel where that
// draw's cover may not be whole, so that the two leave no gap. This draw is
// blended, so it is never alpha to coverage itself and takes the wider edge
// always; where both draw, the blend lies over its own colour.
void fringe_test(float alpha, float reference) {
    clip(reference + 0.5 * max(fwidth(alpha), 1e-4) - alpha);
}
// OpenBL's glow from what lights itself (docs/RENDERING.md#what-glows): what an
// opaque surface only gives back of the light on it (`glows`: the share of it
// that lights itself, by its self-illumination mask) is brightness the bloom
// may hold back. In a float target it is written as alpha over 1, as much as
// the bloom would take of it (the program's kBloomThreshold, bloom.hlsl's kBloomCap): what is
// blended over the surface covers it by its own alpha, and light added over it
// (a flame, a lamp's halo) leaves it, and so glows whole.
static const float kGlowStart = 0.7;
static const float kGlowMost = 0.6;
static float g_held = 0.0;
void gives_back(float3 encoded, float glows) {
    if (kFloatTarget) {
        g_held = clamp(max(encoded.r, max(encoded.g, encoded.b)) - kGlowStart, 0.0, kGlowMost) * saturate(1.0 - glows);
    }
}
float4 with_coverage(float4 colour) {
    if (kAlphaToCoverage) {
        // (Over 1 covers every sample, as 1 does.)
        return float4(colour.rgb, g_coverage >= 1.0 ? 1.0 + g_held : g_coverage);
    }
    return float4(colour.rgb, colour.a + g_held);
}

// The samples a draw covers in a LOD blend (OpenBL's; render/model_lod.hpp's
// LodBlend): `share` is the next LOD's part of them in 64ths (0: no blend,
// all of them), `next` whether this draw is that LOD. Each pixel's noise
// (interleaved gradient noise, steady from frame to frame) is offset for
// each sample by bit-reversed eighths, so the first two, four or eight
// samples spread evenly whatever the anti-aliasing. The next LOD takes the
// samples whose value is under its share, the other the rest: never both,
// never neither. Single-sampled, the pixel as a whole.
uint lod_samples(float2 position, uint share, bool next) {
    if (share == 0) {
        return 0xFFFFFFFFu;
    }
    const float t = (float)share / 64.0;
    const float2 pixel = floor(position);
    const float noise = frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
    static const float kOrder[8] = {0.0, 0.5, 0.25, 0.75, 0.125, 0.625, 0.375, 0.875};
    uint mask = 0;
    for (uint k = 0; k < 8; ++k) {
        if ((frac(noise + kOrder[k]) < t) == next) {
            mask |= 1u << k;
        }
    }
    return mask;
}

// OpenBL's (docs/RENDERING.md#cubemaps-drawn-from-the-map): how many mips
// down a reflection of `strength` (its mask times its tint, 0 to 1) is read
// in a cubemap drawn again from the map. The stored cubemaps are 32 a side,
// everything in them a smear, and the maps' materials were given their
// reflections over that smear: drawn at 256, the sheen of vinyl, plaster and
// wood turns into a mirror's picture. A strong reflection (glass, chrome:
// from kCrispReflection) is read as drawn; a weak one (up to
// kSoftReflection) as many mips down as bring it to the stored size and
// kSoftBeyond more (a clean picture at the stored size still shows more
// than the compiler's smear did), so it is a sheen, as the original shows.
// `soften`: MaterialParams' (the mips between the drawn size and the stored;
// 0 for a cubemap as stored), held to the size the cube bound really has (a
// model with no cubemap near it takes the stored default). Under 0: a sheen
// however strong it is, by so many mips from the stored size (a forced
// material blended thinly over a body: CharacterRenderer).
static const float kSoftReflection = 0.35;
static const float kCrispReflection = 0.7;
static const float kSoftBeyond = 1.0;
static const float kStoredCubemapSize = 32.0;

float envmap_blur(TextureCube cube, float soften, float strength) {
    if (soften == 0.0) {
        return 0.0;
    }
    uint width, height;
    cube.GetDimensions(width, height);
    if (soften < 0.0) {
        return log2(max(float(width) / kStoredCubemapSize, 1.0)) - soften;
    }
    const float mips = min(soften, log2(max(float(width) / kStoredCubemapSize, 1.0)));
    if (mips <= 0.0) {
        return 0.0;
    }
    return (mips + kSoftBeyond) * (1.0 - smoothstep(kSoftReflection, kCrispReflection, strength));
}

// The cube map's encoded colour seen along the eye vector reflected about
// `normal` (both world space; `normal` need not be unit length), `blur`
// mips down (envmap_blur).
float3 envmap_reflection(float3 normal, float3 to_eye, TextureCube cube, SamplerState s, float blur) {
    const float3 n = normalize(normal);
    const float3 r = 2.0 * dot(n, to_eye) * n - to_eye;
    return cube.SampleBias(s, r, blur).rgb;
}

// OpenBL's room reflections (docs/RENDERING.md#room-reflections;
// render/room_box.hpp has the same as room_direction, and what the rows
// hold): which way the cubemap at a box's origin has what a line from
// `world` along `direction` meets on the box. A point outside the box keeps
// its direction, over 24 units.
float3 room_direction(float3 world, float3 direction, float4 origin, float4 low, float4 high) {
    const float2x2 turn = float2x2(low.w, high.w, -high.w, low.w);
    const float3 r = normalize(direction);
    const float3 from = world - origin.xyz;
    const float3 p = float3(mul(turn, from.xy), from.z);
    float3 d = float3(mul(turn, r.xy), r.z);
    const float3 past = max(p - high.xyz, -p - low.xyz);
    const float share = origin.w * saturate(1.0 - max(past.x, max(past.y, past.z)) / 24.0);
    d = float3(abs(d.x) < 1e-5 ? 1e-5 : d.x, abs(d.y) < 1e-5 ? 1e-5 : d.y, abs(d.z) < 1e-5 ? 1e-5 : d.z);
    const float3 to = ((d > 0.0 ? high.xyz : -low.xyz) - p) / d;
    return r * max(min(to.x, min(to.y, to.z)), 1.0) + from * share;
}

// Adds the environment map to encoded colour, looked up along `reflected`
// (world space); the mask comes from
// `mask_mode` (0 none, 1 mask texture colour, 2 1 - base alpha, 3 mask
// texture alpha). `tone`: $envmaptint rgb and contrast; `saturation`;
// `soften`: envmap_blur's.
float3 add_envmap_along(float3 encoded, float3 reflected, TextureCube cube, Texture2D mask_texture, SamplerState s,
                        float2 uv, float base_alpha, uint mask_mode, float4 tone, float saturation, float soften) {
    float3 mask = float3(1, 1, 1);
    if (mask_mode == 1) {
        mask = mask_texture.Sample(s, uv).rgb;
    } else if (mask_mode == 2) {
        mask = (1.0 - base_alpha).xxx;
    } else if (mask_mode == 3) {
        mask = mask_texture.Sample(s, uv).aaa;
    }
    const float strength = saturate(max(mask.r, max(mask.g, mask.b)) * max(tone.r, max(tone.g, tone.b)));
    const float3 env = cube.SampleBias(s, reflected, envmap_blur(cube, soften, strength)).rgb;
    return saturate(encoded + envmap_term(env, tone, saturation) * mask);
}

// The same, the eye vector reflected about `normal` (both world space).
float3 add_envmap(float3 encoded, float3 normal, float3 to_eye, TextureCube cube, Texture2D mask_texture,
                  SamplerState s, float2 uv, float base_alpha, uint mask_mode, float4 tone, float saturation,
                  float soften) {
    const float3 n = normalize(normal);
    return add_envmap_along(encoded, 2.0 * dot(n, to_eye) * n - to_eye, cube, mask_texture, s, uv, base_alpha, mask_mode,
                            tone, saturation, soften);
}

// A model's bumped normal (unit) from the normal map's texel x 2 - 1 in the
// vertex's tangent frame, as vertexlit_and_unlit_generic_bump does:
// binormal = cross(normal, tangent) x handedness. Compiled tangents are not
// always unit or perpendicular to the normal, and are zero where the texture
// coordinates collapse; those keep the normal.
float3 bumped_normal(float3 texel, float3 normal, float4 tangent) {
    const float3 n = normalize(normal);
    float3 t = tangent.xyz - n * dot(n, tangent.xyz);
    if (dot(t, t) < 1e-8) {
        return n;
    }
    t = normalize(t);
    const float3 b = cross(n, t) * tangent.w;
    const float3 bumped = texel.x * t + texel.y * b + texel.z * n;
    return dot(bumped, bumped) > 1e-8 ? normalize(bumped) : n;
}

// A vector's direction; (0, 0, 1) for one of no length (an interpolated
// normal between two opposed ones).
float3 direction_of(float3 v) {
    const float l2 = dot(v, v);
    return l2 > 1e-12 ? v * rsqrt(l2) : float3(0, 0, 1);
}

// What is left of a model's light at the squared distance `d2` of a range's
// square `range2`. A light stops at its range, a step that lies across a
// surface lit at each pixel: `eased` (OpenBL's Model Lighting) brings it to
// nothing over the last tenth of the range.
float within_range(float d2, float range2, bool eased) {
    if (d2 > range2) {
        return 0.0;
    }
    return eased ? saturate((1.0 - d2 / range2) / 0.19) : 1.0;
}

// One of a model's two local lights (4 float4, packed by pack_local_lights in
// prop_lighting.hpp) at a model-space point with unit normal `n`, as the
// original's model vertex shaders light it: colour x max(n.l, 0) /
// (constant + linear d + quadratic d^2), times saturate(cos x scale - outer x
// scale)^exponent for spots, and nothing beyond the light's range (r0.w, its
// square; within_range), as the original's static-prop bake has it. Plain
// Lambert, where the original's shaders take (n.l x 0.5 + 0.5)^2: see
// docs/RENDERING.md#models-vertexlitgeneric.
float3 local_light(float4 r0, float4 r1, float4 r2, float4 r3, float3 position, float3 n, bool eased) {
    if (r1.w < 0.5) {
        return float3(0, 0, 0);
    }
    if (r1.w < 1.5) { // Directional: r0 is the direction to the light.
        return r1.rgb * max(dot(n, r0.xyz), 0.0);
    }
    float3 to_light = r0.xyz - position;
    const float d2 = dot(to_light, to_light);
    const float within = r0.w > 0.0 ? within_range(d2, r0.w, eased) : 1.0;
    if (within <= 0.0) {
        return float3(0, 0, 0);
    }
    to_light /= max(sqrt(d2), 1e-3);
    const float d = max(sqrt(d2), 1.0);
    float scale = within / max(dot(r2.xyz, float3(1.0, d, d * d)), 1.0);
    if (r1.w > 2.5) {
        scale *= pow(saturate(dot(r3.xyz, -to_light) + r3.w), r2.w);
    }
    return r1.rgb * scale * max(dot(n, to_light), 0.0);
}

// One of the dynamic lights (render/dynamic_light.hpp; 2 float4: position
// and radius, linear colour; radius 0: none) on a world face's luxels, as
// the original's engine adds it to a face without directional lightmaps
// (engine.dll 0x2006ee20): within the radius, on either side of the face,
// colour x min(2, minlight x radius^2 / d^2), its minlight 1/256 (the least
// it takes; the game's lights set none), and the colour where d is 0.
float3 dynamic_world_light(float4 r0, float4 r1, float3 position) {
    if (r0.w <= 0.0 || ((uint)r1.w & 1u) != 0u) { // None, or not on the world (r1.w: 1).
        return float3(0, 0, 0);
    }
    const float3 to_light = r0.xyz - position;
    const float d2 = dot(to_light, to_light);
    const float r2 = r0.w * r0.w;
    if (d2 >= r2) {
        return float3(0, 0, 0);
    }
    return r1.rgb * (d2 > 0.0 ? min(r2 / (256.0 * d2), 2.0) : 1.0);
}

// OpenBL's contact shade (docs/RENDERING.md#contact-shade): the share of the
// light from all round that is left at a place so open (render/openness.hpp);
// `laid`: how much of the shade is laid on.
float contact_shade(float open, float laid) {
    open = saturate(open);
    return lerp(1.0, 0.25 + 0.75 * open * open, laid);
}

// The most light a model takes: 2 as the original's vertex shaders encode it
// (docs/RENDERING.md#muzzle-flash-light), as the lightmaps' ceiling. Past it
// all three channels come down together, so its hue stays: a flash a
// thousand times too bright for the screen colours a face, and does not
// bleach it. (prop_lighting.hpp's held_model_light, for the tests.)
static const float kModelCeiling = 4.59479;
float3 held_model_light(float3 light) {
    const float most = max(light.r, max(light.g, light.b));
    return most > kModelCeiling ? light * (kModelCeiling / most) : light;
}

// OpenBL's: a steady light, a torch that is carried, and what it gives at a
// distance, the same on walls and on models (render/dynamic_light.hpp's
// steady_given, line for line).
bool steady_light(float4 r1) {
    return ((uint)r1.w & 4u) != 0u;
}
float3 steady_given(float3 color, float d2, float r2) {
    if (d2 >= r2) {
        return float3(0, 0, 0);
    }
    const float near = (20.0 / 256.0) * r2; // kSteadyNear.
    const float x = d2 / r2;
    const float end = 1.0 - x * x;
    const float3 given = color * (near / (d2 + near) * end * end);
    return given / (1.0 + max(given.r, max(given.g, given.b)) / 1.6); // kSteadyMost.
}

// One of the dynamic lights on a model, as the original's engine hands a
// dlight to its models (engine.dll 0x200ab7e0): a point light whose
// quadratic attenuation is 1 / (radius^2 x minlight), its minlight 20/256
// (the least it takes), lit as a local light is (local_light: divided by the
// attenuation, at most 1; by how much the normal faces it), nothing beyond
// the radius (the light's range; within_range). A spot (cone.y, the cosine
// of half its outer cone, over -2; a light_dynamic's) lights only within its
// cone along spot.xyz, fully within the inner one (cone.x), fading between
// the two. `eased` (OpenBL's Model Lighting, at each pixel): what the light
// gives is held to the most a model takes before it is turned by the normal,
// and falls to nothing over the last quarter of its radius, as on the world;
// else a flash's light went from whole to none in a line across a face.
float3 dynamic_model_light(float4 r0, float4 r1, float4 spot, float4 cone, float3 position, float3 n, bool eased) {
    if (r0.w <= 0.0 || ((uint)r1.w & 2u) != 0u) { // None, or not on the models (r1.w: 2).
        return float3(0, 0, 0);
    }
    float3 to_light = r0.xyz - position;
    const float d2 = dot(to_light, to_light);
    const float r2 = r0.w * r0.w;
    const float within = within_range(d2, r2, eased);
    if (d2 >= r2 || within <= 0.0) {
        return float3(0, 0, 0);
    }
    to_light /= max(sqrt(d2), 1e-3);
    if (steady_light(r1)) {
        return steady_given(r1.rgb, d2, r2) * max(dot(n, to_light), 0.0);
    }
    float3 given = r1.rgb / max(max(d2, 1.0) / (r2 * (20.0 / 256.0)), 1.0);
    float scale = within;
    if (eased) {
        given = held_model_light(given);
        scale = 1.0 - smoothstep(0.75, 1.0, sqrt(d2 / r2));
    }
    if (cone.y > -1.5) {
        scale *= saturate((dot(spot.xyz, -to_light) - cone.y) / max(cone.x - cone.y, 1e-4));
    }
    return given * scale * max(dot(n, to_light), 0.0);
}

// $detail: the original multiplies the encoded colour by 2 x the detail
// texel (a mid-grey detail leaves it unchanged), on encoded values.
float3 apply_detail(float3 encoded, float3 detail_texel) {
    return saturate(encoded * 2.0 * detail_texel);
}

// Character shadows' depth maps (docs/RENDERING.md#character-shadows): the
// distance from the light along its view (clip w), up to this many units,
// in 24 bits over an 8-bit target's red, green and blue (alpha 1 where the
// character is). character_renderer.cpp's kShadowDepthRange.
static const float kShadowDepthRange = 16384.0;
float4 encode_shadow_depth(float depth) {
    const uint d = (uint)(saturate(depth / kShadowDepthRange) * 16777215.0);
    return float4(float((d >> 16) & 255u), float((d >> 8) & 255u), float(d & 255u), 255.0) / 255.0;
}
// Four texels' depths from their gathered red, green and blue.
float4 decode_shadow_depth(float4 r, float4 g, float4 b) {
    const uint4 d = ((uint4)round(r * 255.0) << 16) | ((uint4)round(g * 255.0) << 8) | (uint4)round(b * 255.0);
    return (float4)d * (kShadowDepthRange / 16777215.0);
}
