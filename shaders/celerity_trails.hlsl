// Celerity's trails (OpenBL's: docs/scripting/disciplines.md#celerity-trails):
// the frame as it is, and behind whoever moves what was seen there a moment
// ago, fading by the clock. `previous` is the last frame so shown, its alpha
// how far off what each point showed was, below 0 where that is a trail.
// Each point of this frame is found in it through its depth and the camera's
// move, so the still world lies on itself and stays sharp; what has come
// nearer covers a trail. First a pass over the whole frame (`who.w` 0), which
// carries the trails there are on; then a rectangle for each who moves (their
// ball, `who`), which starts them where they no longer are. Last a rectangle
// for each slowed bullet's wake (`who.w` below 0): the air behind it, which
// bends what is seen through it in rings.

struct PushConstants {
    float4 before[3]; // This view's space into the last one's, by rows. A wake: [0] its end, in this view's.
    float4 rect;      // Of the screen, left top right bottom, 0..1.
    float4 who;       // In the last view's space, and the radius; 0: the whole frame; below 0 a wake's, `who.xyz` the bullet in this view's.
    float2 depth_to_z; // The projection's [2][2] and [3][2]: view distance = y / (depth + x).
    float2 projection; // Its [0][0] and [1][1],
    float2 projected;  // and the last frame's.
    float keep;        // How much of a trail is left since the last frame.
    float start;       // How strong one begins.
    float gain;        // How much brighter than who left it; a wake's strength.
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

struct VSInput {
    [[vk::location(0)]] float2 corner : POSITION; // 0..1.
};

float4 vs_main(VSInput input) : SV_Position {
    return float4(lerp(pc.rect.xy, pc.rect.zw, input.corner) * 2.0 - 1.0, 0.0, 1.0);
}

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D frame;
[[vk::binding(2, 0)]] Texture2D previous;
[[vk::binding(3, 0)]] Texture2D depths;

static const float kFar = 60000.0; // The sky's, as half floats hold it.

float distance_at(int2 p) {
    const float depth = depths.Load(int3(p, 0)).r;
    return depth <= 0.000001 ? kFar : min(pc.depth_to_z.y / (depth + pc.depth_to_z.x), kFar);
}

// The point `z` off along the view through the screen's `uv`.
float3 in_view(float2 uv, float z, float2 projection) {
    return float3((uv * 2.0 - 1.0) * z / projection, -z);
}

float2 on_screen(float3 v, float2 projection) {
    return v.xy * projection / -v.z * 0.5 + 0.5;
}

// Whether what the last frame showed at `q`, `seen` off and no trail, was
// one who moves (within the ball) and is no longer where it was.
bool gone(int2 q, float seen, float2 size) {
    const float3 there = in_view((float2(q) + 0.5) / size, seen, pc.projected);
    if (distance(there, pc.who.xyz) > pc.who.w) {
        return false; // A wall or a pillar the camera has moved past.
    }
    // Where that place is now: the move is a turn and a shift, so back by
    // the shift and the turn turned over.
    const float3 shifted = there - float3(pc.before[0].w, pc.before[1].w, pc.before[2].w);
    const float3 here = shifted.x * pc.before[0].xyz + shifted.y * pc.before[1].xyz + shifted.z * pc.before[2].xyz;
    if (here.z > -1.0) {
        return false;
    }
    const float2 at = on_screen(here, pc.projection);
    return all(at >= 0.0) && all(at < 1.0) && distance_at(int2(at * size)) > -here.z + 4.0 + 0.03 * -here.z;
}

// The air behind a bullet, seen at `p`: a thin cone, widest at its end, in
// rings that stand where the bullet left them.
float4 wake(int2 p, float2 size) {
    const float2 uv = (float2(p) + 0.5) / size;
    const float3 ray = normalize(in_view(uv, 1.0, pc.projection));
    const float3 head = pc.who.xyz, tail = pc.before[0].xyz;
    const float length_ = max(distance(head, tail), 1.0);
    const float3 u = (tail - head) / length_;
    // Where the line of sight comes nearest to its middle line.
    const float d = dot(ray, u), e = dot(ray, head), f = dot(u, head);
    const float s = clamp((e - f * d) / max(1.0 - d * d, 1e-4) * d - f, 0.0, length_);
    const float3 middle = head + u * s;
    const float t = dot(ray, middle);
    const float3 near = ray * t;
    const float3 away = near - middle;
    const float off = length(away), along = s / length_;
    const float radius = lerp(0.8, -pc.who.w, sqrt(along));
    if (t < 6.0 || off >= radius || distance_at(p) < -near.z) {
        discard;
    }
    const float x = off / radius;
    const float rings = 0.5 + 0.5 * cos((dot(middle, u) - pc.before[1].x) * 0.55);
    const float fades = (1.0 - along) * smoothstep(6.0, 24.0, t) * pc.gain;
    const float bend = x * (1.0 - x * x) * 2.6 * (0.25 + 0.75 * rings) * fades;
    float2 to = on_screen(near + away / max(off, 1e-3) * radius * bend * 1.2, pc.projection);
    to = clamp(to, 0.0, 1.0);
    if (distance_at(int2(min(to, 0.9999) * size)) < -near.z) {
        to = uv; // What stands before it is not bent.
    }
    float3 c = frame.SampleLevel(texture_sampler, to, 0).rgb;
    // A little of the light about it caught on the rings' edges.
    const float edge = (1.0 - x * x) * rings * fades;
    c += (c * 0.45 + 0.010) * edge;
    return float4(c, distance_at(p));
}

float4 ps_main(float4 position : SV_Position) : SV_Target {
    float w, h;
    frame.GetDimensions(w, h);
    const float2 size = float2(w, h);
    const int2 p = int2(position.xy);
    if (pc.who.w < 0.0) {
        return wake(p, size);
    }
    const float3 now = frame.Load(int3(p, 0)).rgb;
    const float z = distance_at(p);
    const bool starting = pc.who.w > 0.0;

    const float4 v = float4(in_view((float2(p) + 0.5) / size, z, pc.projection), 1.0);
    const float3 was = float3(dot(pc.before[0], v), dot(pc.before[1], v), dot(pc.before[2], v));
    const float2 uv = was.z < -1.0 ? on_screen(was, pc.projected) : float2(-1.0, -1.0);
    float3 left = 0.0;   // What the trail adds to the frame.
    float seen = 0.0, share = 0.0;
    bool begins = false;
    if (all(uv >= 0.0) && all(uv < 1.0)) {
        // The four points round it, each judged for itself: with one alone a
        // trail is full of holes as the camera moves.
        const float nearer = -was.z - (4.0 + 0.03 * -was.z); // What stood before this point.
        const float2 corner = uv * size - 0.5;
        const int2 first = int2(floor(corner + 0.002));
        const float2 part = saturate(corner - float2(first));
        for (int i = 0; i < 4; ++i) {
            const int2 step = int2(i & 1, i >> 1);
            const float2 weights = lerp(1.0 - part, part, float2(step));
            const float weight = weights.x * weights.y;
            const int2 q = first + step;
            if (weight < 0.02 || any(q < 0) || any(q >= int2(size))) {
                continue;
            }
            const float4 old = previous.Load(int3(q, 0));
            const float away = abs(old.a);
            if (away >= nearer) {
                continue;
            }
            float strength = pc.keep, gain = 1.0;
            if (old.a >= 0.0) {
                if (!starting || !gone(q, away, size)) {
                    continue;
                }
                strength = pc.start;
                gain = pc.gain;
                begins = true;
            }
            left += (old.rgb * gain - now) * weight * strength;
            seen += away * weight;
            share += weight;
        }
    }
    if (starting && !begins) {
        discard; // As the pass over the whole frame has it.
    }
    const float3 off = abs(left);
    if (share <= 0.0 || (!begins && max(off.r, max(off.g, off.b)) < 0.008)) {
        return float4(now, z);
    }
    return float4(now + left, -max(seen / share, 1.0));
}
