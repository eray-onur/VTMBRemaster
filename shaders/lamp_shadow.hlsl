// OpenBL's lamp shadows (render/lamp_shadows.hpp; docs/RENDERING.md#lamp-shadows):
// what casts them (props), drawn into a lamp's depth map as the lamp sees
// it. Only the depth is read; the colour is unused.

struct PushConstants {
    float4x4 mvp; // The lamp's view and projection times the prop's model matrix.
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

struct VSInput {
    [[vk::location(0)]] float3 position : POSITION;
};

float4 vs_main(VSInput input) : SV_Position {
    return mul(pc.mvp, float4(input.position, 1.0));
}

float4 ps_main() : SV_Target {
    return float4(1.0, 1.0, 1.0, 1.0);
}
