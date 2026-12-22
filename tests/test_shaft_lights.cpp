#include "openbl/game/shaft_lights.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <vector>

using namespace openbl;

namespace {

formats::BspWorldLight light(float x, float intensity, formats::BspLightType type = formats::BspLightType::Spot) {
    formats::BspWorldLight l;
    l.origin = {x, 0, 0};
    l.intensity = {intensity, intensity, intensity};
    l.normal = {0, 0, -1};
    l.type = type;
    l.stopdot = 0.866f;
    l.stopdot2 = 0.5f;
    l.quadratic_attn = 1.0f;
    l.radius = 256.0f;
    return l;
}

} // namespace

TEST_CASE("Light shafts: the lights picked, as OpenBL's game::ShaftLights picks them") {
    // Reach: where the brightest channel over the attenuation falls to the
    // cutoff, no farther than the radius or the most.
    formats::BspWorldLight l = light(0, 4000);
    l.radius = 0;
    CHECK(game::shaft_reach(l) == doctest::Approx(std::sqrt(4000.0f / game::kShaftCutoff)));
    l.radius = 256;
    CHECK(game::shaft_reach(l) == doctest::Approx(256.0f));
    l.radius = 0;
    l.intensity = {1e7f, 0, 0};
    CHECK(game::shaft_reach(l) == doctest::Approx(game::kMaxShaftReach));

    // Six bright spots in a row, one switched off (style 32 at 0), one too
    // dim, one out of view, a sky light: the four nearest of the rest.
    std::vector<formats::BspWorldLight> lights;
    for (int i = 0; i < 6; ++i) {
        lights.push_back(light(100.0f * static_cast<float>(i), 4000));
    }
    lights.push_back(light(50, 4000));
    lights.back().style = 32;
    lights.push_back(light(60, 10)); // 10 / 64^2: far under kMinBrightness.
    lights.push_back(light(70, 4000));
    lights.push_back(light(80, 4000, formats::BspLightType::Sky));
    lights.push_back(light(90, 4000, formats::BspLightType::Point));
    std::vector<float> styles(64, 1.0f);
    styles[32] = 0.0f;
    const auto seen = [](const formats::BspWorldLight& l, float) { return l.origin[0] != 70.0f; };
    game::ShaftLights picked;
    picked.update(lights, {0, 0, 0}, styles, seen, 0.0f);
    REQUIRE(picked.lights().size() == game::ShaftLights::kSlots);
    std::vector<std::size_t> which;
    for (const game::ShaftLight& s : picked.lights()) {
        which.push_back(s.light);
        CHECK(s.weight == 1.0f); // The first update after reset: whole.
    }
    // Nearest first, ties to the lower index: 0 (at 0), 10 (90, a point), 1, 2.
    CHECK(which == std::vector<std::size_t>{0, 10, 1, 2});
    CHECK(picked.lights()[0].spot);
    CHECK(picked.lights()[0].cos_outer == doctest::Approx(0.5f));
    CHECK(picked.lights()[0].cos_inner == doctest::Approx(0.866f));
    CHECK(picked.lights()[0].color[0] == doctest::Approx(4000.0f));
    CHECK(!picked.lights()[1].spot);

    // The eye moves on: the lights behind fade out over half a second while
    // the new ones wait for their slots, then fade in.
    picked.update(lights, {500, 0, 0}, styles, seen, 0.25f);
    REQUIRE(picked.lights().size() == 4);
    for (const game::ShaftLight& s : picked.lights()) {
        const bool kept = s.light == 2;
        CHECK(s.weight == doctest::Approx(kept ? 1.0f : 0.5f));
    }
    picked.update(lights, {500, 0, 0}, styles, seen, 0.25f);
    which.clear();
    for (const game::ShaftLight& s : picked.lights()) {
        which.push_back(s.light);
    }
    // 0, 10 and 1 gone; 2 kept; 5, 4 and 3 in at their first step.
    CHECK(which == std::vector<std::size_t>{2, 5, 4, 3});
    CHECK(picked.lights()[1].weight == doctest::Approx(0.5f));

    // A style dimmed: its colour follows.
    styles[0] = 0.5f;
    picked.update(lights, {500, 0, 0}, styles, seen, 0.25f);
    CHECK(picked.lights()[0].color[0] == doctest::Approx(2000.0f));

    // A wide fill light (a point with no radius, or one past
    // kMaxPointRadius) lights no air, however near.
    std::vector<formats::BspWorldLight> fills{light(0, 4000, formats::BspLightType::Point),
                                              light(10, 4000, formats::BspLightType::Point)};
    fills[0].radius = 0;
    fills[1].radius = 512;
    game::ShaftLights none;
    none.update(fills, {0, 0, 0}, styles, seen, 0.0f);
    CHECK(none.lights().empty());

    picked.reset();
    CHECK(picked.lights().empty());
}
