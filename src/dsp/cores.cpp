// SPDX-License-Identifier: MIT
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

// A sine from a phase of 32 bits, right to about 0.1 %.
REENCODE_INLINE float sine(uint32_t phase)
{
    const float x = static_cast<float>(static_cast<int32_t>(phase)) * (2.0f * kPart32);
    const float y = 4.0f * x * (1.0f - absOf(x));
    return y * (0.775f + 0.225f * absOf(y));
}
// Back to twelve bits as an overflow leaves them.
REENCODE_INLINE int32_t wrapped(int32_t v) { return ((v + 2048) & 0xfff) - 2048; }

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

struct Engine::Cores
{
    // A place so far behind the clock, whichever way that goes.
    static REENCODE_INLINE uint32_t behind(const Engine& e, uint32_t at, uint32_t ticks) { return (e.reversed_ ? at + ticks : at - ticks) & 0xffff; }
    static REENCODE_INLINE void show(Engine& e, uint32_t left, uint32_t right, uint32_t one, uint32_t two)
    {
        e.view_.readLeft.store(left & kPlaces20, std::memory_order_relaxed);
        e.view_.readRight.store(right & kPlaces20, std::memory_order_relaxed);
        e.view_.lamps[0].store(static_cast<uint16_t>(one), std::memory_order_relaxed);
        e.view_.lamps[1].store(static_cast<uint16_t>(two), std::memory_order_relaxed);
    }

    // ---- BIT --------------------------------------------------------------------------------------------------------
    // The word of a sample: the sign as bit 11, and how large it is below. Silence stays silence, whatever the bits say.
    struct Bit
    {
        static constexpr bool kSparse = false;
        Engine& e;
        const uint32_t* const m;
        const int one, two;
        const uint32_t first, second;
        uint32_t left = 0, right = 0, after[2] = {};

        Bit(Engine& engine, const uint32_t* memory, uint32_t)
            : e(engine), m(memory), one(engine.controls.one), two(engine.controls.two), first(engine.words_[0] & 0xfff), second(engine.words_[1] & 0xfff)
        {
        }
        static REENCODE_INLINE uint32_t toWord(int32_t x)
        {
            const int32_t size = x < 0 ? -x : x;
            return static_cast<uint32_t>(size > 2047 ? 2047 : size) | (x < 0 ? 0x800u : 0u);
        }
        static REENCODE_INLINE int32_t toSample(uint32_t w)
        {
            const auto size = static_cast<int32_t>(w & 0x7ff);
            return w & 0x800 ? -size : size;
        }
        REENCODE_INLINE int32_t work(int32_t x, uint32_t at, uint32_t random, uint32_t* lamps) const
        {
            if (x == 0)
                return 0;
            uint32_t w;
            if (one == kMul)
                w = toWord(wrapped((x * static_cast<int32_t>(first)) >> 8));
            else
            {
                w = toWord(x);
                if (one == kAnd)
                    w &= ~first;
                else if (one == kOsc)
                    w &= ~e.bitMask_;
                else if (one == kRnd)
                    w ^= random & first;
            }
            lamps[0] = w;
            if (two == kOr)
                w |= second;
            else if (two == kXor)
                w ^= second;
            else if (two == kMsk)
            {
                if (second >> (11 - (at >> 13)) & 1)
                {
                    const uint32_t kept = second & 15;
                    w &= kept >= 11 ? 0xfffu : ~((1u << (11 - kept)) - 1);
                }
            }
            else if (two == kSub)
                w = toWord(wrapped(toSample(w) - static_cast<int32_t>(second)));
            lamps[1] = w;
            return toSample(w);
        }
        REENCODE_INLINE Pair now(uint32_t at)
        {
            left = behind(e, at, e.away_[0]);
            right = behind(e, at, e.away_[1]);
            REENCODE_FRESH(e, left, right);
            if (one == kOsc && at >> 12 != e.stepOf_) // the marked bits go one place to the left with each sixteenth
            {
                e.stepOf_ = at >> 12;
                const uint32_t by = e.stepOf_ % 12;
                e.bitMask_ = (first << by | first >> (12 - by)) & 0xfff;
            }
            const uint32_t random = one == kRnd ? hash(e.cycle_ << 16 | at) : 0;
            uint32_t other[2];
            const int32_t l = work(sideOf(m[left], 0), at, random, after), r = work(sideOf(m[right], 1), at, random >> 16, other);
            return times(pairOf(static_cast<float>(l), static_cast<float>(r)), 1.0f / kFullScale);
        }
        REENCODE_INLINE void done(uint32_t) { show(e, left << 4, right << 4, after[0], after[1]); }
    };

    // ---- SEQ --------------------------------------------------------------------------------------------------------
    struct Seq
    {
        static constexpr bool kSparse = false;
        Engine& e;
        const uint32_t* const m;
        uint32_t read = 0;

        Seq(Engine& engine, const uint32_t* memory, uint32_t) : e(engine), m(memory) {}
        REENCODE_INLINE Pair now(uint32_t at)
        {
            const uint32_t step = at >> 13, in = at & 0x1fff, start = at & 0xe000;
            if ((step | e.cycle_ << 3) != e.stepOf_)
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
            return get(m, place, place);
        }
        REENCODE_INLINE void done(uint32_t at)
        {
            const uint32_t lamps = 0xf0000000u >> (4 * (at >> 13));
            show(e, read, read, lamps >> 16, lamps & 0xffff);
        }
    };

    // ---- TAP --------------------------------------------------------------------------------------------------------
    template <bool room> struct Tap
    {
        static constexpr bool kSparse = true;
        Engine& e;
        const uint32_t* const m;

        Tap(Engine& engine, const uint32_t* memory, uint32_t) : e(engine), m(memory) {}
        REENCODE_INLINE int32_t sum(uint32_t at, int side) const
        {
            int32_t all = 0;
            const uint32_t* const taps = e.taps_[side];
            const uint32_t turn = e.reversed_ ? 0 : 0xffffffffu; // adds what goes backwards, takes what goes forwards
            for (int i = 0; i < e.tapCount_[side]; ++i)
            {
                const uint32_t place = (at + ((taps[i] ^ turn) - turn)) & 0xffff;
                REENCODE_FRESH(e, place);
                const int32_t x = sideOf(m[place], side);
                all += room && (i & 1) ? -x : x;
            }
            return all;
        }
        REENCODE_INLINE Pair now(uint32_t at)
        {
            const float l = static_cast<float>(sum(at, 0)) * e.tapGain_[0], r = static_cast<float>(sum(at, 1)) * e.tapGain_[1];
            return twelve(pairOf(l, r));
        }
        REENCODE_INLINE void done(uint32_t at) { show(e, at << 4, at << 4, 0, 0); }
    };

    // ---- RNG --------------------------------------------------------------------------------------------------------
    struct Rng
    {
        static constexpr bool kSparse = false;
        Engine& e;
        const uint32_t* const m;
        const int one, two;
        const uint32_t apart, apart2; // of the right side: a quarter of a turn, or nothing
        uint64_t first, second;
        uint32_t left = 0, right = 0;

        Rng(Engine& engine, const uint32_t* memory, uint32_t)
            : e(engine), m(memory), one(engine.controls.one), two(engine.controls.two), apart(engine.controls.high1 & 0x80 ? 1u << 30 : 0),
              apart2(engine.controls.high2 & 0x80 ? 1u << 30 : 0), first(engine.turns_[0]), second(engine.turns_[1])
        {
        }
        REENCODE_INLINE float wave(uint32_t phase, int side) const
        {
            switch (one)
            {
            case 1: return sine(phase);
            case 2: return 1.0f - 4.0f * absOf(static_cast<float>(static_cast<int32_t>(phase)) * kPart32);
            case 3: return phase >> 31 ? -1.0f : 1.0f;
            default: return e.sampled_[side];
            }
        }
        REENCODE_INLINE Pair now(uint32_t at)
        {
            left = right = at << 4;
            if (two == kSub)
            {
                left = (left - e.back_[0]) & kPlaces20;
                right = (right - e.back_[1]) & kPlaces20;
            }
            REENCODE_FRESH(e, left >> 4, right >> 4, (left >> 4) + 1, (right >> 4) + 1);
            const Pair x = get(m, left, right);
            first += e.turnRate_[0];
            second += e.turnRate_[1];
            auto p = static_cast<uint32_t>(first);
            const auto q = static_cast<uint32_t>(second);
            const float d2 = e.depthOf_[1];
            if (two == 2) // the second bends the first, by up to two turns
                p += static_cast<uint32_t>(static_cast<int32_t>(sine(q) * d2 * 2147480000.0f)) * 4u;
            float l = 1.0f, r = 1.0f;
            if (one != 0)
            {
                if (one == 4 && static_cast<uint32_t>(first >> 32) != e.sampledOf_)
                {
                    e.sampledOf_ = static_cast<uint32_t>(first >> 32);
                    const uint32_t any = hash(e.sampledOf_);
                    e.sampled_[0] = static_cast<float>(static_cast<int32_t>(any & 0xffff) - 32768) * (1.0f / 32768.0f);
                    e.sampled_[1] = apart ? static_cast<float>(static_cast<int32_t>(any >> 16) - 32768) * (1.0f / 32768.0f) : e.sampled_[0];
                }
                const float d = e.depthOf_[0], still = 1.0f - d;
                l = still + d * wave(p, 0);
                r = still + d * (apart ? wave(p + apart, 1) : wave(p, 1));
            }
            if (two == 1 || two == 3)
            {
                const float a = sine(q), b = apart2 ? sine(q + apart2) : a;
                const float still = two == 1 ? 1.0f - d2 : 1.0f - 0.5f * d2, share = two == 1 ? d2 : 0.5f * d2;
                l *= still + share * a;
                r *= still + share * b;
            }
            float both[2];
            keep(both, x);
            return twelve(pairOf(both[0] * l, both[1] * r));
        }
        REENCODE_INLINE void done(uint32_t)
        {
            e.turns_[0] = first;
            e.turns_[1] = second;
            show(e, left, right, one ? 0x8000u >> (static_cast<uint32_t>(first) >> 28) : 0, two && two != kSub ? 0x8000u >> (static_cast<uint32_t>(second) >> 28) : 0);
        }
    };

    // ---- PIT --------------------------------------------------------------------------------------------------------
    // Two grains, each half a grain after the other, that move away from the clock or towards it. A smooth window hides
    // where each one begins.
    template <bool two> struct Pit
    {
        static constexpr bool kSparse = false;
        Engine& e;
        const uint32_t* const m;
        uint64_t turns;
        uint32_t left = 0, right = 0;

        Pit(Engine& engine, const uint32_t* memory, uint32_t) : e(engine), m(memory), turns(engine.turns_[0]) {}
        REENCODE_INLINE Pair grain(uint32_t at, int which, uint32_t phase, uint32_t& l, uint32_t& r) const
        {
            const float age = static_cast<float>(phase >> 8) * (1.0f / 16777216.0f);
            const auto a = static_cast<uint32_t>(e.grainFrom_[which][0] + e.grainWay_[which][0] * age), b = static_cast<uint32_t>(e.grainFrom_[which][1] + e.grainWay_[which][1] * age);
            const uint32_t base = at << 4;
            l = (e.reversed_ ? base + a : base - a) & kPlaces20;
            r = (e.reversed_ ? base + b : base - b) & kPlaces20;
            REENCODE_FRESH(e, l >> 4, r >> 4, (l >> 4) + 1, (r >> 4) + 1);
            return two ? plus(get(m, l, l), get(m, r, r)) : get(m, l, r);
        }
        REENCODE_INLINE Pair now(uint32_t at)
        {
            turns += e.turnRate_[0];
            const uint64_t other = turns + 0x80000000u;
            if (static_cast<uint32_t>(turns >> 32) != e.grainOf_[0])
                e.newGrain(0, static_cast<uint32_t>(turns >> 32));
            if (static_cast<uint32_t>(other >> 32) != e.grainOf_[1])
                e.newGrain(1, static_cast<uint32_t>(other >> 32));
            const auto phase = static_cast<uint32_t>(turns);
            uint32_t l, r;
            const Pair a = grain(at, 0, phase, left, right), b = grain(at, 1, static_cast<uint32_t>(other), l, r);
            const float up = 1.0f - 2.0f * absOf(static_cast<float>(static_cast<int32_t>(phase + 0x80000000u)) * kPart32); // 0 where the first grain begins, 1 in its middle
            const float share = up * up * (3.0f - 2.0f * up);
            const Pair both = plus(b, times(minus(a, b), share));
            return twelve(two ? times(both, 0.70710678f) : both);
        }
        REENCODE_INLINE void done(uint32_t)
        {
            e.turns_[0] = turns;
            const auto phase = static_cast<uint32_t>(turns);
            show(e, left, right, 0x8000u >> (phase >> 28), 0x8000u >> ((phase + 0x80000000u) >> 28));
        }
    };

    // ---- VOX --------------------------------------------------------------------------------------------------------
    // The memory as it is; voice() does the rest, once a frame.
    struct Vox
    {
        static constexpr bool kSparse = false;
        Engine& e;
        const uint32_t* const m;

        Vox(Engine& engine, const uint32_t* memory, uint32_t) : e(engine), m(memory) {}
        REENCODE_INLINE Pair now(uint32_t at)
        {
            REENCODE_FRESH(e, at);
            return get(m, at << 4, at << 4);
        }
        REENCODE_INLINE void done(uint32_t at)
        {
            const uint32_t lamps = 0xf0000000u >> (4 * (at >> 13));
            show(e, at << 4, at << 4, lamps >> 16, lamps & 0xffff);
        }
    };
};

// ---- What changes less often than a tick ------------------------------------------------------------------------

namespace
{
int digitOf(const uint32_t* words, uint32_t step) { return static_cast<int>(words[step >> 2] >> (12 - 4 * (step & 3)) & 15); }
} // namespace

// SEQ: each instruction's operator says in which cycles its four eighths do something.
REENCODE_NOINLINE void Engine::newStep(uint32_t step)
{
    stepOf_ = step | cycle_ << 3;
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
    buzz_ = 0;
    hiss_ = 1;
    grainOf_[0] = grainOf_[1] = ~0u;
    sampledOf_ = stepOf_ = groupOf_ = ~0u;
}

void Engine::setCore()
{
    const Controls& c = controls;
    loopScale_ = 1.0f;
    speaks_ = c.core == kVox && (c.one != 0 || c.two != 0);
    follows_ = speaks_ || (c.core == kUsr && c.one == 4);
    stepOf_ = ~0u;
    attack_ = 1.0f / (0.002f * rate2_);
    release_ = 1.0f / (0.05f * rate2_);
    switch (c.core)
    {
    case kBit:
        away_[0] = c.one ? words_[0] >> 12 << 12 : 0;
        away_[1] = c.two ? words_[1] >> 12 << 12 : 0;
        ticks_ = &Engine::run<Cores::Bit>;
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
            tapGain_[s] = kRoots[n] * (1.0f / kFullScale);
            most = n > most ? n : most;
        }
        loopScale_ = kRoots[most];
        ticks_ = c.one == 4 || c.two == 4 ? &Engine::run<Cores::Tap<true>> : &Engine::run<Cores::Tap<false>>;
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
        ticks_ = &Engine::run<Cores::Rng>;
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
        turnRate_[0] = static_cast<uint32_t>(4294967296.0 / static_cast<double>(grainLong_));
        turnRate_[1] = 0;
        ticks_ = c.one == 3 ? &Engine::run<Cores::Pit<true>> : &Engine::run<Cores::Pit<false>>;
        break;
    }
    case kVox: ticks_ = &Engine::run<Cores::Vox>; break;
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
        const F4 in = twice(x);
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
        storeHalfSum(x, sum + sum);
    }
    keep(f, twelve(pairOf(x)));

    if (shadow_) // the places that the clock has passed since the last frame
    {
        const auto from = static_cast<uint32_t>(spokenAt_ >> 48);
        const uint32_t n = (static_cast<uint32_t>(phase_ >> 48) - from) & 0xffff, turn = reversed_ ? 0xffff : 0;
        if (n <= 16)
            for (uint32_t i = 1; i <= n; ++i)
                record(((from + i) & 0xffff) ^ turn, f);
    }
    spokenAt_ = phase_;
}

} // namespace reencode
