// OpenBL's moving fire light (docs/RENDERING.md#moving-fire-light;
// render/fire_lights.hpp's rows, through the includer's fire_row(i)): the
// light at a pixel with what the fires near it bring wavering a little.
// What a fire brings is worked out from the map's light and is never taken
// for more than the light that is there, so walls and the dark need no
// asking: where the bake has no light, nothing moves. (The rows' intensity
// is in `light`'s terms.)
float3 fire_moved(float3 world, float3 n, float3 light) {
    if (fire_row(0).w <= 0.0) {
        return light;
    }
    float3 moved = float3(0.0, 0.0, 0.0);
    [loop] for (uint i = 0; i < 8; ++i) {
        const float4 origin = fire_row(i * 4);
        if (origin.w <= 0.0) {
            break;
        }
        float3 to = origin.xyz - world;
        const float d = length(to);
        if (d >= origin.w) {
            continue;
        }
        to /= max(d, 1e-3);
        const float facing = saturate(dot(n, to));
        const float4 color = fire_row(i * 4 + 1);
        const float4 attenuation = fire_row(i * 4 + 2);
        const float4 spot = fire_row(i * 4 + 3);
        const float cone = attenuation.w < 1.5
                               ? saturate((dot(-to, spot.xyz) - spot.w) / max(attenuation.w - spot.w, 1e-3))
                               : 1.0;
        const float3 full = color.rgb * (facing * cone /
                                         max(attenuation.x + attenuation.y * d + attenuation.z * d * d, 1.0));
        moved += min(full, light) * (color.w * (1.0 - smoothstep(origin.w * 0.75, origin.w, d)));
    }
    return max(light + moved, 0.0);
}
