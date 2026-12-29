#include "openbl/render/lamp_streaks.hpp"

#include <doctest/doctest.h>

#include <string>

using namespace openbl;

namespace {

formats::BspWorldLight lamp(float x, float intensity, formats::BspLightType type = formats::BspLightType::Spot) {
    formats::BspWorldLight l;
    l.origin = {x, 0.0f, 0.0f};
    l.intensity = {intensity, intensity, intensity};
    l.type = type;
    return l;
}

void glow(formats::BspFile& bsp, float x, const char* model = "materials/sprites/glowa.vmt",
          const char* classname = "env_sprite") {
    bsp.entities.push_back({{"classname", classname}, {"model", model}, {"origin", std::to_string(x) + " 0 4"}});
}

} // namespace

TEST_CASE("Lamp streaks: a lamp's glow is known by its sprite") {
    CHECK(render::lamp_glow("env_sprite", "materials/Sprites/GlowA.vmt"));
    CHECK(render::lamp_glow("env_sprite", "materials/sprites/streetlight3_proxyfade.vmt"));
    CHECK_FALSE(render::lamp_glow("env_sprite", "materials/sprites/volumelighta.vmt")); // Its cone of light.
    CHECK_FALSE(render::lamp_glow("env_sprite", "materials/sprites/lightningglow.vmt"));
    CHECK_FALSE(render::lamp_glow("prop_static", "materials/sprites/glowa.vmt"));
}

TEST_CASE("Lamp streaks: only lights with a glow drawn at them, each once") {
    formats::BspFile bsp;
    bsp.world_lights = {
        lamp(0.0f, 500.0f),                                     // 0: a lamp's weaker light,
        lamp(10.0f, 4000.0f),                                   // 1: and its brighter one.
        lamp(1000.0f, 4000.0f),                                 // 2: a fill light, no glow at it.
        lamp(2000.0f, 9000.0f, formats::BspLightType::Surface), // 3: a lit face, no lamp.
        lamp(3000.0f, 800.0f, formats::BspLightType::Point),    // 4: a bulb.
    };
    glow(bsp, 3040.0f); // 0: within 48 units of the bulb.
    glow(bsp, 4.0f);    // 1: the lamp's,
    glow(bsp, 6.0f);    // 2: and a second one on it.
    glow(bsp, 1049.0f); // 3: too far from the fill light.
    glow(bsp, 2000.0f); // 4: at the lit face.
    const auto glows = render::lamp_glows(bsp);
    REQUIRE(glows.size() == 2);
    CHECK(glows[0].light == 1); // By light, whatever the glows' order.
    CHECK(glows[0].entity == 1);
    CHECK(glows[0].at[0] == doctest::Approx(4.0f)); // Where the glow is, not the light.
    CHECK(glows[1].light == 4);
    CHECK(glows[1].entity == 0);
}
