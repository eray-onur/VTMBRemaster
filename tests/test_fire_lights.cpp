#include "openbl/render/fire_lights.hpp"
#include "openbl/render/light_styles.hpp"

#include <doctest/doctest.h>

#include <cmath>

using namespace openbl;

namespace {

formats::BspWorldLight lamp(float x, std::array<float, 3> colour, std::int32_t style = 0) {
    formats::BspWorldLight l;
    l.origin = {x, 0.0f, 20.0f};
    l.intensity = {colour[0], colour[1], colour[2]};
    l.type = formats::BspLightType::Point;
    l.style = style;
    l.quadratic_attn = 1.0f;
    return l;
}

formats::BspFile candles(std::size_t count) {
    formats::BspFile bsp;
    for (std::size_t i = 0; i < count; ++i) {
        const float x = static_cast<float>(i) * 100.0f;
        bsp.entities.push_back({{"classname", "env_sprite"},
                                {"model", "materials/sprites/candle.vmt"},
                                {"origin", std::to_string(x) + " 0 0"}});
        bsp.world_lights.push_back(lamp(x, {900.0f, 600.0f, 200.0f}));
    }
    return bsp;
}

const auto kAll = [](std::size_t) { return true; };
const auto kSeen = [](const formats::BspWorldLight&) { return true; };

std::size_t rows_in_use(const render::FireRows& rows) {
    std::size_t n = 0;
    while (n < render::kFireLights && rows[n * 16 + 3] > 0.0f) {
        ++n;
    }
    return n;
}

} // namespace

TEST_CASE("Fire lights: a flame's kind") {
    CHECK(render::fire_amount("env_sprite", "materials/Sprites/Candle.vmt", "") > 0.0f);
    CHECK(render::fire_amount("env_particle", "", "BarrelFireEmitter") > render::fire_amount("env_sprite", "sprites/candle.vmt", ""));
    CHECK(render::fire_amount("prop_dynamic", "models/scenery/furniture/gio_torch/skulltorch.mdl", "") > 0.0f);
    CHECK(render::fire_amount("prop_destructable", "models/scenery/fire_extinguisher.mdl", "") == 0.0f);
    CHECK(render::fire_amount("env_particle", "", "steam_emitter") == 0.0f);
}

TEST_CASE("Fire lights: the wave is within one and nothing in the mean") {
    double sum = 0.0;
    float most = 0.0f;
    for (int i = 0; i < 60000; ++i) {
        const float w = render::fire_waver(i / 60.0, 2.1f);
        sum += w;
        most = std::max(most, std::abs(w));
    }
    CHECK(most <= 1.0f);
    CHECK(most > 0.6f);
    CHECK(std::abs(sum / 60000.0) < 0.001);
}

TEST_CASE("Fire lights: only the steady, warm lights beside a fire") {
    formats::BspFile bsp = candles(1);
    bsp.world_lights.push_back(lamp(10.0f, {900.0f, 600.0f, 200.0f}, 1));  // Flickers by its style.
    bsp.world_lights.push_back(lamp(10.0f, {200.0f, 300.0f, 900.0f}));     // Blue.
    bsp.world_lights.push_back(lamp(300.0f, {900.0f, 600.0f, 200.0f}));    // Away from it.
    const render::FireLights fires(bsp);
    REQUIRE(fires.lights().size() == 1);
    CHECK(fires.lights()[0].light == 0);
}

TEST_CASE("Fire lights: the nearest eight, fading in and out") {
    const formats::BspFile bsp = candles(20);
    render::FireLights fires(bsp);
    fires.update(bsp, {0, 0, 0}, 1.0, 0.0f, kAll, kSeen);
    CHECK(rows_in_use(fires.rows()) == 8);
    CHECK(fires.lights()[0].weight == 1.0f); // The first frame shows them whole.
    // At the other end: these go out over half a second, then those come in.
    fires.update(bsp, {1900, 0, 0}, 1.1, 0.1f, kAll, kSeen);
    CHECK(fires.lights()[0].weight == doctest::Approx(0.8f));
    CHECK(fires.lights()[19].weight == 0.0f);
    for (int i = 0; i < 20; ++i) {
        fires.update(bsp, {1900, 0, 0}, 1.2 + i * 0.1, 0.1f, kAll, kSeen);
        CHECK(rows_in_use(fires.rows()) <= 8);
    }
    CHECK(fires.lights()[0].weight == 0.0f);
    CHECK(fires.lights()[19].weight == 1.0f);
    // One put out fades out.
    fires.update(bsp, {1900, 0, 0}, 4.0, 0.1f, [](std::size_t e) { return e != 19; }, kSeen);
    CHECK(fires.lights()[19].weight == doctest::Approx(0.8f));
}

TEST_CASE("Fire lights: a model's local light goes with its fire") {
    const formats::BspFile bsp = candles(2);
    render::FireLights fires(bsp);
    fires.update(bsp, {0, 0, 0}, 1.234, 0.0f, kAll, kSeen);
    render::LocalLight l;
    l.type = render::LocalLight::Type::Point;
    l.position = {100.0f, 0.0f, 20.0f};
    CHECK(render::fire_wave(fires.rows(), l) == fires.rows()[16 + 7]);
    CHECK(std::abs(render::fire_wave(fires.rows(), l)) > 0.0f);
    l.position = {150.0f, 0.0f, 20.0f};
    CHECK(render::fire_wave(fires.rows(), l) == 0.0f);
}

TEST_CASE("Light styles: the flickers eased between their steps, the strobes not") {
    const render::LightStyles styles(formats::BspFile{});
    for (const float t : {0.0f, 0.35f, 1.27f, 2.03f}) {
        const auto stepped = styles.values(t);
        const auto next = styles.values(t + 0.1f);
        const auto eased = styles.values(t, true);
        const float into = t * 10.0f - std::floor(t * 10.0f);
        CHECK(eased[1] == doctest::Approx(stepped[1] + (next[1] - stepped[1]) * into).epsilon(0.002));
        CHECK(eased[4] == stepped[4]);
        CHECK(eased[10] == stepped[10]);
        CHECK(eased[0] == 1.0f);
    }
}
