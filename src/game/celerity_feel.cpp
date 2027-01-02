#include "openbl/game/celerity_feel.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {

void CelerityFeel::update(float own, float world, int level, const formats::Vec3& feet) {
    turned_ += std::max(own, 0.0f);
    if (level_ >= 0 && (level > 0) != (level_ > 0)) {
        turned_ = 0.0f;
        from_ = level;
    }
    level_ = level;
    for (Step& s : steps_) {
        s.age += std::max(world, 0.0f);
    }
    while (!steps_.empty() && steps_.back().age > kStepSeconds) {
        steps_.pop_back();
    }
    for (Grain& g : grains_) {
        g.age += std::max(world, 0.0f);
        // Light: slowed by the air, sinking slowly.
        const float drag = std::exp(-3.5f * std::max(world, 0.0f));
        for (float& v : g.velocity) {
            v *= drag;
        }
        g.velocity[2] -= 26.0f * std::max(world, 0.0f);
        for (std::size_t k = 0; k < 3; ++k) {
            g.position[k] += g.velocity[k] * std::max(world, 0.0f);
        }
        g.position[2] = std::max(g.position[2], g.floor);
    }
    std::erase_if(grains_, [](const Grain& g) { return g.age >= g.life; });
    if (level <= 0) {
        passed_.clear();
        return;
    }
    if (!steps_.empty()) {
        const formats::Vec3& last = steps_.front().at;
        const float dx = feet[0] - last[0], dy = feet[1] - last[1], dz = feet[2] - last[2];
        const float across = std::hypot(dx, dy), far = std::hypot(across, dz);
        if (far < kSteps) {
            return;
        }
        if (far > 200.0f) {
            steps_.clear(); // Put somewhere else.
        } else {
            const float w = std::max(across, 1e-3f);
            steps_.push_front({feet, {dx / w, dy / w, 0.0f}, 0.0f});
            return;
        }
    }
    steps_.push_front({feet, {}, 0.0f});
}

float CelerityFeel::widen() const {
    // Up quickly and back slowly.
    const auto pulse = [&](float up, float down) {
        if (turned_ < up) {
            const float t = turned_ / up;
            return t * t * (3.0f - 2.0f * t);
        }
        const float t = std::clamp(1.0f - (turned_ - up) / down, 0.0f, 1.0f);
        return t * t;
    };
    if (from_ > 0) {
        return 1.0f + (0.03f + 0.01f * static_cast<float>(std::min(from_, 5))) * pulse(0.1f, 0.5f);
    }
    return 1.0f - 0.035f * pulse(0.06f, 0.3f);
}

std::vector<CelerityFeel::Passing> CelerityFeel::passing(std::span<const Flying> bullets, const formats::Vec3& head) {
    std::vector<Passing> out;
    for (const Flying& b : bullets) {
        if (passed_.contains(b.number) || b.speed <= 0.0f) {
            continue;
        }
        float ahead = 0.0f;
        for (std::size_t k = 0; k < 3; ++k) {
            ahead += (head[k] - b.position[k]) * b.direction[k];
        }
        // The sound swells before it is there.
        if (ahead > b.speed * 0.06f || ahead < -b.speed * 0.06f) {
            continue;
        }
        Passing p;
        float off = 0.0f;
        for (std::size_t k = 0; k < 3; ++k) {
            p.at[k] = b.position[k] + b.direction[k] * ahead;
            off += (p.at[k] - head[k]) * (p.at[k] - head[k]);
        }
        off = std::sqrt(off);
        if (off >= kHeard) {
            continue;
        }
        passed_.insert(b.number);
        p.volume = 1.0f - 0.7f * off / kHeard;
        out.push_back(p);
    }
    return out;
}

formats::Vec3 CelerityFeel::stirred(const formats::Vec3& mote) const {
    const Step* by = nullptr;
    float most = 0.0f;
    for (const Step& s : steps_) {
        const float up = mote[2] - s.at[2];
        if (up < -8.0f || up > 84.0f) {
            continue;
        }
        const float off = std::hypot(mote[0] - s.at[0], mote[1] - s.at[1]);
        if (off >= kStirReach) {
            continue;
        }
        const float near = 1.0f - off / kStirReach;
        const float w = near * near * (1.0f - std::exp(-s.age / 0.04f)) * std::exp(-s.age / 0.4f);
        if (w > most) {
            most = w;
            by = &s;
        }
    }
    if (!by) {
        return mote;
    }
    // Drawn along after the player, turning as it settles.
    const float turn = by->age * 9.0f + 0.05f * (mote[0] + mote[1] + mote[2]);
    const formats::Vec3& d = by->direction;
    const float along = 30.0f * most, side = 18.0f * most * std::sin(turn), up = 14.0f * most * std::cos(turn);
    return {mote[0] + d[0] * along - d[1] * side, mote[1] + d[1] * along + d[0] * side, mote[2] + up};
}

void CelerityFeel::kick_up(const formats::Vec3& point, float light, std::mt19937& rng) {
    if (level_ <= 0) {
        return;
    }
    std::uniform_real_distribution<float> one(0.0f, 1.0f);
    const formats::Vec3 d = steps_.empty() ? formats::Vec3{} : steps_.front().direction;
    constexpr int kPuffs = 4;
    for (int i = 0; i < kPuffs + 6 + 2 * std::min(level_, 5) && grains_.size() < kMaxGrains; ++i) {
        const float around = one(rng) * 6.2831853f, out = 10.0f + 35.0f * one(rng), back = 20.0f + 50.0f * one(rng);
        Grain g;
        g.position = {point[0] + 3.0f * std::cos(around), point[1] + 3.0f * std::sin(around), point[2] + 0.5f};
        g.velocity = {out * std::cos(around) - d[0] * back, out * std::sin(around) - d[1] * back, 25.0f + 55.0f * one(rng)};
        g.floor = point[2] + 0.3f;
        g.light = light;
        g.size = 0.3f + 0.5f * one(rng);
        g.life = 0.5f + 0.5f * one(rng);
        if (i < kPuffs) {
            g.puff = true;
            g.size = 3.0f + 2.0f * one(rng);
            g.velocity[2] *= 0.5f;
            g.position[2] += 2.0f;
            g.floor += 2.0f;
        }
        grains_.push_back(g);
    }
}

void CelerityFeel::clear() {
    steps_.clear();
    passed_.clear();
    grains_.clear();
    level_ = -1;
    turned_ = 10.0f;
}

} // namespace openbl::game
