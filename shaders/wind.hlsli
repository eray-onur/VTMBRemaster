// Wind (OpenBL's; docs/RENDERING.md#wind; render/wind.hpp): how far, as a
// share of its own bend, what stands at `at` is pushed at a moment. Gusts
// travel downwind, so neighbours move one after the other.
// wind: xy the wind, 1 long for a light one; z the time, in seconds.

float2 wind_push(float2 at, float3 wind) {
    const float strength = length(wind.xy);
    if (strength < 1e-4) {
        return float2(0.0, 0.0);
    }
    const float2 dir = wind.xy / strength;
    const float along = dot(at, dir) * 0.004;
    const float across = dot(at, float2(-dir.y, dir.x)) * 0.006;
    const float gust = 0.6 + 0.25 * sin(wind.z * 0.43 - along) + 0.15 * sin(wind.z * 0.91 - along * 2.3 + across);
    const float sway = 0.55 + 0.45 * sin(wind.z * 1.37 - along * 3.1 + across);
    // Leaning downwind and rocking a little to the side.
    const float side = 0.25 * sin(wind.z * 1.07 + across * 2.0);
    return (dir * sway + float2(-dir.y, dir.x) * side) * gust * strength;
}
