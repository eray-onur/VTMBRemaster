// OpenBL's light shafts (render/light_shafts.hpp; docs/RENDERING.md#light-shafts):
// screen-space god rays. ps_source: at half the view's size, what of the
// scene drawn so far is bright and at a lamp (its fixture: the lantern, the
// bulb, the window it lights), nothing else. ps_centre: three pixels a lamp,
// where on the screen its fixture's middle is, how much light it shows,
// summed, and how much of the disc round that middle shines: a lit face (a
// marquee, a sign's panel) fills it and is no point for rays to come from.
// ps_march: rays from each fixture's middle with that light, in a pattern
// fixed for the lamp, falling off with distance.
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
// ps_source's (its alpha: what shines at all, whether or not at a lamp);
// ps_composite's: ps_march's.
[[vk::binding(2, 0)]] Texture2D input_texture;
// ps_march's: ps_centre's, three pixels a lamp (encode_middle).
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

static const float kBehind = 96.0; // LightShafts::kBehind.
static const float kBeyond = 128.0; // LightShafts::kBeyond.

// The scene's ps_source made at uv; nothing off the screen (not its edge
// repeated).
float3 source_at(float2 uv) {
    if (any(uv < 0.0) || any(uv > 1.0)) {
        return 0.0;
    }
    return input_texture.SampleLevel(linear_sampler, uv, 0).rgb;
}

// The view distance drawn at uv (the sky: far).
float distance_at(float2 uv) {
    const int2 p = clamp(int2(uv * pc.size), int2(0, 0), int2(pc.size) - 1);
    const float depth = depth_texture.Load(int3(p, 0));
    return depth <= 0.000001 ? 1e9 : pc.depth_to_z.y / (depth + pc.depth_to_z.x);
}

float4 ps_source(VSOutput input) : SV_Target {
    const float2 uv = input.uv;
    // The half-size pixel's four full-size ones, averaged by the filter.
    const float3 c = input_texture.SampleLevel(linear_sampler, uv, 0).rgb;
    const float bright = max(max(c.r, c.g), c.b);
    const float shine = saturate((bright - pc.threshold) / (1.0 - pc.threshold));
    if (shine <= 0.0) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    const float z = distance_at(uv);
    // Only near a lamp, on the screen and in depth: the lamp's fixture, not
    // a lit wall far behind it or a wall in front. Soft at every edge, so
    // what moves across one fades rather than switching on and off (a big
    // lantern seen from below stands well in front of the light in it).
    float at = 0.0;
    const uint count = (uint)pc.count;
    for (uint i = 0; i < count; ++i) {
        const float4 a = data[i * 2];
        const float d = length((a.xy - uv) * pc.size);
        const float near = smoothstep(a.z - kBehind, a.z - 0.5 * kBehind, z);
        const float far = 1.0 - smoothstep(a.z + 0.5 * kBeyond, a.z + kBeyond, z);
        at = max(at, (1.0 - smoothstep(0.5 * a.w, a.w, d)) * near * far);
    }
    // Linear, so the march sums light. The alpha: that it shines, wherever
    // it is (ps_centre's measure of a lit face).
    return float4(to_linear(c) * shine * shine * at, saturate(shine * 4.0));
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
    const float n = 0.65 * ray_noise(angle, 13.0, seed) + 0.35 * ray_noise(angle, 29.0, seed + 17.0);
    return 0.1 + 2.4 * n * n * n;
}

static const int kGrid = 24; // ps_centre's samples across the radius looked in.

// ps_centre's three pixels a lamp: its fixture's middle as an offset from it
// (0.5 + 0.5 * offset / the radius looked in), x and y to 16 bits each, so
// it moves smoothly; then its light (rgb, linear: what of it is drawn, over
// a disc of its radius; 0: none); then how much of the disc round the
// middle shines (r; face_at).
float4 encode_middle(float2 middle) {
    const float2 v = round(saturate(0.5 + 0.5 * middle) * 65535.0);
    const float2 hi = floor(v / 256.0);
    return float4(hi.x, v.x - 256.0 * hi.x, hi.y, v.y - 256.0 * hi.y) / 255.0;
}

float2 decode_middle(float4 c) {
    const float4 b = round(c * 255.0);
    return (float2(b.x * 256.0 + b.y, b.z * 256.0 + b.w) / 65535.0) * 2.0 - 1.0;
}

// How much of a disc round a fixture's middle shines, 0 to 1: the disc
// kFaceRadius of the radius looked in (24 of its 40 world units), what is
// drawn in the lamp's depth alone, as ps_source takes it (a lit shop front
// far behind a street lamp is not round it). Measured: a lantern fills 0.07
// of it, a street lamp's two globes 0.1 to 0.15, neon lettering 0.13 to
// 0.22, a wall lamp with the wall it lights 0.24 to 0.3; a marquee's face
// 0.8, and 0.6 where the middle lies at its lower edge.
static const float kFaceRadius = 0.6;
static const int kFaceGrid = 16;

float face_at(float2 middle, float lamp_z, float radius) {
    float shining = 0.0, samples = 0.0;
    [loop] for (int y = 0; y < kFaceGrid; ++y) {
        [loop] for (int x = 0; x < kFaceGrid; ++x) {
            const float2 off = (float2(x, y) + 0.5) / float(kFaceGrid) * 2.0 - 1.0;
            if (dot(off, off) > 1.0) {
                continue;
            }
            const float2 uv = middle + off * kFaceRadius * radius / pc.size;
            samples += 1.0;
            if (any(uv < 0.0) || any(uv > 1.0)) {
                continue;
            }
            const float z = distance_at(uv);
            const float near = smoothstep(lamp_z - kBehind, lamp_z - 0.5 * kBehind, z);
            const float far = 1.0 - smoothstep(lamp_z + 0.5 * kBeyond, lamp_z + kBeyond, z);
            shining += input_texture.SampleLevel(linear_sampler, uv, 0).a * near * far;
        }
    }
    return shining / max(samples, 1.0);
}

float4 ps_centre(VSOutput input) : SV_Target {
    const uint i = (uint)input.position.x / 3;
    const uint part = (uint)input.position.x % 3;
    if (i >= (uint)pc.count) {
        return float4(0.0, 0.0, 0.0, 1.0);
    }
    const float4 a = data[i * 2], b = data[i * 2 + 1];
    const float radius = a.w;
    // The middle of what is bright near the lamp, the brighter the more,
    // fading towards the edge of the radius looked in: it moves smoothly
    // as the view does. Between four even bulbs it falls between them,
    // where none lies, and the lamp casts nothing.
    // Its light: all of what is bright there, summed over hundreds of
    // samples, so it holds steady as the fixture moves across the pixels,
    // however small it is on the screen.
    float3 sum = 0.0, light = 0.0;
    [loop] for (int y = 0; y < kGrid; ++y) {
        [loop] for (int x = 0; x < kGrid; ++x) {
            const float2 off = (float2(x, y) + 0.5) / float(kGrid) * 2.0 - 1.0;
            const float r = length(off);
            if (r > 1.0) {
                continue;
            }
            const float3 c = source_at(a.xy + off * radius / pc.size);
            const float m = max(max(c.r, c.g), c.b);
            const float edge = 1.0 - smoothstep(0.6, 1.0, r);
            const float w = m * m * edge;
            sum += float3(off * w, w);
            light += c * edge;
        }
    }
    const bool found = sum.z > 1e-4;
    if (part == 0) {
        return encode_middle(found ? sum.xy / sum.z : 0.0);
    }
    if (part == 2) {
        return float4(found ? face_at(a.xy + sum.xy / sum.z * radius / pc.size, a.z, radius) : 0.0, 0.0, 0.0, 1.0);
    }
    // Each sample stands for (2 radius / kGrid)^2 pixels; over a disc of
    // the fixture's radius.
    const float area = (2.0 * radius / float(kGrid)) * (2.0 * radius / float(kGrid));
    const float disc = 3.14159265 * b.y * b.y;
    return float4(found ? saturate(light * area / disc) : 0.0, 1.0);
}

// Whether what shines near a lamp is a fixture, 0 to 1, from ps_centre's
// third pixel: all of its rays while up to kFace.x of the disc round its
// middle shines, none from kFace.y. Rays from the middle of a lit face would
// lie over its own lettering and over the neon beside it, and a face is no
// point for rays to come from: the maps hang lamps before their marquees and
// under their awnings with no fixture of their own.
static const float2 kFace = float2(0.4, 0.6);

float fixture_of(float4 shape) {
    return 1.0 - smoothstep(kFace.x, kFace.y, shape.r);
}

float4 ps_march(VSOutput input) : SV_Target {
    const float2 uv = input.uv;
    const float z = distance_at(uv);
    const uint count = (uint)pc.count;
    // Each lamp's fixture's middle (uv), or none (x below 0), and its light.
    float2 middles[8];
    float3 lights[8];
    for (uint j = 0; j < count; ++j) {
        const float4 a = data[j * 2];
        lights[j] = centre_texture.Load(int3(j * 3 + 1, 0, 0)).rgb * fixture_of(centre_texture.Load(int3(j * 3 + 2, 0, 0)));
        middles[j] = any(lights[j] > 0.0)
                         ? a.xy + decode_middle(centre_texture.Load(int3(j * 3, 0, 0))) * a.w / pc.size
                         : float2(-1.0, -1.0);
    }
    float3 sum = 0.0;
    for (uint i = 0; i < count; ++i) {
        const float4 a = data[i * 2], b = data[i * 2 + 1];
        const float2 light = middles[i];
        if (light.x < 0.0) {
            continue; // No fixture drawn near it.
        }
        const float radius = b.y;
        // Lamps round the same fixture (a lantern lit by two or three) cast
        // one set of rays: this one takes over from the lamps before it as
        // far as their middles lie off its own, as strong as the strongest
        // of those after it, its pattern theirs blended by how far each has
        // faded in and how near it lies. All of it soft, so a lamp fading
        // out or a middle drifting changes nothing at once.
        float own = 1.0, strength = 0.0, weights = 0.0;
        float pattern_seed[8];
        float pattern_w[8];
        uint group = 0;
        for (uint j = 0; j < count; ++j) {
            if (middles[j].x < 0.0) {
                continue;
            }
            const float near = 1.0 - smoothstep(0.5 * radius, radius, length((middles[j] - light) * pc.size));
            if (near <= 0.0) {
                continue;
            }
            const float bx = data[j * 2 + 1].x;
            if (j < i) {
                own *= 1.0 - near;
                continue;
            }
            strength = max(strength, bx * near);
            pattern_seed[group] = data[j * 2 + 1].z;
            pattern_w[group] = bx * near;
            weights += bx * near;
            ++group;
        }
        strength *= own;
        if (strength <= 0.0) {
            continue;
        }
        const float d = length((light - uv) * pc.size); // Full-size pixels.
        const float reach = b.w;
        if (d >= reach) {
            continue;
        }
        // The fixture's light, the same down every ray; none on the
        // fixture itself, drawn already.
        const float3 seen = lights[i];
        // Bright near the fixture, gone well before its reach: a wash, not a
        // haze, when nothing streaks it.
        float fall = 1.0 - d / reach;
        fall *= fall * fall;
        // Only the air in front of what is drawn here lights up: what stands
        // nearer than the lamp takes its share of the ray.
        float air = saturate(z / a.z);
        air *= air;
        float pattern = 0.0;
        for (uint g = 0; g < group; ++g) {
            pattern += ray_pattern((uv - light) * pc.size, pattern_seed[g]) * pattern_w[g];
        }
        pattern /= max(weights, 1e-6);
        // Even close to the fixture, where the rays would be thinner than
        // the pixels (and crawl as the view moves); drawn out beyond it.
        pattern = lerp(1.0, pattern, smoothstep(0.5 * radius, 2.0 * radius, d));
        sum += seen * strength * fall * air * pattern * smoothstep(0.0, radius, d);
    }
    // Rolled off so it never goes white, and encoded, as the view is.
    return float4(to_gamma(1.0 - exp(-sum * pc.strength)), 1.0);
}

float4 ps_composite(VSOutput input) : SV_Target {
    return float4(input_texture.SampleLevel(linear_sampler, input.uv, 0).rgb, 1.0);
}
