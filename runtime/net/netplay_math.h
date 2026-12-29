#pragma once
// Rotation blending for netplay puppets: quaternion slerp instead of per-element lerp,
// which shrinks or collapses matrices between rotations that are far apart (an instant
// 180° turn passes through a zero matrix; a fast-spinning ball looks squashed).
#include <algorithm>
#include <cmath>

namespace netmath {

struct Quat { float w = 1, x = 0, y = 0, z = 0; };

// 3×3 rotation, m[r * stride + c] (stride 3 for a bare 3×3, 4 for a 3×4 with translation).
inline Quat QuatFromRot(const float* m, int stride)
{
    auto at = [&](int r, int c) { return m[r * stride + c]; };
    Quat q;
    const float tr = at(0, 0) + at(1, 1) + at(2, 2);
    if (tr > 0)
    {
        const float s = std::sqrt(tr + 1.0f) * 2.0f;
        q.w = 0.25f * s;
        q.x = (at(2, 1) - at(1, 2)) / s;
        q.y = (at(0, 2) - at(2, 0)) / s;
        q.z = (at(1, 0) - at(0, 1)) / s;
    }
    else if (at(0, 0) > at(1, 1) && at(0, 0) > at(2, 2))
    {
        const float s = std::sqrt(1.0f + at(0, 0) - at(1, 1) - at(2, 2)) * 2.0f;
        q.w = (at(2, 1) - at(1, 2)) / s;
        q.x = 0.25f * s;
        q.y = (at(0, 1) + at(1, 0)) / s;
        q.z = (at(0, 2) + at(2, 0)) / s;
    }
    else if (at(1, 1) > at(2, 2))
    {
        const float s = std::sqrt(1.0f + at(1, 1) - at(0, 0) - at(2, 2)) * 2.0f;
        q.w = (at(0, 2) - at(2, 0)) / s;
        q.x = (at(0, 1) + at(1, 0)) / s;
        q.y = 0.25f * s;
        q.z = (at(1, 2) + at(2, 1)) / s;
    }
    else
    {
        const float s = std::sqrt(1.0f + at(2, 2) - at(0, 0) - at(1, 1)) * 2.0f;
        q.w = (at(1, 0) - at(0, 1)) / s;
        q.x = (at(0, 2) + at(2, 0)) / s;
        q.y = (at(1, 2) + at(2, 1)) / s;
        q.z = 0.25f * s;
    }
    const float l = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    if (l > 1e-8f) { q.w /= l; q.x /= l; q.y /= l; q.z /= l; }
    return q;
}

inline void RotFromQuat(const Quat& q, float* m, int stride)
{
    auto set = [&](int r, int c, float v) { m[r * stride + c] = v; };
    const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    set(0, 0, 1 - 2 * (yy + zz)); set(0, 1, 2 * (xy - wz));     set(0, 2, 2 * (xz + wy));
    set(1, 0, 2 * (xy + wz));     set(1, 1, 1 - 2 * (xx + zz)); set(1, 2, 2 * (yz - wx));
    set(2, 0, 2 * (xz - wy));     set(2, 1, 2 * (yz + wx));     set(2, 2, 1 - 2 * (xx + yy));
}

// Shortest-path spherical interpolation.
inline Quat Slerp(Quat a, Quat b, float t)
{
    float d = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
    if (d < 0) { b = { -b.w, -b.x, -b.y, -b.z }; d = -d; }
    float ka, kb;
    if (d > 0.9995f) { ka = 1 - t; kb = t; }   // nearly equal: lerp, normalised below
    else
    {
        const float th = std::acos(std::clamp(d, -1.0f, 1.0f)), s = std::sin(th);
        ka = std::sin((1 - t) * th) / s;
        kb = std::sin(t * th) / s;
    }
    Quat q{ ka * a.w + kb * b.w, ka * a.x + kb * b.x, ka * a.y + kb * b.y, ka * a.z + kb * b.z };
    const float l = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    if (l > 1e-8f) { q.w /= l; q.x /= l; q.y /= l; q.z /= l; }
    return q;
}

// Splits a 3×4 (rows, translation in column 3; columns of the 3×3 are scaled axes) into
// rotation and per-axis scale. False for a matrix that is not rotation × scale (a zero or
// mirrored axis, or shear), which then blends element by element.
inline bool Decompose(const float* m, float rot[9], float scale[3])
{
    for (int c = 0; c < 3; c++)
    {
        const float l = std::sqrt(m[c] * m[c] + m[4 + c] * m[4 + c] + m[8 + c] * m[8 + c]);
        if (!(l > 1e-6f)) return false;
        scale[c] = l;
        for (int r = 0; r < 3; r++) rot[r * 3 + c] = m[r * 4 + c] / l;
    }
    auto col = [&](int c, int r) { return rot[r * 3 + c]; };
    for (int a = 0; a < 3; a++)
        for (int b = a + 1; b < 3; b++)
            if (std::fabs(col(a, 0) * col(b, 0) + col(a, 1) * col(b, 1) + col(a, 2) * col(b, 2)) > 0.02f) return false;
    const float det = rot[0] * (rot[4] * rot[8] - rot[5] * rot[7]) - rot[1] * (rot[3] * rot[8] - rot[5] * rot[6]) +
                      rot[2] * (rot[3] * rot[7] - rot[4] * rot[6]);
    return det > 0;
}

// out = a blended towards b by t: rotation by slerp, scale and translation linearly.
inline void BlendM34(const float* a, const float* b, float t, float* out)
{
    float ra[9], rb[9], sa[3], sb[3];
    if (!Decompose(a, ra, sa) || !Decompose(b, rb, sb))
    {
        for (int k = 0; k < 12; k++) out[k] = a[k] + (b[k] - a[k]) * t;
        return;
    }
    float r[9];
    RotFromQuat(Slerp(QuatFromRot(ra, 3), QuatFromRot(rb, 3), t), r, 3);
    for (int c = 0; c < 3; c++)
    {
        const float s = sa[c] + (sb[c] - sa[c]) * t;
        for (int row = 0; row < 3; row++) out[row * 4 + c] = r[row * 3 + c] * s;
    }
    for (int row = 0; row < 3; row++) out[row * 4 + 3] = a[row * 4 + 3] + (b[row * 4 + 3] - a[row * 4 + 3]) * t;
}

// rot (row-major 3×3) turned towards target by t along the shortest arc.
inline void SlerpRot(float* rot, const float* target, float t)
{
    RotFromQuat(Slerp(QuatFromRot(rot, 3), QuatFromRot(target, 3), t), rot, 3);
}

} // namespace netmath
