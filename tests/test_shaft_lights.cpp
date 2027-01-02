#include "openbl/game/shaft_lights.hpp"

#include <doctest/doctest.h>

#include <algorithm>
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

std::vector<std::size_t> picked_lights(const game::ShaftLights& s) {
    std::vector<std::size_t> out;
    for (const game::ShaftLight& l : s.lights()) {
        out.push_back(l.light);
    }
    return out;
}

} // namespace

TEST_CASE("Light shafts: the lamps picked, as OpenBL's game::ShaftLights picks them") {
    // Strength: the square root of the luminance over 4000, at most 1.
    CHECK(game::shaft_strength({4000, 4000, 4000}) == doctest::Approx(1.0f));
    CHECK(game::shaft_strength({122617, 122617, 122617}) == doctest::Approx(1.0f));
    CHECK(game::shaft_strength({1000, 1000, 1000}) == doctest::Approx(0.5f));

    // Ten spots in a row 200 apart and a bulb at 300; then one switched off
    // (style 32 at 0), one too dim, one out of view, a sky light, and two
    // fill lights (a point with no radius, one past 384).
    std::vector<formats::BspWorldLight> lights;
    for (int i = 0; i < 10; ++i) {
        lights.push_back(light(200.0f * static_cast<float>(i), 4000));
    }
    lights.push_back(light(300, 4000, formats::BspLightType::Point)); // 10
    lights.push_back(light(50, 4000));                                // 11: off
    lights.back().style = 32;
    lights.push_back(light(60, 200));                                // 12: too dim
    lights.push_back(light(70, 4000));                               // 13: out of view
    lights.push_back(light(80, 4000, formats::BspLightType::Sky));   // 14
    lights.push_back(light(90, 4000, formats::BspLightType::Point)); // 15: fill, no radius
    lights.back().radius = 0;
    lights.push_back(light(95, 4000, formats::BspLightType::Point)); // 16: fill, too wide
    lights.back().radius = 512;
    std::vector<float> styles(64, 1.0f);
    styles[32] = 0.0f;
    const auto seen = [](const formats::BspWorldLight& l) { return l.origin[0] != 70.0f; };
    game::ShaftLights picked;
    picked.update(lights, {0, 0, 0}, styles, seen, 0.0f);
    // Nearest first (within 128 by strength alone), eight of them.
    CHECK(picked_lights(picked) == std::vector<std::size_t>{0, 1, 10, 2, 3, 4, 5, 6});
    for (const game::ShaftLight& s : picked.lights()) {
        CHECK(s.weight == 1.0f); // The first update after reset: whole.
    }
    CHECK(picked.lights()[0].spot);
    CHECK(picked.lights()[0].cos_outer == doctest::Approx(0.5f));
    CHECK(picked.lights()[0].color[0] == doctest::Approx(1.0f));
    CHECK(!picked.lights()[2].spot);

    // The eye moves to the far end: the lamps behind fade out over half a
    // second while the new ones wait for their slots, then fade in.
    picked.update(lights, {1800, 0, 0}, styles, seen, 0.25f);
    for (const game::ShaftLight& s : picked.lights()) {
        const bool dropped = s.light == 0 || s.light == 1 || s.light == 10;
        CHECK(s.weight == doctest::Approx(dropped ? 0.5f : 1.0f));
    }
    picked.update(lights, {1800, 0, 0}, styles, seen, 0.25f);
    CHECK(picked_lights(picked) == std::vector<std::size_t>{2, 3, 4, 5, 6, 9, 8, 7});
    CHECK(picked.lights()[5].weight == doctest::Approx(0.5f));

    // A style dimmed: its colour follows. A coloured, dimmer lamp: its hue
    // (brightest channel 1) times its strength.
    styles[0] = 0.5f;
    lights[2].intensity = {1500, 1000, 500};
    picked.update(lights, {1800, 0, 0}, styles, seen, 0.25f);
    const float strength = std::sqrt((0.299f * 1500 + 0.587f * 1000 + 0.114f * 500) / 4000.0f);
    CHECK(picked.lights()[0].color[0] == doctest::Approx(strength * 0.5f));
    CHECK(picked.lights()[0].color[2] == doctest::Approx(strength * 0.5f / 3.0f));

    picked.reset();
    CHECK(picked.lights().empty());

    // A bulb straight under a spot that shines down is that one's light on
    // the ground, as under hw_cemetery_1's street lamps: no rays from there.
    // One beside it is a lamp, and so is one just under the spot.
    std::vector<formats::BspWorldLight> street(4, light(0, 4000, formats::BspLightType::Point));
    street[0].type = formats::BspLightType::Spot;
    street[1].origin = {0, 0, -103};
    street[2].origin = {40, 0, -103};
    street[3].origin = {0, 0, -10};
    picked.update(street, {0, 0, 0}, styles, [](const formats::BspWorldLight&) { return true; }, 0.0f);
    std::vector<std::size_t> lamps = picked_lights(picked);
    std::sort(lamps.begin(), lamps.end());
    CHECK(lamps == std::vector<std::size_t>{0, 2, 3});
    picked.reset();

    // With any bulb counted (the lamp streaks'), the two fill lights are lamps too.
    game::ShaftLights any(true);
    any.update(lights, {0, 0, 0}, styles, [](const formats::BspWorldLight& l) { return l.origin[0] == 90.0f || l.origin[0] == 95.0f; },
               0.0f);
    CHECK(picked_lights(any) == std::vector<std::size_t>{15, 16});
}
