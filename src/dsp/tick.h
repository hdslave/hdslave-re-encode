// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// One tick of the clock, for every core: the input goes into the memory, the core says what the converter holds from then
// on. Only engine.cpp and cores.cpp use this.
#pragma once

#include "engine.h"

namespace reencode
{

// The frames of the memory are read by the main thread while they may change. Each is one aligned word, which the processor
// writes in one go either way; the thread checker has to be told.
#if defined(__SANITIZE_THREAD__)
#define REENCODE_TSAN 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define REENCODE_TSAN 1
#endif
#endif
#ifndef REENCODE_TSAN
#define REENCODE_TSAN 0
#endif

namespace
{
REENCODE_INLINE void putWord(uint32_t* at, uint32_t frame) { __atomic_store_n(at, frame, __ATOMIC_RELAXED); }

#if REENCODE_NEON
struct Peak
{
    int32x2_t v;
};
REENCODE_INLINE Peak peakOf(const int32_t* p) { return {vld1_s32(p)}; }
REENCODE_INLINE void keep(int32_t* p, Peak a) { vst1_s32(p, a.v); }
// A factor that stays in a register: GCC would build one that it knows anew for each tick.
REENCODE_INLINE float32x2_t factor(float k)
{
    float32x2_t v = vdup_n_f32(k);
    __asm__("" : "+w"(v));
    return v;
}
// Rounds to 12 bits and writes the frame.
REENCODE_INLINE void put(uint32_t* at, Pair x, Peak& peak)
{
    const int32x2_t whole = vsub_s32(vcvt_s32_f32(vadd_f32(vmul_f32(x, factor(kFullScale)), vdup_n_f32(2048.5f))), vdup_n_s32(2048));
    peak.v = vmax_s32(peak.v, vabs_s32(whole));
    const int16x4_t narrow = vmovn_s32(vcombine_s32(whole, whole));
#if REENCODE_TSAN
    putWord(at, vget_lane_u32(vreinterpret_u32_s16(narrow), 0));
#else
    vst1_lane_u32(at, vreinterpret_u32_s16(narrow), 0);
#endif
}
// Left from one place and right from another, each between two frames in 16 steps, rounded to 12 bits again.
alignas(8) constexpr int16_t kLeftShare[16][4] = {
#define REENCODE_SHARE(f) {16 - f, 0, f, 0}
    REENCODE_SHARE(0), REENCODE_SHARE(1), REENCODE_SHARE(2),  REENCODE_SHARE(3),  REENCODE_SHARE(4),  REENCODE_SHARE(5),
    REENCODE_SHARE(6), REENCODE_SHARE(7), REENCODE_SHARE(8),  REENCODE_SHARE(9),  REENCODE_SHARE(10), REENCODE_SHARE(11),
    REENCODE_SHARE(12), REENCODE_SHARE(13), REENCODE_SHARE(14), REENCODE_SHARE(15)
#undef REENCODE_SHARE
};
alignas(8) constexpr int16_t kRightShare[16][4] = {
#define REENCODE_SHARE(f) {0, 16 - f, 0, f}
    REENCODE_SHARE(0), REENCODE_SHARE(1), REENCODE_SHARE(2),  REENCODE_SHARE(3),  REENCODE_SHARE(4),  REENCODE_SHARE(5),
    REENCODE_SHARE(6), REENCODE_SHARE(7), REENCODE_SHARE(8),  REENCODE_SHARE(9),  REENCODE_SHARE(10), REENCODE_SHARE(11),
    REENCODE_SHARE(12), REENCODE_SHARE(13), REENCODE_SHARE(14), REENCODE_SHARE(15)
#undef REENCODE_SHARE
};
alignas(8) constexpr int16_t kShare[16][4] = {
#define REENCODE_SHARE(f) {16 - f, 16 - f, f, f}
    REENCODE_SHARE(0), REENCODE_SHARE(1), REENCODE_SHARE(2),  REENCODE_SHARE(3),  REENCODE_SHARE(4),  REENCODE_SHARE(5),
    REENCODE_SHARE(6), REENCODE_SHARE(7), REENCODE_SHARE(8),  REENCODE_SHARE(9),  REENCODE_SHARE(10), REENCODE_SHARE(11),
    REENCODE_SHARE(12), REENCODE_SHARE(13), REENCODE_SHARE(14), REENCODE_SHARE(15)
#undef REENCODE_SHARE
};
REENCODE_INLINE int16x4_t two(const uint32_t* m, uint32_t place) { return vreinterpret_s16_u32(vld1_u32(m + (place >> 4))); }
REENCODE_INLINE int32x2_t halves(int32x4_t sum) { return vadd_s32(vget_low_s32(sum), vget_high_s32(sum)); }
REENCODE_INLINE int32x2_t sixteenths(const uint32_t* m, uint32_t left, uint32_t right)
{
    return halves(vmlal_s16(vmull_s16(two(m, left), vld1_s16(kLeftShare[left & 15])), two(m, right), vld1_s16(kRightShare[right & 15])));
}
REENCODE_INLINE int32x2_t sixteenths(const uint32_t* m, uint32_t place) { return halves(vmull_s16(two(m, place), vld1_s16(kShare[place & 15]))); }
REENCODE_INLINE Pair played(int32x2_t x) { return vmul_f32(vcvt_f32_s32(x), factor(1.0f / kFullScale)); }
REENCODE_INLINE F4 played(int32x2_t a, int32x2_t b) { return {vmulq_lane_f32(vcvtq_f32_s32(vrshrq_n_s32(vcombine_s32(a, b), 4)), factor(1.0f / kFullScale), 0)}; }
REENCODE_INLINE Pair get(const uint32_t* m, uint32_t left, uint32_t right) { return played(vrshr_n_s32(sixteenths(m, left, right), 4)); }
REENCODE_INLINE Pair get(const uint32_t* m, uint32_t place) { return played(vrshr_n_s32(sixteenths(m, place), 4)); } // both sides from one place
// Two at once: the first pair is the lower half.
REENCODE_INLINE F4 getTwo(const uint32_t* m, uint32_t left, uint32_t right, uint32_t left2, uint32_t right2)
{
    return played(sixteenths(m, left, right), sixteenths(m, left2, right2));
}
REENCODE_INLINE F4 getTwo(const uint32_t* m, uint32_t place, uint32_t place2) { return played(sixteenths(m, place), sixteenths(m, place2)); }
// Places without a fraction, as the numbers in the memory. All loads are of whole frames, as the stores are.
REENCODE_INLINE int32x2_t frameAt(const uint32_t* m, uint32_t left, uint32_t right)
{
    alignas(8) static constexpr int32_t up[2] = {16, 0}; // of the left frame the lower half, of the right one the upper
    const uint32x2_t x = vld1_lane_u32(m + right, vld1_dup_u32(m + left), 1);
    return vshr_n_s32(vreinterpret_s32_u32(vshl_u32(x, vld1_s32(up))), 16);
}
REENCODE_INLINE int32x2_t frameAt(const uint32_t* m, uint32_t place) { return vget_low_s32(vmovl_s16(vreinterpret_s16_u32(vld1_dup_u32(m + place)))); }
REENCODE_INLINE Pair getWhole(const uint32_t* m, uint32_t left, uint32_t right) { return played(frameAt(m, left, right)); }
REENCODE_INLINE Pair getWhole(const uint32_t* m, uint32_t place) { return played(frameAt(m, place)); }
#else
struct Peak
{
    int32_t l, r;
};
REENCODE_INLINE Peak peakOf(const int32_t* p) { return {p[0], p[1]}; }
REENCODE_INLINE void keep(int32_t* p, Peak a)
{
    p[0] = a.l;
    p[1] = a.r;
}
REENCODE_INLINE void put(uint32_t* at, Pair x, Peak& peak)
{
    const int32_t l = static_cast<int32_t>(x.l * kFullScale + 2048.5f) - 2048, r = static_cast<int32_t>(x.r * kFullScale + 2048.5f) - 2048;
    const int32_t al = l < 0 ? -l : l, ar = r < 0 ? -r : r;
    peak = {al > peak.l ? al : peak.l, ar > peak.r ? ar : peak.r};
    putWord(at, (static_cast<uint32_t>(l) & 0xffff) | (static_cast<uint32_t>(r) << 16));
}
REENCODE_INLINE int32_t half(uint32_t frame, int side) { return static_cast<int16_t>(side ? frame >> 16 : frame & 0xffff); }
REENCODE_INLINE float between(const uint32_t* m, uint32_t at, int side)
{
    const uint32_t* p = m + (at >> 4);
    const auto f = static_cast<int32_t>(at & 15);
    return static_cast<float>((half(p[0], side) * (16 - f) + half(p[1], side) * f + 8) >> 4) * (1.0f / kFullScale);
}
REENCODE_INLINE Pair get(const uint32_t* m, uint32_t left, uint32_t right) { return {between(m, left, 0), between(m, right, 1)}; }
REENCODE_INLINE Pair get(const uint32_t* m, uint32_t place) { return get(m, place, place); }
REENCODE_INLINE F4 getTwo(const uint32_t* m, uint32_t left, uint32_t right, uint32_t left2, uint32_t right2)
{
    return four(get(m, left, right), get(m, left2, right2));
}
REENCODE_INLINE F4 getTwo(const uint32_t* m, uint32_t place, uint32_t place2) { return four(get(m, place), get(m, place2)); }
REENCODE_INLINE Pair getWhole(const uint32_t* m, uint32_t left, uint32_t right)
{
    return {static_cast<float>(half(m[left], 0)) * (1.0f / kFullScale), static_cast<float>(half(m[right], 1)) * (1.0f / kFullScale)};
}
REENCODE_INLINE Pair getWhole(const uint32_t* m, uint32_t place) { return getWhole(m, place, place); }
#endif

constexpr uint32_t kPlaces20 = 0xfffff; // 16 bits of place and 4 between

// Most cores write the input as it is.
struct WritesInput
{
    static REENCODE_INLINE Pair feed(uint32_t, Pair x) { return x; }
};

// What the converter can play: 12 bits. For what a core has worked out; what comes out of the memory is that already.
#if REENCODE_NEON
REENCODE_INLINE Pair twelve(Pair x)
{
    const int32x2_t whole = vsub_s32(vcvt_s32_f32(vadd_f32(vmul_f32(x, factor(kFullScale)), vdup_n_f32(16384.5f))), vdup_n_s32(16384));
    return vmul_f32(vcvt_f32_s32(whole), factor(1.0f / kFullScale));
}
REENCODE_INLINE Pair pairOf(float l, float r)
{
    const float p[2] = {l, r};
    return vld1_f32(p);
}
#else
REENCODE_INLINE Pair twelve(Pair x)
{
    const auto whole = [](float v) { return static_cast<float>(static_cast<int32_t>(v * kFullScale + 16384.5f) - 16384) * (1.0f / kFullScale); };
    return {whole(x.l), whole(x.r)};
}
REENCODE_INLINE Pair pairOf(float l, float r) { return {l, r}; }
#endif
REENCODE_INLINE int32_t sideOf(uint32_t frame, int side) { return static_cast<int16_t>(side ? frame >> 16 : frame & 0xffff); }

// The same random numbers from the same place, left in the lower half and right in the upper.
REENCODE_INLINE uint32_t hash(uint32_t k)
{
    k = (k + 0x6d2b79f5u) * 0x9e3779b1u;
    k ^= k >> 15;
    k *= 0x85ebca77u;
    k ^= k >> 13;
    k *= 0xc2b2ae3du;
    return k ^ (k >> 16);
}
} // namespace

// What glides, frame by frame
struct Engine::Glide
{
    Pair at;
    const Pair pace;
    Glide(const Engine& e, Gliding what) : at(both(e.at_[what])), pace(both(e.pace_[what])) {}
    REENCODE_INLINE Pair next()
    {
        const Pair now = at;
        at = plus(at, pace);
        return now;
    }
};

// Half frames, one after the other, in each of which the input goes straight from one pair of `line` to the next. The output
// is what the converter holds, averaged over each half frame: every tick moves it for the rest of that time.
//
// A Core is made for some ticks. feed(at, x) is what goes into that place of the memory, now(at) what the converter holds
// after the tick there, done(at, ticks) puts away what the next one needs. One with kSparse is asked no more than once in each half frame.
//
// Nearly always the clock goes forwards and stays in one stretch of the memory from the first tick of a half frame to the
// last, while no stretch waits to be cleared and nothing records. now<true>() may take all of that as given. passes() does
// those, with or without writing. Everything else is in passesOther(), one half frame at a time, so that it costs the rest
// nothing.
template <class Core> void Engine::run(Engine& e, const float* line, float* out, int halves)
{
    if (e.usual_)
        return e.writing_ ? passes<Core, true>(e, line, out, halves) : passes<Core, false>(e, line, out, halves);
    for (; halves > 0; --halves, line += 2, out += 2)
        passesOther<Core>(e, line, out);
}

template <class Core, bool writes> REENCODE_NOINLINE void Engine::passes(Engine& e, const float* line, float* out, int halves)
{
    uint32_t* const m = e.memory_->frames;
    const uint64_t way = e.step_;
    const float ofPhase = e.perTick_ * (1.0f / 4294967296.0f);
    const Pair step = both(e.perTick_), one = both(1.0f);
    for (;;)
    {
        const uint32_t bin = e.bin_;
        uint64_t phase = e.phase_;
        Core core(e, m);
        Pair held = pairOf(e.held_);
        Peak peak = peakOf(e.peak_);
        uint32_t ticks = 0, at = 0;
        for (; halves > 0; --halves, line += 2, out += 2)
        {
            const uint64_t after = phase + way;
            const uint32_t from = static_cast<uint32_t>(phase >> 48);
            uint32_t n = static_cast<uint32_t>(after >> 48) - from; // a huge number past the end of the memory
            if (n == 0)
            {
                phase = after;
                keep(out, held);
                continue;
            }
            if (__builtin_expect(writes ? (from + 1) / kBinFrames != bin || (from + n) / kBinFrames != bin : n > 0xffff, 0))
                break;
            const Pair start = pairOf(line), rise = minus(pairOf(line + 2), start);
            Pair t = both(static_cast<float>(~static_cast<uint32_t>(phase >> 16)) * ofPhase), moved = both(0.0f);
            phase = after;
            ticks += n;
            at = from;
            do
            {
                ++at;
                t = least(t, one);
                if (writes)
                    put(m + at, core.feed(at, plusTimes(start, rise, t)), peak);
                if (! Core::kSparse || n == 1)
                {
                    const Pair now = core.template now<true>(at);
                    moved = plusTimes(moved, minus(now, held), t);
                    held = now;
                }
                t = plus(t, step);
            } while (--n);
            keep(out, minus(held, moved));
        }
        e.phase_ = phase;
        keep(e.held_, held);
        if (ticks != 0)
        {
            keep(e.peak_, peak);
            e.last_ = at;
            core.done(at, ticks);
            e.view_.write.store(at, std::memory_order_relaxed);
        }
        if (halves == 0)
            return;
        passesOther<Core>(e, line, out); // over the edge
        if (--halves == 0)
            return;
        line += 2;
        out += 2;
    }
}

// Whether the clock's next n ticks stay in the stretch that is written and recorded, and pass neither end of the memory.
REENCODE_INLINE bool Engine::steady(uint32_t c, uint32_t n) const
{
    const uint32_t turn = reversed_ ? 0xffff : 0, first = ((c + 1) & 0xffff) ^ turn, last = (c + n) ^ turn;
    return first / kBinFrames == last / kBinFrames && last != 0 && (! writing_ || first / kBinFrames == bin_) &&
           (! shadow_ || speaks_ || (first / kBinFrames == shadowBin_ && shadowLeft_ >= static_cast<int>(n)));
}

template <class Core> REENCODE_NOINLINE void Engine::passesOther(Engine& e, const float* line, float* out)
{
    const uint64_t before = e.phase_, after = before + e.step_;
    e.phase_ = after;
    uint32_t n = (static_cast<uint32_t>(after >> 48) - static_cast<uint32_t>(before >> 48)) & 0xffff;
    Pair held = pairOf(e.held_);
    if (n == 0)
    {
        keep(out, held);
        return;
    }
    const uint32_t ticks = n, turn = e.reversed_ ? 0xffff : 0;
    const Pair start = pairOf(line), rise = minus(pairOf(line + 2), start);
    const float perTick = e.perTick_, first = static_cast<float>(~static_cast<uint32_t>(before >> 16)) * (perTick * (1.0f / 4294967296.0f));
    // Forwards, a frame can be read as soon as it is written. Backwards, the place of the clock holds the oldest one.
    const bool writes = e.writing_ && turn == 0, writesAfter = e.writing_ && turn != 0, records = e.shadow_ != nullptr && ! e.speaks_;
    uint32_t* const m = e.memory_->frames;
    uint32_t c = static_cast<uint32_t>(before >> 48), at = e.last_;
    Core core(e, m);
    Pair moved = both(0.0f);
    Peak peak = peakOf(e.peak_);
    if (e.steady(c, n))
    {
        uint32_t* const shadow = records ? e.shadow_->frames : nullptr;
        alignas(8) int32_t loudest[2] = {static_cast<int32_t>(e.shadowMost_), 0};
        Peak recorded = peakOf(loudest);
        const Pair step = both(perTick), one = both(1.0f), minusOne = both(-1.0f);
        Pair t = both(first);
        do
        {
            ++c;
            at = c ^ turn;
            t = least(t, one);
            if (writes)
                put(m + at, core.feed(at, plusTimes(start, rise, t)), peak);
            if (! Core::kSparse || n == 1)
            {
                const Pair now = core.template now<false>(at);
                moved = plusTimes(moved, minus(now, held), t);
                held = now;
            }
            if (records) // some cores go beyond what twelve bits hold
                put(shadow + at, least(most(held, minusOne), one), recorded);
            if (writesAfter)
                put(m + at, core.feed(at, plusTimes(start, rise, t)), peak);
            t = plus(t, step);
        } while (--n);
        if (records)
        {
            keep(loudest, recorded);
            e.shadowMost_ = static_cast<uint32_t>(loudest[0] > loudest[1] ? loudest[0] : loudest[1]);
            e.shadow_->loud[e.shadowBin_] = static_cast<uint16_t>(e.shadowMost_);
            e.shadowLeft_ -= static_cast<int>(ticks);
        }
    }
    else
    {
        float t = first;
        do
        {
            c = (c + 1) & 0xffff;
            if (c == 0)
                ++e.cycle_;
            t = t < 1.0f ? t : 1.0f;
            const uint32_t last = at;
            at = c ^ turn;
            auto write = [&] {
                const uint32_t bin = at / kBinFrames;
                if (bin != e.bin_)
                {
                    keep(e.peak_, peak);
                    e.last_ = last;
                    e.enterBin(bin, at);
                    peak = peakOf(e.peak_);
                }
                put(m + at, core.feed(at, plusTimes(start, rise, t)), peak);
                if (at == 0)
                    putWord(m + kFrames, m[0]);
            };
            if (writes)
                write();
            const Pair now = ! Core::kSparse || n == 1 ? core.template now<false>(at) : held;
            moved = plusTimes(moved, minus(now, held), t);
            held = now;
            if (records)
            {
                alignas(16) float both[2];
                keep(both, now);
                e.record(at, both);
            }
            if (writesAfter)
                write();
            t += perTick;
        } while (--n);
    }
    keep(e.peak_, peak);
    e.last_ = at;
    core.done(at, ticks);
    keep(e.held_, held);
    keep(out, minus(held, moved));
    e.view_.write.store(at, std::memory_order_relaxed);
}

// Before places are read: after a RESET it clears the stretches they are in first.
#define REENCODE_FRESH(e, ...) REENCODE_FRESH_IF(! usual, e, __VA_ARGS__)
#define REENCODE_FRESH_IF(may, e, ...)                                                                                 \
    if ((may) && __builtin_expect((e).staleCount_ != 0, 0))                                                          \
        for (const uint32_t place : {__VA_ARGS__})                                                                     \
            if ((e).memory_->stale[(place & 0xffff) / kBinFrames].load(std::memory_order_relaxed))                     \
    (e).clearBin((place & 0xffff) / kBinFrames)


} // namespace reencode
