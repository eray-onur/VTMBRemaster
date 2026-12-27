#include "openbl/formats/vmt.hpp"
#include "openbl/render/face_shadow.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

using namespace openbl;

namespace {

render::LocalLight point_light(const glm::vec3& at) {
    render::LocalLight l;
    l.type = render::LocalLight::Type::Point;
    l.position = {at.x, at.y, at.z};
    return l;
}

// A lighting with an ambient cube of one grey and two lights arriving so.
render::ModelLighting lighting(float ambient, float first, float second) {
    render::ModelLighting lit;
    for (auto& c : lit.cube.color) {
        c = {ambient, ambient, ambient};
    }
    if (first > 0.0f) {
        lit.lights[0] = point_light({100.0f, 0.0f, 0.0f});
        lit.arriving[0] = {first, first, first};
    }
    if (second > 0.0f) {
        lit.lights[1] = point_light({0.0f, 100.0f, 0.0f});
        lit.arriving[1] = {second, second, second};
    }
    return lit;
}

} // namespace

TEST_CASE("the conversation face: the key light is the one that brings the most, shaded by its share") {
    // No local light, no shadow.
    CHECK(render::face_key(lighting(0.5f, 0.0f, 0.0f)).light == -1);
    // One light that is most of the light there: its shadow whole.
    const auto strong = render::face_key(lighting(0.1f, 1.0f, 0.0f));
    CHECK(strong.light == 0);
    CHECK(strong.shade == doctest::Approx(render::kFaceShade));
    // The second, when it brings more.
    CHECK(render::face_key(lighting(0.1f, 0.2f, 0.9f)).light == 1);
    // A light lost in the ambient casts none: under kFaceShareStart of the whole.
    const auto faint = render::face_key(lighting(1.0f, 0.1f, 0.0f));
    CHECK(faint.light == -1);
    CHECK(faint.shade == 0.0f);
    // Between the two shares the shadow comes in, more with the light's share.
    float before = 0.0f;
    for (const float light : {0.2f, 0.3f, 0.4f, 0.5f}) {
        const auto key = render::face_key(lighting(1.0f, light, 0.0f));
        CHECK(key.shade >= before);
        CHECK(key.shade <= render::kFaceShade);
        before = key.shade;
    }
    CHECK(before > 0.0f);
}

TEST_CASE("the conversation face: the key light's view holds the head and nothing more") {
    const glm::vec3 centre(10.0f, -20.0f, 60.0f);
    for (const glm::vec3 from : {glm::vec3(110.0f, -20.0f, 60.0f), glm::vec3(10.0f, -20.0f, 260.0f),
                                 glm::vec3(40.0f, 30.0f, 100.0f), glm::vec3(12.0f, -20.0f, 62.0f)}) {
        const render::FaceView v = render::face_view(point_light(from), centre);
        // The head's middle is in the map's middle, its depth the distance.
        const glm::vec4 c = v.view_projection * glm::vec4(centre, 1.0f);
        CHECK(c.x / c.w == doctest::Approx(0.0f).epsilon(1e-4));
        CHECK(c.y / c.w == doctest::Approx(0.0f).epsilon(1e-4));
        CHECK(c.w == doctest::Approx(v.distance).epsilon(1e-4));
        // (A light inside the head's reach is seen from just outside it.)
        CHECK(v.distance >= render::kFaceRadius + 6.0f - 1e-3f);
        // A point across the view from the middle, a unit away: `span` of the map per unit, at unit depth.
        const glm::vec3 along = glm::normalize(centre - from);
        const glm::vec3 side = glm::normalize(glm::cross(along, std::abs(along.z) < 0.99f ? glm::vec3(0, 0, 1)
                                                                                         : glm::vec3(1, 0, 0)));
        const glm::vec4 s = v.view_projection * glm::vec4(centre + side, 1.0f);
        CHECK(std::abs(s.x / s.w) * 0.5f == doctest::Approx(v.span / s.w).epsilon(1e-3));
        // The ball of kFaceRadius round the middle just fits: the view's edge touches it, so the point
        // that far across from the middle lies inside the map by the cosine of the view's half angle.
        const glm::vec4 rim = v.view_projection * glm::vec4(centre + side * render::kFaceRadius, 1.0f);
        const float fits = std::sqrt(v.distance * v.distance - render::kFaceRadius * render::kFaceRadius) / v.distance;
        CHECK(std::abs(rim.x / rim.w) == doctest::Approx(fits).epsilon(1e-3));
    }
    // The sun is seen from far along its way.
    render::LocalLight sun;
    sun.type = render::LocalLight::Type::Directional;
    sun.direction = {0.0f, 0.0f, -1.0f};
    const render::FaceView v = render::face_view(sun, centre);
    CHECK(v.distance == doctest::Approx(render::kFaceSunDistance));
    const glm::vec4 above = v.view_projection * glm::vec4(centre + glm::vec3(0, 0, 5), 1.0f);
    CHECK(above.w == doctest::Approx(render::kFaceSunDistance - 5.0f).epsilon(1e-4)); // Nearer the sun.
}

TEST_CASE("the conversation face: the filter's tent leaves no steps") {
    // Wherever the point lies between two texels, the weights of the texels in reach add up to the same.
    for (int k = 0; k <= 100; ++k) {
        const float f = static_cast<float>(k) / 100.0f;
        float sum = 0.0f;
        for (int i = 1 - render::kFaceTent; i <= render::kFaceTent; ++i) {
            sum += render::face_tent(static_cast<float>(i) - f);
        }
        CHECK(sum == doctest::Approx(static_cast<float>(render::kFaceTent)));
        // And a texel leaving the reach leaves with no weight.
        CHECK(render::face_tent(static_cast<float>(render::kFaceTent)) == 0.0f);
        CHECK(render::face_tent(static_cast<float>(-render::kFaceTent)) == 0.0f);
    }
}

TEST_CASE("the conversation face: the lid's shade and the ring round the iris") {
    // Nothing of either when the face is not shown.
    CHECK(render::lid_light(1.0f, 0.0f) == 1.0f);
    CHECK(render::limbal_light(1.0f, 0.0f) == 1.0f);
    // The lid: none at the eye's middle and below, whole from kLidTo up, never darker than its share.
    CHECK(render::lid_light(-0.5f, 1.0f) == 1.0f);
    CHECK(render::lid_light(0.0f, 1.0f) == 1.0f);
    CHECK(render::lid_light(render::kLidTo, 1.0f) == doctest::Approx(1.0f - render::kLidShade));
    CHECK(render::lid_light(1.0f, 1.0f) == doctest::Approx(1.0f - render::kLidShade));
    float before = 1.0f;
    for (int k = 0; k <= 20; ++k) {
        const float now = render::lid_light(static_cast<float>(k) / 20.0f, 1.0f);
        CHECK(now <= before + 1e-6f);
        before = now;
    }
    CHECK(render::lid_light(1.0f, 0.5f) == doctest::Approx(1.0f - 0.5f * render::kLidShade));
    // The ring: none over the pupil, whole at the iris's painted edge (0.7 of the texture's half width).
    CHECK(render::limbal_light(0.25f, 1.0f) == 1.0f);
    CHECK(render::limbal_light(0.72f, 1.0f) == doctest::Approx(1.0f - render::kLimbalShade));
    CHECK(render::limbal_light(0.6f, 1.0f) < 1.0f);
    CHECK(render::limbal_light(0.6f, 1.0f) > 1.0f - render::kLimbalShade);
}

TEST_CASE("the conversation face: which materials are lenses, by name") {
    CHECK(render::lens_name("models/character/npc/unique/santa_monica/doris/dorislens", true));
    CHECK(render::lens_name("models/character/npc/unique/chinatown/johnny/shades", false));
    CHECK(render::lens_name("models/character/npc/unique/santa_monica/heather/heather_glasses", true));
    // A pair of glasses that is not see-through is its frames.
    CHECK_FALSE(render::lens_name("models/character/npc/unique/downtown/jumbles/jumblesglasses", false));
    // A specular mask's own material is not a lens, nor is anything that is not a character's.
    CHECK_FALSE(render::lens_name("models/character/npc/unique/downtown/russian_thug/russian_thug_glassesspec", false));
    CHECK_FALSE(render::lens_name("models/scenery/misc/camera/lens", true));
    CHECK_FALSE(render::lens_name("models/character/npc/unique/santa_monica/doris/dorisface", false));
}

TEST_CASE("The game's lenses integration: Doris's is see-through and plain, Venus's has its own reflection") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    const auto material = [&](const std::string& path) {
        const auto file = gfs.read(path);
        REQUIRE(file);
        return formats::parse_vmt(std::string(reinterpret_cast<const char*>(file->data()), file->size()));
    };
    const auto doris = material("materials/models/character/npc/unique/santa_monica/doris/dorislens.vmt");
    CHECK(doris.shader == "vertexlitgeneric");
    REQUIRE(doris.param("$translucent"));
    CHECK_FALSE(doris.param("$envmap")); // Nothing in the game's files makes it glass.
    // The one lens the game's authors gave a reflection: the conversation face leaves it as it is.
    const auto venus = material("materials/models/character/npc/unique/downtown/venus/venuslens.vmt");
    REQUIRE(venus.param("$envmap"));
    CHECK(*venus.param("$envmap") == "env_cubemap");
    // Johnny's shades are not see-through: a lens by name all the same.
    const auto johnny = material("materials/models/character/npc/unique/chinatown/johnny/shades.vmt");
    CHECK_FALSE(johnny.param("$translucent"));
}
