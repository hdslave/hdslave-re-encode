// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// Checks the engine: every instruction against a plain model of it, delays to the bit, the clock against the song, the
// memory, and that nothing depends on the size of the blocks.
#include "dsp/engine.h"
#include "measure.h"
#include "plain_engine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace reencode;

namespace
{
int failures = 0;
long checks = 0;
#define CHECK(ok, ...)                                                                                                 \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (! (ok))                                                                                                    \
        {                                                                                                              \
            ++failures;                                                                                                \
            std::printf("FAILED %s:%d %s: ", __FILE__, __LINE__, #ok);                                                 \
            std::printf(__VA_ARGS__);                                                                                  \
            std::printf("\n");                                                                                         \
        }                                                                                                              \
    } while (0)

constexpr double kPi = 3.14159265358979323846;
using Sound = std::vector<float>;
struct Stereo
{
    Sound l, r;
    explicit Stereo(size_t n = 0) : l(n), r(n) {}
};

std::mt19937 rng(20261225);
int upTo(int n) { return static_cast<int>(rng() % static_cast<uint32_t>(n)); }
float unit() { return static_cast<float>(rng() >> 8) / 16777216.0f; }

Stereo noise(size_t n, float level)
{
    Stereo s(n);
    for (size_t i = 0; i < n; ++i)
    {
        s.l[i] = (2.0f * unit() - 1.0f) * level;
        s.r[i] = (2.0f * unit() - 1.0f) * level;
    }
    return s;
}
Stereo sine(size_t n, double hertz, double level)
{
    Stereo s(n);
    for (size_t i = 0; i < n; ++i)
        s.l[i] = s.r[i] = static_cast<float>(level * std::sin(2.0 * kPi * hertz * static_cast<double>(i) / 44100.0));
    return s;
}
Stereo run(Engine& e, const Stereo& in)
{
    Stereo out(in.l.size());
    e.process(in.l.data(), in.r.data(), out.l.data(), out.r.data(), static_cast<int>(in.l.size()));
    return out;
}
Controls plain(double hertz = 44100.0)
{
    Controls c;
    c.freq = static_cast<float>(clockKnob(hertz));
    return c;
}
Controls anything(int cores = 1)
{
    Controls c;
    c.core = upTo(cores);
    c.one = upTo(kOperatorsOne);
    c.two = upTo(kOperatorsTwo);
    c.high1 = upTo(256);
    c.low1 = upTo(256);
    c.high2 = upTo(256);
    c.low2 = upTo(256);
    c.freq = unit();
    c.sync = upTo(2) ? static_cast<int>(kSyncOff) : upTo(kSyncs);
    c.cycle = upTo(kCycles);
    c.reverse = upTo(3) == 0;
    c.input = unit() - 0.5f;
    c.output = unit() * 0.5f - 0.5f;
    c.limiter = upTo(2);
    c.filter = upTo(2) ? 0.0f : 2.0f * unit() - 1.0f;
    c.place = upTo(kPlaces);
    c.feedback = unit() * 1.1f;
    c.flip = upTo(2);
    c.invert = upTo(2);
    c.mix = upTo(2) ? 1.0f : unit();
    return c;
}

const char* const kFormulas[6] = {"", "t*(t>>8&n|a)", "a+(t>>1)", "t^b", "t*5&t>>7|t*3&t>>10", "(t%a)*3+b/(n+1)"};

// ---- The model of the instructions, written from their description and not from the engine -------------------------

struct Model
{
    const Controls& c;
    uint64_t swing = 0; // of OSC and RND
    uint32_t cycle = 0;

    static double scale(int b) // SUB, MSK, OSC, RND: 0 .. 255 to 0 .. 65535, in straight pieces
    {
        if (b == 255)
            return 65535;
        const int octave = std::max(b / 16 - 4, 0);
        if (b < 128)
            return b < 64 ? b : b < 96 ? 64 + 2 * (b - 64) : 128 + 4 * (b - 96);
        return (16 + b % 16) * std::pow(2.0, octave);
    }
    static double rate(int b) // 0 .. 127 to 0 .. 32768
    {
        return b == 127 ? 32768 : b < 32 ? b : std::floor(scale(2 * b) / 2);
    }
    static int64_t turn(int64_t v) { return ((v % (1 << 20)) + (1 << 20)) % (1 << 20); }

    // RND and OSC add less than one place of rounding, so the caller allows for that.
    void places(uint32_t at, int64_t& left, int64_t& right) const
    {
        const int first = c.high1 * 256 + c.low1, second = c.high2 * 256 + c.low2;
        left = right = static_cast<int64_t>(at) * 16;
        const double depth = scale(c.low1) * 16.0, r = rate(c.high1 % 128);
        switch (c.one)
        {
        case kAnd:
            for (int bit = 0; bit < 16; ++bit)
                if (first >> bit & 1)
                    left = right = left - (left >> (bit + 4) & 1) * (int64_t(1) << (bit + 4));
            break;
        case kMul:
        {
            const double times = (first & 0x7fff) / 256.0;
            const auto place = static_cast<int64_t>(std::floor(at * times * 16.0));
            left = right = turn(first & 0x8000 ? -place : place);
            break;
        }
        case kOsc:
        {
            const double where = std::fmod(static_cast<double>(swing) / 1048576.0, 1.0);
            const double wave = r == 0.0 ? 1.0 : 1.0 - std::fabs(2.0 * where - 1.0);
            left = turn(static_cast<int64_t>(left - std::floor(depth * wave + 0.5)));
            right = c.high1 & 0x80 ? turn(static_cast<int64_t>(right - std::floor(depth * (1.0 - wave) + 0.5))) : left;
            break;
        }
        default: break;
        }
        switch (c.two)
        {
        case kOr:
            for (int bit = 0; bit < 16; ++bit)
                if (second >> bit & 1)
                {
                    const int64_t one = int64_t(1) << (bit + 4);
                    left = left / one % 2 ? left : left + one;
                    right = right / one % 2 ? right : right + one;
                }
            break;
        case kXor:
            for (int bit = 0; bit < 16; ++bit)
                if (second >> bit & 1)
                {
                    const int64_t one = int64_t(1) << (bit + 4);
                    if (bit < 15)
                        left += left / one % 2 ? -one : one;
                    right += right / one % 2 ? -one : one;
                    if (bit == 0) // between two places, too
                    {
                        left += 15 - 2 * (left % 16);
                        right += 15 - 2 * (right % 16);
                    }
                }
            break;
        case kMsk:
            if (! (c.high2 >> (7 - at * 8 / 65536) & 1))
                left = right = static_cast<int64_t>(at) * 16;
            left = turn(left - static_cast<int64_t>(scale(c.low2)) * 16);
            right = turn(right - static_cast<int64_t>(scale(c.low2)) * 16);
            break;
        case kSub:
            left = turn(left - static_cast<int64_t>(scale(c.high2)) * 16);
            right = turn(right - static_cast<int64_t>(scale(c.low2)) * 16);
            break;
        default: break;
        }
    }
};

int64_t apart(int64_t a, int64_t b)
{
    const int64_t d = Model::turn(a - b);
    return std::min(d, (int64_t(1) << 20) - d);
}

void instructions()
{
    Engine e;
    e.init(44100.0);
    int kinds[kOperatorsOne][kOperatorsTwo] = {};
    for (int round = 0; round < 1200; ++round)
    {
        e.controls = plain();
        Controls& c = e.controls;
        c.one = round % 5;
        c.two = round / 5 % 5;
        c.high1 = upTo(256);
        c.low1 = upTo(256);
        c.high2 = upTo(256);
        c.low2 = upTo(256);
        if (upTo(6) == 0)
            c.high1 &= 0x80; // no rate
        c.reverse = upTo(2);
        if (c.one == kRnd)
            continue; // its own test
        e.reset();
        Model m{c};
        float in[2] = {}, out[2];
        const int frames = 200;
        // Somewhere in the memory: the song says where.
        c.sync = kSyncStraight;
        c.cycle = 3;
        const double perFrame = 4.0 / 65536.0; // one place in every frame
        const double from = 4.0 * upTo(3) + upTo(65536) / 65536.0 * 4.0;
        bool ok = true;
        for (int i = 0; i < frames && ok; ++i)
        {
            if (i % kChunk == 0)
                e.song(from + (i + 0.25) * perFrame, perFrame, true);
            e.process(in, in, out, out, 1);
            const auto ticks = static_cast<uint64_t>(std::floor(from / perFrame + i + 1.25 + 1.0e-6));
            const auto clock = static_cast<uint32_t>(ticks % 65536);
            const uint32_t at = c.reverse ? 65535 - clock : clock;
            m.swing = (ticks - 1) * static_cast<uint64_t>(Model::rate(c.high1 % 128)); // as it was before this tick
            int64_t left, right;
            m.places(at, left, right);
            const int64_t l = e.view().readLeft.load(), r = e.view().readRight.load();
            const int64_t slack = c.one == kOsc ? (c.two == kOr || c.two == kXor ? 1 << 30 : 2) : 0;
            ok = e.view().write.load() == at && apart(l, left) <= slack && apart(r, right) <= slack;
            CHECK(ok, "%d %02x%02x, %d %02x%02x%s, tick %u: %u, %.4f %.4f, not %u, %.4f %.4f", c.one, static_cast<unsigned>(c.high1),
                  static_cast<unsigned>(c.low1), c.two, static_cast<unsigned>(c.high2), static_cast<unsigned>(c.low2), c.reverse ? " back" : "",
                  static_cast<unsigned>(i), e.view().write.load(), static_cast<double>(l) / 16.0, static_cast<double>(r) / 16.0, at,
                  static_cast<double>(left) / 16.0, static_cast<double>(right) / 16.0);
        }
        ++kinds[c.one][c.two];
        if (failures > 10)
            return;
    }
    for (int one = 0; one < kOperatorsOne; ++one)
        for (int two = 0; two < kOperatorsTwo; ++two)
            CHECK(one == kRnd || kinds[one][two] > 20, "only %d times %d and %d", kinds[one][two], one, two);
}

// ---- Laws -------------------------------------------------------------------------------------------------------

void laws()
{
    for (int b = 0; b < 256; ++b)
        CHECK(delayTicks(b) == static_cast<uint32_t>(Model::scale(b)) && (b == 0 || delayTicks(b) > delayTicks(b - 1)), "%02x: %u", static_cast<unsigned>(b),
              delayTicks(b));
    for (int b = 0; b < 128; ++b)
        CHECK(rateTicks(b) == static_cast<uint32_t>(Model::rate(b)) && (b == 0 || rateTicks(b) > rateTicks(b - 1)), "%02x: %u", static_cast<unsigned>(b),
              rateTicks(b));
    // Every power of two and every one and a half of one is there, so delays can sit on the beat.
    for (uint32_t t = 64; t < 65536; t *= 2)
    {
        int found = 0;
        for (int b = 0; b < 256; ++b)
            found += delayTicks(b) == t || delayTicks(b) == t + t / 2;
        CHECK(found == 2, "%u", t);
    }
    for (int i = 0; i <= 100; ++i)
    {
        const double k = i / 100.0;
        CHECK(std::fabs(clockKnob(clockHertz(k)) - k) < 1.0e-9, "clock %.2f", k);
        CHECK(std::fabs(levelKnob(levelDecibels(2 * k - 1)) - (2 * k - 1)) < 1.0e-9, "level %.2f", k);
    }
    CHECK(std::fabs(clockHertz(1.0) - 352800.0) < 0.01 && clockHertz(0.0) == 0.0 && std::fabs(clockHertz(0.5) - 44100.0) < 0.01, "clock ends");
    CHECK(syncedBeats(kSyncStraight, 3) == 4.0 && syncedBeats(kSyncDotted, 3) == 6.0 && std::fabs(syncedBeats(kSyncTriplet, 3) - 8.0 / 3.0) < 1e-12,
          "lengths");
}

// ---- Delays ------------------------------------------------------------------------------------------------------

void delays()
{
    const Stereo in = noise(9000, 0.4f);
    Engine e;
    e.init(44100.0);
    e.controls = plain();
    e.reset();
    const Stereo straight = run(e, in);
    for (const int high : {0x05, 0x40, 0x9c, 0xb8})
    {
        const int low = high - 3;
        e.controls = plain();
        e.controls.two = kSub;
        e.controls.high2 = high;
        e.controls.low2 = low;
        e.reset();
        const Stereo late = run(e, in);
        size_t wrong = 0;
        for (size_t i = 0; i < in.l.size(); ++i)
        {
            const size_t dl = delayTicks(high), dr = delayTicks(low);
            const float l = i >= dl ? straight.l[i - dl] : 0.0f, r = i >= dr ? straight.r[i - dr] : 0.0f;
            wrong += std::fabs(late.l[i] - l) > 1.0e-6f || std::fabs(late.r[i] - r) > 1.0e-6f;
        }
        CHECK(wrong == 0, "SUB %02x%02x: %zu frames differ", static_cast<unsigned>(high), static_cast<unsigned>(low), wrong);
    }

    // Backwards: the sound of one round comes out turned round in the next. SUB 0000 with REVERSE is one whole round late.
    e.controls = plain(352800.0);
    e.controls.reverse = true;
    e.reset();
    Stereo pulse(12000);
    pulse.l[100] = pulse.r[100] = 0.8f;
    const Stereo whole = run(e, pulse);
    const size_t at = static_cast<size_t>(std::max_element(whole.l.begin(), whole.l.end()) - whole.l.begin());
    CHECK(at >= 100 + 8192 && at <= 100 + 8192 + 8, "a pulse at 100 came out at %zu", at);
}

// ---- RND ---------------------------------------------------------------------------------------------------------

void randomness()
{
    Engine e;
    e.init(44100.0);
    const float zero[1] = {};
    float out[2];
    auto walk = [&](int frames) {
        std::vector<std::pair<int32_t, int32_t>> v;
        for (int i = 0; i < frames; ++i)
        {
            e.process(zero, zero, out, out + 1, 1);
            const auto at = static_cast<int32_t>(e.view().write.load() * 16);
            v.push_back({(at - static_cast<int32_t>(e.view().readLeft.load())) & 0xfffff, (at - static_cast<int32_t>(e.view().readRight.load())) & 0xfffff});
        }
        return v;
    };
    e.controls = plain();
    e.controls.one = kRnd;
    e.controls.high1 = 0x80 | 0x7f; // a new place every 32 ticks
    e.controls.low1 = 0xb0;         // up to 2048 back
    e.reset();
    const auto wide = walk(20000);
    int32_t most = 0, least = 1 << 20, step = 0;
    size_t same = 0;
    for (size_t i = 0; i < wide.size(); ++i)
    {
        most = std::max({most, wide[i].first, wide[i].second});
        least = std::min({least, wide[i].first, wide[i].second});
        same += wide[i].first == wide[i].second;
        if (i > 0)
            step = std::max(step, std::abs(wide[i].first - wide[i - 1].first));
    }
    CHECK(least >= 0 && least < 100 * 16 && most <= 2048 * 16 && most > 1950 * 16, "%d .. %d", least, most);
    CHECK(step <= 2048 * 16 / 32 + 16, "a jump of %d", step);
    CHECK(same < 100, "left and right are the same %zu times", same);
    e.restart(false);
    const auto again = walk(500);
    CHECK(std::equal(again.begin(), again.end(), wide.begin()), "not the same after RESET");
    e.controls.high1 = 0x7f;
    e.reset();
    size_t differ = 0;
    for (const auto& p : walk(2000))
        differ += p.first != p.second;
    CHECK(differ == 0, "one voice, two places");
    // No rate: one place for each round
    e.controls = plain(352800.0);
    e.controls.one = kRnd;
    e.controls.low1 = 0xff;
    e.reset();
    const auto steady = walk(8192 * 5);
    size_t changes = 0;
    for (size_t i = 1; i < steady.size(); ++i)
        changes += steady[i].first != steady[i - 1].first;
    CHECK(changes == 5, "%zu places in five rounds", changes);
}

// ---- Blocks, processors -----------------------------------------------------------------------------------------

void blocks()
{
    const Stereo in = noise(6000, 0.7f);
    int followed = 0;
    for (int round = 0; round < 240; ++round)
    {
        const Controls c = anything(kCores);
        const char* const formula = kFormulas[upTo(6)];
        const bool playing = upTo(3) != 0;
        const double perFrame = (60.0 + upTo(140)) / 60.0 / 44100.0, from = upTo(64) + unit();
        Stereo whole(in.l.size()), split(in.l.size());
        for (int pass = 0; pass < 2; ++pass)
        {
            Engine e;
            e.init(44100.0);
            e.controls = c;
            e.formula(formula);
            e.reset();
            Stereo& out = pass ? split : whole;
            int at = 0;
            const int n = static_cast<int>(in.l.size());
            while (at < n)
            {
                const int m = std::min(n - at, pass ? 1 + upTo(64) : 64);
                e.song(from + at * perFrame, perFrame, playing);
                e.process(in.l.data() + at, in.r.data() + at, out.l.data() + at, out.r.data() + at, m);
                at += m;
            }
            followed += e.view().following.load();
        }
        CHECK(whole.l == split.l && whole.r == split.r, "round %d: core %d, operators %d %d, sync %d", round, c.core, c.one, c.two, c.sync);
        // An all-pass keeps the strength of noise but not its peaks: 0.7 of it comes out at up to 1.8 without any effect, and
        // clipped after 54 dB of gain at up to 2.5.
        const float most = 2.0f + 0.7f * c.mix;
        for (size_t i = 0; i < in.l.size(); ++i)
            if (! (std::fabs(whole.l[i]) < most && std::fabs(whole.r[i]) < most))
            {
                CHECK(false, "round %d: %f, %f at %zu, mix %f", round, static_cast<double>(whole.l[i]), static_cast<double>(whole.r[i]), i, static_cast<double>(c.mix));
                break;
            }
    }
    CHECK(followed > 20, "only %d followed the song", followed);
}

void processors()
{
    const Stereo in = noise(5000, 0.5f);
    for (int round = 0; round < 160; ++round)
    {
        Controls c = anything(kCores);
        const char* const formula = kFormulas[upTo(6)];
        c.feedback = 0.0f; // a last bit that falls the other way must not come round
        c.output = std::min(c.output, 0.0f);
        c.input = std::min(c.input, 0.2f);
        Engine e;
        e.init(44100.0);
        e.controls = c;
        e.formula(formula);
        e.reset();
        const Stereo a = run(e, in);
        Stereo b(in.l.size());
        plainRender(&c, formula, in.l.data(), in.r.data(), b.l.data(), b.r.data(), static_cast<int>(in.l.size()));
        float most = 0.0f;
        for (size_t i = 0; i < in.l.size(); ++i)
            most = std::max({most, std::fabs(a.l[i] - b.l[i]), std::fabs(a.r[i] - b.r[i])});
        CHECK(most < 0.004f, "round %d: core %d, operators %d %d differ by %f", round, c.core, c.one, c.two, static_cast<double>(most));
    }
}

// ---- Sound ------------------------------------------------------------------------------------------------------

float peak(const Stereo& s, size_t from = 0)
{
    float p = 0.0f;
    for (size_t i = from; i < s.l.size(); ++i)
        p = std::max({p, std::fabs(s.l[i]), std::fabs(s.r[i])});
    return p;
}

void stability()
{
    // Feedback above 100 % grows, and the clippers hold it.
    for (int round = 0; round < 160; ++round)
    {
        Engine e;
        e.init(44100.0);
        e.controls = anything(kCores);
        e.formula(kFormulas[upTo(6)]);
        e.controls.feedback = 1.1f;
        e.controls.output = 0.0f;
        e.controls.mix = 1.0f;
        e.reset();
        run(e, noise(8000, 1.0f));
        const Stereo after = run(e, Stereo(30000));
        CHECK(peak(after) < 2.0f, "round %d, core %d: %f", round, e.controls.core, static_cast<double>(peak(after)));
    }
    // Things that are no sound at all
    for (const float v : {1.0e6f, -1.0e6f, 1.0f})
    {
        Engine e;
        e.init(44100.0);
        e.controls = plain();
        e.controls.feedback = 1.0f;
        e.controls.limiter = v < 0.0f;
        e.reset();
        Stereo in(4000);
        std::fill(in.l.begin(), in.l.end(), v);
        const float p = peak(run(e, in));
        CHECK(p < 1.6f, "%f gives %f", static_cast<double>(v), static_cast<double>(p));
    }
}

void limiter()
{
    Engine e;
    e.init(44100.0);
    e.controls = plain();
    e.controls.limiter = true;
    for (const double level : {0.1, 0.4, 0.9, 3.0})
    {
        e.reset();
        const Stereo out = run(e, sine(20000, 440.0, level));
        const float p = peak(out, 10000), most = 0.5f - 4.0f / 27.0f * 0.125f; // the two curves take a little
        CHECK(p < most + 0.02f && (level < 0.45 || p > 0.42f), "%f gives %f", level, static_cast<double>(p));
    }
}

void mixing()
{
    // Half of each: never less than the quieter one, so the two are in step at every clock rate.
    Engine e;
    e.init(44100.0);
    for (const double clock : {352800.0, 100000.0, 44100.0, 30000.0})
        for (const double hertz : {200.0, 2000.0, 7000.0, 12000.0})
        {
            float got[3];
            for (int i = 0; i < 3; ++i)
            {
                e.controls = plain(clock);
                e.controls.mix = static_cast<float>(i) * 0.5f;
                e.reset();
                const Stereo out = run(e, sine(22050, hertz, 0.25));
                double s = 0.0, c = 0.0;
                for (size_t k = 11025; k < 22050; ++k)
                {
                    s += out.l[k] * std::sin(2.0 * kPi * hertz * static_cast<double>(k) / 44100.0);
                    c += out.l[k] * std::cos(2.0 * kPi * hertz * static_cast<double>(k) / 44100.0);
                }
                got[i] = static_cast<float>(std::sqrt(s * s + c * c) * 2.0 / 11025.0);
            }
            CHECK(std::fabs(got[1] - 0.5f * (got[0] + got[2])) < 0.004f, "%.0f Hz at %.0f: dry %.3f, half %.3f, wet %.3f", hertz, clock,
                  static_cast<double>(got[0]), static_cast<double>(got[1]), static_cast<double>(got[2]));
        }
}

// ---- The memory --------------------------------------------------------------------------------------------------

void memory()
{
    Engine e;
    e.init(44100.0);
    e.controls = plain(352800.0); // a round is 8,192 frames
    e.reset();
    CHECK(e.resting() == false, "not yet");
    run(e, Stereo(400));
    CHECK(e.resting(), "silence does not rest");
    run(e, noise(9000, 0.5f));
    CHECK(! e.resting(), "rests with sound");
    std::vector<uint32_t> copy(kFrames);
    CHECK(! e.memory()->read(copy.data()), "a copy while it writes");
    e.controls.protect = true;
    e.update();
    const Stereo a = run(e, Stereo(8192)), b = run(e, noise(8192, 0.9f)), c = run(e, Stereo(8192));
    CHECK(e.memory()->read(copy.data()), "no copy of a protected memory");
    const uint32_t still = e.memory()->edition.load();
    run(e, noise(4096, 0.9f));
    CHECK(e.memory()->edition.load() == still, "a protected memory counts as changed");
    CHECK(peak(a) > 0.3f, "nothing in the memory");
    // Only what the filters remember of the sound before differs.
    CHECK(std::equal(b.l.begin() + 200, b.l.end(), c.l.begin() + 200, [](float x, float y) { return std::fabs(x - y) < 1.0e-4f; }), "the loop changes");
    CHECK(! e.resting() && e.tail() == INT32_MAX, "a loop that ends");
    int bins = 0;
    for (auto& v : e.view().bins)
        bins += v.load() > 40;
    CHECK(bins == kBins, "%d loud stretches", bins);

    // Another engine with that memory plays the same.
    Engine f;
    f.init(44100.0);
    f.controls = e.controls;
    f.reset();
    auto m = std::make_unique<Memory>();
    std::copy(copy.begin(), copy.end(), m->frames);
    m->measure();
    std::vector<uint32_t> second(kFrames);
    CHECK(m->read(second.data()) && second == copy, "what waits is not what is saved");
    delete f.exchange(m.release());
    f.update();
    CHECK(f.memory()->edition.load() == 0, "a protected memory changes as it arrives");
    e.restart(true); // protected: only back to the start
    run(e, Stereo(8192 * 3));
    run(f, Stereo(8192 * 3));
    const Stereo x = run(e, Stereo(8192)), y = run(f, Stereo(8192));
    CHECK(std::equal(x.l.begin() + 200, x.l.end(), y.l.begin() + 200, [](float p, float q) { return std::fabs(p - q) < 1.0e-4f; }), "not the same loop");
    CHECK(f.memory()->read(second.data()) && second == copy && f.memory()->edition.load() == 0, "changed by playing");

    // RESET empties it at once, whatever is read first, and a copy taken then is empty.
    f.controls.protect = false;
    f.update();
    f.restart(true);
    f.controls.protect = true;
    f.controls.two = kSub;
    f.controls.high2 = f.controls.low2 = 0xc3;
    f.update();
    CHECK(f.memory()->read(second.data()) && f.memory()->edition.load() > 1, "an emptied memory counts as the same");
    CHECK(std::all_of(second.begin(), second.end(), [](uint32_t v) { return v == 0; }), "RESET leaves sound for the copy");
    const Stereo gone = run(f, Stereo(20000)); // but for what the filter against direct current remembers
    CHECK(peak(gone, 200) < 0.02f && peak(gone, 15000) < 1.0e-5f, "RESET leaves %f, then %f", static_cast<double>(peak(gone, 200)),
          static_cast<double>(peak(gone, 15000)));
    CHECK(f.resting(), "an empty protected memory does not rest");
    CHECK(f.memory()->read(copy.data()) && copy == second, "clearing what is empty counts as a change");

    // One that arrives without protection changes from the first frame on, and says so.
    auto open = std::make_unique<Memory>();
    open->measure();
    f.controls.protect = false;
    delete f.exchange(open.release());
    f.update();
    CHECK(f.memory()->edition.load() == 1 && ! f.memory()->read(second.data()), "written to in secret");

    // Feedback fades to nothing, and then it rests.
    Engine g;
    g.init(44100.0);
    g.controls = plain();
    g.controls.two = kSub;
    g.controls.high2 = g.controls.low2 = 0x90;
    g.controls.feedback = 0.7f;
    g.reset();
    run(g, noise(3000, 0.8f));
    run(g, Stereo(200000));
    CHECK(g.resting(), "a tail that never ends");
    // Also a click, all treble, with a clock in step with the sample rate.
    for (const double clock : {44100.0, 88200.0, 352800.0})
        for (const float feedback : {0.8f, 0.97f})
            for (const float input : {0.0f, 0.1f})
            {
                g.controls = plain(clock);
                g.controls.two = kSub;
                g.controls.high2 = g.controls.low2 = 0x80;
                g.controls.feedback = feedback;
                g.controls.input = g.controls.output = input;
                g.reset();
                Stereo click(300);
                click.r[299] = 1.0f;
                run(g, click);
                run(g, Stereo(44100 * 25));
                CHECK(g.resting(), "a click at %.0f Hz with %.2f goes on for ever", clock, static_cast<double>(feedback));
            }
    // The host learns how long that takes at most: a round for each time that the feedback goes in, down to -70 dB.
    for (const float feedback : {0.0f, 0.0002f, 0.3f, 0.7f, 0.95f, 0.99f, 0.998f})
    {
        g.controls = plain();
        g.controls.feedback = feedback;
        g.reset();
        run(g, Stereo(64));
        const double rounds = feedback > 0.0003f ? std::log(0.0003) / std::log(static_cast<double>(feedback)) : 0.0;
        const double told = (g.tail() - 4096.0) / 65536.0;
        CHECK(told >= rounds + 0.99 && told <= rounds + 2.01, "%.4f: %.1f rounds for %.1f", static_cast<double>(feedback), told, rounds);
    }
}

// What a host should not send: it may spoil the sound, but only while it lasts.
template <int kThird> void nonsense()
{
    constexpr float kWorst[] = {NAN, -NAN, INFINITY, -INFINITY, 3.0e38f, -1.0e20f, 1.1e6f, -1.0e6f, 3.0e4f};
    for (int place = 0; place < kPlaces; ++place)
        for (const int at : {0, 3, 15, 16})
        {
            // Beside one that hears nothing there: seconds later they have to play the same.
            Stereo out[2];
            for (int round = -1; round < 3; ++round)
            {
                const int twin = round < 0;
                const float bad = twin ? 0.0f : kWorst[kThird * 3 + round];
                Engine e;
                e.init(44100.0);
                e.controls = plain();
                e.controls.two = kSub;
                e.controls.high2 = e.controls.low2 = 0x80;
                e.controls.feedback = 0.8f;
                e.controls.input = e.controls.output = at == 3 ? 1.0f : 0.1f;
                e.controls.limiter = at == 15;
                e.controls.place = place;
                e.controls.filter = -0.3f;
                e.controls.mix = 0.6f;
                e.reset();
                Stereo in = sine(1024, 440.0, 0.2);
                (at & 1 ? in.l : in.r)[static_cast<size_t>(300 + at)] = bad;
                run(e, in);
                run(e, Stereo(44100 * 4));
                out[twin] = run(e, sine(4096, 440.0, 0.2));
                if (twin)
                    continue;
                float off = 0.0f;
                for (size_t i = 0; i < out[0].l.size(); ++i)
                    for (const float d : {out[0].l[i] - out[1].l[i], out[0].r[i] - out[1].r[i]})
                        off = std::isfinite(d) ? std::max(off, std::fabs(d)) : INFINITY;
                CHECK(off < 1.0e-3f && peak(out[0], 1024) > 0.02f, "%g in place %d at %d: %f off", static_cast<double>(bad), place, at, static_cast<double>(off));
            }
        }
    // The numbers beside a bad one stay as they are.
    float row[9] = {0.1f, 0.2f, 0.3f, -0.4f, 0.5f, 0.6f, 0.7f, 0.8f, -0.9f};
    for (int n = 0; n <= 9; ++n)
        CHECK(sensible(row, n), "%d ordinary numbers", n);
    for (int i = 0; i < 9; ++i)
        for (const float bad : {NAN, -INFINITY, 1048576.0f})
        {
            const float was = std::exchange(row[i], bad);
            CHECK(! sensible(row, 9) && sensible(row, i), "%d", i);
            row[i] = was;
        }
}

// Switched off, the filter forgets what it held.
void placing()
{
    for (const int from : {kPlaceIn, kPlaceFeedback, kPlaceOut})
        for (const int to : {kPlaceIn, kPlaceFeedback, kPlaceOut})
        {
            Engine e;
            e.init(44100.0);
            e.controls = plain();
            e.controls.filter = -0.995f; // about 41 Hz
            e.controls.place = from;
            e.controls.feedback = 0.5f;
            e.reset();
            run(e, sine(44100, 20.0, 0.9));
            e.controls.place = kPlaceOff;
            e.update();
            e.controls.feedback = 0.0f;
            run(e, Stereo(44100 * 5));
            e.controls.place = to;
            e.update();
            const float left = peak(run(e, Stereo(4096)));
            CHECK(left < 1.0e-4f, "from %d to %d: %f", from, to, static_cast<double>(left));
        }
}

// ---- The formula ------------------------------------------------------------------------------------------------

struct Written // a formula and what it comes to, worked out while it is written
{
    std::string text;
    uint32_t value;
    int rank; // how tightly its outermost operator binds
};
Written write(int deep, uint32_t t, uint32_t n, uint32_t a, uint32_t b)
{
    const int kind = deep <= 0 ? upTo(6) : upTo(20);
    if (kind < 6)
    {
        const uint32_t some = upTo(2) ? static_cast<uint32_t>(upTo(300)) : rng();
        char hex[16];
        std::snprintf(hex, sizeof hex, upTo(2) ? "0x%x" : "0X%X", static_cast<unsigned>(some));
        switch (kind)
        {
        case 0: return {"t", t, 9};
        case 1: return {"n", n, 9};
        case 2: return {"a", a, 9};
        case 3: return {"b", b, 9};
        case 4: return {std::to_string(some), some, 9};
        default: return {hex, some, 9};
        }
    }
    const auto hold = [](const Written& w, int rank) { return w.rank >= rank ? w.text : "(" + w.text + ")"; };
    if (kind < 8)
    {
        const Written x = write(deep - 1, t, n, a, b);
        return kind == 6 ? Written{"-" + hold(x, 8), 0u - x.value, 8} : Written{"~ " + hold(x, 8), ~x.value, 8};
    }
    static const struct
    {
        const char* text;
        int rank;
    } ops[12] = {{"+", 6}, {"-", 6}, {"*", 7}, {"/", 7}, {"%", 7}, {"&", 3}, {"|", 1}, {"^", 2}, {"<<", 5}, {">>", 5}, {"<", 4}, {">", 4}};
    const auto& op = ops[kind - 8];
    const Written l = write(deep - 1, t, n, a, b), r = write(deep - 1, t, n, a, b);
    const uint32_t x = l.value, y = r.value;
    uint32_t v = 0;
    switch (kind - 8)
    {
    case 0: v = x + y; break;
    case 1: v = x - y; break;
    case 2: v = x * y; break;
    case 3: v = y ? x / y : 0; break;
    case 4: v = y ? x % y : 0; break;
    case 5: v = x & y; break;
    case 6: v = x | y; break;
    case 7: v = x ^ y; break;
    case 8: v = x << (y & 31); break;
    case 9: v = x >> (y & 31); break;
    case 10: v = static_cast<int32_t>(x) < static_cast<int32_t>(y); break;
    default: v = static_cast<int32_t>(x) > static_cast<int32_t>(y); break;
    }
    return {hold(l, op.rank) + (upTo(2) ? " " : "") + op.text + (upTo(2) ? " " : "") + hold(r, op.rank + 1), v, op.rank};
}

void formulas()
{
    Formula f;
    uint32_t out[Formula::kLanes];
    int right = 0, refused = 0;
    for (int round = 0; round < 60000; ++round)
    {
        const uint32_t t = rng() % 65536, n = upTo(3) ? static_cast<uint32_t>(upTo(40)) : rng(), a = rng() % 65536, b = rng() % 65536;
        const Written w = write(upTo(5), t, n, a, b);
        const char* const wrong = f.compile(w.text.c_str());
        if (wrong)
        {
            ++refused;
            CHECK(f.empty() && ! std::strcmp(wrong, "too long"), "%s: %s", w.text.c_str(), wrong);
            continue;
        }
        f.run(t & ~15u, n, a, b, out);
        ++right;
        CHECK(out[t & 15] == w.value, "%s is %u, not %u", w.text.c_str(), out[t & 15], w.value);
        if (failures > 10)
            return;
    }
    CHECK(right > 40000 && refused < right, "%d right, %d refused", right, refused);
    const struct
    {
        const char *text, *wrong;
    } bad[] = {{"t+", "it ends too early"}, {"(t", "a ) is missing"}, {"t)", "a ( is missing"}, {"t t", "not a formula"}, {"x", "not a formula"},
               {"0x", "0x and no digits"}, {"t+*2", "not a formula"}, {"()", "not a formula"}, {"t/t/t/t/t/t/t", "too long"},
               {"((((((((((((((((((((((((((t))))))))))))))))))))))))))", "too long"}, {"t=1", "not a formula"}, {"t<", "it ends too early"}};
    for (const auto& c : bad)
    {
        const char* const wrong = f.compile(c.text);
        CHECK(wrong && ! std::strcmp(wrong, c.wrong) && f.empty(), "%s: %s", c.text, wrong ? wrong : "nothing");
    }
    for (const char* empty : {"", "   "})
        CHECK(f.compile(empty) == nullptr && f.empty(), "nothing is something");
    f.run(32, 0, 0, 0, out);
    CHECK(out[5] == 37, "an empty formula is the place");
}

// ---- The other cores --------------------------------------------------------------------------------------------

// What a core plays from this memory in one cycle, to the bit, as a bounce records it.
std::unique_ptr<Memory> played(Engine& e, const Controls& c, const std::vector<uint32_t>& sound, double hertz = 88200.0, const char* formula = "")
{
    e.controls = c;
    e.controls.protect = true;
    e.controls.freq = static_cast<float>(clockKnob(hertz));
    e.controls.sync = kSyncOff;
    e.formula(formula);
    e.reset();
    auto m = std::make_unique<Memory>();
    std::copy(sound.begin(), sound.end(), m->frames);
    m->measure();
    delete e.exchange(m.release());
    e.update();
    auto into = std::make_unique<Memory>();
    std::fill(into->frames, into->frames + kFrames + 1, 0x7fff7fffu);
    std::fill(into->loud, into->loud + kBins, uint16_t(9999));
    e.bounce(into.release());
    CHECK(! e.bounced() && e.view().bounced.load() == kFrames, "done before it began");
    const auto frames = static_cast<int>(65536.0 / hertz * 44100.0);
    run(e, Stereo(static_cast<size_t>(frames - 64)));
    CHECK(! e.bounced(), "a bounce shorter than a cycle");
    run(e, Stereo(128));
    CHECK(e.bounced(), "a bounce longer than a cycle");
    std::unique_ptr<Memory> back(e.bouncedInto());
    CHECK(! e.bounced() && ! e.bouncedInto(), "one bounce, twice");
    // What it knows about itself is right.
    auto again = std::make_unique<Memory>();
    std::copy(back->frames, back->frames + kFrames, again->frames);
    again->measure();
    CHECK(! std::memcmp(again->loud, back->loud, sizeof back->loud) && back->frames[kFrames] == back->frames[0], "a memory that is wrong about itself");
    return back;
}
int side(uint32_t frame, int s) { return static_cast<int16_t>(s ? frame >> 16 : frame & 0xffff); }
uint32_t frame(int l, int r) { return (static_cast<uint32_t>(l) & 0xffff) | static_cast<uint32_t>(r) << 16; }
std::vector<uint32_t> loudNoise(int most = 2047)
{
    std::vector<uint32_t> m(kFrames);
    for (uint32_t& f : m)
        f = frame(upTo(2 * most + 1) - most, upTo(2 * most + 1) - most);
    return m;
}

void cores()
{
    Engine e;
    e.init(44100.0);
    const std::vector<uint32_t> sound = loudNoise(), empty(kFrames);

    // Without instructions every one of them plays the memory as it is, and nothing from nothing whatever they say.
    for (int core = 0; core < kCores; ++core)
    {
        Controls c = plain();
        c.core = core;
        c.high1 = c.low1 = c.high2 = c.low2 = 0x93;
        for (const bool back : {false, true})
        {
            c.reverse = back;
            const auto m = played(e, c, sound);
            int off = 0;
            for (int i = 0; i < kFrames; ++i)
                for (int s = 0; s < 2; ++s)
                    off = std::max(off, std::abs(side(m->frames[i], s) - side(sound[static_cast<size_t>(i)], s)));
            CHECK(off <= (core == kPit ? 1 : 0), "core %d without instructions is %d off", core, off);
        }
        for (int k = 0; k < 12; ++k)
        {
            c = anything();
            c.core = core;
            const auto m = played(e, c, empty, 352800.0, "a");
            CHECK(std::all_of(m->frames, m->frames + kFrames, [](uint32_t f) { return f == 0; }), "core %d, %d %d makes something of nothing", core, c.one, c.two);
            run(e, Stereo(600));
            CHECK(e.resting(), "core %d, %d %d does not rest", core, c.one, c.two);
        }
    }

}

void bits()
{
    Engine e;
    e.init(44100.0);
    const std::vector<uint32_t> sound = loudNoise();
    // BIT, from its description.
    for (int round = 0; round < 100; ++round)
    {
        Controls c = plain();
        c.core = kBit;
        c.one = round % 5;
        c.two = round / 5 % 5;
        c.high1 = upTo(256), c.low1 = upTo(256), c.high2 = upTo(256), c.low2 = upTo(256);
        c.reverse = upTo(2);
        const auto m = played(e, c, sound);
        const int first = (c.high1 & 15) << 8 | c.low1, second = (c.high2 & 15) << 8 | c.low2;
        int wrong = 0, moved = 0;
        for (int at = 0; at < kFrames; ++at)
            for (int s = 0; s < 2; ++s)
            {
                const int late = s ? (c.two ? c.high2 >> 4 : 0) : (c.one ? c.high1 >> 4 : 0);
                const int from = (at + (c.reverse ? late : -late) * 4096) & 0xffff;
                const int x = side(sound[static_cast<size_t>(from)], s), y = side(m->frames[at], s);
                if (x == 0)
                {
                    wrong += y != 0;
                    continue;
                }
                const auto wrap = [](int v) { return ((v + 2048) % 4096 + 4096) % 4096 - 2048; };
                int sign = x < 0, size = std::min(std::abs(x), 2047);
                const auto split = [&](int v) { sign = v < 0; size = std::min(std::abs(v), 2047); };
                if (c.one == 1)
                    size &= ~first, sign &= ~(first >> 11);
                else if (c.one == 2)
                    split(wrap(static_cast<int>(std::floor(x * first / 256.0))));
                else if (c.one == 3)
                {
                    int bits = first;
                    for (int k = 0; k < at / 4096 % 12; ++k)
                        bits = (bits << 1 | bits >> 11) & 0xfff;
                    size &= ~bits, sign &= ~(bits >> 11);
                }
                else if (c.one == 4)
                {
                    // Any flips, but only of the marked bits: after the second instruction only an unmarked bit can tell.
                    if (c.two == 0)
                    {
                        const int now = std::abs(y) | (y < 0 ? 2048 : 0), was = size | sign << 11;
                        wrong += (std::abs(y) != 0 && ((now ^ was) & ~first) != 0);
                        moved += now != was;
                    }
                    continue;
                }
                if (c.two == 1)
                    size |= second & 2047, sign |= second >> 11;
                else if (c.two == 2)
                    size ^= second & 2047, sign ^= second >> 11;
                else if (c.two == 3)
                {
                    if (second >> (11 - at / 8192) & 1)
                        size = second % 16 >= 11 ? size : size - size % (1 << (11 - second % 16));
                }
                else if (c.two == 4)
                    split(wrap((sign ? -size : size) - second));
                wrong += y != (sign ? -size : size);
            }
        CHECK(wrong == 0, "%d %03x, %d %03x: %d wrong", c.one, static_cast<unsigned>(first), c.two, static_cast<unsigned>(second), wrong);
        CHECK(c.one != 4 || c.two != 0 || first == 0 || moved > 1000, "RND flips %d", moved);
    }
    // At random is another choice in every cycle, and the same ones again from the start of the song.
    Controls c = plain(352800.0);
    c.core = kBit;
    c.one = 4;
    c.high1 = 0x07, c.low1 = 0xff;
    c.protect = true;
    Stereo all[2];
    for (Stereo& out : all)
    {
        e.controls = c;
        e.reset();
        auto m = std::make_unique<Memory>();
        std::copy(sound.begin(), sound.end(), m->frames);
        m->measure();
        delete e.exchange(m.release());
        e.update();
        out = run(e, Stereo(8192 * 4));
    }
    int apart[2] = {};
    for (size_t i = 0; i < 8192 * 4; ++i)
        apart[0] += all[0].l[i] != all[1].l[i];
    for (size_t i = 8192; i < 8192 * 3; ++i)
        apart[1] += std::fabs(all[0].l[i] - all[0].l[i + 8192]) > 0.01f;
    CHECK(apart[0] == 0 && apart[1] > 12000, "RND: %d frames differ the second time, %d of 16384 in the next cycle", apart[0], apart[1]);
}

void steps()
{
    Engine e;
    e.init(44100.0);
    const std::vector<uint32_t> sound = loudNoise();
    // SEQ
    for (int round = 0; round < 60; ++round)
    {
        Controls c = plain();
        c.core = kSeq;
        c.one = 1;
        c.two = 1;
        c.high1 = upTo(256), c.low1 = upTo(256), c.high2 = upTo(256), c.low2 = upTo(256);
        const auto m = played(e, c, sound);
        int wrong = 0;
        const int digits[8] = {c.high1 >> 4, c.high1 & 15, c.low1 >> 4, c.low1 & 15, c.high2 >> 4, c.high2 & 15, c.low2 >> 4, c.low2 & 15};
        for (int at = 0; at < kFrames; ++at)
        {
            const int step = at / 8192, in = at % 8192, d = digits[step];
            int from = in;
            if (d == 1)
            {
                wrong += m->frames[at] != 0;
                continue;
            }
            if (d == 2)
                from = 8191 - in;
            if (d == 3)
            {
                if (in % 2)
                    continue; // between two
                from = in / 2;
            }
            if (d == 4)
                from = in * 2 % 8192;
            if (d >= 5 && d <= 7)
                from = in % (8192 >> (d - 4));
            wrong += m->frames[at] != sound[static_cast<size_t>((d >= 8 ? d - 8 : step) * 8192 + from)];
        }
        CHECK(wrong == 0, "steps %02x%02x %02x%02x: %d wrong", static_cast<unsigned>(c.high1), static_cast<unsigned>(c.low1), static_cast<unsigned>(c.high2), static_cast<unsigned>(c.low2), wrong);
    }
    // In which cycles: a protected memory, listened to for eight of them.
    for (int op = 0; op < 5; ++op)
    {
        Controls c = plain(352800.0);
        c.core = kSeq;
        c.one = c.two = op;
        c.high1 = c.low1 = c.high2 = c.low2 = 0x11;
        c.protect = true;
        e.controls = c;
        e.reset();
        auto m = std::make_unique<Memory>();
        std::copy(sound.begin(), sound.end(), m->frames);
        m->measure();
        delete e.exchange(m.release());
        e.update();
        const Stereo out = run(e, Stereo(8192 * 32));
        int silent = 0;
        bool ok = true;
        for (size_t eighth = 0; eighth < 256; ++eighth)
        {
            float loud = 0.0f;
            for (size_t i = eighth * 1024 + 400; i < eighth * 1024 + 1000; ++i)
                loud = std::max(loud, std::fabs(out.l[i]));
            const size_t cycle = eighth / 8;
            const bool quiet = loud < 0.1f;
            silent += quiet;
            ok = ok && (op == 4 || quiet == (op == 1 || (op == 2 && cycle % 2 == 1) || (op == 3 && cycle % 4 == 3)));
        }
        CHECK(ok && (op != 4 || (silent > 90 && silent < 166)), "operator %d is silent in %d of 256 eighths", op, silent);
    }

}

void taps()
{
    Engine e;
    e.init(44100.0);
    const std::vector<uint32_t> sound = loudNoise();
    // TAP
    for (int round = 0; round < 60; ++round)
    {
        Controls c = plain();
        c.core = kTap;
        c.one = round % 5;
        c.two = round / 5 % 5;
        c.high1 = upTo(256), c.low1 = upTo(256), c.high2 = upTo(256), c.low2 = upTo(256);
        c.reverse = upTo(2);
        const auto m = played(e, c, sound);
        static const int room[16] = {131, 317, 547, 839, 1171, 1531, 1933, 2371, 2833, 3343, 3877, 4451, 5051, 5683, 6353, 7043};
        const int ops[2] = {c.one, c.two}, words[2] = {c.high1 << 8 | c.low1, c.high2 << 8 | c.low2};
        int wrong = 0;
        for (int at = 0; at < kFrames; ++at)
            for (int s = 0; s < 2; ++s)
            {
                int sum = 0, n = 0;
                for (int k = 0; k < 16; ++k)
                    if (ops[s] && words[s] >> (15 - k) & 1)
                    {
                        const int late = ops[s] == 4 ? room[k] + s * 23 * (k + 1) : k * (8192 >> ops[s]);
                        const int x = side(sound[static_cast<size_t>((c.reverse ? at + late : at - late) & 0xffff)], s);
                        sum += ops[s] == 4 && n % 2 ? -x : x;
                        ++n;
                    }
                if (ops[s] == 0)
                    sum = side(sound[static_cast<size_t>(at)], s), n = 1;
                const double want = std::clamp(n ? sum / std::sqrt(n) : 0.0, -2047.0, 2047.0);
                wrong += std::fabs(side(m->frames[at], s) - want) > 0.51;
            }
        CHECK(wrong == 0, "%d %04x, %d %04x: %d wrong", c.one, static_cast<unsigned>(words[0]), c.two, static_cast<unsigned>(words[1]), wrong);
    }

}

void rings()
{
    Engine e;
    e.init(44100.0);
    // RNG: what it does to a steady voltage is the ring itself.
    const std::vector<uint32_t> steady(kFrames, frame(2000, 2000));
    for (int round = 0; round < 60; ++round)
    {
        Controls c = plain();
        c.core = kRng;
        c.one = round % 5;
        c.two = round / 5 % 5;
        c.high1 = upTo(256), c.low1 = upTo(256), c.high2 = upTo(256), c.low2 = upTo(256);
        const auto m = played(e, c, steady);
        const auto rate = [](int high) {
            const double exact = 262144.0 * std::pow(2.0, (high & 127) / 12.0);
            CHECK(std::fabs(ringRate(high) / exact - 1.0) < 1.0e-5, "%d is %u, not %f", high, ringRate(high), exact);
            return static_cast<double>(ringRate(high)) / 4294967296.0;
        };
        const double rate1 = rate(c.high1), rate2 = rate(c.high2);
        const double d1 = c.low1 / 255.0, d2 = c.low2 / 255.0;
        // Beside a jump of the wave a tick may land on the other side of it.
        double worst = 0.0;
        int jumps = 0, held = 0, last = 0;
        for (int at = 1; at < kFrames; ++at)
            for (int s = 0; s < 2; ++s)
            {
                const double turns1 = at * rate1 + (s && c.high1 & 128 ? 0.25 : 0.0), turns2 = at * rate2;
                double p = turns1 + (c.two == 2 ? 2.0 * d2 * std::sin(2.0 * kPi * turns2) : 0.0);
                p -= std::floor(p);
                const double q = std::sin(2.0 * kPi * (turns2 + (s && c.high2 & 128 ? 0.25 : 0.0)));
                const double wave = c.one == 1 ? std::sin(2.0 * kPi * p) : c.one == 2 ? 1.0 - 4.0 * std::min(p, 1.0 - p) : p < 0.5 ? 1.0 : -1.0;
                double want = c.one ? 1.0 - d1 + d1 * wave : 1.0;
                if (c.two == 1)
                    want *= 1.0 - d2 + d2 * q;
                if (c.two == 3)
                    want *= 1.0 - 0.5 * d2 + 0.5 * d2 * q;
                const int is = side(m->frames[at], s);
                if (c.one == 4)
                {
                    if (s == 0 && c.two == 0)
                        held += is != last, last = is;
                    CHECK(std::abs(is) <= 2000, "a random ring of %d", is);
                    continue;
                }
                const double off = std::fabs(is - 2000.0 * want);
                if (off > 12.0 && c.one == 3)
                    ++jumps;
                else
                    worst = std::max(worst, off);
            }
        CHECK(worst < 12.0 && jumps < (c.two == 2 ? 400 : 40), "%d %02x%02x, %d %02x%02x is %.1f off, %d jumps", c.one, static_cast<unsigned>(c.high1), static_cast<unsigned>(c.low1), c.two, static_cast<unsigned>(c.high2),
              static_cast<unsigned>(c.low2), worst, jumps);
        if (c.one == 4 && c.two == 0 && c.low1 > 40)
        {
            const double want = 4.0 * std::pow(2.0, (c.high1 & 127) / 12.0);
            CHECK(held > 0.8 * want - 2 && held < want + 2, "%d values for %.0f", held, want);
        }
    }
    // SUB is a delay behind the writer, whichever way that goes, but in CPU and USR it subtracts from the address.
    const std::vector<uint32_t> sound = loudNoise();
    for (const int core : {kCpu, kRng, kUsr})
        for (const bool back : {false, true})
        {
            Controls c = plain();
            c.core = core;
            c.two = kSub;
            c.high2 = 0x93, c.low2 = 0xc1;
            c.reverse = back;
            const auto m = played(e, c, sound);
            const int late[2] = {static_cast<int>(delayTicks(0x93)), static_cast<int>(delayTicks(0xc1))};
            int wrong = 0;
            for (int at = 0; at < kFrames; ++at)
                for (int s = 0; s < 2; ++s)
                    wrong += side(m->frames[at], s) != side(sound[static_cast<size_t>((back && core == kRng ? at + late[s] : at - late[s]) & 0xffff)], s);
            CHECK(wrong == 0, "SUB of core %d, back %d: %d wrong", core, back, wrong);
        }
}

void pitches()
{
    Engine e;
    e.init(44100.0);
    // PIT: a tone of 2,048 periods to the memory, at other pitches. The wave of the grains is slow beside it.
    std::vector<uint32_t> tone(kFrames);
    for (int i = 0; i < kFrames; ++i)
    {
        const int v = static_cast<int>(std::lround(1500.0 * std::sin(2.0 * kPi * (2048 * i % 65536) / 65536.0)));
        tone[static_cast<size_t>(i)] = frame(v, v);
    }
    const struct
    {
        int one, high1, low1, two, high2, low2;
        double left, right; // the pitches, in semitones
    } tunes[] = {{1, 12, 0, 0, 0, 0, 12, 12},       {1, 0xf4, 0, 0, 0, 0, -12, -12},         {1, 7, 128, 0, 0, 0, 7.5, 7.5}, {2, 5, 0xfb, 0, 0, 0, 5, -5},
                 {1, 12, 0, 1, 0xd0, 0x40, 12, 12}, {2, 24, 0xe8, 4, 0x80, 0xa0, 24, -24}, {1, 0, 0, 2, 0xc0, 0, 0, 0}};
    for (const auto& t : tunes)
        for (const bool back : {false, true})
        {
            Controls c = plain();
            c.core = kPit;
            c.one = t.one, c.high1 = t.high1, c.low1 = t.low1, c.two = t.two, c.high2 = t.high2, c.low2 = t.low2;
            c.reverse = back;
            const auto m = played(e, c, tone);
            for (int s = 0; s < 2; ++s)
            {
                std::vector<float> x(kFrames);
                for (int i = 0; i < kFrames; ++i)
                    x[static_cast<size_t>(i)] = static_cast<float>(side(m->frames[back ? kFrames - 1 - i : i], s)) / 2047.0f;
                // As if one tick were a frame at 44.1 kHz.
                const double hertz = 2048.0 / 65536.0 * 44100.0;
                const int found = measure::strongest(x, 0, x.size(), hertz, 25.0, -140, 140);
                CHECK(std::abs(found * 0.25 - (s ? t.right : t.left)) <= 0.6, "%d %02x%02x, %d %02x%02x on side %d is %.2f semitones", t.one, static_cast<unsigned>(t.high1), static_cast<unsigned>(t.low1), t.two,
                      static_cast<unsigned>(t.high2), static_cast<unsigned>(t.low2), s, found * 0.25);
                float most = 0.0f;
                for (const float v : x)
                    most = std::max(most, std::fabs(v));
                CHECK(most > 0.6f && most < 0.78f, "%f loud", static_cast<double>(most));
            }
        }

}

void formulaCore()
{
    Engine e;
    e.init(44100.0);
    const std::vector<uint32_t> sound = loudNoise();
    // USR
    for (int round = 0; round < 40; ++round)
    {
        Controls c = plain();
        c.core = kUsr;
        c.one = 1 + round % 3;
        c.high1 = upTo(256), c.low1 = upTo(256), c.high2 = upTo(256), c.low2 = upTo(256);
        c.reverse = upTo(2);
        const char* const text = kFormulas[1 + upTo(5)];
        const auto m = played(e, c, sound, 88200.0, text);
        Formula f;
        CHECK(f.compile(text) == nullptr, "%s", text);
        int wrong = 0;
        for (int from = 16; from < kFrames - 16; from += 16) // the places at both ends may be of the next cycle
        {
            uint32_t v[16];
            f.run(static_cast<uint32_t>(from), 0, static_cast<uint32_t>(c.high1 << 8 | c.low1), static_cast<uint32_t>(c.high2 << 8 | c.low2), v);
            for (int i = 0; i < 16; ++i)
            {
                const auto at = static_cast<uint32_t>(from + i);
                const uint32_t is = m->frames[at];
                if (c.one == 1)
                    wrong += is != sound[v[i] & 0xffff];
                else if (c.one == 2)
                    wrong += is != sound[(at - v[i]) & 0xffff];
                else
                    wrong += std::abs(side(is, 0) - static_cast<int>(std::lround(side(sound[at], 0) * static_cast<double>(v[i] & 255) / 255.0))) > 1;
            }
        }
        CHECK(wrong == 0, "%s as %d: %d wrong", text, c.one, wrong);
    }
    // MSK says in which eighths it works, whatever it does there.
    const std::vector<uint32_t> steady(kFrames, frame(1500, -1500));
    for (int one = 1; one < 5; ++one)
    {
        Controls c = plain();
        c.core = kUsr;
        c.one = one;
        c.two = kMsk;
        c.high2 = 0xa5;
        std::vector<uint32_t> rising(kFrames);
        for (int i = 0; i < kFrames; ++i)
            rising[static_cast<size_t>(i)] = frame(i >> 6, i >> 6);
        const auto& sound2 = one < 3 ? rising : steady;
        const auto m = played(e, c, sound2, 88200.0, one == 2 ? "4000" : "0"); // one place, a delay, no level, the lowest sound
        for (int k = 0; k < 8; ++k)
        {
            const size_t at = static_cast<size_t>(k * 8192 + 6000);
            const bool same = m->frames[at] == sound2[at];
            CHECK(same == ! (0xa5 >> (7 - k) & 1), "operator %d in eighth %d is %d", one, k, side(m->frames[at], 0));
        }
    }
}

void bounces()
{
    Engine e;
    e.init(44100.0);
    const std::vector<uint32_t> sound = loudNoise();
    // A bounce sounds like what was recorded, and one that is given up comes back.
    Controls c = plain();
    c.core = kSeq;
    c.one = c.two = 1;
    c.high1 = 0x92, c.low1 = 0x5b, c.high2 = 0x34, c.low2 = 0x67;
    const auto m = played(e, c, sound);
    const std::vector<uint32_t> taken(m->frames, m->frames + kFrames);
    Engine other;
    other.init(44100.0);
    c.core = kCpu;
    c.one = c.two = 0;
    const auto twice = played(other, c, taken);
    CHECK(! std::memcmp(twice->frames, m->frames, sizeof m->frames), "a bounce of a bounce is another one");
    auto up = std::make_unique<Memory>();
    up->ticket = 7;
    other.bounce(up.release());
    run(other, Stereo(100));
    other.bounce(nullptr);
    Memory* const back = other.returned();
    // What changes while it records leaves no hole in it: the direction, and a voice that begins to speak.
    for (int way = 0; way < 4; ++way)
    {
        Engine o;
        o.init(44100.0);
        o.controls = plain();
        o.controls.protect = true;
        if (way > 1)
        {
            o.controls.core = kVox;
            o.controls.high1 = o.controls.low1 = o.controls.high2 = o.controls.low2 = 0x11;
        }
        o.reset();
        auto full = std::make_unique<Memory>();
        std::fill(full->frames, full->frames + kFrames + 1, frame(1500, 1500));
        full->measure();
        delete o.exchange(full.release());
        o.update();
        double beat = 0.3;
        const auto on = [&](int chunks) {
            for (int i = 0; i < chunks; ++i, beat += 32 / 44100.0)
            {
                o.song(beat, 2.0 / 44100.0, way == 1);
                run(o, Stereo(16));
            }
        };
        if (way == 1)
        {
            o.controls.sync = kSyncStraight;
            o.controls.cycle = 3;
            o.update();
        }
        on(20);
        auto into = std::make_unique<Memory>();
        std::fill(into->frames, into->frames + kFrames + 1, 0x7fff7fffu);
        o.bounce(into.release());
        on(700);
        way < 2 ? o.controls.reverse = true : (way == 2 ? o.controls.one : o.controls.two) = 1;
        o.update();
        for (int i = 0; i < 400 && ! o.bounced(); ++i)
            on(100);
        CHECK(o.bounced(), "change %d keeps it from ending", way);
        const std::unique_ptr<Memory> got(o.bouncedInto());
        if (got)
        {
            const auto holes = std::count(got->frames, got->frames + kFrames, 0x7fff7fffu);
            CHECK(holes == 0, "change %d leaves %ld places empty", way, static_cast<long>(holes));
        }
    }
    CHECK(back && back->ticket == 7 && ! back->played && ! back->next && ! other.returned() && other.view().bounced.load() == 0, "a bounce that was given up");
    delete back;
}

// VOX: its vowels have their formants where they belong, and the voice follows the sound.
void voices()
{
    Engine e;
    e.init(44100.0);
    const auto measured = [&](int one, int two, int digit, double level) {
        e.controls = plain();
        e.controls.core = kVox;
        e.controls.one = one;
        e.controls.two = two;
        e.controls.high1 = e.controls.low1 = e.controls.high2 = e.controls.low2 = digit * 17;
        e.reset();
        run(e, noise(8192, static_cast<float>(level)));
        return run(e, noise(32768, static_cast<float>(level)));
    };
    const auto around = [](const Stereo& s, double from, double to) {
        double sum = 0.0;
        int n = 0;
        for (double hz = from; hz < to; hz += 11.0, ++n)
            sum += std::pow(measure::tone(s.l, 0, s.l.size(), hz), 2.0);
        return std::sqrt(sum / n);
    };
    for (const int excite : {0, 1, 3})
    {
        const Stereo ee = measured(1, excite, 8, 0.4), ah = measured(1, excite, 1, 0.4);
        CHECK(around(ee, 2150, 2430) > 3.0 * around(ee, 900, 1300), "ee with %d", excite);
        CHECK(around(ah, 950, 1230) > 3.0 * around(ah, 3200, 3800) && around(ah, 600, 860) > 1.5 * around(ah, 1700, 2100), "ah with %d", excite);
        CHECK(around(ah, 600, 860) > 3.0 * around(ee, 600, 860), "ah and ee with %d", excite);
        const float loud = peak(ee), quiet = peak(measured(1, excite, 8, 0.04));
        CHECK(loud > 0.05f && loud < 1.6f && loud > 6.0f * quiet && loud < 14.0f * quiet, "%d: %f and %f", excite, static_cast<double>(loud), static_cast<double>(quiet));
    }
    const Stereo child = measured(3, 3, 8, 0.4);
    CHECK(around(child, 2950, 3280) > 2.0 * around(child, 2150, 2430), "a child as large as a man");
    CHECK(peak(measured(1, 1, 0, 0.4), 2000) < 0.01f, "a closed mouth is heard");
    // The buzz has the clock's pitch.
    const Stereo buzz = measured(0, 1, 1, 0.4);
    const int at = measure::strongest(buzz.l, 0, buzz.l.size(), 110.25, 5.0, -100, 100);
    CHECK(std::abs(at) <= 1, "the buzz is %d cents off", at * 5);

    // A bounce of it holds one cycle of what is heard.
    e.controls = plain(88200.0);
    e.controls.core = kVox;
    e.controls.one = 1;
    e.controls.high1 = 0x18, e.controls.low1 = 0x93, e.controls.high2 = 0x51, e.controls.low2 = 0x8a;
    e.reset();
    run(e, sine(40000, 130.0, 0.5));
    e.bounce(new Memory());
    const Stereo out = run(e, sine(32768 + 32, 130.0, 0.5));
    CHECK(e.bounced(), "a voice is never recorded");
    const std::unique_ptr<Memory> m(e.bouncedInto());
    int most = 0;
    for (const uint32_t f : m->frames)
        most = std::max(most, std::abs(side(f, 0)));
    CHECK(most > 0.7f * 2047.0f * std::min(peak(out), 1.0f) && std::none_of(m->frames, m->frames + kFrames - 1, [k = 0](uint32_t f) mutable { k = f == 0 ? k + 1 : 0; return k > 40; }),
          "a voice of %d", most);
}

// The same place in the song sounds the same, whatever came before.
void replays()
{
    std::vector<uint32_t> slow(kFrames);
    for (int i = 0; i < kFrames; ++i)
    {
        const int v = static_cast<int>(std::lround(1500.0 * std::sin(2.0 * kPi * 300.0 * i / 65536.0) + 400.0 * std::sin(2.0 * kPi * 7.0 * i / 65536.0)));
        slow[static_cast<size_t>(i)] = frame(v, -v);
    }
    const double perFrame = 2.0 / 44100.0;
    for (int core = 0; core <= kVox; ++core)
        for (int one = 0; one < 5; ++one)
            for (int two = 0; two < 5; ++two)
            {
                if (core == kVox && two == 3)
                    continue; // new air all the time
                Controls c = plain();
                c.core = core;
                c.one = one;
                c.two = two;
                c.high1 = core == kPit ? 5 : 0x24, c.low1 = core == kPit ? 0xf9 : 0x67, c.high2 = 0xb5, c.low2 = 0x9d;
                c.sync = kSyncStraight;
                c.cycle = 2;
                c.protect = true;
                Stereo out[2];
                for (int k = 0; k < 2; ++k)
                {
                    Engine e;
                    e.init(44100.0);
                    e.controls = c;
                    e.reset();
                    auto m = std::make_unique<Memory>();
                    std::copy(slow.begin(), slow.end(), m->frames);
                    m->measure();
                    delete e.exchange(m.release());
                    e.update();
                    double beat = k ? 37.0 : 31.0;
                    const int before = k ? 0 : 6 * 22050;
                    Stereo in(static_cast<size_t>(before) + 24000);
                    Stereo o(in.l.size());
                    for (size_t i = 0; i < in.l.size(); i += 50)
                    {
                        e.song(beat, perFrame, true);
                        beat += 50 * perFrame;
                        e.process(in.l.data() + i, in.r.data() + i, o.l.data() + i, o.r.data() + i, 50);
                    }
                    out[k].l.assign(o.l.end() - 16000, o.l.end());
                }
                double off = 0.0, all = 0.0;
                for (size_t i = 0; i < 16000; ++i)
                {
                    off += std::pow(out[0].l[i] - out[1].l[i], 2.0);
                    all += std::pow(out[1].l[i], 2.0);
                }
                CHECK(off <= 0.03 * all, "core %d, %d %d: %.3f of it differs", core, one, two, off / all);
            }
    // A whisper is another one all the time, but the same whenever the song begins at that place.
    Stereo said[2];
    for (int k = 0; k < 2; ++k)
    {
        Engine e;
        e.init(44100.0);
        e.controls = plain();
        e.controls.core = kVox;
        e.controls.two = 3;
        e.controls.sync = kSyncStraight;
        e.controls.cycle = 2;
        e.controls.protect = true;
        e.reset();
        auto m = std::make_unique<Memory>();
        std::copy(slow.begin(), slow.end(), m->frames);
        m->measure();
        delete e.exchange(m.release());
        e.update();
        const int before = k * 3001;
        double beat = 11.2;
        for (int i = 0; i < before + 1500; ++i, beat += 16 * perFrame)
        {
            if (i == before)
                beat = 37.0;
            e.song(beat, perFrame, true);
            const Stereo o = run(e, Stereo(16));
            if (i >= before)
                said[k].l.insert(said[k].l.end(), o.l.begin(), o.l.end());
        }
    }
    double off = 0.0, all = 0.0;
    for (size_t i = 8000; i < 24000; ++i)
    {
        off += std::pow(said[0].l[i] - said[1].l[i], 2.0);
        all += std::pow(said[1].l[i], 2.0);
    }
    CHECK(all > 1.0 && off <= 0.03 * all, "a whisper: %.3f of it differs", off / all);
}

// ---- The song ---------------------------------------------------------------------------------------------------

void following()
{
    Engine e;
    e.init(44100.0);
    const float zero[64] = {};
    float out[64];
    for (const int sync : {kSyncStraight, kSyncDotted, kSyncTriplet})
        for (int cycle = 0; cycle < kCycles; ++cycle)
            for (const bool back : {false, true})
            {
                e.controls = plain();
                e.controls.sync = sync;
                e.controls.cycle = cycle;
                e.controls.reverse = back;
                e.reset();
                const double perFrame = 128.0 / 60.0 / 44100.0;
                double beats = syncedBeats(sync, cycle);
                while (65536.0 * perFrame / beats * 44100.0 > 352800.0)
                    beats *= 2.0;
                double beat = 17.3, worst = 0.0;
                // The host's position is a little off each time, and now and then it jumps.
                for (int b = 0; b < 400; ++b)
                {
                    if (b == 150)
                        beat = 3.21;
                    e.song(beat + (unit() - 0.5) * 1.0e-6, perFrame, true);
                    e.process(zero, zero, out, out, 64);
                    beat += 64 * perFrame;
                    const double cycles = beat / beats, place = (cycles - std::floor(cycles)) * 65536.0;
                    const double at = e.view().write.load(), want = back ? 65535.0 - place : place;
                    double off = std::fabs(at - want);
                    off = std::min(off, 65536.0 - off);
                    worst = std::max(worst, off);
                }
                CHECK(worst < 6.0, "sync %d, %d, back %d: %.2f places off", sync, cycle, back, worst);
            }
    // A song that stops leaves it running at the tempo.
    e.controls = plain();
    e.controls.sync = kSyncStraight;
    e.controls.cycle = 3;
    e.reset();
    const double perFrame = 120.0 / 60.0 / 44100.0;
    e.song(0.0, perFrame, true);
    e.process(zero, zero, out, out, 64);
    const auto before = static_cast<int>(e.view().write.load());
    for (int b = 0; b < 100; ++b)
    {
        e.song(0.0, perFrame, false);
        e.process(zero, zero, out, out, 64);
    }
    const int moved = static_cast<int>(e.view().write.load()) - before;
    CHECK(std::abs(moved - 6400 * 32768 / 44100) <= 1, "stopped: %d places", moved);
    // A memory too short for the fastest clock is played as one of twice the length, which the panel has to know.
    for (const int cycle : {0, kCycles - 1})
    {
        e.controls = plain();
        e.controls.sync = kSyncTriplet;
        e.controls.cycle = cycle;
        e.reset();
        e.song(0.0, perFrame, false);
        e.process(zero, zero, out, out, 64);
        const double hertz = 65536.0 * perFrame / syncedBeats(kSyncTriplet, cycle) * 44100.0;
        CHECK(std::fabs(e.view().clock.load() - (cycle ? hertz / 2 : hertz)) < 1.0, "%.0f Hz, not %.0f", static_cast<double>(e.view().clock.load()), hertz);
    }
    // Places far outside of any song, and tempos of any size.
    for (const double beat : {-4.2e9, -3.0, 4.2e9, 1.0e18})
        for (const double tempo : {1.0e-3, 120.0, 9999.0})
        {
            e.controls = plain();
            e.controls.one = kRnd;
            e.controls.high1 = e.controls.low1 = 0x55;
            e.controls.sync = kSyncTriplet;
            e.controls.cycle = kCycles - 1;
            e.reset();
            e.song(beat, tempo / 60.0 / 44100.0, true);
            e.process(zero, zero, out, out, 64);
            CHECK(e.view().clock.load() <= 352801.0f && e.view().write.load() < 65536, "beat %g", beat);
        }
    // Notes speed the clock up and slow it down.
    e.controls = plain();
    e.reset();
    e.transpose(-12.0);
    run(e, Stereo(16));
    CHECK(std::fabs(e.view().clock.load() - 22050.0f) < 1.0f, "an octave down is %.1f Hz", static_cast<double>(e.view().clock.load()));
    e.transpose(7.0);
    run(e, Stereo(16));
    CHECK(std::fabs(e.view().clock.load() - 66075.0f) < 3.0f, "a fifth up is %.1f Hz", static_cast<double>(e.view().clock.load()));
}
// The two builds of the engine, NEON and plain, read a memory alike to the last bit or the next one.
void twins()
{
    const std::vector<uint32_t> sound = loudNoise();
    for (int core = 0; core < kCores; ++core)
        for (int round = 0; round < 10; ++round)
        {
            Controls c = anything();
            c.core = core;
            c.one = round % 5;
            const char* const formula = kFormulas[upTo(6)];
            Engine e;
            e.init(44100.0);
            const auto m = played(e, c, sound, 88200.0, formula);
            c.freq = static_cast<float>(clockKnob(88200.0));
            c.sync = kSyncOff;
            c.protect = true;
            std::vector<uint32_t> other(kFrames);
            plainBounce(&c, formula, sound.data(), other.data());
            int far = 0;
            for (size_t i = 0; i < kFrames; ++i)
                far += std::abs(side(m->frames[i], 0) - side(other[i], 0)) > 1 || std::abs(side(m->frames[i], 1) - side(other[i], 1)) > 1;
            CHECK(far == 0, "core %d, %d %04x %d %04x \"%s\": %d places differ", core, c.one, static_cast<unsigned>(c.high1 << 8 | c.low1), c.two,
                  static_cast<unsigned>(c.high2 << 8 | c.low2), formula, far);
        }
}

// Below 100 % feedback every sound ends, and within the time that the host is told, if it is told one.
void endings()
{
    const auto lasts = [](Controls c, const char* formula) {
        Engine e;
        e.init(44100.0);
        c.freq = 1.0f; // 8,192 frames
        c.sync = kSyncOff;
        c.protect = false;
        c.mix = 1.0f;
        e.controls = c;
        e.formula(formula);
        e.reset();
        run(e, noise(12000, 0.5f));
        const uint32_t told = e.tail();
        if (told == INT32_MAX)
            return -1.0f;
        run(e, Stereo(told));
        return peak(run(e, Stereo(4096)));
    };
    // The mouths that ring the most, with each excitation, and two voices that meet
    const int worst[][5] = {{0, 1, 1}, {0, 2, 1}, {0, 3, 1}, {0, 4, 1}, {1, 0, 4}, {2, 0, 4}, {4, 0, 1}, {1, 1, 4}, {2, 1, 1}, {3, 1, 2}, {1, 2, 4}, {2, 2, 1}, {3, 2, 2}, {1, 3, 15}, {4, 3, 14}, {1, 4, 9}, {2, 4, 7}, {4, 4, 4}};
    for (const auto& w : worst)
    {
        Controls c;
        c.core = kVox;
        c.one = w[0], c.two = w[1];
        c.high1 = c.low1 = c.high2 = c.low2 = w[2] * 17;
        c.feedback = 0.93f;
        const float left = lasts(c, "");
        CHECK(left >= 0.0f && left < 0.0004f, "VOX %d %d with mouth %d at 93 %%: %f", w[0], w[1], w[2], static_cast<double>(left));
    }
    for (int two = 0; two < 5; ++two)
    {
        Controls c;
        c.core = kPit;
        c.one = 3, c.two = two;
        c.high1 = 0xfb, c.low1 = 7, c.high2 = 0x91, c.low2 = 0x20;
        c.feedback = 0.93f;
        const float left = lasts(c, "");
        CHECK(left >= 0.0f && left < 0.0004f, "DUO with %d at 93 %%: %f", two, static_cast<double>(left));
    }
    int told = 0;
    for (int round = 0; round < 120; ++round)
    {
        Controls c = anything(kCores);
        c.core = round % kCores;
        c.feedback = 0.9f * unit();
        const float left = lasts(c, kFormulas[upTo(6)]);
        told += left >= 0.0f;
        CHECK(left < 0.0006f, "core %d, %d %02x%02x %d %02x%02x at %.0f %%: %f after its tail", c.core, c.one, static_cast<unsigned>(c.high1), static_cast<unsigned>(c.low1), c.two,
              static_cast<unsigned>(c.high2), static_cast<unsigned>(c.low2), static_cast<double>(100.0f * c.feedback), static_cast<double>(left));
    }
    CHECK(told > 70, "only %d of 120 have an end", told);
}

// What is over leaves no trace.
void traces()
{
    // RESET ends a loop that goes past 100 %, on every way through the converter.
    for (const float feedback : {1.05f, 1.1f})
        for (const int late : {0x90, 0xc0, 0x00})
            for (const double clock : {44100.0, 20000.0})
            {
                Engine e;
                e.init(44100.0);
                e.controls = plain(clock);
                e.controls.two = kSub;
                e.controls.high2 = e.controls.low2 = late;
                e.controls.feedback = feedback;
                e.controls.place = kPlaceOff;
                e.reset();
                run(e, noise(44100, 0.8f));
                CHECK(peak(run(e, Stereo(44100 * 2))) > 0.2f, "a loop at %.2f that ends", static_cast<double>(feedback));
                e.restart(true);
                const float left = peak(run(e, Stereo(44100 * 4)), 44100 * 3);
                CHECK(left < 1.0e-5f, "RESET at %.2f and %02x leaves %f", static_cast<double>(feedback), static_cast<unsigned>(late), static_cast<double>(left));
            }
    // A memory that RESET has emptied stays empty when another one was there in between.
    {
        Engine e;
        e.init(44100.0);
        e.controls = plain();
        e.controls.two = kSub;
        e.controls.high2 = e.controls.low2 = 0xf8;
        e.controls.place = kPlaceOff;
        e.reset();
        run(e, Stereo(20000));
        run(e, sine(8000, 440.0, 0.6));
        run(e, Stereo(16 * 1600));
        e.restart(true);
        for (int i = 0; i < 1000 && ! e.resting(); ++i)
            run(e, Stereo(16));
        CHECK(e.resting(), "goes on after RESET");
        e.controls.protect = true;
        e.update();
        auto wiped = std::make_unique<Memory>();
        wiped->measure();
        Memory* const old = e.exchange(wiped.release());
        e.update();
        delete e.exchange(old);
        e.update();
        const float left = peak(run(e, Stereo(66000)));
        CHECK(left == 0.0f, "what RESET emptied comes back at %f", static_cast<double>(left));
    }
    // An envelope that nobody follows has forgotten what was loud when it is used again.
    for (int way = 0; way < 3; ++way) // the limiter, GEN, BUZ
    {
        Engine e;
        e.init(44100.0);
        e.controls = plain(352800.0);
        e.formula("t<<3");
        const auto on = [&](bool now) {
            if (way == 0)
                e.controls.limiter = now;
            else
            {
                e.controls.core = ! now ? kCpu : way == 1 ? kUsr : kVox;
                e.controls.one = ! now ? 0 : way == 1 ? 4 : 0;
                e.controls.two = now && way == 2 ? 1 : 0;
            }
            e.update();
        };
        on(true);
        e.reset();
        run(e, noise(30000, way ? 0.9f : 4.0f));
        on(false);
        run(e, way ? Stereo(60000) : sine(60000, 441.0, 0.1));
        on(true);
        if (way == 0)
        {
            const Stereo out = run(e, sine(20000, 441.0, 0.1)); // in step with the last one
            CHECK(peak(out, 0) > 0.0f, "nothing is heard");
            Sound start(out.l.begin() + 200, out.l.begin() + 700), later(out.l.begin() + 15200, out.l.begin() + 15700);
            const float a = *std::max_element(start.begin(), start.end()), b = *std::max_element(later.begin(), later.end());
            CHECK(a > 0.97f * b, "the limiter begins at %f of its gain", static_cast<double>(a / b));
        }
        else
        {
            const float left = peak(run(e, Stereo(20000)));
            CHECK(left < 0.0005f, "%s speaks at %f after a silence", way == 1 ? "GEN" : "BUZ", static_cast<double>(left));
        }
    }
    // At MIX 100 % nothing of the dry sound is left, however slowly the knob got there.
    for (const double rate : {44100.0, 192000.0})
    {
        Engine e;
        e.init(rate);
        e.controls = plain();
        e.controls.mix = 0.5f;
        e.controls.protect = true;
        e.reset();
        run(e, noise(1600, 0.5f));
        e.controls.mix = 1.0f;
        e.update();
        const auto n = static_cast<size_t>(rate);
        const float left = peak(run(e, noise(n * 2, 0.9f)), n * 2 - 4096);
        CHECK(left == 0.0f, "MIX at 100 %% leaves %g", static_cast<double>(left));
    }
}

// The last eighth before the song's first beat plays like any other.
void before()
{
    std::vector<uint32_t> tone(kFrames);
    for (int i = 0; i < kFrames; ++i)
    {
        const int v = static_cast<int>(1500.0 * std::sin(2.0 * kPi * 2048.0 * i / 65536.0));
        tone[static_cast<size_t>(i)] = frame(v, v);
    }
    for (const int core : {kSeq, kPit, kRng, kUsr})
    {
        Sound out[2];
        for (int k = 0; k < 2; ++k)
        {
            Engine e;
            e.init(44100.0);
            Controls& c = e.controls;
            c = plain();
            c.core = core;
            c.sync = kSyncStraight;
            c.cycle = 3;
            c.protect = true;
            c.one = core == kRng ? 4 : 1, c.two = core == kRng ? 0 : 1;
            c.high1 = core == kPit ? 12 : 0x11, c.low1 = core == kRng ? 255 : core == kPit ? 0 : 0x11;
            c.high2 = core == kPit ? 0xd0 : 0x11, c.low2 = core == kPit ? 0xc0 : 0x11;
            e.formula("t^n*0");
            e.reset();
            auto m = std::make_unique<Memory>();
            std::copy(tone.begin(), tone.end(), m->frames);
            m->measure();
            delete e.exchange(m.release());
            e.update();
            double beat = k ? 3.6 : -0.4;
            for (int i = 0; i < 550; ++i, beat += 32 / 44100.0)
            {
                e.song(beat, 2.0 / 44100.0, true);
                const Stereo o = run(e, Stereo(16));
                out[k].insert(out[k].end(), o.l.begin(), o.l.end());
            }
        }
        double off = 0.0, all = 0.0;
        for (size_t i = 0; i < 8000; ++i)
        {
            off += std::pow(static_cast<double>(out[0][i]) - out[1][i], 2.0);
            all += std::pow(static_cast<double>(out[1][i]), 2.0);
        }
        // A random ring has other values in another cycle, but a ring it has to be.
        if (core == kRng)
        {
            int steps = 0;
            for (size_t i = 1000; i < 8000; ++i)
                steps += out[0][i] == 0.0f;
            const auto [low, high] = std::minmax_element(out[0].begin() + 1000, out[0].begin() + 8000);
            CHECK(*high > *low && steps < 7000, "no ring before the first beat");
        }
        else
            CHECK(off <= 0.01 * all + 1.0e-9, "core %d before the first beat: %.3f of it differs", core, off / all);
    }
    Engine e;
    e.init(44100.0);
    e.controls = plain();
    e.controls.sync = kSyncStraight;
    e.reset();
    e.song(-1.0e-18, 2.0 / 44100.0, true);
    run(e, Stereo(16));
    CHECK(e.view().write.load() < 40 || e.view().write.load() > 65500, "a hair before the first beat is at %u", e.view().write.load());
}
// Each stretch of the memory says how loud it is, to the step: the panel shows it, and silence is found by it.
void loudness()
{
    const auto wrong = [](const Memory& m, int except) {
        int bad = 0;
        for (int b = 0; b < kBins; ++b)
        {
            int most = 0;
            for (int i = b * kBinFrames; i < (b + 1) * kBinFrames; ++i)
                most = std::max({most, std::abs(static_cast<int>(static_cast<int16_t>(m.frames[i] & 0xffff))), std::abs(static_cast<int>(static_cast<int16_t>(m.frames[i] >> 16)))});
            bad += b != except && m.loud[b] != most;
        }
        return bad;
    };
    for (const bool reverse : {false, true})
        for (const double hertz : {352800.0, 233333.0, 88200.0, 44100.0, 30000.0})
        {
            Engine e;
            e.init(44100.0);
            e.controls = plain(hertz);
            e.controls.reverse = reverse;
            e.reset();
            const auto cycle = static_cast<size_t>(65536.0 / hertz * 44100.0) + 64;
            // Single peaks in a quiet sound, so that each frame counts
            Stereo in = noise(cycle * 2, 0.02f);
            for (size_t i = 0; i < in.l.size(); i += static_cast<size_t>(1 + upTo(60)))
                in.l[i] = in.r[i] = unit() - 0.5f;
            run(e, in);
            const int now = static_cast<int>(e.view().write.load()) / kBinFrames;
            CHECK(wrong(*e.memory(), now) == 0, "%d stretches at %.0f Hz%s", wrong(*e.memory(), now), hertz, reverse ? " backwards" : "");
            e.bounce(new Memory());
            while (! e.bounced())
                run(e, in);
            const std::unique_ptr<Memory> made(e.bouncedInto());
            CHECK(wrong(*made, -1) == 0, "%d stretches of a recording at %.0f Hz%s", wrong(*made, -1), hertz, reverse ? " backwards" : "");
        }
}

// What the filter in the feedback held when the feedback went to nought does not come back with it.
void filterBack()
{
    Engine e;
    e.init(44100.0);
    e.controls = plain(352800.0);
    e.controls.two = kSub;
    e.controls.high2 = e.controls.low2 = 0xc0;
    e.controls.place = kPlaceFeedback;
    e.controls.filter = -0.9f;
    e.controls.feedback = 0.9f;
    e.controls.mix = 1.0f;
    e.reset();
    run(e, sine(22050, 60.0, 0.5));
    e.controls.feedback = 0.0f;
    e.update();
    run(e, Stereo(44100));
    e.controls.feedback = 0.9f;
    e.update();
    const Stereo out = run(e, Stereo(4410));
    float most = 0.0f;
    for (size_t i = 0; i < out.l.size(); ++i)
        most = std::max({most, std::fabs(out.l[i]), std::fabs(out.r[i])});
    CHECK(most < 1.0e-9f, "an old sound of %g", static_cast<double>(most));
}
float peakOf(const Stereo& s, size_t from = 0)
{
    float most = 0.0f;
    for (size_t i = from; i < s.l.size(); ++i)
        most = std::max({most, std::fabs(s.l[i]), std::fabs(s.r[i])});
    return most;
}

// A loop past 100 % ends when an empty memory takes the place of the one that sounds, as it does with a RESET.
void emptied()
{
    Engine e;
    e.init(44100.0);
    e.controls = plain();
    e.controls.two = kSub;
    e.controls.high2 = e.controls.low2 = 0x60;
    e.controls.feedback = 1.1f;
    e.controls.mix = 1.0f;
    e.reset();
    run(e, noise(22050, 0.3f));
    CHECK(peakOf(run(e, Stereo(44100)), 22050) > 0.1f, "no loop");
    delete e.exchange(new Memory());
    e.update();
    CHECK(peakOf(run(e, Stereo(44100)), 4410) < 1.0e-6f, "it goes on at %g", static_cast<double>(peakOf(run(e, Stereo(44100)))));
}

// The filter's corner is where the knob says at any sample rate, also after another one.
void otherRate()
{
    const auto level = [](Engine& e) {
        Stereo in(48000);
        for (size_t i = 0; i < in.l.size(); ++i)
            in.l[i] = in.r[i] = static_cast<float>(0.25 * std::sin(2.0 * kPi * 2000.0 * static_cast<double>(i) / 96000.0));
        return peakOf(run(e, in), 24000);
    };
    Engine fresh, used;
    for (Engine* e : {&fresh, &used})
    {
        e->controls = plain();
        e->controls.filter = -0.5f;
        e->controls.place = kPlaceOut;
        e->controls.mix = 1.0f;
    }
    used.init(44100.0);
    run(used, Stereo(4410));
    used.init(96000.0);
    fresh.init(96000.0);
    const float a = level(fresh), b = level(used);
    CHECK(std::fabs(a - b) < 0.001f, "%.4f in a new one, %.4f after another rate", static_cast<double>(a), static_cast<double>(b));
}

// What is empty already is not cleared again.
void cleared()
{
    const auto marked = [](const Engine& e) {
        int n = 0;
        for (const auto& s : e.memory()->stale)
            n += s.load();
        return n;
    };
    Engine e;
    e.init(44100.0);
    e.controls = plain();
    e.controls.mix = 1.0f;
    e.reset();
    CHECK(marked(e) == 0, "%d stretches of an empty memory", marked(e));
    run(e, noise(6000, 0.3f)); // 6,000 of the 65,536 places
    e.restart(true);
    CHECK(marked(e) == 12, "%d stretches after 6,000 frames", marked(e));
    e.restart(true);
    CHECK(marked(e) == 12, "%d stretches after a second RESET", marked(e));
    const float left = peakOf(run(e, Stereo(70000)), 1000); // after the last filter has rung out
    CHECK(left < 1.0e-6f && marked(e) == 0, "%g is left, and %d stretches", static_cast<double>(left), marked(e));
}

// A track with a little noise on it gets rid of its echoes, too.
void noiseFloor()
{
    for (const float gain : {0.0f, 0.2f})
        for (const float feedback : {0.8f, 0.95f})
        {
            Engine e;
            e.init(44100.0);
            e.controls = plain();
            e.controls.two = kSub;
            e.controls.high2 = 0xc0;
            e.controls.low2 = 0xc8;
            e.controls.input = gain;
            e.controls.feedback = feedback;
            e.controls.mix = 1.0f;
            e.reset();
            run(e, sine(8000, 300.0, 0.4));
            run(e, noise(44100 * 45, 0.00001f));
            const float left = peakOf(run(e, noise(44100, 0.00001f)));
            CHECK(left < 1.0e-4f, "%g is left with a feedback of %.2f and an input at %.1f", static_cast<double>(left), static_cast<double>(feedback), static_cast<double>(gain));
        }
}

// The recording of a voice has every place, however many the clock passes in a frame.
void slowRates()
{
    for (const double rate : {22050.0, 24000.0, 44100.0})
        for (const double bpm : {161.0, 120.0})
        {
            Engine e;
            e.init(rate);
            e.controls = plain();
            e.controls.core = kVox;
            e.controls.one = 1;
            e.controls.high1 = 0x12;
            e.controls.low1 = 0x34;
            e.controls.sync = kSyncStraight;
            e.controls.cycle = kCycles - 1;
            e.reset();
            auto into = std::make_unique<Memory>();
            constexpr uint32_t kNever = 0x7fff7fffu;
            std::fill(into->frames, into->frames + kFrames, kNever);
            e.bounce(into.release());
            const double per = bpm / 60.0 / rate;
            const Stereo in = noise(64, 0.2f);
            int blocks = 0;
            for (; ! e.bounced() && blocks < 4000; ++blocks)
            {
                // The host's clock is not quite even.
                e.song((blocks * 64 + (blocks % 7) * 0.4) * per, per, true);
                run(e, in);
            }
            const std::unique_ptr<Memory> made(e.bouncedInto());
            const auto left = made ? std::count(made->frames, made->frames + kFrames, kNever) : 0;
            CHECK(left == 0, "%d places never written at %.0f Hz and %.0f bpm", static_cast<int>(left), rate, bpm);
        }
}
// ---- The clear memory of CUT ------------------------------------------------------------------------------------

Controls clearly()
{
    Controls c;
    c.core = kCut;
    c.clear = true;
    c.sync = kSyncStraight;
    c.cycle = 3; // a bar: 88,200 frames at 120 beats a minute
    return c;
}
Controls clearAnything()
{
    Controls c = anything();
    c.core = kCut;
    c.clear = true;
    c.one = upTo(5);
    c.two = upTo(5);
    c.reverse = upTo(6) == 0;
    c.protect = upTo(6) == 0;
    c.echo = upTo(kEchoes);
    c.fall = 2.0f * unit() - 1.0f;
    c.splice = unit();
    c.smooth = upTo(2) ? 0.0f : unit();
    c.bass = upTo(2) ? 0.0f : unit();
    c.duck = upTo(2) ? 0.0f : unit();
    c.mutate = upTo(2) ? 0.0f : unit();
    c.bits = upTo(2) ? 16 : 1 + upTo(16);
    c.rate = upTo(2) ? 1.0f : unit();
    return c;
}
// In the song, at 120 beats a minute, `beat` quarter notes from its start.
Stereo play(Engine& e, const Stereo& in, double beat, double bpm = 120.0, int block = 64)
{
    Stereo out(in.l.size());
    const double per = bpm / 60.0 / 44100.0;
    const int n = static_cast<int>(in.l.size());
    for (int at = 0; at < n; at += block)
    {
        e.song(beat + at * per, per, true);
        e.process(in.l.data() + at, in.r.data() + at, out.l.data() + at, out.r.data() + at, std::min(block, n - at));
    }
    return out;
}
float farthest(const Stereo& a, size_t from, const Stereo& b, size_t with, size_t n, float level = 1.0f)
{
    float most = 0.0f;
    for (size_t i = 0; i < n; ++i)
        most = std::max({most, std::fabs(a.l[from + i] - level * b.l[with + i]), std::fabs(a.r[from + i] - level * b.r[with + i])});
    return most;
}
constexpr float kStep = 1.0f / 16384.0f; // of the clear memory

// What goes in comes out, at once and to the last bit there is; a repeat and an echo are the sound itself.
void clearCopies()
{
    const Stereo in = noise(88200 * 2, 0.7f);
    {
        Engine e;
        e.init(44100.0);
        e.controls = clearly();
        e.reset();
        const Stereo out = play(e, in, 0.0);
        const float off = farthest(out, 0, in, 0, in.l.size());
        CHECK(off <= 0.51f * kStep, "what goes straight through is off by %g", static_cast<double>(off));
    }
    {
        // The second eighth of the bar plays the first one once more, and the sixth goes backwards through the fifth.
        Engine e;
        e.init(44100.0);
        e.controls = clearly();
        e.controls.one = 1;
        e.controls.high1 = 0x40;
        e.controls.high2 = 0x20;
        e.reset();
        const Stereo out = play(e, in, 0.0);
        const float off = farthest(out, 11025, in, 0, 11000);
        CHECK(off <= 0.51f * kStep, "a step that plays the one before is off by %g", static_cast<double>(off));
        e.controls.high1 = 0x04;
        e.controls.high2 = 0;
        e.controls.two = kBackwards;
        e.update();
        const Stereo back = play(e, in, 4.0);
        float most = 0.0f;
        for (size_t i = 0; i < 11000; ++i)
            most = std::max(most, std::fabs(back.l[5 * 11025 + i] - in.l[5 * 11025 - 1 - i]));
        CHECK(most <= 0.51f * kStep, "a step backwards is off by %g", static_cast<double>(most));
    }
    {
        // An echo of a quarter note at a half
        Engine e;
        e.init(44100.0);
        e.controls = clearly();
        e.controls.echo = 9;
        e.controls.feedback = 0.5f;
        e.reset();
        Stereo hit(88200);
        const Stereo part = noise(2000, 0.5f);
        std::copy(part.l.begin(), part.l.end(), hit.l.begin());
        std::copy(part.r.begin(), part.r.end(), hit.r.begin());
        const Stereo out = play(e, hit, 0.0);
        double same = 0.0, all = 0.0;
        for (size_t i = 0; i < 2000; ++i)
        {
            const double x = 0.5 * static_cast<double>(part.l[i]), d = static_cast<double>(out.l[22050 + i]) - x;
            all += x * x;
            same += d * d;
        }
        CHECK(same < 0.02 * all, "an echo is off by %.1f dB", 10.0 * std::log10(same / all)); // of the bass below 60 Hz
    }
}

// The same with and without NEON, and whatever the blocks
void clearTwins()
{
    const Stereo in = noise(30000, 0.6f);
    for (int round = 0; round < 60; ++round)
    {
        Controls c = clearAnything();
        c.freq = 0.5f + 0.5f * unit(); // many cycles of it
        if (c.sync != kSyncOff)
            c.cycle = kCycles - 1;
        Engine e;
        e.init(44100.0);
        e.controls = c;
        e.reset();
        const Stereo a = run(e, in);
        Stereo b(in.l.size());
        plainRender(&c, "", in.l.data(), in.r.data(), b.l.data(), b.r.data(), static_cast<int>(in.l.size()));
        const float off = farthest(a, 0, b, 0, in.l.size());
        CHECK(off < (c.feedback < 1.0f ? 0.004f : 0.05f), "bits %d rate %.2f place %d limiter %d gain %.2f round %d: %d %02x%02x %d %02x%02x differ by %f", c.bits, double(c.rate), c.place, c.limiter, double(c.input), round, c.one, static_cast<unsigned>(c.high1), static_cast<unsigned>(c.low1), c.two,
              static_cast<unsigned>(c.high2), static_cast<unsigned>(c.low2), static_cast<double>(off));
        CHECK(std::isfinite(peak(a)) && peak(a) < 4.0f, "round %d: a peak of %f", round, static_cast<double>(peak(a)));
    }
}
void clearBlocks()
{
    const Stereo in = noise(44100, 0.6f);
    for (int round = 0; round < 80; ++round)
    {
        // Four settings one after the other, with a note and a RESET in between
        Controls c[4];
        for (Controls& x : c)
        {
            x = clearAnything();
            x.cycle = 3 + upTo(kCycles - 3);
            x.clear = upTo(5) != 0;
        }
        const bool playing = upTo(3) != 0;
        const double perFrame = (60.0 + upTo(140)) / 60.0 / 44100.0, from = upTo(64) + unit(), notes[4] = {0.0, upTo(3) ? 0.0 : upTo(24) - 12.0, 0.0, 0.0};
        const bool empties = upTo(4) == 0;
        Stereo whole(in.l.size()), split(in.l.size());
        for (int pass = 0; pass < 2; ++pass)
        {
            Engine e;
            e.init(44100.0);
            Stereo& out = pass ? split : whole;
            int at = 0;
            for (int part = 0; part < 4; ++part)
            {
                e.controls = c[part];
                part == 0 ? e.reset() : e.update();
                e.transpose(notes[part]);
                if (part == 2 && empties)
                    e.restart(true);
                for (const int end = 11008 * (part + 1); at < end;)
                {
                    const int m = std::min(end - at, pass ? 1 + upTo(64) : 64);
                    e.song(from + at * perFrame, perFrame, playing);
                    e.process(in.l.data() + at, in.r.data() + at, out.l.data() + at, out.r.data() + at, m);
                    at += m;
                }
            }
        }
        size_t first = 0;
        while (first < in.l.size() && whole.l[first] == split.l[first] && whole.r[first] == split.r[first])
            ++first;
        const Controls& w = c[std::min(first / 11008, size_t(3))];
        const size_t at = std::min(first, in.l.size() - 1);
        CHECK(first == in.l.size(), "round %d: from %zu on, clear %d sync %d hold %d echo %d bits %d rate %.2f place %d: %g and %g", round, first, w.clear, w.sync, w.protect, w.echo, w.bits,
              static_cast<double>(w.rate), w.place, static_cast<double>(whole.l[at]), static_cast<double>(split.l[at]));
    }
}

// What is held goes round as it was, for as long as it is held; and then it records again.
void clearHolds()
{
    const Stereo in = noise(88200, 0.5f), other = noise(88200, 0.5f);
    Engine e;
    e.init(44100.0);
    e.controls = clearly();
    e.reset();
    play(e, in, 0.0);
    e.controls.protect = true;
    e.update();
    for (int round = 1; round <= 3; ++round)
    {
        const Stereo out = play(e, other, 4.0 * round);
        const float off = farthest(out, 64, in, 64, 88000);
        CHECK(off <= 0.51f * kStep, "round %d of what is held is off by %g", round, static_cast<double>(off));
    }
    // Half a bar further it lets go, and what comes in is heard at once. What it held is still there for a step that repeats.
    play(e, Stereo(44096), 16.0);
    e.controls.protect = false;
    e.update();
    Stereo rest(44104);
    std::copy(other.l.begin() + 44096, other.l.end(), rest.l.begin());
    std::copy(other.r.begin() + 44096, other.r.end(), rest.r.begin());
    const Stereo after = play(e, rest, 16.0 + 44096 / 22050.0);
    const float off = farthest(after, 0, rest, 0, rest.l.size());
    CHECK(off <= 0.51f * kStep, "after it was held it is off by %g", static_cast<double>(off));
    const Stereo next = play(e, in, 20.0);
    CHECK(farthest(next, 0, in, 0, in.l.size()) <= 0.51f * kStep, "nor does the ring's end leave a trace");
    // An octave up, the bar goes round in half the time.
    e.transpose(12.0);
    const Stereo up = play(e, Stereo(88200), 24.0);
    e.transpose(0.0);
    double same = 0.0, all = 0.0;
    for (size_t i = 200; i < 44000; ++i)
    {
        const double a = static_cast<double>(up.l[i]), b = static_cast<double>(up.l[44100 + i]);
        all += a * a;
        same += (a - b) * (a - b);
    }
    CHECK(all > 100.0 && same < 0.02 * all, "an octave up, %.1f and %.1f between two rounds", all, same);
}

// Half and double speed, three quarters and three halves: the pitch that belongs to it and little else
void clearSpeeds()
{
    const struct
    {
        int op, more;
        double ratio;
    } all[] = {{kHalf, 0, 0.5}, {kDouble, 0, 2.0}, {0, 1, 0.75}, {0, 2, 1.5}};
    for (const auto& s : all)
    {
        Engine e;
        e.init(44100.0);
        e.controls = clearly();
        e.controls.one = 1;
        e.controls.high1 = 0xff;
        e.controls.two = s.op;
        e.controls.high2 = s.more;
        e.reset();
        const Stereo in = sine(88200, 3000.0, 0.5);
        play(e, in, 0.0);
        const Stereo out = play(e, in, 4.0);
        const size_t from = 11025 + 200, n = 5000;
        const double want = measure::tone(out.l, from, from + n, 3000.0 * s.ratio);
        double power = 0.0;
        // What is left without the pitch
        const double w = 2.0 * kPi * 3000.0 * s.ratio / 44100.0;
        double a = 0.0, b = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double h = 0.5 - 0.5 * std::cos(2.0 * kPi * (static_cast<double>(i) + 0.5) / static_cast<double>(n));
            a += 4.0 * h * static_cast<double>(out.l[from + i]) * std::cos(w * static_cast<double>(i)) / static_cast<double>(n);
            b += 4.0 * h * static_cast<double>(out.l[from + i]) * std::sin(w * static_cast<double>(i)) / static_cast<double>(n);
        }
        for (size_t i = 0; i < n; ++i)
        {
            const double d = static_cast<double>(out.l[from + i]) - a * std::cos(w * static_cast<double>(i)) - b * std::sin(w * static_cast<double>(i));
            power += d * d;
        }
        const double rest = 10.0 * std::log10(power / static_cast<double>(n) / 0.125);
        CHECK(std::fabs(want - 0.5) < 0.01, "speed %.2f: %.3f of the pitch", s.ratio, want);
        CHECK(rest < -70.0, "speed %.2f: %.1f dB of something else", s.ratio, rest);
    }
}

// The bits and the rate that are asked for
void clearDirt()
{
    Engine e;
    e.init(44100.0);
    e.controls = clearly();
    e.controls.bits = 4;
    e.controls.place = kPlaceOut;
    e.reset();
    const Stereo out = play(e, noise(8000, 0.9f), 0.0);
    int far = 0;
    for (const float x : out.l)
        far += std::fabs(x * 8.0f - std::round(x * 8.0f)) > 1.0e-3f && std::fabs(x) < 0.89f;
    CHECK(far == 0, "%d samples are none of 16 steps", far);
    e.controls.bits = 16;
    e.controls.rate = 0.0f;
    e.update();
    const Stereo slow = play(e, noise(44100, 0.9f), 0.5);
    int moves = 0;
    for (size_t i = 1; i < slow.l.size(); ++i)
        moves += slow.l[i] != slow.l[i - 1];
    CHECK(moves >= 590 && moves <= 602, "it moves %d times in a second", moves); // 300 times, each in two frames
}

// From one memory to the other the sound comes along.
void clearCarries()
{
    const Stereo in = sine(88200 * 2, 220.5, 0.5); // a whole number of times in the bar
    for (const bool to : {true, false})
    {
        Engine e;
        e.init(44100.0);
        e.controls = clearly();
        e.controls.clear = ! to;
        e.controls.cycle = 4; // half a bar
        e.reset();
        play(e, in, 0.0);
        e.controls.protect = true;
        e.update();
        play(e, Stereo(44100), 8.0);
        e.controls.clear = to;
        e.update();
        const Stereo out = play(e, Stereo(88200), 10.0);
        for (int part = 0; part < 8; ++part)
        {
            const size_t from = static_cast<size_t>(part) * 11025 + 200;
            const double got = measure::tone(out.l, from, from + 10000, 220.5);
            CHECK(std::fabs(got - 0.5) < 0.03, "to %d, part %d: %.3f of it", to, part, got);
        }
    }
}
} // namespace

// --part N OF runs every OF-th of them, starting with the N-th. --only NAME runs those whose names begin with it.
int main(int argc, char** argv)
{
    const struct
    {
        const char* name;
        void (*run)();
    } all[] = {{"instructions", instructions}, {"delays", delays},     {"blocks", blocks},   {"processors", processors},
               {"stability", stability},       {"memory", memory},     {"laws", laws},       {"randomness", randomness},
               {"limiter", limiter},           {"mixing", mixing},     {"following", following}, {"nonsense 1", nonsense<0>}, {"nonsense 2", nonsense<1>}, {"nonsense 3", nonsense<2>},
               {"placing", placing},           {"formulas", formulas}, {"cores", cores},       {"bits", bits},     {"steps", steps},
               {"taps", taps}, {"rings", rings}, {"pitches", pitches}, {"formula core", formulaCore}, {"bounces", bounces},
               {"voices", voices},             {"replays", replays}, {"twins", twins}, {"endings", endings}, {"traces", traces}, {"before", before},
               {"loudness", loudness}, {"filter back", filterBack}, {"emptied", emptied}, {"other rate", otherRate}, {"cleared", cleared},
               {"noise floor", noiseFloor}, {"slow rates", slowRates},
               {"clear copies", clearCopies}, {"clear twins", clearTwins}, {"clear blocks", clearBlocks}, {"clear holds", clearHolds},
               {"clear speeds", clearSpeeds}, {"clear dirt", clearDirt}, {"clear carries", clearCarries}};
    int part = 1, parts = 1;
    if (argc > 3 && ! std::strcmp(argv[1], "--part"))
        part = std::atoi(argv[2]), parts = std::atoi(argv[3]);
    const char* const only = argc > 2 && ! std::strcmp(argv[1], "--only") ? argv[2] : "";
    int i = 0;
    for (const auto& t : all)
    {
        if (i++ % parts != part - 1 || std::strncmp(t.name, only, std::strlen(only)) != 0)
            continue;
        rng.seed(20261225); // the same numbers in any part
        const int before = failures;
        t.run();
        std::printf("%-16s %s\n", t.name, failures == before ? "passed" : "FAILED");
        std::fflush(stdout);
    }
    std::printf("%ld checks, %d failed\n", checks, failures);
    return failures != 0;
}
