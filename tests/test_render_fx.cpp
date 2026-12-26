#include "openbl/formats/bsp.hpp"
#include "openbl/sim/render_fx.hpp"
#include "openbl/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>

using namespace openbl;

// docs/RENDERING.md#render-keys: a model's rendermode, renderfx, renderamt
// and rendercolor, as client.dll draws by them (GetFxBlend 0x100a1400, the
// opaque pass 0x10199e1f, the translucent one 0x1019a223).
TEST_CASE("Render keys: the blend a model is drawn with") {
    using sim::fx_blend;
    using sim::model_look;
    const std::array<int, 3> white{255, 255, 255};
    // No effect: whole in the normal mode whatever its amount, the amount in
    // any other.
    CHECK(fx_blend(0, 0, 100, 3.0, 7) == 255);
    CHECK(fx_blend(2, 0, 100, 3.0, 7) == 100);
    CHECK(model_look(0, 0, 100, white, 3.0, 7) == sim::ModelLook{});
    CHECK(model_look(2, 0, 0, white, 3.0, 7).drawn == false);
    CHECK(model_look(2, 0, 51, white, 3.0, 7).alpha == doctest::Approx(0.2f));
    // The fades step from the first frame: in the normal mode, which draws
    // only what is whole, nothing is ever drawn (the Unofficial Patch's
    // unseen switches and tables).
    CHECK_FALSE(model_look(0, 6, 255, white, 0.0, 1).drawn);
    CHECK_FALSE(model_look(0, 5, 255, white, 0.0, 1).drawn);
    CHECK_FALSE(model_look(0, 6, 255, white, 30.0, 1).drawn);
    // In another mode it fades out: 4 a step and gone in 64, or 1 a step.
    const sim::ModelLook half = model_look(2, 6, 255, white, 0.5, 1);
    CHECK(half.drawn);
    CHECK(half.alpha == doctest::Approx((255 - 4 * 31) / 255.0f));
    CHECK_FALSE(model_look(2, 6, 255, white, 2.0, 1).drawn);
    CHECK(model_look(2, 5, 255, white, 2.0, 1).drawn);
    CHECK_FALSE(model_look(2, 5, 255, white, 5.0, 1).drawn);
    // Fading in: there once it is whole.
    CHECK_FALSE(model_look(0, 8, 0, white, 0.5, 1).drawn);
    CHECK(model_look(0, 8, 0, white, 2.0, 1).drawn);
    CHECK(model_look(0, 8, 255, white, 0.0, 1).drawn);
    // A flicker is all or nothing, about half of the time each.
    int on = 0;
    for (int i = 0; i < 600; ++i) {
        const sim::ModelLook k = model_look(0, 13, 255, white, i / 60.0, 5);
        on += k.drawn ? 1 : 0;
        CHECK(k.alpha == 1.0f);
    }
    CHECK(on > 200);
    CHECK(on < 400);
    // A wide pulse swings 64 either way of the amount.
    int lo = 255, hi = 0;
    for (int i = 0; i < 600; ++i) {
        const int b = fx_blend(2, 3, 128, i / 60.0, 0);
        lo = std::min(lo, b);
        hi = std::max(hi, b);
    }
    CHECK(lo >= 64);
    CHECK(lo < 70);
    CHECK(hi > 186);
    CHECK(hi <= 192);
    // The colour is the lighting's factor in every mode.
    CHECK(model_look(0, 0, 255, {155, 55, 0}, 0.0, 0).color == std::array<float, 3>{155 / 255.0f, 55 / 255.0f, 0.0f});
}

TEST_CASE("Render keys: read from a model entity, changed by the Color input") {
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"(
{ "classname" "worldspawn" }
{ "classname" "prop_dynamic" "targetname" "plain" "model" "models/a.mdl" "renderamt" "100" }
{ "classname" "prop_dynamic" "targetname" "unseen" "model" "models/a.mdl" "renderfx" "6" }
{ "classname" "prop_dynamic" "targetname" "red" "model" "models/a.mdl" "rendercolor" "155 55 55" }
{ "classname" "prop_dynamic" "targetname" "glassy" "model" "models/a.mdl" "rendermode" "2" "renderamt" "128" }
{ "classname" "env_sprite" "targetname" "sprite" "model" "sprites/glow.vmt" "rendermode" "5" "rendercolor" "255 0 0" }
)");
    sim::World world(bsp);
    world.start();
    const auto of = [&](const char* name) -> const sim::Entity& { return *world.entity(world.find(name).at(0)); };
    // An amount alone changes nothing in the normal mode; a sprite is not a model.
    CHECK_FALSE(sim::has_render_keys(of("plain")));
    CHECK_FALSE(sim::has_render_keys(of("sprite")));
    REQUIRE(sim::has_render_keys(of("unseen")));
    CHECK_FALSE(sim::model_look(of("unseen"), 1.0).drawn);
    REQUIRE(sim::has_render_keys(of("red")));
    const sim::ModelLook red = sim::model_look(of("red"), 1.0);
    CHECK(red.drawn);
    CHECK(red.alpha == 1.0f);
    CHECK(red.color[0] == doctest::Approx(155 / 255.0f));
    CHECK(red.color[1] == doctest::Approx(55 / 255.0f));
    REQUIRE(sim::has_render_keys(of("glassy")));
    CHECK(sim::model_look(of("glassy"), 1.0).alpha == doctest::Approx(128 / 255.0f));
    // Color makes a plain model one of them; Alpha shows only out of the normal mode.
    const sim::EntityId plain = world.find("plain").at(0);
    REQUIRE(world.fire_input(plain, "Color", "0 128 255", sim::kNoEntity, sim::kNoEntity));
    world.advance(0.1);
    REQUIRE(sim::has_render_keys(of("plain")));
    CHECK(sim::model_look(of("plain"), 1.0).color == std::array<float, 3>{0.0f, 128 / 255.0f, 1.0f});
    CHECK(sim::model_look(of("plain"), 1.0).alpha == 1.0f);
    REQUIRE(world.fire_input(world.find("glassy").at(0), "Alpha", "51", sim::kNoEntity, sim::kNoEntity));
    world.advance(0.1);
    CHECK(sim::model_look(of("glassy"), 1.0).alpha == doctest::Approx(0.2f));
}
