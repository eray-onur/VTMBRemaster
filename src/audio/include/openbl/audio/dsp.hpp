#pragma once

// The sound effects of engine.dll's DSP (docs/AUDIO.md#room-effects): the
// processors of scripts/dsp_presets.txt, the presets that chain them, and the
// slots (dsp_room, dsp_water, dsp_player, dsp_spatial...) that run a preset
// over the mix and crossfade when it changes. Ported from engine.dll
// (2003-era Source snd_dsp): samples are integers of the 16-bit range, the
// arithmetic is the original's fixed point (4096 = 1.0, arithmetic shifts,
// truncating conversions), and the sample rate is its hard-coded 44100.

#include <array>
#include <cstdint>
#include <memory>
#include <random>
#include <string_view>
#include <vector>

namespace openbl::audio::dsp {

// The rate every processor is written for (engine.dll's 44100.0f, 0x20188134).
inline constexpr int kRate = 44100;

// engine.dll's _ftol (0x20163efc): truncation toward zero, keeping the low 32
// bits of the 64-bit result; infinities and NaN give 0.
int ftol(double x);

// Processor types (the token table at 0x201b23a0).
enum ProcessorType { kNull = 0, kDly = 1, kRva = 2, kFlt = 3, kCrs = 4, kPtc = 5, kEnv = 6, kLfo = 7, kEfo = 8,
                     kMdy = 9, kDfr = 10, kAmp = 11 };

struct ProcessorDef {
    int type = kNull;
    std::array<float, 16> prm{}; // Omitted parameters are 0.
};

// One preset of dsp_presets.txt: `{ number algorithm mix_min mix_max duration
// fade db_min db_mixdrop {PRC p...} ... }` (the loader, 0x20131dd0).
struct PresetDef {
    bool used = false;
    int type = 0; // Algorithm: SIMPLE 0, LINEAR 1 (series), PARALLEL2 5 ... MOD3 13.
    float mix_min = 0, mix_max = 0, db_min = 0, db_mixdrop = 0;
    float duration = 0; // Seconds; above 0 a one-shot.
    float fade = 0;     // The crossfade used when leaving it; negative: squared.
    std::vector<ProcessorDef> processors;
};

// dsp_presets.txt, indexed by preset number (gaps unused).
std::vector<PresetDef> parse_presets(std::string_view text);

// vstdlib's RandomInt(lo, hi), inclusive (its stream is not reproducible: OpenBL's own).
class Random {
public:
    int next(int lo, int hi);

private:
    std::mt19937 rng_{0x5eed};
};

class Processor {
public:
    virtual ~Processor() = default;
    virtual int next(int x) = 0;
    virtual void mod(float) {}
};

// A processor as its type's create routine builds it from `def` (parameters
// clamped first, as PRC_CheckParams does); the types not ported (PTC, ENV,
// LFO, EFO) and the null one pass the sound through.
std::unique_ptr<Processor> make_processor(ProcessorDef def, Random& random);

// A live preset: its processors and its algorithm (PSET_GetNext, 0x2012f740).
class Preset {
public:
    Preset(const PresetDef& def, Random& random);
    int next(int x);
    void mod(int processor, float value);
    const PresetDef& def() const { return def_; }
    int type() const { return type_; }
    // The one-shot clock, in samples (PSET_UpdateDuration and HasExpired).
    void count_down(int samples);
    bool expired() const { return def_.duration > 0.0f && remaining_ <= 0; }

private:
    int run(int k, int x);
    PresetDef def_;
    int type_ = 0;
    std::vector<std::unique_ptr<Processor>> processors_;
    std::array<int, 8> w_{};
    int remaining_ = 0;
};

// The ramps the crossfades and glides step along (rmp_t: 12.20 fixed point).
struct Ramp {
    int init = 0, target = 0, sign = 1, value = 0;
    bool done = true, slew = false;
    int step = 0, frac = 0, pos = 0, end = 0;
    bool pos_done = false;
    // RMP_Init (0x20123a30): from `init` to `target` over `seconds`.
    void start(float seconds, int init, int target, bool slew = false);
    // RMP_GetNext (0x201297e0).
    int next();
};

// A slot (dsp_t): one preset instance per channel, crossfading from the last
// preset when it changes (DSP_SetPreset 0x2012d0c0, DSP_Process 0x2012f310).
class Slot {
public:
    // `channels`: 1 (a mono preset over both sides) or 2 (left and right
    // their own); `crossfade_ms`: the default crossfade.
    Slot(const std::vector<PresetDef>& presets, int preset, float crossfade_ms, int channels, Random& random);
    void set_preset(int preset);
    int preset() const { return preset_; }
    bool crossfading() const { return !ramp_.done; }
    // A one-shot that has run out (and the preset to go back to).
    bool expired() const { return !current_.empty() && current_[0]->expired(); }
    int oneshot_return() const { return oneshot_return_; }
    // DSP_ChangePresetValue: modulates processor `processor` of channel `channel`.
    void change_value(int channel, int processor, float value);
    // Processes `count` stereo pairs in place.
    void process(int* pairs, int count);

private:
    std::unique_ptr<Preset> make(int preset) const;
    const std::vector<PresetDef>* presets_;
    Random* random_;
    int channels_;
    std::vector<std::unique_ptr<Preset>> current_, previous_;
    int preset_ = 0, previous_preset_ = 0;
    float crossfade_ = 0, crossfade_default_ = 0;
    bool squared_ = false;
    int oneshot_return_ = 0;
    Ramp ramp_;
};

} // namespace openbl::audio::dsp
