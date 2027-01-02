#include "openbl/game/flamethrower.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace openbl::game {

bool is_flamethrower(std::string_view item) {
    return formats::iequals(item, "item_w_flamethrower");
}

void Flamethrower::clear() {
    const std::uint32_t number = number_;
    *this = {};
    number_ = number; // (Never given twice: the effects go by it.)
}

// Press (0x103e2ec0), release (0x103e2e70), empty (0x103e3240) and the fire
// itself (0x103e2f30), which goes on till the least time is over.
Flamethrower::Beat Flamethrower::trigger(bool held, int rounds, float now, float dt) {
    Beat beat;
    const bool press = held && !was_held_;
    was_held_ = held;
    if (held && !pressed_) {
        if (rounds > 0 && (press || !firing_)) {
            beat.lit = true;
            pressed_ = true;
            least_until_ = now + kLeastFire;
            if (!firing_) {
                link_due_ = round_due_ = 1.0f; // The first of both at once.
            }
            firing_ = true;
        } else if (press) {
            beat.empty = true;
        }
    } else if (!held && pressed_) {
        pressed_ = false;
        beat.out = true;
    }
    if (firing_ && !pressed_ && now >= least_until_) {
        firing_ = false;
    }
    if (!firing_) {
        return beat;
    }
    link_due_ += dt * kLinksPerSecond;
    round_due_ += dt * kRoundsPerSecond;
    beat.links = static_cast<int>(link_due_);
    beat.rounds = std::min(static_cast<int>(round_due_), rounds);
    link_due_ -= static_cast<float>(beat.links);
    beat.late = link_due_ / kLinksPerSecond;
    round_due_ -= std::floor(round_due_);
    if (beat.rounds >= rounds) { // Dry: the link of the last round still leaves.
        firing_ = false;
        beat.out = beat.out || pressed_;
        beat.empty = true;
        pressed_ = false;
    }
    return beat;
}

bool Flamethrower::put_away() {
    was_held_ = false;
    firing_ = false;
    return std::exchange(pressed_, false);
}

void Flamethrower::add(const formats::Vec3& at, const formats::Vec3& direction, const formats::Vec3& carried,
                       float first) {
    if (links_.size() >= kLinks) { // The oldest makes room (0x103e1c00).
        links_.erase(std::max_element(links_.begin(), links_.end(),
                                      [](const Link& a, const Link& b) { return a.age < b.age; }));
    }
    Link l;
    l.number = ++number_;
    l.position = at;
    for (std::size_t k = 0; k < 3; ++k) {
        l.velocity[k] = direction[k] * kLinkSpeed + carried[k];
    }
    l.first = std::max(first, 0.0f);
    links_.push_back(l);
}

// 0x103e19b0: the age, the drag over the step, the gravity, then the step.
void Flamethrower::fly(float dt, const Meets& meets) {
    if (dt <= 0.0f) {
        return;
    }
    std::erase_if(links_, [&](Link& l) {
        const float first = std::exchange(l.first, -1.0f);
        const float step = first >= 0.0f ? std::min(first, dt) : dt;
        l.age += step;
        if (l.age > kLinkLifetime) {
            return true;
        }
        const float kept = std::pow(kLinkDrag, step);
        for (float& v : l.velocity) {
            v *= kept;
        }
        l.velocity[2] -= kLinkGravity * step;
        const formats::Vec3 from = l.position;
        const formats::Vec3 to{from[0] + l.velocity[0] * step, from[1] + l.velocity[1] * step,
                               from[2] + l.velocity[2] * step};
        if (meets && meets(l, from, to)) {
            struck_.push_back(l.number);
            return true;
        }
        l.position = to;
        return false;
    });
}

std::vector<std::uint32_t> Flamethrower::take_struck() {
    return std::exchange(struck_, {});
}

const Flamethrower::Link* Flamethrower::near(const formats::Vec3& mins, const formats::Vec3& maxs) const {
    for (const Link& l : links_) {
        float d2 = 0.0f;
        for (std::size_t k = 0; k < 3; ++k) {
            const float d = l.position[k] - std::clamp(l.position[k], mins[k], maxs[k]);
            d2 += d * d;
        }
        if (d2 < kNodeRadius * kNodeRadius) {
            return &l;
        }
    }
    return nullptr;
}

bool Flamethrower::burns(sim::EntityId id, float now) {
    const auto [it, first] = burnt_.try_emplace(id, now);
    if (first) {
        return true;
    }
    if (now < it->second + kBurnEvery && now >= it->second) {
        return false;
    }
    it->second = now;
    return true;
}

// 0x103e2470: a node for three seconds.
bool Flamethrower::light_wood(const formats::Vec3& at, float now) {
    constexpr float kShownAgain = 2.0f;
    for (Wood& w : wood_) {
        const float dx = w.at[0] - at[0], dy = w.at[1] - at[1], dz = w.at[2] - at[2];
        if (now < w.until && dx * dx + dy * dy + dz * dz < kWoodApart * kWoodApart) {
            w.until = now + kWoodSeconds;
            if (now < w.shown + kShownAgain) {
                return false;
            }
            w.shown = now;
            return true;
        }
    }
    wood_.push_back({at, now + kWoodSeconds, now});
    return true;
}

// The cluster's think (0x103e20c0).
bool Flamethrower::wood_due(float now) {
    std::erase_if(wood_, [&](const Wood& w) { return now >= w.until; });
    if (wood_.empty()) {
        wood_next_ = now + kWoodEvery;
        return false;
    }
    if (now < wood_next_ && wood_next_ - now <= kWoodEvery) {
        return false;
    }
    wood_next_ = now + kWoodEvery;
    return true;
}

int Flamethrower::wood_at(const formats::Vec3& at) const {
    return static_cast<int>(std::count_if(wood_.begin(), wood_.end(), [&](const Wood& w) {
        const float dx = w.at[0] - at[0], dy = w.at[1] - at[1], dz = w.at[2] - at[2];
        return dx * dx + dy * dy + dz * dz < kWoodRadius * kWoodRadius;
    }));
}

} // namespace openbl::game
