// OpenBL's floor reflections (render/world_renderer.hpp, draw_floor_gloss;
// docs/RENDERING.md#floor-reflections): the world's environment-mapped
// faces drawn again, over the view's own depth, into a mask of how much
// each pixel of a polished floor mirrors: its material's $envmaptint (its
// brightness) times its mask, where the face looks up and is what the view
// shows there (not behind something). The wet reflections' march reads it.

struct PushConstants {
    float4x4 mvp;
    float2 depth_to_z;   // The projection's [2][2] and [3][2]: view distance from depth.
    float tint;          // $envmaptint's brightness.
    uint mask_mode;      // RenderMaterial::EnvmapMask: 0 none, 1 texture, 2 1 - base alpha, 3 bump alpha.
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

[[vk::binding(0, 0)]] SamplerState texture_sampler;
[[vk::binding(1, 0)]] Texture2D base_texture;
[[vk::binding(2, 0)]] Texture2D envmap_mask;
[[vk::binding(3, 0)]] Texture2D<float> depth_texture;

struct VSInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
    [[vk::location(2)]] float3 normal : NORMAL;
};

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float3 normal : NORMAL;
};

VSOutput vs_main(VSInput input) {
    VSOutput output;
    output.position = mul(pc.mvp, float4(input.position, 1.0));
    output.uv = input.uv;
    output.normal = input.normal;
    return output;
}

float distance_of(float depth) { return pc.depth_to_z.y / (depth + pc.depth_to_z.x); }

float4 ps_main(VSOutput input) : SV_Target {
    const float up = normalize(input.normal).z;
    if (up < 0.75) {
        discard;
    }
    uint w, h;
    depth_texture.GetDimensions(w, h);
    const int2 p = clamp(int2(input.position.xy), int2(0, 0), int2(w - 1, h - 1));
    const float scene = distance_of(depth_texture.Load(int3(p, 0)));
    const float mine = distance_of(input.position.z);
    // What the view shows there: not hidden behind something nearer.
    if (mine > scene + 2.0 + scene * 0.01) {
        discard;
    }
    float mask = 1.0;
    if (pc.mask_mode == 1) {
        mask = dot(envmap_mask.Sample(texture_sampler, input.uv).rgb, float3(0.299, 0.587, 0.114));
    } else if (pc.mask_mode == 2) {
        mask = 1.0 - base_texture.Sample(texture_sampler, input.uv).a;
    } else if (pc.mask_mode == 3) {
        mask = envmap_mask.Sample(texture_sampler, input.uv).a;
    }
    return float4(saturate(pc.tint * mask) * smoothstep(0.75, 0.92, up), 0.0, 0.0, 1.0);
}
