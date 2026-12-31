// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// The engine once more, without NEON, under another name: dsp_test.cpp compares the two.
#define REENCODE_SCALAR
#define reencode reencode_plain
#if defined(__GNUC__) && ! defined(__clang__)
#pragma GCC diagnostic ignored "-Wsubobject-linkage" // it takes the included file for a header
#endif
#include "dsp/clear.cpp"
#include "dsp/cores.cpp"
#include "dsp/engine.cpp"
#include "dsp/formula.cpp"

#include "plain_engine.h"

void plainRender(const void* controls, const char* formula, const float* inL, const float* inR, float* outL, float* outR, int n)
{
    static reencode_plain::Engine e;
    e.init(44100.0);
    std::memcpy(&e.controls, controls, sizeof e.controls);
    e.formula(formula);
    e.reset();
    e.process(inL, inR, outL, outR, n);
}

void plainBounce(const void* controls, const char* formula, const unsigned* from, unsigned* to)
{
    using namespace reencode_plain;
    static Engine e;
    e.init(44100.0);
    std::memcpy(&e.controls, controls, sizeof e.controls);
    e.formula(formula);
    e.reset();
    auto* const m = new Memory();
    std::copy(from, from + kFrames, m->frames);
    m->measure();
    delete e.exchange(m);
    e.update();
    e.bounce(new Memory());
    const float quiet[64] = {};
    float out[64];
    for (int i = 0; i < 600 && ! e.bounced(); ++i)
        e.process(quiet, quiet, out, out, 64);
    Memory* const got = e.bouncedInto();
    std::copy(got->frames, got->frames + kFrames, to);
    delete got;
}
