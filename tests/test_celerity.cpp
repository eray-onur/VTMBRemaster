// Celerity beyond the original (docs/scripting/disciplines.md#celeritys-feel):
// the world's pace eased, and what is seen and heard of it.
#include "openbl/game/celerity_feel.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

using namespace openbl;

TEST_CASE("Celerity: the world winds down and up again over a quarter of a second, and swells in the last one") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_pawnshop_1");
    sim::Character* c = session.world().player()->character();
    REQUIRE(c);
    // Nothing eases it: at once.
    sim::Character other = *c;
    other.celerity_seen = -1;
    other.set("Active_Celerity", 5);
    CHECK(sim::celerity_rate(other) == doctest::Approx(2.5f));
    CHECK(sim::own_celerity(other) == 1.0f); // (Not one of its own.)

    other.set("Active_Celerity", 0);
    sim::ease_celerity(other, 0.01);
    CHECK(sim::celerity_rate(other) == 1.0f);
    other.set("Active_Celerity", 5);
    sim::ease_celerity(other, 0.01);
    CHECK(sim::celerity_rate(other) == doctest::Approx(1.0f)); // As it was a moment ago,
    float last = 1.0f;
    for (int i = 0; i < 24; ++i) {
        sim::ease_celerity(other, 0.01);
        CHECK(sim::celerity_rate(other) > last);
        CHECK(sim::celerity_rate(other) < 2.5f);
        last = sim::celerity_rate(other);
    }
    sim::ease_celerity(other, 0.02);
    CHECK(sim::celerity_rate(other) == 2.5f); // and a quarter of a second later all of it.
    // A wait set once in the middle of it is as long as the same steps taken.
    for (const auto& [from, to] : {std::pair{0, 5}, std::pair{5, 0}, std::pair{2, 4}}) {
        for (const double wait : {0.1, 0.25, 0.6}) {
            sim::Character c3 = *c;
            c3.celerity_seen = -1;
            c3.celerity_lag = 0;
            c3.set("Active_Celerity", from);
            sim::ease_celerity(c3, 0.01);
            c3.set("Active_Celerity", to);
            sim::ease_celerity(c3, 0.0);
            sim::ease_celerity(c3, 0.05);
            const float told = sim::celerity_wait(c3, static_cast<float>(wait));
            double world = 0;
            for (double t = 0; t < wait - 1e-6; t += 0.0005) {
                world += 0.0005 / sim::celerity_rate(c3);
                sim::ease_celerity(c3, 0.0005);
            }
            CHECK(told == doctest::Approx(world).epsilon(0.01));
        }
    }
    CHECK(sim::celerity_wait(other, 1.0f) == doctest::Approx(0.4f));
    // Ended in the middle of beginning again: from wherever it is.
    other.set("Active_Celerity", 0);
    sim::ease_celerity(other, 0.01);
    CHECK(sim::celerity_rate(other) == doctest::Approx(2.5f));
    sim::ease_celerity(other, 0.1);
    const float between = sim::celerity_rate(other);
    CHECK(between > 1.0f);
    CHECK(between < 2.5f);
    other.set("Active_Celerity", 3);
    sim::ease_celerity(other, 0.0);
    CHECK(sim::celerity_rate(other) == doctest::Approx(between));
    sim::ease_celerity(other, 0.3);
    CHECK(sim::celerity_rate(other) == doctest::Approx(1.0f / 0.62f));

    // The last second.
    auto& time = other.discipline_time["Active_Celerity"];
    time.duration = 10;
    time.remaining = 5;
    CHECK(sim::celerity_ending(other, false) == 0.0f);
    time.remaining = -1; // No end.
    CHECK(sim::celerity_ending(other, false) == 0.0f);
    float most = 0, before = 0;
    int swells = 0;
    bool rising = false;
    for (double left = 0.999; left > 0; left -= 0.01) {
        time.remaining = left;
        const float e = sim::celerity_ending(other, false);
        CHECK(e >= 0.0f);
        CHECK(e <= 1.0f);
        swells += e > before && !rising ? 1 : 0;
        rising = e > before;
        before = e;
        most = std::max(most, e);
    }
    CHECK(swells == 3);
    CHECK(most > 0.7f);
}

TEST_CASE("Celerity's feel: the view's widening, a bullet heard once, the air stirred, dust that hangs") {
    game::CelerityFeel feel;
    // Loaded in the middle of it: nothing begins.
    feel.update(0.01f, 0.01f, 5, {0, 0, 0});
    CHECK(feel.widen() == 1.0f);
    feel.clear();
    feel.update(0.01f, 0.01f, 0, {0, 0, 0});
    CHECK(feel.widen() == 1.0f);
    float widest = 1.0f, narrowest = 1.0f;
    for (int i = 0; i < 100; ++i) {
        feel.update(0.01f, 0.004f, 5, {0, 0, 0});
        widest = std::max(widest, feel.widen());
    }
    CHECK(widest == doctest::Approx(1.08f).epsilon(0.003));
    CHECK(feel.widen() == 1.0f);

    // Bullets: one past the head, one too far off, one behind the player already.
    const std::vector<game::CelerityFeel::Flying> far_off{{1, {500, 30, 60}, {-1, 0, 0}, 660}};
    CHECK(feel.passing(far_off, {0, 0, 60}).empty());
    const std::vector<game::CelerityFeel::Flying> here{
        {1, {20, 30, 60}, {-1, 0, 0}, 660}, {2, {20, 300, 60}, {-1, 0, 0}, 660}, {3, {-200, 10, 60}, {-1, 0, 0}, 660}};
    const auto heard = feel.passing(here, {0, 0, 60});
    REQUIRE(heard.size() == 1);
    CHECK(heard[0].at[0] == doctest::Approx(0.0f));
    CHECK(heard[0].at[1] == doctest::Approx(30.0f));
    CHECK(heard[0].volume > 0.7f);
    CHECK(feel.passing(here, {0, 0, 60}).empty()); // Once.

    // The player's way, and the dust by it.
    for (int i = 1; i <= 20; ++i) {
        feel.update(0.016f, 0.0064f, 5, {static_cast<float>(i) * 10.0f, 0, 0});
    }
    CHECK(feel.steps().size() > 15);
    CHECK(feel.steps().front().direction[0] == doctest::Approx(1.0f));
    const formats::Vec3 near{150, 5, 40}, off{150, 100, 40}, over{150, 5, 200};
    CHECK(feel.stirred(off) == off);
    CHECK(feel.stirred(over) == over);
    CHECK(feel.stirred(near)[0] > near[0] + 3.0f); // Drawn along.
    const formats::Vec3 moved = feel.stirred(near);
    CHECK(std::hypot(moved[0] - near[0], moved[1] - near[1], moved[2] - near[2]) < 40.0f);
    std::mt19937 rng(1);
    feel.kick_up({200, 0, 0}, 0.5f, rng);
    const std::size_t grains = feel.grains().size();
    CHECK(grains == 20);
    feel.update(0.016f, 0.0064f, 5, {210, 0, 0});
    CHECK(std::all_of(feel.grains().begin(), feel.grains().end(), [](const auto& g) { return g.position[2] > 0.0f; }));
    // Put somewhere else: no way between.
    feel.update(0.016f, 0.0064f, 5, {5000, 0, 0});
    CHECK(feel.steps().size() == 1);

    // Ended: narrower for a moment, and all of it gone.
    for (int i = 0; i < 300; ++i) {
        feel.update(0.01f, 0.01f, 0, {5000, 0, 0});
        narrowest = std::min(narrowest, feel.widen());
    }
    CHECK(narrowest == doctest::Approx(0.965f).epsilon(0.003));
    CHECK(feel.widen() == 1.0f);
    CHECK(feel.steps().empty());
    CHECK(feel.grains().empty());
    feel.kick_up({0, 0, 0}, 0.5f, rng);
    CHECK(feel.grains().empty()); // Only under it.
}
