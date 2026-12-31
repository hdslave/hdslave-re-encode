// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
#include "tick.h"

#include <cmath>
#include <initializer_list>
#include <new>
#include <utility>

namespace reencode
{

const float kCycleBeats[kCycles] = {32.0f, 16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.5f};
const double kEchoBeats[kEchoes] = {0.0, 0.125, 1.0 / 6, 0.25, 1.0 / 3, 0.375, 0.5, 2.0 / 3, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 4.0};
// A straight note goes with a dotted one, a dotted one with a straight one, a triplet with one of half its length.
const double kEchoBeside[kEchoes] = {1.0, 0.5, 0.5, 0.5, 0.5, 2.0 / 3, 0.75, 0.5, 2.0 / 3, 0.75, 0.6, 2.0 / 3, 0.75, 2.0 / 3, 0.75};

// ---- Laws -------------------------------------------------------------------------------------------------------

double clockHertz(double knob) { return knob <= 0.5 ? 88200.0 * knob : 44100.0 * std::exp2(6.0 * (knob - 0.5)); }
double clockKnob(double hertz) { return hertz <= 44100.0 ? hertz / 88200.0 : 0.5 + std::log2(hertz / 44100.0) / 6.0; }
double bassHertz(double knob) { return 40.0 * std::pow(10.0, knob); }
double rateHertz(double knob) { return knob >= 0.995 ? 0.0 : 300.0 * std::pow(2.0, 6.2 * (knob < 0.0 ? 0.0 : knob)); }
double spliceSeconds(double knob) { return 0.016 * knob * knob; }
double levelDecibels(double knob) { return 54.0 * knob * std::fabs(knob); }
double levelKnob(double decibels) { return std::copysign(std::sqrt(std::fabs(decibels) / 54.0), decibels); }
double filterHertz(double knob) { return knob < 0.0 ? 40.0 * std::pow(600.0, 1.0 + knob) : 20.0 * std::pow(600.0, knob); }

uint32_t delayTicks(int b)
{
    if (b < 0x40)
        return static_cast<uint32_t>(b);
    if (b < 0x60)
        return 0x40u + static_cast<uint32_t>(b - 0x40) * 2;
    if (b < 0x80)
        return 0x80u + static_cast<uint32_t>(b - 0x60) * 4;
    if (b >= 0xff)
        return 0xffff;
    return (16u + (static_cast<uint32_t>(b) & 15)) << ((b >> 4) - 4);
}
uint32_t rateTicks(int b) { return b >= 0x7f ? 0x8000 : b < 0x20 ? static_cast<uint32_t>(b) : delayTicks(b * 2) / 2; }

double syncedBeats(int sync, int cycle)
{
    const double beats = kCycleBeats[cycle < 0 ? 0 : cycle >= kCycles ? kCycles - 1 : cycle];
    return sync == kSyncDotted ? beats * 1.5 : sync == kSyncTriplet ? beats * 2.0 / 3.0 : beats;
}

namespace
{
constexpr float kEchoBass = 130.0f; // Hz: what the echoes of CUT leave out
constexpr double kTwo32 = 4294967296.0;

// A part of 1 as 64 bits. In two steps, since the SP-16 converts no more than 32 bits at once.
uint64_t sixtyFour(double part)
{
    const double high = part * kTwo32;
    const auto whole = static_cast<uint32_t>(high);
    const auto rest = static_cast<uint32_t>((high - static_cast<double>(whole)) * kTwo32);
    return (static_cast<uint64_t>(whole) << 32) | rest;
}

constexpr double kSlowest = 0.5 * kFrames / (kTape - 4096); // of a cycle that the clear memory has room for

float decibelGain(float knob) { return powerOfTwo(54.0f / 6.0205999f * knob * absOf(knob)); }
} // namespace

// ---- The first core ---------------------------------------------------------------------------------------------

// Both instructions work on the place that is read. The formula of the USR core takes the place of the first one; its other
// two uses, as the level and as the sound itself, leave the place alone.
namespace
{
enum FormulaUse
{
    kIsPlace = kOperatorsOne,
    kIsDelay,
    kIsLevel,
    kIsSound
};
}

template <int one, int two> struct Engine::Cpu : WritesInput
{
    static constexpr bool kSparse = false;
    // Whether a place can lie between two frames, and whether both sides are always read from the same one.
    static constexpr bool kBetween = one == kMul || one == kOsc || one == kRnd || two == kXor;
    static constexpr bool kTogether = one != kOsc && one != kRnd && (two == kNop2 || two == kOr || two == kMsk);
    Engine& e;
    const uint32_t* const m;
    const uint32_t mask1, multiply, negative, rate, depth, wide, mask2, mask2Right, back, backRight, steps;
    uint64_t lfo;
    uint32_t low; // OSC needs no more of it
    uint32_t left = 0, right = 0, middle = 0;

    Cpu(Engine& engine, const uint32_t* memory)
        : e(engine), m(memory), mask1(~e.mask1_), multiply(e.multiply_), negative(e.negative_ ? ~0u : 0u), rate(e.rate_), depth(e.depth_), wide(e.wide_),
          mask2(e.mask2_), mask2Right(e.half_ ? e.mask2_ ^ 0x80000 : e.mask2_), back(e.back_[0]), backRight(e.back_[1]), steps(e.steps_), lfo(e.lfo_), low(static_cast<uint32_t>(lfo))
    {
    }

    template <bool usual> REENCODE_INLINE Pair now(uint32_t at)
    {
        const uint32_t base = at << 4;
        left = right = base; // and what is beyond the end goes at the end, once for both instructions
        uint32_t formula = 0;
        if (one == kAnd)
            left = right = base & mask1;
        else if (one == kMul)
            left = right = (((at * multiply) >> 4) ^ negative) - negative;
        else if (one == kOsc)
        {
            const uint32_t p = low & 0xfffff;
            const uint32_t swing = rate == 0 ? 0x7ffff : p < 0x80000 ? p : 0xfffff - p;
            const auto far = static_cast<uint32_t>((static_cast<uint64_t>(depth) * swing + 0x7ffff) >> 19);
            left = base - far;
            right = wide ? base - (depth - far) : left;
        }
        else if (one == kRnd)
        {
            const uint32_t k = rate == 0 ? e.cycle_ : static_cast<uint32_t>(lfo >> 20);
            if (k != e.random_ || ! e.randomSet_)
                e.newRandom(k);
            const int64_t part = rate == 0 ? 0 : static_cast<int64_t>(lfo & 0xfffff);
            const auto l = static_cast<uint32_t>(e.from_[0] + static_cast<int32_t>((e.way_[0] * part) >> 20));
            left = base - static_cast<uint32_t>((static_cast<uint64_t>(depth) * l) >> 24);
            right = left;
            if (wide)
            {
                const auto r = static_cast<uint32_t>(e.from_[1] + static_cast<int32_t>((e.way_[1] * part) >> 20));
                right = base - static_cast<uint32_t>((static_cast<uint64_t>(depth) * r) >> 24);
            }
        }
        else if (one >= kIsPlace)
        {
            if ((at / Formula::kLanes | (e.cycle_ << 12 & kKnown)) != e.groupOf_)
                e.newGroup(at);
            formula = e.group_[at % Formula::kLanes];
            if (one == kIsPlace)
                left = right = (formula & 0xffff) << 4;
            else if (one == kIsDelay)
                left = right = base - ((formula & 0xffff) << 4);
        }
        middle = one >= kIsLevel ? formula << 4 : left;
        bool works = true; // the first instruction, in this eighth

        if (two == kOr)
        {
            left |= mask2;
            right |= mask2;
        }
        else if (two == kXor)
        {
            left ^= mask2;
            right ^= mask2Right;
        }
        else if (two == kMsk)
        {
            works = (steps >> (7 - (at >> 13))) & 1;
            if (! works)
                left = right = base;
            left -= back;
            right -= back;
        }
        else if (two == kSub)
        {
            left -= back;
            right -= backRight;
        }
        if (one == kMul || one == kOsc || one == kRnd || one == kIsDelay || two == kMsk || two == kSub)
        {
            left &= kPlaces20;
            right &= kPlaces20;
        }

        REENCODE_FRESH(e, left >> 4, right >> 4, (left >> 4) + 1, (right >> 4) + 1);
        const Pair x = kTogether ? (kBetween ? get(m, left) : getWhole(m, left >> 4)) : kBetween ? get(m, left, right) : getWhole(m, left >> 4, right >> 4);
        if (one == kRnd)
            lfo += rate;
        else if (one == kOsc)
            low += rate;
        if (one == kIsLevel && works)
            return twelve(times(x, static_cast<float>(static_cast<int32_t>(formula & 0xff)) * (1.0f / 255.0f)));
        if (one == kIsSound)
        {
            keep(e.source_, x);
            if (! works)
                return x;
            const float s = static_cast<float>(static_cast<int32_t>(formula & 0xff) - 128) * (1.0f / 128.0f);
            return twelve(times(pairOf(e.level_), s));
        }
        return x;
    }
    REENCODE_INLINE void done(uint32_t, uint32_t ticks)
    {
        if (one == kRnd || one == kOsc)
            e.lfo_ += static_cast<uint64_t>(ticks) * rate;
        e.view_.readLeft.store(left, std::memory_order_relaxed);
        e.view_.readRight.store(right, std::memory_order_relaxed);
        e.view_.lamps[0].store(static_cast<uint16_t>(middle >> 4), std::memory_order_relaxed);
        e.view_.lamps[1].store(static_cast<uint16_t>(left >> 4), std::memory_order_relaxed);
    }
};

REENCODE_NOINLINE void Engine::newGroup(uint32_t at)
{
    groupOf_ = at / Formula::kLanes | (cycle_ << 12 & kKnown);
    formula_.run(at & ~static_cast<uint32_t>(Formula::kLanes - 1), cycle_, words_[0], words_[1], group_);
}

template <int one> Engine::Ticks Engine::pick(int two)
{
    switch (two)
    {
    case kOr: return &Engine::run<Cpu<one, kOr>>;
    case kXor: return &Engine::run<Cpu<one, kXor>>;
    case kMsk: return &Engine::run<Cpu<one, kMsk>>;
    case kSub: return &Engine::run<Cpu<one, kSub>>;
    default: return &Engine::run<Cpu<one, kNop2>>;
    }
}

REENCODE_NOINLINE void Engine::newRandom(uint32_t k)
{
    const uint32_t a = hash(k), b = hash(k + 1);
    for (int side = 0; side < 2; ++side)
    {
        const auto x = static_cast<int32_t>((side ? a >> 16 : a & 0xffff) << 8), y = static_cast<int32_t>((side ? b >> 16 : b & 0xffff) << 8);
        from_[side] = x;
        way_[side] = y - x;
    }
    random_ = k;
    randomSet_ = true;
}

// ---- The memory -------------------------------------------------------------------------------------------------
//
// For the picture, for sleep and for a quick RESET, the memory is known in 128 stretches: how loud each one is, and whether
// it still has to be cleared.

namespace
{
uint8_t shown(uint32_t loud) { return static_cast<uint8_t>((loud + 7) >> 3 > 255 ? 255 : (loud + 7) >> 3); }
} // namespace

REENCODE_NOINLINE void Engine::leaveBin()
{
    if (bin_ >= kBins)
        return;
    if (clear_)
        return leaveTapeBin(false);
    const int32_t most = peak_[0] > peak_[1] ? peak_[0] : peak_[1];
    // What was there before is gone only when the clock went through all of it.
    const uint32_t from = binFrom_ % kBinFrames, last = last_ % kBinFrames;
    const bool whole = last_ / kBinFrames == bin_ && ((from == 0 && last == kBinFrames - 1) || (from == kBinFrames - 1 && last == 0));
    uint16_t& loud = memory_->loud[bin_];
    const auto now = static_cast<uint16_t>(whole || most > loud ? most : loud);
    loudCount_ += (now != 0) - (loud != 0);
    loud = now;
    view_.bins[bin_].store(shown(now), std::memory_order_relaxed);
    bin_ = kBins;
}

REENCODE_NOINLINE void Engine::enterBin(uint32_t bin, uint32_t at)
{
    leaveBin();
    if (memory_->stale[bin].load(std::memory_order_relaxed))
        clearBin(bin);
    bin_ = bin;
    binFrom_ = at;
    peak_[0] = peak_[1] = 0;
}

REENCODE_NOINLINE void Engine::clearBin(uint32_t bin)
{
    uint32_t* const m = memory_->frames + bin * kBinFrames;
    if (carry_ && ! clear_)
        carryBin(bin);
    else
#if REENCODE_TSAN
    for (int i = 0; i < kBinFrames; ++i)
        putWord(m + i, 0);
#else
    std::memset(m, 0, kBinFrames * sizeof(uint32_t));
#endif
    if (bin == 0)
        putWord(memory_->frames + kFrames, 0);
    memory_->stale[bin].store(false, std::memory_order_release); // after the zeros: see read()
    --staleCount_;
}

std::atomic<uint32_t> Memory::made{0};

void Memory::measure()
{
    frames[kFrames] = frames[0];
    for (int b = 0; b < kBins; ++b)
    {
        int32_t most = 0;
        for (int i = b * kBinFrames; i < (b + 1) * kBinFrames; ++i)
        {
            const int32_t l = static_cast<int16_t>(frames[i] & 0xffff), r = static_cast<int16_t>(frames[i] >> 16);
            const int32_t al = l < 0 ? -l : l, ar = r < 0 ? -r : r;
            most = most > al ? most : al;
            most = most > ar ? most : ar;
        }
        loud[b] = static_cast<uint16_t>(most);
    }
}

bool Memory::read(uint32_t* to) const
{
    const uint32_t before = edition.load(std::memory_order_acquire);
    for (int b = 0; b < kBins; ++b, to += kBinFrames)
    {
        // An empty stretch may be cleared while this runs, which changes nothing: it counts as zeros from the start.
        const bool empty = stale[b].load(std::memory_order_acquire);
        for (int i = 0; i < kBinFrames; ++i)
            to[i] = empty ? 0 : __atomic_load_n(frames + b * kBinFrames + i, __ATOMIC_RELAXED);
    }
    std::atomic_thread_fence(std::memory_order_acquire);
    return before % 2 == 0 && edition.load(std::memory_order_relaxed) == before;
}

// Another memory is in place, already measured. One that was played before may still have stretches to clear.
void Engine::adopt()
{
    staleCount_ = tapeStale_ = 0;
    for (const auto& bin : memory_->stale)
        staleCount_ += bin.load(std::memory_order_relaxed);
    for (const auto& bin : memory_->tapeStale)
        tapeStale_ += bin.load(std::memory_order_relaxed);
    // The one of the two that holds the sound. If the other one is to play, chunk() sees to it.
    carry_ = false;
    clear_ = memory_->tapeLeads.load(std::memory_order_relaxed);
    ringBase_ = 0;
    ringSize_ = kTape;
    head_ = 0;
    heldNow_ = false;
    if (const uint32_t frames = memory_->loopLong.load(std::memory_order_relaxed); clear_ && frames != 0)
    {
        ringBase_ = memory_->loopFrom.load(std::memory_order_relaxed);
        ringSize_ = frames;
        ringPhase_ = static_cast<uint64_t>(memory_->loopPhase.load(std::memory_order_relaxed)) << 32;
        loopStep_ = int64_t(1) << 32;
        heldNow_ = true;
    }
    held_[0] = held_[1] = 0.0f;
    cutStale_ = anew_ = true;
    adoptLoudness();
    shared_.store(memory_, std::memory_order_release);
}

void Engine::adoptLoudness()
{
    loudCount_ = 0;
    for (int b = 0; b < kBins; ++b)
    {
        const uint32_t loud = clear_ ? static_cast<uint32_t>(memory_->tapeLoud[b]) >> 3 : memory_->loud[b];
        loudCount_ += (clear_ ? memory_->tapeLoud[b] : memory_->loud[b]) != 0;
        view_.bins[b].store(shown(loud), std::memory_order_relaxed);
    }
    bin_ = kBins;
    peak_[0] = peak_[1] = 0;
}

Memory* Engine::exchange(Memory* fresh)
{
    leaveBin(); // the old one may come back
    Memory* const old = memory_;
    memory_ = fresh;
    adopt();
    if (loudCount_ == 0)
        quietLoop(); // or a loop past 100 % would go on without the memory
    writing_ = seam_ = false; // until update() has seen the controls that came along
    rested_ = 0;
    return old;
}

Engine::~Engine()
{
    delete memory_;
    delete shadow_;
    for (Memory* m = returned(); m;)
        delete std::exchange(m, m->next);
}

void Engine::giveBack(Memory* m, uint32_t ticket, bool played)
{
    m->ticket = ticket;
    m->played = played;
    m->next = returned_.load(std::memory_order_relaxed);
    while (! returned_.compare_exchange_weak(m->next, m, std::memory_order_release, std::memory_order_relaxed)) {}
}

void Engine::bounce(Memory* into)
{
    if (shadow_)
        giveBack(shadow_, shadow_->ticket, false);
    shadow_ = into;
    restartBounce();
    view_.bounced.store(into ? kFrames : 0, std::memory_order_relaxed);
}

// The clock has jumped, or this is the beginning: a whole cycle from here.
void Engine::restartBounce()
{
    shadowAll_ = kFrames;
    if (shadow_)
        shadow_->tapeLeads.store(clear_, std::memory_order_relaxed);
    if (clear_)
    {
        shadowAll_ = static_cast<int>(within(static_cast<float>(realFrames_), 1.0f, static_cast<float>(kTape)));
        shadowTurn_ = ~0u / static_cast<uint32_t>(shadowAll_);
    }
    shadowLeft_ = shadowAll_;
    shadowBin_ = kBins;
    spokenAt_ = phase_;
}

Memory* Engine::bouncedInto()
{
    view_.bounced.store(0, std::memory_order_relaxed);
    return std::exchange(shadow_, nullptr);
}

// Every place is written once, so that nothing of what a new memory holds is left.
REENCODE_NOINLINE void Engine::record(uint32_t at, const float* now)
{
    if (shadowLeft_ == 0)
        return;
    alignas(8) int32_t most[2] = {};
    Peak peak = peakOf(most);
    // Some cores go beyond what twelve bits hold.
    const auto fits = [](float v) { return v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v; };
    put(shadow_->frames + at, pairOf(fits(now[0]), fits(now[1])), peak);
    keep(most, peak);
    if (at == 0)
        shadow_->frames[kFrames] = shadow_->frames[0];
    const uint32_t bin = at / kBinFrames;
    if (bin != shadowBin_)
    {
        // The stretch it began in is entered twice, at both ends.
        shadowMost_ = shadowLeft_ >= kBinFrames ? 0 : shadow_->loud[bin];
        shadowBin_ = bin;
    }
    const auto larger = static_cast<uint32_t>(most[0] > most[1] ? most[0] : most[1]);
    shadowMost_ = larger > shadowMost_ ? larger : shadowMost_;
    shadow_->loud[bin] = static_cast<uint16_t>(shadowMost_);
    --shadowLeft_;
}

// Around everything that changes the sound in the memory, so that the main thread can tell. A frame that it finds changed
// comes with the odd number.
void Engine::willWrite()
{
    const uint32_t at = memory_->edition.load(std::memory_order_relaxed);
    if (at % 2 != 0)
        return;
    memory_->edition.store(at + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
}

void Engine::wroteLast()
{
    const uint32_t at = memory_->edition.load(std::memory_order_relaxed);
    if (at % 2 != 0)
        memory_->edition.store(at + 1, std::memory_order_release);
}

bool Engine::init(double sampleRate)
{
    if (! memory_)
    {
        memory_ = new (std::nothrow) Memory();
        if (! memory_)
            return false;
        adopt();
    }
    rate2_ = static_cast<float>(sampleRate);
    glide_ = 1.0f - static_cast<float>(std::exp(-kChunk / (0.005 * sampleRate)));
    dcStep_ = static_cast<float>(1.0 - std::exp(-2.0 * 3.14159265358979 * 6.0 / sampleRate));
    duckAttack_ = static_cast<float>(1.0 - std::exp(-kChunk / (0.0015 * sampleRate)));
    duckRelease_ = static_cast<float>(1.0 - std::exp(-kChunk / (0.095 * sampleRate)));
    limiter_.init(rate2_);
    setFilter_ = 9.0f; // no place of the knob: its corner is another one now
    reset();
    return true;
}

void Engine::restart(bool empty)
{
    leaveBin();
    if (! following_)
        phase_ = 0;
    lfo_ = 0;
    anchorCore(0);
    cycle_ = 0;
    randomSet_ = false;
    restartBounce();
    if (! empty || controls.protect)
        return;
    quietLoop(); // or the last frames would bring all of it back
    willWrite();
    peak_[0] = peak_[1] = 0;
    for (int b = 0; b < kBins; ++b)
    {
        if (memory_->loud[b] != 0) // the others are empty, or marked already
        {
            memory_->loud[b] = 0;
            if (! memory_->stale[b].load(std::memory_order_relaxed)) // or the other memory's sound was to come there
            {
                memory_->stale[b].store(true, std::memory_order_relaxed);
                ++staleCount_;
            }
        }
        view_.bins[b].store(0, std::memory_order_relaxed);
    }
    loudCount_ = 0;
    if (clear_ || memory_->tapeLeads.load(std::memory_order_relaxed))
    {
        emptyTape();
        keep(joinFrom_, pairOf(lastWet_));
        join_ = kJoin;
    }
    carried();
}

// What is on its way from the memory back into it
void Engine::quietLoop()
{
    up1_.reset();
    down1_.reset();
    clip1_.reset();
    lift1_.reset();
    trim_.reset();
    filter_.clear();
    before_.clear();
    behind_.clear();
    std::memset(echo_, 0, sizeof echo_);
    for (int i = 0; i < 2; ++i)
        back2_[i] = dc_[i] = held_[i] = analog_[i] = level_[i] = source_[i] = 0.0f;
    std::memset(spoken_, 0, sizeof spoken_);
    for (Crush* c : {&crush_, &crushTicks_})
        c->s[0] = c->s[1] = c->s[2] = c->s[3] = c->at = 0.0f;
}

void Engine::reset()
{
    following_ = false;
    leaveBin();
    reversed_ = turned();
    startCore();
    restart(true);
    quietLoop(); // a protected memory as well
    up2_.reset();
    down2_.reset();
    clip2_.reset();
    lift2_.reset();
    limiter_.reset();
    for (int i = 0; i < 4; ++i)
        meterIn_[i] = meterOut_[i] = 0.0f;
    std::memset(dry_, 0, sizeof dry_);
    delayed_[0] = delayed_[1] = 0.0f;
    turn_.reset();
    split_.clear();
    dryAt_ = 0;
    duckPeak_ = duckAmount_ = duckStep_ = 0.0f;
    bend_ = 1.0f;
    join_ = 0;
    lastWet_[0] = lastWet_[1] = 0.0f;
    anew_ = true;
    fadeOut_ = 0;
    prepared_ = false;
    tapeOpening_ = 0;
    leap_ = 0;
    left_ = 0;
    loudest_ = loudIn_ = 0.0f;
    hush_ = false;
    rested_ = 0;
    jump_ = true;
    speed_ = -1.0;
    evenSpeed_ = -1.0;
    update();
}

// ---- The controls -----------------------------------------------------------------------------------------------

// Whether anything is recorded from here on. The clear memory sees to that by itself, frame by frame.
void Engine::holdOrWrite()
{
    const bool holds = clear_ ? controls.protect : held();
    // A memory that is held gets its seam mended when it next plays: until then it is saved as it was recorded.
    if (controls.core == kCut && ! clear_ && writing_ && holds)
    {
        seam_ = true;
        seamAt_ = last_;
    }
    seam_ = seam_ && holds;
    if (controls.core == kCut && ! clear_ && ! writing_ && ! holds && ! jump_)
        opening_ = openingOf_ = spliceTicks_;
    writing_ = ! holds;
    if (writing_)
        willWrite();
    else
    {
        leaveBin();
        if (! carry_) // or the rest of it is on its way
            wroteLast();
    }
}

void Engine::update()
{
    const Controls& c = controls;
    const uint32_t first = static_cast<uint32_t>(c.high1 << 8 | c.low1), second = static_cast<uint32_t>(c.high2 << 8 | c.low2);
    words_[0] = first;
    words_[1] = second;
    groupOf_ = ~0u;
    const int one = c.core == kUsr && c.one != kNop1 ? kIsPlace + c.one - 1 : c.one;
    switch (one)
    {
    case kAnd: ticks_ = pick<kAnd>(c.two); break;
    case kMul: ticks_ = pick<kMul>(c.two); break;
    case kOsc: ticks_ = pick<kOsc>(c.two); break;
    case kRnd: ticks_ = pick<kRnd>(c.two); break;
    case kIsPlace: ticks_ = pick<kIsPlace>(c.two); break;
    case kIsDelay: ticks_ = pick<kIsDelay>(c.two); break;
    case kIsLevel: ticks_ = pick<kIsLevel>(c.two); break;
    case kIsSound: ticks_ = pick<kIsSound>(c.two); break;
    default: ticks_ = pick<kNop1>(c.two); break;
    }
    mask1_ = first << 4;
    multiply_ = first & 0x7fff;
    negative_ = (first & 0x8000) != 0;
    wide_ = (c.high1 & 0x80) != 0;
    rate_ = rateTicks(c.high1 & 0x7f);
    depth_ = delayTicks(c.low1) << 4;

    // Backwards goes for the places between two frames as well, or each would be read the wrong way round.
    mask2_ = second << 4 | (c.two == kXor && (second & 1) ? 15u : 0u);
    half_ = c.two == kXor && (second & 0x8000) != 0;
    if (half_)
        mask2_ ^= 0x80000; // the left side goes without the top bit
    steps_ = static_cast<uint32_t>(c.high2);
    back_[0] = delayTicks(c.two == kMsk ? c.low2 : c.high2) << 4;
    back_[1] = delayTicks(c.low2) << 4;

    setCore();

    // How often a sound goes round until 70 dB are gone, each time through the whole memory at most. BIT makes loud out of
    // quiet, and what plays parts of the memory again and again may go on by itself long before 100 %.
    const float endless = c.core == kBit && (c.one != 0 || c.two != 0) ? 0.0004f
                          : c.core == kSeq || c.core == kUsr || (c.core == kCpu && c.one == kMul) ? 0.6f : 0.999f;
    if (c.feedback != roundsOf_ || endless != endlessFrom_)
    {
        roundsOf_ = c.feedback;
        endlessFrom_ = endless;
        rounds_ = c.feedback >= endless ? 1.0e9f : c.feedback <= 0.0003f ? 1.0f : 2.0f + std::log(0.0003f) / std::log(c.feedback);
    }
    if (c.place != setPlace_)
    {
        setPlace_ = c.place;
        filter_.clear(); // it would play what it held when it was last switched off
    }

    if (! c.limiter)
        limiter_.reset(); // it would go on where it was when it was last switched off

    holdOrWrite();
    estimateTail();
    if (turned() != reversed_)
    {
        leaveBin();
        reversed_ = turned();
        if (! following_)
            phase_ = ~phase_; // the same place, from where it now goes the other way
        restartBounce();
    }
}

void Engine::transpose(double semitones)
{
    static constexpr double kNotes[12] = {1.0,
                                          1.0594630943592953,
                                          1.1224620483093730,
                                          1.1892071150027210,
                                          1.2599210498948732,
                                          1.3348398541700344,
                                          1.4142135623730951,
                                          1.4983070768766815,
                                          1.5874010519681994,
                                          1.6817928305074290,
                                          1.7817974362806785,
                                          1.8877486253633868};
    if (semitones == 0.0)
    {
        ratio_ = 1.0;
        return;
    }
    int whole = static_cast<int>(semitones);
    whole -= static_cast<double>(whole) > semitones;
    const float part = static_cast<float>(semitones - whole);
    int octave = 0;
    for (; whole < 0; whole += 12)
        --octave;
    for (; whole >= 12; whole -= 12)
        ++octave;
    ratio_ = kNotes[whole] * static_cast<double>(powerOfTwo(static_cast<float>(octave))) * (part > 0.0f ? static_cast<double>(powerOfTwo(part / 12.0f)) : 1.0);
}

void Engine::song(double beat, double perFrame, bool playing)
{
    beat_ = beat;
    perFrame_ = perFrame;
    playing_ = playing;
}

// OSC and RND stand where they would be had they run since the start of the song, so that it sounds the same each time.
void Engine::anchor(int32_t cycles)
{
    const uint64_t sinceStart = (static_cast<uint64_t>(static_cast<int64_t>(cycles)) << 16) | (phase_ >> 48);
    lfo_ = sinceStart * rate_;
    anchorCore(sinceStart);
    cycle_ = static_cast<uint32_t>(cycles);
    randomSet_ = false;
}

// Ticks in half a frame, for a clock in time with the song: beats to the memory, which double when it would be too fast.
double Engine::synced(double& beats) const
{
    beats = syncedBeats(controls.sync, controls.cycle);
    double speed = 0.5 * kFrames * perFrame_ / beats;
    for (const double limit = fastest(); speed > limit;)
    {
        speed *= 0.5;
        beats *= 2.0;
    }
    if (wantsClear()) // which is as long as it is
        for (; speed < kSlowest; beats *= 0.5)
            speed *= 2.0;
    return speed;
}

double Engine::freely(float k) const
{
    const double half = 0.5 / static_cast<double>(rate2_);
    return (k <= 0.5f ? 88200.0 * static_cast<double>(k) : 44100.0 * static_cast<double>(powerOfTwo(6.0f * (k - 0.5f)))) * half;
}

void Engine::showClock()
{
    double beats;
    const double speed = (controls.sync != kSyncOff ? synced(beats) : freely(controls.freq)) * ratio_ * bendTarget_.load(std::memory_order_relaxed), limit = fastest();
    view_.clock.store(static_cast<float>(speed > limit ? limit : speed) * 2.0f * rate2_, std::memory_order_relaxed);
}

void Engine::clock()
{
    const double limit = fastest();
    double speed, more = 0.0;
    const float requested = bendTarget_.load(std::memory_order_relaxed);
    if (requested != bend_)
    {
        if (requested == 1.0f && controls.sync != kSyncOff && playing_ && ratio_ == 1.0)
        {
            // Take the live transport position on this chunk, even in the middle of a bar.
            bend_ = 1.0f;
            join_ = kJoin;
            keep(joinFrom_, pairOf(lastWet_));
        }
        else if (requested <= 0.0f)
            bend_ = most(bend_ - 2.0f * static_cast<float>(kChunk) / rate2_, 0.0f);
        else
        {
            bend_ += (requested - bend_) * glide_;
            if (absOf(requested - bend_) < 1.0e-5f)
                bend_ = requested;
        }
    }
    if (controls.sync != kSyncOff)
    {
        double beats;
        speed = synced(beats);
        beats_ = beats;
        const bool follow = playing_ && ratio_ == 1.0 && bend_ == 1.0f;
        if (follow)
        {
            double cycles = beat_ / beats;
            if (! (cycles < 1.0e9 && cycles > -1.0e9)) // years into a song, and more than an int holds
                cycles = std::fmod(cycles, 1048576.0);
            auto whole = static_cast<int32_t>(cycles);
            whole -= static_cast<double>(whole) > cycles;
            double part = cycles - static_cast<double>(whole);
            // The host truncates its beat at the start of each block. Drop that sub-tick error
            // on a strip release so a different block split does not move the landing point.
            if (join_ == kJoin)
                part = static_cast<uint32_t>(part * (kFrames * 256.0) + 0.5) * (1.0 / (kFrames * 256.0));
            if (part >= 1.0) // a hair before a cycle ends, rounded
            {
                part = 0.0;
                ++whole;
            }
            const uint64_t target = sixtyFour(part);
            const auto off = static_cast<int64_t>(target - phase_);
            constexpr int64_t kTick = int64_t(1) << 48;
            // A jump by whole cycles is none: in a loop of one bar, 1:2 is still every second time.
            if (! following_ || off > 64 * kTick || off < -64 * kTick)
            {
                leaveBin();
                phase_ = target;
                anchor(whole);
                restartBounce();
            }
            else if (off > kTick / 4 || off < -kTick / 4) // the host's clock is not quite ours: catch up within this chunk
                more = static_cast<double>(static_cast<int32_t>(off >> 32)) * (1.0 / 65536.0) / (2 * kChunk);
        }
        following_ = follow;
    }
    else
    {
        following_ = false;
        const float target = controls.freq;
        knobFreq_ += jump_ ? target - knobFreq_ : (target - knobFreq_) * glide_;
        if (absOf(target - knobFreq_) < 1.0e-6f)
            knobFreq_ = target;
        speed = freely(knobFreq_);
    }
    if (wantsClear() && speed < kSlowest)
        speed = kSlowest;
    varied_ = ratio_ != 1.0 || bend_ != 1.0f;
    if (speed != baseSpeed_)
    {
        baseSpeed_ = speed;
        cycleFrames_ = speed > kSlowest ? 0.5 * kFrames / speed : kTape - 4096.0;
    }
    speed *= ratio_ * bend_;
    speed = speed > limit ? limit : speed;
    if (wantsClear() && speed < 1.0e-4) // it stands: two hours for a cycle, and still a number of frames
        speed = 1.0e-4;
    const double even = speed; // what to show
    speed += more;
    speed = speed > 0.0 ? speed : 0.0;
    if (even != evenSpeed_)
    {
        evenSpeed_ = even;
        realFrames_ = even > 1.0e-3 ? 0.5 * kFrames / even : 0.5e3 * kFrames;
        estimateTail();
    }
    if (speed != speed_)
    {
        speed_ = speed;
        const double ticks = speed * 65536.0;
        const auto whole = static_cast<uint32_t>(ticks);
        step_ = (static_cast<uint64_t>(whole) << 32) | static_cast<uint32_t>((ticks - static_cast<double>(whole)) * kTwo32);
        perPhase_ = speed > 1.0e-7 ? 1.0 / speed : 1.0e7;
        perTick_ = static_cast<float>(perPhase_);
        perPhase_ *= 1.0 / 131072.0; // frames in 2^-16 of a tick
        view_.clock.store(static_cast<float>(even) * 2.0f * rate2_, std::memory_order_relaxed);
    }
}

// What goes with the clock: the filters around the memory, how long a splice is in ticks, and the echoes of CUT.
void Engine::follow()
{
    float hertz = static_cast<float>(evenSpeed_) * 2.0f * rate2_;
    {
        // Fewer bits and moments. In CUT's echoes at 12 bits they go by ticks, elsewhere by frames.
        const auto taken = static_cast<float>(rateHertz(static_cast<double>(controls.rate)));
        crush_.set(controls.bits, taken / rate2_);
        crushTicks_.set(controls.bits, hertz > 1.0f ? taken / hertz : 0.0f);
        dirtAt_ = crush_.on() ? controls.place : static_cast<int>(kPlaceOff);
        if (clear_)
            hertz = taken;
    }
    knobSmooth_ += jump_ ? controls.smooth - knobSmooth_ : (controls.smooth - knobSmooth_) * glide_;
    if (absOf(controls.smooth - knobSmooth_) < 1.0e-4f)
        knobSmooth_ = controls.smooth;
    // At full strength just below half the clock, and three octaves above that at none.
    float corner = knobSmooth_ < 0.004f ? 0.0f : 0.42f * hertz * powerOfTwo(3.0f * (1.0f - knobSmooth_)); // 0 with all of it
    if (corner > 0.4f * rate2_)
        corner = 0.0f;
    if (corner != smoothAt_)
    {
        if (smoothAt_ == 0.0f)
        {
            before_.clear();
            behind_.clear();
        }
        smoothAt_ = corner;
        before_.set(corner < 20.0f ? 20.0f : corner, false, rate2_);
        behind_ = before_.with(behind_);
    }
    knobBass_ += jump_ || split1_ == 0.0f ? controls.bass - knobBass_ : (controls.bass - knobBass_) * glide_;
    if (knobBass_ != setBass_)
    {
        setBass_ = knobBass_;
        split_.set(40.0f * powerOfTwo(3.3219281f * knobBass_), rate2_);
    }
    const float split = controls.bass > 0.0f ? 1.0f : 0.0f;
    if (jump_)
        split1_ = split;
    splitStep_ = within(split - split1_, -0.0625f, 0.0625f) * (1.0f / kChunk);
    if (split1_ == 0.0f && splitStep_ == 0.0f)
        split_.clear();
    if (controls.core != kCut)
        return;
    hertz = static_cast<float>(evenSpeed_) * 2.0f * rate2_;
    // The echoes keep time with the song whatever the clock does. One that is longer than the memory is halved until it fits.
    const double beat = controls.sync != kSyncOff ? kFrames / beats_ : 2.0 * freely(knobFreq_) / (perFrame_ > 1.0e-9 ? perFrame_ : 2.0 / static_cast<double>(rate2_)); // without a song, 120 beats a minute
    double late = kEchoBeats[controls.echo] * beat;
    while (late > kFrames - 512)
        late *= 0.5;
    const uint32_t echo = late <= 0.0 ? 0 : static_cast<uint32_t>((late < 64.0 ? 64.0 : late) * 32768.0 + 0.5); // sixteenths, and 11 bits
    if (echo != echoTo_)
    {
        echoTo_ = echo;
        echoTicks_ = static_cast<float>(late);
        estimateTail();
    }
    besideTo_ = controls.flip ? static_cast<uint32_t>(static_cast<double>(echoTo_) * kEchoBeside[controls.echo]) : echoTo_;
    if (echoAt_ == 0 || jump_)
    {
        echoAt_ = echoTo_;
        besideAt_ = besideTo_;
    }
    spliceTicks_ = static_cast<uint32_t>(least(static_cast<float>(spliceSeconds(static_cast<double>(controls.splice))) * hertz, 4096.0f));
    const float knob = setPlace_ == kPlaceFeedback ? knobFilter_ : 0.0f;
    if (hertz != echoOf_[0] || knob != echoOf_[1])
    {
        echoOf_[0] = hertz;
        echoOf_[1] = knob;
        const auto share = [&](float corner) { return 1.0f - powerOfTwo(most(-9.0647203f * corner / most(hertz, 1.0f), -100.0f)); };
        const float open = 9.2288187f;
        echoLow_ = share(knob > kFilterDead ? most(20.0f * powerOfTwo(open * knob), kEchoBass) : kEchoBass);
        echoHigh_ = knob < -kFilterDead ? share(40.0f * powerOfTwo(open * (1.0f + knob))) : 1.0f;
    }
    const float level = (controls.invert ? -controls.feedback : controls.feedback) * (1.0f - duckAmount_ - duckStep_ * kChunk);
    const float ticks = static_cast<float>(speed_) * (2 * kChunk);
    if (jump_ || ticks < 1.0f)
        echoLevel_ = level;
    echoStep_ = ticks < 1.0f ? 0.0f : (level - echoLevel_) / ticks;
    if (clear_)
        followClear();
}

// Every 16 frames.
void Engine::chunk()
{
    const Controls& c = controls;
    clock();
    if (wantsClear() != clear_)
        changeMemory();
    if (! clear_ && writing_ == held())
        holdOrWrite();
    view_.following.store(following_, std::memory_order_relaxed);

    aim(kGain, decibelGain(c.input));
    aim(kOut, bend_ < 0.125f ? decibelGain(c.output) * 8.0f * bend_ : decibelGain(c.output)); // a tape that stands is silent
    aim(kFeed, (c.invert ? -c.feedback : c.feedback) * loopScale_);
    aim(kMix, c.mix);
    // The preceding 16 frames give one stereo peak even when the host splits a block.
    // Ease into the knee at -9 dBFS. Interpolate reduction, including moves of the knob.
    const float peak = std::min(1.0f, duckPeak_ * 2.8f);
    const float target = c.duck * peak * (2.0f - peak);
    if (target == 0.0f && duckAmount_ < 1.0e-6f)
        duckAmount_ = 0.0f;
    duckStep_ = (target - duckAmount_) * (target > duckAmount_ ? duckAttack_ : duckRelease_) * (1.0f / kChunk);
    // The other sound is late by the filters and by half a tick on average, up to a clock too slow to matter.
    const float ticks = static_cast<float>(speed_) * 2.0f;
    aim(kLate, kWetDelay + (ticks > 1.0f / 64.0f ? 0.5f / ticks : 32.0f));

    knobFilter_ += jump_ ? c.filter - knobFilter_ : (c.filter - knobFilter_) * glide_;
    if (absOf(c.filter - knobFilter_) < 1.0e-5f)
        knobFilter_ = c.filter;
    if (knobFilter_ != setFilter_)
    {
        setFilter_ = knobFilter_;
        const float k = knobFilter_, open = 9.2288187f; // 600 = 2^9.2288
        if (absOf(k) < kFilterDead)
            filter_.clear();
        else
            filter_.set(k < 0.0f ? 40.0f * powerOfTwo(open * (1.0f + k)) : 20.0f * powerOfTwo(open * k), k > 0.0f, rate2_);
    }
    follow();
    if (speaks_)
        mouth();
    jump_ = false;

    // A RESET leaves the clearing to whoever needs a stretch first. The rest goes bit by bit.
    if (staleCount_ != 0)
        for (int i = 0; i < 2; ++i)
        {
            sweep_ = (sweep_ + 1) % kBins;
            if (memory_->stale[sweep_].load(std::memory_order_relaxed))
                clearBin(static_cast<uint32_t>(sweep_));
        }
    else if (carry_ && ! clear_)
        carried();
    const auto places = [&] { return static_cast<uint32_t>(static_cast<float>(shadowLeft_) * (static_cast<float>(kFrames) / static_cast<float>(shadowAll_)) + 0.5f); };
    view_.bounced.store(! shadow_ ? 0 : clear_ ? places() : static_cast<uint32_t>(shadowLeft_), std::memory_order_relaxed);
    view_.chunks.fetch_add(1, std::memory_order_relaxed);
}

// ---- Sound ------------------------------------------------------------------------------------------------------

void Engine::process(const float* inL, const float* inR, float* outL, float* outR, int n)
{
    int at = 0;
    while (at < n)
    {
        if (left_ == 0)
        {
            chunk();
            left_ = kChunk;
        }
        if (__builtin_expect(seam_, 0))
        {
            seam_ = false;
            willWrite(); // whoever is reading the memory for a save takes it again
            heal();
            wroteLast();
        }
        const int m = n - at < left_ ? n - at : left_;
        const float *l = inL + at, *r = inR + at;
        float mended[2][kChunk];
        if (__builtin_expect(! sensible(l, m) || ! sensible(r, m), 0)) // one of those would go round for ever
        {
            for (int i = 0; i < m; ++i)
            {
                mended[0][i] = sensible(l + i, 1) ? l[i] : 0.0f;
                mended[1][i] = sensible(r + i, 1) ? r[i] : 0.0f;
            }
            l = mended[0];
            r = mended[1];
        }
        frames(l, r, outL + at, outR + at, m);
        beat_ += m * perFrame_;
        at += m;
        left_ -= m;
        if (left_ > 0)
            continue;
        // The end of the chunk: what the panel wants to know, and whether there is anything left to play.
        auto take = [](float* v) {
            const float a = most(v[0], v[1]), b = most(v[2], v[3]);
            v[0] = v[1] = v[2] = v[3] = 0.0f;
            return most(a, b);
        };
        const float in = take(meterIn_), out = take(meterOut_);
        if (in > view_.input.load(std::memory_order_relaxed))
            view_.input.store(in, std::memory_order_relaxed);
        if (out > view_.output.load(std::memory_order_relaxed))
            view_.output.store(out, std::memory_order_relaxed);
        view_.gain.store(controls.limiter ? limiter_.gain : 1.0f, std::memory_order_relaxed);
        const bool silence = loudIn_ <= kSilent, quiet = silence && loudest_ <= kSilent && loudCount_ == 0 && peak_[0] == 0 && peak_[1] == 0 && held_[0] == 0.0f && held_[1] == 0.0f &&
                           (! clear_ || heldNow_ || sinceLoud_ > static_cast<uint32_t>(echoGoal_[0] >> 32) + 4096u);
        view_.heard.store(loudest_ >= 1.0e-5f || loudIn_ >= 1.0e-5f, std::memory_order_relaxed);
        rested_ = quiet ? (rested_ < 1000 ? rested_ + 1 : rested_) : 0;
        // Rounding to 12 bits would keep the last steps of an echo going round for ever: 0.8 of one step is one step.
        // Without an input, or with one below half a step, what comes back is rounded towards zero, and so gets there.
        hush_ = controls.feedback < 0.999f && (silence || (! clear_ && loudIn_ * at_[kGain] < 0.5f / kFullScale));
        duckPeak_ = loudIn_;
        loudest_ = loudIn_ = 0.0f;
    }
}

// Up to twice the sample rate and through the clipper, with the highest peak before it
static REENCODE_INLINE void twice(HalfBand& up, SoftClip& clip, float* highest, const float* from, float* to, int n)
{
    HalfBand::Now band = up.now();
    F4 most = load(highest);
    for (int i = 0; i < n; ++i)
    {
        const F4 risen = band.up(pairOf(from + 2 * i));
        most = vmax(most, vabs(risen));
        store(to + 4 * i, risen);
    }
    up.keep(band);
    store(highest, most);
    SoftClip::Now bend = clip.now();
    for (int i = 0; i < n; ++i)
        store(to + 4 * i, bend.run(load(to + 4 * i)));
    clip.keep(bend);
}

// 2 n half frames of ticks: from one pair of `line` to the next. Without a tick the converter goes on holding what it holds.
REENCODE_INLINE void Engine::play(const float* line, float* played, int n)
{
    const uint64_t after = phase_ + step_ * static_cast<uint32_t>(2 * n);
    if ((after ^ phase_) >> 48)
        return ticks_(*this, line, played, 2 * n);
    phase_ = after;
    const F4 held = four(pairOf(held_), pairOf(held_));
    for (int i = 0; i < n; ++i)
        store(played + 4 * i, held);
}

// From the input to where the output level comes in, for n frames of which nothing goes back in: all of them go through
// each part together.
REENCODE_INLINE void Engine::inside(const float* in, float* wet, int n, int place)
{
    alignas(16) float line[4 * kChunk + 4], played[4 * kChunk], softer[2 * kChunk];
    float* const half = line + 4; // the last half frame before is in front of the first
    {
        Glide gain(*this, kGain);
        Lift::Now lift = lift1_.now();
        const Pair nothing = both(0.0f);
        if (smoothAt_ != 0.0f)
        {
            Filter::Now filter = before_.now();
            for (int i = 0; i < n; ++i)
                keep(softer + 2 * i, filter.run(pairOf(in + 2 * i)));
            before_.keep(filter);
            in = softer;
        }
        if (place == kPlaceIn)
        {
            Filter::Now filter = filter_.now();
            for (int i = 0; i < n; ++i)
                keep(wet + 2 * i, lift.run(filter.run(plusTimes(nothing, pairOf(in + 2 * i), gain.next()))));
            filter_.keep(filter);
        }
        else
            for (int i = 0; i < n; ++i)
                keep(wet + 2 * i, lift.run(plusTimes(nothing, pairOf(in + 2 * i), gain.next())));
        lift1_.keep(lift);
    }
    if (dirtAt_ == kPlaceIn)
        coarse(wet, n);
    if (controls.limiter)
        for (int i = 0; i < n; ++i)
            keep(wet + 2 * i, limiter_.run(pairOf(wet + 2 * i)));
    twice(up1_, clip1_, meterIn_, wet, half, n);
    keep(half - 2, pairOf(analog_));
    keep(analog_, pairOf(half + 4 * n - 2));
    play(half - 2, played, n);
    {
        HalfBand::Now band = down1_.now();
        Pair dc = pairOf(dc_);
        const Pair dcStep = both(dcStep_);
        for (int i = 0; i < n; ++i)
        {
            const Pair f = minus(band.down(load(played + 4 * i)), dc);
            dc = plusTimes(dc, f, dcStep);
            keep(wet + 2 * i, f);
        }
        down1_.keep(band);
        keep(dc_, dc);
    }
    if (smoothAt_ != 0.0f)
    {
        Filter::Now filter = behind_.now();
        for (int i = 0; i < n; ++i)
            keep(wet + 2 * i, filter.run(pairOf(wet + 2 * i)));
        behind_.keep(filter);
    }
    if (place >= kPlaceFeedback) // in the feedback it only gets ready for when there is some again
    {
        Filter::Now filter = filter_.now();
        for (int i = 0; i < n; ++i)
        {
            const Pair f = filter.run(pairOf(wet + 2 * i));
            if (place == kPlaceOut)
                keep(wet + 2 * i, f);
        }
        filter_.keep(filter);
    }
    if (dirtAt_ == kPlaceOut)
        coarse(wet, n);
}

// The same where each frame has to be through all of it before the next one: with feedback, and for voice(), which has to
// know where the clock is.
REENCODE_INLINE void Engine::around(const float* in, float* wet, int n, int place, bool looping)
{
    const bool limiting = controls.limiter, flip = controls.flip, hush = hush_ && looping;
    Glide gain(*this, kGain), feed(*this, kFeed);
    for (int i = 0; i < n; ++i)
    {
        alignas(16) float line[8], played[4];
        Pair f = pairOf(in + 2 * i);
        if (smoothAt_ != 0.0f)
            f = once(before_, f);
        f = plusTimes(pairOf(back2_), f, gain.next());
        if (place == kPlaceIn)
            f = once(filter_, f);
        f = once(lift1_, f);
        if (__builtin_expect(dirtAt_ == kPlaceIn, 0))
            f = crush_.run(f);
        if (limiting)
            f = limiter_.run(f);
        const F4 risen = once(up1_, four(f, f));
        store(meterIn_, vmax(load(meterIn_), vabs(risen)));
        const F4 bent = once(clip1_, risen);
        keep(line + 2, pairOf(analog_));
        keep(analog_, high(bent));
        store(line + 4, bent);
        play(line + 2, played, 1);
        HalfBand::Now band = down1_.now();
        f = band.down(load(played));
        down1_.keep(band);
        if (follows_)
        {
            keep(played, f);
            voice(played);
            f = pairOf(played);
        }
        const Pair dc = pairOf(dc_);
        f = minus(f, dc);
        keep(dc_, plusTimes(dc, f, dcStep_));
        if (smoothAt_ != 0.0f)
            f = once(behind_, f);
        Pair b = f;
        if (place >= kPlaceFeedback)
        {
            b = once(filter_, f);
            if (place == kPlaceOut)
                f = b;
        }
        if (__builtin_expect(dirtAt_ >= kPlaceFeedback, 0))
        {
            b = crush_.run(b);
            if (dirtAt_ == kPlaceOut)
                f = b;
        }
        keep(wet + 2 * i, f);
        if (! looping)
            continue;
        b = once(trim_, b);
        if (flip)
            b = crossed(b);
        keep(back2_, times(b, feed.next()));
        if (hush)
            for (float& x : back2_)
            {
                const float less = absOf(x) - 0.55f / kFullScale;
                x = less <= 0.0f ? 0.0f : x < 0.0f ? -less : less;
            }
    }
}

// The output level and its clipper
REENCODE_INLINE void Engine::outside(float* wet, int n)
{
    alignas(16) float half[4 * kChunk];
    {
        Glide level(*this, kOut);
        Lift::Now lift = lift2_.now();
        for (int i = 0; i < n; ++i)
            keep(wet + 2 * i, lift.run(times(pairOf(wet + 2 * i), level.next())));
        lift2_.keep(lift);
    }
    twice(up2_, clip2_, meterOut_, wet, half, n);
    HalfBand::Now band = down2_.now();
    for (int i = 0; i < n; ++i)
        keep(wet + 2 * i, band.down(load(half + 4 * i)));
    down2_.keep(band);
}

// What comes in: how loud it is, what of it goes past all of this, and for later.
bool Engine::gather(const float* inL, const float* inR, float* in, float* bass, int n)
{
    Pair loudIn = both(loudIn_);
    for (int i = 0; i < n; ++i)
    {
        const Pair x = pairOf(inL + i, inR + i);
        keep(in + 2 * i, x);
        loudIn = most(loudIn, absOf(x));
    }
    loudIn_ = mostOf(loudIn);
    const bool splits = split1_ != 0.0f || splitStep_ != 0.0f;
    if (splits)
    {
        Split::Now split = split_.now();
        float part = split1_;
        for (int i = 0; i < n; ++i)
        {
            const Pair x = pairOf(in + 2 * i);
            Pair high;
            const Pair low = split.run(x, high);
            keep(bass + 2 * i, times(low, part));
            keep(in + 2 * i, plusTimes(x, minus(high, x), part));
            part += splitStep_;
        }
        split1_ = absOf(part) < 1.0e-6f ? 0.0f : part;
        split_.keep(split);
    }
    for (int i = 0; i < n; ++i)
        keep(dry_ + 2 * ((dryAt_ + static_cast<uint32_t>(i)) % kDry), pairOf(in + 2 * i));
    return splits;
}

// From what was heard last into what is heard now, where one has nothing to do with the other
void Engine::join(float* wet, int n)
{
    if (join_ > 0)
    {
        const Pair from = pairOf(joinFrom_);
        for (int i = 0; i < n && join_ > 0; ++i, --join_)
        {
            const Pair f = pairOf(wet + 2 * i);
            keep(wet + 2 * i, plusTimes(f, minus(from, f), static_cast<float>(join_) * (1.0f / kJoin)));
        }
    }
    keep(lastWet_, pairOf(wet + 2 * (n - 1)));
}

void Engine::giveOut(float* wet, const float* bass, float* outL, float* outR, int n)
{
    if (bass)
        for (int i = 0; i < n; ++i)
            keep(wet + 2 * i, plus(pairOf(wet + 2 * i), pairOf(bass + 2 * i)));
    dryAt_ += static_cast<uint32_t>(n);
    Pair loudest = both(loudest_);
    for (int i = 0; i < n; ++i)
    {
        const Pair f = pairOf(wet + 2 * i);
        loudest = most(loudest, absOf(f));
        keep(outL + i, outR + i, f);
    }
    loudest_ = mostOf(loudest);

    F4 at = load(at_);
    float late = at_[kLate];
    for (int i = 0; i < n; ++i)
    {
        at = at + load(pace_);
        late += pace_[kLate];
    }
    store(at_, at);
    at_[kLate] = late;
}

REENCODE_NOINLINE void Engine::frames(const float* inL, const float* inR, float* outL, float* outR, int n)
{
    if (clear_)
    {
        for (int m; n > 0; n -= m)
        {
            m = together(n);
            framesClear(inL, inR, outL, outR, m);
            inL += m;
            inR += m;
            outL += m;
            outR += m;
        }
        return;
    }
    const int place = absOf(knobFilter_) < kFilterDead ? static_cast<int>(kPlaceOff) : controls.place;
    const bool looping = at_[kFeed] != 0.0f || pace_[kFeed] != 0.0f;
    usual_ = ! reversed_ && ! shadow_ && staleCount_ == 0;
    alignas(16) float in[2 * kChunk], wet[2 * kChunk], bass[2 * kChunk];
    const bool splits = gather(inL, inR, in, bass, n);

    if (! looping)
    {
        trim_.reset();
        back2_[0] = back2_[1] = 0.0f;
    }
    if (looping || follows_)
        around(in, wet, n, place, looping);
    else
        inside(in, wet, n, place);
    outside(wet, n);

    // Leave the memory, feedback and dry level alone, including at 100% wet. CUT turns down its echoes instead.
    if (controls.core == kCut)
        for (int i = 0; i < n; ++i) // one by one, so that it comes out the same however a host splits its blocks
            duckAmount_ += duckStep_;
    else if (duckAmount_ != 0.0f || duckStep_ != 0.0f)
    {
        float amount = duckAmount_;
        for (int i = 0; i < n; ++i)
        {
            keep(wet + 2 * i, times(pairOf(wet + 2 * i), both(1.0f - amount)));
            amount += duckStep_;
        }
        duckAmount_ = amount;
    }

    join(wet, n);

    // With the input as it was then: whole frames from the ring, and half a frame to one and a half through an all-pass
    if (at_[kMix] != 1.0f || pace_[kMix] != 0.0f)
    {
        uint32_t whole = 0;
        float share = 0.0f;
        const auto waits = [&](float late) {
            whole = static_cast<uint32_t>(late - 0.5f);
            const float part = late - static_cast<float>(static_cast<int32_t>(whole));
            share = (1.0f - part) / (1.0f + part);
        };
        waits(at_[kLate]);
        float mix = at_[kMix], late = at_[kLate];
        Pair delayed = pairOf(delayed_);
        for (int i = 0; i < n; ++i)
        {
            if (mix != 1.0f)
            {
                if (pace_[kLate] != 0.0f)
                    waits(late);
                const uint32_t at = dryAt_ + static_cast<uint32_t>(i) - whole;
                const Pair one = pairOf(dry_ + 2 * (at % kDry)), before = pairOf(dry_ + 2 * ((at - 1) % kDry));
                delayed = plusTimes(before, minus(one, delayed), share);
                const Pair d = turn_.run(delayed);
                keep(wet + 2 * i, plusTimes(d, minus(pairOf(wet + 2 * i), d), mix));
            }
            mix += pace_[kMix];
            late += pace_[kLate];
        }
        keep(delayed_, delayed);
    }
    giveOut(wet, splits ? bass : nullptr, outL, outR, n);
    if (at_[kMix] == 1.0f && pace_[kMix] == 0.0f) // nothing old when it is needed again
    {
        turn_.reset();
        delayed_[0] = delayed_[1] = 0.0f;
    }
}

// ---- Around the sound -------------------------------------------------------------------------------------------

void Engine::estimateTail()
{
    // An echo of CUT goes round in its own time. After the last one a piece may still play all of the memory.
    const float rounds = controls.core == kCut ? 1.0f + rounds_ * echoTicks_ * (1.0f / kFrames) : rounds_;
    if (wantsClear())
    {
        const float late = static_cast<float>(static_cast<int32_t>(echoGoal_[0] >> 32));
        const float all = static_cast<float>(cycleFrames_) + late * (1.0f + rounds_);
        tail_.store(controls.protect || all > 2.0e9f ? INT32_MAX : static_cast<uint32_t>(all) + 4096, std::memory_order_relaxed);
        return;
    }
    const float frames = evenSpeed_ > 0.01 ? static_cast<float>(kFrames) / (static_cast<float>(evenSpeed_) * 2.0f) * rounds : 4.0e9f;
    tail_.store(controls.protect || frames > 2.0e9f ? INT32_MAX : static_cast<uint32_t>(frames) + (follows_ ? 36864 : 4096), std::memory_order_relaxed);
}

} // namespace reencode
