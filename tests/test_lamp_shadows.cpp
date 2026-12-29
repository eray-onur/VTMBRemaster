#include "test_support.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/render/lamp_caster.hpp"
#include "openbl/render/lamp_receiver.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>

using namespace openbl;

TEST_CASE("a cut-out caster's cover: its texture's alpha, the alpha test's edge brought to a half") {
    // An alpha-tested material is drawn where its alpha is at least its
    // reference. The lamp's map keeps a share of its texels for a share of
    // cover, so the edge must come out as a half: with the default
    // reference the alpha is the cover as it stands.
    CHECK(render::lamp_cutout_cover(true, 0.5f, 1.0f) == doctest::Approx(1.0f));
    // A low reference draws more of the texture: an alpha of 0.1 is the edge.
    CHECK(0.1f * render::lamp_cutout_cover(true, 0.1f, 1.0f) == doctest::Approx(0.5f));
    CHECK(0.7f * render::lamp_cutout_cover(true, 0.7f, 1.0f) == doctest::Approx(0.5f));
    // A reference of nothing (or past one) is held to 0.05 and 1.
    CHECK(render::lamp_cutout_cover(true, 0.0f, 1.0f) == doctest::Approx(10.0f));
    CHECK(render::lamp_cutout_cover(true, 3.0f, 1.0f) == doctest::Approx(0.5f));
    // A translucent material covers by its alpha as it is, whatever its reference.
    CHECK(render::lamp_cutout_cover(false, 0.1f, 1.0f) == doctest::Approx(1.0f));
    // The material's own alpha ($alpha) thins either.
    CHECK(render::lamp_cutout_cover(false, 0.5f, 0.25f) == doctest::Approx(0.25f));
    CHECK(render::lamp_cutout_cover(true, 0.5f, 0.5f) == doctest::Approx(0.5f));
}

TEST_CASE("the lamp casters' push constants are the shader's block") {
    // shaders/lamp_shadow.hlsl: the matrix, then four float4 (cover, nearest,
    // push and its share; the texture transform's two rows; the lamp).
    CHECK(sizeof(render::LampCasterConstants) == 128);
    CHECK(offsetof(render::LampCasterConstants, cover) == 64);
    CHECK(offsetof(render::LampCasterConstants, nearest) == 68);
    CHECK(offsetof(render::LampCasterConstants, push) == 72);
    CHECK(offsetof(render::LampCasterConstants, push_share) == 76);
    CHECK(offsetof(render::LampCasterConstants, transform_u) == 80);
    CHECK(offsetof(render::LampCasterConstants, transform_v) == 96);
    CHECK(offsetof(render::LampCasterConstants, lamp) == 112);
    const render::LampCasterConstants none;
    CHECK(none.cover == 1.0f);
    CHECK(none.push == 0.0f); // A prop is drawn where it is.
    CHECK(none.transform_u[0] == 1.0f);
    CHECK(none.transform_v[1] == 1.0f);
}

namespace {
// A casting lamp's rows as LampShadows::draw fills them: `vp` row-major.
void set_lamp(render::LampRows& rows, std::size_t lamp, const std::array<float, 16>& vp, const formats::Vec3& origin,
              float reach, float weight) {
    float* r = rows.data() + lamp * render::kLampRows * 4;
    std::copy(vp.begin(), vp.end(), r);
    r[16] = origin[0];
    r[17] = origin[1];
    r[18] = origin[2];
    r[19] = reach;
    r[23] = weight;
    r[32] = 0.25f;
    r[33] = 4.5f;
}
render::LocalLight light_at(render::LocalLight::Type type, const formats::Vec3& position) {
    render::LocalLight l;
    l.type = type;
    l.position = position;
    return l;
}
} // namespace

TEST_CASE("a model's local light is a casting lamp by its place") {
    using render::LocalLight;
    render::LampRows rows{};
    const std::array<float, 16> any{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    set_lamp(rows, 1, any, {100.0f, 200.0f, 300.0f}, 600.0f, 1.0f);
    set_lamp(rows, 2, any, {-50.0f, 0.0f, 80.0f}, 400.0f, 0.4f);
    set_lamp(rows, 3, any, {9.0f, 9.0f, 9.0f}, 400.0f, 0.0f); // Faded out: it casts nothing.
    CHECK(render::lamp_of(rows, light_at(LocalLight::Type::Point, {100.0f, 200.0f, 300.0f})) == 1);
    CHECK(render::lamp_of(rows, light_at(LocalLight::Type::Spot, {-50.0f, 0.0f, 80.0f})) == 2);
    // A light two units from a lamp is another light.
    CHECK(render::lamp_of(rows, light_at(LocalLight::Type::Point, {100.0f, 202.0f, 300.0f})) == -1);
    // The sun and an unused slot are no lamp, wherever their place says.
    CHECK(render::lamp_of(rows, light_at(LocalLight::Type::Directional, {100.0f, 200.0f, 300.0f})) == -1);
    CHECK(render::lamp_of(rows, light_at(LocalLight::Type::None, {100.0f, 200.0f, 300.0f})) == -1);
    CHECK(render::lamp_of(rows, light_at(LocalLight::Type::Point, {9.0f, 9.0f, 9.0f})) == -1);
    // The first slot's rows are empty: a light at the origin is not that lamp.
    CHECK(render::lamp_of(rows, light_at(LocalLight::Type::Point, {0.0f, 0.0f, 0.0f})) == -1);

    // A prop's tag: two bits a lamp, 1 + which of its two lights.
    render::ModelLighting lighting;
    lighting.lights[0] = light_at(LocalLight::Type::Spot, {-50.0f, 0.0f, 80.0f});
    lighting.lights[1] = light_at(LocalLight::Type::Point, {100.0f, 200.0f, 300.0f});
    CHECK(render::lamp_tag(rows, lighting) == ((2u << 2) | (1u << 4)));
    lighting.lights[1] = light_at(LocalLight::Type::Point, {0.0f, 0.0f, 0.0f});
    CHECK(render::lamp_tag(rows, lighting) == (1u << 4));
    CHECK(render::lamp_tag(render::LampRows{}, lighting) == 0u);

    // What the tags depend on: the casting lamps' places.
    const render::LampPlaces places = render::lamp_places(&rows);
    CHECK(places[4] == 100.0f);
    CHECK(places[7] == 1.0f);
    CHECK(places[11] == 1.0f);
    CHECK(places[15] == 0.0f);
    CHECK(render::lamp_places(nullptr) == render::LampPlaces{});
    render::LampRows moved = rows;
    moved[1 * render::kLampRows * 4 + 16] = 101.0f;
    CHECK(render::lamp_places(&moved) != places);
    // A lamp's fade alone leaves them as they are.
    render::LampRows faded = rows;
    faded[2 * render::kLampRows * 4 + 23] = 0.9f;
    CHECK(render::lamp_places(&faded) == places);
}

TEST_CASE("a character's lamp rows give the lamp's view from the model's own space") {
    using render::LocalLight;
    render::LampRows rows{};
    // A view and projection of no special kind, row-major.
    const std::array<float, 16> vp{0.3f, -1.1f, 0.2f, 40.0f, 0.9f, 0.1f, -0.4f, -12.0f,
                                   0.0f, 0.0f,  0.5f, 3.0f,  0.6f, 0.2f, 0.7f,  250.0f};
    set_lamp(rows, 2, vp, {10.0f, 20.0f, 30.0f}, 700.0f, 0.75f);
    // The model turned a quarter about z and moved (column-major).
    const std::array<float, 16> model{0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 5, -7, 11, 1};
    std::array<LocalLight, 4> lights;
    lights[1] = light_at(LocalLight::Type::Point, {10.0f, 20.0f, 30.0f});
    lights[3] = light_at(LocalLight::Type::Point, {10.0f, 20.0f, 30.0f}); // The same lamp again: the first counts.
    const std::array<int, render::kLampMaps> of = render::lamps_lights(rows, lights);
    CHECK(of == std::array<int, render::kLampMaps>{-1, -1, 1, -1});
    const auto out = render::lamp_receiver_rows(rows, model, of);
    const std::array<float, 3> p{3.0f, -2.0f, 6.0f};
    const std::array<float, 4> world{-p[1] + 5.0f, p[0] - 7.0f, p[2] + 11.0f, 1.0f};
    const std::size_t from[3] = {0, 1, 3}; // Clip x, y and w.
    for (std::size_t k = 0; k < 3; ++k) {
        float want = 0.0f;
        for (std::size_t i = 0; i < 4; ++i) {
            want += vp[from[k] * 4 + i] * world[i];
        }
        const float* r = out.data() + 2 * 16 + k * 4;
        CHECK(r[0] * p[0] + r[1] * p[1] + r[2] * p[2] + r[3] == doctest::Approx(want));
    }
    // Then the projection's two, the reach and the weight; and which light it is, from 1.
    CHECK(out[2 * 16 + 12] == 0.25f);
    CHECK(out[2 * 16 + 13] == 4.5f);
    CHECK(out[2 * 16 + 14] == 700.0f);
    CHECK(out[2 * 16 + 15] == 0.75f);
    CHECK(out[64 + 2] == 2.0f);
    // The lamps that are none of its lights: nothing, so the shader reads no map.
    for (std::size_t j : {std::size_t{0}, std::size_t{1}, std::size_t{3}}) {
        CHECK(out[j * 16 + 15] == 0.0f);
        CHECK(out[64 + j] == 0.0f);
    }
    // A turn leaves the rows' lengths: the shader takes a texel's width
    // from the x row's, and the lamp's view axis from the w row's.
    const auto length3 = [](const float* r) { return std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]); };
    CHECK(length3(out.data() + 2 * 16) == doctest::Approx(length3(vp.data())));
    CHECK(length3(out.data() + 2 * 16 + 8) == doctest::Approx(length3(vp.data() + 12)));
}

TEST_CASE("a lamp's distance to a prop is to its surface") {
    const glm::vec3 a(0.0f, 0.0f, 0.0f), b(10.0f, 0.0f, 0.0f), c(0.0f, 10.0f, 0.0f);
    const auto is = [&](const glm::vec3& p, const glm::vec3& want) {
        const glm::vec3 got = p + render::to_triangle(p, a, b, c);
        INFO(p.x, " ", p.y, " ", p.z, " to ", got.x, " ", got.y, " ", got.z);
        CHECK(glm::length(got - want) < 1e-4f);
    };
    is({2.0f, 3.0f, 5.0f}, {2.0f, 3.0f, 0.0f});  // Its face.
    is({4.0f, -3.0f, 1.0f}, {4.0f, 0.0f, 0.0f}); // Its edges.
    is({-3.0f, 6.0f, 1.0f}, {0.0f, 6.0f, 0.0f});
    is({8.0f, 8.0f, 2.0f}, {5.0f, 5.0f, 0.0f});
    is({-1.0f, -2.0f, 3.0f}, a); // Its corners.
    is({14.0f, -1.0f, 0.0f}, b);
    is({-1.0f, 14.0f, 0.0f}, c);
    // One of no area gives a number still.
    const glm::vec3 flat = render::to_triangle({1.0f, 2.0f, 2.0f}, a, a, a);
    CHECK(glm::length(flat) == doctest::Approx(3.0f));
    const glm::vec3 line = render::to_triangle({5.0f, 4.0f, 3.0f}, a, b, a);
    CHECK(std::isfinite(glm::length(line)));
}

TEST_CASE("a lamp's own post casts nothing from it, and what lies before it does") {
    const glm::vec3 down(0.0f, 0.0f, -1.0f), out(0.0f, 1.0f, 0.0f);
    CHECK(render::lamps_own({0.0f, 0.0f, -15.0f}, down));       // Its fixture, on whichever side.
    CHECK(render::lamps_own({15.0f, -13.0f, 0.0f}, down));      // The tutorial's telegraph pole, level with the lamp.
    CHECK(render::lamps_own({0.0f, 40.0f, 10.0f}, down));       // Above it, to one side.
    CHECK_FALSE(render::lamps_own({0.0f, 0.0f, -20.0f}, down)); // A table under its bulb.
    CHECK_FALSE(render::lamps_own({20.0f, 0.0f, -30.0f}, down)); // A rail below and to one side.
    CHECK_FALSE(render::lamps_own({50.0f, 0.0f, 0.0f}, down));  // Farther off.
    // Beside it is by the way the lamp's map looks.
    CHECK_FALSE(render::lamps_own({0.0f, 30.0f, 0.0f}, out));
    CHECK(render::lamps_own({0.0f, 0.0f, -30.0f}, out));
}

TEST_CASE("a scene's actor holds what touches the box round them") {
    const render::ActorBox actors[] = {{{0, 0, 0}, {30, 30, 80}}, {{200, 0, 0}, {230, 30, 80}}};
    CHECK(render::touches_actor({25, 10, 40}, {90, 20, 60}, actors));  // A sword out of the hand's side.
    CHECK(render::touches_actor({190, 10, 40}, {205, 20, 60}, actors)); // The other's.
    CHECK_FALSE(render::touches_actor({60, 10, 40}, {90, 20, 60}, actors)); // Between them.
    CHECK_FALSE(render::touches_actor({10, 10, 90}, {20, 20, 95}, actors)); // Over a head.
    CHECK_FALSE(render::touches_actor({25, 10, 40}, {90, 20, 60}, {}));     // No scene plays.
}

TEST_CASE("Lamp shadows integration: what scenes put in a hand is told from their other props by its size") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    const auto held = [&](const char* path) {
        const formats::MdlFile mdl = formats::parse_mdl(*gfs.read(path));
        std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (const auto& part : mdl.body_parts) {
            for (const auto& model : part.models) {
                for (const auto& v : model.vertices) {
                    for (std::size_t k = 0; k < 3; ++k) {
                        lo[k] = std::min(lo[k], v.position[k]);
                        hi[k] = std::max(hi[k], v.position[k]);
                    }
                }
            }
        }
        const std::array<float, 3> half{(hi[0] - lo[0]) / 2, (hi[1] - lo[1]) / 2, (hi[2] - lo[2]) / 2};
        return render::held_size(half);
    };
    // Every one-bone prop the maps' scenes move.
    for (const char* path : {"models/cinematic/Santa_Monica/Courtroom/Cin_Sheriff_Sword.mdl",
                             "models/cinematic/Santa_Monica/Courtroom/Cin_Stake.mdl",
                             "models/cinematic/Santa_Monica/Courtroom/Cin_Cigar.mdl",
                             "models/cinematic/Santa_Monica/Haven/Cin_Stake.mdl",
                             "models/cinematic/Santa_Monica/Haven/Cin_Wineglass.mdl",
                             "models/cinematic/Masquerade/sword.mdl", "models/cinematic/LA/Chambers/beatdown_ankh.mdl",
                             "models/cinematic/LA/Chambers/Cin_Kuei_Jin_Cigarette.mdl",
                             "models/cinematic/LA/Chambers/Cin_Sarcophagus_KEY.mdl",
                             "models/cinematic/LA/Epilogue/Epilogue_Cigar.mdl",
                             "models/cinematic/LA/NinesIntro/ninesintro_part1_grenade.mdl"}) {
        CHECK_MESSAGE(held(path), std::string(path));
    }
    for (const char* path : {"models/cinematic/LA/Chambers/Cin_Sarcophagus.mdl",
                             "models/cinematic/LA/NinesIntro/ninesintro_part1_taxi.mdl",
                             "models/cinematic/Warehouse/CamWarehouse_Cart.mdl",
                             "models/scenery/vehicles/paneltruck/animatic_truckclean.mdl"}) {
        CHECK_MESSAGE(!held(path), std::string(path));
    }
}
