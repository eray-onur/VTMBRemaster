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

float dot(const formats::Vec3& a, const formats::Vec3& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// An angle difference brought into (-180, 180].
float wrap(float d) {
    d = std::fmod(d, 360.0f);
    if (d > 180.0f) {
        d -= 360.0f;
    } else if (d <= -180.0f) {
        d += 360.0f;
    }
    return d;
}

// From a to b by t, the short way round.
float lerp_angle(float a, float b, float t) {
    return a + wrap(b - a) * t;
}

// The angles (pitch up, yaw) looking along d.
std::array<float, 2> angles_of(const formats::Vec3& d) {
    const float flat = std::sqrt(d[0] * d[0] + d[1] * d[1]);
    return {std::atan2(d[2], flat) * kDegrees, std::atan2(d[1], d[0]) * kDegrees};
}

} // namespace

ShotCamera::ShotCamera(formats::CameraShot shot, CameraView from, float shot_fov, bool snap)
    : shot_(std::move(shot)), view_(from), from_(from), shot_fov_(shot_fov), snap_(snap) {}

formats::Vec3 ShotCamera::place(const formats::ShotPoint& point, const ShotPlacement& at) {
    const formats::Vec3& o = point.offset;
    if (point.attach == formats::ShotAttach::None || point.attach == formats::ShotAttach::FollowNoAngles) {
        return {at.position[0] + o[0], at.position[1] + o[1], at.position[2] + o[2]};
    }
    // [forward, left, up] in the facing (Source's AngleMatrix columns).
    const float yaw = at.yaw / kDegrees;
    const float c = std::cos(yaw);
    const float s = std::sin(yaw);
    return {at.position[0] + c * o[0] - s * o[1], at.position[1] + s * o[0] + c * o[1], at.position[2] + o[2]};
}

float ShotCamera::time_to_arrive(float speed, float top, float accel, float distance) {
    if (distance <= 0.0f) {
        return 0.0f;
    }
    const float a = std::max(accel, 1e-3f);
    const float v = std::max(speed, 0.0f);
    top = std::max(top, v);
    if (v * v / (2.0f * a) >= distance) {
        return 2.0f * distance / std::max(v, 1e-3f); // Braking all the way.
    }
    // Up to a peak, then braking; a cruise at the top speed if it is reached.
    const float peak = std::sqrt(a * distance + v * v * 0.5f);
    if (peak <= top) {
        return (peak - v) / a + peak / a;
    }
    const float up = (top * top - v * v) / (2.0f * a), down = top * top / (2.0f * a);
    return (top - v) / a + (distance - up - down) / top + top / a;
}

std::optional<formats::Vec3> ShotCamera::point(std::size_t i, const formats::ShotPoint& p, const ShotLocator& locate) {
    if (frozen_ && i < cached_.size() && cached_[i]) {
        return cached_[i];
    }
    const auto at = locate(p);
    if (!at) {
        return std::nullopt;
    }
    const formats::Vec3 placed = place(p, *at);
    if (frozen_ && i < cached_.size()) {
        cached_[i] = placed;
    }
    return placed;
}

void ShotCamera::move_towards(const formats::Vec3& to, float seconds) {
    // C_BaseCineCamera's move (client.dll 0x10001fe0): from rest at the
    // shot's acceleration up to its speed (never below 1), braking once the
    // stopping distance reaches what is left; there within 1 unit, and then
    // holding still until the goal is the distance tolerance away.
    const formats::Vec3 d = minus(to, view_.position);
    const float distance = length(d);
    const float tolerance = arrived_ ? std::max(shot_.distance_tolerance, 1.0f) : 1.0f;
    if (distance < tolerance) {
        arrived_ = true;
        reached_ = true;
        speed_ = 0.0f;
        return;
    }
    arrived_ = false;
    const float a = std::max(shot_.move_accel, 1e-3f);
    speed_ += (speed_ * speed_ / (2.0f * a) < distance ? a : -a) * seconds;
    speed_ = std::clamp(speed_, 1.0f, std::max(shot_.move_speed, 1.0f));
    const float step = std::min(speed_ * seconds, distance);
    for (int k = 0; k < 3; ++k) {
        view_.position[k] += d[k] / distance * step;
    }
}

void ShotCamera::turn_towards(const formats::Vec3& look, float seconds, float distance) {
    // C_BaseCineCamera's turn (0x10001d40): each angle on its own, settled
    // within 1 degree and then held until it is off by the angular
    // tolerance. Moving with SyncRotateOnMove it turns so as to finish as
    // the camera arrives; otherwise its rate rises at TurnAccel to
    // MaxTurnRate and falls again to stop on the angle.
    const formats::Vec3 to = minus(look, view_.position);
    if (length(to) < 1e-3f) {
        return;
    }
    const auto want = angles_of(to);
    float* angle[2] = {&view_.pitch, &view_.yaw};
    for (std::size_t k = 0; k < 2; ++k) {
        const float tolerance = settled_[k] ? std::max(shot_.angular_tolerance[k], 1.0f) : 1.0f;
        const float diff = wrap(want[k] - *angle[k]);
        if (std::abs(diff) <= tolerance) {
            settled_[k] = true;
            turn_rate_[k] = 0.0f;
            continue;
        }
        settled_[k] = false;
        float& rate = turn_rate_[k];
        if (shot_.sync_rotate_on_move && !arrived_) {
            rate = std::abs(diff) / std::max(time_to_arrive(speed_, shot_.move_speed, shot_.move_accel, distance), 1e-3f);
        } else {
            const float a = std::max(shot_.turn_accel, 1e-3f);
            const float top = std::abs(diff) > rate * rate / (2.0f * a) ? shot_.max_turn_rate[k] : 0.0f;
            rate = rate < top ? std::min(rate + a * seconds, top) : std::max(rate - a * seconds, top);
        }
        const float step = rate * seconds;
        *angle[k] = step >= std::abs(diff) ? *angle[k] + diff : *angle[k] + (diff > 0.0f ? step : -step);
    }
}

void ShotCamera::update(float seconds, const ShotLocator& locate) {
    const float dt = std::clamp(seconds, 0.0f, 1.0f);
    if (leaving_) {
        // Flying back: the angles and field of view in step with the distance covered.
        move_towards(leaving_->position, dt);
        const float progress =
            arrived_ || start_distance_ <= 0.0f
                ? 1.0f
                : std::clamp(1.0f - length(minus(leaving_->position, view_.position)) / start_distance_, 0.0f, 1.0f);
        view_.pitch = from_.pitch + (leaving_->pitch - from_.pitch) * progress;
        view_.yaw = lerp_angle(from_.yaw, leaving_->yaw, progress);
        view_.fov = from_.fov + (leaving_->fov - from_.fov) * progress;
        return;
    }
    const bool first = !started_;
    if (first) {
        started_ = true;
        frozen_ = shot_.start && shot_.start->attach == formats::ShotAttach::None;
    }
    // What it looks at: the target, or halfway between two.
    std::optional<formats::Vec3> look;
    std::vector<formats::Vec3> targets;
    for (std::size_t i = 0; i < shot_.targets.size(); ++i) {
        if (const auto p = point(2 + i, shot_.targets[i], locate)) {
            targets.push_back(*p);
        }
    }
    if (!targets.empty()) {
        formats::Vec3 sum{};
        for (const auto& t : targets) {
            for (int k = 0; k < 3; ++k) {
                sum[k] += t[k];
            }
        }
        look = formats::Vec3{sum[0] / static_cast<float>(targets.size()), sum[1] / static_cast<float>(targets.size()),
                             sum[2] / static_cast<float>(targets.size())};
    }
    std::optional<formats::Vec3> end = shot_.end ? point(1, *shot_.end, locate) : std::nullopt;
    if (end && look && shot_.auto_position && targets.size() >= 2) {
        // AutoPositionFromTarget (vampire.dll 0x1006f9c2): back along the
        // line from the look point until the lower target is in view, by the
        // shot's own field of view.
        const formats::Vec3& low = targets[0][2] < targets[1][2] ? targets[0] : targets[1];
        const formats::Vec3 dir = minus(*end, *look);
        const float dd = dot(dir, dir);
        if (dd > 1e-6f) {
            const float t = dot(minus(low, *look), dir) / dd;
            const formats::Vec3 q{(*look)[0] + dir[0] * t, (*look)[1] + dir[1] * t, (*look)[2] + dir[2] * t};
            const float d = length(minus(q, low));
            const float half = shot_.fov * 0.5f / kDegrees;
            const float r = d / std::max(std::sin(half), 1e-3f);
            const float far = std::sqrt(r * r + d * d);
            const float n = std::sqrt(dd);
            end = formats::Vec3{(*look)[0] + dir[0] / n * far, (*look)[1] + dir[1] / n * far,
                                (*look)[2] + dir[2] / n * far};
        }
    }
    goal_ = end;
    if (first) {
        // From the start point, looking at the target; or from the view.
        if (shot_.start) {
            if (const auto p = point(0, *shot_.start, locate)) {
                view_.position = *p;
                from_.position = *p;
                if (look) {
                    const auto a = angles_of(minus(*look, *p));
                    view_.pitch = a[0];
                    view_.yaw = a[1];
                }
            }
        }
        if (snap_ && end) {
            view_.position = *end;
            if (look) {
                const auto a = angles_of(minus(*look, *end));
                view_.pitch = a[0];
                view_.yaw = a[1];
            }
        }
        start_distance_ = end ? length(minus(*end, view_.position)) : 0.0f;
    }
    view_.fov = shot_fov_; // Taken at once (0x10001c20).
    if (end) {
        move_towards(*end, dt);
    } else {
        arrived_ = true;
        reached_ = true;
    }
    if (look) {
        turn_towards(*look, dt, end ? length(minus(*end, view_.position)) : 0.0f);
    }
}

void ShotCamera::leave(CameraView to, bool cut) {
    leaving_ = to;
    if (cut) {
        view_ = to;
        arrived_ = true;
        reached_ = true;
        return;
    }
    from_ = view_;
    start_distance_ = length(minus(to.position, view_.position));
    speed_ = 0.0f;
    arrived_ = false;
    reached_ = false;
}

} // namespace openbl::game
