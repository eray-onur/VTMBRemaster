#include "openbl/formats/path.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_voices.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <random>
#include <set>
#include <string>

using namespace openbl;

TEST_CASE("NPC voices: the think's interval") {
    using game::NpcVoices;
    CHECK(NpcVoices::think_interval(5000, true, true, 0) == doctest::Approx(0.1f));
    CHECK(NpcVoices::think_interval(500, true, false, 0) == doctest::Approx(0.3f)); // 0.1, x3 in the PVS.
    CHECK(NpcVoices::think_interval(500, false, false, 0) == doctest::Approx(1.0f)); // x10 out of it.
    CHECK(NpcVoices::think_interval(2048 + 1365.3f, true, false, 0) == doctest::Approx(3.0f));
    CHECK(NpcVoices::think_interval(9000, true, false, 0) == doctest::Approx(6.0f));   // 3 x3, 6 at most.
    CHECK(NpcVoices::think_interval(9000, false, false, 1) == doctest::Approx(16.0f)); // 3.3 x10, 16 at most.
}

TEST_CASE("NPC voices: variants up to MaxRange, the voice channel, floats, idle lines and barks") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    const auto bums = w.find_by_name("haven_bum_male");
    REQUIRE_FALSE(bums.empty());
    const sim::EntityId bum = bums.front();
    auto path = [&](sim::SoundId id) {
        return id && w.sounds().contains(id) ? formats::normalize_game_path(w.sounds().at(id).path) : std::string();
    };
    // The Character scheme's MaxRange: Float 12, the rest 3.
    CHECK(w.character_sounds().at("Float").max_range == 12);
    CHECK(w.character_sounds().at("Idle_Calm").max_range == 3);
    // Only 1 to 3 of a folder's idle lines, though it has more.
    std::set<std::string> heard;
    for (int i = 0; i < 60; ++i) {
        heard.insert(path(sim::play_character_sound(w, bum, "idle_calm")));
    }
    CHECK(heard.size() <= 3);
    for (const std::string& h : heard) {
        CHECK_MESSAGE((h.ends_with("_1.wav") || h.ends_with("_2.wav") || h.ends_with("_3.wav") || h.ends_with("idle_calm.wav")), h);
    }
    // One voice: a new line cuts the last.
    const sim::SoundId first = sim::play_character_sound(w, bum, "pain");
    REQUIRE(first);
    const sim::SoundId second = sim::play_character_sound(w, bum, "death");
    REQUIRE(second);
    CHECK_FALSE(w.sound_playing(first));
    CHECK(w.sounds().at(second).soundlevel == sim::kVoiceSoundLevel);

    // Floats: the player within 50 units, floatfreq 1 (one think in two).
    game::NpcVoices voices;
    std::mt19937 rng(3);
    game::NpcVoices::Senses senses;
    senses.owner = [](sim::EntityId) { return game::NpcOwner::Idle; };
    senses.in_pvs = [](sim::EntityId) { return true; };
    senses.in_sight = [](sim::EntityId) { return true; };
    const formats::Vec3 at = w.entity(bum)->position();
    REQUIRE(player.teleport(w, {at[0] + 30.0f, at[1], at[2]}));
    w.entity(bum)->set_value("floatfreq", "1");
    float t = 0;
    int floats = 0, idles = 0;
    const auto run = [&](float seconds, std::vector<std::pair<sim::EntityId, game::NpcCombat::Cue>> fight = {}) {
        for (float s = 0; s < seconds; s += 0.05f) {
            t += 0.05f;
            w.advance(0.05);
            voices.update(w, t, rng, senses, std::exchange(fight, {}), {});
            for (const std::string& line : voices.take_log()) {
                if (!line.starts_with("haven_bum_male:")) {
                    continue; // (Every NPC of the map thinks; one is counted.)
                }
                floats += line.ends_with(": float") ? 1 : 0;
                idles += line.ends_with(": idle_calm") ? 1 : 0;
            }
        }
    };
    run(12.0f);
    // At most one each 5 s.
    CHECK(floats >= 1);
    CHECK(floats <= 3);
    // floatfreq 8 turns them off; idle lines come about one think in a
    // thousand (a thousand seconds in sight: ten thousand thinks).
    w.entity(bum)->set_value("floatfreq", "8");
    floats = 0;
    run(1000.0f);
    CHECK(floats == 0);
    MESSAGE(idles << " idle lines in 1000 s");
    CHECK(idles >= 2);
    CHECK(idles <= 30);
    // Spotting the player: Target_Acquired 0.2 s later, while it fights.
    senses.owner = [](sim::EntityId) { return game::NpcOwner::Fighting; };
    int acquired = 0;
    for (int i = 0; i < 2; ++i) {
        t += 0.05f;
        voices.update(w, t, rng, senses, {{bum, game::NpcCombat::Cue::Spotted}}, {});
        voices.take_log();
    }
    for (float s = 0; s < 0.5f; s += 0.05f) {
        t += 0.05f;
        voices.update(w, t, rng, senses, {}, {});
        for (const std::string& line : voices.take_log()) {
            acquired += line.ends_with(": target_acquired") ? 1 : 0;
        }
    }
    CHECK(acquired >= 1);
}

TEST_CASE("NPC voices: the activities' sounds start with the activity and stop as it changes; the berserk scream") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    const auto bums = w.find_by_name("haven_bum_male");
    REQUIRE_FALSE(bums.empty());
    const sim::EntityId bum = bums.front();
    // The scheme's: cowering is Fear_Loop, the panic run PanicRun_Loop, the
    // laugh's three; the feed's are the feed's own.
    using game::NpcVoices;
    CHECK(NpcVoices::activity_sounds(w, "ACT_COWER") == std::vector<std::string>{"Fear_Loop"});
    CHECK(NpcVoices::activity_sounds(w, "act_panic_run_lookleft") == std::vector<std::string>{"PanicRun_Loop"});
    CHECK(NpcVoices::activity_sounds(w, "ACT_LAUGH_INTO") == std::vector<std::string>{"Laugh_Insane_Start"});
    CHECK(NpcVoices::activity_sounds(w, "ACT_CAULDRON_DEATH") == std::vector<std::string>{"Scream_Death"});
    CHECK(NpcVoices::activity_sounds(w, "ACT_FEEDING_FEED_LOOP_VICTIM_SHORTATTACKER_FRONT").empty());
    CHECK(NpcVoices::activity_sounds(w, "ACT_IDLE").empty());

    // The actions tell each change once.
    game::NpcActions actions(fs);
    REQUIRE(actions.loop(w, bum, "ACT_COWER", 0.0f));
    auto changes = actions.take_activity_changes();
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].id == bum);
    CHECK(changes[0].from.empty());
    CHECK(changes[0].to == "ACT_COWER");
    CHECK(actions.take_activity_changes().empty());

    // Cowering, he says his fear loop on the voice channel; up again, it stops.
    game::NpcVoices voices;
    std::mt19937 rng(1);
    game::NpcVoices::Senses senses;
    senses.owner = [](sim::EntityId) { return game::NpcOwner::Reacting; };
    voices.update(w, 0.1f, rng, senses, {}, {}, changes);
    const sim::SoundId fear = w.voice(bum);
    REQUIRE(fear);
    CHECK(formats::normalize_game_path(w.sounds().at(fear).path).find("fear_loop") != std::string::npos);
    actions.stop(w, bum);
    changes = actions.take_activity_changes();
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].to.empty());
    voices.update(w, 0.2f, rng, senses, {}, {}, changes);
    CHECK_FALSE(w.sound_playing(fear));

    // Frenzied by Dementation: Scream_Death about one think in a hundred.
    senses.insane = [&](sim::EntityId id) { return id == bum; };
    senses.in_sight = [](sim::EntityId) { return true; };
    int screams = 0;
    float t = 1.0f;
    for (int i = 0; i < 3000; ++i) {
        t += 0.1f;
        voices.update(w, t, rng, senses, {}, {});
        for (const std::string& line : voices.take_log()) {
            screams += line.ends_with("scream_death") ? 1 : 0;
        }
    }
    CHECK(screams >= 10);
    CHECK(screams <= 60);
}

TEST_CASE("NPC voices: a calmed NPC's idle lines are Upset") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    const auto bums = w.find_by_name("haven_bum_male");
    REQUIRE_FALSE(bums.empty());
    const sim::EntityId bum = bums.front();
    game::NpcVoices voices;
    std::mt19937 rng(9);
    game::NpcVoices::Senses senses;
    senses.owner = [](sim::EntityId) { return game::NpcOwner::Idle; };
    senses.in_pvs = [](sim::EntityId) { return true; };
    senses.in_sight = [](sim::EntityId) { return true; };
    senses.calm = [&](sim::EntityId id) { return id == bum; };
    int upset = 0, calm = 0;
    float t = 0;
    for (int i = 0; i < 20000; ++i) {
        t += 0.1f;
        voices.update(w, t, rng, senses, {}, {});
        for (const std::string& line : voices.take_log()) {
            if (line.starts_with("haven_bum_male")) {
                upset += line.ends_with(": upset") ? 1 : 0;
                calm += line.ends_with(": idle_calm") ? 1 : 0;
            }
        }
    }
    MESSAGE(upset << " Upset lines in 2000 s");
    CHECK(upset >= 1);
    CHECK(calm == 0);
}

TEST_CASE("NPC voices: Idle_Agitated for the fighting and the suspicious; the alert say calm lines") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    const auto bums = w.find_by_name("haven_bum_male");
    REQUIRE_FALSE(bums.empty());
    const sim::EntityId bum = bums.front();
    game::NpcVoices voices;
    std::mt19937 rng(9);
    game::NpcVoices::Senses senses;
    senses.in_pvs = [](sim::EntityId) { return true; };
    senses.in_sight = [](sim::EntityId) { return true; };
    // Lines from the bum, and anyone else's, over 2000 s.
    float t = 0;
    const auto listen = [&](int& agitated, int& calm, int& others) {
        agitated = calm = others = 0;
        for (int i = 0; i < 20000; ++i) {
            t += 0.1f;
            voices.update(w, t, rng, senses, {}, {});
            for (const std::string& line : voices.take_log()) {
                const bool idle = line.ends_with(": idle_calm") || line.ends_with(": idle_agitated");
                if (!line.starts_with("haven_bum_male")) {
                    others += idle ? 1 : 0;
                } else {
                    agitated += line.ends_with(": idle_agitated") ? 1 : 0;
                    calm += line.ends_with(": idle_calm") ? 1 : 0;
                }
            }
        }
    };
    int agitated = 0, calm = 0, others = 0;
    // The bum looks into something (the Alert state, which the gate takes;
    // its mask has no agitated bit): calm lines. Everyone else reacts
    // otherwise (fleeing, a reaction): no idle lines.
    senses.owner = [](sim::EntityId) { return game::NpcOwner::Reacting; };
    senses.alert = [&](sim::EntityId id) { return id == bum; };
    listen(agitated, calm, others);
    MESSAGE(calm << " calm lines alert");
    CHECK(calm >= 1);
    CHECK(agitated == 0);
    CHECK(others == 0);
    // Suspicious (Criminal Suspicion's mask 0x7f): agitated.
    senses.alert = {};
    senses.suspicious = [&](sim::EntityId id) { return id == bum; };
    listen(agitated, calm, others);
    MESSAGE(agitated << " Idle_Agitated lines suspicious");
    CHECK(agitated >= 1);
    CHECK(calm == 0);
    CHECK(others == 0);
    // Fighting (Combat's mask 0x8f): agitated, everyone.
    senses.suspicious = {};
    senses.owner = [](sim::EntityId) { return game::NpcOwner::Fighting; };
    listen(agitated, calm, others);
    CHECK(agitated >= 1);
    CHECK(calm == 0);
}

TEST_CASE("NPC voices: giving up the hunt is said, by one of a group") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    const auto bums = w.find_by_name("haven_bum_male");
    REQUIRE_FALSE(bums.empty());
    const sim::EntityId bum = bums.front();
    game::NpcVoices voices;
    std::mt19937 rng(3);
    game::NpcVoices::Senses senses;
    senses.owner = [](sim::EntityId) { return game::NpcOwner::Fighting; };
    int lost = 0, gave_up = 0, both = 0;
    float t = 0;
    for (int i = 0; i < 200; ++i) {
        t += 10;
        // Two at once: one voice says it at most.
        voices.update(w, t, rng, senses, {{bum, game::NpcCombat::Cue::Lost}, {bum, game::NpcCombat::Cue::Lost}}, {});
        int now = 0;
        for (const std::string& line : voices.take_log()) {
            lost += line.ends_with("target_lost");
            now += line.ends_with("target_giveup");
        }
        gave_up += now;
        both += now > 1;
    }
    CHECK(both == 0);
    CHECK(lost > 60); // One time in four of 400.
    CHECK(lost < 140);
    CHECK(gave_up > 170); // But where both said the other.
}
