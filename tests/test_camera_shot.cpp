#include "openbl/formats/camera_shot.hpp"
#include "openbl/game/camera.hpp"
#include "openbl/game/session.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>

using namespace openbl;

namespace {

bool near(const formats::Vec3& a, const formats::Vec3& b) {
    return std::abs(a[0] - b[0]) < 1e-3f && std::abs(a[1] - b[1]) < 1e-3f && std::abs(a[2] - b[2]) < 1e-3f;
}

} // namespace

TEST_CASE("Camera shots: points, constraints, bare vectors") {
    const auto shots = formats::parse_camera_shots(R"(CameraShotTable
{
	// A comment with [brackets, in] it.
	DialogDefault
	{
		End
		{
			"Position"		"DialogTarget"
			"AttachPos"		"Origin"
			"AttachType"		"Follow"
			"OffsetOrigin"		"[40, 0, 65]"
		}
		Target
		{
			Point1
			{
				"Position"	"DialogTarget"
				"AttachPos"	"Bone: Bip01 Head"
				"AttachType"	"None"
			}
		}
		CameraConstraints
		{
			"MoveSpeed"		"500"
			"MaxTurnRate"		"[60, 60, 60]"
			"FieldOfView"		"40"
			"DialogPOV"		"1"
		}
	}
	NPCFollowMove
	{
		Start
		{
			"Position"	"Named"
			"AttachType"	"FollowNoAngles"
			"OffsetOrigin"	[-60, 0, 72]
		}
	}
})");
    REQUIRE(shots.size() == 2);
    const formats::CameraShot& d = shots[0];
    CHECK(d.name == "DialogDefault");
    CHECK_FALSE(d.start);
    REQUIRE(d.end);
    CHECK(d.end->anchor == formats::ShotAnchor::DialogTarget);
    CHECK(d.end->attach == formats::ShotAttach::Follow);
    CHECK(d.end->offset == formats::Vec3{40.0f, 0.0f, 65.0f});
    REQUIRE(d.targets.size() == 1);
    CHECK(d.targets[0].attach_pos == "Bone: Bip01 Head");
    CHECK(d.targets[0].attach == formats::ShotAttach::None);
    CHECK(d.move_speed == 500.0f);
    CHECK(d.move_accel == 50.0f); // Not given: the DLL's.
    CHECK(d.angular_tolerance == formats::Vec3{1.0f, 1.0f, 1.0f});
    CHECK(d.max_turn_rate == formats::Vec3{60.0f, 60.0f, 60.0f});
    CHECK(d.fov == 40.0f);
    CHECK(d.dialog_pov);
    REQUIRE(shots[1].start);
    CHECK(shots[1].start->anchor == formats::ShotAnchor::Named);
    CHECK(shots[1].start->offset == formats::Vec3{-60.0f, 0.0f, 72.0f});
}

TEST_CASE("Camera shots: points, offsets and the time to arrive") {
    formats::ShotPoint follow{formats::ShotAnchor::DialogTarget, "Origin", formats::ShotAttach::Follow, {40, 10, 65}};
    // Follow: [forward, left, up] in the facing. Facing -X: forward -X, left -Y.
    CHECK(near(game::ShotCamera::place(follow, {{100, 0, 0}, 180.0f}), {60.0f, -10.0f, 65.0f}));
    // Facing +X: left is +Y.
    CHECK(near(game::ShotCamera::place(follow, {{0, 0, 0}, 0.0f}), {40.0f, 10.0f, 65.0f}));
    // None and FollowNoAngles: world axes, whatever the facing.
    formats::ShotPoint none = follow;
    none.attach = formats::ShotAttach::None;
    CHECK(near(game::ShotCamera::place(none, {{100, 0, 0}, 180.0f}), {140.0f, 10.0f, 65.0f}));
    none.attach = formats::ShotAttach::FollowNoAngles;
    CHECK(near(game::ShotCamera::place(none, {{100, 0, 0}, 90.0f}), {140.0f, 10.0f, 65.0f}));
    // From rest at 250 u/s^2 up to 500, 60 units: up to 122.5 u/s and down again.
    CHECK(game::ShotCamera::time_to_arrive(0.0f, 500.0f, 250.0f, 60.0f) == doctest::Approx(2.0f * std::sqrt(250.0f * 60.0f) / 250.0f));
    // Far enough to cruise: 2 s up over 500 units and 2 s down over 500,
    // 0.5 s at 500 over the 250 left.
    CHECK(game::ShotCamera::time_to_arrive(0.0f, 500.0f, 250.0f, 1250.0f) == doctest::Approx(4.5f));
    // Already braking.
    CHECK(game::ShotCamera::time_to_arrive(100.0f, 500.0f, 250.0f, 10.0f) == doctest::Approx(0.2f));
}

TEST_CASE("Camera shots: a camera moves from rest, turns within limits, holds, and leaves") {
    formats::CameraShot shot;
    shot.end = formats::ShotPoint{formats::ShotAnchor::DialogTarget, "Origin", formats::ShotAttach::Follow, {40, 0, 65}};
    shot.targets.push_back({formats::ShotAnchor::DialogTarget, "Bone: Bip01 Head", formats::ShotAttach::None, {}});
    shot.move_speed = 500.0f;
    shot.move_accel = 250.0f;
    shot.distance_tolerance = 5.0f;
    shot.angular_tolerance = {7.0f, 7.0f, 7.0f};
    shot.max_turn_rate = {60.0f, 60.0f, 60.0f};
    shot.sync_rotate_on_move = true;

    // An NPC at (100, 0, 0) facing the player, -X; its head at 64, moved by `head`.
    formats::Vec3 head{100, 0, 64};
    const game::ShotLocator locate = [&](const formats::ShotPoint& p) -> std::optional<game::ShotPlacement> {
        if (p.attach_pos == "Origin") {
            return game::ShotPlacement{{100, 0, 0}, 180.0f};
        }
        return game::ShotPlacement{head, 180.0f};
    };
    // From the eyes at (0, 0, 64) looking 30 degrees to the left.
    game::ShotCamera camera(shot, {{0, 0, 64}, 0.0f, 30.0f, 60.0f}, 30.0f);
    camera.update(0.1f, locate);
    CHECK(camera.view().fov == 30.0f);                         // Taken at once.
    CHECK(camera.view().position[0] == doctest::Approx(2.5f).epsilon(0.001)); // From rest: 25 u/s after 0.1 s.
    REQUIRE(camera.goal());
    CHECK(near(*camera.goal(), {60.0f, 0.0f, 65.0f}));
    float t = 0.1f;
    float turned_at = -1.0f;
    while (!camera.arrived() && t < 5.0f) {
        camera.update(1.0f / 60.0f, locate);
        t += 1.0f / 60.0f;
        if (turned_at < 0.0f && std::abs(camera.view().yaw) < 1.0f) {
            turned_at = t;
        }
    }
    // 60 units from rest: about a second, there within a unit.
    CHECK(t > 0.8f);
    CHECK(t < 1.3f);
    CHECK(std::abs(camera.view().position[0] - 60.0f) < 1.0f);
    // The turn spread over the move, finishing as it arrives.
    CHECK(turned_at > 0.6f);
    CHECK(std::abs(camera.view().yaw) < 1.0f);
    // The target is live, but the pitch settled at the start and holds
    // within the 7 degree tolerance: the look drifting to 1.4 degrees down on
    // the way in, then the head rising 2 units, leave it; 10 units more turn it.
    head = {100, 0, 66};
    for (int i = 0; i < 30; ++i) {
        camera.update(1.0f / 60.0f, locate);
    }
    const float held = camera.view().pitch;
    CHECK(std::abs(held) < 0.01f);
    head = {100, 0, 76};
    for (int i = 0; i < 120; ++i) {
        camera.update(1.0f / 60.0f, locate);
    }
    CHECK(camera.view().pitch > held + 5.0f);

    // A stealth kill's camera flies back.
    camera.leave({{0, 0, 64}, 5.0f, 10.0f, 60.0f}, false);
    CHECK(camera.returning());
    CHECK_FALSE(camera.reached());
    for (int i = 0; i < 300 && !camera.arrived(); ++i) {
        camera.update(1.0f / 60.0f, locate);
    }
    CHECK(camera.arrived());
    CHECK(camera.view().pitch == 5.0f);
    CHECK(camera.view().yaw == doctest::Approx(10.0f));
    CHECK(camera.view().fov == 60.0f);
    // A conversation's cuts.
    game::ShotCamera talk(shot, {{0, 0, 64}, 0.0f, 0.0f, 60.0f}, 30.0f);
    talk.update(0.5f, locate);
    talk.leave({{1, 2, 3}, 4.0f, 5.0f, 75.0f}, true);
    CHECK(talk.reached());
    CHECK(near(talk.view().position, {1.0f, 2.0f, 3.0f}));
    CHECK(talk.view().fov == 75.0f);
}

TEST_CASE("Camera shots: a None start freezes every point; AutoPositionFromTarget backs off") {
    formats::Vec3 head{100, 0, 64};
    const game::ShotLocator locate = [&](const formats::ShotPoint& p) -> std::optional<game::ShotPlacement> {
        if (p.anchor == formats::ShotAnchor::World) {
            return game::ShotPlacement{};
        }
        if (p.attach_pos == "Top") {
            return game::ShotPlacement{{100, 0, 72}, 0.0f};
        }
        if (p.attach_pos == "Bottom") {
            return game::ShotPlacement{{100, 0, 0}, 0.0f};
        }
        return game::ShotPlacement{head, 0.0f};
    };
    formats::CameraShot frozen;
    frozen.start = formats::ShotPoint{formats::ShotAnchor::World, "Origin", formats::ShotAttach::None, {0, 0, 64}};
    frozen.targets.push_back({formats::ShotAnchor::DialogTarget, "Bone: Bip01 Head", formats::ShotAttach::Follow, {}});
    game::ShotCamera camera(frozen, {}, 40.0f);
    camera.update(0.1f, locate);
    CHECK(camera.view().yaw == doctest::Approx(0.0f)); // Starts looking at the target.
    head = {100, 50, 64};
    for (int i = 0; i < 300; ++i) {
        camera.update(1.0f / 60.0f, locate);
    }
    CHECK(camera.view().yaw == doctest::Approx(0.0f)); // Its target stayed where it was.

    // Two targets, top and bottom: looks at their midpoint, backed off along
    // the line from it until the lower is in its field of view.
    formats::CameraShot wide;
    wide.end = formats::ShotPoint{formats::ShotAnchor::World, "Origin", formats::ShotAttach::None, {50, 0, 36}};
    wide.targets.push_back({formats::ShotAnchor::DialogTarget, "Top", formats::ShotAttach::Follow, {}});
    wide.targets.push_back({formats::ShotAnchor::DialogTarget, "Bottom", formats::ShotAttach::Follow, {}});
    wide.auto_position = true;
    wide.fov = 60.0f;
    game::ShotCamera back(wide, {}, 60.0f);
    back.update(0.01f, locate);
    REQUIRE(back.goal());
    // d = 36 (the bottom below the line), r = 36 / sin 30 = 72, sqrt(72^2 + 36^2).
    CHECK((*back.goal())[0] == doctest::Approx(100.0f - std::sqrt(72.0f * 72.0f + 36.0f * 36.0f)));
    CHECK((*back.goal())[2] == doctest::Approx(36.0f));
}

TEST_CASE("Camera shots: every shot file, and the shots NPCs name") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    const formats::CameraShot* d = session.camera_shot("DialogDefault");
    REQUIRE(d);
    CHECK(d->end->offset == formats::Vec3{40.0f, 0.0f, 65.0f});
    CHECK(d->fov == 40.0f);
    CHECK(d->move_accel == 250.0f);
    // By file, any case.
    const formats::CameraShot* woman = session.camera_shot("vdata/CameraShots/DialogDefaultWoman.txt");
    REQUIRE(woman);
    CHECK(woman->name == "DialogDefaultWoman");
    CHECK(woman->end->offset == formats::Vec3{40.0f, 0.0f, 61.0f});
    CHECK(session.camera_shot("DialogDefaultWoman") == woman);
    CHECK(session.camera_shot("vdata/CameraShots/Cabbie.txt")->end->offset == formats::Vec3{20.0f, 80.0f, 50.0f});
    // Names no file defines.
    CHECK(session.camera_shot("Chunk3") == d);
    CHECK(session.camera_shot("ChangDialog") == d);
    // The bare vectors.
    CHECK(session.camera_shot("NPCFollowMove")->start->offset == formats::Vec3{-60.0f, 0.0f, 72.0f});
    CHECK(session.camera_shot("Stealth_Kill_3"));
}
