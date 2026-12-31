// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// Scenes for tools/cost.sh: without an argument their names, with one that scene, 64 frames at a time between two markers.
#include "dsp/engine.h"

#include <cstdio>
#include <cstring>
#include <random>

using namespace reencode;

extern "C" __attribute__((used, noinline)) void bench_begin() { __asm__ volatile("" ::: "memory"); }
extern "C" __attribute__((used, noinline)) void bench_end() { __asm__ volatile("" ::: "memory"); }

namespace
{
struct Scene
{
    const char* name;
    double clock;
    int one, two;
    void (*more)(Controls&);
    bool bounces = false; // one after the other
};
void all(Controls& c)
{
    c.limiter = true;
    c.filter = -0.3f;
    c.feedback = 0.9f;
    c.mix = 0.5f;
    c.input = 0.4f;
}
template <int kCore, int kWord = 0> void allOf(Controls& c)
{
    all(c);
    c.core = kCore;
    if (kWord)
    {
        c.high1 = c.high2 = kWord >> 8;
        c.low1 = c.low2 = kWord & 255;
    }
}
template <void (*kMore)(Controls&), bool Controls::* kSwitch> void with(Controls& c)
{
    kMore(c);
    c.*kSwitch = true;
}
// Short pieces at another speed in any cycle, echoes on both sides, and the filters around the memory
void cuts(Controls& c)
{
    all(c);
    c.core = kCut;
    c.high1 = 0xff;
    c.low1 = 0x0c;
    c.high2 = 0x30;
    c.low2 = 0;
    c.echo = 8;
    c.flip = true;
    c.duck = 0.5f;
    c.fall = 0.5f;
    c.splice = 0.5f;
    c.smooth = 0.9f;
    c.bass = 0.6f;
}
// The same in the memory with the host's sample rate, and what takes from it there
void clear(Controls& c)
{
    cuts(c);
    c.clear = true;
    c.low1 = 0x0e;
    c.high2 = 0x32;
    c.mutate = 0.5f;
    c.sync = kSyncStraight;
    c.cycle = 5;
}
void crushed(Controls& c)
{
    clear(c);
    c.bits = 5;
    c.rate = 0.4f;
    c.place = kPlaceFeedback;
}
void plainly(Controls& c) // nothing but an echo
{
    c.core = kCut;
    c.clear = true;
    c.sync = kSyncStraight;
    c.cycle = 3;
    c.echo = 8;
    c.feedback = 0.5f;
}
void round(Controls& c)
{
    all(c);
    c.duck = 0.5f;
    c.smooth = 0.9f;
    c.bass = 0.6f;
}
const Scene kScenes[] = {
    {"plain-44k", 44100.0, kNop1, kNop2, nullptr},
    {"plain-353k", 352800.0, kNop1, kNop2, nullptr},
    {"sub-44k", 44100.0, kNop1, kSub, nullptr},
    {"sub-176k", 176400.0, kNop1, kSub, nullptr},
    {"osc-sub-353k", 352800.0, kOsc, kSub, nullptr},
    {"rnd-sub-353k", 352800.0, kRnd, kSub, nullptr},
    {"rnd-msk-353k", 352800.0, kRnd, kMsk, nullptr},
    {"mul-xor-353k", 352800.0, kMul, kXor, nullptr},
    {"everything", 352800.0, kOsc, kSub, all},
    {"everything-44k", 44100.0, kOsc, kSub, all},
    {"protect", 352800.0, kOsc, kSub, with<all, &Controls::protect>},
    {"reverse", 352800.0, kOsc, kSub, with<all, &Controls::reverse>},
    {"bounce", 352800.0, kOsc, kSub, all, true},
    {"bit", 352800.0, 3, 3, allOf<kBit, 0x4567>},
    {"seq", 352800.0, 4, 4, allOf<kSeq, 0x5724>},
    {"tap", 352800.0, 3, 3, allOf<kTap, 0xffff>},
    {"tap-room", 352800.0, 4, 4, allOf<kTap, 0xffff>},
    {"rng", 352800.0, 1, 1, allOf<kRng>},
    {"rng-noise", 352800.0, 4, 2, allOf<kRng>},
    {"pit", 352800.0, 2, 1, allOf<kPit, 0x0cf4>},
    {"pit-duo", 352800.0, 3, 3, allOf<kPit, 0x0cf4>},
    {"pit-duo-reverse", 352800.0, 3, 3, with<allOf<kPit, 0x0cf4>, &Controls::reverse>},
    {"pit-duo-bounce", 352800.0, 3, 3, allOf<kPit, 0x0cf4>, true},
    {"vox", 352800.0, 1, 2, allOf<kVox, 0x1839>},
    {"vox-choir", 352800.0, 3, 4, allOf<kVox, 0x1839>},
    {"usr", 352800.0, 4, 4, allOf<kUsr>},
    {"usr-reverse", 352800.0, 4, 4, with<allOf<kUsr>, &Controls::reverse>},
    {"usr-bounce", 352800.0, 4, 4, allOf<kUsr>, true},
    {"everything-round", 352800.0, kOsc, kSub, round},
    {"cut", 352800.0, 4, 3, cuts},
    {"cut-44k", 44100.0, 4, 3, cuts},
    {"cut-16k", 16384.0, 4, 3, cuts},
    {"cut-bounce", 352800.0, 4, 3, cuts, true},
    {"clear-echo", 0.0, 0, 0, plainly},
    {"clear", 0.0, 4, 3, clear},
    {"clear-crushed", 0.0, 4, 3, crushed},
    {"clear-protect", 0.0, 4, 3, with<clear, &Controls::protect>},
    {"clear-bounce", 0.0, 4, 3, clear, true},
    {"song-353k", 0.0, kMul, kMsk,
     [](Controls& c) {
         c.sync = kSyncStraight;
         c.cycle = 6;
     }},
};
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        for (const Scene& s : kScenes)
            std::printf("%s ", s.name);
        std::printf("\n");
        return 0;
    }
#if defined(__arm__)
    unsigned mode; // as DriftOS's audio thread: tiny numbers are nought
    __asm__ volatile("vmrs %0, fpscr\n\torr %0, %0, #0x1000000\n\tvmsr fpscr, %0" : "=r"(mode));
#endif
    for (const Scene& s : kScenes)
    {
        if (std::strcmp(s.name, argv[1]) != 0)
            continue;
        static Engine e;
        e.init(44100.0);
        Controls& c = e.controls;
        c.one = s.one;
        c.two = s.two;
        c.high1 = 0x90;
        c.low1 = 0xa0;
        c.high2 = 0xb4;
        c.low2 = 0xa8;
        c.freq = static_cast<float>(clockKnob(s.clock));
        if (s.more)
            s.more(c);
        e.formula("t*(t>>9&a|t>>11&b)^n*(t>>5%7)+(n<<2)-(a*b>>3)"); // 47 characters at most
        e.reset();
        const bool protects = c.protect; // once there is something in the memory
        c.protect = false;
        std::mt19937 rng(1);
        float in[2][64], out[2][64];
        const double perFrame = 130.0 / 60.0 / 44100.0;
        for (int b = 0; b < 700; ++b)
        {
            for (int i = 0; i < 64; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    in[ch][i] = (static_cast<float>(rng() >> 8) / 8388608.0f - 1.0f) * 0.5f;
            if (b == 100 && protects)
            {
                c.protect = true;
                e.update();
            }
            if (b >= 100 && s.bounces)
            {
                if (e.bounced())
                    delete e.bouncedInto();
                if (! e.bouncing())
                    e.bounce(new Memory());
            }
            if (b >= 100)
                bench_begin();
            e.song(b * 64 * perFrame, perFrame, true);
            e.process(in[0], in[1], out[0], out[1], 64);
            if (b >= 100)
                bench_end();
        }
        std::printf("%.6f\n", static_cast<double>(out[0][63]));
        return 0;
    }
    return 2;
}
