// OpenBL's ambient occlusion (docs/RENDERING.md#ambient-occlusion): from
// the view's depth after its opaque pass, how much of the hemisphere over
// each pixel nearby geometry hides, as scalable ambient obscurance does it
// (McGuire, Mara and Luebke 2012: taps on a spiral turned per pixel, within
// a radius in world units), blurred across and down by depth-aware taps,
// and multiplied over the view (a Modulate pipeline) before what is
// translucent is drawn. On the shade only: where the view is brightly lit,
// or lit from within (a sign, a lamp's globe, neon), it is left out.

struct PushConstants {
    float2 texel;      // One pixel, in uv.
    float2 depth_to_z; // The projection's [2][2] and [3][2]: view distance = y / (depth + x).
    float2 focal;      // The projection's [0][0] and [1][1] (negative: y flipped).
    float radius;      // World units.
    float strength;
    float fade_start;  // View distance where it starts to fade out (fog or far), and is gone.
    float fade_end;
    uint mode;         // 0 occlusion, 1 blur across, 2 blur down over the view.
    float lit_start;   // The view's brightness (encoded, its largest channel) where the
    float lit_end;     // occlusion starts to be left out, and is gone.
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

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

[[vk::binding(0, 0)]] SamplerState unused_sampler;
[[vk::binding(1, 0)]] Texture2D<float> depth_texture;
[[vk::binding(2, 0)]] Texture2D occlusion_texture; // Modes 1 and 2: the occlusion so far, in .r.
[[vk::binding(3, 0)]] Texture2D scene_texture;     // Mode 1: the view so far (what is opaque), encoded.

static const uint kTaps = 16;
static const float kTurns = 7.0;
static const float kMaxPixels = 96.0; // The spiral's largest radius on screen.

float depth_at(int2 p) {
    uint w, h;
    depth_texture.GetDimensions(w, h);
    return depth_texture.Load(int3(clamp(p, int2(0, 0), int2(w - 1, h - 1)), 0));
}

float distance_of(float depth) { return pc.depth_to_z.y / (depth + pc.depth_to_z.x); }

// The view-space point drawn at pixel p (x right, y down, z ahead).
float3 point_at(int2 p) {
    const float z = distance_of(depth_at(p));
    const float2 ndc = (float2(p) + 0.5) * pc.texel * 2.0 - 1.0;
    return float3(ndc / pc.focal * z, z);
}

// Neither the sky (cleared far), nor the view model (the nearest tenth).
bool occludable(float depth) { return depth < 0.9 && depth > 0.000001; }

float occlusion(int2 p) {
    const float depth = depth_at(p);
    if (!occludable(depth)) {
        return 1.0;
    }
    const float3 c = point_at(p);
    // The surface's normal from the nearer neighbour on each axis, so edges
    // do not bend it.
    const float3 l = point_at(p - int2(1, 0)), r = point_at(p + int2(1, 0));
    const float3 u = point_at(p - int2(0, 1)), d = point_at(p + int2(0, 1));
    const float3 dx = abs(r.z - c.z) < abs(c.z - l.z) ? r - c : c - l;
    const float3 dy = abs(d.z - c.z) < abs(c.z - u.z) ? d - c : c - u;
    float3 n = normalize(cross(dx, dy));
    if (dot(n, c) > 0.0) {
        n = -n; // Towards the eye.
    }
    const float fade = 1.0 - smoothstep(pc.fade_start, pc.fade_end, c.z);
    if (fade <= 0.0) {
        return 1.0;
    }
    const float r2 = pc.radius * pc.radius;
    const float pixels = min(pc.radius * abs(pc.focal.y) / (2.0 * pc.texel.y) / c.z, kMaxPixels);
    if (pixels < 1.0) {
        return 1.0;
    }
    // Depth's precision falls with distance: the bias grows with it.
    const float bias = 0.4 + c.z * 0.002;
    const float turn = float((3 * p.x ^ p.y + p.x * p.y) * 10); // Per pixel (the paper's hash).
    float sum = 0.0;
    [unroll] for (uint i = 0; i < kTaps; ++i) {
        const float a = (float(i) + 0.5) / float(kTaps);
        const float angle = a * kTurns * 6.2831853 + turn;
        const int2 q = p + int2(round(float2(cos(angle), sin(angle)) * a * pixels));
        const float3 v = point_at(q) - c;
        const float vv = dot(v, v);
        const float f = max(1.0 - vv / r2, 0.0);
        sum += f * f * max((dot(v, n) - bias) * rsqrt(vv + 1.0), 0.0);
    }
    const float a = saturate(1.0 - pc.strength * 2.0 * sum / float(kTaps));
    return lerp(1.0, a, fade);
}

// Depth-aware blur along `step`: taps on another surface count less.
float blur(int2 p, int2 step) {
    static const float kWeights[7] = {0.1995, 0.1760, 0.1210, 0.0648, 0.0270, 0.0088, 0.0022};
    const float depth = depth_at(p);
    const float a0 = occlusion_texture.Load(int3(p, 0)).r;
    if (!occludable(depth)) {
        return a0;
    }
    const float z = distance_of(depth);
    const float tolerance = 2.0 + z * 0.04;
    float sum = a0 * kWeights[0], total = kWeights[0];
    uint w, h;
    depth_texture.GetDimensions(w, h);
    [unroll] for (int i = 1; i < 7; ++i) {
        [unroll] for (int s = -1; s <= 1; s += 2) {
            const int2 q = clamp(p + step * (i * s), int2(0, 0), int2(w - 1, h - 1));
            const float tap = depth_at(q);
            const float k = kWeights[i] * max(1.0 - abs(distance_of(tap) - z) / tolerance, 0.0) *
                            (occludable(tap) ? 1.0 : 0.0);
            sum += occlusion_texture.Load(int3(q, 0)).r * k;
            total += k;
        }
    }
    return sum / total;
}

// How much of the occlusion the view's pixel p is spared, 0 to 1: what is
// brightly lit is mostly lit straight from its lamp, which nothing near the
// pixel hides, and what is lit from within is not lit from outside at all.
// By its largest channel, so that a red tube counts as a white one does.
float lit(int2 p) {
    const float3 c = scene_texture.Load(int3(p, 0)).rgb;
    return smoothstep(pc.lit_start, pc.lit_end, max(c.r, max(c.g, c.b)));
}

float4 ps_main(VSOutput input) : SV_Target {
    const int2 p = int2(input.position.xy);
    if (pc.mode == 0) {
        return float4(occlusion(p), 0.0, 0.0, 1.0);
    }
    if (pc.mode == 1) {
        // .g: read by the last pass, which is drawn into the view and
        // cannot read it.
        return float4(blur(p, int2(1, 0)), lit(p), 0.0, 1.0);
    }
    // Over the view, whose colours are encoded: the encoded factor, halved
    // for the Modulate blend (destination x source x 2).
    const float a = lerp(blur(p, int2(0, 1)), 1.0, occlusion_texture.Load(int3(p, 0)).g);
    return float4((pow(a, 1.0 / 2.2) * 0.5).xxx, 1.0);
}
