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
