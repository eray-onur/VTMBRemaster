#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/vdata.hpp"
#include "openbl/game/face.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <string>

using namespace openbl;

namespace {

// Neutral raises the brow; Joy smiles (its weight column 0, which the
// original never reads); Raised drops the jaw.
formats::ExpressionSet expression_set() {
    formats::ExpressionSet set;
    set.keys = {"Smile", "jaw_drop", "Brow"};
    set.expressions.push_back({"Neutral", '_', {0.0f, 0.0f, 0.4f}, {0.0f, 0.0f, 1.0f}, {}});
    set.expressions.push_back({"Joy", '_', {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {}});
    set.expressions.push_back({"Raised", '_', {0.0f, 0.5f, 0.0f}, {0.0f, 1.0f, 0.0f}, {}});
    return set;
}

game::Face face_of(formats::ExpressionSet set, std::uint32_t seed = 7) {
    return game::Face(std::move(set), std::nullopt, std::nullopt, std::nullopt, 0.065f, 0.1f, seed);
}

// Lacroix's first line, 'Raised Both 01': 0 to 0.9067 s.
game::ExpressionEvent raised_both_01() {
    return {"Raised Both", 0.0f, 0.9067f, {{0.161f, 0.899f}, {0.199f, 0.908f}, {0.6485f, 0.908f}, {0.7165f, 0.899f}}};
}

} // namespace

TEST_CASE("Faces: an expression event's weight along its ramp") {
    const auto e = raised_both_01();
    // Reference values from vampire.dll's GetIntensity (normalised Catmull-Rom).
    const std::pair<float, float> expected[] = {{0.05f, 0.2358f}, {0.1f, 0.5688f}, {0.161f, 0.8993f}, {0.3f, 0.9165f},
                                                {0.6f, 0.9114f},  {0.7f, 0.9057f}, {0.8f, 0.5096f},   {0.85f, 0.2262f},
                                                {0.9f, 0.0173f}};
    for (const auto& [t, w] : expected) {
        CAPTURE(t);
        CHECK(game::expression_intensity(e, t) == doctest::Approx(w).epsilon(0.002));
    }
    CHECK(game::expression_intensity(e, 0.95f) == 0.0f); // After its end.
    CHECK(game::expression_intensity(e, 0.0005f) == 0.0f); // Its first millisecond.
    // No ramp points: full weight throughout.
    const game::ExpressionEvent flat{"Joy", 1.0f, 2.0f, {}};
    CHECK(game::expression_intensity(flat, 0.9f) == 0.0f);
    CHECK(game::expression_intensity(flat, 1.5f) == 1.0f);
    CHECK(game::expression_intensity(flat, 2.0f) == 1.0f);
}

TEST_CASE("Faces: expressions pull the whole face, the disposition fills the rest") {
    auto face = face_of(expression_set());
    face.set_disposition({});
    // At rest: Neutral alone, every key named.
    auto c = face.controllers(0.0f, std::nullopt);
    CHECK(c.size() == 3);
    CHECK(c["brow"] == doctest::Approx(0.4f));
    CHECK(c["smile"] == 0.0f);
    // Joy at full weight from 1 s: the whole face is Joy (its weight column
    // ignored), the brow pulled down, Neutral left out.
    face.speak(10.0f, {}, {}, {{"joy", 1.0f, 3.0f, {}}, {"Nothing", 0.0f, 9.0f, {}}});
    c = face.controllers(10.5f, 0.5f);
    CHECK(c["brow"] == doctest::Approx(0.4f));
    c = face.controllers(11.5f, 1.5f);
    CHECK(c["smile"] == doctest::Approx(1.0f));
    CHECK(c["brow"] == 0.0f);
    // A part weight w: where the original's updates settle, (w^2 T + (1 - w) D) / (1 - w + w^2).
    face.speak(20.0f, {}, {}, {{"Joy", 0.0f, 0.9067f, raised_both_01().ramp}});
    const float w = game::expression_intensity({"Joy", 0.0f, 0.9067f, raised_both_01().ramp}, 0.8f);
    c = face.controllers(20.8f, 0.8f);
    const float denominator = 1.0f - w + w * w;
    CHECK(c["smile"] == doctest::Approx(w * w / denominator));
    CHECK(c["brow"] == doctest::Approx((1.0f - w) * 0.4f / denominator));
    // After its end, Neutral again.
    CHECK(face.controllers(21.0f, std::nullopt)["brow"] == doctest::Approx(0.4f));
}

TEST_CASE("Faces: a new line or a cut ends what the last pulled") {
    auto face = face_of(expression_set());
    face.set_disposition({});
    face.speak(0.0f, {}, {}, {{"Joy", 0.0f, 10.0f, {}}});
    CHECK(face.controllers(1.0f, 1.0f)["smile"] == doctest::Approx(1.0f));
    face.cut();
    CHECK(face.controllers(1.1f, std::nullopt)["smile"] == 0.0f);
    CHECK(face.controllers(5.0f, std::nullopt)["brow"] == doctest::Approx(0.4f));
    face.speak(10.0f, {}, {}, {{"Joy", 0.0f, 10.0f, {}}});
    CHECK(face.controllers(11.0f, 1.0f)["smile"] == doctest::Approx(1.0f));
    face.speak(12.0f, {}, {}, {{"Raised", 0.5f, 3.0f, {}}});
    auto c = face.controllers(12.2f, 0.2f); // The new line's event has not begun; Joy has ended.
    CHECK(c["smile"] == 0.0f);
    CHECK(c["brow"] == doctest::Approx(0.4f));
    // The line's events keep their clock after the voice ends.
    CHECK(face.controllers(13.0f, std::nullopt)["jaw_drop"] == doctest::Approx(0.5f));
}

TEST_CASE("Faces: a loud stretch pulls a loud expression at full strength") {
    auto face = face_of(expression_set());
    game::DispositionFace d;
    d.loud_expressions = {"Raised"};
    d.loud_slots = 1;
    face.set_disposition(d);
    face.speak(10.0f, {}, {{0.2f, 0.3f}, {0.5f, 0.6f}}, {});
    CHECK(face.controllers(10.1f, 0.1f)["jaw_drop"] == 0.0f); // Nothing loud yet.
    face.controllers(10.2f, 0.2f);                            // The first stretch: starts now.
    // Smoothstep over the 0.45 s fade-in: halfway, half.
    auto c = face.controllers(10.2f + 0.225f, 0.425f);
    const float w = 0.5f, denominator = 1.0f - w + w * w;
    CHECK(c["jaw_drop"] == doctest::Approx(w * w * 0.5f / denominator));
    // The second stretch comes too soon: nothing more. Held at full weight,
    // the face is the loud expression alone.
    c = face.controllers(10.2f + 2.0f, 2.0f);
    CHECK(c["jaw_drop"] == doctest::Approx(0.5f));
    CHECK(c["brow"] == 0.0f);
    // Held 4 s after the fade-in (the stretch is 0.1 s), out over 0.5 s.
    CHECK(face.controllers(10.2f + 4.45f, std::nullopt)["jaw_drop"] == doctest::Approx(0.5f));
    c = face.controllers(10.2f + 4.96f, std::nullopt);
    CHECK(c["jaw_drop"] == doctest::Approx(0.0f));
    CHECK(c["brow"] == doctest::Approx(0.4f));
    // A new line cuts a loud expression short.
    face.speak(20.0f, {}, {{0.0f, 0.1f}}, {});
    face.controllers(20.0f, 0.0f);
    CHECK(face.controllers(21.0f, 1.0f)["jaw_drop"] == doctest::Approx(0.5f));
    face.speak(22.0f, {}, {}, {});
    CHECK(face.controllers(22.1f, 0.1f)["jaw_drop"] == 0.0f);

    // vampire.dll's slot count: Neutral picks among 5 slots, its 4 names
    // and one that finds nothing.
    int pulled = 0;
    for (std::uint32_t seed = 0; seed < 2000; ++seed) {
        auto f = face_of(expression_set(), seed * 2654435761u + 12345u);
        game::DispositionFace n;
        n.loud_expressions = {"Raised", "Raised", "Raised", "Raised"};
        n.loud_slots = 5;
        f.set_disposition(n);
        f.speak(0.0f, {}, {{0.0f, 0.1f}}, {});
        f.controllers(0.0f, 0.0f);
        pulled += f.controllers(2.0f, 2.0f)["jaw_drop"] > 0.25f;
    }
    CHECK(pulled > 1520);
    CHECK(pulled < 1680);
}

TEST_CASE("Faces: still once nothing but the disposition pulls") {
    auto face = face_of(expression_set());
    game::DispositionFace d;
    d.loud_expressions = {"Raised"};
    d.loud_slots = 1;
    face.set_disposition(d);
    CHECK(face.still());
    // A line: until its last event is over, the voice ended or not.
    face.speak(10.0f, {}, {{5.0f, 5.1f}}, {{"Joy", 1.0f, 3.0f, {}}});
    CHECK_FALSE(face.still());
    face.controllers(12.0f, 2.0f);
    CHECK_FALSE(face.still());
    const auto rest = face.controllers(13.5f, std::nullopt);
    CHECK(face.still()); // (The loud stretch waits for the voice.)
    CHECK(face.controllers(60.0f, std::nullopt) == rest);
    // The voice reaches it: until the loud expression has faded.
    face.controllers(65.1f, 5.1f);
    CHECK_FALSE(face.still());
    face.controllers(80.0f, std::nullopt);
    CHECK(face.still());
    // A scene's loud stretches come on its own clock.
    face.scene(100.0f, {{2.0f, 2.1f}}, {});
    face.controllers(101.0f, std::nullopt);
    CHECK_FALSE(face.still());
    face.end_scene();
    CHECK(face.still());
}

TEST_CASE("Faces: names the character's own set lacks come from the shared one") {
    formats::ExpressionSet shared;
    shared.keys = {"smile", "lip"};
    shared.expressions.push_back({"Joy", '_', {0.2f, 0.0f}, {1.0f, 1.0f}, {}});
    shared.expressions.push_back({"Pout", '_', {0.0f, 0.7f}, {1.0f, 1.0f}, {}});
    game::Face face(expression_set(), shared, std::nullopt, std::nullopt, 0.0f, 0.0f, 1);
    CHECK(face.has_expression("pout"));
    CHECK(face.has_expression(" Joy "));
    CHECK_FALSE(face.has_expression("sneer"));
    face.set_disposition({});
    face.speak(0.0f, {}, {}, {{"Joy", 0.0f, 5.0f, {}}, {"Pout", 0.0f, 5.0f, {}}});
    face.controllers(0.0f, 0.0f);
    const auto c = face.controllers(1.0f, 1.0f);
    CHECK(c.at("lip") == doctest::Approx(0.7f)); // The later wins at full weight.
    face.speak(2.0f, {}, {}, {{"Joy", 0.0f, 5.0f, {}}});
    CHECK(face.controllers(3.0f, 1.0f).at("smile") == doctest::Approx(1.0f)); // Its own Joy, not the shared one.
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

// Lacroix's first line (downtown la/prince1/line1_col_e.vcd): the face
// vampire.dll's UpdateExpressions settles on, worked out from its code
// (Raised Both, Sad and Lowered Both over his Neutral).
TEST_CASE("Faces integration: Lacroix's first line as the original pulls it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto read = [&](const std::string& path) {
        const auto data = fs.read(path);
        REQUIRE(data);
        return *data;
    };
    const auto vcd_data = read("sound/character/dlg/downtown la/prince1/line1_col_e.vcd");
    const auto scene = formats::parse_vcd({reinterpret_cast<const char*>(vcd_data.data()), vcd_data.size()});
    std::vector<game::ExpressionEvent> events;
    for (const auto& actor : scene.actors) {
        for (const auto& channel : actor.channels) {
            for (const auto& e : channel.events) {
                if (e.type == "expression" && actor.active && channel.active) {
                    events.push_back({e.param2, e.start, e.end, e.ramp});
                }
            }
        }
    }
    REQUIRE(events.size() == 4);
    game::Face face(formats::parse_vfe(read("expressions/lacroix_expressions.vfe")),
                    formats::parse_vfe(read("expressions/expressions.vfe")), std::nullopt, std::nullopt, 0.0f, 0.0f, 1);
    const auto table_data = read("vdata/system/dispositiontable.txt");
    const auto table = formats::parse_dispositions(formats::parse_keyvalues(
        {reinterpret_cast<const char*>(table_data.data()), table_data.size()}, formats::KvOptions{.escaped_quotes = true}));
    face.set_disposition(game::disposition_face(table, "Neutral", 1));
    face.speak(0.0f, {}, {}, events);
    struct Expect {
        float t;
        std::vector<std::pair<const char*, float>> values;
    };
    const Expect expected[] = {
        {0.1f, {{"half_closed", 0.177f}, {"left_inner_raiser", 0.206f}, {"left_outer_raiser", 0.429f}}},
        {0.5f, {{"half_closed", 0.028f}, {"right_inner_raiser", 0.437f}, {"right_outer_raiser", 0.910f}}},
        {0.88f, {{"corner_depressor", 0.036f}, {"half_closed", 0.307f}, {"left_inner_raiser", 0.125f},
                 {"left_outer_raiser", 0.029f}, {"left_lid_tightener", 0.051f}}},
        {1.2f, {{"corner_depressor", 0.226f}, {"half_closed", 0.349f}, {"left_inner_raiser", 0.694f},
                {"left_lid_tightener", 0.320f}, {"left_cheek_raiser", 0.086f}}},
        {3.0f, {{"half_closed", 0.147f}, {"left_lid_tightener", 0.288f}, {"left_lowerer", 0.524f}, {"wrinkler", 0.163f}}},
        {5.0f, {{"left_inner_raiser", 0.480f}, {"left_outer_raiser", 1.0f}, {"half_closed", 0.0f}}},
        {7.2f, {{"half_closed", 0.272f}, {"left_inner_raiser", 0.059f}, {"left_outer_raiser", 0.124f}}},
        {12.0f, {{"half_closed", 0.310f}, {"left_outer_raiser", 0.0f}, {"left_lowerer", 0.0f}}},
    };
    for (const Expect& e : expected) {
        CAPTURE(e.t);
        auto c = face.controllers(e.t, e.t < 11.2f ? std::optional(e.t) : std::nullopt);
        for (const auto& [key, value] : e.values) {
            CAPTURE(key);
            CHECK(std::abs(c[key] - value) < 0.002f);
        }
    }
}

TEST_CASE("Faces: the AI state's face over the disposition's") {
    game::DispositionFace d;
    d.expression = "Happy";
    d.talking_expression = "Joy_NoDeform";
    d.intensity = 0.7f;
    d.loud_expressions = {"Raised Both"};
    // Idle and the states the DLL leaves alone keep the disposition's.
    const auto idle = game::state_face(d, game::NpcFaceState::Idle);
    CHECK(idle.expression == "Happy");
    CHECK(idle.intensity == doctest::Approx(0.7f));
    // 0x102adfe0's three faces; the loud expressions stay the disposition's.
    const auto combat = game::state_face(d, game::NpcFaceState::Combat);
    CHECK(combat.expression == "Anger");
    CHECK(combat.talking_expression == "Anger_No Deform");
    CHECK(combat.intensity == doctest::Approx(1.0f));
    CHECK(combat.loud_expressions == d.loud_expressions);
    CHECK(game::state_face(d, game::NpcFaceState::Alert).intensity == doctest::Approx(0.5f));
    CHECK(game::state_face(d, game::NpcFaceState::Hunting).intensity == doctest::Approx(0.5f));
    const auto fleeing = game::state_face(d, game::NpcFaceState::Fleeing);
    CHECK(fleeing.expression == "Fear");
    CHECK(fleeing.talking_expression == "Fear_NoDeform");
    CHECK(fleeing.intensity == doctest::Approx(1.0f));

    CHECK(game::animated_face_class("npc_VHuman"));
    CHECK(game::animated_face_class("npc_vcop"));
    CHECK_FALSE(game::animated_face_class("npc_VCamera"));
    CHECK_FALSE(game::animated_face_class("npc_VCameraSecurity"));
    CHECK_FALSE(game::animated_face_class("npc_maker"));
    CHECK_FALSE(game::animated_face_class("prop_dynamic"));
}
