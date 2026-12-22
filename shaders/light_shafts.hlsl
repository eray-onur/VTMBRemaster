// OpenBL's light shafts (render/light_shafts.hpp; docs/RENDERING.md#light-shafts).
// vs_depth/ps_depth: a light's shadow, a cube face of the distance from it
// to the world's brushes (encode_shadow_depth). ps_march: the light the air
// along each pixel's ray sends to the eye, through each light's reach, at
// half the view's size. ps_blur: that blurred across or down by depth, so
// the steps' jitter does not show. ps_composite: that added over the view,
// blurred up by depth.

#include "color.hlsli"

struct PushConstants {
    float4x4 transform; // Depth: the face's view-projection. Else the inverse of the view's.
    float4 eye;      // Depth: the light, and the clearance round it. Else the eye, and the lights.
    float4 params;   // One pixel of the target drawn (uv), the density, ps_blur's way (0 across, 1 down).
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

// Row 0: the fog's start, end, and whether there is any, then the fade's
// start; row 1: the fade's end. Then 5 rows a light: origin and reach;
// colour and whether a spot; direction and the outer cone's cosine; one over
// the cones' gap, the exponent and how far it has faded in; the
// attenuation's constant, linear and quadratic terms.
[[vk::binding(0, 1)]] StructuredBuffer<float4> data;

[[vk::binding(0, 0)]] SamplerState point_sampler;
[[vk::binding(1, 0)]] Texture2D<float> depth_texture;
[[vk::binding(2, 0)]] TextureCube shadow0;
[[vk::binding(3, 0)]] TextureCube shadow1;
[[vk::binding(4, 0)]] TextureCube shadow2;
[[vk::binding(5, 0)]] TextureCube shadow3;
[[vk::binding(6, 0)]] Texture2D shafts_texture; // ps_blur's and ps_composite's: the air so far.

// ---- A light's shadow ----

struct DepthInput {
    [[vk::location(0)]] float3 position : POSITION;
};

struct DepthOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float3 world : TEXCOORD0;
};

DepthOutput vs_depth(DepthInput input) {
    DepthOutput output;
    output.position = mul(pc.transform, float4(input.position, 1.0));
    output.world = input.position;
    return output;
}

float4 ps_depth(DepthOutput input) : SV_Target {
    const float d = length(input.world - pc.eye.xyz);
    if (d < pc.eye.w) {
        discard; // Its own fixture.
    }
    return encode_shadow_depth(d);
}

// ---- The air ----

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

static const uint kSteps = 24;
static const float kNear = 48.0; // LightShafts::kNear.
static const float kG = 0.25;    // Henyey-Greenstein: the air sends more on ahead.
// The light at a point of air goes no brighter than a lit surface's whole
// (the maps' lamps are hot: hw_hub_1's and ch_hub_1's street lamps
// 37000 to 123000, so tens of times that under them).
static const float kMostLight = 1.0;

int2 depth_size() {
    uint w, h;
    depth_texture.GetDimensions(w, h);
    return int2(w, h);
}

// The point drawn at full-size pixel p, in the world.
float3 world_at(int2 p, int2 size) {
    const int2 q = clamp(p, int2(0, 0), size - 1);
    const float depth = depth_texture.Load(int3(q, 0));
    const float2 ndc = (float2(q) + 0.5) / float2(size) * 2.0 - 1.0;
    const float4 w = mul(pc.transform, float4(ndc, depth, 1.0));
    return w.xyz / w.w;
}

float shadow_distance(uint i, float3 l) {
    float4 t;
    if (i == 0) {
        t = shadow0.SampleLevel(point_sampler, l, 0);
    } else if (i == 1) {
        t = shadow1.SampleLevel(point_sampler, l, 0);
    } else if (i == 2) {
        t = shadow2.SampleLevel(point_sampler, l, 0);
    } else {
        t = shadow3.SampleLevel(point_sampler, l, 0);
    }
    return decode_shadow_depth(t.rrrr, t.gggg, t.bbbb).x;
}

float4 ps_march(VSOutput input) : SV_Target {
    const int2 p = int2(input.position.xy);
    const int2 size = depth_size();
    const float3 eye = pc.eye.xyz;
    const float3 end = world_at(p * 2, size);
    const float tmax = length(end - eye);
    if (tmax < 1.0) {
        return float4(0, 0, 0, 1);
    }
    const float3 dir = (end - eye) / tmax;
    const float4 fog = data[0];
    const float2 fade = float2(fog.w, data[1].x);
    // Interleaved gradient noise (Jimenez 2014): each pixel's steps start
    // at a different fraction, so the blur up hides the banding.
    const float jitter = frac(52.9829189 * frac(dot(float2(p), float2(0.06711056, 0.00583715))));
    float3 sum = 0.0;
    const uint count = (uint)pc.eye.w;
    [unroll] for (uint i = 0; i < 4; ++i) {
        if (i >= count) {
            break;
        }
        const float4 r0 = data[2 + i * 5], r1 = data[3 + i * 5], r2 = data[4 + i * 5], r3 = data[5 + i * 5],
                     r4 = data[6 + i * 5];
        const float3 origin = r0.xyz;
        const float reach = r0.w;
        // Where the ray is within its reach.
        const float3 oc = eye - origin;
        const float b = dot(oc, dir);
        const float disc = b * b - (dot(oc, oc) - reach * reach);
        if (disc <= 0.0) {
            continue;
        }
        const float s = sqrt(disc);
        const float t0 = max(-b - s, 0.0), t1 = min(-b + s, tmax);
        if (t1 <= t0) {
            continue;
        }
        const float dt = (t1 - t0) / float(kSteps);
        float3 lit = 0.0;
        for (uint k = 0; k < kSteps; ++k) {
            const float t = t0 + (float(k) + jitter) * dt;
            const float3 L = eye + dir * t - origin;
            const float d = max(length(L), 0.001);
            const float3 l = L / d;
            float cone = 1.0;
            if (r1.w > 0.5) {
                const float c = dot(l, r2.xyz);
                cone = c <= r2.w ? 0.0 : pow(saturate((c - r2.w) * r3.x), r3.y);
            }
            if (cone <= 0.0) {
                continue;
            }
            if (d > shadow_distance(i, l) + 2.0 + d * 0.01) {
                continue;
            }
            const float rr = max(d, kNear);
            const float attenuation = 1.0 / max(r4.x + r4.y * rr + r4.z * rr * rr, 1.0);
            const float edge = saturate(1.0 - (d * d) / (reach * reach));
            const float cos_theta = dot(l, -dir);
            const float phase = (1.0 - kG * kG) / pow(1.0 + kG * kG - 2.0 * kG * cos_theta, 1.5);
            float seen = 1.0 - smoothstep(fade.x, fade.y, t);
            if (fog.z > 0.5) {
                seen *= 1.0 - saturate((t - fog.x) / max(fog.y - fog.x, 1.0));
            }
            lit += min(r1.rgb * attenuation, kMostLight) * (cone * edge * edge * phase * seen);
        }
        sum += lit * (dt * r3.z);
    }
    // Rolled off so a bright lamp's air never goes white (1 - e^-x: as
    // it is for faint air, half as much by 0.7), and encoded, as the view
    // is, so dim light keeps its steps.
    return float4(pow(1.0 - exp(-sum * pc.params.z), 1.0 / 2.2), 1.0);
}

float4 ps_blur(VSOutput input) : SV_Target {
    static const float kWeights[5] = {0.2270, 0.1945, 0.1216, 0.0541, 0.0162};
    const int2 p = int2(input.position.xy);
    const int2 size = depth_size();
    const float3 eye = pc.eye.xyz;
    uint hw, hh;
    shafts_texture.GetDimensions(hw, hh);
    const int2 step = pc.params.w > 0.5 ? int2(0, 2) : int2(2, 0); // Every other texel: 17 wide.
    const float z = length(world_at(p * 2, size) - eye);
    const float tolerance = 4.0 + z * 0.05;
    float3 sum = shafts_texture.Load(int3(p, 0)).rgb * kWeights[0];
    float total = kWeights[0];
    [unroll] for (int i = 1; i < 5; ++i) {
        [unroll] for (int s = -1; s <= 1; s += 2) {
            const int2 q = clamp(p + step * (i * s), int2(0, 0), int2(hw - 1, hh - 1));
            const float zq = length(world_at(q * 2, size) - eye);
            const float k = kWeights[i] * max(1.0 - abs(zq - z) / tolerance, 0.0);
            sum += shafts_texture.Load(int3(q, 0)).rgb * k;
            total += k;
        }
    }
    return float4(sum / total, 1.0);
}

float4 ps_composite(VSOutput input) : SV_Target {
    const int2 p = int2(input.position.xy);
    const int2 size = depth_size();
    const float3 eye = pc.eye.xyz;
    const float z = length(world_at(p, size) - eye);
    uint hw, hh;
    shafts_texture.GetDimensions(hw, hh);
    const float2 hp = (float2(p) + 0.5) * 0.5 - 0.5;
    const int2 base = int2(floor(hp));
    const float tolerance = 4.0 + z * 0.05;
    float3 sum = 0.0;
    float total = 0.0;
    [unroll] for (int y = -1; y <= 2; ++y) {
        [unroll] for (int x = -1; x <= 2; ++x) {
            const int2 q = clamp(base + int2(x, y), int2(0, 0), int2(hw - 1, hh - 1));
            const float2 off = float2(q) - hp;
            const float zq = length(world_at(q * 2, size) - eye);
            const float k = exp(-dot(off, off) * 0.6) * (max(1.0 - abs(zq - z) / tolerance, 0.0) + 0.001);
            sum += shafts_texture.Load(int3(q, 0)).rgb * k;
            total += k;
        }
    }
    return float4(sum / total, 1.0);
}
