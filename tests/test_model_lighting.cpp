#include "openbl/render/eased_lighting.hpp"

#include <doctest/doctest.h>

#include <cmath>

using namespace openbl;
using render::EasedLighting;
using render::LocalLight;
using render::ModelLighting;

namespace {

LocalLight lamp(float x, float red) {
    LocalLight l;
    l.type = LocalLight::Type::Point;
    l.position = {x, 0.0f, 64.0f};
    l.color = {red, 0.5f, 0.25f};
    l.attenuation = {0.0f, 0.0f, 1.0f};
    l.range = 300.0f;
    return l;
}

ModelLighting reading(float level, const LocalLight& a, const LocalLight& b) {
    ModelLighting m;
    for (auto& face : m.cube.color) {
        face = {level, level, level};
    }
    m.folded = m.cube;
    m.lights = {a, b};
    return m;
}

// The weight a light is shown at; -1 when it is not among them.
float weight_of(const EasedLighting& shown, const LocalLight& light) {
    for (const auto& l : shown.lights) {
        if (l.light.type == light.type && l.light.position == light.position) {
            return l.weight;
        }
    }
    return -1.0f;
}

} // namespace

// docs/RENDERING.md#model-lighting
TEST_CASE("Model lighting: a reading taken at once is the reading") {
    const LocalLight a = lamp(10.0f, 1.0f), b = lamp(20.0f, 2.0f);
    EasedLighting shown;
    shown.set(reading(0.4f, a, b));
    CHECK(shown.cube.color[2][1] == 0.4f);
    CHECK(shown.lights[0].weight == 1.0f);
    CHECK(shown.lights[0].light.position == a.position);
    CHECK(shown.lights[1].weight == 1.0f);
    CHECK(shown.lights[1].light.position == b.position);
    CHECK(shown.lights[2].light.type == LocalLight::Type::None);
    CHECK(shown.lights[3].light.type == LocalLight::Type::None);
}

TEST_CASE("Model lighting: the cubes go a share of the way each step and settle in the time given") {
    const LocalLight a = lamp(10.0f, 1.0f), b = lamp(20.0f, 2.0f);
    EasedLighting shown;
    shown.set(reading(0.2f, a, b));
    const ModelLighting next = reading(1.0f, a, b);
    shown.ease(next, 0.25f);
    CHECK(shown.cube.color[0][0] == doctest::Approx(0.4f));
    CHECK(shown.folded.color[5][2] == doctest::Approx(0.4f));
    // The same lights stay as they are.
    CHECK(weight_of(shown, a) == 1.0f);
    CHECK(weight_of(shown, b) == 1.0f);
    // Steps of a 240th of a second: 95% of the way after kLightEaseTime,
    // whatever the steps' length.
    shown.set(reading(0.0f, a, b));
    for (int i = 0; i < 36; ++i) {
        shown.ease(next, render::light_ease_share(1.0f / 240.0f));
    }
    CHECK(shown.cube.color[0][0] == doctest::Approx(1.0f - std::exp(-3.0f)).epsilon(0.001));
    shown.set(reading(0.0f, a, b));
    for (int i = 0; i < 9; ++i) {
        shown.ease(next, render::light_ease_share(1.0f / 60.0f));
    }
    CHECK(shown.cube.color[0][0] == doctest::Approx(1.0f - std::exp(-3.0f)).epsilon(0.001));
    CHECK(render::light_ease_share(0.0f) == 0.0f);
    CHECK(render::light_ease_share(-1.0f) == 0.0f);
}

TEST_CASE("Model lighting: a light that is no longer one of the two fades out as the one in its place fades in") {
    const LocalLight a = lamp(10.0f, 1.0f), b = lamp(20.0f, 2.0f), c = lamp(30.0f, 3.0f);
    EasedLighting shown;
    shown.set(reading(0.2f, a, b));
    const ModelLighting next = reading(0.2f, a, c);
    shown.ease(next, 0.25f);
    CHECK(weight_of(shown, a) == 1.0f);
    CHECK(weight_of(shown, b) == doctest::Approx(0.75f));
    CHECK(weight_of(shown, c) == doctest::Approx(0.25f));
    // The two always make one light's worth between them.
    for (int i = 0; i < 10; ++i) {
        shown.ease(next, 0.25f);
        if (weight_of(shown, b) >= 0.0f) {
            CHECK(weight_of(shown, b) + weight_of(shown, c) == doctest::Approx(1.0f));
        }
    }
    // Then the old one is gone and its place free.
    for (int i = 0; i < 40; ++i) {
        shown.ease(next, 0.25f);
    }
    CHECK(weight_of(shown, b) == -1.0f);
    CHECK(weight_of(shown, c) == doctest::Approx(1.0f));
    int lit = 0;
    for (const auto& l : shown.lights) {
        lit += l.light.type != LocalLight::Type::None;
    }
    CHECK(lit == 2);
}

TEST_CASE("Model lighting: the same light at another brightness is taken as it is") {
    const LocalLight a = lamp(10.0f, 1.0f), b = lamp(20.0f, 2.0f);
    EasedLighting shown;
    shown.set(reading(0.2f, a, b));
    LocalLight dimmed = b; // A light style's flicker.
    dimmed.color = {0.5f, 0.125f, 0.0625f};
    shown.ease(reading(0.2f, a, dimmed), 0.1f);
    CHECK(weight_of(shown, b) == 1.0f);
    for (const auto& l : shown.lights) {
        if (l.light.position == b.position) {
            CHECK(l.light.color[0] == 0.5f);
        }
    }
}

TEST_CASE("Model lighting: more changes than places put the newest in the faintest's") {
    const LocalLight a = lamp(10.0f, 1.0f), b = lamp(20.0f, 2.0f), c = lamp(30.0f, 3.0f), d = lamp(40.0f, 4.0f),
                     e = lamp(50.0f, 5.0f), f = lamp(60.0f, 6.0f);
    EasedLighting shown;
    shown.set(reading(0.2f, a, b));
    shown.ease(reading(0.2f, c, d), 0.5f);
    shown.ease(reading(0.2f, c, d), 0.5f); // a and b fading at 0.25, c and d in at 0.75.
    shown.ease(reading(0.2f, e, f), 0.5f); // No place free: a and b, the fainter, give theirs.
    CHECK(weight_of(shown, a) == -1.0f);
    CHECK(weight_of(shown, b) == -1.0f);
    CHECK(weight_of(shown, c) == doctest::Approx(0.375f));
    CHECK(weight_of(shown, d) == doctest::Approx(0.375f));
    CHECK(weight_of(shown, e) == doctest::Approx(0.5f));
    CHECK(weight_of(shown, f) == doctest::Approx(0.5f));
    for (const auto& l : shown.lights) {
        CHECK(l.weight >= 0.0f);
        CHECK(l.weight <= 1.0f);
    }
}

TEST_CASE("model lighting eased: the cube's lamps come and go with the cube") {
    render::ModelLighting a, b;
    for (std::size_t i = 0; i < render::kCubeLamps; ++i) {
        a.in_cube[i] = {{static_cast<float>(i) * 100.0f, 0, 0}, {1.0f / static_cast<float>(i + 1), 0, 0}};
    }
    b.in_cube[0] = {{300, 0, 0}, {0.5f, 0, 0}}; // One of them, brighter there,
    b.in_cube[1] = {{0, 900, 0}, {0.8f, 0, 0}}; // and one that is new.
    EasedLighting shown;
    shown.set(a);
    CHECK(shown.in_cube[3].arriving[0] == 0.25f);
    shown.ease(b, 0.5f);
    CHECK(shown.in_cube[3].arriving[0] == doctest::Approx(0.375f));
    CHECK(shown.in_cube[0].arriving[0] == doctest::Approx(0.5f)); // Going.
    // The new one has the place of the faintest of those going.
    CHECK(shown.in_cube[5].position[1] == 900.0f);
    CHECK(shown.in_cube[5].arriving[0] == doctest::Approx(0.4f));
    for (int i = 0; i < 30; ++i) {
        shown.ease(b, 0.5f);
    }
    std::size_t left = 0;
    for (const render::CubeLamp& l : shown.in_cube) {
        left += l.used();
    }
    CHECK(left == 2);
}
