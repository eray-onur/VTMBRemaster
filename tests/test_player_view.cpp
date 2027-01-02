#include "openbl/anim/animation.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/game/player_body.hpp"
#include "openbl/game/player_view.hpp"
#include "openbl/game/screen_shake.hpp"
#include "openbl/game/weapon_stances.hpp"
#include "openbl/render/dynamic_light.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

using namespace openbl;
using game::CameraClass;

namespace {

constexpr float kDegrees = 57.29577951308232f;

formats::Vec3 minus(const formats::Vec3& a, const formats::Vec3& b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

float angle_between(const formats::Vec3& a, const formats::Vec3& b) {
    const float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    const float la = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    const float lb = std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
    return std::acos(std::clamp(d / (la * lb), -1.0f, 1.0f)) * kDegrees;
}

// The view direction (pitch up positive).
formats::Vec3 looking(const game::CameraView& v) {
    const float p = v.pitch / kDegrees, y = v.yaw / kDegrees;
    return {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};
}

// Nothing in the way.
game::CameraHit open(const formats::Vec3&, const formats::Vec3&, float) {
    return {};
}

// A flat surface: the points p with n . p > d are in front of it.
struct Plane {
    formats::Vec3 normal{};
    float distance = 0;
};
float in_front(const Plane& p, const formats::Vec3& at) {
    return at[0] * p.normal[0] + at[1] * p.normal[1] + at[2] * p.normal[2] - p.distance;
}
// A box's trace against such surfaces, the nearest hit.
game::CameraTrace against(std::vector<Plane> planes) {
    return [planes = std::move(planes)](const formats::Vec3& from, const formats::Vec3& to, float r) {
        game::CameraHit hit;
        for (const Plane& p : planes) {
            const float reach = r * (std::abs(p.normal[0]) + std::abs(p.normal[1]) + std::abs(p.normal[2]));
            const float a = in_front(p, from) - reach, b = in_front(p, to) - reach;
            if (b < 0 && b < a) {
                const float f = std::max(0.0f, a / (a - b));
                if (f < hit.fraction) {
                    hit = {f, p.normal};
                }
            }
        }
        return hit;
    };
}

} // namespace

TEST_CASE("Third-person camera: client.dll's easing") {
    // A tenth of a second's time constant: a frame of 0.05 s goes half way.
    CHECK(game::camera_approach(0, 10, 30, 60000, 0.1f, 0.05f, false) == doctest::Approx(5));
    // Never more than the tolerance behind.
    CHECK(game::camera_approach(0, 100, 30, 60000, 0.1f, 0.01f, false) == doctest::Approx(70));
    // At most speed x seconds a step.
    CHECK(game::camera_approach(0, 100, 1000, 170, 0, 0.1f, false) == doctest::Approx(17));
    // Angles the short way round: 350 to 10 by way of 0.
    CHECK(game::camera_approach(350, 10, 30, 60000, 0.1f, 0.05f, true) == doctest::Approx(0));
}

TEST_CASE("Third-person camera: behind and above the eyes, looking between them and the aim") {
    game::ThirdPersonCamera camera;
    camera.settle(true);
    const formats::Vec3 eye{100, 200, 64};
    const game::CameraView v = camera.update(eye, 0, 0, true, 0.016f, open);
    // The arm: 85 units, 15.6 degrees above the line of sight going back
    // (the target angle plus the aim point's angle 2000 units away).
    const formats::Vec3 arm = minus(v.position, eye);
    CHECK(std::sqrt(arm[0] * arm[0] + arm[1] * arm[1] + arm[2] * arm[2]) == doctest::Approx(85).epsilon(1e-4));
    CHECK(arm[0] == doctest::Approx(-85 * std::cos(15.63f / kDegrees)).epsilon(2e-3));
    CHECK(arm[1] == doctest::Approx(0).epsilon(1e-4));
    CHECK(arm[2] == doctest::Approx(85 * std::sin(15.63f / kDegrees)).epsilon(2e-3));
    // From the camera the eyes and the aim point are cam_targetangle apart,
    // and the view is halfway between them: 8.1 degrees down.
    const formats::Vec3 aim{eye[0] + 2000, eye[1], eye[2]};
    const formats::Vec3 to_eye = minus(eye, v.position), to_aim = minus(aim, v.position);
    CHECK(angle_between(to_eye, to_aim) == doctest::Approx(15).epsilon(1e-3));
    CHECK(angle_between(looking(v), to_eye) == doctest::Approx(7.5f).epsilon(1e-3));
    CHECK(angle_between(looking(v), to_aim) == doctest::Approx(7.5f).epsilon(1e-3));
    CHECK(v.pitch == doctest::Approx(-8.1f).epsilon(5e-3));
    CHECK(v.yaw == doctest::Approx(0));
    CHECK(camera.body_visible());
    CHECK(camera.body_alpha() == 1.0f);

    // Looking steeply down, the arm stops at straight up.
    game::ThirdPersonCamera down;
    down.settle(true);
    const game::CameraView d = down.update(eye, -85, 0, true, 0.016f, open);
    CHECK(d.position[0] == doctest::Approx(eye[0]).epsilon(1e-4));
    CHECK(d.position[2] == doctest::Approx(eye[2] + 85).epsilon(1e-4));
}

TEST_CASE("Third-person camera: what the player faces does not move it") {
    // A wall 20 units in front of the eyes, nothing behind: the camera is
    // where it is in the open (client.dll places it from the untraced aim).
    const formats::Vec3 eye{0, 0, 64};
    auto ahead = [&](const formats::Vec3& from, const formats::Vec3& to, float) {
        const bool forward = to[0] - from[0] > 0;
        return forward ? game::CameraHit{20.0f / 2000.0f, {-1, 0, 0}} : game::CameraHit{};
    };
    for (const float pitch : {0.0f, -20.0f, 20.0f}) {
        game::ThirdPersonCamera a, b;
        a.settle(true);
        b.settle(true);
        const game::CameraView in_open = a.update(eye, pitch, 0, true, 0.016f, open);
        const game::CameraView at_wall = b.update(eye, pitch, 0, true, 0.016f, ahead);
        for (int k = 0; k < 3; ++k) {
            CHECK(at_wall.position[k] == doctest::Approx(in_open.position[k]));
        }
        CHECK(at_wall.pitch == doctest::Approx(in_open.pitch));
    }
}

TEST_CASE("Third-person camera: walls pull it in and fade the player") {
    const formats::Vec3 eye{0, 0, 64};
    // A wall 30% of the way out.
    game::ThirdPersonCamera camera;
    camera.settle(true);
    auto wall = [](const formats::Vec3&, const formats::Vec3&, float r) {
        return r > 0 ? game::CameraHit{0.3f, {1, 0, 0}} : game::CameraHit{};
    };
    game::CameraView v = camera.update(eye, 0, 0, true, 0.016f, wall);
    const formats::Vec3 arm = minus(v.position, eye);
    CHECK(std::sqrt(arm[0] * arm[0] + arm[1] * arm[1] + arm[2] * arm[2]) == doctest::Approx(25.5f));
    // Fading between 32 and 18 units, eased.
    const float x = (25.5f - 18) / 14;
    CHECK(camera.body_alpha() == doctest::Approx((3 - 2 * x) * x * x));
    // Once the wall is gone it goes back out at 170 units a second (the
    // arm; the camera trails it on its spring, so measured without).
    game::ThirdPersonSettings off;
    off.damping = false;
    game::ThirdPersonCamera stiff(off);
    stiff.settle(true);
    stiff.update(eye, 0, 0, true, 0.016f, wall);
    v = stiff.update(eye, 0, 0, true, 0.1f, open);
    const formats::Vec3 out = minus(v.position, eye);
    CHECK(-out[0] == doctest::Approx((25.5f + 17) * std::cos(15.63f / kDegrees)).epsilon(2e-3));

    // A floor or ceiling: 7 units closer still.
    game::ThirdPersonCamera low;
    low.settle(true);
    low.update(eye, 0, 0, true, 0.016f, [](const formats::Vec3&, const formats::Vec3&, float r) {
        return r > 0 ? game::CameraHit{0.3f, {0, 0, -1}} : game::CameraHit{};
    });
    // 18.5 units out: 0.004, under what the draw shows.
    CHECK(low.body_alpha() == 0.0f);
}

TEST_CASE("Third-person camera: the player's fade, as the original draws it") {
    // The original at hw_luckystar_1 -815 -2247 -111, a wall holding the
    // camera 29.84 units from the eyes: the body went at cam_fadestart
    // 30.05 with cam_fadeend half a unit under (so measured from the eyes),
    // and the opacity fitted from its frames with cam_fadeend 18 at each
    // cam_fadestart followed the smoothstep, not a straight line.
    game::ThirdPersonSettings s;
    const float gap = 29.84f;
    const std::pair<float, float> measured[] = {{32, 0.915f}, {34, 0.805f}, {36, 0.710f}, {40, 0.551f},
                                                {50, 0.324f}, {60, 0.212f}, {80, 0.016f}};
    for (const auto& [start, alpha] : measured) {
        s.fade_start = start;
        CHECK(game::camera_body_fade(gap, s) == doctest::Approx(alpha).epsilon(0.03)); // A straight line misses by 0.07.
    }
    // Never nearer than cam_idealdist: at its 85 a body 84 out is still fading.
    s.fade_start = 1000;
    CHECK(game::camera_body_fade(84, s) < 1.0f);
    CHECK(game::camera_body_fade(85, s) == 1.0f);
    // cam_fadeend past the start is held to it: a hard cut.
    s.fade_start = 32;
    s.fade_end = 40;
    CHECK(game::camera_body_fade(31.9f, s) == 0.0f);
    CHECK(game::camera_body_fade(32.1f, s) == 1.0f);
    // In a conversation or a shot: whole above 0.1, else nothing.
    game::ThirdPersonSettings d;
    CHECK(game::camera_body_fade(25.5f, d, true) == 1.0f); // 0.56 faded
    CHECK(game::camera_body_fade(21.0f, d, true) == 1.0f); // 0.118: under the draw's 0.15, but whole here
    CHECK(game::camera_body_fade(20.0f, d, true) == 0.0f); // 0.055
    CHECK(game::camera_body_fade(21.0f, d) == 0.0f);
}

TEST_CASE("Third-person camera: its spring, as client.dll's") {
    // Settled behind the eyes, looking along +x.
    const auto settled = [](formats::Vec3 eye) {
        auto camera = std::make_unique<game::ThirdPersonCamera>();
        camera->settle(true);
        for (int i = 0; i < 10; ++i) {
            camera->update(eye, 0, 0, true, 1.0f / 60.0f, open);
        }
        return camera;
    };
    formats::Vec3 eye{0, 0, 64};
    auto camera = settled(eye);
    const formats::Vec3 rest = minus(camera->update(eye, 0, 0, true, 1.0f / 60.0f, open).position, eye);
    CHECK(std::sqrt(rest[0] * rest[0] + rest[1] * rest[1] + rest[2] * rest[2]) == doctest::Approx(85).epsilon(1e-3));
    // Up and down it closes k dt of its lag a frame (cdamp_hookesconstant 4).
    eye[2] += 10;
    float z = camera->update(eye, 0, 0, true, 1.0f / 60.0f, open).position[2];
    CHECK(z == doctest::Approx(64 + rest[2] + 10 * 4 / 60.0f).epsilon(1e-4));
    // Running ahead it trails by speed x (1 / k - dt): 47.8 units at 205.
    for (int i = 0; i < 300; ++i) {
        eye[0] += 205.0f / 60.0f;
        camera->update(eye, 0, 0, true, 1.0f / 60.0f, open);
    }
    eye[0] += 205.0f / 60.0f;
    const formats::Vec3 behind = minus(camera->update(eye, 0, 0, true, 1.0f / 60.0f, open).position, eye);
    CHECK(behind[0] - rest[0] == doctest::Approx(-205.0f * (0.25f - 1.0f / 60.0f)).epsilon(1e-3));
    // Across its facing it keeps to its place (a fraction of a unit off).
    camera = settled(eye);
    for (int i = 0; i < 300; ++i) {
        eye[1] += 205.0f / 60.0f;
        camera->update(eye, 0, 0, true, 1.0f / 60.0f, open);
    }
    eye[1] += 205.0f / 60.0f;
    const formats::Vec3 across = minus(camera->update(eye, 0, 0, true, 1.0f / 60.0f, open).position, eye);
    CHECK(std::abs(across[1] - rest[1]) < 0.5f);
    // Against a wall the stiffer spring: 15.
    const game::CameraTrace wall = against({{{1, 0, 0}, -40}});
    game::ThirdPersonCamera walled;
    walled.settle(true);
    formats::Vec3 at{0, 0, 64};
    for (int i = 0; i < 10; ++i) {
        walled.update(at, 0, 0, true, 1.0f / 60.0f, wall);
    }
    const float before = walled.update(at, 0, 0, true, 1.0f / 60.0f, wall).position[2] - at[2];
    at[2] += 10;
    z = walled.update(at, 0, 0, true, 1.0f / 60.0f, wall).position[2];
    CHECK(z == doctest::Approx(64 + before + 10 * 15 / 60.0f).epsilon(1e-4));
    // cdamp_on 0: the camera is where it belongs.
    game::ThirdPersonSettings off;
    off.damping = false;
    game::ThirdPersonCamera stiff(off);
    stiff.settle(true);
    stiff.update(eye, 0, 0, true, 1.0f / 60.0f, open);
    eye[2] += 10;
    CHECK(stiff.update(eye, 0, 0, true, 1.0f / 60.0f, open).position[2] == doctest::Approx(eye[2] + rest[2]).epsilon(1e-4));
}

TEST_CASE("Third-person camera: a teleport carries it along") {
    // Two runs, one moved two floors up and turned a quarter: the camera
    // stands by the player in the one as in the other, trailing as it did.
    game::ThirdPersonCamera stayed, went;
    stayed.settle(true);
    went.settle(true);
    const float dt = 1.0f / 60.0f;
    formats::Vec3 eye{0, 0, 64};
    for (int i = 0; i < 60; ++i) {
        eye[0] += 205.0f * dt;
        stayed.update(eye, 0, 0, true, dt, open);
        went.update(eye, 0, 0, true, dt, open);
    }
    const formats::Vec3 from{100, 0, 0}, to{500, 300, 2048};
    went.carry(from, to, 90.0f);
    for (int i = 0; i < 5; ++i) {
        eye[0] += 205.0f * dt;
        const formats::Vec3 a = minus(stayed.update(eye, 0, 0, true, dt, open).position, from);
        const formats::Vec3 e{to[0] - eye[1], to[1] + eye[0] - from[0], to[2] + eye[2]};
        const game::CameraView v = went.update(e, 0, 90, true, dt, open);
        CAPTURE(i);
        CHECK(v.position[0] == doctest::Approx(to[0] - a[1]).epsilon(1e-4));
        CHECK(v.position[1] == doctest::Approx(to[1] + a[0]).epsilon(1e-4));
        CHECK(v.position[2] == doctest::Approx(to[2] + a[2]).epsilon(1e-4));
        CHECK(v.yaw == doctest::Approx(90).epsilon(1e-3));
    }
}

TEST_CASE("Third-person camera: trailing a player who moves, it stays out of the walls") {
    // OpenBL's: the original traces the arm and not the camera on its
    // spring. The trace's box is 9 units each way, so the camera keeps that
    // far from every surface, the view held still throughout.
    for (const float fps : {20.0f, 60.0f, 240.0f}) {
        CAPTURE(fps);
        const float dt = 1.0f / fps;
        // Away from a wall at the player's back.
        {
            const Plane back{{1, 0, 0}, -20};
            const game::CameraTrace trace = against({back});
            game::ThirdPersonCamera camera;
            camera.settle(true);
            formats::Vec3 eye{0, 0, 64};
            float nearest = 1e9f, last = 0, most = 0;
            for (float t = 0; t < 3; t += dt) {
                eye[0] += 205.0f * dt;
                const game::CameraView v = camera.update(eye, 0, 0, true, dt, trace);
                nearest = std::min(nearest, in_front(back, v.position));
                if (t > 0) {
                    most = std::max(most, std::abs(v.position[0] - last));
                }
                last = v.position[0];
            }
            CHECK(nearest >= 9.0f - 1e-2f);
            // It moves on as the player does, with no jump.
            CHECK(most < 205.0f * dt * 1.5f);
            // And trails as ever once the wall is far behind.
            CHECK(eye[0] - last == doctest::Approx(82 + 205.0f * (0.25f - dt)).epsilon(0.01));
        }
        // Slantwise along a wall behind the left shoulder, as W and A held
        // take one, the arm clear of it and the trailing camera not: without
        // the trace it runs on some 7 units inside the wall.
        {
            const float h = std::sqrt(0.5f);
            const Plane beside{{h, -h, 0}, -75};
            const game::CameraTrace trace = against({beside});
            game::ThirdPersonCamera camera;
            camera.settle(true);
            formats::Vec3 eye{0, 0, 64};
            float nearest = 1e9f;
            for (float t = 0; t < 3; t += dt) {
                eye[0] += 205.0f * h * dt;
                eye[1] += 205.0f * h * dt;
                nearest = std::min(nearest, in_front(beside, camera.update(eye, 0, 0, true, dt, trace).position));
            }
            CHECK(nearest >= 9.0f - 1e-2f);
        }
        // Looking up, the camera low behind the player: a jump leaves it
        // behind, and not under the floor.
        {
            const Plane floor{{0, 0, 1}, 0};
            const game::CameraTrace trace = against({floor});
            game::ThirdPersonCamera camera;
            camera.settle(true);
            formats::Vec3 eye{0, 0, 64};
            float nearest = 1e9f;
            for (float t = 0; t < 2; t += dt) {
                eye[2] = t > 1 && t < 1.2f ? eye[2] + 185.0f * dt : eye[2];
                nearest = std::min(nearest, in_front(floor, camera.update(eye, 30, 0, true, dt, trace).position));
            }
            CHECK(nearest >= 9.0f - 1e-2f);
        }
        // Down through a floor's opening, the camera high above: the ceiling
        // of the room fallen into comes between.
        {
            game::ThirdPersonCamera camera;
            camera.settle(true);
            formats::Vec3 eye{0, 0, 64};
            float nearest = 1e9f;
            for (float t = 0; t < 1; t += dt) {
                eye[2] -= 600.0f * dt;
                const Plane ceiling{{0, 0, -1}, 0}; // The floor's underside, at 0.
                const bool below = eye[2] < -9.0f;
                const game::CameraView v =
                    camera.update(eye, 0, 0, true, dt, below ? against({ceiling}) : game::CameraTrace(open));
                if (below) {
                    nearest = std::min(nearest, in_front(ceiling, v.position));
                }
            }
            CHECK(nearest >= 9.0f - 1e-2f);
        }
    }
    // Held in close to the eyes by that alone, the arm itself clear: the
    // body fades by where the camera is.
    {
        game::ThirdPersonCamera camera;
        camera.settle(true);
        formats::Vec3 eye{0, 0, 64};
        for (int i = 0; i < 60; ++i) {
            eye[0] += 205.0f / 60.0f;
            camera.update(eye, 0, 0, true, 1.0f / 60.0f, open);
        }
        CHECK(camera.body_alpha() == 1.0f);
        // Stops a trace longer than the arm, 20 units out.
        const auto late = [](const formats::Vec3& from, const formats::Vec3& to, float) {
            const formats::Vec3 d = minus(to, from);
            const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            return l > 90 ? game::CameraHit{20 / l, {1, 0, 0}} : game::CameraHit{};
        };
        const formats::Vec3 arm = minus(camera.update(eye, 0, 0, true, 1.0f / 60.0f, late).position, eye);
        CHECK(std::sqrt(arm[0] * arm[0] + arm[1] * arm[1] + arm[2] * arm[2]) == doctest::Approx(20).epsilon(1e-3));
        CHECK(camera.body_alpha() == doctest::Approx(game::camera_body_fade(20, camera.settings())).epsilon(1e-2));
    }
}

TEST_CASE("Third-person camera: the views blend over half a second") {
    const formats::Vec3 eye{0, 0, 64};
    game::ThirdPersonSettings off; // Where it belongs, the spring aside.
    off.damping = false;
    game::ThirdPersonCamera camera(off);
    game::CameraView v = camera.update(eye, 10, 30, false, 0.016f, open);
    CHECK_FALSE(camera.body_visible());
    CHECK(v.position == eye);
    CHECK(v.pitch == 10.0f);
    CHECK(v.yaw == 30.0f);
    // A quarter of a second in: half way, eased (smoothstep 0.5 is 0.5).
    camera.update(eye, 0, 0, true, 0.125f, open);
    v = camera.update(eye, 0, 0, true, 0.125f, open);
    CHECK(camera.transition() == doctest::Approx(0.5f));
    const formats::Vec3 arm = minus(v.position, eye);
    CHECK(-arm[0] == doctest::Approx(42.5f * std::cos(15.63f / kDegrees)).epsilon(2e-3));
    // And back: the body to the end of the way in, and no first-person gun
    // before it (the program asks body_visible, the original
    // CAM_IsThirdPerson).
    v = camera.update(eye, 0, 0, false, 0.2f, open);
    CHECK(camera.body_visible());
    for (int i = 0; i < 40; ++i) {
        v = camera.update(eye, 0, 0, false, 0.016f, open);
    }
    CHECK_FALSE(camera.body_visible());
    CHECK(v.position == eye);
}

TEST_CASE("Camera classes: togglecamera and weapon switches") {
    CHECK(game::parse_camera_class("melee") == CameraClass::Melee);
    CHECK(game::parse_camera_class("force_1st") == CameraClass::ForceFirst);
    CHECK(game::parse_camera_class("Ranged") == CameraClass::Ranged);
    CHECK(game::parse_camera_class("thrown") == CameraClass::Thrown);
    CHECK(game::parse_camera_class("noswitch") == CameraClass::NoSwitch);

    game::CameraMode mode; // default.cfg's camera_prefs 7.
    CHECK_FALSE(mode.third_person());
    // Unarmed: Z flips the view, and nothing is remembered.
    mode.toggle(CameraClass::NoSwitch);
    CHECK(mode.third_person());
    mode.toggle(CameraClass::NoSwitch);
    CHECK_FALSE(mode.third_person());
    CHECK(mode.prefs() == 7);
    // Melee is always third person, force_1st first.
    mode.wield(CameraClass::Melee);
    CHECK(mode.third_person());
    mode.toggle(CameraClass::Melee);
    CHECK(mode.third_person());
    mode.wield(CameraClass::ForceFirst);
    CHECK_FALSE(mode.third_person());
    mode.toggle(CameraClass::ForceFirst);
    CHECK_FALSE(mode.third_person());
    // Ranged: first person by the prefs; Z's choice is kept for next time.
    mode.wield(CameraClass::Ranged);
    CHECK_FALSE(mode.third_person());
    mode.toggle(CameraClass::Ranged);
    CHECK(mode.third_person());
    CHECK(mode.prefs() == 5);
    mode.wield(CameraClass::Thrown);
    CHECK_FALSE(mode.third_person());
    mode.wield(CameraClass::Ranged);
    CHECK(mode.third_person());
    // A noswitch item keeps whatever view there is.
    mode.wield(CameraClass::NoSwitch);
    CHECK(mode.third_person());
}

TEST_CASE("Camera mode: a weapon taken back into empty hands keeps the view") {
    using game::CameraClass;
    game::CameraMode mode; // Guns in first person.
    mode.take_back(CameraClass::Ranged);
    CHECK_FALSE(mode.third_person());
    CHECK(mode.prefs() == 7);
    // Z with the empty hands, then the gun: it stays in third person, and
    // that is the guns' view from then on.
    mode.toggle(CameraClass::NoSwitch);
    mode.take_back(CameraClass::Ranged);
    CHECK(mode.third_person());
    CHECK(mode.prefs() == 5);
    mode.wield(CameraClass::Melee);
    mode.wield(CameraClass::Ranged);
    CHECK(mode.third_person());
    // A melee weapon is fought with in third person, whatever the view was.
    mode.toggle(CameraClass::Ranged);
    CHECK_FALSE(mode.third_person());
    mode.take_back(CameraClass::Melee);
    CHECK(mode.third_person());
    CHECK(mode.prefs() == 7);
}

TEST_CASE("Player body: sequences from movement") {
    game::BodyAnimator body;
    const float dt = 0.016f;
    // velocity, facing, on the ground, jumping, crouched; the speed the
    // controls ask for (by default the walk's up to it, else the run's).
    auto step = [&](const formats::Vec3& v, float facing, bool ground, bool jumping, bool crouched, float seconds,
                    float wish = -1.0f) {
        if (wish < 0.0f) {
            wish = std::hypot(v[0], v[1]) <= 91.0f ? 90.0f : 190.0f;
        }
        return body.update(v, facing, ground, jumping, crouched, 90, wish, seconds);
    };
    CHECK(step({0, 0, 0}, 0, true, false, false, dt).sequence == "idle01");
    CHECK(step({90, 0, 0}, 0, true, false, false, dt).sequence == "walk");
    // Travelling to the left of the facing: move_yaw -90 (right positive, as
    // vampire.dll and the models' strafes have it), eased at 720 degrees a
    // second; backwards: 180.
    auto run = step({0, 190, 0}, 0, true, false, false, dt);
    CHECK(run.sequence == "run");
    CHECK(run.speed == doctest::Approx(190));
    CHECK(run.move_yaw == doctest::Approx(-720 * dt));
    run = step({0, 190, 0}, 0, true, false, false, 0.2f);
    CHECK(run.move_yaw == doctest::Approx(-90));
    CHECK(step({0, -190, 0}, 0, true, false, false, 0.5f).move_yaw == doctest::Approx(90));
    // vampire.dll's walk: going and asked to go no faster than the forward
    // walk and a unit. Running, a dip in speed (turning, a bump) still runs;
    // walking faster than a walk (pushed, sliding) runs.
    CHECK(step({137, 0, 0}, 0, true, false, false, dt, 190).sequence == "run");
    CHECK(step({60, 0, 0}, 0, true, false, false, dt, 190).sequence == "run");
    CHECK(step({60, 0, 0}, 0, true, false, false, dt, 90).sequence == "walk");
    CHECK(step({91, 0, 0}, 0, true, false, false, dt, 90).sequence == "walk");
    CHECK(step({120, 0, 0}, 0, true, false, false, dt, 90).sequence == "run");
    CHECK(std::abs(step({-100, 0, 0}, 0, true, false, false, 0.5f).move_yaw) == doctest::Approx(180));
    CHECK(std::abs(step({0, -100, 0}, 90, true, false, false, 0.5f).move_yaw) == doctest::Approx(180));
    // Pushed against a wall the speed jitters; it stays standing until it moves off.
    CHECK(step({0, 0, 0}, 0, true, false, false, dt).sequence == "idle01");
    CHECK(step({10, 0, 0}, 0, true, false, false, dt).sequence == "idle01");
    CHECK(step({20, 0, 0}, 0, true, false, false, dt).sequence == "walk");
    CHECK(step({10, 0, 0}, 0, true, false, false, dt).sequence == "walk");
    CHECK(step({0, 0, 0}, 0, true, false, true, dt).sequence == "crouch");
    CHECK(step({50, 0, 0}, 0, true, false, true, dt).sequence == "sneak");

    // A standing jump hops up, then down, and lands straight back to standing.
    CHECK(step({0, 0, 185}, 0, false, true, false, dt).sequence == "hop_up");
    CHECK(step({0, 0, 50}, 0, false, true, false, 0.3f).sequence == "hop_up");
    CHECK(step({0, 0, -100}, 0, false, true, false, 0.2f).sequence == "hop_down");
    CHECK(step({0, 0, -230}, 0, false, true, false, 0.2f).sequence == "hop_down");
    CHECK(step({0, 0, 0}, 0, true, false, false, dt).sequence == "idle01");
    // A running jump is a leap, and lands into the run.
    CHECK(step({190, 0, 185}, 0, false, true, false, dt).sequence == "leap");
    CHECK(step({190, 0, -230}, 0, false, true, false, 0.7f).sequence == "leap");
    CHECK(step({190, 0, 0}, 0, true, false, false, dt).sequence == "run");
    // Off a ledge: falling after a moment, then landing on the spot.
    CHECK(step({0, 0, -100}, 0, false, false, false, 0.3f).sequence == "falling");
    CHECK(step({0, 0, -400}, 0, false, false, false, 0.5f).sequence == "falling");
    CHECK(step({0, 0, 0}, 0, true, false, false, dt).sequence == "land");
    CHECK(step({0, 0, 0}, 0, true, false, false, 1.0f).sequence == "idle01");
    // A long leap turns into a fall, and a fall fast enough to hurt lands hard.
    CHECK(step({0, 0, 185}, 0, false, true, false, dt).sequence == "hop_up");
    CHECK(step({0, 0, -600}, 0, false, true, false, 1.2f).sequence == "falling");
    CHECK(step({0, 0, 0}, 0, true, false, false, dt).sequence == "land_hard");
    CHECK(step({0, 0, 0}, 0, true, false, false, 3.0f).sequence == "idle01");
    // Losing the ground running up a bump is no jump: it keeps running.
    CHECK(step({190, 0, 0}, 0, true, false, false, dt).sequence == "run");
    CHECK(step({190, 0, 40}, 0, false, false, false, 0.05f).sequence == "run");
    CHECK(step({190, 0, 0}, 0, true, false, false, dt).sequence == "run");
    // Stepping down a little is not a fall either.
    CHECK(step({0, 0, -50}, 0, false, false, false, 0.1f).sequence == "idle01");
    // Landing on the run goes straight on running, even from a fall.
    CHECK(step({190, 0, -400}, 0, false, false, false, 0.5f).sequence == "falling");
    CHECK(step({190, 0, 0}, 0, true, false, false, dt).sequence == "run");

    // On a ladder: down when sinking faster than 40 units a second, else up,
    // held while within 40; not paced by the climb.
    game::BodyAnimation climb = body.update({0, 0, 100}, 0, false, false, false, 90, 0, dt, 0, 1);
    CHECK(climb.sequence == "ladder_up");
    CHECK(climb.rate == 1.0f);
    CHECK(climb.speed == 0.0f);
    climb = body.update({0, 0, -100}, 0, false, false, false, 90, 0, dt, 0, 1);
    CHECK(climb.sequence == "ladder_down");
    climb = body.update({0, 0, -30}, 0, false, false, false, 90, 0, dt, 0, 1);
    CHECK(climb.sequence == "ladder_up");
    CHECK(climb.rate == 0.0f);
    // Sliding along it climbs on the spot (OpenBL's: the original holds it).
    climb = body.update({0, 50, 0}, 0, false, false, false, 90, 0, dt, 0, 1);
    CHECK(climb.sequence == "ladder_up");
    CHECK(climb.rate == 1.0f);
    // Hanging there long: still climbing, not falling (off the ground, not in the air).
    climb = body.update({0, 0, 0}, 0, false, false, false, 90, 0, 2.0f, 0, 1);
    CHECK(climb.sequence == "ladder_up");
    // Off the ladder (its leap): falling at once.
    CHECK(body.update({200, 0, 0}, 0, false, false, false, 90, 0, dt).sequence == "falling");
    CHECK(body.update({0, 0, 0}, 0, true, false, false, 90, 0, dt).sequence == "land");
    CHECK(body.update({0, 0, 0}, 0, true, false, false, 90, 0, 3.0f).sequence == "idle01");
    // Flung higher than a jump goes (OpenBL's Maintain and Descent): the
    // leap's flight up, then its way down, landing as from a fall.
    CHECK(body.update({0, 0, 400}, 0, false, false, false, 90, 0, dt).sequence == "leap_ascend");
    CHECK(body.update({0, 0, 100}, 0, false, false, false, 90, 0, 0.5f).sequence == "leap_ascend");
    CHECK(body.update({0, 0, -100}, 0, false, false, false, 90, 0, 0.5f).sequence == "leap_descend");
    CHECK(body.update({0, 0, -300}, 0, false, false, false, 90, 0, 1.0f).sequence == "leap_descend");
    CHECK(body.update({0, 0, 0}, 0, true, false, false, 90, 0, dt).sequence == "land");
    CHECK(body.update({0, 0, 0}, 0, true, false, false, 90, 0, 3.0f).sequence == "idle01");
    // A jump never gets there.
    CHECK(body.update({0, 0, 185}, 0, false, true, false, 90, 0, dt).sequence == "hop_up");
    CHECK(body.update({0, 0, 0}, 0, true, false, false, 90, 0, dt).sequence == "idle01");
    // In water: swimming past 25 units a second under, or past 75 off the
    // bottom; else treading water.
    CHECK(body.update({30, 0, 0}, 0, false, false, false, 90, 190, dt, 3).sequence == "swim");
    CHECK(body.update({20, 0, 0}, 0, false, false, false, 90, 190, dt, 3).sequence == "treadwater");
    CHECK(body.update({50, 0, 0}, 0, false, false, false, 90, 190, dt, 2).sequence == "treadwater");
    CHECK(body.update({80, 0, 0}, 0, false, false, false, 90, 190, dt, 2).sequence == "swim");
    CHECK(body.update({80, 0, 0}, 0, true, false, false, 90, 190, dt, 2).sequence == "treadwater");
    // Along y as well as x (the original's slip asks for x).
    CHECK(body.update({0, 80, 0}, 0, false, false, false, 90, 190, dt, 2).sequence == "swim");
    // Off the bottom for long, it swims on and is not falling; nor falling
    // into the water, nor flung up in it.
    for (int i = 0; i < 100; ++i) {
        CHECK(body.update({0, 80, 0}, 0, false, false, false, 90, 190, 0.05f, 3).sequence == "swim");
        CHECK(body.update({0, 0, 0}, 0, false, false, false, 90, 190, 0.05f, 2).sequence == "treadwater");
    }
    CHECK(body.update({0, 0, -400}, 0, false, false, false, 90, 190, 2.0f).sequence == "falling");
    CHECK(body.update({0, 0, -300}, 0, false, false, false, 90, 190, dt, 3).sequence == "treadwater");
    CHECK(body.update({0, 0, 400}, 0, false, true, false, 90, 190, dt, 3).sequence == "treadwater");
    // Out of it by the jump key: a hop.
    CHECK(body.update({0, 0, 170}, 0, false, true, false, 90, 190, dt, 1).sequence == "hop_up");
}

TEST_CASE("Player body integration: the clan's model, its sequences' speeds and playback rate") {
    auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto male = sim::Character::from_template(rules, "Player_Brujah", 1);
    const auto female = sim::Character::from_template(rules, "Player_Malkavian", 0);
    CHECK(game::player_body_model(rules, male) == "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl");
    CHECK(game::player_body_model(rules, female) ==
          "models/character/pc/female/malkavian/armor0/malkavian_female_armor_0.mdl");
    CHECK(game::player_body_model(rules, male, 4) == "models/character/pc/male/brujah/armor3/brujah_male_armor_3.mdl");

    // The walk's first column (the backward walk) covers 52 units in its
    // 1.5 s; the shared run's 123 in 1 s. Forward, the walk is 53.8 units/s.
    const auto data = fs.read("models/character/shared/male/move_and_ranged.mdl");
    REQUIRE(data);
    const auto file = std::make_shared<formats::MdlFile>(formats::parse_mdl(*data));
    auto find = [&](std::string_view label) {
        for (std::size_t s = 0; s < file->sequences.size(); ++s) {
            if (formats::iequals(file->sequences[s].label, label)) {
                return s;
            }
        }
        FAIL("sequence not found: " << label);
        return std::size_t{0};
    };
    const std::size_t walk = find("walk"), run = find("run");
    CHECK(anim::sequence_ground_speed(*file, file->sequences[walk]) == doctest::Approx(34.89f).epsilon(1e-3));
    CHECK(anim::sequence_ground_speed(*file, file->sequences[run]) == doctest::Approx(123.32f).epsilon(1e-3));
    CHECK(anim::sequence_ground_speed(*file, file->sequences[find("crouch")]) == 0.0f);
    const std::vector<float> forward(file->pose_parameters.size(), 0.0f);
    CHECK(anim::sequence_ground_speed(*file, file->sequences[walk], forward) == doctest::Approx(53.81f).epsilon(1e-3));

    // Changing the rate keeps the cycle where it was.
    anim::AnimationPlayer player(file->bones);
    player.play(file, walk, 0.0f);
    const float duration = anim::sequence_duration(*file, file->sequences[walk], forward); // 1.2 s forward.
    CHECK(player.cycle(0.3f) == doctest::Approx(0.3f / duration));
    player.set_rate(0.3f, 2.0f);
    CHECK(player.cycle(0.3f) == doctest::Approx(0.3f / duration));
    CHECK(player.cycle(0.5f) == doctest::Approx(0.7f / duration));
}

TEST_CASE("Screen shake: Source's, fading out, by distance") {
    const game::ShakeParams potence{10, 200, 0.5f, 750};
    SUBCASE("at the centre: within the amplitude, rolling up to a quarter of it, gone after the duration") {
        game::ScreenShake shake;
        shake.start(potence, {0, 0, 0}, {0, 0, 0}, 1.0f);
        REQUIRE(shake.active());
        float largest = 0;
        for (int i = 1; i <= 30; ++i) {
            const game::ShakeOffset o = shake.update(1.0f + i / 60.0f, 1 / 60.0f);
            for (const float v : o.offset) {
                CHECK(std::abs(v) <= 10.0f);
                largest = std::max(largest, std::abs(v));
            }
            CHECK(std::abs(o.roll) <= 2.5f);
        }
        CHECK(largest > 0.5f);
        const game::ShakeOffset after = shake.update(1.6f, 0.1f);
        CHECK(after.offset[0] == 0.0f);
        CHECK(after.roll == 0.0f);
        CHECK_FALSE(shake.active());
    }
    SUBCASE("beyond the radius nothing; a quarter of the way out three quarters of it") {
        game::ScreenShake far;
        far.start(potence, {0, 0, 0}, {800, 0, 0}, 0.0f);
        CHECK_FALSE(far.active());
        game::ScreenShake near(7), centre(7);
        near.start(potence, {0, 0, 0}, {187.5f, 0, 0}, 0.0f);
        centre.start(potence, {0, 0, 0}, {0, 0, 0}, 0.0f);
        const game::ShakeOffset a = near.update(0.1f, 0.1f), b = centre.update(0.1f, 0.1f);
        CHECK(a.offset[0] == doctest::Approx(b.offset[0] * 0.75f));
        CHECK(a.roll == doctest::Approx(b.roll * 0.75f));
    }
}

TEST_CASE("Dynamic lights: decaying, dying, the nearest four, packed") {
    render::DynamicLights lights;
    // A Potence hit's flash: 200, 200, 255, radius 500, half a second, 100 a second.
    lights.add({100, 0, 0}, 200, 200, 255, 0, 500, 0.5f, 100, 10.0f);
    auto now = lights.at(10.25f, {0, 0, 0});
    REQUIRE(now.size() == 1);
    CHECK(now[0].radius == doctest::Approx(475));
    CHECK(now[0].color[0] == doctest::Approx(200.0f / 255.0f));
    CHECK(now[0].color[2] == doctest::Approx(1.0f));
    CHECK(lights.at(10.5f, {0, 0, 0}).empty());

    // An exponent doubles; a light whose radius decays away is gone early.
    lights.add({0, 0, 0}, 255, 0, 0, 1, 50, 10, 100, 0.0f);
    CHECK(lights.at(0.0f, {0, 0, 0})[0].color[0] == doctest::Approx(2.0f));
    CHECK(lights.at(0.6f, {0, 0, 0}).empty());

    for (int i = 0; i < 6; ++i) {
        lights.add({static_cast<float>(i * 100), 0, 0}, 255, 255, 255, 0, 300, 1, 0, 20.0f);
    }
    now = lights.at(20.0f, {550, 0, 0});
    REQUIRE(now.size() == render::kMaxDynamicLights);
    CHECK(now[0].origin[0] == 500);
    CHECK(now[1].origin[0] == 400);

    // A light made with the key of one still there takes its place (a
    // shooter's muzzle flashes; te->DynamicLight's one key); keyless ones add.
    render::DynamicLights keyed;
    keyed.add({0, 0, 0}, 255, 192, 64, 10, 100, 0.05f, 2000, 30.0f, render::kMuzzleFlashLightKey + 1);
    keyed.add({10, 0, 0}, 255, 192, 64, 10, 100, 0.05f, 2000, 30.01f, render::kMuzzleFlashLightKey + 1);
    keyed.add({20, 0, 0}, 255, 192, 64, 10, 100, 0.05f, 2000, 30.01f, render::kMuzzleFlashLightKey + 2);
    keyed.add({30, 0, 0}, 200, 200, 255, 0, 500, 0.5f, 100, 30.01f);
    keyed.add({40, 0, 0}, 200, 200, 255, 0, 500, 0.5f, 100, 30.01f);
    now = keyed.at(30.02f, {0, 0, 0});
    REQUIRE(now.size() == 4);
    CHECK(now[0].origin[0] == 10);
    CHECK(now[0].radius == doctest::Approx(80));
    CHECK(now[0].color[0] == doctest::Approx(1024)); // 255 / 255 x 2^10.
    CHECK(now[0].color[2] == doctest::Approx(64.0f / 255.0f * 1024));
    CHECK(now[1].origin[0] == 20);

    // Packed into model space: relative to the origin, turned by the rows.
    const std::vector<render::DynamicLight> one{{{10, 20, 30}, {1, 0.5f, 0.25f}, 64}};
    const auto packed = render::pack_dynamic_lights(&one, 2.0f, {10, 0, 0}, {{{0, 1, 0}, {-1, 0, 0}, {0, 0, 1}}});
    CHECK(packed[0] == doctest::Approx(20));
    CHECK(packed[1] == doctest::Approx(0));
    CHECK(packed[2] == doctest::Approx(30));
    CHECK(packed[3] == doctest::Approx(64));
    CHECK(packed[4] == doctest::Approx(2));
    CHECK(packed[7] == 0); // It lights the world and the models.
    CHECK(packed[8] == doctest::Approx(0)); // Its direction (+x) turned too.
    CHECK(packed[9] == doctest::Approx(-1));
    CHECK(packed[13] == doctest::Approx(-2)); // No cone.
    CHECK(packed[render::kDynamicLightFloats + 3] == 0); // The second slot unused: radius 0.

    // OpenBL's steady light (a torch): told to the shaders, weaker with every
    // step from it, its colour kept, held near it, gone at its radius.
    std::vector<render::DynamicLight> torch{{{0, 0, 0}, {7.5f, 3.75f, 1.9f}, 215}};
    torch[0].steady = true;
    CHECK(render::pack_dynamic_lights(&torch, 1.0f)[7] == 4);
    float before = render::kSteadyMost;
    for (float d = 0; d < 215; d += 5) {
        const auto given = render::steady_given(torch[0].color, d * d, torch[0].radius);
        CHECK(given[0] < before);
        CHECK(given[0] > 0);
        CHECK(given[1] == doctest::Approx(given[0] / 2));
        before = given[0];
    }
    CHECK(render::steady_given(torch[0].color, 215.0f * 215.0f, 215)[0] == 0);
    CHECK(render::steady_given(torch[0].color, 0, 0)[0] == 0);

    // A light_dynamic's spot: on the models only, within its cones.
    render::DynamicLight spot;
    spot.radius = 120;
    spot.world = false;
    spot.direction = {0, 0, -1};
    spot.cos_inner = 0.9f;
    spot.cos_outer = 0.8f;
    render::DynamicLights made;
    made.add(spot, 0.1f, 0.0f, render::kLightDynamicKey);
    made.add(spot, 0.1f, 0.05f, render::kLightDynamicKey); // Remade: its key's place.
    const auto lit = made.at(0.06f, {0, 0, 0});
    REQUIRE(lit.size() == 1);
    const auto spot_packed = render::pack_dynamic_lights(&lit, 1.0f);
    CHECK(spot_packed[7] == 1); // Not the world.
    CHECK(spot_packed[10] == doctest::Approx(-1));
    CHECK(spot_packed[12] == doctest::Approx(0.9f));
    CHECK(spot_packed[13] == doctest::Approx(0.8f));
    CHECK(made.at(0.2f, {0, 0, 0}).empty()); // Not remade: gone.
}

TEST_CASE("Weapon stances: vampire.dll's tables, in order, then the player's translation") {
    using V = std::vector<std::string>;
    // The katana's own, then the shared one-hand table's, then the bat's.
    CHECK(game::player_weapon_activities("item_w_katana", "ACT_RUN_RELAXED") ==
          V{"ACT_RUN_RELAXED_KATANA", "ACT_RUN_RELAXED_MELEESHARED_ONEHAND", "ACT_RUN_RELAXED_BASEBALLBAT", "ACT_RUN"});
    // A melee weapon readied stands ready; a gun aims.
    CHECK(game::player_weapon_activities("item_w_fists", "ACT_AIM") ==
          V{"ACT_READY_FISTS", "ACT_READY_MELEESHARED_ONEHAND", "ACT_AIM"});
    CHECK(game::player_weapon_activities("item_w_glock_17c", "ACT_AIM") == V{"ACT_AIM_GLOCK", "ACT_AIM_PISTOL", "ACT_AIM"});
    // The fists relaxed walk and run plainly; the claws relaxed run their combat run.
    CHECK(game::player_weapon_activities("item_w_fists", "ACT_RUN_RELAXED").front() == "ACT_RUN");
    CHECK(game::player_weapon_activities("item_w_claws", "ACT_RUN_RELAXED").front() == "ACT_RUN_CLAWS");
    // The tiger's claws: their own table, then the claws'.
    CHECK(game::player_weapon_activities("item_w_chang_claw", "ACT_RUN").at(1) == "ACT_RUN_CLAWS");
    // The SMGs share one table with nothing behind it; the severed arm falls
    // on the bat's before the shared one.
    CHECK(game::player_weapon_activities("item_w_uzi", "ACT_IDLE") == V{"ACT_IDLE_SUBMACHINEGUN", "ACT_IDLE"});
    CHECK(game::player_weapon_activities("item_w_severed_arm", "ACT_IDLE") ==
          V{"ACT_IDLE_TIREIRON", "ACT_IDLE_BASEBALLBAT", "ACT_IDLE_MELEESHARED_ONEHAND", "ACT_IDLE"});
    // Hands: the plain walk.
    CHECK(game::player_weapon_activities("item_w_unarmed", "ACT_WALK_RELAXED") == V{"ACT_WALK"});

    // With a body's sequences: the first the model has.
    auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const game::ActivitySet have =
        game::model_activities(fs, "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl");
    REQUIRE(have.contains("ACT_RUN"));
    CHECK(game::first_present(game::player_weapon_activities("item_w_katana", "ACT_RUN_RELAXED"), have) ==
          "ACT_RUN_RELAXED_KATANA");
    CHECK(game::first_present(game::player_weapon_activities("item_w_katana", "ACT_AIM"), have) == "ACT_READY_KATANA");
    // The Shin Gunto's class has the katana's table; Chang's blade falls back on it.
    for (const char* act : {"ACT_IDLE", "ACT_AIM", "ACT_WALK", "ACT_RUN", "ACT_WALK_RELAXED", "ACT_RUN_RELAXED"}) {
        CHECK(game::player_weapon_activities("item_w_avamp_blade", act) ==
              game::player_weapon_activities("item_w_katana", act));
    }
    CHECK(game::first_present(game::player_weapon_activities("item_w_chang_blade", "ACT_RUN_RELAXED"), have) ==
          game::first_present(game::player_weapon_activities("item_w_katana", "ACT_RUN_RELAXED"), have));
    CHECK(game::player_weapon_activities("item_w_sheriff_sword", "ACT_AIM").front() == "ACT_READY_SHERIFFSWORD");
    CHECK(game::first_present(game::player_weapon_activities("item_w_thirtyeight", "ACT_IDLE"), have) == "ACT_IDLE_SMITH");
    // The fists have no idle of their own: the plain one.
    CHECK(game::first_present(game::player_weapon_activities("item_w_fists", "ACT_IDLE"), have) == "ACT_IDLE");
}

TEST_CASE("Reloading's other models: the hands' sequence and the body's layer, through the gun's table") {
    using V = std::vector<std::string>;
    // The hands' (SendWeaponAnim through ActivityOverride): the view's rows,
    // the SMGs' each their own.
    CHECK(game::player_view_activities("item_w_glock_17c", "ACT_VM_RELOAD") ==
          V{"ACT_VM_RELOAD_GLOCK", "ACT_VM_RELOAD_PISTOL", "ACT_VM_RELOAD"});
    CHECK(game::player_view_activities("item_w_uzi", "ACT_VM_RELOAD") == V{"ACT_VM_RELOAD_UZI", "ACT_VM_RELOAD"});
    CHECK(game::player_view_activities("item_w_mac_10", "ACT_VM_RELOAD") == V{"ACT_VM_RELOAD_MAC10", "ACT_VM_RELOAD"});
    CHECK(game::player_view_activities("item_w_unarmed", "ACT_VM_IDLE") == V{"ACT_VM_IDLE"});
    // The body's (SetAnimation's PLAYER_RELOAD).
    CHECK(game::player_weapon_activities("item_w_glock_17c", "ACT_RELOAD_LAYER") ==
          V{"ACT_RELOAD_LAYER_GLOCK", "ACT_RELOAD_LAYER_PISTOL", "ACT_RELOAD_LAYER"});

    auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const std::string gun = rules.item_defs.at("item_w_glock_17c").view_model;
    const std::string hands = "models/hands/male/shared/v_shared_male_hands.mdl";
    const std::string body = "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl";
    // The hands bring in the magazine as long as the gun takes to reload.
    const std::string hand = game::first_present(game::player_view_activities("item_w_glock_17c", "ACT_VM_RELOAD"),
                                                 game::model_activities(fs, hands));
    CHECK(hand == "ACT_VM_RELOAD_GLOCK");
    CHECK(game::sequence_seconds(fs, hands, hand) ==
          doctest::Approx(game::sequence_seconds(fs, gun, "ACT_VM_RELOAD")).epsilon(0.02));
    const std::string layer = game::first_present(game::player_weapon_activities("item_w_glock_17c", "ACT_RELOAD_LAYER"),
                                                  game::model_activities(fs, body));
    CHECK(layer == "ACT_RELOAD_LAYER_GLOCK");
    CHECK(game::sequence_seconds(fs, body, layer) > 1.0f);
    CHECK(game::sequence_seconds(fs, body, "no_such_activity") == 0.0f);
}

TEST_CASE("A shot's layer: ACT_RANGE_ATTACK1_LAYER through the gun's table, its rows without the 1") {
    using V = std::vector<std::string>;
    CHECK(game::player_weapon_activities("item_w_glock_17c", "ACT_RANGE_ATTACK1_LAYER") ==
          V{"ACT_RANGE_ATTACK_LAYER_GLOCK", "ACT_RANGE_ATTACK_LAYER_PISTOL", "ACT_RANGE_ATTACK1_LAYER"});
    CHECK(game::player_weapon_activities("item_w_uzi", "ACT_RANGE_ATTACK1_LAYER") ==
          V{"ACT_RANGE_ATTACK_LAYER_SUBMACHINEGUN", "ACT_RANGE_ATTACK1_LAYER"});
    CHECK(game::player_weapon_activities("item_w_ithaca_m_37", "ACT_RANGE_ATTACK1_LAYER").front() ==
          "ACT_RANGE_ATTACK_LAYER_M37");

    auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const std::string body = "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl";
    const game::ActivitySet have = game::model_activities(fs, body);
    for (const char* gun : {"item_w_glock_17c", "item_w_ithaca_m_37", "item_w_uzi"}) {
        const std::string layer =
            game::first_present(game::player_weapon_activities(gun, "ACT_RANGE_ATTACK1_LAYER"), have);
        CAPTURE(gun);
        CHECK(layer.starts_with("ACT_RANGE_ATTACK_LAYER_"));
        CHECK(game::sequence_seconds(fs, body, layer) > 0.0f);
    }
}

TEST_CASE("The bob: the eyes rise and fall with the speed across the ground, and the gun drifts") {
    // At 200 units a second the bob is 2 at most: 2 * (0.3 + 0.7 sin).
    // It comes up over the first steps (eased), then goes round every 0.8 s.
    game::ViewBob bob;
    CHECK(std::abs(bob.update(0.01f, 200.0f, true, true)) < 0.2f);
    for (int i = 1; i < 80; ++i) {
        bob.update(0.01f, 200.0f, true, true);
    }
    float lowest = 100.0f, highest = -100.0f;
    for (int i = 0; i < 80; ++i) { // One cycle.
        const float b = bob.update(0.01f, 200.0f, true, true);
        lowest = std::min(lowest, b);
        highest = std::max(highest, b);
    }
    CHECK(highest == doctest::Approx(2.0f).epsilon(0.01));
    CHECK(lowest == doctest::Approx(2.0f * (0.3f - 0.7f)).epsilon(0.02));
    // Kept within 4 at a sprint.
    game::ViewBob fast;
    for (int i = 0; i < 80; ++i) {
        CHECK(fast.update(0.01f, 2000.0f, true, true) <= 4.0f);
    }
    // Off the ground, or stopped dead, it goes, by no jump of the view: from
    // its highest (a quarter of a cycle on) under 0.4 units a hundredth of a
    // second, and gone within half a second.
    for (const bool stopped : {false, true}) {
        game::ViewBob b;
        float last = 0.0f;
        for (int i = 0; i < 100; ++i) {
            last = b.update(0.01f, 200.0f, true, true);
        }
        CHECK(last > 1.9f);
        for (int i = 0; i < 50; ++i) {
            const float now = b.update(0.01f, stopped ? 0.0f : 200.0f, true, stopped);
            CHECK(std::abs(now - last) < 0.4f);
            last = now;
        }
        CHECK(std::abs(last) < 0.01f);
    }
    // None in third person; a frame with no time keeps it.
    CHECK(bob.update(0.01f, 200.0f, false, true) == 0.0f);
    const float kept = bob.update(0.01f, 200.0f, true, true);
    CHECK(bob.update(0.0f, 200.0f, true, true) == kept);
    // Standing still, none.
    game::ViewBob still;
    CHECK(still.update(0.01f, 0.0f, true, true) == 0.0f);

    // The gun's drift: up to 0.6 units along x, 1.2 along y, 0.4 along z.
    const auto quarter = game::view_model_idle(3.14159265 / 2.0);
    CHECK(quarter[0] == doctest::Approx(-0.6f));
    CHECK(quarter[1] == doctest::Approx(0.0f).epsilon(0.001));
    CHECK(quarter[2] == doctest::Approx(-0.4f * std::sin(3.14159265f / 4.0f)));
}

TEST_CASE("Night vision: Auspex's level, Protean's five, and Obfuscate's cover by how far under it") {
    // None at work: the world as it is lit.
    CHECK(game::night_vision(0, false, 0.0f) == 0);
    // Auspex: its level to the power 1.5, times 5, cut short
    // (client.dll 0x1019dd73).
    CHECK(game::night_vision(1, false, 0.0f) == 5);
    CHECK(game::night_vision(2, false, 0.0f) == 14);
    CHECK(game::night_vision(3, false, 0.0f) == 25);
    CHECK(game::night_vision(4, false, 0.0f) == 40);
    CHECK(game::night_vision(5, false, 0.0f) == 55);
    CHECK(game::night_vision(9, false, 0.0f) == 55); // The server keeps the level within 0 and 5.
    CHECK(game::night_vision(-1, false, 0.0f) == 0);
    // Protean at work is level 5, whatever Auspex is (vampire.dll 0x100528af).
    CHECK(game::night_vision(0, true, 0.0f) == 55);
    CHECK(game::night_vision(2, true, 0.0f) == 55);
    // Obfuscate's cover: cl_obfuscate_nightvision (20) by the hidden fraction.
    CHECK(game::night_vision(0, false, 1.0f) == 20);
    CHECK(game::night_vision(0, false, 0.5f) == 10);
    CHECK(game::night_vision(0, false, 0.26f) == 5);
    CHECK(game::night_vision(0, false, 0.01f) == 0);
    // With Auspex too: the original's (55.9 + 20) x 1 under full cover, and
    // never less than Auspex's own on the way there (OpenBL's).
    CHECK(game::night_vision(5, false, 1.0f) == 75);
    CHECK(game::night_vision(5, false, 0.02f) == 56);
}

TEST_CASE("Obfuscate's look: the alpha eases under cover, and back the moment the cover breaks") {
    game::ObfuscateLook look;
    // Not at work: as ever.
    look.update(0, true, 1.0f);
    CHECK(look.alpha() == doctest::Approx(1.0f));
    CHECK(look.hidden() == doctest::Approx(0.0f));

    // Level 2 under cover: to (12 - 2) * 16 = 160 of 255 at 1020 a second,
    // so 95 takes under a tenth of a second.
    look.update(2, true, 0.05f);
    CHECK(look.alpha() == doctest::Approx(204.0f / 255.0f));
    CHECK(look.hidden() == doctest::Approx(1.0f - 44.0f / 95.0f));
    look.update(2, true, 0.05f);
    CHECK(look.alpha() == doctest::Approx(160.0f / 255.0f));
    CHECK(look.hidden() == doctest::Approx(1.0f));

    // The cover breaks with the discipline still at work: back to normal.
    look.update(2, false, 0.05f);
    CHECK(look.hidden() == doctest::Approx(1.0f - 51.0f / 95.0f));
    look.update(2, false, 0.05f);
    CHECK(look.alpha() == doctest::Approx(1.0f));
    CHECK(look.hidden() == doctest::Approx(0.0f));
    // And hidden again once the cover is back.
    look.update(2, true, 1.0f);
    CHECK(look.hidden() == doctest::Approx(1.0f));

    // Each level's alpha: 176, 160, 144, 128, 112.
    for (int level = 1; level <= 5; ++level) {
        game::ObfuscateLook at;
        at.update(level, true, 1.0f);
        CHECK(at.alpha() == doctest::Approx(static_cast<float>(16 * (12 - level)) / 255.0f));
        CHECK(at.hidden() == doctest::Approx(1.0f));
    }

    // The discipline ending: the hidden fraction is then measured from 192,
    // so it holds until the alpha passes that.
    look.update(0, true, 0.02f); // 160 + 20.4
    CHECK(look.hidden() == doctest::Approx(1.0f));
    look.update(0, true, 0.05f); // 231.4
    CHECK(look.hidden() == doctest::Approx(1.0f - 39.4f / 63.0f).epsilon(0.001));
    look.update(0, true, 1.0f);
    CHECK(look.hidden() == doctest::Approx(0.0f));
    // No time, no change.
    look.update(3, true, 0.0f);
    CHECK(look.alpha() == doctest::Approx(1.0f));
}

TEST_CASE("Third person: over the shoulder with a gun, and back behind the player") {
    const formats::Vec3 eye{0, 0, 64};
    const game::CameraTrace open = [](const formats::Vec3&, const formats::Vec3&, float) { return game::CameraHit{}; };
    constexpr float dt = 1.0f / 60.0f;
    // Facing east (yaw 0): right is -y.
    const auto run = [&](game::ThirdPersonCamera& camera, const game::CameraTrace& trace, float seconds, bool third = true,
                         float pitch = 0.0f) {
        game::CameraView view;
        for (float t = 0; t < seconds; t += dt) {
            view = camera.update(eye, pitch, 0.0f, third, dt, trace);
        }
        return view;
    };
    game::ThirdPersonCamera camera;
    const game::CameraView behind = run(camera, open, 3.0f);
    CHECK(behind.position[1] == doctest::Approx(0.0f));
    CHECK(camera.shoulder() == 0.0f);

    // Readied: it glides out to the right and closer, never far in a frame,
    // and looks along the line of sight, not down at the player.
    camera.set_shoulder(true, false);
    game::CameraView last = behind, view;
    float most = 0;
    for (float t = 0; t < 2.0f; t += dt) {
        view = camera.update(eye, 0.0f, 0.0f, true, dt, open);
        most = std::max(most, std::hypot(view.position[0] - last.position[0], view.position[1] - last.position[1],
                                         view.position[2] - last.position[2]));
        last = view;
    }
    CHECK(most < 2.0f);
    CHECK(camera.shoulder() == 1.0f);
    CHECK(view.position[1] == doctest::Approx(-22.0f).epsilon(0.01));
    CHECK(view.position[0] > behind.position[0] + 10.0f);
    CHECK(view.position[0] < -50.0f);
    CHECK(view.position[2] > eye[2]);
    CHECK(view.position[2] < behind.position[2]);
    CHECK(view.pitch == doctest::Approx(0.0f));
    CHECK(view.yaw == doctest::Approx(0.0f));
    // The view and the line of sight stay one, up and down as well.
    CHECK(run(camera, open, 1.0f, true, 20.0f).pitch == doctest::Approx(20.0f));
    run(camera, open, 1.0f);

    // The other shoulder, across.
    camera.set_shoulder(true, true);
    view = camera.update(eye, 0.0f, 0.0f, true, dt, open);
    CHECK(view.position[1] < -15.0f);
    CHECK(run(camera, open, 1.0f).position[1] == doctest::Approx(22.0f).epsilon(0.01));

    // A wall 20 units to the player's right: the arm's box, 9 units each
    // way, goes no nearer to it.
    const game::CameraTrace wall = [](const formats::Vec3& from, const formats::Vec3& to, float radius) {
        const float reach = -20.0f + radius;
        if (to[1] >= reach || from[1] <= to[1]) {
            return game::CameraHit{};
        }
        return game::CameraHit{std::max((from[1] - reach) / (from[1] - to[1]), 0.0f), {0, 1, 0}};
    };
    camera.set_shoulder(true, false);
    CHECK(run(camera, wall, 1.0f).position[1] == doctest::Approx(-11.0f).epsilon(0.01));

    // A corner behind the right shoulder: in from the shoulder until the
    // arm has its room beside it.
    const game::CameraTrace corner = [](const formats::Vec3& from, const formats::Vec3& to, float radius) {
        const float side = -20.0f + radius, face = -30.0f + radius; // Solid where y < -20 and x < -30.
        const float x = from[0] <= face ? 0.0f : to[0] >= face ? 1.0f : (from[0] - face) / (from[0] - to[0]);
        if (x >= 1.0f || from[1] + (to[1] - from[1]) * x >= side) {
            return game::CameraHit{}; // (The arm goes straight back: it meets the face or nothing.)
        }
        return game::CameraHit{x, {1, 0, 0}};
    };
    view = run(camera, corner, 1.0f);
    CHECK(view.position[1] == doctest::Approx(-22.0f / 3.0f).epsilon(0.01));
    CHECK(view.position[0] < -50.0f);
    // Going back towards such a corner, it is in from the shoulder by the
    // time it gets there: never far across in a frame.
    game::ThirdPersonCamera backing;
    backing.set_shoulder(true, false);
    backing.settle(true);
    float before = 0.0f, across = 0.0f;
    for (float x = 200.0f; x > 0.0f; x -= 205.0f * dt) {
        const formats::Vec3 p = backing.update({x, 0, 64}, 0.0f, 0.0f, true, dt, corner).position;
        across = std::max(across, x < 199.0f ? std::abs(p[1] - before) : 0.0f);
        before = p[1];
    }
    CHECK(across < 5.0f);

    // Put away: behind the player as before.
    camera.set_shoulder(false, false);
    view = run(camera, open, 10.0f); // (Its angle eases over a second.)
    CHECK(view.position[0] == doctest::Approx(behind.position[0]).epsilon(0.001));
    CHECK(view.position[1] == doctest::Approx(0.0f));
    CHECK(view.position[2] == doctest::Approx(behind.position[2]).epsilon(0.001));
    CHECK(view.pitch == doctest::Approx(behind.pitch).epsilon(0.001));

    // Out of first person it goes straight to the shoulder; and going in
    // with the gun put away it does not swing behind the player first.
    game::ThirdPersonCamera first;
    first.set_shoulder(true, false);
    first.update(eye, 0.0f, 0.0f, false, dt, open);
    CHECK(first.shoulder() == 0.0f);
    first.update(eye, 0.0f, 0.0f, true, dt, open);
    CHECK(first.shoulder() == 1.0f);
    run(first, open, 1.0f);
    first.set_shoulder(false, false);
    first.update(eye, 0.0f, 0.0f, false, dt, open);
    CHECK(first.shoulder() == 1.0f);
}
