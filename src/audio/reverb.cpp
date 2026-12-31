#include "openbl/audio/reverb.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::audio {
namespace {

constexpr float kRate = 44100.0f;   // Mixer::kRate.
constexpr float kSpeed = 343.0f;    // Of sound, metres a second.
constexpr std::size_t kLongest = 16384;
constexpr std::size_t kEarly = 8192;
constexpr float kDiffusion = 0.6f;
constexpr float kPi = 3.14159265f;
constexpr float kBass = 250.0f, kTreble = 2500.0f; // Hz: the shelves' corners.
// The lines' lengths over the mean free path: no two in a simple ratio.
constexpr float kSpread[] = {0.613f, 0.727f, 0.843f, 0.971f, 1.097f, 1.229f, 1.381f, 1.549f};

} // namespace

void RoomReverb::Tank::make(float to) {
    size = to;
    // A room's mean free path is 4 x its volume over its surface: 4/3 of
    // the way to the walls, for a ball.
    const float path = to * (4.0f / 3.0f) / kSpeed * kRate;
    for (std::size_t i = 0; i < kLines; ++i) {
        const float want = std::clamp(path * kSpread[i], 290.0f * kSpread[i], static_cast<float>(kLongest - 1));
        length[i] = static_cast<std::size_t>(want) | 1u; // Odd: fewer echoes shared.
    }
    heard = 0.0f;
    clear();
}

void RoomReverb::Tank::clear() {
    for (std::size_t i = 0; i < kLines; ++i) {
        lines[i].assign(kLongest, 0.0f);
        at[i] = 0;
        low[i] = mid[i] = 0.0f;
    }
}

void RoomReverb::Tank::set_time(float seconds, float low_share, float high_share) {
    float left = 0.0f;
    for (std::size_t i = 0; i < kLines; ++i) {
        gain_to[i] = std::pow(10.0f, -3.0f * static_cast<float>(length[i]) / (seconds * kRate));
        left += gain_to[i] * gain_to[i];
        // The same way over a longer or shorter time, beside `gain`. (They
        // move with the room's eased times: small steps.)
        const float turn = -3.0f * static_cast<float>(length[i]) / (seconds * kRate);
        bass[i] = std::pow(10.0f, turn * (1.0f / low_share - 1.0f)) - 1.0f;
        treble[i] = std::pow(10.0f, turn * (1.0f / high_share - 1.0f)) - 1.0f;
    }
    scale_to = std::sqrt(std::max(1.0f - left / static_cast<float>(kLines), 1e-4f));
}

void RoomReverb::Tank::settle() {
    gain = gain_to;
    scale = scale_to;
}

float RoomReverb::Diffuser::next(float x) {
    const float held = line[at];
    const float in = x + held * kDiffusion;
    line[at] = in;
    at = at + 1 == line.size() ? 0 : at + 1;
    return held - in * kDiffusion;
}

RoomReverb::RoomReverb() {
    tanks_[0].make(now_.size);
    tanks_[1].make(now_.size);
    tanks_[0].feed = 1.0f;
    constexpr std::size_t kLengths[2][3] = {{149, 263, 419}, {157, 277, 401}};
    for (std::size_t c = 0; c < 2; ++c) {
        early_[c].assign(kEarly, 0.0f);
        for (std::size_t k = 0; k < 3; ++k) {
            diffusers_[c][k].line.assign(kLengths[c][k], 0.0f);
        }
    }
}

void RoomReverb::process(const float* in, float* out, int frames) {
    if (silent() || frames <= 0) {
        now_.level = 0.0f;
        return;
    }
    const float ease = 1.0f - std::exp(-static_cast<float>(frames) / (0.12f * kRate));
    const float level0 = now_.level;
    if (level0 <= 0.0f) {
        // From silence: straight into the room, nothing left of the last.
        now_ = target_;
        now_.level = 0.0f;
        tanks_[static_cast<std::size_t>(current_)].make(target_.size);
        tanks_[static_cast<std::size_t>(current_)].feed = 1.0f;
        tanks_[static_cast<std::size_t>(1 - current_)].make(target_.size);
        tanks_[static_cast<std::size_t>(1 - current_)].feed = 0.0f;
        taps_ = {};
        dull_ = dull2_ = {};
    }
    now_.level += (target_.level - now_.level) * ease;
    if (now_.level < 1e-4f) {
        now_.level = 0.0f;
    }
    now_.seconds += (target_.seconds - now_.seconds) * ease;
    now_.damping += (target_.damping - now_.damping) * ease;
    now_.size += (target_.size - now_.size) * ease;
    now_.low += (target_.low - now_.low) * ease;
    now_.high += (target_.high - now_.high) * ease;
    const float tail0 = now_.tail;
    now_.tail += (target_.tail - now_.tail) * ease;
    // No part lasts longer than what the lines can hold without growing.
    const float low = std::clamp(now_.low, 0.2f, 3.0f), high = std::clamp(now_.high, 0.1f, 1.0f);
    const float ratio = target_.size / std::max(tanks_[static_cast<std::size_t>(current_)].size, 0.1f);
    // The other set rings on until it is wanted: then it is faded out first.
    const bool change = ratio > 1.25f || ratio < 0.8f;
    if (change && tanks_[static_cast<std::size_t>(1 - current_)].heard <= 0.0f) {
        current_ = 1 - current_;
        tanks_[static_cast<std::size_t>(current_)].make(target_.size);
        tanks_[static_cast<std::size_t>(current_)].set_time(std::clamp(now_.seconds, 0.1f, 8.0f), low, high);
        tanks_[static_cast<std::size_t>(current_)].settle();
    }
    const float seconds = std::clamp(now_.seconds, 0.1f, 8.0f);
    const auto corner = [](float hz) { return 1.0f - std::exp(-2.0f * kPi * hz / kRate); };
    const float k = corner(std::clamp(now_.damping, 200.0f, 16000.0f));
    const float kb = corner(kBass), kt = corner(kTreble);
    std::array<float, 2> step{}, fade{};
    std::array<std::array<float, kLines>, 2> dgain{};
    std::array<float, 2> dscale{};
    for (std::size_t t = 0; t < 2; ++t) {
        fade[t] = (static_cast<int>(t) == current_ ? 1.0f
                   : change && tanks_[t].feed <= 0.0f ? -1.0f
                                                     : 0.0f) /
                  (0.1f * kRate);
        tanks_[t].set_time(seconds, low, high);
        if (level0 <= 0.0f) {
            tanks_[t].settle();
        }
        dscale[t] = (tanks_[t].scale_to - tanks_[t].scale) / static_cast<float>(frames);
        for (std::size_t i = 0; i < kLines; ++i) {
            dgain[t][i] = (tanks_[t].gain_to[i] - tanks_[t].gain[i]) / static_cast<float>(frames);
        }
        const float to = static_cast<int>(t) == current_ ? 1.0f : 0.0f;
        step[t] = (to > tanks_[t].feed ? 1.0f : to < tanks_[t].feed ? -1.0f : 0.0f) / (0.25f * kRate);
    }
    // From the last buffer's delay to this one's, one faded into the other.
    const std::size_t delay0 = early_delay_;
    early_delay_ = static_cast<std::size_t>(std::clamp(now_.size / kSpeed * kRate, 1.0f, static_cast<float>(kEarly - 1)));
    const float dlevel = (now_.level - level0) / static_cast<float>(frames);
    const float dtail = (now_.tail - tail0) / static_cast<float>(frames);
    // The first echoes, faded as the way to the walls is.
    std::array<Tap, RoomAcoustics::kEchoes> taps{};
    for (std::size_t i = 0; i < taps.size(); ++i) {
        const FirstEcho& e = target_.echoes[i];
        taps[i] = {static_cast<std::size_t>(std::clamp(e.seconds * kRate, 1.0f, static_cast<float>(kEarly - 1))), e.left,
                   e.right};
    }
    for (int f = 0; f < frames; ++f) {
        float x[2];
        for (std::size_t c = 0; c < 2; ++c) {
            early_[c][early_at_] = in[2 * f + static_cast<int>(c)];
            const float was = early_[c][(early_at_ + kEarly - delay0) % kEarly];
            const float is = early_[c][(early_at_ + kEarly - early_delay_) % kEarly];
            const float now = was + (is - was) * (static_cast<float>(f + 1) / static_cast<float>(frames)) + 1e-9f; // Never denormal.
            dull_[c] += k * (now - dull_[c]);
            x[c] = dull_[c];
            for (Diffuser& d : diffusers_[c]) {
                x[c] = d.next(x[c]);
            }
        }
        // An echo comes from its wall, wherever the sound did.
        const float turn = static_cast<float>(f + 1) / static_cast<float>(frames);
        const auto both = [&](std::size_t delay) {
            const std::size_t i = (early_at_ + kEarly - delay) % kEarly;
            return 0.5f * (early_[0][i] + early_[1][i]);
        };
        float first[2] = {1e-9f, 1e-9f};
        for (std::size_t i = 0; i < taps.size(); ++i) {
            if (taps_[i].left + taps_[i].right > 0.0f) {
                const float v = both(taps_[i].delay) * (1.0f - turn);
                first[0] += v * taps_[i].left;
                first[1] += v * taps_[i].right;
            }
            if (taps[i].left + taps[i].right > 0.0f) {
                const float v = both(taps[i].delay) * turn;
                first[0] += v * taps[i].left;
                first[1] += v * taps[i].right;
            }
        }
        for (std::size_t c = 0; c < 2; ++c) {
            dull2_[c] += k * (first[c] - dull2_[c]);
        }
        early_at_ = (early_at_ + 1) % kEarly;
        float left = 0.0f, right = 0.0f;
        for (std::size_t t = 0; t < 2; ++t) {
            Tank& tank = tanks_[t];
            tank.feed = std::clamp(tank.feed + step[t], 0.0f, 1.0f);
            tank.heard = std::clamp(tank.heard + fade[t], 0.0f, 1.0f);
            tank.scale += dscale[t];
            std::array<float, kLines> y;
            std::array<float, kLines> o; // Before this turn's loss: as loud whatever the room's size.
            float sum = 0.0f;
            for (std::size_t i = 0; i < kLines; ++i) {
                const float read = tank.lines[i][tank.at[i]];
                tank.gain[i] += dgain[t][i];
                tank.low[i] += kb * (read - tank.low[i]);
                const float bass = read + tank.bass[i] * tank.low[i];
                tank.mid[i] += kt * (bass - tank.mid[i]);
                o[i] = read;
                y[i] = (bass + tank.treble[i] * (bass - tank.mid[i])) * tank.gain[i];
                sum += y[i];
            }
            // Out: each side its own half of the lines, signs alternating.
            const float s = tank.scale * tank.heard;
            left += s * (o[0] - o[2] + o[4] - o[6]);
            right += s * (o[1] - o[3] + o[5] - o[7]);
            // Back in: a Householder mix (each less a quarter of them all),
            // which loses nothing of its own.
            const float mix = sum * (2.0f / static_cast<float>(kLines));
            for (std::size_t i = 0; i < kLines; ++i) {
                const float fed = x[i & 1] * tank.feed * ((i & 2) ? -1.0f : 1.0f);
                tank.lines[i][tank.at[i]] = fed + y[i] - mix;
                if (++tank.at[i] >= tank.length[i]) {
                    tank.at[i] = 0;
                }
            }
        }
        // Half of each: four lines a side, each as loud as what fed it.
        const float level = level0 + dlevel * static_cast<float>(f);
        const float rest = level * 0.5f * (tail0 + dtail * static_cast<float>(f));
        out[2 * f] += left * rest + dull2_[0] * level;
        out[2 * f + 1] += right * rest + dull2_[1] * level;
    }
    taps_ = taps;
}

} // namespace openbl::audio
