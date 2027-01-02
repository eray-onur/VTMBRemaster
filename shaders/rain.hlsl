// Enhanced rain (OpenBL's; docs/RENDERING.md#enhanced-rain): drops as thin
// streaks lined up with their motion past the camera, splashes where they
// land, distant curtains of rain, and the sky's lightning flash. Everything
// is made here from each quad's index: the CPU hands over only the frame's
// settings, the lamps and where rain stops (game::RainCover's columns).
//
// Shader data (uint4s): a header of kHeader, then where rain stops
// (rain_cover.hlsli: the columns' half floats, a bit a column for a surface,
// where drops splash, and a byte a column for its gloss, unread here).
//   0: grid corner x, y (cells, as int), cells on a side, cell size (float)
//   1: intensity, flash, time, exposure (seconds of motion a streak shows)
//   2: wind x, y, fall speed, how much faster than the rain who sees it is (Celerity)
//   3: camera velocity xyz, lamp count
//   4: ambient light rgb, curtains' strength
//   5: fog colour rgb, fog mode   6: fog start, end, water z, eye z
//   7: pixel scale (a pixel's width at view depth 1), the wind's drift x, y
//      (how far it has carried the rain since the hour; RainFrame::drift),
//      how many places the player has passed (RainFrame::passed)
//   8..23: lamps, two each: origin xyz and reach; colour rgb.
//   24..31: those places: the feet, and the seconds since.
// All values are floats but the grid's corner and the counts.

#include "color.hlsli"

static const uint kHeader = 32;
static const uint kMaxLights = 8;

// The drops' box about the eye: kReach to each side, kBelow under it, kHeight in all.
static const float kReach = 700.0;
static const float kBelow = 500.0;
static const float kHeight = 1500.0;
static const float kDropRadius = 0.12;  // Half a streak's width, in units.
static const float kDropAlpha = 0.55;
// Splashes: within kSplashReach of the eye, each kSplashLife seconds long:
// a ripple on the ground and the strike's glint.
static const float kSplashReach = 450.0;
static const float kSplashLife = 0.35;
// The ring's light, of the strike's: the strike is what is seen of a drop
// landing, its ring a trace round it.
static const float kSplashRing = 0.25;
// Curtains: kCurtainLayers cylinders of kCurtainSegments quads about the eye.
static const uint kCurtainSegments = 64;
static const float kCurtainRadius[3] = {600.0, 1000.0, 1400.0};

struct PushConstants {
    float4x4 view_projection;
    float4 eye; // xyz: the camera.
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

[[vk::binding(0, 1)]] StructuredBuffer<uint4> data;
static const uint kCoverRow = 0;
static const uint kCoverStart = kHeader;

uint hash_u(uint x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float hash_f(uint x) {
    return (float)(hash_u(x) & 0xffffffu) / 16777216.0;
}

float intensity() { return asfloat(data[1].x); }
float flash() { return asfloat(data[1].y); }
float now() { return asfloat(data[1].z); }
float exposure() { return asfloat(data[1].w); }
float2 wind() { return asfloat(data[2].xy); }
float fall_speed() { return asfloat(data[2].z); }
float2 drift() { return asfloat(data[7].yz); }

#include "rain_cover.hlsli"

// The light on falling water at `p`, seen from `eye`: the sky's, the lamps'
// (scattered forward: brightest with the lamp behind the drop), lightning's.
float3 rain_light(float3 p, float3 eye) {
    float3 light = asfloat(data[4].xyz);
    const uint count = min(asuint(data[3].w), kMaxLights);
    const float3 to_eye = normalize(eye - p);
    for (uint i = 0; i < count; ++i) {
        const float4 a = asfloat(data[8 + i * 2]);
        const float3 color = asfloat(data[9 + i * 2].xyz);
        const float3 d = p - a.xyz;
        const float dist = length(d);
        float fall = saturate(1.0 - dist / a.w);
        fall *= fall;
        // Henyey-Greenstein, g = 0.6, over its value side-on.
        const float c = dot(d / max(dist, 1e-3), to_eye);
        const float phase = min(0.64 / pow(1.36 - 1.2 * c, 1.5) / 0.4, 6.0);
        light += color * fall * (0.3 + 0.7 * phase);
    }
    return light + flash() * float3(0.55, 0.6, 0.78);
}

float fog_of(float view_depth, float z) {
    return fog_amount(view_depth, z, asfloat(data[5]), asfloat(data[6]));
}

struct VSInput {
    [[vk::location(0)]] float3 corner : POSITION; // x across (-1, 1), y along (-1, 1); z = the quad's index.
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float4 color : COLOR0; // Premultiplied, encoded.
    [[vk::location(2)]] float3 world : TEXCOORD1;
    [[vk::location(3)]] float4 extra : TEXCOORD2;
};

VSOutput hidden() {
    VSOutput o = (VSOutput)0;
    o.position = float4(0, 0, 2, 1); // Past the far plane: clipped.
    return o;
}

// ---- Drops ----

VSOutput vs_drop(VSInput input) {
    const uint id = (uint)input.corner.z;
    const float3 eye = pc.eye.xyz;
    const float3 h = float3(hash_f(id * 3u), hash_f(id * 3u + 1u), hash_f(id * 3u + 2u));
    const float speed = fall_speed() * (0.8 + 0.4 * hash_f(id + 0x9e3779b9u));
    const float carried = 0.85 + 0.3 * h.z; // How much of the wind it takes.
    const float3 velocity = float3(wind() * carried, -speed);
    // Each drop in a box anchored to the world, wrapped about the eye:
    // down by its speed over the time, across by the wind's drift (the
    // wind gusts, and the wind now times the time would sweep every drop
    // sideways as it changed).
    const float3 box = float3(2.0 * kReach, 2.0 * kReach, kHeight);
    const float3 base = eye - float3(kReach, kReach, kBelow);
    float3 p = h * box + float3(drift() * carried, -speed * fmod(now(), 3600.0));
    p = base + (p - base) - box * floor((p - base) / box);
    const float floor_z = cover_floor(p.xy);
    if (floor_z >= kNone || p.z < floor_z) {
        return hidden();
    }
    // Faded towards the box's sides, its top and bottom, and near the eye.
    const float side = max(abs(p.x - eye.x), abs(p.y - eye.y));
    float fade = 1.0 - smoothstep(kReach * 0.7, kReach, side);
    fade *= smoothstep(0.0, 150.0, p.z - (eye.z - kBelow)) * (1.0 - smoothstep(kHeight - kBelow - 300.0, kHeight - kBelow, p.z - eye.z));
    const float near = length(p - eye);
    fade *= smoothstep(12.0, 40.0, near);
    // None where the player's body has just been: it would have come down
    // through it (the hole a runner leaves in the slowed rain).
    const uint passed = min(data[7].w, 8u);
    for (uint i = 0; i < passed; ++i) {
        const float4 feet = asfloat(data[24 + i]);
        const float then = p.z + speed * feet.w - feet.z; // How far over the feet it was then.
        if (then > 0.0 && then < 74.0 + speed * 0.01 && length(p.xy - feet.xy) < 15.0) {
            return hidden();
        }
    }
    // A streak: the drop's path past the camera over the exposure, at least
    // a few units long. To one quicker than the rain it is as much shorter,
    // till it hangs as a drop.
    const float slowed = max(asfloat(data[2].w), 1.0);
    const float3 moved = velocity - asfloat(data[3].xyz);
    float3 trail = moved * (exposure() / slowed);
    const float len = length(trail);
    const float least = 6.0 / pow(slowed, 1.6);
    if (len < least) {
        trail = (len > 1e-3 ? trail / len : float3(0, 0, -1)) * least;
    }
    const float drop_radius = kDropRadius * (1.0 + 0.7 * (slowed - 1.0));
    const bool head = input.corner.y > 0.0;
    const float3 at = head ? p : p - trail;
    float3 across = cross(trail, eye - at);
    across = dot(across, across) > 1e-8 ? normalize(across) : float3(1, 0, 0);
    // At least two pixels wide, its light spread over them: a streak one
    // pixel wide covers the pixels' centres on and off where it slants,
    // and shows as a dotted line.
    const float4 clip_at = mul(pc.view_projection, float4(p, 1.0));
    const float pixel = max(clip_at.w, 1.0) * asfloat(data[7].x);
    const float half_width = max(drop_radius, pixel);
    const float thin = drop_radius / half_width;
    const float3 world = at + across * (input.corner.x * half_width);
    VSOutput o;
    o.position = mul(pc.view_projection, float4(world, 1.0));
    o.uv = input.corner.xy;
    const float alpha = min(kDropAlpha * sqrt(slowed), 1.0) * fade * thin * (1.0 - fog_of(clip_at.w, p.z));
    o.color = float4(to_gamma(rain_light(p, eye)) * alpha, 0.0);
    o.world = world;
    // How near its least width it is drawn (1 at it, 0 from twice as wide).
    o.extra = float4(smoothstep(0.5, 1.0, pixel / drop_radius), 0, 0, 0);
    return o;
}

float4 ps_drop(VSOutput input) : SV_Target {
    // Across: round near the eye; at its least width a tent, whose sum over
    // the two pixels it covers is the same wherever it lies between them
    // (times 4/3: as much light as the round one's).
    const float x = abs(input.uv.x);
    const float across = lerp(saturate(1.0 - x * x), saturate(1.0 - x) * (4.0 / 3.0), input.extra.x);
    const float along = 1.0 - smoothstep(0.5, 1.0, abs(input.uv.y));
    // Brighter at the head, where the drop is now.
    const float head = 0.55 + 0.45 * (input.uv.y * 0.5 + 0.5);
    return input.color * (across * along * head);
}

// ---- Splashes ----

VSOutput vs_splash(VSInput input) {
    const uint id = (uint)input.corner.z;
    const float3 eye = pc.eye.xyz;
    const float period = 0.35 + 0.5 * hash_f(id * 7u + 3u);
    const float t = now() + hash_f(id * 7u + 4u) * period;
    const float cycle = floor(t / period);
    const float age = t - cycle * period;
    if (age > kSplashLife) {
        return hidden();
    }
    // A new place each time it splashes: anchored to the world, wrapped about the eye.
    const uint seed = hash_u(id * 0x45d9f3bu + (uint)cycle * 0x27d4eb2du);
    const float2 box = float2(2.0 * kSplashReach, 2.0 * kSplashReach);
    const float2 base = eye.xy - kSplashReach;
    float2 xy = float2(hash_f(seed), hash_f(seed + 1u)) * box * 8.0;
    xy = base + (xy - base) - box * floor((xy - base) / box);
    const float z = cover_floor(xy);
    if (z >= kNone || z > eye.z + 300.0 || z < eye.z - kBelow || !cover_surface(xy)) {
        return hidden();
    }
    const float3 p = float3(xy, z);
    const float dist = length(p - eye);
    const float fade = (1.0 - smoothstep(kSplashReach * 0.6, kSplashReach, dist)) * smoothstep(20.0, 60.0, dist);
    if (fade <= 0.0) {
        return hidden();
    }
    // Lying on the ground: a ripple spreading from where the drop struck.
    // At least a pixel across, its light spread over it.
    const float4 clip_at = mul(pc.view_projection, float4(p, 1.0));
    const float pixel = max(clip_at.w, 1.0) * asfloat(data[7].x);
    const float true_size = 1.5 + 2.0 * hash_f(seed + 2u);
    const float size = max(true_size, pixel);
    const float spread = (true_size / size) * (true_size / size);
    const float3 world = p + float3(input.corner.x * size, input.corner.y * size, 0.4);
    VSOutput o;
    o.position = mul(pc.view_projection, float4(world, 1.0));
    o.uv = input.corner.xy * (size / true_size);
    const float alpha = 0.35 * fade * spread * (1.0 - fog_of(clip_at.w, p.z));
    o.color = float4(to_gamma(rain_light(p + float3(0, 0, 4), eye)) * alpha, 0.0);
    o.world = world;
    o.extra = float4(age / kSplashLife, 0, 0, 0);
    return o;
}

float4 ps_splash(VSOutput input) : SV_Target {
    const float a = input.extra.x; // 0 to 1 over its life.
    const float r = length(input.uv);
    // The ring, thin and fading as it spreads.
    const float ring_width = 0.07 + 0.1 * a;
    const float d = (r - (0.15 + 0.85 * a)) / ring_width;
    const float ring = exp(-d * d) * (1.0 - a) * (1.0 - a);
    // The strike: a soft glint, gone in its first third.
    const float strike = exp(-r * r / 0.03) * (1.0 - smoothstep(0.0, 0.35, a));
    return input.color * saturate(ring * kSplashRing + strike);
}

// ---- Curtains ----

VSOutput vs_curtain(VSInput input) {
    const uint id = (uint)input.corner.z;
    const uint layer = min(id / kCurtainSegments, 2u);
    const uint segment = id % kCurtainSegments;
    const float3 eye = pc.eye.xyz;
    const float radius = kCurtainRadius[layer];
    const float angle = ((float)segment + (input.corner.x * 0.5 + 0.5)) / (float)kCurtainSegments * 6.2831853;
    const float z = input.corner.y > 0.0 ? eye.z + 1200.0 : eye.z - 600.0;
    const float3 world = float3(eye.xy + radius * float2(cos(angle), sin(angle)), z);
    VSOutput o;
    o.position = mul(pc.view_projection, float4(world, 1.0));
    o.uv = float2(angle * radius, z);
    o.color = 0;
    o.world = world;
    o.extra = float4((float)layer, radius, 0, 0);
    return o;
}

// One octave of streaks: columns `width` wide, each with drops `drop_len`
// long falling every `period`.
float streaks(float2 q, float width, float drop_len, float period, uint seed) {
    const float column = floor(q.x / width);
    const uint c = hash_u((uint)(int)column * 0x9e3779b9u + seed);
    const float offset = hash_f(c) * period;
    const float speed = 0.85 + 0.3 * hash_f(c + 1u);
    const float phase = frac((q.y * speed + offset) / period);
    const float t = phase / (drop_len / period);
    const float drop = smoothstep(0.0, 0.25, t) * (1.0 - smoothstep(0.6, 1.0, t));
    const float inside = 1.0 - abs(frac(q.x / width) * 2.0 - 1.0);
    return (t < 1.0 ? drop : 0.0) * inside * step(0.35, hash_f(c + 2u));
}

float4 ps_curtain(VSOutput input) : SV_Target {
    const float3 p = input.world;
    const float floor_z = cover_floor(p.xy);
    if (floor_z >= kNone || p.z < floor_z) {
        discard;
    }
    // Rounded: a whole number carried across a quad can arrive a hair under
    // itself, and cut short it would be the layer before, pixel by pixel.
    const uint layer = (uint)(input.extra.x + 0.5);
    const float radius = kCurtainRadius[min(layer, 2u)];
    // Falling: the pattern moves up the z it is read at as time goes on, so
    // its streaks come down; leaning with the wind.
    const float fall = fall_speed() * 0.95;
    const float lean = length(wind()) / max(fall, 1.0);
    float2 q = float2(input.uv.x + input.uv.y * lean, input.uv.y + now() * fall);
    const float width = radius * 0.004;
    const float drop_len = 30.0 + radius * 0.06;
    float v = streaks(q, width, drop_len, drop_len * 6.0, layer * 17u + 1u);
    v += 0.7 * streaks(q + float2(width * 0.5, 0.0), width * 1.3, drop_len * 0.8, drop_len * 5.0, layer * 17u + 9u);
    const float3 eye = pc.eye.xyz;
    const float depth = mul(pc.view_projection, float4(p, 1.0)).w;
    // Fainter far off and towards its top and bottom edges.
    float fade = (1.0 - smoothstep(eye.z + 700.0, eye.z + 1200.0, p.z)) * smoothstep(eye.z - 600.0, eye.z - 350.0, p.z);
    fade *= 1.0 - 0.25 * (float)layer;
    const float alpha = asfloat(data[4].w) * fade * (1.0 - fog_of(depth, p.z));
    return float4(to_gamma(rain_light(p, eye)) * (saturate(v) * alpha), 0.0);
}

// ---- The sky's lightning ----

VSOutput vs_flash(VSInput input) {
    VSOutput o = (VSOutput)0;
    o.position = float4(input.corner.xy, 0.0, 1.0);
    return o;
}

float4 ps_flash(VSOutput input) : SV_Target {
    return float4(flash() * float3(0.42, 0.46, 0.6), 0.0);
}
