#include "openbl/game/lasting_blood.hpp"

#include <doctest/doctest.h>

#include <algorithm>

using namespace openbl;
using game::BloodPools;

TEST_CASE("Lasting blood: pools spread, stay, and fade once their body is gone") {
    BloodPools pools;
    bool there = true;
    const auto present = [&](std::int32_t) { return there; };
    pools.bleed(7, {10, 20, 0}, 60.0f, 100.0f);
    pools.bleed(7, {10, 20, 0}, 60.0f, 101.0f); // Bleeding already.
    REQUIRE(pools.pools().size() == 1);

    // Placed at once, at a fifth of its size.
    auto changes = pools.update(100.0f, present);
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].kind == BloodPools::Change::Kind::Place);
    CHECK(changes[0].size == doctest::Approx(60.0f * BloodPools::kStart));
    const std::uint64_t key = changes[0].key;
    CHECK(key != 0);

    // Grows in steps, quickly at first, to the whole of it, then no more.
    float last = changes[0].size;
    int placings = 0;
    for (float t = 100.1f; t < 100.0f + BloodPools::kSpread + 5.0f; t += 0.1f) {
        for (const auto& c : pools.update(t, present)) {
            CHECK(c.kind == BloodPools::Change::Kind::Place);
            CHECK(c.size > last);
            last = c.size;
            ++placings;
        }
    }
    CHECK(last == doctest::Approx(60.0f));
    CHECK(placings >= 10);
    CHECK(placings <= 30);
    CHECK(BloodPools::spread(BloodPools::kSpread * 0.25f) > 0.6f); // Most of it in the first quarter.
    CHECK(pools.update(200.0f, present).empty());

    // The body gone: it fades, then goes.
    there = false;
    changes = pools.update(300.0f, present);
    CHECK(changes.empty()); // Fading from now, still whole.
    changes = pools.update(300.0f + BloodPools::kFade * 0.5f, present);
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].kind == BloodPools::Change::Kind::Fade);
    CHECK(changes[0].opacity == doctest::Approx(0.5f));
    changes = pools.update(300.0f + BloodPools::kFade, present);
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].kind == BloodPools::Change::Kind::Remove);
    CHECK(changes[0].key == key);
    CHECK(pools.pools().empty());
}

TEST_CASE("Lasting blood: a loaded game's pools whole, the oldest fading past the limit") {
    BloodPools pools;
    const auto present = [](std::int32_t) { return true; };
    pools.bleed_whole(3, {0, 0, 0}, 50.0f, 10.0f);
    auto changes = pools.update(10.0f, present);
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].size == doctest::Approx(50.0f));

    for (std::int32_t b = 100; b < 100 + static_cast<std::int32_t>(BloodPools::kMaxPools); ++b) {
        pools.bleed(b, {0, 0, 0}, 50.0f, 20.0f);
    }
    pools.update(20.0f + BloodPools::kFade, present);
    CHECK(!pools.bleeding(3)); // The first went.
    CHECK(pools.pools().size() == BloodPools::kMaxPools);
    CHECK(pools.clear().size() == BloodPools::kMaxPools);
}

TEST_CASE("Lasting blood: marks on the living stay, then fade; rain washes them sooner") {
    game::BloodMarks marks;
    float wet = 0.0f;
    const auto wetness = [&](std::int32_t) { return wet; };
    const std::uint64_t a = marks.mark(1, 0.0f);
    const std::uint64_t b = marks.mark(2, 0.0f);
    CHECK(a != b);
    for (float t = 1.0f; t <= game::BloodMarks::kStay; t += 1.0f) {
        CHECK(marks.update(t, wetness).empty()); // Whole while it stays.
    }
    auto changes = marks.update(game::BloodMarks::kStay + game::BloodMarks::kFadeOff * 0.5f, wetness);
    REQUIRE(changes.size() == 2);
    CHECK(changes[0].opacity == doctest::Approx(0.5f));
    changes = marks.update(game::BloodMarks::kStay + game::BloodMarks::kFadeOff, wetness);
    REQUIRE(changes.size() == 2);
    CHECK(changes[0].opacity == 0.0f);
    CHECK(marks.count() == 0);

    // A soaking washes it off in kWash seconds.
    const std::uint64_t c = marks.mark(1, 0.0f);
    wet = 1.0f;
    changes = marks.update(game::BloodMarks::kWash * 0.5f, wetness);
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].key == c);
    CHECK(changes[0].opacity == doctest::Approx(0.5f));
    changes = marks.update(game::BloodMarks::kWash, wetness);
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].opacity == 0.0f);
    CHECK(marks.count() == 0);
}

TEST_CASE("Lasting blood: a pool's size by the body and its blood left") {
    CHECK(game::blood_pool_size("npc_VHuman", 0.0f) == 0.0f); // Drained dry.
    const float whole = game::blood_pool_size("npc_VHuman", 1.0f);
    CHECK(whole > 40.0f);
    CHECK(game::blood_pool_size("npc_VHuman", 0.5f) < whole);
    CHECK(game::blood_pool_size("npc_VHuman", 0.5f) > 0.0f);
    CHECK(game::blood_pool_size("npc_VRat", 1.0f) < whole * 0.5f);
}

TEST_CASE("Lasting blood: the pool's picture, deep inside, clear around it") {
    constexpr std::uint32_t kSize = 64;
    const auto texels = game::blood_pool_texels(kSize, 2);
    REQUIRE(texels.size() == kSize * kSize * 4);
    const auto at = [&](std::uint32_t x, std::uint32_t y) { return &texels[(y * kSize + x) * 4]; };
    // The middle: dark red, nearly opaque.
    const std::uint8_t* middle = at(kSize / 2, kSize / 2);
    CHECK(middle[3] > 220);
    CHECK(middle[0] > middle[1] * 4);
    CHECK(middle[0] < 100);
    // The corners and the margin: clear.
    for (const std::uint32_t c : {0u, kSize - 1}) {
        CHECK(at(c, c)[3] == 0);
        CHECK(at(c, kSize / 2)[3] == 0);
        CHECK(at(kSize / 2, c)[3] == 0);
    }
    // Different for each seed.
    CHECK(game::blood_pool_texels(kSize, 3) != texels);
}
