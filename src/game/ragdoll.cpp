#include "openbl/game/ragdoll.hpp"

#include "openbl/anim/animation.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/sim/transform.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/collision.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace openbl::game {
namespace {

using Vec3 = std::array<float, 3>;
using Quat = std::array<float, 4>;

constexpr float kGravity = 800.0f;
// A step is cut into substeps of 1/480 s, at most eight (so a sixtieth of a
// second is eight, as it was when every step had eight; OpenBL's: a faster
// frame takes fewer, where it took eight of a third the length, and each
// substep traces every body's points).
constexpr int kSubsteps = 8;
constexpr float kSubstepRate = 480.0f;
constexpr int kSettlePasses = 16; // Of every joint, as the ragdoll is made.
constexpr float kRadians = 0.017453292f;
constexpr float kInchesPerMetre = 39.37f;
// Every body within this of where it was when the ragdoll last went anywhere,
// for kSleepTime: asleep (OpenBL's: under 10 units a second, over a second, as
// the props' bodies are judged by where they stay rather than by one step's
// speed; docs/scripting/physics.md#openbls-solver).
constexpr float kStillReach = 10.0f;
constexpr float kSleepTime = 1.0f;

Vec3 add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 scale(const Vec3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
float length(const Vec3& a) { return std::sqrt(dot(a, a)); }

Quat mul(const Quat& a, const Quat& b) {
    return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
            a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}
Quat conj(const Quat& q) { return {-q[0], -q[1], -q[2], q[3]}; }
Quat normalize(const Quat& q) {
    const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    return n > 0 ? Quat{q[0] / n, q[1] / n, q[2] / n, q[3] / n} : Quat{0, 0, 0, 1};
}
Vec3 rotate(const Quat& q, const Vec3& v) {
    const Vec3 u{q[0], q[1], q[2]};
    const Vec3 t = scale(cross(u, v), 2.0f);
    return add(add(v, scale(t, q[3])), cross(u, t));
}
// q turned by the small rotation `r` (a rotation vector in the world).
Quat turned(const Quat& q, const Vec3& r) {
    const Quat d = mul(Quat{r[0], r[1], r[2], 0}, q);
    return normalize({q[0] + 0.5f * d[0], q[1] + 0.5f * d[1], q[2] + 0.5f * d[2], q[3] + 0.5f * d[3]});
}
// The rotation vector of q (axis times angle).
Vec3 rotation_vector(Quat q) {
    if (q[3] < 0) {
        q = {-q[0], -q[1], -q[2], -q[3]};
    }
    const Vec3 v{q[0], q[1], q[2]};
    const float s = length(v);
    if (s < 1e-6f) {
        return scale(v, 2.0f);
    }
    return scale(v, 2.0f * std::atan2(s, q[3]) / s);
}
Quat from_rotation_vector(const Vec3& r) {
    const float a = length(r);
    if (a < 1e-6f) {
        return normalize({r[0] * 0.5f, r[1] * 0.5f, r[2] * 0.5f, 1.0f});
    }
    const float s = std::sin(a * 0.5f) / a;
    return {r[0] * s, r[1] * s, r[2] * s, std::cos(a * 0.5f)};
}
Quat from_matrix(const formats::MdlMatrix& m) {
    const float t = m[0][0] + m[1][1] + m[2][2];
    Quat q;
    if (t > 0) {
        const float s = std::sqrt(t + 1.0f) * 2.0f;
        q = {(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, 0.25f * s};
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        const float s = std::sqrt(1.0f + m[0][0] - m[1][1] - m[2][2]) * 2.0f;
        q = {0.25f * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s};
    } else if (m[1][1] > m[2][2]) {
        const float s = std::sqrt(1.0f + m[1][1] - m[0][0] - m[2][2]) * 2.0f;
        q = {(m[0][1] + m[1][0]) / s, 0.25f * s, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s};
    } else {
        const float s = std::sqrt(1.0f + m[2][2] - m[0][0] - m[1][1]) * 2.0f;
        q = {(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25f * s, (m[1][0] - m[0][1]) / s};
    }
    return normalize(q);
}
formats::MdlMatrix to_matrix(const Quat& q, const Vec3& t) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    return {{{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), t[0]},
             {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), t[1]},
             {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y), t[2]}}};
}
Vec3 origin_of(const formats::MdlMatrix& m) { return {m[0][3], m[1][3], m[2][3]}; }
formats::MdlMatrix concat(const formats::MdlMatrix& a, const formats::MdlMatrix& b) {
    formats::MdlMatrix out{};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c) {
            out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + (c == 3 ? a[r][3] : 0.0f);
        }
    }
    return out;
}
formats::MdlMatrix invert(const formats::MdlMatrix& m) {
    formats::MdlMatrix out{};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            out[r][c] = m[c][r];
        }
        out[r][3] = -(m[0][r] * m[0][3] + m[1][r] * m[1][3] + m[2][r] * m[2][3]);
    }
    return out;
}

} // namespace

std::vector<formats::MdlMatrix> Ragdoll::placed_pose(const formats::MdlFile& mdl, const formats::Vec3& origin,
                                                     const formats::Vec3& angles) {
    std::vector<formats::MdlBonePose> local;
    if (!mdl.sequences.empty()) {
        try {
            local = anim::sample_sequence(mdl, 0, 0.0f, {});
        } catch (const formats::FormatError&) {
            local.clear();
        }
    }
    std::vector<formats::MdlMatrix> world = local.size() == mdl.bones.size()
                                                ? formats::mdl_world_transforms(mdl.bones, local)
                                                : formats::mdl_bind_transforms(mdl.bones);
    const sim::Transform place = sim::angle_pose(origin, angles);
    for (formats::MdlMatrix& m : world) {
        formats::MdlMatrix out{};
        for (std::size_t r = 0; r < 3; ++r) {
            for (std::size_t c = 0; c < 4; ++c) {
                float v = c == 3 ? place.translation[r] : 0.0f;
                for (std::size_t k = 0; k < 3; ++k) {
                    v += place.rotation[r * 3 + k] * m[k][c];
                }
                out[r][c] = v;
            }
        }
        m = out;
    }
    return world;
}

std::optional<Ragdoll> Ragdoll::make(const formats::MdlFile& mdl, const formats::PhyFile& phy,
                                     const std::vector<formats::MdlMatrix>& pose, const formats::Vec3& velocity,
                                     const formats::Vec3& spin) {
    if (pose.size() != mdl.bones.size()) {
        return std::nullopt;
    }
    Ragdoll r;
    r.bones_ = mdl.bones;
    r.body_of_bone_.assign(mdl.bones.size(), -1);
    const auto bind = formats::mdl_bind_transforms(mdl.bones);
    for (const formats::PhySolidInfo& info : phy.solid_info) {
        if (info.index < 0 || static_cast<std::size_t>(info.index) >= phy.solids.size()) {
            continue;
        }
        std::int32_t bone = -1;
        for (std::size_t b = 0; b < mdl.bones.size(); ++b) {
            if (formats::iequals(mdl.bones[b].name, info.name)) {
                bone = static_cast<std::int32_t>(b);
                break;
            }
        }
        if (bone < 0) {
            continue;
        }
        const formats::PhySolid& solid = phy.solids[static_cast<std::size_t>(info.index)];
        Body body;
        body.bone = bone;
        body.com = solid.mass_center;
        // A hull far from its bone (compiled against another skeleton: the
        // Tzimisce runner's tzim3.phy and malefreshcorpse.phy, every hull 130
        // to 160 units off, the only 2 of the 286 character ragdolls) is
        // moved onto its bone's hitboxes, else onto the bone (OpenBL's: the
        // original's Ipion takes them where they are, and OpenBL's solver
        // cannot hold bodies turning about points that far from their joints;
        // docs/scripting/melee.md#ragdolls).
        Vec3 shift{};
        {
            Vec3 hlo{1e9f, 1e9f, 1e9f}, hhi{-1e9f, -1e9f, -1e9f};
            for (const formats::PhyConvex& piece : solid.pieces) {
                for (const auto& p : piece.vertices) {
                    for (int k = 0; k < 3; ++k) {
                        hlo[k] = std::min(hlo[k], p[k]);
                        hhi[k] = std::max(hhi[k], p[k]);
                    }
                }
            }
            const Vec3 middle = hlo[0] <= hhi[0] ? scale(add(hlo, hhi), 0.5f) : Vec3{body.com};
            const float reach =
                std::max(solid.radius, hlo[0] <= hhi[0] ? 0.5f * length(sub(hhi, hlo)) : 0.0f);
            if (length(middle) > 4.0f * reach + 16.0f) {
                Vec3 blo{1e9f, 1e9f, 1e9f}, bhi{-1e9f, -1e9f, -1e9f};
                if (!mdl.hitbox_sets.empty()) {
                    for (const formats::MdlHitbox& h : mdl.hitbox_sets.front().hitboxes) {
                        if (h.bone == bone) {
                            for (int k = 0; k < 3; ++k) {
                                blo[k] = std::min(blo[k], h.min[k]);
                                bhi[k] = std::max(bhi[k], h.max[k]);
                            }
                        }
                    }
                }
                const Vec3 target = blo[0] <= bhi[0] ? scale(add(blo, bhi), 0.5f) : Vec3{};
                shift = sub(target, middle);
                body.com = add(body.com, shift);
            }
        }
        const float mass = std::max(info.mass, 1.0f);
        body.inv_mass = 1.0f / mass;
        // The solid's damping and material, as RagdollCreate gives them to
        // Ipion (the gang member's: 0.05, 2 to 5, flesh).
        body.damping = info.damping;
        body.rot_damping = info.rotation_damping;
        body.surface = info.surface_prop;
        // Its turning: a box's inertia of the hull's size, the three axes'
        // mean (OpenBL's; Ipion's from the hull itself).
        Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        std::vector<Vec3> hull;
        for (const formats::PhyConvex& piece : solid.pieces) {
            for (const auto& v : piece.vertices) {
                const Vec3 p = add(Vec3{v[0], v[1], v[2]}, shift);
                hull.push_back(p);
                for (int k = 0; k < 3; ++k) {
                    lo[k] = std::min(lo[k], p[k]);
                    hi[k] = std::max(hi[k], p[k]);
                }
            }
        }
        if (lo[0] <= hi[0]) {
            const float x = std::max(hi[0] - lo[0], 2.0f), y = std::max(hi[1] - lo[1], 2.0f),
                        z = std::max(hi[2] - lo[2], 2.0f);
            // Times the solid's "inertia" (the model's $inertia: 5 for the
            // characters', which turn their limbs that much harder).
            body.inv_inertia = 18.0f / (mass * (x * x + y * y + z * z) * std::max(info.inertia, 0.01f));
            // Collision points: the hull's own corners, the twelve farthest
            // apart, a tenth of the way in towards its middle (OpenBL's: on the
            // hull itself, limbs snag on each other), and its middle.
            const Vec3 mid = scale(add(lo, hi), 0.5f);
            std::vector<float> nearest(hull.size(), 1e30f);
            std::size_t pick = 0;
            for (std::size_t i = 0; i < hull.size(); ++i) {
                if (length(sub(hull[i], mid)) > length(sub(hull[pick], mid))) {
                    pick = i;
                }
            }
            for (int n = 0; n < 12 && !hull.empty(); ++n) {
                body.points.push_back(sub(add(mid, scale(sub(hull[pick], mid), 0.9f)), body.com));
                float best = -1;
                std::size_t next = pick;
                for (std::size_t i = 0; i < hull.size(); ++i) {
                    nearest[i] = std::min(nearest[i], length(sub(hull[i], hull[pick])));
                    if (nearest[i] > best) {
                        best = nearest[i];
                        next = i;
                    }
                }
                if (best < 0.5f) {
                    break;
                }
                pick = next;
            }
            body.points.push_back(sub(mid, body.com));
        } else {
            const float radius = std::max(solid.radius, 2.0f);
            body.inv_inertia = 1.0f / (0.4f * mass * radius * radius);
        }
        const formats::MdlMatrix& m = pose[static_cast<std::size_t>(bone)];
        body.q = from_matrix(m);
        body.x = add(origin_of(m), rotate(body.q, body.com));
        body.v = velocity;
        body.x_prev = body.x;
        body.q_prev = body.q;
        r.body_of_bone_[static_cast<std::size_t>(bone)] = static_cast<std::int32_t>(r.bodies_.size());
        r.bodies_.push_back(std::move(body));
    }
    if (r.bodies_.size() < 2) {
        return std::nullopt;
    }
    // Joints: the constraints between solids (by solid index, through the
    // solid blocks to bodies).
    const auto body_of_solid = [&](std::int32_t solid) -> std::int32_t {
        for (const formats::PhySolidInfo& info : phy.solid_info) {
            if (info.index == solid) {
                for (std::size_t b = 0; b < mdl.bones.size(); ++b) {
                    if (formats::iequals(mdl.bones[b].name, info.name)) {
                        return r.body_of_bone_[b];
                    }
                }
            }
        }
        return -1;
    };
    std::vector<bool> is_child(r.bodies_.size(), false);
    for (const formats::PhyRagdollConstraint& c : phy.constraints) {
        const std::int32_t p = body_of_solid(c.parent), ch = body_of_solid(c.child);
        if (p < 0 || ch < 0 || p == ch) {
            continue;
        }
        Joint j;
        j.parent = static_cast<std::size_t>(p);
        j.child = static_cast<std::size_t>(ch);
        const Body& pb = r.bodies_[j.parent];
        const Body& cb = r.bodies_[j.child];
        // The child's origin, in the parent's mass-centre frame, as posed.
        const Vec3 child_origin = sub(cb.x, rotate(cb.q, cb.com));
        j.anchor = rotate(conj(pb.q), sub(child_origin, pb.x));
        const Quat pq = from_matrix(bind[static_cast<std::size_t>(pb.bone)]);
        const Quat cq = from_matrix(bind[static_cast<std::size_t>(cb.bone)]);
        j.rest = normalize(mul(conj(pq), cq));
        for (std::size_t k = 0; k < 3; ++k) {
            j.limits[k] = {c.limits[k].min * kRadians, c.limits[k].max * kRadians};
            // The .phy's x/y/zfriction, which vphysics.dll parses into the
            // joint's torque about that axis, its speed 0 (0x26023d79): as
            // newton metres, in kilograms and square inches.
            j.friction[k] = std::max(c.limits[k].friction, 0.0f) * kInchesPerMetre * kInchesPerMetre;
        }
        is_child[j.child] = true;
        r.joints_.push_back(j);
    }
    for (std::size_t b = 0; b < r.bodies_.size(); ++b) {
        if (!is_child[b]) {
            r.root_ = b;
            break;
        }
    }
    // Bones without a body keep their place against their parent as posed;
    // those above every body (the skeleton's root), against the root body.
    r.local_.resize(mdl.bones.size());
    r.above_.assign(mdl.bones.size(), false);
    const formats::MdlMatrix root = pose[static_cast<std::size_t>(r.bodies_[r.root_].bone)];
    for (std::size_t b = 0; b < mdl.bones.size(); ++b) {
        const std::int32_t parent = mdl.bones[b].parent;
        r.above_[b] = r.body_of_bone_[b] < 0 && (parent < 0 || r.above_[static_cast<std::size_t>(parent)]);
        r.local_[b] = r.above_[b] ? concat(invert(root), pose[b])
                      : parent >= 0 ? concat(invert(pose[static_cast<std::size_t>(parent)]), pose[b])
                                    : pose[b];
    }
    // Brought within its joints before it moves (OpenBL's): a pose they do
    // not allow is set right where it lies, not taken for speed. A step
    // turns a joint back within its limits at once, and its speed is what
    // the step moved it over the step's time, so a body made past them was
    // thrown, the harder the shorter the frames: Razor, dead where
    // hw_netcafe_1's razor_hit leaves him lying, flew to the ceiling at 200
    // frames a second.
    for (int pass = 0; pass < kSettlePasses; ++pass) {
        for (const Joint& j : r.joints_) {
            r.solve_joint(j);
        }
    }
    const Vec3 middle = r.bodies_[r.root_].x;
    for (Body& b : r.bodies_) {
        b.x_prev = b.x;
        b.q_prev = b.q;
        b.w = spin;
        b.v = add(b.v, cross(spin, sub(b.x, middle)));
    }
    return r;
}

std::optional<formats::PhyFile> hitbox_ragdoll(const formats::MdlFile& mdl,
                                               const std::vector<formats::MdlMatrix>& pose) {
    if (mdl.hitbox_sets.empty() || pose.size() != mdl.bones.size()) {
        return std::nullopt;
    }
    // Every bone's solid: its own, else the one of the nearest above it.
    std::vector<std::int32_t> own(mdl.bones.size(), -1), carrier(mdl.bones.size(), -1);
    formats::PhyFile phy;
    std::vector<std::int32_t> bone_of;
    for (const formats::MdlHitbox& h : mdl.hitbox_sets.front().hitboxes) {
        std::int32_t& solid = own[static_cast<std::size_t>(h.bone)];
        if (solid < 0) {
            solid = static_cast<std::int32_t>(phy.solids.size());
            phy.solids.emplace_back().pieces.emplace_back();
            bone_of.push_back(h.bone);
        }
        auto& corners = phy.solids[static_cast<std::size_t>(solid)].pieces.front().vertices;
        for (int i = 0; i < 8; ++i) {
            corners.push_back({i & 1 ? h.max[0] : h.min[0], i & 2 ? h.max[1] : h.min[1], i & 4 ? h.max[2] : h.min[2]});
        }
    }
    if (phy.solids.size() < 2) {
        return std::nullopt;
    }
    std::int32_t root = -1;
    for (std::size_t b = 0; b < mdl.bones.size(); ++b) { // (A bone's parent comes before it.)
        const std::int32_t parent = mdl.bones[b].parent;
        const std::int32_t above = parent >= 0 ? carrier[static_cast<std::size_t>(parent)] : -1;
        carrier[b] = own[b] >= 0 ? own[b] : above;
        if (own[b] < 0) {
            continue;
        }
        formats::PhySolid& solid = phy.solids[static_cast<std::size_t>(own[b])];
        Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        for (const auto& v : solid.pieces.front().vertices) {
            for (std::size_t k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], v[k]);
                hi[k] = std::max(hi[k], v[k]);
            }
        }
        solid.mass_center = scale(add(lo, hi), 0.5f);
        solid.radius = 0.5f * length(sub(hi, lo));
        formats::PhySolidInfo info;
        info.index = own[b];
        info.name = mdl.bones[b].name;
        info.surface_prop = "flesh";
        // As the characters' ragdolls have them; flesh weighs what water
        // does, 1 kg to 61 cubic inches (the solver's least is 1 kg).
        info.mass = std::max((hi[0] - lo[0]) * (hi[1] - lo[1]) * (hi[2] - lo[2]) / 61.0f, 1.0f);
        info.damping = 0.05f;
        info.rotation_damping = 4.0f;
        info.inertia = 2.0f;
        phy.solid_info.push_back(info);
        if (above < 0) {
            if (root >= 0) {
                return std::nullopt; // Two bodies apart.
            }
            root = static_cast<std::int32_t>(b);
            continue;
        }
        formats::PhyRagdollConstraint joint;
        joint.parent = above;
        joint.child = own[b];
        const std::string& name = mdl.bones[b].name;
        const bool limb = name.find(" L ") != std::string::npos || name.find(" R ") != std::string::npos;
        joint.limits.fill({limb ? -45.0f : -20.0f, limb ? 45.0f : 20.0f, 0.0f});
        phy.constraints.push_back(joint);
    }
    // One creature: every bone hangs from the root body or is above it.
    std::vector<bool> over(mdl.bones.size(), false);
    for (std::int32_t b = root; b >= 0; b = mdl.bones[static_cast<std::size_t>(b)].parent) {
        over[static_cast<std::size_t>(b)] = true;
    }
    for (std::size_t b = 0; b < mdl.bones.size(); ++b) {
        if (carrier[b] < 0 && !over[b]) {
            std::int32_t top = static_cast<std::int32_t>(b);
            while (mdl.bones[static_cast<std::size_t>(top)].parent >= 0) {
                top = mdl.bones[static_cast<std::size_t>(top)].parent;
            }
            if (!over[static_cast<std::size_t>(top)]) {
                return std::nullopt;
            }
        }
        // A carried bone's own place, for the shape of what carries it.
        if (carrier[b] >= 0 && own[b] < 0) {
            const auto s = static_cast<std::size_t>(carrier[b]);
            const formats::MdlMatrix in = concat(invert(pose[static_cast<std::size_t>(bone_of[s])]), pose[b]);
            phy.solids[s].pieces.front().vertices.push_back({in[0][3], in[1][3], in[2][3]});
        }
    }
    return phy;
}

formats::Vec3 topple_spin(const formats::MdlFile& mdl, const std::vector<formats::MdlMatrix>& pose,
                          formats::Vec3& velocity) {
    const formats::MdlMatrix *left = nullptr, *right = nullptr;
    float lowest = 1e9f;
    for (std::size_t b = 0; b < mdl.bones.size() && b < pose.size(); ++b) {
        left = formats::iequals(mdl.bones[b].name, "Bip01 L Thigh") ? &pose[b] : left;
        right = formats::iequals(mdl.bones[b].name, "Bip01 R Thigh") ? &pose[b] : right;
        lowest = std::min(lowest, pose[b][2][3]);
    }
    if (!left || !right) {
        return {};
    }
    Vec3 across = sub(origin_of(*right), origin_of(*left));
    const float wide = length(across);
    if (wide < 1e-3f || std::abs(across[2]) > 0.5f * wide) {
        return {}; // On its side already.
    }
    // About its length, its back going over to the side it is thrown to:
    // fast enough to tip its middle over its feet, the smaller the faster.
    velocity[2] = std::max(velocity[2], 40.0f); // A blow's (an inch of a hop).
    const Vec3 along = cross({0, 0, 1}, scale(across, 1.0f / wide));
    const float high = std::max(0.5f * ((*left)[2][3] + (*right)[2][3]) - lowest, 3.0f);
    return scale(along, (dot(velocity, across) < 0 ? -20.0f : 20.0f) / std::sqrt(high));
}

void Ragdoll::solve_joint(const Joint& j) {
    Body& p = bodies_[j.parent];
    Body& c = bodies_[j.child];
    // Together at the joint: the child's origin where the parent holds it.
    {
        const Vec3 rp = rotate(p.q, j.anchor);
        const Vec3 rc = rotate(c.q, scale(c.com, -1.0f));
        const Vec3 delta = sub(add(c.x, rc), add(p.x, rp));
        const float d = length(delta);
        if (d > 1e-4f) {
            const Vec3 n = scale(delta, 1.0f / d);
            const Vec3 ap = cross(rp, n), ac = cross(rc, n);
            const float w = p.inv_mass + c.inv_mass + p.inv_inertia * dot(ap, ap) + c.inv_inertia * dot(ac, ac);
            const float lambda = d / w;
            p.x = add(p.x, scale(n, lambda * p.inv_mass));
            c.x = sub(c.x, scale(n, lambda * c.inv_mass));
            p.q = turned(p.q, scale(cross(rp, scale(n, lambda)), p.inv_inertia));
            c.q = turned(c.q, scale(cross(rc, scale(n, -lambda)), c.inv_inertia));
        }
    }
    // Within its limits: the child's turn from its rest against the parent,
    // about its own axes, clamped.
    const Quat rel = mul(conj(j.rest), mul(conj(p.q), c.q));
    const Vec3 r = rotation_vector(rel);
    Vec3 clamped;
    for (std::size_t k = 0; k < 3; ++k) {
        clamped[k] = std::clamp(r[k], j.limits[k][0], j.limits[k][1]);
    }
    if (std::abs(clamped[0] - r[0]) + std::abs(clamped[1] - r[1]) + std::abs(clamped[2] - r[2]) > 1e-4f) {
        const Quat want = mul(p.q, mul(j.rest, from_rotation_vector(clamped)));
        const Vec3 fix = rotation_vector(mul(want, conj(c.q))); // In the world.
        const float total = p.inv_inertia + c.inv_inertia;
        c.q = turned(c.q, scale(fix, c.inv_inertia / total));
        p.q = turned(p.q, scale(fix, -p.inv_inertia / total));
    }
}

void Ragdoll::collide(const sim::World& world, Body& b, sim::EntityId ignore) {
    constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                   sim::contents::Moveable;
    for (const Vec3& local : b.points) {
        const Vec3 r = rotate(b.q, local);
        const Vec3 p = add(b.x, r);
        const Vec3 before = add(b.x_prev, rotate(b.q_prev, local));
        const sim::Trace t = world.trace(before, p, {0, 0, 0}, {0, 0, 0}, kMask, ignore);
        if (t.fraction >= 1.0f || t.all_solid) {
            continue;
        }
        const Vec3 n = t.start_solid ? Vec3{0, 0, 1} : t.normal;
        const float depth = dot(sub(t.end, p), n) + 0.05f;
        if (depth <= 0) {
            continue;
        }
        // Out along the surface's normal, and friction: Coulomb's, the two
        // materials' friction times the depth, against its slide (as the
        // props', docs/scripting/physics.md#openbls-solver).
        Vec3 fix = scale(n, depth);
        const Vec3 moved = sub(p, before);
        const Vec3 slide = sub(moved, scale(n, dot(moved, n)));
        const auto friction = [](const formats::SurfaceProperty& s) {
            const auto& v = s.all("friction");
            return v.empty() ? 0.8f : static_cast<float>(std::atof(v.front().c_str()));
        };
        const float mu = friction(world.surface_properties().find(b.surface)) * friction(world.surface(t.texinfo));
        if (const float along = length(slide); along > 1e-6f) {
            fix = sub(fix, scale(slide, std::min(1.0f, mu * depth / along)));
        }
        const float d = length(fix);
        if (d < 1e-5f) {
            continue;
        }
        const Vec3 dir = scale(fix, 1.0f / d);
        const Vec3 a = cross(r, dir);
        const float lambda = d / (b.inv_mass + b.inv_inertia * dot(a, a));
        b.x = add(b.x, scale(dir, lambda * b.inv_mass));
        b.q = turned(b.q, scale(cross(r, scale(dir, lambda)), b.inv_inertia));
    }
}

void Ragdoll::step(sim::World& world, float dt, sim::EntityId ignore) {
    if (asleep_ || dt <= 0 || bodies_.empty()) {
        return;
    }
    dt = std::min(dt, 1.0f / 20.0f);
    const int substeps = std::clamp(static_cast<int>(std::ceil(dt * kSubstepRate - 1e-3f)), 1, kSubsteps);
    const float h = dt / static_cast<float>(substeps);
    for (int s = 0; s < substeps; ++s) {
        for (Body& b : bodies_) {
            b.x_prev = b.x;
            b.q_prev = b.q;
            b.v[2] -= kGravity * h;
            b.x = add(b.x, scale(b.v, h));
            b.q = turned(b.q, scale(b.w, h));
        }
        // A held body goes where it is held, carried there over the
        // substeps, and the joints do not move it (they turn it).
        Vec3 pin{};
        float held_mass = 0;
        if (held_) {
            Body& b = bodies_[held_->body];
            pin = add(held_->from,
                      scale(sub(held_->to, held_->from), static_cast<float>(s + 1) / static_cast<float>(substeps)));
            b.x = add(pin, rotate(b.q, b.com));
            held_mass = std::exchange(b.inv_mass, 0.0f);
        }
        for (int pass = 0; pass < 2; ++pass) {
            for (const Joint& j : joints_) {
                solve_joint(j);
            }
        }
        if (held_) {
            Body& b = bodies_[held_->body];
            b.inv_mass = held_mass;
            b.x = add(pin, rotate(b.q, b.com));
        }
        // Only the brushes and props near where its points went this
        // substep are traced against (World::focus_traces, as the props'
        // bodies do): the same answers, for a fraction of the looking.
        // (The box is wider than the points by what one point's way out
        // of a surface may move the body's others before their turn.)
        {
            Vec3 lo = bodies_.front().x, hi = lo;
            for (const Body& b : bodies_) {
                for (const Vec3& local : b.points) {
                    for (const Vec3& p : {add(b.x, rotate(b.q, local)), add(b.x_prev, rotate(b.q_prev, local))}) {
                        for (std::size_t k = 0; k < 3; ++k) {
                            lo[k] = std::min(lo[k], p[k]);
                            hi[k] = std::max(hi[k], p[k]);
                        }
                    }
                }
            }
            constexpr float kPad = 8.0f;
            world.focus_traces({lo[0] - kPad, lo[1] - kPad, lo[2] - kPad}, {hi[0] + kPad, hi[1] + kPad, hi[2] + kPad});
        }
        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            if (!held_ || held_->body != i) {
                collide(world, bodies_[i], ignore);
            }
        }
        world.unfocus_traces();
        for (Body& b : bodies_) {
            b.v = scale(sub(b.x, b.x_prev), 1.0f / h);
            b.w = scale(rotation_vector(mul(b.q, conj(b.q_prev))), 1.0f / h);
            // The solid's own damping, of its speed and its turning.
            b.v = scale(b.v, std::max(0.0f, 1.0f - b.damping * h));
            b.w = scale(b.w, std::max(0.0f, 1.0f - b.rot_damping * h));
        }
        // The joints' friction: the child's turning against its parent,
        // about each of the child's axes, slowed by at most the joint's
        // torque (OpenBL's: how Ipion applies the torque was not read).
        for (const Joint& j : joints_) {
            Body& p = bodies_[j.parent];
            Body& c = bodies_[j.child];
            const float k = c.inv_inertia + p.inv_inertia;
            if (k <= 0) {
                continue;
            }
            for (std::size_t a = 0; a < 3; ++a) {
                if (j.friction[a] <= 0) {
                    continue;
                }
                Vec3 unit{};
                unit[a] = 1.0f;
                const Vec3 axis = rotate(c.q, unit);
                const float limit = j.friction[a] * h;
                const float impulse = std::clamp(dot(sub(c.w, p.w), axis) / k, -limit, limit);
                c.w = sub(c.w, scale(axis, impulse * c.inv_inertia));
                p.w = add(p.w, scale(axis, impulse * p.inv_inertia));
            }
        }
    }
    if (held_) {
        held_->from = held_->to; // (Held, it never sleeps.)
        still_ = 0;
        anchors_.clear();
        return;
    }
    // Still: every body within kStillReach of where it was when it last went
    // anywhere, for kSleepTime: asleep (a light hand or foot rocking on the
    // floor between its joint and the floor does not keep it awake, nor the
    // creep that comes of it; a fall or a slide does).
    bool still = anchors_.size() == bodies_.size();
    for (std::size_t i = 0; still && i < bodies_.size(); ++i) {
        still = length(sub(bodies_[i].x, anchors_[i])) < kStillReach;
    }
    if (still) {
        still_ += dt;
    } else {
        still_ = 0;
        anchors_.resize(bodies_.size());
        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            anchors_[i] = bodies_[i].x;
        }
    }
    asleep_ = still_ > kSleepTime;
}

void Ragdoll::push(const formats::Vec3& at, const formats::Vec3& impulse) {
    if (bodies_.empty()) {
        return;
    }
    Body& b = bodies_[root_];
    const Vec3 j{impulse[0], impulse[1], impulse[2]};
    b.v = add(b.v, scale(j, b.inv_mass));
    b.w = add(b.w, scale(cross(sub(Vec3{at[0], at[1], at[2]}, b.x), j), b.inv_inertia));
    asleep_ = false;
    still_ = 0;
    anchors_.clear();
}

std::int32_t Ragdoll::body_for(std::string_view bone) const {
    for (std::size_t b = 0; b < bones_.size(); ++b) {
        if (body_of_bone_[b] >= 0 && formats::iequals(bones_[b].name, bone)) {
            return body_of_bone_[b];
        }
    }
    return -1;
}

std::optional<formats::Vec3> Ragdoll::bone_origin(std::string_view bone) const {
    const std::int32_t i = body_for(bone);
    if (i < 0) {
        return std::nullopt;
    }
    const Body& b = bodies_[static_cast<std::size_t>(i)];
    const Vec3 o = sub(b.x, rotate(b.q, b.com));
    return formats::Vec3{o[0], o[1], o[2]};
}

bool Ragdoll::hold(std::string_view bone, const formats::Vec3& at) {
    const std::int32_t i = body_for(bone);
    if (i < 0) {
        return false;
    }
    const Vec3 to{at[0], at[1], at[2]};
    if (!held_ || held_->body != static_cast<std::size_t>(i)) {
        const Body& b = bodies_[static_cast<std::size_t>(i)];
        held_ = Held{static_cast<std::size_t>(i), sub(b.x, rotate(b.q, b.com)), to};
    } else {
        held_->to = to;
    }
    asleep_ = false;
    return true;
}

void Ragdoll::launch(const formats::Vec3& velocity) {
    held_.reset();
    for (Body& b : bodies_) {
        b.v = {velocity[0], velocity[1], velocity[2]};
        b.w = {0, 0, 0};
    }
    asleep_ = false;
    still_ = 0;
    anchors_.clear();
}

std::vector<formats::MdlMatrix> Ragdoll::pose() const {
    std::vector<formats::MdlMatrix> out(bones_.size());
    const Body& root = bodies_[root_];
    const formats::MdlMatrix root_now = to_matrix(root.q, sub(root.x, rotate(root.q, root.com)));
    for (std::size_t b = 0; b < bones_.size(); ++b) {
        if (above_[b]) {
            out[b] = concat(root_now, local_[b]);
        } else if (const std::int32_t i = body_of_bone_[b]; i >= 0) {
            const Body& body = bodies_[static_cast<std::size_t>(i)];
            out[b] = to_matrix(body.q, sub(body.x, rotate(body.q, body.com)));
        } else if (const std::int32_t parent = bones_[b].parent; parent >= 0) {
            out[b] = concat(out[static_cast<std::size_t>(parent)], local_[b]);
        } else {
            out[b] = local_[b];
        }
    }
    return out;
}

formats::Vec3 Ragdoll::centre() const {
    const Body& b = bodies_[root_];
    return sub(b.x, rotate(b.q, b.com));
}

} // namespace openbl::game
