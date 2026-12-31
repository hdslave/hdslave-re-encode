// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// The programs that come with the plug-in: the first contents of its 30 places, and its bundled presets.
#pragma once

#include "params.h"

namespace reencode
{

struct Program
{
    const char* key; // projects may hold it: never change one
    const char* name;
    int core;
    double value[iText - iOp1]; // in the order of kInProgram, after the core
    const char* formula;
    double duck = 0.0, fall = 0.0, splice = 0.0, smooth = 0.0, bass = 0.0;
    int echo = 0, memory = 0, bits = kAllBits; // memory: 1 is the clear one
    double rate = 1.0, mutate = 0.0;
};
extern const Program kFactory[kPrograms];
extern const Program kBlank; // sound goes through the memory and nothing more
void valuesOf(const Program& program, double* values); // kProgramValues

} // namespace reencode
