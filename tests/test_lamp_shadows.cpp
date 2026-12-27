#include "openbl/render/lamp_caster.hpp"

#include <doctest/doctest.h>

#include <cstddef>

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
