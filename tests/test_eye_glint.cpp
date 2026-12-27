#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/vmt.hpp"
#include "openbl/render/eye_glint.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <cstddef>
#include <numeric>
#include <string>
#include <vector>

using namespace openbl;

namespace {

formats::Material material(const std::vector<std::byte>& file) {
    return formats::parse_vmt(std::string(reinterpret_cast<const char*>(file.data()), file.size()));
}

} // namespace

TEST_CASE("an eye's cornea: a ball of two thirds of the eyeball's radius that meets it where the iris ends") {
    // Where the iris ends, half a radius off the eye's axis, the eyeball's
    // surface is sqrt(3)/2 of a radius ahead of its centre; the cornea's
    // centre lies as far behind that as its own surface is ahead of it there.
    const float ahead = render::glint_cornea_ahead();
    CHECK(ahead == doctest::Approx(0.4250668f));
    const float on_cornea = ahead + std::sqrt(render::kGlintCornea * render::kGlintCornea - 0.25f);
    CHECK(on_cornea == doctest::Approx(render::glint_white_cosine()));
    CHECK(render::glint_white_cosine() == doctest::Approx(std::sqrt(0.75f)));
    // The cornea stands out of the eyeball along its axis.
    CHECK(ahead + render::kGlintCornea > 1.0f);
}

TEST_CASE("a glint lands on the four texels round the nearest texel corner, each by its share less a quarter") {
    // On the eyeball's middle: the corner of the four middle texels, which
    // each get a quarter less a quarter. The glint shows nowhere.
    const auto middle = render::glint_texels(0.0f, 0.0f);
    REQUIRE(middle);
    CHECK(middle->x == 16);
    CHECK(middle->y == 16);
    for (float share : middle->share) {
        CHECK(share == doctest::Approx(0.0f));
    }
    // Half a texel on, on a texel's middle: three quarters of it in that texel.
    const float half = 0.5f / render::kGlintSize;
    const auto centred = render::glint_texels(half, half);
    REQUIRE(centred);
    CHECK(centred->x == 17); // The texels are 16 and 17 each way; (16, 16) holds it.
    CHECK(centred->y == 17);
    CHECK(centred->share[0] == doctest::Approx(0.75f));
    CHECK(centred->share[1] == doctest::Approx(0.0f));
    CHECK(centred->share[2] == doctest::Approx(0.0f));
    CHECK(centred->share[3] == doctest::Approx(0.0f));
    // On the edge between two texels: a quarter in each.
    const auto edge = render::glint_texels(0.0f, half);
    REQUIRE(edge);
    CHECK(edge->x == 16);
    CHECK(edge->y == 17);
    CHECK(edge->share[0] == doctest::Approx(0.25f)); // (15, 16)
    CHECK(edge->share[1] == doctest::Approx(0.25f)); // (16, 16)
    CHECK(edge->share[2] == doctest::Approx(0.0f));
    CHECK(edge->share[3] == doctest::Approx(0.0f));
    // Never more than three quarters of the light in all.
    float most = 0.0f, sum = 0.0f;
    int count = 0;
    for (float x = -0.4f; x < 0.4f; x += 0.0037f) {
        for (float y = -0.4f; y < 0.4f; y += 0.0041f) {
            const auto t = render::glint_texels(x, y);
            REQUIRE(t);
            const float all = std::accumulate(t->share.begin(), t->share.end(), 0.0f);
            most = std::max(most, all);
            sum += all;
            ++count;
        }
    }
    CHECK(most <= 0.75f + 1e-4f);
    CHECK(most > 0.7f);
    // On average over every place it holds 36% of it.
    CHECK(sum / static_cast<float>(count) == doctest::Approx(0.361f).epsilon(0.02));
}

TEST_CASE("a glint whose corner is on the texture's edge or outside is not drawn") {
    CHECK_FALSE(render::glint_texels(0.49f, 0.0f)); // Texel 31.68: its nearest corner is 32, the edge.
    CHECK_FALSE(render::glint_texels(-0.49f, 0.0f)); // Corner 0.
    CHECK_FALSE(render::glint_texels(0.0f, 0.6f));
    CHECK_FALSE(render::glint_texels(0.0f, -0.6f));
    const auto last = render::glint_texels(0.46f, -0.46f);
    REQUIRE(last);
    CHECK(last->x == 31);
    CHECK(last->y == 1);
}

TEST_CASE("the Teeth shader's light: by how far the normal faces the forward, times the mouth's factor") {
    CHECK(render::teeth_light({1, 0, 0}, {1, 0, 0}, 1.0f) == doctest::Approx(1.0f));
    CHECK(render::teeth_light({0, 1, 0}, {1, 0, 0}, 1.0f) == doctest::Approx(0.0f));
    CHECK(render::teeth_light({-1, 0, 0}, {1, 0, 0}, 1.0f) == doctest::Approx(0.0f)); // Turned away: dark, not negative.
    CHECK(render::teeth_light({0.6f, 0.8f, 0}, {1, 0, 0}, 0.5f) == doctest::Approx(0.3f));
    CHECK(render::teeth_light({1, 0, 0}, {1, 0, 0}, 0.0f) == doctest::Approx(0.0f)); // A shut mouth.
}

TEST_CASE("The game's eyes and mouths integration: its eyeballs' size, its Teeth materials, its $vampire eyes") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    // The glint's texture spans one unit, right only for an eyeball of half
    // a unit: Mercurio's are, and he has the one mouth, on his head, its
    // forward along the bone's -y, opened by flex 16.
    const auto mercurio = gfs.read("models/character/npc/unique/santa_monica/mercurio/mercurio.mdl");
    REQUIRE(mercurio);
    const formats::MdlFile mdl = formats::parse_mdl(*mercurio);
    std::size_t eyeballs = 0;
    for (const auto& part : mdl.body_parts) {
        for (const auto& model : part.models) {
            for (const auto& eye : model.eyeballs) {
                CHECK(eye.radius == doctest::Approx(0.5f));
                ++eyeballs;
            }
        }
    }
    CHECK(eyeballs >= 2);
    REQUIRE(mdl.mouths.size() == 1);
    CHECK(mdl.mouths[0].forward[0] == doctest::Approx(0.0f));
    CHECK(mdl.mouths[0].forward[1] == doctest::Approx(-1.0f));
    CHECK(mdl.mouths[0].forward[2] == doctest::Approx(0.0f));
    CHECK(mdl.mouths[0].flex == 16);
    // The mouth every such head shares is of the Teeth shader and does not
    // name the client's mouth shader, so it keeps the shader's own forward.
    const auto shared = gfs.read("materials/models/character/teeth/mouth.vmt");
    REQUIRE(shared);
    const auto mouth = material(*shared);
    CHECK(mouth.shader == "teeth");
    CHECK_FALSE(mouth.param("$clientshader"));
    // The female Malkavian's teeth do.
    const auto named = gfs.read("materials/models/character/pc/female/malkavian/armor0/upperteeth.vmt");
    REQUIRE(named);
    const auto teeth = material(*named);
    CHECK(teeth.shader == "teeth");
    REQUIRE(teeth.param("$clientshader"));
    CHECK(formats::iequals(*teeth.param("$clientshader"), "mouthshader"));
    // Beckett's eyes are $vampire's, Mercurio's are not.
    const auto beckett = gfs.read("materials/models/character/npc/unique/santa_monica/beckett/eyeball_r.vmt");
    REQUIRE(beckett);
    const auto glowing = material(*beckett);
    CHECK(glowing.shader == "eyes");
    CHECK(glowing.param("$vampire") == "1");
    const auto plain = gfs.read("materials/models/character/npc/unique/santa_monica/mercurio/eyeball_r.vmt");
    REQUIRE(plain);
    CHECK_FALSE(material(*plain).param("$vampire"));
}
