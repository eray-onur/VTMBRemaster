#include "openbl/formats/vmt.hpp"
#include "openbl/render/hair_parts.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cstddef>
#include <string>
#include <vector>

using namespace openbl;

namespace {

formats::Material material(const std::vector<std::byte>& file) {
    return formats::parse_vmt(std::string(reinterpret_cast<const char*>(file.data()), file.size()));
}

} // namespace

TEST_CASE("hair in two parts: the solid part and the blended one leave no gap between them") {
    // Wherever the solid part does not cover a pixel whole, the blended part
    // draws it; and where the blended part does not draw, the solid one is whole.
    for (const float width : {1e-5f, 0.01f, 0.05f, 0.2f, 0.6f, 1.0f}) {
        for (int i = 0; i <= 1000; ++i) {
            const float alpha = static_cast<float>(i) / 1000.0f;
            // (To a rounding: a cover that is whole but for the last bit covers every sample.)
            const float cover = render::hair_core_cover(alpha, width);
            if (cover < 1.0f - 1e-4f) {
                CHECK(render::hair_fringe_draws(alpha, width));
            }
            if (!render::hair_fringe_draws(alpha, width)) {
                CHECK(cover == doctest::Approx(1.0f));
            }
            // Without anti-aliasing the solid part is all or nothing, and the same holds.
            if (render::hair_core_cover(alpha, width, false) < 1.0f) {
                CHECK(render::hair_fringe_draws(alpha, width));
            }
        }
    }
}

TEST_CASE("hair in two parts: what is solid is the painted body of the hair, not its soft ends") {
    CHECK(render::kHairCore == doctest::Approx(0.9f));
    // A sharp edge: a texel at full alpha is solid, one at half is not.
    CHECK(render::hair_core_cover(1.0f, 0.01f) == doctest::Approx(1.0f));
    CHECK(render::hair_core_cover(0.5f, 0.01f) == doctest::Approx(0.0f));
    CHECK(render::hair_core_cover(1.0f, 0.5f, false) == doctest::Approx(1.0f));
    CHECK(render::hair_core_cover(0.89f, 0.5f, false) == doctest::Approx(0.0f));
    // Across the edge the cover goes from none to whole over the pixel, half of it on the line.
    CHECK(render::hair_core_cover(0.9f, 0.1f) == doctest::Approx(0.5f));
    CHECK(render::hair_core_cover(0.85f, 0.1f) == doctest::Approx(0.0f));
    CHECK(render::hair_core_cover(0.95f, 0.1f) == doctest::Approx(1.0f));
    // The blended part draws the soft ends, and the line's own pixels with them.
    CHECK(render::hair_fringe_draws(0.3f, 0.1f));
    CHECK(render::hair_fringe_draws(0.94f, 0.1f));
    CHECK_FALSE(render::hair_fringe_draws(0.96f, 0.1f));
    CHECK_FALSE(render::hair_fringe_draws(1.0f, 0.01f));
}

TEST_CASE("hair in two parts: which materials are hair, by name") {
    CHECK(render::hair_name("models/character/npc/unique/santa_monica/jeanette/jeanette_hair_2"));
    CHECK(render::hair_name("models/character/npc/unique/downtown/damsel/damsaellowerhair"));
    CHECK(render::hair_name("models/character/pc/male/brujah/armor0/beard"));
    CHECK_FALSE(render::hair_name("models/character/npc/unique/santa_monica/jeanette/jeanette_face"));
    CHECK_FALSE(render::hair_name("models/scenery/furniture/chair/chairhair"));
}

TEST_CASE("The game's hair integration: Jeanette's is see-through and two-sided, Doris's is not see-through") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    const auto jeanette = gfs.read("materials/models/character/npc/unique/santa_monica/jeanette/jeanette_hair_2.vmt");
    REQUIRE(jeanette);
    const auto hair = material(*jeanette);
    CHECK(hair.shader == "vertexlitgeneric");
    REQUIRE(hair.param("$translucent"));
    CHECK(*hair.param("$translucent") == "1");
    REQUIRE(hair.param("$nocull"));
    CHECK_FALSE(hair.param("$alphatest"));
    const auto doris = gfs.read("materials/models/character/npc/unique/santa_monica/doris/dorishair.vmt");
    REQUIRE(doris);
    CHECK_FALSE(material(*doris).param("$translucent"));
}
