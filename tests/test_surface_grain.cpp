#include "openbl/render/surface_grain.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

using namespace openbl;

namespace {

// A 256 x 256 grey picture, `value` of each texel.
template <typename Fn> std::vector<std::uint8_t> picture(Fn&& value) {
    std::vector<std::uint8_t> out;
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            const auto v = static_cast<std::uint8_t>(std::clamp(std::lround(value(x, y)), 0L, 255L));
            out.insert(out.end(), {v, v, v, 255});
        }
    }
    return out;
}

struct Spread {
    double mean = 0.0, deviation = 0.0;
};
Spread spread(const std::vector<std::uint8_t>& level, std::size_t channel) {
    Spread s;
    const double n = static_cast<double>(level.size() / 4);
    for (std::size_t i = channel; i < level.size(); i += 4) {
        s.mean += level[i] / n;
    }
    for (std::size_t i = channel; i < level.size(); i += 4) {
        s.deviation += (level[i] - s.mean) * (level[i] - s.mean) / n;
    }
    s.deviation = std::sqrt(s.deviation);
    return s;
}

} // namespace

TEST_CASE("Surface grain: an even texture has none, a rough one as much as it varies, up to a limit") {
    CHECK(render::grain_strength(render::measure_grain(picture([](int, int) { return 120.0; }), 256, 256)) == 0.0f);
    // A slow shade across it is no grain either.
    CHECK(render::grain_strength(render::measure_grain(
              picture([](int x, int) { return 120.0 + 60.0 * std::sin(x * 6.2831853 / 256.0); }), 256, 256)) < 0.01f);
    // Too small to be measured.
    CHECK(render::grain_strength(render::measure_grain(std::vector<std::uint8_t>(32 * 32 * 4, 90), 32, 32)) == 0.0f);
    std::mt19937 bits(7);
    const auto rough = [&](double by) {
        return picture([&](int, int) { return 120.0 + by * (static_cast<double>(bits() % 2001) / 1000.0 - 1.0); });
    };
    // Even noise of +-12 on 120 deviates by 12 / sqrt(3) / 120 = 0.058; what is coarse of it is left out.
    const float some = render::grain_strength(render::measure_grain(rough(12.0), 256, 256));
    CHECK(some > 0.040f);
    CHECK(some < 0.065f);
    CHECK(render::grain_strength(render::measure_grain(rough(90.0), 256, 256)) == render::kGrainMost);
}

TEST_CASE("Surface grain: joints, letters and a pattern's steps are left out of it") {
    std::mt19937 bits(7);
    const auto noise = [&] { return 6.0 * (static_cast<double>(bits() % 2001) / 1000.0 - 1.0); };
    const float plain = render::grain_strength(render::measure_grain(picture([&](int, int) { return 120.0 + noise(); }), 256, 256));
    // A black joint, two texels wide, through some of its windows.
    const float jointed = render::grain_strength(render::measure_grain(
        picture([&](int x, int) { return (x / 2 == 100 ? 10.0 : 120.0) + noise(); }), 256, 256));
    CHECK(jointed == doctest::Approx(plain).epsilon(0.15));
    // Squares of four texels all over it, as block compression leaves.
    const float squares = render::grain_strength(render::measure_grain(
        picture([&](int x, int y) { return 120.0 + noise() + ((x / 4 + y / 4) % 2 == 0 ? 8.0 : -8.0); }), 256, 256));
    CHECK(squares == doctest::Approx(plain).epsilon(0.25));
}

TEST_CASE("Surface grain: the tile varies as its texture does about none, and its smaller mips fade to none") {
    std::mt19937 bits(7);
    const auto grain = render::measure_grain(
        picture([&](int, int) { return 120.0 + 12.0 * (static_cast<double>(bits() % 2001) / 1000.0 - 1.0); }), 256, 256);
    const auto mips = render::grain_tile(grain, {});
    REQUIRE(mips.size() == 8); // 128 down to 1.
    REQUIRE(mips[0].size() == 128 * 128 * 4);
    for (const std::size_t channel : {0, 1}) {
        CAPTURE(channel);
        const Spread s = spread(mips[0], channel);
        CHECK(s.mean == doctest::Approx(127.5).epsilon(0.002));
        CHECK(s.deviation == doctest::Approx(render::grain_strength(grain) * 255.0).epsilon(0.05));
        CHECK(spread(mips[2], channel).deviation < s.deviation * 0.35);
        CHECK(std::abs(mips.back()[channel] - 127.5) <= 1.0);
    }
    // The second layer has none here.
    CHECK(spread(mips[0], 2).deviation < 1.0);
    CHECK(mips == render::grain_tile(grain, {})); // The same each time.
    bool unlike = false;
    for (std::size_t i = 0; i < mips[0].size() && !unlike; i += 4) {
        unlike = std::abs(mips[0][i] - mips[0][i + 1]) > 8;
    }
    CHECK(unlike);
}

TEST_CASE("Surface grain: brushed one way, it stays brushed") {
    std::mt19937 bits(7);
    std::vector<double> columns(256);
    for (double& c : columns) {
        c = 12.0 * (static_cast<double>(bits() % 2001) / 1000.0 - 1.0);
    }
    const auto grain = render::measure_grain(
        picture([&](int x, int) { return 120.0 + columns[static_cast<std::size_t>(x)] +
                                         4.0 * (static_cast<double>(bits() % 2001) / 1000.0 - 1.0); }),
        256, 256);
    CHECK(grain.lean_x > 0.1f); // It varies along x.
    CHECK(std::abs(grain.lean_y) < 0.1f);
}

TEST_CASE("Surface grain: walls and floors take it, signs, posters, pictures and screens do not") {
    CHECK(render::takes_grain("brick/sewwlla"));
    CHECK(render::takes_grain("maps/la_hub_1/stone/jewwlla_12_-4_90"));
    CHECK_FALSE(render::takes_grain("signs/suites"));
    CHECK_FALSE(render::takes_grain("maps/la_hub_1/signs/hollowbrook_0_0_0"));
    CHECK_FALSE(render::takes_grain("objects/bigpainting"));
    CHECK_FALSE(render::takes_grain("decals/pictures/epposterq"));
    CHECK_FALSE(render::takes_grain("tools/toolsblack"));
    CHECK_FALSE(render::takes_grain("/a_basetexture"));
    CHECK_FALSE(render::takes_grain(""));
}
