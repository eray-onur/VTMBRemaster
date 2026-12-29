#include "openbl/render/prop_lighting.hpp"

#include <doctest/doctest.h>

#include <cmath>

using namespace openbl;
using render::LocalLight;

namespace {

render::LightingInputs::Candidate lamp(float x, float brightness, std::int32_t style = 0) {
    render::LightingInputs::Candidate c;
    c.light.type = LocalLight::Type::Point;
    c.light.position = {x, 0, 0};
    c.light.color = {brightness, brightness, brightness};
    c.to_light = {1, 0, 0};
    c.arriving = c.light.color;
    c.brightness = c.strongest = brightness;
    c.style = style;
    return c;
}

std::array<float, render::LightStyles::kCount> all_on() {
    std::array<float, render::LightStyles::kCount> s{};
    s.fill(1.0f);
    return s;
}

} // namespace

TEST_CASE("Model lighting: a flickering lamp keeps its place as it goes dark") {
    render::LightingInputs in;
    in.axes = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    in.candidates = {lamp(1, 0.5f), lamp(2, 0.3f, 10), lamp(3, 0.2f)};
    auto styles = all_on();
    const render::ModelLighting on = render::resolve(in, styles);
    CHECK(on.lights[0].position[0] == 1);
    CHECK(on.lights[1].position[0] == 2);
    CHECK(on.cube.color[0][0] == doctest::Approx(0.2f));
    // Dark: the third lamp stays in the cube, and only the flickering one's light goes.
    styles[10] = 0.0f;
    const render::ModelLighting off = render::resolve(in, styles);
    CHECK(off.lights[0].position[0] == 1);
    CHECK(off.lights[1].type == LocalLight::Type::None);
    CHECK(off.cube.color[0][0] == doctest::Approx(0.2f));
    CHECK(off.folded.color[0][0] == doctest::Approx(0.7f));
    // Brighter than the first for a moment: no change of places either.
    styles[10] = 25.0f / 12.0f;
    const render::ModelLighting bright = render::resolve(in, styles);
    CHECK(bright.lights[0].position[0] == 1);
    CHECK(bright.lights[1].color[0] == doctest::Approx(0.3f * 25.0f / 12.0f));
    // A lamp switched off gives its place up.
    in.candidates[1].style = 40;
    styles[40] = 0.0f;
    const render::ModelLighting switched = render::resolve(in, styles);
    CHECK(switched.lights[1].position[0] == 3);
    CHECK(switched.cube.color[0][0] == doctest::Approx(0.0f));
}

TEST_CASE("Model lighting: a cone that passes a model by") {
    // A street lamp shining straight down (bp_hub_1's broken one), and things off to its side.
    LocalLight spot;
    spot.type = LocalLight::Type::Spot;
    spot.position = {-822, 3648, -470};
    spot.direction = {0, 0, -1};
    spot.stopdot2 = 0.2588f;
    CHECK(render::cone_misses(spot, {-136, 3824, -470}, 60));
    CHECK_FALSE(render::cone_misses(spot, {-822, 3648, -700}, 10)); // Under it.
    CHECK_FALSE(render::cone_misses(spot, {-136, 3824, -470}, 500)); // Large enough to reach into it.
    CHECK_FALSE(render::cone_misses(spot, {-822, 3648, -470}, 10)); // Round the lamp itself.
    spot.type = LocalLight::Type::Point;
    CHECK_FALSE(render::cone_misses(spot, {-136, 3824, -470}, 60));
}
