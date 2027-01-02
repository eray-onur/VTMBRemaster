#include "openbl/formats/bsp.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/bach.hpp"
#include "openbl/game/choreo_scenes.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/game/sheriff.hpp"
#include "openbl/sim/bach.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sheriff.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <set>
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
    formats::Vec3 burst{};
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
            for (const formats::Vec3& at : bach.take_bursts()) {
                ++bursts;
                burst = at;
            }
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
    CHECK(combat.fighting(id));
    CHECK(said("fires") >= 1);
    (void)blows; // (A shot may miss.)
    CHECK(s.starting_position);
    CHECK_FALSE(s.can_move);

    // Hidden, across the edge of the map's grenade zones 6 and 9 (6,
    // touched last, counts: docs/scripting/triggers.md): past 4 s without moving
    // he has a camper, and a grenade comes from the zone's spawn point to
    // go off 3 s on.
    REQUIRE(player.teleport(world, *hidden));
    player.move(world, {}, 1.0f / 60.0f);
    run(5.0f);
    CHECK(s.grenade_zone == 6);
    CHECK(said("throws a grenade from grenade_spawn_6") == 1);
    CHECK_FALSE(s.camper); // Cleared by the throw.
    run(3.5f);
    CHECK(said("'s grenade goes off") == 1);
    CHECK(said("'s grenade is gone") == 0);
    CHECK(bursts == 1);
    CHECK(burst[2] < player.feet()[2] + 100.0f); // Over the cliff's edge, not on top of it.
    CHECK(said("throws a grenade") <= 2); // Never sooner than 5 s apart.
    // Seen again and hurt by a blow within 768 units: the holy light, the
    // teleport to his first node, and the run to the first run node.
    REQUIRE(player.teleport(world, *seen));
    run(1.0f);
    world.hurt_npc(id, 5.0f, 0, player.id());
    run(0.3f);
    CHECK(said("raises the holy light") == 1);
    // Struck with the light in his hand, he is still at his fight, and does
    // not run from the blow.
    CHECK(world.entity(id)->value("additionalequipment") == "item_d_holy_light");
    CHECK(combat.fighting(id));
    game::NpcReactions reactions;
    reactions.struck(world, actions, combat, id, player.id(), t);
    CHECK(reactions.state(id) == game::NpcReactions::State::None);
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

    // The player beside him: his katana. Away again: the rifle, which he
    // takes up at the melee's own choice, in the middle of the fights' loop
    // (the fighter was replaced under it: a crash).
    const auto beside = [&] {
        const formats::Vec3 his = world.entity(id)->position();
        for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f, 45.0f, 135.0f, 225.0f, 315.0f}) {
            const float a = yaw / 57.29578f;
            if (player.teleport(world, {his[0] + 50.0f * std::cos(a), his[1] + 50.0f * std::sin(a), his[2]})) {
                return true;
            }
        }
        return false;
    };
    int switches = 0;
    for (int k = 0; k < 4; ++k) {
        s.hurt = false;
        s.next_holy_light = world.time() + 100.0;
        if (!beside()) {
            break;
        }
        const auto taken = said("takes up his rifle");
        run(3.0f);
        REQUIRE(player.teleport(world, *seen));
        run(4.0f);
        switches += said("takes up his rifle") > taken ? 1 : 0;
    }
    CHECK(said("draws his katana") >= 1);
    CHECK(switches >= 1);
    CHECK(combat.armed(world, id));
}

// --- The Sheriff (docs/scripting/sheriff.md) --------------------------------------

TEST_CASE("Sheriff: the teleport's node, the floors, the leap's top; the bat's flight step and choice") {
    using game::ManBat;
    using game::Sheriff;
    // The player at the origin facing +x; a node straight behind them wins
    // over a nearer one in front, and over one on the other floor.
    const std::vector<Sheriff::Node> nodes{
        {{-300.0f, 0.0f, 0.0f}, 0.0f},  // Behind.
        {{200.0f, 0.0f, 0.0f}, 0.0f},   // In front, nearer.
        {{-150.0f, 0.0f, 200.0f}, 0.0f}, // Behind, a floor up: its height counts a hundredfold.
        {{50.0f, 0.0f, 0.0f}, 0.0f},    // Too near the player.
        {{-200.0f, 0.0f, 0.0f}, 0.0f},  // Where he stands.
    };
    const formats::Vec3 player{0.0f, 0.0f, 0.0f}, sheriff{-200.0f, 0.0f, 0.0f}, nowhere{1e6f, 1e6f, 1e6f};
    CHECK(Sheriff::teleport_node(nodes, sheriff, nowhere, player, 0.0f) == std::optional<std::size_t>{0});
    // Where he last went is left out too.
    CHECK(Sheriff::teleport_node(nodes, sheriff, {-300.0f, 0.0f, 0.0f}, player, 0.0f) == std::optional<std::size_t>{1});
    // The player turned about: the node in front is behind them now.
    CHECK(Sheriff::teleport_node(nodes, sheriff, nowhere, player, 180.0f) == std::optional<std::size_t>{1});
    CHECK_FALSE(Sheriff::teleport_node({}, sheriff, nowhere, player, 0.0f));
    CHECK(Sheriff::upper_floor(200.0f, 13.2f, 213.2f));
    CHECK_FALSE(Sheriff::upper_floor(40.0f, 13.2f, 213.2f));
    CHECK(Sheriff::jump_apex(13.2f, 213.2f) == doctest::Approx(600.0f));
    CHECK(Sheriff::jump_apex(213.2f, 13.2f) == doctest::Approx(400.0f));

    // His flight: 500 to a goal level with him or above, 700 to one more
    // than 30 below; his velocity changed by 600 a second an axis, his fall
    // by three times that.
    CHECK(ManBat::speed_to({0, 0, 100}, {500, 0, 100}) == 500.0f);
    CHECK(ManBat::speed_to({0, 0, 100}, {500, 0, 60}) == 700.0f);
    formats::Vec3 v = ManBat::steer({0, 0, 0}, {0, 0, 0}, {1000, 0, 0}, 500.0f, 0.1f);
    CHECK(v[0] == doctest::Approx(60.0f));
    CHECK(v[2] == doctest::Approx(0.0f));
    v = ManBat::steer({0, 0, 0}, {0, 0, 1000}, {0, 0, 0}, 700.0f, 0.1f);
    CHECK(v[2] == doctest::Approx(-180.0f));
    v = ManBat::steer({0, 0, 0}, {0, 0, 0}, {0, 0, 1000}, 500.0f, 0.1f);
    CHECK(v[2] == doctest::Approx(60.0f));
    v = ManBat::steer({495, 0, 0}, {0, 0, 0}, {1000, 0, 0}, 500.0f, 0.1f);
    CHECK(v[0] == doctest::Approx(500.0f));
    CHECK(ManBat::choice(1) == ManBat::Choice::Missile);
    CHECK(ManBat::choice(2) == ManBat::Choice::Screech);
    CHECK(ManBat::choice(3) == ManBat::Choice::CopToss);
    CHECK(ManBat::choice(4) == ManBat::Choice::Swoop);
    CHECK(ManBat::choice(6) == ManBat::Choice::Swoop);
    CHECK(ManBat::choice(7) == ManBat::Choice::Fly);
    CHECK(ManBat::choice(10) == ManBat::Choice::Fly);

    // Their states come back from a save.
    sim::SheriffState a;
    a.attacking = a.dead = true;
    a.last_teleport = 12.5;
    a.mark = 40.0f;
    a.last_place = {1.0f, 2.0f, 3.0f};
    formats::KvNode node;
    a.save(node);
    sim::SheriffState b;
    b.load(node);
    CHECK(b.attacking);
    CHECK(b.dead);
    CHECK_FALSE(b.relayed);
    CHECK(b.last_teleport == doctest::Approx(12.5));
    CHECK(b.mark == doctest::Approx(40.0f));
    CHECK(b.last_place[2] == doctest::Approx(3.0f));
    sim::ManBatState c;
    c.flying = true;
    c.node = 3;
    c.script = 2;
    c.minions_scared = true;
    formats::KvNode bat;
    c.save(bat);
    sim::ManBatState d;
    d.load(bat);
    CHECK(d.flying);
    CHECK(d.node == 3);
    CHECK(d.script == 2);
    CHECK(d.minions_scared);
}

TEST_CASE("Sheriff integration: StartAttacking, the leap down, his sword, the teleport when hurt, the blow that would kill him, the flight to the roof") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/la_ventruetower_3.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_files(&fs);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);
    const sim::EntityId id = world.find_by_name("sheriff").at(0);
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    REQUIRE(npc);
    REQUIRE(npc->sheriff());
    sim::SheriffState& s = *npc->sheriff();
    CHECK_FALSE(s.attacking);
    CHECK_FALSE(std::string_view(npc->value("player_reaction")).starts_with("D_HT"));
    // The opening shot's end.
    CHECK(world.fire_input(id, "StartAttacking", "", sim::kNoEntity, sim::kNoEntity));
    CHECK(s.attacking);
    CHECK(std::string_view(npc->value("player_reaction")).starts_with("D_HT"));

    // The room: its centre on the lower floor, he on the gallery.
    std::optional<formats::Vec3> centre;
    std::vector<formats::Vec3> ledges;
    for (sim::EntityId n = 0; n < world.entity_count(); ++n) {
        const sim::Entity* e = world.entity(n);
        if (!e || !e->classname().starts_with("info_node")) {
            continue;
        }
        const int hint = static_cast<int>(e->number("hinttype", -1.0f));
        if (hint == 18001) {
            centre = e->origin();
        } else if (hint == 18003) {
            ledges.push_back(e->origin());
        }
    }
    REQUIRE(centre);
    REQUIRE(ledges.size() == 19);
    const float lower = (*centre)[2], upper = ledges.front()[2];
    CHECK(game::Sheriff::upper_floor(npc->position()[2], lower, upper));

    game::NpcCombat combat(fs);
    game::NpcActions actions(fs);
    game::Sheriff sheriff(fs);
    game::ChoreoScenes choreo;
    combat.set_busy([&](sim::EntityId who) { return sheriff.busy(who); });
    std::mt19937 rng(7);
    float t = 0.0f;
    combat.set_chooser([&](sim::EntityId who) { return sheriff.choose(world, actions, combat, player, who, t); });
    std::vector<std::string> log;
    std::size_t effects = 0, blows = 0, disarmed = 0;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            combat.update(world, actions, player, t, rng);
            sheriff.update(world, actions, combat, player, t, 1.0f / 60.0f);
            choreo.update(world, actions, t);
            world.follow_controller();
            actions.update(world, t);
            for (std::string& line : sheriff.take_log()) {
                log.push_back(std::move(line));
            }
            for (std::string& line : choreo.take_log()) {
                log.push_back(std::move(line));
            }
            effects += sheriff.take_effects().size();
            blows += sheriff.take_blows().size();
            disarmed += sheriff.take_disarmed().size();
        }
    };
    const auto said = [&](std::string_view what) {
        return std::count_if(log.begin(), log.end(), [&](const std::string& l) { return l.find(what) != std::string::npos; });
    };

    // The player on the lower floor, he on the upper: he comes down, by the
    // leap from a ledge to the centre, or by the teleport where it fails.
    REQUIRE(player.teleport(world, {(*centre)[0] + 200.0f, (*centre)[1], lower + 1.0f}));
    run(14.0f);
    INFO("log: " << [&] {
        std::string all;
        for (const std::string& l : log) {
            all += l + "; ";
        }
        return all;
    }());
    CHECK(said("leaps down") + said("teleports") >= 1);
    CHECK_FALSE(game::Sheriff::upper_floor(npc->position()[2], lower, upper));
    if (said("leaps down") > 0) {
        CHECK(said("lands") == 1);
        CHECK(effects >= 1); // sheriff_landblast_emitter.
    }
    // His sword is his weapon: its class's activities (0x10670110), which
    // its file's anim_prefix (sheriff_sword) does not name.
    CHECK(game::NpcCombat::weapon_suffix(rules, "item_w_sheriff_sword") == "SHERIFFSWORD");
    CHECK(combat.armed(world, id));

    // Hurt by a twentieth of his health more than 3 s after he was last
    // shown: at his next choice he teleports, to a node on the player's
    // floor, and his health is marked anew.
    const std::size_t teleports = static_cast<std::size_t>(said("teleports"));
    run(3.5f);
    const float full = static_cast<float>(world.character(id)->current("Max_Health"));
    CHECK(full == 570.0f);
    world.hurt_npc(id, full * 0.06f, 0, player.id());
    CHECK_FALSE(s.dead);
    const double before = s.last_teleport;
    const formats::Vec3 was = npc->position();
    for (int i = 0; i < 600 && static_cast<std::size_t>(said("teleports (hurt)")) == 0; ++i) {
        run(1.0f / 60.0f);
        if (!sheriff.busy(id)) {
            sheriff.choose(world, actions, combat, player, id, t);
            for (std::string& line : sheriff.take_log()) {
                log.push_back(std::move(line));
            }
        }
    }
    CHECK(static_cast<std::size_t>(said("teleports")) > teleports);
    CHECK(s.last_teleport > before);
    CHECK(std::hypot(npc->position()[0] - was[0], npc->position()[1] - was[1]) > 50.0f);
    CHECK(s.mark == doctest::Approx(static_cast<float>(world.character(id)->current("Health"))));

    // The blow that would kill him: he does not die, takes no more, and at
    // his next choice the map's relay is triggered and his sword is gone.
    world.hurt_npc(id, 5000.0f, 0, player.id());
    CHECK(s.dead);
    CHECK_FALSE(sim::dead(*world.character(id)));
    const int health = world.character(id)->current("Health");
    world.hurt_npc(id, 50.0f, 0, player.id());
    CHECK(world.character(id)->current("Health") == health);
    run(6.0f);
    CHECK(s.relayed);
    CHECK(disarmed == 1);
    CHECK(said("is beaten") == 1);
    CHECK(sheriff.busy(id));
    // The relay's StartTransformation 0.2 s on, the change's two seconds,
    // OnFinishTransformation: the map removes him and shows the bat.
    CHECK(said("changes shape") == 1);
    const sim::Entity* gone = world.entity(id);
    CHECK((!gone || gone->removed()));
    const auto bats = world.find_by_name("ManBat");
    REQUIRE(!bats.empty());
    CHECK_FALSE(world.entity(bats.front())->hidden());
    // The flight to the roof (logic_choreo, position_end 3): the bat and the
    // player's puppet end where the animation leaves their roots, height
    // and all: he in the sky, facing as his body does (north, as the scene),
    // the player over the helipad though OnCompletion took the puppet away.
    CHECK(world.player_controller() != sim::kNoEntity);
    CHECK(player.feet()[2] < 100.0f);
    run(9.0f);
    CHECK(said("ManBat ends on its animation's root") == 1);
    CHECK(said("playercontroller ends on its animation's root") == 1);
    CHECK(world.player_controller() == sim::kNoEntity);
    const sim::Entity* bat = world.entity(bats.front());
    CHECK(bat->position()[2] > 400.0f);
    CHECK(std::abs(std::remainder(bat->yaw() - 85.0f, 360.0f)) < 5.0f);
    CHECK(player.feet()[1] > 1100.0f);
    CHECK(player.feet()[2] > 400.0f);
}

TEST_CASE("Sheriff integration: the bat takes off, flies his nodes, falls to a spotlight and breaks it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/la_ventruetower_3.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_files(&fs);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);
    const sim::EntityId id = world.find_by_name("ManBat").at(0);
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    REQUIRE(npc);
    REQUIRE(npc->manbat());
    sim::ManBatState& s = *npc->manbat();
    CHECK(npc->hidden());

    game::NpcActions actions(fs);
    game::ManBat bat(fs);
    std::mt19937 rng(11);
    float t = 0.0f;
    std::vector<std::string> log;
    std::size_t blows = 0, screeches = 0;
    std::set<std::string> played;
    const auto run = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            blows += bat.update(world, actions, player, t, 1.0f / 60.0f, rng).size();
            actions.update(world, t);
            for (std::string& line : bat.take_log()) {
                log.push_back(std::move(line));
            }
            bat.take_effects();
            screeches += bat.take_screech() ? 1 : 0;
            bat.take_screech_end();
            if (const auto* now = actions.playing(id)) {
                played.insert(now->sequence);
            }
        }
    };
    const auto said = [&](std::string_view what) {
        return std::count_if(log.begin(), log.end(), [&](const std::string& l) { return l.find(what) != std::string::npos; });
    };
    // Hidden, he does nothing.
    run(1.0f);
    CHECK_FALSE(s.flying);
    CHECK(log.empty());
    CHECK(bat.weapon());

    // Shown by the map's relay: he takes off for "ManBat 1".
    world.fire_input(id, "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity);
    REQUIRE_FALSE(npc->hidden());
    // The player out of the way on the roof, far from his nodes.
    const formats::Vec3 start = npc->position();
    run(2.0f);
    CHECK(s.flying);
    CHECK(said("takes off") == 1);
    CHECK(s.node >= 1);
    CHECK(npc->position()[2] > start[2] + 50.0f);
    CHECK(bat.busy(id));

    // Only the player's blow takes him under 25 health.
    const float full = static_cast<float>(world.character(id)->current("Max_Health"));
    CHECK(full == 880.0f);
    world.hurt_npc(id, full - 20.0f, 0, player.id());
    const int low = sim::hit_points(*world.character(id));
    CHECK(low <= 25);
    CHECK(low > 0);
    world.hurt_npc(id, 5.0f, 0, sim::kNoEntity);
    CHECK(sim::hit_points(*world.character(id)) == low);
    world.hurt_npc(id, 5.0f, 0, player.id());
    CHECK(sim::hit_points(*world.character(id)) < low);

    // A spotlight's beam: he falls to a landing point, writhes for ten
    // seconds, breaks the light nearest him (its skin 2, locked, its beam's
    // trigger gone) and takes off again.
    const auto beams = [&] {
        std::size_t n = 0;
        for (const char* name : {"Spotlightbeam 1", "Spotlightbeam 2"}) {
            for (const sim::EntityId b : world.find_by_name(name)) {
                n += world.entity(b) && !world.entity(b)->removed() ? 1 : 0;
            }
        }
        return n;
    };
    CHECK(beams() == 2);
    CHECK(world.fire_input(id, "ManBatStun", "", sim::kNoEntity, sim::kNoEntity));
    run(4.0f);
    CHECK(said("is stunned") == 1);
    CHECK_FALSE(s.flying);
    std::optional<formats::Vec3> land;
    for (const sim::EntityId n : world.find_by_name("ManBat Landpoint")) {
        const formats::Vec3 at = world.entity(n)->origin();
        if (!land || std::hypot(at[0] - npc->position()[0], at[1] - npc->position()[1]) <
                         std::hypot((*land)[0] - npc->position()[0], (*land)[1] - npc->position()[1])) {
            land = at;
        }
    }
    REQUIRE(land);
    CHECK(std::hypot(npc->position()[0] - (*land)[0], npc->position()[1] - (*land)[1], npc->position()[2] - (*land)[2]) < 8.0f);
    run(14.0f);
    CHECK(said("breaks Spotlight") == 1);
    CHECK(beams() == 1);
    CHECK(s.flying);
    CHECK(said("takes off") == 2);
    INFO("blows " << blows << ", screeches " << screeches);
    // His sequences are found by their names (each has his own before it):
    // the take-off, the fall, the writhing, and up again before he flies.
    for (const char* label : {"manbat_Take_Off", "manbat_Fly_Flap", "manbat_Fall_Idle", "manbat_Damaged_Ground",
                              "manbat_GetUp"}) {
        CAPTURE(label);
        CHECK(played.contains(label));
    }
    CHECK(sim::hit_points(*world.character(id)) > 0);
}

TEST_CASE("Sheriff integration: the bat's minions have their template's claws and go for the player") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/la_ventruetower_3.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_files(&fs);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    REQUIRE(player.teleport(world, {100, 1209, 212}));
    for (int i = 0; i < 400 && world.find_by_name("ManBat_Minion").empty(); ++i) {
        world.advance(0.1); // Its maker's first, 30 s in.
    }
    const auto minions = world.find_by_name("ManBat_Minion");
    REQUIRE(minions.size() == 1);
    const sim::EntityId id = minions[0];
    CHECK(world.entity(id)->value("additionalequipment") == "item_w_claws");
    game::NpcActions actions(fs);
    game::NpcCombat combat(fs);
    combat.reset(game::NavGraph::load(fs, "la_ventruetower_3"));
    CHECK(combat.armed(world, id));
    std::mt19937 rng(3);
    std::size_t blows = 0;
    float t = 0.0f;
    for (; t < 20.0f && blows == 0; t += 1.0f / 30.0f) {
        world.advance(1.0 / 30.0);
        for (const game::NpcBlow& b : combat.update(world, actions, player, t, rng)) {
            blows += b.attacker == id ? 1 : 0;
        }
        actions.update(world, t);
    }
    CAPTURE(t);
    CHECK(combat.fighting(id));
    CHECK(blows > 0);
}

TEST_CASE("Sheriff integration: each of the roof's two spotlights, switched on, brings the bat down and is broken") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/la_ventruetower_3.bsp"));
    for (const int first : {1, 2}) {
        for (const unsigned seed : {3u, 4u}) {
            CAPTURE(first);
            CAPTURE(seed);
            sim::World world(bsp);
            world.set_rules(&rules);
            world.set_files(&fs);
            world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
            world.start();
            sim::Player& player = world.spawn_player();
            player.unkillable = true;
            REQUIRE(player.teleport(world, {100, 1209, 212}));
            world.advance(0.1);
            const sim::EntityId id = world.find_by_name("ManBat").at(0);
            game::NpcActions actions(fs);
            game::ManBat bat(fs);
            std::mt19937 rng(seed);
            float t = 0.0f;
            std::vector<std::string> log;
            const auto said = [&](std::string_view what) {
                return std::count_if(log.begin(), log.end(),
                                     [&](const std::string& l) { return l.find(what) != std::string::npos; });
            };
            const auto run_until = [&](std::string_view what, float seconds) {
                for (const float end = t + seconds; t < end && said(what) == 0; t += 1.0f / 60.0f) {
                    world.advance(1.0 / 60.0);
                    bat.update(world, actions, player, t, 1.0f / 60.0f, rng);
                    actions.update(world, t);
                    for (std::string& line : bat.take_log()) {
                        log.push_back(std::move(line));
                    }
                    bat.take_effects();
                    bat.take_screech();
                    bat.take_screech_end();
                }
                return said(what) > 0;
            };
            world.fire_input(id, "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity);
            run_until("nothing", 2.0f);
            for (const int light : {first, 3 - first}) {
                CAPTURE(light);
                const std::string name = "Spotlight " + std::to_string(light);
                const sim::EntityId lamp = world.find_by_name(name).at(0);
                REQUIRE(world.find_by_name("Spotlightbeam " + std::to_string(light)).size() == 1);
                log.clear();
                world.entity(lamp)->use(world, player.id());
                CHECK(run_until("breaks " + name, 120.0f));
                CHECK(said("is stunned") == 1);
                CHECK(world.find_by_name("Spotlightbeam " + std::to_string(light)).empty());
            }
        }
    }
}
