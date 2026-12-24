#include "openbl/game/dust_motes.hpp"

#include <doctest/doctest.h>

#include <cmath>

using namespace openbl;

namespace {

constexpr float kPixel = 0.0006f; // About a 2560 x 1600 screen's.

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

} // namespace

TEST_CASE("Dust in the light: motes about a bulb and down a spot's cone, drifting, near the eye only") {
    game::DustLamp bulb;
    bulb.origin = {100, 0, 50};
    bulb.seed = 3;
    std::vector<game::DustMote> motes;
    game::dust_motes(bulb, 10.0f, {0, 0, 50}, kPixel, motes);
    REQUIRE(!motes.empty());
    CHECK(motes.size() <= static_cast<std::size_t>(game::kMotesPerLamp));
    for (const auto& m : motes) {
        CHECK(distance(m.at, bulb.origin) < game::kDustBulbReach + 8.0f); // Its wander's few units past.
        CHECK(m.opacity > 0.0f);
        CHECK(m.opacity <= 1.0f);
    }
    // They move, and the same time gives the same motes.
    std::vector<game::DustMote> again, later;
    game::dust_motes(bulb, 10.0f, {0, 0, 50}, kPixel, again);
    game::dust_motes(bulb, 12.0f, {0, 0, 50}, kPixel, later);
    REQUIRE(again.size() == motes.size());
    CHECK(again[0].at == motes[0].at);
    CHECK(!later.empty());
    CHECK(later[0].at != motes[0].at);

    // Faded out, or far from the eye: none.
    std::vector<game::DustMote> none;
    game::DustLamp faded = bulb;
    faded.weight = 0.0f;
    game::dust_motes(faded, 10.0f, {0, 0, 50}, kPixel, none);
    CHECK(none.empty());
    game::dust_motes(bulb, 10.0f, {2000, 0, 50}, kPixel, none);
    CHECK(none.empty());

    // A spot's lie below it, in its cone.
    game::DustLamp spot;
    spot.origin = {0, 0, 200};
    spot.spot = true;
    spot.direction = {0, 0, -1};
    spot.cos_outer = std::cos(0.5f);
    spot.seed = 9;
    std::vector<game::DustMote> cone;
    game::dust_motes(spot, 5.0f, {150, 0, 100}, kPixel, cone);
    REQUIRE(!cone.empty());
    for (const auto& m : cone) {
        CHECK(m.at[2] < spot.origin[2] + 6.0f);
        CHECK(m.at[2] > spot.origin[2] - game::kDustSpotReach - 6.0f);
        const float down = spot.origin[2] - m.at[2];
        CHECK(std::hypot(m.at[0], m.at[1]) < std::max(down, 0.0f) * std::tan(0.5f) + 6.0f);
    }
}

TEST_CASE("Dust in the light: mostly fine specks, as small on any screen as its pixels allow") {
    game::DustLamp bulb;
    bulb.seed = 3;
    const formats::Vec3 eye{-200, 0, 0};
    std::vector<game::DustMote> fine, coarse;
    game::dust_motes(bulb, 10.0f, eye, kPixel, fine);
    game::dust_motes(bulb, 10.0f, eye, 3.0f * kPixel, coarse);
    REQUIRE(fine.size() > 50);
    REQUIRE(fine.size() == coarse.size());
    std::size_t small = 0;
    for (std::size_t i = 0; i < fine.size(); ++i) {
        const float half = distance(fine[i].right, {});
        const float pixels = half / (distance(fine[i].at, eye) * kPixel);
        CHECK(pixels >= game::kDustPixels * 0.84f); // Never so small that it flickers.
        CHECK(half <= game::kDustLargest * 1.6f);
        small += pixels < 1.5f;
        // A third of the pixels: larger in the world, as on the screen.
        CHECK(distance(coarse[i].right, {}) >= half);
    }
    CHECK(small * 2 > fine.size());
}
