#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/game/police.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/cops.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/script_host.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <string>

using namespace openbl;

namespace {

std::size_t cops_in(const sim::World& w) {
    return w.find_by_class("npc_VCop").size();
}

bool hidden(const sim::World& w, std::string_view name) {
    const auto ids = w.find_by_name(name);
    REQUIRE_FALSE(ids.empty());
    return w.entity(ids.front())->hidden();
}

} // namespace

TEST_CASE("Cops: how many a level brings") {
    CHECK(sim::CopResponse::cops_for(1) == 1);
    CHECK(sim::CopResponse::cops_for(2) == 1);
    CHECK(sim::CopResponse::cops_for(3) == 2);
    CHECK(sim::CopResponse::cops_for(5) == 4);
}

TEST_CASE("Cops integration: a crime seen in the hub brings the CopGenerator's cops after a few seconds") {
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
    sim::CopResponse& cops = w.cops();
    // Santa Monica: a safe area with a CopGenerator maker and an events_world
    // whose pursuit outputs unhide the backup cop timer.
    REQUIRE_FALSE(w.find_by_name("CopGenerator").empty());
    REQUIRE_FALSE(w.find_by_class("events_world").empty());
    const auto worldspawn = w.find_by_class("worldspawn");
    REQUIRE(w.entity(worldspawn.front())->number("safearea") == 1);
    const std::size_t before = cops_in(w);
    w.take_infobars();
    // A pedestrian saw a knife drawn (criminal 3): the Criminal_Violation
    // line, and a response due in 5 to 7.5 s.
    const sim::EntityId witness = w.find("pedestrian_male").front();
    const formats::Vec3 scene = player.feet();
    cops.witnessed(w, 3, witness, scene);
    REQUIRE(cops.due() >= w.time() + 5.0);
    CHECK(cops.due() <= w.time() + 7.5);
    CHECK(cops.due_level() == 3);
    CHECK_FALSE(w.take_infobars().empty());
    // A lesser act meanwhile changes nothing; a worse one raises it.
    cops.witnessed(w, 2, witness, scene);
    CHECK(cops.due_level() == 3);
    cops.witnessed(w, 4, witness, scene);
    CHECK(cops.due_level() == 4);
    w.advance(4.9);
    CHECK(cops_in(w) == before);
    w.advance(3.0);
    // Level 4: three cops, hating the player, sent to the scene.
    CHECK(cops.due() < 0);
    CHECK(cops_in(w) == before + 3);
    const auto spawned = cops.take_spawned();
    REQUIRE(spawned.size() == 3);
    for (const auto& s : spawned) {
        const sim::Entity* e = w.entity(s.cop);
        REQUIRE(e);
        CHECK(e->classname() == "npc_VCop");
        CHECK(std::string_view(e->value("player_reaction")).starts_with("D_HT"));
        CHECK(s.where[0] == scene[0]);
    }
    // Within the grace, another act of the same level brings nothing; a
    // higher one only the difference (level 6: five less three).
    cops.witnessed(w, 4, witness, scene);
    w.advance(8.0);
    CHECK(cops_in(w) == before + 3);
    cops.witnessed(w, 6, witness, scene);
    w.advance(8.0);
    CHECK(cops_in(w) == before + 5);
    CHECK(cops.take_spawned().size() == 2);
    // The grace over, a level 2 act brings its one.
    w.advance(31.0);
    cops.witnessed(w, 2, witness, scene);
    w.advance(8.0);
    CHECK(cops_in(w) == before + 6);
    // A cop sent to the scene runs there, heightened.
    game::NpcActions actions(gfs);
    game::NpcCombat combat(gfs);
    combat.reset(game::NavGraph::load(gfs, "sm_hub_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    const sim::EntityId cop = cops.take_spawned().front().cop;
    reactions.send(w, actions, cop, scene, 0.0f);
    CHECK(reactions.state(cop) == game::NpcReactions::State::Investigating);
    CHECK(reactions.alert_level(cop) == game::NpcReactions::kHeightened);
    CHECK(reactions.take_log().back().ends_with(" is sent to the scene"));
}

TEST_CASE("Cops integration: the pursuit mode's outputs and the heightened alert after it") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::CopResponse& cops = w.cops();
    // The map wires OnStartCopPursuitMode to unhide the backup cop timer and
    // OnEndCopPursuitMode to hide it again.
    REQUIRE(hidden(w, "backup_cop_timer"));
    using Mood = sim::SoundSchemes::Mood;
    CHECK(w.sound_schemes().mood() == Mood::Calm);
    cops.set_pursuing(w, 1);
    w.advance(0.1);
    CHECK_FALSE(hidden(w, "backup_cop_timer"));
    CHECK(cops.pursuing() == 1);
    CHECK_FALSE(cops.heightened());
    CHECK(w.sound_schemes().mood() == Mood::Combat); // The chase's music.
    cops.set_pursuing(w, 2);
    w.advance(0.1);
    CHECK_FALSE(hidden(w, "backup_cop_timer"));
    w.take_infobars();
    // The last cop gives up: the heightened alert, told, for 40 seconds.
    cops.set_pursuing(w, 0);
    w.advance(0.1);
    CHECK(hidden(w, "backup_cop_timer"));
    CHECK(cops.heightened());
    CHECK_FALSE(w.take_infobars().empty());
    CHECK(w.sound_schemes().mood() == Mood::Alert); // The alert's music.
    w.advance(39.0);
    CHECK(cops.heightened());
    w.advance(1.5);
    CHECK_FALSE(cops.heightened());
    CHECK_FALSE(w.take_infobars().empty());
    CHECK(w.sound_schemes().mood() == Mood::Calm);
    // Taken up again within the alert, the alert yields to the pursuit.
    cops.set_pursuing(w, 1);
    cops.set_pursuing(w, 0);
    CHECK(cops.heightened());
    cops.set_pursuing(w, 1);
    CHECK_FALSE(cops.heightened());
    // The hunters' pursuit is counted apart, with no alert of its own.
    cops.set_pursuing(w, 0);
    w.advance(45.0);
    CHECK_FALSE(cops.heightened());
    cops.set_hunting(w, 2);
    CHECK(cops.hunting() == 2);
    cops.set_hunting(w, 0);
    CHECK(cops.hunting() == 0);
    CHECK_FALSE(cops.heightened());
}

TEST_CASE("Cops integration: a wait area's cops come by the map's own hand; events_world's inputs") {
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
    sim::CopResponse& cops = w.cops();
    const sim::EntityId events = w.find_by_class("events_world").front();
    const sim::EntityId witness = w.find("pedestrian_male").front();
    const std::size_t before = cops_in(w);
    // SetCopWaitArea and SetCopGrace, as the scripts call them.
    REQUIRE(w.fire_input(events, "SetCopWaitArea", "1", witness, witness));
    REQUIRE(w.fire_input(events, "SetCopGrace", "20", witness, witness));
    const sim::EntityId map = w.find_by_class("worldspawn").front();
    CHECK(w.entity(map)->number("copwaitarea") == 1);
    CHECK(w.entity(map)->number("copwaitgrace") == 20);
    cops.witnessed(w, 3, witness, player.feet());
    w.advance(8.0);
    CHECK(cops_in(w) == before); // Nothing made here: OnCopsOutside and OnCopsComing told the map.
    CHECK(cops.coming());
    // SetSafeArea 0 makes a combat area: no law.
    REQUIRE(w.fire_input(events, "SetSafeArea", "0", witness, witness));
    CHECK(w.entity(w.find_by_class("worldspawn").front())->number("safearea") == 0);
    cops.witnessed(w, 5, witness, player.feet());
    CHECK(cops.due() < 0);
    REQUIRE(w.fire_input(events, "SetSafeArea", "2", witness, witness));
    CHECK(w.entity(w.find_by_class("worldspawn").front())->number("safearea") == 2);
    REQUIRE(w.fire_input(events, "SetNosferatuTolerant", "1", witness, witness));
    CHECK(w.entity(w.find_by_class("worldspawn").front())->number("nosferatu_tolerrant") == 1);
    CHECK(w.fire_input(events, "AIEnable", "1", witness, witness));
    // PlayEndCredits, the file in quotes as sp_epilogue gives it.
    CHECK_FALSE(w.take_credits());
    REQUIRE(w.fire_input(events, "PlayEndCredits", "\"vdata/System/credits.txt\"", witness, witness));
    CHECK(w.take_credits() == "vdata/System/credits.txt");
    CHECK_FALSE(w.take_credits());
}

TEST_CASE("Cops integration: a map that is a wait area tells its relay, and its cops wait outside") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    // By its own key (worldspawn's), which no script sets.
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_gallery_1");
    sim::World& w = session.world();
    sim::Player& player = w.spawn_player();
    const sim::EntityId relay = w.find_by_name("cops_relay").front();
    w.fire_input(w.find_by_class("events_world").front(), "SetSafeArea", "1", relay, relay);
    bool told = false;
    w.set_trace([&](const sim::TraceEntry& t) { told = told || (t.target == "cops_relay" && t.input == "Trigger"); });
    w.cops().witnessed(w, 3, relay, player.feet());
    w.advance(8.0);
    w.advance(0.1);
    CHECK(told);
    CHECK(w.cops().outside() == 2);
}

TEST_CASE("Cops integration: whom others kill is no crime of the player's") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    // la_hub_1's two gangs fight each other when they meet (the owner's
    // report: a Criminal Violation, far off, out of nowhere).
    const vfs::GameFileSystem fs(*dir);
    enum class By { Gang, Player, Follower, Nobody };
    for (const By by : {By::Gang, By::Player, By::Follower, By::Nobody}) {
        CAPTURE(static_cast<int>(by));
        game::Session session(fs, {});
        session.start("la_hub_1");
        sim::World& w = session.world();
        w.advance(0.1);
        const sim::EntityId witness = w.find_by_name("parking_guard").at(0), victim = w.find_by_name("jet_2").at(0);
        // (One of a squad, as the gangs are, follows nobody.)
        const sim::EntityId killer = w.find_by_name(by == By::Follower ? "Larry" : "shark_1").at(0);
        const formats::Vec3 at = w.player()->feet();
        w.entity(victim)->place(w, at, 0.0f);
        bool sees = false;
        for (float yaw = 0.0f; yaw < 360.0f && !sees; yaw += 30.0f) {
            const float a = yaw * 3.14159265f / 180.0f;
            w.entity(witness)->place(w, {at[0] - 100.0f * std::cos(a), at[1] - 100.0f * std::sin(a), at[2]}, yaw);
            sees = w.perception().sees_place(w, witness, {at[0], at[1], at[2] + 16.0f});
        }
        REQUIRE(sees);
        if (by == By::Follower) {
            w.fire_input(killer, "SetFollowerBoss", "!player", w.player()->id(), w.player()->id());
        }
        w.reactions().take();
        w.take_infobars();
        REQUIRE(w.hurt_npc(victim, 10000, 0,
                           by == By::Player   ? w.player()->id()
                           : by == By::Nobody ? sim::kNoEntity
                                              : killer));
        // It is where he lies, not where the map had put him.
        REQUIRE(w.reactions().static_acts().size() == 1);
        CHECK(w.reactions().static_acts().front().where[0] == doctest::Approx(at[0]).epsilon(0.01));
        // Who sees the body runs from it whoever killed him.
        const formats::Vec3 stand = w.entity(witness)->position();
        const float facing = w.entity(witness)->yaw();
        bool fled = false;
        for (int i = 0; i < 20 && !fled; ++i) {
            w.entity(witness)->place(w, stand, facing);
            w.advance(0.1);
            for (const sim::Reaction& r : w.reactions().take()) {
                fled = fled || (r.npc == witness && r.kind == sim::ReactionKind::Flee);
            }
        }
        CHECK(fled);
        CHECK((w.cops().due() >= 0) == (by != By::Gang));
        CHECK(w.take_infobars().empty() == (by == By::Gang));
    }
}

TEST_CASE("End credits integration: the epilogue's camera plays them") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_epilogue");
    sim::World& w = session.world();
    sim::Entity* camera = w.entity(w.find("explosion_cam_a").front());
    REQUIRE(camera);
    camera->fire_output(w, "OnReachedKeyframe", camera->id());
    w.advance(5.0); // It plays them 4 s after.
    const auto file = w.take_credits();
    REQUIRE(file);
    REQUIRE(gfs.read(*file));
}

TEST_CASE("Cops integration: the cops left waiting outside come along to the next map's landmark") {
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
    sim::CopResponse& cops = w.cops();
    const sim::EntityId events = w.find_by_class("events_world").front();
    const sim::EntityId witness = w.find("pedestrian_male").front();
    // A level 3 crime answered in a cop wait area: its two cops wait outside
    // (m_nCopsOutside, vampire.dll 0x1017ee80).
    REQUIRE(w.fire_input(events, "SetCopWaitArea", "1", witness, witness));
    cops.witnessed(w, 3, witness, player.feet());
    w.advance(8.0);
    REQUIRE(cops.coming());
    CHECK(cops.outside() == 2);
    w.request_level_change("sm_pawnshop_1", "nowhere");
    auto change = w.take_level_change();
    REQUIRE(change);
    CHECK(change->cops_outside == 2);
    CHECK_FALSE(change->cops_pursuing);
    CHECK(change->cop_alert_left < 0);

    // The landmark the player comes in by is told (0x1017f170).
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"(
{ "classname" "worldspawn" "safearea" "1" }
{ "classname" "info_landmark" "targetname" "mark" "origin" "0 0 0"
  "OnEnterMapHere" ",,,0,-1,here()," "OnSpawnNoCopCars" ",,,0,-1,none()," "OnSpawnOneCopCar" ",,,0,-1,one(),"
  "OnSpawnTwoCopCars" ",,,0,-1,two()," "OnCopsInPursuit" ",,,0,-1,pursuit()," "OnHeightenedAlert" ",,,0,-1,alert()," }
)");
    bool alert = false;
    const auto arrive = [&](sim::LevelChange c) {
        sim::RecordingScriptHost scripts;
        sim::World to(bsp, &scripts);
        to.set_rules(&session.rules());
        to.start(false);
        c.landmark = "mark";
        to.arrive(c, *player.character());
        to.advance(0);
        alert = to.cops().heightened();
        std::string out;
        for (const auto& call : scripts.calls) {
            out += call.statement + ";";
        }
        return out;
    };
    // One car for one or two cops, two for three or four.
    CHECK(arrive(*change) == "here();one();");
    CHECK_FALSE(alert);
    change->cops_outside = 3;
    CHECK(arrive(*change) == "here();two();");
    change->cops_outside = 5; // More than two cars' worth: none, as the original's switch has it.
    CHECK(arrive(*change) == "here();none();");
    // Cops that chased, and the alert that was on: both told, the alert kept.
    change->cops_outside = 0;
    change->cops_pursuing = true;
    change->cop_alert_left = 12;
    CHECK(arrive(*change) == "here();none();pursuit();alert();");
    CHECK(alert);
}

namespace {

// Santa Monica's street with everything that runs its police.
struct Beat {
    vfs::GameFileSystem gfs;
    game::Session session;
    sim::World& w;
    sim::Player& player;
    game::NpcActions actions;
    game::NpcCombat combat;
    game::NpcReactions reactions;
    game::Police police;
    std::mt19937 rng{5};
    float t = 0;
    sim::EntityId cop = sim::kNoEntity;
    std::vector<std::string> log;

    static game::Session& started(game::Session& s) {
        s.start("sm_hub_1");
        return s;
    }
    explicit Beat(const std::filesystem::path& game)
        : gfs(game), session(gfs, {}), w(started(session).world()), player(*w.player()), actions(gfs), combat(gfs) {
        combat.reset(game::NavGraph::load(gfs, "sm_hub_1"));
        reactions.reset(combat.graph());
        police.reset(w, combat.graph());
        cop = w.find("patrol_cop").front();
    }
    void run(float seconds, const std::function<bool()>& until = {}) {
        constexpr float kStep = 0.05f;
        for (const float end = t + seconds; t < end; t += kStep) {
            w.advance(kStep);
            combat.update(w, actions, player, t, rng); // (Its blows are nobody's here.)
            reactions.update(w, actions, combat, player, t, kStep, rng);
            police.update(w, actions, combat, reactions, t, rng, [](sim::EntityId) { return true; });
            actions.update(w, t);
            for (auto lines : {combat.take_log(), reactions.take_log()}) {
                log.insert(log.end(), lines.begin(), lines.end());
            }
            if (until && until()) {
                return;
            }
        }
    }
    // patrol_cop the only cop there (the other joins a chase he sees).
    void alone() {
        for (const sim::EntityId id : w.find_by_class("npc_VCop")) {
            if (id != cop) {
                w.remove(id);
            }
        }
    }
    bool said(std::string_view what) const {
        return std::any_of(log.begin(), log.end(),
                           [&](const std::string& l) { return l.find(what) != std::string::npos; });
    }
    bool hates(sim::EntityId id) const { return sim::player_disposition(*w.entity(id)) == sim::Disposition::Hate; }
    // The player in front of NPC `id`, which looks at them.
    void face(sim::EntityId id) {
        sim::Entity* e = w.entity(id);
        const formats::Vec3 at = e->position();
        for (const float degrees : {0.0f, 180.0f, 90.0f, -90.0f}) {
            const float yaw = (e->yaw() + degrees) * 3.14159265f / 180.0f;
            for (const float d : {80.0f, 60.0f, 48.0f}) {
                if (player.teleport(w, {at[0] + d * std::cos(yaw), at[1] + d * std::sin(yaw), at[2]})) {
                    e->face(w, e->yaw() + degrees);
                    return;
                }
            }
        }
        FAIL("no room before it");
    }
    // The player to the node farthest from NPC `id` and from where they are.
    void hide(sim::EntityId id) {
        const formats::Vec3 at = w.entity(id)->position();
        std::vector<formats::Vec3> nodes = combat.graph()->nodes();
        const formats::Vec3 here = player.feet();
        const auto off = [&](const formats::Vec3& n) {
            return std::min(std::hypot(n[0] - at[0], n[1] - at[1]), std::hypot(n[0] - here[0], n[1] - here[1]));
        };
        std::sort(nodes.begin(), nodes.end(),
                  [&](const formats::Vec3& a, const formats::Vec3& b) { return off(a) > off(b); });
        for (const formats::Vec3& n : nodes) {
            if (player.teleport(w, n)) {
                return;
            }
        }
        FAIL("nowhere to hide");
    }
};

} // namespace

TEST_CASE("Police integration: the player is wanted by every cop for a while, and none comes while hunters chase") {
    const auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Beat b(*game);
    sim::CopResponse& cops = b.w.cops();
    b.hide(b.cop);
    b.run(0.1f);
    CHECK_FALSE(cops.wanted(b.w.time()));
    CHECK_FALSE(b.hates(b.cop));
    // A response's cops made: the one who was there hates the player too,
    // for 30 s, his own relationship as it was.
    const std::string own(b.w.entity(b.cop)->value("player_reaction"));
    const sim::EntityId witness = b.w.find("pedestrian_male").front();
    // While hunters chase the player: the line, and no cops asked for.
    cops.set_hunting(b.w, 1);
    b.w.take_infobars();
    cops.witnessed(b.w, 3, witness, b.player.feet());
    CHECK(cops.due() < 0);
    CHECK(b.w.take_infobars().size() == 1);
    cops.witnessed(b.w, 3, witness, b.player.feet());
    CHECK(b.w.take_infobars().empty()); // Not for each witness.
    cops.set_hunting(b.w, 0);
    cops.suspect(b.w.time());
    b.run(0.1f);
    CHECK(b.hates(b.cop));
    CHECK(b.w.entity(b.cop)->value("player_reaction") == own);
    b.run(29.5f);
    CHECK(b.hates(b.cop));
    b.run(1.0f);
    CHECK_FALSE(b.hates(b.cop));
}

TEST_CASE("Police integration: a cop struck fights at once, gives the player up and is neutral once the alert is over") {
    const auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Beat b(*game);
    sim::CopResponse& cops = b.w.cops();
    b.alone();
    b.face(b.cop);
    b.run(0.3f);
    REQUIRE_FALSE(b.combat.fighting(b.cop));
    b.combat.struck(b.w, b.cop, b.player.id());
    b.reactions.struck(b.w, b.actions, b.combat, b.cop, b.player.id(), b.t);
    REQUIRE(b.combat.fighting(b.cop));
    CHECK(b.reactions.take_log().back() == "patrol_cop attacks (struck)");
    b.run(0.2f);
    CHECK(cops.pursuing() == 1);
    CHECK(b.w.entity(b.cop)->value("player_reaction") == "D_HT 10");
    // Out of his sight for a minute: the chase over, the alert on, nobody's
    // own hatred left.
    // (He knows where they are for 2.5 s more: they move on after.)
    b.hide(b.cop);
    b.run(3.0f);
    b.hide(b.cop);
    b.run(75.0f, [&] { return cops.heightened(); });
    REQUIRE(cops.heightened());
    CHECK_FALSE(b.combat.fighting(b.cop));
    CHECK(b.w.entity(b.cop)->value("player_reaction") == "D_NU 10");
    CHECK(b.w.entity(b.cop)->number("was_hateful") == 1);
    // During the alert he fights on sight again.
    b.run(1.0f);
    CHECK(b.hates(b.cop));
    b.face(b.cop);
    b.run(2.0f, [&] { return b.combat.fighting(b.cop); });
    CHECK(b.combat.fighting(b.cop));
    CHECK_FALSE(cops.heightened());
    // Lost once more and the alert run out, he lets them pass.
    b.hide(b.cop);
    b.run(3.0f);
    b.hide(b.cop);
    b.run(75.0f, [&] { return cops.heightened(); });
    REQUIRE(cops.heightened());
    b.run(42.0f, [&] { return !cops.heightened(); });
    b.run(0.2f);
    REQUIRE_FALSE(cops.heightened());
    CHECK_FALSE(b.hates(b.cop));
    b.face(b.cop);
    b.run(3.0f);
    CHECK_FALSE(b.combat.fighting(b.cop));
}

TEST_CASE("Police integration: a cop with a gun may give up long before the minute is over") {
    const auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    for (const char* plan : {"percent_occluded_wait", "percent_occluded_cover"}) {
        CAPTURE(plan);
        Beat b(*game);
        b.alone();
        sim::Entity* cop = b.w.entity(b.cop);
        cop->set_value("additionalequipment", "item_w_glock_17c");
        for (const char* key : {"percent_occluded_wait", "percent_occluded_cover", "percent_occluded_walk",
                                "percent_occluded_flank", "percent_occluded_chase"}) {
            cop->set_value(key, std::string_view(key) == plan ? "100" : "0");
        }
        b.face(b.cop);
        b.run(0.3f);
        b.reactions.struck(b.w, b.actions, b.combat, b.cop, b.player.id(), b.t);
        REQUIRE(b.combat.fighting(b.cop));
        b.run(0.5f);
        b.hide(b.cop);
        const float from = b.t;
        b.run(40.0f, [&] { return !b.combat.fighting(b.cop); });
        CHECK_FALSE(b.combat.fighting(b.cop));
        CHECK(b.t - from < 35.0f);
        CHECK(b.said("patrol_cop gives up looking"));
        CHECK(b.w.cops().heightened());
    }
}

TEST_CASE("Police integration: a suspecting cop joins the chase that begins") {
    const auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Beat b(*game);
    b.face(b.cop);
    b.run(0.3f);
    b.w.reactions().take();
    b.w.criminal_act(2, -1, "test");
    b.run(0.3f);
    REQUIRE(b.reactions.state(b.cop) == game::NpcReactions::State::Suspicion);
    // Another cop somewhere takes up the chase.
    const sim::EntityId other = sim::spawn_from_maker(b.w, b.w.find_by_name("CopGenerator").front(), true);
    REQUIRE(other != sim::kNoEntity);
    b.combat.provoke(b.w, other);
    b.run(0.1f);
    CHECK(b.combat.fighting(b.cop));
    CHECK(b.said("patrol_cop attacks (the chase begins)"));
}

TEST_CASE("Police integration: a crime's cops come from out of sight, look about, and leave but for a few") {
    const auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Beat b(*game);
    const sim::EntityId witness = b.w.find("pedestrian_male").front();
    const formats::Vec3 scene = b.player.feet();
    const auto old = b.w.find_by_class("npc_VCop");
    b.w.cops().witnessed(b.w, 6, witness, scene);
    std::vector<sim::EntityId> made;
    b.run(8.0f, [&] {
        for (const sim::EntityId id : b.w.find_by_class("npc_VCop")) {
            if (std::find(old.begin(), old.end(), id) == old.end()) {
                made.push_back(id);
            }
        }
        return !made.empty();
    });
    REQUIRE(made.size() == 5);
    for (const sim::EntityId id : made) {
        const formats::Vec3 at = b.w.entity(id)->position();
        CHECK(std::hypot(at[0] - scene[0], at[1] - scene[1], at[2] - scene[2]) > 450.0f);
        CHECK(b.w.trace(b.player.eye(), {at[0], at[1], at[2] + 30.0f}, {0, 0, 0}, {0, 0, 0}, 0x2804091, b.player.id())
                  .fraction < 1.0f);
        for (const sim::EntityId other : made) {
            const formats::Vec3 o = b.w.entity(other)->position();
            CHECK((other == id || std::hypot(at[0] - o[0], at[1] - o[1]) > 30.0f));
        }
        CHECK(b.reactions.state(id) == game::NpcReactions::State::Investigating);
    }
    // Nobody at the scene.
    b.hide(made.front());
    const auto alive = [&] {
        return std::count_if(made.begin(), made.end(), [&](sim::EntityId id) {
            const sim::Entity* e = b.w.entity(id);
            return e && !e->removed();
        });
    };
    const auto most = 3 - std::min<std::ptrdiff_t>(3, static_cast<std::ptrdiff_t>(old.size()));
    b.run(300.0f, [&] { return alive() <= std::max<std::ptrdiff_t>(most, 2); });
    MESSAGE("after " << b.t << " s " << alive() << " of the five are left, " << old.size() << " were there before");
    CHECK(b.said("found nobody at the scene"));
    CHECK(b.said("wanders off"));
    CHECK(b.said("is gone, unseen"));
    CHECK(alive() < 5);
}
