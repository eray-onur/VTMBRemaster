#pragma once

// OpenBL's room reflections (docs/RENDERING.md#room-reflections). A cubemap
// is the room seen from one place, and looked up by direction alone it is a
// room without end: what a mirror shows slides along with the eye. Here a box
// is fitted to the walls round each of the map's cubemaps, so that the
// shaders can follow a reflection to the wall it meets and look up what the
// cubemap has there (envmap_direction in shaders/color.hlsli).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>
#include <vector>

namespace openbl::render {

// What a line from a cubemap's place met. `normal`: of the surface, towards the line.
struct RoomHit {
    std::array<float, 3> direction{}; // Of the line, unit length.
    float distance = 0.0f;            // The line's whole length where it met nothing or the sky.
    std::array<float, 3> normal{};
    bool wall = false; // It met something.
};

struct RoomBox {
    std::array<float, 3> origin{}; // The cubemap's place.
    float turn_cos = 1.0f, turn_sin = 0.0f; // The box's own x axis in the world's x and y.
    // How far its sides are from the origin along its own axes: -x, -y, -z, +x, +y, +z.
    std::array<float, 6> sides{};
    // How far off the box is from what the lines met: the mean over all
    // directions of the difference as a share of the greater, 0 to 1.
    float error = 1.0f;
    // How much of the correction it gets, 0 to 1: none where no box fits (a
    // street, open country).
    float strength = 0.0f;
};

constexpr float kRoomReach = 4096.0f;    // The lines' length.
constexpr std::uint32_t kRoomLines = 16; // A side, over each of a cube's six faces.
// All of the correction up to this error, none from the other on.
constexpr float kRoomFits = 0.22f;
constexpr float kRoomFails = 0.42f;

// Directions evenly over a cube's faces, and how much of the sphere each stands for.
struct RoomLine {
    std::array<float, 3> direction{};
    float weight = 0.0f;
};
inline std::vector<RoomLine> room_lines() {
    std::vector<RoomLine> out;
    float sum = 0.0f;
    for (std::uint32_t face = 0; face < 6; ++face) {
        for (std::uint32_t y = 0; y < kRoomLines; ++y) {
            for (std::uint32_t x = 0; x < kRoomLines; ++x) {
                const float u = 2.0f * (static_cast<float>(x) + 0.5f) / kRoomLines - 1.0f;
                const float v = 2.0f * (static_cast<float>(y) + 0.5f) / kRoomLines - 1.0f;
                const float length = std::sqrt(1.0f + u * u + v * v);
                RoomLine line;
                line.direction[face / 2] = (face % 2 ? -1.0f : 1.0f) / length;
                line.direction[(face / 2 + 1) % 3] = u / length;
                line.direction[(face / 2 + 2) % 3] = v / length;
                line.weight = 1.0f / (length * length * length);
                sum += line.weight;
                out.push_back(line);
            }
        }
    }
    for (RoomLine& line : out) {
        line.weight /= sum;
    }
    return out;
}

// The box round `origin` that comes nearest to `hits`, one a line of
// room_lines() in its order. Its turn is the one most of the walls stand by;
// each of its sides is a surface that faces it (the one that leaves the least
// error, the others as they are), so a pillar or a table does not make a wall.
inline RoomBox fit_room_box(const std::array<float, 3>& origin, std::span<const RoomLine> lines,
                            std::span<const RoomHit> hits) {
    RoomBox out;
    out.origin = origin;
    const std::size_t count = std::min(lines.size(), hits.size());
    if (count == 0) {
        return out;
    }
    // The walls' turn, from 0 to a quarter, by how much is seen of them.
    constexpr std::size_t kTurns = 90;
    std::array<float, kTurns> turns{};
    for (std::size_t i = 0; i < count; ++i) {
        const RoomHit& h = hits[i];
        if (h.wall && std::abs(h.normal[2]) < 0.3f) {
            float degrees = std::atan2(h.normal[1], h.normal[0]) * 180.0f / std::numbers::pi_v<float>;
            degrees = std::fmod(degrees + 360.0f, 90.0f);
            turns[static_cast<std::size_t>(std::lround(degrees)) % kTurns] += lines[i].weight;
        }
    }
    const auto widest = static_cast<std::size_t>(std::max_element(turns.begin(), turns.end()) - turns.begin());
    // (Along the world's axes unless clearly otherwise: most maps are.)
    if (turns[widest] > turns[0] * 1.2f) {
        const float turn = static_cast<float>(widest) * std::numbers::pi_v<float> / 180.0f;
        out.turn_cos = std::cos(turn);
        out.turn_sin = std::sin(turn);
    }
    const auto turned = [&](const std::array<float, 3>& v) {
        return std::array<float, 3>{v[0] * out.turn_cos + v[1] * out.turn_sin, v[1] * out.turn_cos - v[0] * out.turn_sin, v[2]};
    };
    struct Seen {
        std::array<float, 3> direction;
        float distance, weight;
    };
    std::vector<Seen> seen(count);
    // Each side's candidates: how far what faces it stands, and how much of it is seen.
    std::array<std::vector<std::pair<float, float>>, 6> facing;
    for (std::size_t i = 0; i < count; ++i) {
        seen[i] = {turned(lines[i].direction), hits[i].distance, lines[i].weight};
        if (!hits[i].wall) {
            continue;
        }
        const std::array<float, 3> normal = turned(hits[i].normal);
        for (std::size_t k = 0; k < 3; ++k) {
            if (std::abs(normal[k]) < 0.94f) {
                continue;
            }
            const std::size_t side = normal[k] < 0.0f ? k + 3 : k;
            const float at = std::abs(seen[i].direction[k]) * seen[i].distance;
            // Those within a few units of each other are one.
            auto& list = facing[side];
            const auto same = std::find_if(list.begin(), list.end(),
                                           [&](const auto& c) { return std::abs(c.first - at) < 6.0f; });
            if (same != list.end()) {
                same->second += seen[i].weight;
            } else {
                list.push_back({at, seen[i].weight});
            }
        }
    }
    for (std::size_t s = 0; s < 6; ++s) {
        auto& list = facing[s];
        std::ranges::sort(list, [](const auto& a, const auto& b) { return a.second > b.second; });
        if (list.size() > 10) {
            list.resize(10);
        }
        out.sides[s] = list.empty() ? kRoomReach : list.front().first;
        list.push_back({kRoomReach, 0.0f}); // Open that way.
    }
    const auto error_of = [&](const std::array<float, 6>& sides) {
        float sum = 0.0f;
        for (const Seen& v : seen) {
            float to = kRoomReach;
            for (std::size_t k = 0; k < 3; ++k) {
                const float d = v.direction[k];
                if (std::abs(d) > 1e-5f) {
                    to = std::min(to, (d > 0.0f ? sides[k + 3] : sides[k]) / std::abs(d));
                }
            }
            const float most = std::max({to, v.distance, 1.0f});
            sum += v.weight * std::abs(to - v.distance) / most;
        }
        return sum;
    };
    out.error = error_of(out.sides);
    for (int round = 0; round < 4; ++round) {
        bool better = false;
        for (std::size_t s = 0; s < 6; ++s) {
            for (const auto& [at, weight] : facing[s]) {
                std::array<float, 6> sides = out.sides;
                sides[s] = at;
                if (const float error = error_of(sides); error < out.error - 1e-5f) {
                    out.error = error;
                    out.sides = sides;
                    better = true;
                }
            }
        }
        if (!better) {
            break;
        }
    }
    const float x = std::clamp((kRoomFails - out.error) / (kRoomFails - kRoomFits), 0.0f, 1.0f);
    out.strength = x * x * (3.0f - 2.0f * x);
    return out;
}

// As the shaders read it: the origin and the strength; the sides towards -x,
// -y, -z and the turn's cosine; those towards +x, +y, +z and its sine.
constexpr std::size_t kRoomBoxFloats = 12;
inline std::array<float, kRoomBoxFloats> room_box_rows(const RoomBox& box) {
    return {box.origin[0], box.origin[1], box.origin[2], box.strength,
            box.sides[0],  box.sides[1],  box.sides[2],  box.turn_cos,
            box.sides[3],  box.sides[4],  box.sides[5],  box.turn_sin};
}

// Which way the cubemap at the box's origin has what a line from `point`
// along `direction` (unit) meets on the box: envmap_direction of the shaders,
// for the tests. A point outside the box keeps its direction, over 24 units.
inline std::array<float, 3> room_direction(const RoomBox& box, const std::array<float, 3>& point,
                                           const std::array<float, 3>& direction) {
    const auto turned = [&](const std::array<float, 3>& v) {
        return std::array<float, 3>{v[0] * box.turn_cos + v[1] * box.turn_sin, v[1] * box.turn_cos - v[0] * box.turn_sin, v[2]};
    };
    const std::array<float, 3> from{point[0] - box.origin[0], point[1] - box.origin[1], point[2] - box.origin[2]};
    const std::array<float, 3> p = turned(from), d = turned(direction);
    float outside = 0.0f, to = kRoomReach;
    for (std::size_t k = 0; k < 3; ++k) {
        outside = std::max({outside, p[k] - box.sides[k + 3], -p[k] - box.sides[k]});
        const float side = d[k] > 0.0f ? box.sides[k + 3] : -box.sides[k];
        if (std::abs(d[k]) > 1e-5f) {
            to = std::min(to, (side - p[k]) / d[k]);
        }
    }
    const float share = box.strength * std::clamp(1.0f - outside / 24.0f, 0.0f, 1.0f);
    to = std::max(to, 1.0f);
    return {direction[0] * to + from[0] * share, direction[1] * to + from[1] * share, direction[2] * to + from[2] * share};
}

} // namespace openbl::render
