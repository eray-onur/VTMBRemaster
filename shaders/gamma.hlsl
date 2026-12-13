// The options' Gamma, as the original's hardware gamma ramp: every encoded
// value of the finished frame (HUD and menus too) raised to an exponent
// (shaderapidx9.dll 0x2a023260: (i / 255) ^ (monitor gamma / 2.2);
// docs/UI.md#options). Drawn by the RHI as the frame's last pass, from a copy
// of the frame, with a triangle covering the screen.

struct PushConstants {
    float exponent;
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

struct VSOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

VSOutput vs_main(uint id : SV_VertexID) {
    const float2 p = float2((id << 1) & 2, id & 2); // (0, 0), (2, 0), (0, 2).
    VSOutput output;
    output.position = float4(p * 2.0 - 1.0, 0.0, 1.0);
    output.uv = p;
    return output;
}

[[vk::binding(0, 0)]] SamplerState frame_sampler;
[[vk::binding(1, 0)]] Texture2D frame; // The frame as drawn: encoded values.

float4 ps_main(VSOutput input) : SV_Target {
    const float4 c = frame.SampleLevel(frame_sampler, input.uv, 0);
    return float4(pow(saturate(c.rgb), pc.exponent), c.a);
}
