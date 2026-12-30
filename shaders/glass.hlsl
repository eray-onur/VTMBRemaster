// OpenBL's realistic glass (docs/RENDERING.md#realistic-glass): the world's
// glass drawn as thin panes in place of the original's flat blend. What is
// behind a clear pane stays as it is drawn (blended over, so lamps' glows
// and smoke beyond it show); only milky panes and cracks read it from
// a copy, blurred or bent. Over it: the pane's own dirt
// and frame, then the reflection, by Fresnel's law and whatever the
// opacity, from the view itself where a marched ray finds it, else the
// cubemap. Cracks: spider webs round the hits, made here from each hit's
// seed. Output premultiplied. The vertex stage and the lit surface are
// world.hlsl's.

#include "world.hlsl"

// The view as drawn before the first pane reached, at full size and blurred
// (a quarter and an eighth of its size), and its depth.
[[vk::binding(12, 0)]] Texture2D scene_full;
[[vk::binding(13, 0)]] Texture2D scene_soft;
[[vk::binding(14, 0)]] Texture2D scene_softer;
[[vk::binding(15, 0)]] Texture2D<float> scene_depth;

// Its rows of the shader data: the view's projection (4), then the depth's
// terms (x, y), how many hits, 0; then two a hit: its place and seed; its
// radius, how many cracks run out of it, its hole's radius, 0.
static const uint kGlassView = kGlass;
static const uint kGlassHits = kGlass + 5;
static const uint kMaxGlassHits = 12;

// A piece left in a broken window (WorldRenderer's kPieces): the input's
// blend is the distance from its side, tangent_s.z how the side shows (0 to
// 1 a crack; 2 open; 3 this is its cut edge), tangent_t its lean.
static const uint kPieces = 131072;

static const float kTau = 6.2831853;

float glass_hash(float2 p) {
    float3 q = frac(float3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return frac((q.x + q.y) * q.z);
}
float glass_noise(float x, float seed) {
    const float i = floor(x);
    float f = frac(x);
    f = f * f * (3.0 - 2.0 * f);
    return lerp(glass_hash(float2(i, seed)), glass_hash(float2(i + 1.0, seed)), f) - 0.5;
}

float3 project_glass(float3 p) { // uv, view depth.
    const float4 q = float4(p, 1.0);
    const float w = dot(style_values[kGlassView + 3], q);
    const float2 ndc = float2(dot(style_values[kGlassView], q), dot(style_values[kGlassView + 1], q)) / max(w, 1e-3);
    return float3(ndc * 0.5 + 0.5, w);
}

float view_distance(float2 uv) {
    uint w, h;
    scene_depth.GetDimensions(w, h);
    const float d = scene_depth.Load(int3(clamp(int2(uv * float2(w, h)), int2(0, 0), int2(w - 1, h - 1)), 0));
    const float2 t = style_values[kGlassView + 4].xy;
    return t.y / (d + t.x);
}
// The same, without the view model (drawn nearer than anything, and no part
// of the room).
float scene_distance(float2 uv) {
    uint w, h;
    scene_depth.GetDimensions(w, h);
    const float d = scene_depth.Load(int3(clamp(int2(uv * float2(w, h)), int2(0, 0), int2(w - 1, h - 1)), 0));
    const float2 t = style_values[kGlassView + 4].xy;
    return d >= 0.9 ? 1e9 : t.y / (d + t.x);
}

// What the ray from `p` along `r` meets in the view (rgb), and how surely (a).
float4 marched(float3 p, float3 r) {
    float t = 0.0, stride = 5.0, before = 0.0;
    for (uint i = 0; i < 24; ++i) {
        before = t;
        t += stride;
        if (t > 1400.0) {
            break; // Nothing shows from there (below).
        }
        const float3 q = project_glass(p + r * t);
        if (q.z < 4.0 || any(q.xy <= 0.0) || any(q.xy >= 1.0)) {
            break;
        }
        const float behind = q.z - scene_distance(q.xy);
        if (behind > 0.0 && behind < stride * 1.6 + 6.0) {
            float lo = before, hi = t;
            for (uint k = 0; k < 5; ++k) {
                const float mid = (lo + hi) * 0.5;
                const float3 m = project_glass(p + r * mid);
                if (m.z > scene_distance(m.xy)) {
                    hi = mid;
                } else {
                    lo = mid;
                }
            }
            const float2 at = project_glass(p + r * hi).xy;
            const float2 edge = smoothstep(0.0, 0.12, at) * smoothstep(0.0, 0.12, 1.0 - at);
            return float4(scene_full.SampleLevel(texture_sampler, at, 0).rgb,
                          edge.x * edge.y * saturate(2.0 - t / 700.0));
        }
        stride *= 1.24;
    }
    return 0.0;
}

struct Cracks {
    float ridge; // How much of the pixel a crack covers.
    float2 tilt; // How the piece of glass here leans, in the pane's plane.
    float crush; // Glass crushed white round a hole.
    float hole;  // Gone.
    float web;   // 1 inside a web.
};

// The web of the hit at `p` (its plane's units from it): `count` cracks
// running out, each wandering, and the rings that snap between them, as
// straight chords. Each piece between them leans a little its own way.
void add_web(inout Cracks c, float2 p, float seed, float radius, float count, float hole, float pixel) {
    const float r = length(p);
    if (r >= radius) {
        return;
    }
    const float turn = frac(atan2(p.y, p.x) / kTau + 1.0);
    const float k = floor(turn * count);
    // The cracks this pixel lies between: `lo` and `hi`, and their angles.
    float lo = k - 1.0, hi = k + 1.0;
    float lo_at = -10.0, hi_at = 10.0, near_line = 1e9;
    for (int d = -2; d <= 2; ++d) {
        const float i = k + (float)d;
        const float id = fmod(i + count, count);
        const float h = glass_hash(float2(id, seed));
        const float wander = (glass_noise(r / (radius * 0.16), seed + id * 7.0) * 0.4 +
                              glass_noise(r / (radius * 0.05), seed + id * 13.0) * 0.12) * saturate(r / radius * 2.5);
        const float at = (i + 0.5 + (h - 0.5) * 0.7 + wander) / count;
        const float away = r * sin(clamp((turn - at) * kTau, -1.5, 1.5));
        const float reach = radius * (0.42 + 0.58 * glass_hash(float2(id + 31.0, seed)));
        if (r < reach) {
            near_line = min(near_line, abs(away) - lerp(0.075, 0.015, r / reach));
        }
        if (at <= turn && at > lo_at) {
            lo = i;
            lo_at = at;
        }
        if (at > turn && at < hi_at) {
            hi = i;
            hi_at = at;
        }
    }
    const float lo_id = fmod(lo + count, count), hi_id = fmod(hi + count, count);
    float ring = 0.0;
    const float2 a = float2(cos(lo_at * kTau), sin(lo_at * kTau)), b = float2(cos(hi_at * kTau), sin(hi_at * kTau));
    static const float kRings[4] = {0.13, 0.26, 0.44, 0.66};
    static const float kLikely[4] = {1.0, 0.85, 0.6, 0.35};
    for (int j = 0; j < 4; ++j) {
        if (glass_hash(float2(lo_id * 5.0 + (float)j, seed + 3.0)) > kLikely[j]) {
            continue;
        }
        const float2 from = a * (radius * kRings[j] * (0.78 + 0.44 * glass_hash(float2(lo_id + (float)j * 41.0, seed + 5.0))));
        const float2 to = b * (radius * kRings[j] * (0.78 + 0.44 * glass_hash(float2(hi_id + (float)j * 41.0, seed + 5.0))));
        const float2 along = normalize(to - from + 1e-5);
        const float side = dot(p - from, float2(along.y, -along.x));
        near_line = min(near_line, abs(side) - 0.03);
        ring += side > 0.0 ? 1.0 : 0.0;
    }
    // At least a pixel wide, fainter as that is wider than the crack is.
    const float shown = saturate(1.0 - near_line / max(pixel, 0.01)) * saturate(0.09 / max(pixel, 0.02) + 0.3);
    const float faded = 1.0 - smoothstep(0.8, 1.0, r / radius);
    c.ridge = max(c.ridge, shown * faded);
    const float2 lean = float2(glass_hash(float2(lo_id + ring * 17.0, seed + 11.0)),
                               glass_hash(float2(lo_id + ring * 23.0, seed + 19.0))) - 0.5;
    const float hold = 1.0 - r / radius;
    c.tilt += lean * hold;
    c.web = max(c.web, saturate(hold * 6.0));
    if (hole > 0.0) {
        const float rim = hole * (0.85 + 0.5 * (glass_noise(turn * 9.0, seed + 2.0) + 0.5));
        c.hole = max(c.hole, 1.0 - smoothstep(rim - pixel, rim, r));
        c.crush = max(c.crush, (1.0 - smoothstep(rim, rim * 3.0, r)) *
                                   (0.45 + 0.55 * glass_hash(floor(p / max(pixel, 0.06)))));
    } else {
        c.crush = max(c.crush, (1.0 - smoothstep(0.0, radius * 0.07, r)) * 0.7);
    }
}

float luminance(float3 c) { return dot(c, float3(0.3, 0.59, 0.11)); }

float4 ps_glass(VSOutput input) : SV_Target {
    const float3 to_eye = style_values[kEye].xyz - input.world;
    const float away = max(length(to_eye), 1.0);
    const float3 v = to_eye / away;
    float3 n = normalize(input.normal);
    if (dot(n, v) < 0.0) {
        n = -n;
    }
    // The pane's plane: two axes, from its normal alone
    // (the same from both sides), so a hit's web is the same seen from either.
    const float3 m = n.x + n.y * 1.01 + n.z * 1.03 < 0.0 ? -n : n;
    const float3 s = normalize(abs(m.z) < 0.9 ? cross(float3(0, 0, 1), m) : cross(float3(1, 0, 0), m));
    const float3 t = cross(m, s);
    const float pixel = max(length(ddx(input.world)), length(ddy(input.world)));
    const float2 here = project_glass(input.world).xy;
    const float fog = fog_amount(input.depth_z.x, input.depth_z.y, style_values[kFogStart], style_values[kFogStart + 1]);

    Cracks cracks;
    cracks.ridge = 0.0;
    cracks.tilt = 0.0;
    cracks.crush = 0.0;
    cracks.hole = 0.0;
    cracks.web = 0.0;
    const uint hits = min((uint)style_values[kGlassView + 4].z, kMaxGlassHits);
    for (uint i = 0; i < hits; ++i) {
        const float4 at = style_values[kGlassHits + i * 2];
        const float4 how = style_values[kGlassHits + i * 2 + 1];
        const float3 d = input.world - at.xyz;
        if (abs(dot(d, n)) < 6.0) {
            add_web(cracks, float2(dot(d, s), dot(d, t)), at.w, how.x, how.y, how.z, pixel);
        }
    }

    float open_edge = 0.0;
    float cut = 0.0;
    if (pc.flags & kPieces) {
        const float side = input.tangent_s.z;
        cut = side > 2.5 ? 1.0 : 0.0;
        const float2 leans = float2(dot(input.tangent_t, s), dot(input.tangent_t, t));
        cracks.tilt += leans;
        cracks.web = max(cracks.web, saturate(length(leans) * 20.0));
        if (side > 1.5 && side < 2.5) {
            // The cut face, seen through the glass: brighter as it lies to
            // the light, and unevenly along it.
            const float2 off = float2(ddx(input.blend), ddy(input.blend));
            const float2 facing = off / max(length(off), 1e-5);
            const float facet = 0.4 + 0.6 * abs(dot(facing, float2(0.47, 0.88)));
            const float along = glass_noise(dot(input.world, s) * 0.8 + dot(input.world, t) * 1.1, 5.0) + 0.5;
            open_edge = saturate(1.0 - (input.blend - 0.12) / max(pixel, 0.02)) * saturate(0.45 / max(pixel, 0.02) + 0.3) *
                        facet * lerp(0.45, 1.0, along);
            cracks.web = 1.0;
        } else if (side > 0.01 && side < 1.5) {
            const float shown = saturate(1.0 - (input.blend - 0.02) / max(pixel, 0.01)) * saturate(0.09 / max(pixel, 0.02) + 0.3);
            cracks.ridge = max(cracks.ridge, shown * side);
            cracks.web = max(cracks.web, side * shown);
        }
    }

    // The reflection's normal: panes are never quite flat, and cracked
    // pieces lean.
    const float2 wave = float2(sin(dot(input.world, s) * 0.11 + input.world.z * 0.05), sin(dot(input.world, t) * 0.13 + 1.7)) * 0.0035;
    const float2 lean = wave + cracks.tilt * 0.16;
    const float3 bent = normalize(n + s * lean.x + t * lean.y);

    // Fresnel's law over both faces of the pane.
    const float once = 0.04 + 0.96 * pow(1.0 - saturate(dot(bent, v)), 5.0);
    const float reflectance = 2.0 * once / (1.0 + once);

    float shape = 1.0;             // Where there is glass at all.
    float film = 0.0;              // The dirt, paint and frame on it.
    float milk = 0.0;              // How much it blurs what is behind.
    float gloss = 1.0;
    float3 surface = 0.0;
    float behind = 0.0;            // How much of what is behind is read from the copy.
    float4 tone = float4(1, 1, 1, 0);
    float saturation = 1.0;
    {
        const float4 base = base_texture.Sample(texture_sampler, input.uv);
        const float4 lit = ps_colour(input, pc.flags & ~kEnvmap);
        surface = lit.rgb;
        float a = lit.a;
        if (pc.flags & kShattered) {
            shape = base.a;
            a = lit.a / max(base.a, 0.01);
        }
        a = saturate(a);
        // The original's panes are a grey film a third to a half opaque
        // over what is behind; a clean pane has hardly any, while what is
        // painted on it (a frame, leading, stains) stays.
        film = lerp(a * 0.35, a, smoothstep(0.45, 0.85, a));
        // Glass painted half opaque is frosted or filthy: what is behind
        // it blurs, the shapes still to be told. (A broken window's cracked texture is only cracked.)
        milk = (pc.flags & kShattered) ? 0.0 : smoothstep(0.42, 0.85, a) * (1.0 - smoothstep(0.86, 0.97, a));
        behind = saturate(milk * 8.0);
        const uint mask_mode = (pc.flags >> kEnvmapMaskShift) & 3;
        if (pc.flags & kEnvmap) {
            tone = material_param(6);
            saturation = material_param(7).x;
            if (mask_mode == 1 && !(pc.flags & kShattered)) {
                gloss = saturate(luminance(envmap_mask.Sample(texture_sampler, input.uv).rgb) * (2.0 - milk * 1.6) + 0.1 * (1.0 - milk));
            } else if (mask_mode == 2) {
                gloss = 1.0 - base.a;
            }
        } else {
            gloss = 0.5;
        }
        gloss *= 1.0 - smoothstep(0.88, 1.0, a) * 0.8;
    }
    // Each cracked piece shows what is behind it from a little aside.
    const float2 bend = cracks.tilt * 0.028 * min(200.0 / away, 1.5);
    behind = max(behind, cracks.web);

    float3 rgb = 0.0;
    float alpha = 0.0;
    if (behind > 0.0) {
        float2 at = clamp(here + bend, 0.001, 0.999);
        // Not what stands before the pane (the copy holds it too).
        if (view_distance(at) < input.depth_z.x - 1.0) {
            at = here;
        }
        float3 beyond = scene_full.SampleLevel(texture_sampler, at, 0).rgb;
        if (milk > 0.0) {
            const float3 soft = scene_soft.SampleLevel(texture_sampler, at, 0).rgb;
            const float2 o = float2(1.0 / 160.0, 1.0 / 90.0);
            const float3 softer = (scene_softer.SampleLevel(texture_sampler, clamp(at + float2(o.x, o.y), 0.001, 0.999), 0).rgb +
                                   scene_softer.SampleLevel(texture_sampler, clamp(at + float2(-o.x, o.y), 0.001, 0.999), 0).rgb +
                                   scene_softer.SampleLevel(texture_sampler, clamp(at + float2(o.x, -o.y), 0.001, 0.999), 0).rgb +
                                   scene_softer.SampleLevel(texture_sampler, clamp(at - float2(o.x, o.y), 0.001, 0.999), 0).rgb) * 0.25;
            beyond = lerp(beyond, lerp(soft, softer, smoothstep(0.4, 1.0, milk)), saturate(milk * 3.0));
        }
        rgb = beyond * behind;
        alpha = behind;
    }
    // The film over it.
    rgb = lerp(rgb, surface, film);
    alpha = lerp(alpha, 1.0, film);

    // The reflection, screened over (encoded values, as everything here
    // blends): its strength as encoded brightness adds.
    float3 mirrored = envmap.Sample(texture_sampler, in_room(input.world, reflect(-v, bent))).rgb;
    mirrored = envmap_term(mirrored, tone, saturation);
    // (A ray coming back at the eye meets only what faces away from it.)
    const float back = 1.0 - smoothstep(0.0, 0.4, dot(reflect(-v, bent), v));
    if (back > 0.0) {
        const float4 found = marched(input.world + n * 1.5, reflect(-v, bent));
        mirrored = lerp(mirrored, found.rgb, found.a * back);
    }
    const float3 shine = mirrored * (pow(saturate(reflectance * gloss), 1.0 / 2.2) * (1.0 - fog));
    const float over = saturate(luminance(shine));
    rgb = rgb * (1.0 - over) + shine;
    alpha = 1.0 - (1.0 - alpha) * (1.0 - over);

    // Cracks and crushed glass scatter the light round them.
    if (cracks.web > 0.0) {
        const float3 round = scene_softer.SampleLevel(texture_sampler, here, 0).rgb;
        const float3 glint = saturate(max(round, mirrored * 0.8) * (1.35 + open_edge * 0.4) + 0.05 + open_edge * 0.07) *
                             lerp(1.0, float3(0.86, 1.0, 0.95), open_edge);
        const float spark = 0.55 + 0.45 * glass_noise(dot(input.world, s) * 0.9 + dot(input.world, t) * 0.7, 3.0) * 2.0;
        const float line_share = saturate(max(cracks.ridge * 0.75 * spark, open_edge));
        rgb = lerp(rgb, glint, line_share);
        alpha = lerp(alpha, 1.0, line_share);
        rgb = lerp(rgb, saturate(glint * 1.1 + 0.03), saturate(cracks.crush));
        alpha = lerp(alpha, 1.0, saturate(cracks.crush));
    }
    if (cut > 0.0) {
        const float3 round = scene_softer.SampleLevel(texture_sampler, here, 0).rgb;
        rgb = saturate(max(round, mirrored * 0.7) * 1.7 + 0.1) * float3(0.86, 1.0, 0.95);
        alpha = 1.0;
    }
    const float whole = shape * (1.0 - cracks.hole) * pc.opacity;
    return float4(rgb, alpha) * whole;
}
