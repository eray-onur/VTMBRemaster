// OpenBL's light shafts (render/light_shafts.hpp; docs/RENDERING.md#light-shafts):
// screen-space god rays. ps_source: at half the view's size, what of the
// scene drawn so far is bright and at a lamp (its fixture: the lantern, the
// bulb, the window it lights), nothing else. ps_centre: one pixel a lamp,
// where on the screen its fixture is (the brightest near it: a lamp hung
// between four bulbs takes one of them). ps_march: each pixel steps along
// the line to each fixture through ps_source's, so the fixture's own shape,
// and whatever stands in front of it, streaks across the screen.
// ps_composite: that added over the view.

#include "color.hlsli"

struct PushConstants {
    float2 depth_to_z; // The projection's [2][2] and [3][2]: view distance = y / (depth + x).
    float2 size;       // The full view's size in pixels.
    float count;       // Lamps.
    float strength;
    float threshold;   // ps_source's: the brightness (as drawn, 0..1) below which nothing shines.
    float pad;
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

// Two rows a lamp: its place on the screen (uv), its view distance and the
// radius round it, in full-size pixels, that its fixture is looked for in;
// its strength (x), its fixture's radius (y), its rays' pattern (z: a seed
// from its place in the world) and how far its rays reach (w), in
// full-size pixels.
[[vk::binding(0, 1)]] StructuredBuffer<float4> data;

[[vk::binding(0, 0)]] SamplerState linear_sampler;
[[vk::binding(1, 0)]] Texture2D<float> depth_texture;
// ps_source's: the scene drawn so far; ps_centre's and ps_march's:
// ps_source's; ps_composite's: ps_march's.
[[vk::binding(2, 0)]] Texture2D input_texture;
// ps_march's: ps_centre's, one pixel a lamp: its fixture's offset from it
// (rg, 0.5 + 0.5 * offset / the radius looked in) and how bright (b; 0: none).
[[vk::binding(3, 0)]] Texture2D centre_texture;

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

static const uint kSteps = 48;
static const float kBehind = 24.0; // LightShafts::kBehind.
static const float kBeyond = 96.0; // LightShafts::kBeyond.

// The view distance drawn at uv (the sky: far).
float distance_at(float2 uv) {
    const int2 p = clamp(int2(uv * pc.size), int2(0, 0), int2(pc.size) - 1);
    const float depth = depth_texture.Load(int3(p, 0));
    return depth >= 0.999999 ? 1e9 : pc.depth_to_z.y / (depth + pc.depth_to_z.x);
}

float4 ps_source(VSOutput input) : SV_Target {
    const float2 uv = input.uv;
    // The half-size pixel's four full-size ones, averaged by the filter.
    const float3 c = input_texture.SampleLevel(linear_sampler, uv, 0).rgb;
    const float bright = max(max(c.r, c.g), c.b);
    const float shine = saturate((bright - pc.threshold) / (1.0 - pc.threshold));
    if (shine <= 0.0) {
        return float4(0.0, 0.0, 0.0, 1.0);
    }
    const float z = distance_at(uv);
    // Only near a lamp, on the screen and in depth: the lamp's fixture, not
    // a lit wall far behind it or the lamp's own light on the floor.
    float at = 0.0;
    const uint count = (uint)pc.count;
    for (uint i = 0; i < count; ++i) {
        const float4 a = data[i * 2];
        const float d = length((a.xy - uv) * pc.size);
        if (d < a.w && z > a.z - kBehind && z < a.z + kBeyond) {
            at = max(at, 1.0 - smoothstep(0.5 * a.w, a.w, d));
        }
    }
    // Linear, so the march sums light.
    return float4(to_linear(c) * shine * shine * at, 1.0);
}

// Brighter and darker rays round a fixture, fixed for the lamp: an even
// lantern otherwise casts an even fan, a haze. Value noise round the circle
// (angle 0..1), two scales of it, the bright ones sharpened.
float hash(float x, float seed) {
    return frac(sin(x * 12.9898 + seed * 78.233) * 43758.5453);
}

float ray_noise(float angle, float cells, float seed) {
    const float x = angle * cells;
    const float i = floor(x), f = frac(x);
    const float u = f * f * (3.0 - 2.0 * f);
    return lerp(hash(fmod(i, cells), seed), hash(fmod(i + 1.0, cells), seed), u);
}

float ray_pattern(float2 dir, float seed) {
    const float angle = atan2(dir.y, dir.x) / 6.2831853 + 0.5;
    const float n = 0.6 * ray_noise(angle, 17.0, seed) + 0.4 * ray_noise(angle, 43.0, seed + 17.0);
    return 0.3 + 1.7 * n * n * n;
}

static const int kGrid = 24; // ps_centre's samples across the radius looked in.

float4 ps_centre(VSOutput input) : SV_Target {
    const uint i = (uint)input.position.x;
    if (i >= (uint)pc.count) {
        return float4(0.5, 0.5, 0.0, 1.0);
    }
    const float4 a = data[i * 2], b = data[i * 2 + 1];
    const float radius = a.w;
    // The brightest of the fixtures near the lamp, the nearer the likelier.
    float best = 0.0;
    float2 at = 0.0;
    [loop] for (int y = 0; y < kGrid; ++y) {
        [loop] for (int x = 0; x < kGrid; ++x) {
            const float2 off = (float2(x, y) + 0.5) / float(kGrid) * 2.0 - 1.0;
            if (dot(off, off) > 1.0) {
                continue;
            }
            const float3 c = input_texture.SampleLevel(linear_sampler, a.xy + off * radius / pc.size, 0).rgb;
            const float score = max(max(c.r, c.g), c.b) * (1.0 - 0.5 * length(off));
            if (score > best) {
                best = score;
                at = off;
            }
        }
    }
    if (best <= 0.0) {
        return float4(0.5, 0.5, 0.0, 1.0);
    }
    // Its middle: what is bright within its radius of that, weighed.
    const float fixture = b.y / radius;
    float3 sum = 0.0;
    [loop] for (int y2 = 0; y2 < kGrid; ++y2) {
        [loop] for (int x2 = 0; x2 < kGrid; ++x2) {
            const float2 off = (float2(x2, y2) + 0.5) / float(kGrid) * 2.0 - 1.0;
            if (dot(off, off) > 1.0 || length(off - at) > fixture) {
                continue;
            }
            const float3 c = input_texture.SampleLevel(linear_sampler, a.xy + off * radius / pc.size, 0).rgb;
            const float w = max(max(c.r, c.g), c.b);
            sum += float3(off * w, w);
        }
    }
    const float2 middle = sum.z > 0.0 ? sum.xy / sum.z : at;
    return float4(saturate(0.5 + 0.5 * middle), 1.0, 1.0);
}

float4 ps_march(VSOutput input) : SV_Target {
    const float2 uv = input.uv;
    const float z = distance_at(uv);
    float3 sum = 0.0;
    const uint count = (uint)pc.count;
    for (uint i = 0; i < count; ++i) {
        const float4 a = data[i * 2], b = data[i * 2 + 1];
        const float4 centre = centre_texture.Load(int3(i, 0, 0));
        if (centre.b <= 0.0) {
            continue; // No fixture drawn near it.
        }
        const float2 light = a.xy + (centre.rg * 2.0 - 1.0) * a.w / pc.size;
        const float radius = b.y;
        const float d = length((light - uv) * pc.size); // Full-size pixels.
        const float reach = b.w;
        if (d >= reach) {
            continue;
        }
        // Along the line from the fixture's middle to this pixel, as far as
        // its radius: what of the fixture lies on that line.
        const float span = min(d, radius);
        const float2 to = (uv - light) * (span / max(d, 0.001));
        float3 seen = 0.0;
        [loop] for (uint k = 0; k < kSteps; ++k) {
            const float t = (float(k) + 0.5) / float(kSteps);
            seen += input_texture.SampleLevel(linear_sampler, light + to * t, 0).rgb;
        }
        // How much of the fixture's width that line crosses (1: all of it),
        // so a ray keeps its brightness along its length but for the
        // fall-off; none on the fixture itself, drawn already.
        seen *= span / (float(kSteps) * radius);
        // Bright near the fixture, gone well before its reach: a wash, not a
        // haze, when nothing streaks it.
        float fall = 1.0 - d / reach;
        fall *= fall * fall;
        // Only the air in front of what is drawn here lights up: what stands
        // nearer than the lamp takes its share of the ray.
        float air = saturate(z / a.z);
        air *= air;
        const float pattern = ray_pattern((uv - light) * pc.size, b.z);
        sum += seen * b.x * fall * air * pattern * smoothstep(0.0, radius, d);
    }
    // Rolled off so it never goes white, and encoded, as the view is.
    return float4(to_gamma(1.0 - exp(-sum * pc.strength)), 1.0);
}

float4 ps_composite(VSOutput input) : SV_Target {
    return float4(input_texture.SampleLevel(linear_sampler, input.uv, 0).rgb, 1.0);
}
