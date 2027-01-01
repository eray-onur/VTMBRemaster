#pragma once

// What stops a dynamic light (OpenBL's, under Smooth Lighting;
// docs/RENDERING.md#dynamic-lights). The original's dynamic lights shine
// through walls: a shot lights the floor of the room next door. Here a light
// has a table of the walls round it: lines traced from it against the map's
// collision in kAround x kUp directions, each keeping the plane of what it
// met. A point is lit when it is no farther from the light than the surface
// those planes put together make along its own line (light_walls_reach, and
// the same in shaders/light_walls.hlsli for the world's and the props'
// pixels). Planes and not distances: a floor seen at a low angle is one plane
// across a whole direction's width, where its distance changes many times
// over. Where two directions' planes meet, which of them a line between the
// two meets first is told from the two directions themselves: each nearer
// than the other's plane along its own line, they meet in a hollow (a floor
// and a wall) and the nearer counts; each farther, in an edge (a step's rise
// and its tread) and the farther counts; else one stands before the other.
// The four directions round the point are blended by their shares, which is
// the shade's soft edge, a direction's width. A point no more than
// kLightWallBias behind a plane is still lit: what is smaller than a
// direction's width (a step's rise under its tread, a kerb, a door's jamb)
// is met by no line of its own, and lies that little behind its neighbours'
// planes; a wall is thicker.
// Header-only, so that the tests reach it.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "openbl/render/dynamic_light.hpp"

namespace openbl::render {

struct LightWalls {
    static constexpr std::size_t kAround = 32; // Directions round the light,
    static constexpr std::size_t kUp = 16;     // and from straight down to straight up.
    static constexpr std::size_t kRows = 1 + kAround * kUp; // Shader rows: the place, then a wall a direction.
    static constexpr float kNone = 1e30f;                   // No wall along a line.
    std::array<float, 3> origin{}; // Where the lines were traced from,
    float radius = 0.0f;           // and how far.
    // A direction's wall: the unit normal of what its line met, facing the
    // light, and how far the light is in front of that plane. A zero normal
    // and kNone where the line met nothing.
    std::array<std::array<float, 4>, kAround * kUp> walls{};
};

// A point behind a wall's plane by no more than this is not in its shade:
// units, square to the plane; it comes into the shade over kLightWallSoft
// units past that.
constexpr float kLightWallBias = 8.0f;
constexpr float kLightWallSoft = 2.0f;

// The direction of a place in the table: `u` in directions round (the first
// one's middle at 0.5), `v` up from straight down.
inline std::array<float, 3> light_walls_direction(float u, float v) {
    const float lon = u * (6.28318530718f / static_cast<float>(LightWalls::kAround));
    const float lat = (v / static_cast<float>(LightWalls::kUp) - 0.5f) * 3.14159265359f;
    return {std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat)};
}

// What a line from the light met: where, and the surface's unit normal
// (either way round).
struct LightWallHit {
    std::array<float, 3> at{};
    std::array<float, 3> normal{};
};

// The table of a light at `origin` reaching `radius`: `trace(from, to)`
// gives what the line met, or nothing.
template <class Trace>
LightWalls trace_light_walls(const std::array<float, 3>& origin, float radius, Trace&& trace) {
    LightWalls out;
    out.origin = origin;
    out.radius = radius;
    for (std::size_t v = 0; v < LightWalls::kUp; ++v) {
        for (std::size_t u = 0; u < LightWalls::kAround; ++u) {
            const auto d = light_walls_direction(static_cast<float>(u) + 0.5f, static_cast<float>(v) + 0.5f);
            std::array<float, 4>& wall = out.walls[v * LightWalls::kAround + u];
            wall = {0.0f, 0.0f, 0.0f, LightWalls::kNone};
            const std::array<float, 3> to = {origin[0] + d[0] * radius, origin[1] + d[1] * radius,
                                             origin[2] + d[2] * radius};
            const std::optional<LightWallHit> hit = trace(origin, to);
            if (!hit) {
                continue;
            }
            std::array<float, 3> n = hit->normal;
            if (n[0] * d[0] + n[1] * d[1] + n[2] * d[2] > 0.0f) {
                n = {-n[0], -n[1], -n[2]};
            }
            const float before = n[0] * (origin[0] - hit->at[0]) + n[1] * (origin[1] - hit->at[1]) +
                                 n[2] * (origin[2] - hit->at[2]);
            wall = {n[0], n[1], n[2], std::max(before, 0.0f)};
        }
    }
    return out;
}

// How far along the unit direction `d` from the light a wall's plane is;
// kNone when the plane faces away from the line, or there is none.
inline float light_wall_along(const std::array<float, 4>& wall, const std::array<float, 3>& d) {
    const float facing = -(wall[0] * d[0] + wall[1] * d[1] + wall[2] * d[2]);
    return facing > 1e-4f ? std::min(wall[3] / facing, LightWalls::kNone) : LightWalls::kNone;
}

// The share of the light that reaches `point`, 0 to 1 (the header's rule;
// shaders/light_walls.hlsli has the same arithmetic).
inline float light_walls_reach(const LightWalls& walls, const std::array<float, 3>& point) {
    const std::array<float, 3> to = {point[0] - walls.origin[0], point[1] - walls.origin[1],
                                     point[2] - walls.origin[2]};
    const float distance = std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
    if (distance < 1.0f) {
        return 1.0f;
    }
    const std::array<float, 3> d = {to[0] / distance, to[1] / distance, to[2] / distance};
    constexpr float kAround = static_cast<float>(LightWalls::kAround);
    constexpr float kUp = static_cast<float>(LightWalls::kUp);
    // The four directions round the point's own, and their shares.
    float u = std::atan2(d[1], d[0]) * (kAround / 6.28318530718f) - 0.5f;
    u = u < 0.0f ? u + kAround : u;
    const float v = (std::asin(std::clamp(d[2], -1.0f, 1.0f)) / 3.14159265359f + 0.5f) * kUp - 0.5f;
    const float u0 = std::floor(u), v0 = std::floor(v);
    const float fu = u - u0, fv = v - v0;
    std::array<std::array<float, 4>, 4> wall;
    std::array<std::array<float, 3>, 4> middle; // Each direction's own line.
    std::array<float, 4> share;
    for (std::size_t k = 0; k < 4; ++k) {
        const std::size_t iu =
            static_cast<std::size_t>(static_cast<int>(u0) + static_cast<int>(k & 1)) % LightWalls::kAround;
        const std::size_t iv = static_cast<std::size_t>(
            std::clamp(static_cast<int>(v0) + static_cast<int>(k >> 1), 0, static_cast<int>(LightWalls::kUp) - 1));
        wall[k] = walls.walls[iv * LightWalls::kAround + iu];
        middle[k] = light_walls_direction(static_cast<float>(iu) + 0.5f, static_cast<float>(iv) + 0.5f);
        share[k] = ((k & 1) ? fu : 1.0f - fu) * ((k >> 1) ? fv : 1.0f - fv);
    }
    // Each plane along each direction's line, and along the point's.
    std::array<std::array<float, 4>, 4> along; // [plane][line]
    std::array<float, 4> here;
    for (std::size_t a = 0; a < 4; ++a) {
        for (std::size_t b = 0; b < 4; ++b) {
            along[a][b] = light_wall_along(wall[a], middle[b]);
        }
        here[a] = light_wall_along(wall[a], d);
    }
    float lit = 0.0f;
    for (std::size_t a = 0; a < 4; ++a) {
        // The surface along the point's line as this direction has it: its
        // own plane, or a neighbour's that it meets.
        float surface = here[a];
        std::size_t plane = a;
        for (std::size_t b = 0; b < 4; ++b) {
            if (b == a) {
                continue;
            }
            if (along[a][a] <= along[b][a] && along[b][b] <= along[a][b]) {
                if (here[b] < surface) { // They meet in a hollow.
                    surface = here[b];
                    plane = b;
                }
            } else if (along[a][a] >= along[b][a] && along[b][b] >= along[a][b]) {
                if (here[b] > surface) { // They meet in an edge.
                    surface = here[b];
                    plane = b;
                }
            }
        }
        if (surface >= LightWalls::kNone) {
            lit += share[a];
            continue;
        }
        // How far behind that plane the point is, square to it.
        const float facing = -(wall[plane][0] * d[0] + wall[plane][1] * d[1] + wall[plane][2] * d[2]);
        const float behind = (distance - surface) * facing;
        lit += share[a] * std::clamp((kLightWallBias + kLightWallSoft - behind) / kLightWallSoft, 0.0f, 1.0f);
    }
    return lit;
}

// The table's rows for a shader: the place (its fourth: the radius), then
// the walls.
inline void append_light_walls(std::vector<float>& data, const LightWalls& walls) {
    data.insert(data.end(), {walls.origin[0], walls.origin[1], walls.origin[2], walls.radius});
    for (const std::array<float, 4>& w : walls.walls) {
        data.insert(data.end(), w.begin(), w.end());
    }
}

// A frame's tables, one a dynamic light of the frame's list (null: nothing
// stops that light).
using LightWallsList = std::array<std::shared_ptr<const LightWalls>, kMaxDynamicLights>;

// The same of the lamps that cast shadows (LampShadows::kMaps).
using LampWallsList = std::array<std::shared_ptr<const LightWalls>, 4>;

// The tables kept from frame to frame: a light whose place is within kKept
// units of a kept table's, and reaches no farther than that table was traced,
// takes it; else one is traced, kMaxNew a frame at most (a light that gets
// none that frame is not stopped, as in the original). So a gun fired again
// from where it stands traces nothing, and a light that moves traces a table
// every kKept units. That a place has no table (a light inside a wall) is
// kept as a table is.
class LightWallsCache {
public:
    static constexpr float kKept = 8.0f;
    static constexpr std::size_t kTables = 12;
    static constexpr std::size_t kMaxNew = 2;

    // Before a frame's lights ask.
    void begin_frame() {
        ++frame_;
        made_ = 0;
    }
    // What is kept for a light: nothing when it has yet to be traced; a null
    // pointer when its place is known to have no table.
    std::optional<std::shared_ptr<const LightWalls>> find(const DynamicLight& light) {
        for (Kept& k : kept_) {
            const float x = light.origin[0] - k.asked[0], y = light.origin[1] - k.asked[1],
                        z = light.origin[2] - k.asked[2];
            if (x * x + y * y + z * z <= kKept * kKept && light.radius <= k.radius) {
                k.used = frame_;
                return k.walls;
            }
        }
        return std::nullopt;
    }
    // The same, tracing what is not kept: `make(origin, radius)` traces a
    // table (trace_light_walls), or gives nothing where there is none to
    // trace (a light inside a wall).
    template <class Make>
    std::shared_ptr<const LightWalls> get(const DynamicLight& light, Make&& make) {
        if (const auto kept = find(light)) {
            return *kept;
        }
        if (made_ >= kMaxNew) {
            return nullptr;
        }
        ++made_;
        std::shared_ptr<const LightWalls> walls = make(light.origin, light.radius);
        traced_ += walls ? 1 : 0;
        if (kept_.size() >= kTables) {
            kept_.erase(std::min_element(kept_.begin(), kept_.end(),
                                         [](const Kept& a, const Kept& b) { return a.used < b.used; }));
        }
        kept_.push_back({light.origin, light.radius, walls, frame_});
        return walls;
    }
    void clear() { kept_.clear(); }
    std::size_t traced() const { return traced_; } // Tables traced so far.

private:
    struct Kept {
        std::array<float, 3> asked{}; // The light's place it was made for (the table's own may be moved out of a wall),
        float radius = 0.0f;          // and its reach.
        std::shared_ptr<const LightWalls> walls; // Null: that place has none.
        std::uint64_t used = 0;
    };
    std::vector<Kept> kept_;
    std::uint64_t frame_ = 0;
    std::size_t made_ = 0;
    std::size_t traced_ = 0;
};

} // namespace openbl::render
