#include "openbl/anim/animation.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/game/choreo_scenes.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_places.hpp"
#include "openbl/game/scripted_sequences.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/env_particle.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/scene.hpp"
#include "openbl/sim/scripted.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace openbl;

namespace {

using State = sim::ScriptState;

// A world of the map text, with its scripts and NPCs by name, and the
// inputs its outputs sent counted by the name they were sent to.
struct Stage {
    formats::BspFile bsp;
    std::unique_ptr<sim::World> world;
    std::map<std::string, int, std::less<>> sent;

    explicit Stage(std::string_view map) {
        bsp.entity_pairs = formats::parse_bsp_entity_pairs(map);
        world = std::make_unique<sim::World>(bsp);
        world->set_trace([this](const sim::TraceEntry& t) {
            if (!t.script) {
                ++sent[std::string(t.target) + "." + std::string(t.input)];
            }
        });
        world->start();
    }
    sim::EntityId id(std::string_view name) const { return world->find_by_name(name).front(); }
    sim::ScriptedSequence& script(std::string_view name, std::size_t nth = 0) const {
        return dynamic_cast<sim::ScriptedSequence&>(*world->entity(world->find_by_name(name)[nth]));
    }
    sim::Npc& npc(std::string_view name) const { return dynamic_cast<sim::Npc&>(*world->entity(id(name))); }
    bool send(std::string_view name, std::string_view input) {
        bool handled = false;
        for (const sim::EntityId e : world->find_by_name(name)) {
            handled = world->fire_input(e, input, "", sim::kNoEntity, sim::kNoEntity) || handled;
        }
        return handled;
    }
    void to(double time) { world->advance(time - world->time()); }
};

} // namespace

TEST_CASE("Scripted sequences: scripts of one name start together") {
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "npc_VHumanCombatant" "targetname" "a" "origin" "0 0 0" }
{ "classname" "npc_VHumanCombatant" "targetname" "b" "origin" "100 0 0" }
{ "classname" "scripted_sequence" "targetname" "grp" "m_iszEntity" "a" "m_fMoveTo" "1" "origin" "50 0 0" "spawnflags" "4" }
{ "classname" "scripted_sequence" "targetname" "grp" "m_iszEntity" "b" "m_fMoveTo" "2" "origin" "150 0 0" "spawnflags" "4" }
)MAP");
    CHECK(s.npc("a").script_state() == State::None);
    CHECK(s.send("grp", "BeginSequence"));
    CHECK(s.npc("a").script_state() == State::WalkToMark);
    CHECK(s.npc("b").script_state() == State::RunToMark);
    CHECK(s.npc("a").script() == s.world->find_by_name("grp")[0]);
    CHECK(s.script("grp", 0).npc() == s.id("a"));
    s.to(1.0);
    s.script("grp", 0).arrived(*s.world);
    CHECK(s.npc("a").script_state() == State::Wait);
    CHECK_FALSE(s.script("grp", 0).ready(*s.world)); // The other is on its way still.
    s.to(2.0);
    s.script("grp", 1).arrived(*s.world);
    s.to(2.04);
    CHECK_FALSE(s.script("grp", 0).ready(*s.world));
    CHECK_FALSE(s.script("grp", 1).ready(*s.world));
    s.to(2.05);
    CHECK(s.script("grp", 0).ready(*s.world));
    CHECK(s.script("grp", 1).ready(*s.world));
    // The inputs are the class's own.
    CHECK(s.send("grp", "MoveToPosition"));
    CHECK(s.send("grp", "CancelSequence"));
    CHECK(s.npc("a").script_state() == State::None);
    CHECK(s.npc("b").script() == sim::kNoEntity);
    CHECK(s.world->stats().unhandled_inputs.empty());
}

TEST_CASE("Scripted sequences: started on spawn, held until begun; placed; found by class and radius") {
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "npc_VHumanCombatant" "targetname" "sitter" "origin" "0 0 0" }
{ "classname" "npc_VHumanCombatant" "targetname" "walker" "origin" "500 0 0" }
{ "classname" "npc_VPedestrian" "origin" "900 0 0" }
{ "classname" "npc_VPedestrian" "targetname" "near" "origin" "1000 0 0" }
{ "classname" "scripted_sequence" "targetname" "sit" "m_iszEntity" "sitter" "m_fMoveTo" "4" "origin" "10 20 30" "angles" "0 90 0" "spawnflags" "16" "m_iszIdle" "sit_idle" "m_iszPlay" "sit_up" }
{ "classname" "scripted_sequence" "m_iszEntity" "walker" "m_fMoveTo" "0" "m_iszPlay" "wave" }
{ "classname" "scripted_sequence" "targetname" "any" "m_iszEntity" "npc_VPedestrian" "m_flRadius" "64" "origin" "1010 0 0" "m_fMoveTo" "5" }
{ "classname" "scripted_sequence" "targetname" "far" "m_iszEntity" "sitter" "m_flRadius" "64" "origin" "1010 0 0" }
)MAP");
    sim::ScriptedSequence& sit = s.script("sit");
    CHECK(s.npc("sitter").script_state() == State::None);
    s.to(0.99);
    CHECK(sit.npc() == sim::kNoEntity);
    s.to(1.0);
    // Taken a second in, and put on the mark as it faces.
    CHECK(sit.npc() == s.id("sitter"));
    CHECK(s.npc("sitter").script_state() == State::Wait);
    CHECK(s.npc("sitter").position()[0] == doctest::Approx(10.0f));
    CHECK(s.npc("sitter").position()[2] == doctest::Approx(30.0f));
    CHECK(s.npc("sitter").yaw() == doctest::Approx(90.0f));
    CHECK(sit.pre_idle() == "sit_idle");
    CHECK(sit.action() == "sit_up");
    s.to(100.0);
    CHECK_FALSE(sit.ready(*s.world)); // Named: held in its pre-idle.
    CHECK(s.send("sit", "BeginSequence"));
    CHECK_FALSE(sit.ready(*s.world));
    s.to(100.05);
    CHECK(sit.ready(*s.world));
    // The unnamed one starts by itself, and is ready at once.
    const sim::EntityId unnamed = s.npc("walker").script();
    REQUIRE(unnamed != sim::kNoEntity);
    auto& wave = dynamic_cast<sim::ScriptedSequence&>(*s.world->entity(unnamed));
    CHECK(s.npc("walker").script_state() == State::Wait);
    CHECK(wave.ready(*s.world));
    // By classname, within the radius of the mark: the nearer pedestrian.
    CHECK(s.send("any", "BeginSequence"));
    CHECK(s.script("any").npc() == s.id("near"));
    CHECK(s.npc("near").script_state() == State::FaceMark);
    s.script("any").arrived(*s.world);
    CHECK(s.npc("near").script_state() == State::Wait);
    // Nobody of that name within the radius: it looks again every second.
    CHECK(s.send("far", "BeginSequence"));
    CHECK(s.script("far").npc() == sim::kNoEntity);
    REQUIRE(s.script("far").next_think());
    CHECK(*s.script("far").next_think() == doctest::Approx(101.05));
}

TEST_CASE("Scripted sequences: the action, its outputs, the post-idle, removal") {
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "npc_VHumanCombatant" "targetname" "bob" "origin" "0 0 0" }
{ "classname" "scripted_sequence" "targetname" "once" "m_iszEntity" "bob" "m_iszPlay" "wave" "OnBeginSequence" "began,Trigger,,0,-1" "OnEndSequence" "ended,Trigger,,0,-1" }
{ "classname" "scripted_sequence" "targetname" "again" "m_iszEntity" "bob" "m_iszPlay" "wave" "m_iszPostIdle" "rest" "spawnflags" "260" "OnEndSequence" "ended2,Trigger,,0,-1" }
{ "classname" "scripted_sequence" "targetname" "killed" "m_iszEntity" "bob" "m_iszPlay" "wave" "OnEndSequence" "ended3,Trigger,,0,-1" }
)MAP");
    sim::ScriptedSequence& once = s.script("once");
    const sim::EntityId once_id = s.id("once");
    s.send("once", "BeginSequence");
    CHECK(s.npc("bob").script_state() == State::Wait);
    s.to(0.05);
    REQUIRE(once.ready(*s.world));
    once.begin_action(*s.world);
    CHECK(s.npc("bob").script_state() == State::Playing);
    s.to(1.0);
    CHECK(s.sent["began.Trigger"] == 1);
    CHECK(s.sent["ended.Trigger"] == 0);
    // No post-idle: the NPC is let go, and the script removed 0.1 s on.
    CHECK_FALSE(once.action_done(*s.world));
    CHECK(s.npc("bob").script() == sim::kNoEntity);
    CHECK(once.npc() == sim::kNoEntity);
    s.to(1.09);
    CHECK(s.sent["ended.Trigger"] == 1);
    CHECK_FALSE(s.world->entity(once_id)->removed());
    s.to(1.1);
    CHECK(s.world->entity(once_id)->removed());

    // Repeatable, with a post-idle that loops: it stays, the NPC in it,
    // until something else waits for the NPC.
    sim::ScriptedSequence& again = s.script("again");
    s.send("again", "BeginSequence");
    s.to(1.2);
    again.begin_action(*s.world);
    CHECK(again.action_done(*s.world));
    CHECK(s.npc("bob").script_state() == State::PostIdle);
    CHECK(again.has(sim::script_flags::LoopPostIdle));
    CHECK_FALSE(again.next_queued());
    // Begun again in its post-idle: it waits its own turn, and starts over.
    s.send("again", "BeginSequence");
    CHECK(again.next_queued());
    const std::uint32_t epoch = s.npc("bob").script_epoch();
    again.post_idle_done(*s.world);
    CHECK(again.npc() == s.id("bob"));
    CHECK(s.npc("bob").script_state() == State::Wait);
    CHECK(s.npc("bob").script_epoch() != epoch);
    CHECK_FALSE(again.next_queued());
    s.to(2.0);
    CHECK_FALSE(s.world->entity(s.id("again"))->removed());

    // Killed in the middle: the NPC is let go, and nothing more is fired.
    s.send("again", "CancelSequence");
    s.send("killed", "BeginSequence");
    s.to(2.1);
    s.script("killed").begin_action(*s.world);
    const sim::EntityId killed = s.id("killed");
    CHECK(s.world->fire_input(killed, "Kill", "", sim::kNoEntity, sim::kNoEntity));
    CHECK(s.world->entity(killed)->removed());
    CHECK(s.npc("bob").script() == sim::kNoEntity);
    s.to(3.0);
    CHECK(s.sent["ended3.Trigger"] == 0);
    CHECK(s.sent["ended2.Trigger"] == 1);
}

TEST_CASE("Scripted sequences: an NPC in a script is waited for; the map's chains; priority") {
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "npc_VHumanCombatant" "targetname" "bob" "origin" "0 0 0" }
{ "classname" "npc_VHumanCombatant" "targetname" "amy" "origin" "0 100 0" }
{ "classname" "scripted_sequence" "targetname" "A" "m_iszEntity" "bob" "m_iszPlay" "wave" "m_iszPostIdle" "rest" "spawnflags" "260" }
{ "classname" "scripted_sequence" "targetname" "B" "m_iszEntity" "bob" "m_iszPlay" "bow" "spawnflags" "4" }
{ "classname" "scripted_sequence" "targetname" "P" "m_iszEntity" "bob" "m_iszPlay" "bow" "spawnflags" "516" }
{ "classname" "scripted_sequence" "targetname" "C" "m_iszEntity" "bob" "m_iszPlay" "bow" "spawnflags" "4" }
{ "classname" "scripted_sequence" "targetname" "leg1" "m_iszEntity" "amy" "m_fMoveTo" "1" "origin" "50 100 0" "m_iszNextScript" "leg2" }
{ "classname" "scripted_sequence" "targetname" "leg2" "m_iszEntity" "amy" "m_fMoveTo" "1" "origin" "90 100 0" }
{ "classname" "scripted_sequence" "targetname" "X" "m_iszEntity" "amy" "m_iszPlay" "bow" "spawnflags" "4" }
{ "classname" "aiscripted_sequence" "targetname" "ai" "m_iszEntity" "amy" "m_iszPlay" "bow" "spawnflags" "4" }
)MAP");
    sim::ScriptedSequence &a = s.script("A"), &b = s.script("B"), &p = s.script("P"), &c = s.script("C");
    s.send("A", "BeginSequence");
    s.to(0.1);
    a.begin_action(*s.world);
    CHECK(a.action_done(*s.world)); // Its post-idle, looping.
    // B waits behind A: bob stays A's until its post-idle is cut short.
    s.send("B", "BeginSequence");
    CHECK(a.next_queued());
    CHECK(b.npc() == sim::kNoEntity);
    CHECK(s.npc("bob").script() == s.id("A"));
    CHECK_FALSE(b.next_think()); // It has found its NPC.
    // C puts B out of the queue; P, with priority, puts C out and stays.
    s.send("C", "BeginSequence");
    s.send("P", "BeginSequence");
    s.send("B", "BeginSequence");
    REQUIRE(b.next_think()); // Not taken: it looks again every second.
    int looks = 0;
    for (double t = 0.2; t < 3.65; t += 0.1) {
        const double before = *b.next_think();
        s.to(t);
        looks += *b.next_think() != before;
    }
    CHECK(looks == 3);
    a.post_idle_done(*s.world);
    CHECK(s.npc("bob").script() == s.id("P"));
    CHECK(p.npc() == s.id("bob"));
    CHECK(a.npc() == sim::kNoEntity);
    CHECK_FALSE(a.next_queued());
    CHECK(c.npc() == sim::kNoEntity);

    // A chain the map made: nothing else is let in, and it hands amy on
    // without a post-idle.
    sim::ScriptedSequence &leg1 = s.script("leg1"), &leg2 = s.script("leg2");
    CHECK(leg1.next_queued());
    s.send("leg1", "BeginSequence");
    CHECK(s.npc("amy").script_state() == State::WalkToMark);
    s.send("X", "BeginSequence");
    CHECK(s.script("X").npc() == sim::kNoEntity);
    CHECK(s.script("X").next_think());
    s.send("X", "CancelSequence");
    // Nor does an aiscripted_sequence wait its turn.
    s.send("ai", "BeginSequence");
    CHECK(s.script("ai").npc() == sim::kNoEntity);
    CHECK(s.npc("amy").script() == s.id("leg1"));
    leg1.arrived(*s.world);
    s.to(s.world->time() + 0.05);
    REQUIRE(leg1.ready(*s.world));
    leg1.begin_action(*s.world);
    CHECK_FALSE(leg1.action_done(*s.world));
    CHECK(s.npc("amy").script() == s.id("leg2"));
    CHECK(s.npc("amy").script_state() == State::WalkToMark);
    leg2.arrived(*s.world);
    CHECK_FALSE(leg2.ready(*s.world));
    s.to(s.world->time() + 0.05);
    CHECK(leg2.ready(*s.world)); // Never begun itself: its time is its arrival.
}

TEST_CASE("Scripted sequences: a teleport of the player held by the puppet takes both, but not from under a script") {
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 -200 0" }
{ "classname" "point_teleport" "targetname" "away" "target" "!player" "origin" "300 400 0" "angles" "0 90 0" }
{ "classname" "scripted_sequence" "targetname" "walk" "m_iszEntity" "!playercontroller" "m_fMoveTo" "1" "origin" "50 100 0" "m_iszPlay" "wave" }
)MAP");
    sim::Player& player = s.world->spawn_player();
    const sim::EntityId puppet = s.world->create_player_controller();
    s.send("away", "Teleport");
    s.to(0.5);
    CHECK(player.feet()[0] == doctest::Approx(300));
    CHECK(player.feet()[1] == doctest::Approx(400));
    CHECK(player.facing() == doctest::Approx(90));
    s.world->remove_player_controller();
    s.to(1.0);
    CHECK(player.feet()[0] == doctest::Approx(300));
    // On its way to a script's mark it stays the script's.
    CHECK(s.world->entity(puppet)->removed());
    REQUIRE(player.teleport(*s.world, {0, -200, 0}));
    s.world->create_player_controller();
    s.send("walk", "BeginSequence");
    REQUIRE(s.npc("playercontroller").script() == s.id("walk"));
    s.send("away", "Teleport");
    s.to(1.5);
    CHECK(player.feet()[0] == doctest::Approx(0));
    CHECK(player.feet()[1] == doctest::Approx(-200));
}

TEST_CASE("Scripted sequences: a script that only turns its NPC takes one who talks") {
    // Mitnick's line turns him to the player by one (hw_warrens_5), Imalia's too.
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 -200 0" }
{ "classname" "npc_VHumanCombatant" "targetname" "bob" "origin" "0 0 0" }
{ "classname" "scripted_sequence" "targetname" "walk" "m_iszEntity" "bob" "m_fMoveTo" "1" "origin" "50 100 0" "spawnflags" "4" }
{ "classname" "scripted_sequence" "targetname" "play" "m_iszEntity" "bob" "m_fMoveTo" "5" "m_iszPlay" "wave" "spawnflags" "4" }
{ "classname" "scripted_sequence" "targetname" "turn" "m_iszEntity" "bob" "m_fMoveTo" "5" "angles" "0 95 0" "spawnflags" "4" }
)MAP");
    s.world->set_npc_busy([](sim::EntityId, bool only_turns) { return !only_turns; });
    s.send("walk", "BeginSequence");
    CHECK(s.script("walk").npc() == sim::kNoEntity);
    s.send("walk", "CancelSequence");
    s.send("play", "BeginSequence");
    CHECK(s.script("play").npc() == sim::kNoEntity);
    s.send("play", "CancelSequence");
    s.send("turn", "BeginSequence");
    CHECK(s.script("turn").npc() == s.id("bob"));
}

TEST_CASE("Scripted sequences: the busy, the player's puppet, and saves") {
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 -200 0" }
{ "classname" "npc_VHumanCombatant" "targetname" "bob" "origin" "0 0 0" }
{ "classname" "npc_VHumanCombatant" "targetname" "amy" "origin" "0 100 0" }
{ "classname" "scripted_sequence" "targetname" "A" "m_iszEntity" "bob" "m_iszPlay" "wave" "spawnflags" "4" }
{ "classname" "scripted_sequence" "targetname" "O" "m_iszEntity" "amy" "m_iszPlay" "wave" "spawnflags" "68" }
{ "classname" "scripted_sequence" "targetname" "N" "m_iszEntity" "amy" "m_fMoveTo" "1" "origin" "50 100 0" "m_iszPlay" "wave" "spawnflags" "36" }
{ "classname" "scripted_sequence" "targetname" "puppet" "m_iszEntity" "!playercontroller" "m_iszPlay" "wave" "OnBeginSequence" "began,Trigger,,0,-1" }
)MAP");
    sim::ScriptedSequence &a = s.script("A"), &o = s.script("O"), &n = s.script("N");
    // The busy are not taken, unless the script overrides.
    bool busy = true;
    s.world->set_npc_busy([&](sim::EntityId, bool) { return busy; });
    s.send("A", "BeginSequence");
    CHECK(a.npc() == sim::kNoEntity);
    s.send("O", "BeginSequence");
    CHECK(o.npc() == s.id("amy"));
    CHECK(o.interruptible());
    CHECK_FALSE(s.npc("amy").oblivious());
    s.send("O", "CancelSequence");
    busy = false;
    s.to(1.0); // A looks again.
    CHECK(a.npc() == s.id("bob"));
    s.send("A", "CancelSequence");
    // A script for the player's controller NPC finds nobody while there is
    // none, and looks again each second (tests/test_camera_track.cpp has
    // it taken).
    CHECK(s.send("puppet", "BeginSequence"));
    CHECK(s.script("puppet").npc() == sim::kNoEntity);
    CHECK(s.script("puppet").next_think());
    CHECK(s.world->stats().unhandled_inputs.empty());
    s.to(3.0);
    CHECK(s.script("puppet").npc() == sim::kNoEntity);
    CHECK(s.sent["began.Trigger"] == 0);

    // Saved on its way to the mark, and loaded. It cannot be interrupted:
    // its NPC is oblivious from the take (on the way too) until let go.
    s.send("N", "BeginSequence");
    CHECK_FALSE(n.interruptible());
    REQUIRE(s.npc("amy").script_state() == State::WalkToMark);
    CHECK(s.npc("amy").oblivious());
    formats::KvNode script_saved, npc_saved;
    n.save_state(script_saved);
    s.npc("amy").save_state(npc_saved);
    s.send("N", "CancelSequence");
    CHECK(s.npc("amy").script() == sim::kNoEntity);
    CHECK_FALSE(s.npc("amy").oblivious());
    n.load_state(*s.world, script_saved);
    s.npc("amy").load_state(*s.world, npc_saved);
    CHECK_FALSE(s.npc("amy").oblivious()); // Not kept: the script holds it again
    n.loaded(*s.world);                    // once all is loaded.
    CHECK(s.npc("amy").oblivious());
    CHECK(n.npc() == s.id("amy"));
    CHECK(s.npc("amy").script() == s.id("N"));
    CHECK(s.npc("amy").script_state() == State::WalkToMark);
    n.arrived(*s.world); // The one on its way, counted still.
    CHECK_FALSE(n.ready(*s.world));
    s.to(s.world->time() + 0.05);
    CHECK(n.ready(*s.world));
}

TEST_CASE("Scripted sequences integration: Doris runs to her corner and cowers") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sm_diner_1");
    sim::World& world = session.world();
    const sim::EntityId doris = world.find_by_name("Doris").front();
    const sim::EntityId cower = world.find_by_name("doris_cower").front();
    auto& script = dynamic_cast<sim::ScriptedSequence&>(*world.entity(cower));
    game::NpcActions actions(fs);
    const auto graph = game::NavGraph::load(fs, "sm_diner_1");
    game::ScriptedSequences scripted;
    scripted.reset(graph ? &*graph : nullptr);
    int plays = 0;
    const auto run = [&](double seconds) {
        for (const double end = world.time() + seconds; world.time() < end - 1e-6;) {
            session.advance(0.05);
            const float t = static_cast<float>(world.time());
            scripted.update(world, actions, t, 0.05f);
            actions.update(world, t);
            for (const std::string& line : scripted.take_log()) {
                plays += line.find("plays ACT_COWER") != std::string::npos;
            }
        }
    };
    run(0.5);
    CHECK_FALSE(scripted.possessed(doris));
    const formats::Vec3 mark = script.position();
    const formats::Vec3 from = world.entity(doris)->position();
    CHECK(std::hypot(mark[0] - from[0], mark[1] - from[1]) > 40.0f);
    world.fire_input(cower, "BeginSequence", "", sim::kNoEntity, sim::kNoEntity);
    run(0.2);
    CHECK(scripted.possessed(doris));
    CHECK(scripted.waypoint(doris));
    REQUIRE(actions.playing(doris));
    CHECK(actions.playing(doris)->activity == "ACT_RUN");
    run(2.0);
    // On the mark, facing as it faces, cowering.
    const formats::Vec3 at = world.entity(doris)->position();
    CHECK(std::hypot(mark[0] - at[0], mark[1] - at[1]) < 2.6f);
    CHECK(std::abs(std::remainder(world.entity(doris)->yaw() - script.yaw(), 360.0f)) < 1.0f);
    CHECK(plays >= 1);
    REQUIRE(actions.playing(doris));
    CHECK(actions.playing(doris)->activity == "ACT_COWER");
    // Its next script is itself: she cowers again and again, the script never removed.
    run(8.0);
    CHECK(plays >= 3);
    CHECK(scripted.possessed(doris));
    CHECK_FALSE(world.entity(cower)->removed());
    // Something stronger takes her: the script lets go.
    scripted.update(world, actions, static_cast<float>(world.time()), 0.05f, [&](sim::EntityId id) { return id == doris; });
    CHECK_FALSE(scripted.possessed(doris));
    CHECK(dynamic_cast<sim::Npc&>(*world.entity(doris)).script() == sim::kNoEntity);
    // Dead, she is let go, and not taken again.
    world.fire_input(cower, "BeginSequence", "", sim::kNoEntity, sim::kNoEntity);
    CHECK(script.npc() == doris);
    world.hurt_npc(doris, 1.0e6f, 0, sim::kNoEntity);
    run(0.1);
    CHECK(script.npc() == sim::kNoEntity);
    world.fire_input(cower, "BeginSequence", "", sim::kNoEntity, sim::kNoEntity);
    CHECK(script.npc() == sim::kNoEntity);
    CHECK(script.next_think()); // It looks again every second.
}

TEST_CASE("Scripted sequences integration: Ventrue Tower's SWAT come down their ropes to the floor") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("la_ventruetower_1b");
    sim::World& world = session.world();
    game::NpcActions actions(fs);
    const auto graph = game::NavGraph::load(fs, "la_ventruetower_1b");
    game::ScriptedSequences scripted;
    scripted.reset(graph ? &*graph : nullptr);
    world.fire_input(world.find_by_name("trigger_ceiling_droppers").front(), "Trigger", "", sim::kNoEntity,
                     sim::kNoEntity);
    std::vector<std::string> log;
    float top = -1e9f, last = 0, last_seen = 0;
    bool down = false;
    for (int i = 0; i < 300 && !down; ++i) {
        session.advance(0.05);
        const float t = static_cast<float>(world.time());
        scripted.update(world, actions, t, 0.05f);
        actions.update(world, t);
        for (std::string& line : scripted.take_log()) {
            log.push_back(std::move(line));
        }
        const auto thug = world.find_by_name("floor_3_thug_4");
        if (thug.empty()) {
            continue;
        }
        const float z = world.entity(thug.front())->position()[2];
        top = std::max(top, z);
        if (last_seen > 0 && top - last > 100.0f) {
            CHECK(z <= last + 0.1f); // Once down, never up again.
        }
        last = z;
        last_seen = t;
        down = std::ranges::count_if(log, [](const std::string& l) {
                   return l.find("floor_3_thug_4 plays repel_outof") != std::string::npos;
               }) > 0;
    }
    for (const std::string& line : log) {
        INFO(line);
    }
    CHECK(down);
    CHECK(top > -6030.0f); // The skylight.
    CHECK(last < -6400.0f); // The floor.
    // repel_loop's body goes down, then the officer to where it is.
    CHECK(std::ranges::any_of(log, [](const std::string& l) { return l.find("where repel_loop left its body") != std::string::npos; }));
    CHECK(std::ranges::none_of(log, [](const std::string& l) { return l.find("no way") != std::string::npos; }));
}

TEST_CASE("Scripted sequences integration: Romero leaves his couch for the gate") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("hw_cemetery_1");
    sim::World& world = session.world();
    const sim::EntityId romero = world.find_by_name("romero").front();
    game::NpcActions actions(fs);
    const auto graph = game::NavGraph::load(fs, "hw_cemetery_1");
    game::ScriptedSequences scripted;
    scripted.reset(graph ? &*graph : nullptr);
    std::vector<std::string> log;
    const auto run = [&](double seconds) {
        for (const double end = world.time() + seconds; world.time() < end - 1e-6;) {
            session.advance(0.05);
            const float t = static_cast<float>(world.time());
            scripted.update(world, actions, t, 0.05f);
            actions.update(world, t);
            for (std::string& line : scripted.take_log()) {
                log.push_back(std::move(line));
            }
        }
    };
    // The level script begins romero_seq1 as the map loads: he is put on
    // his couch, plays its idle once, then loops it as his post-idle.
    run(1.0);
    const sim::EntityId seq1 = world.find_by_name("romero_seq1").front();
    const auto& npc = dynamic_cast<const sim::Npc&>(*world.entity(romero));
    CHECK(npc.script() == seq1);
    const formats::Vec3 couch = world.entity(seq1)->position();
    CHECK(std::hypot(world.entity(romero)->position()[0] - couch[0], world.entity(romero)->position()[1] - couch[1]) < 1.0f);
    REQUIRE(actions.playing(romero));
    CHECK(actions.playing(romero)->sequence == "CouchTV_idle_01");
    run(6.0);
    CHECK(npc.script_state() == State::PostIdle);
    // The walk out: four legs chained by the map; the first waits its turn
    // behind the couch's script, whose post-idle it cuts short.
    const std::string legs[] = {"romero_move0_seq5", "romero_move1_seq5", "romero_move2_seq5", "romero_seq5"};
    world.fire_input(world.find_by_name(legs[0]).front(), "BeginSequence", "", sim::kNoEntity, sim::kNoEntity);
    std::vector<sim::EntityId> leg_ids;
    for (const std::string& leg : legs) {
        leg_ids.push_back(world.find_by_name(leg).front());
    }
    run(0.2);
    CHECK(npc.script() == leg_ids[0]);
    CHECK(npc.script_state() == State::WalkToMark);
    CHECK_FALSE(world.entity(seq1)->removed()); // Repeatable.
    const formats::Vec3 gate = world.entity(leg_ids[3])->position();
    double done = 0;
    for (int i = 0; i < 600 && npc.script() != sim::kNoEntity; ++i) {
        run(0.05);
        done = world.time();
    }
    CHECK(npc.script() == sim::kNoEntity);
    const formats::Vec3 at = world.entity(romero)->position();
    CHECK(std::hypot(at[0] - gate[0], at[1] - gate[1]) < 3.0f);
    // He walked all of it, through the caretaker's door (which he opens,
    // stepping round its leaf): no leg had to put him on its mark. Some 320
    // units at his walk's 53.8 a second, and four turns.
    for (const std::string& line : log) {
        CHECK(line.find("no way") == std::string::npos);
    }
    CHECK(done - 7.2 > 5.5);
    CHECK(done - 7.2 < 9.5);
    run(0.3);
    for (int i = 0; i < 3; ++i) {
        CHECK(world.entity(leg_ids[i])->removed());
    }
    CHECK(world.entity(romero)->hidden()); // The last leg's OnEndSequence hides him.
    // On his way he walked through the trigger_once outside the door, one
    // only NPCs touch (it ends the camera's shot): fired, it is gone.
    bool found = false;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (e->classname() == "trigger_once" && e->value("model") == "*55") {
            found = true;
            CHECK(e->spawnflags() == 2);
            CHECK(e->removed());
        }
    }
    CHECK(found);
}

TEST_CASE("Scripted sequences integration: the tutorial's Jack goes through the door opened for him, to the next room") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sp_tutorial_1");
    sim::World& world = session.world();
    const sim::EntityId jack = world.find_by_name("Jack").front();
    game::NpcActions actions(fs);
    const auto graph = game::NavGraph::load(fs, "sp_tutorial_1");
    game::ScriptedSequences scripted;
    scripted.reset(graph ? &*graph : nullptr);
    std::vector<std::string> log;
    const auto run = [&](double seconds, double step) {
        for (const double end = world.time() + seconds; world.time() < end - 1e-6;) {
            session.advance(step);
            const float t = static_cast<float>(world.time());
            scripted.update(world, actions, t, static_cast<float>(step));
            actions.update(world, t);
            for (std::string& line : scripted.take_log()) {
                log.push_back(std::move(line));
            }
        }
    };
    run(0.5, 0.05);
    // The brush in the doorway goes as the player closes the windows about
    // the blood (popup_36's OnUseEnd).
    world.queue_input("knob_buff_brush", "ScriptHide", "", 0, sim::kNoEntity, sim::kNoEntity);
    // Where script_6c left him, an arm's length before the shut door.
    world.entity(jack)->place(world, {-1244.0f, 368.0f, -199.0f}, 180.0f);
    world.queue_input("logic_7", "Trigger", "", 0, sim::kNoEntity, sim::kNoEntity);
    const formats::Vec3 mark = world.entity(world.find_by_name("script_7b").front())->position();
    run(9.0, 1.0 / 60.0);
    const formats::Vec3 at = world.entity(jack)->position();
    CHECK(std::hypot(at[0] - mark[0], at[1] - mark[1]) < 3.0f);
    for (const std::string& line : log) {
        CHECK(line.find("no way") == std::string::npos);
    }
}

TEST_CASE("Scripted schedules integration: the beach house's ambush walk, alert; the diner's assassins turn on the player") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    {
        game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
        session.start("sm_beachhouse_1");
        sim::World& world = session.world();
        const sim::EntityId mike = world.find_by_name("Al").front();
        const sim::EntityId point = world.find_by_name("ambush_point").front();
        game::NpcActions actions(fs);
        const auto graph = game::NavGraph::load(fs, "sm_beachhouse_1");
        game::ScriptedSequences scripted;
        scripted.reset(graph ? &*graph : nullptr);
        std::vector<std::string> log;
        const auto run = [&](double seconds) {
            for (const double end = world.time() + seconds; world.time() < end - 1e-6;) {
                session.advance(0.05);
                const float t = static_cast<float>(world.time());
                scripted.update(world, actions, t, 0.05f);
                actions.update(world, t);
                for (std::string& line : scripted.take_log()) {
                    log.push_back(std::move(line));
                }
            }
        };
        run(0.2);
        CHECK_FALSE(world.perception().alert(mike));
        // Schedule 1 (walk to the goal), forcestate 2 (alert): it finds Al
        // within 64 units of itself (m_flRadius). (The pizza surfer's
        // finds nobody while Mike sits on his stool, 185 off.)
        // (Its way out is the front door, which the player has come in by.)
        world.queue_input("housedoor1", "Open", "", 0, sim::kNoEntity, sim::kNoEntity);
        world.queue_input("ambush_player_tv_surfer", "StartSchedule", "", 0, sim::kNoEntity, sim::kNoEntity);
        run(0.2);
        CHECK(scripted.possessed(mike));
        CHECK(world.perception().alert(mike));
        const formats::Vec3 goal = world.entity(point)->position(), from = world.entity(mike)->position();
        run(40.0);
        for (const std::string& line : log) {
            MESSAGE(line);
        }
        const formats::Vec3 at = world.entity(mike)->position();
        CHECK(std::hypot(at[0] - goal[0], at[1] - goal[1]) <= game::ScriptedSequences::kScheduleReach + 1.0f);
        CHECK_FALSE(scripted.possessed(mike)); // Done: its own again.

        // The goal the player, who is not where the map put them: to their
        // feet, where he set out from. (The warehouse's thugs; Prelude II's hunters.)
        sim::Player* player = world.player();
        REQUIRE(player);
        const sim::EntityId schedule = world.find_by_name("ambush_player_tv_surfer").front();
        sim::World::ScheduleRequest order;
        order.npc = mike;
        order.goal = player->id();
        order.script = schedule;
        order.schedule = 2;
        CHECK(player->teleport(world, from));
        world.request_schedule(order);
        run(0.2);
        CHECK(std::none_of(log.begin(), log.end(), [](const std::string& l) { return l.find("finds no way") != std::string::npos; }));
        run(20.0);
        const formats::Vec3 near = world.entity(mike)->position();
        CHECK(std::hypot(near[0] - from[0], near[1] - from[1]) <= 48.0f);
    }
    {
        game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
        session.start("sm_diner_1");
        sim::World& world = session.world();
        game::NpcActions actions(fs);
        game::ScriptedSequences scripted;
        // Hidden, they are not found; shown, a second later they are.
        world.queue_input("assassins_attack", "StartSchedule", "", 0, sim::kNoEntity, sim::kNoEntity);
        for (int i = 0; i < 10; ++i) {
            session.advance(0.05);
            scripted.update(world, actions, static_cast<float>(world.time()), 0.05f);
        }
        CHECK(scripted.take_provoked().empty());
        for (const char* name : {"assassin_w", "assassin_e", "assassin_n", "assassin_s"}) {
            world.queue_input(name, "ScriptUnhide", "", 0, sim::kNoEntity, sim::kNoEntity);
        }
        std::vector<sim::EntityId> provoked;
        for (int i = 0; i < 30; ++i) {
            session.advance(0.05);
            scripted.update(world, actions, static_cast<float>(world.time()), 0.05f);
            for (const sim::EntityId id : scripted.take_provoked()) {
                provoked.push_back(id);
            }
        }
        // One schedule of that name each, but the one found first takes
        // the order: each schedule entity finds one NPC (its m_iszEntity).
        CHECK(provoked.size() == 4);
        for (const sim::EntityId id : provoked) {
            CHECK(world.perception().alert(id));
        }
    }
}

TEST_CASE("Choreographed scenes integration: the dirty cop calls his buddy, speaking and gesturing, then the scene ends") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("la_dane_1");
    sim::World& world = session.world();
    const sim::EntityId cop = world.find_by_name("Cop_Dirty").front();
    const sim::EntityId id = world.find_by_name("ChoreoScene_Call_Buddy").front();
    const auto& scene = dynamic_cast<const sim::SceneEntity&>(*world.entity(id));
    REQUIRE(scene.scene());
    CHECK(scene.end_time() == doctest::Approx(15.913333f));
    game::NpcActions actions(fs);
    game::ChoreoScenes choreo;
    std::vector<game::ChoreoScenes::GestureStart> gestures;
    std::vector<std::string> said;
    const auto run = [&](double seconds) {
        for (const double end = world.time() + seconds; world.time() < end - 1e-6;) {
            session.advance(0.05);
            const float t = static_cast<float>(world.time());
            choreo.update(world, actions, t);
            actions.update(world, t);
            for (auto& g : choreo.take_gestures()) {
                gestures.push_back(std::move(g));
            }
            if (const sim::SoundId v = world.voice(cop); v && (said.empty() || said.back() != world.sounds().at(v).path)) {
                said.push_back(world.sounds().at(v).path);
            }
        }
    };
    run(0.2);
    CHECK_FALSE(scene.playing());
    world.queue_input("ChoreoScene_Call_Buddy", "Start", "", 0, sim::kNoEntity, sim::kNoEntity);
    run(0.3);
    CHECK(scene.playing());
    CHECK(choreo.held(cop));
    CHECK(choreo.scene_face(cop));
    // The walkie-talkie's gestures, layered; the three lines on his voice,
    // each .wav the scene names played as the game's .mp3, at 80 dB.
    run(16.0);
    REQUIRE(gestures.size() == 3);
    CHECK(gestures[0].name == "Crooked_Cop_Walkie_Talkie_Into");
    CHECK(gestures[1].duration == doctest::Approx(12.986668f - 1.313334f).epsilon(0.01));
    REQUIRE(said.size() == 3);
    CHECK(said[0] == "character/dlg/downtown la/dirty_cop/line6_col_e.mp3");
    CHECK(said[2].ends_with("line7_col_e.mp3"));
    // Over at its last event's end: OnCompletion; the cop his own again.
    CHECK_FALSE(scene.playing());
    CHECK_FALSE(choreo.held(cop));
    CHECK_FALSE(choreo.scene_face(cop));
    CHECK(choreo.take_ended() == std::vector<sim::EntityId>{cop});
}

TEST_CASE("Choreographed scenes integration: a cinematic's actors play its model's sequence, each on its own skeleton, and end on its root") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("hw_luckystar_1");
    sim::World& world = session.world();
    const sim::EntityId id = world.find_by_name("killer_escapes").front();
    const auto& scene = dynamic_cast<const sim::SceneEntity&>(*world.entity(id));
    REQUIRE(scene.scene());
    game::NpcActions actions(fs);
    game::ChoreoScenes choreo;
    std::vector<std::string> log;
    const auto run = [&](double seconds) {
        for (const double end = world.time() + seconds; world.time() < end - 1e-6;) {
            session.advance(0.05);
            const float t = static_cast<float>(world.time());
            choreo.update(world, actions, t);
            actions.update(world, t);
            for (std::string& line : choreo.take_log()) {
                log.push_back(std::move(line));
            }
        }
    };
    run(0.2);
    world.queue_input("killer_escapes", "Start", "", 0, sim::kNoEntity, sim::kNoEntity);
    run(0.3);
    REQUIRE(scene.playing());
    REQUIRE(scene.actors().size() == 2);
    const sim::EntityId killer = scene.actors()[0], muddy = scene.actors()[1];
    REQUIRE(killer != sim::kNoEntity);
    REQUIRE(muddy != sim::kNoEntity);
    // On the scene's spot (position_start 1); BaseAnim the model their
    // sequence comes from, Muddy's skeleton its "Bip02".
    const formats::Vec3 spot = scene.position();
    CHECK(std::hypot(world.entity(killer)->position()[0] - spot[0], world.entity(killer)->position()[1] - spot[1]) < 1.0f);
    const game::ChoreoScenes::Extra* extra = choreo.extra(muddy);
    REQUIRE(extra);
    REQUIRE(extra->models.size() == 1);
    CHECK(extra->models[0] == "models/cinematic/hollywood/luckystar/serial_killer_kills_muddy.mdl");
    CHECK(extra->from == "Bip02");
    CHECK(extra->to == "Bip01");
    const game::NpcActions::Playing* playing = actions.playing(muddy);
    REQUIRE(playing);
    CHECK(actions.find_sequence(world, muddy, playing->sequence));
    for (const std::string& line : log) {
        CHECK(line.find(" has no ") == std::string::npos);
    }
    // Over: each where the animation leaves its root (position_end 3), its
    // extra models gone.
    const formats::Vec3 before = world.entity(muddy)->position();
    run(3.5);
    for (const std::string& line : log) {
        MESSAGE(line);
    }
    CHECK_FALSE(scene.playing());
    CHECK_FALSE(choreo.extra(muddy));
    CHECK(std::count_if(log.begin(), log.end(), [](const std::string& l) {
              return l.find("ends on its animation's root") != std::string::npos;
          }) == 2);
    const formats::Vec3 after = world.entity(muddy)->position();
    MESSAGE("Muddy moved " << std::hypot(after[0] - before[0], after[1] - before[1]) << " units");
}

TEST_CASE("Choreographed scenes integration: a root carries its model from the bind pose: an idle keeps the place and the facing") {
    // position_end 3's rule (MatchOriginAnglesToAnimation, 0x1008eec0) on a
    // pose whose answer is known: the cop standing idle is where his model
    // is and looks where it looks (+x), though his root is a quarter turn
    // from where it binds (a model faces -y as it binds).
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto model = fs.model("models/character/npc/common/swat/swat.mdl");
    REQUIRE(model);
    const auto root_of = [](const formats::MdlFile& file) {
        for (std::size_t b = 0; b < file.bones.size(); ++b) {
            if (formats::iequals(file.bones[b].name, "Bip01")) {
                return b;
            }
        }
        return file.bones.size();
    };
    const std::size_t own_root = root_of(*model);
    REQUIRE(own_root < model->bones.size());
    const formats::MdlMatrix bind = formats::mdl_bind_transforms(model->bones)[own_root];
    // The idle, wherever the model's includes keep it.
    std::vector<std::string> stack{model->include_models.begin(), model->include_models.end()};
    bool found = false;
    for (std::size_t n = 0; n < stack.size() && n < 32 && !found; ++n) {
        const auto file = fs.model(formats::normalize_game_path(stack[n]));
        if (!file) {
            continue;
        }
        stack.insert(stack.end(), file->include_models.begin(), file->include_models.end());
        for (std::size_t s = 0; s < file->sequences.size() && !found; ++s) {
            if (file->sequences[s].label != "idle01") {
                continue;
            }
            const std::size_t root = root_of(*file);
            REQUIRE(root < file->bones.size());
            const std::vector<float> params(file->pose_parameters.size(), 0.0f);
            const auto posed =
                formats::mdl_world_transforms(file->bones, anim::sample_sequence(*file, s, 0.0f, params));
            const game::ChoreoScenes::RootEnd end = game::ChoreoScenes::root_end(posed[root], bind);
            MESSAGE("idle01: origin " << end.origin[0] << " " << end.origin[1] << " " << end.origin[2] << ", yaw "
                                      << end.yaw);
            CHECK(std::abs(end.yaw) < 15.0f);
            CHECK(std::hypot(end.origin[0], end.origin[1]) < 8.0f);
            CHECK(std::abs(end.origin[2]) < 4.0f);
            // The bind pose itself: the model has not moved, and looks down -y.
            const game::ChoreoScenes::RootEnd still = game::ChoreoScenes::root_end(bind, bind);
            CHECK(std::hypot(still.origin[0], still.origin[1], still.origin[2]) < 0.01f);
            CHECK(still.yaw == doctest::Approx(-90.0f).epsilon(0.01));
            found = true;
        }
    }
    CHECK(found);
}

TEST_CASE("Choreographed scenes integration: the Nines intro's inactive puppet plays, and part 2 takes its actors from part 1 on its own spot") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("sp_ninesintro");
    sim::World& world = session.world();
    game::NpcActions actions(fs);
    game::ChoreoScenes choreo;
    std::vector<std::string> log;
    const auto run = [&](double seconds) {
        for (const double end = world.time() + seconds; world.time() < end - 1e-6;) {
            session.advance(0.05);
            const float t = static_cast<float>(world.time());
            choreo.update(world, actions, t);
            actions.update(world, t);
            for (std::string& line : choreo.take_log()) {
                log.push_back(std::move(line));
            }
        }
    };
    const auto scene_named = [&](std::string_view name) -> const sim::SceneEntity& {
        return dynamic_cast<const sim::SceneEntity&>(*world.entity(world.find_by_name(name).front()));
    };
    const sim::SceneEntity& part1 = scene_named("logic_choreo_1");
    const sim::SceneEntity& nines_part2 = scene_named("logic_choreo_4");
    const sim::EntityId nines = world.find_by_name("Nines").front();
    const sim::EntityId sabbat2 = world.find_by_name("sabbat2").front();
    // logic_auto makes the puppet at 0.1 s; logic_scene starts part 1 at 3.1.
    run(3.5);
    REQUIRE(part1.playing());
    // Its puppet is marked active "0"; the original plays it all the same.
    const sim::EntityId puppet = world.player_controller();
    REQUIRE(puppet != sim::kNoEntity);
    REQUIRE(!part1.actors().empty());
    CHECK(part1.actors()[0] == puppet);
    const game::ChoreoScenes::Extra* extra = choreo.extra(puppet);
    REQUIRE(extra);
    CHECK(extra->models.front() == "models/cinematic/la/ninesintro/ninesintro_part1_bip1.mdl");
    REQUIRE(actions.playing(puppet));
    CHECK(actions.playing(puppet)->sequence == "entire_scene");
    // Its triggers fire: the bat to the head at 7.4 s (OnTrigger1, headbat).
    const auto& headbat = dynamic_cast<const sim::EnvParticle&>(*world.entity(world.find_by_name("headbat").front()));
    CHECK(headbat.starts() == 0);
    run(7.5);
    CHECK(headbat.starts() == 1);
    // Part 1 ends at 64.1 s and its OnCompletion starts part 2 on the same
    // actors: on part 2's spot, with part 2's models, their faces part 2's.
    run(54.0);
    CHECK_FALSE(part1.playing());
    REQUIRE(nines_part2.playing());
    const formats::Vec3 spot = nines_part2.position();
    CHECK(std::hypot(world.entity(nines)->position()[0] - spot[0], world.entity(nines)->position()[1] - spot[1]) < 1.0f);
    const game::ChoreoScenes::Extra* nines_extra = choreo.extra(nines);
    REQUIRE(nines_extra);
    CHECK(nines_extra->models.front() == "models/cinematic/la/ninesintro/ninesintro_part2_bip2.mdl");
    const game::ChoreoScenes::Extra* sabbat_extra = choreo.extra(sabbat2);
    REQUIRE(sabbat_extra);
    CHECK(sabbat_extra->models.front() == "models/cinematic/la/ninesintro/ninesintro_part2_bip1.mdl");
    CHECK(choreo.held(nines));
    CHECK(choreo.scene_face(nines));
    const std::vector<sim::EntityId> ended = choreo.take_ended();
    CHECK(std::find(ended.begin(), ended.end(), nines) == ended.end());
    for (const std::string& line : log) {
        CHECK(line.find(" has no ") == std::string::npos);
        CHECK(line.find("ends on its animation's root") == std::string::npos);
    }
}

TEST_CASE("Tutorial integration: TeleportToEntity puts Jack at the destination, facing as it faces") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& world = session.world();
    world.advance(0.1);
    const sim::EntityId jack = world.find("Jack").front();
    // logic_jackflash_chopshop_door: Jack to teleport_1 (293 65 113, yaw 241),
    // by the chopshop's upstairs windows.
    world.fire_input(world.find("logic_jackflash_chopshop_door").front(), "Trigger", "", sim::kNoEntity,
                     sim::kNoEntity);
    world.advance(0.05);
    const formats::Vec3 at = world.entity(jack)->position();
    CHECK(at[0] == doctest::Approx(293.0f));
    CHECK(at[1] == doctest::Approx(65.0f));
    CHECK(at[2] == doctest::Approx(113.0f).epsilon(0.05));
    const float yaw = std::fmod(world.entity(jack)->yaw() + 720.0f, 360.0f);
    CHECK(yaw == doctest::Approx(241.0f));
    // A name that finds nobody leaves it where it is.
    world.fire_input(jack, "TeleportToEntity", "no_such_place", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.05);
    CHECK(world.entity(jack)->position()[0] == doctest::Approx(293.0f));
    // teleport_3 (-388 849 191) hangs in the air: the original's step
    // physics drops him to what is under his hull; here he is put on it at
    // once, not left floating.
    world.fire_input(jack, "TeleportToEntity", "teleport_3", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.05);
    const formats::Vec3 yard = world.entity(jack)->position();
    CHECK(yard[0] == doctest::Approx(-388.0f));
    CHECK(yard[1] == doctest::Approx(849.0f));
    CHECK(yard[2] < 190.0f);
    // Every destination the tutorial sends him to: on a floor under it.
    for (const char* place : {"teleport_1", "teleport_2", "teleport_3", "teleport_5", "teleport_6", "teleport_7",
                              "teleport_jack_after_physics"}) {
        world.fire_input(jack, "TeleportToEntity", place, sim::kNoEntity, sim::kNoEntity);
        world.advance(0.05);
        const formats::Vec3 p = world.entity(jack)->position();
        const auto floor = sim::Npc::floor_under(world, *world.entity(jack), 64.0f, true);
        CAPTURE(place);
        REQUIRE(floor);
        CHECK(p[2] - *floor < 1.0f);
    }
}

TEST_CASE("Tutorial integration: the alley fight ends with Jack on the alley's floor, not over it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sp_tutorial_1");
    sim::World& world = session.world();
    game::NpcActions actions(fs);
    game::ChoreoScenes choreo;
    const auto run = [&](double seconds) {
        for (const double end = world.time() + seconds; world.time() < end - 1e-6;) {
            session.advance(0.05);
            const float t = static_cast<float>(world.time());
            choreo.update(world, actions, t);
            actions.update(world, t);
        }
    };
    run(0.2);
    // trigger_6's: Jack to teleport_3, then logic_alley_scene.
    const sim::EntityId jack = world.find("Jack").front();
    world.queue_input("Jack", "TeleportToEntity", "teleport_3", 0, sim::kNoEntity, sim::kNoEntity);
    world.queue_input("logic_alley_scene", "Trigger", "", 0.05, sim::kNoEntity, sim::kNoEntity);
    run(0.5);
    const auto& scene = dynamic_cast<const sim::SceneEntity&>(*world.entity(world.find_by_name("logic_jack_vs_sabbat").front()));
    REQUIRE(scene.playing());
    run(scene.end_time() + 1.0);
    REQUIRE_FALSE(scene.playing());
    // Where the fight leaves his root, ~120 units from where it began, the
    // alley is 9 units lower than the scene's spot: he stands on it.
    const formats::Vec3 at = world.entity(jack)->position();
    const formats::Vec3 spot = scene.position();
    CHECK(std::hypot(at[0] - spot[0], at[1] - spot[1]) > 50.0f);
    const auto floor = sim::Npc::floor_under(world, *world.entity(jack), 64.0f, true);
    REQUIRE(floor);
    CHECK(at[2] == doctest::Approx(*floor));
    CHECK(at[2] < spot[2] - 4.0f);
}

TEST_CASE("Tutorial integration: the raid's wolves, solid 6 without a .phy, stand in nobody's way") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& world = session.world();
    world.advance(0.1);
    // logic_shot_7 shows wolf1 (prop_dynamic, solid 6, Wolf_Form.mdl: no
    // .phy, a hull 670 units across) on sabbat_redshirt_1's mark; then
    // sSabbat3_9 sends sabbat_redshirt_3 charging past it, from its mark
    // (142 -145) to (-61 -117). The original's traces hit nothing there.
    const sim::EntityId sabbat = world.find("sabbat_redshirt_3").front();
    for (const char* name : {"wolf1", "wolf2", "sabbat_redshirt_3"}) {
        world.fire_input(world.find(name).front(), "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity);
    }
    world.advance(0.05);
    REQUIRE_FALSE(world.entity(world.find("wolf1").front())->hidden());
    CHECK(game::NavGraph::clear(world, sabbat, {142, -145, -40}, {-61, -117, -40}));
    // An NPC's hull, a unit off the floor.
    const sim::Trace t = world.trace({142, -145, -39}, {-61, -117, -39}, {-16, -16, 0}, {16, 16, 72},
                                     sim::contents::Solid, sabbat);
    CHECK_FALSE(t.start_solid);
    CHECK(t.fraction == doctest::Approx(1.0f));
}

TEST_CASE("Tutorial integration: the Sheriff, set a unit into the alley's floor by his scripts, walks out of it") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& world = session.world();
    world.advance(0.1);
    // Where the raid leaves him: 1 unit under the floor, which is at -40.
    const sim::EntityId id = world.find("sheriff").front();
    world.fire_input(id, "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.05);
    sim::Entity& sheriff = *world.entity(id);
    sheriff.place(world, {-284, -131, -41}, 180);
    for (int i = 0; i < 10; ++i) {
        game::npc_step(world, sheriff, -5.0f, 0.0f);
    }
    // The first step takes him up out of the floor, the others on.
    CHECK(sheriff.position()[0] == doctest::Approx(-284 - 9 * 5).epsilon(0.001));
    CHECK(sheriff.position()[1] == doctest::Approx(-131));
    CHECK(sheriff.position()[2] == doctest::Approx(-39.97).epsilon(0.002));
}

TEST_CASE("Tutorial integration: the raid's effects, env_particles the scripts turn on, follow whom they are on") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& world = session.world();
    world.advance(0.1);
    const auto particle = [&](std::string_view name) -> const sim::EnvParticle& {
        return dynamic_cast<const sim::EnvParticle&>(*world.entity(world.find(name).front()));
    };
    // The Sabbat's pestilence (D_animalism_pestilence_emitter, attach type 1,
    // Tree) on sabbat_redshirt_3: off until logic_shot_10 turns it on a
    // second later.
    const sim::EnvParticle& pests = particle("pestilence");
    CHECK_FALSE(pests.on());
    CHECK_FALSE(pests.from_start());
    CHECK(pests.attached() == world.find("sabbat_redshirt_3").front());
    CHECK(pests.attach_type() == 1);
    world.fire_input(world.find("logic_shot_10").front(), "Trigger", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.5);
    CHECK_FALSE(pests.on());
    world.advance(0.6);
    CHECK(pests.on());
    CHECK(pests.starts() == 1);
    // The gunman's muzzle flash, on the gun he holds (mac10_2, an ornament
    // with only a parent: it stays, as COrnamentProp's Activate removes
    // only one whose InitialOwner is missing), at its "flash" bone: turned on
    // every 0.2 s by timer_muzzle_flash from logic_shot_4, never off.
    const sim::EnvParticle& flash = particle("muzzle_flash");
    const sim::EntityId gun = world.find("mac10_2").front();
    CHECK(flash.attached() == gun);
    CHECK(world.entity(gun)->parent() == world.find("sabbat_redshirt_2").front());
    CHECK_FALSE(world.entity(gun)->removed());
    world.fire_input(world.find("logic_shot_4").front(), "Trigger", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(1.05);
    CHECK(flash.on());
    CHECK(flash.starts() >= 4);
    CHECK(flash.starts() <= 6);
    // The sheriff's hand (D_Potence_1BP_Emitter_Hand, Bone "Bip01 R Hand"):
    // logic_shot_7 turns it off; SetParent moves it.
    const sim::EnvParticle& hand = particle("sheriff_hand");
    world.fire_input(world.find("logic_shot_6").front(), "Trigger", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.05);
    CHECK(hand.on());
    CHECK(hand.attached() == world.find("sheriff").front());
    world.fire_input(world.find("logic_shot_7").front(), "Trigger", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.05);
    CHECK_FALSE(hand.on());
    world.fire_input(world.find("sheriff_hand").front(), "SetParent", "!player", sim::kNoEntity, sim::kNoEntity);
    CHECK(hand.attached() == world.player()->id());
}

TEST_CASE("Bradbury integration: a hung torch's flames follow its head, and the trap's inputs reach them") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("la_bradbury_3");
    sim::World& world = session.world();
    world.advance(0.1);
    const auto particle = [&](std::string_view name) -> const sim::EnvParticle& {
        return dynamic_cast<const sim::EnvParticle&>(*world.entity(world.find(name).front()));
    };
    const sim::EntityId torch = world.find("falling_torch_1").front();
    // On from the start, but with a parent: started as the scripts' are
    // (not a fixed effect at its own place), so it follows the torch.
    const sim::EnvParticle& pre = particle("falling_particle_pre_1");
    CHECK(pre.on());
    CHECK_FALSE(pre.from_start());
    CHECK(pre.starts() == 1);
    CHECK(pre.attached() == torch);
    CHECK(pre.attach_type() == 6);
    const sim::EnvParticle& shower = particle("falling_particle_shower_1");
    CHECK_FALSE(shower.on());
    CHECK(shower.attach_type() == 17);
    // The item's world model's "particle" attachment, 35 up its static_prop
    // bone (g_torch.mdl), the torch rolled 15 degrees.
    const auto head = world.attachment_frame(torch, "particle");
    REQUIRE(head.has_value());
    const formats::Vec3 o = world.entity(torch)->origin();
    const float dx = head->origin[0] - o[0], dy = head->origin[1] - o[1], dz = head->origin[2] - o[2];
    CHECK(std::sqrt(dx * dx + dy * dy + dz * dz) == doctest::Approx(35.0f).epsilon(0.01));
    CHECK(dz == doctest::Approx(35.0f * std::cos(15.0f * 3.14159265f / 180.0f)).epsilon(0.01));
    // falling_trigger_1's OnTrigger outputs.
    world.fire_input(world.find("falling_particle_pre_1").front(), "TurnOff", "", sim::kNoEntity, sim::kNoEntity);
    world.fire_input(world.find("falling_particle_post_1").front(), "TurnOn", "", sim::kNoEntity, sim::kNoEntity);
    world.fire_input(world.find("falling_particle_shower_1").front(), "TurnOn", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.05);
    CHECK_FALSE(pre.on());
    CHECK(particle("falling_particle_post_1").on());
    CHECK(shower.on());
}

TEST_CASE("Tutorial integration: the alley fight gives Jack Potence 5 for his blow, by SetScriptedDiscipline") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& world = session.world();
    world.advance(0.1);
    const sim::EntityId jack = world.find("Jack").front();
    // logic_jack_vs_sabbat's OnTrigger1 and OnTrigger2.
    world.fire_input(jack, "SetScriptedDiscipline", "potence 5", sim::kNoEntity, sim::kNoEntity);
    CHECK(world.character(jack)->current("Active_Potence") == 5);
    world.fire_input(jack, "SetScriptedDiscipline", "potence 0", sim::kNoEntity, sim::kNoEntity);
    CHECK(world.character(jack)->current("Active_Potence") == 0);
}

TEST_CASE("Ocean House integration: the basement ghost runs under the pipes to her mark and is gone") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_oceanhouse_2");
    sim::World& world = session.world();
    game::NpcActions actions(gfs);
    const auto graph = game::NavGraph::load(gfs, "sm_oceanhouse_2");
    game::ScriptedSequences scripted;
    scripted.reset(graph ? &*graph : nullptr);
    const sim::EntityId ghost = world.find("ghost_stand-in_2").front();
    // trigger_ghost_basement_1's logic_ghost_2: she is shown, and a second
    // on ghost_move_2 sends her running (run_0) east along the corridor,
    // under its low pipes, to its mark; trigger_ghosthideghost2 (touched
    // by NPCs) on her way kills her.
    world.fire_input(world.find("logic_ghost_2").front(), "Trigger", "", sim::kNoEntity, sim::kNoEntity);
    bool placed = false, gone = false;
    float furthest = world.entity(ghost)->position()[0];
    for (int i = 0; i < 100 && !gone; ++i) {
        session.advance(0.05);
        const float t = static_cast<float>(world.time());
        scripted.update(world, actions, t, 0.05f);
        actions.update(world, t);
        for (const std::string& line : scripted.take_log()) {
            placed = placed || line.find("no way to the mark") != std::string::npos;
        }
        const sim::Entity* e = world.entity(ghost);
        gone = !e || e->removed();
        if (!gone) {
            furthest = std::max(furthest, e->position()[0]);
        }
    }
    MESSAGE("ghost reached x " << furthest);
    CHECK_FALSE(placed);
    CHECK(furthest > -500.0f); // Past the pipes.
    CHECK(gone);
}

TEST_CASE("Newscaster integration: a haven's TV news tells one story after another, from the TV when it is on") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    std::string text;
    // The scene playing on the newscaster, if one is.
    const auto story = [](const sim::World& world, sim::EntityId anchor) -> const sim::SceneEntity* {
        for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
            const auto* s = dynamic_cast<const sim::SceneEntity*>(world.entity(id));
            if (s && !s->removed() && s->playing() &&
                std::find(s->actors().begin(), s->actors().end(), anchor) != s->actors().end()) {
                return s;
            }
        }
        return nullptr;
    };
    const auto stem = [](std::string_view path) {
        std::string s(path);
        std::replace(s.begin(), s.end(), '\\', '/');
        s = s.substr(s.find_last_of('/') + 1);
        return s.substr(0, s.rfind('.'));
    };
    {
        game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
        session.start("sm_apartment_1");
        sim::World& world = session.world();
        world.spawn_player();
        session.advance(0.5);
        const auto found = world.find_by_name("newscaster");
        REQUIRE(found.size() == 1);
        const sim::EntityId anchor = found.front();
        const sim::Entity& n = *world.entity(anchor);
        CHECK(n.classname() == "npc_VNewscaster");
        CHECK(session.scripts().eval("IsPCMalk()") == "0"); // The stories' Malkavian takes test it.
        // The map's logic_auto: silent, heard from the TV.
        CHECK(n.fake_silent());
        CHECK(n.sound_override() == "tv_prop");

        // A story plays: a scene on him, his line (the scene's .vcd's own).
        const sim::SceneEntity* first = story(world, anchor);
        REQUIRE(first);
        const std::string told = stem(first->value("SceneFile"));
        CHECK(told.starts_with("line"));
        const sim::SoundId said = world.voice(anchor);
        REQUIRE(said);
        CHECK(stem(world.sounds().at(said).path) == told);
        // Unheard while the TV is off, far away; on, from the TV, raised by
        // the middle of his model's bounds.
        CHECK(world.sound_position(world.sounds().at(said))[0] == 4096.0f);
        CHECK(world.fire_input(anchor, "SetFakeSilence", "0", sim::kNoEntity, sim::kNoEntity));
        const formats::Vec3 tv = world.entity(world.find_by_name("tv_prop").front())->position();
        const formats::Vec3 heard = world.sound_position(world.sounds().at(said));
        CHECK(std::hypot(heard[0] - tv[0], heard[1] - tv[1]) < 16.0f); // (The bounds' middle is off his origin.)
        CHECK(heard[2] > tv[2] + 20.0f);
        CHECK(heard[2] < tv[2] + 60.0f);

        // At its end the next begins, and the one told is gone.
        const sim::EntityId first_id = first->id();
        session.advance(first->end_time() - first->time_in(world) + 0.5);
        CHECK(world.entity(first_id)->removed());
        const sim::SceneEntity* next = story(world, anchor);
        REQUIRE(next);
        CHECK(next->id() != first_id);

        // Saved mid-story.
        session.advance(2.0);
        text = session.save_game({0.0f, 0.0f}, "Haven");
    }
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.load_game(text);
    session.advance(0.5);
    sim::World& world = session.world();
    const sim::EntityId anchor = world.find_by_name("newscaster").front();
    CHECK_FALSE(world.entity(anchor)->fake_silent()); // As it was left: the TV on.
    CHECK(world.entity(anchor)->sound_override() == "tv_prop");
    const sim::SceneEntity* playing = story(world, anchor);
    REQUIRE(playing);
    CHECK(playing->time_in(world) > 2.0);
    // Over, the next.
    const sim::EntityId was = playing->id();
    session.advance(playing->end_time() - playing->time_in(world) + 0.5);
    const sim::SceneEntity* next = story(world, anchor);
    REQUIRE(next);
    CHECK(next->id() != was);
}

TEST_CASE("Newscaster integration: the apartment's TV button turns the news on, off and on again") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sm_apartment_1");
    sim::World& world = session.world();
    world.spawn_player();
    session.advance(0.5);
    const sim::Entity& anchor = *world.entity(world.find_by_name("newscaster").front());
    const sim::Entity& screen = *world.entity(world.find_by_name("tv_screen").front());
    // The TV's button: unnamed, model *19, spawnflags 1057 (a toggle), wait -1,
    // soundgroup small_metal_switch.
    sim::Entity* button = nullptr;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        if (sim::Entity* e = world.entity(id); e && e->classname() == "func_button" && e->value("model") == "*19") {
            button = e;
        }
    }
    REQUIRE(button);
    // The switch sound the button plays on a use (its scheme's on or off).
    const auto switch_sound = [&]() -> std::string {
        for (const auto& [id, s] : world.sounds()) {
            if (s.source == button->id()) {
                return s.path;
            }
        }
        return {};
    };
    CHECK(anchor.fake_silent());
    CHECK(screen.hidden());
    for (const bool on : {true, false, true}) {
        CAPTURE(on);
        session.advance(1.0); // The last switch sound is over.
        REQUIRE(button->use(world, world.player()->id()));
        CHECK(switch_sound() == (on ? "usable/switches/small_metal_switch/on.wav"
                                    : "usable/switches/small_metal_switch/off.wav"));
        session.advance(0.1);
        CHECK(anchor.fake_silent() == !on);
        CHECK(screen.hidden() == !on);
    }
}

TEST_CASE("Newscaster integration: a Malkavian talks back to the pawnshop haven's TV") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Malkavian", false, [](std::string_view) {}, {}});
    session.start("sm_pawnshop_1");
    sim::World& world = session.world();
    world.spawn_player();
    session.advance(0.5);
    const sim::EntityId caster = world.find_by_name("newscaster").front();
    // At the start the news has four stories: line1, line11 and line21 of
    // Newscaster_Main.txt and line301 of the side's. line11 has a take for a
    // Malkavian (IsPCMalk()), and a Malkavian hears that one.
    CHECK(session.scripts().eval("IsPCMalk()") == "1");
    {
        std::vector<std::string> told;
        for (int n = 0; n < 16; ++n) {
            const sim::SceneEntity* playing = nullptr;
            for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
                const auto* s = dynamic_cast<const sim::SceneEntity*>(world.entity(id));
                if (s && !s->removed() && s->playing() && s->actors().size() == 1 && s->actors().front() == caster) {
                    playing = s;
                }
            }
            REQUIRE(playing);
            std::string file(playing->value("SceneFile"));
            std::transform(file.begin(), file.end(), file.begin(), [](unsigned char c) { return std::tolower(c); });
            told.push_back(file.substr(file.find_last_of("\\/") + 1));
            if (told.back().starts_with("line11_")) {
                break;
            }
            session.advance(playing->end_time() - playing->time_in(world) + 0.5);
        }
        INFO(told.back());
        CHECK(told.back() == "line11_col_n.vcd");
    }
    // The map's logic_auto runs malkTalkToTV() at once; past Story_State 65,
    // a hidden pedestrian takes the newscaster's name and his trigger opens.
    REQUIRE(session.scripts().exec("G.Story_State = 65\nG.News_Spoke = 0\nmalkTalkToTV()"));
    const auto named = world.find_by_name("newscaster");
    REQUIRE(named.size() == 1);
    const sim::EntityId malk = named.front();
    CHECK(world.entity(malk)->classname() == "npc_VPedestrian");
    CHECK_FALSE(world.entity(malk)->hidden());
    CHECK(world.entity(caster)->hidden());
    CHECK(world.find_by_name("newscaster_break") == std::vector<sim::EntityId>{caster});

    // Walking into malk_tv_trigger turns the TV on, and the pedestrian talks
    // from it.
    sim::Player& player = *world.player();
    REQUIRE(player.teleport(world, {-1859.5f, -2565.5f, 160.0f}));
    for (int i = 0; i < 60 && !session.dialogue(); ++i) {
        player.move(world, {}, 1.0f / 60.0f);
        session.advance(1.0 / 60.0);
    }
    REQUIRE(session.dialogue());
    CHECK(session.dialogue()->npc() == malk);
    CHECK_FALSE(world.entity(malk)->fake_silent());
    CHECK(world.entity(malk)->sound_override() == "tv_prop");
    CHECK_FALSE(world.entity(world.find_by_name("tv_screen").front())->hidden());
}

// Razor's end in the net cafe's basement: his OnDialogEnd shows
// BobDeathFromAbove, and 0.15 s later bob_kill_razor and razor_hit play Bob's
// jump on him. bob_kill_razor's end hurts him for 100 (TakeDamage, the
// original's InputTakeDamage, 0x102c29a0: plain damage), and the world tells
// the client of his death, for it to let him fall limp
// (docs/scripting/melee.md#ragdolls). Until it did, OpenBL showed
// only the deaths its own code dealt, and Razor stood dead.
TEST_CASE("Scripted sequences integration: the net cafe's Razor dies as Bob's jump on him ends, and his death is told") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("hw_netcafe_1");
    sim::World& world = session.world();
    game::NpcActions actions(fs);
    const auto graph = game::NavGraph::load(fs, "hw_netcafe_1");
    game::ScriptedSequences scripted;
    scripted.reset(graph ? &*graph : nullptr);
    std::vector<std::string> log;
    const auto run = [&](double seconds) {
        for (const double end = world.time() + seconds; world.time() < end - 1e-6;) {
            session.advance(1.0 / 60.0);
            const float t = static_cast<float>(world.time());
            scripted.update(world, actions, t, 1.0f / 60.0f, {});
            actions.update(world, t);
            for (std::string& line : scripted.take_log()) {
                log.push_back(std::move(line));
            }
        }
    };
    // The map's combat state (netcafeState, G.Lucky_Blood 1): Razor shown,
    // cowering.
    world.fire_input(world.find_by_name("logic_enable_combat_state").front(), "Trigger", "", sim::kNoEntity,
                     sim::kNoEntity);
    run(1.0);
    const sim::EntityId razor = world.find_by_name("Razor").front();
    REQUIRE_FALSE(world.entity(razor)->hidden());
    const sim::Character* sheet = world.character(razor);
    REQUIRE(sheet);
    (void)world.take_deaths();
    REQUIRE(session.start_dialogue(razor));
    session.dialogue()->end();
    CHECK_FALSE(session.dialogue()); // OnDialogEnd: logic_kill_razor.
    run(3.0);
    CHECK(std::count(log.begin(), log.end(), "bob_kill_razor: BobDeathFromAbove plays scripted_jumping_down_attack") == 1);
    CHECK(std::count(log.begin(), log.end(), "razor_hit: Razor plays scripted_getting_attacked") == 1);
    CHECK_FALSE(sim::dead(*sheet)); // Mid-jump.
    CHECK(world.take_deaths().empty());
    run(2.0); // The jump's end, 3.5 s after the conversation's.
    CHECK(sim::dead(*sheet));
    const std::vector<sim::EntityId> deaths = world.take_deaths();
    CHECK(std::count(deaths.begin(), deaths.end(), razor) == 1);
    CHECK(world.take_deaths().empty()); // Told once.
}

TEST_CASE("Scripted sequences integration: Grout's library ghoul pulls the sconce by his model's sequence 0, readying "
          "the lamp puzzle") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("la_malkavian_2");
    sim::World& world = session.world();
    std::map<std::string, int, std::less<>> sent;
    world.set_trace([&](const sim::TraceEntry& t) {
        if (!t.script) {
            ++sent[std::string(t.target) + "." + std::string(t.input)];
        }
    });
    game::NpcActions actions(fs);
    game::NpcPlaces places(fs);
    places.reset(nullptr);
    const auto graph = game::NavGraph::load(fs, "la_malkavian_2");
    game::ScriptedSequences scripted;
    scripted.reset(graph ? &*graph : nullptr);
    std::mt19937 rng(1);
    std::vector<std::string> log;
    const auto run = [&](double seconds) {
        for (const double end = world.time() + seconds; world.time() < end - 1e-6;) {
            session.advance(0.05);
            const float t = static_cast<float>(world.time());
            scripted.update(world, actions, t, 0.05f);
            places.update(world, actions, t, 0.05f, rng, [&](sim::EntityId id) {
                return scripted.possessed(id) ? game::NpcOwner::Scripted : game::NpcOwner::Idle;
            });
            actions.update(world, t);
            for (std::string& line : scripted.take_log()) {
                log.push_back(std::move(line));
            }
        }
    };
    const auto fire = [&](std::string_view name, std::string_view input) {
        for (const sim::EntityId e : world.find_by_name(name)) {
            world.fire_input(e, input, "", sim::kNoEntity, sim::kNoEntity);
        }
    };
    const auto global = [&](std::string_view name) { return session.scripts().eval(name).value_or("") == "1"; };
    const auto pulls = [&] { return sent["library_light_switch_2.Toggle"]; };
    run(0.5);
    CHECK_FALSE(global("G.MalkavianMansion_Library_Light_Ready"));
    // The library's doors open: its camera, the player held; on the way
    // there the ghoul was sent to the sconce.
    fire("library_sconce_sequence", "BeginSequence");
    fire("library_sequence_relay", "Trigger");
    run(0.5);
    CHECK(world.player()->immobile);
    // He is told lever_pull; his model has lever_pull_idle alone, its
    // sequence 0, whose event 1003 fires OnScriptEvent01: a laugh, the
    // counter and lamp 2, once as the action and once more each time his
    // looped post-idle plays it (113 frames at 30 fps).
    run(9.0);
    CHECK(std::find(log.begin(), log.end(),
                    "library_sconce_sequence: ghoul_library_s_1 has no lever_pull, plays its sequence 0, "
                    "lever_pull_idle") != log.end());
    CHECK(pulls() >= 2);
    CHECK(sent["laugh.PlaySound"] == pulls());
    // Two pulls: the counter at its max readies the puzzle and lets the player go.
    CHECK(global("G.MalkavianMansion_Library_Light_Ready"));
    CHECK_FALSE(world.player()->immobile);
    CHECK(world.find_by_name("library_light_script_counter").empty());
    // Found by the player, he lets go of the sconce (OnFoundPlayer kills the
    // script); the player then lights the three lamps: lamp 1 turns lights 2
    // and 3, lamp 2 light 1 and light 3 by turns.
    fire("library_sconce_sequence", "Kill");
    run(4.0);
    const int pulled = pulls();
    run(8.0);
    CHECK(pulls() == pulled);
    const auto light = [&](int i) { return global("G.MalkavianMansion_Library_Lights[" + std::to_string(i) + "]"); };
    for (int i = 0; i < 12 && !(light(0) && light(1) && light(2)); ++i) {
        fire(light(1) != light(2) || light(1) ? "library_light_switch_2" : "library_light_switch_1", "Toggle");
        run(1.5);
    }
    CHECK((light(0) && light(1) && light(2)));
    CHECK(sent["great_hall_door_bar_relay_1.Trigger"] == 1);
    run(2.0);
    CHECK(sent["greathall3.Open"] >= 1);
    CHECK(sent["greathall4.Open"] >= 1);
}

TEST_CASE("Scripted sequences integration: shot at, Barabus is not drawn off his script into a fight") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/ch_fulab_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    const sim::Player& player = world.spawn_player();
    world.advance(0.1);
    game::NpcCombat combat(fs);
    game::NpcActions actions(fs);
    std::mt19937 rng(3);
    const auto only = [&](std::string_view name) {
        const auto found = world.find_by_name(name);
        REQUIRE(found.size() == 1);
        return found.front();
    };
    const sim::EntityId barabus = only("Barabus"), guard = only("guard_1"), script = only("barabus_hack_1");
    const auto send = [&](sim::EntityId id, const char* input, const char* parameter = "") {
        world.fire_input(id, input, parameter, sim::kNoEntity, sim::kNoEntity);
    };
    // He takes no damage: a blow is nothing to him, whoever struck it.
    REQUIRE(world.entity(barabus)->number("invincible") == 1);
    combat.provoke(world, barabus, guard);
    CHECK_FALSE(combat.fighting(barabus));
    combat.provoke(world, barabus, player.id());
    CHECK_FALSE(combat.fighting(barabus));
    // As any other, he answers one.
    send(barabus, "MakeInvincible", "0");
    combat.provoke(world, barabus, guard);
    CHECK(combat.fighting(barabus));
    // The script that sends him to the servers (spawnflag 32) takes him out
    // of the fight, and no blow brings him back into it.
    REQUIRE_FALSE(dynamic_cast<const sim::ScriptedSequence&>(*world.entity(script)).interruptible());
    send(script, "BeginSequence");
    REQUIRE(dynamic_cast<const sim::Npc&>(*world.entity(barabus)).script() == script);
    world.advance(0.05);
    combat.update(world, actions, player, 0.05f, rng);
    CHECK_FALSE(combat.fighting(barabus));
    combat.provoke(world, barabus, guard);
    CHECK_FALSE(combat.fighting(barabus));
    // Let go, he fights again.
    send(script, "CancelSequence");
    REQUIRE(dynamic_cast<const sim::Npc&>(*world.entity(barabus)).script() == sim::kNoEntity);
    combat.provoke(world, barabus, guard);
    CHECK(combat.fighting(barabus));
}

TEST_CASE("Choreographed scenes integration: struck on his way to the door, the tutorial's Jack speaks and walks on; a scene with a part for the body takes it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto play = [&](const char* map, const char* name, std::size_t actor) {
        game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
        session.start(map);
        sim::World& world = session.world();
        const sim::EntityId id = world.find_by_name(name).front();
        const auto& scene = dynamic_cast<const sim::SceneEntity&>(*world.entity(id));
        REQUIRE(scene.scene());
        game::NpcActions actions(fs);
        game::ChoreoScenes choreo;
        bool walking = true;
        const auto run = [&](double seconds) {
            for (const double end = world.time() + seconds; world.time() < end - 1e-6;) {
                session.advance(0.05);
                const float t = static_cast<float>(world.time());
                choreo.update(world, actions, t, [&](sim::EntityId) { return walking; });
                actions.update(world, t);
            }
        };
        run(0.2);
        world.queue_input(name, "Start", "", 0, sim::kNoEntity, sim::kNoEntity);
        run(0.3);
        REQUIRE(scene.playing());
        const sim::EntityId who = scene.actors().at(actor);
        REQUIRE(who != sim::kNoEntity);
        CHECK(choreo.held(who));
        const bool on = choreo.walks_on(who);
        // There already, or stopped for a moment: still at his own doings.
        walking = false;
        run(0.2);
        CHECK(choreo.walks_on(who) == on);
        run(8.0);
        CHECK_FALSE(scene.playing());
        CHECK_FALSE(choreo.walks_on(who));
        return on;
    };
    CHECK(play("sp_tutorial_1", "logic_jack_hit_1001", 0));
    CHECK_FALSE(play("hw_luckystar_1", "killer_escapes", 0));
}
