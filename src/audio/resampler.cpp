#include "openbl/audio/resampler.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#define OPENBL_SINC_SSE2 1
#endif

namespace openbl::audio {

namespace {

constexpr double kBeta = 8.0;
constexpr int kResolution = 512; // Table entries per zero crossing.
constexpr int kTableSize = SincTaps::kZeroCrossings * kResolution + 2;

// The modified Bessel function of the first kind, order 0 (its series).
double bessel_i0(double x) {
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 50; ++k) {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
        if (term < sum * 1e-12) {
            break;
        }
    }
    return sum;
}

// The windowed sinc at 0, 1/kResolution, ... kZeroCrossings zero crossings
// out (0 past the last).
const std::array<float, kTableSize>& table() {
    static const std::array<float, kTableSize> t = [] {
        std::array<float, kTableSize> out{};
        const double pi = 3.14159265358979323846;
        const double i0_beta = bessel_i0(kBeta);
        for (int n = 0; n < kTableSize; ++n) {
            const double x = static_cast<double>(n) / kResolution;
            if (x >= SincTaps::kZeroCrossings) {
                out[static_cast<std::size_t>(n)] = 0.0f;
                continue;
            }
            const double sinc = x == 0.0 ? 1.0 : std::sin(pi * x) / (pi * x);
            const double r = x / SincTaps::kZeroCrossings;
            const double window = bessel_i0(kBeta * std::sqrt(1.0 - r * r)) / i0_beta;
            out[static_cast<std::size_t>(n)] = static_cast<float>(sinc * window);
        }
        return out;
    }();
    return t;
}

} // namespace

void sinc_taps(double frac, double step, SincTaps& out) {
    const auto& t = table();
    // The cutoff, in cycles a clip frame over half the clip's rate.
    const double fc = SincTaps::kCutoff / std::clamp(step, 1.0, static_cast<double>(SincTaps::kMaxStep));
    const int half = static_cast<int>(std::ceil(SincTaps::kZeroCrossings / fc));
    out.first = 1 - half;
    out.count = 2 * half;
    float sum = 0.0f;
    for (int n = 0; n < out.count; ++n) {
        // The frame's distance from the position, in zero crossings.
        const double x = std::abs(static_cast<double>(out.first + n) - frac) * fc;
        const double at = x * kResolution;
        const int i = static_cast<int>(at);
        float w = 0.0f;
        if (i + 1 < kTableSize) {
            const float f = static_cast<float>(at - i);
            w = t[static_cast<std::size_t>(i)] + (t[static_cast<std::size_t>(i) + 1] - t[static_cast<std::size_t>(i)]) * f;
        }
        out.weights[n] = w;
        sum += w;
    }
    if (sum != 0.0f) {
        for (int n = 0; n < out.count; ++n) {
            out.weights[n] /= sum;
        }
    }
}

static_assert(SincPhase::kHalf == static_cast<int>(SincTaps::kZeroCrossings / SincTaps::kCutoff) + 1);
static_assert(SincPhase::kTaps % 4 == 0); // Four frames a step below.

namespace {

// Row r: the weights at fraction r / kPhases (kPhases + 1 rows), and each
// row's deltas to the next; for two channels, each weight twice.
struct Bank {
    std::vector<float> weights, deltas, weights2, deltas2;
    Bank() {
        const std::size_t rows = SincPhase::kPhases + 1, taps = SincPhase::kTaps;
        weights.resize(rows * taps);
        deltas.resize(rows * taps);
        SincTaps t;
        for (std::size_t r = 0; r < rows; ++r) {
            sinc_taps(static_cast<double>(r) / SincPhase::kPhases, 1.0, t);
            std::copy_n(t.weights, taps, weights.begin() + static_cast<std::ptrdiff_t>(r * taps));
        }
        for (std::size_t r = 0; r + 1 < rows; ++r) {
            for (std::size_t n = 0; n < taps; ++n) {
                deltas[r * taps + n] = weights[(r + 1) * taps + n] - weights[r * taps + n];
            }
        }
        weights2.resize(weights.size() * 2);
        deltas2.resize(deltas.size() * 2);
        for (std::size_t k = 0; k < weights.size(); ++k) {
            weights2[2 * k] = weights2[2 * k + 1] = weights[k];
            deltas2[2 * k] = deltas2[2 * k + 1] = deltas[k];
        }
    }
};

const Bank& bank() {
    static const Bank b;
    return b;
}

#if OPENBL_SINC_SSE2
float lanes(__m128 v) {
    alignas(16) float f[4];
    _mm_store_ps(f, v);
    return (f[0] + f[1]) + (f[2] + f[3]);
}
#endif

} // namespace

SincPhase sinc_phase(double frac) {
    const double at = std::clamp(frac, 0.0, 1.0) * SincPhase::kPhases;
    SincPhase out;
    out.row = std::min(static_cast<int>(at), SincPhase::kPhases - 1);
    out.t = static_cast<float>(at - out.row);
    return out;
}

float sinc_weight(const SincPhase& phase, int n) {
    const std::size_t k = static_cast<std::size_t>(phase.row) * SincPhase::kTaps + static_cast<std::size_t>(n);
    return bank().weights[k] + phase.t * bank().deltas[k];
}

#if !OPENBL_SINC_SSE2
float sinc_mono(const std::int16_t* frames, const SincPhase& phase) {
    float a = 0.0f;
    for (int n = 0; n < SincPhase::kTaps; ++n) {
        a += frames[n] * sinc_weight(phase, n);
    }
    return a;
}

void sinc_stereo(const std::int16_t* frames, const SincPhase& phase, float& left, float& right) {
    left = right = 0.0f;
    for (int n = 0; n < SincPhase::kTaps; ++n) {
        const float w = sinc_weight(phase, n);
        left += frames[2 * n] * w;
        right += frames[2 * n + 1] * w;
    }
}
#else
float sinc_mono(const std::int16_t* frames, const SincPhase& phase) {
    const std::size_t row = static_cast<std::size_t>(phase.row) * SincPhase::kTaps;
    const float* w = bank().weights.data() + row;
    const float* d = bank().deltas.data() + row;
    __m128 a = _mm_setzero_ps(), b = _mm_setzero_ps();
    const __m128i zero = _mm_setzero_si128();
    for (int n = 0; n < SincPhase::kTaps; n += 4) {
        const __m128i x16 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(frames + n));
        const __m128 x = _mm_cvtepi32_ps(_mm_srai_epi32(_mm_unpacklo_epi16(zero, x16), 16));
        a = _mm_add_ps(a, _mm_mul_ps(x, _mm_loadu_ps(w + n)));
        b = _mm_add_ps(b, _mm_mul_ps(x, _mm_loadu_ps(d + n)));
    }
    return lanes(a) + phase.t * lanes(b);
}

void sinc_stereo(const std::int16_t* frames, const SincPhase& phase, float& left, float& right) {
    const std::size_t row = static_cast<std::size_t>(phase.row) * SincPhase::kTaps * 2;
    const float* w = bank().weights2.data() + row;
    const float* d = bank().deltas2.data() + row;
    // Lanes left, right, left, right: two frames in each half.
    __m128 a0 = _mm_setzero_ps(), a1 = _mm_setzero_ps(), b0 = _mm_setzero_ps(), b1 = _mm_setzero_ps();
    const __m128i zero = _mm_setzero_si128();
    for (int n = 0; n < SincPhase::kTaps * 2; n += 8) {
        const __m128i x16 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(frames + n));
        const __m128 lo = _mm_cvtepi32_ps(_mm_srai_epi32(_mm_unpacklo_epi16(zero, x16), 16));
        const __m128 hi = _mm_cvtepi32_ps(_mm_srai_epi32(_mm_unpackhi_epi16(zero, x16), 16));
        a0 = _mm_add_ps(a0, _mm_mul_ps(lo, _mm_loadu_ps(w + n)));
        a1 = _mm_add_ps(a1, _mm_mul_ps(hi, _mm_loadu_ps(w + n + 4)));
        b0 = _mm_add_ps(b0, _mm_mul_ps(lo, _mm_loadu_ps(d + n)));
        b1 = _mm_add_ps(b1, _mm_mul_ps(hi, _mm_loadu_ps(d + n + 4)));
    }
    const __m128 t = _mm_set1_ps(phase.t);
    const __m128 v = _mm_add_ps(_mm_add_ps(a0, a1), _mm_mul_ps(t, _mm_add_ps(b0, b1)));
    alignas(16) float f[4];
    _mm_store_ps(f, v);
    left = f[0] + f[2];
    right = f[1] + f[3];
}
#endif

} // namespace openbl::audio
