// The shadows of flashes (render/flash_shadow.hpp, shaders/flash_shadow.hlsli)
// and what a model takes of a light (render/prop_lighting.hpp).
#include <doctest/doctest.h>

#include "openbl/render/dynamic_light.hpp"
#include "openbl/render/flash_shadow.hpp"
#include "openbl/render/lamp_caster.hpp"
#include "openbl/render/prop_lighting.hpp"

#include <array>
#include <cmath>

using namespace openbl;

TEST_CASE("six views: a point lies in its view's picture where the view draws it") {
    for (const render::SixViews& views : {render::kFlashViews, render::bulb_views(700.0f)}) {
    CAPTURE(views.face);
    const float side = static_cast<float>(views.face);
    const formats::Vec3 from{120.0f, -45.0f, 300.0f};
    for (int i = 0; i < 400; ++i) {
        // Directions all round, never on a view's edge exactly.
        const float z = -0.995f + 1.99f * (static_cast<float>(i) + 0.5f) / 400.0f, turn = 2.399963f * static_cast<float>(i) + 0.01f;
        const float flat = std::sqrt(1.0f - z * z), far = 10.0f + static_cast<float>(i % 37) * 9.0f;
        const std::array<float, 3> v{flat * std::cos(turn) * far, flat * std::sin(turn) * far, z * far};
        const render::SixPlace p = render::six_place(views, v);
        const auto m = render::six_view(views, p.face, from);
        const float w[4] = {from[0] + v[0], from[1] + v[1], from[2] + v[2], 1.0f};
        float clip[4] = {};
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                clip[r] += m[static_cast<std::size_t>(c * 4 + r)] * w[c];
            }
        }
        CHECK(clip[3] == doctest::Approx(p.depth).epsilon(1e-3));
        CHECK((clip[0] / clip[3] * 0.5f + 0.5f) * side == doctest::Approx(p.x).epsilon(2e-3));
        CHECK((clip[1] / clip[3] * 0.5f + 0.5f) * side == doctest::Approx(p.y).epsilon(2e-3));
        CHECK(p.x >= views.rim - 0.01f);
        CHECK(p.x <= side - views.rim + 0.01f);
        // The depth is reversed, and gives the distance back.
        const float stored = clip[2] / clip[3];
        CHECK(stored > 0.0f);
        CHECK(stored < 1.0f);
        CHECK(render::six_distance(views, stored) == doctest::Approx(p.depth).epsilon(1e-2));
        // The view is one that draws a small box there, and the one behind it is not.
        const formats::Vec3 lo{w[0] - 1, w[1] - 1, w[2] - 1}, hi{w[0] + 1, w[1] + 1, w[2] + 1};
        CHECK(render::six_sees(views, p.face, from, lo, hi));
        CHECK_FALSE(render::six_sees(views, p.face ^ 1u, from, lo, hi));
    }
    // A box round the light is in every view.
    for (std::size_t face = 0; face < 6; ++face) {
        CHECK(render::six_sees(views, face, from, {110, -55, 290}, {130, -35, 310}));
    }
    }
}

TEST_CASE("a lamp's map: a bulb's two layers of views and a flash's lie apart") {
    // (LampShadows' target: 2048 wide, 1792 high; here in squares of 256.)
    std::array<std::array<bool, 8>, 7> taken{};
    const auto take = [&](const std::array<std::uint32_t, 2>& corner, std::uint32_t side) {
        for (std::uint32_t y = corner[1] / 256; y < (corner[1] + side) / 256; ++y) {
            for (std::uint32_t x = corner[0] / 256; x < (corner[0] + side) / 256; ++x) {
                REQUIRE(y < taken.size());
                REQUIRE(x < taken[y].size());
                CHECK_FALSE(taken[y][x]);
                taken[y][x] = true;
            }
        }
    };
    for (std::size_t face = 0; face < 6; ++face) {
        take(render::bulb_corner(0, face), render::kBulbFace);
        take(render::bulb_corner(1, face), render::kBulbFace);
        take(render::flash_corner(face), render::kFlashFace);
    }
}

TEST_CASE("flash shadows: the two nearest flashes cast, the same map in both lists") {
    render::DynamicLights lights;
    lights.add({500, 0, 0}, 255, 192, 64, 10, 100, 1, 0, 0, 1).casts = true;
    lights.add({100, 0, 0}, 255, 192, 64, 10, 100, 1, 0, 0, 2); // A lamp: it casts none.
    lights.add({300, 0, 0}, 255, 192, 64, 10, 100, 1, 0, 0, 3).casts = true;
    render::DynamicLight& last = lights.add({200, 0, 0}, 255, 192, 64, 10, 100, 1, 0, 0, 4);
    last.casts = true;
    last.shooter = 7;
    last.world = false; // On the models alone.
    const std::array<float, 3> eye{0, 0, 0};
    auto world = lights.at(0.5f, eye, render::DynamicLights::Lit::World);
    auto models = lights.at(0.5f, eye, render::DynamicLights::Lit::Models);
    const auto cast = render::cast_flashes(world, models, render::kFlashMaps, eye);
    REQUIRE(cast.size() == 2);
    CHECK(cast[0].origin[0] == 200.0f);
    CHECK(cast[0].shooter == 7);
    CHECK(cast[1].origin[0] == 300.0f);
    REQUIRE(world.size() == 3);
    REQUIRE(models.size() == 4);
    for (const auto* list : {&world, &models}) {
        for (const render::DynamicLight& l : *list) {
            CHECK(l.shadow == (l.origin[0] == 200.0f ? 1 : l.origin[0] == 300.0f ? 2 : 0));
        }
    }
    // The shaders are told.
    const auto rows = render::pack_dynamic_lights(&models, 1.0f);
    CHECK(rows[render::kDynamicLightShadowFloat] == 0.0f); // The lamp at 100 is the nearest.
    CHECK(rows[render::kDynamicLightFloats + render::kDynamicLightShadowFloat] == 1.0f);
}

TEST_CASE("model light: too much of it comes down with its hue kept") {
    const auto same = render::held_model_light({4.0f, 1.0f, 0.5f});
    CHECK(same[0] == 4.0f);
    CHECK(same[2] == 0.5f);
    // A muzzle flash at the mouth: 255, 192, 64 times 2^10 over 255.
    const auto held = render::held_model_light({1024.0f, 771.0f, 257.0f});
    CHECK(held[0] == doctest::Approx(std::pow(2.0f, 2.2f)).epsilon(1e-4));
    CHECK(held[1] / held[0] == doctest::Approx(771.0f / 1024.0f));
    CHECK(held[2] / held[0] == doctest::Approx(257.0f / 1024.0f));
}
