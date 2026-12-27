#include "openbl/game/dust_motes.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <string_view>

namespace openbl::game {

namespace {

float hash(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return static_cast<float>(x & 0xffffffu) / 16777216.0f;
}

formats::Vec3 cross(const formats::Vec3& a, const formats::Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

formats::Vec3 normalized(const formats::Vec3& v) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return l > 1e-6f ? formats::Vec3{v[0] / l, v[1] / l, v[2] / l} : formats::Vec3{0, 0, 1};
}

float smoothstep(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// An entity's value for `key`, whatever the key's case; empty without it.
std::string_view value_of(const formats::BspEntity& e, std::string_view key) {
    for (const auto& [k, v] : e) {
        if (k.size() == key.size() &&
            std::equal(k.begin(), k.end(), key.begin(), [](char a, char b) {
                return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
            })) {
            return v;
        }
    }
    return {};
}

float number_of(const formats::BspEntity& e, std::string_view key) {
    float v = 0.0f;
    std::sscanf(std::string(value_of(e, key)).c_str(), "%f", &v);
    return v;
}

// How far a mote has gone along a level axis `age` seconds after it set
// off at `speed`: its speed goes to none (the wind's) by kDustWindPull a
// second, and stays there.
float level_travel(float speed, float age) {
    const float stop = std::abs(speed) / kDustWindPull;
    const float t = std::min(age, stop);
    return speed * t - (speed < 0.0f ? -0.5f : 0.5f) * kDustWindPull * t * t;
}

// Every leaf's contents of the tree from `head`, together.
std::int32_t tree_contents(const formats::BspFile& bsp, std::int32_t head) {
    std::int32_t all = 0;
    std::vector<std::int32_t> open{head};
    // A tree of n nodes has n + 1 leaves: a file with a loop in it ends.
    for (std::size_t seen = 0; !open.empty() && seen <= bsp.nodes.size() * 2 + 1; ++seen) {
        const std::int32_t node = open.back();
        open.pop_back();
        if (node < 0) {
            const auto leaf = static_cast<std::size_t>(-static_cast<std::int64_t>(node) - 1);
            all |= leaf < bsp.leafs.size() ? bsp.leafs[leaf].contents : 0;
        } else if (static_cast<std::size_t>(node) < bsp.nodes.size()) {
            open.push_back(bsp.nodes[static_cast<std::size_t>(node)].children[0]);
            open.push_back(bsp.nodes[static_cast<std::size_t>(node)].children[1]);
        }
    }
    return all;
}

} // namespace

std::vector<DustVolume> dust_volumes(const formats::BspFile& bsp) {
    std::vector<DustVolume> out;
    for (std::size_t i = 0; i < bsp.entities.size(); ++i) {
        const formats::BspEntity& e = bsp.entities[i];
        const std::string_view model = value_of(e, "model");
        if (value_of(e, "classname") != "func_dustmotes" || model.size() < 2 || model[0] != '*') {
            continue;
        }
        DustVolume v;
        v.model = static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10));
        if (v.model == 0 || v.model >= bsp.models.size()) {
            continue;
        }
        v.mins = bsp.models[v.model].mins;
        v.maxs = bsp.models[v.model].maxs;
        v.contents = tree_contents(bsp, bsp.models[v.model].head_node);
        // Where it is in the world: the clusters at its middle, its
        // corners, and halfway to each.
        for (int s = 0; s < 17; ++s) {
            formats::Vec3 at{};
            for (std::size_t a = 0; a < 3; ++a) {
                const bool high = ((s % 8) >> a) & 1;
                const float t = s == 16 ? 0.5f : s < 8 ? (high ? 1.0f : 0.0f) : (high ? 0.75f : 0.25f);
                at[a] = v.mins[a] + (v.maxs[a] - v.mins[a]) * t;
            }
            const std::size_t leaf = bsp.leaf_at(at);
            const std::int32_t cluster = leaf < bsp.leafs.size() ? bsp.leafs[leaf].cluster : -1;
            if (cluster >= 0 && std::find(v.clusters.begin(), v.clusters.end(), cluster) == v.clusters.end()) {
                v.clusters.push_back(cluster);
            }
        }
        int r = 0, g = 0, b = 0;
        std::sscanf(std::string(value_of(e, "Color")).c_str(), "%d %d %d", &r, &g, &b);
        v.color = {std::clamp(r, 0, 255) / 255.0f, std::clamp(g, 0, 255) / 255.0f, std::clamp(b, 0, 255) / 255.0f};
        v.opacity = std::clamp(number_of(e, "Alpha"), 0.0f, 255.0f) / 255.0f;
        // The maps' go up to 60; OpenBL's: no more than kDustRateMost, so
        // that a mod's mistake cannot fill the memory with motes.
        v.rate = std::min(number_of(e, "SpawnRate"), kDustRateMost);
        v.life_min = number_of(e, "LifetimeMin");
        v.life_max = number_of(e, "LifetimeMax");
        v.speed = number_of(e, "SpeedMax");
        v.size_min = number_of(e, "SizeMin") * 1.0e-4f;
        v.size_max = number_of(e, "SizeMax") * 1.0e-4f;
        v.seen = number_of(e, "DistMax");
        v.seed = static_cast<std::uint32_t>(i);
        // CFunc_Dust::KeyValue (vampire.dll 0x10113e70): a value starting
        // with "1" turns it off, or freezes it; a frozen one makes no
        // motes (the client's timer, 0x100bab00).
        v.on = !value_of(e, "StartDisabled").starts_with('1') && !value_of(e, "Frozen").starts_with('1');
        out.push_back(v);
    }
    return out;
}

void volume_motes(const formats::BspFile& bsp, const DustVolume& volume, std::int32_t inside, float time,
                  const formats::Vec3& eye, const formats::Vec3& forward, float pixel, std::vector<DustMote>& out,
                  DustBirths* kept) {
    const float longest = std::max(volume.life_min, volume.life_max);
    if (!volume.on || volume.rate <= 0.0f || longest <= 0.0f || volume.seen <= 0.0f || volume.opacity <= 0.0f ||
        !(volume.contents & inside)) {
        return;
    }
    // Its box, as far out as a mote drifts, against the depths motes are
    // drawn at.
    const float drift = volume.speed * longest;
    float nearest = std::numeric_limits<float>::max(), farthest = std::numeric_limits<float>::lowest();
    for (int corner = 0; corner < 8; ++corner) {
        float depth = 0.0f;
        for (std::size_t a = 0; a < 3; ++a) {
            depth += (((corner >> a) & 1 ? volume.maxs[a] : volume.mins[a]) - eye[a]) * forward[a];
        }
        nearest = std::min(nearest, depth);
        farthest = std::max(farthest, depth);
    }
    if (farthest + drift < kDustNearest || nearest - drift > volume.seen) {
        return;
    }
    // Facing the view, as the original's are.
    const formats::Vec3 right = normalized(cross(forward, std::abs(forward[2]) < 0.99f ? formats::Vec3{0, 0, 1}
                                                                                         : formats::Vec3{1, 0, 0}));
    const formats::Vec3 up = cross(right, forward);
    // Those born in the last `longest` seconds: mote k at k over the rate.
    const double now = time;
    const auto first = static_cast<std::int64_t>(std::floor((now - longest) * volume.rate)) + 1;
    const auto last = static_cast<std::int64_t>(std::floor(now * volume.rate));
    // Their births: those kept from the last call that are still in that
    // span, and the rest worked out.
    DustBirths own;
    DustBirths& births = kept ? *kept : own;
    const auto held = static_cast<std::int64_t>(births.born.size());
    if (births.inside != inside || first < births.first || first >= births.first + held) {
        births.born.clear();
    } else {
        births.born.erase(births.born.begin(), births.born.begin() + (first - births.first));
    }
    births.inside = inside;
    births.first = first;
    for (std::int64_t k = first + static_cast<std::int64_t>(births.born.size()); k <= last; ++k) {
        const std::uint32_t h = (volume.seed * 7919u + 17u) ^ (static_cast<std::uint32_t>(k) * 0x9e3779b9u);
        DustBirths::Born b;
        b.life = volume.life_min + (volume.life_max - volume.life_min) * hash(h + 1);
        // Its place: the first of some random points of the box that is
        // inside the brush (client.dll 0x100babb0); with none, no mote.
        for (std::uint32_t t = 0; t < static_cast<std::uint32_t>(kDustTries) && !b.placed; ++t) {
            for (std::uint32_t a = 0; a < 3; ++a) {
                b.at[a] = volume.mins[a] + (volume.maxs[a] - volume.mins[a]) * hash(h + 16 + t * 3 + a);
            }
            b.placed = (bsp.model_contents(volume.model, b.at) & inside) != 0;
        }
        for (std::uint32_t a = 0; a < 3; ++a) {
            b.speed[a] = (hash(h + 2 + a) * 2.0f - 1.0f) * volume.speed;
        }
        b.size = volume.size_min + (volume.size_max - volume.size_min) * hash(h + 5);
        births.born.push_back(b);
    }
    for (std::size_t i = 0; i < births.born.size(); ++i) {
        const DustBirths::Born& b = births.born[i];
        const float age =
            static_cast<float>(now - static_cast<double>(first + static_cast<std::int64_t>(i)) / volume.rate);
        if (!b.placed || age < 0.0f || age >= b.life) {
            continue;
        }
        const float life = b.life;
        formats::Vec3 at = b.at;
        at[0] += level_travel(b.speed[0], age);
        at[1] += level_travel(b.speed[1], age);
        at[2] += b.speed[2] * age;
        const float depth = (at[0] - eye[0]) * forward[0] + (at[1] - eye[1]) * forward[1] + (at[2] - eye[2]) * forward[2];
        if (depth < kDustNearest || depth > volume.seen) {
            continue;
        }
        // (sin(2 pi age / life - pi / 2) + 1) / 2.
        const float wave = std::sin(3.14159265f * age / life);
        const float opacity = volume.opacity * wave * wave * (1.0f - depth / volume.seen);
        if (opacity * 255.0f < 0.5f) {
            continue; // The original's cut (0x100ba3f0).
        }
        const float half = depth * std::max(b.size, pixel * kDustPixels);
        DustMote m;
        m.at = at;
        m.right = {right[0] * half, right[1] * half, right[2] * half};
        m.up = {up[0] * half, up[1] * half, up[2] * half};
        m.color = volume.color;
        m.opacity = opacity;
        out.push_back(m);
    }
}

bool near_dust_volume(const std::vector<DustVolume>& volumes, std::int32_t inside, const formats::Vec3& origin,
                      bool spot, const formats::Vec3& direction) {
    constexpr float kBeside = 24.0f; // A lamp hangs so far from the dust under it, at the most.
    const formats::Vec3 axis = spot ? normalized(direction) : formats::Vec3{0, 0, 0};
    const int points = spot ? 9 : 1;
    for (const DustVolume& v : volumes) {
        // One that makes no mote (kDustInsideOriginal with a brush of
        // tools/dust) leaves the lamp its own.
        if (!v.on || v.rate <= 0.0f || !(v.contents & inside)) {
            continue;
        }
        bool reached = false;
        for (int p = 0; p < points && !reached; ++p) {
            // Down a spot's cone, as far as its motes go.
            const float along = spot ? kDustSpotReach * static_cast<float>(p) / static_cast<float>(points - 1) : 0.0f;
            reached = true;
            for (std::size_t a = 0; a < 3; ++a) {
                const float at = origin[a] + axis[a] * along;
                reached = reached && at >= v.mins[a] - kBeside && at <= v.maxs[a] + kBeside;
            }
        }
        if (reached) {
            return true;
        }
    }
    return false;
}

void dust_motes(const DustLamp& lamp, float time, const formats::Vec3& eye, float pixel, std::vector<DustMote>& out) {
    if (lamp.weight <= 0.0f) {
        return;
    }
    constexpr float kPi = 3.14159265f, kTau = 6.2831853f;
    // A spot's frame: down its cone, and two across it.
    const formats::Vec3 axis = normalized(lamp.direction);
    const formats::Vec3 across1 = normalized(cross(axis, std::abs(axis[2]) < 0.9f ? formats::Vec3{0, 0, 1}
                                                                                    : formats::Vec3{1, 0, 0}));
    const formats::Vec3 across2 = cross(axis, across1);
    const float cos_outer = std::clamp(lamp.cos_outer, 0.2f, 0.995f);
    const float spread = std::min(std::sqrt(1.0f - cos_outer * cos_outer) / cos_outer, 1.2f); // tan of its cone.
    for (int i = 0; i < kMotesPerLamp; ++i) {
        const std::uint32_t k = lamp.seed * 7919u + static_cast<std::uint32_t>(i) * 104729u;
        // Its lives, one after another, each as long as the first and at
        // a place of its own: over a life it fades in and out once, as
        // the original's motes do.
        const float life = kDustLifeMin + (kDustLifeMax - kDustLifeMin) * hash(k + 1);
        const float lived = time / life + hash(k + 2);
        const float which = std::floor(lived);
        const float age = lived - which; // 0 to 1 over this life.
        const float fade = std::sin(kPi * age) * std::sin(kPi * age);
        const std::uint32_t n = k ^ (static_cast<std::uint32_t>(static_cast<std::int64_t>(which)) * 0x9e3779b9u);
        const float p[3] = {hash(n + 3), hash(n + 4), hash(n + 5)};
        // Where its lamp hardly lights it, it is not seen.
        const float dimmest = kDustFaintest / (kDustOpacity * kDustLit * lamp.weight);
        // Its drift from where it is at its life's middle: so fast each
        // way at the most.
        const auto drifted = [&](int a) {
            return (hash(n + 6 + static_cast<std::uint32_t>(a)) * 2.0f - 1.0f) * kDustSpeed * (age - 0.5f) * life;
        };
        formats::Vec3 at{};
        float lit = 0.0f;
        if (lamp.spot) {
            // Down the cone (more of them near the lamp) and across it.
            const float along = p[0] * p[0] * kDustSpotReach;
            const float angle = p[1] * kTau, r = std::sqrt(p[2]);
            const float width = along * spread;
            const float u = along / kDustSpotReach;
            lit = std::pow(1.0f - u, 1.5f) * smoothstep(0.0f, 0.06f, u) * (1.0f - smoothstep(0.65f, 1.0f, r));
            if (lit < dimmest) {
                continue;
            }
            for (int a = 0; a < 3; ++a) {
                at[a] = lamp.origin[a] + axis[a] * along +
                        (across1[a] * std::cos(angle) + across2[a] * std::sin(angle)) * r * width + drifted(a);
            }
        } else {
            // In a ball about the bulb, but not at it.
            const float z = p[0] * 2.0f - 1.0f, angle = p[1] * kTau, r = std::cbrt(p[2]);
            lit = (1.0f - r) * (1.0f - r) * smoothstep(0.06f, 0.2f, r);
            if (lit < dimmest) {
                continue;
            }
            const float s = std::sqrt(std::max(0.0f, 1.0f - z * z));
            const formats::Vec3 dir{s * std::cos(angle), s * std::sin(angle), z};
            for (int a = 0; a < 3; ++a) {
                at[a] = lamp.origin[a] + dir[a] * r * kDustBulbReach + drifted(a);
            }
        }
        const formats::Vec3 to_eye{eye[0] - at[0], eye[1] - at[1], eye[2] - at[2]};
        const float distance = std::sqrt(to_eye[0] * to_eye[0] + to_eye[1] * to_eye[1] + to_eye[2] * to_eye[2]);
        const float near = 1.0f - smoothstep(kDustSeen * 0.5f, kDustSeen, distance);
        // As clear as its lamp lights it, and never clearer than the
        // original's motes are.
        const float opacity = kDustOpacity * std::min(1.0f, lit * lamp.weight * kDustLit) * near * fade *
                              (distance > 6.0f ? 1.0f : 0.0f);
        if (opacity < kDustFaintest) {
            continue;
        }
        // As large on the screen wherever it is, and never so small there
        // that it flickers between its pixels.
        const float half = distance * std::max(kDustSizeMin + (kDustSizeMax - kDustSizeMin) * hash(k + 60),
                                               pixel * kDustPixels);
        const formats::Vec3 view = normalized(to_eye);
        const formats::Vec3 right = normalized(cross(view, std::abs(view[2]) < 0.99f ? formats::Vec3{0, 0, 1}
                                                                                       : formats::Vec3{1, 0, 0}));
        const formats::Vec3 up = cross(right, view);
        DustMote m;
        m.at = at;
        m.right = {right[0] * half, right[1] * half, right[2] * half};
        m.up = {up[0] * half, up[1] * half, up[2] * half};
        // The maps' dust colour in its lamp's hue, paled by half (dust
        // scatters every colour).
        for (int a = 0; a < 3; ++a) {
            m.color[a] = kDustColour[static_cast<std::size_t>(a)] * (0.5f * lamp.color[a] + 0.5f);
        }
        m.opacity = opacity;
        out.push_back(m);
    }
}

} // namespace openbl::game
