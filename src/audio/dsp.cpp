#include "openbl/audio/dsp.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string>

// engine.dll's snd_dsp, routine by routine (addresses in each comment). The
// arithmetic keeps the original's: 32-bit integer products and sums that wrap
// (w32), arithmetic shifts, values the original stores as float rounded to
// float, and its truncating _ftol.

namespace openbl::audio::dsp {
namespace {

using i64 = std::int64_t;

// A 32-bit result as the original's imul/add leave it (the low 32 bits).
int w32(i64 v) { return static_cast<int>(static_cast<std::uint32_t>(v)); }
int mul(int a, int b) { return w32(static_cast<i64>(a) * b); }

constexpr double kTwoPi = 6.283185307179586; // 0x20174028
constexpr float kRateF = 44100.0f;           // 0x20188134
constexpr double kMaxFeedback = 4091.904;    // 0x20188178 (0.999 * 4096)

// ---------------------------------------------------------------------------
// Parameter ranges (PRC_CheckParams 0x2012c3e0): a parameter outside its
// type's range is clamped into it, except one that is exactly 0.
struct Range {
    float lo, hi;
};
constexpr Range kFltRange[] = {{0, 2}, {10, 22050}, {0, 11025}, {0, 3}, {0, 10}};          // 0x201b1bc8
constexpr Range kDlyRange[] = {{0, 6},     {-1, 1000}, {0, 0.99f}, {0, 10},  {0, 2},     {10, 22050},
                               {100, 11025}, {0, 3},  {-1, 1000}, {-1, 1000}, {-1, 1000}}; // 0x201b1c10
// MDY's table claims 13 entries; the 13th reads the next table's bytes.
constexpr Range kMdyRange[] = {{0, 6},     {0, 1000}, {0, 0.99f},     {0, 1},   {0, 2},    {10, 22050}, {100, 11025},
                               {0, 3},     {0.01f, 200}, {0, 1},      {0.01f, 100}, {0, 1}, {0, 5.7397e-42f}}; // 0x201b1ca0
constexpr Range kDfrRange[] = {{0, 1}, {0, 4}, {0, 1}, {0, 10}};                            // 0x201b1f38
constexpr Range kRvaRange[] = {{0, 1000}, {0, 1000},   {1, 12},     {0, 1},       {0, 10}, {10, 22050},
                               {0, 1},    {0, 50},     {0, 10},     {-1000, 1000}, {-1000, 1000}, {-1000, 1000},
                               {-1, 1},   {-1, 1},     {-1, 1},     {0, 0.333f}};          // 0x201b1d88
constexpr Range kAmpRange[] = {{0, 1000}, {0, 1}, {0, 1}, {0, 1}, {0, 200}, {0, 1}, {0.01f, 100}, {0, 1}}; // 0x201b20d0
constexpr Range kCrsRange[] = {{0, 8}, {0, 1000}, {0, 1}, {0, 1}};                          // 0x201b2094

template <std::size_t N>
void check_params(ProcessorDef& def, const Range (&ranges)[N]) {
    for (std::size_t k = 0; k < N; ++k) {
        float& p = def.prm[k];
        if (p != 0.0f && (p > ranges[k].hi || p < ranges[k].lo)) {
            p = std::clamp(p, ranges[k].lo, ranges[k].hi);
        }
    }
}

// The ramps' step (POS_ONE_Init 0x20128eb0): 12.20 fixed point, the integer
// part kept within 12 bits.
int ramp_step(float step) {
    float s = step;
    if (const int i = ftol(step); i > 0xfff) {
        s = step - static_cast<float>(i) + 4095.0f;
    }
    return ftol(static_cast<double>(s) * 1048576.0);
}

// ---------------------------------------------------------------------------
// Filters: first-order stages in Q12 (FLT_Params 0x20122d90).
struct Stage {
    int a1 = 0, b0 = 0, b1 = 0;
    int w = 0; // Both history slots hold the same value.
    // IIRFilter_Update_Order1 (0x20127cc0).
    int next(int x) {
        if (w == 0 && x == 0) {
            return 0;
        }
        const int w0 = w32(static_cast<i64>(x) - (mul(a1, w) >> 12));
        const int y = w32(static_cast<i64>(mul(b1, w)) + mul(b0, w0)) >> 12;
        w = w0;
        return y;
    }
    // FLT_Alloc's gain: the numerator scaled (a float product, truncated).
    Stage scaled(float gain) const {
        Stage s = *this;
        s.b0 = ftol(static_cast<double>(static_cast<float>(b0)) * gain);
        s.b1 = ftol(static_cast<double>(static_cast<float>(b1)) * gain);
        s.w = 0;
        return s;
    }
};

// One stage of the bilinear transform at `cutoff` Hz: a low-pass, or a
// high-pass.
Stage design_stage(float cutoff, bool high) {
    const double k = std::tan(static_cast<double>(cutoff) * kTwoPi / 44100.0 / 2.0);
    const double alpha = (1.0 - k) / (k + 1.0);
    const double bb = high ? (alpha + 1.0) / 2.0 : (1.0 - alpha) / 2.0;
    Stage s;
    s.a1 = ftol(alpha * -4096.0);
    s.b0 = ftol(bb * 4096.0);
    s.b1 = high ? -s.b0 : s.b0;
    return s;
}

// FLT_Params: the stages in series. A band-pass (any qwidth above 0) is a
// high-pass at the cutoff, then low-passes at cutoff + qwidth; quality adds
// stages (LO one, MED two, HI three, VHI four; a band-pass at least two);
// the gain goes into the first stage only.
std::vector<Stage> design_filter(float ftype, float cutoff, float qwidth, float quality, float gain) {
    const bool band = qwidth > 0.0f;
    Stage high_stage;
    if (band) {
        ftype = 0.0f;
        high_stage = design_stage(cutoff, true);
        cutoff = qwidth + cutoff;
    }
    ftype = static_cast<float>(ftol(ftype));
    const Stage stage = design_stage(cutoff, ftype == 1.0f);
    int q = std::clamp(ftol(quality), 0, 3);
    if (band && q <= 1) {
        q = 1;
    }
    std::vector<Stage> stages{(band ? high_stage : stage).scaled(gain)};
    if (q >= 1) {
        stages.push_back(stage); // pf1
    }
    if (q >= 2) {
        stages.push_back(stage); // pf2
    }
    if (q >= 3) {
        stages.push_back(band ? high_stage : stage); // pf3
    }
    return stages;
}

int run_stages(std::vector<Stage>& stages, int x) {
    for (Stage& s : stages) {
        x = s.next(x);
    }
    return x;
}

class Filter final : public Processor { // FLT (create 0x201279f0, next 0x20127a20)
public:
    explicit Filter(std::vector<Stage> stages) : stages_(std::move(stages)) {}
    int next(int x) override { return run_stages(stages_, x); }

private:
    std::vector<Stage> stages_;
};

// ---------------------------------------------------------------------------
// Delay lines (dly_t; DLY_Alloc 0x201233f0, the per-type routines of
// DLY_GetNext 0x201280b0 and the crossfading read 0x20128f70).
enum DelayType { kPlain = 0, kAllpass = 1, kLowpass = 2, kDLinear = 3, kFLinear = 4, kLowpass4Tap = 5, kPlain4Tap = 6 };

struct Delay {
    int type = kPlain;
    int length = 0;          // D: the buffer holds D + 1.
    int tap = 0;             // D0: the read delay (the shortest of four taps).
    int target = 0;          // D1: a glide's (MDY).
    int fade = 0;            // xf: the crossfade toward it, 0..4096.
    int t1 = 0, t2 = 0, t3 = 0;
    int max = 0;             // Dmax.
    std::vector<int> buffer;
    int write = 0;           // Moves down through the buffer.
    int a = 0, b = 0;        // Feedback and gain, 4096 = 1.0.
    std::optional<Stage> filter;

    int read(int t) const {
        int p = write + t;
        if (p > length) {
            p -= length + 1;
        }
        if (p < 0) { // The original reads before its buffer; never with the shipped presets.
            p += length + 1;
        }
        return buffer[static_cast<std::size_t>(p)];
    }
    void put(int v) {
        buffer[static_cast<std::size_t>(write)] = v;
        if (--write < 0) {
            write = length;
        }
    }
    // DLY_ChangeTaps (0x201239a0): sorted, each held within the line.
    void change_taps(int a0, int a1, int a2, int a3) {
        for (int pass = 0; pass < 4; ++pass) {
            if (a0 > a1) std::swap(a0, a1);
            if (a1 > a2) std::swap(a1, a2);
            if (a2 > a3) std::swap(a2, a3);
        }
        tap = std::min(a0, max);
        t1 = std::min(a1, max);
        t2 = std::min(a2, max);
        t3 = std::min(a3, max);
    }
    int allpass(int x) {
        const int y = read(tap);
        const int v = w32(static_cast<i64>(mul(y, a) >> 12) + x);
        const int out = w32(static_cast<i64>(-mul(v, a) >> 12) + y);
        put(v);
        return mul(out, b) >> 12;
    }
    // The per-type step on `y`, what was read (crossfaded for MDY).
    int step(int x, int y) {
        switch (type) {
        case kAllpass: {
            const int v = w32(static_cast<i64>(mul(y, a) >> 12) + x);
            const int out = w32(static_cast<i64>(-mul(v, a) >> 12) + y);
            put(v);
            return mul(out, b) >> 12;
        }
        case kLowpass: {
            const int v = w32(static_cast<i64>(filter->next(y)) + x);
            put(v);
            return mul(v, b) >> 12;
        }
        case kDLinear:
            put(x);
            return y;
        case kFLinear: {
            const int r = filter->next(y);
            put(x);
            return mul(r, b) >> 12;
        }
        default: {
            const int v = w32(static_cast<i64>(mul(y, a) >> 12) + x);
            put(v);
            return mul(v, b) >> 12;
        }
        }
    }
    // The four-tap types, with the longest tap given (crossfaded for MDY).
    int step4(int x, int r3) {
        const int sum = w32(static_cast<i64>(read(t2)) + read(t1) + read(tap) + r3);
        const int v = type == kLowpass4Tap ? w32(static_cast<i64>(filter->next(r3)) + x)
                                           : w32(static_cast<i64>(mul(r3, a) >> 12) + x);
        put(v);
        return mul(w32(static_cast<i64>(sum) + x), b) >> 12;
    }
    int next(int x) {
        if (type == kLowpass4Tap || type == kPlain4Tap) {
            return step4(x, read(t3));
        }
        return step(x, read(tap));
    }
    int next_fading(int x) {
        if (type == kLowpass4Tap || type == kPlain4Tap) {
            const int r3 = read(t3);
            return step4(x, w32(static_cast<i64>(r3) + (mul(read(target) - r3, fade) >> 12)));
        }
        const int y0 = read(tap);
        return step(x, w32(static_cast<i64>(y0) + (mul(read(target) - y0, fade) >> 12)));
    }
};

// DLY_Alloc: `filter` is the first stage of a designed filter, its numerator
// scaled by the feedback for the filtered types; the gain is lowered for
// high feedback (except the linear types, whose gain is unity).
Delay make_delay(int length, int a, int b, int type, std::optional<Stage> filter) {
    Delay d;
    if (type == kLowpass4Tap || type == kPlain4Tap) {
        b = ftol(static_cast<double>(static_cast<float>(b)) * 0.25);
    }
    if ((type == kFLinear || type == kLowpass || type == kLowpass4Tap) && filter) {
        d.filter = filter->scaled(static_cast<float>(a) / 4096.0f);
    }
    length = std::max(length, 0);
    d.buffer.assign(static_cast<std::size_t>(length) + 1, 0);
    d.type = type;
    d.length = d.tap = d.target = d.max = length;
    d.a = std::min(a, 0xfff);
    d.b = b;
    if (type == kDLinear || type == kFLinear) {
        d.a = 0;
        d.b = 0x1000;
    } else {
        float f = static_cast<float>(a) / 4096.0f;
        f = static_cast<float>(f < 0.999 ? static_cast<double>(f) : 0.999);
        const int g = b != 0 ? b : 0x1000;
        const float r = static_cast<float>(1.0 / (1.0 - static_cast<double>(f)));
        const int t = ftol((1.0 / static_cast<double>(r)) * 4096.0);
        float s = static_cast<float>(t) * 4.0f;
        s = static_cast<float>(s > 4096.0f ? 4096.0 : (s < 1024.0 ? 1024.0 : static_cast<double>(s)));
        const float gf = static_cast<float>(g) / 4096.0f * s;
        d.b = ftol(gf);
    }
    if (type == kLowpass4Tap || type == kPlain4Tap) {
        d.change_taps(length, length, length, length);
    }
    return d;
}

// DLY_Params (0x20123760): prm 0 type, 1 delay ms, 2 feedback, 3 gain, 4..7
// the filter (type, cutoff, qwidth, quality: only its first stage is kept),
// 8..10 the four-tap types' other taps in ms.
std::optional<Delay> delay_params(const ProcessorDef& def) {
    const auto& p = def.prm;
    const int type = ftol(p[0]);
    const auto samples = [](float ms) { return ftol(static_cast<double>(std::fabs(ms)) * kRateF / 1000.0f); };
    const int length = samples(p[1]);
    const int a = ftol(static_cast<double>(p[2]) * 4096.0f);
    const int b = ftol(static_cast<double>(p[3]) * 4096.0f);
    std::optional<Delay> d;
    switch (type) {
    case kPlain:
    case kDLinear:
    case kPlain4Tap:
        d = make_delay(length, a, b, type, std::nullopt);
        break;
    case kAllpass:
    case kLowpass:
    case kFLinear:
    case kLowpass4Tap:
        d = make_delay(length, a, b, type, design_filter(p[4], p[5], p[6], p[7], 1.0f).front());
        break;
    default:
        return std::nullopt;
    }
    if (type == kLowpass4Tap || type == kPlain4Tap) {
        d->change_taps(length, samples(p[8]), samples(p[9]), samples(p[10]));
    }
    return d;
}

class DelayProcessor final : public Processor { // DLY (create 0x20128090)
public:
    explicit DelayProcessor(Delay d) : d_(std::move(d)) {}
    int next(int x) override { return d_.next(x); }

private:
    Delay d_;
};

// ---------------------------------------------------------------------------
// The modulated delay (mdy_t; MDY_GetNext 0x20128a50, MDY_Mod 0x20123fc0).
class ModDelay {
public:
    ModDelay(Delay d, float glide, float period, float depth, float mix, Random& random)
        : d_(std::move(d)), glide_(glide), period_(ftol(static_cast<double>(period) * kRateF)), countdown_(period_),
          depth_(depth), mix_(ftol(static_cast<double>(mix) * 4096.0f)), random_(&random) {}

    int next(int x) {
        int y;
        if (!changing_) {
            y = d_.next(x);
        } else {
            y = d_.next_fading(x); // With the last sample's crossfade.
            d_.fade = ramp_.next();
            if (ramp_.done) {
                d_.tap = d_.target;
                changing_ = false;
            }
        }
        if (period_ != 0 && countdown_-- == 0) {
            countdown_ = period_;
            const int max = d_.max;
            const float lo = static_cast<float>((1.0 - static_cast<double>(depth_)) * static_cast<float>(max));
            glide(std::min(random_->next(ftol(lo), max), max));
        }
        if (invert_) {
            y = -y;
        }
        if (mix_ == 0x1000) {
            return y;
        }
        if (mix_ == 0x800) {
            return w32(static_cast<i64>(y) + x) >> 1;
        }
        return w32(static_cast<i64>(mul(y - x, mix_) >> 12) + x);
    }
    // MDY_Mod: -1..1 maps to a delay from the longest to none; below -2, the
    // wet sound inverted (and 10 added).
    void mod(float v) {
        if (v < -2.0) {
            invert_ = true;
            v = static_cast<float>(v + 10.0);
        } else {
            invert_ = false;
        }
        const float f = static_cast<float>((static_cast<double>(v) + 1.0) / -2.0);
        const int max = d_.max;
        glide(std::min(w32(static_cast<i64>(ftol(static_cast<double>(static_cast<float>(max)) * f)) + max), max));
    }
    // MDY_ChangeVal (0x20123e60): glides to a new delay.
    void change(int length) { glide(std::min(length, d_.max)); }
    Delay& delay() { return d_; }

private:
    void glide(int length) {
        changing_ = true;
        ramp_.start(glide_, 0, 0x1000);
        d_.target = length;
        d_.fade = 0;
    }
    Delay d_;
    float glide_;
    int period_, countdown_;
    float depth_;
    int mix_;
    Random* random_;
    bool changing_ = false, invert_ = false;
    Ramp ramp_;
};

class ModDelayProcessor final : public Processor { // MDY (create 0x20129880)
public:
    explicit ModDelayProcessor(ModDelay m) : m_(std::move(m)) {}
    int next(int x) override { return m_.next(x); }
    void mod(float v) override { m_.mod(v); }

private:
    ModDelay m_;
};

// ---------------------------------------------------------------------------
// The diffusor: allpass delays in series (DFR_Params 0x201257b0).
class Diffusor final : public Processor {
public:
    explicit Diffusor(const ProcessorDef& def) {
        constexpr float kMs[] = {13, 19, 26, 21, 32, 36, 38, 16}; // 0x201b1eb8
        const auto& p = def.prm;
        const float gain = p[3] == 0.0f ? 1.0f : p[3];
        const int n = ftol(std::clamp(p[1], 1.0f, 8.0f));
        const int g = ftol(static_cast<double>(gain) * 4096.0f);
        for (int i = 0; i < n; ++i) {
            const int ms = ftol(static_cast<double>(p[0]) * kMs[i]);
            const int length = ms * 44100 / 1000;
            const float t = p[2] * 1.0f * 4096.0f;
            const int a = ftol(t > kMaxFeedback ? kMaxFeedback : static_cast<double>(t));
            delays_.push_back(make_delay(length, a, g, kAllpass, std::nullopt));
        }
    }
    int next(int x) override {
        for (Delay& d : delays_) {
            x = d.allpass(x);
        }
        return x;
    }

private:
    std::vector<Delay> delays_;
};

// ---------------------------------------------------------------------------
// The reverb: delays in parallel, summed, through a low-pass
// (RVA_Params 0x20125010, RVA_RoomDelays 0x20124b50, RVA_Alloc 0x20124480,
// RVA_GetNext 0x201298e0).
class Reverb final : public Processor {
public:
    Reverb(const ProcessorDef& def, Random& random) {
        const auto& p = def.prm;
        std::array<int, 12> delays{}, feedback{}, gains{};
        const float width = std::fabs(p[9]), depth = std::fabs(p[10]), height = std::fabs(p[11]);
        int n = ftol(std::clamp(p[2], 1.0f, 12.0f));
        if (ftol(width) == 0 && ftol(height) == 0 && ftol(depth) == 0) {
            const float fn = static_cast<float>(n);
            const float delta = (p[0] - p[1]) / fn;
            const int share = ftol(static_cast<double>(p[4]) * 4096.0f / fn);
            for (int i = 0; i < n; ++i) {
                const int ti = ftol(static_cast<double>(static_cast<float>(i)) * delta);
                delays[i] = ftol((static_cast<double>(static_cast<float>(ti)) + p[1]) * kRateF / 1000.0f);
                if (i == 0) {
                    const float f = p[3] * 4096.0f;
                    feedback[0] = ftol(f > kMaxFeedback ? kMaxFeedback : static_cast<double>(f));
                } else {
                    const float ratio = static_cast<float>(delays[i]) / static_cast<float>(delays[0]);
                    const float pw = static_cast<float>(std::pow(static_cast<double>(p[3]), static_cast<double>(ratio)));
                    feedback[i] = static_cast<double>(pw) * 4096.0f > kMaxFeedback
                                      ? ftol(kMaxFeedback)
                                      : ftol(static_cast<double>(pw) * 4096.0f);
                }
                gains[i] = share;
            }
        } else {
            n = n <= 3 ? 3 : n <= 6 ? 6 : n <= 9 ? 9 : 12;
            room_delays({width, depth, height}, {p[12], p[13], p[14]}, n, delays, feedback, gains, p[4], p[3]);
        }
        std::optional<Stage> lowpass;
        if (p[5] != 0.0f) {
            lowpass = design_filter(0.0f, p[5], 0.0f, 0.0f, 1.0f).front();
        }
        const int parallel = ftol(p[6]);
        const float taps = p[15];
        if (lowpass && parallel == 0) {
            out_ = {*lowpass, *lowpass}; // Two in series.
        }
        parallel_ = parallel != 0;
        std::vector<Delay> lines;
        for (int i = 0; i < n; ++i) {
            int type = lowpass && parallel ? (feedback[i] < 0 ? kFLinear : kLowpass) : (taps > 0.0f ? kPlain4Tap : kPlain);
            if (type == kLowpass && taps > 0.0f) {
                type = kLowpass4Tap;
            }
            const bool filtered = type == kLowpass || type == kFLinear || type == kLowpass4Tap;
            Delay d = make_delay(delays[i], std::abs(feedback[i]), gains[i], type,
                                 filtered ? lowpass : std::nullopt);
            if (type == kLowpass4Tap || type == kPlain4Tap) {
                const double len = delays[i];
                const auto tap = [&](double k, double floor) {
                    const double t = std::max(len * (1.0 - static_cast<double>(taps) * k), floor);
                    return ftol(static_cast<float>(t));
                };
                d.change_taps(tap(3.141592, 220.0), tap(1.697043, 308.0), tap(0.96325, 441.0), delays[i]);
            }
            lines.push_back(std::move(d));
        }
        if (p[7] > 0.0f) {
            const double seconds = static_cast<double>(p[7]) / 1000.0;
            for (Delay& d : lines) {
                const float dsec = static_cast<float>(d.length) / kRateF;
                float mdepth = static_cast<float>(seconds / dsec);
                mdepth = mdepth > 0.99 ? 0.99f : (mdepth < 0.01 ? 0.01f : mdepth);
                const float period = dsec * p[8];
                float glide = period / 2.0f;
                if (glide > 0.02) {
                    glide = 0.02f;
                }
                modulated_.emplace_back(std::move(d), glide, period, mdepth, 1.0f, random);
            }
        } else {
            lines_ = std::move(lines);
        }
    }
    int next(int x) override {
        i64 acc = 0;
        for (ModDelay& m : modulated_) {
            acc += m.next(x);
        }
        for (Delay& d : lines_) {
            acc += d.next(x);
        }
        int y = w32(acc);
        if (!parallel_ && !out_.empty()) {
            y = run_stages(out_, y);
        }
        return y;
    }

private:
    static void room_delays(std::array<float, 3> dims, std::array<float, 3> fbr, int n, std::array<int, 12>& delays,
                            std::array<int, 12>& feedback, std::array<int, 12>& gains, float gain, float fb) {
        const auto swap_if = [&](int i, int j) {
            if (dims[i] > dims[j]) {
                std::swap(dims[i], dims[j]);
                std::swap(fbr[i], fbr[j]);
            }
        };
        swap_if(2, 1);
        swap_if(1, 0);
        swap_if(2, 1);
        if (fbr[0] == 0.0f && fbr[1] == 0.0f && fbr[2] == 0.0f) {
            fbr[0] = fbr[1] = fbr[2] = fb;
            const int i0 = ftol(dims[0]), i1 = ftol(dims[1]), i2 = ftol(dims[2]);
            fbr[0] = static_cast<float>(std::pow(static_cast<double>(fb),
                                                 static_cast<double>(static_cast<float>(i0) / static_cast<float>(i2))));
            fbr[1] = static_cast<float>(std::pow(static_cast<double>(fbr[2]),
                                                 static_cast<double>(static_cast<float>(i1) / static_cast<float>(i2))));
        }
        const float sep = static_cast<float>((n / 3) * 7);
        const float d12 = dims[1] - dims[2];
        if (d12 <= sep) {
            dims[1] = sep - d12 + dims[1];
        }
        if (dims[0] - dims[1] <= sep) {
            dims[0] = sep - d12 + dims[0]; // The original's: d12, not the difference just tested.
        }
        const int share = ftol(static_cast<double>(gain) * 4096.0f / static_cast<float>(n));
        for (int i = 0; i < n; ++i) {
            const int k = i % 3;
            int length = ftol(dims[k]);
            const float af = std::fabs(fbr[k]);
            const bool predelay = fbr[k] < 0.0f && i < 3;
            if (fbr[k] < 0.0f && !predelay) {
                length = std::max(ftol(dims[k] / 4.0), 7);
            }
            float ofs = 0.0f;
            if (i >= 3) {
                const int q = i / 3;
                const double x = static_cast<double>(q * 7);
                const double y = static_cast<double>(static_cast<float>(length)) * 0.18 * q;
                ofs = static_cast<float>(std::max(x, y));
            }
            delays[i] = (ftol(ofs) + length) * 44100 / 1000;
            const float f = af * 4096.0f;
            feedback[i] = ftol(f > kMaxFeedback ? kMaxFeedback : static_cast<double>(f));
            if (predelay) {
                feedback[i] = -feedback[i];
            }
            gains[i] = share;
        }
    }
    std::vector<Delay> lines_;
    std::vector<ModDelay> modulated_;
    std::vector<Stage> out_;
    bool parallel_ = false;
};

// ---------------------------------------------------------------------------
// The amplifier: a clip toward a threshold, then a gain that can swing
// (AMP_Params 0x201276d0, AMP_GetNext 0x2012be20).
class Amplifier final : public Processor {
public:
    Amplifier(const ProcessorDef& def, Random& random) : random_(&random) {
        const auto& p = def.prm;
        float glide = 0, period = 0, depth = 0;
        if (p[4] > 0.0) {
            glide = static_cast<float>(p[6] / 1000.0);
            period = static_cast<float>(1.0 / (p[4] > 0.01 ? static_cast<double>(p[4]) : 0.01));
            depth = p[5];
        }
        gain_ = base_ = ftol(static_cast<double>(p[0]) * 4096.0f);
        distmix_ = ftol(static_cast<double>(p[2]) * 4096.0f);
        threshold_ = ftol(static_cast<double>(p[1]) * 32767.0);
        glide_ = glide;
        period_ = countdown_ = ftol(static_cast<double>(period) * kRateF);
        depth_ = ftol(static_cast<double>(depth) * 4096.0f);
        random_gain_ = p[7] > 0.0f;
    }
    int next(int x) override {
        int y = x;
        if (threshold_ < 0x1000 && distmix_ != 0) {
            const int c = x > threshold_ ? threshold_ : (x < -threshold_ ? -threshold_ : x);
            y = distmix_ < 0x1000 ? w32(static_cast<i64>(mul(c - x, distmix_) >> 12) + x) : c;
        }
        const int out = mul(gain_, y) >> 12;
        if (!changing_ && period_ == 0) {
            return out;
        }
        if (changing_) {
            gain_ = ramp_.next();
            if (ramp_.done) {
                changing_ = false;
            }
        }
        if (period_ != 0 && countdown_-- == 0) {
            countdown_ = period_;
            const int hi = base_;
            const int lo = hi - (mul(depth_, hi) >> 12);
            const int target = random_gain_ ? random_->next(std::min(lo, hi), std::max(lo, hi)) : (gain_ == lo ? hi : lo);
            changing_ = true;
            ramp_.start(glide_, gain_, target);
        }
        return out;
    }

private:
    Random* random_;
    int gain_ = 0, base_ = 0, distmix_ = 0, threshold_ = 0;
    float glide_ = 0;
    int period_ = 0, countdown_ = 0, depth_ = 0;
    bool random_gain_ = false, changing_ = false;
    Ramp ramp_;
};

// ---------------------------------------------------------------------------
// The chorus: a modulated delay steered by an LFO (CRS_Alloc 0x201273c0,
// LFO_Alloc 0x20125f60, LFO_FillWave 0x20125a40, CRS_GetNext 0x2012b7b0).
std::array<int, 513> lfo_wave(int type, Random& random) {
    std::array<int, 513> w{}; // w[512] stays 0.
    constexpr int n = 512;
    for (int i = 0; i < n; ++i) {
        const float fi = static_cast<float>(i);
        switch (type) {
        case 1: { // TRI
            const float x = static_cast<float>(i * 32766) / static_cast<float>(n);
            w[i] = i > n / 2 ? ftol(32766.0f - x) : ftol(x);
            break;
        }
        case 2: // SQR
            w[i] = i > n / 2 ? 0 : 0x3fff;
            break;
        case 3: // SAW
        case 7: // LIN_IN
            w[i] = ftol(static_cast<double>(fi) * 16383.0f / static_cast<float>(n));
            break;
        case 4: // RND
            w[i] = random.next(0, 0x3fff);
            break;
        case 5: // LOG_IN
            w[i] = ftol(static_cast<double>(static_cast<float>(std::pow(static_cast<double>(fi / n), 2.0))) * 16383.0f);
            break;
        case 6: // LOG_OUT
            w[i] = ftol(static_cast<double>(static_cast<float>(
                            std::pow(static_cast<double>(static_cast<float>(1.0 - fi / n)), 2.0))) *
                        16383.0f);
            break;
        case 8: // LIN_OUT
            w[i] = 0x3fff - ftol(static_cast<double>(fi) * 16383.0f / static_cast<float>(n));
            break;
        default: { // SIN
            const float x = static_cast<float>(static_cast<double>(fi) * 6.2831854820251465 / n + 4.71238911151886);
            const float s = static_cast<float>(std::sin(static_cast<double>(x)));
            const int v = ftol(static_cast<double>(s) * -16383.0f);
            w[i] = (0x3fff - v) / 2;
            break;
        }
        }
    }
    return w;
}

class Chorus final : public Processor {
public:
    Chorus(const ProcessorDef& def, Random& random)
        : mdy_(make_delay(ftol(static_cast<double>(def.prm[2]) * 4410.0f), 0, 1, kDLinear, std::nullopt), 0.005f, 0.0f,
               0.0f, def.prm[3], random),
          wave_(lfo_wave(std::min(ftol(def.prm[0]), 8), random)) {
        step_ = ramp_step(def.prm[1] / 86.1328125f);
    }
    int next(int x) override {
        const int out = mdy_.next(x);
        // The LFO (its index wraps over 513 entries).
        const int s = step_ + frac_;
        frac_ = s & 0xfffff;
        int idx = index_ + (s >> 20);
        if (idx > 512) {
            idx = idx - 512 - 1;
        }
        if (idx < 0) {
            idx = idx + 512 + 1;
        }
        index_ = idx;
        int v = wave_[static_cast<std::size_t>(idx)];
        if (v != previous_) {
            v = std::max(v, 0);
            const int max = mdy_.delay().max;
            mdy_.change(max - (mul(max, v) >> 14)); // A new glide each time it moves.
            previous_ = v;
        }
        return out;
    }

private:
    ModDelay mdy_;
    std::array<int, 513> wave_;
    int step_ = 0, frac_ = 0, index_ = 0, previous_ = 0;
};

class PassThrough final : public Processor {
public:
    int next(int x) override { return x; }
};

// COM_Parse: whitespace and // comments skipped, "..." one token, the break
// characters one token each.
class Tokens {
public:
    explicit Tokens(std::string_view text) : text_(text) {}
    std::string next() {
        for (;;) {
            while (at_ < text_.size() && static_cast<unsigned char>(text_[at_]) <= ' ') {
                ++at_;
            }
            if (at_ + 1 < text_.size() && text_[at_] == '/' && text_[at_ + 1] == '/') {
                while (at_ < text_.size() && text_[at_] != '\n') {
                    ++at_;
                }
                continue;
            }
            break;
        }
        if (at_ >= text_.size()) {
            return {};
        }
        const auto breaks = [](char c) { return c == '{' || c == '}' || c == '(' || c == ')' || c == '\''; };
        if (text_[at_] == '"') {
            const std::size_t end = text_.find('"', at_ + 1);
            std::string t(text_.substr(at_ + 1, end == std::string_view::npos ? std::string_view::npos : end - at_ - 1));
            at_ = end == std::string_view::npos ? text_.size() : end + 1;
            return t;
        }
        if (breaks(text_[at_])) {
            return std::string(1, text_[at_++]);
        }
        const std::size_t start = at_;
        while (at_ < text_.size() && static_cast<unsigned char>(text_[at_]) > ' ' && !breaks(text_[at_])) {
            ++at_;
        }
        return std::string(text_.substr(start, at_ - start));
    }

private:
    std::string_view text_;
    std::size_t at_ = 0;
};

// TokenValue (0x20131cc0): a number, or a name from the token table (first
// match, any case); 0 for an unknown name.
float token_value(const std::string& t) {
    if (t.empty()) {
        return 0.0f;
    }
    if (t[0] == '+' || t[0] == '-' || std::isdigit(static_cast<unsigned char>(t[0]))) {
        return static_cast<float>(std::atof(t.c_str()));
    }
    static constexpr std::pair<const char*, int> kTokens[] = {
        {"NULL", 0},    {"DLY", 1},      {"RVA", 2},       {"FLT", 3},          {"CRS", 4},        {"PTC", 5},
        {"ENV", 6},     {"LFO", 7},      {"EFO", 8},       {"MDY", 9},          {"DFR", 10},       {"AMP", 11},
        {"LP", 0},      {"HP", 1},       {"BP", 2},        {"LO", 0},           {"MED", 1},        {"HI", 2},
        {"VHI", 3},     {"PLAIN", 0},    {"ALLPASS", 1},   {"LOWPASS", 2},      {"DLINEAR", 3},    {"FLINEAR", 4},
        {"LOWPASS_4TAP", 5}, {"PLAIN_4TAP", 6}, {"SIN", 0}, {"TRI", 1},         {"SQR", 2},        {"SAW", 3},
        {"RND", 4},     {"LOG_IN", 5},   {"LOG_OUT", 6},   {"LIN_IN", 7},       {"LIN_OUT", 8},    {"LIN", 0},
        {"EXP", 1},     {"SIMPLE", 0},   {"LINEAR", 1},    {"PARALLEL2", 5},    {"PARALLEL4", 6},  {"PARALLEL5", 7},
        {"FEEDBACK", 8}, {"FEEDBACK3", 9}, {"FEEDBACK4", 10}, {"MOD1", 11},     {"MOD2", 12},      {"MOD3", 13},
    };
    for (const auto& [name, value] : kTokens) {
        if (std::equal(t.begin(), t.end(), name, name + std::char_traits<char>::length(name), [](char a, char b) {
                return std::toupper(static_cast<unsigned char>(a)) == std::toupper(static_cast<unsigned char>(b));
            })) {
            return static_cast<float>(value);
        }
    }
    return 0.0f;
}

} // namespace

int ftol(double x) {
    if (!std::isfinite(x) || x >= 9.2233720368547758e18 || x < -9.2233720368547758e18) {
        return 0;
    }
    return w32(static_cast<i64>(x));
}

int Random::next(int lo, int hi) {
    if (hi < lo) {
        return lo;
    }
    return std::uniform_int_distribution<int>(lo, hi)(rng_);
}

std::vector<PresetDef> parse_presets(std::string_view text) {
    // CountPresets (0x20131c40): the groups at the top level.
    int count = 0;
    {
        Tokens t(text);
        bool in_preset = false, closed = false;
        for (std::string s = t.next(); !s.empty(); s = t.next()) {
            if (s == "{") {
                if (!in_preset) {
                    closed = true;
                    ++count;
                    in_preset = true;
                } else {
                    closed = false;
                }
            } else if (s == "}" && in_preset) {
                if (!closed) {
                    closed = true;
                } else {
                    in_preset = false;
                }
            }
        }
    }
    std::vector<PresetDef> presets(static_cast<std::size_t>(count));
    Tokens t(text);
    for (int i = 0; i < count; ++i) {
        std::string s;
        do {
            s = t.next();
        } while (!s.empty() && s != "{");
        const int number = std::atoi(t.next().c_str());
        PresetDef def;
        def.used = true;
        def.type = ftol(token_value(t.next()));
        def.mix_min = static_cast<float>(std::atof(t.next().c_str()));
        def.mix_max = static_cast<float>(std::atof(t.next().c_str()));
        def.duration = static_cast<float>(std::atof(t.next().c_str()));
        def.fade = static_cast<float>(std::atof(t.next().c_str()));
        def.db_min = static_cast<float>(std::atof(t.next().c_str()));
        def.db_mixdrop = static_cast<float>(std::atof(t.next().c_str()));
        for (;;) {
            s = t.next();
            if (!s.empty() && s != "{") {
                if (s == "}") {
                    break;
                }
                continue;
            }
            ProcessorDef p;
            p.type = ftol(token_value(t.next()));
            for (int k = 0;; ++k) {
                s = t.next();
                if (s.empty() || s == "}") {
                    break;
                }
                if (k < 16) {
                    p.prm[static_cast<std::size_t>(k)] = token_value(s);
                }
            }
            if (def.processors.size() < 5) {
                def.processors.push_back(p);
            }
            if (s.empty()) {
                break;
            }
        }
        if (def.processors.size() == 1) {
            def.type = 0; // One processor: SIMPLE.
        }
        if (number >= 0 && number < count) {
            presets[static_cast<std::size_t>(number)] = std::move(def);
        }
    }
    return presets;
}

std::unique_ptr<Processor> make_processor(ProcessorDef def, Random& random) {
    switch (def.type) {
    case kFlt:
        check_params(def, kFltRange);
        return std::make_unique<Filter>(design_filter(def.prm[0], def.prm[1], def.prm[2], def.prm[3], def.prm[4]));
    case kDly:
        check_params(def, kDlyRange);
        if (auto d = delay_params(def)) {
            return std::make_unique<DelayProcessor>(std::move(*d));
        }
        break;
    case kMdy: {
        check_params(def, kMdyRange);
        const float glide = static_cast<float>(static_cast<double>(def.prm[10]) / 1000.0);
        const float period = static_cast<float>(1.0 / static_cast<double>(def.prm[8]));
        if (auto d = delay_params(def)) {
            return std::make_unique<ModDelayProcessor>(
                ModDelay(std::move(*d), glide, period, def.prm[9], def.prm[11], random));
        }
        break;
    }
    case kDfr:
        check_params(def, kDfrRange);
        return std::make_unique<Diffusor>(def);
    case kRva:
        check_params(def, kRvaRange);
        return std::make_unique<Reverb>(def, random);
    case kAmp:
        check_params(def, kAmpRange);
        return std::make_unique<Amplifier>(def, random);
    case kCrs:
        check_params(def, kCrsRange);
        return std::make_unique<Chorus>(def, random);
    default:
        break;
    }
    return std::make_unique<PassThrough>();
}

Preset::Preset(const PresetDef& def, Random& random) : def_(def), type_(def.type) {
    for (const ProcessorDef& p : def.processors) {
        processors_.push_back(make_processor(p, random));
    }
    if (def.duration > 0.0f) {
        remaining_ = ftol(static_cast<double>(def.duration) * kRateF);
    }
}

int Preset::run(int k, int x) {
    return k < static_cast<int>(processors_.size()) ? processors_[static_cast<std::size_t>(k)]->next(x) : x;
}

void Preset::mod(int processor, float value) {
    if (processor >= 0 && processor < static_cast<int>(processors_.size())) {
        processors_[static_cast<std::size_t>(processor)]->mod(value);
    }
}

void Preset::count_down(int samples) {
    if (def_.duration > 0.0f && remaining_ > 0) {
        remaining_ -= samples;
    }
}

int Preset::next(int x) {
    auto& w = w_;
    const auto mod_by = [&](int k, int v) { mod(k, static_cast<float>(v) / 4096.0f); };
    switch (type_) {
    case 0: // SIMPLE
        return run(0, x);
    case 1: { // LINEAR: in series
        const int n = static_cast<int>(processors_.size());
        const int stages = n <= 1 ? 1 : std::min(n, 5);
        for (int k = 0; k < stages; ++k) {
            x = run(k, x);
        }
        return x;
    }
    default:
        break;
    }
    w[0] = x;
    switch (type_) {
    case 6: // PARALLEL4: (P0 -> P1) + (P2 -> P3), a sample late each stage
        w[5] = w32(static_cast<i64>(w[2]) + w[4]);
        w[2] = run(1, w[1]);
        w[4] = run(3, w[3]);
        w[1] = run(0, w[0]);
        w[3] = run(2, w[0]);
        return w[5];
    case 7: // PARALLEL5: as 6, the sum through P4
        w[5] = w32(static_cast<i64>(w[2]) + w[4]);
        w[2] = run(1, w[1]);
        w[4] = run(3, w[3]);
        w[1] = run(0, w[0]);
        w[3] = run(2, w[0]);
        return run(4, w[5]);
    case 8: // FEEDBACK
        w[2] = w32(static_cast<i64>(w[1]) + w[6]);
        w[6] = run(4, w[5]);
        w[5] = run(3, w[4]);
        w[4] = run(2, w[3]);
        w[3] = run(1, w[2]);
        w[1] = run(0, w[0]);
        return w[4];
    case 9: // FEEDBACK3
        w[1] = w32(static_cast<i64>(w[4]) + x);
        w[4] = run(2, w[3]);
        w[3] = run(1, w[2]);
        w[2] = run(0, w[1]);
        return w[2];
    case 10: // FEEDBACK4: P3 runs, but P0's result comes out (as the original)
        w[1] = w32(static_cast<i64>(w[4]) + x);
        w[5] = run(3, w[2]);
        w[4] = run(2, w[3]);
        w[3] = run(1, w[2]);
        w[2] = run(0, w[1]);
        return w[2];
    case 11: // MOD1
        w[4] = run(3, w[3]);
        w[3] = run(2, w[1]);
        mod_by(2, w[2]);
        w[2] = run(0, w[0]);
        w[1] = run(1, w[0]);
        return w[4];
    case 12: // MOD2
        mod_by(1, w[1]);
        w[1] = run(0, w[0]);
        w[2] = run(1, w[0]);
        return w[2];
    case 13: // MOD3: P2 runs unheard (as the original)
        w[3] = run(2, w[2]);
        mod_by(1, w[1]);
        w[1] = run(0, w[0]);
        w[2] = run(1, w[0]);
        return w[2];
    default: // PARALLEL2 and the rest: P0 + P1, a sample late
        w[3] = w32(static_cast<i64>(w[1]) + w[2]);
        w[1] = run(0, x);
        w[2] = run(1, x);
        return w[3];
    }
}

void Ramp::start(float seconds, int from, int to, bool slewed) {
    const int d = to - from;
    const int ad = std::abs(ftol(static_cast<float>(d)));
    const int n = ftol(static_cast<double>(seconds) * kRateF);
    const float rate = static_cast<float>(ad) / static_cast<float>(n);
    step = ramp_step(rate);
    frac = 0;
    pos = 0;
    end = std::abs(d);
    pos_done = false;
    done = false;
    value = from;
    init = from;
    target = to;
    sign = d >= 0 ? 1 : -1;
    slew = slewed;
}

int Ramp::next() {
    if (done) {
        return value;
    }
    int at = pos;
    if (!pos_done) {
        const int acc = w32(static_cast<i64>(step) + frac);
        pos = at + (acc >> 20);
        frac = acc & 0xfffff;
        if (step != 0 && pos >= 0 && pos < end) {
            at = pos;
        } else {
            pos_done = true;
        }
    }
    if (pos_done) {
        done = true;
    }
    const int v = sign > 0 ? init + at : init - at;
    if (slew) {
        if (std::abs(v - value) >= 1) {
            value += sign;
        }
        return value;
    }
    value = v;
    return v;
}

Slot::Slot(const std::vector<PresetDef>& presets, int preset, float crossfade_ms, int channels, Random& random)
    : presets_(&presets), random_(&random), channels_(std::clamp(channels, 1, 2)), preset_(preset) {
    for (int c = 0; c < channels_; ++c) {
        current_.push_back(make(preset));
    }
    crossfade_ = crossfade_default_ = static_cast<float>(crossfade_ms / 1000.0);
}

std::unique_ptr<Preset> Slot::make(int preset) const {
    if (preset >= static_cast<int>(presets_->size()) || preset < 0) {
        preset = 0;
    }
    static const PresetDef kEmpty;
    return std::make_unique<Preset>(presets_->empty() ? kEmpty : (*presets_)[static_cast<std::size_t>(preset)],
                                    *random_);
}

void Slot::set_preset(int preset) {
    if (preset >= static_cast<int>(presets_->size()) || preset < 0 || preset == preset_) {
        return;
    }
    previous_.clear(); // An unfinished crossfade is dropped.
    previous_ = std::move(current_);
    current_.clear();
    for (int c = 0; c < channels_; ++c) {
        current_.push_back(make(preset));
    }
    previous_preset_ = preset_;
    preset_ = preset;
    oneshot_return_ = 0;
    if (current_[0]->def().duration > 0.0f && !(previous_[0]->def().duration > 0.0f)) {
        oneshot_return_ = previous_preset_;
    }
    // The crossfade is the outgoing preset's fade (squared when negative).
    const float fade = previous_[0]->def().fade;
    if (std::fabs(static_cast<double>(fade)) > 0.0) {
        crossfade_ = static_cast<float>(std::fabs(static_cast<double>(fade)));
        squared_ = fade < 0.0f;
    } else {
        crossfade_ = crossfade_default_;
        squared_ = false;
    }
    ramp_.start(crossfade_, 0, 4096);
}

void Slot::change_value(int channel, int processor, float value) {
    if (channel >= 0 && channel < static_cast<int>(current_.size())) {
        current_[static_cast<std::size_t>(channel)]->mod(processor, value);
    }
}

void Slot::process(int* pairs, int count) {
    if ((preset_ == 0 && previous_preset_ == 0) || count < 0) {
        return;
    }
    bool fading = !ramp_.done;
    if (!fading && previous_preset_ != 0) {
        previous_.clear();
        previous_preset_ = 0;
    }
    if (preset_ == 0 && previous_preset_ == 0) {
        return;
    }
    current_[0]->count_down(count);
    const auto lerp = [&](int now, int before, int r) {
        int t = mul(now - before, r) >> 12;
        if (squared_) {
            t = mul(t, r) >> 12;
        }
        return w32(static_cast<i64>(t) + before);
    };
    if (channels_ == 1) {
        // A mono preset: the two sides' mean through it, onto both.
        for (int i = 0; i < count; ++i) {
            int& l = pairs[2 * i];
            int& r = pairs[2 * i + 1];
            const int x = w32(static_cast<i64>(l) + r) >> 1;
            if (!fading) {
                l = r = current_[0]->next(x);
            } else if (preset_ != 0 && previous_preset_ != 0) {
                const int now = current_[0]->next(x);
                const int before = previous_[0]->next(x);
                l = r = lerp(now, before, ramp_.next());
            } else {
                // One side is preset 0: that side is the sound as it came.
                int nl = l, nr = r, pl = l, pr = r;
                if (preset_ != 0) {
                    nl = nr = current_[0]->next(x);
                }
                if (previous_preset_ != 0) {
                    pl = pr = previous_[0]->next(x);
                }
                const int k = ramp_.next();
                l = lerp(nl, pl, k);
                r = lerp(nr, pr, k);
            }
        }
        return;
    }
    for (int i = 0; i < count; ++i) {
        int& l = pairs[2 * i];
        int& r = pairs[2 * i + 1];
        if (!fading) {
            const int nl = current_[0]->next(l);
            const int nr = current_[1]->next(r);
            l = nl;
            r = nr;
        } else {
            const int nl = current_[0]->next(l);
            const int nr = current_[1]->next(r);
            const int pl = previous_[0]->next(l);
            const int pr = previous_[1]->next(r);
            const int k = ramp_.next();
            l = lerp(nl, pl, k);
            r = lerp(nr, pr, k);
        }
    }
}

} // namespace openbl::audio::dsp
