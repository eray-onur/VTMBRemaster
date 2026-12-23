// OpenBL's wind (docs/RENDERING.md#wind).
#include "openbl/render/wind.hpp"

#include <doctest/doctest.h>

#include <cmath>

using namespace openbl;

TEST_CASE("Wind: what grows bends from its foot, what hangs from its top, the rest stands") {
    const render::WindBend tree = render::wind_bend("models/scenery/plants/tree/tree_mid.mdl", -196.0f, 196.0f);
    CHECK(tree.moves());
    CHECK(tree.pivot == -196.0f);
    CHECK((196.0f - tree.pivot) * tree.per_height == doctest::Approx(1.0f));
    CHECK(tree.bend < 8.0f); // Of 392 units.
    CHECK(tree.flutter > 0.0f);
    const render::WindBend lantern = render::wind_bend("Models\\Scenery\\structural\\temple\\hang_lantern.mdl", -11, 11);
    CHECK(lantern.moves());
    CHECK(lantern.pivot == 11.0f);
    CHECK((-11.0f - lantern.pivot) * lantern.per_height == doctest::Approx(1.0f));
    // The palms sway by their own animation; posts, pots and wall lanterns do not move.
    CHECK_FALSE(render::wind_bend("models/scenery/plants/palmtree/palmtree.mdl", -121, 251).moves());
    CHECK(render::wind_bend("models/scenery/plants/grass/grassa.mdl", 0, 20).moves());
    CHECK_FALSE(render::wind_bend("models/scenery/plants/brancha/branchagr.mdl", 0, 5).moves()); // On the ground.
    CHECK_FALSE(render::wind_bend("models/scenery/plants/planter/planter.mdl", 0, 30).moves());
    CHECK_FALSE(render::wind_bend("models/scenery/plants/saguaro/pot.mdl", 0, 30).moves());
    CHECK_FALSE(render::wind_bend("models/scenery/structural/temple/wall_lantern.mdl", 0, 30).moves());
    CHECK_FALSE(render::wind_bend("models/scenery/street/powerpole/powerpole.mdl", 0, 400).moves());
}

TEST_CASE("Wind: never still, never wild, stronger in the rain") {
    for (float t = 0; t < 300; t += 1.7f) {
        const auto calm = render::wind_at(t, 0.0f), storm = render::wind_at(t, 1.0f);
        const float c = std::hypot(calm[0], calm[1]);
        CHECK(c > 0.2f);
        CHECK(c < 1.7f);
        CHECK(std::hypot(storm[0], storm[1]) == doctest::Approx(2.5f * c));
    }
    CHECK(render::rope_swing(100.0f) == doctest::Approx(2.0f));
    CHECK(render::rope_swing(5000.0f) == 10.0f);
}
