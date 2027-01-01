// The air of a burning forest (OpenBL's; docs/RENDERING.md#fire-air), in place
// of the stack of pictures Griffith Park's fire hangs about the player.
// ps_smoke: once over the view, by how far away what is seen lies: a thin
// even haze, four sheets of drifting smoke standing at set distances, each
// read from noise fixed in the world, and the light the fires throw into it.
// vs_spark/ps_spark: embers, glowing points with a faint halo, and flakes of
// ash, tumbling.
//
// Shader data (float4s), a header of kHeader and then the sparks:
//   0: amount, time, where the smoke begins (units), blazes
//   1: the fire's colour rgb, a pixel's width at view depth 1
//   2: fog start, end, water z, eye z   3: fog colour rgb, mode
//   4..19: blazes, two each: origin and size; strength, unused
// A spark, two each: origin and size; its own number (0..1), how strong it
// is, kind (0 an ember, 1 ash), speed up.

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

// ---- Embers and ash ----

struct SparkOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] nointerpolation float4 colour : COLOR0;
    [[vk::location(2)]] nointerpolation float2 kind : TEXCOORD1; // 1 ash; how much of the quad the point itself is.
};

SparkOutput vs_spark(VSInput input) {
    const uint i = kHeader + (uint)input.corner.z * 2;
    const float4 a = data[i], b = data[i + 1];
    const float seed = b.x, t = now();
    const bool ash = b.z > 0.5;
    // Carried about by the eddies of the hot air.
    const float3 swing = float3(sin(t * 1.1 + seed * 40.0 + a.z * 0.021), cos(t * 0.9 + seed * 57.0 + a.x * 0.017),
                                sin(t * 1.7 + seed * 23.0 + a.y * 0.019));
    const float3 centre = a.xyz + swing * (ash ? float3(9.0, 9.0, 4.0) : float3(13.0, 13.0, 9.0));
    SparkOutput o = (SparkOutput)0;
    const float4 at = mul(pc.view_projection, float4(centre, 1.0));
    const float near = smoothstep(18.0, 60.0, at.w);
    const float fog = fog_amount(at.w, centre.z, data[3], data[2]);
    const float strength = b.y * near * (1.0 - fog) * data[0].x;
    if (at.w < 4.0 || strength <= 0.0) {
        o.position = float4(0, 0, 2, 1); // Clipped.
        return o;
    }
    // At least a pixel and a half wide, its light spread over that.
    const float pixel = at.w * data[1].w;
    const float radius = max(a.w, pixel * 0.9);
    const float thin = max((a.w / radius) * (a.w / radius), 0.12);
    const float3 x = normalize(pc.view_projection[0].xyz), y = normalize(pc.view_projection[1].xyz);
    const float turn = seed * 6.2831853 + t * (1.5 + 3.0 * frac(seed * 7.7)) * (frac(seed * 13.1) > 0.5 ? 1.0 : -1.0);
    const float s = sin(turn), c = cos(turn);
    float2 local = input.corner.xy;
    if (ash) {
        // A flake: it turns, and shows its edge as it tumbles.
        local.x *= 0.25 + 0.75 * abs(sin(t * (2.0 + 3.0 * seed) + seed * 31.0));
        local = float2(c * local.x - s * local.y, s * local.x + c * local.y) * radius;
        float glow = 0.0;
        const uint blazes = min((uint)data[0].w, kMaxBlazes);
        for (uint k = 0; k < blazes; ++k) {
            const float4 blaze = data[4 + k * 2];
            const float3 d = blaze.xyz - centre;
            glow += data[5 + k * 2].x * blaze.w * blaze.w / (dot(d, d) + blaze.w * blaze.w);
        }
        const float opaque = 0.8 * strength * sqrt(thin);
        o.colour = float4((float3(0.13, 0.11, 0.10) + fire_colour() * (0.12 + 0.9 * saturate(glow))) * opaque, opaque);
        o.kind = float2(1.0, 1.0);
    } else {
        const float halo = 4.5;
        local *= radius * halo;
        const float flicker = 0.68 + 0.32 * sin(t * (7.0 + 9.0 * seed) + seed * 90.0);
        // From yellow hot to a dull red.
        const float heat = saturate(frac(seed * 3.3) * 0.75 + 0.25 * flicker);
        const float3 hot = lerp(float3(1.0, 0.20, 0.04), float3(1.0, 0.62, 0.20), heat);
        o.colour = float4(hot * (1.7 * strength * flicker * thin), 0.0);
        o.kind = float2(0.0, 1.0 / halo);
    }
    o.position = mul(pc.view_projection, float4(centre + x * local.x + y * local.y, 1.0));
    o.uv = input.corner.xy;
    return o;
}

float4 ps_spark(SparkOutput input) : SV_Target {
    const float r = length(input.uv);
    if (input.kind.x > 0.5) {
        // Not round: a corner bitten off.
        const float edge = max(r, abs(input.uv.x * 0.8 + input.uv.y * 0.7) * 1.15);
        return input.colour * (1.0 - smoothstep(0.7, 1.0, edge));
    }
    const float core = 1.0 - smoothstep(0.55 * input.kind.y, 1.3 * input.kind.y, r);
    const float halo = saturate(1.0 - r);
    return input.colour * (core + 0.10 * halo * halo * halo);
}
