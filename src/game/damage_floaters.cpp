#include "openbl/game/damage_floaters.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

// How long a number lasts, by its distance fraction: 0.7 + 0.3 t seconds,
// whole for the first half, fading over the second.
float duration(float t) {
    return 0.7f + 0.3f * t;
}

} // namespace

void DamageFloaters::reset() {
    waiting_.clear();
    flying_.clear();
}

std::array<float, 3> DamageFloaters::colour(int health) {
    // damage_floaters_color_max (255 200 0) from its threshold (90) up; below
    // it between the minimum (255 0 0) and the maximum by the hundredths.
    if (health >= 90) {
        return {1.0f, 200.0f / 255.0f, 0.0f};
    }
    const int h = std::clamp(health, 0, 100);
    return {1.0f, static_cast<float>(200 * h / 100) / 255.0f, 0.0f};
}

void DamageFloaters::hit(sim::EntityId victim, int amount, double) {
    amount = std::clamp(amount, 0, 999);
    for (Waiting& w : waiting_) {
        if (w.victim == victim) {
            w.amounts.push_back(amount);
            return;
        }
    }
    if (waiting_.size() >= kMostVictims) {
        return;
    }
    waiting_.push_back({victim, {amount}, -1e9});
}

void DamageFloaters::update(double time, const std::function<std::optional<formats::Vec3>(sim::EntityId)>& eyes,
                            const std::function<int(sim::EntityId)>& health, const formats::Vec3& view) {
    for (Waiting& w : waiting_) {
        if (w.amounts.empty() || time - w.last < kQueueSeconds) {
            continue;
        }
        const auto at = eyes ? eyes(w.victim) : std::nullopt;
        if (!at) {
            w.amounts.clear();
            continue;
        }
        Flying f;
        f.start = *at;
        f.born = time;
        f.t = distance_fraction(std::hypot((*at)[0] - view[0], (*at)[1] - view[1], (*at)[2] - view[2]));
        f.amount = w.amounts.back();
        f.colour = colour(health ? health(w.victim) : 100);
        w.amounts.pop_back();
        w.last = time;
        flying_.push_back(f);
    }
    // A victim's slot is free again once it has nothing waiting and its wait is over.
    std::erase_if(waiting_, [&](const Waiting& w) { return w.amounts.empty() && time - w.last >= kQueueSeconds; });
    std::erase_if(flying_, [&](const Flying& f) { return time - f.born >= duration(f.t); });
}

std::vector<DamageFloaters::Drawn> DamageFloaters::drawn(double time) const {
    std::vector<Drawn> out;
    for (const Flying& f : flying_) {
        const float age = static_cast<float>(time - f.born);
        const float life = duration(f.t);
        if (age < 0 || age >= life) {
            continue;
        }
        Drawn d;
        d.position = {f.start[0], f.start[1], f.start[2] + (50.0f + 50.0f * f.t) * age}; // Straight up, no gravity.
        d.amount = f.amount;
        d.colour = f.colour;
        d.alpha = age <= life * 0.5f ? 1.0f : std::clamp(1.0f - (age - life * 0.5f) / (life * 0.5f), 0.0f, 1.0f);
        d.scale = 0.3f + 0.6f * f.t;
        d.spacing = 5.0f + 3.0f * f.t;
        out.push_back(d);
    }
    return out;
}

} // namespace openbl::game
