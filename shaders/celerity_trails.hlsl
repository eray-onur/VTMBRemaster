// Celerity's trails (OpenBL's: docs/scripting/disciplines.md#celerity-trails):
// the frame as it is, and behind whoever moves what was seen there a moment
// ago, fading by the clock. `previous` is the last frame so shown, its alpha
// how far off what each point showed was, below 0 where that is a trail.
// Each point of this frame is found in it through its depth and the camera's
// move, so the still world lies on itself and stays sharp; what has come
// nearer covers a trail. First a pass over the whole frame (`who.w` 0), which
// carries the trails there are on; then a rectangle for each who moves (their
// ball, `who`), which starts them where they no longer are.

struct PushConstants {
    float4 before[3]; // This view's space into the last one's, by rows.
    float4 rect;      // Of the screen, left top right bottom, 0..1.
    float4 who;       // In the last view's space, and the radius; 0: the whole frame.
    float2 depth_to_z; // The projection's [2][2] and [3][2]: view distance = y / (depth + x).
    float2 projection; // Its [0][0] and [1][1].
    float keep;        // How much of a trail is left since the last frame.
    float start;       // How strong one begins.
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
float3 in_view(float2 uv, float z) {
    return float3((uv * 2.0 - 1.0) * z / pc.projection, -z);
}

float2 on_screen(float3 v) {
    return v.xy * pc.projection / -v.z * 0.5 + 0.5;
}

// Whether what the last frame showed at `q`, `seen` off and no trail, was
// one who moves (within the ball) and is no longer where it was.
bool gone(int2 q, float seen, float2 size) {
    const float3 there = in_view((float2(q) + 0.5) / size, seen);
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
    const float2 at = on_screen(here);
    return all(at >= 0.0) && all(at < 1.0) && distance_at(int2(at * size)) > -here.z + 4.0 + 0.03 * -here.z;
}

float4 ps_main(float4 position : SV_Position) : SV_Target {
    float w, h;
    frame.GetDimensions(w, h);
    const float2 size = float2(w, h);
    const int2 p = int2(position.xy);
    const float3 now = frame.Load(int3(p, 0)).rgb;
    const float z = distance_at(p);
    const bool starting = pc.who.w > 0.0;

    const float4 v = float4(in_view((float2(p) + 0.5) / size, z), 1.0);
    const float3 was = float3(dot(pc.before[0], v), dot(pc.before[1], v), dot(pc.before[2], v));
    const float2 uv = was.z < -1.0 ? on_screen(was) : float2(-1.0, -1.0);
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
            float strength = pc.keep;
            if (old.a >= 0.0) {
                if (!starting || !gone(q, away, size)) {
                    continue;
                }
                strength = pc.start;
                begins = true;
            }
            left += (old.rgb - now) * weight * strength;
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
