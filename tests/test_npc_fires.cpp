#include "openbl/formats/path.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_fires.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <string>

using namespace openbl;

TEST_CASE("NPC fires: a burn sets a man alight and is held back until his burning loop ends; he puts it out and "
          "catches no fire for 15 s") {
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
    REQUIRE(sim::catches_fire_class(w.entity(bum)->classname()));
    CHECK_FALSE(sim::catches_fire_class("npc_VWerewolf"));
    CHECK_FALSE(sim::catches_fire_class("npc_VRat"));
    CHECK(w.can_be_set_on_fire(bum));
    const int health = sim::hit_points(*w.character(bum));

    // The burn lights him and is held back: no points yet.
    CHECK_FALSE(w.hurt_npc(bum, 5, 8, sim::kNoEntity));
    CHECK(sim::hit_points(*w.character(bum)) == health);
    CHECK(w.take_damage_events().empty());
    const auto lit = w.take_ignitions();
    REQUIRE(lit.size() == 1);
    CHECK(lit[0].npc == bum);
    CHECK(lit[0].seconds >= 4.0f);
    CHECK(lit[0].seconds <= 5.5f);
    CHECK(w.npc_on_fire(bum));
    CHECK_FALSE(w.can_be_set_on_fire(bum));
    // Another burn while alight is dealt as it comes, lighting nothing.
    w.hurt_npc(bum, 1, 8, sim::kNoEntity);
    CHECK(sim::hit_points(*w.character(bum)) == health - 1);
    CHECK(w.take_ignitions().empty());

    // His schedule: the way in with Fear_Start, a pass of the loop, the way out.
    game::NpcActions actions(fs);
    game::NpcFires fires;
    fires.ignite(w, actions, bum, 0.0f, false);
    CHECK(fires.burning(bum));
    REQUIRE(actions.playing(bum));
    CHECK(actions.playing(bum)->activity == "ACT_BURNING_INTO");
    const sim::SoundId fear = w.voice(bum);
    REQUIRE(fear);
    CHECK(formats::normalize_game_path(w.sounds().at(fear).path).find("fear_start") != std::string::npos);
    const float into = 27.0f / 30.0f, loop = 100.0f / 30.0f, out = 86.0f / 30.0f;
    const auto run_to = [&](float until) {
        for (float t = 0; t <= until; t += 0.05f) {
            actions.update(w, t);
            fires.update(w, actions, t);
        }
    };
    run_to(into + 0.1f);
    REQUIRE(actions.playing(bum));
    CHECK(actions.playing(bum)->activity == "ACT_BURNING_LOOP");
    CHECK(sim::hit_points(*w.character(bum)) == health - 1);
    // The loop's end deals the held burn and puts the fire out.
    run_to(into + loop + 0.1f);
    CHECK(sim::hit_points(*w.character(bum)) == health - 6);
    CHECK(w.take_fires_out() == std::vector<sim::EntityId>{bum});
    CHECK_FALSE(w.npc_on_fire(bum));
    REQUIRE(actions.playing(bum));
    CHECK(actions.playing(bum)->activity == "ACT_BURNING_OUTOF");
    CHECK(fires.burning(bum));
    run_to(into + loop + out + 0.1f);
    CHECK_FALSE(fires.burning(bum));

    // 15 s before another burn can light him.
    CHECK_FALSE(w.can_be_set_on_fire(bum));
    w.hurt_npc(bum, 1, 8, sim::kNoEntity);
    CHECK(w.take_ignitions().empty());
    CHECK(sim::hit_points(*w.character(bum)) == health - 7);
    w.advance(15.1);
    CHECK(w.can_be_set_on_fire(bum));
}
