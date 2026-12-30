// OpenBL's Small Sounds (docs/AUDIO.md#small-sounds).
#include "openbl/game/session.hpp"
#include "openbl/game/small_sounds.hpp"
#include "openbl/game/sound_player.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <set>
#include <string>

using namespace openbl;

TEST_CASE("Small sounds integration: every file shipped, plays through once and is long enough") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("ch_tsengs_1"); // A small map.
    const sim::World& world = session.world();
    for (int k = 0; k <= static_cast<int>(game::PlaceKind::Shop); ++k) {
        const auto all = game::small_sounds(static_cast<game::PlaceKind>(k));
        CHECK(all.size() >= 5); // The last three are passed over.
        for (const game::SmallSound& s : all) {
            const std::string name = s.path;
            CAPTURE(name);
            const auto file = world.sound_file(s.path);
            REQUIRE(file);
            CHECK_FALSE(file->loops);
            // Raised by 1.05 at most, it still lasts as long as it is faded over.
            CHECK((s.ease == 0.0f || s.seconds * 1.05f <= file->seconds));
            CHECK(s.seconds > 2.0f * s.ease);
            CHECK(s.weight > 0);
        }
    }
    CHECK_FALSE(game::place_kind("sm_hub_1"));
    CHECK(game::place_kind("LA_Malkavian_2") == game::PlaceKind::Mansion);
}

TEST_CASE("Small sounds integration: now and then, out of sight, not in a talk or a fight") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    for (const char* map : {"la_malkavian_3", "sp_giovanni_4", "la_empire_2"}) {
        CAPTURE(map);
        game::Session session(gfs, {});
        session.start(map);
        sim::World& w = session.world();
        REQUIRE(w.player());
        CHECK(w.sound_schemes().random_sounds() <= 1);
        game::Listener ear;
        ear.position = w.player()->eye();
        if (std::string_view(map) == "la_malkavian_3") {
            ear.position = {-1451.0f, 97.0f, -2930.0f}; // It has no start of its own: where the last map leads.
        }
        game::SmallSounds small(5);
        sim::SoundId last = 0;
        std::set<std::string> heard;
        int drops = 0;
        float quiet = 0;
        std::string where;
        const auto step = [&](bool held) {
            session.advance(0.1);
            small.update(w, map, ear, held, 0.1f);
            const sim::SoundId now = small.playing();
            if (now && now != last) {
                const sim::Sound& s = w.sounds().at(now);
                const bool drip = s.path.find("drip") != std::string::npos;
                heard.insert(s.path);
                drops += drip;
                CHECK((drip || last == 0 || quiet >= game::SmallSounds::kLeast - 0.2f));
                const float dx = s.origin[0] - ear.position[0], dy = s.origin[1] - ear.position[1];
                const float far = std::hypot(dx, dy);
                where += s.path.substr(s.path.rfind('/') + 1) + " " + std::to_string(static_cast<int>(far)) + "; ";
                CHECK(far > 90.0f);
                CHECK(far < 1300.0f);
                CHECK((dx * ear.forward[0] + dy * ear.forward[1]) / far < 0.75f);
                CHECK(s.volume <= 1.0f);
                CHECK(s.soundlevel >= game::SmallSounds::kLevel);
                CHECK(s.soundlevel <= game::SmallSounds::kLevel + 20);
                last = now;
                quiet = 0;
            }
            quiet = now ? 0.0f : quiet + 0.1f;
        };
        // Four minutes, a step to the side now and then, as a player does.
        for (int i = 0; i < 2400; ++i) {
            ear.position[0] += i % 200 == 199 ? (i % 400 == 199 ? 70.0f : -70.0f) : 0.0f;
            step(false);
        }
        MESSAGE(std::string(map) << ": " << small.started() << " in four minutes, " << drops << " drops: " << where);
        CHECK(small.started() >= 3);
        CHECK(small.started() <= 17); // One in 14 s at the most.
        CHECK(heard.size() >= 3);
        // A talk: what plays goes within a second, and nothing starts.
        for (int i = 0; i < 12; ++i) {
            step(true);
        }
        const int before = small.started();
        for (int i = 0; i < 600; ++i) {
            step(true);
        }
        CHECK(small.playing() == 0);
        CHECK(small.started() == before);
        // A fight holds them itself.
        for (int i = 0; i < 600; ++i) {
            w.note_combat();
            step(false);
        }
        CHECK(small.started() == before);
        small.stop(&w);
        CHECK(small.playing() == 0);
    }
}
