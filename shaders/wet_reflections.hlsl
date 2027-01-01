// OpenBL's wet reflections (render/wet_reflections.hpp;
// docs/RENDERING.md#wet-reflections): rain-wet ground mirrors what is drawn
// above it. ps_march: at half the view's size, for ground the rain falls on
// (game::RainCover's columns: facing up, at the height where the rain stops
// in its column, which ends on a surface), a ray from the eye reflected off
// it and marched through the view's depth (screen-space reflections), and
// the scene's colour where it hits. ps_apply: over the view, that blurred
// down the screen (wet asphalt and paving are rough: the lamps and signs in
// them stretch into streaks), weighted by Fresnel's law and the ground's
// gloss, and the wet ground darkened a little. Puddles: on flat, hard
// ground, patches from a noise fixed in the world that spread as it gets
// wetter, mirroring sharply, darker, broken by the rings of the drops
// landing in them (the streets' reflections by fainter ones).
// Floor reflections (docs/RENDERING.md#floor-reflections): polished floors
// (gloss_texture, WorldRenderer::draw_floor_gloss's) mirror too, wet or not,
// sharply and without the water's darkening.
//
// Shader data (uint4s): a header of kHeader rows, then where rain stops
// (rain_cover.hlsli).
//   0: the grid's corner x, y (cells, as int), cells on a side, cell size
//   1: depth_to_z (the projection's [2][2] and [3][2]), focal (its [0][0], [1][1])
//   2: one full-size pixel in uv (xy), strength (how wet), darkening
//   3-5: the inverse view's rows (view space to the world)
//   6: eye xyz, the grid's reach about it (horizontally)
//   7: fog colour rgb, fog mode   8: fog start, end, water z, eye z
//   9: the blur's reach in uv (x), the rain's strength, time, puddles (0 or 1)
//   10: the streets mirror (0 or 1), how many steps follow, floors mirror (0 or 1), the cover is given (0 or 1)
//   11-18: where feet stepped in puddles: x, y, seconds since, strength
//   19: the lamps that streak: how many, and the row they start at (after the
//       cover's words): two rows a lamp, its place and reach, its colour and
//       its table of walls' row; then the tables (light_walls.hlsli)

#include "color.hlsli"

static const uint kFootsteps = 8;
static const uint kStreakRow = 11 + kFootsteps;
static const uint kHeader = kStreakRow + 1;

[[vk::binding(0, 1)]] StructuredBuffer<uint4> data;
static const uint kCoverRow = 0;
static const uint kCoverStart = kHeader;

#include "rain_cover.hlsli"

float4 light_wall_row(uint i) { return asfloat(data[i]); }
#include "light_walls.hlsli"

struct PushConstants {
    uint mode; // Unused: the entry points differ.
    float pad[3];
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

[[vk::binding(0, 0)]] SamplerState linear_sampler;
[[vk::binding(1, 0)]] Texture2D<float> depth_texture;
// ps_march's: the scene drawn so far; ps_apply's: ps_march's.
[[vk::binding(2, 0)]] Texture2D input_texture;
// How much each pixel of a polished floor mirrors (.r; black without floors).
[[vk::binding(3, 0)]] Texture2D gloss_texture;
// ps_apply's: ps_streaks' (black without lamps).
[[vk::binding(4, 0)]] Texture2D streak_texture;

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
// A polished floor's, which mirrors sharply: over as far a way, no stride
// over what is thin (a stair's side, its handrail), whose picture would
// come out in teeth and pieces.
static const uint kFloorSteps = 72;
static const float kFloorFirstStep = 2.0;
static const float kFloorGrowth = 1.065;
static const uint kRefine = 8;       // Halvings between the last step missed and the one hit.
static const float kMaxLength = 3000.0; // How far a ray goes, in world units.
static const float kPuddleDarkening = 0.25;
// How much of the ground under it a street's reflection hides, of what a
// puddle's does: a wet street is rough, its film broken by its grit, and
// the lit ground still shows through what it mirrors (a lamp's pool keeps
// its colour).
static const float kStreetCover = 0.5;
// Polished floors: their blur's narrowing (of the wet street's), strength
// (times the material's), the share of it looking straight down (Fresnel's
// rise past it along the floor), and how much of what is under it it dims.
static const float kFloorSharpness = 1.0;
static const float kFloorStrength = 2.5;
static const float kFloorFacing = 0.5;
static const float kFloorCover = 0.3;

float2 depth_to_z() { return asfloat(data[1].xy); }
float2 focal() { return asfloat(data[1].zw); }
float2 texel() { return asfloat(data[2].xy); }
float strength() { return asfloat(data[2].z); }
float darkening() { return asfloat(data[2].w); }
float3 eye() { return asfloat(data[6].xyz); }
float reach() { return asfloat(data[6].w); }
float rain() { return asfloat(data[9].y); }
float now() { return asfloat(data[9].z); }
bool puddles() { return asfloat(data[9].w) > 0.5; }
bool streets() { return asfloat(data[10].x) > 0.5; }
bool floors() { return asfloat(data[10].z) > 0.5; }
bool has_cover() { return asfloat(data[10].w) > 0.5; }

float depth_at(int2 p) {
    uint w, h;
    depth_texture.GetDimensions(w, h);
    return depth_texture.Load(int3(clamp(p, int2(0, 0), int2(w - 1, h - 1)), 0));
}

float distance_of(float depth) { return depth_to_z().y / (depth + depth_to_z().x); }

bool sky(float depth) { return depth <= 0.000001; }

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

uint hash_u(uint x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
float hash_f(uint x) { return (float)(hash_u(x) & 0xffffffu) / 16777216.0; }
uint hash_cell(int2 c) { return hash_u(asuint(c.x) * 73856093u ^ asuint(c.y) * 19349663u); }

float value_noise(float2 p) {
    const int2 i = (int2)floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    const float a = hash_f(hash_cell(i)), b = hash_f(hash_cell(i + int2(1, 0)));
    const float c = hash_f(hash_cell(i + int2(0, 1))), d = hash_f(hash_cell(i + int2(1, 1)));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

static const float kPuddleScale = 150.0; // World units across the noise's broad patches,
static const float kPuddleDetail = 45.0; // and its ragged edges.

// How much of the ground at world `xy` is under a puddle, `wet` (0..1) wet:
// the noise's highest places, more of them the wetter.
float puddle_at(float2 xy, float wet) {
    const float n = 0.7 * value_noise(xy / kPuddleScale) + 0.3 * value_noise(xy / kPuddleDetail + 31.7);
    const float threshold = 0.73 - 0.08 * wet;
    return smoothstep(threshold, threshold + 0.03, n);
}

// The slope (d height / d x, d y) of the rain's rings on water at world
// `xy`: a drop a cell of kRippleCell units, each landing again every 0.6
// to 1.1 s at a place of its own, its ring spreading at kRippleSpeed.
static const float kRippleCell = 22.0;
static const float kRippleSpeed = 28.0;
float2 ripple_slope(float2 xy, float t) {
    const int2 base = (int2)floor(xy / kRippleCell);
    float2 slope = 0.0;
    [unroll] for (int dy = -1; dy <= 1; ++dy) {
        [unroll] for (int dx = -1; dx <= 1; ++dx) {
            const int2 c = base + int2(dx, dy);
            const uint h = hash_cell(c);
            const float period = 0.6 + 0.5 * hash_f(h ^ 0x9e3779b9u);
            const float phase = t / period + hash_f(h ^ 0x85ebca6bu);
            // A new place each landing.
            const uint drop = hash_u(h ^ (uint)floor(phase));
            const float2 centre = (float2(c) + float2(hash_f(drop), hash_f(drop ^ 0xc2b2ae35u))) * kRippleCell;
            const float age = frac(phase) * period;
            const float2 d = xy - centre;
            const float dist = length(d);
            const float x = dist - age * kRippleSpeed;
            const float fade = 1.0 - frac(phase);
            const float envelope = fade * fade * saturate(1.0 - abs(x) / 5.0);
            slope += d / max(dist, 1e-3) * cos(x * 1.3) * envelope;
        }
    }
    return slope;
}

// The same of the rings feet make in the puddles (Wet Footsteps).
static const float kStepSeconds = 0.8; // game::WetFootsteps::kRingSeconds.
float2 step_slope(float2 xy) {
    float2 slope = 0.0;
    const uint count = min((uint)asfloat(data[10].y), kFootsteps);
    for (uint i = 0; i < count; ++i) {
        const float4 s = asfloat(data[11 + i]);
        const float2 d = xy - s.xy;
        const float dist = length(d);
        const float x = dist - 3.0 - s.z * 32.0;
        const float fade = saturate(1.0 - s.z / kStepSeconds);
        slope += d / max(dist, 1e-3) * cos(x * 0.9) * saturate(1.0 - abs(x) / 8.0) * fade * s.w * 2.0;
    }
    return slope;
}

struct Wet {
    float street; // How much of it mirrors as a wet street (its gloss, faded on slopes and at the grid's edge).
    float puddle; // How much of it is under a puddle.
    float floor;  // How much of it mirrors as a polished floor.
    float3 c;     // Its view-space point,
    float3 n;     // normal (towards the eye),
    float3 w;     // and place in the world.
};

// Full-size pixel p, if it is ground the rain falls on: nothing for
// anything else.
Wet wet_at(int2 p) {
    Wet o;
    o.street = 0.0;
    o.puddle = 0.0;
    o.floor = 0.0;
    o.c = 0.0;
    o.n = float3(0.0, 0.0, -1.0);
    o.w = 0.0;
    const float depth = depth_at(p);
    if (depth >= 0.9 || sky(depth)) {
        return o; // The view model, or the sky.
    }
    o.c = point_at(p);
    // The normal from the nearer neighbour on each axis, so edges do not bend it.
    const float3 c = o.c;
    const float3 l = point_at(p - int2(1, 0)), r = point_at(p + int2(1, 0));
    const float3 u = point_at(p - int2(0, 1)), d = point_at(p + int2(0, 1));
    const float3 dx = abs(r.z - c.z) < abs(c.z - l.z) ? r - c : c - l;
    const float3 dy = abs(d.z - c.z) < abs(c.z - u.z) ? d - c : c - u;
    o.n = normalize(cross(dx, dy));
    if (dot(o.n, c) > 0.0) {
        o.n = -o.n;
    }
    const float up = to_world_dir(o.n).z;
    if (up < 0.75) {
        return o;
    }
    o.w = to_world(c);
    if (floors()) {
        o.floor = gloss_texture.Load(int3(p, 0)).r;
    }
    if (!has_cover() || strength() <= 0.0) {
        return o;
    }
    const float floor_z = cover_floor(o.w.xy);
    // At the height where the column's rain stops: not under a roof, an
    // awning or a car. Depth's precision falls with distance.
    if (floor_z >= kNone || abs(o.w.z - floor_z) > 14.0 + c.z * 0.004 || !cover_surface(o.w.xy)) {
        return o;
    }
    const float from_eye = length(o.w.xy - eye().xy);
    const float k = 1.0 - smoothstep(reach() * 0.7, reach(), from_eye);
    const float gloss = cover_gloss(o.w.xy);
    o.street = streets() ? gloss * smoothstep(0.75, 0.92, up) * k : 0.0;
    // Puddles lie on flat ground that holds water (not grass, dirt or wood).
    if (puddles()) {
        o.puddle = puddle_at(o.w.xy, strength()) * smoothstep(0.96, 0.99, up) * smoothstep(0.6, 0.9, gloss) * k;
    }
    return o;
}

// A pixel's offset into the march's first step, so its banding turns into
// a fine noise the blur takes out (interleaved gradient noise).
float noise(int2 p) { return frac(52.9829189 * frac(dot(float2(p), float2(0.06711056, 0.00583715)))); }

// How far behind what the view shows a view-space point lies (negative:
// before it). Nothing hides a point over the sky or the view model.
float behind_at(float3 q) {
    const float depth = depth_at(int2(uv_of(q) / texel()));
    return sky(depth) || depth >= 0.9 ? -1e9 : q.z - distance_of(depth);
}

float4 ps_march(VSOutput input) : SV_Target {
    const int2 half_p = int2(input.position.xy);
    const int2 p = half_p * 2;
    const Wet o = wet_at(p);
    if (max(max(o.street, o.puddle), o.floor) <= 0.0) {
        return 0.0;
    }
    const float3 c = o.c, n = o.n;
    const float3 v = normalize(c);
    const float3 r = reflect(v, n);
    // A bias off the ground, so the ray does not hit the ground it leaves.
    const float3 start = c + n * (0.5 + c.z * 0.002);
    const bool fine = o.floor > max(o.street, o.puddle);
    const uint steps = fine ? kFloorSteps : kSteps;
    const float growth = fine ? kFloorGrowth : kGrowth;
    const float first = fine ? kFloorFirstStep * (0.75 + 0.5 * noise(half_p)) : kFirstStep;
    float t = fine ? first : first * (0.5 + noise(half_p)), last = 0.0, step = first;
    // Whether the last step lay behind what the view shows: hidden by it.
    bool hidden = false;
    for (uint i = 0; i < steps && t < kMaxLength; ++i) {
        const float3 q = start + r * t;
        if (q.z < 1.0) {
            break; // Behind the eye.
        }
        const float2 uv = uv_of(q);
        if (any(uv < 0.0) || any(uv > 1.0)) {
            break; // Off the screen: nothing to show.
        }
        // Over the sky nothing is nearer; seen long enough, the ray has
        // left for it.
        if (t > 400.0 && sky(depth_at(int2(uv / texel())))) {
            const float edge = saturate(min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y)) / 0.08);
            return float4(input_texture.SampleLevel(linear_sampler, uv, 0).rgb * edge, edge);
        }
        const bool behind = behind_at(q) > 0.0;
        if (behind != hidden) {
            // Where between the last step and this one it went behind, or
            // came out: `lo` as the last step was, `hi` as this one is.
            float lo = last, hi = t;
            for (uint k = 0; k < kRefine; ++k) {
                const float mid = (lo + hi) * 0.5;
                if ((behind_at(start + r * mid) > 0.0) == behind) {
                    hi = mid;
                } else {
                    lo = mid;
                }
            }
            // The point just behind: on the surface the ray went through
            // there, or far behind it, past the edge of what hides the ray?
            const float at = behind ? hi : lo;
            const float3 m = start + r * at;
            const bool on = behind_at(m) < 1.0 + step * 0.03 + m.z * 0.01;
            if (on && !behind) {
                // Out through the back of what hid it (a table top from
                // below): what it struck is not in the view, so nothing.
                return 0.0;
            }
            if (on) {
                const float2 hit = uv_of(m);
                // Faded near the screen's edges, and as the ray grows long.
                const float edge = saturate(min(min(hit.x, 1.0 - hit.x), min(hit.y, 1.0 - hit.y)) / 0.08);
                const float k = edge * (1.0 - smoothstep(kMaxLength * 0.5, kMaxLength, at));
                return float4(input_texture.SampleLevel(linear_sampler, hit, 0).rgb * k, k);
            }
            hidden = behind;
        }
        last = t;
        step *= growth;
        t += step;
    }
    return 0.0;
}

// Lamp streaks (docs/RENDERING.md#lamp-streaks): at half the view's size, the
// highlight each lamp near the eye leaves on the wet ground, on
// the screen or not, by the vector halfway between the eye and the lamp, which
// a flat surface seen along itself draws out towards the eye. Round its middle
// it is Blinn and Phong's; its ends run out longer.
static const float kStreetShine = 260.0;  // The highlight's power on a wet street,
static const float kPuddleShine = 2600.0; // and on a puddle.
static const float kStreakTail = 2.0;      // (The lobe's power: the lower, the longer its ends.)
static const float kStreakEnd = 0.01;     // (And where they stop.)
static const float kStreakStrength = 5.0;
// The most a streak adds, in the brightness of the ground it lies on, so that
// none shines out of the dark.
static const float kStreakMost = 20.0;
static const float kStreakGrit = 0.05;    // How far a street's grit tilts it,
static const float3 kLum = float3(0.3, 0.59, 0.11);

// The tilt of the street's grit at world `xy`, `texels` world units a pixel:
// a noise fixed in the world, each size of it gone where the pixels are too
// far apart to show it, so that it never twinkles.
float2 grit(float2 xy, float texels) {
    float2 tilt = 0.0;
    float size = 9.0;
    for (uint i = 0; i < 2; ++i) {
        const float shown = saturate(1.5 - 3.0 * texels / size);
        if (shown > 0.0) {
            const float2 p = xy / size;
            tilt += (float2(value_noise(p + 7.3), value_noise(p.yx + 91.1)) - 0.5) * shown;
        }
        size = 3.0;
    }
    return tilt;
}

float4 ps_streaks(VSOutput input) : SV_Target {
    const int2 p = int2(input.position.xy) * 2;
    const Wet o = wet_at(p);
    if (max(o.street, o.puddle) <= 0.0) {
        return 0.0;
    }
    const float3 v = normalize(eye() - o.w);
    // The ground's own normal; on flat ground straight up, since the one read
    // from the depth trembles in the distance.
    float3 n = to_world_dir(o.n);
    n = normalize(lerp(n, float3(0.0, 0.0, 1.0), smoothstep(0.9, 0.99, n.z)));
    const float texels = o.c.z * texel().y * 4.0 / focal().y / max(dot(n, v), 0.05);
    float2 tilt = grit(o.w.xy, texels) * kStreakGrit * (1.0 - o.puddle);
    if (rain() > 0.0) {
        tilt += ripple_slope(o.w.xy, now()) * rain() * lerp(0.01, 0.04, o.puddle) * saturate(1.5 - 0.5 * texels);
    }
    n = normalize(float3(n.xy - tilt, n.z));
    const float shine = lerp(kStreetShine, kPuddleShine, o.puddle);
    const uint lamps = (uint)asfloat(data[kStreakRow].x);
    const uint first = (uint)asfloat(data[kStreakRow].y);
    float3 sum = 0.0;
    [loop] for (uint i = 0; i < lamps; ++i) {
        const float4 at = asfloat(data[first + i * 2]);
        const float4 color = asfloat(data[first + i * 2 + 1]);
        const float3 to = at.xyz - o.w;
        const float d = length(to);
        if (d >= at.w || dot(to, n) <= 0.0) {
            continue;
        }
        const float off = 1.0 + shine / kStreakTail * (1.0 - dot(n, normalize(to / d + v)));
        // (Its ends cut where they no longer show, so that most of the street
        // asks nothing of the walls.)
        const float lobe = 1.0 / (off * off) - kStreakEnd;
        if (lobe <= 0.0) {
            continue;
        }
        const float fall = 1.0 - d / at.w;
        const float3 lit = color.rgb * (lobe * fall * fall * kStreakStrength);
        if (dot(lit, kLum) < 0.002) {
            continue;
        }
        sum += lit * light_walls_reach((uint)color.w, o.w + float3(0.0, 0.0, 1.0));
    }
    // No more than the ground's own brightness allows.
    const float most = kStreakMost * dot(input_texture.Load(int3(p, 0)).rgb, kLum);
    const float bright = dot(sum, kLum);
    return float4(sum * (most / max(most + bright, 1e-4)), 1.0);
}

float4 ps_apply(VSOutput input) : SV_Target {
    const int2 p = int2(input.position.xy);
    const Wet o = wet_at(p);
    const float amount = max(o.street, o.puddle) * strength();
    if (max(amount, o.floor) <= 0.0) {
        discard;
    }
    // How much of what it mirrors is a polished floor's, not the rain's.
    const float polished = o.floor / max(o.floor + amount, 1e-4);
    // The rings of the drops, full in puddles and fainter on the streets,
    // bend what is mirrored: the slope turned into the view, as a shift
    // on the screen, less with distance.
    float2 shift = 0.0;
    float2 slope = 0.0;
    if (rain() > 0.0 && amount > 0.0) {
        slope = ripple_slope(o.w.xy, now()) * rain() * lerp(0.25, 1.0, o.puddle) * (1.0 - polished);
    }
    if (o.puddle > 0.0) {
        slope += step_slope(o.w.xy) * o.puddle;
    }
    if (any(slope != 0.0)) {
        // The world's slope as a view-space direction (the view's rotation
        // is the inverse's transposed), its y down as the screen's.
        const float3 tilt = float3(asfloat(data[3]).x * slope.x + asfloat(data[4]).x * slope.y,
                                   asfloat(data[3]).y * slope.x + asfloat(data[4]).y * slope.y, 0.0);
        shift = tilt.xy * float2(1.0, -1.0) * (0.018 * 400.0 / max(o.c.z, 400.0));
    }
    // Down the screen: the streaks of a rough wet street; a puddle mirrors
    // sharply.
    static const float kWeights[7] = {0.1995, 0.1760, 0.1210, 0.0648, 0.0270, 0.0088, 0.0022};
    const float spread = asfloat(data[9].x) * (1.0 - 0.85 * max(o.puddle, polished * kFloorSharpness));
    const float2 at = input.uv + shift;
    float4 sum = input_texture.SampleLevel(linear_sampler, at, 0) * kWeights[0];
    float total = kWeights[0];
    [unroll] for (int i = 1; i < 7; ++i) {
        [unroll] for (int s = -1; s <= 1; s += 2) {
            const float2 uv = at + float2(0.0, spread * (float)(i * s) / 6.0);
            sum += input_texture.SampleLevel(linear_sampler, uv, 0) * kWeights[i];
            total += kWeights[i];
        }
    }
    float4 mirrored = sum / total;
    // The lamps' streaks, where the picture of what is above does not already
    // hold as much light: a lamp's own image on the screen and its streak are
    // one light, and as the lamp leaves the screen the streak stays. (Not on
    // a polished floor, whose picture is a sharp one.)
    const float3 streak = streak_texture.SampleLevel(linear_sampler, at, 0).rgb * (1.0 - polished);
    const float bright = dot(streak, kLum);
    if (bright > 0.0) {
        const float more = saturate(1.0 - dot(mirrored.rgb, kLum) / bright);
        mirrored.rgb += streak * more;
        mirrored.a = max(mirrored.a, saturate(bright) * more);
    }
    // Schlick's Fresnel for water (F0 0.02): little looking down, most
    // looking along the street.
    const float facing = saturate(dot(-normalize(o.c), o.n));
    const float fresnel = 0.02 + 0.98 * pow(1.0 - facing, 5.0);
    const float fog = fog_amount(o.c.z, o.w.z, asfloat(data[7]), asfloat(data[8]));
    const float k = amount * (1.0 - fog);
    const float shown = fresnel * mirrored.a;
    // A puddle darkens what is under it more than a wet street does.
    const float dark = lerp(darkening(), kPuddleDarkening, o.puddle);
    // Premultiplied: the reflection added, what is under it dimmed by it and
    // by the water's darkening.
    const float4 wet = float4(mirrored.rgb * fresnel * k, saturate(k * (dark + shown * lerp(kStreetCover, 1.0, o.puddle))));
    // A polished floor: as much as its material mirrors its cubemap, more
    // along it; what is under it (its cubemap's glint too) dimmed by part
    // of that, as the reflection takes the cubemap's place.
    const float f = o.floor * (1.0 - fog) * lerp(kFloorFacing, 1.0, pow(1.0 - facing, 5.0)) * kFloorStrength;
    const float4 polish = float4(mirrored.rgb * f, saturate(mirrored.a * f * kFloorCover));
    return lerp(wet, polish, polished);
}
