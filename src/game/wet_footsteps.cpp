#include "openbl/game/wet_footsteps.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {

namespace {

constexpr float kRadians = 3.14159265f / 180.0f;
constexpr float kGravity = 420.0f;

std::uint32_t hash_u(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float hash_cell(std::int32_t x, std::int32_t y) {
    const std::uint32_t h =
        hash_u((static_cast<std::uint32_t>(x) * 73856093u) ^ (static_cast<std::uint32_t>(y) * 19349663u));
    return static_cast<float>(hash_u(h) & 0xffffffu) / 16777216.0f;
}

float value_noise(float x, float y) {
    const float fx = std::floor(x), fy = std::floor(y);
    const auto ix = static_cast<std::int32_t>(fx), iy = static_cast<std::int32_t>(fy);
    float u = x - fx, v = y - fy;
    u = u * u * (3.0f - 2.0f * u);
    v = v * v * (3.0f - 2.0f * v);
    const float a = hash_cell(ix, iy), b = hash_cell(ix + 1, iy);
    const float c = hash_cell(ix, iy + 1), d = hash_cell(ix + 1, iy + 1);
    return std::lerp(std::lerp(a, b, u), std::lerp(c, d, u), v);
}

} // namespace

float puddle_at(float x, float y, float wet) {
    const float n = 0.7f * value_noise(x / 150.0f, y / 150.0f) + 0.3f * value_noise(x / 45.0f + 31.7f, y / 45.0f + 31.7f);
    const float threshold = 0.73f - 0.08f * wet;
    const float t = std::clamp((n - threshold) / 0.03f, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float WetFootsteps::Print::shown() const {
    // Whole for a while, then drying away.
    const float t = std::clamp(age / kPrintSeconds, 0.0f, 1.0f);
    return strength * (1.0f - t * t);
}

float WetFootsteps::soak(std::uint32_t id) const {
    const auto it = walkers_.find(id);
    return it != walkers_.end() ? it->second.soak : 0.0f;
}

WetFootsteps::Landed WetFootsteps::step(std::uint32_t id, const formats::Vec3& feet, float yaw, bool left, float force,
                                        const World& world) {
    Walker& w = walkers_[id];
    w.unseen = 0;
    force = std::clamp(force, 0.0f, 1.0f);
    // The foot: to its side, set down a little ahead.
    const float c = std::cos(yaw * kRadians), s = std::sin(yaw * kRadians);
    const float side = left ? kFootSide : -kFootSide, ahead = 3.0f + 7.0f * force;
    const std::optional<Ground> g = world.ground({feet[0] + c * ahead - s * side, feet[1] + s * ahead + c * side, feet[2]});
    if (!g) {
        return Landed::Nothing;
    }
    if (g->water) {
        w.soak = 1.0f;
        splash(*g, 1.0f, force, true, world);
        return Landed::Water;
    }
    if (g->puddle > 0.5f) {
        w.soak = 1.0f;
        splash(*g, 0.8f, force, true, world);
        return Landed::Puddle;
    }
    if (g->wet > 0.15f) {
        w.soak = std::max(w.soak * 0.9f, std::min(g->wet, 0.85f));
        if (force > 0.5f && g->wet > 0.4f) {
            splash(*g, 0.3f * g->wet, force, false, world); // Running: a few drops off the heel.
        }
        return Landed::Wet;
    }
    if (w.soak >= kSoakLeast) {
        if (g->takes_prints) {
            leave_print(*g, yaw, left, w.soak, world);
        }
        w.soak *= kSoakKept;
    }
    return Landed::Dry;
}

void WetFootsteps::walk(std::uint32_t id, const formats::Vec3& feet, float dt, const World& world) {
    Walker& w = walkers_[id];
    w.unseen = 0;
    if (!w.last || dt <= 0.0f) {
        w.last = w.last ? w.last : feet;
        return;
    }
    const float dx = feet[0] - (*w.last)[0], dy = feet[1] - (*w.last)[1];
    const float way = std::sqrt(dx * dx + dy * dy);
    w.last = feet;
    const float speed = way / dt;
    if (speed > 800.0f) { // Moved there, not walked.
        w.gone = 0;
        return;
    }
    if (speed < 8.0f) { // Standing, shifting about.
        return;
    }
    w.gone += way;
    if (w.gone < 20.0f + 0.28f * speed) {
        return;
    }
    w.gone = 0;
    w.left = !w.left;
    step(id, feet, std::atan2(dy, dx) / kRadians, w.left, std::clamp(speed / 220.0f, 0.3f, 1.0f), world);
}

void WetFootsteps::leave_print(const Ground& ground, float yaw, bool left, float strength, const World& world) {
    Print p;
    p.point = ground.point;
    p.normal = ground.normal;
    p.left = left;
    p.strength = strength;
    // Turned out a little, and laid along the ground.
    const float a = (yaw + (left ? 6.0f : -6.0f)) * kRadians;
    const formats::Vec3 d{std::cos(a), std::sin(a), 0};
    const float into = d[0] * p.normal[0] + d[1] * p.normal[1];
    formats::Vec3 f{d[0] - p.normal[0] * into, d[1] - p.normal[1] * into, -p.normal[2] * into};
    const float length = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (length < 0.5f) {
        return;
    }
    for (float& v : f) {
        v /= length;
    }
    p.forward = f;
    // Not over a step's edge: heel and toe on the same ground.
    for (const float along : {-kFootHalfLength, kFootHalfLength}) {
        const formats::Vec3 at{p.point[0] + f[0] * along, p.point[1] + f[1] * along, p.point[2] + f[2] * along};
        const std::optional<Ground> g = world.ground(at);
        if (!g || g->water || !g->takes_prints || std::abs(g->point[2] - at[2]) > 1.0f) {
            return;
        }
    }
    if (prints_.size() >= kMaxPrints) {
        prints_.pop_front();
    }
    prints_.push_back(p);
}

void WetFootsteps::splash(const Ground& ground, float size, float force, bool ring, const World& world) {
    const float light = std::clamp(world.light({ground.point[0], ground.point[1], ground.point[2] + 6.0f}), 0.0f, 1.0f);
    if (ring) {
        if (rings_.size() >= kMaxRings) {
            rings_.pop_front();
        }
        rings_.push_back({ground.point, size * (0.5f + 0.5f * force), light, 0.0f, !ground.water});
    }
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    const int count = static_cast<int>(size * (5.0f + 11.0f * force));
    for (int i = 0; i < count && drops_.size() < kMaxDrops; ++i) {
        const float around = unit(rng_) * 360.0f * kRadians;
        const float out = (18.0f + 45.0f * unit(rng_)) * (0.5f + 0.7f * force);
        const float up = (25.0f + 55.0f * unit(rng_)) * (0.5f + 0.7f * force);
        Drop d;
        d.position = {ground.point[0] + std::cos(around) * 3.0f, ground.point[1] + std::sin(around) * 3.0f,
                      ground.point[2] + 0.3f};
        d.velocity = {std::cos(around) * out, std::sin(around) * out, up};
        d.floor = ground.point[2];
        d.light = light;
        d.size = 0.12f + 0.16f * unit(rng_);
        drops_.push_back(d);
    }
}

void WetFootsteps::update(float dt) {
    if (dt <= 0.0f) {
        return;
    }
    for (auto it = walkers_.begin(); it != walkers_.end();) {
        Walker& w = it->second;
        w.soak = std::max(w.soak - dt / kSoakSeconds, 0.0f);
        w.unseen += dt;
        it = w.soak <= 0.0f && w.unseen > 5.0f ? walkers_.erase(it) : std::next(it);
    }
    for (Print& p : prints_) {
        p.age += dt;
    }
    std::erase_if(prints_, [](const Print& p) { return p.age >= kPrintSeconds; });
    for (Ring& r : rings_) {
        r.age += dt;
    }
    std::erase_if(rings_, [](const Ring& r) { return r.age >= kRingSeconds; });
    for (Drop& d : drops_) {
        d.age += dt;
        d.velocity[2] -= kGravity * dt;
        for (std::size_t k = 0; k < 3; ++k) {
            d.position[k] += d.velocity[k] * dt;
        }
    }
    std::erase_if(drops_, [](const Drop& d) { return d.position[2] < d.floor || d.age > 1.0f; });
}

void WetFootsteps::clear() {
    walkers_.clear();
    prints_.clear();
    rings_.clear();
    drops_.clear();
}

} // namespace openbl::game
