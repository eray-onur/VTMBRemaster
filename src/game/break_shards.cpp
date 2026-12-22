#include "openbl/game/break_shards.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {

int BreakShards::count_for(const formats::Vec3& size) {
    // (x + y) z + x y, times 0.00231481 (1 / 432), truncated (0x1003bcf5).
    const float faces = (size[0] + size[1]) * size[2] + size[0] * size[1];
    return std::clamp(static_cast<int>(faces * (1.0f / 432.0f)), 0, 100);
}

void BreakShards::add(const sim::World::BreakModel& b, double now) {
    if (b.model.empty()) {
        return;
    }
    const int count = b.count > 0 ? std::min(b.count, 100) : count_for(b.size);
    if (count <= 0) {
        return;
    }
    std::size_t model = static_cast<std::size_t>(std::find(models_.begin(), models_.end(), b.model) - models_.begin());
    if (model == models_.size()) {
        models_.push_back(b.model);
    }
    auto uniform = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng_); };
    auto chance = [&](int below) { return std::uniform_int_distribution<int>(0, 255)(rng_) < below; };
    // The break type (flags & BREAK_TYPEMASK, 0x4f): glass is drawn
    // translucent (kRenderTransTexture at 128), as is any with BREAK_TRANS.
    const int type = b.flags & 0x4f;
    const float r = b.randomization;
    for (int i = 0; i < count; ++i) {
        Shard s;
        s.model = model;
        // Somewhere in its box (each axis -0.5 to 0.5 of it).
        for (int k = 0; k < 3; ++k) {
            s.at[k] = b.origin[k] + uniform(-0.5f, 0.5f) * b.size[k];
        }
        // A studio model's body by its place in the count: the first 33 the
        // first, the next 33 the second, the rest the third (0x1003be42).
        s.body = i < 33 ? 0 : i < 66 ? 1 : 2;
        s.flags = kSlowGravity | kCollideWorld | kFadeOut;
        if (chance(200)) {
            s.flags |= kRotate;
            for (float& w : s.spin) {
                w = uniform(-256.0f, 255.0f);
            }
        }
        if (chance(100) && (b.flags & 0x10)) {
            s.flags |= kSmokeTrail; // (Nothing draws it: "FIXME: Reworkd smoketrail to be client side".)
        }
        s.renderamt = type == 1 || (b.flags & 0x20) ? 128.0f : 255.0f;
        s.alpha = s.renderamt;
        // Its velocity: the break's, scattered by the randomization: up by
        // 0 to it, across by up to it either way (0x1003bf6f; Source's
        // scatters up and down alike).
        s.velocity[2] = b.velocity[2] + uniform(0.0f, r);
        s.velocity[1] = b.velocity[1] + uniform(-r, r);
        s.velocity[0] = b.velocity[0] + uniform(-r, r);
        s.die = now + b.life + uniform(0.0f, 2.0f);
        shards_.push_back(s);
    }
}

void BreakShards::step(float dt, double now, float gravity, const Trace& trace) {
    const float slow_gravity = -gravity * dt * 0.5f; // [esp+0x48]: what slow gravity adds this frame.
    std::erase_if(shards_, [&](Shard& s) {
        // Past its life: fading out, gone once its alpha reaches 0 (0x1003aa38).
        const double life = s.die - now;
        if (life < 0) {
            if (!(s.flags & kFadeOut)) {
                return true;
            }
            const int a = static_cast<int>((1.0 + life * kFadeSpeed) * s.renderamt);
            if (a <= 0) {
                return true;
            }
            s.alpha = static_cast<float>(a);
        }
        const formats::Vec3 from = s.at;
        formats::Vec3 to{};
        for (int k = 0; k < 3; ++k) {
            to[k] = from[k] + s.velocity[k] * dt;
        }
        s.at = to;
        if (s.flags & kRotate) {
            for (int k = 0; k < 3; ++k) {
                s.angles[k] += s.spin[k] * dt;
            }
        }
        if ((s.flags & kCollideWorld) && trace) {
            const Hit hit = trace(from, to);
            if (hit.fraction != 1.0f) {
                for (int k = 0; k < 3; ++k) {
                    s.at[k] = from[k] + s.velocity[k] * dt * hit.fraction;
                }
                float damp = 1.0f; // bounceFactor.
                if (s.flags & (kGravity | kSlowGravity)) {
                    damp *= 0.5f;
                    // Come to rest on a floor while falling no faster than
                    // three frames of slow gravity.
                    if (hit.normal[2] > 0.9f && s.velocity[2] <= 0.0f && s.velocity[2] >= slow_gravity * 3.0f) {
                        damp = 0.0f;
                        s.flags &= ~(kGravity | kRotate | kSlowGravity | kSmokeTrail | kCollideWorld);
                        s.angles[0] = 0.0f;
                        s.angles[2] = 0.0f;
                    }
                }
                // (No sound: the client's PlaySound, 0x1003cfe0, has none
                // for any break type.)
                if (damp != 0.0f) {
                    // Off what it struck, mirrored; its yaw turned about.
                    const float proj = s.velocity[0] * hit.normal[0] + s.velocity[1] * hit.normal[1] +
                                       s.velocity[2] * hit.normal[2];
                    for (int k = 0; k < 3; ++k) {
                        s.velocity[k] -= 2.0f * proj * hit.normal[k];
                    }
                    s.angles[1] = -s.angles[1];
                }
                if (damp != 1.0f) {
                    for (float& v : s.velocity) {
                        v *= damp;
                    }
                    for (float& a : s.angles) {
                        a *= 0.9f;
                    }
                }
            }
        }
        if (s.flags & kGravity) {
            s.velocity[2] -= gravity * dt;
        } else if (s.flags & kSlowGravity) {
            s.velocity[2] += slow_gravity;
        }
        return false;
    });
}

std::vector<BreakShards::Piece> BreakShards::pieces() const {
    std::vector<Piece> out;
    out.reserve(shards_.size());
    for (const Shard& s : shards_) {
        out.push_back({&models_[s.model], s.body, s.at, s.angles, s.alpha / 255.0f});
    }
    return out;
}

} // namespace openbl::game
