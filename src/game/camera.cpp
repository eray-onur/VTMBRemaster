#include "openbl/game/camera.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;

float length(const formats::Vec3& v) {
    return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

formats::Vec3 minus(const formats::Vec3& a, const formats::Vec3& b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

// From a to b by t, the short way round.
float lerp_angle(float a, float b, float t) {
    float d = std::fmod(b - a, 360.0f);
    if (d > 180.0f) {
        d -= 360.0f;
    } else if (d < -180.0f) {
        d += 360.0f;
    }
    return a + d * t;
}

} // namespace

ShotCamera::ShotCamera(formats::CameraShot shot, CameraView from, float shot_fov)
    : shot_(std::move(shot)), view_(from), from_(from), shot_fov_(shot_fov), fixed_targets_(shot_.targets.size()) {}

formats::Vec3 ShotCamera::place(const formats::ShotPoint& point, const ShotPlacement& at) {
    const formats::Vec3& o = point.offset;
    if (point.attach == formats::ShotAttach::FollowNoAngles) {
        return {at.position[0] + o[0], at.position[1] + o[1], at.position[2] + o[2]};
    }
    // [forward, right, up] in the facing: right is forward turned 90 degrees
    // clockwise seen from above.
    const float yaw = at.yaw / kDegrees;
    const float c = std::cos(yaw);
    const float s = std::sin(yaw);
    return {at.position[0] + c * o[0] + s * o[1], at.position[1] + s * o[0] - c * o[1], at.position[2] + o[2]};
}

std::optional<formats::Vec3> ShotCamera::locate_point(const formats::ShotPoint& point,
                                                      std::optional<formats::Vec3>& fixed,
                                                      const ShotLocator& locate) const {
    if (fixed) {
        return fixed;
    }
    const auto at = locate(point);
    if (!at) {
        return std::nullopt;
    }
    const formats::Vec3 p = place(point, *at);
    if (point.attach == formats::ShotAttach::None) {
        fixed = p;
    }
    return p;
}

void ShotCamera::move_towards(const formats::Vec3& to, float seconds) {
    const formats::Vec3 d = minus(to, view_.position);
    const float distance = length(d);
    // Settled on a point that follows something: small moves of it are let be.
    if (arrived_ && distance <= shot_.distance_tolerance) {
        return;
    }
    // Full speed, slowing at the shot's acceleration to stop on the point.
    const float speed = std::min(shot_.move_speed, std::sqrt(2.0f * shot_.move_accel * distance));
    const float step = speed * seconds;
    if (step >= distance || distance < 0.5f) {
        view_.position = to;
        arrived_ = true;
        reached_ = true;
        return;
    }
    arrived_ = false;
    for (int k = 0; k < 3; ++k) {
        view_.position[k] += d[k] / distance * step;
    }
}

void ShotCamera::update(float seconds, const ShotLocator& locate) {
    std::optional<formats::Vec3> unfixed;
    std::optional<formats::Vec3> end;
    if (leaving_) {
        end = leaving_->position;
    } else if (shot_.end) {
        end = locate_point(*shot_.end, fixed_end_, locate);
    }
    if (!started_) {
        started_ = true;
        if (shot_.start) {
            if (const auto p = locate_point(*shot_.start, unfixed, locate)) {
                view_.position = *p;
                from_.position = *p;
            }
        }
        start_distance_ = end ? length(minus(*end, view_.position)) : 0.0f;
    }
    if (end) {
        move_towards(*end, seconds);
    } else {
        arrived_ = true;
        reached_ = true;
    }
    // How far along: the field of view (and, going back, the angles) change
    // with it.
    const float progress =
        arrived_ || start_distance_ <= 0.0f || !end
            ? 1.0f
            : std::clamp(1.0f - length(minus(*end, view_.position)) / start_distance_, 0.0f, 1.0f);
    if (leaving_) {
        view_.pitch = from_.pitch + (leaving_->pitch - from_.pitch) * progress;
        view_.yaw = lerp_angle(from_.yaw, leaving_->yaw, progress);
        view_.fov = from_.fov + (leaving_->fov - from_.fov) * progress;
        return;
    }
    view_.fov = from_.fov + (shot_fov_ - from_.fov) * progress;
    // Looking at the target, or halfway between two.
    formats::Vec3 sum{};
    int found = 0;
    for (std::size_t i = 0; i < shot_.targets.size(); ++i) {
        if (const auto p = locate_point(shot_.targets[i], fixed_targets_[i], locate)) {
            for (int k = 0; k < 3; ++k) {
                sum[k] += (*p)[k];
            }
            ++found;
        }
    }
    if (found == 0) {
        return;
    }
    const formats::Vec3 look = minus({sum[0] / found, sum[1] / found, sum[2] / found}, view_.position);
    const float flat = std::sqrt(look[0] * look[0] + look[1] * look[1]);
    if (flat > 1e-3f || std::abs(look[2]) > 1e-3f) {
        view_.yaw = std::atan2(look[1], look[0]) * kDegrees;
        view_.pitch = std::atan2(look[2], flat) * kDegrees;
    }
}

void ShotCamera::leave(CameraView to) {
    from_ = view_;
    start_distance_ = length(minus(to.position, view_.position));
    leaving_ = to;
    arrived_ = false;
    reached_ = false;
}

} // namespace openbl::game
