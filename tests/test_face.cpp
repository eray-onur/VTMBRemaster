#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/vdata.hpp"
#include "openbl/game/face.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

using namespace openbl;

namespace {

formats::ExpressionSet expression_set() {
    formats::ExpressionSet set;
    set.keys = {"Smile", "jaw_drop"};
    set.expressions.push_back({"Joy", '_', {1.0f, 0.0f}, {1.0f, 0.0f}, {}});
    set.expressions.push_back({"Raised", '_', {0.0f, 0.5f}, {0.0f, 0.5f}, {}});
    return set;
}

} // namespace

TEST_CASE("Faces: expressions layer as Source's flex settings do") {
    const auto set = expression_set();
    std::map<std::string, float> c{{"smile", 0.5f}};
    game::add_expression(c, set, "joy", 0.5f);
    // 0.5 (1 - 0.5) + 0.5: halfway to the expression, plus its value.
    CHECK(c["smile"] == doctest::Approx(0.75f));
    CHECK(c.count("jaw_drop") == 0); // Neither value nor weight.
    game::add_expression(c, set, "Nothing", 1.0f);
    CHECK(c.size() == 1);
}

TEST_CASE("Faces: a loud stretch pulls a loud expression, faded in, held, faded out") {
    game::Face face(expression_set(), std::nullopt, std::nullopt, 0.065f, 0.1f, 7);
    game::DispositionFace d;
    d.loud_expressions = {"Raised"};
    d.loud_intensity = 0.25f;
    face.set_disposition(d);
    face.speak({}, {{0.2f, 0.3f}, {0.5f, 0.6f}});
    CHECK(face.controllers(10.0f, 0.1f).empty()); // Neutral is not in the set; nothing loud yet.
    face.controllers(10.1f, 0.2f);                // The first stretch: starts now.
    CHECK(face.controllers(10.1f + 0.45f, 0.65f)["jaw_drop"] == doctest::Approx(0.25f * 0.5f)); // Faded in.
    face.stop();
    // Held for the minimum 4 s (the stretch is 0.1 s), then 0.5 s out.
    CHECK(face.controllers(10.1f + 4.0f, std::nullopt)["jaw_drop"] == doctest::Approx(0.125f));
    CHECK(face.controllers(10.1f + 4.25f, std::nullopt)["jaw_drop"] == doctest::Approx(0.0625f));
    CHECK(face.controllers(10.1f + 4.6f, std::nullopt).empty());
}

TEST_CASE("Faces: dispositions from the game's table") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto data = fs.read("vdata/system/dispositiontable.txt");
    REQUIRE(data);
    const auto table = formats::parse_dispositions(formats::parse_keyvalues(
        {reinterpret_cast<const char*>(data->data()), data->size()}, formats::KvOptions{.escaped_quotes = true}));
    const auto neutral = game::disposition_face(table, "Neutral", 1);
    CHECK(neutral.expression == "Neutral");
    CHECK(neutral.loud_expressions == std::vector<std::string>{"Raised Both", "Raised Right", "Raised Left", "Lowered Both"});
    CHECK(neutral.loud_min_hold == 4.0f);
    CHECK(neutral.min_blink == 2.5f);
    CHECK(neutral.max_blink == 6.0f);
    // Joy 1: its own talking expression; Joy 3 copies Joy's, then sets its own.
    CHECK(game::disposition_face(table, "joy", 1).talking_expression == "Joy_NoDeform");
    const auto sly = game::disposition_face(table, "Joy", 3);
    CHECK(sly.expression == "Sly Smile");
    CHECK(sly.talking_expression == "Sly Smile_NoDeform");
    // Anger has no talking expression: it talks angry. Level 2 is Enraged.
    CHECK(game::disposition_face(table, "Anger", 1).talking_expression == "Anger");
    CHECK(game::disposition_face(table, "Anger", 2).expression == "Enraged");
    CHECK(game::disposition_face(table, "Anger", 7).expression == "Anger"); // No level 7: level 1.
    // Scripts call Flirtatious "Flirt", its animation name.
    CHECK(game::disposition_face(table, "Flirt", 1).expression == "Flirtatious");
    CHECK(game::disposition_face(table, "Nonsense", 1).expression == "Neutral");
}
