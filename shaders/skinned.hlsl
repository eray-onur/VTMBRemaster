// Skinned (animated) studio models. Per-draw shader data holds the ambient
// cube (6 float4; cube_light), the fog (2), one 3x4 skinning matrix per bone (3
// float4 rows each), then a material params row per mesh (8 float4: texture
// transform u and v rows, colour and alpha, self-illumination tint, ...;
// MaterialParams), then the optional blocks named in the push constants.
// An eye's mesh (kIrisProjected) has its eyeball in its rows instead: 4 and
// 5 the iris's u and v over model space (their directions the eye's own
// right and up as it looks), 6 the eyeball's centre in model space and its
// radius, 7 the way it looks. A Teeth mesh (kTeeth) has its mouth in row 4.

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
                       // the eye in model space (1), the wetness (1), the conversation
                       // face (4; kFaceRow), the lamps' shadows (17; kLampRow) and the
                       // body's own (12; kSelfRow); 0: none.
    float4 overlay;    // kOverlay: with a 1, the colour drawn, whatever the material; with a 0, the
                       // material's own lit colour times it. In the plain passes of the one the
                       // player talks to (the eye row's fourth float over 0): x a lens, w where
                       // the face's map is (1 the iris's slot, 2 the detail's, 0 nowhere).
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

[[vk::binding(0, 1)]] StructuredBuffer<float4> shader_data;

static const uint kAlphaTest = 1;
static const uint kPixelLight = 2;      // OpenBL's Model Lighting: lit at each pixel, the lights' ranges eased.
static const uint kUnlit = 4;
static const uint kSelfIllum = 8;
static const uint kTranslucent = 16;
static const uint kEyes = 32;
static const uint kTeeth = 64;          // The Teeth shader: the light by how far the normal faces the mouth's forward (teeth_light).
static const uint kAdditive = 128;
static const uint kEnvmap = 256;
static const uint kEnvmapMaskShift = 9; // 2 bits, as for the world.
static const uint kBump = 2048;         // $bumpmap: light and reflect about the bumped normal.
static const uint kVampire = 4096;      // Eyes with $vampire: the iris over the lit eyeball as it is, unlit.
static const uint kKindred = 4096;      // The same bit on skin (kSkin, not kEyes): a Kindred's, a shade colder.
static const uint kDetail = 8192;       // $detail, at the untransformed coordinates times $detailscale.
static const uint kShadowBuild = 16384; // The character's depth from a light, for its shadow (encode_shadow_depth).
static const uint kFade = 32768;        // Fading out (the player near the camera): alpha from the colour's alpha.
static const uint kIrisProjected = 65536; // Eyes: the eyeball in material params 4 to 7 (the iris's rows, the ball, its aim).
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
// OpenBL's conversation face (docs/RENDERING.md#the-conversation-face;
// render/face_shadow.hpp has the same arithmetic under the same names): the
// key light's view of the head in three rows (a point's clip x, y and w from
// model space), then (the share of that light a shadowed pixel loses, which
// of the local lights it is, 0, the map's texels a side). The eye row's
// fourth float is how much of the face shows (0: this is not the one).
static const uint kFaceRow = kWetRow + 1;
// How much of the key light the pixel loses to the head's own shadow, and
// which of the local lights that is: set by the pixel shader before it
// lights the pixel (face_shadow); nothing in the vertex shader.
static float g_face_cut = 0.0;
static uint g_face_slot = kLocalLights;
float face_keep(uint light) {
    return light == g_face_slot ? 1.0 - g_face_cut : 1.0;
}
// OpenBL's lamp shadows on characters (docs/RENDERING.md#lamp-shadows;
// render/lamp_receiver.hpp's lamp_receiver_rows): for each casting lamp four
// rows, a point's clip x, y and w in the lamp's view from model space, then
// (the projection's [2][2] and [3][2], the lamp's reach, its weight); then
// one row: for each lamp 1 + which of the local lights it is, 0 for none;
// then for each lamp two for its light in the ambient cube: its place in
// model space (the fourth: whether there is any), its colour at the body.
static const uint kLampRow = kFaceRow + 4;
// How much of each local light the lamps' depth maps let through to the
// pixel (lamp_keeps): set by the pixel shader before it lights the pixel;
// all of it in the vertex shader.
static float4 g_lamp_keep = float4(1.0, 1.0, 1.0, 1.0);
// And of the ambient cube, for those of the lamps whose light is in it.
static float3 g_cube_keep = float3(1.0, 1.0, 1.0);
// And of each dynamic light, a flash's own depth map (flash_keeps).
static float4 g_flash_keep = float4(1.0, 1.0, 1.0, 1.0);
// OpenBL's: characters shade themselves (docs/RENDERING.md#characters-shade-themselves;
// render/self_shadow.hpp has the same arithmetic under the same names). For
// each of the character's shadow lights four rows: a point's clip x, y and w
// in that light's view from model space, then (how much of the light a
// wholly shadowed pixel loses, 0 for none; which of the local lights it is;
// 0; the map's texels a side). The first's third float over a half: the
// body is drawn in the grey of what its lights keep, for looking at.
static const uint kSelfRow = kLampRow + 25;
// How much of each local light the body's own depth maps let through to
// the pixel (self_keeps): set by the pixel shader before it lights the
// pixel; all of it in the vertex shader.
static float4 g_self_keep = float4(1.0, 1.0, 1.0, 1.0);
// How far the conversation face's own map stands in for those at the
// pixel, 0 to 1 (face_shadow): the head keeps the finer map's shadow alone.
static float g_face_takes = 0.0;
// What is left of local light `light` after all three.
float light_keep(uint light) {
    return face_keep(light) * g_lamp_keep[light] * g_self_keep[light];
}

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
    // How far the vertex's normal faces each of the local lights: local_light's max(n.l, 0).
    [[vk::location(9)]] float4 facing : TEXCOORD6;
};

// The ambient cube's light for a unit model-space normal. The cube lies
// along the axes its faces' fourth floats give over the model's (x in the
// first three, y in the last three, z their cross product): the model's own,
// or with OpenBL's Model Lighting the world's, so that the light stays where
// it is as the model turns.
float3 cube_axes(float3 n) {
    const float3 x = float3(shader_data[0].w, shader_data[1].w, shader_data[2].w);
    const float3 y = float3(shader_data[3].w, shader_data[4].w, shader_data[5].w);
    return float3(dot(x, n), dot(y, n), dot(cross(x, y), n));
}
float3 cube_light(float3 n) {
    const float3 a = cube_axes(n);
    const float3 a2 = a * a;
    return (a2.x * shader_data[a.x >= 0 ? 0 : 1].rgb + a2.y * shader_data[a.y >= 0 ? 2 : 3].rgb +
            a2.z * shader_data[a.z >= 0 ? 4 : 5].rgb) * g_cube_keep;
}

// The ambient cube and the local lights at a model-space point, unit normal;
// `eased`: within_range's.
float3 model_light(float3 position, float3 n, bool eased) {
    float3 light = cube_light(n);
    if (pc.lights_block != 0) {
        const uint b = pc.lights_block;
        // (Written out: glslang has lost calls made in an [unroll] loop.)
        light += local_light(shader_data[b], shader_data[b + 1], shader_data[b + 2], shader_data[b + 3], position, n,
                             eased) * light_keep(0);
        light += local_light(shader_data[b + 4], shader_data[b + 5], shader_data[b + 6], shader_data[b + 7], position,
                             n, eased) * light_keep(1);
        light += local_light(shader_data[b + 8], shader_data[b + 9], shader_data[b + 10], shader_data[b + 11],
                             position, n, eased) * light_keep(2);
        light += local_light(shader_data[b + 12], shader_data[b + 13], shader_data[b + 14], shader_data[b + 15],
                             position, n, eased) * light_keep(3);
        const uint dl = b + kDynamicRow;
        [unroll] for (uint d = 0; d < 4; ++d) {
            light += dynamic_model_light(shader_data[dl + d * 4], shader_data[dl + d * 4 + 1],
                                         shader_data[dl + d * 4 + 2], shader_data[dl + d * 4 + 3], position, n, eased) *
                     g_flash_keep[d];
        }
    }
    return held_model_light(light);
}

// How far a unit normal at a model-space point faces one of the local
// lights (its first two rows): local_light's max(n.l, 0).
float local_facing(float4 r0, float4 r1, float3 position, float3 n) {
    if (r1.w < 0.5) {
        return 0.0;
    }
    if (r1.w < 1.5) {
        return max(dot(n, r0.xyz), 0.0);
    }
    const float3 to_light = r0.xyz - position;
    return max(dot(n, to_light) / max(length(to_light), 1e-3), 0.0);
}

// OpenBL's skin and eyes (docs/RENDERING.md#skin-and-eyes).
// Light scattered under the skin comes out round its shadow's edge, red:
// that much of a light's colour, by channel, at the edge itself, gone by
// kSkinBand either side of it (in n.l).
static const float3 kSkinScatter = float3(0.12, 0.03, 0.015);
static const float kSkinBand = 0.3;
// OpenBL's Kindred skin (docs/RENDERING.md#kindred-skin): little blood under
// it. What is left of the red round a shadow's edge, and how far the skin's
// colour goes towards a cold grey of the same brightness.
static const float kKindredBlood = 0.35;
static const float kKindredCold = 0.4;
static const float3 kKindredGrey = float3(0.94, 1.01, 1.08); // (Luminance 1.)
static const float kSkinSheen = 1.0;  // The local lights' highlight on skin, times its Fresnel.
static const float kSkinGloss = 24.0; // Its sharpness.
static const float kSkinAround = 0.1; // The surroundings' (the ambient cube's) sheen, times its Fresnel.
static const float kEyeAround = 0.5;   // The surroundings mirrored in the eye, times its Fresnel.
// A catchlight as film lights an eye: a light from just above the viewer,
// as bright as the surroundings there times this, so every eye turned to
// the camera has its glint. One more of the eye's glints (eye_glint).
static const float kEyeCatch = 3.0;
static const float kEyeCatchRise = 0.35; // How far above the view it comes from (model z, characters stand upright).
// With the skin and eyes shading the glints fade out with distance, from
// here to there (view depth), before an eye is too small to hold one
// without flickering.
static const float2 kEyeFade = float2(150.0, 400.0);

float3 model_eye() {
    return shader_data[pc.lights_block + kEyeRow].xyz;
}

// A local light's colour at a point before its angle to the surface, and
// the direction to it (local_light's terms); a spot's cone with `cone` only.
float3 local_radiance(float4 r0, float4 r1, float4 r2, float4 r3, float3 position, bool cone, out float3 to_light) {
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
    if (cone && r1.w > 2.5) {
        scale *= pow(saturate(dot(r3.xyz, -to_light) + r3.w), r2.w);
    }
    return r1.rgb * scale;
}

// model_light at a pixel of a material without a normal map under OpenBL's
// Model Lighting (docs/RENDERING.md#model-lighting): the ambient cube and
// the dynamic lights by the pixel's normal, and each local light as it is
// at the pixel's place (its distance, its range, its cone, what is kept of
// it) by how far the vertices' normals face it (`facing`, VSOutput's), as
// the original's models take it. By the pixel's own normal a light's edge on
// a body of few vertices is a hard line that follows its triangles, where
// the vertices' blend is the soft shade these models were built for.
float3 model_light_faced(float3 position, float3 n, float4 facing) {
    float3 light = cube_light(n);
    if (pc.lights_block != 0) {
        const uint b = pc.lights_block;
        float3 to_light;
        // (Written out: glslang has lost calls made in an [unroll] loop.)
        light += local_radiance(shader_data[b], shader_data[b + 1], shader_data[b + 2], shader_data[b + 3], position,
                                true, to_light) * (facing.x * light_keep(0));
        light += local_radiance(shader_data[b + 4], shader_data[b + 5], shader_data[b + 6], shader_data[b + 7],
                                position, true, to_light) * (facing.y * light_keep(1));
        light += local_radiance(shader_data[b + 8], shader_data[b + 9], shader_data[b + 10], shader_data[b + 11],
                                position, true, to_light) * (facing.z * light_keep(2));
        light += local_radiance(shader_data[b + 12], shader_data[b + 13], shader_data[b + 14], shader_data[b + 15],
                                position, true, to_light) * (facing.w * light_keep(3));
        const uint dl = b + kDynamicRow;
        [unroll] for (uint d = 0; d < 4; ++d) {
            light += dynamic_model_light(shader_data[dl + d * 4], shader_data[dl + d * 4 + 1],
                                         shader_data[dl + d * 4 + 2], shader_data[dl + d * 4 + 3], position, n, true) *
                     g_flash_keep[d];
        }
    }
    return held_model_light(light);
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

// One local light on skin: its light and the red at its edge into `diffuse`, its highlight into `sheen`;
// `keep`: light_keep's.
void skin_local(uint row, float keep, float3 position, float3 n, float3 v, float3 scatter, float fresnel,
                inout float3 diffuse, inout float3 sheen) {
    float3 l;
    const float3 c = keep * local_radiance(shader_data[row], shader_data[row + 1], shader_data[row + 2],
                                           shader_data[row + 3], position, true, l);
    const float ndl = dot(n, l);
    diffuse += c * (saturate(ndl) + scatter * saturate(1.0 - abs(ndl) / kSkinBand));
    sheen += c * (saturate(ndl) * pow(saturate(dot(n, normalize(l + v))), kSkinGloss) * kSkinSheen * fresnel);
}

// Skin's light at a point (model space, unit normal, unit direction to the
// eye), `amount` how much it is skin: the ambient cube, the local lights
// reddened round their shadows' edge (by `blood`), the dynamic lights as ever; and its sheen.
float3 skin_light(float3 position, float3 n, float3 v, float amount, float blood, out float3 sheen) {
    float3 diffuse = cube_light(n);
    sheen = float3(0, 0, 0);
    const uint b = pc.lights_block;
    const float3 scatter = kSkinScatter * (amount * blood);
    const float fresnel = schlick(0.04, n, v);
    // (Written out: glslang has lost such calls in a loop.)
    skin_local(b, light_keep(0), position, n, v, scatter, fresnel, diffuse, sheen);
    skin_local(b + 4, light_keep(1), position, n, v, scatter, fresnel, diffuse, sheen);
    skin_local(b + 8, light_keep(2), position, n, v, scatter, fresnel, diffuse, sheen);
    skin_local(b + 12, light_keep(3), position, n, v, scatter, fresnel, diffuse, sheen);
    const uint dl = b + kDynamicRow;
    [unroll] for (uint d = 0; d < 4; ++d) {
        diffuse += dynamic_model_light(shader_data[dl + d * 4], shader_data[dl + d * 4 + 1], shader_data[dl + d * 4 + 2],
                                       shader_data[dl + d * 4 + 3], position, n, (pc.flags & kPixelLight) != 0) *
                   g_flash_keep[d];
    }
    diffuse = held_model_light(diffuse);
    sheen += cube_light(reflect(-v, n)) * (fresnel * kSkinAround);
    return diffuse;
}

// What a wet eye gives back besides its glints (eye_glint): its
// surroundings mirrored, more at its edge.
float3 eye_shine(float3 n, float3 v) {
    return cube_light(reflect(-v, n)) * (schlick(0.02, n, v) * kEyeAround);
}

// The original's eye glint (docs/RENDERING.md#eyes-eyes). StudioRender.dll
// draws a 32 x 32 texture for each eye each frame (0x2c051690), and the Eyes
// shader lays it across the eyeball as the view sees it and adds it to the
// lit eye (eyes.vsh's third coordinates, eyes_overbright2.psh). Each local
// light that lies ahead of the eye puts a dot where the cornea would mirror
// it, the cornea a ball of 2/3 of the eyeball's radius set ahead of its
// centre; and one more on the eyeball itself when it is further off the
// eye's axis than where the iris ends. A dot has the light's colour at its
// distance, a spot's cone not asked. render/eye_glint.hpp has the same
// arithmetic for the tests.
static const float kGlintSize = 32.0;
static const float kGlintCornea = 2.0 / 3.0; // The cornea's radius in eyeball radii,
static const float kGlintAhead = 0.4250668;  // and how far ahead of the eyeball's centre its own lies.
static const float kGlintWhite = 0.8660254;  // The cosine off the eye's axis where the iris ends.
static const float kGlintSteady = 0.53;      // OpenBL's steady glint: the share of the light it holds.
static const float kGlintEase = 0.1;         // And the cosine over which it comes and goes where the original's is cut.
static const uint kGlints = 9;               // Two for each local light, and OpenBL's catchlight.

// R_AddGlint (0x2c050d70): what a glint at `at` (texels) of linear colour
// `c` leaves in texel `t`. It lands on the four texels round the nearest
// texel corner, each by its bilinear share less a quarter: three quarters of
// it when it lies on a texel's middle, none on a corner; and nowhere when
// that corner is on the texture's edge or outside.
float3 glint_on(int2 t, float2 at, float3 c) {
    const float2 corner = floor(at + 0.5);
    if (any(corner <= 0.0) || any(corner >= kGlintSize)) {
        return float3(0, 0, 0);
    }
    const int2 o = t - (int2)corner; // -1 or 0 each way: one of the four.
    if (any(o < -1) || any(o > 0)) {
        return float3(0, 0, 0);
    }
    const float2 d = corner - at;
    const float2 share = float2(o.x == 0 ? 0.5 - d.x : 0.5 + d.x, o.y == 0 ? 0.5 - d.y : 0.5 + d.y);
    return c * max(share.x * share.y - 0.25, 0.0);
}

// Texel `t` of the glint texture as it is stored, encoded (it repeats).
float3 glint_texel(int2 t, float2 at[kGlints], float3 colour[kGlints]) {
    float3 sum = float3(0, 0, 0);
    [unroll] for (uint g = 0; g < kGlints; ++g) {
        sum += glint_on(t & int2(31, 31), (at[g] + 0.5) * kGlintSize, colour[g]);
    }
    return pow(saturate(sum), 1.0 / 2.2);
}

// One local light's two glints: where (units to the view's right of the
// eyeball's centre and above it; the texture spans one unit, every eyeball
// of the game being half a unit in radius) and of what colour (black: none).
struct LightGlints {
    float2 at_cornea;
    float3 on_cornea;
    float2 at_white;
    float3 on_white;
};

LightGlints light_glints(uint row, float4 ball, float3 ahead, float3 right, float3 up, float3 to_view, bool steady) {
    LightGlints g;
    g.at_cornea = float2(0, 0);
    g.on_cornea = float3(0, 0, 0);
    g.at_white = float2(0, 0);
    g.on_white = float3(0, 0, 0);
    const float3 bump = ahead * (kGlintAhead * ball.w);
    float3 l;
    const float3 c = local_radiance(shader_data[row], shader_data[row + 1], shader_data[row + 2], shader_data[row + 3],
                                    ball.xyz + bump, false, l);
    const float facing = dot(l, ahead);
    if (facing > 0.0) {
        const float3 between = l + to_view;
        const float3 h = between / max(length(between), 1e-4);
        const float2 across = float2(dot(h, right), dot(h, up));
        // (The steady ones come and go over a little of the angle.)
        const float ahead_of = steady ? saturate(facing / kGlintEase) : 1.0;
        g.at_cornea = across * (kGlintCornea * ball.w) + float2(dot(bump, right), dot(bump, up));
        g.on_cornea = c * ahead_of;
        float3 l2;
        const float3 c2 = local_radiance(shader_data[row], shader_data[row + 1], shader_data[row + 2],
                                         shader_data[row + 3], ball.xyz, false, l2);
        const float off_axis = kGlintWhite - dot(l2, ahead);
        if (off_axis > 0.0) {
            g.at_white = across * ball.w;
            g.on_white = c2 * (steady ? ahead_of * saturate(off_axis / kGlintEase) : 1.0);
        }
    }
    return g;
}

// The glints on an eye at `position` (model space), encoded as the frame is,
// for adding to the eye's encoded colour. Plain: as the original's texture
// holds them (glint_texel) and its bilinear filter reads them. `steady`,
// OpenBL's (the skin and eyes shading): each a dot of that size holding the
// same share of its light wherever it lies, never narrower than a pixel
// (as much dimmer as it is wider), the catchlight one more of them, all
// fading out with distance.
float3 eye_glint(float3 position, bool steady, float depth) {
    const float4 ball = shader_data[pc.params_row + 6];
    const float3 ahead = shader_data[pc.params_row + 7].xyz;
    // The view's right and up in model space: the directions of the
    // projection's x and y rows. (Either way round: a glint is placed and
    // read by the same two.)
    const float3 right = normalize(pc.mvp[0].xyz), up = normalize(pc.mvp[1].xyz);
    const float3 to_view = normalize(model_eye() - ball.xyz);
    const uint b = pc.lights_block;
    // (Written out: glslang has lost such calls in a loop.)
    const LightGlints g0 = light_glints(b, ball, ahead, right, up, to_view, steady);
    const LightGlints g1 = light_glints(b + 4, ball, ahead, right, up, to_view, steady);
    const LightGlints g2 = light_glints(b + 8, ball, ahead, right, up, to_view, steady);
    const LightGlints g3 = light_glints(b + 12, ball, ahead, right, up, to_view, steady);
    float2 at[kGlints];
    float3 colour[kGlints];
    // (OpenBL's: a lamp that something stands before leaves that much less of its glint.)
    at[0] = g0.at_cornea;
    colour[0] = g0.on_cornea * g_lamp_keep.x;
    at[1] = g0.at_white;
    colour[1] = g0.on_white * g_lamp_keep.x;
    at[2] = g1.at_cornea;
    colour[2] = g1.on_cornea * g_lamp_keep.y;
    at[3] = g1.at_white;
    colour[3] = g1.on_white * g_lamp_keep.y;
    at[4] = g2.at_cornea;
    colour[4] = g2.on_cornea * g_lamp_keep.z;
    at[5] = g2.at_white;
    colour[5] = g2.on_white * g_lamp_keep.z;
    at[6] = g3.at_cornea;
    colour[6] = g3.on_cornea * g_lamp_keep.w;
    at[7] = g3.at_white;
    colour[7] = g3.on_white * g_lamp_keep.w;
    at[8] = float2(0, 0);
    colour[8] = float3(0, 0, 0);
    if (steady) {
        const float3 l = normalize(to_view + float3(0.0, 0.0, kEyeCatchRise));
        const float facing = dot(l, ahead);
        if (facing > 0.0) {
            const float3 bump = ahead * (kGlintAhead * ball.w);
            const float3 h = normalize(l + to_view);
            at[8] = float2(dot(h, right), dot(h, up)) * (kGlintCornea * ball.w) + float2(dot(bump, right), dot(bump, up));
            colour[8] = cube_light(l) * (kEyeCatch * saturate(facing / kGlintEase));
        }
    }
    // The pixel's place in the texture, in texels.
    const float3 from_centre = position - ball.xyz;
    const float2 u = (float2(dot(from_centre, right), dot(from_centre, up)) / (2.0 * ball.w) + 0.5) * kGlintSize;
    if (steady) {
        const float2 wide = max(fwidth(u), 1.0); // Texels to a pixel.
        float3 glint = float3(0, 0, 0);
        [unroll] for (uint g = 0; g < kGlints; ++g) {
            const float2 q = saturate(1.0 - abs(u - (at[g] + 0.5) * kGlintSize) / wide);
            glint += pow(saturate(colour[g] * kGlintSteady), 1.0 / 2.2) * (q.x * q.y / (wide.x * wide.y));
        }
        return glint * (1.0 - smoothstep(kEyeFade.x, kEyeFade.y, depth));
    }
    const float2 corner = floor(u - 0.5);
    const float2 f = u - 0.5 - corner;
    const int2 t = (int2)corner;
    return lerp(lerp(glint_texel(t, at, colour), glint_texel(t + int2(1, 0), at, colour), f.x),
                lerp(glint_texel(t + int2(0, 1), at, colour), glint_texel(t + int2(1, 1), at, colour), f.x), f.y);
}

// The Teeth shader (teeth.vsh; docs/RENDERING.md#mouths-teeth): the light
// times how far the unit model-space normal faces the mouth's forward, times
// how lit the mouth is (material params row 4: that forward in model space,
// then that factor).
float teeth_light(float3 n) {
    const float4 mouth = shader_data[pc.params_row + 4];
    return mouth.w * max(dot(n, mouth.xyz), 0.0);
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
                                    position, true, l);
    return c * (saturate(dot(n, l)) * pow(saturate(dot(n, normalize(l + v))), gloss));
}

// What the water on a character gives back (film: sharpness, strength, surroundings).
float3 wet_shine(float3 position, float3 n, float3 v, float3 film, float depth) {
    const float fresnel = schlick(0.02, n, v);
    const uint b = pc.lights_block;
    const float3 shine = (wet_local(b, position, n, v, film.x) * light_keep(0) +
                          wet_local(b + 4, position, n, v, film.x) * light_keep(1) +
                          wet_local(b + 8, position, n, v, film.x) * light_keep(2) +
                          wet_local(b + 12, position, n, v, film.x) * light_keep(3)) *
                         (film.y * (0.1 + fresnel));
    return shine * (1.0 - smoothstep(kWetFade.x, kWetFade.y, depth)) + cube_light(reflect(-v, n)) * (fresnel * film.z);
}

// OpenBL's lamp highlights (docs/RENDERING.md#lamp-highlights): what the
// local lights leave on latex, leather and metal, where the artists' own
// environment-map mask says the surface shines, by that mask and the map's
// tint. Never more than a share of the light that lies on the pixel, so
// nothing shines in the dark.
static const float kGlossSharp = 40.0;   // How sharp a highlight is,
static const float kGlossStrength = 1.2; // how strong under a full mask,
static const float kGlossShare = 0.6;    // and the most of it, of the pixel's own light.
float3 lamp_highlights(float3 position, float3 n, float3 v, float3 mask, float3 light) {
    const uint b = pc.lights_block;
    const float3 shine = (wet_local(b, position, n, v, kGlossSharp) * light_keep(0) +
                          wet_local(b + 4, position, n, v, kGlossSharp) * light_keep(1) +
                          wet_local(b + 8, position, n, v, kGlossSharp) * light_keep(2) +
                          wet_local(b + 12, position, n, v, kGlossSharp) * light_keep(3)) *
                         mask * kGlossStrength;
    const float3 kLuma = float3(0.2126, 0.7152, 0.0722);
    const float bright = dot(shine, kLuma), most = dot(light, kLuma) * kGlossShare;
    return shine * (most / max(bright + most, 1e-5)); // (Bends towards the most, without a corner.)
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

    // The Eyes shader lights an eye as a ball round its eyeball's centre,
    // flattened a little along its up, whatever its mesh's normals (eyes.vsh).
    if (pc.flags & kIrisProjected) {
        const float3 from_centre = position - shader_data[pc.params_row + 6].xyz;
        const float3 eye_up = normalize(shader_data[pc.params_row + 5].xyz);
        normal = from_centre - 0.125 * dot(from_centre, eye_up) * eye_up;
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
    if (pc.flags & kTeeth) {
        output.light *= teeth_light(normalize(normal));
    }
    output.facing = float4(0.0, 0.0, 0.0, 0.0);
    if (pc.lights_block != 0) {
        const uint b = pc.lights_block;
        const float3 n = normalize(normal);
        output.facing = float4(local_facing(shader_data[b], shader_data[b + 1], position, n),
                               local_facing(shader_data[b + 4], shader_data[b + 5], position, n),
                               local_facing(shader_data[b + 8], shader_data[b + 9], position, n),
                               local_facing(shader_data[b + 12], shader_data[b + 13], position, n));
    }
    return output;
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D base_texture;
[[vk::binding(2, 0)]] Texture2D iris_texture; // Eyes only; the base texture otherwise (or the face's map: pc.overlay).
[[vk::binding(3, 0)]] TextureCube envmap;
[[vk::binding(4, 0)]] Texture2D envmap_mask; // Raw values.
[[vk::binding(5, 0)]] Texture2D bumpmap;     // Tangent-space normal map, raw values.
[[vk::binding(6, 0)]] Texture2D detail;      // Raw values (or, for an eye, the face's map).
// (7 to 10: the casting lamps' depth maps, lamp_receive.hlsli.) The
// character's own shadow lights' depth maps (encode_shadow_depth); white
// for one that does not shade itself.
[[vk::binding(11, 0)]] Texture2D self_map0;
[[vk::binding(12, 0)]] Texture2D self_map1;
[[vk::binding(13, 0)]] Texture2D self_map2;

#include "lamp_receive.hlsli"

// What casting lamp `lamp` lets through to a model-space point of each of
// the local lights (kLampRow's rows); `blocked`: what it does not of its
// light in the ambient cube.
float4 lamp_share(Texture2D<float> map, uint lamp, float3 position, float3 n, float3 face, out float3 blocked) {
    const uint b = pc.lights_block + kLampRow;
    const uint light = (uint)shader_data[b + 16][lamp];
    const float4 place = shader_data[b + 17 + lamp * 2];
    blocked = 0.0;
    if (light == 0u && place.w < 0.5) {
        return float4(1.0, 1.0, 1.0, 1.0);
    }
    const uint r = b + lamp * 4;
    const float kept = lamp_reaches(map, shader_data[r], shader_data[r + 1], shader_data[r + 2], shader_data[r + 3],
                                    place.xyz, position, n, face);
    if (place.w > 0.5 && kept < 1.0) {
        blocked = shader_data[b + 18 + lamp * 2].rgb *
                  ((1.0 - kept) * in_cube(cube_axes(n), cube_axes(normalize(place.xyz - position))));
    }
    return float4(light == 1u ? kept : 1.0, light == 2u ? kept : 1.0, light == 3u ? kept : 1.0,
                  light == 4u ? kept : 1.0);
}

// g_lamp_keep and g_cube_keep for a pixel.
// By the smooth normal alone, and not the triangle's own plane as a prop's:
// no character is in the lamps' maps, so none can lie behind its own
// triangles there. By the plane, those turned from the lamp kept their light
// while their neighbours lost it, and a body in a lamp's shadow showed them.
void lamp_keeps(float3 position, float3 normal) {
    const float3 face = float3(0.0, 0.0, 0.0);
    const uint b = pc.lights_block + kLampRow;
    const float4 which = shader_data[b + 16] + float4(shader_data[b + 17].w, shader_data[b + 19].w, shader_data[b + 21].w,
                                                      shader_data[b + 23].w);
    if (which.x + which.y + which.z + which.w <= 0.0) {
        return;
    }
    const float3 n = direction_of(normal);
    // (Written out: glslang drops calls made in an [unroll] loop.)
    float3 b0, b1, b2, b3;
    g_lamp_keep *= lamp_share(lamp_map0, 0, position, n, face, b0);
    g_lamp_keep *= lamp_share(lamp_map1, 1, position, n, face, b1);
    g_lamp_keep *= lamp_share(lamp_map2, 2, position, n, face, b2);
    g_lamp_keep *= lamp_share(lamp_map3, 3, position, n, face, b3);
    const float3 blocked = b0 + b1 + b2 + b3;
    if (blocked.x + blocked.y + blocked.z > 0.0) {
        g_cube_keep = cube_kept(cube_light(n), blocked);
    }
}

#include "flash_shadow.hlsli"

// g_flash_keep for a pixel. The map lies along the world's axes: the
// model's own turned by the world's x (a light that is no spot has it for
// its direction, turned with the rest) and z as they lie in the model's.
float flash_keep(Texture2D<float> map, uint d, float3 position, float3 n, float3 face) {
    if (d > 3u) {
        return 1.0;
    }
    const uint r = pc.lights_block + kDynamicRow + d * 4;
    const float3 x = shader_data[r + 2].xyz, z = pc.model_z.xyz;
    const float3x3 turn = float3x3(x, cross(z, x), z);
    return flash_reaches(map, mul(turn, position - shader_data[r].xyz), mul(turn, n), mul(turn, face));
}
void flash_keeps(float3 position, float3 normal, float3 face) {
    const uint r = pc.lights_block + kDynamicRow + 3;
    const float4 which = float4(shader_data[r].w, shader_data[r + 4].w, shader_data[r + 8].w, shader_data[r + 12].w);
    if (all(which < 0.5)) {
        return;
    }
    const float3 n = direction_of(normal);
    const float first = flash_keep(lamp_map0, flash_of(which, 1.0), position, n, face);
    const float second = flash_keep(lamp_map1, flash_of(which, 2.0), position, n, face);
    g_flash_keep = flash_shares(which, first, second);
}

// OpenBL's conversation face (docs/RENDERING.md#the-conversation-face), the
// numbers as render/face_shadow.hpp's.
static const float kFaceShade = 0.85;  // The most of the key light a shadowed pixel loses (the face's row holds what it loses now).
static const float kFaceOffset = 0.15; // The point looked up lies this far off the surface along its normal.
static const float2 kFaceBias = float2(0.12, 0.6); // What is nearer the light than the surface's own plane by the
                                      // first shades it a little, by the second wholly.
static const int kFaceTent = 3;        // The answers are weighed by a tent 2 x this many texels wide.
static const float2 kFaceFacing = float2(0.05, 0.4); // The cosine to the light: no shadow under, all of it from.
static const float kFaceSlope = 0.5;   // The most the surface's own depth is taken to change from a texel to the next.
static const float kLidFrom = 0.05;    // The upper lid's shade on an eye: from this far up the eyeball (in radii)
static const float kLidTo = 0.55;      // to here,
static const float kLidShade = 0.45;   // this much of the eye's light.
static const float kLimbalFrom = 0.46; // The ring round the iris: from this share of the iris texture's half width
static const float kLimbalTo = 0.72;   // to here,
static const float kLimbalShade = 0.4; // this much of the iris's colour.
static const float kLensMirror = 0.08; // What a lens's two faces give back head on,
static const float kLensGloss = 256.0; // how sharp a light's highlight on it is,
static const float kLensShine = 32.0;  // and how strong before the mirror's share.

// The face's map (encode_shadow_depth) at the four texels round `uv`, in
// Gather's order: (0, 1), (1, 1), (1, 0), (0, 0).
float4 face_depths(float2 uv, bool eye) {
    if (eye) {
        return decode_shadow_depth(detail.GatherRed(texture_sampler, uv), detail.GatherGreen(texture_sampler, uv),
                                   detail.GatherBlue(texture_sampler, uv));
    }
    return decode_shadow_depth(iris_texture.GatherRed(texture_sampler, uv),
                               iris_texture.GatherGreen(texture_sampler, uv),
                               iris_texture.GatherBlue(texture_sampler, uv));
}

// How a surface's own depth in a light's map changes from a texel to the
// next, across and down: that of the plane its smooth normal `n` stands on
// at `q` (the map's rows at `rows`; `uv` and `depth` the point's own), and
// not the triangle's own, which turns by a step at every edge and drew a
// face's triangles into its shade.
float2 smooth_slope(uint rows, float3 n, float2 uv, float depth, float texels, float most) {
    const float3 a = normalize(cross(n, abs(n.z) < 0.7 ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0)));
    const float3 b = cross(n, a);
    const float2 ndc = uv * 2.0 - 1.0;
    const float depth_a = dot(shader_data[rows + 2].xyz, a), depth_b = dot(shader_data[rows + 2].xyz, b);
    const float2 uv_a = (float2(dot(shader_data[rows].xyz, a), dot(shader_data[rows + 1].xyz, a)) - ndc * depth_a);
    const float2 uv_b = (float2(dot(shader_data[rows].xyz, b), dot(shader_data[rows + 1].xyz, b)) - ndc * depth_b);
    // (In units of 2 x depth a texel: uv's own change is this over 2 x depth.)
    const float det = uv_a.x * uv_b.y - uv_a.y * uv_b.x;
    if (abs(det) < 1e-9) {
        return float2(0.0, 0.0);
    }
    const float2 slope = float2(uv_b.y * depth_a - uv_a.y * depth_b, uv_a.x * depth_b - uv_b.x * depth_a) *
                         (2.0 * depth / (det * texels));
    return clamp(slope, -most, most);
}

// How much of the key light's way to a model-space point the head shuts, 0
// to 1. The point is looked up a little off its surface; each texel of the
// map is asked whether it holds something nearer the light than the
// surface's own plane there (smooth_slope, so a surface slanted to the
// light does not shade itself across the filter),
// and the answers are weighed by a tent, which leaves no steps. A surface
// turned from the light has none of it to lose.
float face_shadow(float3 position, float3 normal, bool eye) {
    const uint b = pc.lights_block + kFaceRow;
    const float4 info = shader_data[b + 3];
    const uint row = pc.lights_block + (uint)info.y * 4;
    const float3 n = direction_of(normal);
    const float3 to_light = shader_data[row + 1].w < 1.5 ? normalize(shader_data[row].xyz)
                                                         : normalize(shader_data[row].xyz - position);
    const float4 q = float4(position + n * kFaceOffset, 1.0);
    const float depth = dot(shader_data[b + 2], q);
    const float2 uv = float2(dot(shader_data[b], q), dot(shader_data[b + 1], q)) / max(depth, 1.0) * 0.5 + 0.5;
    const float facing = smoothstep(kFaceFacing.x, kFaceFacing.y, dot(n, to_light));
    // (Nothing at the map's rim: the sampler repeats.)
    const float2 from_edge = min(uv, 1.0 - uv);
    const float inside = saturate(min(from_edge.x, from_edge.y) * 12.0 - 0.3);
    // Where this map holds the head, the body's own coarser maps give way to it.
    g_face_takes = depth > 1.0 ? inside * saturate(info.x / kFaceShade) : 0.0;
    if (facing * inside <= 0.0 || depth <= 1.0) {
        return 0.0;
    }
    const float texels = info.w;
    const float2 slope = smooth_slope(b, n, uv, depth, texels, kFaceSlope);
    const float2 st = uv * texels - 0.5;
    const float2 first = floor(st);
    const float2 f = st - first;
    float sum = 0.0;
    [unroll] for (int j = 1 - kFaceTent; j < kFaceTent; j += 2) {
        [unroll] for (int i = 1 - kFaceTent; i < kFaceTent; i += 2) {
            // The texels (i, j) to (i + 1, j + 1) from the point's own.
            const float2 o = float2(i, j) - f;
            const float4 d = face_depths((first + float2(i, j) + 1.0) / texels, eye);
            const float2 wx = max(1.0 - abs(float2(o.x, o.x + 1.0)) / kFaceTent, 0.0);
            const float2 wy = max(1.0 - abs(float2(o.y, o.y + 1.0)) / kFaceTent, 0.0);
            const float4 own = depth - kFaceBias.x + float4(dot(slope, o + float2(0.0, 1.0)), dot(slope, o + 1.0),
                                                          dot(slope, o + float2(1.0, 0.0)), dot(slope, o));
            sum += dot(saturate((own - d) / (kFaceBias.y - kFaceBias.x)),
                       float4(wx.x * wy.y, wx.y * wy.y, wx.y * wy.x, wx.x * wy.x));
        }
    }
    return sum / float(kFaceTent * kFaceTent) * facing * inside;
}

// OpenBL's: characters shade themselves (docs/RENDERING.md#characters-shade-themselves),
// the numbers as render/self_shadow.hpp's.
static const float kSelfOffset = 0.2; // The point looked up lies this far off the surface along its normal.
static const float2 kSelfBias = float2(0.35, 1.6); // What is nearer the light than the surface's own plane by the
                                      // first shades it a little, by the second wholly.
static const int kSelfTent = 2;       // The answers are weighed by a tent 2 x this many texels wide.
static const float kSelfSlope = 2.5;  // The most the surface's own depth is taken to change from a texel to the next.
static const float2 kSelfFacing = float2(0.1, 0.5); // The cosine to the light: no shadow under, all of it from.

// A point of the body in one of its shadow lights' depth maps: where (in
// texels, less a half), how deep from the light, how the surface's own
// depth changes from a texel to the next, and how much of that light the
// point loses if all of its way is shut (0: none, and the map is not asked).
struct SelfPoint {
    float2 st;
    float2 slope;
    float depth;
    float texels;
    float takes;
    uint light; // Which of the local lights it is.
};

// The point for map `map`. It takes the screen's derivatives, so it is
// worked out before anything is cut out; the map itself is asked after.
// The point is looked up a little off its surface, and a surface turned
// from the light has none of it to lose.
SelfPoint self_none() {
    SelfPoint p;
    p.st = float2(0.0, 0.0);
    p.slope = float2(0.0, 0.0);
    p.depth = 0.0;
    p.texels = 1.0;
    p.takes = 0.0;
    p.light = 0;
    return p;
}
SelfPoint self_point(uint map, float3 position, float3 normal) {
    SelfPoint p = self_none();
    const uint b = pc.lights_block + kSelfRow + map * 4;
    const float4 info = shader_data[b + 3];
    if (info.x <= 0.0) {
        return p;
    }
    p.light = (uint)info.y;
    p.texels = info.w;
    const uint row = pc.lights_block + p.light * 4;
    const float3 n = direction_of(normal);
    const float3 to_light = shader_data[row + 1].w < 1.5 ? normalize(shader_data[row].xyz)
                                                         : normalize(shader_data[row].xyz - position);
    const float4 q = float4(position + n * kSelfOffset, 1.0);
    const float depth = dot(shader_data[b + 2], q);
    const float2 uv = float2(dot(shader_data[b], q), dot(shader_data[b + 1], q)) / max(depth, 1.0) * 0.5 + 0.5;
    const float facing = smoothstep(kSelfFacing.x, kSelfFacing.y, dot(n, to_light));
    // (Nothing at the map's rim: the sampler repeats.)
    const float2 from_edge = min(uv, 1.0 - uv);
    const float inside = saturate(min(from_edge.x, from_edge.y) * 12.0 - 0.3);
    if (facing * inside <= 0.0 || depth <= 1.0) {
        return p;
    }
    p.slope = smooth_slope(b, n, uv, depth, p.texels, kSelfSlope);
    p.st = uv * p.texels - 0.5;
    p.depth = depth;
    p.takes = info.x * facing * inside;
    return p;
}

// How much of the light's way to the point `map` shuts, 0 to 1: each texel
// round the point is asked whether it holds something nearer the light
// than the surface's own plane there, and the answers are weighed by a
// tent, which leaves no steps as the body moves over the texels.
float self_shut(Texture2D map, SelfPoint p) {
    const float2 first = floor(p.st);
    const float2 f = p.st - first;
    float sum = 0.0;
    [unroll] for (int j = 1 - kSelfTent; j < kSelfTent; j += 2) {
        [unroll] for (int i = 1 - kSelfTent; i < kSelfTent; i += 2) {
            // The texels (i, j) to (i + 1, j + 1) from the point's own, in Gather's order.
            const float2 o = float2(i, j) - f;
            const float2 uv = (first + float2(i, j) + 1.0) / p.texels;
            const float4 d = decode_shadow_depth(map.GatherRed(texture_sampler, uv), map.GatherGreen(texture_sampler, uv),
                                                 map.GatherBlue(texture_sampler, uv));
            const float2 wx = max(1.0 - abs(float2(o.x, o.x + 1.0)) / kSelfTent, 0.0);
            const float2 wy = max(1.0 - abs(float2(o.y, o.y + 1.0)) / kSelfTent, 0.0);
            const float4 own = p.depth - kSelfBias.x + float4(dot(p.slope, o + float2(0.0, 1.0)), dot(p.slope, o + 1.0),
                                                            dot(p.slope, o + float2(1.0, 0.0)), dot(p.slope, o));
            sum += dot(saturate((own - d) / (kSelfBias.y - kSelfBias.x)),
                       float4(wx.x * wy.y, wx.y * wy.y, wx.y * wy.x, wx.x * wy.x));
        }
    }
    return sum / float(kSelfTent * kSelfTent);
}

// What a point's own shadow leaves of its light, into g_self_keep.
void self_keep(Texture2D map, SelfPoint p) {
    const float takes = p.takes * (1.0 - g_face_takes);
    if (takes > 0.0) {
        const float4 which = float4(p.light == 0 ? 1.0 : 0.0, p.light == 1 ? 1.0 : 0.0, p.light == 2 ? 1.0 : 0.0,
                                    p.light == 3 ? 1.0 : 0.0);
        g_self_keep *= 1.0 - which * (takes * self_shut(map, p));
    }
}

// How much of an eye's light the upper lid leaves `height` up the eyeball
// (in radii), and how much of the iris's colour the ring round it leaves at
// `r` half widths from the iris texture's middle; the face shown by `weight`.
float lid_light(float height, float weight) {
    return 1.0 - kLidShade * weight * smoothstep(kLidFrom, kLidTo, height);
}
float limbal_light(float r, float weight) {
    return 1.0 - kLimbalShade * weight * smoothstep(kLimbalFrom, kLimbalTo, r);
}

// What a lens gives back (linear): the local lights' highlights and its
// surroundings (the cube map nearest the body, or without one the ambient
// cube), by glass's Fresnel for its two faces; seen from behind as from the front.
float3 lens_shine(float3 position, float3 normal, float3 world) {
    const float3 v = normalize(model_eye() - position);
    float3 n = direction_of(normal);
    n = dot(n, v) < 0.0 ? -n : n;
    const uint b = pc.lights_block;
    float3 shine = (wet_local(b, position, n, v, kLensGloss) * light_keep(0) +
                    wet_local(b + 4, position, n, v, kLensGloss) * light_keep(1) +
                    wet_local(b + 8, position, n, v, kLensGloss) * light_keep(2) +
                    wet_local(b + 12, position, n, v, kLensGloss) * light_keep(3)) * kLensShine;
    if (pc.envmap_block != 0) {
        shine += to_linear(envmap_reflection(direction_to_world(n), shader_data[pc.envmap_block].xyz - world, envmap,
                                             texture_sampler, 0.0));
    } else {
        shine += cube_light(reflect(-v, n));
    }
    return shine * schlick(kLensMirror, n, v);
}

float4 ps_colour(VSOutput input) {
    // Across the triangle's own plane, for the lamps' shadows (here, before anything is cut out).
    // (On its normal's side: a body's normals stand off its faces.)
    float3 lamp_face = cross(ddx(input.model_position), ddy(input.model_position));
    lamp_face = dot(lamp_face, input.model_normal) < 0.0 ? -lamp_face : lamp_face;
    float4 base = base_texture.Sample(texture_sampler, input.uv);
    // OpenBL's conversation face: how much of it shows on this draw (0: this is not the one, or not such a pass).
    const bool face_pass = pc.lights_block != 0 &&
                           !(pc.flags & (kOverlay | kBurn | kRefract | kModulate | kShadowBuild | kUnlit));
    const float face = face_pass ? shader_data[pc.lights_block + kEyeRow].w : 0.0;
    if (face > 0.0 && pc.overlay.w > 0.5 && (pc.flags & kPixelLight)) {
        // The head's own shadow from its key light. (Here, before anything
        // is cut out: the lookup takes the screen's derivatives.)
        const float4 info = shader_data[pc.lights_block + kFaceRow + 3];
        if (info.x > 0.0) {
            g_face_slot = (uint)info.y;
            g_face_cut = info.x * face_shadow(input.model_position, input.model_normal, pc.overlay.w > 1.5);
        }
    }
    // OpenBL's: the body's own shadows from its lights. The points here,
    // before anything is cut out; the maps are asked once the pixel is
    // known to be drawn.
    const bool self_pass = face_pass && (pc.flags & kPixelLight) != 0;
    SelfPoint self0 = self_none(), self1 = self_none(), self2 = self_none();
    if (self_pass) {
        self0 = self_point(0, input.model_position, input.model_normal);
        self1 = self_point(1, input.model_position, input.model_normal);
        self2 = self_point(2, input.model_position, input.model_normal);
    }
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
    float4 iris = float4(0, 0, 0, 0); // Eyes: the iris over the eyeball, by its alpha.
    if (pc.flags & kEyes) {
        // The iris turned to where the eye looks (Source's eyeball projection,
        // computed per eyeball on the CPU). Without one: the eye mesh's UVs are
        // a front projection of the eyeball, the iris disc in the middle.
        float2 iris_uv = (input.uv - 0.5) / kIrisSize + 0.5;
        if (pc.flags & kIrisProjected) {
            const float4 iu = shader_data[pc.params_row + 4], iv = shader_data[pc.params_row + 5];
            iris_uv = float2(dot(iu.xyz, input.model_position) + iu.w, dot(iv.xyz, input.model_position) + iv.w);
        }
        iris = iris_texture.Sample(texture_sampler, iris_uv);
        iris.a *= all(iris_uv >= 0.0) && all(iris_uv <= 1.0) ? 1.0 : 0.0; // The sampler repeats.
        if (face > 0.0 && (pc.flags & kIrisProjected)) {
            iris.rgb *= limbal_light(length(iris_uv - 0.5) * 2.0, face); // The conversation face: the ring round the iris.
        }
        if (!(pc.flags & kVampire)) {
            base.rgb = lerp(base.rgb, iris.rgb, iris.a);
        }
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
        alpha_test(base.a, pc.alpha_ref, minified(base_texture, input.uv));
    } else if ((pc.flags & kTranslucent) && pc.alpha_ref < 0.0) {
        // The blended part of hair in two parts: the reference negated says so.
        fringe_test(base.a, -pc.alpha_ref);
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
    if (pc.lights_block != 0 && (pc.flags & (kBump | kPixelLight)) && !(pc.flags & kUnlit)) {
        // OpenBL's lamp shadows: what stands between the lamps and the body.
        lamp_keeps(input.model_position, input.model_normal);
        flash_keeps(input.model_position, input.model_normal, lamp_face); // And a flash.
    }
    if (self_pass) {
        // And what of the body itself stands between each of its lights and the pixel.
        self_keep(self_map0, self0);
        self_keep(self_map1, self1);
        self_keep(self_map2, self2);
        if (shader_data[pc.lights_block + kSelfRow + 3].z > 0.5) {
            const float kept = min(min(g_self_keep.x, g_self_keep.y), min(g_self_keep.z, g_self_keep.w));
            return float4(kept, kept, kept, 1.0) * float4(0.5, 0.5, 0.5, 1.0);
        }
    }
    if (pc.flags & (kBump | kPixelLight)) {
        const float3 lit_normal = (pc.flags & kBump) ? bumped : direction_of(input.model_normal);
        // (A normal map's light is the original's, by the pixel's normal throughout.)
        light = (pc.flags & kBump) ? model_light(input.model_position, lit_normal, (pc.flags & kPixelLight) != 0)
                                   : model_light_faced(input.model_position, lit_normal, input.facing);
        if (pc.flags & kTeeth) {
            light *= teeth_light(lit_normal);
        }
    }
    // OpenBL's skin and eyes (docs/RENDERING.md#skin-and-eyes).
    float3 shine = float3(0, 0, 0);
    float cold = 0.0; // How much of a Kindred's skin this is.
    if ((pc.flags & kSkin) && !(pc.flags & kUnlit) && pc.lights_block != 0) {
        const float3 n = (pc.flags & kBump) ? bumped : normalize(input.model_normal);
        const float3 v = normalize(model_eye() - input.model_position);
        if (pc.flags & kEyes) {
            shine = eye_shine(n, v);
        } else {
            const float likeness = skin_likeness(base.rgb);
            // A body's colour test also takes brown cloth and leather: less there.
            const float amount = (pc.flags & kSkinHead) ? lerp(0.6, 1.0, likeness) : likeness * 0.6;
            if (amount > 0.0) {
                const bool kindred = (pc.flags & kKindred) != 0;
                cold = kindred ? min(likeness, amount) : 0.0;
                float3 sheen;
                light = lerp(light, skin_light(input.model_position, n, v, amount, kindred ? kKindredBlood : 1.0, sheen),
                             amount);
                shine = sheen * amount;
            }
        }
    }
    if (face > 0.0 && (pc.flags & kIrisProjected)) {
        // The conversation face: the upper lid's shade on the eye, up the eye as it looks.
        const float4 ball = shader_data[pc.params_row + 6];
        const float3 up = -normalize(shader_data[pc.params_row + 5].xyz);
        const float lid = lid_light(dot(input.model_position - ball.xyz, up) / max(ball.w, 1e-3), face);
        light *= lid;
        shine *= lid;
    }
    float3 albedo = to_linear(base.rgb);
    albedo = lerp(albedo, kKindredGrey * dot(albedo, float3(0.2126, 0.7152, 0.0722)), cold * kKindredCold);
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
    if ((pc.flags & kEnvmap) && (pc.flags & kPixelLight) && pc.envmap_block != 0 && pc.lights_block != 0 &&
        shader_data[pc.envmap_block].w > 0.5) {
        const uint mode = (pc.flags >> kEnvmapMaskShift) & 3;
        if ((pc.flags & kBump) || mode != 0) {
            const float3 mask = ((pc.flags & kBump) ? bump.aaa
                                 : mode == 2        ? (1.0 - base.a).xxx
                                 : mode == 1        ? envmap_mask.Sample(texture_sampler, input.uv).rgb
                                                    : envmap_mask.Sample(texture_sampler, input.uv).aaa) *
                                shader_data[pc.params_row + 6].rgb;
            shine += lamp_highlights(input.model_position, (pc.flags & kBump) ? bumped : normalize(input.model_normal),
                                     normalize(model_eye() - input.model_position), mask, light);
        }
    }
    const float4 tint = shader_data[pc.params_row + 2]; // $color, $alpha.
    float3 color = albedo * tint.rgb * ((pc.flags & kUnlit) ? float3(1, 1, 1) : light);
    if ((pc.flags & kVampire) && (pc.flags & kEyes)) {
        // $vampire: the iris over the lit eyeball as it is, unlit, so that
        // it shows in the dark (eyes_vampire_overbright2.psh); mixed as the
        // original mixes them, encoded.
        color = pow(max(lerp(to_gamma(color), iris.rgb, iris.a), 0.0), 2.2);
    }
    color += shine;
    if (pc.flags & kSelfIllum) {
        color = lerp(color, albedo * shader_data[pc.params_row + 3].rgb, base.a);
    }
    float alpha = (pc.flags & kTranslucent) ? base.a * tint.a : ((pc.flags & kFade) ? tint.a : 1.0);
    if (face > 0.0 && pc.overlay.x > 0.5) {
        // The conversation face: a lens gives light back as glass does, over
        // what shows through it (its alpha up by as much as it shines).
        const float3 glass = lens_shine(input.model_position, input.model_normal, input.world) * face;
        const float over = alpha + (1.0 - alpha) * saturate(dot(glass, float3(0.2126, 0.7152, 0.0722)));
        color = (color * alpha + glass) / max(over, 1e-3);
        alpha = over;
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
    if ((pc.flags & kIrisProjected) && !(pc.flags & kUnlit) && pc.lights_block != 0) {
        // The eye's glints, added to the lit eye as the original's shader adds them.
        encoded += eye_glint(input.model_position, (pc.flags & kSkin) != 0, input.depth_z.x);
    }
    if (pc.flags & kOverlay) {
        return float4(encoded * pc.overlay.rgb * (1.0 - fog), 1.0);
    }
    const float3 result = (pc.flags & kAdditive) ? encoded * (1.0 - fog) : fogged(encoded, fog_color, fog);
    if (!(pc.flags & (kTranslucent | kFade | kAdditive | kUnlit))) {
        gives_back(result, (pc.flags & kSelfIllum) ? base.a : ((pc.flags & kVampire) && (pc.flags & kEyes)) ? iris.a : 0.0);
    }
    return float4(result, alpha);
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
