#include "openbl/formats/bsp.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/bach.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/sim/bach.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <string>
#include <vector>

using namespace openbl;
using game::Bach;

TEST_CASE("Bach: his inputs, his shield against shots, his tables") {
    sim::BachState s;
    // Before SignalVulnerable he takes no damage at all.
    CHECK(s.take_damage(10.0f, sim::damage_bits::Bullet) < 0.0f);
    CHECK(s.input("SignalVulnerable", "0"));
    CHECK(s.can_fight);
    // A shot with the shield down readies the shield; with it up it does nothing.
    s.next_shield = 50;
    CHECK(s.take_damage(10.0f, sim::damage_bits::Bullet) == doctest::Approx(10.0f));
    CHECK(s.next_shield == 0);
    CHECK(s.hurt);
    s.hurt = false;
    s.shield_active = true;
    CHECK(s.take_damage(10.0f, sim::damage_bits::Buckshot) == 0.0f);
    CHECK_FALSE(s.hurt);
    // Any other blow readies the holy light, shield or not.
    s.next_holy_light = 50;
    CHECK(s.take_damage(10.0f, sim::damage_bits::Blast) == doctest::Approx(10.0f));
    CHECK(s.next_holy_light == 0);
    // The grenade zones: 8 only off his perch, 10 only on it.
    CHECK(s.starting_position);
    CHECK(s.input("GrenadeEnter", "8"));
    CHECK(s.grenade_zone == 0);
    s.input("GrenadeEnter", "10");
    CHECK(s.grenade_zone == 10);
    s.input("GrenadeExit", "5");
    CHECK(s.grenade_zone == 10);
    s.input("GrenadeExit", "10");
    CHECK(s.grenade_zone == 0);
    s.starting_position = false;
    s.input("GrenadeEnter", "10");
    CHECK(s.grenade_zone == 0);
    s.input("GrenadeEnter", "8");
    CHECK(s.grenade_zone == 8);
    s.input("GrenadeEnter", "x");
    CHECK(s.grenade_zone == 0);
    CHECK_FALSE(s.input("Use", ""));
    CHECK(Bach::holy_light_reach(0) == 768.0f);
    CHECK(Bach::holy_light_reach(3) == 384.0f);
    CHECK(Bach::skip_time(0) == doctest::Approx(1.3f));
    CHECK(Bach::skip_time(1) == doctest::Approx(1.0f));
}

TEST_CASE("Bach integration: the warned shot, the grenade for a camper, the holy light and the teleport") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_soc_4.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_files(&fs);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    // Not the opening cutscene (it holds the player at the confrontation
    // spot through the talk): its SignalVulnerable is sent below.
    for (const sim::EntityId relay : world.find_by_name("trigger_start_cine")) {
        world.remove(relay);
    }
    world.advance(0.1);
    const sim::EntityId id = world.find_by_name("Bach").at(0);
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    REQUIRE(npc);
    REQUIRE(npc->bach());
    sim::BachState& s = *npc->bach();
    // Before his fight he takes no damage.
    const int health = world.character(id)->current("Health");
    world.hurt_npc(id, 30.0f, 0, player.id());
    CHECK(world.character(id)->current("Health") == health);

    game::NpcCombat combat(fs);
    game::NpcActions actions(fs);
    Bach bach;
    combat.set_busy([&](sim::EntityId who) { return bach.busy(who); });
    combat.set_rooted([&](sim::EntityId who) { return bach.rooted(world, who); });
    std::mt19937 rng(7);
    float t = 0.0f;
    combat.set_chooser([&](sim::EntityId who) { return bach.choose(world, actions, combat, who, t); });
    std::vector<std::string> log;
    std::size_t blows = 0, bursts = 0, rearmed = 0;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            combat.update(world, actions, player, t, rng);
            bach.update(world, actions, combat, player, t, 1.0f / 60.0f, rng);
            actions.update(world, t);
            for (std::string& line : bach.take_log()) {
                log.push_back(std::move(line));
            }
            blows += bach.take_blows().size();
            bursts += bach.take_bursts().size();
            rearmed += bach.take_rearmed().size();
        }
    };
    const auto said = [&](std::string_view what) {
        return std::count_if(log.begin(), log.end(), [&](const std::string& l) { return l.find(what) != std::string::npos; });
    };
    const formats::Vec3 perch = world.entity(id)->position();
    // The fight begins: the cutscene's SignalVulnerable, then his
    // OnDialogEnd's hatred and sight.
    world.fire_input(id, "SignalVulnerable", "0", sim::kNoEntity, sim::kNoEntity);
    world.fire_input(id, "SetRelationship", "player D_HT 10", sim::kNoEntity, sim::kNoEntity);
    world.fire_input(id, "TweakParam", "VISION 3600", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    CHECK(s.can_fight);

    // A place on the floor below him that he sees, and one hidden from him.
    const formats::Vec3 eye = sim::npc_eye(world, *world.entity(id));
    std::optional<formats::Vec3> seen, hidden;
    for (sim::EntityId n = 0; n < world.entity_count(); ++n) {
        const sim::Entity* e = world.entity(n);
        if (!e || !e->classname().starts_with("info_node")) {
            continue;
        }
        const formats::Vec3 at = e->origin();
        const float d = std::hypot(at[0] - perch[0], at[1] - perch[1]);
        if (d < 250.0f || d > 1200.0f) {
            continue;
        }
        bool any = false, all = true;
        for (const float dx : {-24.0f, 0.0f, 24.0f}) {
            for (const float dy : {-24.0f, 0.0f, 24.0f}) {
                for (int k = 0; k < 12; ++k) {
                    const formats::Vec3 to{at[0] + dx, at[1] + dy, at[2] + 8.0f * static_cast<float>(k)};
                    const bool clear = world.trace(eye, to, {0, 0, 0}, {0, 0, 0}, 0x2804091, id).fraction >= 1.0f;
                    any = any || clear;
                    all = all && clear;
                }
            }
        }
        if (all && !seen && d <= 500.0f) {
            seen = at;
        } else if (!any && !hidden) {
            hidden = at;
        }
    }
    REQUIRE(seen);
    REQUIRE(hidden);

    // Seen: his rifle; the warning, then the shot 1.5 s on.
    REQUIRE(player.teleport(world, *seen));
    player.move(world, {}, 1.0f / 60.0f);
    run(4.0f);
    CHECK(said("sees the player") == 1);
    CHECK(said("takes aim (the warning)") >= 1);
    CHECK(said("fires") >= 1);
    (void)blows; // (A shot may miss.)
    CHECK(s.starting_position);
    CHECK_FALSE(s.can_move);

    // Hidden, in the map's grenade zone 9 there: past 4 s without moving
    // he has a camper, and a grenade comes from the zone's spawn point to
    // go off 3 s on.
    REQUIRE(player.teleport(world, *hidden));
    player.move(world, {}, 1.0f / 60.0f);
    run(5.0f);
    CHECK(s.grenade_zone == 9);
    CHECK(said("throws a grenade from grenade_spawn_9") == 1);
    CHECK_FALSE(s.camper); // Cleared by the throw.
    run(3.5f);
    CHECK(said("'s grenade goes off") == 1);
    CHECK(said("'s grenade is gone") == 0);
    CHECK(bursts == 1);
    CHECK(said("throws a grenade") <= 2); // Never sooner than 5 s apart.
    // Seen again and hurt by a blow within 768 units: the holy light, the
    // teleport to his first node, and the run to the first run node.
    REQUIRE(player.teleport(world, *seen));
    run(1.0f);
    world.hurt_npc(id, 5.0f, 0, player.id());
    run(0.3f);
    CHECK(said("raises the holy light") == 1);
    run(1.0f);
    CHECK(said("teleports (state 1)") == 1);
    CHECK_FALSE(s.starting_position);
    CHECK(s.shield_active);
    CHECK(said("raises his shield") >= 1);
    CHECK(s.movement_spot);
    CHECK(s.can_move);
    CHECK(rearmed >= 2); // The light taken up and put away.
    CHECK(world.entity(id)->value("additionalequipment") == "item_w_rem_m_700_bach");
    const formats::Vec3 there = world.entity(id)->position();
    CHECK(std::hypot(there[0] - perch[0], there[1] - perch[1]) > 100.0f);
    // A shot under the shield does nothing.
    const int before = world.character(id)->current("Health");
    world.hurt_npc(id, 10.0f, sim::damage_bits::Bullet, player.id());
    CHECK(world.character(id)->current("Health") == before);
    // The shield down 3 s on.
    run(3.5f);
    CHECK_FALSE(s.shield_active);
}
