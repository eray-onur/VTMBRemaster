#include "openbl/game/room_probe.hpp"

#include "openbl/sim/player.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kMetres = 0.0254f; // A unit.
constexpr float kPi = 3.14159265f;
constexpr std::int32_t kSky = 0x4; // A texinfo's flag.

// Evenly over a ball: the golden spiral.
formats::Vec3 direction(std::size_t i) {
    const float z = 1.0f - (2.0f * static_cast<float>(i) + 1.0f) / static_cast<float>(RoomProbe::kRays);
    const float r = std::sqrt(std::max(1.0f - z * z, 0.0f));
    const float turn = static_cast<float>(i) * kPi * (3.0f - std::sqrt(5.0f));
    return {r * std::cos(turn), r * std::sin(turn), z};
}

RoomRay cast(const sim::World& world, const formats::Vec3& at, std::size_t i) {
    const formats::Vec3 d = direction(i);
    constexpr float kLength = RoomProbe::kReach / kMetres;
    const formats::Vec3 end{at[0] + d[0] * kLength, at[1] + d[1] * kLength, at[2] + d[2] * kLength};
    // Walls, doors and windows; not the props, which are in the room.
    const sim::Trace t = world.trace(at, end, {0, 0, 0}, {0, 0, 0},
                                     sim::contents::Solid | sim::contents::Moveable | sim::contents::Window |
                                         sim::contents::SkipProps,
                                     world.player() ? world.player()->id() : sim::kNoEntity);
    RoomRay ray;
    ray.distance = RoomProbe::kReach * t.fraction;
    if (t.start_solid || t.all_solid) {
        return {0.0f, 1.0f, 1.0f, false};
    }
    const auto& infos = world.bsp().texinfos;
    if (t.fraction >= 1.0f ||
        (t.texinfo >= 0 && static_cast<std::size_t>(t.texinfo) < infos.size() &&
         (infos[static_cast<std::size_t>(t.texinfo)].flags & kSky))) {
        ray.open = true;
        return ray;
    }
    ray.open = false;
    ray.slant = std::fabs(t.normal[0] * d[0] + t.normal[1] * d[1] + t.normal[2] * d[2]);
    const Absorption a = absorption(world.surface(t.texinfo));
    ray.absorbed = a.mid;
    ray.low = a.low;
    ray.high = a.high;
    ray.normal = {t.normal[0], t.normal[1], t.normal[2]};
    ray.plane = (ray.normal[0] * t.end[0] + ray.normal[1] * t.end[1] + ray.normal[2] * t.end[2]) * kMetres;
    return ray;
}

} // namespace

Absorption absorption(const formats::SurfaceProperty& surface) {
    std::string name = surface.name;
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    // Rounded from the usual tables. Thin boards and panes swing with the
    // lows and let them go; what is soft or rough takes in the highs.
    if (name == "carpet") {
        return {0.08f, 0.35f, 0.6f};
    }
    if (name == "plaster" || name == "cardboard") {
        return {0.2f, 0.08f, 0.09f};
    }
    if (name == "paper") {
        return {0.08f, 0.15f, 0.3f};
    }
    switch (surface.game_material) {
    case 'D': return {0.2f, 0.4f, 0.6f};    // Dirt, grass, sand, mud, snow.
    case 'F': return {0.25f, 0.4f, 0.5f};   // Flesh.
    case 'W': return {0.18f, 0.1f, 0.1f};   // Wood.
    case 'M': case 'P': case 'V': case 'X': return {0.1f, 0.05f, 0.05f}; // Metal.
    case 'G': return {0.1f, 0.2f, 0.2f};    // Grates.
    case 'Y': return {0.2f, 0.04f, 0.03f};  // Glass.
    case 'T': case 'S': return {0.01f, 0.02f, 0.02f}; // Tile, water.
    default: return {0.02f, 0.03f, 0.06f};  // Concrete, brick, stone.
    }
}

audio::RoomAcoustics room_acoustics(const RoomRay* rays, std::size_t count) {
    // What stands in a room takes in some of it too, as if every surface
    // were this much softer.
    constexpr float kFurnished = 0.07f, kFurnishedLow = 0.05f, kFurnishedHigh = 0.09f;
    // What a cubic metre of air takes of the highs, as so much surface.
    constexpr float kAir = 0.03f;
    audio::RoomAcoustics room;
    float volume = 0, area = 0, taken = 0, low = 0, high = 0, way = 0, open = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const RoomRay& r = rays[i];
        // A ray stands for a cone: its volume and the surface it ends on.
        const float d = std::max(r.distance, 0.1f);
        const float surface = d * d / std::max(r.slant, 0.2f);
        volume += d * d * d / 3.0f;
        area += surface;
        taken += surface * (r.open ? 1.0f : std::min(r.absorbed + kFurnished, 1.0f));
        low += surface * (r.open ? 1.0f : std::min(r.low + kFurnishedLow, 1.0f));
        high += surface * (r.open ? 1.0f : std::min(r.high + kFurnishedHigh, 1.0f));
        way += d;
        open += r.open ? 1.0f : 0.0f;
    }
    if (count == 0 || area <= 0.0f) {
        return room;
    }
    const float each = 4.0f * kPi / static_cast<float>(count);
    room.size = std::clamp(way / static_cast<float>(count), 1.0f, 30.0f);
    // Sabine; the surfaces here never take in so much that Eyring's differs
    // but under the sky, where the level below goes too.
    room.seconds = std::clamp(0.161f * (volume * each) / std::max(taken * each, 0.01f), 0.15f, 4.0f);
    room.low = std::clamp(taken / low, 0.4f, 2.0f);
    room.high = std::clamp(taken / (high + kAir * volume), 0.2f, 1.0f);
    const float mean = taken / area;
    room.damping = std::clamp(11000.0f * (1.0f - 2.0f * mean), 3000.0f, 9500.0f);
    // How loud: OpenBL's own, not a formula's. A closed room's at -10 dB,
    // under open sky next to nothing, and less in a dead one.
    const float closed = 1.0f - open / static_cast<float>(count);
    room.level = 0.32f * closed * closed * std::clamp(room.seconds / 0.6f, 0.3f, 1.0f);
    if (room.level < 0.02f) {
        room.level = 0.0f;
    }
    return room;
}

void first_echoes(audio::RoomAcoustics& room, const RoomRay* rays, std::size_t count, const formats::Vec3& at,
                  const formats::Vec3& right) {
    room.echoes = {};
    room.tail = 1.0f;
    if (room.level <= 0.0f) {
        return;
    }
    struct Wall {
        formats::Vec3 normal;
        float plane, kept, slant;
        int rays;
    };
    std::array<Wall, RoomProbe::kRays> walls;
    std::size_t found = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const RoomRay& r = rays[i];
        if (r.open || r.normal[2] > 0.7f) {
            continue; // The floor is under every sound alike: it only colours them.
        }
        Wall* same = nullptr;
        for (std::size_t w = 0; w < found && !same; ++w) {
            const formats::Vec3& n = walls[w].normal;
            if (n[0] * r.normal[0] + n[1] * r.normal[1] + n[2] * r.normal[2] > 0.97f &&
                std::fabs(walls[w].plane - r.plane) < 0.4f) {
                same = &walls[w];
            }
        }
        if (same) {
            ++same->rays;
            if (r.slant > same->slant) {
                *same = {r.normal, r.plane, std::sqrt(1.0f - r.absorbed), r.slant, same->rays};
            }
        } else if (found < walls.size()) {
            walls[found++] = {r.normal, r.plane, std::sqrt(1.0f - r.absorbed), r.slant, 1};
        }
    }
    struct Heard {
        float gain, metres, side;
    };
    std::array<Heard, RoomProbe::kRays> heard;
    std::size_t n = 0;
    for (std::size_t w = 0; w < found; ++w) {
        const Wall& wall = walls[w];
        const float metres =
            (at[0] * wall.normal[0] + at[1] * wall.normal[1] + at[2] * wall.normal[2]) * kMetres - wall.plane;
        if (wall.slant < 0.87f || metres < 0.3f || metres > 30.0f) {
            continue; // Not where a sound of here would come back from; behind it by now; too late.
        }
        // Under some 10 ms it is part of the sound, not an echo; a few rays, a small thing.
        const float gain = wall.kept * 3.0f / (3.0f + 2.0f * metres) * std::clamp((metres - 1.0f) / 1.5f, 0.0f, 1.0f) *
                           std::min(static_cast<float>(wall.rays) / 4.0f, 1.0f);
        const float side = -(wall.normal[0] * right[0] + wall.normal[1] * right[1] + wall.normal[2] * right[2]);
        heard[n++] = {gain, metres, std::clamp(side, -1.0f, 1.0f)};
    }
    const std::size_t kept = std::min(n, room.echoes.size());
    std::partial_sort(heard.begin(), heard.begin() + static_cast<std::ptrdiff_t>(kept),
                      heard.begin() + static_cast<std::ptrdiff_t>(n),
                      [](const Heard& a, const Heard& b) { return a.gain > b.gain; });
    float power = 0.0f;
    for (std::size_t i = 0; i < kept; ++i) {
        power += heard[i].gain * heard[i].gain;
    }
    if (power <= 0.0f) {
        return;
    }
    // Their share grows as the walls come nearer.
    const float share = kEchoShare * std::min(power / 0.4f, 1.0f);
    const float scale = std::sqrt(share / power);
    for (std::size_t i = 0; i < kept; ++i) {
        const float g = heard[i].gain * scale;
        // Three quarters to its side at most; both sides' power as one in the middle.
        const float s = 0.8f * heard[i].side;
        room.echoes[i] = {2.0f * heard[i].metres / 343.0f, g * std::sqrt(1.0f - s), g * std::sqrt(1.0f + s)};
    }
    room.tail = std::sqrt(1.0f - share);
}

audio::RoomAcoustics RoomProbe::update(const sim::World& world, const formats::Vec3& at, const formats::Vec3& right) {
    const float dx = at[0] - at_[0], dy = at[1] - at_[1], dz = at[2] - at_[2];
    const bool elsewhere = &world != world_ || dx * dx + dy * dy + dz * dz > 200.0f * 200.0f;
    if (&world != world_) {
        rays_.fill({}); // Another map: nothing of the last.
    }
    if (elsewhere) {
        stale_ = kRays;
    }
    const std::size_t n = stale_ > 0 ? kCatchUp : kPerUpdate;
    stale_ -= std::min(stale_, n);
    for (std::size_t i = 0; i < n; ++i) {
        rays_[next_] = cast(world, at, next_);
        next_ = (next_ + 1) % kRays;
    }
    world_ = &world;
    at_ = at;
    audio::RoomAcoustics room = room_acoustics(rays_.data(), kRays);
    first_echoes(room, rays_.data(), kRays, at, right);
    return room;
}

} // namespace openbl::game
