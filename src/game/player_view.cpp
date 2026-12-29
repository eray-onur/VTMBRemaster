#include "openbl/game/player_view.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;

// Source's AngleVectors forward: pitch down positive.
formats::Vec3 forward(float pitch, float yaw) {
    const float p = pitch / kDegrees, y = yaw / kDegrees;
    return {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), -std::sin(p)};
}

float length(const formats::Vec3& v) {
    return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

// Into [0, 360), as Source's anglemod.
float angle_mod(float a) {
    a = std::fmod(a, 360.0f);
    return a < 0.0f ? a + 360.0f : a;
}

// Into [-180, 180).
float angle_normalize(float a) {
    return angle_mod(a + 180.0f) - 180.0f;
}

float smoothstep(float t) {
    return (3.0f - 2.0f * t) * t * t;
}

} // namespace

float camera_body_fade(float gap, const ThirdPersonSettings& s, bool whole) {
    const float start = std::min(s.fade_start, s.ideal_distance);
    const float end = std::clamp(s.fade_end, 0.0f, start);
    float alpha = 1.0f;
    if (gap <= end) {
        alpha = 0.0f;
    } else if (gap < start) {
        alpha = smoothstep((gap - end) / (start - end));
    }
    if (whole) {
        return alpha > 0.1f ? 1.0f : 0.0f;
    }
    // The draw takes alpha under 0.15 as none (0x100a195f, then x 255 as the render amount).
    return alpha < 0.15f ? 0.0f : alpha;
}

CameraClass parse_camera_class(std::string_view name) {
    if (formats::iequals(name, "ranged")) {
        return CameraClass::Ranged;
    }
    if (formats::iequals(name, "thrown")) {
        return CameraClass::Thrown;
    }
    if (formats::iequals(name, "force_1st")) {
        return CameraClass::ForceFirst;
    }
    if (formats::iequals(name, "melee")) {
        return CameraClass::Melee;
    }
    return CameraClass::NoSwitch;
}

void CameraMode::toggle(CameraClass wielded) {
    third_person_ = !third_person_;
    take_back(wielded);
}

void CameraMode::take_back(CameraClass wielded) {
    // The choice is kept for the classes that may have either view.
    const auto bit = static_cast<std::uint32_t>(wielded);
    if (wielded == CameraClass::Ranged || wielded == CameraClass::Thrown) {
        prefs_ = third_person_ ? prefs_ & ~bit : prefs_ | bit;
    }
    wield(wielded);
}

void CameraMode::wield(CameraClass wielded) {
    switch (wielded) {
    case CameraClass::NoSwitch:
        break;
    case CameraClass::ForceFirst:
        third_person_ = false;
        break;
    case CameraClass::Melee:
        third_person_ = true;
        break;
    default:
        third_person_ = (prefs_ & static_cast<std::uint32_t>(wielded)) == 0;
        break;
    }
}

float camera_approach(float current, float target, float tolerance, float speed, float time_constant, float seconds,
                      bool angles) {
    float diff = target - current;
    if (angles) {
        target = angle_mod(target);
        diff = angle_normalize(target - current);
        current = target - diff;
    }
    float step = seconds < time_constant ? diff * seconds / time_constant : diff;
    const float most = speed * seconds;
    step = std::clamp(step, -most, most);
    const float left = diff - step;
    if (left > tolerance) {
        return target - tolerance;
    }
    if (left < -tolerance) {
        return target + tolerance;
    }
    return current + step;
}

CameraView ThirdPersonCamera::update(const formats::Vec3& eye, float pitch, float yaw, bool third_person,
                                     float seconds, const CameraTrace& trace) {
    const ThirdPersonSettings& s = settings_;
    transition_ = std::clamp(transition_ + (third_person ? 1.0f : -1.0f) * s.transition_speed * seconds, 0.0f, 1.0f);
    CameraView view{eye, pitch, yaw};
    body_alpha_ = 1.0f;
    if (transition_ <= 0.0f) {
        smoothed_.reset();
        damp_.reset();
        return view;
    }
    // client.dll works in Source's angles: pitch down positive.
    const float view_pitch = -pitch;

    // The aim point: aim_distance along the line of sight, not traced
    // (0x100fcec0 traces it too, for the crosshair, but the camera is given
    // the untraced point), so walls in view do not move the camera.
    const formats::Vec3 f = forward(view_pitch, yaw);
    const formats::Vec3 aim{eye[0] + f[0] * s.aim_distance, eye[1] + f[1] * s.aim_distance,
                            eye[2] + f[2] * s.aim_distance};

    // The arm from the eyes to the camera: turned back from the line of sight
    // so that, seen from the camera at ideal_distance, the eyes and the aim
    // point are target_angle apart (the triangle eyes-aim-camera has that
    // angle at the camera). It stops at straight up.
    const float opposite = s.ideal_distance * std::sin(s.target_angle / kDegrees);
    const float to_aim = std::max(s.aim_distance, opposite);
    float arm_pitch = angle_mod(view_pitch - (std::acos(opposite / to_aim) * kDegrees + 90.0f - s.target_angle));
    arm_pitch = std::min(arm_pitch, 270.0f);
    float arm_yaw = yaw;
    if (smoothed_) {
        // It follows the view a tenth of a second behind, at most 30 degrees.
        arm_pitch = camera_approach(smoothed_->arm_pitch, arm_pitch, 30.0f, 60000.0f, 0.1f, seconds, true);
        arm_yaw = camera_approach(smoothed_->arm_yaw, arm_yaw, 30.0f, 60000.0f, 0.1f, seconds, true);
    }

    // As far out as there is room for a box of trace_radius; on a floor or a
    // ceiling, 7 units closer still, at once.
    const formats::Vec3 arm = forward(arm_pitch, arm_yaw);
    const formats::Vec3 out{eye[0] + arm[0] * s.ideal_distance, eye[1] + arm[1] * s.ideal_distance,
                            eye[2] + arm[2] * s.ideal_distance};
    const CameraHit hit = trace(eye, out, s.trace_radius);
    float distance = s.ideal_distance * hit.fraction;
    bool jump = !smoothed_;
    if (hit.fraction < 1.0f && length(hit.normal) > 1e-8f && std::abs(hit.normal[2]) >= 0.70710678f) {
        distance -= 7.0f;
        jump = true;
    }
    distance = std::max(distance, 0.0f);
    // A wall holds the camera in: its spring is the stiffer one.
    const bool walled = distance < s.ideal_distance;
    // Coming in is at once; going back out, at twice ideal_distance a second.
    if (!jump && distance > smoothed_->distance) {
        distance = camera_approach(smoothed_->distance, distance, 100000.0f, 2.0f * s.ideal_distance, 0.0f, seconds,
                                   false);
    }
    const formats::Vec3 offset{arm[0] * distance, arm[1] * distance, arm[2] * distance};

    // The camera looks halfway between the eyes and the aim point: turned
    // from the arm by 180 less half their angle seen from the camera.
    float half_angle = 180.0f - s.target_angle * 0.5f;
    const formats::Vec3 from_aim{offset[0] - (aim[0] - eye[0]), offset[1] - (aim[1] - eye[1]),
                                 offset[2] - (aim[2] - eye[2])};
    if (distance > 1e-3f && length(from_aim) > 1e-3f) {
        const float d = (offset[0] * from_aim[0] + offset[1] * from_aim[1] + offset[2] * from_aim[2]) /
                        (length(offset) * length(from_aim));
        half_angle = 180.0f - 0.5f * std::acos(std::clamp(d, -1.0f, 1.0f)) * kDegrees;
    }
    if (!jump) {
        half_angle = camera_approach(smoothed_->half_angle, half_angle, s.target_angle, 60.0f, 1.0f, seconds, true);
    }
    smoothed_ = Smoothed{arm_pitch, arm_yaw, distance, half_angle};

    // Between the views: the arm grows and the angles turn, eased.
    const float t = smoothstep(transition_);
    const float camera_pitch = view_pitch + angle_normalize(arm_pitch + half_angle - view_pitch) * t;
    const float camera_yaw = yaw + angle_normalize(arm_yaw - yaw) * t;
    // Where the camera belongs this frame.
    const formats::Vec3 place{eye[0] + offset[0] * t, eye[1] + offset[1] * t, eye[2] + offset[2] * t};
    // Its spring (0x100fd8b7..0x100fdb17). B is where the camera would be
    // had the eyes not moved since last frame along the camera's facing or
    // up and down: the eyes' move less last frame's lag, its part across
    // the camera's yaw taken away. It is sprung towards its place from where
    // it was last frame: B + dt ((1 - d)(B - last) - k (B - place)), with
    // d = 2 sqrt(k). Along the facing and up and down B is last frame's
    // camera, so the camera closes k dt of its lag each frame (4 a second:
    // it trails a run by speed / 4, a jump by about a quarter of a second);
    // across, it keeps to its place. Placed at once on entering the view,
    // on a floor or ceiling, and when the arm jumps.
    formats::Vec3 camera = place;
    if (!damp_ || jump) {
        damp_ = Damp{eye, place};
    }
    if (s.damping) {
        Damp& dm = *damp_;
        formats::Vec3 moved{eye[0] - dm.eye[0], eye[1] - dm.eye[1], eye[2] - dm.eye[2]};
        const float fx = std::cos(camera_yaw / kDegrees), fy = std::sin(camera_yaw / kDegrees);
        const float along = moved[0] * fx + moved[1] * fy;
        moved = {along * fx, along * fy, moved[2]};
        const formats::Vec3 b{place[0] - moved[0], place[1] - moved[1], place[2] - moved[2]};
        const float k = walled ? s.hookes_constant_wall : s.hookes_constant;
        const float d = 2.0f * std::sqrt(k);
        for (int i = 0; i < 3; ++i) {
            camera[i] = b[i] + seconds * ((1.0f - d) * (b[i] - dm.camera[i]) - k * (b[i] - place[i]));
        }
    }
    // OpenBL's: the spring leaves the camera behind a player who moves,
    // where the arm's trace has not looked, so the way from the eyes to it
    // is traced as the arm is and the camera stops at what is met. The
    // original places it with no further trace, and running slantwise along
    // a wall takes it inside (docs/CAMERA.md).
    float gap = distance * t;
    const formats::Vec3 lag{camera[0] - place[0], camera[1] - place[1], camera[2] - place[2]};
    if (length(lag) > 0.01f) {
        const CameraHit met = trace(eye, camera, s.trace_radius);
        if (met.fraction < 1.0f) {
            for (int i = 0; i < 3; ++i) {
                camera[i] = eye[i] + (camera[i] - eye[i]) * met.fraction;
            }
            gap = std::min(gap, length({camera[0] - eye[0], camera[1] - eye[1], camera[2] - eye[2]}));
        }
    }
    damp_ = Damp{{eye[0] + camera[0] - place[0], eye[1] + camera[1] - place[1], eye[2] + camera[2] - place[2]},
                 camera};
    view.position = camera;
    view.pitch = -angle_normalize(camera_pitch);
    view.yaw = camera_yaw;
    // Measured from the eyes along the arm, as eased (client.dll 0x100ff4f2:
    // the arm's length), or to the camera where a wall stopped it nearer.
    body_alpha_ = camera_body_fade(gap, s, whole_fade_);
    return view;
}

float ViewBob::update(float seconds, float ground_speed, bool first_person, bool on_ground) {
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kBob = 0.01, kCycle = 0.8, kUp = 0.5; // cl_bob, cl_bobcycle, cl_bobup
    if (!first_person) {
        return 0.0f;
    }
    if (seconds <= 0.0f) {
        return bob_;
    }
    if (!on_ground) {
        return 0.0f;
    }
    time_ += seconds;
    double cycle = (time_ - static_cast<int>(time_ / kCycle) * kCycle) / kCycle;
    cycle = cycle < kUp ? kPi * cycle / kUp : kPi + kPi * (cycle - kUp) / (1.0 - kUp);
    const double bob = ground_speed * kBob;
    bob_ = static_cast<float>(std::clamp(bob * 0.3 + bob * 0.7 * std::sin(cycle), -7.0, 4.0));
    return bob_;
}

formats::Vec3 view_model_idle(double time) {
    return {static_cast<float>(-std::sin(time * 1.0) * 0.3 * 0.5 * 4.0),
            static_cast<float>(-std::sin(time * 2.0) * 0.3 * 4.0),
            static_cast<float>(-std::sin(time * 0.5) * 0.1 * 4.0)};
}

void ObfuscateLook::update(int level, bool cover, float seconds) {
    level_ = std::clamp(level, 0, 5);
    const float target = level_ > 0 && cover ? 16.0f * static_cast<float>(12 - level_) : 255.0f;
    const float step = kRate * std::max(seconds, 0.0f);
    alpha_ = alpha_ < target ? std::min(alpha_ + step, target) : std::max(alpha_ - step, target);
}

float ObfuscateLook::hidden() const {
    const float low = 16.0f * static_cast<float>(12 - level_);
    return 1.0f - std::clamp((alpha_ - low) / (255.0f - low), 0.0f, 1.0f);
}

void InsightFocus::update(std::optional<std::uint32_t> target, int intensity, float seconds) {
    target_ = target;
    const float goal = target ? static_cast<float>(std::clamp(intensity, 0, 255)) / 255.0f * kScale : 0.0f;
    // 0x100cd9e0: straight toward it, by rate x the frame's time, never past.
    const float step = kRate * std::max(seconds, 0.0f);
    amount_ = amount_ < goal ? std::min(amount_ + step, goal) : std::max(amount_ - step, goal);
}

int insight_intensity(int auspex) {
    return std::clamp(auspex, 0, 5) * 255 / 5;
}

int night_vision(int auspex, bool protean, float hidden) {
    const double level = protean ? 5.0 : static_cast<double>(std::clamp(auspex, 0, 5));
    const double senses = std::pow(level, 1.5) * 5.0;
    // The original has (senses + 20) x hidden once hidden is over 0.01, so
    // with Auspex or Protean at work too the world goes dark for a moment as
    // the cover comes and goes (docs/ORIGINAL_ISSUES.md). OpenBL adds the
    // cover's share to the senses': the same at both ends, and the same
    // throughout with neither.
    return static_cast<int>(senses + 20.0 * static_cast<double>(std::clamp(hidden, 0.0f, 1.0f)));
}

} // namespace openbl::game
