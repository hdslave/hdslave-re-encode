// SPDX-License-Identifier: MIT
//
// The parts around the memory: half-band filters to twice the sample rate and back, the soft clipper that runs between
// them, the limiter and the filter. All of them work on one stereo frame at a time, because the feedback runs through them.
#pragma once

#include "simd.h"

namespace reencode
{

constexpr float kHalfBand[6] = {0.079109234f, 0.272639754f, 0.494550609f, 0.685638486f, 0.831631986f, 0.946356666f};

// A half-band filter from two chains of three all-pass sections, side by side for left and right. It keeps everything up to
// 20 kHz and leaves 68 dB less above 24.7 kHz (at 44.1 kHz), at the price of 1.3 frames.
struct HalfBand
{
    alignas(16) float s[16] = {};
    void reset() { *this = HalfBand(); }
    REENCODE_INLINE F4 run(F4 x)
    {
        alignas(16) static constexpr float c[12] = {kHalfBand[0], kHalfBand[0], kHalfBand[1], kHalfBand[1], kHalfBand[2], kHalfBand[2],
                                                    kHalfBand[3], kHalfBand[3], kHalfBand[4], kHalfBand[4], kHalfBand[5], kHalfBand[5]};
        const F4 x1 = load(s), a1 = load(s + 4), b1 = load(s + 8), c1 = load(s + 12);
        const F4 a = (x - a1) * load(c) + x1;
        const F4 b = (a - b1) * load(c + 4) + a1;
        const F4 d = (b - c1) * load(c + 8) + b1;
        store(s, x);
        store(s + 4, a);
        store(s + 8, b);
        store(s + 12, d);
        return d;
    }
    // One frame in, two out: left and right of the first, then of the second.
    REENCODE_INLINE F4 up(const float* frame) { return run(twice(frame)); }
    // Two frames in, one out.
    REENCODE_INLINE void down(F4 two, float* frame) { storeHalfSum(frame, run(across(two, two))); }
};

// What going up and down twice does to a sound: nothing to its level, but it turns the phase of the treble. The dry sound
// takes the same turn, so that the two add up.
struct SameTurn
{
    static constexpr int kSections = 12;
    alignas(16) float s[2 * (kSections + 1)] = {};
    void reset() { *this = SameTurn(); }
    REENCODE_INLINE void run(float* f)
    {
        Pair x = pairOf(f);
        for (int k = 0; k < kSections; ++k)
        {
            const Pair before = pairOf(s + 2 * k);
            keep(s + 2 * k, x);
            x = plus(times(minus(x, pairOf(s + 2 * k + 2)), kHalfBand[k % 6]), before);
        }
        keep(s + 2 * kSections, x);
        keep(f, x);
    }
};

// The curve x - 4/27 x^3, which reaches 1 at 1.5 and stays there. What comes out is its mean over the way from the last
// input to this one, worked out exactly. That keeps the harmonics of hard drive from folding back. The mean rounds off the
// treble like an average of two; Lift puts that back before the curve.
struct SoftClip
{
    alignas(16) float last[4] = {};
    void reset() { *this = SoftClip(); }
    REENCODE_INLINE F4 run(F4 now)
    {
        const F4 knee = splat(1.5f), low = splat(-1.5f);
        const F4 before = across(load(last), now);
        store(last, now);
        const F4 a = vmin(vmax(before, low), knee), b = vmin(vmax(now, low), knee);
        const F4 ea = before - a, eb = now - b; // what is beyond the curve's two ends
        const F4 mean = (a + b) * (splat(0.5f) - (a * a + b * b) * splat(1.0f / 27.0f));
        const F4 beyond = vabs(eb) - vabs(ea) - mean * (eb - ea);
        const F4 way = now - before, square = way * way + splat(1.0e-9f);
        return mean + beyond * way * reciprocal(square);
    }

  private:
    static REENCODE_INLINE F4 reciprocal(F4 x)
    {
#if REENCODE_NEON
        float32x4_t r = vrecpeq_f32(x.v);
        r = vmulq_f32(r, vrecpsq_f32(x.v, r));
        r = vmulq_f32(r, vrecpsq_f32(x.v, r));
        return {vmulq_f32(r, vrecpsq_f32(x.v, r))};
#else
        return {{1.0f / x.v[0], 1.0f / x.v[1], 1.0f / x.v[2], 1.0f / x.v[3]}};
#endif
    }
};

// Lifts the top of the treble by what SoftClip takes: 0.5 dB at 10 kHz, 1.9 dB at 18 kHz, right to 0.05 dB up to there.
struct Lift
{
    float x1[2] = {}, y1[2] = {};
    void reset() { *this = Lift(); }
    REENCODE_INLINE void run(float* f)
    {
        for (int i = 0; i < 2; ++i)
        {
            const float x = f[i], y = 1.1101695f * x + 0.19983051f * x1[i] - 0.31f * y1[i];
            x1[i] = x;
            y1[i] = y;
            f[i] = y;
        }
    }
};

// On the way back only. Close to half the sample rate a sound and its mirror image fall together, and with a clock that
// keeps step with the sample rate the two add up to more than went in: a click would go round for ever as a tone that
// nobody hears. This takes that end off: 0.1 dB at 10 kHz, 1.3 dB at 18 kHz, everything at half the rate.
struct Trim
{
    alignas(16) float x1[2] = {}, y1[2] = {};
    void reset() { *this = Trim(); }
    REENCODE_INLINE void run(float* f)
    {
        const Pair x = pairOf(f), y = minus(times(plus(x, pairOf(x1)), 0.85f), times(pairOf(y1), 0.7f));
        keep(x1, x);
        keep(y1, y);
        keep(f, y);
    }
};

// Nothing gets over the threshold, the same for both sides. The gain drops at once, waits, and then comes back.
struct Limiter
{
    static constexpr float kThreshold = 0.5f;
    float gain = 1.0f, back = 0.0f; // of the way back in each frame
    int wait = 0, hold = 0;
    void init(float rate)
    {
        back = 1.0f / (0.09f * rate);
        hold = static_cast<int>(0.012f * rate);
        reset();
    }
    void reset()
    {
        gain = 1.0f;
        wait = 0;
    }
    REENCODE_INLINE void run(float* f)
    {
        const float peak = most(absOf(f[0]), absOf(f[1]));
        if (peak * gain > kThreshold)
        {
            gain = kThreshold / peak;
            wait = hold;
        }
        else if (wait > 0)
            --wait;
        else
            gain += (1.0f - gain) * back;
        f[0] *= gain;
        f[1] *= gain;
    }
};

// Two poles without a peak: low-pass, high-pass, or nothing.
struct Filter
{
    float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f, m0 = 1.0f, m1 = 0.0f, m2 = 0.0f;
    float s1[2] = {}, s2[2] = {};
    void clear() { s1[0] = s1[1] = s2[0] = s2[1] = 0.0f; }
    void set(float hertz, bool high, float rate)
    {
        constexpr float k = 1.41421356f;
        const float g = tangent(3.14159265f * least(hertz / rate, 0.47f));
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
        m0 = high ? 1.0f : 0.0f;
        m1 = high ? -k : 0.0f;
        m2 = high ? -1.0f : 1.0f;
    }
    REENCODE_INLINE void run(float* f)
    {
        for (int i = 0; i < 2; ++i)
        {
            const float x = f[i], v3 = x - s2[i];
            const float v1 = a1 * s1[i] + a2 * v3, v2 = s2[i] + a2 * s1[i] + a3 * v3;
            s1[i] = 2.0f * v1 - s1[i];
            s2[i] = 2.0f * v2 - s2[i];
            f[i] = m0 * x + m1 * v1 + m2 * v2;
        }
    }
};

} // namespace reencode
