#include "openbl/game/eye_gaze.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <vector>

using namespace openbl;

namespace {

game::DispositionParams neutral() {
    game::DispositionParams d;
    d.name = "Neutral";
    d.eye_turn_rate = 0.9f;
    d.fidget_points = {-1, -1, -1};
    d.min_interval = 5.0f;
    d.max_interval = 8.0f;
    d.hold_min = 0.15f;
    d.hold_max = 0.25f;
    d.fidget_turn_rate = 0.3f;
    return d;
}

} // namespace

TEST_CASE("Eye gaze: keypad directions are 20 degrees off, 25 units out") {
    const formats::Vec3 eyes{0, 0, 64}, ahead{1, 0, 0};
    const float c = 25.0f * std::cos(20.0f / 57.29578f), s = 25.0f * std::sin(20.0f / 57.29578f);
    auto near = [](const formats::Vec3& a, const formats::Vec3& b) {
        return std::abs(a[0] - b[0]) < 1e-3f && std::abs(a[1] - b[1]) < 1e-3f && std::abs(a[2] - b[2]) < 1e-3f;
    };
    CHECK(near(game::EyeGaze::keypad_point(eyes, ahead, 5), {25, 0, 64}));
    CHECK(near(game::EyeGaze::keypad_point(eyes, ahead, 2), {c, 0, 64 - s}));  // Down.
    CHECK(near(game::EyeGaze::keypad_point(eyes, ahead, 8), {c, 0, 64 + s}));  // Up.
    CHECK(near(game::EyeGaze::keypad_point(eyes, ahead, 4), {c, s, 64}));      // The NPC's left.
    CHECK(near(game::EyeGaze::keypad_point(eyes, ahead, 6), {c, -s, 64}));     // Its right.
    const auto up_right = game::EyeGaze::keypad_point(eyes, ahead, 9);
    CHECK(up_right[2] > 64.0f);
    CHECK(up_right[1] < 0.0f);
}

TEST_CASE("Eye gaze: the partner within 30 degrees, eased there at the eye turn rate") {
    game::EyeGaze gaze(1);
    gaze.set_disposition(neutral());
    const formats::Vec3 eyes{0, 0, 64}, ahead{1, 0, 0};
    // Within the cone: at once on the first update.
    const formats::Vec3 player{100, 10, 64};
    auto at = gaze.update(0.0f, 0.0f, eyes, ahead, player);
    CHECK(at == player);
    // Outside it (45 degrees): 25 units ahead, 90% of the way per 0.03 s.
    at = gaze.update(0.03f, 0.03f, eyes, ahead, formats::Vec3{100, 100, 64});
    CHECK(at[0] == doctest::Approx(100.0f + (25.0f - 100.0f) * 0.9f));
    CHECK(at[1] == doctest::Approx(10.0f - 10.0f * 0.9f));
    // The same whatever the frame rate: two 0.015 s steps make one of 0.03 s.
    game::EyeGaze a(1), b(1);
    a.set_disposition(neutral());
    b.set_disposition(neutral());
    a.update(0.0f, 0.0f, eyes, ahead, player);
    b.update(0.0f, 0.0f, eyes, ahead, player);
    const auto one = a.update(0.03f, 0.03f, eyes, ahead, std::nullopt);
    b.update(0.015f, 0.015f, eyes, ahead, std::nullopt);
    const auto two = b.update(0.03f, 0.015f, eyes, ahead, std::nullopt);
    CHECK(one[0] == doctest::Approx(two[0]));
    // No partner: ahead.
    game::EyeGaze alone(2);
    alone.set_disposition(neutral());
    CHECK(alone.update(0.0f, 0.0f, eyes, ahead, std::nullopt) == formats::Vec3{25, 0, 64});
}

TEST_CASE("Eye gaze: glances every 5 to 8 seconds, held 0.15 to 0.25 s") {
    game::EyeGaze gaze(7);
    gaze.set_disposition(neutral());
    const formats::Vec3 eyes{0, 0, 64}, ahead{1, 0, 0}, player{100, 0, 64};
    struct Glance {
        float start = 0, end = -1;
        int direction = 0;
    };
    std::vector<Glance> glances;
    for (int i = 0; i <= 60 * 60; ++i) {
        const float now = static_cast<float>(i) / 60.0f;
        gaze.update(now, 1.0f / 60.0f, eyes, ahead, player);
        const int d = gaze.direction();
        if (d != 0 && (glances.empty() || glances.back().end >= 0)) {
            glances.push_back({now, -1, d});
        } else if (d == 0 && !glances.empty() && glances.back().end < 0) {
            glances.back().end = now;
        }
    }
    REQUIRE(glances.size() >= 6);
    CHECK(glances.size() <= 12);
    CHECK(glances.front().start >= 5.0f); // Not at once.
    CHECK(glances.front().start <= 8.1f);
    for (std::size_t i = 0; i < glances.size(); ++i) {
        CHECK(glances[i].direction >= 1);
        CHECK(glances[i].direction <= 9);
        if (glances[i].end >= 0) {
            // Held at least the hold once there; the eyes get there in a few
            // updates at the glance's rate (0.3 per 0.03 s).
            CHECK(glances[i].end - glances[i].start >= 0.15f);
            CHECK(glances[i].end - glances[i].start <= 0.8f);
        }
        if (i > 0) {
            CHECK(glances[i].start - glances[i - 1].start >= 5.0f);
        }
    }

    // Anger's points [0, 2, 0]: the partner, down, the partner, done.
    game::DispositionParams anger = neutral();
    anger.name = "Anger";
    anger.fidget_points = {0, 2, 0};
    game::EyeGaze angry(3);
    angry.set_disposition(anger);
    std::vector<int> seen;
    for (int i = 0; i <= 60 * 12; ++i) {
        angry.update(static_cast<float>(i) / 60.0f, 1.0f / 60.0f, eyes, ahead, player);
        if (seen.empty() || seen.back() != angry.direction()) {
            seen.push_back(angry.direction());
        }
    }
    REQUIRE(seen.size() >= 3);
    CHECK(seen[0] == 0);
    CHECK(seen[1] == 2);
    CHECK(seen[2] == 0);
}

// vampire.dll's random look (0x1026ba90): who an idle NPC's eyes settle on.
TEST_CASE("Eye gaze: a map's look holds the eyes on its point, and ahead while the point is out of the cone") {
    const formats::Vec3 eyes{0, 0, 64}, ahead{1, 0, 0};
    game::EyeGaze gaze(5);
    gaze.set_disposition(neutral());
    const std::vector<game::LookCandidate> about{game::LookCandidate{2, {200, 0, 64}, {200, 0, 0}}};
    game::Look look;
    look.candidates = about;
    look.self = 1;
    // There at once: no easing, and nobody about is looked at meanwhile
    // (vampire.dll 0x10325670 in place of the NPC's own eye update).
    look.scripted = formats::Vec3{100, 30, 50};
    auto at = gaze.update(0.0f, 0.0f, eyes, ahead, look);
    CHECK(at == formats::Vec3{100, 30, 50});
    CHECK(gaze.looking_at() == sim::kNoEntity);
    // Behind it: 300 units ahead (0x10325da0).
    look.scripted = formats::Vec3{-100, 0, 64};
    at = gaze.update(0.03f, 0.03f, eyes, ahead, look);
    CHECK(at == formats::Vec3{300, 0, 64});
    // Let go, its own looks again.
    look.scripted.reset();
    for (int i = 2; i <= 40 && gaze.looking_at() != 2; ++i) {
        gaze.update(static_cast<float>(i) * 0.03f, 0.03f, eyes, ahead, look);
    }
    CHECK(gaze.looking_at() == 2);
}

TEST_CASE("Eye gaze: an idle NPC looks at whoever is nearest ahead of it") {
    const formats::Vec3 eyes{0, 0, 64}, ahead{1, 0, 0}, origin{0, 0, 0};
    const auto someone = [](sim::EntityId id, float x, float y) {
        return game::LookCandidate{id, {x, y, 64}, {x, y, 0}};
    };
    const auto pick = [&](std::vector<game::LookCandidate> c) {
        return game::pick_look(eyes, ahead, 0.0f, origin, c, 1);
    };
    CHECK(pick({someone(2, 200, 0)}) == 2);
    CHECK(pick({someone(2, 200, 150)}) == sim::kNoEntity); // 37 degrees off.
    CHECK(pick({someone(2, 200, 100)}) == 2);              // 27 degrees.
    CHECK(pick({someone(2, -100, 0)}) == sim::kNoEntity);  // Behind: outside the sphere ahead.
    CHECK(pick({someone(2, 650, 0)}) == sim::kNoEntity);   // Past it.
    CHECK(pick({someone(2, 590, 0)}) == 2);
    CHECK(pick({someone(2, 300, 0), someone(3, 100, 10)}) == 3); // The nearer.
    CHECK(pick({someone(1, 100, 0)}) == sim::kNoEntity);         // Not itself.

    game::EyeGaze gaze(5);
    gaze.set_disposition(neutral());
    std::vector<game::LookCandidate> about{someone(2, 200, 0)};
    game::Look look;
    look.candidates = about;
    look.self = 1;
    // No one to talk to or fight: the candidate, held 1 to 5 whole seconds.
    auto at = gaze.update(0.0f, 0.0f, eyes, ahead, look);
    CHECK(gaze.looking_at() == 2);
    CHECK(at == formats::Vec3{200, 0, 64});
    // It walks out of the cone: dropped at once; no one else: ahead, tried again in 0.5 s.
    about[0] = someone(2, 0, 200);
    look.candidates = about;
    for (int i = 1; i <= 10; ++i) {
        at = gaze.update(static_cast<float>(i) * 0.03f, 0.03f, eyes, ahead, look);
    }
    CHECK(gaze.looking_at() == sim::kNoEntity);
    CHECK(at[0] == doctest::Approx(25.0f).epsilon(0.01));
    about[0] = someone(2, 150, 0);
    look.candidates = about;
    gaze.update(0.5f, 0.03f, eyes, ahead, look);
    CHECK(gaze.looking_at() == sim::kNoEntity); // Not yet.
    gaze.update(0.85f, 0.03f, eyes, ahead, look);
    CHECK(gaze.looking_at() == 2);
    // An enemy in the cone comes first; whom it talks to before that, and
    // random looks stay off for 2 s after.
    look.enemy = formats::Vec3{100, 20, 64};
    at = gaze.update(1.0f, 10.0f, eyes, ahead, look);
    CHECK(at[1] == doctest::Approx(20.0f));
    look.partner = formats::Vec3{100, -20, 64};
    at = gaze.update(1.1f, 10.0f, eyes, ahead, look);
    CHECK(at[1] == doctest::Approx(-20.0f));
    look.partner.reset();
    look.enemy.reset();
    about[0] = someone(2, 0, 200); // Its old look is gone too.
    look.candidates = about;
    gaze.update(1.2f, 0.03f, eyes, ahead, look);
    about[0] = someone(2, 150, 0);
    look.candidates = about;
    gaze.update(2.0f, 0.03f, eyes, ahead, look);
    CHECK(gaze.looking_at() == sim::kNoEntity); // Still within 2 s of the partner.
    gaze.update(3.2f, 0.03f, eyes, ahead, look);
    CHECK(gaze.looking_at() == 2);
}
