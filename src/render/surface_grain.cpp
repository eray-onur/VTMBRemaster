#include "openbl/render/surface_grain.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <random>

namespace openbl::render {

namespace {

using Complex = std::complex<float>;

constexpr float kPi = std::numbers::pi_v<float>;
// What is coarser than this many texels (a Gaussian's deviation) is the
// texture's own shapes and shades, not grain.
constexpr float kCoarse = 2.5f;
// The share of a texture's windows, the calmest, that its grain is measured
// in: the others hold its joints, cracks, letters and patterns.
constexpr float kCalm = 0.4f;
constexpr std::uint32_t kWindowsAcross = 4;
// The deviation block compression's 5 and 6 bit colours leave on an even one.
constexpr float kStoredNoise = 0.010f;
// A texture darker than this is taken as this bright, so that a black one's
// noise is not blown up.
constexpr float kLeastBrightness = 0.12f;

// In place, `n` a power of two; `sign` -1 forward, 1 back, neither scaled.
void transform(Complex* v, std::uint32_t n, std::uint32_t step, float sign) {
    for (std::uint32_t i = 1, j = 0; i < n; ++i) {
        std::uint32_t bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(v[i * step], v[j * step]);
        }
    }
    for (std::uint32_t length = 2; length <= n; length <<= 1) {
        const Complex turn = std::polar(1.0f, sign * 2.0f * kPi / static_cast<float>(length));
        for (std::uint32_t at = 0; at < n; at += length) {
            Complex w(1.0f, 0.0f);
            for (std::uint32_t k = 0; k < length / 2; ++k) {
                Complex& low = v[(at + k) * step];
                Complex& high = v[(at + k + length / 2) * step];
                const Complex part(high.real() * w.real() - high.imag() * w.imag(),
                                   high.real() * w.imag() + high.imag() * w.real());
                high = low - part;
                low += part;
                w = Complex(w.real() * turn.real() - w.imag() * turn.imag(),
                            w.real() * turn.imag() + w.imag() * turn.real());
            }
        }
    }
}

void transform_square(std::vector<Complex>& v, std::uint32_t n, float sign) {
    for (std::uint32_t y = 0; y < n; ++y) {
        transform(v.data() + std::size_t{y} * n, n, 1, sign);
    }
    for (std::uint32_t x = 0; x < n; ++x) {
        transform(v.data() + x, n, n, sign);
    }
}

// A place in a spectrum of `n` a side as cycles from its middle.
int cycles(std::uint32_t i, std::uint32_t n) {
    return i <= n / 2 ? static_cast<int>(i) : static_cast<int>(i) - static_cast<int>(n);
}

// The part of the power that is grain at `f` cycles a texel.
float fine_share(float f) {
    const float coarse = std::exp(-2.0f * (kPi * kCoarse * f) * (kPi * kCoarse * f));
    return (1.0f - coarse) * (1.0f - coarse);
}

// A grain's power at (x, y) cycles a window.
float power_at(const Grain& grain, float x, float y) {
    const float r = std::sqrt(x * x + y * y);
    if (r <= 0.0f) {
        return 0.0f;
    }
    const float last = static_cast<float>(grain.power.size() - 1);
    const float at = std::min(r, last);
    const auto low = static_cast<std::size_t>(at);
    const std::size_t high = std::min(low + 1, grain.power.size() - 1);
    const float p = std::lerp(grain.power[low], grain.power[high], at - static_cast<float>(low));
    const float lean = 1.0f + (grain.lean_x * (x * x - y * y) + grain.lean_y * 2.0f * x * y) / (r * r);
    return p * std::max(lean, 0.0f);
}

// The whole of its power, unlimited: the square of how much it varies.
float whole_power(const Grain& grain) {
    float sum = 0.0f;
    for (std::uint32_t y = 0; y < kGrainWindow; ++y) {
        for (std::uint32_t x = 0; x < kGrainWindow; ++x) {
            sum += power_at(grain, static_cast<float>(cycles(x, kGrainWindow)), static_cast<float>(cycles(y, kGrainWindow)));
        }
    }
    return sum;
}

// The even noise every tile is shaped from, as its spectrum: the same for all,
// so made once a seed. By hand from the generator's bits, so that a tile is
// the same whatever the compiler's own distributions do.
std::vector<Complex> even_noise(std::uint32_t seed) {
    std::vector<Complex> v(std::size_t{kGrainTile} * kGrainTile);
    std::mt19937 bits(seed);
    const auto uniform = [&] { return (static_cast<float>(bits() >> 8) + 0.5f) / 16777216.0f; };
    for (Complex& c : v) {
        const float size = std::sqrt(-std::log(uniform()));
        c = std::polar(size, 2.0f * kPi * uniform());
    }
    return v;
}

// Two unlike tiles of one grain, the real and the imaginary parts.
std::vector<Complex> tiles(const Grain& grain, const std::vector<Complex>& noise) {
    constexpr std::uint32_t n = kGrainTile;
    std::vector<Complex> v(std::size_t{n} * n);
    const float whole = std::sqrt(whole_power(grain));
    if (whole <= 0.0f) {
        return v;
    }
    constexpr float per_window = static_cast<float>(kGrainWindow) / static_cast<float>(n);
    for (std::uint32_t y = 0; y < n; ++y) {
        for (std::uint32_t x = 0; x < n; ++x) {
            const float p = power_at(grain, static_cast<float>(cycles(x, n)) * per_window,
                                     static_cast<float>(cycles(y, n)) * per_window);
            v[std::size_t{y} * n + x] = noise[std::size_t{y} * n + x] * std::sqrt(p);
        }
    }
    v[0] = {};
    transform_square(v, n, 1.0f);
    double sum = 0.0;
    for (const Complex& c : v) {
        sum += std::norm(c);
    }
    const auto made = static_cast<float>(std::sqrt(sum / (2.0 * static_cast<double>(v.size()))));
    const float scale = made > 0.0f ? std::min(whole, kGrainMost) / made : 0.0f;
    for (Complex& c : v) {
        c *= scale;
    }
    return v;
}

} // namespace

Grain measure_grain(std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height) {
    constexpr std::uint32_t n = kGrainWindow;
    Grain out;
    if (width < n || height < n || rgba.size() < std::size_t{width} * height * 4) {
        return out;
    }
    static const std::array<float, n> kHann = [] {
        std::array<float, n> w{};
        float square = 0.0f;
        for (std::uint32_t i = 0; i < n; ++i) {
            w[i] = 0.5f - 0.5f * std::cos(2.0f * kPi * static_cast<float>(i) / static_cast<float>(n));
            square += w[i] * w[i];
        }
        const float scale = 1.0f / std::sqrt(square / static_cast<float>(n));
        for (float& v : w) {
            v *= scale;
        }
        return w;
    }();
    static const std::vector<float> kFine = [] {
        std::vector<float> share(std::size_t{n} * n);
        for (std::uint32_t y = 0; y < n; ++y) {
            for (std::uint32_t x = 0; x < n; ++x) {
                const float fx = static_cast<float>(cycles(x, n)), fy = static_cast<float>(cycles(y, n));
                share[std::size_t{y} * n + x] = fine_share(std::sqrt(fx * fx + fy * fy) / static_cast<float>(n));
            }
        }
        return share;
    }();
    struct Window {
        float whole = 0.0f;
        std::vector<float> power;
    };
    std::vector<Window> windows;
    std::vector<Complex> v(std::size_t{n} * n);
    for (std::uint32_t row = 0; row < kWindowsAcross; ++row) {
        for (std::uint32_t column = 0; column < kWindowsAcross; ++column) {
            const std::uint32_t left = (width - n) * column / (kWindowsAcross - 1);
            const std::uint32_t top = (height - n) * row / (kWindowsAcross - 1);
            float mean = 0.0f;
            for (std::uint32_t y = 0; y < n; ++y) {
                const std::uint8_t* p = &rgba[(std::size_t{top + y} * width + left) * 4];
                for (std::uint32_t x = 0; x < n; ++x, p += 4) {
                    const float luma = (0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]) / 255.0f;
                    v[std::size_t{y} * n + x] = luma;
                    mean += luma;
                }
            }
            mean /= static_cast<float>(n * n);
            const float brightness = std::max(mean, kLeastBrightness);
            for (std::uint32_t y = 0; y < n; ++y) {
                for (std::uint32_t x = 0; x < n; ++x) {
                    Complex& c = v[std::size_t{y} * n + x];
                    c = (c.real() - mean) / brightness * kHann[x] * kHann[y];
                }
            }
            transform_square(v, n, -1.0f);
            Window w;
            w.power.resize(v.size());
            constexpr float kScale = 1.0f / (static_cast<float>(n * n) * static_cast<float>(n * n));
            const float noise = kStoredNoise * kStoredNoise / (brightness * brightness * static_cast<float>(n * n));
            for (std::size_t i = 0; i < v.size(); ++i) {
                w.power[i] = std::max(std::norm(v[i]) * kScale - noise, 0.0f) * kFine[i];
                w.whole += w.power[i];
            }
            windows.push_back(std::move(w));
        }
    }
    std::ranges::sort(windows, {}, &Window::whole);
    const auto calm = std::max<std::size_t>(1, static_cast<std::size_t>(static_cast<float>(windows.size()) * kCalm));
    std::array<std::vector<float>, kGrainWindow / 2 + 1> rings;
    std::vector<float> power(v.size());
    for (std::size_t i = 0; i < power.size(); ++i) {
        for (std::size_t k = 0; k < calm; ++k) {
            power[i] += windows[k].power[i] / static_cast<float>(calm);
        }
        const auto x = static_cast<float>(cycles(static_cast<std::uint32_t>(i % n), n));
        const auto y = static_cast<float>(cycles(static_cast<std::uint32_t>(i / n), n));
        const auto ring = static_cast<std::size_t>(std::lround(std::sqrt(x * x + y * y)));
        if (ring > 0 && ring < rings.size()) {
            rings[ring].push_back(power[i]);
        }
    }
    // Each ring's middle value: block compression's 4 x 4 squares and a
    // pattern's own steps stand in a few places of it and are left out.
    for (std::size_t r = 1; r < rings.size(); ++r) {
        auto middle = rings[r].begin() + static_cast<std::ptrdiff_t>(rings[r].size() / 2);
        std::nth_element(rings[r].begin(), middle, rings[r].end());
        out.power[r] = *middle;
    }
    float sum = 0.0f, across = 0.0f, slant = 0.0f;
    for (std::size_t i = 1; i < power.size(); ++i) {
        const auto x = static_cast<float>(cycles(static_cast<std::uint32_t>(i % n), n));
        const auto y = static_cast<float>(cycles(static_cast<std::uint32_t>(i / n), n));
        const float r2 = x * x + y * y;
        const auto ring = static_cast<std::size_t>(std::lround(std::sqrt(r2)));
        if (ring >= rings.size()) {
            continue;
        }
        const float p = std::min(power[i], out.power[ring] * 4.0f);
        sum += p;
        across += p * (x * x - y * y) / r2;
        slant += p * 2.0f * x * y / r2;
    }
    if (sum > 0.0f) {
        // (A lean of 1 in the power reads as a half here.)
        out.lean_x = 2.0f * across / sum;
        out.lean_y = 2.0f * slant / sum;
        const float lean = std::sqrt(out.lean_x * out.lean_x + out.lean_y * out.lean_y);
        constexpr float kMostLean = 0.8f;
        if (lean > kMostLean) {
            out.lean_x *= kMostLean / lean;
            out.lean_y *= kMostLean / lean;
        }
    }
    return out;
}

float grain_strength(const Grain& grain) {
    return std::min(std::sqrt(whole_power(grain)), kGrainMost);
}

std::vector<std::vector<std::uint8_t>> grain_tile(const Grain& first, const Grain& second) {
    static const std::vector<Complex> kNoise = even_noise(1), kOther = even_noise(2);
    const std::vector<Complex> a = tiles(first, kNoise);
    const std::vector<Complex> b = second == first ? a : tiles(second, kOther);
    std::uint32_t n = kGrainTile;
    std::vector<float> level(a.size() * 4);
    for (std::size_t i = 0; i < a.size(); ++i) {
        level[i * 4 + 0] = a[i].real();
        level[i * 4 + 1] = a[i].imag();
        level[i * 4 + 2] = b[i].real();
        level[i * 4 + 3] = b[i].imag();
    }
    std::vector<std::vector<std::uint8_t>> out;
    for (;;) {
        std::vector<std::uint8_t> bytes(level.size());
        for (std::size_t i = 0; i < level.size(); ++i) {
            // (Every other texel up, so that no grain, half way between two
            // levels, is none on the whole.)
            const float even = ((i / 4) % n + (i / 4) / n) % 2 == 0 ? 0.499f : -0.499f;
            const float v = 127.5f + level[i] * 255.0f;
            bytes[i] = static_cast<std::uint8_t>(std::clamp(std::lround(v + (n > 1 ? even * 0.5f : 0.0f)), 0L, 255L));
        }
        out.push_back(std::move(bytes));
        if (n == 1) {
            return out;
        }
        const std::uint32_t half = n / 2;
        std::vector<float> next(std::size_t{half} * half * 4);
        for (std::uint32_t y = 0; y < half; ++y) {
            for (std::uint32_t x = 0; x < half; ++x) {
                for (std::uint32_t c = 0; c < 4; ++c) {
                    const auto at = [&](std::uint32_t sx, std::uint32_t sy) {
                        return level[(std::size_t{sy} * n + sx) * 4 + c];
                    };
                    next[(std::size_t{y} * half + x) * 4 + c] =
                        0.25f * (at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1));
                }
            }
        }
        level = std::move(next);
        n = half;
    }
}

bool takes_grain(std::string_view name) {
    // A map's own copy (maps/<map>/stone/...) goes by what it is a copy of.
    if (name.starts_with("maps/")) {
        const std::size_t end = name.find('/', 5);
        name = end == std::string_view::npos ? std::string_view{} : name.substr(end + 1);
    }
    for (const std::string_view folder : {"signs/", "decals/", "tools/", "effects/", "dev/", "engine/", "sprites/"}) {
        if (name.starts_with(folder)) {
            return false;
        }
    }
    for (const std::string_view word : {"sign", "poster", "painting", "picture", "portrait", "screen", "monitor", "billboard"}) {
        if (name.find(word) != std::string_view::npos) {
            return false;
        }
    }
    return !name.empty() && !name.starts_with("/");
}

} // namespace openbl::render
