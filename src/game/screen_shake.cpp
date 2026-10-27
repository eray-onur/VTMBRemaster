#include "openbl/game/screen_shake.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {

void ScreenShake::start(const ShakeParams& params, const formats::Vec3& centre, const formats::Vec3& viewer,
                        float time) {
    float amplitude = params.amplitude;
    if (params.radius > 0) {
        const float d = std::hypot(viewer[0] - centre[0], viewer[1] - centre[1], viewer[2] - centre[2]);
        amplitude = d < params.radius ? amplitude * (1.0f - d / params.radius) : 0.0f;
    }
    if (amplitude <= 0 || params.frequency <= 0 || params.duration <= 0) {
        return;
    }
    Shake s;
    s.amplitude = amplitude;
    s.frequency = params.frequency;
    s.duration = params.duration;
    s.end = time + params.duration;
    s.next = time; // A first offset at once.
    shakes_.push_back(s);
}

ShakeOffset ScreenShake::update(float time, float dt) {
    ShakeOffset out;
    std::erase_if(shakes_, [&](const Shake& s) { return time > s.end || s.amplitude <= 0; });
    for (Shake& s : shakes_) {
        if (time >= s.next) {
            s.next = time + 1.0f / s.frequency;
            std::uniform_real_distribution<float> offset(-s.amplitude, s.amplitude);
            std::uniform_real_distribution<float> roll(-s.amplitude * 0.25f, s.amplitude * 0.25f);
            for (float& o : s.offset) {
                o = offset(rng_);
            }
            s.roll = roll(rng_);
        }
        float fraction = (s.end - time) / s.duration;
        const float frequency = fraction > 0 ? s.frequency / fraction : 0.0f;
        fraction *= fraction; // Squared, to near nothing sooner.
        fraction *= std::sin(std::min(time * frequency, 1e8f));
        for (int k = 0; k < 3; ++k) {
            out.offset[k] += s.offset[k] * fraction;
        }
        out.roll += s.roll * fraction;
        s.amplitude -= s.amplitude * (dt / (s.duration * s.frequency));
    }
    return out;
}

} // namespace openbl::game
