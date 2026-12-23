// OpenBL's storm sounds (docs/AUDIO.md#storm-sounds).
#include "openbl/game/storm_sounds.hpp"

#include <doctest/doctest.h>

using namespace openbl;
using game::RainPlace;
using game::StormSounds;

TEST_CASE("Storm sounds: rain in the open, by a door, under a roof and far below") {
    StormSounds::Places open;
    open.fill({true, true, false, -64.0f});
    const auto out = StormSounds::rain_heard(open);
    for (const auto& s : out.sides) {
        CHECK(s.gain == doctest::Approx(1.0f));
        CHECK(s.muffle == 0.0f);
    }
    CHECK(out.roof.gain == 0.0f);
    CHECK(out.open == doctest::Approx(1.0f));

    // A room with rain on its roof and past its walls, its door to +x+y.
    StormSounds::Places room;
    room.fill({true, false, false, 100.0f});
    room[1].clear = room[2].clear = true;
    auto in = StormSounds::rain_heard(room);
    CHECK(in.sides[0].gain > 2.0f * in.sides[2].gain);
    CHECK(in.sides[0].muffle < in.sides[2].muffle);
    CHECK(in.sides[2].gain > 0.0f);
    CHECK(in.sides[2].gain < 0.3f);
    CHECK(in.roof.gain > 0.3f);
    CHECK(in.open < 0.6f);
    // Metal overhead rings clearer.
    room[0].hard = true;
    CHECK(StormSounds::rain_heard(room).roof.muffle < in.roof.muffle);

    // A sewer, the street 600 units up; and no rain at all.
    StormSounds::Places sewer;
    sewer.fill({true, false, false, 600.0f});
    const auto deep = StormSounds::rain_heard(sewer);
    CHECK(deep.roof.gain == 0.0f);
    CHECK(deep.sides[0].gain < 0.05f);
    CHECK(StormSounds::rain_heard({}).sides[0].gain == 0.0f);
}

TEST_CASE("Storm sounds: thunder comes later, weaker and duller from farther off and indoors") {
    const auto near = game::thunder(700, 1), far = game::thunder(3500, 1), inside = game::thunder(700, 0);
    CHECK(near.delay == doctest::Approx(2.04f).epsilon(0.01));
    CHECK(far.delay == doctest::Approx(10.2f).epsilon(0.01));
    CHECK(far.gain < 0.5f * near.gain);
    CHECK(far.muffle > near.muffle);
    CHECK(inside.gain < 0.5f * near.gain);
    CHECK(inside.muffle > near.muffle);
}

TEST_CASE("Storm sounds: the maps' own rain loops they replace") {
    CHECK(StormSounds::replaces("area/Santa_Monica/rain_light_loop.wav"));
    CHECK(StormSounds::replaces("Environmental\\Weather\\rain1.wav"));
    CHECK_FALSE(StormSounds::replaces("Environmental/Weather/rainsewers.wav"));
    CHECK_FALSE(StormSounds::replaces("Environmental/Weather/StormyNight.wav"));
}
