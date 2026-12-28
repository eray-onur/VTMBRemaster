// OpenBL's: what stops a dynamic light (docs/RENDERING.md#dynamic-lights).
// render/light_walls.hpp says how and has this arithmetic line for line, for
// the tests and the characters: a light's table of the walls round it, a
// plane a direction, and the share of the light that reaches a point by them.
// For world.hlsl and prop.hlsl, each with its own light_wall_row(i): the
// float4 at row i of its shader data, where the tables lie.

static const float kLightWallsAround = 32.0; // LightWalls::kAround and kUp.
static const float kLightWallsUp = 16.0;
static const float kLightWallNone = 1e30;
static const float kLightWallBias = 8.0;
static const float kLightWallSoft = 2.0;

float3 light_walls_direction(float u, float v) {
    const float lon = u * (6.28318530718 / kLightWallsAround);
    const float lat = (v / kLightWallsUp - 0.5) * 3.14159265359;
    return float3(cos(lat) * cos(lon), cos(lat) * sin(lon), sin(lat));
}

// How far along the unit direction `d` from the light a wall's plane is.
float light_wall_along(float4 wall, float3 d) {
    const float facing = -dot(wall.xyz, d);
    return facing > 1e-4 ? min(wall.w / facing, kLightWallNone) : kLightWallNone;
}

// The share of a light that reaches the world point `p`, 0 to 1. `table`:
// the row its table starts at (the light's place, then the walls); 0: none.
float light_walls_reach(uint table, float3 p) {
    if (table == 0u) {
        return 1.0;
    }
    const float3 to = p - light_wall_row(table).xyz;
    const float distance = length(to);
    if (distance < 1.0) {
        return 1.0;
    }
    const float3 d = to / distance;
    // The four directions round the point's own, and their shares.
    float u = atan2(d.y, d.x) * (kLightWallsAround / 6.28318530718) - 0.5;
    u = u < 0.0 ? u + kLightWallsAround : u;
    const float v = (asin(clamp(d.z, -1.0, 1.0)) / 3.14159265359 + 0.5) * kLightWallsUp - 0.5;
    const float u0 = floor(u), v0 = floor(v);
    const float fu = u - u0, fv = v - v0;
    float4 wall[4];
    float3 middle[4]; // Each direction's own line.
    float share[4];
    uint k;
    for (k = 0u; k < 4u; ++k) {
        const uint iu = (uint)((int)u0 + (int)(k & 1u)) % 32u;
        const uint iv = (uint)clamp((int)v0 + (int)(k >> 1u), 0, 15);
        wall[k] = light_wall_row(table + 1u + iv * 32u + iu);
        middle[k] = light_walls_direction((float)iu + 0.5, (float)iv + 0.5);
        share[k] = ((k & 1u) != 0u ? fu : 1.0 - fu) * ((k >> 1u) != 0u ? fv : 1.0 - fv);
    }
    // Each plane along each direction's line, and along the point's.
    float along[16]; // [plane * 4 + line]
    float here[4];
    uint a, b;
    for (a = 0u; a < 4u; ++a) {
        for (b = 0u; b < 4u; ++b) {
            along[a * 4u + b] = light_wall_along(wall[a], middle[b]);
        }
        here[a] = light_wall_along(wall[a], d);
    }
    float lit = 0.0;
    for (a = 0u; a < 4u; ++a) {
        // The surface along the point's line as this direction has it: its
        // own plane, or a neighbour's that it meets.
        float surface = here[a];
        float3 normal = wall[a].xyz;
        for (b = 0u; b < 4u; ++b) {
            if (b == a) {
                continue;
            }
            const float own_a = along[a * 4u + a], other_a = along[b * 4u + a];
            const float own_b = along[b * 4u + b], other_b = along[a * 4u + b];
            if (own_a <= other_a && own_b <= other_b) {
                if (here[b] < surface) { // They meet in a hollow.
                    surface = here[b];
                    normal = wall[b].xyz;
                }
            } else if (own_a >= other_a && own_b >= other_b) {
                if (here[b] > surface) { // They meet in an edge.
                    surface = here[b];
                    normal = wall[b].xyz;
                }
            }
        }
        if (surface >= kLightWallNone) {
            lit += share[a];
        } else {
            // How far behind that plane the point is, square to it.
            const float behind = (distance - surface) * -dot(normal, d);
            lit += share[a] * saturate((kLightWallBias + kLightWallSoft - behind) / kLightWallSoft);
        }
    }
    return lit;
}
