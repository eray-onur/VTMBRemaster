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
        height_.reset();
        return view;
    }
    // client.dll works in Source's angles: pitch down positive.
    const float view_pitch = -pitch;

    // What the eyes look at: the line of sight traced up to aim_distance.
    const formats::Vec3 f = forward(view_pitch, yaw);
    const formats::Vec3 far{eye[0] + f[0] * s.aim_distance, eye[1] + f[1] * s.aim_distance,
                            eye[2] + f[2] * s.aim_distance};
    const float aim_fraction = trace(eye, far, 0.0f).fraction;
    const formats::Vec3 aim{eye[0] + (far[0] - eye[0]) * aim_fraction, eye[1] + (far[1] - eye[1]) * aim_fraction,
                            eye[2] + (far[2] - eye[2]) * aim_fraction};

    // The arm from the eyes to the camera: turned back from the line of sight
    // so that, seen from the camera at ideal_distance, the eyes and the aim
    // point are target_angle apart (the triangle eyes-aim-camera has that
    // angle at the camera). It stops at straight up.
    const float opposite = s.ideal_distance * std::sin(s.target_angle / kDegrees);
    const float to_aim = std::max(s.aim_distance * aim_fraction, opposite);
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
    view.position = {eye[0] + offset[0] * t, eye[1] + offset[1] * t, eye[2] + offset[2] * t};
    // The height trails on its spring (client.dll's camera damping): a jump
    // rises in the picture and comes down below it, then the camera settles.
    // The angles stay as they are.
    // On the ground the camera rides along with the eyes (slopes, stairs),
    // and only what is left of a jump's lag settles on the spring.
    const float target = view.position[2];
    if (!height_) {
        height_ = Height{target, 0.0f, target, 0.0f, airborne_};
    }
    Height& h = *height_;
    const float moved = target - h.last_target;
    // Taking off, the camera keeps the speed it had along the ground (the
    // jump itself is what it trails); landing, what is left is its lag.
    if (airborne_ && !h.air) {
        h.speed += h.ground_speed;
    }
    h.air = airborne_;
    // (A step up stairs moves it 18 units in a frame: not a speed to keep.)
    h.ground_speed = airborne_ || seconds <= 0.0f ? 0.0f : std::clamp(moved / seconds, -200.0f, 200.0f);
    if (!airborne_) {
        h.z += moved;
    }
    const float k = hit.fraction < 1.0f ? s.spring_wall : s.spring;
    const float damping = 2.0f * std::sqrt(k);
    for (float left = seconds; left > 0.0f; left -= 0.01f) {
        const float step = std::min(left, 0.01f);
        h.speed += (-k * (h.z - target) - damping * h.speed) * step;
        h.z += h.speed * step;
    }
    h.z = std::clamp(h.z, target - s.spring_max, target + s.spring_max);
    h.last_target = target;
    view.position[2] = h.z;
    view.pitch = -angle_normalize(camera_pitch);
    view.yaw = camera_yaw;
    body_alpha_ = std::clamp((distance * t - s.fade_end) / (s.fade_start - s.fade_end), 0.0f, 1.0f);
    return view;
}

} // namespace openbl::game
