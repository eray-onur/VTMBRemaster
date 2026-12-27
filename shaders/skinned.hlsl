// Skinned (animated) studio models. Per-draw shader data holds the ambient
// cube (6 float4; cube_light), the fog (2), one 3x4 skinning matrix per bone (3
// float4 rows each), then a material params row per mesh (8 float4: texture
// transform u and v rows, colour and alpha, self-illumination tint, ...;
// MaterialParams), then the optional blocks named in the push constants.

#include "color.hlsli"

struct PushConstants {
    float4x4 mvp;
    float alpha_ref;
    uint flags;
    uint params_row; // Element where this mesh's material params start.
    uint flex_base;  // Element of flex slot 0's offsets (position, normal: 2 float4 per slot); 0 when no flex is active.
    float4 model_z;  // Model-to-world z row, for water fog.
    uint cloth_base;  // Element of cloth particle 0's position (float4 per particle); 0: no cloth.
    uint cloth_count; // Particles; their normals follow the positions.
    uint envmap_block; // Element of the eye (xyz), then the model-to-world rows (3); 0: none.
    uint lights_block; // Element of the local lights (kLocalLights x 4 float4; local_light in color.hlsli),
                       // then the dynamic lights (4 x 4 float4, model space; dynamic_model_light), then
                       // the eye in model space (1) and the wetness (1); 0: none.
    float4 overlay;    // kOverlay: with a 1, the colour drawn, whatever the material; with a 0, the
                       // material's own lit colour times it.
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

[[vk::binding(0, 1)]] StructuredBuffer<float4> shader_data;

static const uint kAlphaTest = 1;
static const uint kPixelLight = 2;      // OpenBL's Model Lighting: lit at each pixel, the lights' ranges eased.
static const uint kUnlit = 4;
static const uint kSelfIllum = 8;
static const uint kTranslucent = 16;
static const uint kEyes = 32;
static const uint kAdditive = 128;
static const uint kEnvmap = 256;
static const uint kEnvmapMaskShift = 9; // 2 bits, as for the world.
static const uint kBump = 2048;         // $bumpmap: light and reflect about the bumped normal.
static const uint kDetail = 8192;       // $detail, at the untransformed coordinates times $detailscale.
static const uint kShadowBuild = 16384; // The character's depth from a light, for its shadow (encode_shadow_depth).
static const uint kFade = 32768;        // Fading out (the player near the camera): alpha from the colour's alpha.
static const uint kIrisProjected = 65536; // Eyes: the iris's u and v rows over model space in material params 4 and 5.
static const uint kOverlay = 131072;      // The body again in one colour (a discipline's highlight), blended over itself.
static const uint kModulate = 262144;     // A DecalModulate decal on the body: the blend makes 2 x texture x what is there.
// A Refract material over the body (Blood Shield): what is behind, a copy of
// the frame in the iris slot, bent by the dudv map in the base slot (overlay:
// 1 / width, 1 / height, the offset in pixels for a full dudv, the element of
// the tint row), times the tint, the reflection added.
static const uint kRefract = 524288;
// Burning to ash (render fx 27; stdshader_dx8's BurnPeel, ps_1_1): overlay.x
// the fade, the burn noise in the detail slot. alpha = fade x base alpha +
// noise alpha; over 0.5 the skin, else the noise's charred colour; at 0.35
// or less nothing (the shader's alpha test, greater than 0.35).
static const uint kBurn = 1048576;
// OpenBL's skin and eyes shading (docs/RENDERING.md#skin-and-eyes): lit at
// each pixel, the eye in model space after the dynamic lights.
static const uint kSkin = 2097152;
static const uint kSkinHead = 4194304; // A head or face: skin all over.
static const uint kWet = 8388608;      // OpenBL's wet characters: a character's skin, clothes or hair.
static const uint kHair = 16777216;    // With kWet: hair.
// The LOD blend (OpenBL's; render/model_lod.hpp's LodBlend), as the props'
// (prop.hlsl): 6 bits, the next LOD's share of the samples in 64ths (0: no
// blend); kLodNext: this draw is that LOD's.
static const uint kLodBlendShift = 25;
static const uint kLodNext = 1u << 31;

// Iris size as a fraction of the eye mesh's UV square, measured on the
// original (the iris spans about 0.58 of the eye opening; docs/RENDERING.md).
static const float kIrisSize = 0.58;
static const uint kFogStart = 6;
static const uint kBoneBase = 8;
// In the lights block: the local lights (the lighting's two; with OpenBL's
// Model Lighting also those fading out as others take their place, each at
// its weight: render::EasedLighting), the dynamic lights, the eye, the wetness.
static const uint kLocalLights = 4;
static const uint kDynamicRow = kLocalLights * 4;
static const uint kEyeRow = kDynamicRow + 16;
static const uint kWetRow = kEyeRow + 1;

struct VSInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
    [[vk::location(2)]] float3 normal : NORMAL;
    [[vk::location(3)]] uint4 bones : BLENDINDICES;
    [[vk::location(4)]] float4 weights : BLENDWEIGHT;
    [[vk::location(5)]] float flex_slot : TEXCOORD1; // -1: no flex moves this vertex.
    // Cloth: ±(particle + 1), negative for the back of a double-sided card; 0: skinned.
    [[vk::location(6)]] float cloth : TEXCOORD2;
    [[vk::location(7)]] float4 tangent : TANGENT; // Texture u axis; w: binormal = cross(normal, tangent) * w.
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float3 light : COLOR0;
    [[vk::location(2)]] float2 depth_z : TEXCOORD1; // View depth, world z (for fog).
    [[vk::location(3)]] float3 world : TEXCOORD2;      // World position and normal (envmaps only).
    [[vk::location(4)]] float3 world_normal : NORMAL;
    [[vk::location(5)]] float3 model_normal : TEXCOORD3; // Skinned; for bump-mapped materials.
    [[vk::location(6)]] float4 model_tangent : TANGENT;
    [[vk::location(7)]] float3 model_position : TEXCOORD4; // Skinned; for bump-mapped materials.
    [[vk::location(8)]] float2 detail_uv : TEXCOORD5;
};

// The ambient cube's light for a unit model-space normal. The cube lies
// along the axes its faces' fourth floats give over the model's (x in the
// first three, y in the last three, z their cross product): the model's own,
// or with OpenBL's Model Lighting the world's, so that the light stays where
// it is as the model turns.
float3 cube_light(float3 n) {
    const float3 x = float3(shader_data[0].w, shader_data[1].w, shader_data[2].w);
    const float3 y = float3(shader_data[3].w, shader_data[4].w, shader_data[5].w);
    const float3 a = float3(dot(x, n), dot(y, n), dot(cross(x, y), n));
    const float3 a2 = a * a;
    return a2.x * shader_data[a.x >= 0 ? 0 : 1].rgb + a2.y * shader_data[a.y >= 0 ? 2 : 3].rgb +
           a2.z * shader_data[a.z >= 0 ? 4 : 5].rgb;
}

// The ambient cube and the local lights at a model-space point, unit normal;
// `eased`: within_range's.
float3 model_light(float3 position, float3 n, bool eased) {
    float3 light = cube_light(n);
    if (pc.lights_block != 0) {
        const uint b = pc.lights_block;
        [unroll] for (uint i = 0; i < kLocalLights; ++i) {
            light += local_light(shader_data[b + i * 4], shader_data[b + i * 4 + 1], shader_data[b + i * 4 + 2],
                                 shader_data[b + i * 4 + 3], position, n, eased);
        }
        const uint dl = b + kDynamicRow;
        [unroll] for (uint d = 0; d < 4; ++d) {
            light += dynamic_model_light(shader_data[dl + d * 4], shader_data[dl + d * 4 + 1],
                                         shader_data[dl + d * 4 + 2], shader_data[dl + d * 4 + 3], position, n, eased);
        }
    }
    return light;
}

// OpenBL's skin and eyes (docs/RENDERING.md#skin-and-eyes).
// Light scattered under the skin comes out round its shadow's edge, red:
// that much of a light's colour, by channel, at the edge itself, gone by
// kSkinBand either side of it (in n.l).
static const float3 kSkinScatter = float3(0.12, 0.03, 0.015);
static const float kSkinBand = 0.3;
static const float kSkinSheen = 1.0;  // The local lights' highlight on skin, times its Fresnel.
static const float kSkinGloss = 24.0; // Its sharpness.
static const float kSkinAround = 0.1; // The surroundings' (the ambient cube's) sheen, times its Fresnel.
static const float kEyeGloss = 400.0;  // An eye's highlight: small and sharp,
static const float kEyeShine = 8.0;    // and bright.
static const float kEyeAround = 0.5;   // The surroundings mirrored in the eye, times its Fresnel.
// A catchlight as film lights an eye: a light from just above the viewer,
// as bright as the surroundings there times this, so every eye turned to
// the camera has its glint.
static const float kEyeCatch = 3.0;
static const float kEyeCatchRise = 0.35; // How far above the view it comes from (model z, characters stand upright).
// The highlights fade out with distance, from here to there (view depth),
// before an eye is too small to hold one without flickering.
static const float2 kEyeFade = float2(150.0, 400.0);

float3 model_eye() {
    return shader_data[pc.lights_block + kEyeRow].xyz;
}

// A local light's colour at a point before its angle to the surface, and
// the direction to it (local_light's terms).
float3 local_radiance(float4 r0, float4 r1, float4 r2, float4 r3, float3 position, out float3 to_light) {
    to_light = float3(0, 0, 1);
    if (r1.w < 0.5) {
        return float3(0, 0, 0);
    }
    if (r1.w < 1.5) {
        to_light = r0.xyz;
        return r1.rgb;
    }
    to_light = r0.xyz - position;
    const float d2 = dot(to_light, to_light);
    const float within = r0.w > 0.0 ? within_range(d2, r0.w, (pc.flags & kPixelLight) != 0) : 1.0;
    to_light /= max(sqrt(d2), 1e-3);
    const float d = max(sqrt(d2), 1.0);
    float scale = within / max(dot(r2.xyz, float3(1.0, d, d * d)), 1.0);
    if (r1.w > 2.5) {
        scale *= pow(saturate(dot(r3.xyz, -to_light) + r3.w), r2.w);
    }
    return r1.rgb * scale;
}

// How much a base colour (gamma) looks like skin, 0 to 1: its chroma in
// skin's range (YCbCr), not too dark.
float skin_likeness(float3 c) {
    const float y = dot(c, float3(0.299, 0.587, 0.114));
    const float cb = 0.5 + dot(c, float3(-0.169, -0.331, 0.5));
    const float cr = 0.5 + dot(c, float3(0.5, -0.419, -0.081));
    return smoothstep(0.06, 0.14, y) * smoothstep(0.505, 0.525, cr) * (1.0 - smoothstep(0.66, 0.70, cr)) *
           smoothstep(0.26, 0.30, cb) * (1.0 - smoothstep(0.50, 0.52, cb));
}

float schlick(float f0, float3 n, float3 v) {
    return f0 + (1.0 - f0) * pow(1.0 - saturate(dot(n, v)), 5.0);
}

// One local light on skin: its light and the red at its edge into `diffuse`, its highlight into `sheen`.
void skin_local(uint row, float3 position, float3 n, float3 v, float3 scatter, float fresnel, inout float3 diffuse,
                inout float3 sheen) {
    float3 l;
    const float3 c = local_radiance(shader_data[row], shader_data[row + 1], shader_data[row + 2], shader_data[row + 3],
                                    position, l);
    const float ndl = dot(n, l);
    diffuse += c * (saturate(ndl) + scatter * saturate(1.0 - abs(ndl) / kSkinBand));
    sheen += c * (saturate(ndl) * pow(saturate(dot(n, normalize(l + v))), kSkinGloss) * kSkinSheen * fresnel);
}

// Skin's light at a point (model space, unit normal, unit direction to the
// eye), `amount` how much it is skin: the ambient cube, the local lights
// reddened round their shadows' edge, the dynamic lights as ever; and its sheen.
float3 skin_light(float3 position, float3 n, float3 v, float amount, out float3 sheen) {
    float3 diffuse = cube_light(n);
    sheen = float3(0, 0, 0);
    const uint b = pc.lights_block;
    const float3 scatter = kSkinScatter * amount;
    const float fresnel = schlick(0.04, n, v);
    // (Written out: glslang has lost such calls in a loop.)
    skin_local(b, position, n, v, scatter, fresnel, diffuse, sheen);
    skin_local(b + 4, position, n, v, scatter, fresnel, diffuse, sheen);
    skin_local(b + 8, position, n, v, scatter, fresnel, diffuse, sheen);
    skin_local(b + 12, position, n, v, scatter, fresnel, diffuse, sheen);
    const uint dl = b + kDynamicRow;
    [unroll] for (uint d = 0; d < 4; ++d) {
        diffuse += dynamic_model_light(shader_data[dl + d * 4], shader_data[dl + d * 4 + 1], shader_data[dl + d * 4 + 2],
                                       shader_data[dl + d * 4 + 3], position, n, (pc.flags & kPixelLight) != 0);
    }
    sheen += cube_light(reflect(-v, n)) * (fresnel * kSkinAround);
    return diffuse;
}

// One local light's highlight on an eye.
float3 eye_local(uint row, float3 position, float3 n, float3 v) {
    float3 l;
    const float3 c = local_radiance(shader_data[row], shader_data[row + 1], shader_data[row + 2], shader_data[row + 3],
                                    position, l);
    return dot(n, l) > 0.0 ? c * (pow(saturate(dot(n, normalize(l + v))), kEyeGloss) * kEyeShine) : float3(0, 0, 0);
}

// What a wet eye gives back: the local lights' small highlights, a
// catchlight, and its surroundings mirrored, more at its edge.
float3 eye_shine(float3 position, float3 n, float3 v, float depth) {
    const uint b = pc.lights_block;
    float3 shine = eye_local(b, position, n, v) + eye_local(b + 4, position, n, v) + eye_local(b + 8, position, n, v) +
                   eye_local(b + 12, position, n, v);
    const float3 l = normalize(v + float3(0.0, 0.0, kEyeCatchRise));
    shine += cube_light(l) * (pow(saturate(dot(n, normalize(l + v))), kEyeGloss) * kEyeCatch);
    return shine * (1.0 - smoothstep(kEyeFade.x, kEyeFade.y, depth)) + cube_light(reflect(-v, n)) * (schlick(0.02, n, v) * kEyeAround);
}

// OpenBL's wet characters (docs/RENDERING.md#wet-characters). Wet, cloth
// and hair take water into their weave and darken (their colour, linear,
// times these at soaked), and deepen in colour; skin hardly darkens.
static const float kWetCloth = 0.5;
static const float kWetHair = 0.6;
static const float kWetSkin = 0.92;
static const float kWetDeepen = 0.3; // Cloth's saturation, up by this much soaked.
// The water on them: its highlight's sharpness, strength, and the
// surroundings it mirrors (times water's Fresnel); a film on skin, a
// gloss on hair, a faint sheen on cloth.
static const float3 kWetSkinFilm = float3(96.0, 2.0, 1.5);
static const float3 kWetHairFilm = float3(90.0, 0.8, 0.3);
static const float3 kWetClothFilm = float3(10.0, 0.25, 0.2);
// The highlights fade out with distance (view depth), from here to there.
static const float2 kWetFade = float2(400.0, 1200.0);

// How wet a point is for a wetness `w`, `down` from the top (0) to the
// bottom (1): the water starts on the head and shoulders and runs down.
float wet_reach(float w, float down) {
    return saturate((w * 1.25 - down) * 4.0) * saturate(w * 4.0);
}

// One local light's highlight on water, `gloss` sharp.
float3 wet_local(uint row, float3 position, float3 n, float3 v, float gloss) {
    float3 l;
    const float3 c = local_radiance(shader_data[row], shader_data[row + 1], shader_data[row + 2], shader_data[row + 3],
                                    position, l);
    return c * (saturate(dot(n, l)) * pow(saturate(dot(n, normalize(l + v))), gloss));
}

// What the water on a character gives back (film: sharpness, strength, surroundings).
float3 wet_shine(float3 position, float3 n, float3 v, float3 film, float depth) {
    const float fresnel = schlick(0.02, n, v);
    const uint b = pc.lights_block;
    const float3 shine = (wet_local(b, position, n, v, film.x) + wet_local(b + 4, position, n, v, film.x) +
                          wet_local(b + 8, position, n, v, film.x) + wet_local(b + 12, position, n, v, film.x)) *
                         (film.y * (0.1 + fresnel));
    return shine * (1.0 - smoothstep(kWetFade.x, kWetFade.y, depth)) + cube_light(reflect(-v, n)) * (fresnel * film.z);
}

// Model-space direction to world space (envmapped instances only).
float3 direction_to_world(float3 d) {
    return float3(dot(shader_data[pc.envmap_block + 1].xyz, d), dot(shader_data[pc.envmap_block + 2].xyz, d),
                  dot(shader_data[pc.envmap_block + 3].xyz, d));
}

float3 transform(uint bone, float4 v) {
    const uint row = kBoneBase + bone * 3;
    return float3(dot(shader_data[row], v), dot(shader_data[row + 1], v), dot(shader_data[row + 2], v));
}

VSOutput vs_main(VSInput input) {
    // Facial flexes move bind-pose positions and bend their normals before skinning.
    float3 bind_position = input.position;
    float3 bind_normal = input.normal;
    if (pc.flex_base != 0 && input.flex_slot >= 0) {
        const uint slot = pc.flex_base + (uint)input.flex_slot * 2;
        bind_position += shader_data[slot].xyz;
        bind_normal += shader_data[slot + 1].xyz; // Lighting renormalises.
    }
    float3 position = float3(0, 0, 0);
    float3 normal = float3(0, 0, 0);
    float3 tangent = float3(0, 0, 0);
    [unroll] for (uint k = 0; k < 4; ++k) {
        const float w = input.weights[k];
        if (w > 0) {
            position += w * transform(input.bones[k], float4(bind_position, 1.0));
            normal += w * transform(input.bones[k], float4(bind_normal, 0.0));
            tangent += w * transform(input.bones[k], float4(input.tangent.xyz, 0.0));
        }
    }
    // Simulated cloth replaces the skinned position (both in model space).
    if (pc.cloth_base != 0 && input.cloth != 0) {
        const uint particle = (uint)(abs(input.cloth) - 0.5);
        position = shader_data[pc.cloth_base + particle].xyz;
        const float3 n = shader_data[pc.cloth_base + pc.cloth_count + particle].xyz;
        if (dot(n, n) > 1e-6) {
            normal = n * sign(input.cloth);
        }
    }

    VSOutput output;
    output.position = mul(pc.mvp, float4(position, 1.0));
    output.depth_z = float2(output.position.w, dot(pc.model_z, float4(position, 1.0)));
    output.world = float3(0, 0, 0);
    output.world_normal = float3(0, 0, 1);
    if (pc.envmap_block != 0) {
        const float4 r0 = shader_data[pc.envmap_block + 1], r1 = shader_data[pc.envmap_block + 2],
                     r2 = shader_data[pc.envmap_block + 3];
        const float4 p = float4(position, 1.0);
        output.world = float3(dot(r0, p), dot(r1, p), dot(r2, p));
        output.world_normal = float3(dot(r0.xyz, normal), dot(r1.xyz, normal), dot(r2.xyz, normal));
    }
    output.model_normal = normal;
    output.model_tangent = float4(tangent, input.tangent.w);
    output.model_position = position;
    const float4 tu = shader_data[pc.params_row];
    const float4 tv = shader_data[pc.params_row + 1];
    output.uv = float2(dot(tu.xyz, float3(input.uv, 1.0)), dot(tv.xyz, float3(input.uv, 1.0)));
    output.detail_uv = input.uv * shader_data[pc.params_row + 7].y;
    output.light = model_light(position, normalize(normal), false);
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D base_texture;
[[vk::binding(2, 0)]] Texture2D iris_texture; // Eyes only; the base texture otherwise.
[[vk::binding(3, 0)]] TextureCube envmap;
[[vk::binding(4, 0)]] Texture2D envmap_mask; // Raw values.
[[vk::binding(5, 0)]] Texture2D bumpmap;     // Tangent-space normal map, raw values.
[[vk::binding(6, 0)]] Texture2D detail;      // Raw values.

float4 ps_colour(VSOutput input) {
    float4 base = base_texture.Sample(texture_sampler, input.uv);
    if (pc.flags & kBurn) {
        const float4 burn = detail.Sample(texture_sampler, input.uv);
        const float a = pc.overlay.x * base.a + burn.a;
        if (a <= 0.35) {
            discard;
        }
        if (pc.flags & kShadowBuild) {
            return encode_shadow_depth(input.depth_z.x);
        }
        if (feeding_view(shader_data[kFogStart])) {
            return float4(feeding_light(a > 0.5 ? base.rgb : burn.rgb, shader_data[kFogStart],
                                        shader_data[kFogStart].xyz - input.model_position, input.model_normal,
                                        pc.model_z.xyz), 1.0);
        }
        const float3 burnt = to_linear(a > 0.5 ? base.rgb : burn.rgb) * ((pc.flags & kUnlit) ? float3(1, 1, 1) : input.light);
        const float4 burn_fog_color = shader_data[kFogStart];
        const float burn_fog = fog_amount(input.depth_z.x, input.depth_z.y, burn_fog_color, shader_data[kFogStart + 1]);
        return float4(fogged(to_gamma(burnt), burn_fog_color, burn_fog), 1.0);
    }
    if (pc.flags & kEyes) {
        // The iris turned to where the eye looks (Source's eyeball projection,
        // computed per eyeball on the CPU). Without one: the eye mesh's UVs are
        // a front projection of the eyeball, the iris disc in the middle.
        float2 iris_uv = (input.uv - 0.5) / kIrisSize + 0.5;
        if (pc.flags & kIrisProjected) {
            const float4 iu = shader_data[pc.params_row + 4], iv = shader_data[pc.params_row + 5];
            iris_uv = float2(dot(iu.xyz, input.model_position) + iu.w, dot(iv.xyz, input.model_position) + iv.w);
        }
        const float4 iris = iris_texture.Sample(texture_sampler, iris_uv);
        const float inside = all(iris_uv >= 0.0) && all(iris_uv <= 1.0) ? 1.0 : 0.0; // The sampler repeats.
        base.rgb = lerp(base.rgb, iris.rgb, iris.a * inside);
    }
    if (pc.flags & kRefract) {
        const float2 bend = base.rg * 2.0 - 1.0;
        // The frame where the pixel is, moved by the dudv value times the
        // amount, in the frame's own size (texbem, after the projection).
        const float2 screen = saturate(input.position.xy * pc.overlay.xy + bend * pc.overlay.z);
        const float4 tint = shader_data[(uint)pc.overlay.w]; // a: how much of it shows.
        float3 refracted = iris_texture.Sample(texture_sampler, screen).rgb * tint.rgb;
        if ((pc.flags & kEnvmap) && pc.envmap_block != 0) {
            refracted = add_envmap(refracted, input.world_normal, shader_data[pc.envmap_block].xyz - input.world,
                                   envmap, envmap_mask, texture_sampler, input.uv, 1.0, 0,
                                   shader_data[pc.params_row + 6], shader_data[pc.params_row + 7].x,
                                   shader_data[pc.params_row + 7].z);
        }
        if (tint.a < 1.0) {
            // Partly there: the rest is the frame as it is (what is drawn to starts as its copy).
            refracted = lerp(iris_texture.Sample(texture_sampler, input.position.xy * pc.overlay.xy).rgb, refracted, tint.a);
        }
        return float4(refracted, 1.0);
    }
    if (pc.flags & kAlphaTest) {
        alpha_test(base.a, pc.alpha_ref);
    }
    if ((pc.flags & kOverlay) && pc.overlay.a >= 0.5) {
        return float4(pc.overlay.rgb, 1.0);
    }
    if (pc.flags & kShadowBuild) {
        return encode_shadow_depth(input.depth_z.x);
    }
    if (pc.flags & kModulate) {
        // As the world's modulating decals; fog takes it to neutral (0.5).
        // So does a fading body's fade (its alpha in the colour row's).
        float fog_m = fog_amount(input.depth_z.x, input.depth_z.y, shader_data[kFogStart], shader_data[kFogStart + 1]);
        if (pc.flags & kFade) {
            fog_m = max(fog_m, 1.0 - shader_data[pc.params_row + 2].a);
        }
        return float4(lerp(base.rgb, float3(0.5, 0.5, 0.5), fog_m), 1.0);
    }
    if (feeding_view(shader_data[kFogStart])) {
        // The light's origin in the model's space here (character_renderer.cpp).
        const float opacity = shader_data[pc.params_row + 2].a;
        return float4(feeding_light(base.rgb, shader_data[kFogStart], shader_data[kFogStart].xyz - input.model_position,
                                    input.model_normal, pc.model_z.xyz),
                      (pc.flags & kTranslucent) ? base.a * opacity : ((pc.flags & kFade) ? opacity : 1.0));
    }
    float3 light = input.light;
    float4 bump = float4(0.0, 0.0, 1.0, 1.0);
    float3 bumped = float3(0.0, 0.0, 1.0);
    if (pc.flags & kBump) {
        bump = bumpmap.Sample(texture_sampler, input.uv);
        bumped = bumped_normal(bump.xyz * 2.0 - 1.0, input.model_normal, input.model_tangent);
    }
    if (pc.flags & (kBump | kPixelLight)) {
        light = model_light(input.model_position, (pc.flags & kBump) ? bumped : direction_of(input.model_normal),
                            (pc.flags & kPixelLight) != 0);
    }
    // OpenBL's skin and eyes (docs/RENDERING.md#skin-and-eyes).
    float3 shine = float3(0, 0, 0);
    if ((pc.flags & kSkin) && !(pc.flags & kUnlit) && pc.lights_block != 0) {
        const float3 n = (pc.flags & kBump) ? bumped : normalize(input.model_normal);
        const float3 v = normalize(model_eye() - input.model_position);
        if (pc.flags & kEyes) {
            shine = eye_shine(input.model_position, n, v, input.depth_z.x);
        } else {
            const float likeness = skin_likeness(base.rgb);
            // A body's colour test also takes brown cloth and leather: less there.
            const float amount = (pc.flags & kSkinHead) ? lerp(0.6, 1.0, likeness) : likeness * 0.6;
            if (amount > 0.0) {
                float3 sheen;
                light = lerp(light, skin_light(input.model_position, n, v, amount, sheen), amount);
                shine = sheen * amount;
            }
        }
    }
    float3 albedo = to_linear(base.rgb);
    // OpenBL's wet characters (docs/RENDERING.md#wet-characters).
    if ((pc.flags & kWet) && !(pc.flags & kUnlit) && pc.lights_block != 0) {
        const float4 w = shader_data[pc.lights_block + kWetRow]; // Skin, cloth; top and height (model z).
        const float down = w.w > 0.0 ? saturate((w.z - input.model_position.z) / w.w) : 0.0;
        const float skin_wet = wet_reach(w.x, down), cloth_wet = wet_reach(w.y, down);
        if (skin_wet + cloth_wet > 0.0) {
            const float3 n = (pc.flags & kBump) ? bumped : normalize(input.model_normal);
            const float3 v = normalize(model_eye() - input.model_position);
            const bool hair = (pc.flags & kHair) != 0;
            // How much skin: by its colour (a body's texture holds the
            // clothes too; brown cloth and leather pass for some).
            const float likeness = skin_likeness(base.rgb);
            const float s = hair ? 0.0 : (pc.flags & kSkinHead) ? lerp(0.6, 1.0, likeness) : likeness * 0.7;
            const float k = s * skin_wet, c = (1.0 - s) * cloth_wet;
            albedo *= lerp(1.0, kWetSkin, k) * lerp(1.0, hair ? kWetHair : kWetCloth, c);
            const float luma = dot(albedo, float3(0.2126, 0.7152, 0.0722));
            albedo = max(lerp(float3(luma, luma, luma), albedo, 1.0 + kWetDeepen * c), 0.0);
            const float3 film = lerp(hair ? kWetHairFilm : kWetClothFilm, kWetSkinFilm, s);
            shine += wet_shine(input.model_position, n, v, film, input.depth_z.x) * (k + c);
        }
    }
    const float4 tint = shader_data[pc.params_row + 2]; // $color, $alpha.
    float3 color = albedo * tint.rgb * ((pc.flags & kUnlit) ? float3(1, 1, 1) : light) + shine;
    if (pc.flags & kSelfIllum) {
        color = lerp(color, albedo * shader_data[pc.params_row + 3].rgb, base.a);
    }
    const float4 fog_color = shader_data[kFogStart];
    const float fog = fog_amount(input.depth_z.x, input.depth_z.y, fog_color, shader_data[kFogStart + 1]);
    float3 encoded = to_gamma(color);
    if (pc.flags & kDetail) {
        encoded = apply_detail(encoded, detail.Sample(texture_sampler, input.detail_uv).rgb);
    }
    if ((pc.flags & kEnvmap) && pc.envmap_block != 0 && (pc.flags & kBump)) {
        // About the bumped normal, masked by the normal map's alpha before the
        // tint and contrast, as for bump-mapped world surfaces.
        const float4 tone = shader_data[pc.params_row + 6];
        const float blur = envmap_blur(envmap, shader_data[pc.params_row + 7].z,
                                       saturate(bump.a * max(tone.r, max(tone.g, tone.b))));
        const float3 env = envmap_reflection(direction_to_world(bumped), shader_data[pc.envmap_block].xyz - input.world,
                                             envmap, texture_sampler, blur);
        encoded = saturate(encoded + envmap_term(env * bump.a, tone, shader_data[pc.params_row + 7].x));
    } else if ((pc.flags & kEnvmap) && pc.envmap_block != 0) {
        encoded = add_envmap(encoded, input.world_normal, shader_data[pc.envmap_block].xyz - input.world, envmap,
                             envmap_mask, texture_sampler, input.uv, base.a, (pc.flags >> kEnvmapMaskShift) & 3,
                             shader_data[pc.params_row + 6], shader_data[pc.params_row + 7].x,
                             shader_data[pc.params_row + 7].z);
    }
    if (pc.flags & kOverlay) {
        return float4(encoded * pc.overlay.rgb * (1.0 - fog), 1.0);
    }
    const float3 result = (pc.flags & kAdditive) ? encoded * (1.0 - fog) : fogged(encoded, fog_color, fog);
    return float4(result, (pc.flags & kTranslucent) ? base.a * tint.a : ((pc.flags & kFade) ? tint.a : 1.0));
}

float4 ps_main(VSOutput input) : SV_Target {
    return with_coverage(ps_colour(input));
}

// A body turning into its next LOD: the same, over this draw's share of the
// pixel's samples. A shader of its own (CharacterRenderer's lod_pipelines_),
// so that every other body is drawn by ps_main, which writes no sample mask.
struct LodOutput {
    float4 colour : SV_Target;
    uint coverage : SV_Coverage;
};

LodOutput ps_lod(VSOutput input) {
    LodOutput output;
    output.coverage = lod_samples(input.position.xy, (pc.flags >> kLodBlendShift) & 63u, (pc.flags & kLodNext) != 0);
    if (output.coverage == 0) {
        discard;
    }
    output.colour = with_coverage(ps_colour(input));
    return output;
}
