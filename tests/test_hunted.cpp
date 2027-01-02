// OpenBL's Hunted Music and Hungry Hearts (docs/AUDIO.md#hunted-music).
#include "openbl/audio/mixer.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/game/hungry_hearts.hpp"
#include "openbl/game/music.hpp"
#include "openbl/game/session.hpp"
#include "openbl/game/sound_player.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <memory>
#include <thread>
#include <vector>

using namespace openbl;

TEST_CASE("Hunted: searched for in a calm mood, lost by all in a fight; the mood stays as it was") {
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"({ "classname" "worldspawn" })");
    sim::World world(bsp);
    world.start();
    const sim::SoundSchemes& schemes = world.sound_schemes();
    using Mood = sim::SoundSchemes::Mood;
    world.advance(20.0);
    CHECK_FALSE(schemes.hunted());
    // Someone looks for the player; a few seconds more once they have stopped.
    world.note_search();
    world.advance(0.1);
    CHECK(schemes.hunted());
    CHECK(schemes.mood() == Mood::Calm);
    world.advance(3.0);
    CHECK(schemes.hunted());
    world.advance(1.5);
    CHECK_FALSE(schemes.hunted());
    // A fight: seen, then lost.
    const auto fight = [&](bool seen, double seconds) {
        for (int i = 0; i < static_cast<int>(std::lround(seconds * 10)); ++i) {
            world.note_combat(seen);
            world.advance(0.1);
        }
    };
    world.note_search();
    fight(true, 5.0);
    CHECK(schemes.mood() == Mood::Combat);
    CHECK_FALSE(schemes.hunted());
    fight(false, 7.5);
    CHECK_FALSE(schemes.hunted());
    fight(false, 1.0);
    CHECK(schemes.hunted());
    CHECK(schemes.mood() == Mood::Combat);
    fight(false, 20.0);
    CHECK(schemes.hunted());
    // Seen again: the fight.
    fight(true, 0.1);
    CHECK_FALSE(schemes.hunted());
    // Lost, and given up: it does not flare up while the mood lasts, and ends with it.
    fight(false, 9.0);
    for (int i = 0; i < 140; ++i) {
        world.advance(0.1);
        CHECK(schemes.hunted());
    }
    world.advance(2.0);
    CHECK(schemes.mood() == Mood::Calm);
    CHECK_FALSE(schemes.hunted());
    // Won: the fight's music to its end, as ever.
    fight(true, 1.0);
    for (int i = 0; i < 140; ++i) {
        world.advance(0.1);
        CHECK_FALSE(schemes.hunted());
    }
    CHECK(schemes.mood() == Mood::Combat);
}

TEST_CASE("Hunted: the calm track is lower and dull, a fight's is not, and the rumble has no seam") {
    audio::Mixer mixer(false);
    game::Music music(mixer);
    // A tone of 6 kHz.
    const auto tone = [] {
        auto clip = std::make_shared<formats::AudioClip>();
        clip->sample_rate = audio::Mixer::kRate;
        clip->channels = 1;
        for (int i = 0; i < audio::Mixer::kRate * 4; ++i) {
            clip->samples.push_back(static_cast<std::int16_t>(8000.0 * std::sin(i * 2.0 * 3.14159265 * 6000.0 / 44100.0)));
        }
        return clip;
    }();
    std::array<game::Music::Track, 3> tracks;
    tracks[game::Music::kCalm] = {"calm", tone, 0.5f, 0.5f};
    tracks[game::Music::kCombat] = {"fight", tone, 0.5f, 0.5f};
    const auto level = [&](game::Music::Slot slot, float hunted) {
        float power = 0.0f;
        music.set_hunted(hunted);
        for (int i = 0; i < 400; ++i) {
            music.update(tracks, slot, 0.5f, 0.01f);
            std::vector<float> out(882);
            mixer.render(out.data(), 441);
            if (i >= 350) {
                for (const float v : out) {
                    power += v * v;
                }
            }
        }
        return 10.0f * std::log10(power);
    };
    const float calm = level(game::Music::kCalm, 0.0f), dull = level(game::Music::kCalm, 1.0f);
    CHECK(dull < calm - 15.0f);
    CHECK(dull > calm - 40.0f);
    const float fight = level(game::Music::kCombat, 1.0f);
    CHECK(fight == doctest::Approx(calm).epsilon(0.05));

    // The rumble goes by the calm track: 6 LU quieter, half the gain.
    CHECK(game::rumble_gain(-36.0f) == doctest::Approx(game::rumble_gain(-30.0f) / 2.0f).epsilon(0.01));
    CHECK(game::rumble_gain(-30.0f) < 0.1f);
    CHECK(game::rumble_gain(std::nullopt) < game::rumble_gain(-30.0f));

    // A clip that ends elsewhere than it began: it goes round without a step.
    formats::AudioClip ramp;
    ramp.sample_rate = 1000;
    ramp.channels = 1;
    for (int i = 0; i < 5000; ++i) {
        ramp.samples.push_back(static_cast<std::int16_t>(i * 2 - 5000));
    }
    const formats::AudioClip round = game::seamless(ramp, 1.0);
    REQUIRE(round.samples.size() == 4000);
    CHECK(std::abs(round.samples.front() - round.samples.back()) < 20);
    CHECK(std::abs(round.samples[999] - round.samples[1000]) < 20);
    CHECK(round.samples[2000] == ramp.samples[2000]);
}

TEST_CASE("Hungry hearts integration: only with next to no blood, the nearest living, not in a fight or a feed") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    REQUIRE(w.player());
    sim::Player& player = *w.player();
    sim::Character& me = *player.character();
    const auto file = w.sound_file(game::HungryHearts::kFile);
    REQUIRE(file);

    // Beside someone who can be fed on.
    sim::EntityId someone = sim::kNoEntity;
    for (sim::EntityId id = 0; id < w.entity_count() && someone == sim::kNoEntity; ++id) {
        const sim::Entity* e = w.entity(id);
        if (e && !e->hidden() && sim::prey(w, id)) {
            const formats::Vec3 at = e->position();
            for (const float x : {80.0f, -80.0f}) {
                if (someone == sim::kNoEntity && player.teleport(w, {at[0] + x, at[1], at[2]})) {
                    someone = id;
                }
            }
        }
    }
    REQUIRE(someone != sim::kNoEntity);
    game::HungryHearts hearts;
    bool afraid = false;
    const auto run = [&](double seconds, bool held = false) {
        for (int i = 0; i < static_cast<int>(std::lround(seconds * 20)); ++i) {
            session.advance(0.05);
            hearts.update(w, held, [&](sim::EntityId) { return afraid; }, 0.05f);
        }
    };
    const auto hears = [&](sim::EntityId id) { return std::ranges::count(hearts.heard(), id) == 1; };
    const auto sound = [&]() -> const sim::Sound* {
        for (const auto& [id, s] : w.sounds()) {
            if (s.path == game::HungryHearts::kFile && s.source == someone) {
                return &s;
            }
        }
        return nullptr;
    };
    me.set("BloodPool", 4);
    CHECK(game::HungryHearts::hunger(w) == 0.0f);
    run(2.0);
    CHECK(hearts.heard().empty());
    me.set("BloodPool", 3); // The Beast does not stir yet.
    run(4.0);
    CHECK(hears(someone));
    CHECK(hearts.heard().size() <= game::HungryHearts::kMost);
    for (const sim::EntityId id : hearts.heard()) {
        CHECK_FALSE(w.character(id)->kindred);
    }
    REQUIRE(sound());
    CHECK(sound()->loop);
    const float faint = sound()->volume, slow = sound()->pitch;
    // Hungrier: louder. Afraid: faster.
    me.set("BloodPool", 0);
    afraid = true;
    run(3.0);
    REQUIRE(sound());
    CHECK(sound()->volume > faint);
    CHECK(sound()->pitch == doctest::Approx(slow * 1.45f));
    // In a talk, none; and after it again.
    run(1.5, true);
    CHECK(hearts.heard().empty());
    CHECK_FALSE(sound());
    run(4.0);
    CHECK(hears(someone));
    // In a fight, none, but in the hunt after it.
    w.note_combat();
    run(2.0);
    CHECK(hearts.heard().empty());
    for (int i = 0; i < 24; ++i) {
        w.note_combat(false);
        run(0.5);
    }
    CHECK(hears(someone));
    // Dead: it has stopped.
    w.kill_npc(someone, player.id());
    run(0.1);
    CHECK_FALSE(sound());
    CHECK_FALSE(sim::prey(w, someone));
    CHECK_FALSE(sim::prey(w, player.id()));
    // The option off.
    run(3.0);
    hearts.stop(&w);
    CHECK(hearts.heard().empty());
    for (const auto& [id, s] : w.sounds()) {
        CHECK(s.path != game::HungryHearts::kFile);
    }
}

TEST_CASE("Slowed sounds: under Celerity the world's sounds are lower and duller, the player's own and the music are not") {
    // No slower than the world itself at any level, so none is cut off by
    // the world's clock, and words can still be made out at the fifth.
    CHECK(game::slowed(1.0f).pitch == 1.0f);
    CHECK(game::slowed(1.0f).muffle == 0.0f);
    float last = 1.0f;
    for (const float world : {0.84f, 0.73f, 0.62f, 0.51f, 0.40f}) {
        const game::Slowed s = game::slowed(1.0f / world);
        CHECK(s.pitch >= world);
        CHECK(s.pitch < last);
        last = s.pitch;
    }
    CHECK(last == doctest::Approx(0.577f).epsilon(0.01));
    CHECK(audio::Mixer::muffle_cutoff(game::slowed(2.5f).muffle) > 5000.0f);

    auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("la_hospital_1");
    sim::World& w = session.world();
    REQUIRE(w.player());
    sim::Character* c = w.player()->character();
    REQUIRE(c);
    const auto there = w.find("poor_sap_1");
    REQUIRE_FALSE(there.empty());
    // How far into its file a sound gets in a second, once all is eased.
    const auto pace = [&](int celerity, bool own) {
        c->set("Active_Celerity", celerity);
        audio::Mixer mixer(false);
        game::SoundPlayer player(mixer, gfs);
        player.set_distance_effects(false);
        const sim::SoundId id =
            w.play_sound(own ? w.player()->id() : there.front(), "Environmental/Fire/Fire Loop.wav", 1.0f, 75);
        const game::Listener ear{w.player()->eye(), {1, 0, 0}, {0, 1, 0}};
        std::vector<float> b(882);
        float from = 0;
        for (int i = 0; i < 300; ++i) {
            player.update(&w, ear, false, 0.01f);
            mixer.render(b.data(), 441);
            if (!player.position(id)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5)); // Decoding.
            }
            if (i == 199) {
                REQUIRE(player.position(id));
                from = *player.position(id);
            }
        }
        const float to = player.position(id).value_or(0.0f);
        w.stop_sound(id);
        return to - from;
    };
    CHECK(pace(0, false) == doctest::Approx(1.0f).epsilon(0.02));
    CHECK(pace(5, false) == doctest::Approx(0.577f).epsilon(0.02));
    CHECK(pace(5, true) == doctest::Approx(1.0f).epsilon(0.02));
}
