// The air of a burning forest (OpenBL's; docs/RENDERING.md#fire-air), in place
// of the stack of pictures Griffith Park's fire hangs about the player.
// ps_smoke: once over the view, by how far away what is seen lies: a thin
// even haze, four sheets of drifting smoke standing at set distances, each
// read from noise fixed in the world, and the light the fires throw into it.
// vs_spark/ps_spark: sparks, glowing streaks with a faint halo, and flakes of
// ash lying in the world as they rock and tumble (render::FireDrift).
//
// Shader data (float4s), a header of kHeader and then the sparks:
//   0: amount, time, where the smoke begins (units), blazes
//   1: the fire's colour rgb, a pixel's width at view depth 1
//   2: fog start, end, water z, eye z   3: fog colour rgb, mode
//   4..19: blazes, two each: origin and size; strength, unused
// A spark, three each: origin and size; its own number (0..1), how strong it
// is, kind (0 a spark, 1 ash), a spark's heat; its velocity, or a flake's
// tilt and yaw (radians).

#include "color.hlsli"

static const uint kHeader = 20;
static const uint kMaxBlazes = 8;

struct PushConstants {
    float4x4 view_projection;
    float4 eye;
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

[[vk::binding(0, 1)]] StructuredBuffer<float4> data;
[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D<float> depth_texture; // Of what is opaque.

float now() { return data[0].y; }
float3 fire_colour() { return data[1].rgb; }

struct VSInput {
    [[vk::location(0)]] float3 corner : POSITION; // x, y in -1..1; z = the quad's index.
};

// ---- Smoke ----

struct SmokeOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float3 ray : TEXCOORD0;                 // Into the world, one unit of view distance long.
    [[vk::location(1)]] nointerpolation float2 terms : TEXCOORD1; // The depth at view distance z is x + y / z.
};

SmokeOutput vs_smoke(VSInput input) {
    SmokeOutput o;
    o.position = float4(input.corner.xy, 0.0, 1.0);
    // Read back from the matrix: its rows are the view's axes, the first two
    // times the projection's scales.
    const float3 x = pc.view_projection[0].xyz, y = pc.view_projection[1].xyz, w = pc.view_projection[3].xyz;
    o.ray = w + x * (input.corner.x / dot(x, x)) + y * (input.corner.y / dot(y, y));
    const float4 z = pc.view_projection[2];
    const float k = dot(z.xyz, w) / dot(w, w);
    o.terms = float2(k, z.w - k * pc.view_projection[3].w);
    return o;
}

uint hash_u(uint x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float lattice(int3 p) {
    return (float)(hash_u((uint)p.x * 0x8da6b343u ^ (uint)p.y * 0xd8163841u ^ (uint)p.z * 0xcb1ab31fu) & 0xffffu) / 65535.0;
}

float noise(float3 p) {
    const float3 cell = floor(p);
    const int3 i = int3(cell);
    float3 f = p - cell;
    f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    const float a = lerp(lerp(lattice(i), lattice(i + int3(1, 0, 0)), f.x),
                         lerp(lattice(i + int3(0, 1, 0)), lattice(i + int3(1, 1, 0)), f.x), f.y);
    const float b = lerp(lerp(lattice(i + int3(0, 0, 1)), lattice(i + int3(1, 0, 1)), f.x),
                         lerp(lattice(i + int3(0, 1, 1)), lattice(i + int3(1, 1, 1)), f.x), f.y);
    return lerp(a, b, f.z);
}

// How much of a blaze's light the air between `from` and `to` along `dir`
// throws back at the eye, 0 to about 1 (even air round a point of light,
// whose sum along a line is an arc tangent).
float airlight(float3 to_blaze, float size, float3 dir, float from, float to) {
    const float along = dot(to_blaze, dir);
    const float h = sqrt(max(dot(to_blaze, to_blaze) - along * along, 0.0) + size * size);
    return size / h * max(atan((to - along) / h) - atan((from - along) / h), 0.0) / 3.14159265;
}

static const float kSheetAt[4] = {110.0, 320.0, 850.0, 2100.0};
static const float kSheetThick[4] = {0.13, 0.28, 0.44, 0.58};

float4 ps_smoke(SmokeOutput input) : SV_Target {
    const float amount = data[0].x, begins = data[0].z;
    const float depth = depth_texture.Load(int3(input.position.xy, 0));
    const float length_of = length(input.ray);
    const float3 dir = input.ray / length_of;
    // What is seen, at most this far: the sky.
    const float dist = min(input.terms.y / max(depth - input.terms.x, 1e-7) * length_of, 7000.0);
    if (dist <= begins) {
        return 0.0;
    }
    const float3 eye = pc.eye.xyz;
    const float3 fire = fire_colour();
    // The light of the fires in the air up to what is seen.
    float glow = 0.0;
    const uint blazes = min((uint)data[0].w, kMaxBlazes);
    for (uint b = 0; b < blazes; ++b) {
        const float4 at = data[4 + b * 2];
        glow += data[5 + b * 2].x * airlight(at.xyz - eye, at.w, dir, begins, dist);
    }
    const float up = saturate(dir.z * 1.4 + 0.45);
    // Smoke: what it lets through, and what it shows itself, near to far.
    float through = 1.0, lit = 0.0;
    const float3 drift = float3(26.0, 14.0, -18.0) * now(); // The noise goes down: the smoke rises.
    for (uint s = 0; s < 4; ++s) {
        const float at = kSheetAt[s];
        const float here = smoothstep(0.55 * at, 1.35 * at, dist) * step(begins, at);
        if (here <= 0.0) {
            continue;
        }
        const float3 p = (eye + dir * at - drift * (0.5 + 0.35 * s)) / (at * 0.42);
        const float3 q = p * float3(1.0, 1.0, 1.35);
        float n = noise(q) * 0.56 + noise(q * 2.17 + 11.3) * 0.29 + noise(q * 4.6 + 5.1) * 0.15;
        n = smoothstep(0.38, 0.70, n);
        const float a = here * kSheetThick[s] * lerp(0.55, 1.25, up) * n;
        // Thick smoke is dark but for the fire behind and about it.
        lit += through * a * (0.08 + 0.30 * glow);
        through *= 1.0 - a;
    }
    const float even = 0.34 * (1.0 - exp(-(dist - begins) / 2600.0));
    lit += through * even * (0.26 + 0.9 * glow);
    through *= 1.0 - even;
    lit += 0.30 * glow * through; // The glare itself.
    lit = 0.80 * (1.0 - exp(-1.25 * lit)); // (Never burnt out to white.)
    // Hotter where it is brighter.
    const float3 colour = lerp(fire * float3(1.0, 1.0, 0.8), float3(1.0, 0.56, 0.20), saturate(lit * 1.25)) * lit;
    // (Under a step of 8 bits either way, so that the slow slopes show no bands.)
    const float grain = (frac(52.9829189 * frac(dot(input.position.xy, float2(0.06711056, 0.00583715)))) - 0.5) / 255.0;
    return float4(max(colour + grain, 0.0), 1.0 - through) * amount;
}

// ---- Sparks and ash ----

struct SparkOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;                     // Ash: -1..1 across it; a spark: units from its middle.
    [[vk::location(1)]] nointerpolation float4 colour : COLOR0;
    [[vk::location(2)]] nointerpolation float4 shape : TEXCOORD1;  // Ash: 1, its number, how soft its edge is, its rim's glow;
                                                                   // a spark: 0, half its streak, its radius, its halo.
};

static const float kShutter = 0.03; // How long a spark draws its streak, seconds.

SparkOutput vs_spark(VSInput input) {
    const uint i = kHeader + (uint)input.corner.z * 3;
    const float4 a = data[i], b = data[i + 1], c = data[i + 2];
    const float seed = b.x, t = now();
    const bool ash = b.z > 0.5;
    const float3 centre = a.xyz;
    SparkOutput o = (SparkOutput)0;
    const float4 at = mul(pc.view_projection, float4(centre, 1.0));
    const float near = ash ? smoothstep(9.0, 26.0, at.w) : smoothstep(14.0, 45.0, at.w);
    const float fog = fog_amount(at.w, centre.z, data[3], data[2]);
    const float strength = b.y * near * (1.0 - fog) * data[0].x;
    if (at.w < 4.0 || strength <= 0.0) {
        o.position = float4(0, 0, 2, 1); // Clipped.
        return o;
    }
    const float pixel = at.w * data[1].w;
    const float3 to_eye = normalize(pc.eye.xyz - centre);
    float3 place;
    if (ash) {
        // At least a pixel and a half wide, thinner for it.
        const float radius = max(a.w, pixel * 0.8);
        const float thin = (a.w / radius) * (a.w / radius);
        // Flat in the world: level, then leant by its tilt to the side of its yaw.
        const float3 side = float3(-sin(c.y), cos(c.y), 0.0);
        const float3 along = float3(cos(c.y) * cos(c.x), sin(c.y) * cos(c.x), sin(c.x));
        const float3 normal = cross(along, side);
        const float turn = seed * 91.0;
        const float2 r = float2(cos(turn) * input.corner.x - sin(turn) * input.corner.y,
                                sin(turn) * input.corner.x + cos(turn) * input.corner.y);
        place = centre + (along * r.x + side * r.y) * radius;
        // The fires on it: full on its lit side, some of it through to the other.
        float lit = 0.0;
        const uint blazes = min((uint)data[0].w, kMaxBlazes);
        for (uint k = 0; k < blazes; ++k) {
            const float4 blaze = data[4 + k * 2];
            const float3 d = blaze.xyz - centre;
            const float far = length(d);
            const float n = dot(normal, d) / max(far, 1e-3);
            const float through = n * dot(normal, to_eye) > 0.0 ? 1.0 : 0.6;
            lit += data[5 + k * 2].x * blaze.w / (blaze.w + far) * (0.25 + 0.75 * abs(n)) * through;
        }
        const float grey = lerp(0.42, 0.95, frac(seed * 29.3));
        const float3 light = float3(0.46, 0.39, 0.35) * (0.7 + 0.3 * abs(normal.z)) + float3(0.95, 0.56, 0.28) * min(lit, 0.9);
        o.colour = float4(grey * light, 0.92 * strength * lerp(sqrt(thin), thin, 0.4));
        o.uv = input.corner.xy;
        // (Close by it is out of focus.)
        const float soft = clamp(1.1 * pixel / radius, 0.05, 0.9) + 0.45 * saturate((48.0 - at.w) / 40.0);
        // One in nine still glows along its edge.
        const float glows = frac(seed * 53.7) > 0.89 ? 0.65 + 0.35 * sin(t * (3.0 + 5.0 * seed) + seed * 70.0) : 0.0;
        o.shape = float4(1.0, seed, soft, glows * strength);
    } else {
        // A point that streaks as it flies, across the line of sight.
        const float3 flight = c.xyz - to_eye * dot(c.xyz, to_eye);
        const float speed = max(length(flight), 1e-3);
        const float3 x = flight / speed, y = cross(to_eye, x);
        const float radius = max(a.w, pixel * 0.7);
        const float thin = max((a.w / radius) * (a.w / radius), 0.10);
        const float half_streak = 0.5 * speed * kShutter;
        const float halo = radius * 4.0;
        const float2 local = input.corner.xy * float2(half_streak + halo, halo);
        place = centre + x * local.x + y * local.y;
        // Yellow hot as it flies up, then orange, a dull red, out.
        const float flicker = 0.78 + 0.22 * sin(t * (9.0 + 13.0 * seed) + seed * 90.0);
        const float heat = saturate(b.w * flicker);
        const float3 hot = lerp(lerp(float3(0.75, 0.10, 0.02), float3(1.0, 0.42, 0.08), saturate(heat * 2.0)),
                                float3(1.0, 0.80, 0.42), saturate(heat * 2.0 - 1.0));
        // (Its light is spread along its streak.)
        const float spread = radius / (radius + half_streak * 0.45);
        o.colour = float4(hot * ((0.5 + 1.9 * heat) * strength * thin * spread), 0.0);
        o.uv = local;
        o.shape = float4(0.0, half_streak, radius, halo);
    }
    o.position = mul(pc.view_projection, float4(place, 1.0));
    return o;
}

float4 ps_spark(SparkOutput input) : SV_Target {
    if (input.shape.x > 0.5) {
        // Burnt paper: a torn edge, charred patches, a rim that may still glow.
        const float seed = input.shape.y, soft = input.shape.z;
        const float3 own = float3(0.0, 0.0, seed * 211.0);
        const float2 uv = input.uv * float2(1.0, 1.0 + 0.8 * frac(seed * 7.1)); // Some are longer than wide.
        const float torn = noise(float3(input.uv * 2.1, 0.0) + own) * 0.7 + noise(float3(input.uv * 5.3, 7.0) + own) * 0.3;
        const float edge = 0.34 + 0.62 * torn;
        const float r = length(uv);
        const float there = 1.0 - smoothstep(edge - soft, edge + soft * 0.3, r);
        const float patch = lerp(0.5, 1.2, noise(float3(input.uv * 3.4, 19.0) + own));
        const float a = input.colour.a * there;
        const float rim = smoothstep(edge - 0.34, edge - 0.04, r) * there * smoothstep(0.35, 0.65, noise(float3(input.uv * 2.6, now() * 0.9) + own));
        return float4(input.colour.rgb * patch * a + float3(1.0, 0.36, 0.06) * (1.5 * rim * input.shape.w), a);
    }
    const float2 off = float2(max(abs(input.uv.x) - input.shape.y, 0.0), input.uv.y);
    const float r = length(off);
    // Brightest and widest at its head, drawn out to nothing behind.
    const float head = saturate(0.5 + 0.5 * input.uv.x / (input.shape.y + input.shape.z));
    const float wide = input.shape.z * lerp(0.45, 1.0, sqrt(head));
    const float core = (1.0 - smoothstep(0.25 * wide, 1.3 * wide, r)) * lerp(0.15, 1.45, head * head);
    const float halo = saturate(1.0 - r / input.shape.w);
    return input.colour * (core + 0.09 * halo * halo * halo);
}
