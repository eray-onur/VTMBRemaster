// OpenBL's realistic glass, heard (docs/AUDIO.md#breaking-glass).

#include "openbl/audio/loudness.hpp"
#include "openbl/game/glass_sounds.hpp"

#include <doctest/doctest.h>

#include <cstdlib>
#include <string>
#include <vector>

using namespace openbl;

TEST_CASE("Glass sounds: a window breaks once, but not over the map's own sound; more of it going is shorter") {
    game::GlassSounds sounds;
    sounds.broke({1, 2, 3}, 900, true, true); // The map plays one.
    CHECK(sounds.update(0.01f, {}).empty());
    sounds.broke({1, 2, 3}, 900, true, false);
    auto cues = sounds.update(0.01f, {});
    REQUIRE(cues.size() == 1);
    CHECK(std::string(cues[0].path) == "environmental/city/glass breaks.wav");
    CHECK(cues[0].at == formats::Vec3{1, 2, 3});
    // The next panes: not at once, and quieter.
    sounds.broke({1, 2, 3}, 150, false, false);
    CHECK(sounds.update(0.01f, {}).empty());
    sounds.update(0.5f, {});
    sounds.broke({1, 2, 3}, 150, false, true);
    const auto more = sounds.update(0.01f, {});
    REQUIRE(more.size() == 1);
    CHECK(std::string(more[0].path) != cues[0].path);
    CHECK(more[0].volume < cues[0].volume);
}

TEST_CASE("A part of a sound: that much of it, eased, at half of full scale") {
    formats::AudioClip clip;
    clip.sample_rate = 1000;
    clip.channels = 1;
    for (int i = 0; i < 1000; ++i) {
        clip.samples.push_back(static_cast<std::int16_t>(i < 500 ? 20000 : i % 2 ? 100 : -100));
    }
    const formats::AudioClip cut = audio::part(clip, 0.6f, 0.8f);
    CHECK(cut.frames() == 200);
    CHECK(cut.samples.front() == 0);
    CHECK(std::abs(cut.samples[50]) == 16384);
    CHECK(std::abs(cut.samples.back()) < 400);
    CHECK(audio::part(clip, 2.0f, 3.0f).frames() == 0);
}

TEST_CASE("Glass sounds: landing pieces tinkle, few at a time, softly, small ones higher") {
    game::GlassSounds sounds(3);
    const std::vector<game::GlassDebris::Landing> many(40, {{5, 6, 7}, 30.0f, 300.0f});
    int heard = 0;
    for (int i = 0; i < 240; ++i) { // A second, all of it full of landings.
        for (const auto& cue : sounds.update(1.0f / 240.0f, many)) {
            ++heard;
            CHECK(cue.volume <= 0.38f);
            CHECK(cue.volume > 0.0f);
            REQUIRE(cue.part);
            CHECK(cue.part->second > cue.part->first);
            CHECK(cue.at == formats::Vec3{5, 6, 7});
        }
    }
    CHECK(heard >= 10);
    CHECK(heard <= 23);
    // Too soft to hear.
    sounds.update(1.0f, {});
    CHECK(sounds.update(0.01f, {{{0, 0, 0}, 0.1f, 41.0f}}).empty());
    float small = 0, large = 0;
    for (int i = 0; i < 50; ++i) {
        small += sounds.update(1.0f, {{{0, 0, 0}, 2.0f, 400.0f}}).at(0).pitch;
        large += sounds.update(1.0f, {{{0, 0, 0}, 80.0f, 400.0f}}).at(0).pitch;
    }
    CHECK(small > large);
}
