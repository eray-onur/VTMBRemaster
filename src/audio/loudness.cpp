#include "openbl/audio/loudness.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <vector>

namespace openbl::audio {
namespace {

struct Biquad {
    double b0, b1, b2, a1, a2;
    double z1 = 0, z2 = 0;
    double next(double x) {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

// BS.1770's two stages at any rate (their analogue forms, as pyloudnorm and
// libebur128 give them).
Biquad shelf(double rate) {
    const double k = std::tan(3.14159265358979 * 1681.974450955533 / rate);
    const double q = 0.7071752369554196, vh = std::pow(10.0, 3.999843853973347 / 20.0);
    const double vb = std::pow(vh, 0.4996667741545416), a0 = 1.0 + k / q + k * k;
    return {(vh + vb * k / q + k * k) / a0, 2.0 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0,
            2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0};
}
Biquad high_pass(double rate) {
    const double k = std::tan(3.14159265358979 * 38.13547087602444 / rate), q = 0.5003270373238773;
    const double a0 = 1.0 + k / q + k * k;
    return {1.0, -2.0, 1.0, 2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0};
}
double lufs(double power) {
    return -0.691 + 10.0 * std::log10(std::max(power, 1e-20));
}

} // namespace

std::optional<float> loudness(const formats::AudioClip& clip) {
    if (clip.frames() == 0 || clip.sample_rate == 0) {
        return std::nullopt;
    }
    // Quarter blocks' energies, summed over the channels.
    const std::size_t hop = std::max<std::size_t>(clip.sample_rate / 10, 1);
    std::vector<double> parts(std::max<std::size_t>(clip.frames() / hop, 4), 0.0);
    for (std::size_t c = 0; c < clip.channels; ++c) {
        Biquad a = shelf(clip.sample_rate), b = high_pass(clip.sample_rate);
        const std::size_t n = std::min(clip.frames(), parts.size() * hop);
        for (std::size_t i = 0; i < n; ++i) {
            const double y = b.next(a.next(clip.samples[i * clip.channels + c] / 32768.0));
            parts[i / hop] += y * y;
        }
    }
    std::vector<double> blocks;
    for (std::size_t i = 0; i + 4 <= parts.size(); ++i) {
        const double p = (parts[i] + parts[i + 1] + parts[i + 2] + parts[i + 3]) / static_cast<double>(4 * hop);
        if (lufs(p) > -70.0) {
            blocks.push_back(p);
        }
    }
    const auto mean_over = [&](double gate) -> std::optional<double> {
        double sum = 0;
        std::size_t n = 0;
        for (const double p : blocks) {
            if (lufs(p) > gate) {
                sum += p;
                ++n;
            }
        }
        return n ? std::optional(sum / static_cast<double>(n)) : std::nullopt;
    };
    const auto all = mean_over(-70.0);
    const auto loud = all ? mean_over(lufs(*all) - 10.0) : std::nullopt;
    return loud ? std::optional(static_cast<float>(lufs(*loud))) : std::nullopt;
}

formats::AudioClip louder(const formats::AudioClip& clip, float decibels) {
    formats::AudioClip out = clip;
    const float gain = std::pow(10.0f, decibels / 20.0f);
    constexpr float kTop = 32767.0f * 0.966f; // -0.3 dB.
    const std::size_t frames = clip.frames(), channels = clip.channels;
    // What each frame may be raised by.
    std::vector<float> hold(frames, gain);
    bool over = false;
    for (std::size_t i = 0; i < frames; ++i) {
        int peak = 0;
        for (std::size_t c = 0; c < channels; ++c) {
            peak = std::max(peak, std::abs(static_cast<int>(clip.samples[i * channels + c])));
        }
        if (static_cast<float>(peak) * gain > kTop) {
            hold[i] = kTop / static_cast<float>(peak);
            over = true;
        }
    }
    if (over) {
        // The least of the 5 ms to come, let up slowly, then the mean of the
        // 5 ms before: down smoothly to where it must be by each peak.
        const std::size_t ahead = std::max<std::size_t>(clip.sample_rate / 200, 1);
        std::vector<float> least(frames);
        std::deque<std::size_t> low; // Rising values, the window's least first.
        for (std::size_t i = frames; i-- > 0;) {
            while (!low.empty() && hold[low.back()] >= hold[i]) {
                low.pop_back();
            }
            low.push_back(i);
            while (low.front() > i + ahead) {
                low.pop_front();
            }
            least[i] = hold[low.front()];
        }
        const float back = 1.0f - std::exp(-1.0f / (0.08f * static_cast<float>(clip.sample_rate)));
        float now = least[0];
        for (float& l : least) {
            now = std::min(now + (gain - now) * back, l);
            l = now;
        }
        double sum = static_cast<double>(least[0]) * static_cast<double>(ahead);
        for (std::size_t i = 0; i < frames; ++i) {
            sum += least[i] - least[i >= ahead ? i - ahead : 0];
            hold[i] = static_cast<float>(sum / static_cast<double>(ahead));
        }
    }
    for (std::size_t i = 0; i < frames; ++i) {
        for (std::size_t c = 0; c < channels; ++c) {
            const float v = static_cast<float>(clip.samples[i * channels + c]) * hold[i];
            out.samples[i * channels + c] = static_cast<std::int16_t>(std::lround(std::clamp(v, -32768.0f, 32767.0f)));
        }
    }
    return out;
}

formats::AudioClip part(const formats::AudioClip& clip, float from, float until) {
    formats::AudioClip out;
    out.sample_rate = clip.sample_rate;
    out.channels = clip.channels;
    const auto frame = [&](float s) {
        return std::min(static_cast<std::size_t>(std::max(s, 0.0f) * static_cast<float>(clip.sample_rate)), clip.frames());
    };
    const std::size_t a = frame(from), b = std::max(frame(until), a), n = b - a;
    const std::size_t channels = clip.channels;
    float peak = 1.0f;
    for (std::size_t i = a * channels; i < b * channels; ++i) {
        peak = std::max(peak, std::abs(static_cast<float>(clip.samples[i])));
    }
    const float in = 0.003f * static_cast<float>(clip.sample_rate), tail = 0.4f * static_cast<float>(n);
    for (std::size_t i = 0; i < n; ++i) {
        const float ease = std::min(static_cast<float>(i) / std::max(in, 1.0f), 1.0f) *
                           std::min(static_cast<float>(n - i) / std::max(tail, 1.0f), 1.0f);
        for (std::size_t c = 0; c < channels; ++c) {
            const float s = static_cast<float>(clip.samples[(a + i) * channels + c]) * ease * 16384.0f / peak;
            out.samples.push_back(static_cast<std::int16_t>(s));
        }
    }
    return out;
}

} // namespace openbl::audio
