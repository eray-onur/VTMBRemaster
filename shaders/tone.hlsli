// OpenBL's tone mapping (docs/RENDERING.md#tone-mapping): a view drawn into
// a float target holds encoded colour past 1 where lights, glows and
// additive sprites stack up. This brings it into the window's range: below
// the knee nothing changes (the original's look), and above it the brightest
// channel rolls off towards white instead of being clipped, the colour's hue
// kept (an orange lamp stays orange rather than turning yellow-white), and
// what is far past white eases towards white, as film does; a pure colour
// does not, as it stays one when clipped too (Potence's red burst).

// Linear light (encoded ^ 2.2) where the roll-off starts, what reaches
// white, and how far towards white the brightest lights go.
static const float kToneKnee = 0.6;   // Encoded 0.79.
static const float kToneWhite = 6.0;  // Encoded 2.26.
static const float kToneTowardsWhite = 0.3;

float3 tone_map(float3 encoded) {
    const float3 l = pow(max(encoded, 0.0), 2.2);
    const float m = max(l.r, max(l.g, l.b));
    if (m <= kToneKnee) {
        return encoded;
    }
    // The shoulder: extended Reinhard over what lies past the knee, with
    // the curve's slope 1 at the knee and white at kToneWhite.
    const float t = (m - kToneKnee) / (1.0 - kToneKnee);
    const float tw = (kToneWhite - kToneKnee) / (1.0 - kToneKnee);
    const float s = min(t * (1.0 + t / (tw * tw)) / (1.0 + t), 1.0);
    const float mapped = kToneKnee + (1.0 - kToneKnee) * s;
    float3 c = l * (mapped / m);
    // As far as its weakest channel is bright itself: forty red sprites one
    // over another are red light, and came out pink.
    const float weakest = saturate(min(l.r, min(l.g, l.b)));
    c = lerp(c, float3(mapped, mapped, mapped), kToneTowardsWhite * weakest * smoothstep(1.0, kToneWhite, m));
    return pow(saturate(c), 1.0 / 2.2);
}
