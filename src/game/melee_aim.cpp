#include "openbl/game/melee_aim.hpp"

#include "openbl/anim/animation.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {

namespace {

constexpr float kDegrees = 57.29577951308232f;
// Half a character's collision box: a swing meets it this much nearer than
// its middle.
constexpr float kHalf = sim::kNpcHullMaxs[0];
// How far into its box a lengthened step brings the swing.
constexpr float kInto = 8.0f;

} // namespace

MeleeReach melee_reach(const MeleeAttack& attack, float pace) {
    MeleeReach out;
    if (attack.hits.empty() || attack.duration <= 0.0f) {
        return out;
    }
    // Swung with nobody about, as the player's is.
    MeleeFighter swing;
    swing.start(attack, 0.0f);
    constexpr float kStep = 0.02f;
    float last = 0.0f;
    for (const MeleeHitWindow& h : attack.hits) {
        last = std::max(last, h.end * attack.duration);
    }
    const MeleeMoves none;
    formats::Vec3 feet{};
    for (float t = kStep; t < last + kStep && t < attack.duration; t += kStep) {
        const auto m = swing.root_motion(t - kStep, t, 0.0f);
        const float moved = std::hypot(m[0], m[1], m[2]);
        const float share = pace > 0.0f && moved > pace * kStep ? pace * kStep / moved : 1.0f;
        feet[0] += m[0] * share;
        feet[1] += m[1] * share;
        for (const MeleeStrike& s : swing.update(none, t, feet, 0.0f)) {
            for (const auto& ray : s.rays) {
                if (ray[1][0] > out.ahead) {
                    out = {ray[1][0], t};
                }
            }
        }
    }
    return out;
}

std::optional<float> steer_of(std::uint32_t held) {
    const bool left = held & buttons::MoveLeft, right = held & buttons::MoveRight;
    if (left == right || (held & buttons::Back)) {
        return std::nullopt;
    }
    const float side = held & buttons::Forward ? 45.0f : 90.0f;
    return left ? side : -side;
}

std::optional<MeleeAim> melee_aim(const std::vector<MeleeTarget>& targets, const formats::Vec3& feet, float yaw,
                                  std::optional<float> steer, float reach) {
    // The best within `most` degrees of `way`: the nearest its line, the
    // nearer of two as near it.
    const auto best = [&](float way, float most) {
        std::optional<MeleeAim> found;
        float least = 0.0f;
        for (const MeleeTarget& t : targets) {
            const float dx = t.feet[0] - feet[0], dy = t.feet[1] - feet[1];
            const float distance = std::hypot(dx, dy);
            if (distance > reach || distance < 1.0f || std::abs(t.feet[2] - feet[2]) > kAimHeight) {
                continue;
            }
            const float to = std::atan2(dy, dx) * kDegrees;
            const float off = std::abs(std::remainder(to - way, 360.0f));
            if (off > most) {
                continue;
            }
            const float score = off / most + distance / reach + (t.down ? 1.0f : 0.0f);
            if (!found || score < least) {
                least = score;
                found = MeleeAim{t.id, to, distance, std::abs(std::remainder(to - yaw, 360.0f)) > kAimAhead};
            }
        }
        return found;
    };
    if (steer) {
        if (const auto side = best(yaw + *steer, kAimSteer)) {
            return side;
        }
    }
    return best(yaw, kAimAhead);
}

float melee_step(float ahead, float distance) {
    const float short_by = distance - kHalf + kInto - ahead;
    return ahead > 0.0f && distance <= melee_aim_reach(ahead) ? std::clamp(short_by, 0.0f, kAimStep) : 0.0f;
}

float melee_aim_reach(float ahead) {
    return ahead + kHalf - kInto + kAimStep;
}

} // namespace openbl::game
