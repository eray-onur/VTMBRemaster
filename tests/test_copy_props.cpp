#include "openbl/game/copy_props.hpp"
#include "openbl/game/discipline_victims.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/discipline_targets.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <string>

using namespace openbl;

namespace {

constexpr const char* kRaven = "models/character/monster/Animalism_raven/Animalism_Raven.mdl";
constexpr const char* kWolf = "models/character/monster/wolf_form/Wolf_Form.mdl";

} // namespace

TEST_CASE("Copy props: the summoned creatures stand where their victim stands, turned, and play its activity") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    const auto folk = w.find("pedestrian_male");
    REQUIRE_FALSE(folk.empty());
    const sim::EntityId victim = folk.front();
    const formats::Vec3 at = w.player()->feet();
    w.entity(victim)->place(w, {at[0] + 100.0f, at[1], at[2]}, 30.0f);
    w.advance(0.1);
    game::NpcActions actions(gfs);
    game::CopyProps copies;

    // Five ravens on its place, 72 degrees apart from its facing.
    copies.spawn(w, victim, {kRaven, 5, true, 0, 0}, 1.0f);
    REQUIRE(copies.copies().size() == 5);
    for (std::size_t i = 0; i < 5; ++i) {
        const auto& c = copies.copies()[i];
        CHECK(c.victim == victim);
        CHECK(c.key > 0);
        CHECK(c.yaw == doctest::Approx(30.0f + 72.0f * static_cast<float>(i)));
        CHECK(c.position[0] == doctest::Approx(at[0] + 100.0f));
        CHECK(c.sequence.empty());
    }
    // A count past 5 is 1; a spawn clears what it had. The wolf 18 units on
    // along its facing.
    copies.spawn(w, victim, {kWolf, 7, false, 18, 0}, 1.0f);
    REQUIRE(copies.copies().size() == 1);
    CHECK(copies.copies()[0].position[0] == doctest::Approx(at[0] + 100.0f + 18.0f * std::cos(30.0f * 0.017453292f)));
    CHECK(copies.copies()[0].position[1] == doctest::Approx(at[1] + 18.0f * std::sin(30.0f * 0.017453292f)));

    // Their think: the victim's activity, their own model's sequence for it.
    copies.spawn(w, victim, {kRaven, 5, true, 0, 0}, 1.0f);
    REQUIRE(actions.play(w, victim, {"ACT_RAVENS_INTO"}, 1.0f));
    copies.update(w, actions, 1.0f);
    for (const auto& c : copies.copies()) {
        CHECK(c.sequence == "animalism_ravens_into");
        CHECK_FALSE(c.looping);
        CHECK(c.cycle >= 0.0f);
        CHECK(c.cycle <= 0.45f); // Random: somewhere in the first 45%.
    }
    const std::uint32_t first = copies.copies()[0].number;
    // Not again before 0.1 s, nor anew while the activity holds.
    copies.update(w, actions, 1.05f);
    copies.update(w, actions, 1.2f);
    CHECK(copies.copies()[0].number == first);
    REQUIRE(actions.loop(w, victim, "ACT_RAVENS_IDLE", 1.2f));
    copies.set_random(victim, false);
    copies.update(w, actions, 1.35f);
    for (const auto& c : copies.copies()) {
        CHECK(c.sequence == "animalism_ravens_idle");
        CHECK(c.looping);
        CHECK(c.cycle == 0.0f);
        CHECK(c.number != first);
    }
    // The fade: alpha falls to nothing over its seconds; a second fade does
    // not start it again.
    copies.fade(victim, 1.0f, 2.0f);
    copies.fade(victim, 5.0f, 2.5f);
    CHECK(game::CopyProps::alpha(copies.copies()[0], 2.0f) == doctest::Approx(1.0f));
    CHECK(game::CopyProps::alpha(copies.copies()[0], 2.5f) == doctest::Approx(0.5f));
    CHECK(game::CopyProps::alpha(copies.copies()[0], 3.5f) == doctest::Approx(0.0f));
    copies.clear(victim);
    CHECK(copies.copies().empty());

    // The bats' turn: white, then a quarter of the time a stage to (80, 0, 0).
    copies.spawn(w, victim, {"models/character/monster/Animalism_bat/Animalism_bat.mdl", 1, false, 0, 4}, 0.0f);
    REQUIRE(copies.copies().size() == 1);
    const auto& bat = copies.copies()[0];
    CHECK(game::CopyProps::colour(bat, 0.5f) == std::array<float, 3>{255, 255, 255});
    CHECK(game::CopyProps::colour(bat, 2.0f) == std::array<float, 3>{236, 0, 10});
    CHECK(game::CopyProps::colour(bat, 3.0f) == std::array<float, 3>{114, 9, 0});
    CHECK(game::CopyProps::colour(bat, 9.0f) == std::array<float, 3>{80, 0, 0});
    CHECK(game::CopyProps::colour(bat, 1.5f)[1] == doctest::Approx(127.5f));

    // A victim gone takes its copies with it.
    REQUIRE(w.fire_input(victim, "Kill", {}, sim::kNoEntity, sim::kNoEntity));
    w.advance(0.1);
    copies.update(w, actions, 10.0f);
    CHECK(copies.copies().empty());
}

TEST_CASE("Copy props integration: the Ravens' five come with the hit and fade before the way out; Pestilence burns "
          "its victim and drops its weapon") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    const auto folk = w.find("pedestrian_male");
    REQUIRE(folk.size() >= 2);
    const formats::Vec3 at = player.feet();
    w.entity(folk[0])->place(w, {at[0] + 100.0f, at[1], at[2]}, 180.0f);
    w.entity(folk[1])->place(w, {at[0] + 100.0f, at[1] + 80.0f, at[2]}, 180.0f);
    w.advance(0.1);
    game::NpcActions actions(gfs);
    game::NpcCombat combat(gfs);
    game::NpcReactions reactions;
    game::DisciplineVictims victims;
    float t = 1.0f;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 0.05f) {
            w.advance(0.05);
            actions.update(w, t);
            victims.update(w, actions, combat, t);
        }
    };

    sim::DisciplineHit ravens;
    ravens.power = "Animalism_Ravens";
    ravens.name = "Ravens";
    ravens.table = "Hit_Human";
    ravens.target = folk[0];
    ravens.caster = player.id();
    ravens.schedule = "SCHED_TROIKA_D_RAVENS";
    ravens.until = w.time() + 6.0;
    victims.begin(w, actions, combat, reactions, ravens, t);
    REQUIRE(victims.copies().copies().size() == 5);
    run(0.2f);
    for (const auto& c : victims.copies().copies()) {
        CHECK(c.sequence == "animalism_ravens_into");
    }
    run(4.0f);
    for (const auto& c : victims.copies().copies()) {
        CHECK(c.sequence == "animalism_ravens_idle");
    }
    // The hit over: the fade (1 s), then the way out; gone with the chain.
    victims.end(w, actions, combat, ravens, t);
    REQUIRE_FALSE(victims.copies().copies().empty());
    CHECK(victims.copies().copies()[0].fade_seconds == doctest::Approx(1.0f));
    run(10.0f);
    CHECK(victims.copies().copies().empty());

    // Pestilence: as the way in ends, burnt (alive: World::burn_model) and
    // its weapon on the floor.
    w.entity(folk[1])->set_value("additionalequipment", "item_w_tire_iron");
    w.take_burnings();
    sim::DisciplineHit pestilence;
    pestilence.power = "Animalism_Pestilence";
    pestilence.name = "Pestilence";
    pestilence.table = "Hit_Human";
    pestilence.target = folk[1];
    pestilence.caster = player.id();
    pestilence.schedule = "SCHED_TROIKA_D_PESTILENCE";
    pestilence.until = w.time() + 8.0;
    const auto count_irons = [&] {
        int n = 0;
        for (sim::EntityId id = 0; id < w.entity_count(); ++id) {
            if (const sim::Entity* e = w.entity(id); e && !e->removed() && e->classname() == "item_w_tire_iron") {
                ++n;
            }
        }
        return n;
    };
    const int irons = count_irons();
    victims.begin(w, actions, combat, reactions, pestilence, t);
    CHECK(victims.copies().copies().empty());
    CHECK(w.take_burnings().empty());
    run(6.0f);
    const auto burnings = w.take_burnings();
    REQUIRE(burnings.size() == 1);
    CHECK(burnings[0].body == folk[1]);
    CHECK(burnings[0].alive);
    CHECK(w.entity(folk[1])->value("additionalequipment").empty());
    CHECK(count_irons() == irons + 1);
    const auto disarmed = victims.take_disarmed();
    REQUIRE(disarmed.size() == 1);
    CHECK(disarmed[0] == folk[1]);
    // Its death burns it no second time.
    w.hurt_npc(folk[1], 1.0e6f, 0, player.id());
    w.advance(0.1);
    CHECK(w.take_burnings().empty());
}

TEST_CASE("Discipline victims: a hit's Expression on the face for its time, its end's gesture, and the "
          "Communion's bats cleared as it ends") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    const auto folk = w.find("pedestrian_male");
    REQUIRE_FALSE(folk.empty());
    const sim::EntityId victim = folk.front();
    const formats::Vec3 at = player.feet();
    w.entity(victim)->place(w, {at[0] + 100.0f, at[1], at[2]}, 180.0f);
    w.advance(0.1);
    game::NpcActions actions(gfs);
    game::NpcCombat combat(gfs);
    game::NpcReactions reactions;
    game::DisciplineVictims victims;
    const auto hit_of = [&](const char* power, const char* table, const char* schedule, double seconds) {
        sim::DisciplineHit h;
        h.power = power;
        h.name = power;
        h.table = table;
        h.target = victim;
        h.caster = player.id();
        h.schedule = schedule;
        h.until = w.time() + seconds;
        return h;
    };
    // Hysteria's Smile, for the hit's time.
    const sim::DisciplineHit laugh = hit_of("Dementation_Hysteria", "Hit_Human", "SCHED_TROIKA_D_HYSTERIA", 10.0);
    victims.begin(w, actions, combat, reactions, laugh, 1.0f);
    CHECK(victims.expression(victim, w.time()) == "Smile");
    CHECK(victims.expression(victim, w.time() + 11.0).empty());
    victims.end(w, actions, combat, laugh, 2.0f);
    // Blood Strike's end: the victim flinches (ACT_FLINCH_CHEST for 0.6 s).
    const sim::DisciplineHit strike =
        hit_of("Thaumaturgy_BloodShot", "Hit_Human", "SCHED_TROIKA_D_BLOODSHOT_KNOCKBACK", 2.0);
    victims.begin(w, actions, combat, reactions, strike, 3.0f);
    victims.end(w, actions, combat, strike, 5.0f);
    REQUIRE(victims.gestures().size() == 1);
    CHECK(victims.gestures()[0].id == victim);
    CHECK(victims.gestures()[0].activity == "ACT_FLINCH_CHEST");
    CHECK(victims.gestures()[0].seconds == doctest::Approx(0.6f));
    w.advance(1.0);
    victims.update(w, actions, combat, 6.0f);
    CHECK(victims.gestures().empty());
    // A hit's own block plays one as it lands, the player among those it may
    // land on (the mods' Use_Spell, the gesture of casting).
    auto& powers = const_cast<sim::Rules*>(w.rules())->discipline_targets;
    for (formats::DisciplineTarget& p : powers) {
        if (formats::iequals(p.internal_name, "Dementation_Hysteria")) {
            for (auto& [table, b] : p.hits) {
                b.fields.emplace_back("Gesture_Anim", "ACT_CAST_RESET_LAYER_THAUMATURGY");
                b.fields.emplace_back("Gesture_Duration", "1.5");
            }
        }
    }
    sim::DisciplineHit cast = hit_of("Dementation_Hysteria", "Hit_Human", "", 2.0);
    cast.target = player.id();
    victims.begin(w, actions, combat, reactions, cast, 6.5f);
    REQUIRE(victims.gestures().size() == 1);
    CHECK(victims.gestures()[0].id == player.id());
    CHECK(victims.gestures()[0].seconds == doctest::Approx(1.5f));
    w.advance(2.0);
    victims.update(w, actions, combat, 6.9f);
    CHECK(victims.gestures().empty());
    // The Communion on a stratum-1 vampire: its bats on the victim until
    // the hit ends (Clear_Copy_Prop in the table's OnEnd), not through the
    // disoriented end. (A human's table has none: they stay to its end.)
    const sim::DisciplineHit bats = hit_of("Animalism_Bloodsuckers_Communion", "Hit_Strata_1",
                                           "SCHED_TROIKA_D_BLOODSUCKERS_COMMUNION", 5.0);
    victims.begin(w, actions, combat, reactions, bats, 7.0f);
    CHECK(victims.copies().copies().size() == 1);
    victims.end(w, actions, combat, bats, 12.0f);
    CHECK(victims.copies().copies().empty());
}
