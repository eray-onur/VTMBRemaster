#pragma once

// Glow sprites (env_sprite with rendermode 3 or 9) as client.dll's glow
// function has them (0x100c24a0; docs/RENDERING.md#sprites-env_sprite): how
// much of a glow shows, how its brightness follows that over time and how
// large it is drawn. And which two frames an animated sprite shows.
// Header-only: the tests use it without the renderer.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace openbl::render {

// Render modes (rendermode) and effects (renderfx) as in Source.
constexpr int kRenderGlow = 3;
constexpr int kRenderTransAdd = 5;
constexpr int kRenderWorldGlow = 9; // A glow sized in the world rather than on the screen.
constexpr int kRenderFxPulseFast = 2;
constexpr int kRenderFxNoDissipation = 14;

inline bool is_glow(int mode) { return mode == kRenderGlow || mode == kRenderWorldGlow; }

// The seconds a glow takes from dark to full and from full to dark
// (r_glowfadein, r_glowfadeout).
constexpr float kGlowFadeIn = 0.2f;
constexpr float kGlowFadeOut = 0.1f;

// A glow's brightness (0 to 1) a step of `seconds` later, on its way to the
// share of it that shows.
inline float glow_eased(float level, float target, float seconds) {
    if (seconds <= 0.0f) {
        return level;
    }
    return level < target ? std::min(target, level + seconds / kGlowFadeIn)
                          : std::max(target, level - seconds / kGlowFadeOut);
}

// How many times its own size a glow is drawn: rendermode 3 keeps one size on
// the screen, its own at 200 units, unless its renderfx is 14.
inline float glow_size(int mode, int fx, float distance) {
    return mode == kRenderGlow && fx != kRenderFxNoDissipation ? distance / 200.0f : 1.0f;
}

// What the original measures a glow's visible share on: an octagon facing the
// eye round the glow's origin, 3 units in radius, or distance x 3 / 128 for
// rendermode 3 (one size on the screen), each of its points drawn nearer the
// eye along its own line of sight: the middle by 16 units, the rim by 12.
inline float glow_proxy_radius(int mode, float distance) {
    return mode == kRenderGlow ? distance * (3.0f / 128.0f) : 3.0f;
}
constexpr float kGlowProxyMiddle = 16.0f;
constexpr float kGlowProxyRim = 12.0f;

// OpenBL takes the share at these points of it instead of counting its
// pixels: the middle and four at 0.7 of the radius, turned so that an edge
// crossing it upright or level passes them one at a time. Each stands for a
// fifth of its area.
constexpr std::size_t kGlowProxyPoints = 5;
constexpr float kGlowProxyRing = 0.7f;

struct GlowProxyPoint {
    std::array<float, 3> point{}; // Where the line of sight to it ends.
    bool ahead = false;           // False: at the eye or behind it, so not seen.
};

// `right`, `up`: the view's axes, of length 1.
inline std::array<GlowProxyPoint, kGlowProxyPoints> glow_proxy_points(const std::array<float, 3>& eye,
                                                                     const std::array<float, 3>& origin,
                                                                     const std::array<float, 3>& right,
                                                                     const std::array<float, 3>& up, float radius) {
    std::array<GlowProxyPoint, kGlowProxyPoints> points;
    for (std::size_t i = 0; i < kGlowProxyPoints; ++i) {
        float x = 0.0f, y = 0.0f, pull = kGlowProxyMiddle;
        if (i > 0) {
            // 22.5 degrees, then every quarter turn.
            const float angle = (0.125f + 0.5f * static_cast<float>(i - 1)) * 3.14159265f;
            x = std::cos(angle) * kGlowProxyRing * radius;
            y = std::sin(angle) * kGlowProxyRing * radius;
            pull += (kGlowProxyRim - kGlowProxyMiddle) * kGlowProxyRing;
        }
        std::array<float, 3> to{};
        float length = 0.0f;
        for (std::size_t c = 0; c < 3; ++c) {
            to[c] = origin[c] + right[c] * x + up[c] * y - eye[c];
            length += to[c] * to[c];
        }
        length = std::sqrt(length);
        points[i].ahead = length > pull;
        const float share = points[i].ahead ? (length - pull) / length : 0.0f;
        for (std::size_t c = 0; c < 3; ++c) {
            points[i].point[c] = eye[c] + to[c] * share;
        }
    }
    return points;
}

// OpenBL's saving: a glow's sight lines are traced again only when the eye
// has moved this far from where they were last traced: 2 units, or a 64th of
// its distance to the glow, which turns the glow's direction by under a
// degree. A lamp across a street costs a trace every 16 units walked.
constexpr float kGlowSightStep = 2.0f;
constexpr float kGlowSightShare = 1.0f / 64.0f;
inline bool glow_sight_kept(const std::array<float, 3>& eye, const std::array<float, 3>& traced_from, float distance) {
    float moved = 0.0f;
    for (std::size_t c = 0; c < 3; ++c) {
        moved += (eye[c] - traced_from[c]) * (eye[c] - traced_from[c]);
    }
    const float reach = std::max(kGlowSightStep, distance * kGlowSightShare);
    return moved <= reach * reach;
}

// The frame a sprite of `count` frames (1 or more) shows `elapsed` seconds
// after it was turned on, as the server's CSprite steps it (vampire.dll:
// TurnOn 0x1042ef70, Animate 0x1042ee50): the frame starts at 0 and goes up
// by `framerate` a second; past the last one (count - 1) a play-once sprite
// turns off and any other goes back by the last one's number, so a loop
// shows every frame but the last. A sprite that is not play-once is stepped
// only with a last frame past 1 (three frames or more) and a frame rate.
// The original shows the whole part (`first` alone, share 0); OpenBL's
// blended flames show the frame after it too, at `share`.
struct SpriteFrames {
    std::size_t first = 0, second = 0;
    float share = 0.0f;
};
inline SpriteFrames sprite_frames(float elapsed, float framerate, std::size_t count, bool once, bool blended) {
    SpriteFrames frames;
    if (count < 2 || !(framerate > 0.0f) || !(elapsed > 0.0f)) {
        return frames;
    }
    const float last = static_cast<float>(count - 1);
    if (!once && !(last > 1.0f)) {
        return frames;
    }
    float at = elapsed * framerate;
    if (at > last) {
        at = once ? last : std::fmod(at, last);
    }
    frames.first = std::min(static_cast<std::size_t>(at), count - 1);
    frames.second = frames.first;
    if (blended && frames.first + 1 < count) {
        // A loop goes from the frame before the last to the first.
        frames.second = !once && frames.first + 2 == count ? 0 : frames.first + 1;
        frames.share = at - static_cast<float>(frames.first);
    }
    return frames;
}

} // namespace openbl::render
