#include "openbl/game/shells.hpp"

#include "openbl/anim/animation.hpp"
#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {

Shells::Shells(std::uint32_t seed) : rng_(seed) {
    shells_.reserve(kCapacity);
    gone_.reserve(kCapacity * 2);
    looks_.reserve(kCapacity * 3);
    sounds_.reserve(kMostSounds);
    for (auto& slots : free_) {
        slots.reserve(kCapacity);
    }
    clear();
}

void Shells::clear() {
    shells_.clear();
    gone_.clear();
    looks_.clear();
    sounds_.clear();
    clock_ = -1.0;
    traces_ = 0;
    for (auto& slots : free_) {
        slots.clear();
        for (std::size_t i = kCapacity; i-- > 0;) {
            slots.push_back(static_cast<std::uint16_t>(i));
        }
    }
}

std::size_t Shells::resting() const {
    return static_cast<std::size_t>(
        std::count_if(shells_.begin(), shells_.end(), [](const Shell& s) { return s.resting; }));
}

void Shells::let_go(const Shell& s) {
    free_[s.type].push_back(s.slot);
    if (gone_.size() < gone_.capacity()) {
        gone_.push_back({s.type, s.slot, true, {}, {}, 0.0f});
    }
}

void Shells::eject(const Ejection& e, const formats::Vec3& at, const formats::Vec3& forward,
                   const formats::Vec3& carried, const formats::Vec3& angles, double now) {
    auto uniform = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng_); };
    // (An event that asks for more than there is room for throws that many.)
    const int count = std::min(e.count, static_cast<int>(kCapacity));
    for (int i = 0; i < count; ++i) {
        const float speed = uniform(150.0f, 200.0f);
        formats::Vec3 v{};
        for (int k = 0; k < 3; ++k) {
            v[k] = forward[k] * speed + carried[k];
        }
        if (!e.clip()) {
            v[0] += uniform(-64.0f, 64.0f);
            v[1] += uniform(-64.0f, 64.0f);
            v[2] += uniform(0.0f, 64.0f);
        }
        const formats::Vec3 spin{uniform(-256.0f, 255.0f), uniform(-256.0f, 255.0f), uniform(-256.0f, 255.0f)};
        add(e.type, at, v, angles, spin, now);
    }
}

void Shells::add(int type, const formats::Vec3& at, const formats::Vec3& velocity, const formats::Vec3& angles,
                 const formats::Vec3& spin, double now) {
    if (type < 0 || type >= kTypes) {
        return;
    }
    if (shells_.size() >= kCapacity) {
        let_go(shells_.front()); // The oldest: most likely long at rest, and first to fade.
        shells_.erase(shells_.begin());
    }
    Shell s;
    s.type = static_cast<std::uint8_t>(type);
    s.slot = free_[s.type].back();
    free_[s.type].pop_back();
    s.at = s.was = at;
    s.angles = s.turned = angles;
    s.velocity = velocity;
    s.spin = spin;
    s.die = now + 5.0 + std::uniform_real_distribution<float>(0.0f, 1.0f)(rng_);
    shells_.push_back(s);
}

void Shells::update(double now, float gravity, const Trace& trace) {
    sounds_.clear();
    traces_ = 0;
    if (clock_ < 0.0 || now < clock_ || shells_.empty()) {
        clock_ = now;
    }
    // Behind by more than a few steps (a hitch): they go on from here.
    clock_ = std::max(clock_, now - kStep * kMostSteps);
    while (clock_ + kStep <= now) {
        clock_ += kStep;
        step(clock_, gravity, trace);
    }
    now_ = now;
}

void Shells::step(double now, float gravity, const Trace& trace) {
    std::erase_if(shells_, [&](Shell& s) {
        // Past its life: fading out, gone once its alpha reaches 0 (0x1003aa38).
        if (const double life = s.die - now; life < 0.0) {
            s.alpha = static_cast<float>(1.0 + life * kFadeSpeed);
            s.drawn = false;
            if (s.alpha <= 0.0f) {
                let_go(s);
                return true;
            }
        }
        s.was = s.at;
        s.turned = s.angles;
        if (s.resting) {
            // *OpenBL's:* on something that may go away, looked at again
            // four times a second, and off it falls.
            constexpr std::uint16_t kLook = 15;
            if (s.on_moving && ++s.rested >= kLook) {
                s.rested = 0;
                ++traces_;
                const Hit under = trace({s.at[0], s.at[1], s.at[2] + 1.0f}, {s.at[0], s.at[1], s.at[2] - 1.0f});
                if (!under.inside && under.fraction >= 1.0f) {
                    s.resting = s.drawn = false;
                }
            }
            return false;
        }
        s.drawn = false;
        if (!move(s, gravity, trace)) {
            let_go(s);
            return true;
        }
        return false;
    });
}

bool Shells::move(Shell& s, float gravity, const Trace& trace) {
    constexpr float dt = static_cast<float>(kStep);
    formats::Vec3 to{};
    for (int k = 0; k < 3; ++k) {
        to[k] = s.at[k] + s.velocity[k] * dt;
        s.angles[k] += s.spin[k] * dt;
    }
    ++traces_;
    const Hit hit = trace(s.at, to);
    if (hit.inside) {
        return false; // *OpenBL's:* closed in by a door, or thrown inside a wall: nobody sees it.
    }
    if (hit.fraction >= 1.0f) {
        s.at = to;
    } else {
        for (int k = 0; k < 3; ++k) {
            s.at[k] += s.velocity[k] * dt * hit.fraction;
        }
        float damp = 0.5f;
        // Come to rest on a floor while falling no faster than three steps
        // of gravity: a clip on its side, a shell level.
        if (hit.normal[2] > 0.9f && s.velocity[2] <= 0.0f && s.velocity[2] >= -3.0f * gravity * dt) {
            damp = 0.0f;
            s.resting = true;
            s.on_moving = hit.moves;
            s.rested = 0;
            if (s.type >= 3) {
                s.angles[0] = -90.0f;
            } else {
                s.angles[0] = s.angles[2] = 0.0f;
            }
        }
        hear(s, damp);
        if (damp != 0.0f) {
            // Off what it struck, mirrored; its yaw turned about.
            const float into = s.velocity[0] * hit.normal[0] + s.velocity[1] * hit.normal[1] +
                               s.velocity[2] * hit.normal[2];
            for (int k = 0; k < 3; ++k) {
                s.velocity[k] -= 2.0f * into * hit.normal[k];
            }
            s.angles[1] = -s.angles[1];
        }
        for (int k = 0; k < 3; ++k) {
            s.velocity[k] *= damp;
            if (damp != 0.0f || s.type < 3) {
                s.angles[k] *= 0.9f;
            }
        }
        s.turned = s.angles; // (Turned about at a blow: not spun through between two pictures.)
    }
    if (!s.resting) {
        s.velocity[2] -= gravity * dt;
    }
    return true;
}

void Shells::hear(const Shell& s, float damp) {
    // Coming to rest makes none; one falling slower than 200 one time in four.
    if (damp <= 0.0f) {
        return;
    }
    const float speed = std::abs(std::trunc(s.velocity[2]));
    if (speed < 200.0f && std::uniform_int_distribution<int>(0, 3)(rng_) != 0) {
        return;
    }
    const float volume = ejection_volume(s.type) * std::min(1.0f, speed / 350.0f);
    if (volume >= kSilent && sounds_.size() < kMostSounds) {
        sounds_.push_back({s.type, s.at, volume});
    }
}

const std::vector<Shells::Look>& Shells::changed() {
    looks_.assign(gone_.begin(), gone_.end());
    gone_.clear();
    const auto part = static_cast<float>(std::clamp((now_ - clock_) / kStep, 0.0, 1.0));
    for (Shell& s : shells_) {
        if (s.drawn) {
            continue;
        }
        Look l{s.type, s.slot, false, s.at, s.angles, s.alpha};
        for (int k = 0; k < 3; ++k) {
            l.at[k] = s.was[k] + (s.at[k] - s.was[k]) * part;
            l.angles[k] = s.turned[k] + (s.angles[k] - s.turned[k]) * part;
        }
        // At rest, and drawn there: left as it is until it fades or falls.
        s.drawn = s.resting && s.was == s.at;
        looks_.push_back(l);
    }
    return looks_;
}

std::vector<TimedEjection> sequence_ejections(const formats::MdlFile& mdl, std::string_view activity) {
    std::vector<TimedEjection> out;
    const auto seq = std::find_if(mdl.sequences.begin(), mdl.sequences.end(), [&](const formats::MdlSequence& s) {
        return formats::iequals(s.activity_name, activity);
    });
    if (seq != mdl.sequences.end()) {
        const float seconds = anim::sequence_duration(mdl, *seq);
        for (const formats::MdlEvent& ev : seq->events) {
            if (const auto e = ejection(ev.id, ev.options)) {
                out.push_back({ev.cycle * seconds, *e});
            }
        }
    }
    return out;
}

formats::Vec3 frame_angles(const formats::Vec3& forward, const formats::Vec3& left, const formats::Vec3& up) {
    constexpr float kDegrees = 57.29577951f;
    const float flat = std::hypot(forward[0], forward[1]);
    if (flat > 0.001f) {
        return {std::atan2(-forward[2], flat) * kDegrees, std::atan2(forward[1], forward[0]) * kDegrees,
                std::atan2(left[2], up[2]) * kDegrees};
    }
    return {std::atan2(-forward[2], flat) * kDegrees, std::atan2(-left[0], left[1]) * kDegrees, 0.0f};
}

} // namespace openbl::game
