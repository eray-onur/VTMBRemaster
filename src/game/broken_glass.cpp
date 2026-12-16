#include "openbl/game/broken_glass.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace openbl::game {

namespace {

using formats::Vec3;

constexpr float kPi = 3.14159265358979f;

Vec3 vadd(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 vsub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 scale(const Vec3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// Source's AngleVectors: (pitch, yaw, roll) in degrees.
void angle_vectors(const Vec3& angles, Vec3* forward, Vec3* right, Vec3* up) {
    const float p = angles[0] * kPi / 180.0f, y = angles[1] * kPi / 180.0f, r = angles[2] * kPi / 180.0f;
    const float sp = std::sin(p), cp = std::cos(p), sy = std::sin(y), cy = std::cos(y), sr = std::sin(r),
                cr = std::cos(r);
    if (forward) {
        *forward = {cp * cy, cp * sy, -sp};
    }
    if (right) {
        *right = {-sr * sp * cy + cr * sy, -sr * sp * sy - cr * cy, -sr * cp};
    }
    if (up) {
        *up = {cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp};
    }
}

// Source's VectorAngles (no roll).
Vec3 vector_angles(const Vec3& f) {
    if (f[0] == 0 && f[1] == 0) {
        return {f[2] > 0 ? 270.0f : 90.0f, 0.0f, 0.0f};
    }
    float yaw = std::atan2(f[1], f[0]) * 180.0f / kPi;
    if (yaw < 0) {
        yaw += 360.0f;
    }
    float pitch = std::atan2(-f[2], std::sqrt(f[0] * f[0] + f[1] * f[1])) * 180.0f / kPi;
    if (pitch < 0) {
        pitch += 360.0f;
    }
    return {pitch, yaw, 0.0f};
}

// Source's anglemod: to 0-360 in 65536ths of a turn.
float anglemod(float a) {
    const auto steps = static_cast<std::int64_t>(a * (65536.0f / 360.0f)) & 0xffff;
    return (360.0f / 65536.0f) * static_cast<float>(steps);
}

std::uint32_t mix(std::uint32_t h) {
    h ^= h >> 16;
    h *= 0x7feb352dU;
    h ^= h >> 15;
    h *= 0x846ca68bU;
    h ^= h >> 16;
    return h;
}

// The sides of a pane gone (the client's WinSide_t) and their edge types
// (WinEdge_t): NONE, FULL, LEFT, RIGHT.
enum Side { kBottom, kRight, kTop, kLeft };
enum Edge { kNone, kFull, kEdgeLeft, kEdgeRight };

// An edge quad's texture coordinates at P, P + W, P + W + H, P + H, by side.
constexpr std::array<std::array<std::array<float, 2>, 4>, 4> kEdgeUv = {{
    {{{1, 1}, {0, 1}, {0, 0}, {1, 0}}}, // Bottom.
    {{{1, 0}, {1, 1}, {0, 1}, {0, 0}}}, // Right.
    {{{0, 0}, {1, 0}, {1, 1}, {0, 1}}}, // Top.
    {{{0, 1}, {0, 0}, {1, 0}, {1, 1}}}, // Left.
}};

} // namespace

const char* glass_piece_material(int texture) {
    static constexpr const char* kNames[13] = {
        "models/brokenglass/glassbroken_01a", "models/brokenglass/glassbroken_01b",
        "models/brokenglass/glassbroken_01c", "models/brokenglass/glassbroken_01d",
        "models/brokenglass/glassbroken_02a", "models/brokenglass/glassbroken_02b",
        "models/brokenglass/glassbroken_02c", "models/brokenglass/glassbroken_02d",
        "models/brokenglass/glassbroken_03a", "models/brokenglass/glassbroken_03b",
        "models/brokenglass/glassbroken_03c", "models/brokenglass/glassbroken_03d",
        "models/brokenglass/glassbroken_solid"};
    return kNames[std::clamp(texture, 0, 12)];
}

std::vector<GlassPiece> broken_glass_pieces(const sim::GlassPanes& panes, std::uint32_t seed) {
    std::vector<GlassPiece> out;
    if (!panes.broken || panes.wide <= 0 || panes.high <= 0) {
        return out;
    }
    const Vec3 across = scale(panes.right, panes.panel_width);
    const Vec3 upward = scale(panes.up, panes.panel_height);
    const auto at = [&](int w, int h) {
        return vadd(panes.corner, vadd(scale(across, static_cast<float>(w)), scale(upward, static_cast<float>(h))));
    };
    const auto quad = [&](const Vec3& p, const Vec3& wide, const Vec3& high) {
        return std::array<Vec3, 4>{p, vadd(p, wide), vadd(vadd(p, wide), high), vadd(p, high)};
    };
    // The jagged edges, in each pane gone, toward each pane still there.
    for (int w = 0; w < panes.wide; ++w) {
        for (int h = 0; h < panes.high; ++h) {
            if (panes.pane(w, h)) {
                continue;
            }
            const bool left = panes.pane(w - 1, h), right = panes.pane(w + 1, h);
            const bool up = panes.pane(w, h + 1), down = panes.pane(w, h - 1);
            const bool up_left = panes.pane(w - 1, h + 1), up_right = panes.pane(w + 1, h + 1);
            const bool down_left = panes.pane(w - 1, h - 1), down_right = panes.pane(w + 1, h - 1);
            const auto edge = [&](Side side, bool a, bool b, Edge only_a, Edge only_b) {
                const Edge type = a && b ? kFull : a ? only_a : b ? only_b : kNone;
                const std::uint32_t style =
                    mix(seed ^ mix(static_cast<std::uint32_t>(w * 16 + h) * 4u + static_cast<std::uint32_t>(side))) % 3u;
                GlassPiece piece;
                piece.corners = quad(at(w, h), across, upward);
                piece.uv = kEdgeUv[static_cast<std::size_t>(side)];
                piece.texture = static_cast<int>(style) * 4 + type;
                out.push_back(piece);
            };
            if (up) {
                edge(kTop, !left && up_left, !right && up_right, kEdgeLeft, kEdgeRight);
            }
            if (down) {
                edge(kBottom, !left && down_left, !right && down_right, kEdgeRight, kEdgeLeft);
            }
            if (left) {
                edge(kLeft, !up && up_left, !down && down_left, kEdgeRight, kEdgeLeft);
            }
            if (right) {
                edge(kRight, !up && up_right, !down && down_right, kEdgeLeft, kEdgeRight);
            }
        }
    }
    // Each column's runs of panes still there, one quad each, the solid
    // texture stretched over the run.
    for (int w = 0; w < panes.wide; ++w) {
        int run = 0;
        for (int h = 0; h <= panes.high; ++h) {
            if (h < panes.high && panes.pane(w, h)) {
                ++run;
                continue;
            }
            if (run > 0) {
                const Vec3 start = at(w, h - run);
                const Vec3 high = scale(upward, static_cast<float>(run));
                GlassPiece piece;
                piece.corners = {start, vadd(start, high), vadd(vadd(start, high), across), vadd(start, across)};
                piece.uv = {{{0, 1}, {0, 0}, {1, 0}, {1, 1}}};
                piece.texture = GlassPiece::kSolidTexture;
                out.push_back(piece);
            }
            run = 0;
        }
    }
    return out;
}

const char* glass_shard_material(int index) {
    static constexpr const char* kNames[4] = {"effects/fleck_glass1", "effects/fleck_glass2", "effects/fleck_tile1",
                                              "effects/fleck_tile2"};
    return kNames[std::clamp(index, 0, 3)];
}

void GlassShards::add(const sim::World::Shatter& s, const Trace& trace) {
    if (s.shard_size <= 0) {
        return;
    }
    Spray spray;
    const float inverse = 1.0f / s.shard_size;
    const int wide = static_cast<int>(inverse * s.width);
    const int high = static_cast<int>(inverse * s.height);
    Vec3 right{}, up{};
    angle_vectors(s.angles, nullptr, &right, &up);
    right = scale(right, s.shard_size);
    up = scale(up, s.shard_size);
    // The first square's corner: half a shard along the world's x and z,
    // whatever the surface's axes (the original's).
    Vec3 at = s.origin;
    at[0] += s.shard_size * 0.5f;
    at[2] += s.shard_size * 0.5f;
    float slowest = 1e10f, fastest = 0.0f;
    for (int w = 0; w < wide; ++w) {
        for (int h = 0; h < high; ++h) {
            Shard shard;
            const int base = s.surface_type == 0 ? 0 : 2;
            shard.material = base + (random_int(0, 1) != 0 ? 0 : 1);
            shard.at = at;
            Vec3 velocity{};
            if (random_int(0, 3) != 0) {
                const Vec3 d = vsub(at, s.force_origin);
                const float distance2 = dot(d, d);
                if (distance2 > 0) {
                    velocity = scale(s.force, 40.0f / distance2);
                }
            }
            shard.life = random(1.0f, 10.0f);
            shard.velocity = vadd(velocity, {random(-25.0f, 25.0f), random(-25.0f, 25.0f), random(-25.0f, 25.0f)});
            shard.size = std::clamp(static_cast<int>(random(-0.5f * s.shard_size, 0.5f * s.shard_size) + s.shard_size),
                                    0, 255);
            shard.angles = s.angles;
            shard.spin = random(-400.0f, 400.0f);
            shard.front = s.front;
            shard.back = s.back;
            // The collision's speed from the force's part alone, its y
            // counted twice and its x not at all (the original's).
            const float speed = std::sqrt(velocity[2] * velocity[2] + velocity[1] * velocity[1] +
                                          velocity[1] * velocity[1]);
            slowest = std::min(slowest, speed);
            fastest = std::max(fastest, speed);
            spray.shards.push_back(shard);
            at = vadd(at, up);
        }
        at = vsub(at, scale(up, static_cast<float>(high)));
        at = vadd(at, right);
    }
    if (spray.shards.empty()) {
        return;
    }
    // CParticleCollision::Setup (0x10114de0) with a direction: probes along
    // the force's direction and both ways across it, at the shards' middle speed.
    Vec3 direction = s.force;
    if (const float length = std::sqrt(dot(direction, direction)); length > 0) {
        direction = scale(direction, 1.0f / length);
    }
    const float speed = (slowest + fastest) * 0.5f;
    Vec3 across{};
    angle_vectors(vector_angles(direction), nullptr, &across, nullptr);
    probe(spray, s.origin, direction, speed, trace);
    probe(spray, s.origin, across, speed, trace);
    probe(spray, s.origin, scale(across, -1.0f), speed, trace);
    sprays_.push_back(std::move(spray));
}

void GlassShards::probe(Spray& spray, const Vec3& from, const Vec3& direction, float speed, const Trace& trace) {
    // 0x10114b40: up to 8 steps of a quarter second along a fall; the first
    // plane struck is kept (AddPlane, 0x10114ab0: up to 6, none twice).
    const Vec3 step = scale(direction, speed * 0.25f);
    const float gravity = kGravity * 0.25f;
    Vec3 at = from;
    for (int n = 1; n <= 8; ++n) {
        const float t = static_cast<float>(n) * 0.25f;
        const Vec3 to{at[0] + step[0], at[1] + step[1], at[2] + step[2] - t * t * 0.5f * gravity};
        const Hit hit = trace(at, to);
        if (hit.fraction != 1.0f) {
            // OpenBL's trace gives no plane distance: the engine stops a
            // trace 1/32 short of the plane it strikes (CM_ClipBoxToBrush's
            // DIST_EPSILON), so the plane is that far beyond where it
            // stopped. The same one again within a tenth of a unit.
            const Vec3 point = vadd(at, scale(vsub(to, at), hit.fraction));
            const Plane plane{hit.normal, dot(hit.normal, point) - 1.0f / 32.0f};
            const bool known = std::any_of(spray.planes.begin(), spray.planes.end(), [&](const Plane& p) {
                return std::abs(p.normal[0] - plane.normal[0]) < 1e-3f && std::abs(p.normal[1] - plane.normal[1]) < 1e-3f &&
                       std::abs(p.normal[2] - plane.normal[2]) < 1e-3f && std::abs(p.dist - plane.dist) < 0.1f;
            });
            if (!known && spray.planes.size() < 6) {
                spray.planes.push_back(plane);
            }
            return;
        }
        at = to;
    }
}

bool GlassShards::move(Spray& spray, Shard& shard, float dt, const Trace& trace) {
    if (shard.velocity == Vec3{0, 0, 0}) {
        return false; // At rest.
    }
    shard.velocity[2] -= dt * kGravity;
    const Vec3 to = vadd(shard.at, scale(shard.velocity, dt));
    // Only a path crossing one of the planes is traced (0x101148a0).
    const bool crosses = std::any_of(spray.planes.begin(), spray.planes.end(), [&](const Plane& p) {
        const float d1 = dot(shard.at, p.normal) - p.dist;
        const float d2 = dot(to, p.normal) - p.dist;
        return d1 >= -0.01f && (d1 > 0.01f) != (d2 > 0.01f);
    });
    if (!crosses) {
        shard.at = to;
        return false;
    }
    const Hit hit = trace(shard.at, to);
    if (hit.fraction == 1.0f) {
        shard.at = to;
        return false;
    }
    shard.at = vadd(shard.at, scale(shard.velocity, (hit.fraction - 0.01f) * dt));
    if (hit.normal[2] >= 0.5f && std::abs(shard.velocity[2]) <= 48.0f) {
        // On the ground, slow enough: it lies there.
        shard.velocity = {0, 0, 0};
        shard.spin = 0;
        return true;
    }
    const float bounce = -2.0f * dot(hit.normal, shard.velocity);
    shard.velocity = vadd(shard.velocity, scale(hit.normal, bounce));
    shard.velocity = scale(shard.velocity, random(kDampen - 0.1f, kDampen + 0.1f));
    shard.spin *= -0.25f;
    return true;
}

void GlassShards::step(float dt, const Vec3& eye, const Trace& trace, std::vector<ShardQuad>& out) {
    for (Spray& spray : sprays_) {
        std::size_t kept = 0;
        for (std::size_t i = 0; i < spray.shards.size(); ++i) {
            Shard& shard = spray.shards[i];
            shard.age += dt;
            if (shard.age >= shard.life) {
                continue;
            }
            // The back's colour when it faces away from the eye.
            Vec3 forward{};
            angle_vectors(shard.angles, &forward, nullptr, nullptr);
            const bool back = dot(forward, vsub(shard.at, eye)) > 0;
            for (float& a : shard.angles) {
                a += shard.spin * dt;
            }
            const float alpha = 1.0f - shard.age / shard.life;
            if (alpha >= 0.001f) {
                Vec3 right{}, up{};
                angle_vectors(shard.angles, nullptr, &right, &up);
                const auto& c = back ? shard.back : shard.front;
                const float size = static_cast<float>(shard.size);
                out.push_back({shard.at, scale(right, size), scale(up, size),
                               {c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, alpha},
                               shard.material});
            }
            const bool struck = move(spray, shard, dt, trace);
            if (shard.spin == 0 || struck) {
                // Laid flat by halves each frame: pitch toward 92 (below
                // 180; the original's 0.5 p + 46) or 270, and yaw set to
                // half the roll (the original's, for half the yaw).
                float& pitch = shard.angles[0];
                pitch = anglemod(pitch);
                if (pitch < 180.0f) {
                    if (std::abs(pitch - 90.0f) > 0.5f) {
                        pitch = pitch * 0.5f + 46.0f;
                    }
                } else if (std::abs(pitch - 270.0f) > 0.5f) {
                    pitch = pitch * 0.5f + 135.0f;
                }
                shard.angles[1] = anglemod(shard.angles[1]);
                if (std::abs(shard.angles[1]) > 0.5f) {
                    shard.angles[1] = shard.angles[2] * 0.5f;
                }
            }
            if (kept != i) {
                spray.shards[kept] = shard;
            }
            ++kept;
        }
        spray.shards.resize(kept);
    }
    std::erase_if(sprays_, [](const Spray& s) { return s.shards.empty(); });
}

std::size_t GlassShards::size() const {
    std::size_t n = 0;
    for (const Spray& s : sprays_) {
        n += s.shards.size();
    }
    return n;
}

} // namespace openbl::game
