#include "openbl/formats/bsp.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_comfort.hpp"
#include "openbl/game/npc_voices.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <cstdio>
#include <random>
#include <set>
#include <string>

using namespace openbl;

TEST_CASE("NPC comfort: three idle NPCs come to the one on the comfort list, run to it and comfort it until it is "
          "off the list") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_hub_1.bsp"));
    sim::World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.start();
    world.spawn_player();
    world.advance(0.1);
    const formats::Vec3 street = world.entity(world.find("pedestrian_male").front())->position();
    const auto make = [&](const char* name, float dx, float dy, const char* squad) {
        char spot[96];
        std::snprintf(spot, sizeof spot, "%g %g %g", street[0] + dx, street[1] + dy, street[2]);
        formats::BspEntityPairs pairs{{"classname", "npc_VHuman"},
                                      {"targetname", name},
                                      {"origin", spot},
                                      {"angles", "0 0 0"},
                                      {"model", "models/character/npc/common/gangmember_male_2/gangmember_male_2.mdl"},
                                      {"stattemplate", "NPCGeneric"}};
        if (*squad) {
            pairs.push_back({"squadname", squad});
        }
        const sim::EntityId id = world.create(pairs);
        world.spawn(id);
        return id;
    };
    const sim::EntityId sufferer = make("sufferer", 0, 200, "");
    const sim::EntityId a = make("friend_a", 150, 200, ""), b = make("friend_b", 0, 350, "");
    const sim::EntityId c = make("friend_c", -150, 200, ""), d = make("friend_d", 0, 50, "");
    const sim::EntityId far = make("far_off", 1300, 200, "");
    world.advance(0.1);
    const std::set<sim::EntityId> mine{a, b, c, d, far};

    game::NpcActions actions(fs);
    game::NpcComfort comfort;
    comfort.reset(nullptr);
    std::mt19937 rng(3);
    game::NpcComfort::Senses senses;
    senses.idle = [&](sim::EntityId id) { return mine.count(id) != 0; };
    senses.interrupted = [](sim::EntityId) { return false; };
    std::vector<sim::EntityId> listed{sufferer};
    float t = 0;
    const auto run_for = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 0.05f) {
            actions.update(world, t);
            comfort.update(world, actions, listed, senses, t, 0.05f, rng);
        }
    };
    run_for(0.5f);
    // Three come, no more; the one 1300 units off does not.
    int coming = 0;
    for (const sim::EntityId id : mine) {
        if (comfort.comforting(id)) {
            ++coming;
            CHECK(comfort.target(id) == sufferer);
        }
    }
    CHECK(coming == 3);
    CHECK_FALSE(comfort.comforting(far));
    // They run to within 60 units, face it, and comfort it.
    run_for(8.0f);
    const formats::Vec3 at = world.entity(sufferer)->position();
    for (const sim::EntityId id : mine) {
        if (!comfort.comforting(id)) {
            continue;
        }
        const formats::Vec3 p = world.entity(id)->position();
        CHECK(std::hypot(p[0] - at[0], p[1] - at[1]) <= 75.0f);
        REQUIRE(actions.playing(id));
        const std::string& act = actions.playing(id)->activity;
        CHECK((act == "ACT_COMFORT_IDLE" || act == "ACT_COMFORT2_IDLE"));
    }
    // Damage breaks one off.
    sim::EntityId broken = sim::kNoEntity;
    for (const sim::EntityId id : mine) {
        if (comfort.comforting(id)) {
            broken = id;
            break;
        }
    }
    comfort.interrupt(broken);
    CHECK_FALSE(comfort.comforting(broken));
    // Off the list: the way out, 4 s, and it is over.
    listed.clear();
    run_for(0.2f);
    for (const sim::EntityId id : mine) {
        if (comfort.comforting(id)) {
            REQUIRE(actions.playing(id));
            const std::string& act = actions.playing(id)->activity;
            CHECK((act == "ACT_COMFORT_OUTOF" || act == "ACT_COMFORT2_OUTOF"));
        }
    }
    run_for(6.0f);
    for (const sim::EntityId id : mine) {
        CHECK_FALSE(comfort.comforting(id));
    }

    // One in a squad: only those of its squad come.
    const sim::EntityId member = make("member", -400, 200, "gang");
    const sim::EntityId loner = make("loner", -400, 350, "");
    const sim::EntityId fellow = make("fellow", -400, 50, "gang");
    world.advance(0.1);
    const std::set<sim::EntityId> second{loner, fellow};
    senses.idle = [&](sim::EntityId id) { return second.count(id) != 0; };
    listed = {member};
    run_for(0.5f);
    CHECK(comfort.comforting(fellow));
    CHECK_FALSE(comfort.comforting(loner));
}

TEST_CASE("NPC comfort: a comforter's idle lines are Comfort, one think in 21") {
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
    senses.owner = [](sim::EntityId) { return game::NpcOwner::Reacting; };
    senses.in_pvs = [](sim::EntityId) { return true; };
    senses.in_sight = [](sim::EntityId) { return true; };
    senses.comforting = [&](sim::EntityId id) { return id == bum; };
    int comfort = 0, calm = 0;
    float t = 0;
    for (int i = 0; i < 2000; ++i) {
        t += 0.1f;
        voices.update(w, t, rng, senses, {}, {});
        for (const std::string& line : voices.take_log()) {
            if (line.starts_with("haven_bum_male")) {
                comfort += line.ends_with(": comfort") ? 1 : 0;
                calm += line.ends_with(": idle_calm") ? 1 : 0;
            }
        }
    }
    MESSAGE(comfort << " Comfort lines in 200 s");
    CHECK(comfort >= 1);
    CHECK(calm == 0);
}
