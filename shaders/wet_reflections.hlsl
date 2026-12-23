// OpenBL's wet reflections (render/wet_reflections.hpp;
// docs/RENDERING.md#wet-reflections): rain-wet ground mirrors what is drawn
// above it. ps_march: at half the view's size, for ground the rain falls on
// (game::RainCover's columns: facing up, at the height where the rain stops
// in its column, which ends on a surface), a ray from the eye reflected off
// it and marched through the view's depth (screen-space reflections), and
// the scene's colour where it hits. ps_apply: over the view, that blurred
// down the screen (wet asphalt and paving are rough: the lamps and signs in
// them stretch into streaks), weighted by Fresnel's law and the ground's
// gloss, and the wet ground darkened a little.
//
// Shader data (uint4s): a header of kHeader rows, then where rain stops
// (rain_cover.hlsli).
//   0: the grid's corner x, y (cells, as int), cells on a side, cell size
//   1: depth_to_z (the projection's [2][2] and [3][2]), focal (its [0][0], [1][1])
//   2: one full-size pixel in uv (xy), strength (how wet), darkening
//   3-5: the inverse view's rows (view space to the world)
//   6: eye xyz, the grid's reach about it (horizontally)
//   7: fog colour rgb, fog mode   8: fog start, end, water z, eye z
//   9: the blur's reach in uv (x), unused...

#include "color.hlsli"

static const uint kHeader = 10;

[[vk::binding(0, 1)]] StructuredBuffer<uint4> data;
static const uint kCoverRow = 0;
static const uint kCoverStart = kHeader;

#include "rain_cover.hlsli"

struct PushConstants {
    uint mode; // Unused: the entry points differ.
    float pad[3];
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

[[vk::binding(0, 0)]] SamplerState linear_sampler;
[[vk::binding(1, 0)]] Texture2D<float> depth_texture;
// ps_march's: the scene drawn so far; ps_apply's: ps_march's.
[[vk::binding(2, 0)]] Texture2D input_texture;

struct VSInput {
    [[vk::location(0)]] float2 corner : POSITION; // 0..1.
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

VSOutput vs_main(VSInput input) {
    VSOutput output;
    output.position = float4(input.corner * 2.0 - 1.0, 0.0, 1.0);
    output.uv = input.corner;
    return output;
}

static const uint kSteps = 28;       // The march's steps, growing by kGrowth from kFirstStep.
static const float kFirstStep = 3.0;
static const float kGrowth = 1.26;
static const uint kRefine = 5;       // Halvings between the last step missed and the one hit.
static const float kMaxLength = 3000.0; // How far a ray goes, in world units.

float2 depth_to_z() { return asfloat(data[1].xy); }
float2 focal() { return asfloat(data[1].zw); }
float2 texel() { return asfloat(data[2].xy); }
float strength() { return asfloat(data[2].z); }
float darkening() { return asfloat(data[2].w); }
float3 eye() { return asfloat(data[6].xyz); }
float reach() { return asfloat(data[6].w); }

float depth_at(int2 p) {
    uint w, h;
    depth_texture.GetDimensions(w, h);
    return depth_texture.Load(int3(clamp(p, int2(0, 0), int2(w - 1, h - 1)), 0));
}

float distance_of(float depth) { return depth_to_z().y / (depth + depth_to_z().x); }

bool sky(float depth) { return depth >= 0.999999; }

// The view-space point drawn at full-size pixel p (x right, y down, z
// ahead), as ambient occlusion reads it.
float3 point_at(int2 p) {
    const float z = distance_of(depth_at(p));
    const float2 ndc = (float2(p) + 0.5) * texel() * 2.0 - 1.0;
    return float3(ndc / focal() * z, z);
}

// Where on the screen (uv) a view-space point is drawn.
float2 uv_of(float3 q) { return (q.xy * focal() / q.z) * 0.5 + 0.5; }

// From view space (x right, y down, z ahead) to the world: the view's own
// space has z behind.
float3 to_world(float3 q) {
    const float4 v = float4(q.xy, -q.z, 1.0);
    return float3(dot(asfloat(data[3]), v), dot(asfloat(data[4]), v), dot(asfloat(data[5]), v));
}
float3 to_world_dir(float3 d) {
    const float4 v = float4(d.xy, -d.z, 0.0);
    return float3(dot(asfloat(data[3]), v), dot(asfloat(data[4]), v), dot(asfloat(data[5]), v));
}

// How much of full-size pixel p is wet ground that mirrors (its gloss, faded
// on slopes and towards the grid's edge), its view-space point `c` and
// normal `n` (towards the eye); 0 for anything else.
float wet_at(int2 p, out float3 c, out float3 n) {
    c = 0.0;
    n = float3(0.0, 0.0, -1.0);
    const float depth = depth_at(p);
    if (depth <= 0.1 || sky(depth)) {
        return 0.0; // The view model, or the sky.
    }
    c = point_at(p);
    // The normal from the nearer neighbour on each axis, so edges do not bend it.
    const float3 l = point_at(p - int2(1, 0)), r = point_at(p + int2(1, 0));
    const float3 u = point_at(p - int2(0, 1)), d = point_at(p + int2(0, 1));
    const float3 dx = abs(r.z - c.z) < abs(c.z - l.z) ? r - c : c - l;
    const float3 dy = abs(d.z - c.z) < abs(c.z - u.z) ? d - c : c - u;
    n = normalize(cross(dx, dy));
    if (dot(n, c) > 0.0) {
        n = -n;
    }
    const float up = to_world_dir(n).z;
    if (up < 0.75) {
        return 0.0;
    }
    const float3 w = to_world(c);
    const float floor_z = cover_floor(w.xy);
    // At the height where the column's rain stops: not under a roof, an
    // awning or a car. Depth's precision falls with distance.
    if (floor_z >= kNone || abs(w.z - floor_z) > 14.0 + c.z * 0.004 || !cover_surface(w.xy)) {
        return 0.0;
    }
    const float from_eye = length(w.xy - eye().xy);
    return cover_gloss(w.xy) * smoothstep(0.75, 0.92, up) * (1.0 - smoothstep(reach() * 0.7, reach(), from_eye));
}

// A pixel's offset into the march's first step, so its banding turns into
// a fine noise the blur takes out (interleaved gradient noise).
float noise(int2 p) { return frac(52.9829189 * frac(dot(float2(p), float2(0.06711056, 0.00583715)))); }

float4 ps_march(VSOutput input) : SV_Target {
    const int2 half_p = int2(input.position.xy);
    const int2 p = half_p * 2;
    float3 c, n;
    if (wet_at(p, c, n) <= 0.0) {
        return 0.0;
    }
    const float3 v = normalize(c);
    const float3 r = reflect(v, n);
    // A bias off the ground, so the ray does not hit the ground it leaves.
    const float3 start = c + n * (0.5 + c.z * 0.002);
    float t = kFirstStep * (0.5 + noise(half_p)), last = 0.0, step = kFirstStep;
    for (uint i = 0; i < kSteps && t < kMaxLength; ++i) {
        const float3 q = start + r * t;
        if (q.z < 1.0) {
            break; // Behind the eye.
        }
        const float2 uv = uv_of(q);
        if (any(uv < 0.0) || any(uv > 1.0)) {
            break; // Off the screen: nothing to show.
        }
        const float depth = depth_at(int2(uv / texel()));
        if (sky(depth)) {
            // Over the sky: nothing nearer there; seen long enough, the
            // ray has left for it.
            if (t > 400.0) {
                const float edge = saturate(min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y)) / 0.08);
                return float4(input_texture.SampleLevel(linear_sampler, uv, 0).rgb * edge, edge);
            }
        } else {
            const float scene = distance_of(depth);
            const float behind = q.z - scene;
            const float thickness = max(8.0, step * 1.5) + q.z * 0.01;
            if (behind > 0.0 && behind < thickness && depth > 0.1) {
                // Between the last step and this one, to within a few units.
                float lo = last, hi = t;
                for (uint k = 0; k < kRefine; ++k) {
                    const float mid = (lo + hi) * 0.5;
                    const float3 m = start + r * mid;
                    const float sd = depth_at(int2(uv_of(m) / texel()));
                    if (!sky(sd) && m.z > distance_of(sd)) {
                        hi = mid;
                    } else {
                        lo = mid;
                    }
                }
                const float2 hit = uv_of(start + r * hi);
                // Faded near the screen's edges, and as the ray grows long.
                const float edge = saturate(min(min(hit.x, 1.0 - hit.x), min(hit.y, 1.0 - hit.y)) / 0.08);
                const float k = edge * (1.0 - smoothstep(kMaxLength * 0.5, kMaxLength, hi));
                return float4(input_texture.SampleLevel(linear_sampler, hit, 0).rgb * k, k);
            }
        }
        last = t;
        step *= kGrowth;
        t += step;
    }
    return 0.0;
}

float4 ps_apply(VSOutput input) : SV_Target {
    const int2 p = int2(input.position.xy);
    float3 c, n;
    const float wet = wet_at(p, c, n) * strength();
    if (wet <= 0.0) {
        discard;
    }
    // Down the screen only: the streaks of a rough wet street.
    static const float kWeights[7] = {0.1995, 0.1760, 0.1210, 0.0648, 0.0270, 0.0088, 0.0022};
    const float spread = asfloat(data[9].x);
    float4 sum = input_texture.SampleLevel(linear_sampler, input.uv, 0) * kWeights[0];
    float total = kWeights[0];
    [unroll] for (int i = 1; i < 7; ++i) {
        [unroll] for (int s = -1; s <= 1; s += 2) {
            const float2 uv = input.uv + float2(0.0, spread * (float)(i * s) / 6.0);
            sum += input_texture.SampleLevel(linear_sampler, uv, 0) * kWeights[i];
            total += kWeights[i];
        }
    }
    const float4 mirrored = sum / total;
    // Schlick's Fresnel for water (F0 0.02): little looking down, most
    // looking along the street.
    const float facing = saturate(dot(-normalize(c), n));
    const float fresnel = 0.02 + 0.98 * pow(1.0 - facing, 5.0);
    const float3 w = to_world(c);
    const float fog = fog_amount(c.z, w.z, asfloat(data[7]), asfloat(data[8]));
    const float k = wet * (1.0 - fog);
    const float shown = fresnel * mirrored.a;
    // Premultiplied: the reflection added, what is under it dimmed by it and
    // by the water's darkening.
    return float4(mirrored.rgb * fresnel * k, saturate(k * (darkening() + shown)));
}
