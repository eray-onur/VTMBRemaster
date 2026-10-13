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
    CHECK(d.move_accel == 200.0f); // Not given: the how-to's.
    CHECK(d.max_turn_rate == formats::Vec3{60.0f, 60.0f, 60.0f});
    CHECK(d.fov == 40.0f);
    CHECK(d.dialog_pov);
    REQUIRE(shots[1].start);
    CHECK(shots[1].start->anchor == formats::ShotAnchor::Named);
    CHECK(shots[1].start->offset == formats::Vec3{-60.0f, 0.0f, 72.0f});
}

TEST_CASE("Camera shots: a camera flies to the shot, looks at its target, and back") {
    formats::CameraShot shot;
    shot.end = formats::ShotPoint{formats::ShotAnchor::DialogTarget, "Origin", formats::ShotAttach::Follow, {40, 0, 65}};
    shot.targets.push_back({formats::ShotAnchor::DialogTarget, "Bone: Bip01 Head", formats::ShotAttach::None, {}});
    shot.move_speed = 500.0f;
    shot.move_accel = 250.0f;
    shot.distance_tolerance = 5.0f;

    // An NPC at (100, 0, 0) facing the player, -X; its head at 64.
    const game::ShotLocator locate = [](const formats::ShotPoint& p) -> std::optional<game::ShotPlacement> {
        if (p.attach_pos == "Origin") {
            return game::ShotPlacement{{100, 0, 0}, 180.0f};
        }
        return game::ShotPlacement{{100, 0, 64}, 180.0f};
    };
    // Forward 40 of its facing, right 0: in front of its face.
    CHECK(near(game::ShotCamera::place(*shot.end, *locate(*shot.end)), {60.0f, 0.0f, 65.0f}));
    formats::ShotPoint right = *shot.end;
    right.offset = {0, 10, 0};
    const formats::Vec3 r = game::ShotCamera::place(right, {{0, 0, 0}, 0.0f}); // Facing +X: right is -Y.
    CHECK(r[1] == doctest::Approx(-10.0f));

    game::ShotCamera camera(shot, {{0, 0, 64}, 0.0f, 0.0f, 60.0f}, 30.0f);
    float t = 0.0f;
    while (!camera.arrived() && t < 5.0f) {
        camera.update(1.0f / 60.0f, locate);
        t += 1.0f / 60.0f;
    }
    // 60 units: under half a second, slowing all the way in.
    CHECK(t < 0.8f);
    CHECK(near(camera.view().position, {60.0f, 0.0f, 65.0f}));
    CHECK(camera.view().fov == 30.0f);
    CHECK(camera.view().yaw == doctest::Approx(0.0f));
    CHECK(camera.view().pitch == doctest::Approx(-std::atan2(1.0f, 40.0f) * 57.2958f).epsilon(0.01));

    camera.leave({{0, 0, 64}, 5.0f, 10.0f, 60.0f});
    CHECK(camera.returning());
    for (int i = 0; i < 300 && !camera.arrived(); ++i) {
        camera.update(1.0f / 60.0f, locate);
    }
    CHECK(camera.arrived());
    CHECK(camera.view().pitch == 5.0f);
    CHECK(camera.view().yaw == doctest::Approx(10.0f));
    CHECK(camera.view().fov == 60.0f);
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
