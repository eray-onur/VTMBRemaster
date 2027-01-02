// OpenBL's: what a flash's light is stopped by besides the walls: people,
// furniture, doors (docs/RENDERING.md#shadows-from-a-flash).
// render/flash_shadow.hpp says how the light's depth map is laid out. For
// world.hlsl, prop.hlsl and skinned.hlsl, whose bind groups hold the lamps'
// depth maps: a flash's is the lowest row of one. After six_views.hlsli.

static const float kFlashFace = 256.0;
static const float kFlashRim = 4.0;
static const float kFlashTop = 1536.0;
static const float kFlashNear = 3.0;
static const float kFlashFar = 1024.0;
// A point is looked up off its surface by this many units and texels there,
// and what is nearer the light than it by less than these units, and this
// share of its distance, is not in the way.
static const float2 kFlashOffset = float2(0.25, 1.5);
static const float2 kFlashBias = float2(0.5, 0.01);

// The share of a flash's light that reaches the point `v` from it, 0 to 1;
// `n`: the unit normal there; `face`: across the triangle's own plane, of
// any length, towards the viewer (lamp_reaches'). All along the world's
// axes.
float flash_reaches(Texture2D<float> map, float3 v, float3 n, float3 face) {
    if (dot(n, v) >= 0.0) {
        return 1.0; // (Turned from the light: it has none of it to lose.)
    }
    // The map holds the triangles as they are, whatever a smoothed normal says.
    const float g2 = dot(face, face);
    if (g2 > 1e-20) {
        face *= rsqrt(g2);
        n = dot(face, n) < -0.25 ? -face : face; // (lamp_reaches' kLampOtherSide.)
        if (dot(n, v) >= 0.0) {
            return 1.0;
        }
    }
    v += n * (kFlashOffset.x + kFlashOffset.y * 2.0 * length(v) / kFlashFace);
    const SixPlace place = six_place(v, kFlashFace, kFlashRim);
    const float depth = place.depth;
    if (depth <= kFlashNear) {
        return 1.0;
    }
    const float2 corner = float2((float)place.view * kFlashFace, kFlashTop);
    const float2 t = place.texel - 0.5;
    const float2 base = floor(t);
    const float2 f = t - base;
    // Percentage-closer filtering over 4 x 4 texels, tent-weighted, as the lamps'.
    const float wx[4] = {1.0 - f.x, 1.0, 1.0, f.x};
    const float wy[4] = {1.0 - f.y, 1.0, 1.0, f.y};
    const float nearest = depth - kFlashBias.x - depth * kFlashBias.y;
    float shadow = 0.0;
    [unroll] for (int y = 0; y < 4; ++y) {
        [unroll] for (int x = 0; x < 4; ++x) {
            const float2 at = corner + clamp(base + float2(x - 1, y - 1), 0.0, kFlashFace - 1.0);
            const float stored = map.Load(int3((int2)at, 0));
            const float caster = kFlashFar * kFlashNear / (stored * (kFlashFar - kFlashNear) + kFlashNear);
            shadow += (caster < nearest ? 1.0 : 0.0) * wx[x] * wy[y];
        }
    }
    return 1.0 - shadow / 9.0;
}

// Which of the four dynamic lights has map `map` (1 the first, 2 the
// second; `which`: each light's own, 0 where nothing stops it); 4: none
// has. A map is one flash's, so a pixel looks each up once, whichever light
// it is: looking for every light in both added some 20 s to the minute the
// driver takes over the shaders at a new build's first start.
uint flash_of(float4 which, float map) {
    const bool4 has = abs(which - map) < 0.5;
    return has.x ? 0u : has.y ? 1u : has.z ? 2u : has.w ? 3u : 4u;
}
// The four lights' shares, by each map's.
float4 flash_shares(float4 which, float first, float second) {
    return (abs(which - 1.0) < 0.5 ? first.xxxx : float4(1.0, 1.0, 1.0, 1.0)) *
           (abs(which - 2.0) < 0.5 ? second.xxxx : float4(1.0, 1.0, 1.0, 1.0));
}
