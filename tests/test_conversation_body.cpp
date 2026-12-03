#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/vdata.hpp"
#include "openbl/game/conversation_body.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/session.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cctype>
#include <map>

using namespace openbl;

namespace {

formats::Disposition entry(std::string name, formats::VdataFields fields, formats::VdataFields eyes = {}) {
    formats::Disposition d;
    d.name = std::move(name);
    d.fields = std::move(fields);
    d.eye_target = std::move(eyes);
    return d;
}

// A model's sequences by label: stance loops of 6.7 s (201 frames at 30 fps).
struct Model {
    std::map<std::string, game::StanceSequence> sequences;
    void add(const std::string& label, float duration = 6.7f, bool looping = true) {
        std::string key = label;
        for (char& c : key) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        sequences[key] = {label, duration, looping};
    }
    game::ConversationBody body(std::uint32_t seed) const {
        return game::ConversationBody(
            [this](std::string_view label) -> std::optional<game::StanceSequence> {
                std::string key(label);
                for (char& c : key) {
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                }
                const auto it = sequences.find(key);
                return it == sequences.end() ? std::nullopt : std::optional(it->second);
            },
            [] { return std::optional(game::StanceSequence{"idle01", 2.5f, true}); }, seed);
    }
};

std::vector<game::DispositionParams> table() {
    return game::resolve_dispositions({
        entry("Error", {{"DispositionLevel", "1"}}),
        entry("Neutral",
              {{"DispositionLevel", "1"},
               {"Animation Name", "Neutral"},
               {"Talking Stance Change Threshold", "0.15"},
               {"Talking Stance Change Chance", "65"},
               {"Standing Fidget Chance", "50"},
               {"Standing Stance Change Threshold", "3.0"},
               {"Standing stance Change Chance", "80"},
               {"Eye Turn Rate", "0.9"}},
              {{"Fidget Points", "[-1,-1,-1]"}, {"Min Interval", "5"}, {"Max Interval", "8"}, {"Eye Turn Rate", "0.3"}}),
        entry("Therese", {{"Animation Name", "Therese"}}),
        entry("Flirtatious", {{"Animation Name", "Flirt"}}),
        entry("Fear", {{"Animation Name", "Fear"}}),
        entry("Fear", {{"DispositionLevel", "2"}, {"Animation Name", "Very Frightened"}, {"Talking Stance Change Chance", "30"}}),
        entry("Anger", {{"Animation Name", "Anger"}}, {{"Fidget Points", "[0,2,12]"}, {"Hold Min", "1"}}),
        entry("Joy", {{"DispositionLevel", "3"}, {"CopyDataFrom", "Anger"}}),
    });
}

} // namespace

TEST_CASE("Conversation body: dispositions as vampire.dll reads them") {
    const auto t = table();
    REQUIRE(t.size() == 8);
    // Before Neutral, the built-in template; after it, Neutral's values.
    CHECK(t[0].talking_threshold == 35.0f);
    CHECK(t[0].talking_chance == 20);
    CHECK(t[0].animation == "neutral");
    CHECK(t[1].standing_chance == 80); // Its key's case differs.
    CHECK(t[1].eye_turn_rate == 0.9f);
    CHECK(t[1].fidget_turn_rate == 0.3f); // EyeTarget's own rate.
    CHECK(t[1].min_interval == 5.0f);
    CHECK(t[2].animation == "therese");
    CHECK(t[2].talking_threshold == 0.15f);
    CHECK(t[2].fidget_chance == 50);
    CHECK(t[5].level == 2);
    CHECK(t[5].animation == "very frightened");
    CHECK(t[5].talking_chance == 30);
    CHECK(t[6].fidget_points == std::array<int, 3>{0, 2, 9}); // Clamped to 9.
    CHECK(t[6].hold_min == 1.0f);
    // CopyDataFrom: Anger's values, then its own.
    CHECK(t[7].animation == "anger");
    CHECK(t[7].level == 3);
    CHECK(t[7].hold_min == 1.0f);

    // Found by the start of the name, from the level down.
    CHECK(game::find_disposition(t, "Flirt", 1) == 3);
    CHECK(game::find_disposition(t, "fear", 1) == 4);
    CHECK(game::find_disposition(t, "Fear", 2) == 5);
    CHECK(game::find_disposition(t, "Fear", 7) == 5);
    CHECK(game::find_disposition(t, "Joy", 1) == 1); // Joy has only level 3: Neutral.
    CHECK(game::find_disposition(t, "Joy", 3) == 7);
    CHECK(game::find_disposition(t, "Nonsense", 1) == 1);
    CHECK(game::find_disposition(t, "Neutral", 3) == 1);
}

TEST_CASE("Conversation body: stances picked as vampire.dll picks them") {
    const auto t = table();
    const game::DispositionParams& neutral = t[1];
    Model model;
    for (const char* k : {"1", "2", "3"}) {
        model.add(std::string("Stance_Neutral_Idle_") + k);
        model.add(std::string("Stance_Anger_Idle_") + k);
        model.add(std::string("Stance_Therese_Idle_") + k);
        model.add(std::string("Stance_Therese_Fidget_") + k, 4.0f);
    }
    model.add("Stance_Fear_Idle_1");
    model.add("stance_trans_neutral_2_anger_2", 1.0f, false);
    model.add("Smiling_Jack_line141_col_E", 5.0f, false);

    SUBCASE("talking: the idle plays on; a long pause changes stance two times in three") {
        auto body = model.body(1);
        body.set_disposition(neutral, 0.0f);
        CHECK(body.label().empty()); // Nothing shown before the conversation begins.
        body.begin(0.0f);
        CHECK(body.label() == "Stance_Neutral_Idle_1");
        const auto first = body.number();
        for (float now = 0.0f; now < 30.0f; now += 0.1f) {
            body.update(now, true);
        }
        CHECK(body.number() == first); // Looped on.
        for (int i = 0; i < 100; ++i) {
            body.silence(0.15f, 31.0f); // Not longer than the threshold.
        }
        CHECK(body.number() == first);
        int changes = 0;
        for (int i = 0; i < 2000; ++i) {
            const int before = body.stance();
            const auto shown = body.number();
            body.silence(0.3f, 32.0f + static_cast<float>(i));
            if (body.number() != shown) {
                ++changes;
                CHECK(body.stance() != before);
                CHECK(body.label() == "Stance_Neutral_Idle_" + std::to_string(body.stance() + 1));
            }
        }
        // 65 > RandomInt(1, 100): 64 in 100.
        CHECK(changes > 1180);
        CHECK(changes < 1380);
    }

    SUBCASE("waiting: another stance at a loop's end, three seconds after the last change") {
        int changed = 0;
        for (std::uint32_t seed = 0; seed < 2000; ++seed) {
            auto body = model.body(seed);
            body.set_disposition(neutral, 0.0f);
            body.begin(0.0f);
            body.update(6.6f, false);
            CHECK(body.stance() == 0); // Not yet at its end.
            body.update(6.7f, false);
            changed += body.stance() != 0;
            if (body.stance() != 0) {
                // The next pick goes back to the stance's idle: the same loop, on.
                const auto n = body.number();
                body.update(13.4f, false);
                CHECK(body.number() == n);
            }
        }
        CHECK(changed > 1500); // 79 in 100.
        CHECK(changed < 1660);
        // Within three seconds of a change, no change at a loop's end (1 s loops).
        Model quick;
        for (const char* k : {"1", "2", "3"}) {
            quick.add(std::string("Stance_Sad_Idle_") + k, 1.0f);
        }
        game::DispositionParams sad = neutral;
        sad.name = "Sad";
        sad.animation = "sad";
        auto body = quick.body(5);
        body.set_disposition(sad, 0.0f);
        body.begin(0.0f);
        while (body.stance() == 0) {
            body.silence(1.0f, 0.5f);
        }
        const int stance = body.stance();
        for (float now = 0.5f; now < 3.45f; now += 0.05f) {
            body.update(now, false);
        }
        CHECK(body.stance() == stance);
    }

    SUBCASE("waiting: Therese fidgets, then goes back to her idle") {
        int fidgets = 0;
        for (std::uint32_t seed = 0; seed < 1000; ++seed) {
            auto body = model.body(seed);
            body.set_disposition(t[2], 0.0f);
            body.begin(0.0f);
            body.update(6.7f, false);
            if (body.label() == "Stance_Therese_Fidget_1") {
                ++fidgets;
                body.update(6.7f + 4.0f, false);
                CHECK(body.label() == "Stance_Therese_Idle_1");
            }
        }
        CHECK(fidgets > 430); // 50 > RandomInt(1, 100): 49 in 100.
        CHECK(fidgets < 550);
    }

    SUBCASE("a new disposition switches at once, through its transition") {
        auto body = model.body(3);
        body.set_disposition(neutral, 0.0f);
        body.begin(0.0f);
        // Into stance 2, then Anger: stance_trans_neutral_2_anger_2, then
        // Anger's idle 2.
        while (body.stance() != 1) {
            body.silence(1.0f, 1.0f);
        }
        body.set_disposition(t[6], 2.0f);
        CHECK(body.label() == "stance_trans_neutral_2_anger_2");
        body.update(2.9f, true);
        CHECK(body.label() == "stance_trans_neutral_2_anger_2");
        body.update(3.0f, true);
        CHECK(body.label() == "Stance_Anger_Idle_2");
        // The same disposition again: nothing changes.
        const auto n = body.number();
        body.set_disposition(t[6], 4.0f);
        CHECK(body.number() == n);
        // Without a transition, the new disposition's idle in the same stance.
        body.set_disposition(neutral, 5.0f);
        CHECK(body.label() == "Stance_Neutral_Idle_2");
    }

    SUBCASE("stances a model lacks") {
        auto body = model.body(1);
        // Fear has idle 1 only: idles 2 and 3 are idle 1.
        const auto& fear = body.stances("fear");
        CHECK(fear.idle[1].label == "Stance_Fear_Idle_1");
        CHECK(fear.idle[2].label == "Stance_Fear_Idle_1");
        CHECK(fear.fidget[0].label == "Stance_Fear_Idle_1");
        // No sequences at all ("very frightened"): the heaviest idle.
        const auto& very = body.stances("very frightened");
        for (std::size_t k = 0; k < 3; ++k) {
            CHECK(very.idle[k].label == "idle01");
            CHECK(very.trans[k][0].label == "idle01");
        }
        // A transition missing: the idle it leads to.
        CHECK(body.stances("neutral").trans[0][2].label == "Stance_Neutral_Idle_3");
    }

    SUBCASE("a line's sequence plays to its end, then the stance; cut short, the stance at once") {
        auto body = model.body(1);
        body.set_disposition(neutral, 0.0f);
        body.begin(0.0f);
        CHECK_FALSE(body.sequence("Smiling_Jack_line9999_col_E", 1.0f));
        CHECK(body.label() == "Stance_Neutral_Idle_1");
        REQUIRE(body.sequence("Smiling_Jack_line141_col_E", 1.0f));
        CHECK(body.label() == "Smiling_Jack_line141_col_E");
        body.update(5.9f, false);
        CHECK(body.label() == "Smiling_Jack_line141_col_E");
        body.update(6.0f, true);
        CHECK(body.label() == "Stance_Neutral_Idle_1");
        body.interrupt(6.5f); // Nothing to cut.
        CHECK(body.label() == "Stance_Neutral_Idle_1");
        REQUIRE(body.sequence("Smiling_Jack_line141_col_E", 7.0f));
        body.interrupt(8.0f);
        CHECK(body.label() == "Stance_Neutral_Idle_1");
    }
}

TEST_CASE("Conversation body integration: the diner's Doris and Killer in their stances") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sm_diner_1");
    const auto t = game::resolve_dispositions(session.dispositions());
    CHECK(t.size() == 36); // The six lines with a missing quote still load.
    const game::DispositionParams& neutral = t[game::find_disposition(t, "Neutral", 1)];
    CHECK(neutral.talking_threshold == doctest::Approx(0.15f));
    CHECK(neutral.talking_chance == 65);
    CHECK(neutral.standing_threshold == doctest::Approx(3.0f));
    CHECK(neutral.standing_chance == 80);
    CHECK(neutral.fidget_chance == 50);
    CHECK(neutral.eye_turn_rate == doctest::Approx(0.9f));
    CHECK(neutral.fidget_turn_rate == doctest::Approx(0.3f));
    CHECK(neutral.hold_max == doctest::Approx(0.25f));
    // Scripts call Flirtatious "Flirt" (99 calls).
    CHECK(t[game::find_disposition(t, "Flirt", 1)].animation == "flirt");
    CHECK(t[game::find_disposition(t, "Fear", 2)].animation == "very frightened");
    CHECK(t[game::find_disposition(t, "Anger", 1)].fidget_points == std::array<int, 3>{0, 2, 0});
    CHECK(t[game::find_disposition(t, "Apathy", 1)].fidget_points == std::array<int, 3>{7, 8, 9});

    sim::World& world = session.world();
    game::NpcActions actions(fs);
    auto body_of = [&](sim::EntityId id) {
        const auto stance = [](const game::NpcActions::SequenceInfo& s) {
            return game::StanceSequence{s.label, s.duration, s.looping};
        };
        return game::ConversationBody(
            [&, id, stance](std::string_view label) -> std::optional<game::StanceSequence> {
                const auto s = actions.sequence(world, id, label);
                return s ? std::optional(stance(*s)) : std::nullopt;
            },
            [&, id, stance]() -> std::optional<game::StanceSequence> {
                const auto s = actions.heaviest(world, id, "ACT_IDLE");
                return s ? std::optional(stance(*s)) : std::nullopt;
            },
            1);
    };
    // Doris (female): Neutral's three idles from the shared stances.mdl,
    // 201-frame loops; the heaviest idle is misc.mdl's idle01.
    const sim::EntityId doris = world.find_by_name("Doris").front();
    auto body = body_of(doris);
    const auto& stances = body.stances("neutral");
    for (std::size_t k = 0; k < 3; ++k) {
        CHECK(formats::iequals(stances.idle[k].label, "Stance_Neutral_Idle_" + std::to_string(k + 1)));
        CHECK(stances.idle[k].duration == doctest::Approx(200.0f / 30.0f));
        CHECK(stances.idle[k].looping);
    }
    const auto idle = actions.heaviest(world, doris, "ACT_IDLE");
    REQUIRE(idle);
    CHECK(formats::iequals(idle->label, "idle01"));
    CHECK(idle->looping);
    CHECK(formats::iequals(body.stances("very frightened").idle[0].label, "idle01"));
    body.set_disposition(neutral, 0.0f);
    body.begin(0.0f);
    CHECK(formats::iequals(body.label(), "Stance_Neutral_Idle_1"));
    // The Killer (male) has the one transition: Neutral 1 to 2.
    auto killer = body_of(world.find_by_name("Killer").front());
    const auto& his = killer.stances("neutral");
    CHECK(formats::iequals(his.trans[0][1].label, "Stance_Neutral_Trans_1_2"));
    CHECK(formats::iequals(his.trans[1][0].label, "Stance_Neutral_Idle_1"));
}
