// OpenBL's Smooth Gradients (docs/RENDERING.md#smooth-gradients): the last
// step of a view on its way to the screen. The screen shows 256 levels a
// channel, and a view worked out finer than that (a float target) is
// rounded to them as it is written: over a dark sky, fog or a lamp's
// falloff a level is many pixels wide, and the steps show as bands. Here a
// fixed noise no wider than one level is added first, so each pixel rounds
// up or down as often as its value lies between the two levels: the bands
// become an even grain of one level, whose mean is the value.
//
// Only for a view: the HUD and the menus are drawn at the screen's levels
// and are written after this, as they are.

static const float kScreenLevels = 255.0;
// The noise's width in levels, a hair under one: a value that is a level
// already (black, white, anything read from an 8-bit picture) stays that
// level whatever the noise.
static const float kNoiseWidth = 0.99;

// The noise of the pixel at `pixel` (SV_Position.xy), -0.5 to 0.5: the same
// each frame, so nothing crawls, evenly spread, and without the clumps of a
// plain hash (Jimenez's interleaved gradient noise).
float output_noise(float2 pixel) {
    return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715)))) - 0.5;
}

// `c`, encoded and in the screen's range, with `amount` of the noise (1: all
// of it; 0: none, `c` as it is), to be written to an 8-bit target, which
// rounds it. The three channels take the same noise, so a grey stays grey.
float3 dithered(float3 c, float2 pixel, float amount) {
    return c + output_noise(pixel) * (amount * kNoiseWidth / kScreenLevels);
}
