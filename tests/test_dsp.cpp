#include "openbl/audio/dsp.hpp"
#include "openbl/audio/resampler.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/game/sound_player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using namespace openbl;
using namespace openbl::audio;

namespace {

std::vector<dsp::PresetDef> shipped_presets() {
    const auto dir = test::game_dir();
    if (!dir) {
        return {};
    }
    const vfs::GameFileSystem fs(*dir);
    const auto data = fs.read("scripts/dsp_presets.txt");
    return data ? dsp::parse_presets(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()))
                : std::vector<dsp::PresetDef>{};
}

dsp::ProcessorDef processor(int type, std::vector<float> prm) {
    dsp::ProcessorDef def;
    def.type = type;
    for (std::size_t k = 0; k < prm.size() && k < def.prm.size(); ++k) {
        def.prm[k] = prm[k];
    }
    return def;
}

} // namespace

TEST_CASE("DSP: engine.dll's truncating _ftol") {
    CHECK(dsp::ftol(2.9) == 2);
    CHECK(dsp::ftol(-2.9) == -2);
    CHECK(dsp::ftol(std::numeric_limits<double>::infinity()) == 0); // Infinities and NaN give 0.
    CHECK(dsp::ftol(4294967296.0 + 5.0) == 5); // The low 32 bits.
}

TEST_CASE("DSP: filters are first-order Q12 stages, quality adding stages (FLT_Params)") {
    dsp::Random random;
    // LP 3000 MED 0.9: LP3000 {a1 -2635, b 656} then LP3000 {b 730}. An
    // impulse of 10000: (656*10000)>>12 = 1601, then (730*1601)>>12 = 285.
    auto lp = dsp::make_processor(processor(dsp::kFlt, {0, 3000, 0, 1, 0.9f}), random);
    CHECK(lp->next(10000) == 285);
    // Band-pass 1000..5000 HI 0.65: a high-pass first {b0 2484, b1 -2484},
    // then two low-passes at 5000 {b 1110}: 2484*10000>>12 = 6064, then
    // 1110*6064>>12 = 1643, then 1110*1643>>12 = 445.
    auto bp = dsp::make_processor(processor(dsp::kFlt, {2, 1000, 4000, 2, 0.65f}), random);
    CHECK(bp->next(10000) == 445);
}

TEST_CASE("DSP: the diffusor's allpass delays (preset 14's DFR 1.0 3 0.15)") {
    dsp::Random random;
    // Three allpasses of 573, 837 and 1146 samples, feedback 614: the first
    // sample of an impulse comes straight through each, scaled by -614/4096.
    auto dfr = dsp::make_processor(processor(dsp::kDfr, {1.0f, 3, 0.15f}), random);
    CHECK(dfr->next(10000) == -34); // -1500, then 224, then -34.
    // Then nothing until the first delay comes round, 573 samples on.
    bool quiet = true;
    for (int i = 1; i < 573; ++i) {
        quiet = quiet && dfr->next(0) == 0;
    }
    CHECK(quiet);
    CHECK(dfr->next(0) == 219); // 9775 out of the first, -1466, then 219.
}

TEST_CASE("DSP: dsp_presets.txt as the loader reads it") {
    const auto presets = shipped_presets();
    if (presets.empty()) {
        return;
    }
    REQUIRE(presets.size() == 141);
    // 40, the spatial delay: one processor (so SIMPLE), MDY with LINEAR read
    // as the token 1 (ALLPASS), 100 ms, no modulation, a 50 ms glide.
    const dsp::PresetDef& spatial = presets[40];
    CHECK(spatial.type == 0);
    REQUIRE(spatial.processors.size() == 1);
    CHECK(spatial.processors[0].type == dsp::kMdy);
    CHECK(spatial.processors[0].prm[0] == 1.0f);
    CHECK(spatial.processors[0].prm[1] == 100.0f);
    CHECK(spatial.processors[0].prm[10] == 50.0f);
    // 14, under water: DFR, AMP, RVA in series.
    const dsp::PresetDef& water = presets[14];
    CHECK(water.type == 1);
    REQUIRE(water.processors.size() == 3);
    CHECK(water.processors[0].type == dsp::kDfr);
    CHECK(water.processors[1].type == dsp::kAmp);
    CHECK(water.processors[2].type == dsp::kRva);
    CHECK(water.processors[2].prm[5] == 1800.0f);
    // 140, the frenzy: a chorus and a low-pass; the header's 70 and 0.75 are
    // db_min and db_mixdrop (the loader stores the 3rd and 4th numbers as the
    // duration and fade, 0 here: no one-shot, the slot's own crossfade).
    const dsp::PresetDef& frenzy = presets[140];
    CHECK(frenzy.type == 1);
    REQUIRE(frenzy.processors.size() == 2);
    CHECK(frenzy.processors[0].type == dsp::kCrs);
    CHECK(frenzy.processors[1].type == dsp::kFlt);
    CHECK(frenzy.duration == 0.0f);
    CHECK(frenzy.fade == 0.0f);
    CHECK(frenzy.db_min == 70.0f);
    CHECK(frenzy.db_mixdrop == 0.75f);
}

TEST_CASE("DSP: dsp_spatial's preset 40 delays each side, the spatial pass setting how far") {
    const auto presets = shipped_presets();
    if (presets.empty()) {
        return;
    }
    dsp::Random random;
    dsp::Slot spatial(presets, 40, 300.0f, 2, random);
    // As it starts: 100 ms (4410 samples) on both sides.
    std::vector<int> pairs(2 * 5000, 0);
    pairs[0] = 1000;
    pairs[1] = 2000;
    spatial.process(pairs.data(), 5000);
    for (int i = 0; i < 5000; ++i) {
        CHECK(pairs[2 * i] == (i == 4410 ? 1000 : 0));
        CHECK(pairs[2 * i + 1] == (i == 4410 ? 2000 : 0));
    }
    // 300 units on the left: 1 - 300/600 = 0.5, a delay of 4410 + ftol(4410 *
    // -0.75) = 1103 samples once the 50 ms glide is over.
    spatial.change_value(0, 0, 0.5f);
    std::vector<int> quiet(2 * 8820, 0);
    spatial.process(quiet.data(), 8820);
    std::fill(pairs.begin(), pairs.end(), 0);
    pairs[0] = 1000;
    spatial.process(pairs.data(), 5000);
    CHECK(pairs[2 * 1103] == 1000);
    CHECK(pairs[2 * 1102] == 0);
}

TEST_CASE("DSP: a slot crossfades into a new preset and back") {
    const auto presets = shipped_presets();
    if (presets.empty()) {
        return;
    }
    dsp::Random random;
    // dsp_player: 0 to the frenzy's 140 and back, each over the slot's
    // 100 ms (neither preset has a fade of its own).
    dsp::Slot player(presets, 0, 100.0f, 1, random);
    std::vector<int> pairs(2 * 441, 0);
    player.process(pairs.data(), 441); // Preset 0: nothing to do.
    player.set_preset(140);
    CHECK(player.crossfading());
    std::vector<int> block(2 * 4410, 0);
    player.process(block.data(), 4410); // The 100 ms crossfade.
    player.process(block.data(), 10);
    CHECK_FALSE(player.crossfading());
    CHECK(player.oneshot_return() == 0);
    player.set_preset(0);
    player.process(block.data(), 4000);
    CHECK(player.crossfading());
    player.process(block.data(), 420);
    CHECK_FALSE(player.crossfading());
}

TEST_CASE("DSP: the spatial pass in the open: both sides at 600, the right pushed to 900") {
    formats::BspFile bsp; // Nothing to hit: every trace runs its 1200 units.
    sim::World world(bsp);
    game::SpatialPass pass;
    game::Listener listener;
    std::vector<game::SpatialPass::Change> changes;
    for (int i = 0; i < 6; ++i) {
        changes = pass.update(world, listener, 1.0 + i * 0.01);
    }
    REQUIRE(changes.size() == 2);
    CHECK(changes[0].channel == 0);
    CHECK(changes[0].value == doctest::Approx(0.0f)); // 1 - 600/600: 50 ms.
    CHECK(changes[1].channel == 1);
    CHECK(changes[1].value == doctest::Approx(-0.5f)); // 1 - 900/600: 75 ms.
    // Nothing more for a quarter of a second, and then nothing new.
    CHECK(pass.update(world, listener, 1.1).empty());
    for (int i = 0; i < 6; ++i) {
        CHECK(pass.update(world, listener, 1.5 + i * 0.01).empty());
    }
}

TEST_CASE("DSP: the spatial pass's world-only traces pass through a static prop") {
    // engine.dll's TraceRay leaves the static props out of a world-only trace
    // (0x2006a8b9): a box prop 60 units to the listener's right is no wall,
    // and both sides hear the open (the right pushed to 900 as above).
    formats::BspFile bsp;
    sim::World world(bsp);
    const std::vector<formats::Vec3> points{{-200, -100, -100}, {200, -100, -100}, {200, -60, -100},
                                            {-200, -60, -100},  {-200, -100, 100}, {200, -100, 100},
                                            {200, -60, 100},    {-200, -60, 100}};
    const std::vector<std::array<std::uint32_t, 3>> triangles{{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7},
                                                              {0, 1, 5}, {0, 5, 4}, {1, 2, 6}, {1, 6, 5},
                                                              {2, 3, 7}, {2, 7, 6}, {3, 0, 4}, {3, 4, 7}};
    // The world owns its collision (not a const object): a prop added here
    // as the map's static props are.
    auto& collision = const_cast<sim::Collision&>(world.collision());
    collision.add_hull(points, triangles);
    REQUIRE(collision.hull_count() == 1);
    // A trace that meets the props stops at it: the prop is there.
    CHECK(collision.trace(0, {0, 0, 0}, {0, -1200, 0}, {0, 0, 0}, {0, 0, 0}, 0x4091).fraction < 0.1f);
    game::SpatialPass pass;
    game::Listener listener; // At the origin, its right -y.
    std::vector<game::SpatialPass::Change> changes;
    for (int i = 0; i < 6; ++i) {
        changes = pass.update(world, listener, 1.0 + i * 0.01);
    }
    REQUIRE(changes.size() == 2);
    CHECK(changes[0].value == doctest::Approx(0.0f));
    CHECK(changes[1].value == doctest::Approx(-0.5f));
}

TEST_CASE("DSP: a sound's share of the room bus, as SND_GetDspMix gives it") {
    // A 75 dB sound keeps the range; one of 70 dB or less, or heard
    // everywhere (level 0), has both ends times the mixdrop.
    const RoomRange loud = room_range(0.8f, 0.9f, 70.0f, 0.75f, 75);
    CHECK(loud.min == doctest::Approx(0.8f));
    CHECK(loud.max == doctest::Approx(0.9f));
    const RoomRange quiet = room_range(0.8f, 0.9f, 70.0f, 0.75f, 70);
    CHECK(quiet.min == doctest::Approx(0.6f));
    CHECK(quiet.max == doctest::Approx(0.675f));
    CHECK(room_range(0.8f, 0.9f, 70.0f, 0.75f, 0).max == doctest::Approx(0.675f));
    // Along the range by distance, 0 to 1440 units, held there.
    CHECK(room_share(loud, 0.0f) == doctest::Approx(0.8f));
    CHECK(room_share(loud, 720.0f) == doctest::Approx(0.85f));
    CHECK(room_share(loud, 5000.0f) == doctest::Approx(0.9f));

    // A world's sound: latched the first time it is placed, kept after the
    // room (the cvars) changes; a dry one has none and latches nothing.
    formats::BspFile bsp;
    sim::World world(bsp);
    sim::Sound sound;
    sound.origin = {720, 0, 0};
    sound.soundlevel = 75;
    const game::Listener listener;
    std::optional<RoomRange> latched;
    Mixer::RoomMix duct; // Preset 108's: 0.8 0.9, 70 dB, 0.75.
    duct.min = 0.8f;
    duct.max = 0.9f;
    duct.db_min = 70.0f;
    duct.mixdrop = 0.75f;
    CHECK(game::room_share(world, sound, listener, latched, duct) == doctest::Approx(0.85f));
    REQUIRE(latched);
    const Mixer::RoomMix defaults; // The cvars' own: 0.6 0.99.
    CHECK(game::room_share(world, sound, listener, latched, defaults) == doctest::Approx(0.85f));
    sound.dry = true;
    std::optional<RoomRange> none;
    CHECK(game::room_share(world, sound, listener, none, duct) == 0.0f);
    CHECK_FALSE(none);
}

TEST_CASE("DSP: every room the maps' trigger_environmental_audio name is a preset") {
    const auto presets = shipped_presets();
    if (presets.empty()) {
        return;
    }
    // The room types of the 252 shipped triggers (20 maps).
    for (const int room : {0, 3, 5, 6, 7, 8, 9, 10, 13, 15, 16, 17, 18, 19, 22, 23, 24, 25, 104, 107, 108, 109, 110,
                           113, 123}) {
        CAPTURE(room);
        REQUIRE(room < static_cast<int>(presets.size()));
        CHECK(presets[static_cast<std::size_t>(room)].used);
        if (room != 0) {
            CHECK_FALSE(presets[static_cast<std::size_t>(room)].processors.empty());
        }
    }
    // And the players' own: Obfuscate's 40, under water 15, the bat's 16, the frenzy's 140.
    for (const int preset : {15, 16, 40, 140}) {
        CHECK(presets[static_cast<std::size_t>(preset)].used);
    }
    // A room slot running the duct: a click at the start rings on.
    dsp::Random random;
    dsp::Slot room(presets, 0, 200.0f, 1, random);
    room.set_preset(108);
    std::vector<int> block(2 * 44100, 0);
    block[0] = block[1] = 20000;
    room.process(block.data(), 44100);
    int later = 0;
    for (std::size_t i = 2 * 4410; i < block.size(); ++i) {
        later = std::max(later, std::abs(block[i]));
    }
    CHECK(later > 0);
}

TEST_CASE("High Quality Audio: the windowed sinc keeps a 22 kHz clip's highs where linear interpolation loses them") {
    // A 7 kHz tone at 22050 Hz played at 44100 Hz (a step of half a frame),
    // against the tone itself at the output's times.
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kTone = 7000.0, kRate = 22050.0;
    std::vector<double> clip(4096);
    for (std::size_t n = 0; n < clip.size(); ++n) {
        clip[n] = std::sin(2.0 * kPi * kTone * static_cast<double>(n) / kRate);
    }
    SincTaps taps;
    double sinc_error = 0.0, linear_error = 0.0;
    int count = 0;
    for (double pos = 1000.0; pos < 3000.0; pos += 0.5 + 1.0 / 7.0) {
        const auto i = static_cast<std::int64_t>(pos);
        const double t = pos - static_cast<double>(i);
        const double want = std::sin(2.0 * kPi * kTone * pos / kRate);
        sinc_taps(t, 0.5, taps);
        double sum = 0.0, weights = 0.0;
        for (int n = 0; n < taps.count; ++n) {
            sum += clip[static_cast<std::size_t>(i + taps.first + n)] * taps.weights[n];
            weights += taps.weights[n];
        }
        CHECK(weights == doctest::Approx(1.0).epsilon(1e-5));
        const double linear = clip[static_cast<std::size_t>(i)] +
                              (clip[static_cast<std::size_t>(i) + 1] - clip[static_cast<std::size_t>(i)]) * t;
        sinc_error += (sum - want) * (sum - want);
        linear_error += (linear - want) * (linear - want);
        ++count;
    }
    sinc_error = std::sqrt(sinc_error / count);
    linear_error = std::sqrt(linear_error / count);
    MESSAGE("rms error: sinc " << sinc_error << ", linear " << linear_error);
    CHECK(linear_error > 0.2);
    CHECK(sinc_error < 0.02);

    // The table of weights for steps up to 1, on 16-bit frames: as close,
    // its weights summing to 1, the two channels each as one alone.
    std::vector<std::int16_t> mono(clip.size()), stereo(clip.size() * 2);
    for (std::size_t n = 0; n < clip.size(); ++n) {
        mono[n] = static_cast<std::int16_t>(std::lround(clip[n] * 16000.0));
        stereo[2 * n] = mono[n];
        stereo[2 * n + 1] = static_cast<std::int16_t>(-mono[n]);
    }
    double table_error = 0.0;
    count = 0;
    for (double pos = 1000.0; pos < 3000.0; pos += 0.5 + 1.0 / 7.0) {
        const auto i = static_cast<std::int64_t>(pos);
        const SincPhase phase = sinc_phase(pos - static_cast<double>(i));
        float weights = 0.0f;
        for (int n = 0; n < SincPhase::kTaps; ++n) {
            weights += sinc_weight(phase, n);
        }
        CHECK(weights == doctest::Approx(1.0f).epsilon(1e-4));
        const std::size_t from = static_cast<std::size_t>(i + SincPhase::kFirst);
        const float m = sinc_mono(mono.data() + from, phase);
        float l = 0.0f, r = 0.0f;
        sinc_stereo(stereo.data() + 2 * from, phase, l, r);
        CHECK(l == doctest::Approx(m).epsilon(1e-4));
        CHECK(r == doctest::Approx(-m).epsilon(1e-4));
        const double want = 16000.0 * std::sin(2.0 * kPi * kTone * pos / kRate);
        table_error += (m - want) * (m - want);
        ++count;
    }
    table_error = std::sqrt(table_error / count) / 16000.0;
    MESSAGE("rms error, table: " << table_error);
    CHECK(table_error < 0.002);

    // Read faster than the output's rate (a step of 3), its cutoff follows,
    // with as many frames each side as that needs.
    sinc_taps(0.25, 3.0, taps);
    CHECK(taps.count == 2 * static_cast<int>(std::ceil(SincTaps::kZeroCrossings * 3.0 / SincTaps::kCutoff)));
    CHECK(taps.first == 1 - taps.count / 2);
    sinc_taps(0.0, 100.0, taps);
    CHECK(taps.count <= SincTaps::kMaxTaps);
}
