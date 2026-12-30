// OpenBL's Music on the Beat (docs/AUDIO.md#music-on-the-beat).
#include "openbl/audio/mixer.hpp"
#include "openbl/formats/mp3.hpp"
#include "openbl/game/music.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <memory>

using namespace openbl;

namespace {

constexpr int kRate = audio::Mixer::kRate;

// `seconds` of one level: 0, silence.
std::shared_ptr<formats::AudioClip> level_clip(double seconds, std::int16_t level, std::uint32_t rate = kRate) {
    auto clip = std::make_shared<formats::AudioClip>();
    clip->sample_rate = rate;
    clip->channels = 1;
    clip->samples.assign(static_cast<std::size_t>(std::llround(seconds * rate)), level);
    return clip;
}

void mix(audio::Mixer& mixer, int frames, std::vector<float>* into = nullptr) {
    std::vector<float> out(static_cast<std::size_t>(frames) * 2);
    mixer.render(out.data(), frames);
    if (into) {
        into->insert(into->end(), out.begin(), out.end());
    }
}

// The first frame that is not silent.
std::int64_t first_heard(const std::vector<float>& pairs) {
    for (std::size_t i = 0; i < pairs.size(); ++i) {
        if (std::fabs(pairs[i]) > 1e-6f) {
            return static_cast<std::int64_t>(i / 2);
        }
    }
    return -1;
}

} // namespace

TEST_CASE("The mixer: a sound begins on another's beat, to the sample") {
    // Beats at 0.1 s and every half second after; 1.03 s in, the next is at
    // 1.1. The buffers are any size.
    struct Case {
        double at, lead, begins;
    };
    for (const Case& c : {Case{1.03, 0.0, 1.1}, Case{1.03, 0.05, 1.05}, Case{1.03, 0.08, 1.52}, Case{1.7, 0.0, 2.0}}) {
        audio::Mixer mixer(false);
        mixer.set_dsp_enabled(false);
        audio::Mixer::Voice loop;
        loop.loop = true;
        const auto on = mixer.play(level_clip(2.0, 0), loop); // It goes round at 2 s: that counts as a beat.
        std::vector<float> heard;
        const int before = static_cast<int>(std::llround(c.at * kRate));
        mix(mixer, before, &heard);
        const auto sound = mixer.play_on(level_clip(1.0, 8000), {}, {on, 0.1, 0.5, c.lead});
        REQUIRE(sound != 0);
        CHECK(mixer.waiting(sound));
        for (int i = 0; i < 40; ++i) {
            mix(mixer, 701, &heard);
        }
        CHECK(first_heard(heard) == std::llround(c.begins * kRate));
        CHECK_FALSE(mixer.waiting(sound));
    }
    // Nothing to wait for: at once. And from a place in the clip.
    audio::Mixer mixer(false);
    audio::Mixer::Voice voice;
    voice.start = 0.5;
    const auto sound = mixer.play_on(level_clip(1.0, 8000), voice, {12345, 0.1, 0.5, 0.0});
    CHECK_FALSE(mixer.waiting(sound));
    mix(mixer, 441);
    CHECK(mixer.position(sound) == doctest::Approx(0.51f));
    // It goes round the part it is given, not the whole clip.
    voice.start = 0.3;
    voice.span = std::pair(0.2, 0.4);
    const auto round = mixer.play(level_clip(1.0, 8000), voice);
    mix(mixer, kRate / 4); // 0.55 s: once round and 0.15 on.
    CHECK(mixer.position(round) == doctest::Approx(0.35f).epsilon(0.01));
}

TEST_CASE("Music: what an encoder adds is left out of the loop, and whole beats go round") {
    auto clip = level_clip(10.0, 5000);
    const auto quiet = [&](double from, double to) {
        for (auto i = static_cast<std::size_t>(from * kRate); i < static_cast<std::size_t>(to * kRate); ++i) {
            clip->samples[i] = 5;
        }
    };
    quiet(0.0, 0.05);
    quiet(9.97, 10.0);
    auto loop = game::music_loop(*clip, nullptr);
    CHECK(loop.first == doctest::Approx(0.05).epsilon(0.001));
    CHECK(loop.second == doctest::Approx(9.97).epsilon(0.001));
    // 120 a minute: 19.9 beats, so nothing but the silence goes; and with
    // 0.02 s more than 19 beats of 116, the end goes with it.
    const game::BeatGrid two{"", 10.0f, 0.05f, 120.0f};
    CHECK(game::music_loop(*clip, &two).second == doctest::Approx(9.97).epsilon(0.001));
    const game::BeatGrid even{"", 10.0f, 0.05f, 60.0f * 19.0f / 9.93f};
    CHECK(game::music_loop(*clip, &even).second == doctest::Approx(9.98).epsilon(0.001));
    // A longer silence is the track's own.
    quiet(0.0, 0.5);
    quiet(8.0, 10.0);
    loop = game::music_loop(*clip, nullptr);
    CHECK(loop.first == 0.0);
    CHECK(loop.second == doctest::Approx(10.0));
}

TEST_CASE("Music: a fight comes in on the beat, the calm music is taken up at its bar") {
    using game::Music;
    audio::Mixer mixer(false);
    Music music(mixer);
    // Clips as long as the shipped files, of no sound: their beats are known.
    std::array<Music::Track, 3> tracks;
    tracks[Music::kCalm] = {"music/dangerous_places.mp3", level_clip(261.433, 100, 2000), 0.5f, 2.0f};
    tracks[Music::kCombat] = {"music/crypts_combat.mp3", nullptr, 0.6f, 2.0f};
    const auto run = [&](Music::Slot now, double seconds) {
        for (int i = 0; i < static_cast<int>(std::lround(seconds * 100)); ++i) {
            music.update(tracks, now, 2.0f, 0.01f);
            mix(mixer, kRate / 100);
        }
    };
    run(Music::kCalm, 10.3);
    CHECK(music.playing() == "music/dangerous_places.mp3");
    CHECK(music.position() == doctest::Approx(10.3f).epsilon(0.002));
    // The fight's file is still being decoded: the calm music goes on.
    run(Music::kCombat, 0.45);
    CHECK(music.playing() == "music/dangerous_places.mp3");
    CHECK(music.voices() == 1);
    // Ready: it waits until its own first beat, 0.049 s in, falls on the next
    // one (0.055 + 27 x 0.4 = 10.855), not longer.
    tracks[Music::kCombat].clip = level_clip(140.069, 100, 2000);
    run(Music::kCombat, 0.02);
    CHECK(music.playing() == "music/dangerous_places.mp3");
    CHECK(music.voices() == 2);
    run(Music::kCombat, 0.08);
    CHECK(music.playing() == "music/crypts_combat.mp3");
    CHECK(music.position() == doctest::Approx(0.044f).epsilon(0.02)); // 10.85 + 0.049 - 10.855.
    run(Music::kCombat, 1.5);
    CHECK(music.voices() == 1);
    // The fight over at 6 s of its track: the calm music comes in at the bar
    // line (0.049 + 4 x 1.739 = 7.006), from the start of the bar it was in
    // (0.055 + 6 x 1.6 = 9.655).
    run(Music::kCombat, 4.4);
    run(Music::kCalm, 0.95);
    CHECK(music.playing() == "music/crypts_combat.mp3");
    run(Music::kCalm, 0.2);
    CHECK(music.playing() == "music/dangerous_places.mp3");
    CHECK(music.position() == doctest::Approx(9.655 + 0.1).epsilon(0.01));
    // It begins again before the fight's track has gone: the same one comes back.
    run(Music::kCombat, 0.05);
    CHECK(music.playing() == "music/crypts_combat.mp3");
    CHECK(music.position() > 7.0f);
    run(Music::kCombat, 2.0);
    CHECK(music.voices() == 1);
    // Another fight begins with its track; one called off before the beat does not.
    run(Music::kCalm, 8.0);
    const float before = music.position();
    run(Music::kCombat, 0.01);
    run(Music::kCalm, 1.0);
    CHECK(music.playing() == "music/dangerous_places.mp3");
    CHECK(music.voices() == 1);
    CHECK(music.position() == doctest::Approx(before + 1.01f).epsilon(0.002));
    run(Music::kCombat, 0.6);
    CHECK(music.playing() == "music/crypts_combat.mp3");
    CHECK(music.position() < 0.7f);
    // A fight's track the same as the calm one goes on.
    run(Music::kCalm, 6.0);
    tracks[Music::kCombat] = tracks[Music::kCalm];
    const float same = music.position();
    run(Music::kCombat, 1.0);
    CHECK(music.voices() == 1);
    CHECK(music.position() == doctest::Approx(same + 1.0f).epsilon(0.002));
    run(Music::kCalm, 1.0);
    // Another scheme's music at once, over its seconds; the first, come back
    // to, where it was left.
    const Music::Track street = tracks[Music::kCalm];
    const float left = music.position();
    tracks[Music::kCalm] = {"music/crypts.mp3", level_clip(127.4, 100, 2000), 0.5f, 1.0f};
    run(Music::kCalm, 0.5);
    CHECK(music.playing() == "music/crypts.mp3");
    CHECK(music.voices() == 2);
    run(Music::kCalm, 3.0);
    CHECK(music.voices() == 1);
    tracks[Music::kCalm] = street;
    run(Music::kCalm, 0.01);
    CHECK(music.playing() == "music/dangerous_places.mp3");
    CHECK(music.position() <= left + 0.02f);
    CHECK(music.position() > left - 1.6f);
    // No scheme: silence. Another map: from the beginning.
    tracks = {};
    run(Music::kCalm, 2.1);
    CHECK(music.voices() == 0);
    music.stop();
    tracks[Music::kCalm] = street;
    run(Music::kCalm, 0.5);
    CHECK(music.position() == doctest::Approx(0.5f).epsilon(0.02));
}

TEST_CASE("Music integration: the tracks whose beats are written down are the shipped files") {
    const auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem files(*game);
    for (const char* name : {"chinatown/chinatown_theme", "creepy_ambience_combat", "crypts_combat", "dangerous_places",
                             "dangerous_places_combat", "dark_asia", "dark_asia_combat", "default_combat",
                             "disturbed_twisted_combat", "downtown/downtown_theme", "hollywood/asphole/asp_hole",
                             "hollywood/hollywood_theme", "mission_impossible", "mission_impossible_combat",
                             "santa_monica/santa_monica_theme2", "stems/mid_short cutscene87"}) {
        CAPTURE(name);
        const std::string path = "music/" + std::string(name) + ".mp3";
        const auto data = files.read("sound/" + path);
        REQUIRE(data);
        const game::BeatGrid* grid = game::beat_grid(path, formats::mp3_seconds(*data));
        REQUIRE(grid);
        CHECK(game::beat_grid(path, grid->seconds + 1.0) == nullptr); // A mod's own.
    }
}
