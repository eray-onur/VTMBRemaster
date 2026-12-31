#include "openbl/game/camera.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr float kStep = 0.01f; // Seconds a step: the shortest the original client takes.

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

bool shot_fits(const formats::CameraShot& shot, const ShotLocator& locate, const ShotClear& clear) {
    const auto placed = [&](const formats::ShotPoint& p, ShotSlot slot) -> std::optional<formats::Vec3> {
        const auto at = locate(p, slot);
        return at ? std::optional(ShotCamera::place(p, *at)) : std::nullopt;
    };
    formats::Vec3 look{};
    for (std::size_t i = 0; i < shot.targets.size(); ++i) {
        const auto p = placed(shot.targets[i], i == 0 ? ShotSlot::Target1 : ShotSlot::Target2);
        if (!p) {
            return false;
        }
        for (std::size_t k = 0; k < 3; ++k) {
            look[k] += (*p)[k] / static_cast<float>(shot.targets.size());
        }
    }
    const auto open = [&](const std::optional<formats::ShotPoint>& p, ShotSlot slot) {
        if (!p) {
            return true;
        }
        const auto at = placed(*p, slot);
        return at && (shot.targets.empty() || clear(*at, look));
    };
    return open(shot.start, ShotSlot::Start) && open(shot.end, ShotSlot::End);
}

const formats::CameraShot* pick_shot(std::string_view name, const ShotFinder& find, const ShotLocator& locate,
                                     const ShotClear& clear, std::mt19937& rng) {
    std::vector<const formats::CameraShot*> fit;
    for (int i = 1;; ++i) {
        const formats::CameraShot* shot = find(std::string(name) + "_" + std::to_string(i));
        if (!shot) {
            break;
        }
        if (shot_fits(*shot, locate, clear)) {
            fit.push_back(shot);
        }
    }
    if (fit.empty()) {
        return nullptr;
    }
    return fit[std::uniform_int_distribution<std::size_t>(0, fit.size() - 1)(rng)];
}

ShotCamera::ShotCamera(formats::CameraShot shot, CameraView from, float shot_fov)
    : shot_(std::move(shot)), view_(from), before_(from), from_(from), shot_fov_(shot_fov),
      snap_(shot_.snap_on_shot_change),
      aims_(std::any_of(shot_.targets.begin(), shot_.targets.end(),
                        [](const formats::ShotPoint& p) { return p.anchor == formats::ShotAnchor::DialogTarget; })) {}

CameraView ShotCamera::drawn_view() const {
    const float t = std::clamp(accumulator_ / kStep, 0.0f, 1.0f);
    CameraView v = view_;
    for (int k = 0; k < 3; ++k) {
        v.position[k] = before_.position[k] + (view_.position[k] - before_.position[k]) * t;
    }
    v.pitch = before_.pitch + (view_.pitch - before_.pitch) * t;
    v.yaw = lerp_angle(before_.yaw, view_.yaw, t);
    v.fov = before_.fov + (view_.fov - before_.fov) * t;
    return v;
}

void ShotCamera::aim_back(CameraView& v, bool there) const {
    const float progress =
        there || start_distance_ <= 0.0f
            ? 1.0f
            : std::clamp(1.0f - length(minus(leaving_->position, v.position)) / start_distance_, 0.0f, 1.0f);
    v.pitch = from_.pitch + (leaving_->pitch - from_.pitch) * progress;
    v.yaw = lerp_angle(from_.yaw, leaving_->yaw, progress);
    v.fov = from_.fov + (leaving_->fov - from_.fov) * progress;
}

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
    // client.dll 0x100010f0 as coded, its odd short branch (sqrt(2a - x))
    // included: the footage's turn lag follows it.
    const float a = std::max(accel, 1e-3f);
    const auto stop = [&](float v) { return v * v / (2.0f * a); };
    const float top_stop = stop(top), now_stop = stop(speed);
    if (2.0f * top_stop < distance) {
        return std::abs((top - speed) / a) + (distance - (stop(top - speed) + top_stop)) / top + top / a;
    }
    if (!(now_stop < distance)) {
        return speed / a;
    }
    const float x = (distance - now_stop) * 0.5f;
    const float peak = std::sqrt(std::max(2.0f * a - x, 0.0f)) + speed;
    return std::abs((peak - speed) / a) + peak / a;
}

std::optional<formats::Vec3> ShotCamera::point(std::size_t i, const formats::ShotPoint& p, const ShotLocator& locate) {
    if (frozen_ && i < cached_.size() && cached_[i]) {
        return cached_[i];
    }
    // Points 0 and 1 are the start and the end, 2 on the targets.
    const ShotSlot slot = i == 0 ? ShotSlot::Start : i == 1 ? ShotSlot::End : i == 2 ? ShotSlot::Target1 : ShotSlot::Target2;
    const auto at = locate(p, slot);
    if (!at) {
        return std::nullopt;
    }
    const formats::Vec3 placed = place(p, *at);
    if (frozen_ && i < cached_.size()) {
        cached_[i] = placed;
    }
    return placed;
}

float ShotCamera::move_towards(const formats::Vec3& to) {
    // C_BaseCineCamera's move (client.dll 0x10001fe0): from rest at the
    // shot's acceleration up to its speed (never below 1), braking once the
    // stopping distance reaches what is left; there within 1 unit, and then
    // holding still until the goal is the distance tolerance away.
    const formats::Vec3 d = minus(to, view_.position);
    const float distance = length(d);
    near_ = distance < (near_ ? shot_.distance_tolerance : 1.0f);
    if (near_) {
        speed_ = 0.0f;
        reached_ = true;
        return distance;
    }
    const float a = std::max(shot_.move_accel, 1e-3f);
    speed_ += (speed_ * speed_ / (2.0f * a) < distance ? a : -a) * kStep;
    speed_ = std::clamp(speed_, 1.0f, std::max(shot_.move_speed, 1.0f));
    const float step = std::min(speed_ * kStep, distance);
    for (int k = 0; k < 3; ++k) {
        view_.position[k] += d[k] / distance * step;
    }
    return distance;
}

void ShotCamera::turn_towards(const formats::Vec3& look, float remaining) {
    // C_BaseCineCamera's turn (0x10001d40): each angle on its own, settled
    // within 1 degree and then held until it is off by the angular
    // tolerance. Moving with SyncRotateOnMove it turns to finish as the
    // camera arrives; otherwise its rate rises at TurnAccel to MaxTurnRate
    // and falls again to stop on the angle. (The original's clamp snaps a
    // turn crossing 0/360 and lets the rate dip below 0; OpenBL's does not.)
    // OpenBL's: a conversation's shot does not settle on its way. The
    // original's settles wherever its angle first comes within a degree of
    // the look, still moving, and holds it there while the look turns by up
    // to the tolerance, so the close-up could end up to 10 degrees off the
    // face, most of all begun in third person, from above. And an angle held
    // off by more than a sway of the head for a second comes back.
    const formats::Vec3 to = minus(look, view_.position);
    if (length(to) < 1e-3f) {
        return;
    }
    const auto want = angles_of(to);
    float* angle[2] = {&view_.pitch, &view_.yaw};
    for (std::size_t k = 0; k < 2; ++k) {
        const float diff = wrap(want[k] - *angle[k]);
        off_for_[k] = aims_ && settled_[k] && std::abs(diff) > kAimSlack ? off_for_[k] + kStep : 0.0f;
        if ((!aims_ || near_) && off_for_[k] <= kAimPatience &&
            std::abs(diff) <= (settled_[k] ? shot_.angular_tolerance[k] : 1.0f)) {
            settled_[k] = true;
            coming_back_[k] = false;
            turn_rate_[k] = 0.0f;
            continue;
        }
        coming_back_[k] = (coming_back_[k] || off_for_[k] > kAimPatience) && near_ &&
                          std::abs(diff) <= shot_.angular_tolerance[k];
        settled_[k] = false;
        float& rate = turn_rate_[k];
        if (shot_.sync_rotate_on_move && !near_) {
            const float t = time_to_arrive(speed_, shot_.move_speed, shot_.move_accel, remaining);
            rate = t > 0.0f ? std::abs(diff / t) : shot_.max_turn_rate[k];
        } else {
            const float a = std::max(shot_.turn_accel, 1e-3f);
            const float most = coming_back_[k] ? std::min(shot_.max_turn_rate[k], kAimRate) : shot_.max_turn_rate[k];
            const float top = std::abs(diff) > rate * rate / (2.0f * a) ? most : 0.0f;
            rate += rate > top ? -a * kStep : rate < top ? a * kStep : 0.0f;
            rate = std::clamp(rate, 0.0f, most);
        }
        const float step = std::min(rate * kStep, std::abs(diff));
        *angle[k] += diff > 0.0f ? step : -step;
    }
}

void ShotCamera::update(float seconds, const ShotLocator& locate) {
    // The original's client steps once a frame, never by less than 0.01 s,
    // so its camera runs fast above 100 frames a second (the footage's
    // fly-in, at about 125). OpenBL steps 0.01 s at a time, at any rate.
    accumulator_ += std::clamp(seconds, 0.0f, 1.0f);
    const bool first = !started_;
    if (first) {
        started_ = true;
        frozen_ = shot_.start && shot_.start->attach == formats::ShotAttach::None;
    }
    if (leaving_) {
        // Flying back: the angles and field of view in step with the distance covered.
        for (; accumulator_ >= kStep - 1e-6f; accumulator_ -= kStep) {
            before_ = view_;
            before_near_ = near_;
            move_towards(leaving_->position);
            stepped_ = true;
        }
        aim_back(view_, near_);
        aim_back(before_, before_near_); // (As it was aimed then.)
        return;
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
        const auto n = static_cast<float>(targets.size());
        look = formats::Vec3{sum[0] / n, sum[1] / n, sum[2] / n};
    }
    std::optional<formats::Vec3> end = shot_.end ? point(1, *shot_.end, locate) : std::nullopt;
    if (end && look && shot_.auto_position && targets.size() >= 2) {
        end = auto_position(*end, *look, targets[0], targets[1], shot_.fov);
    }
    goal_ = end;
    if (first) {
        // From the start point, looking at the target; or from the view. A
        // shot with SnapOnShotChange starts on its end point (0x10002390).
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
        view_.fov = shot_fov_; // Taken at once (0x10001c20).
        before_ = view_;
    }
    for (; accumulator_ >= kStep - 1e-6f; accumulator_ -= kStep) {
        before_ = view_;
        float remaining = 0.0f;
        if (end) {
            remaining = move_towards(*end);
        } else {
            near_ = true;
            reached_ = true;
        }
        if (look) {
            turn_towards(*look, remaining);
        }
        stepped_ = true;
    }
}

formats::Vec3 ShotCamera::auto_position(const formats::Vec3& goal, const formats::Vec3& look, const formats::Vec3& a,
                                        const formats::Vec3& b, float shot_fov) {
    // AutoPositionFromTarget (vampire.dll 0x1006f9c2): back along the line
    // from the look point, by the lower target's distance from that line and
    // the shot's own field of view (a sum under the root, as coded).
    const formats::Vec3& low = a[2] < b[2] ? a : b;
    const formats::Vec3 dir = minus(goal, look);
    const float dd = dot(dir, dir);
    if (dd <= 1e-6f) {
        return goal;
    }
    const float t = dot(minus(low, look), dir) / dd;
    const formats::Vec3 q{look[0] + dir[0] * t, look[1] + dir[1] * t, look[2] + dir[2] * t};
    const float d = length(minus(q, low));
    const float r = d / std::max(std::sin(shot_fov * 0.5f * 0.0174533f), 1e-3f);
    const float far = std::sqrt(r * r + d * d) / std::sqrt(dd);
    return {look[0] + dir[0] * far, look[1] + dir[1] * far, look[2] + dir[2] * far};
}

void ShotCamera::leave(CameraView to, bool cut) {
    leaving_ = to;
    if (cut) {
        view_ = to;
        before_ = to;
        near_ = true;
        stepped_ = true;
        reached_ = true;
        return;
    }
    from_ = view_;
    before_ = view_;
    start_distance_ = length(minus(to.position, view_.position));
    speed_ = 0.0f;
    near_ = false;
    before_near_ = false;
    stepped_ = false;
    reached_ = false;
}

} // namespace openbl::game
