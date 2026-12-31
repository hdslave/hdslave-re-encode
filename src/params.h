// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// The parameters. Projects store a parameter's id, which is its place in this list plus one: add new ones at the end,
// and add new choices to the end of a list of choices.
#pragma once

#include "plugin_base.h"

#include <cstdint>

namespace reencode
{

enum Param : uint32_t
{
    pProgram, // first, so that values sent with it at the same frame change the new program and not the old one
    pCore,
    pOp1,
    pHigh1,
    pLow1,
    pOp2,
    pHigh2,
    pLow2,
    pFreq,
    pSync,
    pCycle,
    pReverse,
    pProtect,
    pReset,
    pInput,
    pLimiter,
    pFilter,
    pPlace,
    pFeedback,
    pFlip,
    pInvert,
    pOutput,
    pMix,
    pNotes,
    pDuck,
    pFall,
    pSplice,
    pSmooth,
    pBass,
    pEcho,
    pMemory,
    pBits,
    pRate,
    pMutate,
    kParams,
    // The formula of the USR core, six letters to a number. The host does not see these.
    pText = kParams,
    kTextWords = 8,
    kValues = kParams + kTextWords
};
constexpr clap_id idOf(Param p) { return p + 1; }

extern const ParamInfo kParamTable[kValues];

// What a program holds: everything but the choice of the program itself, WRITE PROTECT, RESET and what notes do.
enum InProgram
{
    iCore,
    iOp1,
    iHigh1,
    iLow1,
    iOp2,
    iHigh2,
    iLow2,
    iFreq,
    iSync,
    iCycle,
    iReverse,
    iInput,
    iLimiter,
    iFilter,
    iPlace,
    iFeedback,
    iFlip,
    iInvert,
    iOutput,
    iMix,
    iText,
    iDuck = iText + kTextWords, // from here on they are after the recording in a state: see writeMore()
    iFall,
    iSplice,
    iSmooth,
    iBass,
    iEcho,
    iMemory,
    iBits,
    iRate,
    iMutate,
    kProgramValues
};
extern const uint32_t kInProgram[kProgramValues];
double before(int k); // what a value is that an older state does not have: it does nothing
constexpr int kAllBits = 16;
constexpr int kPrograms = 30;
constexpr int kNameSize = 20; // of a program, with the zero at its end
constexpr int kFormulaSize = 6 * kTextWords; // likewise
void textToValues(const char* text, double* eight);
void valuesToText(const double* eight, char* text); // kFormulaSize

enum NoteMode
{
    kNotesOff,
    kNotesBits,    // a key flips a bit
    kNotesFreq,    // a key plays the clock, C3 as it is
    kNotesProgram, // a key takes a program
    kNotesRestart, // a key starts the memory from its beginning
    kNoteModes
};

// The text of a choice, or null when the parameter is not a list of choices.
const char* choiceText(uint32_t param, int choice);

// The encoder pages. The first four tabs of the panel open them.
enum Page
{
    kPagePlay,
    kPageSound,
    kPageClock,
    kPageBank,
    kPageCode,
    kPages
};
extern const RemotePage kPageTable[kPages];

} // namespace reencode
