#include "openbl/game/lasting_blood.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>

namespace openbl::game {

namespace {

struct Blob {
    float x = 0, y = 0, r = 0;
};

// Polynomial smooth minimum: the blobs flow into each other.
float smooth_min(float a, float b, float k) {
    const float h = std::clamp(0.5f + 0.5f * (b - a) / k, 0.0f, 1.0f);
    return b + (a - b) * h - k * h * (1.0f - h);
}

} // namespace

std::vector<std::uint8_t> blood_pool_texels(std::uint32_t size, std::uint32_t seed) {
    std::mt19937 rng(seed * 2654435761u + 17u);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    constexpr float kPi = 3.14159265f;
    // The pool in coordinates -1..1: a middle a little off centre, and
    // lobes where it ran further, all inside 0.9 of the square.
    std::vector<Blob> blobs;
    blobs.push_back({(unit(rng) - 0.5f) * 0.1f, (unit(rng) - 0.5f) * 0.1f, 0.5f + unit(rng) * 0.06f});
    const int lobes = 3 + static_cast<int>(unit(rng) * 3.0f);
    const float turn = unit(rng) * 2.0f * kPi;
    for (int i = 0; i < lobes; ++i) {
        const float a = turn + (static_cast<float>(i) + unit(rng) * 0.6f) * 2.0f * kPi / static_cast<float>(lobes);
        const float r = 0.12f + unit(rng) * 0.16f;
        const float d = std::min(0.32f + unit(rng) * 0.25f, 0.9f - r);
        blobs.push_back({std::cos(a) * d, std::sin(a) * d, r});
    }
    // Its rim uneven: waves along a few directions.
    struct Wave {
        float dx, dy, frequency, phase, amount;
    };
    std::array<Wave, 5> waves{};
    for (Wave& w : waves) {
        const float a = unit(rng) * 2.0f * kPi;
        w = {std::cos(a), std::sin(a), 14.0f + unit(rng) * 18.0f, unit(rng) * 2.0f * kPi, 0.003f + unit(rng) * 0.005f};
    }
    // Encoded colours: thin at the rim, deep inside.
    constexpr std::array<float, 3> kThin{84.0f, 7.0f, 6.0f};
    constexpr std::array<float, 3> kDeep{36.0f, 2.0f, 3.0f};
    const float texel = 2.0f / static_cast<float>(size);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(size) * size * 4);
    for (std::uint32_t y = 0; y < size; ++y) {
        for (std::uint32_t x = 0; x < size; ++x) {
            const float px = (static_cast<float>(x) + 0.5f) * texel - 1.0f;
            const float py = (static_cast<float>(y) + 0.5f) * texel - 1.0f;
            float d = 1e9f;
            for (const Blob& b : blobs) {
                d = smooth_min(d, std::hypot(px - b.x, py - b.y) - b.r, 0.07f);
            }
            for (const Wave& w : waves) {
                d += w.amount * std::sin((px * w.dx + py * w.dy) * w.frequency + w.phase);
            }
            const float inside = std::clamp(0.5f - d / (1.5f * texel), 0.0f, 1.0f); // Its edge smoothed over 1.5 texels.
            const float depth = std::clamp(-d / 0.07f, 0.0f, 1.0f);
            float alpha = inside * (0.8f + 0.16f * depth);
            // The rim a shade darker, where the blood stands up at its edge.
            const float rim = std::clamp(1.0f - std::abs(d + 0.012f) / 0.012f, 0.0f, 1.0f);
            const std::size_t o = (static_cast<std::size_t>(y) * size + x) * 4;
            for (std::size_t c = 0; c < 3; ++c) {
                const float v = (kThin[c] + (kDeep[c] - kThin[c]) * depth) * (1.0f - 0.18f * rim);
                out[o + c] = static_cast<std::uint8_t>(std::clamp(v, 0.0f, 255.0f) + 0.5f);
            }
            alpha = std::clamp(alpha, 0.0f, 1.0f);
            out[o + 3] = static_cast<std::uint8_t>(alpha * 255.0f + 0.5f);
        }
    }
    return out;
}

float BloodPools::spread(float t) {
    const float x = std::clamp(t / kSpread, 0.0f, 1.0f);
    const float eased = 1.0f - std::pow(1.0f - x, 2.5f); // Quick at first, slowing as it thins.
    return kStart + (1.0f - kStart) * eased;
}

void BloodPools::bleed(std::int32_t body, const formats::Vec3& at, float size, float time) {
    if (size <= 0.0f || bleeding(body)) {
        return;
    }
    // The oldest still whole fades, to make room.
    const auto lasting = std::count_if(pools_.begin(), pools_.end(), [](const Pool& p) { return p.fade_from < 0; });
    if (static_cast<std::size_t>(lasting) >= kMaxPools) {
        for (Pool& p : pools_) {
            if (p.fade_from < 0) {
                p.fade_from = time;
                break;
            }
        }
    }
    Pool p;
    p.key = next_key_++;
    p.body = body;
    p.at = at;
    p.size = size;
    p.started = time;
    p.variant = static_cast<int>(static_cast<std::uint32_t>(body) * 2654435761u >> 30);
    pools_.push_back(p);
}

void BloodPools::bleed_whole(std::int32_t body, const formats::Vec3& at, float size, float time) {
    bleed(body, at, size, time - kSpread);
}

bool BloodPools::bleeding(std::int32_t body) const {
    return std::any_of(pools_.begin(), pools_.end(), [&](const Pool& p) { return p.body == body; });
}

std::vector<BloodPools::Change> BloodPools::update(float time, const std::function<bool(std::int32_t)>& present) {
    std::vector<Change> out;
    for (Pool& p : pools_) {
        if (p.fade_from < 0 && present && !present(p.body)) {
            p.fade_from = time;
        }
        const float want = p.size * spread(time - p.started);
        if (p.drawn <= 0.0f || want - p.drawn >= kStep * p.size ||
            (want >= p.size && p.drawn < p.size)) {
            p.drawn = want;
            out.push_back({Change::Kind::Place, p.key, p.at, want, p.opacity, p.variant});
        }
        if (p.fade_from >= 0) {
            const float opacity = std::clamp(1.0f - (time - p.fade_from) / kFade, 0.0f, 1.0f);
            if (opacity != p.opacity) {
                p.opacity = opacity;
                out.push_back({opacity > 0.0f ? Change::Kind::Fade : Change::Kind::Remove, p.key, p.at, p.drawn,
                               opacity, p.variant});
            }
        }
    }
    std::erase_if(pools_, [](const Pool& p) { return p.opacity <= 0.0f; });
    return out;
}

std::vector<std::uint64_t> BloodPools::clear() {
    std::vector<std::uint64_t> keys;
    for (const Pool& p : pools_) {
        keys.push_back(p.key);
    }
    pools_.clear();
    return keys;
}

std::uint64_t BloodMarks::mark(std::int32_t entity, float time) {
    Mark m;
    m.key = next_key_++;
    m.entity = entity;
    m.placed = m.last = time;
    marks_.push_back(m);
    return m.key;
}

std::vector<BloodMarks::Change> BloodMarks::update(float time, const std::function<float(std::int32_t)>& wet) {
    std::vector<Change> out;
    for (Mark& m : marks_) {
        const float dt = std::max(time - m.last, 0.0f);
        m.last = time;
        const float soaked = wet ? std::clamp(wet(m.entity), 0.0f, 1.0f) : 0.0f;
        m.washed = std::min(1.0f, m.washed + dt * soaked / kWash);
        const float aged = std::clamp(1.0f - (time - m.placed - kStay) / kFadeOff, 0.0f, 1.0f);
        const float opacity = std::min(aged, 1.0f - m.washed);
        // Drawn again only as it changes by enough to see, and once gone.
        if (opacity <= 0.0f || std::abs(opacity - m.opacity) >= 0.02f) {
            m.opacity = std::max(opacity, 0.0f);
            out.push_back({m.key, m.opacity});
        }
    }
    std::erase_if(marks_, [](const Mark& m) { return m.opacity <= 0.0f; });
    return out;
}

std::vector<std::uint64_t> BloodMarks::clear() {
    std::vector<std::uint64_t> keys;
    for (const Mark& m : marks_) {
        keys.push_back(m.key);
    }
    marks_.clear();
    return keys;
}

float blood_pool_size(std::string_view classname, float blood_share) {
    if (!(blood_share > 0.0f)) {
        return 0.0f;
    }
    // The square the pool lies in: the pool itself fills about two thirds
    // of it, some 50 units across a man's whole blood.
    constexpr float kWhole = 76.0f;
    const float body = formats::iequals(classname, "npc_VRat") ? 0.3f : 1.0f;
    return kWhole * body * (0.4f + 0.6f * std::min(blood_share, 1.0f));
}

} // namespace openbl::game
