// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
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
        const F4 a = plusTimes(x1, x - a1, load(c));
        const F4 b = plusTimes(a1, a - b1, load(c + 4));
        const F4 d = plusTimes(b1, b - c1, load(c + 8));
        store(s, x);
        store(s + 4, a);
        store(s + 8, b);
        store(s + 12, d);
        return d;
    }
    // One frame in, two out: left and right of the first, then of the second.
    REENCODE_INLINE F4 up(Pair frame) { return run(four(frame, frame)); }
    // Two frames in, one out.
    REENCODE_INLINE Pair down(F4 two)
    {
        const F4 out = run(across(two, two));
        return times(plus(low(out), high(out)), 0.5f);
    }
};

// What going up and down twice does to a sound: nothing to its level, but it turns the phase of the treble. The dry sound
// takes the same turn, so that the two add up.
struct SameTurn
{
    static constexpr int kSections = 12;
    alignas(16) float s[2 * (kSections + 1)] = {};
    void reset() { *this = SameTurn(); }
    template <int k> REENCODE_INLINE void section(Pair& x, Pair& before)
    {
        const Pair next = pairOf(s + 2 * k + 2);
        x = plusTimes(before, minus(x, next), kHalfBand[k % 6]);
        keep(s + 2 * k + 2, x);
        before = next;
    }
    REENCODE_INLINE Pair run(Pair x)
    {
        Pair before = pairOf(s);
        keep(s, x);
        section<0>(x, before);
        section<1>(x, before);
        section<2>(x, before);
        section<3>(x, before);
        section<4>(x, before);
        section<5>(x, before);
        section<6>(x, before);
        section<7>(x, before);
        section<8>(x, before);
        section<9>(x, before);
        section<10>(x, before);
        section<11>(x, before);
        return x;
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
        const F4 mean = (a + b) * minusTimes(splat(0.5f), plusTimes(a * a, b, b), splat(1.0f / 27.0f));
        const F4 beyond = minusTimes(vabs(eb) - vabs(ea), mean, eb - ea);
        const F4 way = now - before, square = plusTimes(splat(1.0e-9f), way, way);
        return plusTimes(mean, beyond * way, reciprocal(square));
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
    alignas(16) float x1[2] = {}, y1[2] = {};
    void reset() { *this = Lift(); }
    REENCODE_INLINE Pair run(Pair x)
    {
        const Pair y = minusTimes(plusTimes(times(x, 1.1101695f), pairOf(x1), 0.19983051f), pairOf(y1), 0.31f);
        keep(x1, x);
        keep(y1, y);
        return y;
    }
};

// On the way back only. Close to half the sample rate a sound and its mirror image fall together, and with a clock that
// keeps step with the sample rate the two add up to more than went in: a click would go round for ever as a tone that
// nobody hears. This takes that end off: 0.1 dB at 10 kHz, 1.3 dB at 18 kHz, everything at half the rate.
struct Trim
{
    alignas(16) float x1[2] = {}, y1[2] = {};
    void reset() { *this = Trim(); }
    REENCODE_INLINE Pair run(Pair x)
    {
        const Pair y = minusTimes(times(plus(x, pairOf(x1)), 0.85f), pairOf(y1), 0.7f);
        keep(x1, x);
        keep(y1, y);
        return y;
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
    REENCODE_INLINE Pair run(Pair f)
    {
        const float peak = mostOf(absOf(f));
        if (peak * gain > kThreshold)
        {
            gain = kThreshold / peak;
            wait = hold;
        }
        else if (wait > 0)
            --wait;
        else
            gain += (1.0f - gain) * back;
        return times(f, gain);
    }
};

// Two poles without a peak: low-pass, high-pass, or nothing.
struct Filter
{
    float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f, m0 = 1.0f, m1 = 0.0f, m2 = 0.0f;
    alignas(16) float s1[2] = {}, s2[2] = {};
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
    REENCODE_INLINE Pair run(Pair x)
    {
        const Pair one = pairOf(s1), two = pairOf(s2), v3 = minus(x, two);
        const Pair v1 = plusTimes(times(one, a1), v3, a2), v2 = plusTimes(plusTimes(two, one, a2), v3, a3);
        keep(s1, minus(plus(v1, v1), one));
        keep(s2, minus(plus(v2, v2), two));
        return plusTimes(plusTimes(times(x, m0), v1, m1), v2, m2);
    }
};

} // namespace reencode
