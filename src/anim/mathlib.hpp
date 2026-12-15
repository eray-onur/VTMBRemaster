#pragma once

// Source's mathlib as client.dll has it: quaternions and 3x4 transforms,
// shared by the animation code (animation.cpp, bone_chains.cpp).

#include "openbl/formats/mdl.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace openbl::anim::mathlib {

using Quat = std::array<float, 4>; // x, y, z, w.

// Source's mathlib, as client.dll has it.
// QuaternionAlign: q, or -q, whichever is nearer p.
inline Quat quat_align(const Quat& p, const Quat& q) {
    float a = 0, b = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        a += (p[i] - q[i]) * (p[i] - q[i]);
        b += (p[i] + q[i]) * (p[i] + q[i]);
    }
    return a > b ? Quat{-q[0], -q[1], -q[2], -q[3]} : q;
}
// QuaternionMult (0x1010a450).
inline Quat quat_mult(const Quat& p, const Quat& q) {
    const Quat r = quat_align(p, q);
    return {p[0] * r[3] + p[1] * r[2] - p[2] * r[1] + p[3] * r[0], -p[0] * r[2] + p[1] * r[3] + p[2] * r[0] + p[3] * r[1],
            p[0] * r[1] - p[1] * r[0] + p[2] * r[3] + p[3] * r[2], -p[0] * r[0] - p[1] * r[1] - p[2] * r[2] + p[3] * r[3]};
}
// QuaternionNormalize (0x1010a2b0).
inline Quat quat_normalize(Quat q) {
    const float r = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (r != 0.0f) {
        for (float& c : q) {
            c /= r;
        }
    }
    return q;
}
// QuaternionScale (0x1010a320): the rotation scaled by t, its sign kept.
inline Quat quat_scale(const Quat& p, float t) {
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
inline Quat quat_slerp(const Quat& p, const Quat& qin, float t) {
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
inline formats::MdlMatrix concat(const formats::MdlMatrix& a, const formats::MdlMatrix& b) {
    formats::MdlMatrix out{};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c) {
            out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + (c == 3 ? a[r][3] : 0.0f);
        }
    }
    return out;
}
// The inverse of a rotation and translation.
inline formats::MdlMatrix invert(const formats::MdlMatrix& m) {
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
inline Quat quat_of(const formats::MdlMatrix& m) {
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
inline formats::MdlMatrix matrix_of(const Quat& q, const std::array<float, 3>& at) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    return {{{1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y), at[0]},
             {2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x), at[1]},
             {2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y), at[2]}}};
}

} // namespace openbl::anim::mathlib
