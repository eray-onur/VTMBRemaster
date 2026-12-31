#include "openbl/formats/camera_shot.hpp"
#include "openbl/game/camera.hpp"
#include "openbl/game/session.hpp"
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
    // The client's time to arrive, as coded (values from a transcription of 0x100010f0).
    CHECK(game::ShotCamera::time_to_arrive(0.0f, 500.0f, 250.0f, 27.52f) == doctest::Approx(0.17641f).epsilon(0.0005));
    CHECK(game::ShotCamera::time_to_arrive(100.0f, 500.0f, 250.0f, 10.0f) == doctest::Approx(0.4f));
    CHECK(game::ShotCamera::time_to_arrive(0.0f, 500.0f, 250.0f, 2000.0f) == doctest::Approx(6.0f));
    CHECK(game::ShotCamera::time_to_arrive(50.0f, 500.0f, 250.0f, 60.0f) == doctest::Approx(0.3739f).epsilon(0.0005));
    // AutoPositionFromTarget, either order of the targets.
    const formats::Vec3 back = game::ShotCamera::auto_position({100, 0, 50}, {0, 0, 50}, {0, 0, 80}, {0, 0, 20}, 75.0f);
    CHECK(back[0] == doctest::Approx(57.694f).epsilon(0.0005));
    CHECK(back[2] == doctest::Approx(50.0f));
    CHECK(near(game::ShotCamera::auto_position({100, 0, 50}, {0, 0, 50}, {0, 0, 20}, {0, 0, 80}, 75.0f), back));
}

namespace {

// DialogDefault's constraints; the end point and the target where a locator puts them.
formats::CameraShot dialog_shot() {
    formats::CameraShot shot;
    shot.end = formats::ShotPoint{formats::ShotAnchor::DialogTarget, "Origin", formats::ShotAttach::None, {}};
    shot.targets.push_back({formats::ShotAnchor::DialogTarget, "Bone: Bip01 Head", formats::ShotAttach::None, {}});
    shot.move_speed = 500.0f;
    shot.move_accel = 250.0f;
    shot.turn_accel = 30.0f;
    shot.max_turn_rate = {60.0f, 60.0f, 60.0f};
    shot.distance_tolerance = 5.0f;
    shot.angular_tolerance = {10.0f, 10.0f, 10.0f};
    shot.fov = 40.0f;
    shot.sync_rotate_on_move = true;
    return shot;
}

} // namespace

// Expected values from a transcription of client.dll's C_BaseCineCamera
// (MOVE 0x10001fe0, TURN 0x10001d40) stepped at 0.01 s.
TEST_CASE("Camera shots: moving from rest, turning in step with the move, as the original's client does") {
    formats::Vec3 goal{100, 0, 65}, look{140, 0, 65};
    const game::ShotLocator locate = [&](const formats::ShotPoint& p, game::ShotSlot) -> std::optional<game::ShotPlacement> {
        return game::ShotPlacement{p.attach_pos == "Origin" ? goal : look, 0.0f};
    };
    game::ShotCamera camera(dialog_shot(), {{0, 0, 65}, 0.0f, 0.0f, 59.86f}, 40.0f);
    CHECK_FALSE(camera.arrived());
    camera.update(0.01f, locate);
    CHECK(camera.view().fov == 40.0f); // Taken at once.
    CHECK(camera.view().position[0] == doctest::Approx(0.025f));
    for (int i = 1; i < 10; ++i) {
        camera.update(0.01f, locate);
    }
    CHECK(camera.view().position[0] == doctest::Approx(1.375f));
    for (int i = 10; i < 50; ++i) {
        camera.update(0.01f, locate);
    }
    CHECK(camera.view().position[0] == doctest::Approx(31.875f).epsilon(0.0001));
    int steps = 50;
    while (!camera.arrived() && steps < 400) {
        camera.update(0.01f, locate);
        ++steps;
    }
    CHECK(steps == 113);
    CHECK(camera.view().position[0] == doctest::Approx(99.35f).epsilon(0.0005)); // There within a unit.
    CHECK(camera.reached());
    REQUIRE(camera.goal());
    CHECK(near(*camera.goal(), goal));
    // The same at any frame rate: half a second in frames of 1/30 s is the 50 steps.
    game::ShotCamera slow(dialog_shot(), {{0, 0, 65}, 0.0f, 0.0f, 59.86f}, 40.0f);
    for (int i = 0; i < 15; ++i) {
        slow.update(1.0f / 30.0f, locate);
    }
    CHECK(slow.view().position[0] == doctest::Approx(31.875f).epsilon(0.05)); // A step either way.
    // Once there it holds: the goal 4 units on is let be, 6 units on followed.
    goal = {104, 0, 65};
    for (int i = 0; i < 200; ++i) {
        camera.update(0.01f, locate);
    }
    CHECK(camera.view().position[0] == doctest::Approx(99.35f).epsilon(0.0005));
    goal = {106, 0, 65};
    for (int i = 0; i < 400; ++i) {
        camera.update(0.01f, locate);
    }
    CHECK(camera.view().position[0] > 105.0f);

    // A look point off to the left: the yaw spread over the move.
    goal = {100, 0, 65};
    look = {140, 40, 65};
    game::ShotCamera turning(dialog_shot(), {{0, 0, 65}, 0.0f, 0.0f, 59.86f}, 40.0f);
    const std::pair<int, float> yaws[] = {{1, 0.8875f}, {10, 5.9329f}, {30, 10.4746f}, {60, 14.0417f}, {113, 34.2612f}};
    int n = 0;
    for (const auto& [at, yaw] : yaws) {
        for (; n < at; ++n) {
            turning.update(0.01f, locate);
        }
        CAPTURE(at);
        CHECK(turning.view().yaw == doctest::Approx(yaw).epsilon(0.001));
    }
    CHECK(turning.arrived());
    for (; n < 400; ++n) {
        turning.update(0.01f, locate);
    }
    CHECK(turning.view().yaw == doctest::Approx(44.0022f).epsilon(0.001)); // Settled within a degree of 44.54.
}

// client.dll 0x100019a0: the view model under a shot only with its
// DrawViewmodel, and only while the camera is not moving (special-case.txt's
// Intrusion, the lockpick's: no hands until the camera reaches the lock).
TEST_CASE("Camera shots: the view model drawn only with DrawViewmodel, and not while the camera moves") {
    const formats::Vec3 goal{100, 0, 65}, look{140, 0, 65};
    const game::ShotLocator locate = [&](const formats::ShotPoint& p, game::ShotSlot) -> std::optional<game::ShotPlacement> {
        return game::ShotPlacement{p.attach_pos == "Origin" ? goal : look, 0.0f};
    };
    formats::CameraShot shot = dialog_shot();
    shot.draw_viewmodel = true;
    game::ShotCamera camera(shot, {{0, 0, 65}, 0.0f, 0.0f, 59.86f}, 40.0f);
    CHECK(camera.draws_view_model()); // At rest before it sets off.
    camera.update(0.01f, locate);
    CHECK_FALSE(camera.draws_view_model()); // Moving: 2.5 units a second already.
    int steps = 1;
    while (!camera.arrived() && steps < 400) {
        CHECK_FALSE(camera.draws_view_model());
        camera.update(0.01f, locate);
        ++steps;
    }
    REQUIRE(camera.arrived());
    CHECK(camera.draws_view_model()); // There: its speed zeroed.
    // Without DrawViewmodel (a conversation's shot), never.
    game::ShotCamera talk(dialog_shot(), {{0, 0, 65}, 0.0f, 0.0f, 59.86f}, 40.0f);
    CHECK_FALSE(talk.draws_view_model());
    for (int i = 0; i < 400; ++i) {
        talk.update(0.01f, locate);
    }
    REQUIRE(talk.arrived());
    CHECK_FALSE(talk.draws_view_model());
}

TEST_CASE("Camera shots: a standing camera turns within its limits and holds") {
    // A map's shot, as the original's (a conversation's comes back: below).
    formats::CameraShot shot;
    shot.targets.push_back({formats::ShotAnchor::Named, "Origin", formats::ShotAttach::None, {}});
    shot.turn_accel = 30.0f;
    shot.max_turn_rate = {90.0f, 90.0f, 90.0f};
    shot.angular_tolerance = {7.0f, 7.0f, 7.0f};
    float bearing = 45.0f;
    const game::ShotLocator locate = [&](const formats::ShotPoint&, game::ShotSlot) -> std::optional<game::ShotPlacement> {
        return game::ShotPlacement{{100.0f * std::cos(bearing / 57.29578f), 100.0f * std::sin(bearing / 57.29578f), 0}, 0};
    };
    game::ShotCamera camera(shot, {{0, 0, 0}, 0.0f, 0.0f, 75.0f}, 75.0f);
    for (int i = 0; i < 100; ++i) {
        camera.update(0.01f, locate);
    }
    CHECK(camera.view().yaw == doctest::Approx(15.15f).epsilon(0.001)); // Its rate risen to 30 degrees a second.
    for (int i = 100; i < 200; ++i) {
        camera.update(0.01f, locate);
    }
    CHECK(camera.view().yaw == doctest::Approx(42.282f).epsilon(0.001)); // Slowing to stop on the angle.
    for (int i = 200; i < 300; ++i) {
        camera.update(0.01f, locate);
    }
    CHECK(camera.view().yaw == doctest::Approx(44.082f).epsilon(0.001)); // Settled within a degree.
    // The target 5 degrees on: within the 7 it holds. 8 degrees on: it follows.
    bearing = 50.0f;
    for (int i = 0; i < 600; ++i) {
        camera.update(0.01f, locate);
    }
    CHECK(camera.view().yaw == doctest::Approx(44.082f).epsilon(0.001));
    bearing = 53.0f;
    for (int i = 0; i < 600; ++i) {
        camera.update(0.01f, locate);
    }
    CHECK(camera.view().yaw == doctest::Approx(52.0f).epsilon(0.02));
}

TEST_CASE("Camera shots: a conversation's ends up aimed at who is talked to (OpenBL's)") {
    // DialogDefault: 40 units before them, 65 up, at the head bone, held
    // within 10 degrees.
    formats::CameraShot shot = dialog_shot();
    shot.targets[0].anchor = formats::ShotAnchor::DialogTarget;
    shot.angular_tolerance = {10.0f, 10.0f, 10.0f};
    formats::Vec3 head{2, 0, 64};
    const game::ShotLocator locate = [&](const formats::ShotPoint& p, game::ShotSlot) -> std::optional<game::ShotPlacement> {
        return game::ShotPlacement{p.attach_pos == "Origin" ? formats::Vec3{40, 0, 65} : head, 0.0f};
    };
    const auto off = [&](const game::ShotCamera& camera) {
        const formats::Vec3& c = camera.view().position;
        return camera.view().pitch -
               std::atan2(head[2] - c[2], std::hypot(head[0] - c[0], head[1] - c[1])) * 57.29578f;
    };
    const auto run = [&](game::ShotCamera& camera, float seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 100.0f + 0.5f); ++i) {
            camera.update(0.01f, locate);
        }
    };
    // Begun in third person, 130 units off and 87 up, looking 10 degrees
    // down, at the head: on its way the look rises to 1.5 degrees down.
    const game::CameraView behind{{132, 0, 87}, -10.0f, 180.0f, 59.86f};
    game::ShotCamera camera(shot, behind, 40.0f);
    run(camera, 4.0f);
    CHECK(camera.arrived());
    CHECK(std::abs(off(camera)) <= 1.0f);
    // The original's rule, which any other target keeps, settles on the way
    // and holds that.
    formats::CameraShot named = shot;
    named.targets[0].anchor = formats::ShotAnchor::Named;
    game::ShotCamera settling(named, behind, 40.0f);
    run(settling, 4.0f);
    CHECK(settling.arrived());
    CHECK(off(settling) < -8.0f);

    // A sway of the head is not followed: under 3 degrees for as long as it
    // likes, over it for less than a second.
    const float held = camera.view().pitch;
    head[2] += 1.0f;
    run(camera, 5.0f);
    CHECK(camera.view().pitch == held);
    head[2] += 3.0f;
    run(camera, 0.8f);
    CHECK(camera.view().pitch == held);
    head[2] -= 4.0f;
    run(camera, 1.0f);
    CHECK(camera.view().pitch == held);
    // One that lasts is, gently: at most 12 degrees a second.
    head[2] += 5.0f;
    float fastest = 0.0f;
    for (int i = 0; i < 300; ++i) {
        const float was = camera.view().pitch;
        camera.update(0.01f, locate);
        fastest = std::max(fastest, std::abs(camera.view().pitch - was) / 0.01f);
    }
    CHECK(std::abs(off(camera)) <= 1.0f);
    CHECK(fastest <= 12.01f);
    // Farther off than its tolerance, at once and at its own rate; so too
    // while one is being brought back.
    head[2] += 12.0f;
    run(camera, 0.5f);
    CHECK(camera.view().pitch > held + 6.0f);
    run(camera, 3.0f);
    head[2] -= 4.0f;
    run(camera, 1.2f);
    head[2] -= 14.0f;
    fastest = 0.0f;
    for (int i = 0; i < 100; ++i) {
        const float was = camera.view().pitch;
        camera.update(0.01f, locate);
        fastest = std::max(fastest, std::abs(camera.view().pitch - was) / 0.01f);
    }
    CHECK(fastest > 13.0f);
}

TEST_CASE("Camera shots: live points, a None start, snapping, leaving") {
    formats::Vec3 head{100, 0, 64};
    const game::ShotLocator locate = [&](const formats::ShotPoint& p, game::ShotSlot) -> std::optional<game::ShotPlacement> {
        if (p.anchor == formats::ShotAnchor::World) {
            return game::ShotPlacement{};
        }
        return game::ShotPlacement{p.attach_pos == "Origin" ? formats::Vec3{60, 0, 65} : head, 0.0f};
    };
    // A start placed once (AttachType None): every point stays where it was.
    formats::CameraShot frozen;
    frozen.start = formats::ShotPoint{formats::ShotAnchor::World, "Origin", formats::ShotAttach::None, {0, 0, 64}};
    frozen.targets.push_back({formats::ShotAnchor::DialogTarget, "Bone: Bip01 Head", formats::ShotAttach::Follow, {}});
    game::ShotCamera still(frozen, {}, 40.0f);
    still.update(0.1f, locate);
    CHECK(still.view().yaw == doctest::Approx(0.0f)); // Starts looking at the target.
    head = {100, 50, 64};
    still.update(1.0f, locate);
    still.update(1.0f, locate);
    CHECK(still.view().yaw == doctest::Approx(0.0f));
    // Without one, a None target is live: the camera turns after it.
    formats::CameraShot live = frozen;
    live.start.reset();
    live.max_turn_rate = {90, 90, 90};
    head = {100, 0, 64};
    game::ShotCamera follows(live, {{0, 0, 64}, 0.0f, 0.0f, 75.0f}, 40.0f);
    follows.update(0.1f, locate);
    head = {100, 50, 64};
    for (int i = 0; i < 5; ++i) {
        follows.update(1.0f, locate);
    }
    CHECK(follows.view().yaw == doctest::Approx(26.565f).epsilon(0.04)); // Within a degree of it.

    // SnapOnShotChange: on its end point at once, looking at the target.
    head = {100, 0, 64};
    formats::CameraShot snap = dialog_shot();
    snap.snap_on_shot_change = true;
    game::ShotCamera cut(snap, {{0, 0, 0}, 20.0f, 90.0f, 75.0f}, 40.0f);
    cut.update(0.01f, locate);
    CHECK(near(cut.view().position, {60.0f, 0.0f, 65.0f}));
    CHECK(cut.view().yaw == doctest::Approx(0.0f));
    CHECK(cut.view().pitch == doctest::Approx(-std::atan2(1.0f, 40.0f) * 57.2958f));

    // Flown back, or cut back (as every shot of the game's is).
    cut.leave({{0, 0, 64}, 5.0f, 10.0f, 60.0f}, false);
    CHECK(cut.returning());
    CHECK_FALSE(cut.reached());
    for (int i = 0; i < 300 && !cut.arrived(); ++i) {
        cut.update(1.0f / 60.0f, locate);
    }
    CHECK(cut.arrived());
    CHECK(cut.view().pitch == 5.0f);
    CHECK(cut.view().yaw == doctest::Approx(10.0f));
    CHECK(cut.view().fov == 60.0f);
    game::ShotCamera talk(dialog_shot(), {{0, 0, 64}, 0.0f, 0.0f, 60.0f}, 30.0f);
    talk.update(0.5f, locate);
    talk.leave({{1, 2, 3}, 4.0f, 5.0f, 75.0f}, true);
    CHECK(talk.reached());
    CHECK(near(talk.view().position, {1.0f, 2.0f, 3.0f}));
    CHECK(talk.view().fov == 75.0f);
}

TEST_CASE("Camera shots: one of a set, of those with nothing in the way (a stealth kill's)") {
    // Three shots about a head at 60 up: before it, to its left, and behind.
    std::vector<formats::CameraShot> set(3);
    const formats::Vec3 offsets[] = {{64, 0, 60}, {0, 64, 60}, {-64, 0, 60}};
    for (std::size_t i = 0; i < set.size(); ++i) {
        set[i].name = "Kill_" + std::to_string(i + 1);
        set[i].start = formats::ShotPoint{formats::ShotAnchor::GrappleAttacker, "Origin", formats::ShotAttach::Follow,
                                          offsets[i]};
        set[i].targets.push_back(
            {formats::ShotAnchor::GrappleVictim, "Bone: Bip01 Head", formats::ShotAttach::Follow, {}});
    }
    const auto find = [&](std::string_view name) -> const formats::CameraShot* {
        for (const auto& s : set) {
            if (s.name == name) {
                return &s;
            }
        }
        return nullptr;
    };
    bool victim = true;
    const game::ShotLocator locate = [&](const formats::ShotPoint& p, game::ShotSlot) -> std::optional<game::ShotPlacement> {
        if (p.anchor == formats::ShotAnchor::GrappleVictim) {
            return victim ? std::optional(game::ShotPlacement{{0, 0, 60}, 0.0f}) : std::nullopt;
        }
        return game::ShotPlacement{};
    };
    std::mt19937 rng(7);
    std::set<std::string> seen;
    // A wall 32 units ahead: the first is behind it, and never taken.
    const game::ShotClear wall = [](const formats::Vec3& from, const formats::Vec3& to) {
        return std::max(from[0], to[0]) < 32.0f;
    };
    for (int i = 0; i < 100; ++i) {
        const formats::CameraShot* shot = game::pick_shot("Kill", find, locate, wall, rng);
        REQUIRE(shot);
        seen.insert(shot->name);
    }
    CHECK(seen == std::set<std::string>{"Kill_2", "Kill_3"});
    // None in the clear, nobody to look at, no such set: no shot.
    CHECK_FALSE(game::pick_shot("Kill", find, locate, [](const auto&, const auto&) { return false; }, rng));
    CHECK_FALSE(game::pick_shot("Killed", find, locate, wall, rng));
    victim = false;
    CHECK_FALSE(game::pick_shot("Kill", find, locate, wall, rng));
}

TEST_CASE("Camera shots: drawn between the steps, moving on every frame (OpenBL's)") {
    const formats::Vec3 goal{300, 0, 65}, look{340, 0, 65};
    const game::ShotLocator locate = [&](const formats::ShotPoint& p, game::ShotSlot) -> std::optional<game::ShotPlacement> {
        return game::ShotPlacement{p.attach_pos == "Origin" ? goal : look, 0.0f};
    };
    // At 144 frames a second a 0.01 s step falls on some frames and not
    // others; the view drawn moves on each, never ahead of the camera.
    game::ShotCamera camera(dialog_shot(), {{0, 0, 65}, 0.0f, 0.0f, 59.86f}, 40.0f);
    float last = 0;
    int still = 0;
    for (int frame = 0; frame < 72; ++frame) { // Half a second, speeding up all the while.
        const float was = camera.view().position[0];
        camera.update(1.0f / 144.0f, locate);
        still += camera.view().position[0] == was;
        const float x = camera.drawn_view().position[0];
        if (frame > 1) {
            CHECK(x > last);
        }
        CHECK(x <= camera.view().position[0]);
        last = x;
    }
    CHECK(still > 0);
    CHECK_FALSE(camera.arrived());

    // Flying back: drawn between the steps too, its angles in step.
    camera.leave({{0, 0, 65}, 10.0f, 20.0f, 75.0f}, false);
    float back = camera.drawn_view().position[0];
    for (int frame = 0; frame < 30; ++frame) {
        camera.update(1.0f / 144.0f, locate);
        const game::CameraView d = camera.drawn_view();
        if (frame > 1) {
            CHECK(d.position[0] < back);
        }
        CHECK(d.position[0] >= camera.view().position[0]);
        CHECK(d.yaw >= 0.0f);
        CHECK(d.yaw <= camera.view().yaw + 1e-4f);
        back = d.position[0];
    }
    // Cut away: drawn where it was cut to.
    camera.leave({{1, 2, 3}, 4.0f, 5.0f, 75.0f}, true);
    CHECK(near(camera.drawn_view().position, {1.0f, 2.0f, 3.0f}));
    CHECK(camera.drawn_view().yaw == 5.0f);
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
    CHECK(session.camera_shot("vdata/CameraShots/Cabbie.txt")->name == "Cabbie");
    // A file stands for its base name: Gary.txt holds only Gary_Left, so
    // "Gary" is found nowhere (the original gives that talk no camera).
    CHECK(session.camera_shot("vdata/CameraShots/Gary.txt") == d);
    // Strict, as a map's camera_cinematic asks: no stand-in.
    CHECK_FALSE(session.camera_shot("vdata/CameraShots/Gary.txt", true));
    CHECK(session.camera_shot("vdata/CameraShots/HackCam.txt", true)->name == "HackCam");
    CHECK(session.camera_shot("Johnny") == d);
    CHECK(woman->angular_tolerance == formats::Vec3{7.0f, 7.0f, 7.0f});
    CHECK(woman->distance_tolerance == 5.0f);
    CHECK(woman->sync_rotate_on_move);
    CHECK(woman->dialog_pov);
    CHECK(d->angular_tolerance == formats::Vec3{10.0f, 10.0f, 10.0f});
    // Constraints a shot leaves out: the DLL's.
    CHECK(session.camera_shot("MediumShot")->move_accel == 50.0f);
    CHECK(session.camera_shot("Stealth_Kill_1")->move_speed == 150.0f);
    CHECK(session.camera_shot("tTherese")->snap_on_shot_change);
    CHECK(session.camera_shot("tJeanette")->snap_on_shot_change);
    // Names no file defines: a stand-in as pc.SetCamera takes one, none as a
    // conversation's start asks (docs/formats/camera_shots.md#no-camera).
    // johnny.txt holds only a DialogDefault of its own.
    CHECK(session.camera_shot("Chunk3") == d);
    CHECK(session.camera_shot("ChangDialog") == d);
    for (const char* name : {"Johnny", "Zhao", "Chunk3", "ChangDialog", "vdata/CameraShots/Gary.txt"}) {
        INFO(name);
        CHECK_FALSE(session.camera_shot(name, true));
    }
    // The bare vectors.
    CHECK(session.camera_shot("NPCFollowMove")->start->offset == formats::Vec3{-60.0f, 0.0f, 72.0f});
    CHECK(session.camera_shot("Stealth_Kill_3"));
}

// A map camera's shot: each point asks for its own slot, whose entity its
// camera_cinematic named (startent, endent, target1, target2).
TEST_CASE("Camera shots: each point placed by its slot") {
    formats::CameraShot shot = dialog_shot();
    const formats::ShotPoint named{formats::ShotAnchor::Named, "Origin", formats::ShotAttach::Follow, {}};
    shot.start = named;
    shot.end = named;
    shot.targets = {named, named};
    std::vector<game::ShotSlot> asked;
    const game::ShotLocator locate = [&](const formats::ShotPoint&, game::ShotSlot slot) -> std::optional<game::ShotPlacement> {
        asked.push_back(slot);
        return game::ShotPlacement{{100.0f * static_cast<float>(slot), 0, 0}, 0.0f};
    };
    game::ShotCamera camera(shot, {{0, 0, 0}, 0.0f, 0.0f, 75.0f}, 40.0f);
    camera.update(0.01f, locate);
    for (const game::ShotSlot s : {game::ShotSlot::Start, game::ShotSlot::End, game::ShotSlot::Target1,
                                   game::ShotSlot::Target2}) {
        CHECK(std::find(asked.begin(), asked.end(), s) != asked.end());
    }
    REQUIRE(camera.goal());
    CHECK((*camera.goal())[0] == doctest::Approx(100.0f)); // The end point: endent's.
}
