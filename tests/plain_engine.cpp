// SPDX-License-Identifier: MIT
//
// The engine once more, without NEON, under another name: dsp_test.cpp compares the two.
#define REENCODE_SCALAR
#define reencode reencode_plain
#if defined(__GNUC__) && ! defined(__clang__)
#pragma GCC diagnostic ignored "-Wsubobject-linkage" // it takes the included file for a header
#endif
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
