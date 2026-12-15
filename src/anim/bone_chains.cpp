#include "openbl/anim/bone_chains.hpp"

#include "mathlib.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>

namespace openbl::anim {

using namespace mathlib;
using formats::MdlMatrix;

namespace {

using Vec3 = std::array<float, 3>;

float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
// VectorNormalize: a zero vector stays zero. Returns the length.
float normalize(Vec3& v) {
    const float length = std::sqrt(dot(v, v));
    const float inverse = 1.0f / (length + FLT_EPSILON);
    for (float& c : v) {
        c *= inverse;
    }
    return length;
}
// VectorTransform.
Vec3 apply(const MdlMatrix& m, const Vec3& p) {
    return {m[0][0] * p[0] + m[0][1] * p[1] + m[0][2] * p[2] + m[0][3],
            m[1][0] * p[0] + m[1][1] * p[1] + m[1][2] * p[2] + m[1][3],
            m[2][0] * p[0] + m[2][1] * p[1] + m[2][2] * p[2] + m[2][3]};
}
// VectorITransform: a point in the world into the matrix's space.
Vec3 unapply(const MdlMatrix& m, const Vec3& p) {
    const Vec3 d{p[0] - m[0][3], p[1] - m[1][3], p[2] - m[2][3]};
    return {m[0][0] * d[0] + m[1][0] * d[1] + m[2][0] * d[2], m[0][1] * d[0] + m[1][1] * d[1] + m[2][1] * d[2],
            m[0][2] * d[0] + m[1][2] * d[1] + m[2][2] * d[2]};
}
Vec3 origin(const MdlMatrix& m) { return {m[0][3], m[1][3], m[2][3]}; }
// AxisAngleQuaternion then QuaternionMatrix: a turn of `radians` about a unit axis.
MdlMatrix turn(const Vec3& axis, float radians) {
    const float s = std::sin(radians * 0.5f);
    return matrix_of({axis[0] * s, axis[1] * s, axis[2] * s, std::cos(radians * 0.5f)}, {});
}

// The bone turned from `rest` (its parent's place times its bind) toward
// `point` by its angle times `keep`, at most `most` (0x100ad2c0).
MdlMatrix toward(const MdlMatrix& rest, const Vec3& axis, const Vec3& point, float keep, float most) {
    Vec3 to = unapply(rest, point);
    normalize(to);
    Vec3 about = cross(to, axis);
    if (dot(about, about) < 0.0001f) {
        return rest;
    }
    normalize(about);
    const float angle = std::min(std::acos(std::clamp(dot(to, axis), -1.0f, 1.0f)) * keep, most);
    return concat(rest, turn(about, -angle));
}

} // namespace

BoneChain::BoneChain(const formats::MdlFile& mdl, const formats::MdlBoneChain& chain) {
    const auto& bones = mdl.bones;
    const auto count = static_cast<std::int32_t>(bones.size());
    first_ = chain.bone < 0 ? -1 - chain.bone : chain.bone;
    if (first_ >= count) {
        return;
    }
    root_ = bones[static_cast<std::size_t>(first_)].parent;
    if (root_ < 0) {
        std::fprintf(stderr, "first moving bone %s cannot be rootless\n", bones[static_cast<std::size_t>(first_)].name.c_str());
        return;
    }
    max_angle_ = chain.max_angle * 0.017453292f;
    spring_ = std::pow(10.0f, -chain.spring);
    damping_ = chain.damping;
    gravity_ = chain.gravity;

    // Its bones: to its last bone up through the parents, or on from its
    // first through each bone whose parent is the last taken.
    std::vector<std::int32_t> list;
    const auto parent_of = [&](std::int32_t b) { return bones[static_cast<std::size_t>(b)].parent; };
    if (chain.end_bone != -1) {
        list.push_back(chain.end_bone);
        for (std::int32_t b = count - 1; b >= first_; --b) {
            if (parent_of(list.front()) == b) {
                list.insert(list.begin(), b);
            }
        }
    } else {
        list.push_back(first_);
        for (std::int32_t b = 0; b < count; ++b) {
            if (parent_of(b) == list.back()) {
                list.push_back(b);
            }
        }
    }

    for (std::size_t i = 0; i < list.size(); ++i) {
        Link link;
        link.bone = list[i];
        link.parent = parent_of(link.bone);
        const auto& bone = bones[static_cast<std::size_t>(link.bone)];
        link.bind = concat(bones[static_cast<std::size_t>(link.parent)].pose_to_bone, invert(bone.pose_to_bone));
        // Its tip: the farthest face of its hitboxes along an axis of its own.
        if (!mdl.hitbox_sets.empty()) {
            float best = 0.0f;
            for (const auto& set : mdl.hitbox_sets) {
                for (const auto& box : set.hitboxes) {
                    if (box.bone != link.bone) {
                        continue;
                    }
                    for (std::size_t c = 0; c < 3; ++c) {
                        if (best < box.max[c]) {
                            best = box.max[c];
                            link.axis = {};
                            link.axis[c] = 1.0f;
                        }
                        if (-box.min[c] > best) {
                            best = -box.min[c];
                            link.axis = {};
                            link.axis[c] = -1.0f;
                        }
                    }
                }
            }
            link.length = best;
        }
        // But a link with another after it reaches to that one.
        if (i > 0) {
            Link& before = links_.back();
            before.axis = origin(link.bind);
            before.length = normalize(before.axis);
        }
        links_.push_back(link);
        bones_.push_back(link.bone);
    }
    if (Link& end = links_.back(); end.length == 0.0f) {
        if (links_.size() > 1) {
            end.axis = links_[links_.size() - 2].axis;
            end.length = links_[links_.size() - 2].length;
        } else {
            end.axis = {4.0f, 0.0f, 0.0f};
            end.length = normalize(end.axis);
        }
    }

    // How far below its tip each link reaches: its hitbox's reach along the
    // other axis of its own that stands most upright in the bind pose.
    for (Link& link : links_) {
        const auto& bone = bones[static_cast<std::size_t>(link.bone)];
        std::size_t main = 0;
        if (std::abs(link.axis[0]) < std::abs(link.axis[1])) {
            main = 1;
        }
        if (std::abs(link.axis[main]) < std::abs(link.axis[2])) {
            main = 1; // Sic: client.dll takes y, not z, when z is the longest.
        }
        std::size_t side = (main + 1) % 3;
        float upright = 0.0f;
        for (std::size_t c = 0; c < 3; ++c) {
            if (c == main) {
                continue;
            }
            // The axis in the model (VectorIRotate by the inverse bind): its height.
            const float z = bone.pose_to_bone[c][2];
            if (std::abs(upright) < std::abs(z)) {
                side = c;
                upright = z;
            }
        }
        for (const auto& set : mdl.hitbox_sets) {
            for (const auto& box : set.hitboxes) {
                if (box.bone == link.bone) {
                    link.radius = std::max(link.radius, upright < 0.0f ? -box.max[side] : box.max[side]);
                }
            }
        }
    }
}

void BoneChain::restart(std::span<const MdlMatrix> world) {
    last_dt_ = 0.0f;
    const MdlMatrix& root = world[static_cast<std::size_t>(root_)];
    root_turn_ = quat_of(root);
    root_at_ = origin(root);
    for (Link& link : links_) {
        link.point = link.last = origin(world[static_cast<std::size_t>(link.bone)]);
    }
}

void BoneChain::step(float dt, float ground) {
    if (!(last_dt_ > 0.0f)) {
        last_dt_ = dt;
        return;
    }
    const float carry = dt / last_dt_ * damping_;
    last_dt_ = dt;
    for (Link& link : links_) {
        const Vec3 moved{link.point[0] - link.last[0], link.point[1] - link.last[1], link.point[2] - link.last[2]};
        link.last = link.point;
        for (std::size_t c = 0; c < 3; ++c) {
            link.point[c] += moved[c] * carry;
        }
        link.point[2] -= dt * gravity_;
        link.point[2] = std::max(link.point[2], ground + link.radius);
    }
}

void BoneChain::solve(float dt, std::span<MdlMatrix> world, float ground) {
    const float keep = std::pow(spring_, dt);
    for (Link& link : links_) {
        const MdlMatrix rest = concat(world[static_cast<std::size_t>(link.parent)], link.bind);
        MdlMatrix& bone = world[static_cast<std::size_t>(link.bone)];
        bone = toward(rest, link.axis, link.point, keep, max_angle_);
        link.point = apply(bone, {link.axis[0] * link.length, link.axis[1] * link.length, link.axis[2] * link.length});
        // A tip below the ground is lifted onto it, and its bone turned
        // there all the way, its limit and spring aside.
        const float floor = ground + link.radius;
        if (floor > link.point[2]) {
            link.point[2] = floor;
            bone = toward(rest, link.axis, link.point, 1.0f, FLT_MAX);
        }
    }
}

void BoneChain::update(float time, bool enabled, std::span<MdlMatrix> world, float ground,
                       const BoneChainSettings& settings) {
    if (links_.empty()) {
        return;
    }
    float dt = time - last_time_;
    if (!(dt >= 0.001f)) {
        dt = 0.0f;
        time = last_time_;
    }
    fade_ += (enabled ? dt : -dt) / settings.fade;
    if (!settings.ground) {
        ground = -32000.0f;
    }
    // New, after a gap, or faded out: the animation's, and from there next time.
    if (last_time_ < 0.0f || time - last_time_ > 0.15f || fade_ <= 0.0f) {
        last_time_ = time;
        fade_ = 0.0f;
        restart(world);
        return;
    }
    if (restart_) {
        restart(world);
        restart_ = false;
    }
    // Fading in or out: each link's place on its parent as animated.
    std::vector<std::pair<std::array<float, 4>, Vec3>> animated;
    if (fade_ >= 1.0f) {
        fade_ = 1.0f;
    } else {
        for (const Link& link : links_) {
            const MdlMatrix local =
                concat(invert(world[static_cast<std::size_t>(link.parent)]), world[static_cast<std::size_t>(link.bone)]);
            animated.emplace_back(quat_of(local), origin(local));
        }
    }
    if (dt == 0.0f) {
        solve(0.0f, world, ground);
    } else {
        last_time_ = time;
        // 300 substeps a second, at most 10 a frame, the frame cut evenly.
        const int substeps = std::min(static_cast<int>(std::ceil(dt * 300.0f)), 10);
        const float sub = dt / static_cast<float>(substeps);
        MdlMatrix& root = world[static_cast<std::size_t>(root_)];
        const MdlMatrix held = root;
        const std::array<float, 4> turn_now = quat_of(root);
        const Vec3 at_now = origin(root);
        if (settle_) {
            // Settled where it is, in ever longer steps.
            solve(0.0f, world, ground);
            for (Link& link : links_) {
                link.last = link.point;
            }
            const int steps = 2 * substeps + 20;
            for (int k = 0; k < steps; ++k) {
                const float s = static_cast<float>(k + 1) * sub / static_cast<float>(steps);
                step(s, ground);
                solve(s, world, ground);
            }
        } else {
            // Its root carried from where it was to where it is over the substeps.
            for (int i = 1; i <= substeps; ++i) {
                step(sub, ground);
                const float t = static_cast<float>(i) / static_cast<float>(substeps);
                root = matrix_of(quat_slerp(root_turn_, turn_now, t),
                                 {root_at_[0] + (at_now[0] - root_at_[0]) * t, root_at_[1] + (at_now[1] - root_at_[1]) * t,
                                  root_at_[2] + (at_now[2] - root_at_[2]) * t});
                solve(sub, world, ground);
            }
            // (client.dll leaves the root as the last substep rebuilt it, the
            // same but for rounding.)
            root = held;
        }
        root_turn_ = turn_now;
        root_at_ = at_now;
        settle_ = false;
    }
    if (!animated.empty()) {
        // Between the animation's and its own, by how far it has faded in.
        std::vector<MdlMatrix> blended;
        for (std::size_t i = 0; i < links_.size(); ++i) {
            const Link& link = links_[i];
            const MdlMatrix local =
                concat(invert(world[static_cast<std::size_t>(link.parent)]), world[static_cast<std::size_t>(link.bone)]);
            const Vec3 at = origin(local);
            const auto& [turn_was, at_was] = animated[i];
            blended.push_back(matrix_of(quat_slerp(turn_was, quat_of(local), fade_),
                                        {at_was[0] + (at[0] - at_was[0]) * fade_, at_was[1] + (at[1] - at_was[1]) * fade_,
                                         at_was[2] + (at[2] - at_was[2]) * fade_}));
        }
        for (std::size_t i = 0; i < links_.size(); ++i) {
            const Link& link = links_[i];
            world[static_cast<std::size_t>(link.bone)] = concat(world[static_cast<std::size_t>(link.parent)], blended[i]);
        }
    }
}

BoneChains::BoneChains(const formats::MdlFile& mdl) {
    for (const formats::MdlBoneChain& chain : mdl.bone_chains) {
        chains_.emplace_back(mdl, chain);
    }
}

void BoneChains::reset() {
    for (BoneChain& chain : chains_) {
        chain.reset();
    }
}

void BoneChains::update(float time, std::uint32_t disabled, std::span<MdlMatrix> bones, const MdlMatrix& to_world,
                        float ground, const BoneChainSettings& settings) {
    world_.resize(bones.size());
    for (std::size_t b = 0; b < bones.size(); ++b) {
        world_[b] = concat(to_world, bones[b]);
    }
    for (std::size_t i = 0; i < chains_.size(); ++i) {
        const bool enabled = i >= 32 || (disabled >> i & 1u) == 0;
        chains_[i].update(time, enabled, world_, ground, settings);
    }
    const MdlMatrix to_model = invert(to_world);
    for (const BoneChain& chain : chains_) {
        for (const std::int32_t b : chain.bones()) {
            bones[static_cast<std::size_t>(b)] = concat(to_model, world_[static_cast<std::size_t>(b)]);
        }
    }
}

std::int32_t BoneChains::find(std::int32_t bone) const {
    for (std::size_t i = 0; i < chains_.size(); ++i) {
        if (chains_[i].first_bone() == bone) {
            return static_cast<std::int32_t>(i);
        }
    }
    return -1;
}

} // namespace openbl::anim
