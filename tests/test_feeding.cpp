#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <random>

using namespace openbl;

TEST_CASE("Feeding integration: a citizen drained, pulses as vampire.dll times them") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    sim::Character& me = *player.character();
    std::mt19937 rng(7);

    // A victim: the first NPC that can be fed on.
    sim::EntityId victim = sim::kNoEntity;
    me.set("BloodPool", me.current("BloodPool_Max"));
    for (sim::EntityId id = 0; id < w.entity_count() && victim == sim::kNoEntity; ++id) {
        const sim::Entity* e = w.entity(id);
        if (!e || !sim::npc_character_class(e->classname()) || e->hidden() || !w.character(id)) {
            continue;
        }
        // Full, the player is refused as sated.
        const sim::FeedAttempt a = sim::attempt_feed(w, player, id, false, rng);
        if (a == sim::FeedAttempt::Sated) {
            victim = id;
        }
    }
    REQUIRE(victim != sim::kNoEntity);
    sim::Character& them = *w.character(victim);
    const int blood = them.current("BloodPool");
    MESSAGE(w.entity(victim)->value("model") << ", " << w.entity(victim)->value("stattemplate") << ": blood " << blood);
    REQUIRE(blood > 0);

    // Hungry and hurt: it begins.
    me.set("BloodPool", 1);
    me.set("Health", 40); // Damage taken.
    REQUIRE(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::Fed);
    CHECK(player.feeding() == victim);
    // The first pulse after (blood + 1) x 0.15 + 0.3 s.
    const double first = (blood + 1) * 0.15 + 0.3;
    w.advance(first - 0.05);
    CHECK(them.current("BloodPool") == blood);
    w.advance(0.1);
    CHECK(them.current("BloodPool") == blood - 1);
    CHECK(me.current("BloodPool") == 2);
    CHECK(me.current("Health") == 30); // Healed by a point's 10.
    // Its health falls with its blood.
    CHECK(them.current("Health") >= them.current("Max_Health") / blood);
    // Fed on until dry: dead, the feeding over.
    for (int i = 0; i < 200 && player.feeding() != sim::kNoEntity; ++i) {
        w.advance(0.1);
    }
    CHECK(player.feeding() == sim::kNoEntity);
    CHECK(sim::dead(them));
    CHECK(them.current("BloodPool") == 0);
    CHECK(me.current("BloodPool") == std::min(1 + blood, me.current("BloodPool_Max")));
    // A dead one is no victim.
    CHECK(sim::attempt_feed(w, player, victim, false, rng) == sim::FeedAttempt::NotFeedable);
}
