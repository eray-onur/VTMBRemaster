// OpenBL's: where a point lies in a light's six views, a quarter turn wide
// each (render/six_views.hpp, which has this arithmetic for the tests).

struct SixPlace {
    uint view;    // +x, -x, +y, -y, +z, -z.
    float2 texel; // In that view's picture, from its own corner.
    float depth;  // Along the view.
};

// `v`: the point from the light, along the world's axes; `side`: a view's
// texels a side; `rim`: of those, how many it shows past its quarter turn.
SixPlace six_place(float3 v, float side, float rim) {
    const float3 a = abs(v);
    const uint axis = a.x >= a.y && a.x >= a.z ? 0u : (a.y >= a.z ? 1u : 2u);
    const float s = v[axis] < 0.0 ? -1.0 : 1.0;
    SixPlace p;
    p.view = axis * 2u + (s < 0.0 ? 1u : 0u);
    p.depth = max(a[axis], 1e-3);
    const float2 across = axis == 0u ? float2(-s * v.y, -v.z) : axis == 1u ? float2(s * v.x, -v.z) : float2(s * v.x, v.y);
    p.texel = across / p.depth * ((side - 2.0 * rim) * 0.5) + side * 0.5;
    return p;
}
