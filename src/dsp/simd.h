// SPDX-License-Identifier: MIT
//
// Four floats at a time: NEON where there is one (the SP-16, Apple silicon), plain loops elsewhere. Every operation is a
// separate multiply or add in both versions, so both give the same bits for ordinary numbers. REENCODE_SCALAR asks for the
// plain loops everywhere, which is how the tests compare the two.
#pragma once

#include <cstdint>
#include <cstring>

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && ! defined(REENCODE_SCALAR)
#include <arm_neon.h>
#define REENCODE_NEON 1
#else
#define REENCODE_NEON 0
#endif

#define REENCODE_NOINLINE __attribute__((noinline))
#define REENCODE_INLINE inline __attribute__((always_inline))

namespace reencode
{

#if REENCODE_NEON
struct F4
{
    float32x4_t v;
};
REENCODE_INLINE F4 load(const float* p) { return {vld1q_f32(p)}; }
REENCODE_INLINE void store(float* p, F4 a) { vst1q_f32(p, a.v); }
REENCODE_INLINE F4 splat(float x) { return {vdupq_n_f32(x)}; }
REENCODE_INLINE F4 operator+(F4 a, F4 b) { return {vaddq_f32(a.v, b.v)}; }
REENCODE_INLINE F4 operator-(F4 a, F4 b) { return {vsubq_f32(a.v, b.v)}; }
REENCODE_INLINE F4 operator*(F4 a, F4 b) { return {vmulq_f32(a.v, b.v)}; }
REENCODE_INLINE F4 vmin(F4 a, F4 b) { return {vminq_f32(a.v, b.v)}; }
REENCODE_INLINE F4 vmax(F4 a, F4 b) { return {vmaxq_f32(a.v, b.v)}; }
REENCODE_INLINE F4 vabs(F4 a) { return {vabsq_f32(a.v)}; }
// The upper half of a, then the lower half of b.
REENCODE_INLINE F4 across(F4 a, F4 b) { return {vextq_f32(a.v, b.v, 2)}; }
// a stereo pair twice
REENCODE_INLINE F4 twice(const float* p)
{
    const float32x2_t d = vld1_f32(p);
    return {vcombine_f32(d, d)};
}
// Half the sum of the two halves, as a pair.
REENCODE_INLINE void storeHalfSum(float* p, F4 a) { vst1_f32(p, vmul_n_f32(vadd_f32(vget_low_f32(a.v), vget_high_f32(a.v)), 0.5f)); }
using Pair = float32x2_t; // left and right
REENCODE_INLINE Pair pairOf(const float* p) { return vld1_f32(p); }
REENCODE_INLINE void keep(float* p, Pair a) { vst1_f32(p, a); }
REENCODE_INLINE Pair plus(Pair a, Pair b) { return vadd_f32(a, b); }
REENCODE_INLINE Pair minus(Pair a, Pair b) { return vsub_f32(a, b); }
REENCODE_INLINE Pair times(Pair a, float b) { return vmul_n_f32(a, b); }
#else
struct F4
{
    float v[4];
};
REENCODE_INLINE F4 load(const float* p)
{
    F4 a;
    std::memcpy(a.v, p, sizeof a.v);
    return a;
}
REENCODE_INLINE void store(float* p, F4 a) { std::memcpy(p, a.v, sizeof a.v); }
REENCODE_INLINE F4 splat(float x) { return {{x, x, x, x}}; }
#define REENCODE_LANES(expr)                                                                                            \
    F4 r;                                                                                                              \
    for (int i = 0; i < 4; ++i)                                                                                        \
        r.v[i] = expr;                                                                                                 \
    return r;
REENCODE_INLINE F4 operator+(F4 a, F4 b) { REENCODE_LANES(a.v[i] + b.v[i]) }
REENCODE_INLINE F4 operator-(F4 a, F4 b) { REENCODE_LANES(a.v[i] - b.v[i]) }
REENCODE_INLINE F4 operator*(F4 a, F4 b) { REENCODE_LANES(a.v[i] * b.v[i]) }
REENCODE_INLINE F4 vmin(F4 a, F4 b) { REENCODE_LANES(a.v[i] < b.v[i] ? a.v[i] : b.v[i]) }
REENCODE_INLINE F4 vmax(F4 a, F4 b) { REENCODE_LANES(a.v[i] > b.v[i] ? a.v[i] : b.v[i]) }
REENCODE_INLINE F4 vabs(F4 a) { REENCODE_LANES(a.v[i] < 0 ? -a.v[i] : a.v[i]) }
#undef REENCODE_LANES
REENCODE_INLINE F4 across(F4 a, F4 b) { return {{a.v[2], a.v[3], b.v[0], b.v[1]}}; }
REENCODE_INLINE F4 twice(const float* p) { return {{p[0], p[1], p[0], p[1]}}; }
REENCODE_INLINE void storeHalfSum(float* p, F4 a)
{
    p[0] = (a.v[0] + a.v[2]) * 0.5f;
    p[1] = (a.v[1] + a.v[3]) * 0.5f;
}
struct Pair
{
    float l, r;
};
REENCODE_INLINE Pair pairOf(const float* p) { return {p[0], p[1]}; }
REENCODE_INLINE void keep(float* p, Pair a)
{
    p[0] = a.l;
    p[1] = a.r;
}
REENCODE_INLINE Pair plus(Pair a, Pair b) { return {a.l + b.l, a.r + b.r}; }
REENCODE_INLINE Pair minus(Pair a, Pair b) { return {a.l - b.l, a.r - b.r}; }
REENCODE_INLINE Pair times(Pair a, float b) { return {a.l * b, a.r * b}; }
#endif

// ---- Small functions without the C library, which is slow on the SP-16 ------------------------------------------

inline float absOf(float x) { return x < 0.0f ? -x : x; }
inline float least(float a, float b) { return a < b ? a : b; }
inline float most(float a, float b) { return a > b ? a : b; }
inline float within(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

// Whether all of them are numbers that sound can have: finite, and below 2^20, which is 120 dB over full scale. After the
// input gain, the powers in the clippers still fit in a float.
inline bool sensible(const float* p, int n)
{
    uint32_t largest = 0;
    int i = 0;
#if REENCODE_NEON
    uint32x4_t m = vdupq_n_u32(0);
    for (; i + 4 <= n; i += 4)
        m = vmaxq_u32(m, vbicq_u32(vreinterpretq_u32_f32(vld1q_f32(p + i)), vdupq_n_u32(0x80000000u)));
    uint32x2_t two = vpmax_u32(vget_low_u32(m), vget_high_u32(m));
    two = vpmax_u32(two, two);
    largest = vget_lane_u32(two, 0);
#endif
    for (; i < n; ++i)
    {
        uint32_t bits;
        std::memcpy(&bits, p + i, sizeof bits);
        bits &= 0x7fffffffu;
        largest = bits > largest ? bits : largest;
    }
    return largest < 0x49800000u;
}

// 2 to the power of x, right to about one part in a million, for -120 < x < 120.
inline float powerOfTwo(float x)
{
    int whole = static_cast<int>(x);
    whole -= static_cast<float>(whole) > x;
    const float f = x - static_cast<float>(whole);
    const float m =
        1.0f + f * (0.693147182f + f * (0.240226462f + f * (0.0555032729f + f * (0.00967884064f + f * (0.00124394894f + f * 0.000200279f)))));
    int32_t bits;
    std::memcpy(&bits, &m, sizeof bits);
    bits += whole * (1 << 23);
    float r;
    std::memcpy(&r, &bits, sizeof r);
    return r;
}

// tan(x) for 0 <= x <= 1.5
inline float tangent(float x)
{
    const float s = x * x;
    return x * (945.0f - s * (105.0f - s)) / (945.0f - s * (420.0f - 15.0f * s));
}

} // namespace reencode
