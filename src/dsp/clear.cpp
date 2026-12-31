// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// The clear memory of CUT. The other one is written by the clock, at 12 bits: two bars of it are 16 kHz. This one takes
// every frame as it comes, at 16 bits with 6 dB of room above, and no filter, clipper or converter stands in its way. What
// is played at its own speed is bit for bit what went in; everything else goes through a kernel of 16 or 32 frames. How
// many bits there are and how often the sound is taken are two knobs, which start at "all of it".
//
// It is a ring. While it records, the ring is all of the memory, and a place of the cycle is so many frames behind the one
// that is written now. When it is held, or when the clock is bent, the last cycle becomes the ring and goes round. When it
// lets go, it records into that ring, from where the cycle is now, until it has come to its end; from there on it goes
// straight on again. So the last cycle is always there, however often it is held.
//
// All of it goes in stretches of frames up to a chunk, first into the memory and then out of it. No echo is shorter than a
// stretch.
#include "tick.h"

#include <algorithm>

namespace reencode
{

namespace
{
constexpr float kTapeScale = 16384.0f;
constexpr uint32_t kTapeMask = kTape - 1;
constexpr int64_t kOne = int64_t(1) << 32; // a frame
constexpr int kPhases = 64;

// ---- Between two frames -----------------------------------------------------------------------------------------
//
// Kaiser windows, worked out by the compiler, so that every build has the same numbers.
constexpr double kPi = 3.14159265358979323846;
constexpr double sine(double x)
{
    while (x > kPi)
        x -= 2.0 * kPi;
    while (x < -kPi)
        x += 2.0 * kPi;
    double sum = x, part = x;
    for (int k = 1; k < 12; ++k)
    {
        part *= -x * x / ((2.0 * k) * (2.0 * k + 1.0));
        sum += part;
    }
    return sum;
}
constexpr double bessel(double square) // of twice the root of it
{
    double sum = 1.0, part = 1.0;
    for (int k = 1; k < 24; ++k)
    {
        part *= square / (static_cast<double>(k) * k);
        sum += part;
    }
    return sum;
}
template <int taps> struct Kernel
{
    int16_t at[kPhases + 1][taps] = {};
};
template <int taps> constexpr Kernel<taps> kernel(double corner, double beta)
{
    Kernel<taps> all;
    const double most = bessel(beta * beta / 4.0);
    for (int p = 0; p <= kPhases; ++p)
    {
        double value[taps] = {}, sum = 0.0;
        for (int k = 0; k < taps; ++k)
        {
            const double x = static_cast<double>(k - (taps / 2 - 1)) - static_cast<double>(p) / kPhases, part = x / (taps / 2);
            const double turn = 2.0 * corner * kPi * x;
            const double wave = turn < 1.0e-9 && turn > -1.0e-9 ? 1.0 : sine(turn) / turn;
            value[k] = part * part < 1.0 ? wave * bessel(beta * beta / 4.0 * (1.0 - part * part)) / most : 0.0;
            sum += value[k];
        }
        // As whole numbers that add up to one, or a steady tone would move with the phase.
        int all16 = 0, middle = 0;
        for (int k = 0; k < taps; ++k)
        {
            const double v = value[k] / sum * 16384.0;
            const int whole = static_cast<int>(v < 0.0 ? v - 0.5 : v + 0.5);
            all.at[p][k] = static_cast<int16_t>(whole);
            all16 += whole;
            middle = all.at[p][k] > all.at[p][middle] ? k : middle;
        }
        all.at[p][middle] = static_cast<int16_t>(all.at[p][middle] + 16384 - all16);
    }
    return all;
}
alignas(16) constexpr Kernel<16> kNear = kernel<16>(0.46, 8.0);
alignas(16) constexpr Kernel<32> kFar = kernel<32>(0.22, 8.0); // for what goes faster than it was recorded

#if REENCODE_NEON
template <int taps> REENCODE_INLINE Pair between(const uint32_t* frames, const int16_t* a, const int16_t* b, int32_t share)
{
    const int16x8_t part = vdupq_n_s16(static_cast<int16_t>(share));
    int32x4_t left = vdupq_n_s32(0), right = left;
    for (int k = 0; k < taps; k += 8)
    {
        const int16x8x2_t x = vld2q_s16(reinterpret_cast<const int16_t*>(frames + k));
        const int16x8_t from = vld1q_s16(a + k), c = vaddq_s16(from, vqrdmulhq_s16(vsubq_s16(vld1q_s16(b + k), from), part));
        left = vmlal_s16(vmlal_s16(left, vget_low_s16(x.val[0]), vget_low_s16(c)), vget_high_s16(x.val[0]), vget_high_s16(c));
        right = vmlal_s16(vmlal_s16(right, vget_low_s16(x.val[1]), vget_low_s16(c)), vget_high_s16(x.val[1]), vget_high_s16(c));
    }
    const int32x2_t l = vadd_s32(vget_low_s32(left), vget_high_s32(left)), r = vadd_s32(vget_low_s32(right), vget_high_s32(right));
    return vmul_f32(vcvt_f32_s32(vpadd_s32(l, r)), factor(1.0f / (16384.0f * kTapeScale)));
}
REENCODE_INLINE Pair sound(uint32_t frame) { return vmul_f32(vcvt_f32_s32(vget_low_s32(vmovl_s16(vreinterpret_s16_u32(vdup_n_u32(frame))))), factor(1.0f / kTapeScale)); }
REENCODE_INLINE uint32_t word(Pair x, Peak& peak)
{
    const int32x2_t whole = vsub_s32(vcvt_s32_f32(vadd_f32(vmul_f32(x, factor(kTapeScale)), vdup_n_f32(32768.5f))), vdup_n_s32(32768));
    peak.v = vmax_s32(peak.v, vabs_s32(whole));
    return vget_lane_u32(vreinterpret_u32_s16(vmovn_s32(vcombine_s32(whole, whole))), 0);
}
// 1 with the sign of x, times y, which is not below 0
REENCODE_INLINE Pair signedLike(Pair y, Pair x) { return vbsl_f32(vdup_n_u32(0x80000000u), x, y); }
#else
template <int taps> REENCODE_INLINE Pair between(const uint32_t* frames, const int16_t* a, const int16_t* b, int32_t share)
{
    int32_t sum[2] = {};
    for (int k = 0; k < taps; ++k)
    {
        const int32_t c = a[k] + (((b[k] - a[k]) * share + 0x4000) >> 15);
        sum[0] += half(frames[k], 0) * c;
        sum[1] += half(frames[k], 1) * c;
    }
    return {static_cast<float>(sum[0]) * (1.0f / (16384.0f * kTapeScale)), static_cast<float>(sum[1]) * (1.0f / (16384.0f * kTapeScale))};
}
REENCODE_INLINE Pair sound(uint32_t frame) { return {static_cast<float>(half(frame, 0)) * (1.0f / kTapeScale), static_cast<float>(half(frame, 1)) * (1.0f / kTapeScale)}; }
REENCODE_INLINE uint32_t word(Pair x, Peak& peak)
{
    const int32_t l = static_cast<int32_t>(x.l * kTapeScale + 32768.5f) - 32768, r = static_cast<int32_t>(x.r * kTapeScale + 32768.5f) - 32768;
    const int32_t al = l < 0 ? -l : l, ar = r < 0 ? -r : r;
    peak = {al > peak.l ? al : peak.l, ar > peak.r ? ar : peak.r};
    return (static_cast<uint32_t>(l) & 0xffff) | (static_cast<uint32_t>(r) << 16);
}
REENCODE_INLINE Pair signedLike(Pair y, Pair x) { return {x.l < 0.0f ? -y.l : y.l, x.r < 0.0f ? -y.r : y.r}; }
#endif

// Nothing happens to a sound below 0.9. Above, it bends over and never gets beyond 1.9.
REENCODE_INLINE Pair ceiling(Pair x)
{
    const Pair size = absOf(x), straight = least(size, both(0.9f)), over = least(minus(size, straight), both(1.5f));
    return signedLike(plus(straight, minusTimes(over, times(times(over, over), over), 4.0f / 27.0f)), x);
}

uint8_t shownBin(uint32_t loud) { return static_cast<uint8_t>(loud >= 16352 ? 255 : (loud + 63) >> 6); }
int32_t largest(const int32_t* p) { return p[0] > p[1] ? p[0] : p[1]; }
} // namespace

// ---- The ring ---------------------------------------------------------------------------------------------------

// A stretch that RESET emptied, or one whose sound is still in the other memory
REENCODE_NOINLINE void Engine::freshTape(uint32_t bin)
{
    uint32_t* const to = memory_->tape + bin * kTapeBin;
    if (carry_ && clear_ && bin * kTapeBin < carrySize_)
    {
        // The memory of 12 bits, from its first place to its last
        const uint64_t step = ((uint64_t(1) << 52) + carrySize_ / 2) / carrySize_; // 32 bits below the sixteenths
        uint64_t place = step * (bin * kTapeBin);
        alignas(8) int32_t loud[2] = {};
        Peak peak = peakOf(loud);
        for (int i = 0; i < kTapeBin; ++i, place += step)
        {
            const uint32_t at = static_cast<uint32_t>(place >> 32) & kPlaces20;
            for (const uint32_t p : {at >> 4, ((at >> 4) + 1) & 0xffff})
                if (staleCount_ != 0 && memory_->stale[p / kBinFrames].load(std::memory_order_relaxed))
                    clearBin(p / kBinFrames);
            putWord(to + i, word(get(memory_->frames, at), peak));
        }
    }
    else
        for (int i = 0; i < kTapeBin; ++i)
            putWord(to + i, 0);
    memory_->tapeStale[bin].store(false, std::memory_order_release);
    --tapeStale_;
}

REENCODE_INLINE void Engine::readyTape(uint32_t from, uint32_t frames)
{
    if (__builtin_expect(tapeStale_ != 0, 0))
        for (const uint32_t place : {from & kTapeMask, (from + frames - 1) & kTapeMask}) // never more than two stretches
            if (memory_->tapeStale[place / kTapeBin].load(std::memory_order_relaxed))
                freshTape(place / kTapeBin);
}

void Engine::emptyTape()
{
    for (int b = 0; b < kTapeBins; ++b)
        memory_->tapeStale[b].store(true, std::memory_order_relaxed);
    tapeStale_ = kTapeBins;
    for (uint16_t& loud : memory_->tapeLoud)
        loud = 0;
    // Straight on from the first frame, as if nothing had been held
    ringBase_ = head_ = 0;
    ringSize_ = kTape;
    heldNow_ = false;
    tapeOpening_ = 0;
    leap_ = 0;
    anew_ = true;
    fadeOut_ = 0;
    prepared_ = false;
    sinceLoud_ = 1u << 30;
}

int64_t Engine::inRing(int64_t x) const
{
    const int64_t all = static_cast<int64_t>(ringSize_) << 32;
    while (x < 0)
        x += all;
    while (x >= all)
        x -= all;
    return x;
}

// Where a place of the cycle is while the ring goes round, in sixteenths of a tick
int64_t Engine::placeInLoop(uint64_t phase) const { return static_cast<int64_t>(((phase - ringPhase_) >> 32) * ringSize_); }

// For whoever saves it: what is held, or what would be from here on.
void Engine::showLoop()
{
    Memory& m = *memory_;
    const bool same = heldNow_ || ringSize_ != kTape;
    const auto cycle = static_cast<uint32_t>(cycleFrames_ + 0.5);
    m.loopFrom.store(same ? ringBase_ : (ringBase_ + head_ - cycle) & kTapeMask, std::memory_order_relaxed);
    m.loopLong.store(same ? ringSize_ : cycle, std::memory_order_relaxed);
    m.loopPhase.store(static_cast<uint32_t>((same ? ringPhase_ : phase_) >> 32), std::memory_order_relaxed);
}

// The last cycle goes round from here on. Where it ends, it meets its own beginning: what was written last goes over into
// what comes after that place, turned round.
void Engine::holdTape()
{
    const auto cycle = static_cast<uint32_t>(cycleFrames_ + 0.5);
    if (ringSize_ == kTape || ringSize_ > cycle + 2 || ringSize_ + 2 < cycle)
    {
        const int64_t back = (static_cast<int64_t>(head_) - static_cast<int64_t>(cycle)) * kOne; // it may be below 0
        const int64_t before = static_cast<int64_t>(ringSize_) << 32;
        ringBase_ = (ringBase_ + head_ - cycle) & kTapeMask;
        ringSize_ = cycle;
        for (Head* h : {&now_, &next_, &nextStart_, &old_})
        {
            int64_t x = h->x - back;
            x = x >= before ? x - before : x;
            h->x = inRing(x < 0 && x + before < (static_cast<int64_t>(cycle) << 32) ? x + before : x);
        }
        head_ = 0;
    }
    ringPhase_ = phase_ - ((static_cast<uint64_t>(head_) << 32) / ringSize_ << 32);
    heldNow_ = true;
    if (! anew_) // from what comes in to what was there a cycle ago
    {
        keep(joinFrom_, pairOf(lastWet_));
        join_ = kJoin;
    }
    loopStep_ = kOne;
    turnLoop();
    const uint32_t n = std::min(spliceFrames_, ringSize_ / 4);
    uint32_t* const m = memory_->tape;
    alignas(8) int32_t loud[2] = {};
    Peak peak = peakOf(loud);
    for (uint32_t i = 0; i < n; ++i)
    {
        uint32_t near = head_ + ringSize_ - 1 - i, far = head_ + i;
        near = (ringBase_ + (near >= ringSize_ ? near - ringSize_ : near)) & kTapeMask;
        far = (ringBase_ + (far >= ringSize_ ? far - ringSize_ : far)) & kTapeMask;
        readyTape(near, 1);
        readyTape(far, 1);
        const float share = (static_cast<float>(static_cast<int32_t>(i)) + 0.5f) / static_cast<float>(static_cast<int32_t>(n));
        const Pair was = sound(m[near]), then = sound(m[far]);
        putWord(m + near, word(plusTimes(then, minus(was, then), share), peak));
    }
    leaveTapeBin(false);
}

// From here on it records again, into what went round.
void Engine::letGoTape()
{
    heldNow_ = false;
    head_ = static_cast<uint32_t>(placeInLoop(phase_) >> 32);
    tapeOpening_ = tapeOpeningOf_ = spliceFrames_;
    cutStale_ = true;
    sinceLoud_ = 0;
}

// ---- The picture and the silence --------------------------------------------------------------------------------

// What was there before is gone when the clock went through all of the stretch.
void Engine::leaveTapeBin(bool whole)
{
    if (bin_ >= kBins)
        return;
    uint16_t& loud = memory_->tapeLoud[bin_];
    const auto peak = static_cast<uint16_t>(largest(peak_));
    const uint16_t now = (whole && binWhole_) || peak > loud ? peak : loud;
    loudCount_ += (now != 0) - (loud != 0);
    loud = now;
    view_.bins[bin_].store(shownBin(now), std::memory_order_relaxed);
    bin_ = kBins;
    peak_[0] = peak_[1] = 0;
}

// Everything is where it is played from.
void Engine::carried()
{
    if (carry_ && ! writing_)
        wroteLast();
    carry_ = false;
    memory_->tapeLeads.store(clear_, std::memory_order_relaxed);
}

// The other memory is the one that plays from here on, and what the last one holds comes along: stretch by stretch, the
// ones that are asked for first.
void Engine::changeMemory()
{
    if (! writing_)
        willWrite();
    keep(joinFrom_, pairOf(lastWet_));
    join_ = jump_ ? 0 : kJoin;
    leaveBin();
    const bool whole = ! carry_; // or the rest of it never arrived where it is to come from
    if (! clear_)
    {
        carry_ = false;
        clear_ = true;
        emptyTape();
        ringBase_ = 0;
        carrySize_ = ringSize_ = static_cast<uint32_t>(cycleFrames_ + 0.5);
        ringPhase_ = 0;
        head_ = 0;
        heldNow_ = true; // it lets go in the next frame, unless it is to be held
        loopStep_ = kOne;
        turnLoop();
        carry_ = whole && loudCount_ != 0;
        if (carry_)
            sinceLoud_ = 0;
        for (int b = 0; b < kBins; ++b)
            memory_->tapeLoud[b] = carry_ ? static_cast<uint16_t>(memory_->loud[b] << 3) : 0;
        if (! carry_) // nothing that could go round
        {
            ringSize_ = kTape;
            heldNow_ = false;
        }
        held_[0] = held_[1] = 0.0f;
        anew_ = true;
        fadeOut_ = 0;
        prepared_ = false;
        for (int side = 0; side < 2; ++side)
            echoFar_[side] = echoGoal_[side] = 0;
    }
    else
    {
        if (! heldNow_)
            holdTape();
        leaveTapeBin(false);
        clear_ = false;
        carry_ = whole && loudCount_ != 0;
        for (int b = 0; b < kBins; ++b)
        {
            memory_->stale[b].store(true, std::memory_order_relaxed);
            memory_->loud[b] = carry_ ? static_cast<uint16_t>(memory_->tapeLoud[b] >> 3) : 0;
        }
        staleCount_ = kBins;
        opening_ = leave_ = 0;
        echoAt_ = 0; // where they are to be, at once
    }
    showLoop();
    if (! carry_)
    {
        carried();
        if (! writing_)
            wroteLast();
    }
    adoptLoudness();
    restartBounce();
    cutStale_ = true;
}

// One stretch of the memory of 12 bits out of this one, for clearBin().
void Engine::carryBin(uint32_t bin)
{
    alignas(8) int32_t loud[2] = {};
    Peak peak = peakOf(loud);
    uint32_t* const to = memory_->frames + bin * kBinFrames;
    const auto at = [&](uint32_t k) {
        const uint32_t place = (ringBase_ + (k >= ringSize_ ? k - ringSize_ : k)) & kTapeMask;
        readyTape(place, 1);
        return sound(memory_->tape[place]);
    };
    for (int i = 0; i < kBinFrames; ++i)
    {
        const auto x = static_cast<uint32_t>(placeInLoop(static_cast<uint64_t>(bin * kBinFrames + static_cast<uint32_t>(i)) << 48) >> 32);
        const Pair one = at(x + ringSize_ - 1), two = at(x), three = at(x + 1);
        put(to + i, least(most(plusTimes(times(two, 0.5f), plus(one, three), 0.25f), both(-1.0f)), both(1.0f)), peak);
    }
    if (bin == 0)
        putWord(memory_->frames + kFrames, memory_->frames[0]);
}

// ---- The heads --------------------------------------------------------------------------------------------------

// Plays n frames from where it is, and goes on. Each comes with its level.
void Engine::hear(Head& h, float* to, int n)
{
    const int64_t all = static_cast<int64_t>(ringSize_) << 32;
    const uint32_t* const m = memory_->tape;
    const Pair gain = both(h.gain);
    const bool plain = h.bend == 0 && static_cast<uint32_t>(h.x) == 0 && (h.step == kOne || h.step == -kOne);
    for (int i = 0; i < n;)
    {
        const auto x = static_cast<uint32_t>(h.x >> 32);
        if (h.gain == 0.0f)
        {
            keep(to + 2 * i, both(0.0f));
            ++i;
        }
        else if (plain)
        {
            // As far as the ring and the memory go on without an edge
            const uint32_t place = (ringBase_ + x) & kTapeMask;
            const bool forwards = h.step > 0;
            uint32_t run = static_cast<uint32_t>(n - i);
            run = std::min(run, forwards ? std::min(ringSize_ - x, kTape - place) : std::min(x + 1, place + 1));
            readyTape(forwards ? place : place + 1 - run, run);
            const uint32_t* from = m + place;
            const int way = forwards ? 1 : -1;
            for (uint32_t k = 0; k < run; ++k, from += way)
                keep(to + 2 * (i + static_cast<int>(k)), times(sound(*from), gain));
            i += static_cast<int>(run);
            h.x += static_cast<int64_t>(run) * h.step;
            if (h.x >= all)
                h.x -= all;
            else if (h.x < 0)
                h.x += all;
            continue;
        }
        else
        {
            const bool wide = h.step > kOne + kOne / 64 || h.step < -kOne - kOne / 64;
            const uint32_t taps = wide ? 32 : 16, before = taps / 2 - 1;
            const auto part = static_cast<uint32_t>(h.x);
            const uint32_t row = part >> 26;
            const auto share = static_cast<int32_t>(part >> 11 & 0x7fff);
            uint32_t around[32];
            const uint32_t* from;
            const uint32_t first = (ringBase_ + x - before) & kTapeMask;
            if (__builtin_expect(x >= before && x + taps - before <= ringSize_ && first + taps <= kTape, 1))
            {
                readyTape(first, taps);
                from = m + first;
            }
            else
            {
                for (uint32_t k = 0; k < taps; ++k)
                {
                    uint32_t place = x + ringSize_ - before + k;
                    while (place >= ringSize_)
                        place -= ringSize_;
                    place = (ringBase_ + place) & kTapeMask;
                    readyTape(place, 1);
                    around[k] = m[place];
                }
                from = around;
            }
            const Pair now = wide ? between<32>(from, kFar.at[row], kFar.at[row + 1], share) : between<16>(from, kNear.at[row], kNear.at[row + 1], share);
            keep(to + 2 * i, times(now, gain));
            ++i;
        }
        h.x += h.step;
        h.step += h.bend;
        if (h.x >= all)
            h.x = inRing(h.x);
        else if (h.x < 0)
            h.x = inRing(h.x);
    }
}

// The head of a piece, `in` frames after the piece began. head is where the frame of that moment is written.
Engine::Head Engine::headOf(const Piece& p, int32_t in, uint32_t head) const
{
    Head h;
    h.gain = p.gain;
    const int64_t one = heldNow_ ? loopStep_ : kOne;
    h.step = one * p.speed / 16;
    const uint32_t place = p.speed < 0 ? p.place + 16 : p.place; // the end of the last tick, for one that goes backwards
    if (heldNow_)
    {
        h.x = placeInLoop(static_cast<uint64_t>(place & kPlaces20) << 44);
        h.x = (h.x + kOne - kOne / 64) & ~(kOne - 1); // a piece begins with the first frame that is not before it, as in framesTo()
    }
    else
    {
        auto late = static_cast<uint32_t>(static_cast<double>(((p.at << 4) - place) & kPlaces20) * cycleFrames_ * (1.0 / (kPlaces20 + 1.0)) + 0.5);
        const int fast = p.turns != 0 ? 32 : p.speed < 0 ? -p.speed : p.speed;
        const uint32_t least = fast > 16 ? 17 : fast < 16 || p.stops != 0 ? 8 : 0; // what the kernel needs of what comes after
        late = late < least ? least : late;
        h.x = (static_cast<int64_t>(head) - in - static_cast<int64_t>(late)) * kOne; // often below 0
    }
    if (p.speed < 0)
        h.x -= kOne;
    if (p.stops != 0 || p.turns != 0)
    {
        const double frames = static_cast<double>(static_cast<int32_t>(p.ticks)) * realFrames_ * (1.0 / 65536.0);
        h.step = p.turns ? one * (p.speed < 0 ? -2 : 2) : h.step;
        h.bend = -static_cast<int64_t>(static_cast<double>(h.step) * (p.turns ? 2.0 : 1.0) / (frames > 1.0 ? frames : 1.0));
    }
    if (in > 0)
    {
        h.x += h.step * in + h.bend * in / 2 * (in - 1);
        h.step += h.bend * in;
    }
    h.x = inRing(h.x);
    return h;
}

// Whether a piece goes on where the one before it is. The song's clock and the host's rounding may move a loop by a frame.
bool Engine::goesOn(const Head& a, const Head& b) const
{
    if (a.step != b.step || a.bend != 0 || b.bend != 0 || a.gain != b.gain)
        return false;
    if (a.gain == 0.0f)
        return true;
    const int64_t all = static_cast<int64_t>(ringSize_) << 32;
    int64_t off = a.x - b.x;
    off = off < 0 ? -off : off;
    off = off > all / 2 ? all - off : off;
    return off <= (heldNow_ ? 2 * kOne : 0);
}

int32_t Engine::framesTo(uint32_t tick, uint32_t most) const
{
    const auto left = static_cast<uint32_t>(((static_cast<uint64_t>(tick) << 48) - phase_) >> 32);
    if (left >> 16 > most + 64) // it has gone by
        return 0;
    const double frames = std::min(static_cast<double>(left) * perPhase_ - 1.0 / 64, 1.0e9); // the clock is not exact to the last bit
    const auto whole = static_cast<int32_t>(frames);
    return whole + (static_cast<double>(whole) < frames);
}

// The piece is the one that plays from here on, and the next one is known.
void Engine::beginPiece(Piece p, uint32_t cycle) // by value: it often is coming_, which changes here
{
    piece_ = p;
    pieceCycle_ = cycle;
    const uint32_t after = (p.at + p.ticks) & 0xffff;
    coming_ = pieceAt(cutting_, after, cycle + (after == 0));
    until_ = std::max(framesTo(after, p.ticks), 1);
    const float shorter = 0.25f * static_cast<float>(static_cast<int32_t>(p.ticks < coming_.ticks ? p.ticks : coming_.ticks)) * static_cast<float>(realFrames_) * (1.0f / 65536.0f);
    const auto quarter = static_cast<int32_t>(shorter), splice = static_cast<int32_t>(spliceFrames_);
    fadeOf_ = splice < quarter ? splice : quarter;
    prepared_ = false;
}

// Shortly before the next piece begins: how it comes in. A piece at any speed forwards has its beginning at full level, and
// before that comes what was recorded before it. One that goes backwards begins with an end, and fades in.
void Engine::prepare(uint32_t head)
{
    prepared_ = true;
    nextStart_ = headOf(coming_, 0, heldNow_ ? 0 : head + static_cast<uint32_t>(until_));
    Head then = now_;
    then.x = inRing(now_.x + now_.step * until_);
    joined_ = goesOn(then, nextStart_);
    softly_ = ! joined_ && (nextStart_.step < 0 || until_ < fadeOf_);
    if (joined_ || softly_)
        return;
    next_ = nextStart_;
    next_.bend = 0;
    next_.step = heldNow_ ? loopStep_ : kOne;
    next_.x = inRing(nextStart_.x - next_.step * until_);
}

// ---- n frames ---------------------------------------------------------------------------------------------------

void Engine::cuts(float* wet, int n, uint32_t head)
{
    const uint64_t perFrame = step_ * 2;
    for (int i = 0; i < n;)
    {
        const bool comes = prepared_ && ! joined_ && ! softly_;
        if (cutStale_ && fadeOut_ == 0 && ! comes)
        {
            cutStale_ = false;
            const auto at = static_cast<uint32_t>(phase_ >> 48);
            const Piece p = pieceAt(cutting_, at, cycle_);
            const auto in = static_cast<uint32_t>((phase_ - (static_cast<uint64_t>(p.at) << 48)) >> 32);
            const Head h = headOf(p, static_cast<int32_t>(std::min(static_cast<double>(in) * perPhase_ + 1.0 / 64, 1.0e9)), head + static_cast<uint32_t>(i));
            beginPiece(p, cycle_);
            if (anew_)
                now_ = h;
            else if (! goesOn(now_, h))
            {
                old_ = now_;
                now_ = h;
                fadeOut_ = fadeOutOf_ = fadeOf_;
            }
            anew_ = false;
            continue;
        }
        if (! prepared_ && until_ <= fadeOf_)
        {
            prepare(head + static_cast<uint32_t>(i));
            continue;
        }
        int m = std::min(n - i, until_);
        if (! prepared_)
            m = std::min(m, until_ - fadeOf_);
        if (fadeOut_ != 0)
            m = std::min(m, fadeOut_);
        alignas(16) float other[2 * kChunk];
        float* const to = wet + 2 * i;
        hear(now_, to, m);
        if (fadeOut_ != 0)
        {
            hear(old_, other, m);
            const float step = 1.0f / static_cast<float>(fadeOutOf_ + 1);
            for (int k = 0; k < m; ++k)
                keep(to + 2 * k, plusTimes(pairOf(to + 2 * k), minus(pairOf(other + 2 * k), pairOf(to + 2 * k)), static_cast<float>(fadeOut_ - k) * step));
            fadeOut_ -= m;
        }
        if (comes)
        {
            hear(next_, other, m);
            const float step = 1.0f / static_cast<float>(fadeOf_ + 1);
            for (int k = 0; k < m; ++k)
                keep(to + 2 * k, plusTimes(pairOf(to + 2 * k), minus(pairOf(other + 2 * k), pairOf(to + 2 * k)), static_cast<float>(fadeOf_ + 1 - until_ + k) * step));
        }
        until_ -= m;
        i += m;
        const uint64_t before = phase_;
        phase_ += perFrame * static_cast<uint32_t>(m);
        cycle_ += phase_ < before;
        if (until_ > 0)
            continue;
        if (! prepared_)
            prepare(head + static_cast<uint32_t>(i));
        if (! joined_)
        {
            if (softly_)
            {
                old_ = now_;
                fadeOut_ = fadeOutOf_ = fadeOf_;
            }
            now_ = nextStart_;
        }
        beginPiece(coming_, pieceCycle_ + (coming_.at == 0));
    }
}

// The echoes of n frames that are about to be written. The left side comes from one place and the right from another.
void Engine::echoesTo(float* y, int n)
{
    const uint32_t* const m = memory_->tape;
    for (int side = 0; side < 2; ++side)
    {
        int64_t far = echoFar_[side];
        const int64_t goal = echoGoal_[side];
        if (far == goal && static_cast<uint32_t>(far) == 0)
        {
            uint32_t x = static_cast<uint32_t>(inRing((static_cast<int64_t>(head_) << 32) - far) >> 32);
            for (int i = 0; i < n;)
            {
                const uint32_t place = (ringBase_ + x) & kTapeMask;
                const uint32_t run = std::min(static_cast<uint32_t>(n - i), std::min(ringSize_ - x, kTape - place));
                readyTape(place, run);
                for (uint32_t k = 0; k < run; ++k)
                    y[2 * (i + static_cast<int>(k)) + side] = static_cast<float>(sideOf(m[place + k], side)) * (1.0f / kTapeScale);
                i += static_cast<int>(run);
                x = x + run == ringSize_ ? 0 : x + run;
            }
            continue;
        }
        // Like the head of a tape machine that somebody moves: the pitch bends on the way.
        Head h;
        alignas(16) float one[2];
        for (int i = 0; i < n; ++i)
        {
            const int64_t left = goal - far;
            int64_t move = left >> 11;
            constexpr int64_t kMost = kOne / 4 * 3, kLeast = kOne / 256;
            move = move > kMost ? kMost : move < -kMost ? -kMost : move;
            if (move < kLeast && move > -kLeast)
                move = left > kLeast ? kLeast : left < -kLeast ? -kLeast : left;
            far += move;
            h.x = inRing((static_cast<int64_t>(head_ + static_cast<uint32_t>(i)) << 32) - far);
            h.step = kOne - move;
            h.bend = move != 0; // through the kernel on the way, and as it is once it is there
            hear(h, one, 1);
            y[2 * i + side] = one[side];
        }
        echoFar_[side] = far;
    }
    if (leap_ == kLeap)
        keep(leapBy_, minus(pairOf(lastEcho_), pairOf(y)));
    for (int i = 0; i < n && leap_ > 0; ++i, --leap_)
        keep(y + 2 * i, plusTimes(pairOf(y + 2 * i), pairOf(leapBy_), static_cast<float>(leap_) * (1.0f / kLeap)));
    keep(lastEcho_, pairOf(y + 2 * n - 2));
}

void Engine::writeTape(const float* x, int n)
{
    uint32_t* const m = memory_->tape;
    Peak peak = peakOf(peak_);
    for (int i = 0; i < n;)
    {
        const uint32_t to = (ringBase_ + head_) & kTapeMask;
        const uint32_t run = std::min(static_cast<uint32_t>(n - i), std::min(ringSize_ - head_, kTape - to));
        readyTape(to, run);
        for (uint32_t k = 0; k < run; ++k, ++i)
        {
            Pair now = ceiling(pairOf(x + 2 * i));
            if (__builtin_expect(tapeOpening_ != 0, 0))
            {
                const float share = static_cast<float>(static_cast<int32_t>(tapeOpening_)) / static_cast<float>(static_cast<int32_t>(tapeOpeningOf_ + 1));
                now = plusTimes(now, minus(sound(m[to + k]), now), share);
                --tapeOpening_;
            }
            putWord(m + to + k, word(now, peak));
        }
        head_ += run;
        if (head_ < ringSize_)
            continue;
        // The ring that was held is full of what is new: straight on from here. An echo that is longer than it comes from
        // somewhere else now.
        if (ringSize_ != kTape)
        {
            leap_ = static_cast<uint32_t>(std::max(echoFar_[0], echoFar_[1]) >> 32) + 32 > ringSize_ ? kLeap : 0;
            ringSize_ = kTape;
        }
        else
            head_ = 0;
    }
    keep(peak_, peak);
}

// How many of n frames can go through all of it together
int Engine::together(int n)
{
    const bool hold = held();
    if (hold != heldNow_)
    {
        if (! writing_)
            willWrite();
        if (hold)
            holdTape();
        else
            letGoTape();
        showLoop();
        if (! writing_ && ! carry_)
            wroteLast();
    }
    if (heldNow_ || ringSize_ == kTape)
        return n;
    // In a ring, a stretch ends where the ring does. An echo that is longer than it may come from right where it writes.
    if (controls.echo != 0 && static_cast<uint32_t>(std::max(echoFar_[0], echoFar_[1]) >> 32) + 2 * kChunk + 32 > ringSize_)
        return 1;
    return std::min(n, static_cast<int>(std::min(ringSize_ - head_, static_cast<uint32_t>(kChunk))));
}

REENCODE_NOINLINE void Engine::framesClear(const float* inL, const float* inR, float* outL, float* outR, int n)
{
    const int place = absOf(knobFilter_) < kFilterDead ? static_cast<int>(kPlaceOff) : controls.place;
    alignas(16) float in[2 * kChunk], wet[2 * kChunk], bass[2 * kChunk], line[2 * kChunk], echo[2 * kChunk];
    const auto through = [&](float* x, int where) {
        if (place == where)
        {
            Filter::Now filter = filter_.now();
            for (int i = 0; i < n; ++i)
                keep(x + 2 * i, filter.run(pairOf(x + 2 * i)));
            filter_.keep(filter);
        }
        if (dirtAt_ == where)
            coarse(x, n);
    };

    const bool splits = gather(inL, inR, in, bass, n);

    // Into the memory
    {
        Glide gain(*this, kGain);
        for (int i = 0; i < n; ++i)
            keep(line + 2 * i, times(pairOf(in + 2 * i), gain.next()));
        through(line, kPlaceIn);
        if (controls.limiter)
            for (int i = 0; i < n; ++i)
                keep(line + 2 * i, limiter_.run(pairOf(line + 2 * i)));
        Pair most = both(0.0f);
        for (int i = 0; i < n; ++i)
            most = reencode::most(most, absOf(pairOf(line + 2 * i)));
        store(meterIn_, vmax(load(meterIn_), four(most, most)));
    }
    if (! heldNow_)
    {
        if (controls.echo != 0 && (echoLevel_ != 0.0f || echoStep_ != 0.0f))
        {
            echoesTo(echo, n);
            Pair low = pairOf(echo_);
            for (int i = 0; i < n; ++i)
            {
                Pair y = pairOf(echo + 2 * i);
                if (controls.flip)
                    y = crossed(y);
                low = plusTimes(low, minus(y, low), echoThin_);
                keep(echo + 2 * i, minus(y, low));
            }
            keep(echo_, low);
            through(echo, kPlaceFeedback);
            const bool hush = hush_;
            float level = echoLevel_;
            for (int i = 0; i < n; ++i)
            {
                Pair y = times(pairOf(echo + 2 * i), level);
                level += echoStep_;
                if (hush) // or rounding would keep the last steps of an echo for ever
                {
                    const Pair less = both(0.55f / kTapeScale);
                    y = plus(reencode::most(minus(y, less), both(0.0f)), least(plus(y, less), both(0.0f)));
                }
                keep(line + 2 * i, plus(pairOf(line + 2 * i), y));
            }
            echoLevel_ = level;
        }
        const auto bin = static_cast<uint32_t>(phase_ >> 57);
        if (bin != bin_)
        {
            const bool follows = bin_ < kBins && ((bin_ + 1) & (kBins - 1)) == bin;
            leaveTapeBin(true);
            bin_ = bin;
            binWhole_ = follows;
        }
        // In a ring that was held, a piece may read just in front of what is written, so there it goes frame by frame.
        const int stretch = ringSize_ != kTape ? 1 : n;
        for (int i = 0; i < n; i += stretch)
        {
            const uint32_t first = head_;
            writeTape(line + 2 * i, stretch);
            cuts(wet + 2 * i, stretch, first);
        }
        sinceLoud_ = largest(peak_) != 0 ? 0 : sinceLoud_ < (1u << 30) ? sinceLoud_ + static_cast<uint32_t>(n) : sinceLoud_;
    }

    if (heldNow_)
        cuts(wet, n, 0);
    else
        showLoop();
    if (shadow_ && shadowLeft_ > 0)
        recordClear(wet, n);
    const auto at = static_cast<uint32_t>(phase_ >> 48);
    const uint32_t read = placeIn(piece_, at);
    last_ = at;
    view_.write.store(at, std::memory_order_relaxed);
    view_.readLeft.store(read, std::memory_order_relaxed);
    view_.readRight.store(read, std::memory_order_relaxed);
    view_.cycle.store(cycle_, std::memory_order_relaxed);
    view_.lamps[0].store(static_cast<uint16_t>(0x8000u >> (at >> 13) | at >> 8), std::memory_order_relaxed);
    view_.lamps[1].store(static_cast<uint16_t>((read >> 4) & 0xff00), std::memory_order_relaxed);
    through(wet, kPlaceOut);
    {
        Glide level(*this, kOut);
        Pair most = both(0.0f);
        for (int i = 0; i < n; ++i)
        {
            const Pair x = times(pairOf(wet + 2 * i), level.next());
            most = reencode::most(most, absOf(x));
            keep(wet + 2 * i, ceiling(x));
        }
        store(meterOut_, vmax(load(meterOut_), four(most, most)));
    }
    for (int i = 0; i < n; ++i)
        duckAmount_ += duckStep_; // of the echoes, one by one as elsewhere
    join(wet, n);
    if (at_[kMix] != 1.0f || pace_[kMix] != 0.0f)
    {
        Glide mix(*this, kMix);
        for (int i = 0; i < n; ++i)
        {
            const Pair d = pairOf(in + 2 * i);
            keep(wet + 2 * i, plusTimes(d, minus(pairOf(wet + 2 * i), d), mix.next()));
        }
    }
    giveOut(wet, splits ? bass : nullptr, outL, outR, n);
}

// The two knobs that take something away, and the filters that go with the second
void Engine::coarse(float* x, int n)
{
    const bool smooth = smoothAt_ != 0.0f && clear_;
    if (smooth)
    {
        Filter::Now filter = before_.now();
        for (int i = 0; i < n; ++i)
            keep(x + 2 * i, filter.run(pairOf(x + 2 * i)));
        before_.keep(filter);
    }
    for (int i = 0; i < n; ++i)
        keep(x + 2 * i, crush_.run(pairOf(x + 2 * i)));
    if (smooth)
    {
        Filter::Now filter = behind_.now();
        for (int i = 0; i < n; ++i)
            keep(x + 2 * i, filter.run(pairOf(x + 2 * i)));
        behind_.keep(filter);
    }
}

// One cycle of what plays, for a bounce. It begins wherever the clock is, and is as long as the ring will be.
void Engine::recordClear(const float* wet, int n)
{
    Memory& m = *shadow_;
    if (shadowLeft_ == shadowAll_)
    {
        m.loopFrom.store(0, std::memory_order_relaxed);
        m.loopLong.store(static_cast<uint32_t>(shadowAll_), std::memory_order_relaxed);
        m.loopPhase.store(static_cast<uint32_t>((phase_ - step_ * 2 * static_cast<uint32_t>(n)) >> 32), std::memory_order_relaxed);
        for (uint16_t& loud : m.tapeLoud)
            loud = 0;
    }
    for (int i = 0; i < n && shadowLeft_ > 0; ++i, --shadowLeft_)
    {
        alignas(8) int32_t loud[2] = {};
        Peak peak = peakOf(loud);
        const int at = shadowAll_ - shadowLeft_;
        m.tape[at] = word(pairOf(wet + 2 * i), peak);
        keep(loud, peak);
        const uint32_t place = m.loopPhase.load(std::memory_order_relaxed) + static_cast<uint32_t>(at) * shadowTurn_;
        uint16_t& bin = m.tapeLoud[place >> 25];
        bin = static_cast<uint16_t>(largest(loud) > bin ? largest(loud) : bin);
    }
}

// How fast the ring goes round, against how it was recorded
void Engine::turnLoop()
{
    const double turn = static_cast<double>(ringSize_) / realFrames_;
    auto step = static_cast<int64_t>(static_cast<uint32_t>((turn < 15.0 ? turn : 15.0) * 268435456.0 + 0.5)) << 4;
    // A ring is a whole number of frames, and a cycle is not. Once the two are two frames apart, a piece begins anew.
    if (const double off = static_cast<double>(ringSize_) - realFrames_; off < 1.0 && off > -1.0)
        step = kOne;
    if (step != loopStep_)
    {
        const double more = static_cast<double>(step) / static_cast<double>(loopStep_);
        for (Head* h : {&now_, &next_, &nextStart_, &old_})
        {
            const auto turned = [&](int64_t v) { return v == loopStep_ ? step : v == -loopStep_ ? -step : static_cast<int64_t>(static_cast<double>(v) * more); };
            h->step = turned(h->step);
            h->bend = static_cast<int64_t>(static_cast<double>(h->bend) * more * more);
        }
    }
    loopStep_ = step;
}

// Every 16 frames
void Engine::followClear()
{
    const double perBeat = controls.sync != kSyncOff ? cycleFrames_ / beats_ : perFrame_ > 1.0e-9 ? 1.0 / perFrame_ : 0.5 * static_cast<double>(rate2_);
    double late = kEchoBeats[controls.echo] * perBeat;
    while (late > kTape - 4096)
        late *= 0.5;
    const auto whole = [](double frames) { return static_cast<int64_t>(static_cast<int32_t>((frames < 64.0 ? 64.0 : frames) + 0.5)) << 32; };
    // The host's beat is rounded, and so is what a tempo comes to: less than a frame is no move.
    const int64_t to[2] = {whole(late), controls.flip ? whole(late * kEchoBeside[controls.echo]) : whole(late)};
    for (int side = 0; side < 2; ++side)
    {
        const int64_t off = to[side] - echoGoal_[side];
        if (off > kOne || off < -kOne || jump_)
            echoGoal_[side] = to[side];
        if (jump_ || echoFar_[side] == 0)
            echoFar_[side] = echoGoal_[side];
    }
    spliceFrames_ = static_cast<uint32_t>(static_cast<float>(spliceSeconds(static_cast<double>(controls.splice))) * rate2_);
    echoThin_ = 1.0f - powerOfTwo(-9.0647203f * 60.0f / rate2_);
    const float level = (controls.invert ? -controls.feedback : controls.feedback) * (1.0f - duckAmount_ - duckStep_ * kChunk);
    if (jump_)
        echoLevel_ = level;
    echoStep_ = (level - echoLevel_) * (1.0f / kChunk);
    if (absOf(level - echoLevel_) < 1.0e-6f)
        echoStep_ = 0.0f;

    if (heldNow_)
        turnLoop();
    if (! cutStale_ && ! prepared_)
    {
        const uint32_t after = (piece_.at + piece_.ticks) & 0xffff;
        until_ = std::max(framesTo(after, piece_.ticks), 1);
    }
    for (int i = 0; i < 4 && tapeStale_ != 0; ++i)
    {
        sweep_ = (sweep_ + 1) % kTapeBins;
        if (memory_->tapeStale[sweep_].load(std::memory_order_relaxed))
        {
            freshTape(static_cast<uint32_t>(sweep_));
            if (carry_)
                break; // that is more work
        }
    }
    if (carry_ && tapeStale_ == 0)
        carried();
}

// ---- For the main thread ----------------------------------------------------------------------------------------

bool Memory::readLoop(std::vector<uint32_t>& to, uint32_t& phase) const
{
    const uint32_t before = edition.load(std::memory_order_acquire);
    const uint32_t from = loopFrom.load(std::memory_order_relaxed) & kTapeMask, frames_ = std::min(loopLong.load(std::memory_order_relaxed), static_cast<uint32_t>(kTape));
    phase = loopPhase.load(std::memory_order_relaxed);
    to.resize(frames_);
    for (uint32_t i = 0; i < frames_;)
    {
        const uint32_t place = (from + i) & kTapeMask, end = std::min(frames_ - i, kTapeBin - place % kTapeBin);
        const bool empty = tapeStale[place / kTapeBin].load(std::memory_order_acquire);
        for (uint32_t k = 0; k < end; ++k)
            to[i + k] = empty ? 0 : __atomic_load_n(tape + place + k, __ATOMIC_RELAXED);
        i += end;
    }
    std::atomic_thread_fence(std::memory_order_acquire);
    return before % 2 == 0 && edition.load(std::memory_order_relaxed) == before;
}

void Memory::measureTape()
{
    for (uint16_t& loud_ : tapeLoud)
        loud_ = 0;
    const uint32_t long_ = loopLong.load(std::memory_order_relaxed), phase = loopPhase.load(std::memory_order_relaxed), turn = long_ ? ~0u / long_ : 0;
    for (uint32_t i = 0; i < long_; ++i)
    {
        uint16_t& most = tapeLoud[(phase + i * turn) >> 25];
        for (const int32_t x : {sideOf(tape[i], 0), sideOf(tape[i], 1)})
            most = std::max(most, static_cast<uint16_t>(x < 0 ? -x : x));
    }
}

} // namespace reencode
