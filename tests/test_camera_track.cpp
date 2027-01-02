#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/map_fixes.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/scripted_sequences.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/camera_track.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/scripted.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <tuple>
#include <vector>

using namespace openbl;

namespace {

// A world of the map text, the inputs its outputs sent counted by
// "name.Input".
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
    void send(std::string_view name, std::string_view input, std::string_view parameter = {}) {
        world->queue_input(name, input, parameter, 0.0, sim::kNoEntity, sim::kNoEntity);
        world->advance(0.0);
    }
    void to(double time) { world->advance(time - world->time()); }
};

// sp_giovanni_5's shot: the camera from the doorway to the balcony in 3 s,
// what it looks at sinking to the pit's floor from 1 s to 8 s.
constexpr std::string_view kShot = R"MAP(
{ "classname" "worldspawn" }
{ "classname" "camera_track" "targetname" "Cam_1" "NextKey" "Cam_2" "TimeControl" "1" "MoveSpeed" "77.3" "MoveTime" "3"
  "PositionInterpolator" "1" "Corner" "1" "Pause" "0" "RateIn" "1" "RateOut" "1" "FocalLength" "28.2" "HoldAtEnd" "1"
  "origin" "568 68 316" "OnReachedKeyframe" "started,Trigger,,0,-1" "OnAnimationCompleted" "done,Trigger,,0,-1" }
{ "classname" "camera_keyframe" "targetname" "Cam_2" "TimeControl" "1" "MoveSpeed" "64" "MoveTime" "0" "Corner" "1"
  "Pause" "6" "RateIn" "0" "RateOut" "1" "FocalLength" "28.2" "origin" "336 68 316"
  "OnReachedKeyframe" "reached,Trigger,,0,-1" "OnLeavingKeyframe" "left,Trigger,,0,-1" }
{ "classname" "camera_track" "targetname" "Cam_Tar_1" "NextKey" "Cam_Tar_2" "TimeControl" "1" "MoveTime" "7" "Corner" "1"
  "Pause" "1" "RateIn" "1" "RateOut" "0" "FocalLength" "28.2" "HoldAtEnd" "1" "origin" "-60 68 316" }
{ "classname" "camera_keyframe" "targetname" "Cam_Tar_2" "TimeControl" "1" "MoveTime" "0" "Corner" "1" "Pause" "1"
  "RateIn" "0" "RateOut" "1" "FocalLength" "28.2" "origin" "-60 68 68" }
)MAP";

} // namespace

TEST_CASE("Camera tracks: the lens, the easing and the spline") {
    using sim::CameraKey;
    CHECK(CameraKey::fov_of(28.2f) == doctest::Approx(74.0).epsilon(0.001));
    CHECK(CameraKey::fov_of(8.0f) == 170.0f);
    CHECK(CameraKey::fov_of(100000.0f) == 2.0f);
    // Steady, eased both ways, and leaving at speed to arrive at rest.
    CHECK(CameraKey::ease(0.5f, 1, 1) == doctest::Approx(0.5));
    CHECK(CameraKey::ease(0.25f, 0, 0) == doctest::Approx(3 * 0.0625 - 2 * 0.015625));
    CHECK(CameraKey::ease(0.5f, 1, 0) == doctest::Approx(0.625));
    CHECK(CameraKey::ease(1.0f, 1, 0) == doctest::Approx(1.0));
    // Through the middle keys at its ends; between two corners not a line.
    CHECK(CameraKey::spline(0, 1, 2, 3, 0.0f) == doctest::Approx(1.0));
    CHECK(CameraKey::spline(0, 1, 2, 3, 1.0f) == doctest::Approx(2.0));
    CHECK(CameraKey::spline(0, 1, 2, 3, 0.5f) == doctest::Approx(1.5));
    CHECK(CameraKey::spline(0, 0, 1, 1, 0.25f) == doctest::Approx(0.125 + 1.5 * 0.0625 - 0.015625));
}

TEST_CASE("Camera tracks: a position and a target track, their outputs, the restore") {
    Stage s(kShot);
    CHECK_FALSE(s.world->camera_override());
    s.send("Cam_1", "PlayAsCameraPosition");
    s.send("Cam_Tar_1", "PlayAsCameraTarget");
    auto view = s.world->camera_override();
    REQUIRE(view);
    REQUIRE(view->position);
    REQUIRE(view->target);
    CHECK((*view->position)[0] == doctest::Approx(568));
    CHECK((*view->target)[2] == doctest::Approx(316));
    CHECK(view->fov == doctest::Approx(74.0).epsilon(0.001));
    CHECK(view->weight == 1.0f);
    CHECK(s.sent["started.Trigger"] == 1); // The track's own key, as it starts.
    CHECK(s.world->camera_plays(s.id("Cam_1"), false));
    CHECK_FALSE(s.world->camera_plays(s.id("Cam_1"), true));

    // Half way in time: 0.625 of the way by its rates, 0.654 on the spline.
    s.to(1.5);
    view = s.world->camera_override();
    CHECK((*view->position)[0] == doctest::Approx(568 - 232 * 0.654297).epsilon(0.0001));
    CHECK((*view->position)[2] == doctest::Approx(316));
    // The target has held a second and just set off.
    CHECK((*view->target)[2] < 316.0f);
    CHECK((*view->target)[2] > 300.0f);
    CHECK(s.sent["reached.Trigger"] == 0);
    s.to(2.99);
    CHECK(s.sent["reached.Trigger"] == 0);
    s.to(3.0);
    CHECK(s.sent["reached.Trigger"] == 1); // On arrival, before its pause.
    CHECK(s.sent["left.Trigger"] == 0);
    s.to(4.5); // The target half way: eased both ways, half the drop.
    view = s.world->camera_override();
    CHECK((*view->position)[0] == doctest::Approx(336));
    CHECK((*view->target)[2] == doctest::Approx(192));
    s.to(8.9);
    CHECK(s.sent["done.Trigger"] == 0);
    s.to(9.01);
    CHECK(s.sent["left.Trigger"] == 1);
    CHECK(s.sent["done.Trigger"] == 1);
    CHECK(s.sent["reached.Trigger"] == 1);
    // Held at its end.
    s.to(12.0);
    view = s.world->camera_override();
    REQUIRE(view);
    CHECK((*view->position)[0] == doctest::Approx(336));
    CHECK((*view->target)[2] == doctest::Approx(68));

    // Only the position track gives the camera back.
    s.send("Cam_Tar_1", "RestoreCameraToPlayerControl");
    CHECK(s.world->camera_override());
    s.send("Cam_1", "RestoreCameraToPlayerControl", "0.5");
    view = s.world->camera_override();
    REQUIRE(view);
    CHECK(view->weight == doctest::Approx(1.0));
    s.to(12.25);
    CHECK(s.world->camera_override()->weight == doctest::Approx(0.5));
    s.to(12.6);
    CHECK_FALSE(s.world->camera_override());
    CHECK_FALSE(s.world->camera_plays(s.id("Cam_1"), false));
}

TEST_CASE("Camera tracks: once one has cut, the other's cuts come up to a tenth of a second early") {
    // Both cut at 1 s (the target a little later) and at 3, and the
    // position once more at 5, its target standing.
    constexpr std::string_view kTwo = R"MAP(
{ "classname" "worldspawn" }
{ "classname" "camera_track" "targetname" "p0" "NextKey" "p1" "TimeControl" "1" "MoveTime" "0" "Pause" "1" "HoldAtEnd" "1" "origin" "0 0 0" }
{ "classname" "camera_keyframe" "targetname" "p1" "NextKey" "p2" "TimeControl" "1" "MoveTime" "0" "Pause" "2" "origin" "100 0 0" }
{ "classname" "camera_keyframe" "targetname" "p2" "NextKey" "p3" "TimeControl" "1" "MoveTime" "0" "Pause" "2" "origin" "200 0 0" }
{ "classname" "camera_keyframe" "targetname" "p3" "TimeControl" "1" "MoveTime" "0" "Pause" "1" "origin" "300 0 0" }
{ "classname" "camera_track" "targetname" "t0" "NextKey" "t1" "TimeControl" "1" "MoveTime" "0" "Pause" "1.06" "HoldAtEnd" "1" "origin" "0 0 10" }
{ "classname" "camera_keyframe" "targetname" "t1" "NextKey" "t2" "TimeControl" "1" "MoveTime" "0" "Pause" "2" "origin" "0 0 20" }
{ "classname" "camera_keyframe" "targetname" "t2" "TimeControl" "1" "MoveTime" "0" "Pause" "9" "origin" "0 0 30" }
)MAP";
    const auto cuts = [&](std::string map, std::string_view target) {
        Stage s(kTwo);
        s.world->set_map_name(std::move(map));
        s.send("p0", "PlayAsCameraPosition");
        if (!target.empty()) {
            s.send(target, "PlayAsCameraTarget");
        }
        std::vector<double> at[2];
        float x = 0, z = 10;
        for (int i = 1; i <= 600; ++i) {
            s.to(i * 0.01);
            const auto view = s.world->camera_override();
            if (view->position && (*view->position)[0] != x) {
                x = (*view->position)[0];
                at[0].push_back(s.world->time());
            }
            if (view->target && (*view->target)[2] != z) {
                z = (*view->target)[2];
                at[1].push_back(s.world->time());
            }
        }
        return std::pair{at[0], at[1]};
    };
    const auto [p, t] = cuts("sp_theatre", "t0");
    REQUIRE(p.size() == 3);
    REQUIRE(t.size() == 2);
    CHECK(p[0] == doctest::Approx(1.0).epsilon(0.011));
    CHECK(t[0] == doctest::Approx(p[0]).epsilon(0.011)); // With it, not at 1.06.
    CHECK(p[1] == doctest::Approx(p[0] + 1.9).epsilon(0.011));
    CHECK(t[1] == doctest::Approx(p[1]).epsilon(0.011));
    CHECK(p[2] == doctest::Approx(p[1] + 1.9).epsilon(0.011));
    // The one map whose tracks keep their times, and a track on its own.
    const auto [q, u] = cuts("sp_endsequences_b", "t0");
    REQUIRE(q.size() == 3);
    REQUIRE(u.size() == 2);
    CHECK(q[2] == doctest::Approx(5.0).epsilon(0.003));
    CHECK(u[1] == doctest::Approx(3.06).epsilon(0.005));
    const auto [alone, none] = cuts("sp_theatre", "");
    REQUIRE(alone.size() == 3);
    CHECK(none.empty());
    CHECK(alone[2] == doctest::Approx(5.0).epsilon(0.003));
}

TEST_CASE("Camera tracks: the camera leaves Ming Xiao before she is gone, in the Kuei-jin's ending") {
    // sp_endsequences_b's way on her face: 6 s in the game's map, 5 in the
    // Unofficial Patch's, which is left alone. The cuts after it stay.
    for (const auto& [shipped, way, face] : {std::tuple{"6", "5.6", "4.4"}, std::tuple{"5", "5", "4"}}) {
        CAPTURE(shipped);
        formats::BspFile bsp;
        std::string text = R"({ "classname" "worldspawn" })";
        for (const std::string role : {"camera", "target"}) {
            text += "\n{ \"classname\" \"camera_keyframe\" \"targetname\" \"kueijin_" + role + "_y\" \"MoveTime\" \"" +
                    shipped + "\" }\n{ \"classname\" \"camera_keyframe\" \"targetname\" \"kueijin_" + role +
                    "_z2\" \"Pause\" \"4\" }";
        }
        bsp.set_entities(formats::parse_bsp_entity_pairs(text));
        game::apply_map_fixes("sp_endsequences_b", bsp);
        for (const std::size_t n : {1, 3}) {
            CHECK(bsp.entity_pairs[n].back().second == way);
            CHECK(bsp.entity_pairs[n + 1].back().second == face);
        }
    }
}

TEST_CASE("Camera tracks integration: the Embrace's and the courtroom's cuts come as the original's footage has them") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    // sp_theatre's four long tracks: with both of a pair playing, the cuts
    // come at 0.980 of the times they come at with one alone.
    const vfs::GameFileSystem gfs(*game);
    for (const std::string pair : {"embrace", "courtroom"}) {
        CAPTURE(pair);
        // Until the map itself starts what comes after the Embrace.
        const int seconds = pair == "courtroom" ? 160 : 57;
        const std::string number = pair == "courtroom" ? "_1" : "";
        const auto cuts = [&](bool both) {
            game::Session session(gfs, {});
            session.start("sp_theatre");
            sim::World& w = session.world();
            const sim::EntityId any = w.find_by_class("worldspawn").front();
            w.fire_input(w.find_by_name(pair + "_camera" + number).front(), "PlayAsCameraPosition", "", any, any);
            if (both) {
                w.fire_input(w.find_by_name(pair + "_target" + number).front(), "PlayAsCameraTarget", "", any, any);
            }
            const double start = w.time();
            std::vector<double> at;
            std::optional<formats::Vec3> last;
            for (int i = 0; i < seconds * 60; ++i) {
                w.advance(1.0 / 60);
                const auto view = w.camera_override();
                if (!view || !view->position) {
                    continue;
                }
                const formats::Vec3 p = *view->position;
                if (last && std::hypot(p[0] - (*last)[0], p[1] - (*last)[1], p[2] - (*last)[2]) > 25) {
                    at.push_back(w.time() - start);
                }
                last = p;
            }
            return at;
        };
        const auto alone = cuts(false), together = cuts(true);
        REQUIRE(alone.size() >= 10);
        REQUIRE(together.size() >= alone.size()); // Those that come within the time.
        CHECK(together[alone.size() - 1] / alone.back() == doctest::Approx(0.980).epsilon(0.004));
    }
}

TEST_CASE("Camera tracks: camera_kill removes the tracks and the map's cameras, and the view is the player's") {
    // As Prelude I's funeral is left: a first shot whose last key starts the
    // next, a restore sent to the track that does not play yet, and
    // camera_kill.
    constexpr std::string_view kMap = R"MAP(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "camera_track" "targetname" "opening" "NextKey" "opening_2" "TimeControl" "1" "MoveTime" "20" "Corner" "1"
  "RateIn" "1" "RateOut" "1" "FocalLength" "28.2" "HoldAtEnd" "1" "origin" "0 0 300" }
{ "classname" "camera_keyframe" "targetname" "opening_2" "TimeControl" "1" "MoveTime" "1" "Corner" "1" "RateIn" "1"
  "RateOut" "1" "FocalLength" "28.2" "origin" "0 100 300" "OnReachedKeyframe" "scene,PlayAsCameraPosition,,6,-1" }
{ "classname" "camera_track" "targetname" "scene" "TimeControl" "1" "MoveTime" "1" "Corner" "1" "RateIn" "1"
  "RateOut" "1" "FocalLength" "28.2" "HoldAtEnd" "1" "origin" "50 0 100" }
{ "classname" "camera_track" "targetname" "focus" "TimeControl" "1" "MoveTime" "1" "Corner" "1" "RateIn" "1"
  "RateOut" "1" "FocalLength" "28.2" "HoldAtEnd" "1" "origin" "0 300 0" }
{ "classname" "camera_cinematic" "targetname" "cam" "shotname" "vdata/CameraShots/NPCFollow.txt" "origin" "0 0 0" }
{ "classname" "camera_cinematic" "targetname" "idle" "shotname" "vdata/CameraShots/Once.txt" "origin" "0 0 0" }
)MAP";
    Stage s(kMap);
    sim::Player& player = s.world->spawn_player();
    s.send("opening", "PlayAsCameraPosition");
    s.send("focus", "PlayAsCameraTarget");
    s.to(5.0);
    s.send("scene", "RestoreCameraToPlayerControl"); // Not the track that has the view: nothing.
    REQUIRE(s.world->camera_override());
    CHECK(s.world->camera_plays(s.id("opening"), false));
    s.send("cam", "StartShot");
    REQUIRE(s.world->cinematic_shot());
    CHECK(player.immobile);

    s.world->kill_cameras();
    CHECK_FALSE(s.world->camera_override());
    CHECK_FALSE(s.world->cinematic_shot());
    CHECK_FALSE(player.immobile);
    CHECK(s.world->find_by_class("camera_track").empty());
    CHECK(s.world->find_by_class("camera_cinematic").empty());
    CHECK(s.world->find_by_class("camera_keyframe").size() == 1); // The keys stay.
    // The dead track comes to no key, so nothing starts the next shot.
    s.to(60.0);
    CHECK_FALSE(s.world->camera_override());

    // A track removed by itself has its role no more; the other keeps the view.
    Stage t(kShot);
    t.send("Cam_1", "PlayAsCameraPosition");
    t.send("Cam_Tar_1", "PlayAsCameraTarget");
    t.send("Cam_1", "Kill");
    const auto view = t.world->camera_override();
    REQUIRE(view);
    CHECK_FALSE(view->position);
    CHECK(view->target);
    t.send("Cam_Tar_1", "Kill");
    CHECK_FALSE(t.world->camera_override());
}

TEST_CASE("Camera tracks: speeds, cuts, a chain's end, coming from the player's view; saved and loaded") {
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "camera_track" "targetname" "run" "NextKey" "k1" "TimeControl" "0" "MoveSpeed" "100" "Corner" "1"
  "HoldAtEnd" "0" "FromPlayerTime" "2" "origin" "0 0 0" "OnAnimationCompleted" "done,Trigger,,0,-1" }
{ "classname" "camera_keyframe" "targetname" "k1" "NextKey" "k2" "TimeControl" "1" "MoveTime" "0.03" "MoveSpeed" "50"
  "Corner" "0" "origin" "200 0 0" "OnReachedKeyframe" "at1,Trigger,,0,-1" }
{ "classname" "camera_keyframe" "targetname" "k2" "TimeControl" "1" "Pause" "1" "Corner" "0" "origin" "200 300 0"
  "OnReachedKeyframe" "at2,Trigger,,0,-1" }
{ "classname" "camera_track" "targetname" "alone" "HoldAtEnd" "1" "Pause" "2" "origin" "5 5 5"
  "OnLeavingKeyframe" "left,Trigger,,0,-1" }
)MAP");
    // A cut: its 0.03 s are spent standing at the next key, both ends corners.
    const auto& k1 = dynamic_cast<const sim::CameraKey&>(*s.world->entity(s.id("k1")));
    const auto& k2 = dynamic_cast<const sim::CameraKey&>(*s.world->entity(s.id("k2")));
    CHECK(k1.move_time() == 0.0f);
    CHECK(k1.corner());
    CHECK(k2.corner());
    CHECK(k2.pause() == doctest::Approx(1.03));

    s.send("run", "PlayAsCameraPosition");
    auto view = s.world->camera_override();
    REQUIRE(view);
    CHECK_FALSE(view->target); // No target track: as the player looks.
    CHECK(view->weight == 0.0f);
    s.to(1.0);
    view = s.world->camera_override();
    CHECK(view->weight == doctest::Approx(0.5)); // Not quite half way in from the player's view.
    // 200 units at 100 a second (the next key a corner): half way in time.
    CHECK((*view->position)[0] == doctest::Approx(200 * (0.25 + 0.375 - 0.125)));
    CHECK(s.sent["at1.Trigger"] == 0);

    // Saved here and loaded onto a fresh world of the map.
    formats::KvNode saved;
    s.world->save_state(saved);
    Stage loaded(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "camera_track" "targetname" "run" "NextKey" "k1" "TimeControl" "0" "MoveSpeed" "100" "Corner" "1"
  "HoldAtEnd" "0" "FromPlayerTime" "2" "origin" "0 0 0" "OnAnimationCompleted" "done,Trigger,,0,-1" }
{ "classname" "camera_keyframe" "targetname" "k1" "NextKey" "k2" "TimeControl" "1" "MoveTime" "0.03" "MoveSpeed" "50"
  "Corner" "0" "origin" "200 0 0" "OnReachedKeyframe" "at1,Trigger,,0,-1" }
{ "classname" "camera_keyframe" "targetname" "k2" "TimeControl" "1" "Pause" "1" "Corner" "0" "origin" "200 300 0"
  "OnReachedKeyframe" "at2,Trigger,,0,-1" }
{ "classname" "camera_track" "targetname" "alone" "HoldAtEnd" "1" "Pause" "2" "origin" "5 5 5"
  "OnLeavingKeyframe" "left,Trigger,,0,-1" }
)MAP");
    loaded.world->load_state(saved);
    for (Stage* w : {&s, &loaded}) {
        CAPTURE(w == &loaded);
        w->sent.clear();
        REQUIRE(w->world->camera_override());
        CHECK(w->world->camera_override()->weight == doctest::Approx(0.5));
        w->to(2.0);
        CHECK(w->sent["at1.Trigger"] == 1);
        CHECK(w->sent["at2.Trigger"] == 1); // The cut: reached in the same instant.
        CHECK((*w->world->camera_override()->position)[1] == doctest::Approx(300));
        CHECK(w->world->camera_override()->weight == 1.0f);
        w->to(3.0);
        CHECK(w->sent["done.Trigger"] == 0);
        // The chain ends after the last key's pause; not held, the camera
        // is the player's again.
        w->to(3.05);
        CHECK(w->sent["done.Trigger"] == 1);
        CHECK_FALSE(w->world->camera_override());
    }

    // A track of one key: left after its pause; played again it starts over.
    s.send("alone", "PlayAsCameraTarget");
    view = s.world->camera_override();
    REQUIRE(view);
    CHECK_FALSE(view->position); // No position track: from the player's eyes.
    CHECK((*view->target)[0] == doctest::Approx(5));
    s.to(s.world->time() + 2.0);
    CHECK(s.sent["left.Trigger"] == 1);
    s.send("alone", "PlayAsCameraTarget");
    s.to(s.world->time() + 2.0);
    CHECK(s.sent["left.Trigger"] == 2);
    // A keyframe is no track: it takes none of the inputs.
    CHECK_FALSE(s.world->fire_input(s.id("k1"), "PlayAsCameraPosition", "", sim::kNoEntity, sim::kNoEntity));
}

TEST_CASE("The player's controller NPC: made, followed, scripted, removed") {
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" "angles" "0 90 0" }
{ "classname" "events_player" "targetname" "events_player" }
{ "classname" "scripted_sequence" "targetname" "perch" "m_iszEntity" "!playercontroller" "m_fMoveTo" "4"
  "m_flRadius" "512" "spawnflags" "13024" "origin" "300 40 16" "angles" "0 180 0" }
{ "classname" "scripted_sequence" "targetname" "self" "m_iszEntity" "!player" "m_fMoveTo" "4" "origin" "9 9 9" }
{ "classname" "point_teleport" "targetname" "tp" "target" "!playercontroller" "origin" "-50 -60 8" "angles" "0 45 0" }
{ "classname" "logic_relay" "targetname" "poke" "OnTrigger" "!playercontroller,Kill,,0,-1" }
)MAP");
    sim::World& world = *s.world;
    sim::Player& player = world.spawn_player();
    player.set_value("model", "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl");
    const formats::Vec3 start = player.feet();
    auto& perch = dynamic_cast<sim::ScriptedSequence&>(*world.entity(s.id("perch")));

    // Without one, !playercontroller is nobody: not the player.
    CHECK(world.player_controller() == sim::kNoEntity);
    s.send("poke", "Trigger");
    CHECK_FALSE(player.removed());
    s.send("tp", "Teleport");
    CHECK(player.feet()[0] == start[0]);
    s.send("perch", "BeginSequence");
    CHECK(perch.npc() == sim::kNoEntity);

    s.send("events_player", "CreateControllerNPC");
    const sim::EntityId npc = world.player_controller();
    REQUIRE(npc != sim::kNoEntity);
    const sim::Entity* e = world.entity(npc);
    CHECK(e->classname() == "npc_VPlayerController");
    CHECK(e->targetname() == "playercontroller");
    CHECK(e->hidden()); // Never drawn: the player's body is.
    CHECK(e->value("model") == player.value("model"));
    CHECK(e->position()[0] == doctest::Approx(start[0]));
    CHECK(dynamic_cast<const sim::Npc*>(e) != nullptr);
    s.send("events_player", "CreateControllerNPC"); // The one there is.
    CHECK(world.player_controller() == npc);

    // The player's commands are dropped.
    sim::UserCommand cmd;
    cmd.forward = 1;
    cmd.yaw = 0;
    player.move(world, cmd, 0.1f);
    CHECK(player.feet()[0] == start[0]);
    CHECK(player.feet()[2] == start[2]);

    // A script for it takes it as any NPC, and the player goes where it is put.
    s.send("self", "BeginSequence"); // The player itself is no NPC.
    CHECK(dynamic_cast<sim::ScriptedSequence&>(*world.entity(s.id("self"))).npc() == sim::kNoEntity);
    s.to(world.time() + 1.0); // The perch looks again each second.
    CHECK(perch.npc() == npc);
    CHECK(player.feet()[0] == doctest::Approx(300));
    CHECK(player.feet()[1] == doctest::Approx(40));
    CHECK(player.feet()[2] == doctest::Approx(16));
    CHECK(player.facing() == doctest::Approx(180));
    // A teleport of it takes the player along.
    s.send("tp", "Teleport");
    CHECK(player.feet()[0] == doctest::Approx(-50));
    CHECK(player.facing() == doctest::Approx(45));

    // RemoveDisciplines leaves it; saved and loaded, it is still the player's.
    s.send("events_player", "RemoveDisciplines");
    CHECK(world.player_controller() == npc);
    formats::KvNode saved;
    world.save_state(saved);
    CHECK(formats::number_of(saved, "controller", -1.0) == npc);

    // Removed: the player stays where it stood, and walks again.
    s.send("events_player", "RemoveControllerNPC");
    CHECK(world.player_controller() == sim::kNoEntity);
    CHECK(world.entity(npc)->removed());
    CHECK(player.feet()[0] == doctest::Approx(-50));
    const float y = player.feet()[1];
    for (int i = 0; i < 5; ++i) {
        player.move(world, cmd, 0.1f);
    }
    CHECK(player.feet()[0] > -50.0f);
    s.send("perch", "CancelSequence");

    // ImmobilizePlayer: it does not walk until MobilizePlayer.
    s.send("events_player", "ImmobilizePlayer");
    player.launch({0, 0, 0});
    const float x = player.feet()[0];
    for (int i = 0; i < 5; ++i) {
        player.move(world, cmd, 0.1f);
    }
    CHECK(player.feet()[0] == doctest::Approx(x).epsilon(0.0001));
    CHECK(player.feet()[1] == doctest::Approx(y));
    s.send("events_player", "MobilizePlayer");
    CHECK_FALSE(player.immobile);

    // RemoveDisciplinesNow takes a controller away with the rest.
    s.send("events_player", "CreateControllerNPC");
    CHECK(world.player_controller() != sim::kNoEntity);
    CHECK(world.player_controller() != npc);
    s.send("events_player", "RemoveDisciplinesNow");
    CHECK(world.player_controller() == sim::kNoEntity);
}

TEST_CASE("The player's controller NPC integration: made or teleported over the floor, it stands on it, and the player") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("hw_cemetery_1");
    sim::World& world = session.world();
    REQUIRE(world.player());
    sim::Player& player = *world.player();
    world.advance(0.1);
    constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                   sim::contents::Moveable | sim::contents::PlayerClip;
    const auto over_floor = [&] {
        const formats::Vec3 p = player.feet();
        return p[2] - world.trace({p[0], p[1], p[2] + 2.0f}, {p[0], p[1], p[2] - 200.0f}, {-12, -12, 0}, {12, 12, 72}, kMask,
                                  player.id(), world.player_controller())
                          .end[2];
    };
    const formats::Vec3 start = player.feet();
    // Caught in the middle of a jump (the warrens' Tzimisce scene).
    REQUIRE(player.teleport(world, {start[0], start[1], start[2] + 40.0f}));
    REQUIRE(world.create_player_controller() != sim::kNoEntity);
    CHECK(std::abs(over_floor()) < 2.5f);
    // Romero's end: its mark is some units over the grass.
    const auto mark = world.find_by_name("end_teleport_player");
    REQUIRE(!mark.empty());
    world.fire_input(mark.front(), "Teleport", "", sim::kNoEntity, sim::kNoEntity);
    CHECK(player.feet()[0] == doctest::Approx(1450.62f));
    CHECK(std::abs(over_floor()) < 2.5f);
}

TEST_CASE("The player's controller NPC integration: put on a script's mark over the floor, it comes down") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("hw_warrens_3");
    sim::World& world = session.world();
    REQUIRE(world.player());
    world.advance(0.1);
    // By the door, for the script looks 512 units round its mark (and the
    // map has made a controller as it loaded, which holds the player).
    world.remove_player_controller();
    REQUIRE(world.player()->teleport(world, {700.0f, 2795.0f, -724.0f}));
    REQUIRE(world.create_player_controller() != sim::kNoEntity);
    const auto script = world.find_by_name("Shot1_player_sequence");
    REQUIRE(!script.empty());
    world.fire_input(script.front(), "BeginSequence", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.2);
    const formats::Vec3 p = world.player()->feet();
    const formats::Vec3 mark = world.entity(script.front())->position();
    CHECK(p[0] == doctest::Approx(mark[0]));
    CHECK(p[2] == doctest::Approx(-728.97f).epsilon(0.0001)); // The floor.
    CHECK(mark[2] > p[2] + 2.0f);
}

// The trial's end: its last camera key unhides a trigger_changelevel that
// covers the whole map, while the trial's controller holds the player still.
// The held player touches it at its next step, as the original's
// CBasePlayer::PhysicsSimulate ends each tick in PhysicsTouchTriggers.
TEST_CASE("Scenes integration: the trial ends in the tutorial, the player held by its controller") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("sp_theatre");
    sim::World& world = session.world();
    sim::Player& player = *world.player();

    world.queue_input("controller", "CreateControllerNPC", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.0);
    REQUIRE(world.player_controller() != sim::kNoEntity);
    world.queue_input("tutorial_change", "ScriptUnhide", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.0);
    CHECK_FALSE(world.take_level_change()); // Shown, it touches nothing itself.

    player.move(world, sim::UserCommand{}, 0.1f);
    const auto change = world.take_level_change();
    REQUIRE(change);
    CHECK(change->map == "sp_tutorial_1");
    CHECK(change->landmark == "tutorial");
}

// The whole of sp_giovanni_5: the doorway's shot, the brothers' words, the
// fight's beginning and its end.
TEST_CASE("Scenes integration: the Chang brothers' chamber, from the doorway to the truck") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("sp_giovanni_5");
    session.advance(0.1);
    sim::World& world = session.world();
    sim::Player& player = world.spawn_player();
    const sim::EntityId claw = world.find_by_name("Chang").front();
    const sim::EntityId blade = world.find_by_name("ChangBrosBlade").front();
    CHECK(player.quest_state("Giovanni") < 3);

    // Through the doorway: the trigger starts the shot.
    sim::UserCommand cmd;
    cmd.forward = 1;
    cmd.yaw = 180;
    REQUIRE(player.teleport(world, {640, 68, 258}));
    double started = -1;
    for (int i = 0; i < 100 && started < 0; ++i) {
        player.move(world, cmd, 0.05f);
        world.update_touches();
        session.advance(0.05);
        if (world.camera_override()) {
            started = world.time();
        }
    }
    REQUIRE(started >= 0);
    CHECK(player.quest_state("Giovanni") == 3); // foundSarcophagusRoom().
    // The award is told before the quest (footage of the original): its
    // description as a line, its points, then the log.
    {
        std::vector<std::string> told;
        for (const auto& m : world.take_infobars()) {
            told.push_back(m.text);
        }
        REQUIRE(told.size() == 3);
        CHECK(told[0] == "Found the Sarcophagus room");
        CHECK(told[1] == "Experience Rewarded: 2");
        CHECK(told[2] == "Quest Log Updated");
    }
    REQUIRE(world.player_controller() != sim::kNoEntity);
    const formats::Vec3 stopped = player.feet();
    CHECK(stopped[0] > 500.0f);
    // Stopped in its tracks: it stands, it does not keep running on the spot.
    CHECK(player.velocity()[0] == 0.0f);
    // The player's keys do nothing now.
    player.move(world, cmd, 0.1f);
    CHECK(player.feet()[0] == stopped[0]);
    CHECK_FALSE(session.dialogue());
    auto view = world.camera_override();
    REQUIRE(view->position);
    REQUIRE(view->target);
    CHECK((*view->position)[0] > 500.0f);

    // Three seconds on the camera is over the balcony's mark: the player is
    // put there, and the brothers speak.
    while (world.time() < started + 3.2) {
        session.advance(0.05);
    }
    view = world.camera_override();
    REQUIRE(view);
    CHECK((*view->position)[0] == doctest::Approx(336));
    CHECK(player.feet()[0] == doctest::Approx(336));
    CHECK(player.feet()[1] == doctest::Approx(68));
    CHECK(player.facing() == doctest::Approx(180));
    REQUIRE(session.dialogue());
    CHECK(session.dialogue()->npc() == claw);
    CHECK(world.entity(claw)->talks()); // Not yet an enemy.
    CHECK(session.dialogue()->npc_line() == 1); // The file has no starting condition.
    CHECK(session.dialogue()->npc_text().starts_with("Kindred!"));
    CHECK_FALSE(world.entity(world.find_by_name("trig_from_4").front())->hidden());

    // The camera goes back to the player under the conversation.
    while (world.time() < started + 9.3) {
        session.advance(0.05);
    }
    CHECK_FALSE(world.camera_override());
    CHECK(world.player_controller() != sim::kNoEntity);

    // Every way through the conversation ends in the fight.
    for (int i = 0; i < 12 && session.dialogue(); ++i) {
        game::Dialogue& d = *session.dialogue();
        if (d.waits()) {
            d.continue_();
        } else {
            d.choose(0);
        }
    }
    CHECK_FALSE(session.dialogue());
    session.advance(0.1);
    CHECK(session.scripts().eval("G.Story_State") == "65");
    CHECK(world.player_controller() == sim::kNoEntity);
    CHECK(world.entity(claw)->value("player_reaction") == "D_HT 6");
    // There is no talking to him now: no mouth icon, no conversation.
    CHECK_FALSE(world.entity(claw)->talks());
    CHECK_FALSE(world.use_icon(claw));
    CHECK_FALSE(session.start_dialogue(claw));
    CHECK(world.entity(blade)->value("player_reaction") == "D_HT 6");
    CHECK(world.entity(world.find_by_name("trig_from_4").front())->hidden()); // No way back up.
    // The player has the controls again, on the balcony.
    const float x = player.feet()[0];
    CHECK(x == doctest::Approx(336));
    for (int i = 0; i < 4; ++i) {
        player.move(world, cmd, 0.05f);
    }
    CHECK(player.feet()[0] < x - 5.0f);

    // Both dead: the quest moves on, and the truck waits outside.
    world.hurt_npc(blade, 100000.0f, 0, player.id());
    session.advance(0.1);
    CHECK(player.quest_state("Giovanni") == 3);
    world.take_infobars();
    world.hurt_npc(claw, 100000.0f, 0, player.id());
    session.advance(0.1);
    CHECK(player.quest_state("Giovanni") == 4); // killedChangs().
    {
        std::vector<std::string> told;
        for (const auto& m : world.take_infobars()) {
            told.push_back(m.text);
        }
        REQUIRE(told.size() == 4);
        CHECK(told[1] == "Experience Rewarded: 3");
        CHECK(told[2] == "Quest Log Updated");
        CHECK(told[3] == "Quest Complete");
    }
    // gio5_changDefeated() 4 s on: ChangeMap fades the screen to black over
    // its 3 s, then the map changes: 7 s from the last death.
    const double died = world.time();
    CHECK(world.screen_fade() == 0.0f);
    bool changed = false;
    float black = 0;
    for (int i = 0; i < 160 && !changed; ++i) {
        if (world.time() < died + 3.9) {
            CHECK(world.screen_fade() == 0.0f);
        } else if (world.time() > died + 4.1) {
            CHECK(world.screen_fade() >= black); // Ever blacker.
            black = world.screen_fade();
        }
        changed = session.advance(0.05);
    }
    CHECK(changed);
    CHECK(black > 0.9f);
    CHECK(session.map() == "sp_giovanni_1");
}

TEST_CASE("Camera tracks: an NPC as the target, its body or its head, crossed to over a fade") {
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "camera_track" "targetname" "cam" "TimeControl" "1" "MoveTime" "0" "Corner" "1" "Pause" "10"
  "FocalLength" "28.2" "HoldAtEnd" "1" "origin" "0 0 100" }
{ "classname" "camera_track" "targetname" "look" "TimeControl" "1" "MoveTime" "0" "Corner" "1" "Pause" "10"
  "FocalLength" "28.2" "HoldAtEnd" "1" "origin" "500 500 500" }
{ "classname" "npc_VPedestrian" "targetname" "walker" "origin" "200 0 8" }
{ "classname" "npc_VPedestrian" "targetname" "other" "origin" "0 300 8" }
)MAP");
    sim::World& world = *s.world;
    // A position track alone: the camera looks as the player looks.
    s.send("cam", "PlayAsCameraPosition");
    REQUIRE(world.camera_override());
    CHECK_FALSE(world.camera_override()->target);
    // Its body: the middle of its hull, 36 units up, wherever it goes.
    s.send("walker", "SetBodyAsCameraTarget");
    auto view = world.camera_override();
    REQUIRE(view->target);
    CHECK(*view->target == formats::Vec3{200, 0, 44});
    CHECK((*view->position)[2] == 100);
    world.entity(s.id("walker"))->place(world, {260, 40, 8}, 0);
    CHECK(*world.camera_override()->target == formats::Vec3{260, 40, 44});
    // Its head, at once.
    s.send("walker", "SetHeadAsCameraTarget");
    CHECK(*world.camera_override()->target == formats::Vec3{260, 40, 72});
    // Another's head over two seconds: half way in time, half way between.
    s.send("other", "FadeHeadAsCameraTarget", "2");
    CHECK(*world.camera_override()->target == formats::Vec3{260, 40, 72});
    s.to(world.time() + 1.0);
    view = world.camera_override();
    CHECK((*view->target)[0] == doctest::Approx(130));
    CHECK((*view->target)[1] == doctest::Approx(170));
    s.to(world.time() + 1.0);
    CHECK(*world.camera_override()->target == formats::Vec3{0, 300, 72});
    // Saved and loaded, it is its head still.
    formats::KvNode saved;
    world.save_state(saved);
    world.load_state(saved);
    CHECK(*world.camera_override()->target == formats::Vec3{0, 300, 72});
    // A target track takes the role from it; the restore gives all back.
    s.send("look", "PlayAsCameraTarget");
    CHECK(*world.camera_override()->target == formats::Vec3{500, 500, 500});
    s.send("other", "SetBodyAsCameraTarget");
    s.send("cam", "RestoreCameraToPlayerControl");
    CHECK_FALSE(world.camera_override());

    // From the player's view, alone: the view comes to it over the fade.
    s.send("walker", "FadeBodyAsCameraTarget", "1");
    view = world.camera_override();
    REQUIRE(view);
    CHECK_FALSE(view->position);
    CHECK(view->weight == 0.0f);
    s.to(world.time() + 0.5);
    CHECK(world.camera_override()->weight == doctest::Approx(0.5f));
}

TEST_CASE("Scenes integration: Mercurio's way home, the camera on the player's body") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("sm_hub_1");
    session.advance(0.1);
    sim::World& world = session.world();
    sim::Player& player = *world.player();
    for (const sim::EntityId relay : world.find_by_name("mercurio_apartment_relay")) {
        world.fire_input(relay, "Trigger", {}, player.id(), player.id());
    }
    session.advance(0.2);
    CHECK_FALSE(world.camera_override()); // 0.3 s after the trigger, both.
    session.advance(0.2);
    REQUIRE(world.player_controller() != sim::kNoEntity);
    // The shot: from up the street (mercurio_camera_start), at the middle
    // of the player's body as their puppet walks to its mark.
    auto view = world.camera_override();
    REQUIRE(view);
    REQUIRE(view->position);
    REQUIRE(view->target);
    CHECK(*view->position == formats::Vec3{-1676, -2212, 16});
    const formats::Vec3 feet = world.entity(world.player_controller())->position();
    CHECK((*view->target)[0] == doctest::Approx(feet[0]));
    CHECK((*view->target)[1] == doctest::Approx(feet[1]));
    CHECK((*view->target)[2] == doctest::Approx(feet[2] + 36.0f));
    CHECK(world.camera_plays(world.find_by_name("mercurio_camera_start").front(), false));
}

// A map's camera_cinematic: StartShot gives it the view and holds the
// player, its keys naming what the shot's points follow; EndShot lets go.
TEST_CASE("Map cameras: started, its entities found, the player held; ended, saved and loaded") {
    constexpr std::string_view kMap = R"MAP(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "camera_cinematic" "targetname" "cam" "shotname" "vdata/CameraShots/NPCFollow.txt" "startent" "cam"
  "endent" "!player" "target1" "WALKER" "spawnflags" "3" "origin" "10 20 30" }
{ "classname" "camera_cinematic" "targetname" "once" "shotname" "vdata/CameraShots/Once.txt" "target2" "nobody"
  "spawnflags" "4" "origin" "0 0 0" }
{ "classname" "info_target" "targetname" "walker" "origin" "50 0 0" }
{ "classname" "info_target" "targetname" "walker" "origin" "60 0 0" }
{ "classname" "logic_relay" "targetname" "relay" "OnTrigger" "cam,StartShot,,0,-1" }
)MAP";
    Stage s(kMap);
    sim::World& world = *s.world;
    sim::Player& player = world.spawn_player();
    CHECK_FALSE(world.cinematic_shot());

    std::uint64_t serial = world.shot_serial();
    s.send("relay", "Trigger");
    REQUIRE(world.cinematic_shot());
    CHECK(world.shot_serial() != serial);
    const sim::World::CinematicShot shot = *world.cinematic_shot();
    CHECK(shot.camera == s.id("cam"));
    CHECK(shot.shot == "vdata/CameraShots/NPCFollow.txt");
    CHECK(shot.named[0] == s.id("cam"));
    CHECK(shot.named[1] == player.id());
    CHECK(shot.named[2] == world.find_by_name("walker").front()); // The first of the name, any case.
    CHECK(shot.named[3] == sim::kNoEntity);
    CHECK(shot.draw_player); // Spawnflag 2.
    CHECK(player.immobile);

    // Saved under the shot and loaded onto a fresh world of the map.
    formats::KvNode saved;
    world.save_state(saved);
    Stage loaded(kMap);
    loaded.world->load_state(saved);
    REQUIRE(loaded.world->player());
    REQUIRE(loaded.world->cinematic_shot());
    CHECK(loaded.world->cinematic_shot()->camera == shot.camera);
    CHECK(loaded.world->cinematic_shot()->shot == shot.shot);
    CHECK(loaded.world->cinematic_shot()->named == shot.named);
    CHECK(loaded.world->cinematic_shot()->draw_player);
    CHECK(loaded.world->player()->immobile);

    // Ended: the player goes free; a camera without spawnflag 4 stays.
    serial = world.shot_serial();
    s.send("cam", "EndShot");
    CHECK_FALSE(world.cinematic_shot());
    CHECK(world.shot_serial() != serial);
    CHECK_FALSE(player.immobile);
    CHECK_FALSE(world.entity(s.id("cam"))->removed());

    // One taking over from another; ended, the one with spawnflag 4 is
    // removed. A name nobody has is left unfollowed.
    s.send("cam", "StartShot");
    s.send("once", "StartShot");
    REQUIRE(world.cinematic_shot());
    CHECK(world.cinematic_shot()->camera == s.id("once"));
    CHECK(world.cinematic_shot()->named[3] == sim::kNoEntity);
    CHECK_FALSE(world.cinematic_shot()->draw_player);
    const sim::EntityId once = s.id("once");
    s.send("once", "EndShot");
    CHECK_FALSE(world.cinematic_shot());
    CHECK(world.entity(once)->removed());

    // A shot that cannot start (the session finds no such shot) gives the
    // player's legs back as they were: held already, they stay held.
    player.immobile = true;
    s.send("cam", "StartShot");
    REQUIRE(world.cinematic_shot());
    world.cancel_shot();
    CHECK_FALSE(world.cinematic_shot());
    CHECK(player.immobile);
    player.immobile = false;
    s.send("cam", "StartShot");
    world.cancel_shot();
    CHECK_FALSE(player.immobile);
    // Scripts call the inputs as methods (camera.StartShot()).
    CHECK(world.fire_input(s.id("cam"), "StartShot", "", sim::kNoEntity, sim::kNoEntity));
    CHECK(player.immobile);
    // A conversation's end takes the player's camera, whatever it is, and
    // lets the player go (vampire.dll 0x10178400).
    world.drop_shot();
    CHECK_FALSE(world.cinematic_shot());
    CHECK_FALSE(player.immobile);
}

// VV off to her office (hw_vesuvius_1's VV_failsafe-logic): the shot that
// follows her holds the player, so she cannot be talked to on her way; her
// touching the trigger at the top ends it.
TEST_CASE("Map cameras integration: VV's walk to her office holds the player under her shot") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("hw_vesuvius_1");
    session.advance(0.1);
    sim::World& world = session.world();
    sim::Player& player = *world.player();
    const sim::EntityId vv = world.find_by_name("VV").front();
    game::NpcActions actions(fs);
    const auto graph = game::NavGraph::load(fs, "hw_vesuvius_1");
    game::ScriptedSequences scripted;
    scripted.reset(graph ? &*graph : nullptr);

    world.queue_input("VV_failsafe-logic", "Trigger", "", 0.0, player.id(), player.id());
    session.advance(0.05);
    REQUIRE(world.cinematic_shot());
    CHECK(world.cinematic_shot()->camera == world.find_by_name("VV_cam").front());
    CHECK(world.cinematic_shot()->shot == "vdata/CameraShots/NPCFollow.txt");
    CHECK(world.cinematic_shot()->named[2] == vv); // target1 "vv".
    CHECK(world.cinematic_shot()->draw_player);
    CHECK(player.immobile);
    CHECK(session.camera_shot(world.cinematic_shot()->shot, true));

    // VV_to_Office walks her across the floor and up the stairs.
    double ended = -1;
    float highest = world.entity(vv)->position()[2];
    for (int i = 0; i < 1200 && ended < 0; ++i) {
        session.advance(0.05);
        const float t = static_cast<float>(world.time());
        scripted.update(world, actions, t, 0.05f);
        actions.update(world, t);
        highest = std::max(highest, world.entity(vv)->position()[2]);
        if (!world.cinematic_shot()) {
            ended = world.time();
        } else {
            CHECK(player.immobile);
        }
    }
    MESSAGE("VV's shot ended at " << ended << ", VV as high as " << highest);
    REQUIRE(ended >= 0);
    CHECK_FALSE(player.immobile);
    CHECK(highest > -60.0f); // On the stairs.
}

// A shot the game does not have: the original makes no camera and holds
// nobody (vampire.dll 0x10070780); the session drops it. (Every shot the
// shipped maps name is there: hw_sinbin_1's hacking camera, renamed here.)
TEST_CASE("Map cameras integration: a shot that is not there does not start") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("hw_sinbin_1");
    session.advance(0.1);
    sim::World& world = session.world();
    const sim::EntityId cam = world.find_by_name("peeper_3_event_hack_camera").front();
    CHECK(session.camera_shot(world.entity(cam)->value("shotname"), true));
    world.entity(cam)->set_value("shotname", "vdata/CameraShots/NoSuchShot.txt");
    world.queue_input("peeper_3_event_hack_camera", "StartShot", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    session.advance(0.05);
    CHECK_FALSE(world.cinematic_shot());
    CHECK_FALSE(world.player()->immobile);
}
