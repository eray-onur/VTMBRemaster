#include "openbl/audio/limiter.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::audio {
namespace {
constexpr float kRate = 44100.0f; // The mixer's.
}

void Limiter::reset() {
    std::ranges::fill(late_, 0.0f);
    std::ranges::fill(need_, 1.0f);
    std::ranges::fill(held_, 1.0f);
    at_ = down_ = 0;
    now_ = least_ = 1.0f;
}

void Limiter::process(float* front, float* rear, int frames) {
    const float back = 1.0f - std::exp(-1.0f / (kRelease * kRate));
    least_ = 1.0f;
    for (int i = 0; i < frames; ++i) {
        float* f = front + static_cast<std::ptrdiff_t>(i) * 2;
        float* r = rear ? rear + static_cast<std::ptrdiff_t>(i) * 2 : nullptr;
        float peak = std::max(std::fabs(f[0]), std::fabs(f[1]));
        if (r) {
            peak = std::max({peak, std::fabs(r[0]), std::fabs(r[1])});
        }
        need_[at_] = peak > kTop ? kTop / peak : 1.0f;
        // Down at once to the least the last kAhead frames need (their mean,
        // below, makes it a ramp), and slowly back up.
        float least = 1.0f;
        if (need_[at_] < 1.0f || now_ < 1.0f) {
            least = *std::ranges::min_element(need_);
        }
        now_ = std::min(now_ + (1.0f - now_) * back, least);
        if (now_ > 0.9999f && least == 1.0f) {
            now_ = 1.0f;
        }
        down_ -= held_[at_] < 1.0f;
        held_[at_] = now_;
        down_ += now_ < 1.0f;
        float* late = &late_[at_ * 4];
        late[0] = f[0];
        late[1] = f[1];
        late[2] = r ? r[0] : 0.0f;
        late[3] = r ? r[1] : 0.0f;
        at_ = (at_ + 1) % kAhead;
        // The oldest frame goes out: each of the gains averaged was held
        // while it was among those looked at, so none is over what it needs.
        float gain = 1.0f;
        if (down_ > 0) {
            float sum = 0.0f;
            for (const float g : held_) {
                sum += g;
            }
            gain = sum / static_cast<float>(kAhead);
            least_ = std::min(least_, gain);
        }
        const float* out = &late_[at_ * 4];
        f[0] = out[0] * gain;
        f[1] = out[1] * gain;
        if (r) {
            r[0] = out[2] * gain;
            r[1] = out[3] * gain;
        }
    }
}

} // namespace openbl::audio
