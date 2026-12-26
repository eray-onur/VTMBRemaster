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
        CHECK(distance(m.at, bulb.origin) < game::kDustBulbReach + 9.0f); // Its drift's few units past.
        CHECK(m.opacity > 0.0f);
        CHECK(m.opacity <= game::kDustOpacity);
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
        CHECK(std::hypot(m.at[0], m.at[1]) < std::max(down, 0.0f) * std::tan(0.5f) + 10.0f);
    }
}

TEST_CASE("Dust in the light: a mote as large on the screen as the original's, and no smaller than its pixels allow") {
    game::DustLamp bulb;
    bulb.seed = 3;
    const formats::Vec3 eye{-200, 0, 0};
    std::vector<game::DustMote> fine, coarse;
    game::dust_motes(bulb, 10.0f, eye, kPixel, fine);
    game::dust_motes(bulb, 10.0f, eye, 3.0f * kPixel, coarse);
    REQUIRE(fine.size() > 20);
    REQUIRE(fine.size() == coarse.size());
    for (std::size_t i = 0; i < fine.size(); ++i) {
        // Half its width a unit from the eye: the same wherever it is.
        const float half = distance(fine[i].right, {}) / distance(fine[i].at, eye);
        CHECK(half >= game::kDustSizeMin * 0.99f);
        CHECK(half <= game::kDustSizeMax * 1.01f);
        CHECK(half >= kPixel * game::kDustPixels * 0.99f); // Never so small that it flickers.
        // A third of the pixels: none under their floor.
        const float coarse_half = distance(coarse[i].right, {}) / distance(coarse[i].at, eye);
        CHECK(coarse_half >= 3.0f * kPixel * game::kDustPixels * 0.99f);
        CHECK(coarse_half >= half);
    }
}

TEST_CASE("Dust in the light: a mote fades in and out once over a life of a few seconds, drifting slowly") {
    game::DustLamp bulb;
    bulb.seed = 3;
    const formats::Vec3 eye{-100, 0, 0};
    // The first mote the lamp shows, followed through a twentieth of a second: it moves no faster than the
    // original's motes may, and its light changes smoothly.
    std::vector<game::DustMote> a, b;
    game::dust_motes(bulb, 20.0f, eye, kPixel, a);
    game::dust_motes(bulb, 20.05f, eye, kPixel, b);
    REQUIRE(!a.empty());
    std::size_t followed = 0;
    for (const auto& m : a) {
        for (const auto& n : b) {
            const float moved = distance(m.at, n.at);
            if (moved < 0.5f) { // The same mote: no other is so near.
                CHECK(moved <= game::kDustSpeed * 1.7321f * 0.05f * 1.05f);
                CHECK(std::abs(m.opacity - n.opacity) < 0.03f);
                ++followed;
                break;
            }
        }
    }
    CHECK(followed * 10 >= a.size() * 8); // The rest began or ended a life meanwhile.
    // None is clearer than the original's, and over many seconds each place is left for another.
    std::vector<game::DustMote> later;
    game::dust_motes(bulb, 20.0f + 2.0f * game::kDustLifeMax, eye, kPixel, later);
    for (const auto& m : later) {
        CHECK(m.opacity <= game::kDustOpacity);
        for (const auto& n : a) {
            CHECK(distance(m.at, n.at) > 0.01f);
        }
    }
}
