#include <doctest/doctest.h>

#include "openbl/render/water_sight.hpp"

using namespace openbl;
using render::WaterSight;

namespace {

WaterSight::Look look(float x, std::array<float, 3> ahead = {1, 0, 0}, std::vector<std::size_t> planes = {0}) {
    return {{x, 0, 0}, ahead, std::move(planes)};
}

} // namespace

TEST_CASE("Water is out of sight only once the GPU has long said so, near where it was asked") {
    WaterSight sight;
    CHECK_FALSE(sight.hidden(look(0)));
    for (int i = 0; i < 29; ++i) {
        const auto n = sight.ask(look(0));
        sight.told(n, false);
        sight.told(n, false); // Heard twice, counted once.
    }
    CHECK_FALSE(sight.hidden(look(0)));
    sight.told(sight.ask(look(0)), false);
    CHECK(sight.hidden(look(0)));

    // Come or turned too far, or other water in view: not known.
    CHECK(sight.hidden(look(60)));
    CHECK_FALSE(sight.hidden(look(70)));
    CHECK(sight.hidden(look(0, {0.985f, 0.174f, 0})));       // 10 degrees.
    CHECK_FALSE(sight.hidden(look(0, {0.866f, 0.5f, 0})));   // 30 degrees.
    CHECK_FALSE(sight.hidden(look(0, {1, 0, 0}, {0, 1})));

    // The answers come late: each stands for the view it was asked from.
    const auto a = sight.ask(look(50));
    const auto b = sight.ask(look(100));
    sight.told(a, false);
    CHECK(sight.hidden(look(100)));
    CHECK_FALSE(sight.hidden(look(120)));
    // A frame whose answer never came is passed over.
    const auto c = sight.ask(look(150));
    sight.told(c, false);
    CHECK(sight.hidden(look(200)));
    sight.told(b, true); // Out of its turn: old news.
    CHECK(sight.hidden(look(200)));

    // One glimpse and the views are back at once, for a while.
    sight.told(sight.ask(look(150)), true);
    CHECK_FALSE(sight.hidden(look(150)));
    sight.told(sight.ask(look(150)), false);
    CHECK_FALSE(sight.hidden(look(150)));
}
