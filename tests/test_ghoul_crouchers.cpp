#include "openbl/formats/bsp.hpp"
#include "openbl/game/ghoul_crouchers.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/env_particle.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/script_host.hpp"
#include "openbl/sim/squads.hpp"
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
using namespace openbl::sim;

namespace {

formats::BspFile map_from(std::string_view entities) {
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(entities);
    return bsp;
}

EntityId named(const World& world, std::string_view name) {
    const auto ids = world.find_by_name(name);
    REQUIRE(ids.size() == 1);
    return ids[0];
}

Npc& npc_of(World& world, EntityId id) {
    auto* npc = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(npc);
    return *npc;
}

// The calls of a statement, with their activators.
std::vector<EntityId> activators(const RecordingScriptHost& scripts, std::string_view statement) {
    std::vector<EntityId> out;
    for (const auto& c : scripts.calls) {
        if (c.statement == statement) {
            out.push_back(c.context.activator);
        }
    }
    return out;
}

const char* kCrouchers = R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "info_target" "targetname" "intruder" "origin" "0 500 0" }
{ "classname" "npc_VGhoulCroucher" "targetname" "c1" "squadname" "hall" "disturbed" "0" "origin" "1000 0 0"
  "model" "models/character/npc/common/cop/cop.mdl" "stattemplate" "Nobody" "additionalequipment" "item_w_gun"
  "alternateequipment" "item_w_tire_iron" "player_reaction" "D_NU 0" "pl_investigate" "1"
  "OnDisturbed" ",,,0,-1,c1_disturbed()," "OnDisturbedByPlayer" ",,,0,-1,c1_by_player(),"
  "OnGrappleBegin" ",,,0,-1,c1_grapple()," }
{ "classname" "npc_VGhoulCroucher" "targetname" "c2" "squadname" "Hall" "disturbed" "0" "origin" "1100 0 0"
  "OnDisturbed" ",,,0,-1,c2_disturbed()," }
{ "classname" "npc_VGhoulCroucher" "targetname" "s" "squadname" "hall" "disturbed" "1" "origin" "1200 0 0"
  "OnDisturbed" ",,,0,-1,s_disturbed()," }
{ "classname" "npc_VGhoulCroucher" "targetname" "lone" "disturbed" "0" "origin" "1300 0 0"
  "OnDisturbed" ",,,0,-1,lone_disturbed()," "OnDisturbedByPlayer" ",,,0,-1,lone_by_player()," }
{ "classname" "npc_VGhoulCroucher" "targetname" "touched" "disturbed" "0" "origin" "1400 0 0"
  "OnDisturbed" ",,,0,-1,touched_disturbed()," }
{ "classname" "npc_VGhoulCroucher" "targetname" "burning" "disturbed" "1" "on_fire" "1" "origin" "400 0 0"
  "OnGrappleBegin" ",,,0,-1,burning_grapple()," }
)";

} // namespace

TEST_CASE("Ghoul crouchers: given what they are whatever the map says; woken by squad, blow, touch") {
    CHECK(ghoul_croucher_class("npc_vghoulcroucher"));
    CHECK_FALSE(ghoul_croucher_class("npc_VHumanCombatant"));
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    RecordingScriptHost scripts;
    World world(map_from(kCrouchers), &scripts);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    const EntityId c1 = named(world, "c1"), c2 = named(world, "c2"), s = named(world, "s"),
                   lone = named(world, "lone"), touched = named(world, "touched"),
                   burning = named(world, "burning");

    // Spawn and NPCInit: the template and the model by its keys, its claws
    // or knife and nothing else, its hatred of the player, no notice of the
    // player's crimes.
    const Entity& crouching = *world.entity(c1);
    CHECK(crouching.value("stattemplate") == "MalkMansionCroucher");
    CHECK(crouching.value("model") ==
          "models/character/npc/unique/Malkavian_mansion/Stalker_Female/stalker_female.mdl");
    CHECK(crouching.value("additionalequipment") == "item_w_knife");
    CHECK(crouching.value("alternateequipment").empty());
    CHECK(crouching.value("player_reaction") == "D_HT 10");
    CHECK(crouching.value("pl_investigate") == "999999");
    CHECK(crouching.value("pl_supernatural_attack") == "999999");
    const Entity& stalker = *world.entity(s);
    CHECK(stalker.value("stattemplate") == "MalkMansionStalker");
    CHECK(stalker.value("model") == "models/character/npc/unique/Malkavian_mansion/Stalker/stalker.mdl");
    CHECK(stalker.value("additionalequipment") == "item_w_claws_ghoul");
    CHECK(world.entity(burning)->value("stattemplate") == "MalkMansionStalkerBurning");
    REQUIRE(world.character(c1));
    CHECK(world.character(s));
    // Undisturbed: its madness, in one of four poses; disturbed from the
    // map, out of it already.
    const Npc& one = npc_of(world, c1);
    REQUIRE(one.croucher());
    CHECK(one.unaware());
    CHECK(one.croucher()->unaware >= 0);
    CHECK(one.croucher()->unaware <= 3);
    CHECK_FALSE(npc_of(world, s).unaware());
    CHECK(npc_of(world, s).croucher()->exited);
    CHECK_FALSE(npc_of(world, s).croucher()->burning);
    CHECK(npc_of(world, burning).croucher()->burning);

    // SquadNewEnemy: an enemy new to the squad's memory disturbs each of its
    // undisturbed members, itself the activator; not one outside it.
    world.advance(0.1);
    CHECK(world.squads().listed("hall") == std::vector<EntityId>{c1, c2, s});
    CHECK(one.unaware());
    world.squads().report_seen(s, named(world, "intruder"), {0, 500, 0}, {0, 0, 0}, world.time());
    world.advance(0.1);
    CHECK_FALSE(one.unaware());
    CHECK(one.croucher()->disturbed);
    CHECK_FALSE(one.croucher()->exited); // Its get-out still to play.
    CHECK(activators(scripts, "c1_disturbed()") == std::vector<EntityId>{c1});
    CHECK(activators(scripts, "c2_disturbed()") == std::vector<EntityId>{c2});
    CHECK(activators(scripts, "s_disturbed()").empty()); // Disturbed from the start.
    CHECK(npc_of(world, lone).unaware());
    // Seen again, nothing new.
    world.squads().report_seen(s, named(world, "intruder"), {0, 500, 0}, {0, 0, 0}, world.time());
    world.advance(0.1);
    CHECK(activators(scripts, "c1_disturbed()").size() == 1);

    // Struck: disturbed by the player, and out of its madness at once.
    Player& player = world.spawn_player();
    player.teleport(world, {0, 0, 0});
    world.hurt_npc(lone, 1.0f, 0, player.id());
    world.advance(0.1);
    CHECK(npc_of(world, lone).croucher()->disturbed);
    CHECK(npc_of(world, lone).croucher()->exited);
    CHECK(activators(scripts, "lone_by_player()") == std::vector<EntityId>{player.id()});
    CHECK(activators(scripts, "lone_disturbed()").empty());
    world.hurt_npc(lone, 1.0f, 0, player.id()); // Once only.
    world.advance(0.1);
    CHECK(activators(scripts, "lone_by_player()").size() == 1);

    // Touched by something that is no NPC: nothing; by a living NPC: it is
    // disturbed, that NPC the activator.
    Npc& touch = npc_of(world, touched);
    touch.start_touch(world, named(world, "intruder"));
    CHECK(touch.unaware());
    touch.start_touch(world, s);
    world.advance(0.1);
    CHECK_FALSE(touch.unaware());
    CHECK(activators(scripts, "touched_disturbed()") == std::vector<EntityId>{s});

    // Grappled (a feed, a stealth kill): OnGrappleBegin, the partner the
    // activator.
    CHECK(npc_of(world, c1).enter_grapple(world, player.id()));
    world.advance(0.1);
    CHECK(activators(scripts, "c1_grapple()") == std::vector<EntityId>{player.id()});
}

TEST_CASE("Ghoul crouchers: a burning one's fire and its rate, its burns, hidden with it; saved") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    RecordingScriptHost scripts;
    const formats::BspFile bsp = map_from(kCrouchers);
    World world(bsp, &scripts);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    const EntityId burning = named(world, "burning"), c1 = named(world, "c1");
    Npc& fiery = npc_of(world, burning);
    // Its fire: made at its first think, on its body's bones (Tree), on.
    CHECK(world.find_by_class("env_particle").empty());
    CHECK(fiery.croucher()->fire == kNoEntity);
    const auto distance_rate = [&](const formats::Vec3& to) {
        player.teleport(world, to);
        world.advance(0.1);
        const formats::Vec3 a = fiery.position(), b = player.feet();
        const float d = std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
                                  (a[2] - b[2]) * (a[2] - b[2]));
        return std::max(1.0f - std::clamp((d - 200.0f) / 400.0f, 0.0f, 1.0f), 0.1f);
    };
    const float expected = distance_rate({0, 0, 0});
    const std::vector<EntityId> fires = world.find_by_class("env_particle");
    REQUIRE(fires.size() == 1);
    CHECK(fiery.croucher()->fire == fires[0]);
    const auto* fire = dynamic_cast<const EnvParticle*>(world.entity(fires[0]));
    REQUIRE(fire);
    CHECK(fire->value("particle_definition") == "la_malkavian_4_ghoul_body_fire_emitter");
    CHECK(fire->attached() == burning);
    CHECK(fire->attach_type() == 1);
    CHECK(fire->on());
    // 400 units off: half its rate; far off, a tenth; close, whole.
    CHECK(expected > 0.1f);
    CHECK(expected < 1.0f);
    CHECK(fire->rate_scale() == doctest::Approx(expected));
    CHECK(distance_rate({3000, 0, 0}) == doctest::Approx(0.1f));
    CHECK(fire->rate_scale() == doctest::Approx(0.1f));
    CHECK(distance_rate({450, 0, 0}) == doctest::Approx(1.0f));
    CHECK(fire->rate_scale() == doctest::Approx(1.0f));
    // Not made twice.
    world.advance(1.0);
    CHECK(world.find_by_class("env_particle").size() == 1);

    // Touched by the player: burnt, at most every 5 s. ("Health" counts the
    // damage taken.)
    Character& me = *player.character();
    const auto health = [&] { return me.current("Health"); };
    int before = health();
    fiery.start_touch(world, player.id());
    CHECK(health() > before);
    before = health();
    world.advance(1.0);
    fiery.start_touch(world, player.id());
    CHECK(health() == before);
    world.advance(4.5);
    fiery.start_touch(world, player.id());
    CHECK(health() > before);
    // A blow of its that lands burns too; on someone else, not.
    me.set("Health", 0);
    before = health();
    fiery.victim_hit_by_me(world, c1);
    CHECK(health() == before);
    fiery.victim_hit_by_me(world, player.id());
    CHECK(health() > before);
    // No feeding on it, nor killing it from behind: its grapple refused, the
    // player burnt; no OnGrappleBegin.
    me.set("Health", 0);
    before = health();
    std::mt19937 rng(1);
    CHECK(attempt_feed(world, player, burning, false, rng) == FeedAttempt::Refused);
    CHECK(player.feeding() == kNoEntity);
    CHECK(health() > before);
    CHECK_FALSE(fiery.enter_grapple(world, player.id()));
    world.advance(0.1);
    CHECK(activators(scripts, "burning_grapple()").empty());

    // ScriptHide and ScriptUnhide take its fire along.
    world.fire_input(burning, "ScriptHide", "", kNoEntity, kNoEntity);
    CHECK(fiery.hidden());
    CHECK(fire->hidden());
    world.fire_input(burning, "ScriptUnhide", "", kNoEntity, kNoEntity);
    CHECK_FALSE(fiery.hidden());
    CHECK_FALSE(fire->hidden());

    // Saved and loaded: its state and its fire, not made again.
    world.hurt_npc(c1, 1.0f, 0, player.id());
    world.advance(0.1);
    const Npc::Croucher kept = *fiery.croucher();
    const Npc::Croucher struck = *npc_of(world, c1).croucher();
    formats::KvNode saved;
    saved.is_block = true;
    world.save_state(saved);
    RecordingScriptHost again_scripts;
    World again(bsp, &again_scripts);
    again.set_files(&fs);
    again.set_rules(&rules);
    again.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    again.start();
    again.load_state(saved);
    again.advance(0.2);
    const Npc::Croucher* loaded = npc_of(again, burning).croucher();
    REQUIRE(loaded);
    CHECK(loaded->fire == kept.fire);
    CHECK(loaded->fire_made);
    CHECK(loaded->unaware == kept.unaware);
    CHECK(loaded->next_touch_burn == doctest::Approx(kept.next_touch_burn));
    CHECK(again.find_by_class("env_particle").size() == 1);
    const Npc::Croucher* other = npc_of(again, c1).croucher();
    CHECK(other->disturbed == struck.disturbed);
    CHECK(other->exited == struck.exited);
    CHECK(other->unaware == struck.unaware);
}

TEST_CASE("Ghoul crouchers: the madness loops; disturbed, the get-out as it comes round; struck, none") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    RecordingScriptHost scripts;
    World world(map_from(kCrouchers), &scripts);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.start();
    game::NpcActions actions(fs);
    game::GhoulCrouchers crouchers;
    float t = 0;
    const auto step = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 0.05f) {
            crouchers.update(world, actions, t, {});
            actions.update(world, t);
            world.advance(0.05);
        }
    };
    const EntityId c1 = named(world, "c1"), lone = named(world, "lone"), s = named(world, "s");
    step(0.3f);
    using Doing = game::GhoulCrouchers::Doing;
    // Its pose's idle, by its unaware type.
    static constexpr const char* kIdles[4] = {"madness_idle", "laugh_idle", "sobbing_idle", "madness_idle"};
    static constexpr const char* kGetOuts[4] = {"madness_getout", "laugh_getout", "sobbing_outof",
                                                "madness_getout"};
    const int type = npc_of(world, c1).croucher()->unaware;
    CHECK(crouchers.doing(c1) == Doing::Unaware);
    REQUIRE(actions.playing(c1));
    CHECK(actions.playing(c1)->sequence == kIdles[type]);
    CHECK(crouchers.driving(c1));
    // Disturbed from the map: the fight's from the start.
    CHECK(crouchers.doing(s) == Doing::None);
    CHECK_FALSE(crouchers.driving(s));
    // Still its idle a few loops on, started afresh each time it comes
    // round (ResetIdealActivity): a change of activity each time, so its
    // sound (Madness_Loop...) is said again.
    static constexpr const char* kActivities[4] = {"ACT_MADNESS_IDLE", "ACT_LAUGH_IDLE", "ACT_SOBBING_IDLE",
                                                   "ACT_MADNESS_IDLE"};
    actions.take_activity_changes();
    const auto started = actions.playing(c1)->number;
    int told = 0;
    for (int i = 0; i < 80; ++i) { // 4 s.
        step(0.05f);
        for (const auto& change : actions.take_activity_changes()) {
            if (change.id == c1) {
                CHECK(change.from.empty());
                CHECK(change.to == kActivities[type]);
                ++told;
            }
        }
    }
    CHECK(crouchers.doing(c1) == Doing::Unaware);
    CHECK(actions.playing(c1)->sequence == kIdles[type]);
    CHECK(actions.playing(c1)->number != started);
    CHECK(told >= 1); // A loop is 2 s at most (madness_idle's 61 frames at 30 fps).
    CHECK(told <= 3);

    // Disturbed: the loop plays to its end, then the get-out; then out.
    npc_of(world, c1).disturb(world, kNoEntity);
    CHECK(crouchers.doing(c1) == Doing::Unaware);
    float waited = 0;
    for (; waited < 3.0f && crouchers.doing(c1) == Doing::Unaware; waited += 0.05f) {
        step(0.05f);
    }
    CHECK(waited < 2.2f); // At most a loop (61 frames at 30 fps).
    REQUIRE(crouchers.doing(c1) == Doing::GetOut);
    REQUIRE(actions.playing(c1));
    CHECK(actions.playing(c1)->sequence == kGetOuts[type]);
    CHECK(crouchers.driving(c1));
    CHECK_FALSE(npc_of(world, c1).croucher()->exited);
    for (waited = 0; waited < 4.0f && crouchers.driving(c1); waited += 0.05f) {
        step(0.05f);
    }
    CHECK_FALSE(crouchers.driving(c1));
    CHECK(npc_of(world, c1).croucher()->exited);
    CHECK(crouchers.doing(c1) == Doing::None);

    // Struck: out at once, no get-out once its loop comes round.
    CHECK(crouchers.doing(lone) == Doing::Unaware);
    world.hurt_npc(lone, 1.0f, 0, kNoEntity);
    for (waited = 0; waited < 3.0f && crouchers.driving(lone); waited += 0.05f) {
        step(0.05f);
        CHECK(crouchers.doing(lone) != Doing::GetOut);
    }
    CHECK_FALSE(crouchers.driving(lone));
    const auto log = crouchers.take_log();
    CHECK(std::find(log.begin(), log.end(), "c1 gets out of its madness") != log.end());
}

TEST_CASE("Ghoul crouchers integration: la_malkavian_2's, woken by the player running into one") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("la_malkavian_2");
    World& world = session.world();
    Player& player = *world.player();
    world.advance(0.1); // (The squads are joined.)
    const std::vector<EntityId> all = world.find_by_class("npc_VGhoulCroucher");
    CHECK(all.size() == 23);
    const EntityId c = named(world, "ghoul_entrance_c_1");
    Npc& croucher = npc_of(world, c);
    CHECK(croucher.unaware());
    CHECK(croucher.value("model") ==
          "models/character/npc/unique/Malkavian_mansion/Stalker_Female/stalker_female.mdl");
    CHECK(world.squads().listed("entrance") ==
          std::vector<EntityId>{c, named(world, "ghoul_entrance_c_2"), named(world, "ghoul_entrance_s_3")});
    // The player runs into it from 40 units off.
    const formats::Vec3 at = croucher.position();
    REQUIRE(player.teleport(world, {at[0] - 40.0f, at[1], at[2] + 1.0f}));
    UserCommand cmd;
    cmd.forward = 1;
    cmd.yaw = 0;
    for (int i = 0; i < 60 && croucher.unaware(); ++i) {
        player.move(world, cmd, 1.0f / 60.0f);
        world.advance(1.0 / 60.0);
    }
    CHECK_FALSE(croucher.unaware());
    CHECK(player.feet()[0] < at[0]); // Stopped by it.
}
