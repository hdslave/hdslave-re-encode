// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// What the numbers mean, in words: the names of the cores and of their operators, the comment beside an instruction, and
// the pages of the console's manual.
#pragma once

#include "params.h"

#include <cstddef>

namespace reencode
{

const char* coreName(int core);
const char* coreLine(int core); // what its instructions work on
// Slot 0 is the first instruction, 1 the second. Never null.
const char* opName(int core, int slot, int op);
const char* opLine(int core, int slot, int op);
int opOf(int core, int slot, const char* name); // -1: none is called that
// What a digit does in the cores that go by digits, or null.
const char* digitName(int core, int digit);
// What this instruction does now, of the values of a program (kInProgram) and the clock's speed in Hz.
void comment(const double* program, int slot, double clock, char* out, size_t size);

// How long the cycle is after `halves` halves: a note, or a time when the clock is free.
void partOfCycle(int sync, int cycle, double clock, int halves, char* out, size_t size);
// A name for a program from its instructions: "and:2000 sub:c0c8".
void codeName(const double* program, char* out, size_t size);

} // namespace reencode
