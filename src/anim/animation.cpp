#include "openbl/anim/animation.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <random>

namespace openbl::anim {

using formats::MdlBonePose;
using formats::MdlFile;
using formats::MdlSequence;

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

// Position of `value` along a grid axis of `cells` entries: lower cell and fraction.
std::pair<std::int32_t, float> grid_position(const formats::MdlPoseParameter* param, float start, float end, float value,
                                             std::int32_t cells) {
    if (cells <= 1 || end == start) {
        return {0, 0.0f};
    }
    const float lo = std::min(start, end), hi = std::max(start, end);
    if (param && param->wrap > 0 && (value < lo || value > hi)) {
        value = lo + std::fmod(std::fmod(value - lo, param->wrap) + param->wrap, param->wrap);
    }
    const float s = std::clamp((value - start) / (end - start), 0.0f, 1.0f) * static_cast<float>(cells - 1);
    const auto i = std::min(static_cast<std::int32_t>(s), cells - 2);
    return {i, s - static_cast<float>(i)};
}

} // namespace

MdlBonePose blend(const MdlBonePose& a, const MdlBonePose& b, float t) {
    MdlBonePose out;
    for (std::size_t k = 0; k < 3; ++k) {
        out.position[k] = a.position[k] + (b.position[k] - a.position[k]) * t;
    }
    const float d = a.rotation[0] * b.rotation[0] + a.rotation[1] * b.rotation[1] + a.rotation[2] * b.rotation[2] +
                    a.rotation[3] * b.rotation[3];
    const float sign = d < 0 ? -1.0f : 1.0f;
    float len = 0;
    for (std::size_t k = 0; k < 4; ++k) {
        out.rotation[k] = a.rotation[k] + (sign * b.rotation[k] - a.rotation[k]) * t;
        len += out.rotation[k] * out.rotation[k];
    }
    len = std::sqrt(len);
    if (len > 0) {
        for (float& c : out.rotation) {
            c /= len;
        }
    }
    return out;
}

BlendSample blend_sample(const MdlFile& file, const MdlSequence& seq, std::span<const float> params) {
    std::array<std::pair<std::int32_t, float>, 2> axis{};
    for (std::size_t k = 0; k < 2; ++k) {
        const std::int32_t p = seq.blend_param[k];
        const bool valid = p >= 0 && static_cast<std::size_t>(p) < file.pose_parameters.size();
        const float value = valid && static_cast<std::size_t>(p) < params.size() ? params[static_cast<std::size_t>(p)] : 0.0f;
        axis[k] = grid_position(valid ? &file.pose_parameters[static_cast<std::size_t>(p)] : nullptr, seq.blend_start[k],
                                seq.blend_end[k], value, seq.grid[k]);
    }
    BlendSample out;
    if (seq.blend_animations.empty()) {
        out.animations[0] = seq.animation;
        out.weights[0] = 1;
        return out;
    }
    float total = 0;
    std::size_t n = 0;
    for (std::int32_t di = 0; di < 2; ++di) {
        for (std::int32_t dj = 0; dj < 2; ++dj) {
            const std::int32_t i = std::min(axis[0].first + di, seq.grid[0] - 1);
            const std::int32_t j = std::min(axis[1].first + dj, seq.grid[1] - 1);
            const float w = (di ? axis[0].second : 1 - axis[0].second) * (dj ? axis[1].second : 1 - axis[1].second);
            const std::int32_t a = seq.blend(i, j);
            if (w <= 0 || a < 0 || static_cast<std::size_t>(a) >= file.animations.size()) {
                continue;
            }
            // Merge repeats of the same cell (grids of size 1 along an axis).
            bool merged = false;
            for (std::size_t m = 0; m < n; ++m) {
                if (out.animations[m] == a) {
                    out.weights[m] += w;
                    merged = true;
                }
            }
            if (!merged) {
                out.animations[n] = a;
                out.weights[n++] = w;
            }
            total += w;
        }
    }
    if (total <= 0) {
        out = {};
        out.animations[0] = seq.animation;
        out.weights[0] = seq.animation >= 0 ? 1.0f : 0.0f;
        return out;
    }
    for (float& w : out.weights) {
        w /= total;
    }
    return out;
}

float sequence_duration(const MdlFile& file, const MdlSequence& seq) {
    if (seq.animation < 0 || static_cast<std::size_t>(seq.animation) >= file.animations.size()) {
        return 0;
    }
    const auto& a = file.animations[static_cast<std::size_t>(seq.animation)];
    return a.frame_count > 1 && a.fps > 0 ? static_cast<float>(a.frame_count - 1) / a.fps : 0.0f;
}

float sequence_duration(const MdlFile& file, const MdlSequence& seq, std::span<const float> params) {
    const BlendSample sample = blend_sample(file, seq, params);
    float cps = 0;
    for (std::size_t k = 0; k < sample.animations.size(); ++k) {
        const std::int32_t a = sample.animations[k];
        if (a < 0 || static_cast<std::size_t>(a) >= file.animations.size() || sample.weights[k] <= 0) {
            continue;
        }
        const auto& anim = file.animations[static_cast<std::size_t>(a)];
        if (anim.frame_count > 1 && anim.fps > 0) {
            cps += sample.weights[k] * anim.fps / static_cast<float>(anim.frame_count - 1);
        }
    }
    return cps > 0 ? 1.0f / cps : sequence_duration(file, seq);
}

float sequence_ground_speed(const MdlFile& file, const MdlSequence& seq, std::span<const float> params) {
    const BlendSample sample = blend_sample(file, seq, params);
    float x = 0, y = 0;
    for (std::size_t k = 0; k < sample.animations.size(); ++k) {
        const std::int32_t a = sample.animations[k];
        if (a < 0 || static_cast<std::size_t>(a) >= file.animations.size() || sample.weights[k] <= 0) {
            continue;
        }
        const auto& moves = file.animations[static_cast<std::size_t>(a)].movements;
        if (!moves.empty()) {
            x += sample.weights[k] * moves.back().displacement[0];
            y += sample.weights[k] * moves.back().displacement[1];
        }
    }
    const float duration = sequence_duration(file, seq, params);
    return duration > 0 ? std::sqrt(x * x + y * y) / duration : 0.0f;
}

float sequence_ground_speed(const MdlFile& file, const MdlSequence& seq) {
    const float duration = sequence_duration(file, seq);
    if (duration <= 0) {
        return 0;
    }
    // Each movement piece's displacement is from the start of the animation:
    // the last one's is the whole.
    const auto& moves = file.animations[static_cast<std::size_t>(seq.animation)].movements;
    if (moves.empty()) {
        return 0;
    }
    const auto& d = moves.back().displacement;
    return std::sqrt(d[0] * d[0] + d[1] * d[1]) / duration;
}

std::size_t pick_weighted(std::span<const int> weights, std::uint32_t& seed) {
    std::size_t pick = 0;
    int total = 0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        const int weight = weights[i] < 0 ? -weights[i] : weights[i];
        total += weight;
        seed = seed * 1664525u + 1013904223u;
        // RandomInt(0, total - 1) < weight (each weight-0 one taking the place while the sum is 0).
        if (total == 0 || static_cast<int>((seed >> 8) % static_cast<std::uint32_t>(total)) < weight) {
            pick = i;
        }
    }
    return pick;
}

std::array<float, 3> sequence_root_motion(const MdlFile& file, const MdlSequence& seq, float cycle) {
    if (seq.animation < 0 || static_cast<std::size_t>(seq.animation) >= file.animations.size()) {
        return {};
    }
    const auto& a = file.animations[static_cast<std::size_t>(seq.animation)];
    if (a.movements.empty() || a.frame_count < 2) {
        return {};
    }
    const float frame = std::clamp(cycle, 0.0f, 1.0f) * static_cast<float>(a.frame_count - 1);
    std::array<float, 3> from{};
    float from_frame = 0;
    for (const auto& m : a.movements) {
        const auto end = static_cast<float>(m.end_frame);
        if (frame <= end || &m == &a.movements.back()) {
            // Within a piece the speed runs from its start speed to its end
            // speed (Studio_AnimPosition, vampire.dll 0x100c57e0): along
            // its direction, v0 f + (v1 - v0) f^2 / 2, which at its end is
            // the piece's length, (v0 + v1) / 2.
            const float f = end > from_frame ? std::clamp((frame - from_frame) / (end - from_frame), 0.0f, 1.0f) : 1.0f;
            const float d = m.start_speed * f + 0.5f * (m.end_speed - m.start_speed) * f * f;
            return {from[0] + m.direction[0] * d, from[1] + m.direction[1] * d, from[2] + m.direction[2] * d};
        }
        from = m.displacement;
        from_frame = end;
    }
    return from;
}

namespace {

using Quat = std::array<float, 4>; // x, y, z, w.

// Source's mathlib, as client.dll has it.
// QuaternionAlign: q, or -q, whichever is nearer p.
Quat quat_align(const Quat& p, const Quat& q) {
    float a = 0, b = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        a += (p[i] - q[i]) * (p[i] - q[i]);
        b += (p[i] + q[i]) * (p[i] + q[i]);
    }
    return a > b ? Quat{-q[0], -q[1], -q[2], -q[3]} : q;
}
// QuaternionMult (0x1010a450).
Quat quat_mult(const Quat& p, const Quat& q) {
    const Quat r = quat_align(p, q);
    return {p[0] * r[3] + p[1] * r[2] - p[2] * r[1] + p[3] * r[0], -p[0] * r[2] + p[1] * r[3] + p[2] * r[0] + p[3] * r[1],
            p[0] * r[1] - p[1] * r[0] + p[2] * r[3] + p[3] * r[2], -p[0] * r[0] - p[1] * r[1] - p[2] * r[2] + p[3] * r[3]};
}
// QuaternionNormalize (0x1010a2b0).
Quat quat_normalize(Quat q) {
    const float r = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (r != 0.0f) {
        for (float& c : q) {
            c /= r;
        }
    }
    return q;
}
// QuaternionScale (0x1010a320): the rotation scaled by t, its sign kept.
Quat quat_scale(const Quat& p, float t) {
    float sinom = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
    sinom = std::min(sinom, 1.0f);
    const float sinsom = std::sin(std::asin(sinom) * t);
    const float k = sinsom / (sinom + 1.192092896e-07f);
    Quat q{p[0] * k, p[1] * k, p[2] * k, 0.0f};
    const float r = std::sqrt(std::max(1.0f - sinsom * sinsom, 0.0f));
    q[3] = p[3] < 0.0f ? -r : r;
    return q;
}
// QuaternionSlerp: from p toward q by t (q aligned to p first).
Quat quat_slerp(const Quat& p, const Quat& qin, float t) {
    const Quat q = quat_align(p, qin);
    const float cosom = p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3];
    Quat out;
    if (1.0f + cosom > 0.000001f) {
        float sclp, sclq;
        if (1.0f - cosom > 0.000001f) {
            const float omega = std::acos(cosom), sinom = std::sin(omega);
            sclp = std::sin((1.0f - t) * omega) / sinom;
            sclq = std::sin(t * omega) / sinom;
        } else {
            sclp = 1.0f - t;
            sclq = t;
        }
        for (std::size_t i = 0; i < 4; ++i) {
            out[i] = sclp * p[i] + sclq * q[i];
        }
    } else {
        const Quat r{-q[1], q[0], -q[3], q[2]};
        const float sclp = std::sin((1.0f - t) * 0.5f * 3.14159265f), sclq = std::sin(t * 0.5f * 3.14159265f);
        for (std::size_t i = 0; i < 3; ++i) {
            out[i] = sclp * p[i] + sclq * r[i];
        }
        out[3] = r[3];
    }
    return out;
}

// a x b for 3x4 affine matrices.
formats::MdlMatrix concat(const formats::MdlMatrix& a, const formats::MdlMatrix& b) {
    formats::MdlMatrix out{};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c) {
            out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + (c == 3 ? a[r][3] : 0.0f);
        }
    }
    return out;
}
// The inverse of a rotation and translation.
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
// A rotation matrix's quaternion.
Quat quat_of(const formats::MdlMatrix& m) {
    const float trace = m[0][0] + m[1][1] + m[2][2];
    Quat q;
    if (trace > 0.0f) {
        const float s = std::sqrt(trace + 1.0f) * 2.0f;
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
    return quat_normalize(q);
}
// A quaternion's and a place's matrix.
formats::MdlMatrix matrix_of(const Quat& q, const std::array<float, 3>& at) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    return {{{1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y), at[0]},
             {2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x), at[1]},
             {2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y), at[2]}}};
}

// One skeleton of a morph (morph_skeletons): each bone against its parent,
// how long it is, how it is scaled and which bone of the other is its match.
struct MorphBone {
    float length = 0.0f;
    std::array<float, 3> at{};
    Quat turn{0, 0, 0, 1};
    float scale = 1.0f;
    int match = -1;
};
// (client.dll 0x100907f0: a bone's length is its farthest child's distance.)
std::vector<MorphBone> morph_bones(const std::vector<formats::MdlBone>& bones,
                                   const std::vector<formats::MdlMatrix>& world) {
    std::vector<MorphBone> out(bones.size());
    for (std::size_t b = 0; b < bones.size() && b < world.size(); ++b) {
        const std::int32_t parent = bones[b].parent;
        const bool child = parent >= 0 && static_cast<std::size_t>(parent) < b;
        const formats::MdlMatrix local =
            child ? concat(invert(world[static_cast<std::size_t>(parent)]), world[b]) : world[b];
        out[b].at = {local[0][3], local[1][3], local[2][3]};
        out[b].turn = quat_of(local);
        if (child) {
            const float far = out[b].at[0] * out[b].at[0] + out[b].at[1] * out[b].at[1] + out[b].at[2] * out[b].at[2];
            MorphBone& p = out[static_cast<std::size_t>(parent)];
            p.length = std::max(p.length, far);
        }
    }
    for (MorphBone& b : out) {
        b.length = b.length > 0.0f ? std::sqrt(b.length) : 0.0f;
    }
    return out;
}
// (client.dll 0x10090950.)
std::vector<formats::MdlMatrix> morph_world(const std::vector<formats::MdlBone>& bones,
                                            const std::vector<MorphBone>& own, const std::vector<MorphBone>& other,
                                            float weight) {
    std::vector<formats::MdlMatrix> world(bones.size());
    for (std::size_t b = 0; b < bones.size(); ++b) {
        std::array<float, 3> at = own[b].at;
        Quat turn = own[b].turn;
        if (own[b].match >= 0) {
            const MorphBone& o = other[static_cast<std::size_t>(own[b].match)];
            for (std::size_t i = 0; i < 3; ++i) {
                at[i] += (o.at[i] - at[i]) * weight;
            }
            turn = quat_slerp(own[b].turn, o.turn, weight);
        }
        const std::int32_t parent = bones[b].parent;
        const formats::MdlMatrix local = matrix_of(turn, at);
        world[b] = parent >= 0 && static_cast<std::size_t>(parent) < b
                       ? concat(world[static_cast<std::size_t>(parent)], local)
                       : local;
    }
    // Scaled after all are placed: a bone's scale is of its own axes.
    for (std::size_t b = 0; b < bones.size(); ++b) {
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                world[b][static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] *= own[b].scale;
            }
        }
    }
    return world;
}

// One bone of SlerpBones: `in`, of sequence `seq`, over `out` at s2.
void overlay_bone(MdlBonePose& out, const MdlBonePose& in, const MdlSequence& seq, float s2) {
    if (!(s2 > 0.0f)) {
        return;
    }
    s2 = std::min(s2, 1.0f);
    if (seq.flags & formats::sequence_flags::Delta) {
        out.rotation = (seq.flags & formats::sequence_flags::Post)
                           ? quat_normalize(quat_mult(out.rotation, quat_scale(in.rotation, s2)))
                           : quat_normalize(quat_mult(quat_scale(in.rotation, s2), out.rotation));
        for (std::size_t k = 0; k < 3; ++k) {
            out.position[k] = out.position[k] + in.position[k] * s2;
        }
    } else {
        const float s1 = 1.0f - s2;
        out.rotation = quat_slerp(in.rotation, out.rotation, s1);
        for (std::size_t k = 0; k < 3; ++k) {
            out.position[k] = in.position[k] * s2 + out.position[k] * s1;
        }
    }
}

// SlerpBones (client.dll 0x10088e10): `layer` (a pose of sequence `seq`)
// over `pose` at weight `s`, each bone by its weight in the sequence's first
// animation. A delta sequence adds its rotation (after the pose beneath
// with STUDIO_POST, QuaternionMA; else before, QuaternionSM) and position;
// another slerps toward its own.
void slerp_bones(const MdlFile& file, const MdlSequence& seq, std::vector<MdlBonePose>& pose,
                 const std::vector<MdlBonePose>& layer, float s) {
    if (s <= 0.0f) {
        return;
    }
    s = std::min(s, 1.0f);
    for (std::size_t b = 0; b < pose.size() && b < layer.size(); ++b) {
        overlay_bone(pose[b], layer[b], seq, seq.animation < 0 ? 0.0f : s * file.bone_weight(static_cast<std::size_t>(seq.animation), b));
    }
}

std::vector<MdlBonePose> sample_layered(const MdlFile& file, std::size_t sequence, float cycle,
                                        std::span<const float> params, int depth);

} // namespace

MdlBonePose on_own_bone(const MdlBonePose& pose, const formats::MdlBone& theirs, const formats::MdlBone& ours) {
    MdlBonePose out = pose;
    for (std::size_t k = 0; k < 3; ++k) {
        out.position[k] = ours.position[k] + (pose.position[k] - theirs.position[k]);
    }
    return out;
}

std::vector<MdlBonePose> sample_sequence(const MdlFile& file, std::size_t sequence, float cycle,
                                         std::span<const float> params) {
    return sample_layered(file, sequence, cycle, params, 0);
}

namespace {

std::vector<MdlBonePose> sample_layered(const MdlFile& file, std::size_t sequence, float cycle,
                                        std::span<const float> params, int depth) {
    const MdlSequence& seq = file.sequences.at(sequence);
    const BlendSample sample = blend_sample(file, seq, params);
    std::vector<MdlBonePose> out;
    float accumulated = 0;
    for (std::size_t k = 0; k < 4; ++k) {
        if (sample.animations[k] < 0 || sample.weights[k] <= 0) {
            continue;
        }
        const auto index = static_cast<std::size_t>(sample.animations[k]);
        const auto& anim = file.animations[index];
        std::vector<MdlBonePose> pose;
        if (anim.frame_count <= 1) {
            pose = file.sample_animation(index, 0);
        } else {
            const float frame = std::clamp(cycle, 0.0f, 1.0f) * static_cast<float>(anim.frame_count - 1);
            const auto f0 = std::min(static_cast<std::uint32_t>(frame), anim.frame_count - 2);
            const float t = frame - static_cast<float>(f0);
            pose = file.sample_animation(index, f0);
            const auto next = file.sample_animation(index, f0 + 1);
            for (std::size_t b = 0; b < pose.size(); ++b) {
                pose[b] = blend(pose[b], next[b], t);
            }
        }
        if (out.empty()) {
            out = std::move(pose);
        } else {
            // Running weighted average: blend toward the new pose by its share so far.
            const float share = sample.weights[k] / (accumulated + sample.weights[k]);
            for (std::size_t b = 0; b < out.size(); ++b) {
                out[b] = blend(out[b], pose[b], share);
            }
        }
        accumulated += sample.weights[k];
    }
    if (out.empty()) {
        out = formats::mdl_bind_pose(file.bones);
    }
    // Bloodlines' sequence layers (client.dll 0x10089c40, the pose of a
    // sequence): each sequence it names (an aim pose, a delta bob) posed at
    // the same cycle and pose parameters, with its own layers, laid over it
    // at full weight. A weapon's walk thus carries its aim layer and bob.
    if (depth < 4) {
        for (const std::int32_t l : seq.layers) {
            if (l < 0 || static_cast<std::size_t>(l) >= file.sequences.size() || static_cast<std::size_t>(l) == sequence) {
                continue;
            }
            const auto layer = sample_layered(file, static_cast<std::size_t>(l), cycle, params, depth + 1);
            slerp_bones(file, file.sequences[static_cast<std::size_t>(l)], out, layer, 1.0f);
        }
    }
    return out;
}

} // namespace

AnimationPlayer::AnimationPlayer(std::vector<formats::MdlBone> bones) : bones_(std::move(bones)) {}

void AnimationPlayer::play(std::shared_ptr<const MdlFile> file, std::size_t sequence, float time, float cycle_offset) {
    if (!file || sequence >= file->sequences.size()) {
        return;
    }
    const float fade = tracks_.empty() ? 0.0f : std::max(file->sequences[sequence].fade_in, 0.0f);
    const float duration = sequence_duration(*file, file->sequences[sequence], pose_values(*file));
    tracks_.push_back({std::move(file), sequence, time, cycle_offset, fade, time, 1.0f, duration});
}

void AnimationPlayer::retime(Track& t, float time) const {
    const float duration = sequence_duration(*t.file, t.file->sequences[t.sequence], pose_values(*t.file));
    if (duration == t.duration || duration <= 0) {
        return;
    }
    if (t.duration > 0) {
        t.cycle_offset += (time - t.cycle_start) * t.rate / t.duration;
        t.cycle_start = time;
    }
    t.duration = duration;
}

float AnimationPlayer::ground_speed() const {
    if (tracks_.empty()) {
        return 0.0f;
    }
    const Track& t = tracks_.back();
    return sequence_ground_speed(*t.file, t.file->sequences[t.sequence], pose_values(*t.file));
}

void AnimationPlayer::set_pose_parameter(std::string_view name, float value) {
    params_[lower(name)] = value;
}

void AnimationPlayer::set_rate(float time, float rate) {
    if (tracks_.empty()) {
        return;
    }
    Track& t = tracks_.back();
    retime(t, time);
    if (t.duration > 0) {
        t.cycle_offset += (time - t.cycle_start) * t.rate / t.duration;
    }
    t.cycle_start = time;
    t.rate = rate;
}

float AnimationPlayer::track_cycle(const Track& track, float time) const {
    const MdlSequence& seq = track.file->sequences[track.sequence];
    const float duration = track.duration > 0 ? track.duration : sequence_duration(*track.file, seq);
    if (duration <= 0) {
        return 0;
    }
    const float c = track.cycle_offset + (time - track.cycle_start) * track.rate / duration;
    if (seq.flags & formats::sequence_flags::Looping) {
        return c - std::floor(c);
    }
    return std::clamp(c, 0.0f, 1.0f);
}

float AnimationPlayer::cycle(float time) const {
    return tracks_.empty() ? 0.0f : track_cycle(tracks_.back(), time);
}

std::optional<AnimationPlayer::Current> AnimationPlayer::current() const {
    if (tracks_.empty()) {
        return std::nullopt;
    }
    const Track& t = tracks_.back();
    return Current{t.file.get(), t.sequence,
                   (t.file->sequences[t.sequence].flags & formats::sequence_flags::Looping) != 0, t.start};
}

void AnimationPlayer::rename_bones(const MdlFile* file, std::string from, std::string to) {
    renames_[file] = {std::move(from), std::move(to)};
    bone_maps_.erase(file);
}

const std::vector<int>& AnimationPlayer::bone_map(const MdlFile& file) {
    auto [it, inserted] = bone_maps_.try_emplace(&file);
    if (inserted && renames_.count(&file)) {
        const auto& [from, to] = renames_.at(&file);
        it->second.assign(bones_.size(), -1);
        for (std::size_t b = 0; b < bones_.size(); ++b) {
            const std::string& name = bones_[b].name;
            if (name.size() < to.size() || !formats::iequals(std::string_view(name).substr(0, to.size()), to)) {
                continue;
            }
            const std::string theirs = from + name.substr(to.size());
            for (std::size_t a = 0; a < file.bones.size(); ++a) {
                if (formats::iequals(file.bones[a].name, theirs)) {
                    it->second[b] = static_cast<int>(a);
                    break;
                }
            }
        }
    } else if (inserted) {
        it->second.assign(bones_.size(), -1);
        for (std::size_t b = 0; b < bones_.size(); ++b) {
            for (std::size_t a = 0; a < file.bones.size(); ++a) {
                if (formats::iequals(file.bones[a].name, bones_[b].name)) {
                    it->second[b] = static_cast<int>(a);
                    break;
                }
            }
        }
    }
    return it->second;
}

void AnimationPlayer::gesture(std::shared_ptr<const MdlFile> file, std::size_t sequence, float time, float duration) {
    if (!file || sequence >= file->sequences.size()) {
        return;
    }
    const MdlSequence& seq = file->sequences[sequence];
    const float length = duration > 0.0f ? duration : sequence_duration(*file, seq);
    if (length <= 0.0f) {
        return;
    }
    // Source's SetupLayer: blends of 0.2 of the cycle; none for a snapping sequence.
    const float blend = (seq.flags & formats::sequence_flags::Snap) != 0 ? 0.0f : 0.2f;
    gesture_ = Gesture{std::move(file), sequence, time, length, blend, std::nullopt, 0.0f};
}

void AnimationPlayer::end_gesture(float time, float seconds) {
    if (gesture_ && !gesture_->fade_start) {
        gesture_->fade_start = time;
        gesture_->fade = std::max(seconds, 0.0f);
    }
}

float AnimationPlayer::gesture_weight(float cycle, float blend) {
    float w = 1.0f;
    if (blend > 0.0f) {
        if (cycle < blend) {
            w = cycle / blend;
        } else if (cycle > 1.0f - blend) {
            w = (1.0f - cycle) / blend;
        }
    }
    w = std::clamp(w, 0.0f, 1.0f);
    return 3.0f * w * w - 2.0f * w * w * w;
}

std::vector<float> AnimationPlayer::pose_values(const MdlFile& file) const {
    std::vector<float> values(file.pose_parameters.size(), 0.0f);
    for (std::size_t p = 0; p < values.size(); ++p) {
        if (auto it = params_.find(lower(file.pose_parameters[p].name)); it != params_.end()) {
            values[p] = it->second;
        }
    }
    return values;
}

std::vector<MdlBonePose> AnimationPlayer::pose(float time) {
    // Drop tracks hidden under a fully faded-in later one.
    for (std::size_t i = tracks_.size(); i-- > 1;) {
        const Track& t = tracks_[i];
        if (t.fade_in <= 0 || time - t.start >= t.fade_in) {
            tracks_.erase(tracks_.begin(), tracks_.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    }
    std::vector<MdlBonePose> out = formats::mdl_bind_pose(bones_);
    bool first = true;
    for (Track& track : tracks_) {
        retime(track, time); // A move blend turned to another way: that way's pace.
        const MdlFile& file = *track.file;
        const auto sampled = sample_sequence(file, track.sequence, track_cycle(track, time), pose_values(file));
        const float weight = first || track.fade_in <= 0 ? 1.0f : std::clamp((time - track.start) / track.fade_in, 0.0f, 1.0f);
        const auto& map = bone_map(file);
        // A scene's own model (rename_bones) is posed from its header: its
        // positions stand as they are, the actor where the scene puts it.
        const bool scene = renames_.count(&file) != 0;
        for (std::size_t b = 0; b < bones_.size(); ++b) {
            if (map[b] >= 0) {
                const auto fb = static_cast<std::size_t>(map[b]);
                out[b] = blend(out[b], scene ? sampled[fb] : on_own_bone(sampled[fb], file.bones[fb], bones_[b]), weight);
            }
        }
        first = false;
    }
    if (gesture_) {
        const Gesture& g = *gesture_;
        const float cycle = (time - g.start) / g.duration;
        const float faded = g.fade_start ? (g.fade > 0.0f ? 1.0f - (time - *g.fade_start) / g.fade : 0.0f) : 1.0f;
        if (cycle >= 1.0f || faded <= 0.0f) {
            gesture_.reset(); // Source's autokill: done at its cycle's end.
        } else if (cycle >= 0.0f) {
            const float weight = gesture_weight(cycle, g.blend) * std::min(faded, 1.0f);
            const auto sampled = sample_sequence(*g.file, g.sequence, cycle, pose_values(*g.file));
            const auto& map = bone_map(*g.file);
            // As an overlay layer (Source's AccumulatePose through
            // SlerpBones): each bone by its weight in the gesture, a delta
            // gesture added.
            const MdlSequence& seq = g.file->sequences[g.sequence];
            for (std::size_t b = 0; b < bones_.size(); ++b) {
                if (map[b] >= 0) {
                    const auto fb = static_cast<std::size_t>(map[b]);
                    const float w = seq.animation < 0 ? 0.0f : g.file->bone_weight(static_cast<std::size_t>(seq.animation), fb);
                    // (A delta gesture's positions are added as they are.)
                    const bool delta = (seq.flags & formats::sequence_flags::Delta) != 0;
                    overlay_bone(out[b], delta || renames_.count(g.file.get()) ? sampled[fb] : on_own_bone(sampled[fb], g.file->bones[fb], bones_[b]), seq,
                                 weight * w);
                }
            }
        }
    }
    return out;
}

Throb make_throb(const std::vector<formats::MdlBone>& bones, std::uint32_t seed) {
    Throb t;
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> frequency(8.0f, 12.0f);
    const formats::MdlMatrix identity{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}};
    t.frequency.resize(bones.size());
    t.bulge.assign(bones.size(), identity);
    for (std::size_t b = 0; b < bones.size(); ++b) {
        t.frequency[b] = frequency(rng);
        // The last child's place in this bone's space.
        std::optional<std::array<float, 3>> d;
        for (std::size_t k = 0; k < bones.size(); ++k) {
            if (bones[k].parent == static_cast<std::int32_t>(b)) {
                d = bones[k].position;
            }
        }
        if (!d) {
            continue;
        }
        const float length = std::sqrt((*d)[0] * (*d)[0] + (*d)[1] * (*d)[1] + (*d)[2] * (*d)[2]);
        if (length < 2.0f) {
            continue;
        }
        // R diag(1, 1.5, 1.5) R^T with R's first axis along d: 1.5 I - 0.5 u u^T.
        const std::array<float, 3> u{(*d)[0] / length, (*d)[1] / length, (*d)[2] / length};
        formats::MdlMatrix m{};
        for (std::size_t r = 0; r < 3; ++r) {
            for (std::size_t c = 0; c < 3; ++c) {
                m[r][c] = (r == c ? 1.5f : 0.0f) - 0.5f * u[r] * u[c];
            }
        }
        t.bulge[b] = m;
    }
    return t;
}

void apply_throb(const Throb& throb, float seconds, std::vector<formats::MdlMatrix>& world) {
    for (std::size_t b = 0; b < world.size() && b < throb.bulge.size(); ++b) {
        const float s = std::max(std::sin(seconds * throb.frequency[b]), 0.0f);
        if (s <= 0.0f) {
            continue;
        }
        formats::MdlMatrix m{};
        for (std::size_t r = 0; r < 3; ++r) {
            for (std::size_t c = 0; c < 4; ++c) {
                const float i = (r == c) ? 1.0f : 0.0f;
                m[r][c] = i + (throb.bulge[b][r][c] - i) * s;
            }
        }
        world[b] = concat(world[b], m);
    }
}

SkeletonMorph morph_skeletons(const std::vector<formats::MdlBone>& from_bones,
                              const std::vector<formats::MdlMatrix>& from_world,
                              const std::vector<formats::MdlBone>& to_bones,
                              const std::vector<formats::MdlMatrix>& to_world, float t) {
    t = std::clamp(t, 0.0001f, 0.9999f);
    std::vector<MorphBone> from = morph_bones(from_bones, from_world);
    std::vector<MorphBone> to = morph_bones(to_bones, to_world);
    for (MorphBone& b : to) {
        b.scale = t; // One with no match grows from nothing.
    }
    for (std::size_t i = 0; i < from.size(); ++i) {
        int j = -1;
        for (std::size_t k = 0; k < to_bones.size(); ++k) {
            if (formats::iequals(from_bones[i].name, to_bones[k].name)) {
                j = static_cast<int>(k);
                break;
            }
        }
        if (j < 0) {
            from[i].scale = 1.0f - t; // And one with none here shrinks to it.
            continue;
        }
        MorphBone& o = to[static_cast<std::size_t>(j)];
        from[i].match = j;
        o.match = static_cast<int>(i);
        if (from[i].length > 0.0f && o.length > 0.0f) {
            from[i].scale = (o.length / from[i].length - 1.0f) * t + 1.0f;
            o.scale = (from[i].length / o.length - 1.0f) * (1.0f - t) + 1.0f;
        } else {
            from[i].scale = 1.0f;
            o.scale = 1.0f;
        }
    }
    SkeletonMorph out;
    out.from = morph_world(from_bones, from, to, t);
    out.to = morph_world(to_bones, to, from, 1.0f - t);
    return out;
}

} // namespace openbl::anim
