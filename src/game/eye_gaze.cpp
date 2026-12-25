#include "openbl/game/eye_gaze.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr float kStep = 0.03f;       // Seconds per look update in a conversation (0x10290720).
constexpr float kCone = 0.866f;      // The look cone: 30 degrees from the head's facing (0x10325da0).
constexpr float kAhead = 25.0f;      // Units out to a point looked at without a target.

float length(const formats::Vec3& v) {
    return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

} // namespace

void EyeGaze::set_disposition(const DispositionParams& d) {
    if (started_ && d.name == d_.name && d.level == d_.level) {
        return;
    }
    // SetDisposition (0x102c0f70): the resting direction and the top-level rate.
    d_ = d;
    relative_ = d.default_direction;
    rate_ = d.eye_turn_rate;
}

formats::Vec3 EyeGaze::keypad_point(const formats::Vec3& eyes, const formats::Vec3& forward, int key) {
    // Source's angles: pitch down, yaw to the left.
    float pitch = std::atan2(-forward[2], std::sqrt(forward[0] * forward[0] + forward[1] * forward[1])) * kDegrees;
    float yaw = std::atan2(forward[1], forward[0]) * kDegrees;
    if (key >= 1 && key <= 9) {
        const int row = (key - 1) / 3, column = (key - 1) % 3; // Row 0: 1 2 3 (down); column 0: 1 4 7 (left).
        pitch += row == 0 ? 20.0f : row == 2 ? -20.0f : 0.0f;
        yaw += column == 0 ? 20.0f : column == 2 ? -20.0f : 0.0f;
    }
    const float p = pitch / kDegrees, y = yaw / kDegrees;
    return {eyes[0] + kAhead * std::cos(p) * std::cos(y), eyes[1] + kAhead * std::cos(p) * std::sin(y),
            eyes[2] - kAhead * std::sin(p)};
}

namespace {

bool in_cone(const formats::Vec3& eyes, const formats::Vec3& forward, const formats::Vec3& point) {
    const formats::Vec3 to{point[0] - eyes[0], point[1] - eyes[1], point[2] - eyes[2]};
    const float d = length(to);
    return d > 1e-3f && (to[0] * forward[0] + to[1] * forward[1] + to[2] * forward[2]) / d > kCone;
}

} // namespace

sim::EntityId pick_look(const formats::Vec3& eye, const formats::Vec3& head_forward, float body_yaw,
                        const formats::Vec3& origin, std::span<const LookCandidate> candidates, sim::EntityId self) {
    const float yaw = body_yaw / kDegrees;
    const formats::Vec3 centre{eye[0] + 300.0f * std::cos(yaw), eye[1] + 300.0f * std::sin(yaw), eye[2]};
    sim::EntityId best = sim::kNoEntity;
    float nearest = 16384.0f;
    for (const LookCandidate& c : candidates) {
        if (c.id == self) {
            continue;
        }
        // In the sphere: where it stands, or its head.
        const float reach = std::min(length({c.origin[0] - centre[0], c.origin[1] - centre[1], c.origin[2] - centre[2]}),
                                     length({c.eye[0] - centre[0], c.eye[1] - centre[1], c.eye[2] - centre[2]}));
        const float d = length({c.eye[0] - origin[0], c.eye[1] - origin[1], c.eye[2] - origin[2]});
        if (reach <= 300.0f && d < nearest && in_cone(eye, head_forward, c.eye)) {
            nearest = d;
            best = c.id;
        }
    }
    return best;
}

formats::Vec3 EyeGaze::update(float now, float dt, const formats::Vec3& eyes, const formats::Vec3& forward,
                              const std::optional<formats::Vec3>& partner) {
    Look look;
    look.partner = partner;
    return update(now, dt, eyes, forward, look);
}

formats::Vec3 EyeGaze::update(float now, float dt, const formats::Vec3& eyes, const formats::Vec3& forward,
                              const Look& look) {
    if (!started_) {
        // The first glance after an interval, not at once (the constructor's
        // 0 would glance on the first update; OpenBL waits).
        started_ = true;
        relative_ = d_.default_direction;
        rate_ = d_.eye_turn_rate;
        fidget_time_ = now + random(d_.min_interval, d_.max_interval);
    }
    // A map's look (CBaseCombatCharacter, vampire.dll 0x10325670, in place of
    // the NPC's own eye update, 0x10324785): the point while it is within
    // the cone, else 300 units ahead; no easing, no glances.
    if (look.scripted) {
        const formats::Vec3 point =
            in_cone(eyes, forward, *look.scripted)
                ? *look.scripted
                : formats::Vec3{eyes[0] + 300.0f * forward[0], eyes[1] + 300.0f * forward[1],
                                eyes[2] + 300.0f * forward[2]};
        current_ = goal_ = point;
        return point;
    }
    // The glance, once the eyes have reached where they were going.
    const bool arrived = current_ && goal_ &&
                         std::max({std::abs((*current_)[0] - (*goal_)[0]), std::abs((*current_)[1] - (*goal_)[1]),
                                   std::abs((*current_)[2] - (*goal_)[2])}) < 1.0f;
    if (arrived) {
        if (fidget_time_ && now > *fidget_time_) {
            if (now > step_time_) {
                rate_ = d_.fidget_turn_rate;
                const int point = fidget_point(step_);
                step_time_ = now + random(d_.hold_min, d_.hold_max);
                ++step_;
                if (point == -1) {
                    step_ = 0;
                    step_time_ = 0;
                    relative_ = d_.default_direction;
                    fidget_time_.reset();
                } else {
                    relative_ = point;
                }
            }
        } else {
            rate_ = d_.eye_turn_rate;
            if (!fidget_time_) {
                fidget_time_ = now + random(d_.min_interval, d_.max_interval);
            }
        }
    }
    // The goal: a keypad direction; else the partner, else the enemy, within
    // the cone; else a random look's target; else ahead.
    formats::Vec3 goal{eyes[0] + kAhead * forward[0], eyes[1] + kAhead * forward[1], eyes[2] + kAhead * forward[2]};
    if (look.partner) {
        suppress_until_ = now + 2.0f;
    }
    if (relative_ > 0) {
        goal = keypad_point(eyes, forward, relative_);
    } else if (look.partner && in_cone(eyes, forward, *look.partner)) {
        goal = *look.partner;
        look_target_ = sim::kNoEntity;
        look_until_ = -1e30f;
    } else if (look.enemy && in_cone(eyes, forward, *look.enemy)) {
        goal = *look.enemy;
        look_target_ = sim::kNoEntity;
        look_until_ = -1e30f;
    } else if (look.waypoint) {
        goal = *look.waypoint; // Walking a way: its next point (0x1026b810).
        look_target_ = sim::kNoEntity;
        look_until_ = -1e30f;
    } else if (now < suppress_until_) {
        look_target_ = sim::kNoEntity; // Random looks wait: it was just talking.
        look_until_ = -1e30f;
    } else {
        const auto find = [&](sim::EntityId id) -> const LookCandidate* {
            for (const LookCandidate& c : look.candidates) {
                if (c.id == id) {
                    return &c;
                }
            }
            return nullptr;
        };
        const LookCandidate* target = look_target_ != sim::kNoEntity ? find(look_target_) : nullptr;
        if (now >= look_until_ || (look_target_ != sim::kNoEntity && (!target || !in_cone(eyes, forward, target->eye)))) {
            look_target_ = pick_look(eyes, forward, look.body_yaw, look.origin, look.candidates, look.self);
            target = look_target_ != sim::kNoEntity ? find(look_target_) : nullptr;
            seed_ = seed_ * 1664525u + 1013904223u;
            look_until_ = now + (target ? static_cast<float>(1 + (seed_ >> 8) % 5u) : 0.5f);
        }
        if (target) {
            goal = target->eye;
        }
    }
    goal_ = goal;
    if (!current_) {
        current_ = goal;
    } else {
        // rate of the way per 0.03 s update, whatever the frame rate.
        const float k = 1.0f - std::pow(1.0f - std::clamp(rate_, 0.0f, 1.0f), std::max(dt, 0.0f) / kStep);
        for (std::size_t i = 0; i < 3; ++i) {
            (*current_)[i] += (goal[i] - (*current_)[i]) * k;
        }
    }
    return *current_;
}

float EyeGaze::random(float lo, float hi) {
    seed_ = seed_ * 1664525u + 1013904223u;
    return lo + (hi - lo) * static_cast<float>(seed_ >> 8) / 16777216.0f;
}

int EyeGaze::fidget_point(int step) {
    // 0x100ecc60: past the third, none; all -1, one at random.
    if (step >= 3) {
        return -1;
    }
    if (step == 0 && d_.fidget_points[0] == -1) {
        seed_ = seed_ * 1664525u + 1013904223u;
        return 1 + static_cast<int>((seed_ >> 8) % 9u);
    }
    return d_.fidget_points[static_cast<std::size_t>(step)];
}

} // namespace openbl::game
