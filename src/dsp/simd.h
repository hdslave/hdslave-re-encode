// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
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
#define REENCODE_LAMBDA __attribute__((always_inline))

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
// a + b * c and a - b * c, each rounded twice: the SP-16's processor does that in one go.
REENCODE_INLINE F4 plusTimes(F4 a, F4 b, F4 c) { return {vmlaq_f32(a.v, b.v, c.v)}; }
REENCODE_INLINE F4 minusTimes(F4 a, F4 b, F4 c) { return {vmlsq_f32(a.v, b.v, c.v)}; }
// The upper half of a, then the lower half of b.
REENCODE_INLINE F4 across(F4 a, F4 b) { return {vextq_f32(a.v, b.v, 2)}; }

using Pair = float32x2_t; // left and right
REENCODE_INLINE Pair pairOf(const float* p) { return vld1_f32(p); }
REENCODE_INLINE Pair pairOf(const float* l, const float* r) { return vld1_lane_f32(r, vld1_dup_f32(l), 1); }
REENCODE_INLINE Pair both(float x) { return vdup_n_f32(x); }
REENCODE_INLINE void keep(float* p, Pair a) { vst1_f32(p, a); }
REENCODE_INLINE void keep(float* l, float* r, Pair a)
{
    vst1_lane_f32(l, a, 0);
    vst1_lane_f32(r, a, 1);
}
REENCODE_INLINE Pair plus(Pair a, Pair b) { return vadd_f32(a, b); }
REENCODE_INLINE Pair minus(Pair a, Pair b) { return vsub_f32(a, b); }
REENCODE_INLINE Pair times(Pair a, float b) { return vmul_n_f32(a, b); }
REENCODE_INLINE Pair times(Pair a, Pair b) { return vmul_f32(a, b); }
REENCODE_INLINE Pair plusTimes(Pair a, Pair b, float c) { return vmla_n_f32(a, b, c); }
REENCODE_INLINE Pair plusTimes(Pair a, Pair b, Pair c) { return vmla_f32(a, b, c); }
REENCODE_INLINE Pair minusTimes(Pair a, Pair b, float c) { return vmls_n_f32(a, b, c); }
REENCODE_INLINE Pair least(Pair a, Pair b) { return vmin_f32(a, b); }
REENCODE_INLINE Pair most(Pair a, Pair b) { return vmax_f32(a, b); }
REENCODE_INLINE Pair absOf(Pair a) { return vabs_f32(a); }
REENCODE_INLINE Pair crossed(Pair a) { return vrev64_f32(a); }
REENCODE_INLINE float mostOf(Pair a) { return vget_lane_f32(vpmax_f32(a, a), 0); }
REENCODE_INLINE F4 four(Pair a, Pair b) { return {vcombine_f32(a, b)}; }
REENCODE_INLINE Pair low(F4 a) { return vget_low_f32(a.v); }
REENCODE_INLINE Pair high(F4 a) { return vget_high_f32(a.v); }

// The nearest whole number, for -32768 < a < 32768
REENCODE_INLINE Pair nearest(Pair a) { return vcvt_f32_s32(vsub_s32(vcvt_s32_f32(vadd_f32(a, vdup_n_f32(32768.5f))), vdup_n_s32(32768))); }

struct U4 // whole numbers without a sign, for places and for parts of a turn
{
    uint32x4_t v;
};
REENCODE_INLINE U4 four(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    return {vcombine_u32(vset_lane_u32(b, vdup_n_u32(a), 1), vset_lane_u32(d, vdup_n_u32(c), 1))};
}
REENCODE_INLINE U4 fourOf(uint32_t x) { return {vdupq_n_u32(x)}; }
REENCODE_INLINE U4 operator+(U4 a, U4 b) { return {vaddq_u32(a.v, b.v)}; }
REENCODE_INLINE U4 operator-(U4 a, U4 b) { return {vsubq_u32(a.v, b.v)}; }
REENCODE_INLINE U4 operator&(U4 a, U4 b) { return {vandq_u32(a.v, b.v)}; }
// As a number with a sign, times 2^-31 or 2^-32.
REENCODE_INLINE F4 part31(U4 a) { return {vcvtq_n_f32_s32(vreinterpretq_s32_u32(a.v), 31)}; }
REENCODE_INLINE F4 part32(U4 a) { return {vcvtq_n_f32_s32(vreinterpretq_s32_u32(a.v), 32)}; }
// The upper 24 bits, times 2^-24.
REENCODE_INLINE F4 upper24(U4 a) { return {vcvtq_n_f32_u32(vshrq_n_u32(a.v, 8), 24)}; }
REENCODE_INLINE U4 whole(F4 a) { return {vcvtq_u32_f32(a.v)}; }                                      // towards zero
REENCODE_INLINE U4 wholeSigned(F4 a) { return {vreinterpretq_u32_s32(vcvtq_s32_f32(a.v))}; }         // towards zero
REENCODE_INLINE U4 timesFour(U4 a) { return {vshlq_n_u32(a.v, 2)}; }
// 1 with the sign of a
REENCODE_INLINE F4 signOne(U4 a) { return {vreinterpretq_f32_u32(vorrq_u32(vandq_u32(a.v, vdupq_n_u32(0x80000000u)), vdupq_n_u32(0x3f800000u)))}; }
REENCODE_INLINE U4 lowTwice(U4 a) { return {vcombine_u32(vget_low_u32(a.v), vget_low_u32(a.v))}; }
REENCODE_INLINE U4 highTwice(U4 a) { return {vcombine_u32(vget_high_u32(a.v), vget_high_u32(a.v))}; }
REENCODE_INLINE void put(uint32_t* p, U4 a) { vst1q_u32(p, a.v); }
REENCODE_INLINE U4 fourAt(const uint32_t* p) { return {vld1q_u32(p)}; }
REENCODE_INLINE U4 operator*(U4 a, U4 b) { return {vmulq_u32(a.v, b.v)}; }
REENCODE_INLINE U4 operator|(U4 a, U4 b) { return {vorrq_u32(a.v, b.v)}; }
REENCODE_INLINE U4 operator^(U4 a, U4 b) { return {veorq_u32(a.v, b.v)}; }
// By the lowest five bits of b.
REENCODE_INLINE U4 operator<<(U4 a, U4 b) { return {vshlq_u32(a.v, vreinterpretq_s32_u32(vandq_u32(b.v, vdupq_n_u32(31))))}; }
REENCODE_INLINE U4 operator>>(U4 a, U4 b) { return {vshlq_u32(a.v, vsubq_s32(vdupq_n_s32(0), vreinterpretq_s32_u32(vandq_u32(b.v, vdupq_n_u32(31)))))}; }
// 1 where a < b as numbers with a sign, 0 elsewhere.
REENCODE_INLINE U4 less(U4 a, U4 b) { return {vshrq_n_u32(vcltq_s32(vreinterpretq_s32_u32(a.v), vreinterpretq_s32_u32(b.v)), 31)}; }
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
#define REENCODE_LANES(type, expr)                                                                                      \
    type r;                                                                                                            \
    for (int i = 0; i < 4; ++i)                                                                                        \
        r.v[i] = expr;                                                                                                 \
    return r;
REENCODE_INLINE F4 operator+(F4 a, F4 b) { REENCODE_LANES(F4, a.v[i] + b.v[i]) }
REENCODE_INLINE F4 operator-(F4 a, F4 b) { REENCODE_LANES(F4, a.v[i] - b.v[i]) }
REENCODE_INLINE F4 operator*(F4 a, F4 b) { REENCODE_LANES(F4, a.v[i] * b.v[i]) }
REENCODE_INLINE F4 vmin(F4 a, F4 b) { REENCODE_LANES(F4, a.v[i] < b.v[i] ? a.v[i] : b.v[i]) }
REENCODE_INLINE F4 vmax(F4 a, F4 b) { REENCODE_LANES(F4, a.v[i] > b.v[i] ? a.v[i] : b.v[i]) }
REENCODE_INLINE F4 vabs(F4 a) { REENCODE_LANES(F4, a.v[i] < 0 ? -a.v[i] : a.v[i]) }
REENCODE_INLINE F4 plusTimes(F4 a, F4 b, F4 c) { return a + b * c; }
REENCODE_INLINE F4 minusTimes(F4 a, F4 b, F4 c) { return a - b * c; }
REENCODE_INLINE F4 across(F4 a, F4 b) { return {{a.v[2], a.v[3], b.v[0], b.v[1]}}; }

struct Pair
{
    float l, r;
};
REENCODE_INLINE Pair pairOf(const float* p) { return {p[0], p[1]}; }
REENCODE_INLINE Pair pairOf(const float* l, const float* r) { return {*l, *r}; }
REENCODE_INLINE Pair both(float x) { return {x, x}; }
REENCODE_INLINE void keep(float* l, float* r, Pair a)
{
    *l = a.l;
    *r = a.r;
}
REENCODE_INLINE void keep(float* p, Pair a) { keep(p, p + 1, a); }
REENCODE_INLINE Pair plus(Pair a, Pair b) { return {a.l + b.l, a.r + b.r}; }
REENCODE_INLINE Pair minus(Pair a, Pair b) { return {a.l - b.l, a.r - b.r}; }
REENCODE_INLINE Pair times(Pair a, float b) { return {a.l * b, a.r * b}; }
REENCODE_INLINE Pair times(Pair a, Pair b) { return {a.l * b.l, a.r * b.r}; }
REENCODE_INLINE Pair plusTimes(Pair a, Pair b, float c) { return plus(a, times(b, c)); }
REENCODE_INLINE Pair plusTimes(Pair a, Pair b, Pair c) { return plus(a, times(b, c)); }
REENCODE_INLINE Pair minusTimes(Pair a, Pair b, float c) { return minus(a, times(b, c)); }
REENCODE_INLINE Pair least(Pair a, Pair b) { return {a.l < b.l ? a.l : b.l, a.r < b.r ? a.r : b.r}; }
REENCODE_INLINE Pair most(Pair a, Pair b) { return {a.l > b.l ? a.l : b.l, a.r > b.r ? a.r : b.r}; }
REENCODE_INLINE Pair absOf(Pair a) { return {a.l < 0 ? -a.l : a.l, a.r < 0 ? -a.r : a.r}; }
REENCODE_INLINE Pair crossed(Pair a) { return {a.r, a.l}; }
REENCODE_INLINE float mostOf(Pair a) { return a.l > a.r ? a.l : a.r; }
REENCODE_INLINE F4 four(Pair a, Pair b) { return {{a.l, a.r, b.l, b.r}}; }
REENCODE_INLINE Pair nearest(Pair a)
{
    const auto whole = [](float v) { return static_cast<float>(static_cast<int32_t>(v + 32768.5f) - 32768); };
    return {whole(a.l), whole(a.r)};
}
REENCODE_INLINE Pair low(F4 a) { return {a.v[0], a.v[1]}; }
REENCODE_INLINE Pair high(F4 a) { return {a.v[2], a.v[3]}; }

struct U4
{
    uint32_t v[4];
};
REENCODE_INLINE U4 four(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return {{a, b, c, d}}; }
REENCODE_INLINE U4 fourOf(uint32_t x) { return {{x, x, x, x}}; }
REENCODE_INLINE U4 operator+(U4 a, U4 b) { REENCODE_LANES(U4, a.v[i] + b.v[i]) }
REENCODE_INLINE U4 operator-(U4 a, U4 b) { REENCODE_LANES(U4, a.v[i] - b.v[i]) }
REENCODE_INLINE U4 operator&(U4 a, U4 b) { REENCODE_LANES(U4, a.v[i] & b.v[i]) }
REENCODE_INLINE F4 part31(U4 a) { REENCODE_LANES(F4, static_cast<float>(static_cast<int32_t>(a.v[i])) * (1.0f / 2147483648.0f)) }
REENCODE_INLINE F4 part32(U4 a) { REENCODE_LANES(F4, static_cast<float>(static_cast<int32_t>(a.v[i])) * (1.0f / 4294967296.0f)) }
REENCODE_INLINE F4 upper24(U4 a) { REENCODE_LANES(F4, static_cast<float>(a.v[i] >> 8) * (1.0f / 16777216.0f)) }
REENCODE_INLINE U4 whole(F4 a) { REENCODE_LANES(U4, static_cast<uint32_t>(a.v[i])) }
REENCODE_INLINE U4 wholeSigned(F4 a) { REENCODE_LANES(U4, static_cast<uint32_t>(static_cast<int32_t>(a.v[i]))) }
REENCODE_INLINE U4 timesFour(U4 a) { REENCODE_LANES(U4, a.v[i] * 4u) }
REENCODE_INLINE F4 signOne(U4 a) { REENCODE_LANES(F4, a.v[i] >> 31 ? -1.0f : 1.0f) }
REENCODE_INLINE U4 lowTwice(U4 a) { return {{a.v[0], a.v[1], a.v[0], a.v[1]}}; }
REENCODE_INLINE U4 highTwice(U4 a) { return {{a.v[2], a.v[3], a.v[2], a.v[3]}}; }
REENCODE_INLINE void put(uint32_t* p, U4 a) { std::memcpy(p, a.v, sizeof a.v); }
REENCODE_INLINE U4 fourAt(const uint32_t* p) { return {{p[0], p[1], p[2], p[3]}}; }
REENCODE_INLINE U4 operator*(U4 a, U4 b) { REENCODE_LANES(U4, a.v[i] * b.v[i]) }
REENCODE_INLINE U4 operator|(U4 a, U4 b) { REENCODE_LANES(U4, a.v[i] | b.v[i]) }
REENCODE_INLINE U4 operator^(U4 a, U4 b) { REENCODE_LANES(U4, a.v[i] ^ b.v[i]) }
REENCODE_INLINE U4 operator<<(U4 a, U4 b) { REENCODE_LANES(U4, a.v[i] << (b.v[i] & 31)) }
REENCODE_INLINE U4 operator>>(U4 a, U4 b) { REENCODE_LANES(U4, a.v[i] >> (b.v[i] & 31)) }
REENCODE_INLINE U4 less(U4 a, U4 b) { REENCODE_LANES(U4, static_cast<int32_t>(a.v[i]) < static_cast<int32_t>(b.v[i]) ? 1u : 0u) }
#undef REENCODE_LANES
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
