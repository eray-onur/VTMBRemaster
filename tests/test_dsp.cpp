#include "openbl/audio/dsp.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/game/sound_player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <limits>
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
