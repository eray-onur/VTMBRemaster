#include "openbl/formats/bsp.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/particle_impact_table.hpp"
#include "openbl/game/feed_animation.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_owner.hpp"
#include "openbl/game/npc_places.hpp"
#include "openbl/game/player_body.hpp"
#include "openbl/game/session.hpp"
#include "openbl/game/zombies.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/frenzy.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/sim/zombie.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <random>
#include <set>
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

// The living NPCs of a name.
std::vector<EntityId> living(World& world, std::string_view name) {
    std::vector<EntityId> out;
    for (const EntityId id : world.find_by_name(name)) {
        const Entity* e = world.entity(id);
        const Character* c = world.character(id);
        if (e && !e->removed() && c && !dead(*c)) {
            out.push_back(id);
        }
    }
    return out;
}

int count(const RecordingScriptHost& scripts, std::string_view statement) {
    return static_cast<int>(std::count_if(scripts.calls.begin(), scripts.calls.end(),
                                          [&](const auto& c) { return c.statement == statement; }));
}

// The crypt's zombies that are there from the start with 200 units of
// open floor in front of them.
std::vector<EntityId> open_zombies(World& w, Player& player) {
    std::vector<EntityId> out;
    for (const EntityId id : w.find_by_class("npc_VZombie")) {
        const Entity* e = w.entity(id);
        if (e->hidden()) {
            continue;
        }
        const formats::Vec3 at = e->position();
        const float yaw = e->yaw() * 3.14159265f / 180.0f;
        bool open = true;
        for (const float d : {90.0f, 130.0f, 200.0f}) {
            const formats::Vec3 to{at[0] + d * std::cos(yaw), at[1] + d * std::sin(yaw), at[2] + 4.0f};
            const Trace tr = w.trace({at[0], at[1], at[2] + 40}, {to[0], to[1], to[2] + 40}, {-16, -16, -30},
                                     {16, 16, 30}, contents::Solid, id);
            open = open && player.teleport(w, to) && tr.fraction >= 1.0f;
        }
        if (open) {
            out.push_back(id);
        }
    }
    return out;
}

// A zombie maker's keys, as the cemetery's have them.
const char* kMaker = R"("NPCType" "npc_VZombie" "model" "models/character/monster/undead/male/undead_Male.mdl"
  "stattemplate" "Zombie" "additionalequipment" "item_w_fists_zombie" "StartHidden" "1" "player_reaction" "D_HT 0"
  "should_ragdoll" "1" "Flag_ZombieAIType" "1" "Flag_NPCClip" "0" "Flag_Fade" "0" "Flag_NoDrop" "0")";

} // namespace

TEST_CASE("Zombie makers: Spawn whatever MaxNPCCount says, nobody on the spot, the player near, what the zombie is given") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    RecordingScriptHost scripts;
    World world(map_from(std::string(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "npc_maker_zombie" "targetname" "near" "NPCTargetname" "zed" "origin" "300 0 0" "angles" "0 90 0"
  "MaxNPCCount" "1" "SpawnFrequency" "0" "MaxLiveChildren" "0" "Flag_StartDisabled" "1" "Flag_InfChild" "0"
  "remove_distance" "1024.0" "OnSpawnNPC" ",,,0,-1,made(),"
  )") + kMaker + R"( }
{ "classname" "npc_maker_zombie" "targetname" "far" "NPCTargetname" "nobody" "origin" "900 300 0"
  "MaxNPCCount" "8" "SpawnFrequency" "20" "MaxLiveChildren" "1" "Flag_StartDisabled" "1" "remove_distance" "1024.0"
  )" + kMaker + R"( }
)"),
                &scripts);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    world.spawn_player();
    world.advance(0.1);
    CHECK(world.find_by_name("zed").empty()); // Start disabled.

    // Spawn: one, its fists whatever the map names, attacking the player,
    // shown, fallen to the ground; a burst of earth where it comes up.
    world.take_explosion_effects();
    world.queue_input("near", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    REQUIRE(living(world, "zed").size() == 1);
    const EntityId first = living(world, "zed")[0];
    const Entity* z = world.entity(first);
    CHECK(z->classname() == "npc_VZombie");
    CHECK(z->value("additionalequipment") == "item_w_zombie_fists");
    CHECK(z->value("ZombieAIType") == "1");
    CHECK(z->value("spawnflags") == "4");
    CHECK_FALSE(z->hidden());
    CHECK(z->position()[0] == doctest::Approx(300.0f));
    CHECK(z->yaw() == doctest::Approx(90.0f));
    REQUIRE(world.character(first));
    CHECK(hit_points(*world.character(first)) == 50); // The Zombie template's Max_Health.
    CHECK(count(scripts, "made()") == 1);
    const auto fx = world.take_explosion_effects();
    REQUIRE(fx.size() == 1);
    CHECK(fx[0].particle == "Zombies_spawning_emitter");
    CHECK(fx[0].particle_seconds == doctest::Approx(15.0f));

    // Someone stands on the spot: nothing.
    world.queue_input("near", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "zed").size() == 1);
    // Out of the way, Spawn makes more, past MaxNPCCount (1) and with
    // MaxLiveChildren 0 any number alive (the Giovanni mansion's makers).
    world.entity(first)->place(world, {300, 200, 0}, 0);
    world.queue_input("near", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    REQUIRE(living(world, "zed").size() == 2);
    world.entity(living(world, "zed")[1])->place(world, {300, -200, 0}, 0);
    world.queue_input("near", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "zed").size() == 3);

    // A zombie maker farther from the player than its remove_distance (the
    // three distances summed, times 0.9: 1080 here) makes nothing.
    world.queue_input("far", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(world.find_by_name("nobody").empty());
    REQUIRE(world.player()->teleport(world, {200, 0, 0}));
    world.queue_input("far", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "nobody").size() == 1);
}

TEST_CASE("Makers: Enable makes one at once, MaxLiveChildren, MaxNPCCount, OnNPCDied, a child removed gives its place back") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    RecordingScriptHost scripts;
    World world(map_from(std::string(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "npc_maker_zombie" "targetname" "mk" "NPCTargetname" "zed" "origin" "300 0 0"
  "MaxNPCCount" "2" "SpawnFrequency" "5" "MaxLiveChildren" "1" "Flag_StartDisabled" "1" "Flag_InfChild" "0"
  "remove_distance" "1024.0" "OnNPCDied" ",,,0,-1,died()," "OnLastNPCDied" ",,,0,-1,last(),"
  )") + kMaker + R"( }
{ "classname" "npc_maker_zombie" "targetname" "one" "NPCTargetname" "solo" "origin" "0 300 0"
  "MaxNPCCount" "1" "SpawnFrequency" "5" "MaxLiveChildren" "1" "Flag_StartDisabled" "1" "Flag_InfChild" "0"
  "remove_distance" "1024.0"
  )" + kMaker + R"( }
{ "classname" "npc_maker_zombie" "targetname" "cone" "NPCTargetname" "seen" "origin" "0 -300 0"
  "MaxNPCCount" "5" "SpawnFrequency" "5" "MaxLiveChildren" "0" "Flag_StartDisabled" "1" "Flag_InfChild" "0"
  "Flag_ViewCone" "1" "remove_distance" "1024.0"
  )" + kMaker + R"( }
)"),
                &scripts);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);

    // Enable: one at once. Five seconds on it has all it may have alive.
    world.queue_input("mk", "Enable", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    REQUIRE(living(world, "zed").size() == 1);
    world.entity(living(world, "zed")[0])->place(world, {300, 200, 0}, 0);
    world.advance(5.5);
    CHECK(living(world, "zed").size() == 1);
    // It dies: OnNPCDied; the next comes with the next think, and is the
    // last (MaxNPCCount 2): the maker thinks no more.
    CHECK(world.hurt_npc(living(world, "zed")[0], 500.0f, 0, player.id()));
    world.advance(0.05);
    CHECK(count(scripts, "died()") == 1);
    CHECK(count(scripts, "last()") == 0);
    world.advance(5.0);
    REQUIRE(living(world, "zed").size() == 1);
    world.entity(living(world, "zed")[0])->place(world, {300, 200, 0}, 0);
    // TakeDamage (the cemetery's shot zombies): plain damage that kills.
    world.queue_input("zed", "TakeDamage", "500", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "zed").empty());
    CHECK(count(scripts, "died()") == 2);
    CHECK(count(scripts, "last()") == 1);
    world.advance(12.0);
    CHECK(living(world, "zed").empty());
    // Enabled again it stays spent.
    world.queue_input("mk", "Enable", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "zed").empty());

    // A child removed while it lives gives its place back: another comes.
    world.queue_input("one", "Enable", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    REQUIRE(living(world, "solo").size() == 1);
    world.queue_input("solo", "Kill", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "solo").empty());
    // (Spent, the maker thinks no more; enabled again it has one to make.)
    world.queue_input("one", "Enable", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "solo").size() == 1);

    // Flag_ViewCone: only while the player looks away, the first too.
    sim::UserCommand look;
    look.yaw = -90.0f; // At the maker.
    player.move(world, look, 0.01f);
    world.queue_input("cone", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "seen").empty());
    look.yaw = 90.0f; // Away.
    player.move(world, look, 0.01f);
    world.queue_input("cone", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    REQUIRE(living(world, "seen").size() == 1);
    world.entity(living(world, "seen")[0])->place(world, {200, -300, 0}, 0);
    world.queue_input("cone", "Spawn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(living(world, "seen").size() == 2);

    // DisableThink holds an NPC; 0 lets it go on.
    const EntityId held = living(world, "seen")[0];
    world.queue_input("seen", "DisableThink", "1", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(world.entity(held)->think_disabled());
    world.queue_input("seen", "DisableThink", "0", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK_FALSE(world.entity(held)->think_disabled());
}

TEST_CASE("Zombies integration: out of the ground, clawing the player, flinching, dying its own way, blown apart") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sp_giovanni_4");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    game::NpcActions actions(fs);
    game::Zombies zombies(fs);
    const auto graph = game::NavGraph::load(fs, session.map());
    std::mt19937 rng(7);
    const std::vector<EntityId> all = open_zombies(w, player);
    REQUIRE(all.size() >= 3);
    const EntityId first = all[0];
    const Entity* z = w.entity(first);
    // A zombie arms itself, and takes no notice of the player's crimes.
    CHECK(z->value("additionalequipment") == "item_w_zombie_fists");
    CHECK(z->value("pl_criminal_attack") == "999999");
    REQUIRE(w.character(first));
    CHECK(sim::hit_points(*w.character(first)) == 50);
    // The player in front of it, 90 units off.
    const formats::Vec3 at = z->position();
    const float yaw = z->yaw() * 3.14159265f / 180.0f;
    REQUIRE(player.teleport(w, {at[0] + 90.0f * std::cos(yaw), at[1] + 90.0f * std::sin(yaw), at[2] + 4.0f}));
    float t = 0;
    const auto step = [&](float seconds, const std::function<bool()>& until = {}) {
        std::vector<game::NpcBlow> blows;
        for (const float end = t + seconds; t < end; t += 0.02f) {
            for (const game::NpcBlow& b : zombies.update(w, actions, graph ? &*graph : nullptr, player, t, 0.02f, rng,
                                                         [](EntityId) { return false; })) {
                blows.push_back(b);
            }
            actions.update(w, t);
            session.advance(0.02);
            if (until && until()) {
                break;
            }
        }
        return blows;
    };
    // Not yet out of the ground it is not shown; its first think is the crawl.
    CHECK_FALSE(zombies.buried(first)); // (Not met yet.)
    step(0.02f);
    CHECK(zombies.doing(first) == game::Zombies::Doing::Crawl);
    CHECK_FALSE(zombies.buried(first));
    REQUIRE(actions.playing(first));
    CHECK(actions.playing(first)->sequence == "CrawlOut");
    CHECK(zombies.driving(first));
    // Out (121 frames at 30 a second), with the player for its enemy it
    // shambles up and claws: its fists' three dice of bashing.
    zombies.provoke(first);
    step(4.2f);
    CHECK(zombies.doing(first) == game::Zombies::Doing::Chase);
    CHECK(zombies.fighting(first));
    std::vector<game::NpcBlow> blows = step(30.0f, [&] { return zombies.doing(first) == game::Zombies::Doing::Attack; });
    CHECK(zombies.doing(first) == game::Zombies::Doing::Attack);
    {
        const formats::Vec3 now = w.entity(first)->position(), feet = player.feet();
        CHECK(std::hypot(now[0] - feet[0], now[1] - feet[1]) < 60.0f);
    }
    blows = step(6.0f);
    bool struck = false;
    for (const game::NpcBlow& b : blows) {
        struck = struck || (b.attacker == first && b.attack && b.hit);
    }
    CHECK(struck);
    REQUIRE(zombies.weapon());
    CHECK(zombies.weapon()->damage.dice == 3);
    // Struck, it flinches, whatever it was at.
    w.hurt_npc(first, 1.0f, 0, player.id());
    step(0.04f);
    CHECK(zombies.doing(first) == game::Zombies::Doing::Flinch);
    REQUIRE(actions.playing(first));
    CHECK(actions.playing(first)->sequence.starts_with("Flinch"));
    step(3.0f);
    CHECK(zombies.doing(first) != game::Zombies::Doing::Flinch);
    // Killed: a ragdoll with should_ragdoll, else its death played and held.
    const bool ragdoll = w.entity(first)->value("should_ragdoll") == "1";
    CHECK(w.hurt_npc(first, 60.0f, 0, player.id()));
    step(0.04f);
    const auto fell = zombies.take_ragdolls();
    CHECK((std::find(fell.begin(), fell.end(), first) != fell.end()) == ragdoll);
    CHECK(game::Zombies::ragdolls(*w.entity(first)) == ragdoll);
    if (!ragdoll) {
        REQUIRE(actions.playing(first));
        CHECK(actions.playing(first)->sequence == "Death");
        CHECK(actions.playing(first)->hold);
    }
    CHECK_FALSE(zombies.driving(first));
    CHECK_FALSE(zombies.fighting(first));
    if (!ragdoll) {
        // Its death over (61 frames), a static corpse in its pose takes its
        // place; the zombie is hidden, and gone half a second later.
        const std::size_t made = w.entity_count();
        step(2.1f);
        EntityId corpse = kNoEntity;
        for (EntityId id = static_cast<EntityId>(made); id < w.entity_count(); ++id) {
            if (w.entity(id)->classname() == "prop_base") {
                corpse = id;
            }
        }
        REQUIRE(corpse != kNoEntity);
        CHECK(w.entity(corpse)->value("corpse_sequence") == "Death");
        CHECK(w.entity(corpse)->value("model") == w.entity(first)->value("model"));
        REQUIRE(w.entity(corpse)->animation());
        CHECK(w.entity(corpse)->animation()->sequence == "Death");
        CHECK(w.time() - w.entity(corpse)->animation()->started > w.entity(corpse)->animation()->seconds); // Held at its end.
        CHECK(w.entity(first)->hidden());
        step(0.6f);
        CHECK(w.entity(first)->removed());
        CHECK_FALSE(w.entity(corpse)->removed());
    }

    // A hit of more than 100 over its 50 points blows the next apart: it is
    // gone, a chunk of flesh flies, and the pieces of hgibs lie about.
    const EntityId second = all[1];
    const std::size_t before = w.entity_count();
    CHECK(w.hurt_npc(second, 151.0f, 0, player.id()));
    CHECK(w.entity(second)->value("zombie_gib") == "1");
    step(0.04f);
    CHECK(w.entity(second)->removed());
    int chunks = 0, pieces = 0;
    for (EntityId id = static_cast<EntityId>(before); id < w.entity_count(); ++id) {
        const Entity* e = w.entity(id);
        chunks += e->classname() == "gib" ? 1 : 0;
        pieces += e->classname() == "prop_physics" && !e->removed() &&
                          std::string_view(e->value("model")).find("hgibs") != std::string_view::npos
                      ? 1
                      : 0;
    }
    CHECK(chunks == 1);
    CHECK(pieces == 6);
    // (One of 150 exactly does not.)
    const EntityId third = all[2];
    CHECK(w.hurt_npc(third, 150.0f, 0, player.id()));
    CHECK(w.entity(third)->value("zombie_gib") != "1");
}

TEST_CASE("Zombies integration: the lunge, the grab, the hold broken by the keys") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sp_giovanni_4");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    game::NpcActions actions(fs);
    game::FeedAnimation feed(actions);
    game::Zombies zombies(fs);
    const auto graph = game::NavGraph::load(fs, session.map());
    std::mt19937 rng(11);
    const std::vector<EntityId> open = open_zombies(w, player);
    REQUIRE(open.size() >= 8);
    const EntityId zombie = open[7]; // (One of the far room's.)
    // (The others would come for the player too, and stand in the way.)
    for (const EntityId id : w.find_by_class("npc_VZombie")) {
        if (id != zombie) {
            w.fire_input(id, "ScriptHide", "", kNoEntity, kNoEntity);
        }
    }
    const ZombieGrabRules& rules = w.rules()->zombie_grab;
    CHECK(rules.lunge_min == doctest::Approx(98.0f));
    CHECK(rules.lunge_max == doctest::Approx(160.0f));
    CHECK(rules.lunge_time_min == doctest::Approx(3.6f));
    CHECK(rules.lunge_time_max == doctest::Approx(3.6f));
    CHECK(rules.reach == doctest::Approx(64.0f));
    CHECK(rules.percent == 2);
    CHECK(rules.break_time == doctest::Approx(9.0f));
    CHECK(rules.break_press == doctest::Approx(0.3f));
    CHECK(rules.delay_first == doctest::Approx(10.0f)); // (The code's own default is 20.)
    CHECK(rules.delay_between == doctest::Approx(20.0f));
    // The player kept 130 units in front of it, within the lunge's range,
    // and the zombie where it is.
    const formats::Vec3 stood = w.entity(zombie)->position();
    const float faced = w.entity(zombie)->yaw();
    const auto hold_player = [&] {
        const float yaw = faced * 3.14159265f / 180.0f;
        w.entity(zombie)->place(w, stood, faced);
        player.teleport(w, {stood[0] + 130.0f * std::cos(yaw), stood[1] + 130.0f * std::sin(yaw), stood[2] + 4.0f});
    };
    hold_player();
    float t = 0;
    const auto step = [&](bool hold) {
        zombies.update(w, actions, graph ? &*graph : nullptr, player, t, 0.02f, rng,
                       [&](EntityId id) { return feed.victim() == id; });
        actions.update(w, t);
        session.advance(0.02);
        if (hold) {
            hold_player();
        }
        t += 0.02f;
    };
    step(true);
    zombies.provoke(zombie);
    // No lunge in its first ten seconds (DelayInitial).
    bool early = false;
    while (t < 9.9f) {
        step(true);
        early = early || zombies.doing(zombie) == game::Zombies::Doing::Lunge;
    }
    CHECK_FALSE(early);
    // Then two times in a hundred each think: within a few seconds.
    while (t < 120.0f && zombies.doing(zombie) != game::Zombies::Doing::Lunge) {
        step(true);
    }
    REQUIRE(zombies.doing(zombie) == game::Zombies::Doing::Lunge);
    REQUIRE(actions.playing(zombie));
    CHECK(actions.playing(zombie)->sequence == "Feed_Lunge");
    const float lunged = t;
    // It runs at the player (54 units a second) and tries the grab.
    std::vector<EntityId> grabs;
    while (t < lunged + 5.0f && grabs.empty()) {
        step(false);
        grabs = zombies.take_grabs();
    }
    REQUIRE(grabs.size() == 1);
    CHECK(grabs[0] == zombie);
    {
        const formats::Vec3 at = w.entity(zombie)->position(), feet = player.feet();
        CHECK(std::hypot(at[0] - feet[0], at[1] - feet[1]) <= 64.0f);
    }
    // The grab: the player held, face to face, the zombie on the attacker's
    // side of the embrace and the player on the victim's.
    const std::string body = game::player_body_model(*w.rules(), *player.character());
    REQUIRE(player.begin_zombie_grab(w, zombie));
    REQUIRE(feed.start_zombie(w, actions, player, body, zombie, t));
    CHECK(feed.zombie());
    CHECK(player.grabbed_by() == zombie);
    CHECK(player.held());
    CHECK_FALSE(player.begin_zombie_grab(w, zombie)); // Not twice.
    REQUIRE(player.grab_left(w));
    CHECK(*player.grab_left(w) == doctest::Approx(1.0f).epsilon(0.01));
    const bool man = player.character()->male(), undead_man = w.character(zombie)->male();
    const std::string mine = std::string("zombie_feeding_victim_") + (undead_man ? "tall" : "short") + "attacker_front_";
    const std::string its = std::string("zombie_feeding_attacker_") + (man ? "tall" : "short") + "victim_front_";
    const int health = player.character()->current("Health");
    const float grabbed = t;
    std::vector<std::string> phases, theirs;
    const auto embrace = [&](bool pressed) {
        player.grab_tick(w, pressed);
        const auto b = feed.update(w, actions, player.held(), t);
        if (b && (phases.empty() || phases.back() != b->sequence)) {
            phases.push_back(b->sequence);
        }
        if (const auto* p = actions.playing(zombie); p && (theirs.empty() || theirs.back() != p->sequence)) {
            theirs.push_back(p->sequence);
        }
        step(false);
        return b.has_value();
    };
    // No key pressed: nothing for 1.3 s, then a point every 0.2 s.
    while (t < grabbed + 1.25f) {
        REQUIRE(embrace(false));
    }
    CHECK(player.character()->current("Health") == health);
    while (t < grabbed + 2.25f) {
        REQUIRE(embrace(false));
    }
    CHECK(player.character()->current("Health") == health + 5); // At 1.3, 1.5, 1.7, 1.9 and 2.1 s.
    CHECK(zombies.doing(zombie) == game::Zombies::Doing::None); // Held: it does nothing of its own.
    CHECK(w.frenzy().check(w, 1) == sim::Frenzy::Outcome::Skipped); // No frenzy check meanwhile.
    REQUIRE(phases.size() >= 3);
    CHECK(phases[0] == mine + "engage");
    CHECK(phases[1] == mine + "bite");
    CHECK(phases[2] == mine + "feed_loop");
    REQUIRE(theirs.size() >= 3);
    CHECK(theirs[0] == its + "engage");
    CHECK(theirs[1] == its + "bite");
    CHECK(theirs[2] == its + "feed_loop");
    // Each new press takes 0.3 s off the 9: twenty of them and it is over
    // at 3 s; the release plays as the round of the loop ends, the player
    // on the attacker's side of it and the zombie on the victim's.
    for (int i = 0; i < 20; ++i) {
        embrace(true);
    }
    while (t < grabbed + 3.1f) {
        embrace(false);
    }
    CHECK_FALSE(player.held());
    CHECK(player.grabbed_by() == zombie);
    CHECK_FALSE(player.grab_left(w)); // Free: the bar goes at once ("Escaped!").
    const int hurt = player.character()->current("Health");
    bool going = true;
    while (going && t < grabbed + 12.0f) {
        going = embrace(false);
    }
    CHECK_FALSE(feed.active());
    CHECK(player.character()->current("Health") <= hurt); // Free, it is hurt no more (and heals).
    CHECK(phases.back().find("zombie_feeding_attacker_") == 0);
    CHECK(phases.back().find("release") != std::string::npos);
    CHECK(theirs.back().find("zombie_feeding_victim_") == 0);
    player.end_zombie_grab();
    CHECK(player.grabbed_by() == kNoEntity);
    CHECK_FALSE(player.grab_left(w));
    // Its next lunge is twenty seconds after the last began.
    hold_player();
    bool again = false;
    while (t < lunged + 19.5f) {
        step(true);
        again = again || zombies.doing(zombie) == game::Zombies::Doing::Lunge;
    }
    CHECK_FALSE(again);
}

TEST_CASE("Zombies: a hold does not go on from afar") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "npc_VZombie" "targetname" "ghoul" "origin" "40 0 0" "angles" "0 180 0" "ZombieAIType" "0"
  "model" "models/character/monster/undead/male/undead_Male.mdl" "stattemplate" "Zombie" "player_reaction" "D_HT 0" }
)"),
                &scripts);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    const EntityId ghoul = world.find_by_name("ghoul")[0];
    const int health = player.character()->current("Health");
    // Held where the two stand, it holds: nothing for 1.3 s, then a point every 0.2 s.
    player.teleport(world, {0, 0, 0});
    REQUIRE(player.begin_zombie_grab(world, ghoul));
    for (int i = 0; i < 30; ++i) {
        player.teleport(world, {0, 0, 0}); // (No floor in this map.)
        world.advance(0.05);
        player.grab_tick(world, false);
    }
    CHECK(player.held());
    CHECK(player.character()->current("Health") > health);
    // A script moves the zombie off (Prelude I's ghouls, as they "explode"):
    // the hold is over at once, and hurts no more.
    world.set_origin(ghoul, {600, 0, 0});
    const int hurt = player.character()->current("Health");
    for (int i = 0; i < 20; ++i) {
        player.teleport(world, {0, 0, 0});
        world.advance(0.05);
        player.grab_tick(world, false);
    }
    CHECK_FALSE(player.held());
    CHECK(player.grabbed_by() == ghoul); // Until the release has played out.
    CHECK(player.character()->current("Health") <= hurt);
    player.end_zombie_grab();
    // A floor up or down is as far.
    world.set_origin(ghoul, {40, 0, 0});
    REQUIRE(player.begin_zombie_grab(world, ghoul));
    player.grab_tick(world, false);
    CHECK(player.held());
    world.set_origin(ghoul, {40, 0, 120});
    player.grab_tick(world, false);
    CHECK_FALSE(player.held());
}

TEST_CASE("Zombies: the AI types by name, cowering until struck, too far from the player") {
    CHECK(zombie_ai_from_name("AttackPlayer") == 1);
    CHECK(zombie_ai_from_name("attacknearestgate") == 2);
    CHECK(zombie_ai_from_name("AttackNextNearestGate") == 3);
    CHECK(zombie_ai_from_name("AttackRandom") == 4);
    CHECK(zombie_ai_from_name("Idle") == 5);
    CHECK(zombie_ai_from_name("Wander") == 6);
    CHECK(zombie_ai_from_name("FearPlayer") == 7);
    CHECK(zombie_ai_from_name("FearFacing") == 8);
    CHECK(zombie_ai_from_name("None") == 0);
    CHECK(zombie_ai_from_name("Nonsense") == 0);
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "npc_VZombie" "targetname" "victim" "origin" "100 0 0" "angles" "0 180 0" "ZombieAIType" "8"
  "model" "models/character/npc/common/ebola_victim/male/ebola_victim_male_zombie.mdl"
  "stattemplate" "CrackhousePlagueVictim" "player_reaction" "D_NU 0" "remove_distance" "9999" }
{ "classname" "npc_VZombie" "targetname" "stray" "origin" "0 700 0" "angles" "0 0 0" "ZombieAIType" "1"
  "model" "models/character/monster/undead/male/undead_Male.mdl" "stattemplate" "Zombie" "remove_distance" "600"
  "should_ragdoll" "1" "OnDeath" ",,,0,-1,died()," }
{ "classname" "npc_VZombie" "targetname" "still" "origin" "-300 0 0" "angles" "0 0 0" "ZombieAIType" "5"
  "model" "models/character/monster/undead/male/undead_Male.mdl" "stattemplate" "Zombie" "player_reaction" "D_HT 0" }
)"),
                &scripts);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    game::NpcActions actions(fs);
    game::Zombies zombies(fs);
    std::mt19937 rng(3);
    float t = 0;
    const auto step = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 0.05f) {
            player.teleport(world, {0, 0, 0}); // (No floor in this map.)
            zombies.update(world, actions, nullptr, player, t, 0.05f, rng, {});
            actions.update(world, t);
            world.advance(0.05);
        }
    };
    const EntityId victim = world.find_by_name("victim")[0], stray = world.find_by_name("stray")[0],
                   still = world.find_by_name("still")[0];
    step(0.1f);
    // 700 units off with a remove_distance of 600, the one that attacks the
    // player dies (after its crawl): a death, its OnDeath fired.
    step(6.0f);
    CHECK(dead(*world.character(stray)));
    CHECK(std::any_of(scripts.calls.begin(), scripts.calls.end(), [](const auto& c) { return c.statement == "died()"; }));
    const auto fell = zombies.take_ragdolls();
    CHECK(std::find(fell.begin(), fell.end(), stray) != fell.end());
    // FearFacing: it cowers where it stands and does not fight; Idle stands.
    CHECK(zombies.doing(victim) == game::Zombies::Doing::Cower);
    REQUIRE(actions.playing(victim));
    CHECK(actions.playing(victim)->sequence.find("cower") != std::string::npos);
    CHECK_FALSE(zombies.fighting(victim));
    CHECK(zombies.doing(still) == game::Zombies::Doing::Stand);
    CHECK_FALSE(zombies.fighting(still));
    // SetZombieAIType by name; struck while it fears, it attacks the player for good.
    world.queue_input("victim", "SetZombieAIType", "FearPlayer", 0, kNoEntity, kNoEntity);
    step(0.2f);
    CHECK(world.entity(victim)->value("ZombieAIType") == "7");
    CHECK(zombies.doing(victim) == game::Zombies::Doing::Cower);
    world.hurt_npc(victim, 1.0f, 0, player.id());
    step(0.1f);
    CHECK(world.entity(victim)->value("ZombieAIType") == "1");
    step(4.0f);
    CHECK(zombies.fighting(victim));
    CHECK((zombies.doing(victim) == game::Zombies::Doing::Chase || zombies.doing(victim) == game::Zombies::Doing::Attack));
    world.queue_input("still", "SetZombieAIType", "AttackPlayer", 0, kNoEntity, kNoEntity);
    step(0.3f);
    CHECK(zombies.fighting(still));
}

TEST_CASE("Zombies: one that attacks the player sees them however far, in its view cone") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "npc_VZombie" "targetname" "far" "origin" "1400 0 0" "angles" "0 180 0" "ZombieAIType" "1" "npc_perception" "3"
  "model" "models/character/monster/undead/male/undead_Male.mdl" "stattemplate" "Zombie" "remove_distance" "3000" }
{ "classname" "npc_VZombie" "targetname" "away" "origin" "0 1400 0" "angles" "0 90 0" "ZombieAIType" "1" "npc_perception" "3"
  "model" "models/character/monster/undead/male/undead_Male.mdl" "stattemplate" "Zombie" "remove_distance" "3000" }
)"),
                &scripts);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    game::NpcActions actions(fs);
    game::Zombies zombies(fs);
    std::mt19937 rng(3);
    float t = 0;
    const EntityId far = world.find_by_name("far")[0], away = world.find_by_name("away")[0];
    const auto step = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 0.05f) {
            player.teleport(world, {0, 0, 0}); // (No floor in this map.)
            zombies.update(world, actions, nullptr, player, t, 0.05f, rng, {});
            actions.update(world, t);
            world.advance(0.05);
        }
    };
    step(6.0f); // Out of the ground.
    CHECK(zombies.fighting(far));
    CHECK(zombies.fighting(away));
    // 1400 units off, three times its seek distance: seen by the one that
    // faces the player, which sets off; the one with its back to them stands.
    CHECK(world.perception().zombie_sees_enemy(world, far));
    CHECK_FALSE(world.perception().sees_player(world, far, false));
    CHECK((zombies.doing(far) == game::Zombies::Doing::Chase || zombies.doing(far) == game::Zombies::Doing::Failed));
    CHECK_FALSE(world.perception().zombie_sees_enemy(world, away));
    CHECK(zombies.doing(away) == game::Zombies::Doing::Stand);
}

TEST_CASE("Zombies: struck as it crawls out, it dies; one that ragdolls takes no notice") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "npc_VZombie" "targetname" "crawler" "origin" "200 0 0" "angles" "0 180 0" "ZombieAIType" "5"
  "model" "models/character/monster/undead/male/undead_Male.mdl" "stattemplate" "Zombie" "OnDeath" ",,,0,-1,died()," }
{ "classname" "npc_VZombie" "targetname" "limp" "origin" "-200 0 0" "angles" "0 0 0" "ZombieAIType" "5"
  "should_ragdoll" "1" "model" "models/character/monster/undead/male/undead_Male.mdl" "stattemplate" "Zombie" }
)"),
                &scripts);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    game::NpcActions actions(fs);
    game::Zombies zombies(fs);
    std::mt19937 rng(9);
    float t = 0;
    const auto step = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 0.05f) {
            zombies.update(world, actions, nullptr, player, t, 0.05f, rng, {});
            actions.update(world, t);
            world.advance(0.05);
        }
    };
    const EntityId crawler = world.find_by_name("crawler")[0], limp = world.find_by_name("limp")[0];
    step(0.5f);
    REQUIRE(zombies.doing(crawler) == game::Zombies::Doing::Crawl);
    REQUIRE(zombies.doing(limp) == game::Zombies::Doing::Crawl);
    world.hurt_npc(crawler, 1.0f, 0, player.id());
    world.hurt_npc(limp, 1.0f, 0, player.id());
    step(0.1f);
    // The one that ragdolls crawls on; the other dies, its death played.
    CHECK(zombies.doing(limp) == game::Zombies::Doing::Crawl);
    CHECK(dead(*world.character(crawler)));
    REQUIRE(actions.playing(crawler));
    CHECK(actions.playing(crawler)->sequence == "Death");
    step(3.0f);
    // A corpse in its place, it gone, and OnDeath fired.
    CHECK(world.entity(crawler)->removed());
    CHECK_FALSE(world.find_by_class("prop_base").empty());
    CHECK(std::count_if(scripts.calls.begin(), scripts.calls.end(), [](const auto& c) { return c.statement == "died()"; }) == 1);
}

TEST_CASE("Zombies: a gate zombie goes to its place and bangs the gate; struck, it turns on the player") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    RecordingScriptHost scripts;
    // As the cemetery has them: a zombie_bang_gate place whose OnAnimEvent1
    // takes a point off its gate, and a zombie of type 2 (AttackNearestGate)
    // that hates the player.
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "intersting_place" "targetname" "gate_place" "type" "zombie_bang_gate" "origin" "200 100 0"
  "angles" "0 0 0" "min_bounds" "-16 -16 0" "max_bounds" "16 16 72" "min_time" "600" "max_time" "6000"
  "max_npcs" "50" "match_orientation" "1" "group_id" "19" "enabled" "1" "rating" "5"
  "OnAnimEvent1" ",,,0,-1,bang()," }
{ "classname" "npc_VZombie" "targetname" "banger" "origin" "200 40 0" "angles" "0 90 0" "ZombieAIType" "2"
  "use_interesting" "1" "interesting_place_groups" "19" "player_reaction" "D_HT 0"
  "model" "models/character/monster/undead/male/undead_Male.mdl" "stattemplate" "Zombie" }
)"),
                &scripts);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    game::NpcActions actions(fs);
    game::Zombies zombies(fs);
    game::NpcPlaces places(fs);
    places.reset(nullptr);
    std::mt19937 rng(5);
    const EntityId banger = world.find_by_name("banger")[0];
    float t = 0;
    const auto bangs = [&] {
        return std::count_if(scripts.calls.begin(), scripts.calls.end(), [](const auto& c) { return c.statement == "bang()"; });
    };
    std::set<SoundId> groans;
    const auto step = [&](float seconds, const std::function<bool()>& until = {}) {
        for (const float end = t + seconds; t < end; t += 0.05f) {
            // (No floor in this map: the player kept at the zombie's height.)
            player.teleport(world, {0, 0, world.entity(banger)->position()[2]});
            zombies.update(world, actions, nullptr, player, t, 0.05f, rng, {});
            places.update(world, actions, t, 0.05f, rng, [&](EntityId id) {
                return zombies.driving(id) ? game::NpcOwner::Fighting : game::NpcOwner::Idle;
            });
            actions.update(world, t);
            for (const auto& [sid, sound] : world.sounds()) {
                if (sound.source == banger && sound.path.find("/zombie_") != std::string::npos &&
                    sound.path.find("/float_") != std::string::npos) {
                    groans.insert(sid);
                }
            }
            world.advance(0.05);
            if (until && until()) {
                return;
            }
        }
    };
    // Out of the ground, it is its places' (no fight, though it hates the
    // player and they stand in front of it).
    step(5.0f);
    CHECK_FALSE(zombies.driving(banger));
    CHECK_FALSE(zombies.fighting(banger));
    step(30.0f, [&] { return places.stage(banger) == game::NpcPlaces::Stage::Stay; });
    CHECK(places.stage(banger) == game::NpcPlaces::Stage::Stay);
    // There it idles, and now and then (five picks in a hundred) bangs the
    // gate: the bang's animation event 1003, option 1, fires OnAnimEvent1.
    step(600.0f, [&] { return bangs() > 0; });
    CHECK(bangs() > 0);
    REQUIRE(actions.playing(banger));
    CHECK(actions.playing(banger)->sequence == "BangGate");
    // Within 250 units of the player it groans now and then: a groan five
    // seconds at the soonest after the last.
    groans.clear();
    step(60.0f);
    CHECK(groans.size() >= 2);
    CHECK(groans.size() <= 13);
    // Struck by the player it leaves the gate for them.
    world.hurt_npc(banger, 1.0f, 0, player.id());
    step(0.1f);
    CHECK(zombies.doing(banger) == game::Zombies::Doing::Flinch);
    step(4.0f);
    CHECK(zombies.fighting(banger));
    CHECK(zombies.driving(banger));
    CHECK(places.stage(banger) == game::NpcPlaces::Stage::None);
}

TEST_CASE("Zombies integration: the cemetery's gate zombies pick the gates, not the place beyond one that stands") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("hw_cemetery_1");
    World& world = session.world();
    REQUIRE(world.player());
    world.advance(0.1);
    world.player()->teleport(world, {2300, -2560, -357});
    for (const char* makers : {"zombie_gate_1", "zombie_gate_2", "zombie_gate_3", "zombie_gate_4"}) {
        for (const EntityId id : world.find_by_name(makers)) {
            world.fire_input(id, "Enable", "", kNoEntity, kNoEntity);
        }
    }
    world.advance(12.0);
    const auto graph = game::NavGraph::load(fs, "hw_cemetery_1");
    REQUIRE(graph);
    const auto picks = [&](unsigned seed) {
        game::NpcActions actions(fs);
        game::NpcPlaces places(fs);
        places.reset(&*graph);
        std::mt19937 rng(seed);
        std::map<std::string, int> to;
        for (float t = 1; t < 1.5f; t += 0.1f) {
            places.update(world, actions, t, 0.1f, rng, [](EntityId) { return game::NpcOwner::Idle; });
            for (const std::string& line : places.take_log()) {
                for (const char* name : {"gate_north (", "gate_south (", "zom_escape ("}) {
                    to[name] += line.find("goes to") != std::string::npos && line.find(name) != std::string::npos;
                }
            }
        }
        return to;
    };
    for (unsigned seed = 1; seed <= 4; ++seed) {
        auto to = picks(seed);
        CHECK(to["gate_north ("] >= 2);
        CHECK(to["gate_south ("] >= 2);
        CHECK(to["zom_escape ("] == 0);
    }
    // The gate gone, they go through.
    for (const char* gate : {"gate_north", "gate_north_block"}) {
        for (const EntityId id : world.find_by_name(gate)) {
            world.fire_input(id, "Kill", "", kNoEntity, kNoEntity);
        }
    }
    world.advance(0.1);
    int through = 0;
    for (unsigned seed = 1; seed <= 4; ++seed) {
        through += picks(seed)["zom_escape ("];
    }
    CHECK(through >= 2);
}

TEST_CASE("The damage fade: red on any hit, held 0.3 s and gone over 0.1 s; grey under Fortitude") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    World world(map_from(R"({ "classname" "worldspawn" } { "classname" "info_player_start" "origin" "0 0 0" })"));
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    CHECK(world.screen_fade_view().alpha == 0.0f);
    player.hurt(world, 1.0f, damage_bits::ClawBite);
    World::FadeView v = world.screen_fade_view();
    CHECK(v.alpha == doctest::Approx(120.0f / 255.0f));
    CHECK(v.color[0] == doctest::Approx(1.0f));
    CHECK(v.color[1] == doctest::Approx(120.0f / 255.0f));
    CHECK(v.modulate);
    world.advance(0.25);
    CHECK(world.screen_fade_view().alpha == doctest::Approx(120.0f / 255.0f)); // Held.
    world.advance(0.1);
    CHECK(world.screen_fade_view().alpha == doctest::Approx(60.0f / 255.0f).epsilon(0.1)); // Half gone.
    world.advance(0.1);
    CHECK(world.screen_fade_view().alpha == 0.0f);
    // Nothing for no damage.
    player.hurt(world, 0.0f, 0);
    CHECK(world.screen_fade_view().alpha == 0.0f);
    // Under Fortitude: grey, not added, gone over 0.2 s.
    player.character()->set("Active_Fortitude", 1);
    player.hurt(world, 1.0f, 0);
    v = world.screen_fade_view();
    CHECK(v.alpha == doctest::Approx(60.0f / 255.0f));
    CHECK(v.color[0] == doctest::Approx(180.0f / 255.0f));
    CHECK_FALSE(v.modulate);
}

TEST_CASE("Animation event 1003: an NPC's scripted_sequence's OnScriptEvent before its interesting place's OnAnimEvent") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    RecordingScriptHost scripts;
    // BangGate carries event 1003 with option 1 at 0.62 of its 2 s.
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "scripted_sequence" "targetname" "seq" "origin" "200 0 0"
  "OnScriptEvent01" ",,,0,-1,script_one()," "OnScriptEvent02" ",,,0,-1,script_two()," }
{ "classname" "npc_VZombie" "targetname" "actor" "origin" "200 0 0" "angles" "0 180 0" "ZombieAIType" "5"
  "model" "models/character/monster/undead/male/undead_Male.mdl" "stattemplate" "Zombie" }
)"),
                &scripts);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    game::NpcActions actions(fs);
    game::NpcPlaces places(fs);
    places.reset(nullptr);
    std::mt19937 rng(1);
    auto* actor = dynamic_cast<Npc*>(world.entity(world.find_by_name("actor")[0]));
    REQUIRE(actor);
    actor->set_script(world.find_by_name("seq")[0], ScriptState::Playing);
    REQUIRE(actions.play(world, actor->id(), {"BangGate"}, 0.0f, std::nullopt, false));
    for (float t = 0.0f; t < 2.1f; t += 0.05f) {
        actions.update(world, t);
        places.update(world, actions, t, 0.05f, rng, [](EntityId) { return game::NpcOwner::Scripted; });
        world.advance(0.05);
    }
    const auto count = [&](std::string_view s) {
        return std::count_if(scripts.calls.begin(), scripts.calls.end(), [&](const auto& c) { return c.statement == s; });
    };
    CHECK(count("script_one()") == 1);
    CHECK(count("script_two()") == 0);
}

TEST_CASE("Zombies: taken by a script before it crawls out, unseen until unhidden, and crawls out when let go") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "npc_VZombie" "targetname" "z" "origin" "200 0 0" "angles" "0 180 0" "ZombieAIType" "5"
  "model" "models/character/monster/undead/male/undead_Male.mdl" "stattemplate" "Zombie" }
)"));
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    game::NpcActions actions(fs);
    game::Zombies zombies(fs);
    std::mt19937 rng(2);
    const EntityId z = world.find_by_name("z")[0];
    bool scripted = true;
    float t = 0;
    const auto step = [&](float seconds) {
        for (const float end = t + seconds; t < end; t += 0.05f) {
            zombies.update(world, actions, nullptr, player, t, 0.05f, rng, [&](EntityId) { return scripted; });
            actions.update(world, t);
            world.advance(0.05);
        }
    };
    step(1.0f);
    CHECK(zombies.buried(z)); // Not shown: NPCInit hid it, and no crawl has begun.
    CHECK(zombies.doing(z) == game::Zombies::Doing::None);
    world.queue_input("z", "ScriptUnhide", "", 0, kNoEntity, kNoEntity);
    step(0.1f);
    CHECK_FALSE(zombies.buried(z)); // Unhide shows it, out of the ground or not.
    scripted = false;
    step(0.1f);
    CHECK(zombies.doing(z) == game::Zombies::Doing::Crawl); // Let go, it still crawls out.
}

TEST_CASE("Impact effects: a zombie's blow on the player's flesh is Impact_Flesh_Emitter, by the table") {
    CHECK(formats::ParticleImpactTable::material_code("flesh") == 'F');
    CHECK(formats::ParticleImpactTable::material_code("special_dmg_soak") == 'Q');
    CHECK(formats::ParticleImpactTable::material_code("nonsense") == 0);
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
)"));
    world.set_files(&fs);
    world.set_rules(&rules);
    // Every clan's body is flesh (the engine's hull hit takes the model's $surfaceprop).
    for (const char* clan : {"Brujah", "Gangrel", "Malkavian", "Nosferatu", "Toreador", "Tremere", "Ventrue"}) {
        const Character c = Character::from_template(rules, std::string("Player_") + clan, 1);
        const std::string body = game::player_body_model(rules, c);
        const auto data = fs.read(body);
        REQUIRE_MESSAGE(data, body);
        const formats::MdlFile mdl = formats::parse_mdl(*data);
        CHECK_MESSAGE(formats::iequals(mdl.surface_prop, "flesh"), body << ": " << mdl.surface_prop);
    }
    // Zombie fists are not in the table: the flesh row's default. The
    // player's own fists and the claws have their own.
    CHECK(impact_particle(world, "flesh", "item_w_zombie_fists") == "Impact_Flesh_Emitter");
    CHECK(impact_particle(world, "flesh", "item_w_fists") == "ImpactFX_Melee_Generic");
    CHECK(impact_particle(world, "flesh", "item_w_claws") == "ImpactClaws_flesh_Emitter");
    CHECK(impact_particle(world, "metal", "item_w_zombie_fists") == "Impact_Metal_Emitter");
    CHECK(impact_particle(world, "concrete", "item_w_mac_10") == "ImpactMac10_Concrete_Emitter");
    // A hit soaked to nothing: flesh shows flesh_soak, or Blood Shield's or
    // Fortitude's soak on a victim with them up (DecalTrace, 0x100a6c50);
    // gargoyle its soak; the rest as they are. A hit that lands keeps flesh.
    Character victim = Character::from_template(rules, "Player_Brujah", 1);
    CHECK(impact_material('F', ImpactOutcome::Crit, &victim) == 'F');
    CHECK(impact_material('F', ImpactOutcome::Norm, &victim) == 'F');
    CHECK(impact_material('F', ImpactOutcome::Soak, &victim) == 'K');
    CHECK(impact_material('C', ImpactOutcome::Soak, &victim) == 'C');
    CHECK(impact_material('A', ImpactOutcome::Soak, nullptr) == 'B');
    CHECK(impact_particle(world, 'K', "item_w_glock_17c") == "Impact_Soak_Emitter");
    victim.set("HealthBuffer", 5);
    CHECK(impact_blood_shield(victim));
    CHECK(impact_material('F', ImpactOutcome::Soak, &victim) == 'Z');
    CHECK(impact_particle(world, 'Z', "item_w_glock_17c") == "Impact_Bloodshield_Soak_Emitter");
    victim.set("Active_Fortitude", 1);
    CHECK(impact_material('F', ImpactOutcome::Soak, &victim) == 'R');
    CHECK(impact_particle(world, 'R', "item_w_glock_17c") == "Impact_Fortitude_Soak_Emitter");
    // A letter with no row: nothing.
    CHECK(impact_particle(world, 'T', "item_w_glock_17c").empty());
    // A bullet's hole by the surface's own letter; and the decals exist.
    std::mt19937 rng(7);
    CHECK(bullet_decal('M', false, rng).starts_with("decals/hits/metal/shot"));
    CHECK(bullet_decal('W', false, rng).starts_with("decals/hits/wood/shot"));
    CHECK(bullet_decal('Y', false, rng).starts_with("decals/hits/glass/shot"));
    CHECK(bullet_decal('F', true, rng).starts_with("decals/hits/flesh/soak"));
    CHECK(bullet_decal('T', false, rng).starts_with("decals/hits/concrete/shot"));
    // A breakable's glass: its break marks; unbreakable glass a decal that
    // does not ship; the rest their surface's.
    for (int i = 0; i < 10; ++i) {
        const std::string mark = breakable_decal(0, rng);
        CHECK_MESSAGE(fs.exists("materials/" + mark + ".vmt"), mark);
    }
    CHECK(breakable_decal(7, rng) == "decals/bproof1");
    CHECK_FALSE(fs.exists("materials/decals/bproof1.vmt"));
    CHECK(breakable_decal(1, rng).empty());
    for (int i = 0; i < 20; ++i) {
        const std::string decal = bullet_decal('C', false, rng);
        CHECK_MESSAGE(fs.exists("materials/" + decal + ".vmt"), decal);
        const std::string stain = blood_stain(rng);
        CHECK_MESSAGE(fs.exists("materials/" + stain + ".vmt"), stain);
        CHECK(std::ranges::count(blood_stains(), stain) == 1); // Those read with the map.
    }
    // TraceBleed: clubs, blades and bullets bleed, fists and burns do not;
    // 1, 2 or 4 stains by the amount.
    CHECK(trace_bleed(damage_bits::Club, 3).stains == 1);
    CHECK(trace_bleed(damage_bits::Bullet, 12).stains == 2);
    CHECK(trace_bleed(damage_bits::Bullet, 12).noise == doctest::Approx(0.2f));
    CHECK(trace_bleed(damage_bits::Bullet, 30).stains == 4);
    CHECK(trace_bleed(damage_bits::Burn, 30).stains == 0);
    CHECK(trace_bleed(damage_bits::SuperClawBite, 30).stains == 0);
}
