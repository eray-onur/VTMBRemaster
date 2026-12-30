#include "openbl/anim/cloth.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>

// StudioRender.dll's cloth (docs/ANIMATION.md#cloth): the piece object made
// at 0x2c001850, its frame at 0x2c001e50, the substep's integration at
// 0x2c002a30, the constraint groups at 0x2c002d90 (SSE) and 0x2c0030a0, the
// collisions at 0x2c0031a0.

namespace openbl::anim {

namespace {

Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
void add_scaled(Vec3& a, const Vec3& d, float s) {
    for (int k = 0; k < 3; ++k) {
        a[k] += d[k] * s;
    }
}
// `frac` of the way from a to b, as the original sums it.
Vec3 lerp(const Vec3& a, const Vec3& b, float frac) {
    const float keep = 1.0f - frac;
    return {frac * b[0] + keep * a[0], frac * b[1] + keep * a[1], frac * b[2] + keep * a[2]};
}
// Source's VectorNormalize: divides by the length plus FLT_EPSILON (so a zero
// vector stays zero) and returns the length.
float normalize(Vec3& v) {
    const float length = std::sqrt(dot(v, v));
    const float inverse = 1.0f / (length + FLT_EPSILON);
    for (float& c : v) {
        c *= inverse;
    }
    return length;
}

} // namespace

ClothSimulation::ClothSimulation(const formats::MdlCloth& cloth, std::span<const Vec3> skinned, ClothSettings settings)
    : gravity_(settings.gravity * cloth.parameter),
      attached_(std::min<std::uint32_t>(cloth.attached_particles, static_cast<std::uint32_t>(cloth.particles.size()))),
      triangles_(cloth.triangles), settings_(settings) {
    const std::size_t n = cloth.particles.size();
    positions_.assign(n, Vec3{});
    previous_.assign(n, Vec3{});
    // Drop references the file could not satisfy, so steps need no checks.
    // The first group keeps its length and the SSE solver's half weights
    // (0x2c0019a0); the second its squared length and whole weights.
    const std::size_t primary = std::min<std::size_t>(cloth.primary_constraints, cloth.constraints.size());
    for (std::size_t i = 0; i < cloth.constraints.size(); ++i) {
        const formats::MdlClothConstraint& c = cloth.constraints[i];
        if (c.a >= n || c.b >= n) {
            continue;
        }
        if (i < primary) {
            primary_.push_back({c.a, c.b, 0.5f * c.weight_a, 0.5f * c.weight_b, std::sqrt(c.rest_length_squared)});
        } else {
            secondary_.push_back({c.a, c.b, c.weight_a, c.weight_b, c.rest_length_squared});
        }
    }
    std::erase_if(triangles_, [n](const auto& t) { return t[0] >= n || t[1] >= n || t[2] >= n; });
    for (const auto& t : cloth.edge_triangles) {
        if (t[0] >= cloth.edges.size() || t[1] >= cloth.edges.size()) {
            continue;
        }
        const auto& a = cloth.edges[t[0]];
        const auto& b = cloth.edges[t[1]];
        const std::array<std::uint16_t, 7> kept{a[0], a[1], b[0], b[1], t[2], t[3], t[4]};
        if (std::all_of(kept.begin(), kept.end(), [n](std::uint16_t i) { return i < n; })) {
            edge_triangles_.push_back(kept);
        }
    }
    start(skinned);
}

void ClothSimulation::restart(std::span<const Vec3> skinned) {
    last_capsules_.clear();
    last_spheres_.clear();
    last_model_capsules_ = 0;
    have_last_ = false;
    pending_ = 0.0f;
    span_ = 0.0f;
    start(skinned);
}

void ClothSimulation::start(std::span<const Vec3> skinned) {
    for (std::size_t i = 0; i < positions_.size() && i < skinned.size(); ++i) {
        positions_[i] = skinned[i];
    }
    attached_from_.assign(positions_.begin(), positions_.begin() + attached_);
    attached_to_ = attached_from_;
    last_substep_ = 1.0f;
    // Settle where last frame's colliders stood (none for a new piece). It
    // starts at rest, and the original keeps each particle's motion through
    // the settling: none.
    capsule_from_.assign(last_capsules_.size(), -1);
    spheres_from_ = false;
    sweep(1.0f, last_capsules_, last_spheres_);
    for (std::uint32_t pass = 0; pass < settings_.settle_passes; ++pass) {
        solve_primary();
        solve_secondary();
        solve_primary();
        collide(swept_capsules_, swept_spheres_);
    }
    previous_ = positions_;
}

void ClothSimulation::update(float dt, std::span<const Vec3> skinned, std::span<const ClothCapsule> capsules,
                             std::span<const ClothSphere> spheres) {
    if (!(dt > 0.0f)) {
        return;
    }
    pending_ += dt;
    span_ += dt;
    // The original cuts the time into ceil(300 T) equal substeps (at most
    // 30). OpenBL's: whole substeps of 1/300 s, as the original's are at 30
    // and 60 frames a second, the rest left for the next frame; a frame too
    // short for one waits. Shorter substeps weaken gravity against the
    // constraints (it falls g h² a substep, they pull as hard every one), and
    // substeps changing length frame to frame scale each one's carried motion
    // by h / h_prev: at hundreds of frames a second a coat stiffened, rose
    // and shook (sp_theatre's Sheriff). A frame of 30 substeps or more takes
    // the original's rule.
    const float whole = 1.0f / settings_.substep_rate;
    const bool even =
        settings_.whole_substeps && pending_ < whole * static_cast<float>(settings_.max_substeps);
    std::uint32_t steps = 0;
    float h = whole;
    if (even) {
        steps = static_cast<std::uint32_t>(std::floor(pending_ / whole + 1e-3f));
    } else {
        steps = std::clamp<std::uint32_t>(
            static_cast<std::uint32_t>(std::ceil(pending_ * settings_.substep_rate)), 1u,
            settings_.max_substeps);
        h = pending_ / static_cast<float>(steps);
    }
    if (pending_ > settings_.reset_gap) {
        // The original starts again and then steps the whole frame.
        start(skinned);
    } else {
        for (std::size_t i = 0; i < attached_ && i < skinned.size(); ++i) {
            if (steps == 0) {
                // No substep this frame: drawn with the skeleton all the same.
                add_scaled(positions_[i], sub(skinned[i], attached_to_[i]), 1.0f);
            }
            attached_to_[i] = skinned[i];
        }
        if (settings_.teleport > 0.0f) {
            for (std::size_t i = 0; i < attached_; ++i) {
                const Vec3 d = sub(attached_to_[i], attached_from_[i]);
                if (dot(d, d) > settings_.teleport * settings_.teleport) {
                    start(skinned);
                    have_last_ = false; // Nor are the colliders swept across.
                    break;
                }
            }
        }
    }
    if (steps == 0) {
        return;
    }
    // Which of last frame's colliders each of this frame's was (0x2c002065):
    // the model's by order, while their counts hold; the others by id.
    std::uint32_t model_capsules = 0;
    while (model_capsules < capsules.size() && capsules[model_capsules].id == 0) {
        ++model_capsules;
    }
    const bool matched =
        have_last_ && model_capsules == last_model_capsules_ && spheres.size() == last_spheres_.size();
    capsule_from_.assign(capsules.size(), -1);
    if (matched) {
        for (std::size_t i = 0; i < capsules.size(); ++i) {
            if (i < model_capsules) {
                capsule_from_[i] = static_cast<std::int32_t>(i);
            } else if (capsules[i].id != 0) {
                for (std::size_t j = 0; j < last_capsules_.size(); ++j) {
                    if (last_capsules_[j].id == capsules[i].id) {
                        capsule_from_[i] = static_cast<std::int32_t>(j);
                        break;
                    }
                }
            }
        }
    }
    spheres_from_ = matched;

    // Where each substep falls between the skeleton as last stepped and now:
    // evenly through the frame, or (whole substeps) at its own time, after
    // what was left over before.
    const float before = std::max(pending_ - span_, 0.0f);
    float frac = 1.0f;
    for (std::uint32_t k = 1; k <= steps; ++k) {
        frac = even ? std::clamp((static_cast<float>(k) * h - before) / span_, 0.0f, 1.0f)
                    : static_cast<float>(k) / static_cast<float>(steps);
        integrate(h, frac);
        solve_primary();
        solve_secondary();
        solve_primary();
        sweep(frac, capsules, spheres);
        collide(swept_capsules_, swept_spheres_);
    }
    // Up to a substep behind the skeleton, the attached particles are drawn
    // where it is now (the next substep puts them back on its way).
    if (frac < 1.0f) {
        for (std::size_t i = 0; i < attached_; ++i) {
            add_scaled(positions_[i], sub(attached_to_[i], attached_from_[i]), 1.0f - frac);
        }
    }
    attached_from_ = attached_to_;
    last_capsules_.assign(capsules.begin(), capsules.end());
    last_spheres_.assign(spheres.begin(), spheres.end());
    last_model_capsules_ = model_capsules;
    have_last_ = true;
    const float left = even ? pending_ - static_cast<float>(steps) * h : 0.0f;
    pending_ = left > whole * 1e-3f ? left : 0.0f;
    span_ = 0.0f;
    // OpenBL's guard: a piece gone non-finite starts again.
    for (const Vec3& p : positions_) {
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) {
            start(skinned);
            break;
        }
    }
}

void ClothSimulation::integrate(float h, float frac) {
    // Attached particles: `frac` of the way through the frame's skeleton motion.
    for (std::size_t i = 0; i < attached_; ++i) {
        previous_[i] = positions_[i];
        positions_[i] = lerp(attached_from_[i], attached_to_[i], frac);
    }
    // Free ones: Verlet, their last motion kept 0.97 × (this substep over the
    // last), and gravity.
    const float carry = settings_.damping * (h / last_substep_);
    last_substep_ = h;
    const float grow = 1.0f + carry;
    const float fall = gravity_ * h * h;
    for (std::size_t i = attached_; i < positions_.size(); ++i) {
        Vec3& p = positions_[i];
        Vec3& q = previous_[i];
        const Vec3 now = p;
        for (int k = 0; k < 3; ++k) {
            p[k] = grow * now[k] - carry * q[k];
        }
        p[2] -= fall;
        q = now;
    }
}

void ClothSimulation::solve_primary() {
    // Each pair back to its length, each end moved by its half weight (the
    // weights' magnitudes sum to 2, an attached end's is 0). The original's
    // SSE path takes four pairs at once from one reading of the positions;
    // its batches share no free particle, so taking them in order is the same.
    for (const Constraint& c : primary_) {
        Vec3& a = positions_[c.a];
        Vec3& b = positions_[c.b];
        const Vec3 d = sub(b, a);
        const float s = 1.0f - c.rest / std::sqrt(dot(d, d) + 1e-4f);
        add_scaled(a, d, s * c.weight_a);
        add_scaled(b, d, s * c.weight_b);
    }
}

void ClothSimulation::solve_secondary() {
    // Pairs only kept apart: closer than their length, pushed out by the
    // square root's approximation around it.
    for (const Constraint& c : secondary_) {
        Vec3& a = positions_[c.a];
        Vec3& b = positions_[c.b];
        const Vec3 d = sub(a, b);
        const float d2 = dot(d, d);
        if (!(d2 <= c.rest)) {
            continue;
        }
        const float f = c.rest / (d2 + c.rest) - 0.5f;
        add_scaled(a, d, f * c.weight_a);
        add_scaled(b, d, f * c.weight_b);
    }
}

void ClothSimulation::sweep(float frac, std::span<const ClothCapsule> capsules, std::span<const ClothSphere> spheres) {
    swept_capsules_.resize(capsules.size());
    for (std::size_t i = 0; i < capsules.size(); ++i) {
        const ClothCapsule& to = capsules[i];
        Capsule& c = swept_capsules_[i];
        c.start = to.start;
        c.end = to.end;
        if (i < capsule_from_.size() && capsule_from_[i] >= 0) {
            const ClothCapsule& from = last_capsules_[static_cast<std::size_t>(capsule_from_[i])];
            c.start = lerp(from.start, to.start, frac);
            c.end = lerp(from.end, to.end, frac);
        }
        c.axis = sub(c.end, c.start);
        c.length = normalize(c.axis);
        c.radius = to.radius;
    }
    swept_spheres_.resize(spheres.size());
    for (std::size_t i = 0; i < spheres.size(); ++i) {
        swept_spheres_[i].centre =
            spheres_from_ && i < last_spheres_.size() ? lerp(last_spheres_[i].centre, spheres[i].centre, frac)
                                                      : spheres[i].centre;
        swept_spheres_[i].radius = spheres[i].radius;
    }
}

void ClothSimulation::collide(std::span<const Capsule> capsules, std::span<const Sphere> spheres) {
    // By triangles: the plane touching the collider below the triangle's first
    // particle, and the other two pushed out to it when behind it.
    for (const auto& t : triangles_) {
        const Vec3& a = positions_[t[0]];
        Vec3& b = positions_[t[1]];
        Vec3& c = positions_[t[2]];
        const auto push = [&](const Vec3& n, float distance, float radius) {
            const float plane = dot(n, a) - distance + radius;
            const float db = plane - dot(n, b);
            const float dc = plane - dot(n, c);
            if (db > 0.0f) {
                add_scaled(b, n, db);
            }
            if (dc > 0.0f) {
                add_scaled(c, n, dc);
            }
        };
        for (const Capsule& cap : capsules) {
            Vec3 out = sub(a, cap.start);
            const float along = dot(out, cap.axis);
            if (along > 0.0f) {
                if (along < cap.length) {
                    add_scaled(out, cap.axis, -along);
                } else {
                    out = sub(a, cap.end);
                }
            }
            const float distance = normalize(out);
            push(out, distance, cap.radius);
        }
        for (const Sphere& s : spheres) {
            Vec3 out = sub(a, s.centre);
            const float distance = normalize(out);
            push(out, distance, s.radius);
        }
    }
}

std::vector<Vec3> ClothSimulation::normals() const {
    std::vector<Vec3> out(positions_.size(), Vec3{});
    for (const auto& t : edge_triangles_) {
        const Vec3 n = cross(sub(positions_[t[1]], positions_[t[0]]), sub(positions_[t[3]], positions_[t[2]]));
        for (std::size_t c = 4; c < 7; ++c) {
            for (int k = 0; k < 3; ++k) {
                out[t[c]][k] += n[k];
            }
        }
    }
    for (Vec3& n : out) {
        const float len = std::sqrt(dot(n, n));
        if (len > 0.0f) {
            for (float& v : n) {
                v /= len;
            }
        }
    }
    return out;
}

} // namespace openbl::anim
