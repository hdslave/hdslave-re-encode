// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// The parts around the memory: half-band filters to twice the sample rate and back, the soft clipper that runs between
// them, the limiter and the filter.
//
// Each part keeps what it remembers in memory between two calls. While it works, a Now holds that in registers: now() takes
// it out, run() takes one stereo frame, keep() puts it back. Where the feedback runs through the parts that happens for
// every frame, elsewhere once for all frames of a chunk.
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
    struct Now
    {
        F4 x1, a1, b1, c1;
        const F4 k1, k2, k3;
        REENCODE_INLINE F4 run(F4 x)
        {
            const F4 a = plusTimes(x1, x - a1, k1);
            const F4 b = plusTimes(a1, a - b1, k2);
            const F4 c = plusTimes(b1, b - c1, k3);
            x1 = x;
            a1 = a;
            b1 = b;
            c1 = c;
            return c;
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
    void reset() { *this = HalfBand(); }
    REENCODE_INLINE Now now() const
    {
        alignas(16) static constexpr float k[12] = {kHalfBand[0], kHalfBand[0], kHalfBand[1], kHalfBand[1], kHalfBand[2], kHalfBand[2],
                                                    kHalfBand[3], kHalfBand[3], kHalfBand[4], kHalfBand[4], kHalfBand[5], kHalfBand[5]};
        return {load(s), load(s + 4), load(s + 8), load(s + 12), load(k), load(k + 4), load(k + 8)};
    }
    REENCODE_INLINE void keep(const Now& n)
    {
        store(s, n.x1);
        store(s + 4, n.a1);
        store(s + 8, n.b1);
        store(s + 12, n.c1);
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
        ::reencode::keep(s + 2 * k + 2, x);
        before = next;
    }
    REENCODE_INLINE Pair run(Pair x)
    {
        Pair before = pairOf(s);
        ::reencode::keep(s, x);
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
    struct Now
    {
        F4 last;
        REENCODE_INLINE F4 run(F4 now)
        {
            const F4 knee = splat(1.5f), low = splat(-1.5f);
            const F4 before = across(last, now);
            last = now;
            const F4 a = vmin(vmax(before, low), knee), b = vmin(vmax(now, low), knee);
            const F4 ea = before - a, eb = now - b; // what is beyond the curve's two ends
            const F4 mean = (a + b) * minusTimes(splat(0.5f), plusTimes(a * a, b, b), splat(1.0f / 27.0f));
            const F4 beyond = minusTimes(vabs(eb) - vabs(ea), mean, eb - ea);
            const F4 way = now - before, square = plusTimes(splat(1.0e-9f), way, way);
            return plusTimes(mean, beyond * way, reciprocal(square));
        }
    };
    void reset() { *this = SoftClip(); }
    REENCODE_INLINE Now now() const { return {load(last)}; }
    REENCODE_INLINE void keep(const Now& n) { store(last, n.last); }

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
    alignas(16) float s[4] = {};
    struct Now
    {
        Pair x1, y1;
        REENCODE_INLINE Pair run(Pair x)
        {
            y1 = minusTimes(plusTimes(times(x, 1.1101695f), x1, 0.19983051f), y1, 0.31f);
            x1 = x;
            return y1;
        }
    };
    void reset() { *this = Lift(); }
    REENCODE_INLINE Now now() const { return {pairOf(s), pairOf(s + 2)}; }
    REENCODE_INLINE void keep(const Now& n) { store(s, four(n.x1, n.y1)); }
};

// On the way back only. Close to half the sample rate a sound and its mirror image fall together, and with a clock that
// keeps step with the sample rate the two add up to more than went in: a click would go round for ever as a tone that
// nobody hears. This takes that end off: 0.1 dB at 10 kHz, 1.3 dB at 18 kHz, everything at half the rate.
struct Trim
{
    alignas(16) float s[4] = {};
    struct Now
    {
        Pair x1, y1;
        REENCODE_INLINE Pair run(Pair x)
        {
            y1 = minusTimes(times(plus(x, x1), 0.85f), y1, 0.7f);
            x1 = x;
            return y1;
        }
    };
    void reset() { *this = Trim(); }
    REENCODE_INLINE Now now() const { return {pairOf(s), pairOf(s + 2)}; }
    REENCODE_INLINE void keep(const Now& n) { store(s, four(n.x1, n.y1)); }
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

// Fewer bits, and a sound that is taken less often than it comes. Between two moments the last one is held; the frame in
// which it changes gets its share of both.
struct Crush
{
    alignas(16) float s[4] = {}; // the last frame, and what is held
    float steps = 0.0f, one = 0.0f; // of one bit, 0: all of them
    float perFrame = 0.0f, frames = 0.0f, at = 0.0f; // moments, 0: every frame
    bool on() const { return steps != 0.0f || perFrame != 0.0f; }
    // [each 16 frames] bits: 16 for all of them. moments: in each frame, 0 for all.
    void set(int bits, float moments)
    {
        steps = bits >= 16 ? 0.0f : static_cast<float>(static_cast<int32_t>(1 << (bits - 1)));
        one = steps != 0.0f ? 1.0f / steps : 0.0f;
        moments = moments >= 1.0f ? 0.0f : moments;
        if (moments != perFrame)
        {
            perFrame = moments;
            frames = moments > 0.0f ? 1.0f / moments : 0.0f;
        }
    }
    REENCODE_INLINE Pair whole(Pair x) const { return steps != 0.0f ? times(nearest(times(x, steps)), one) : x; }
    REENCODE_INLINE Pair run(Pair x)
    {
        if (perFrame == 0.0f)
            return whole(x);
        const Pair last = pairOf(s), held = pairOf(s + 2);
        ::reencode::keep(s, x);
        at += perFrame;
        if (at < 1.0f)
            return held;
        at -= 1.0f;
        const float since = least(at * frames, 1.0f); // of this frame
        const Pair now = whole(plusTimes(x, minus(last, x), since));
        ::reencode::keep(s + 2, now);
        return plusTimes(held, minus(now, held), since);
    }
};

// Two poles without a peak: low-pass, high-pass, or nothing.
struct Filter
{
    float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f, m0 = 1.0f, m1 = 0.0f, m2 = 0.0f;
    alignas(16) float s[4] = {};
    struct Now
    {
        Pair one, two;
        const Pair a1, a2, a3, m0, m1, m2;
        REENCODE_INLINE Pair run(Pair x)
        {
            const Pair v3 = minus(x, two);
            const Pair v1 = plusTimes(times(one, a1), v3, a2), v2 = plusTimes(plusTimes(two, one, a2), v3, a3);
            one = minus(plus(v1, v1), one);
            two = minus(plus(v2, v2), two);
            return plusTimes(plusTimes(times(x, m0), v1, m1), v2, m2);
        }
    };
    void clear() { s[0] = s[1] = s[2] = s[3] = 0.0f; }
    // The same filter with the sound that another one holds.
    Filter with(const Filter& other) const
    {
        Filter f = *this;
        std::memcpy(f.s, other.s, sizeof f.s);
        return f;
    }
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
    REENCODE_INLINE Now now() const { return {pairOf(s), pairOf(s + 2), both(a1), both(a2), both(a3), both(m0), both(m1), both(m2)}; }
    REENCODE_INLINE void keep(const Now& n) { store(s, four(n.one, n.two)); }
};

// Low and high at 12 dB an octave. The high part is turned over: then both together are as loud as the sound everywhere.
struct Split
{
    float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f;
    alignas(16) float s[4] = {};
    struct Now
    {
        Pair one, two;
        const Pair a1, a2, a3;
        REENCODE_INLINE Pair run(Pair x, Pair& high)
        {
            const Pair v3 = minus(x, two);
            const Pair v1 = plusTimes(times(one, a1), v3, a2), v2 = plusTimes(plusTimes(two, one, a2), v3, a3);
            one = minus(plus(v1, v1), one);
            two = minus(plus(v2, v2), two);
            high = minus(plus(plus(v1, v1), v2), x);
            return v2;
        }
    };
    void clear() { s[0] = s[1] = s[2] = s[3] = 0.0f; }
    void set(float hertz, float rate)
    {
        const float g = tangent(3.14159265f * least(hertz / rate, 0.47f));
        a1 = 1.0f / (1.0f + g * (g + 2.0f));
        a2 = g * a1;
        a3 = g * a2;
    }
    REENCODE_INLINE Now now() const { return {pairOf(s), pairOf(s + 2), both(a1), both(a2), both(a3)}; }
    REENCODE_INLINE void keep(const Now& n) { store(s, four(n.one, n.two)); }
};

// One frame through one part
template <class Part, class Sound> REENCODE_INLINE auto once(Part& part, Sound x)
{
    typename Part::Now now = part.now();
    const auto y = now.run(x);
    part.keep(now);
    return y;
}

} // namespace reencode
