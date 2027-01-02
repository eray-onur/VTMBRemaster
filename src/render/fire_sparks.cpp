#include "openbl/render/fire_sparks.hpp"

#include "openbl/core/jobs.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::render {

namespace {

using particles::Vec3;

// Half the boxes the flakes live in, and the sparks.
constexpr Vec3 kNearBox{210.0f, 210.0f, 150.0f};
constexpr Vec3 kFarBox{760.0f, 760.0f, 420.0f};
constexpr Vec3 kSparkBox{420.0f, 420.0f, 240.0f};
constexpr std::uint32_t kLooks = 8; // Each is looked at for a roof every so many steps.

// A sine near enough for drifting (within 0.002): thousands a frame.
float wave(float x) {
    x *= 0.15915494f;
    x -= static_cast<float>(static_cast<int>(x + (x < 0.0f ? -0.5f : 0.5f)));
    const float y = 8.0f * x - 16.0f * x * std::fabs(x);
    return 0.775f * y + 0.225f * y * std::fabs(y);
}

// The eddies of the hot air at a place, about -1.5 to 1.5 each way.
Vec3 eddies(const Vec3& p, float t) {
    return {wave(0.013f * p[1] + 0.61f * t) + 0.5f * wave(0.031f * p[2] - 0.93f * t),
            wave(0.012f * p[0] - 0.53f * t + 1.7f) + 0.5f * wave(0.027f * p[2] + 0.81f * t),
            wave(0.015f * p[0] + 0.011f * p[1] + 0.72f * t)};
}

// How strongly the fires carry up what is at `p`, 0 to 1.
float updraft(const Vec3& p, std::span<const Blaze> blazes) {
    float up = 0.0f;
    for (const Blaze& b : blazes) {
        const float reach = b.size * 4.0f;
        const float d2 = (p[0] - b.origin[0]) * (p[0] - b.origin[0]) + (p[1] - b.origin[1]) * (p[1] - b.origin[1]) +
                         (p[2] - b.origin[2]) * (p[2] - b.origin[2]);
        if (d2 < reach * reach) {
            const float near = 1.0f - std::sqrt(d2) / reach;
            up = std::max(up, near * near * b.strength);
        }
    }
    return up;
}

// How much of it shows by where it is in its box: none at the sides.
float in_box(const Vec3& p, const Vec3& eye, const Vec3& box) {
    float out = 0.0f;
    for (std::size_t k = 0; k < 3; ++k) {
        out = std::max(out, std::fabs(p[k] - eye[k]) / box[k]);
    }
    return std::clamp((1.0f - out) / 0.25f, 0.0f, 1.0f);
}

} // namespace

FirePicture fire_picture(float width, float height, float filled) {
    if (std::min(std::fabs(width), std::fabs(height)) < 64.0f) {
        return FirePicture::Ember;
    }
    return filled < 0.03f ? FirePicture::Flakes : FirePicture::Smoke;
}

float FireDrift::number(Mote& m) {
    std::uint32_t x = m.row++ * 0x9e3779b9u;
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return static_cast<float>(x & 0xffffffu) / 16777216.0f;
}

void FireDrift::clear() {
    motes_.clear();
    out_.clear();
}

// A new spark somewhere about the eye, more of them low.
void FireDrift::light_up(Mote& m, const Vec3& eye) {
    m.seed = number(m);
    const float pick = number(m), low = number(m);
    m.size = 0.20f + 0.38f * pick * pick;
    m.life = 1.6f + 3.6f * number(m);
    m.age = 0.0f;
    m.at = {eye[0] + (number(m) * 2.0f - 1.0f) * kSparkBox[0], eye[1] + (number(m) * 2.0f - 1.0f) * kSparkBox[1],
            eye[2] + (low * std::sqrt(low) * 1.7f - 0.9f) * kSparkBox[2]};
}

void FireDrift::update(const Vec3& eye, float dt, std::span<const Blaze> blazes,
                       const std::function<bool(const Vec3&)>& inside) {
    dt = std::clamp(dt, 0.0f, 0.1f);
    time_ += dt;
    ++step_;
    const auto is_inside = [&](const Vec3& p) { return inside && inside(p); };
    if (motes_.empty()) {
        motes_.resize(kCount);
        for (std::size_t i = 0; i < kCount; ++i) {
            Mote& m = motes_[i];
            m.row = static_cast<std::uint32_t>(i) * 4096u + 1u;
            if (i >= kNearFlakes + kFarFlakes) {
                light_up(m, eye);
                m.age = m.life * number(m); // Not all at once.
            } else {
                const Vec3& box = i < kNearFlakes ? kNearBox : kFarBox;
                m.seed = number(m);
                const float pick = number(m);
                m.size = (i < kNearFlakes ? 0.35f : 0.55f) + 1.25f * pick * pick * pick;
                m.phase = number(m) * 6.2831853f;
                for (std::size_t k = 0; k < 3; ++k) {
                    m.at[k] = eye[k] + (number(m) * 2.0f - 1.0f) * box[k];
                }
            }
            m.hidden = is_inside(m.at);
            m.shown = m.hidden ? 0.0f : 1.0f;
        }
    }
    const float t = time_;
    const float gust = 0.75f + 0.45f * wave(0.23f * t) + 0.25f * wave(0.71f * t + 1.0f);
    const Vec3 wind{19.0f * gust, 10.0f * gust, 0.0f};
    moved_.resize(kCount);
    const auto move = [&](std::size_t i) {
        Mote& m = motes_[i];
        const bool ash = i < kNearFlakes + kFarFlakes;
        const Vec3 e = eddies(m.at, t);
        const float up = updraft(m.at, blazes);
        float tilt = 0.0f, yaw = 0.0f, show = 1.0f;
        bool look = (i + step_) % kLooks == 0;
        if (ash) {
            // Most rock from side to side and slide the way they lean, as a
            // leaf falls, faster the steeper they lie; one in four tumbles over.
            const float own = m.seed * 17.0f - std::floor(m.seed * 17.0f);
            const bool tumbles = own > 0.75f;
            m.phase += dt * (tumbles ? 2.0f + 14.0f * (own - 0.75f) : 1.3f + 2.4f * own);
            tilt = tumbles ? m.phase : 1.05f * wave(m.phase);
            yaw = m.seed * 6.2831853f + 0.5f * wave(0.37f * t + m.seed * 50.0f);
            const float lean = wave(tilt), fall = 15.0f + 16.0f * m.size;
            const float slide = tumbles ? 7.0f : 30.0f;
            m.velocity = {wind[0] * 0.8f + e[0] * 13.0f + wave(yaw + 1.5707963f) * lean * slide,
                          wind[1] * 0.8f + e[1] * 13.0f + wave(yaw) * lean * slide,
                          -fall * (0.55f + 0.65f * std::fabs(lean)) + e[2] * 7.0f + 85.0f * up};
        } else {
            m.age += dt;
            if (m.age >= m.life) {
                light_up(m, eye);
                m.shown = 0.0f;
                look = true;
            }
            // Flung about harder than the ash, and up; slower as it cools.
            const float hot = 1.0f - m.age / m.life;
            const float twist = m.seed * 40.0f;
            m.velocity = {wind[0] * 1.3f + e[0] * 24.0f + 26.0f * wave(t * 2.3f + twist + 0.03f * m.at[2]),
                          wind[1] * 1.3f + e[1] * 24.0f + 26.0f * wave(1.5707963f + t * 1.9f + twist * 1.7f + 0.03f * m.at[2]),
                          (22.0f + 62.0f * m.seed) * (0.35f + 0.65f * hot) + e[2] * 15.0f + 120.0f * up};
            show = std::min(hot * 4.0f, 1.0f);
        }
        const Vec3& box = i < kNearFlakes ? kNearBox : ash ? kFarBox : kSparkBox;
        for (std::size_t k = 0; k < 3; ++k) {
            m.at[k] += m.velocity[k] * dt;
            const float off = m.at[k] - eye[k];
            if (std::fabs(off) > box[k]) {
                // In at the other side, unseen till it has been looked at.
                m.at[k] = eye[k] + off - 2.0f * box[k] * std::floor((off + box[k]) / (2.0f * box[k]));
                m.shown = 0.0f;
                look = true;
            }
        }
        if (look) {
            m.hidden = is_inside(m.at);
        }
        m.shown = std::clamp(m.shown + (m.hidden ? -5.0f : 5.0f) * dt, 0.0f, 1.0f);
        const float strength = m.shown * show * in_box(m.at, eye, box);
        Spark& s = moved_[i];
        s.origin = m.at;
        s.size = m.size;
        s.seed = m.seed;
        s.strength = strength;
        s.ash = ash;
        s.heat = ash ? 0.0f : 1.0f - m.age / m.life;
        s.tilt = tilt;
        s.yaw = yaw;
        s.velocity = m.velocity;
    };
    constexpr std::size_t kTogether = 256;
    core::JobPool::shared().parallel_for((kCount + kTogether - 1) / kTogether, [&](std::size_t part) {
        for (std::size_t i = part * kTogether; i < std::min((part + 1) * kTogether, kCount); ++i) {
            move(i);
        }
    });
    out_.clear();
    for (const Spark& s : moved_) {
        if (s.strength > 0.0f) {
            out_.push_back(s);
        }
    }
}

} // namespace openbl::render
