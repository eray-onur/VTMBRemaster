// Asks whether any water is in sight (render/water_sight.hpp): the water's
// patches, a little towards the eye of where they lie, are tested against
// the depth of what is opaque and draw nothing; the GPU counts what passes.

struct PushConstants {
    float4x4 view_projection;
    float eye_z;
    float raise;
};
[[vk::push_constant]] ConstantBuffer<PushConstants> pc;

float4 vs_main([[vk::location(0)]] float3 position : POSITION) : SV_Position {
    const float z = position.z + (pc.eye_z >= position.z ? pc.raise : -pc.raise);
    return mul(pc.view_projection, float4(position.xy, z, 1.0));
}

float4 ps_main() : SV_Target {
    return float4(0.0, 0.0, 0.0, 0.0); // Premultiplied: what is there stays.
}
