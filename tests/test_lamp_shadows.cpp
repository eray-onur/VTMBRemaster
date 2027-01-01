#include "test_support.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/draw_order.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/vtx.hpp"
#include "openbl/render/baked_props.hpp"
#include "openbl/render/lamp_caster.hpp"
#include "openbl/render/lamp_receiver.hpp"
#include "openbl/render/light_walls.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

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
    // One whose light is in the prop's ambient cube alone: 3. A local light's own tag stands.
    lighting.in_cube[0] = {{100.0f, 200.0f, 300.0f}, {0.2f, 0.1f, 0.0f}};
    lighting.in_cube[1] = {{-50.0f, 0.0f, 80.0f}, {0.2f, 0.1f, 0.0f}};
    CHECK(render::lamp_tag(rows, lighting) == ((3u << 2) | (1u << 4)));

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
    // The lamp's place in the model's space, and no light of its in the cube.
    const float* place = out.data() + 68 + 2 * 8;
    CHECK(place[0] == doctest::Approx(27.0f));
    CHECK(place[1] == doctest::Approx(-5.0f));
    CHECK(place[2] == doctest::Approx(19.0f));
    CHECK(place[3] == 0.0f);
    {
        // A bulb in the cube alone: its rows, the reach negative, and its light there.
        render::LampRows bulb{};
        set_lamp(bulb, 1, vp, {10.0f, 20.0f, 30.0f}, 700.0f, 0.75f);
        bulb[1 * render::kLampRows * 4 + 27] = 2.0f;
        render::CubeLampList in_cube{};
        in_cube[3] = {{10.0f, 20.0f, 30.0f}, {0.5f, 0.25f, 0.125f}};
        const auto cube = render::lamp_receiver_rows(bulb, model, {-1, -1, -1, -1}, in_cube);
        CHECK(cube[1 * 16 + 14] == -700.0f);
        CHECK(cube[1 * 16 + 15] == 0.75f);
        CHECK(cube[64 + 1] == 0.0f);
        const float* c = cube.data() + 68 + 1 * 8;
        CHECK(c[0] == doctest::Approx(27.0f));
        CHECK(c[3] == 1.0f);
        CHECK(c[4] == 0.5f);
        CHECK(c[6] == 0.125f);
        CHECK(cube[68 + 2 * 8 + 3] == 0.0f);
    }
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

namespace {

// A floor at z = 0, 256 units a side with a luxel every 16, and a lamp 200
// units over its middle, whose light the lightmap has everywhere but within
// `dark` units of the middle (each way).
formats::BspFile lit_floor(float dark) {
    formats::BspFile bsp;
    bsp.planes.push_back({{0, 0, 1}, 0, 2});
    bsp.vertices = {{0, 0, 0}, {256, 0, 0}, {256, 256, 0}, {0, 256, 0}};
    bsp.edges = {{0, 0}, {0, 1}, {1, 2}, {2, 3}, {3, 0}};
    bsp.surf_edges = {1, 2, 3, 4};
    formats::BspTexInfo texinfo;
    texinfo.lightmap_vecs = {{{1.0f / 16, 0, 0, 0}, {0, 1.0f / 16, 0, 0}}};
    bsp.texinfos.push_back(texinfo);
    formats::BspFace face;
    face.num_edges = 4;
    face.styles.fill(255);
    face.styles[0] = 0;
    face.light_offset = 0;
    face.lightmap_size = {16, 16};
    bsp.faces.push_back(face);
    formats::BspNode node;
    node.children = {-1, -2};
    node.num_faces = 1;
    bsp.nodes.push_back(node);
    bsp.leafs.resize(2);
    bsp.leafs[1].contents = formats::contents::Solid;
    bsp.models.emplace_back();
    formats::BspWorldLight lamp;
    lamp.origin = {128, 128, 200};
    lamp.intensity = {40000, 40000, 40000}; // 1 straight below it.
    lamp.quadratic_attn = 1;
    bsp.world_lights.push_back(lamp);
    for (int y = 0; y < 17; ++y) {
        for (int x = 0; x < 17; ++x) {
            const float dx = static_cast<float>(x) * 16 - 128, dy = static_cast<float>(y) * 16 - 128;
            const float d = std::sqrt(dx * dx + dy * dy + 200 * 200);
            const float light = std::abs(dx) <= dark && std::abs(dy) <= dark ? 0.0f : 40000 * (200 / d) / (d * d);
            const auto value = static_cast<std::byte>(static_cast<int>(light * 255.0f));
            bsp.lighting.insert(bsp.lighting.end(), {value, value, value, std::byte{0}});
        }
    }
    return bsp;
}

// A plate 60 units a side in its own space, and where it lies.
const std::vector<formats::Vec3> kPlate{{-30, -30, 0}, {30, -30, 0}, {30, 30, 0}, {-30, 30, 0}};
const std::vector<std::uint32_t> kPlateTriangles{0, 1, 2, 0, 2, 3};
std::array<float, 16> at(float x, float y, float z) {
    return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1};
}

} // namespace

TEST_CASE("whether the lightmap holds a prop's shadow is read from the light behind it") {
    const auto shade = [](const formats::BspFile& bsp, float z) {
        return render::prop_shade(bsp, bsp.world_lights[0], 600.0f, kPlate, kPlateTriangles, at(128, 128, z));
    };
    // Half way up it shades 60 units each way.
    const render::PropShade lit = shade(lit_floor(-1), 100);
    CHECK(lit.seen == 24);
    CHECK(lit.dark == 0);
    CHECK_FALSE(lit.baked(false));
    const render::PropShade baked = shade(lit_floor(64), 100);
    CHECK(baked.seen == 24);
    CHECK(baked.dark == 24);
    CHECK(baked.baked(false));
    CHECK(baked.baked(true));
    // Under the floor: a wall before it, nothing to judge by, so it casts.
    const render::PropShade under = shade(lit_floor(64), -20);
    CHECK(under.seen == 0);
    CHECK_FALSE(under.baked(false));
    // Behind it less than half of the light is a shadow, more is none.
    formats::BspFile dim = lit_floor(-1);
    dim.world_lights[0].intensity = {100000, 100000, 100000}; // The lamp's share: 0.4.
    CHECK(shade(dim, 100).dark == 24);
    dim.world_lights[0].intensity = {60000, 60000, 60000}; // 0.67.
    CHECK(shade(dim, 100).dark == 0);
}

TEST_CASE("a lamp's light is told by its colour, not by how bright the place is") {
    // The pavement before the arcade in Clan Quest Mod's sm_pier_1, under an
    // orange street lamp: lit by it; and in the porch's baked shadow, where
    // the white lamps over the windows make it as bright.
    CHECK(render::reached_share({0.31f, 0.19f, 0.07f}, {0.29f, 0.16f, 0.01f}) > 1.0f);
    CHECK(render::reached_share({0.13f, 0.15f, 0.21f}, {0.28f, 0.16f, 0.01f}) < 0.5f);
    // What the lamp has next to none of says nothing.
    CHECK(render::reached_share({0.3f, 0.17f, 0.0f}, {0.3f, 0.17f, 0.01f}) == doctest::Approx(1.0f));
    CHECK(render::reached_share({0.2f, 0.2f, 0.2f}, {0.4f, 0.4f, 0.4f}) == doctest::Approx(0.5f));
}

TEST_CASE("a prop whose shadow was to be baked needs less of it dark than one flagged to have none") {
    const auto baked = [](std::uint32_t dark, std::uint32_t seen, bool no_shadow) {
        render::PropShade s;
        s.dark = dark;
        s.seen = seen;
        return s.baked(no_shadow);
    };
    CHECK(baked(12, 24, false)); // Half.
    CHECK_FALSE(baked(11, 24, false));
    CHECK(baked(18, 24, true)); // Three quarters.
    CHECK_FALSE(baked(17, 24, true));
    CHECK_FALSE(baked(3, 3, false)); // Too few to tell.
}

TEST_CASE("Lamp shadows integration: the game's maps hold some of their props' shadows and not others") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    // Over a map's props whose model's name has `name`, not flagged to have
    // none, and its lamps: how many shadows the light holds, of how many judged.
    const auto count = [&](const char* map, const char* name) {
        const formats::BspFile bsp = formats::parse_bsp(*gfs.read(map));
        std::array<int, 2> out{};
        for (const formats::BspStaticProp& prop : bsp.static_props) {
            const std::string path = formats::normalize_game_path(bsp.static_prop_models[prop.model]);
            if (path.find(name) == std::string::npos || (prop.flags & formats::kStaticPropNoShadow)) {
                continue;
            }
            const formats::MdlFile mdl = formats::parse_mdl(*gfs.read(path));
            const formats::VtxFile vtx = formats::parse_vtx(*gfs.read(path.substr(0, path.size() - 4) + ".dx80.vtx"));
            const auto& model = mdl.body_parts.at(0).models.at(0);
            std::vector<formats::Vec3> positions;
            for (const auto& v : model.vertices) {
                positions.push_back(v.position);
            }
            std::vector<std::uint32_t> indices;
            const auto& meshes = vtx.body_parts.at(0).models.at(0).lods.at(0).meshes;
            for (std::size_t m = 0; m < meshes.size() && m < model.meshes.size(); ++m) {
                for (const auto t : meshes[m].triangles()) {
                    indices.push_back(t + model.meshes[m].vertex_offset);
                }
            }
            const float yaw = prop.angles[1] * 3.14159265f / 180.0f;
            const float c = std::cos(yaw), s = std::sin(yaw);
            const std::array<float, 16> place{c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, prop.origin[0], prop.origin[1],
                                              prop.origin[2], 1};
            for (const formats::BspWorldLight& lamp : bsp.world_lights) {
                if (lamp.type != formats::BspLightType::Point && lamp.type != formats::BspLightType::Spot) {
                    continue;
                }
                const auto shade = render::prop_shade(bsp, lamp, render::light_reach(lamp), positions, indices, place);
                if (shade.seen >= 4) {
                    ++out[1];
                    out[0] += shade.baked(false) ? 1 : 0;
                }
            }
        }
        return out;
    };
    // What stands on the diner's tables, under their lamps.
    const auto food = count("maps/sm_diner_1.bsp", "hamburger");
    CHECK(food[1] > 0);
    CHECK(food[0] == food[1]);
    // The Glaze's light holds none of its stools' shadows; a few stand
    // where the floor is half dark by something else.
    const auto stools = count("maps/ch_glaze_1.bsp", "stool");
    CHECK(stools[1] > 100);
    CHECK(stools[0] * 20 < stools[1]);
}

TEST_CASE("Lamp shadows: a door casts by how far it is open, shut nothing") {
    // 60 wide along x from its hinge at (100, 0), 4 thick, 108 high.
    const std::array<float, 3> mins{100, -2, 0}, maxs{160, 2, 108};
    const auto swung = [&](float degrees) {
        const float a = degrees * 3.14159265f / 180.0f, c = std::cos(a), s = std::sin(a);
        return render::door_share({c, -s, 0, 100.0f - c * 100.0f, s, c, 0, -s * 100.0f, 0, 0, 1, 0}, mins, maxs);
    };
    CHECK(swung(0) == 0.0f);
    CHECK(swung(5) == 0.0f); // Ajar.
    CHECK(swung(40) > 0.2f);
    CHECK(swung(40) < 0.8f);
    CHECK(swung(90) == doctest::Approx(1.0f));
    CHECK(swung(-90) == doctest::Approx(1.0f));
    // A garage door of 200 by 108, up by most of its height.
    CHECK(render::door_share({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 100}, {0, 0, 0}, {200, 4, 108}) == doctest::Approx(1.0f));
}

TEST_CASE("Lamp shadows: a spot too wide for one picture has a bulb's six views, and keeps its cone") {
    formats::BspWorldLight lamp;
    lamp.type = formats::BspLightType::Spot;
    lamp.stopdot = 0.7f;
    lamp.stopdot2 = 0.5f; // 60 degrees to a side.
    CHECK(render::spot_fov(lamp) == doctest::Approx(130.0f).epsilon(1e-3));
    CHECK_FALSE(render::six_pictures(lamp));
    CHECK(render::inner_cone(lamp) == doctest::Approx(0.7f)); // Under 1.5: one picture.
    // The observatory's ceiling lamps: 60 and 80 degrees. Of one picture 150
    // degrees wide the last five to each side were missing, and the stairs'
    // rail cast a shadow cut off in the middle of the wall.
    lamp.stopdot = 0.5f;
    lamp.stopdot2 = 0.1736f;
    CHECK(render::six_pictures(lamp));
    CHECK(render::inner_cone(lamp) == doctest::Approx(4.5f)); // Over 2.5: six views, and a cone.
    lamp.type = formats::BspLightType::Point;
    CHECK(render::six_pictures(lamp));
    CHECK(render::inner_cone(lamp) == 2.0f);
}

// The owner's report: of the shadow of sp_observatory_2's stairs' railing a
// piece and a blob were left. Far from a spot's axis the lightmaps have less
// of it than was reckoned, by the cosine, so the place passed for shaded.
TEST_CASE("Lamp shadows integration: the lightmaps have a spot's light by the cosine from its axis") {
    CHECK(render::spot_share(1.0f, 0.5f, 0.2f) == doctest::Approx(1.0f));
    CHECK(render::spot_share(0.5f, 0.5f, 0.2f) == doctest::Approx(0.5f));
    CHECK(render::spot_share(0.35f, 0.5f, 0.2f) == doctest::Approx(0.175f));
    CHECK(render::spot_share(0.2f, 0.5f, 0.2f) == 0.0f);
    CHECK(render::spot_share(-0.1f, 0.5f, -0.2f) == 0.0f);
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/sp_soc_2.bsp"));
    // The wide spots, which stand apart there, inside their full cone:
    // what the light holds of them, near the axis and far from it. By the
    // cone alone the middle one of many was 0.54 far off.
    std::vector<float> near_axis, far_off;
    for (const auto& lamp : bsp.world_lights) {
        if (lamp.type != formats::BspLightType::Spot || lamp.stopdot > 0.6f) {
            continue;
        }
        // Two directions across its axis.
        const formats::Vec3& axis = lamp.normal;
        const bool level = std::abs(axis[2]) < 0.9f;
        formats::Vec3 u = level ? formats::Vec3{-axis[1], axis[0], 0.0f} : formats::Vec3{-axis[2], 0.0f, axis[0]};
        const float length = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
        u = {u[0] / length, u[1] / length, u[2] / length};
        const formats::Vec3 v{axis[1] * u[2] - axis[2] * u[1], axis[2] * u[0] - axis[0] * u[2],
                              axis[0] * u[1] - axis[1] * u[0]};
        for (int i = 0; i < 64; ++i) {
            const float along = lamp.stopdot + (1.0f - lamp.stopdot) * (static_cast<float>(i) + 0.5f) / 64.0f;
            const float side = std::sqrt(1.0f - along * along), turn = 2.39996f * static_cast<float>(i);
            formats::Vec3 to{};
            for (std::size_t k = 0; k < 3; ++k) {
                to[k] = lamp.origin[k] +
                        2.0f * (axis[k] * along + (u[k] * std::cos(turn) + v[k] * std::sin(turn)) * side);
            }
            if (const auto share = render::baked_share(bsp, lamp, to, render::light_reach(lamp)); share && *share > 0.1f) {
                if (along < 0.65f) {
                    far_off.push_back(*share);
                } else if (along > 0.9f) {
                    near_axis.push_back(*share);
                }
            }
        }
    }
    const auto middle = [](std::vector<float> v) {
        std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end());
        return v[v.size() / 2];
    };
    REQUIRE(near_axis.size() >= 20);
    REQUIRE(far_off.size() >= 20);
    MESSAGE("middle near ", middle(near_axis), ", far ", middle(far_off));
    CHECK(middle(near_axis) == doctest::Approx(1.0f).epsilon(0.2));
    CHECK(middle(far_off) == doctest::Approx(1.0f).epsilon(0.2));
}

TEST_CASE("Lamp shadows integration: the observatory's ceiling lamps do not reach the rooms round the dome") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto data = fs.read("maps/sp_observatory_2.bsp");
    REQUIRE(data);
    const formats::BspFile bsp = formats::parse_bsp(std::as_bytes(std::span(*data)));
    const auto lamp = std::find_if(bsp.world_lights.begin(), bsp.world_lights.end(), [](const auto& l) {
        return std::abs(l.origin[0] + 402.154f) < 0.1f && std::abs(l.origin[1] + 3.0f) < 0.1f;
    });
    REQUIRE(lamp != bsp.world_lights.end());
    const std::array<float, 3> from{lamp->origin[0], lamp->origin[1], lamp->origin[2]};
    const render::LightWalls walls = render::trace_light_walls(
        from, render::light_reach(*lamp),
        [&](const std::array<float, 3>& a, const std::array<float, 3>& b) -> std::optional<render::LightWallHit> {
            const auto hit = bsp.trace_lightmap({a[0], a[1], a[2]}, {b[0], b[1], b[2]});
            if (!hit) {
                return std::nullopt;
            }
            const auto& n = bsp.planes[bsp.faces[hit->face].plane].normal;
            return render::LightWallHit{{hit->point[0], hit->point[1], hit->point[2]}, {n[0], n[1], n[2]}};
        });
    // The wall by a sconce in the next room, where the lamp would bring 0.32
    // and other lamps do: the dome's beams cast their shadows there.
    CHECK(render::light_walls_reach(walls, {-615.6f, -109.6f, 187.8f}) < 0.05f);
    // The floor and the stairs' wall of its own room.
    CHECK(render::light_walls_reach(walls, {-500.0f, 100.0f, 128.0f}) > 0.95f);
    CHECK(render::light_walls_reach(walls, {-402.0f, 200.0f, 128.0f}) > 0.95f);
}
