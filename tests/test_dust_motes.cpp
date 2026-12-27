#include "openbl/game/dust_motes.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <string>

using namespace openbl;

namespace {

constexpr float kPixel = 0.0006f; // About a 2560 x 1600 screen's.

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

// A map of one brush entity: model 1, whose box is `mins` to `maxs` and
// whose brush fills that box up to `brush_x` along x, holding `contents`.
formats::BspFile dust_map(const formats::Vec3& mins, const formats::Vec3& maxs, float brush_x, std::int32_t contents) {
    formats::BspFile bsp;
    bsp.leafs.resize(2);
    bsp.leafs[1].contents = contents; // Leaf 0 is what lies outside the brush.
    for (std::size_t a = 0; a < 3; ++a) {
        formats::BspPlane high, low;
        high.normal[a] = 1.0f;
        high.dist = a == 0 ? brush_x : maxs[a];
        low.normal[a] = -1.0f;
        low.dist = -mins[a];
        bsp.planes.push_back(high);
        bsp.planes.push_back(low);
    }
    for (std::int32_t i = 0; i < 6; ++i) {
        formats::BspNode n;
        n.plane = i;
        n.children = {-1, i < 5 ? i + 1 : -2}; // Before a plane: outside. Behind them all: inside.
        bsp.nodes.push_back(n);
    }
    bsp.models.resize(2);
    bsp.models[1].mins = mins;
    bsp.models[1].maxs = maxs;
    bsp.models[1].head_node = 0;
    bsp.entities.push_back({{"classname", "func_dustmotes"},
                            {"model", "*1"},
                            {"Color", "205 201 182"},
                            {"Alpha", "100"},
                            {"SpawnRate", "10"},
                            {"LifetimeMin", "3"},
                            {"LifetimeMax", "5"},
                            {"SpeedMax", "2"},
                            {"SizeMin", "7"},
                            {"SizeMax", "12"},
                            {"DistMax", "1024"},
                            {"StartDisabled", "0"},
                            {"Frozen", "0"}});
    return bsp;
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

TEST_CASE("The maps' dust: a point's contents in a brush model's own tree") {
    const formats::BspFile bsp = dust_map({0, 0, 0}, {100, 40, 40}, 50.0f, formats::contents::Window | 0x10000000);
    CHECK(bsp.model_contents(1, {25, 20, 20}) == (formats::contents::Window | 0x10000000));
    CHECK(bsp.model_contents(1, {75, 20, 20}) == 0); // In the model's box, past its brush.
    CHECK(bsp.model_contents(1, {25, 20, 41}) == 0);
    CHECK(bsp.model_contents(1, {-1, 20, 20}) == 0);
    CHECK(bsp.model_contents(7, {25, 20, 20}) == 0); // A model the map has not.
}

TEST_CASE("The maps' dust: a volume read from its entity") {
    formats::BspFile bsp = dust_map({0, 0, 0}, {100, 40, 40}, 100.0f, formats::contents::Solid);
    auto volumes = game::dust_volumes(bsp);
    REQUIRE(volumes.size() == 1);
    const game::DustVolume& v = volumes[0];
    CHECK(v.model == 1);
    CHECK(v.maxs == formats::Vec3{100, 40, 40});
    CHECK(v.contents == formats::contents::Solid);
    CHECK(v.color[0] == doctest::Approx(205.0f / 255.0f));
    CHECK(v.color[2] == doctest::Approx(182.0f / 255.0f));
    CHECK(v.opacity == doctest::Approx(100.0f / 255.0f));
    CHECK(v.rate == 10.0f);
    CHECK(v.life_min == 3.0f);
    CHECK(v.life_max == 5.0f);
    CHECK(v.speed == 2.0f);
    CHECK(v.size_min == doctest::Approx(7.0e-4f));
    CHECK(v.size_max == doctest::Approx(12.0e-4f));
    CHECK(v.seen == 1024.0f);
    CHECK(v.on);
    // Turned off or frozen, it makes none; a key it has not is 0; another
    // class, or a model the map has not, is no volume.
    bsp.entities[0]["StartDisabled"] = "1";
    CHECK(!game::dust_volumes(bsp)[0].on);
    bsp.entities[0]["StartDisabled"] = "0";
    bsp.entities[0]["Frozen"] = "1";
    CHECK(!game::dust_volumes(bsp)[0].on);
    bsp.entities[0]["SpawnRate"] = "5000000";
    CHECK(game::dust_volumes(bsp)[0].rate == game::kDustRateMost);
    bsp.entities[0].erase("SpawnRate");
    CHECK(game::dust_volumes(bsp)[0].rate == 0.0f);
    bsp.entities[0]["model"] = "*4";
    CHECK(game::dust_volumes(bsp).empty());
    bsp.entities[0]["model"] = "*1";
    bsp.entities[0]["classname"] = "func_brush";
    CHECK(game::dust_volumes(bsp).empty());
}

TEST_CASE("The maps' dust: a volume's motes, made and drawn as the original's") {
    // A box of 100 x 40 x 40 whose brush is its first half along x.
    const formats::Vec3 mins{0, 0, 0}, maxs{100, 40, 40};
    const formats::BspFile bsp = dust_map(mins, maxs, 50.0f, formats::contents::Solid);
    const game::DustVolume v = game::dust_volumes(bsp)[0];
    const formats::Vec3 eye{50, -300, 20}, forward{0, 1, 0};
    std::vector<game::DustMote> motes;
    game::volume_motes(bsp, v, game::kDustInsideOriginal, 100.0f, eye, forward, 0.0f, motes);
    // Ten a second, each living 3 to 5 seconds: about forty at a time, less
    // those too faint at their lives' ends.
    CHECK(motes.size() >= 28);
    CHECK(motes.size() <= 50);
    for (const auto& m : motes) {
        // Inside the brush, not the box: its level speed is gone within a
        // twenty-fifth of a second (2 units a second, pulled by 50), so
        // only up and down does it leave its place, by 2 units a second.
        CHECK(m.at[0] >= mins[0] - 0.05f);
        CHECK(m.at[0] <= 50.0f + 0.05f);
        CHECK(m.at[1] >= mins[1] - 0.05f);
        CHECK(m.at[1] <= maxs[1] + 0.05f);
        CHECK(m.at[2] >= mins[2] - 10.0f);
        CHECK(m.at[2] <= maxs[2] + 10.0f);
        // Its alpha: the volume's at the most, less with its depth in the view.
        const float depth = m.at[1] - eye[1];
        CHECK(m.opacity * 255.0f >= 0.5f);
        CHECK(m.opacity <= v.opacity * (1.0f - depth / v.seen) + 1.0e-5f);
        // Half its width is its size times that depth, and it faces the view.
        const float half = distance(m.right, {}) / depth;
        CHECK(half >= v.size_min * 0.999f);
        CHECK(half <= v.size_max * 1.001f);
        CHECK(distance(m.up, {}) == doctest::Approx(distance(m.right, {})));
        CHECK(std::abs(m.right[1]) < 1.0e-6f);
        CHECK(std::abs(m.up[1]) < 1.0e-6f);
        CHECK(m.color == v.color);
    }
    // The same time gives the same motes; they change with it.
    std::vector<game::DustMote> again, soon, later;
    game::volume_motes(bsp, v, game::kDustInsideOriginal, 100.0f, eye, forward, 0.0f, again);
    REQUIRE(again.size() == motes.size());
    CHECK(again[0].at == motes[0].at);
    CHECK(again[0].opacity == motes[0].opacity);
    // A twentieth of a second on, a mote has moved up or down by a tenth of
    // a unit at the most, and its alpha has hardly changed.
    game::volume_motes(bsp, v, game::kDustInsideOriginal, 100.05f, eye, forward, 0.0f, soon);
    std::size_t followed = 0;
    for (const auto& m : motes) {
        for (const auto& n : soon) {
            if (m.at[0] == n.at[0] && m.at[1] == n.at[1]) { // The same mote: its level place is its own.
                CHECK(std::abs(m.at[2] - n.at[2]) <= v.speed * 0.05f * 1.01f);
                CHECK(std::abs(m.opacity - n.opacity) < 0.03f);
                ++followed;
                break;
            }
        }
    }
    CHECK(followed * 10 >= motes.size() * 8);
    // Two lives on, none of them is left.
    game::volume_motes(bsp, v, game::kDustInsideOriginal, 110.0f, eye, forward, 0.0f, later);
    CHECK(!later.empty());
    for (const auto& m : later) {
        for (const auto& n : motes) {
            CHECK((m.at[0] != n.at[0] || m.at[1] != n.at[1]));
        }
    }
    // With its births kept from call to call, through steps short and long
    // and back in time, the motes are the same as without.
    game::DustBirths kept;
    for (const float t : {100.0f, 100.004f, 100.05f, 100.9f, 103.0f, 120.0f, 119.0f, 119.01f}) {
        std::vector<game::DustMote> plain, saved;
        game::volume_motes(bsp, v, game::kDustInsideOriginal, t, eye, forward, 0.0f, plain);
        game::volume_motes(bsp, v, game::kDustInsideOriginal, t, eye, forward, 0.0f, saved, &kept);
        REQUIRE(saved.size() == plain.size());
        for (std::size_t i = 0; i < plain.size(); ++i) {
            CHECK(saved[i].at == plain[i].at);
            CHECK(saved[i].opacity == plain[i].opacity);
            CHECK(saved[i].right == plain[i].right);
        }
    }
    // The number does not depend on when: the volume is full from the start.
    std::vector<game::DustMote> early;
    game::volume_motes(bsp, v, game::kDustInsideOriginal, 0.5f, eye, forward, 0.0f, early);
    CHECK(early.size() >= 28);

    // Never so small on the screen that it flickers between its pixels.
    std::vector<game::DustMote> coarse;
    game::volume_motes(bsp, v, game::kDustInsideOriginal, 100.0f, eye, forward, 3.0f * kPixel, coarse);
    REQUIRE(coarse.size() == motes.size());
    for (const auto& m : coarse) {
        CHECK(distance(m.right, {}) / (m.at[1] - eye[1]) >= 3.0f * kPixel * game::kDustPixels * 0.999f);
    }

    // Deeper in the view than DistMax, behind the eye, or turned off: none.
    std::vector<game::DustMote> none;
    game::volume_motes(bsp, v, game::kDustInsideOriginal, 100.0f, {50, -1100, 20}, forward, 0.0f, none);
    CHECK(none.empty());
    game::volume_motes(bsp, v, game::kDustInsideOriginal, 100.0f, eye, {0, -1, 0}, 0.0f, none);
    CHECK(none.empty());
    game::DustVolume off = v;
    off.on = false;
    game::volume_motes(bsp, off, game::kDustInsideOriginal, 100.0f, eye, forward, 0.0f, none);
    CHECK(none.empty());
    // By depth, not distance: far to the side of the view's middle, at the
    // same depth, a mote is as clear and as large.
    std::vector<game::DustMote> aside;
    game::volume_motes(bsp, v, game::kDustInsideOriginal, 100.0f, {900, -300, 20}, forward, 0.0f, aside);
    REQUIRE(aside.size() == motes.size());
    CHECK(aside[0].opacity == doctest::Approx(motes[0].opacity));
    CHECK(distance(aside[0].right, {}) == doctest::Approx(distance(motes[0].right, {})));
}

TEST_CASE("The maps' dust: a brush that is not solid makes no mote in the original, and makes them with Dust in the Light") {
    // What vbsp made of the brushes built of tools/dust: window and translucent.
    const formats::BspFile bsp = dust_map({0, 0, 0}, {40, 40, 40}, 40.0f, formats::contents::Window | 0x10000000);
    const game::DustVolume v = game::dust_volumes(bsp)[0];
    const formats::Vec3 eye{20, -200, 20}, forward{0, 1, 0};
    std::vector<game::DustMote> original, any;
    game::volume_motes(bsp, v, game::kDustInsideOriginal, 50.0f, eye, forward, 0.0f, original);
    game::volume_motes(bsp, v, game::kDustInsideAny, 50.0f, eye, forward, 0.0f, any);
    CHECK(original.empty());
    CHECK(any.size() >= 28);
    // The births kept under one test are not used under the other.
    game::DustBirths kept;
    std::vector<game::DustMote> first, second;
    game::volume_motes(bsp, v, game::kDustInsideAny, 50.0f, eye, forward, 0.0f, first, &kept);
    game::volume_motes(bsp, v, game::kDustInsideOriginal, 50.0f, eye, forward, 0.0f, second, &kept);
    CHECK(first.size() == any.size());
    CHECK(second.empty());

    // A lamp over a volume that makes motes has that dust and none of its
    // own; over one that makes none, or away from it, it keeps its own.
    const std::vector<game::DustVolume> volumes{v};
    CHECK(game::near_dust_volume(volumes, game::kDustInsideAny, {20, 20, 90}, true, {0, 0, -1}));
    CHECK(game::near_dust_volume(volumes, game::kDustInsideAny, {20, 20, 50}, false, {}));
    CHECK(!game::near_dust_volume(volumes, game::kDustInsideOriginal, {20, 20, 90}, true, {0, 0, -1}));
    CHECK(!game::near_dust_volume(volumes, game::kDustInsideAny, {300, 20, 90}, true, {0, 0, -1}));
    CHECK(!game::near_dust_volume(volumes, game::kDustInsideAny, {20, 20, 90}, true, {0, 0, 1})); // Lighting the ceiling.
    CHECK(!game::near_dust_volume(volumes, game::kDustInsideAny, {20, 20, 200}, false, {}));
    CHECK(game::near_dust_volume(volumes, game::kDustInsideAny, {20, 20, 200}, true, {0, 0, -1})); // Its cone reaches it.
    CHECK(!game::near_dust_volume(volumes, game::kDustInsideAny, {20, 20, 260}, true, {0, 0, -1}));
}

TEST_CASE("The maps' dust integration: which of the game's volumes make motes in the original") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    // Map, its volumes, those of them built of tools/toolstrigger (solid).
    struct Expected {
        const char* map;
        std::size_t volumes, solid;
    };
    const Expected expected[] = {{"ch_lotus_1", 39, 0},     {"la_expipe_1", 14, 14},   {"sm_warehouse_1", 8, 1},
                                 {"sm_oceanhouse_2", 6, 0}, {"la_museum_1", 5, 0},     {"hw_chinese_1", 4, 4},
                                 {"hw_cemetery_1", 3, 0},   {"hw_ash_sewer_1", 1, 0},  {"hw_warrens_3", 1, 1},
                                 {"sp_giovanni_5", 1, 0}};
    for (const Expected& x : expected) {
        INFO(x.map);
        const auto bsp = formats::parse_bsp(*gfs.read(std::string("maps/") + x.map + ".bsp"));
        const auto volumes = game::dust_volumes(bsp);
        CHECK(volumes.size() == x.volumes);
        std::size_t solid = 0;
        for (const game::DustVolume& v : volumes) {
            // Seen from beside it, looking at its middle.
            const formats::Vec3 middle{(v.mins[0] + v.maxs[0]) * 0.5f, (v.mins[1] + v.maxs[1]) * 0.5f,
                                       (v.mins[2] + v.maxs[2]) * 0.5f};
            const formats::Vec3 eye{v.mins[0] - 150.0f, middle[1], middle[2]};
            std::vector<game::DustMote> original, any;
            game::volume_motes(bsp, v, game::kDustInsideOriginal, 60.0f, eye, {1, 0, 0}, 0.0f, original);
            game::volume_motes(bsp, v, game::kDustInsideAny, 60.0f, eye, {1, 0, 0}, 0.0f, any);
            CHECK(v.on);
            CHECK(!any.empty());
            CHECK((original.empty() || original.size() == any.size()));
            solid += original.empty() ? 0 : 1;
        }
        CHECK(solid == x.solid);
        // The lamps with a volume in the reach of their own dust: every map
        // has them but the museum, whose volumes are at no lamp.
        std::size_t lamps = 0;
        for (const auto& l : bsp.world_lights) {
            const bool spot = l.type == formats::BspLightType::Spot;
            if (spot || l.type == formats::BspLightType::Point) {
                lamps += game::near_dust_volume(volumes, game::kDustInsideAny, l.origin, spot, l.normal) ? 1 : 0;
                CHECK(!game::near_dust_volume(volumes, 0, l.origin, spot, l.normal));
            }
        }
        MESSAGE(std::string(x.map) << ": " << lamps << " lamps at a volume");
        CHECK((lamps > 0) == (std::string(x.map) != "la_museum_1"));
    }
}
