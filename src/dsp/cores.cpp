// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// The cores beside the first one. Each gives the same thirty-two bits another meaning; the memory, the clock, the converter
// and everything analog stay as they are. What the numbers mean for the player is in words.cpp and in the README.
//
// Everything here goes by the ticks since the start (turns_, cycle_ and the place), so that a song sounds the same each time.
#include "tick.h"

#include <initializer_list>

namespace reencode
{

namespace
{
constexpr float kPart32 = 1.0f / 4294967296.0f;

// Four sines from phases of 32 bits, right to about 0.1 %.
REENCODE_INLINE F4 sines(U4 phases)
{
    const F4 x = part31(phases);
    const F4 y = splat(4.0f) * x * (splat(1.0f) - vabs(x));
    return y * plusTimes(splat(0.775f), splat(0.225f), vabs(y));
}

// A mouth is louder at its formants, and the buzz where its pulses are, than the sound that goes in. The loop takes that much
// less, measured with all mouths, so that feedback below 100 % ends here too.
constexpr float kMouthLoop[2][5] = {{1.0f, 0.57f, 0.47f, 0.39f, 0.57f}, {0.31f, 0.29f, 0.19f, 0.66f, 0.24f}};
// 1 / sqrt(n)
constexpr float kRoots[17] = {0.0f,        1.0f,        0.70710678f, 0.57735027f, 0.5f,        0.44721360f, 0.40824829f, 0.37796447f, 0.35355339f,
                              0.33333333f, 0.31622777f, 0.30151134f, 0.28867513f, 0.27735010f, 0.26726124f, 0.25819889f, 0.25f};
// Echoes that share no divisor, for a room.
constexpr uint16_t kRoom[16] = {131, 317, 547, 839, 1171, 1531, 1933, 2371, 2833, 3343, 3877, 4451, 5051, 5683, 6353, 7043};

// Three formants in Hz and how loud each is; the averages that phonetics books give for men, and noise bands for s and sh.
struct Shape
{
    uint16_t hertz[3];
    uint8_t loud[3]; // of 100
};
constexpr Shape kShapes[16] = {
    {{500, 1500, 2500}, {0, 0, 0}},      // closed
    {{730, 1090, 2440}, {100, 70, 25}},  // ah
    {{660, 1720, 2410}, {100, 60, 35}},  // ae
    {{640, 1190, 2390}, {100, 60, 25}},  // uh
    {{570, 840, 2410}, {100, 80, 15}},   // aw
    {{530, 1840, 2480}, {100, 55, 40}},  // eh
    {{490, 1350, 1690}, {100, 60, 50}},  // er
    {{390, 1990, 2550}, {100, 50, 40}},  // ih
    {{270, 2290, 3010}, {100, 45, 45}},  // ee
    {{440, 1020, 2240}, {100, 55, 15}},  // oo
    {{300, 870, 2240}, {100, 45, 10}},   // uu
    {{360, 1300, 2700}, {70, 25, 15}},   // l
    {{250, 1000, 2200}, {55, 8, 5}},     // m
    {{250, 1700, 2600}, {55, 14, 8}},    // n
    {{4500, 6500, 8500}, {55, 80, 70}},  // s
    {{2300, 3600, 5200}, {60, 80, 50}},  // sh
};
} // namespace

uint32_t ringRate(int high) { return static_cast<uint32_t>(262144.0f * powerOfTwo(static_cast<float>(high & 0x7f) * (1.0f / 12.0f))); }

namespace
{
static REENCODE_INLINE int32_t absolute(int32_t x) { return x < 0 ? -x : x; }
static REENCODE_INLINE uint32_t placeOf(const Piece& p, uint32_t at)
{
    int32_t in = static_cast<int16_t>(at - p.at);
    int32_t speed = absolute(p.speed);
    // Before its turn, a piece that goes backwards comes up to where it will turn round, and a slow one goes as fast
    // as the clock. What lies ahead of that may not be recorded yet.
    if (in < 0)
    {
        in = p.speed < 0 ? -in : in;
        speed = speed < 16 ? 16 : speed;
    }
    int32_t way = in * 16;
    if (p.stops && in > 0)
        way = in < 1 << p.stops ? way - static_cast<int32_t>((static_cast<uint32_t>(in) * static_cast<uint32_t>(in)) >> (p.stops - 3)) : 8 << p.stops;
    else if (p.turns && in > 0) // out at twice the speed, and back
        way = in * 32 - static_cast<int32_t>((static_cast<uint32_t>(in) * static_cast<uint32_t>(in)) >> (p.turns - 5));
    else
        way = in * speed;
    return (p.place + static_cast<uint32_t>(p.speed < 0 ? -way : way)) & kPlaces20;
}
} // namespace

struct Engine::Cores
{
    // A place so far behind the clock, whichever way that goes.
    static REENCODE_INLINE uint32_t behind(const Engine& e, uint32_t at, uint32_t ticks) { return (e.reversed_ ? at + ticks : at - ticks) & 0xffff; }
    static REENCODE_INLINE void show(Engine& e, uint32_t left, uint32_t right, uint32_t one, uint32_t two)
    {
        e.view_.readLeft.store(left & kPlaces20, std::memory_order_relaxed);
        e.view_.readRight.store(right & kPlaces20, std::memory_order_relaxed);
        e.view_.cycle.store(e.cycle_, std::memory_order_relaxed);
        e.view_.lamps[0].store(static_cast<uint16_t>(one), std::memory_order_relaxed);
        e.view_.lamps[1].store(static_cast<uint16_t>(two), std::memory_order_relaxed);
    }

    // ---- BIT --------------------------------------------------------------------------------------------------------
    // The word of a sample: the sign as bit 11, and how large it is below. Silence stays silence, whatever the bits say.
#if REENCODE_NEON
    // Both sides at once
    struct Word
    {
        uint32x2_t v;
    };
    static REENCODE_INLINE uint32x2_t dup(uint32_t x) { return vdup_n_u32(x); }
    static REENCODE_INLINE Word sampleOf(const uint32_t* m, uint32_t left, uint32_t right) { return {vreinterpret_u32_s32(frameAt(m, left, right))}; }
    static REENCODE_INLINE Word sides(uint32_t left, uint32_t right) { return {vset_lane_u32(right, dup(left), 1)}; }
    static REENCODE_INLINE Word same(uint32_t x) { return {dup(x)}; }
    static REENCODE_INLINE Word bothOf(Word a, Word b) { return {vand_u32(a.v, b.v)}; }
    static REENCODE_INLINE Word anyOf(Word a, Word b) { return {vorr_u32(a.v, b.v)}; }
    static REENCODE_INLINE Word oneOf(Word a, Word b) { return {veor_u32(a.v, b.v)}; }
    static REENCODE_INLINE Word minusWord(Word a, Word b) { return {vsub_u32(a.v, b.v)}; }
    static REENCODE_INLINE Word toWord(Word x)
    {
        const int32x2_t v = vreinterpret_s32_u32(x.v);
        return {vorr_u32(vand_u32(vshr_n_u32(x.v, 20), dup(0x800)), vreinterpret_u32_s32(vmin_s32(vabs_s32(v), vdup_n_s32(2047))))};
    }
    static REENCODE_INLINE Word toSample(Word w)
    {
        const uint32x2_t below = vtst_u32(w.v, dup(0x800));
        return {vsub_u32(veor_u32(vand_u32(w.v, dup(0x7ff)), below), below)};
    }
    // Back to twelve bits as an overflow leaves them.
    static REENCODE_INLINE Word wrapped(Word x) { return {vreinterpret_u32_s32(vshr_n_s32(vreinterpret_s32_u32(vshl_n_u32(x.v, 20)), 20))}; }
    static REENCODE_INLINE Word by256(Word x, int32_t factor) { return {vreinterpret_u32_s32(vshr_n_s32(vmul_n_s32(vreinterpret_s32_u32(x.v), factor), 8))}; }
    static REENCODE_INLINE Word unlessSilent(Word w, Word x) { return {vand_u32(w.v, vtst_u32(x.v, x.v))}; }
    static REENCODE_INLINE uint32_t leftOf(Word w) { return vget_lane_u32(w.v, 0); }
    static REENCODE_INLINE Pair soundOf(Word x) { return played(vreinterpret_s32_u32(x.v)); }
#else
    struct Word
    {
        uint32_t l, r;
    };
    template <class F> static REENCODE_INLINE Word each(Word a, F f) { return {f(a.l), f(a.r)}; }
    static REENCODE_INLINE Word sampleOf(const uint32_t* m, uint32_t left, uint32_t right) { return {static_cast<uint32_t>(sideOf(m[left], 0)), static_cast<uint32_t>(sideOf(m[right], 1))}; }
    static REENCODE_INLINE Word sides(uint32_t left, uint32_t right) { return {left, right}; }
    static REENCODE_INLINE Word same(uint32_t x) { return {x, x}; }
    static REENCODE_INLINE Word bothOf(Word a, Word b) { return {a.l & b.l, a.r & b.r}; }
    static REENCODE_INLINE Word anyOf(Word a, Word b) { return {a.l | b.l, a.r | b.r}; }
    static REENCODE_INLINE Word oneOf(Word a, Word b) { return {a.l ^ b.l, a.r ^ b.r}; }
    static REENCODE_INLINE Word minusWord(Word a, Word b) { return {a.l - b.l, a.r - b.r}; }
    static REENCODE_INLINE Word toWord(Word w)
    {
        return each(w, [](uint32_t v) {
            const auto x = static_cast<int32_t>(v);
            const int32_t size = x < 0 ? -x : x;
            return static_cast<uint32_t>(size > 2047 ? 2047 : size) | (x < 0 ? 0x800u : 0u);
        });
    }
    static REENCODE_INLINE Word toSample(Word w)
    {
        return each(w, [](uint32_t v) { return v & 0x800 ? 0u - (v & 0x7ff) : v & 0x7ff; });
    }
    static REENCODE_INLINE Word wrapped(Word w)
    {
        return each(w, [](uint32_t v) { return ((v + 2048) & 0xfff) - 2048; });
    }
    static REENCODE_INLINE Word by256(Word w, int32_t factor)
    {
        return each(w, [factor](uint32_t v) { return static_cast<uint32_t>((static_cast<int32_t>(v) * factor) >> 8); });
    }
    static REENCODE_INLINE Word unlessSilent(Word w, Word x) { return {x.l ? w.l : 0, x.r ? w.r : 0}; }
    static REENCODE_INLINE uint32_t leftOf(Word w) { return w.l; }
    static REENCODE_INLINE Pair soundOf(Word w)
    {
        return times(pairOf(static_cast<float>(static_cast<int32_t>(w.l)), static_cast<float>(static_cast<int32_t>(w.r))), 1.0f / kFullScale);
    }
#endif
    template <int one, int two> struct Bit : WritesInput
    {
        static constexpr bool kSparse = false;
        Engine& e;
        const uint32_t* const m;
        const uint32_t first, second, awayLeft, awayRight;
        uint32_t left = 0, right = 0;
        Word heard = same(0), after1 = same(0), after2 = same(0); // the last sample, and what the lamps show

        Bit(Engine& engine, const uint32_t* memory)
            : e(engine), m(memory), first(e.words_[0] & 0xfff), second(e.words_[1] & 0xfff), awayLeft(e.away_[0]), awayRight(e.away_[1])
        {
        }
        template <bool usual> REENCODE_INLINE Pair now(uint32_t at)
        {
            left = usual ? (at - awayLeft) & 0xffff : behind(e, at, awayLeft);
            right = usual ? (at - awayRight) & 0xffff : behind(e, at, awayRight);
            REENCODE_FRESH(e, left, right);
            const Word x = sampleOf(m, left, right);
            Word w = toWord(one == kMul ? wrapped(by256(x, static_cast<int32_t>(first))) : x);
            if (one == kAnd)
                w = bothOf(w, same(~first));
            else if (one == kOsc)
            {
                if (at >> 12 != e.stepOf_) // the marked bits go one place to the left with each sixteenth
                {
                    e.stepOf_ = at >> 12;
                    const uint32_t by = e.stepOf_ % 12;
                    e.bitMask_ = (first << by | first >> (12 - by)) & 0xfff;
                }
                w = bothOf(w, same(~e.bitMask_));
            }
            else if (one == kRnd)
            {
                const uint32_t random = hash(e.cycle_ << 16 | at);
                w = oneOf(w, bothOf(sides(random, random >> 16), same(first)));
            }
            after1 = w;
            if (two == kOr)
                w = anyOf(w, same(second));
            else if (two == kXor)
                w = oneOf(w, same(second));
            else if (two == kMsk)
            {
                if (second >> (11 - (at >> 13)) & 1)
                {
                    const uint32_t kept = second & 15;
                    w = bothOf(w, same(kept >= 11 ? 0xfffu : ~((1u << (11 - kept)) - 1)));
                }
            }
            else if (two == kSub)
                w = toWord(wrapped(minusWord(toSample(w), same(second))));
            w = unlessSilent(w, x);
            heard = x;
            after2 = w;
            return soundOf(toSample(w));
        }
        REENCODE_INLINE void done(uint32_t, uint32_t) { show(e, left << 4, right << 4, leftOf(unlessSilent(after1, heard)), leftOf(after2)); }
    };

    // ---- SEQ --------------------------------------------------------------------------------------------------------
    struct Seq : WritesInput
    {
        static constexpr bool kSparse = false;
        Engine& e;
        const uint32_t* const m;
        uint32_t read = 0;

        Seq(Engine& engine, const uint32_t* memory) : e(engine), m(memory) {}
        template <bool usual> REENCODE_INLINE Pair now(uint32_t at)
        {
            const uint32_t step = at >> 13, in = at & 0x1fff, start = at & 0xe000;
            if ((step | (e.cycle_ << 3 & kKnown)) != e.stepOf_)
                e.newStep(step);
            uint32_t place = at << 4;
            switch (e.doing_)
            {
            case 0: break;
            case 1: read = place; return pairOf(0.0f, 0.0f);
            case 2: place = (at ^ 0x1fff) << 4; break;
            case 3: place = (start << 4) + (in << 3); break;
            case 4: place = (start | (in * 2 & 0x1fff)) << 4; break;
            case 5: place = (start | (in & 0xfff)) << 4; break;
            case 6: place = (start | (in & 0x7ff)) << 4; break;
            case 7: place = (start | (in & 0x3ff)) << 4; break;
            default: place = (static_cast<uint32_t>(e.doing_ & 7) << 13 | in) << 4; break;
            }
            read = place;
            REENCODE_FRESH(e, place >> 4, (place >> 4) + 1);
            return get(m, place);
        }
        REENCODE_INLINE void done(uint32_t at, uint32_t)
        {
            const uint32_t lamps = 0xf0000000u >> (4 * (at >> 13));
            show(e, read, read, lamps >> 16, lamps & 0xffff);
        }
    };

    // ---- TAP --------------------------------------------------------------------------------------------------------
    struct Tap : WritesInput
    {
        static constexpr bool kSparse = true;
        Engine& e;
        const uint32_t* const m;

        Tap(Engine& engine, const uint32_t* memory) : e(engine), m(memory) {}
        template <bool usual, bool backwards> REENCODE_INLINE int32_t sum(uint32_t at, int side) const
        {
            // An echo and the next one: in a room, every second one is upside down.
            int32_t all = 0, others = 0;
            const uint32_t* tap = e.taps_[side];
            const auto echo = [&]() REENCODE_LAMBDA {
                const uint32_t place = (backwards ? at + *tap++ : at - *tap++) & 0xffff;
                REENCODE_FRESH(e, place);
                return sideOf(m[place], side);
            };
            int n = e.tapCount_[side];
            for (; n >= 2; n -= 2)
            {
                all += echo();
                others += echo();
            }
            if (n)
                all += echo();
            return e.room_[side] ? all - others : all + others;
        }
        template <bool usual> REENCODE_INLINE Pair now(uint32_t at)
        {
            const bool backwards = ! usual && e.reversed_;
            const int32_t l = backwards ? sum<usual, true>(at, 0) : sum<usual, false>(at, 0), r = backwards ? sum<usual, true>(at, 1) : sum<usual, false>(at, 1);
            return twelve(pairOf(static_cast<float>(l) * e.tapGain_[0], static_cast<float>(r) * e.tapGain_[1]));
        }
        REENCODE_INLINE void done(uint32_t at, uint32_t) { show(e, at << 4, at << 4, 0, 0); }
    };

    // ---- RNG --------------------------------------------------------------------------------------------------------
    template <int one, int two> struct Rng : WritesInput
    {
        static constexpr bool kSparse = false;
        static constexpr bool kFirst = one != 0, kSecond = two == 1 || two == 3, kBent = kFirst && one != 4 && two == 2;
        Engine& e;
        const uint32_t* const m;
        const uint32_t backLeft, backRight;
        const uint32_t apart, apart2; // of the right side: a quarter of a turn, or nothing
        const U4 rates;
        U4 turns; // left and right of the first, then of the second
        const F4 depth, still;
        const float bend;
        uint64_t noise;
        uint32_t left = 0, right = 0;

        Rng(Engine& engine, const uint32_t* memory)
            : e(engine), m(memory), backLeft(behind(0)), backRight(behind(1)), apart(e.controls.high1 & 0x80 ? 1u << 30 : 0),
              apart2(kSecond && e.controls.high2 & 0x80 ? 1u << 30 : 0), rates(four(rateOf(0), rateOf(0), rateOf(1), rateOf(1))),
              turns(four(partOf(0), partOf(0) + apart, partOf(1), partOf(1) + apart2)), depth(depths(e.depthOf_[0], e.depthOf_[1])),
              still(stills(e.depthOf_[0], e.depthOf_[1])), bend(e.depthOf_[1]), noise(e.turns_[0])
        {
        }
        REENCODE_INLINE uint32_t behind(int side) const { return e.reversed_ ? 0u - (e.back_[side] >> 4) : e.back_[side] >> 4; }
        REENCODE_INLINE uint32_t rateOf(int i) const { return static_cast<uint32_t>(e.turnRate_[i]); }
        REENCODE_INLINE uint32_t partOf(int i) const { return static_cast<uint32_t>(e.turns_[i]); }
        // AM goes from nothing to all of it, RING through nothing and upside down.
        static REENCODE_INLINE F4 depths(float a, float b) { return four(both(a), both(two == 1 ? b : 0.5f * b)); }
        static REENCODE_INLINE F4 stills(float a, float b) { return four(both(1.0f - a), both(two == 1 ? 1.0f - b : 1.0f - 0.5f * b)); }

        template <bool usual> REENCODE_INLINE Pair now(uint32_t at)
        {
            left = right = at;
            if (two == kSub)
            {
                left = (at - backLeft) & 0xffff;
                right = (at - backRight) & 0xffff;
            }
            REENCODE_FRESH(e, left, right, left + 1, right + 1);
            const Pair x = two == kSub ? getWhole(m, left, right) : getWhole(m, at);
            turns = turns + rates;
            F4 wave = splat(0.0f);
            if (one == 1 || kSecond || kBent)
                wave = sines(turns);
            U4 phases = turns;
            if (kBent) // the second bends the first, by up to two turns
                phases = turns + timesFour(wholeSigned(four(high(wave), high(wave)) * splat(bend) * splat(2147480000.0f)));
            Pair gain = both(1.0f);
            if (kFirst)
            {
                F4 first = wave;
                if (one == 1 && kBent)
                    first = sines(phases);
                else if (one == 2)
                    first = minusTimes(splat(1.0f), splat(4.0f), vabs(part32(phases)));
                else if (one == 3)
                    first = signOne(phases);
                else if (one == 4)
                {
                    noise += rateOf(0);
                    if ((static_cast<uint32_t>(noise >> 32) & kKnown) != e.sampledOf_)
                    {
                        e.sampledOf_ = static_cast<uint32_t>(noise >> 32) & kKnown;
                        const uint32_t any = hash(e.sampledOf_);
                        e.sampled_[0] = static_cast<float>(static_cast<int32_t>(any & 0xffff) - 32768) * (1.0f / 32768.0f);
                        e.sampled_[1] = apart ? static_cast<float>(static_cast<int32_t>(any >> 16) - 32768) * (1.0f / 32768.0f) : e.sampled_[0];
                    }
                    first = four(pairOf(e.sampled_), both(0.0f));
                }
                gain = plusTimes(low(still), low(depth), low(first));
            }
            if (kSecond)
            {
                const Pair second = plusTimes(high(still), high(depth), high(wave));
                gain = kFirst ? times(gain, second) : second;
            }
            return twelve(times(x, gain));
        }
        REENCODE_INLINE void done(uint32_t, uint32_t ticks)
        {
            for (int i = 0; i < 2; ++i)
                e.turns_[i] += static_cast<uint64_t>(ticks) * rateOf(i);
            show(e, left << 4, right << 4, one ? 0x8000u >> (partOf(0) >> 28) : 0, two && two != kSub ? 0x8000u >> (partOf(1) >> 28) : 0);
        }
    };

    // ---- PIT --------------------------------------------------------------------------------------------------------
    // Two grains, each half a grain after the other, that move away from the clock or towards it. A smooth window hides
    // where each one begins.
    template <bool two> struct Pit : WritesInput
    {
        static constexpr bool kSparse = false;
        Engine& e;
        const uint32_t* const m;
        const uint32_t rate;
        uint64_t turns;       // when a grain last began, or this core
        uint32_t phase, last; // where the first grain is, and the tick before
        F4 from, way;         // left and right of the first grain, then of the second
        uint32_t left = 0, right = 0;

        Pit(Engine& engine, const uint32_t* memory) : e(engine), m(memory), rate(static_cast<uint32_t>(e.turnRate_[0])), turns(e.turns_[0]), phase(static_cast<uint32_t>(turns))
        {
            const bool known = grain(turns, 0) == e.grainOf_[0] && grain(turns, 1) == e.grainOf_[1];
            last = known ? phase : ~(phase + rate); // as if one began now
            take();
        }
        static REENCODE_INLINE uint32_t grain(uint64_t turns, uint32_t which) { return static_cast<uint32_t>((turns + (which ? 0x80000000u : 0u)) >> 32) & kKnown; }
        REENCODE_INLINE void take()
        {
            from = load(e.grainFrom_[0]);
            way = load(e.grainWay_[0]);
        }
        // Each grain begins where the phase of the other one is half way.
        REENCODE_NOINLINE static uint64_t begin(Engine& e, uint64_t turns, uint32_t phase)
        {
            turns += static_cast<uint32_t>(phase - static_cast<uint32_t>(turns)); // less than a turn ago
            for (int i = 0; i < 2; ++i)
                if (grain(turns, static_cast<uint32_t>(i)) != e.grainOf_[i])
                    e.newGrain(i, grain(turns, static_cast<uint32_t>(i)));
            return turns;
        }
        template <bool usual> REENCODE_INLINE Pair now(uint32_t at)
        {
            phase += rate;
            if (__builtin_expect(static_cast<int32_t>(phase ^ last) < 0, 0))
            {
                turns = begin(e, turns, phase);
                take();
            }
            last = phase;
            const uint32_t other = phase + 0x80000000u;
            const U4 phases = four(phase, phase, other, other);
            const U4 away = whole(plusTimes(from, way, upper24(phases))), base = fourOf(at << 4);
            alignas(16) uint32_t place[4];
            put(place, (! usual && e.reversed_ ? base + away : base - away) & fourOf(kPlaces20));
            left = place[0];
            right = place[1];
            REENCODE_FRESH(e, place[0] >> 4, place[1] >> 4, (place[0] >> 4) + 1, (place[1] >> 4) + 1, place[2] >> 4, place[3] >> 4, (place[2] >> 4) + 1, (place[3] >> 4) + 1);
            Pair a, b;
            if (two)
            {
                const F4 one = getTwo(m, place[0], place[1]), next = getTwo(m, place[2], place[3]);
                a = plus(low(one), high(one));
                b = plus(low(next), high(next));
            }
            else
            {
                const F4 grains = getTwo(m, place[0], place[1], place[2], place[3]);
                a = low(grains);
                b = high(grains);
            }
            // 0 where the first grain begins, 1 in its middle
            const Pair up = high(minusTimes(splat(1.0f), splat(2.0f), vabs(part32(phases)))), share = times(times(up, up), minusTimes(both(3.0f), up, 2.0f));
            const Pair sum = plusTimes(b, minus(a, b), share);
            return twelve(two ? times(sum, e.duo_) : sum);
        }
        REENCODE_INLINE void done(uint32_t, uint32_t ticks)
        {
            e.turns_[0] += static_cast<uint64_t>(ticks) * rate;
            show(e, left, right, 0x8000u >> (phase >> 28), 0x8000u >> ((phase + 0x80000000u) >> 28));
        }
    };

    // ---- VOX --------------------------------------------------------------------------------------------------------
    // The memory as it is; voice() does the rest, once a frame.
    struct Vox : WritesInput
    {
        static constexpr bool kSparse = false;
        Engine& e;
        const uint32_t* const m;

        Vox(Engine& engine, const uint32_t* memory) : e(engine), m(memory) {}
        template <bool usual> REENCODE_INLINE Pair now(uint32_t at)
        {
            REENCODE_FRESH(e, at);
            return getWhole(m, at);
        }
        REENCODE_INLINE void done(uint32_t at, uint32_t)
        {
            const uint32_t lamps = 0xf0000000u >> (4 * (at >> 13));
            show(e, at << 4, at << 4, lamps >> 16, lamps & 0xffff);
        }
    };

    // ---- CUT --------------------------------------------------------------------------------------------------------
    // One piece after the other (pieceAt). The next one is faded in before it begins, over what lies ahead of it in the
    // memory: when its turn comes it is there at full level, attack and all, and nothing jumps. After an edit or a jump of
    // the song there is no such warning, so what played goes on underneath for the same time while it fades away.
    //
    // The echoes are written into the memory with the input, so the pieces cut them up too. They leave out the bass, and
    // the time they take sways by a few ticks, the two sides against each other.
    struct Cut
    {
        static constexpr bool kSparse = false;
        Engine& e;
        const uint32_t* const m;
        // The piece that plays, while nothing is faded
        uint32_t from, end, place, near;
        int32_t speed;
        float gain;
        bool plain;       // whole places at full level
        uint32_t read = 0;
        // The echoes
        uint32_t delay, beside; // of the two sides
        const uint32_t delayTo, besideTo;
        const bool echoes, wide, hush, coarse;
        float level;
        const float levelStep;
        const Pair low, high;
        Pair bass, tone;

        Cut(Engine& engine, const uint32_t* memory)
            : e(engine), m(memory), delay(e.echoAt_), beside(e.besideAt_), delayTo(e.echoTo_), besideTo(e.besideTo_), echoes(e.echoTo_ != 0 && (e.echoLevel_ != 0.0f || e.echoStep_ != 0.0f)),
              wide(e.controls.flip), hush(e.hush_), coarse(e.dirtAt_ == kPlaceFeedback), level(e.echoLevel_), levelStep(e.echoStep_), low(both(e.echoLow_)), high(both(e.echoHigh_)),
              bass(pairOf(e.echo_)), tone(pairOf(e.echo_ + 2))
        {
            take();
        }
        REENCODE_INLINE void take()
        {
            const Piece& p = e.piece_;
            from = p.at;
            end = p.at + p.ticks;
            place = p.place;
            speed = p.speed;
            gain = p.gain;
            plain = p.gain == 1.0f && p.stops == 0 && p.turns == 0 && (p.speed & 15) == 0;
            near = e.cutStale_ || e.leave_ != 0 ? 0xffff : p.stops || p.turns ? p.ticks : e.fade_;
        }
        REENCODE_INLINE Pair hear(const Piece& p, uint32_t at)
        {
            read = placeOf(p, at);
            REENCODE_FRESH_IF(true, e, read >> 4, (read >> 4) + 1);
            return times(get(m, read), p.gain);
        }
        // Whether `next` goes on where `p` ends.
        static bool joins(const Piece& p, const Piece& next, uint32_t at)
        {
            return ! p.stops && ! next.stops && ! p.turns && ! next.turns && p.speed == next.speed && p.gain == next.gain && placeOf(p, at) == placeOf(next, at);
        }
        static uint32_t fadeOf(const Engine& e, const Piece& a, const Piece& b)
        {
            const uint32_t shorter = (a.ticks < b.ticks ? a.ticks : b.ticks) / 4;
            return e.spliceTicks_ < shorter ? e.spliceTicks_ : shorter;
        }
        void begin(const Piece& next)
        {
            e.piece_ = next;
            const uint32_t after = (next.at + next.ticks) & 0xffff;
            e.coming_ = pieceAt(e.cutting_, after, e.cycle_ + (after == 0));
            e.joined_ = joins(next, e.coming_, after);
            e.fade_ = e.joined_ ? 0 : fadeOf(e, next, e.coming_);
            e.fadeStep_ = e.fade_ ? 1.0f / static_cast<float>(static_cast<int32_t>(e.fade_)) : 0.0f;
        }
        void leave(const Piece& old, const Piece& next)
        {
            e.leaving_ = old;
            e.leave_ = e.leaveOf_ = fadeOf(e, old, next);
        }
        // Around the edge of a piece, with one that slows down, and after an edit
        REENCODE_NOINLINE Pair edge(uint32_t at)
        {
            if (e.cutStale_)
            {
                e.cutStale_ = false;
                Piece old = e.piece_;
                old.at += at - ((e.last_ + 1) & 0xffff); // where the song has jumped to
                const Piece now = pieceAt(e.cutting_, at, e.cycle_);
                const bool same = joins(old, now, at);
                begin(now);
                e.leave_ = 0;
                if (! same)
                    leave(old, now);
            }
            uint32_t left = (e.piece_.at + e.piece_.ticks - at) & 0xffff;
            if (left == 0 || left > e.piece_.ticks)
            {
                const Piece old = e.piece_;
                const bool hard = e.leave_ != 0 && ! e.joined_; // there was no time for the next one to come in
                begin(left == 0 ? e.coming_ : pieceAt(e.cutting_, at, e.cycle_));
                if (hard)
                    leave(old, e.piece_);
                left = e.piece_.ticks;
            }
            take();
            Pair x = hear(e.piece_, at);
            const uint32_t shown = read;
            if (e.leave_ != 0)
            {
                const float share = static_cast<float>(static_cast<int32_t>(e.leave_)) / static_cast<float>(static_cast<int32_t>(e.leaveOf_ + 1));
                x = plusTimes(x, minus(hear(e.leaving_, at), x), share);
                if (--e.leave_ == 0)
                    take();
            }
            else if (left <= e.fade_)
                x = plusTimes(x, minus(hear(e.coming_, at), x), static_cast<float>(static_cast<int32_t>(e.fade_ - left)) * e.fadeStep_);
            read = shown;
            return x;
        }
        template <bool usual> REENCODE_INLINE Pair now(uint32_t at)
        {
            if (__builtin_expect(((end - at) & 0xffff) <= near, 0))
                return edge(at);
            read = (place + static_cast<uint32_t>(speed * static_cast<int32_t>(static_cast<int16_t>(at - from)))) & kPlaces20;
            REENCODE_FRESH(e, read >> 4, (read >> 4) + 1);
            return plain ? getWhole(m, read >> 4) : times(get(m, read), gain);
        }
        REENCODE_INLINE Pair feed(uint32_t at, Pair x)
        {
            if (echoes)
            {
                delay += static_cast<uint32_t>(static_cast<int32_t>(delayTo - delay) >> 11);
                beside += static_cast<uint32_t>(static_cast<int32_t>(besideTo - beside) >> 11);
                const uint32_t turn = at & 0x7fff, sway = (turn < 0x4000 ? turn : 0x7fff - turn) >> 6, base = at << 4;
                const uint32_t left = (base - (delay >> 11) - sway) & kPlaces20, right = (base - (beside >> 11) - (255 - sway)) & kPlaces20;
                REENCODE_FRESH_IF(true, e, left >> 4, right >> 4, (left >> 4) + 1, (right >> 4) + 1);
                Pair y = get(m, left, right);
                if (wide)
                    y = crossed(y);
                bass = plusTimes(bass, minus(y, bass), low);
                tone = plusTimes(tone, minus(minus(y, bass), tone), high);
                y = tone;
                if (__builtin_expect(coarse, 0))
                    y = e.crushTicks_.run(y);
                y = times(y, level);
                level += levelStep;
                if (hush)
                    y = towardsZero(y);
                const Pair sum = least(most(plus(x, y), both(-1.5f)), both(1.5f));
                x = minusTimes(sum, times(times(sum, sum), sum), 4.0f / 27.0f);
            }
            if (__builtin_expect(e.opening_ != 0, 0))
            {
                REENCODE_FRESH_IF(true, e, at);
                const Pair old = getWhole(m, at);
                x = plusTimes(x, minus(old, x), static_cast<float>(static_cast<int32_t>(e.opening_)) / static_cast<float>(static_cast<int32_t>(e.openingOf_ + 1)));
                --e.opening_;
            }
            return x;
        }
        // Rounding to 12 bits would keep the last steps of an echo for ever.
        static REENCODE_INLINE Pair towardsZero(Pair y)
        {
            const Pair less = both(0.55f / kFullScale);
            return plus(most(minus(y, less), both(0.0f)), least(plus(y, less), both(0.0f)));
        }
        REENCODE_INLINE void done(uint32_t at, uint32_t)
        {
            e.echoAt_ = delay;
            e.besideAt_ = beside;
            if (echoes)
                e.echoLevel_ = level;
            keep(e.echo_, bass);
            keep(e.echo_ + 2, tone);
            show(e, read, read, 0x8000u >> (at >> 13) | at >> 8, (read >> 4) & 0xff00);
        }
    };

    template <template <int, int> class Core, int one> static Ticks pickTwo(int two)
    {
        switch (two)
        {
        case 1: return &Engine::run<Core<one, 1>>;
        case 2: return &Engine::run<Core<one, 2>>;
        case 3: return &Engine::run<Core<one, 3>>;
        case 4: return &Engine::run<Core<one, 4>>;
        default: return &Engine::run<Core<one, 0>>;
        }
    }
    template <template <int, int> class Core> static Ticks pick(int one, int two)
    {
        switch (one)
        {
        case 1: return pickTwo<Core, 1>(two);
        case 2: return pickTwo<Core, 2>(two);
        case 3: return pickTwo<Core, 3>(two);
        case 4: return pickTwo<Core, 4>(two);
        default: return pickTwo<Core, 0>(two);
        }
    }
};

// ---- What changes less often than a tick ------------------------------------------------------------------------

namespace
{
int digitOf(const uint32_t* words, uint32_t step) { return static_cast<int>(words[step >> 2] >> (12 - 4 * (step & 3)) & 15); }
} // namespace

// CUT: the first operand is where (a bit for each eighth of the cycle) and what repeats (a bit for each half of a half),
// the upper half of the second what trades places, its lower half which eighths are silent. All of that works on the start
// of a piece, which is as long as the smallest of those parts.
//
// A piece that is played backwards or faster than it was recorded has to be over already. So where the piece of this very
// moment is asked for, the one before it plays.
namespace
{
// What one step does.
struct Step
{
    uint32_t repeats = 0, trades = 0;
    int motion = kForwards, odd = 0;
    uint32_t from = 0, ticks = 0x2000; // the row of steps that an odd loop runs through
    float fall = 0.0f;
    bool cuts = false, silent = false;
};

// MUTATE: some of the steps do something of their own, the same each time the phrase of four cycles (A B A C) comes round.
// The first step of the phrase stays as it is, so that there is always a place to start from. The further up, the more
// steps, and the stranger what they do.
void mutate(Step& s, const Cutting& c, uint32_t step, uint32_t cycle)
{
    static constexpr uint32_t kPhrase[4] = {0, 1, 0, 2};
    const uint32_t part = kPhrase[cycle & 3];
    if (part == 0 && step == 0)
        return;
    const uint32_t any = hash((c.first << 16 ^ c.second) * 0x9e3779b1u + (step | part << 3)), much = static_cast<uint32_t>(c.mutate * 256.0f + 0.5f);
    if ((any & 0xff) >= ((step & 3) == 0 ? much >> 1 : much))
        return;
    s = Step();
    s.cuts = true;
    s.from = step << 13;
    switch ((any >> 8 & 0xff) * (4 + (much * 12 >> 8)) >> 8)
    {
    case 0: s.repeats = 0x1000; break;                            // twice the first half
    case 1: s.trades = step & 1 ? 0x2000 : 0x4000; break;         // another step
    case 2: s.repeats = 0x1800; break;                            // four times the first quarter
    case 3: s.repeats = 0x0400; s.odd = 3; break;                 // three, three and two eighths of the step
    case 4: s.motion = kBackwards; break;
    case 5: s.trades = 0x8000; s.repeats = 0x1000; break;
    case 6: s.motion = kSlow; break;
    case 7: s.repeats = 0x1c00; s.fall = -0.9f; break;            // a roll that comes up
    case 8: s.motion = kScratch; break;
    case 9: s.repeats = 0x1000; s.motion = kBackwards; break;
    case 10: s.motion = kFast; break;
    case 11: s.motion = kStop; break;
    case 12: s.repeats = 0x0400; s.odd = 3; s.trades = 0x8000; break;
    case 13: s.motion = kHalf; break;
    case 14: s.silent = true; break;
    default: s.repeats = 0x1e00; s.fall = 0.95f; break;           // a buzz that dies away
    }
}
} // namespace

Piece pieceAt(const Cutting& c, uint32_t at, uint32_t cycle)
{
    const uint32_t step = at >> 13;
    const auto lit = [&](uint32_t k) { return (c.first >> (15 - k) & 1) != 0; };
    Step s;
    s.from = step << 13;
    bool does = true;
    switch (c.every)
    {
    case 1: break;
    case 2: does = (cycle & 1) == 1; break;
    case 3: does = (cycle & 3) == 3; break;
    case 4: does = (hash(step | (cycle << 3)) >> 9 & 1) != 0; break;
    default: does = false; break;
    }
    s.silent = does && (c.second >> (7 - step) & 1) != 0;
    if (does && lit(step))
    {
        s.cuts = true;
        s.repeats = (c.first & 0xfc) << 8;
        s.trades = c.second & 0xfc00;
        s.motion = motionOf(c.motion, c.second);
        s.odd = kOdd[c.first & 3];
        s.fall = c.fall;
        if (s.odd != 0 && c.every != 4)
        {
            uint32_t first = step, end = step + 1;
            for (; first > 0 && lit(first - 1) && (c.second >> (8 - first) & 1) == 0; --first) {}
            for (; end < 8 && lit(end) && (c.second >> (7 - end) & 1) == 0; ++end) {}
            s.from = first << 13;
            s.ticks = (end - first) << 13;
        }
    }
    if (c.mutate > 0.0f)
        mutate(s, c, step, cycle);
    Piece p;
    if (s.silent)
    {
        p.at = step << 13;
        p.ticks = 0x2000;
        p.place = p.at << 4;
        p.gain = 0.0f;
        p.cut = true;
        return p;
    }
    const uint32_t bits = s.repeats | s.trades, smallest = bits & (0u - bits), ticks = smallest == 0 || smallest > 0x2000 ? 0x2000 : smallest;
    const uint32_t start = at & ~(ticks - 1);
    const bool backwards = s.cuts && (s.motion == kBackwards) != c.reverse;
    uint32_t from = start & ~s.repeats;
    float done = 0.0f;
    if (s.odd != 0)
    {
        const uint32_t part = s.repeats & (0u - s.repeats), into = start - s.from;
        from = s.from + into % (static_cast<uint32_t>(s.odd) * (part == 0 || part > 0x2000 ? 0x2000 : part));
        done = static_cast<float>(static_cast<int32_t>(into)) / static_cast<float>(static_cast<int32_t>(s.ticks - ticks > 0 ? s.ticks - ticks : 1));
    }
    else if (s.repeats != 0)
        done = static_cast<float>(static_cast<int32_t>(start & s.repeats)) / static_cast<float>(static_cast<int32_t>(s.repeats));
    from ^= s.trades;
    if (from == start && (backwards || s.motion == kDouble || s.motion == kFast || s.motion == kScratch))
        from -= ticks;
    p.cut = bits != 0 || s.odd != 0 || s.motion != kForwards || backwards;
    p.ticks = s.motion == kDouble ? ticks / 2 : ticks; // twice as fast it fits in twice
    p.at = at & ~(p.ticks - 1);
    p.place = (backwards ? from + ticks - 1 : from) << 4 & kPlaces20;
    static constexpr int8_t kSpeeds[kMotions] = {16, 16, 8, 32, 16, 12, 24, 32};
    p.speed = kSpeeds[s.motion];
    if (backwards)
        p.speed = -p.speed;
    if (s.motion == kStop)
        while (1u << p.stops < ticks)
            ++p.stops;
    if (s.motion == kScratch)
        while (1u << p.turns < ticks)
            ++p.turns;
    if (s.fall != 0.0f && (s.repeats != 0 || s.odd != 0))
        p.gain = s.fall > 0.0f ? 1.0f - s.fall * done : 1.0f + s.fall * (1.0f - done);
    return p;
}

uint32_t placeIn(const Piece& p, uint32_t at) { return placeOf(p, at); }

// Where recording has stopped, the newest sound and the oldest meet. What was written last goes over into what comes after
// that place, turned round, so that a memory that is held goes round without a click.
void Engine::heal()
{
    const uint32_t n = spliceTicks_ < 2048 ? spliceTicks_ : 2048;
    for (uint32_t i = 0; i < n; ++i)
    {
        const uint32_t near = (seamAt_ - i) & 0xffff, far = (seamAt_ + 1 + i) & 0xffff;
        for (const uint32_t place : {near, far})
            if (memory_->stale[place / kBinFrames].load(std::memory_order_relaxed))
                clearBin(place / kBinFrames);
        const float share = (static_cast<float>(static_cast<int32_t>(i)) + 0.5f) / static_cast<float>(static_cast<int32_t>(n));
        const Pair now = getWhole(memory_->frames, near), then = getWhole(memory_->frames, far);
        alignas(8) int32_t loud[2] = {static_cast<int32_t>(memory_->loud[near / kBinFrames]), 0};
        Peak peak = peakOf(loud);
        put(memory_->frames + near, plusTimes(then, minus(now, then), share), peak);
        keep(loud, peak);
        const int32_t most = loud[0] > loud[1] ? loud[0] : loud[1];
        loudCount_ += (most != 0) - (memory_->loud[near / kBinFrames] != 0);
        memory_->loud[near / kBinFrames] = static_cast<uint16_t>(most);
        if (near == 0)
            putWord(memory_->frames + kFrames, memory_->frames[0]);
    }
}

// SEQ: each instruction's operator says in which cycles its four eighths do something.
REENCODE_NOINLINE void Engine::newStep(uint32_t step)
{
    stepOf_ = step | (cycle_ << 3 & kKnown);
    bool does = false;
    switch (step < 4 ? controls.one : controls.two)
    {
    case 1: does = true; break;
    case 2: does = (cycle_ & 1) == 1; break;
    case 3: does = (cycle_ & 3) == 3; break;
    case 4: does = (hash(stepOf_) >> 9 & 1) != 0; break;
    default: break;
    }
    doing_ = does ? digitOf(words_, step) : 0;
}

REENCODE_NOINLINE void Engine::newGrain(int which, uint32_t k)
{
    grainOf_[which] = k;
    const uint32_t any = hash(k * 2 + static_cast<uint32_t>(which));
    const bool backwards = controls.two == 2;
    constexpr float kMost = 65500.0f;
    for (int s = 0; s < 2; ++s)
    {
        const float tune = controls.one == 4 ? tune_[any >> 7 & 1] : tune_[s];
        const float ratio = powerOfTwo(tune * (1.0f / 12.0f));
        float from = grainBack_[s] + grainSpread_ * static_cast<float>(any >> 16) * (1.0f / 65536.0f), way;
        if (backwards)
            way = least((1.0f + ratio) * grainLong_, kMost);
        else
        {
            way = (1.0f - ratio) * grainLong_;
            if (way < 0.0f)
                from -= way;
        }
        const float room = way > 0.0f ? kMost - way : kMost;
        from = from > room ? room : from;
        grainFrom_[which][s] = 16.0f * from + (reversed_ && (controls.one || controls.two) ? 16.0f : 0.0f);
        grainWay_[which][s] = 16.0f * way;
    }
}

void Engine::anchorCore(uint64_t ticks)
{
    for (int i = 0; i < 2; ++i)
    {
        turns_[i] = ticks * turnRate_[i];
        grainOf_[i] = ~0u;
    }
    sampledOf_ = stepOf_ = groupOf_ = ~0u;
    cutStale_ = true;
    // The buzz goes round once in 400 ticks, or in 800.
    const uint32_t round = controls.two == 4 ? 800 : 400;
    buzz_ = static_cast<uint32_t>((ticks % round << 32) / round);
    hiss_ = hash(static_cast<uint32_t>(ticks)) | 1;
}

void Engine::startCore()
{
    for (auto& row : spoken_)
        for (float& x : row)
            x = 0.0f;
    for (int i = 0; i < 3; ++i)
        formant_[i] = narrow_[i] = loud_[i] = 0.1f * static_cast<float>(i + 1);
    level_[0] = level_[1] = 0.0f;
    source_[0] = source_[1] = 0.0f;
    grainOf_[0] = grainOf_[1] = ~0u;
    sampledOf_ = stepOf_ = groupOf_ = ~0u;
    cutStale_ = true;
    leave_ = opening_ = 0;
    piece_ = Piece();
    echoAt_ = echoTo_;
    besideAt_ = besideTo_;
    for (float& x : echo_)
        x = 0.0f;
}

void Engine::setCore()
{
    const Controls& c = controls;
    loopScale_ = 1.0f;
    const bool spoke = speaks_;
    speaks_ = c.core == kVox && (c.one != 0 || c.two != 0);
    follows_ = speaks_ || (c.core == kUsr && c.one == 4);
    // Nothing of what was heard before the voice or the formula was last switched off
    if (! follows_)
        level_[0] = level_[1] = 0.0f;
    if (! speaks_ || c.one == 0)
        std::memset(spoken_, 0, sizeof spoken_);
    if (speaks_ && ! spoke)
        spokenAt_ = phase_; // from here on it records what is said
    stepOf_ = ~0u;
    attack_ = 1.0f / (0.002f * rate2_);
    release_ = 1.0f / (0.05f * rate2_);
    switch (c.core)
    {
    case kBit:
        away_[0] = c.one ? words_[0] >> 12 << 12 : 0;
        away_[1] = c.two ? words_[1] >> 12 << 12 : 0;
        ticks_ = Cores::pick<Cores::Bit>(c.one, c.two);
        break;
    case kSeq: ticks_ = &Engine::run<Cores::Seq>; break;
    case kTap:
    {
        const int op[2] = {c.one, c.two};
        int most = 1;
        for (int s = 0; s < 2; ++s)
        {
            int n = 0;
            for (uint32_t k = 0; k < 16; ++k)
                if (op[s] != 0 && words_[s] >> (15 - k) & 1)
                    taps_[s][n++] = op[s] == 4 ? kRoom[k] + (s ? 23 * (k + 1) : 0) : k << (13 - op[s]);
            if (op[s] == 0)
                taps_[s][n++] = 0;
            tapCount_[s] = n;
            room_[s] = op[s] == 4;
            tapGain_[s] = kRoots[n] * (1.0f / kFullScale);
            most = n > most ? n : most;
        }
        loopScale_ = kRoots[most];
        ticks_ = &Engine::run<Cores::Tap>;
        break;
    }
    case kRng:
    {
        const int high[2] = {c.high1, c.high2}, low[2] = {c.low1, c.low2};
        for (int i = 0; i < 2; ++i)
        {
            turnRate_[i] = ringRate(high[i]);
            depthOf_[i] = static_cast<float>(low[i]) * (1.0f / 255.0f);
        }
        ticks_ = Cores::pick<Cores::Rng>(c.one, c.two);
        break;
    }
    case kPit:
    {
        const auto tune = [](int byte) { return within(static_cast<float>(byte < 128 ? byte : byte - 256), -36.0f, 36.0f); };
        tune_[0] = c.one == 0 ? 0.0f : tune(c.high1);
        tune_[1] = c.one == 0 ? 0.0f : tune(c.low1);
        if (c.one == 1)
            tune_[1] = tune_[0] = tune_[0] + static_cast<float>(c.low1) * (1.0f / 256.0f);
        const bool own = c.two >= 1 && c.two <= 3; // the length of a grain
        grainLong_ = own ? within(static_cast<float>(delayTicks(c.high2)), 64.0f, 8192.0f) : 2048.0f;
        grainSpread_ = c.two == 3 ? static_cast<float>(delayTicks(c.low2)) : 0.0f;
        const float low = static_cast<float>(delayTicks(c.low2));
        grainBack_[0] = c.two == kSub ? static_cast<float>(delayTicks(c.high2)) : own && c.two != 3 ? low : 0.0f;
        grainBack_[1] = c.two == kSub ? low : grainBack_[0];
        duo_ = tune_[0] == tune_[1] ? 0.5f : 0.70710678f; // two of the same are twice as loud, and not half as loud again
        if (c.one == 3 && tune_[0] != tune_[1])
            loopScale_ = 0.70710678f; // where both voices meet, the loop takes what they add up to
        turnRate_[0] = static_cast<uint32_t>(4294967296.0 / static_cast<double>(grainLong_));
        turnRate_[1] = 0;
        ticks_ = c.one == 3 ? &Engine::run<Cores::Pit<true>> : &Engine::run<Cores::Pit<false>>;
        break;
    }
    case kVox:
        loopScale_ = kMouthLoop[c.one != 0][c.two];
        ticks_ = &Engine::run<Cores::Vox>;
        break;
    case kCut:
    {
        const Cutting next = {words_[0], words_[1], c.one, c.two, c.reverse, c.fall, c.mutate};
        cutStale_ = cutStale_ || next.first != cutting_.first || next.second != cutting_.second || next.every != cutting_.every ||
                    next.motion != cutting_.motion || next.reverse != cutting_.reverse || next.fall != cutting_.fall ||
                    next.mutate != cutting_.mutate;
        cutting_ = next;
        loopScale_ = 0.0f; // nothing goes back through the analog parts
        ticks_ = &Engine::run<Cores::Cut>;
        break;
    }
    default: break; // the first core's instructions are set already
    }
    if (c.core != coreOf_)
    {
        coreOf_ = c.core;
        startCore();
        anchorCore(static_cast<uint64_t>(cycle_) << 16 | phase_ >> 48);
        restartBounce();
    }
}

// ---- The voice --------------------------------------------------------------------------------------------------

// Every 16 frames: the mouth moves to the shape of this eighth, in about a fiftieth of a second.
REENCODE_NOINLINE void Engine::mouth()
{
    static constexpr float kSizes[5] = {1.0f, 1.0f, 1.17f, 1.36f, 0.8f}; // -, a man, a woman, a child, a giant
    static constexpr float kWidths[3] = {110.0f, 140.0f, 210.0f};
    const Shape& s = kShapes[digitOf(words_, (static_cast<uint32_t>(phase_ >> 48) ^ (reversed_ ? 0xffffu : 0u)) >> 13)];
    const float size = kSizes[controls.one], share = jump_ ? 1.0f : least(1.0f, static_cast<float>(kChunk) / (0.02f * rate2_));
    for (int i = 0; i < 3; ++i)
    {
        const float hz = least(static_cast<float>(s.hertz[i]) * size, 0.42f * rate2_);
        formant_[i] += ((s.loud[i] ? tangent(3.14159265f * hz / rate2_) : formant_[i]) - formant_[i]) * share; // a closed mouth stays as it was
        narrow_[i] += (kWidths[i] * (hz > 2000.0f && i == 0 ? 8.0f : 1.0f) / hz - narrow_[i]) * share;
        loud_[i] += (0.028f * static_cast<float>(s.loud[i]) - loud_[i]) * share;
        const float g = formant_[i], k = narrow_[i], a1 = 1.0f / (1.0f + g * (g + k));
        for (int side = 0; side < 2; ++side)
        {
            const int lane = 2 * i + side;
            speak_[0][lane] = a1;
            speak_[1][lane] = g * a1;
            speak_[2][lane] = g * g * a1;
            speak_[3][lane] = k * loud_[i];
        }
    }
    // 110 Hz when the clock is at 44.1 kHz, or an octave below
    const float turns = static_cast<float>(speed_) * (2.0f / 400.0f) * (controls.two == 4 ? 0.5f : 1.0f);
    buzzStep_ = static_cast<uint32_t>(least(turns, 0.45f) * 4294967000.0f);
}

REENCODE_NOINLINE void Engine::voice(float* f)
{
    const float* const heard = speaks_ ? f : source_;
    for (int s = 0; s < 2; ++s)
    {
        const float now = absOf(heard[s]), more = now - level_[s];
        level_[s] += more * (more > 0.0f ? attack_ : release_);
        if (level_[s] < 1.0e-5f)
            level_[s] = 0.0f;
    }
    if (! speaks_)
        return;
    alignas(16) float x[2] = {f[0], f[1]};
    if (controls.two != 0)
    {
        buzz_ += buzzStep_;
        float made;
        if (controls.two == 3)
        {
            hiss_ ^= hiss_ << 13;
            hiss_ ^= hiss_ >> 17;
            hiss_ ^= hiss_ << 5;
            made = static_cast<float>(static_cast<int32_t>(hiss_)) * (3.0f * 2.0f * kPart32);
        }
        else
            made = static_cast<float>(static_cast<int32_t>(buzz_)) * (2.0f * 2.0f * kPart32);
        const float own = controls.two == 2 ? 0.7f : 0.0f;
        for (int s = 0; s < 2; ++s)
            x[s] = x[s] * own + made * level_[s];
    }
    if (controls.one != 0)
    {
        const F4 in = four(pairOf(x), pairOf(x));
        F4 sum = splat(0.0f);
        for (int half = 0; half < 8; half += 4)
        {
            const F4 a1 = load(speak_[0] + half), a2 = load(speak_[1] + half), a3 = load(speak_[2] + half);
            const F4 one = load(spoken_[0] + half), two = load(spoken_[1] + half);
            const F4 v3 = in - two, v1 = a1 * one + a2 * v3, v2 = two + a2 * one + a3 * v3;
            store(spoken_[0] + half, v1 + v1 - one);
            store(spoken_[1] + half, v2 + v2 - two);
            sum = sum + v1 * load(speak_[3] + half);
        }
        const F4 out = sum + sum;
        keep(x, times(plus(low(out), high(out)), 0.5f));
    }
    keep(f, twelve(pairOf(x)));

    if (shadow_) // the places that the clock has passed since the last frame
    {
        const auto from = static_cast<uint32_t>(spokenAt_ >> 48);
        const uint32_t n = (static_cast<uint32_t>(phase_ >> 48) - from) & 0xffff, turn = reversed_ ? 0xffff : 0;
        if (n <= 64) // more than any speed gives, also at a low sample rate
            for (uint32_t i = 1; i <= n; ++i)
                record(((from + i) & 0xffff) ^ turn, f);
    }
    spokenAt_ = phase_;
}

} // namespace reencode
