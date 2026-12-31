#include <doctest/doctest.h>

#include "openbl/game/npc_combat.hpp"
#include "openbl/game/shells.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <set>

using openbl::game::Ejection;
using openbl::game::Shells;
using Vec3 = openbl::formats::Vec3;

namespace {

// A floor at z = 0.
Shells::Hit floor_trace(const Vec3& a, const Vec3& b) {
    if (a[2] < 0.0f) {
        return {1.0f, {}, true, false};
    }
    if (b[2] >= 0.0f) {
        return {};
    }
    return {a[2] / (a[2] - b[2]), {0, 0, 1}, false, false};
}

} // namespace

TEST_CASE("Shells: thrown, bouncing, at rest, faded out (docs/formats/models.md#shells-and-clips)") {
    Shells shells;
    shells.eject({1, 0, 1}, {0, 0, 50}, {1, 0, 0}, {0, 0, 0}, {0, 90, 0}, 10.0);
    shells.eject({3, 4, 1}, {0, 0, 50}, {0, 1, 0}, {0, 0, 0}, {20, 0, 0}, 10.0);
    REQUIRE(shells.size() == 2);
    std::size_t heard = 0;
    std::map<int, Shells::Look> last;
    double rested = 0, gone = 0;
    std::size_t looks_at_rest = 0;
    for (double t = 10.0; t < 20.0; t += 1.0 / 144.0) {
        shells.update(t, 800.0f, floor_trace);
        heard += shells.sounds().size();
        for (const auto& s : shells.sounds()) {
            CHECK(s.volume <= 0.8f);
            CHECK(s.volume >= Shells::kSilent);
        }
        const auto& looks = shells.changed();
        for (const auto& l : looks) {
            CHECK(l.slot == 0); // The first of its type.
            if (!l.gone) {
                last[l.type] = l;
                CHECK(l.at[2] >= -0.01f);
            }
        }
        if (rested == 0 && shells.resting() == 2) {
            rested = t;
        } else if (rested > 0 && t > rested + 0.1 && t < 15.0) {
            looks_at_rest += looks.size();
            CHECK(shells.traces() == 0);
        }
        if (gone == 0 && shells.size() == 0) {
            gone = t;
        }
    }
    CHECK(heard >= 2);
    CHECK(rested > 10.3);
    CHECK(rested < 14.0);
    CHECK(looks_at_rest == 0); // Lying there they cost nothing.
    // 5 to 6 s, then 2 s of fading.
    CHECK(gone > 17.0);
    CHECK(gone < 18.1);
    // A shell lies level, a clip on its side.
    CHECK(last[0].angles[0] == doctest::Approx(0.0f));
    CHECK(last[0].angles[2] == doctest::Approx(0.0f));
    CHECK(last[4].angles[0] == doctest::Approx(-90.0f));
}

TEST_CASE("Shells: never more than the pool holds, the oldest making way, their models used again") {
    Shells shells;
    std::size_t models = 0, most = 0;
    std::set<std::pair<int, std::size_t>> shown;
    // Ten machine pistols for a minute, and a gun asking for a million at once.
    double t = 0;
    for (int frame = 0; frame < 60 * 60; ++frame) {
        t = frame / 60.0;
        for (int gun = 0; gun < 2; ++gun) {
            shells.eject({2, gun % 2 ? 2 : 0, 1}, {0, 0, 50}, {1, 0, 0}, {0, 0, 0}, {0, 0, 0}, t);
        }
        if (frame == 1000) {
            shells.eject({1, 1, 1000000}, {0, 0, 50}, {1, 0, 0}, {0, 0, 0}, {0, 0, 0}, t);
        }
        shells.update(t, 800.0f, floor_trace);
        CHECK(shells.sounds().size() <= Shells::kMostSounds);
        for (const auto& l : shells.changed()) {
            CHECK(l.slot < Shells::kCapacity);
            if (l.gone) {
                shown.erase({l.type, l.slot});
            } else {
                shown.insert({l.type, l.slot});
            }
            models = std::max(models, l.slot + 1);
        }
        most = std::max(most, shells.size());
        // What is on the screen is what there is: none left behind, none twice.
        REQUIRE(shown.size() == shells.size());
    }
    CHECK(most == Shells::kCapacity);
    CHECK(models <= Shells::kCapacity);
    for (int i = 0; i < 60 * 9; ++i) {
        shells.update(t += 1.0 / 60.0, 800.0f, floor_trace);
        for (const auto& l : shells.changed()) {
            if (l.gone) {
                shown.erase({l.type, l.slot});
            }
        }
    }
    CHECK(shells.size() == 0);
    CHECK(shown.empty());
}

TEST_CASE("Shells: a faster picture traces no more, a hitch is let go") {
    auto traced = [](double frame) {
        Shells shells(7);
        for (int i = 0; i < 50; ++i) {
            shells.eject({1, 0, 1}, {0, 0, 5000}, {1, 0, 0}, {0, 0, 0}, {0, 0, 0}, 0.0);
        }
        std::size_t all = 0;
        for (double t = 0; t < 1.0; t += frame) {
            shells.update(t, 800.0f, floor_trace);
            all += shells.traces();
        }
        return all;
    };
    CHECK(traced(1.0 / 300.0) <= traced(1.0 / 60.0) + 100);
    Shells shells;
    shells.eject({1, 0, 1}, {0, 0, 5000}, {1, 0, 0}, {0, 0, 0}, {0, 0, 0}, 0.0);
    shells.update(0.0, 800.0f, floor_trace);
    shells.update(3.0, 800.0f, floor_trace);
    CHECK(shells.traces() <= Shells::kMostSteps);
}

TEST_CASE("Shells: off a door that opens under them they fall") {
    Shells shells;
    bool there = true;
    const auto trace = [&](const Vec3& a, const Vec3& b) {
        if (there && a[2] >= 40.0f && b[2] < 40.0f) {
            return Shells::Hit{(a[2] - 40.0f) / (a[2] - b[2]), {0, 0, 1}, false, true};
        }
        return floor_trace(a, b);
    };
    shells.add(0, {0, 0, 50}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, 0.0);
    double t = 0;
    Vec3 at{};
    auto run = [&](double until) {
        for (; t < until; t += 1.0 / 60.0) {
            shells.update(t, 800.0f, trace);
            for (const auto& l : shells.changed()) {
                at = l.at;
            }
        }
    };
    run(3.0);
    CHECK(shells.resting() == 1);
    CHECK(at[2] == doctest::Approx(40.0f).epsilon(0.01));
    there = false;
    run(4.8);
    CHECK(at[2] == doctest::Approx(0.0f).epsilon(0.01));
}

TEST_CASE("Volleys of projectiles are gone as they hit; bolts fired alone stay") {
    using openbl::game::projectile_stays;
    CHECK(projectile_stays(false, 1));       // The crossbows.
    CHECK(projectile_stays(true, 1));        // The throwing star.
    CHECK_FALSE(projectile_stays(false, 16)); // Mods' dragon's breath.
    CHECK(projectile_stays(true, 16));       // One whose item asks for it.
}

TEST_CASE("Shells: the angles of a frame") {
    const auto a = openbl::game::frame_angles({0, 1, 0}, {-1, 0, 0}, {0, 0, 1});
    CHECK(a[0] == doctest::Approx(0.0f));
    CHECK(a[1] == doctest::Approx(90.0f));
    CHECK(a[2] == doctest::Approx(0.0f));
    CHECK(openbl::game::frame_angles({0, 0, -1}, {0, 1, 0}, {1, 0, 0})[0] == doctest::Approx(90.0f));
}
