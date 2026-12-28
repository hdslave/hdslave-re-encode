// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
#include "params.h"

#include "dsp/engine.h"
#include "words.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <strings.h>

namespace reencode
{

namespace
{
const char* const kSyncNames[] = {"Off", "Dotted", "Triplet", "Straight"};
const char* const kCycleNames[] = {"8/1", "4/1", "2/1", "1/1", "1/2", "1/4", "1/8"};
const char* const kPlaceNames[] = {"Off", "In", "Feedback", "Out"};
const char* const kNoteNames[] = {"Off", "Bits", "Freq", "Program", "Restart"};
const char* const kOffOn[] = {"Off", "On"};
const char* const kResetNames[] = {"Turn >", "< Turn"};

static_assert(std::size(kSyncNames) == static_cast<size_t>(kSyncs) && std::size(kCycleNames) == static_cast<size_t>(kCycles), "names");
static_assert(std::size(kPlaceNames) == static_cast<size_t>(kPlaces) && std::size(kNoteNames) == static_cast<size_t>(kNoteModes), "names");

struct Names
{
    const char* const* at;
    int count;
};
template <size_t N> constexpr Names names(const char* const (&list)[N]) { return {list, static_cast<int>(N)}; }

Names namesOf(uint32_t p)
{
    switch (p)
    {
    case pSync: return names(kSyncNames);
    case pCycle: return names(kCycleNames);
    case pPlace: return names(kPlaceNames);
    case pNotes: return names(kNoteNames);
    case pReset: return names(kResetNames);
    case pReverse:
    case pProtect:
    case pLimiter:
    case pFlip:
    case pInvert: return names(kOffOn);
    default: return {nullptr, 0};
    }
}

// The number at the start of a text, and what comes after it.
bool number(const char* text, double* out, const char** rest)
{
    const char* end = nullptr;
    if (! readNumber(text, out, &end) || end == text)
        return false;
    while (*end == ' ')
        ++end;
    *rest = end;
    return true;
}
bool numberOf(const char* unit, const char* text, double* out) // which may be left out
{
    const char* rest;
    return number(text, out, &rest) && (*rest == 0 || ! strcasecmp(rest, unit));
}
bool hertz(const char* text, double* out)
{
    if (numberOf("Hz", text, out))
        return true;
    if (! numberOf("k", text, out) && ! numberOf("kHz", text, out))
        return false;
    *out *= 1000.0;
    return true;
}
void hertzText(char* out, uint32_t size, const char* before, double hz)
{
    if (hz < 1000.0)
        std::snprintf(out, size, "%s%.0f Hz", before, hz);
    else
        std::snprintf(out, size, hz < 100000.0 ? "%s%.1f kHz" : "%s%.0f kHz", before, hz / 1000.0);
}

template <uint32_t p> void choiceToText(double v, char* out, uint32_t size)
{
    const char* text = choiceText(p, static_cast<int>(v + 0.5));
    std::snprintf(out, size, "%s", text ? text : "?");
}
template <uint32_t p> bool choiceFromText(const char* text, double* v)
{
    const Names n = namesOf(p);
    for (int i = 0; i < n.count; ++i)
        if (! strcasecmp(text, n.at[i]))
        {
            *v = i;
            return true;
        }
    const char* rest;
    return number(text, v, &rest) && *rest == 0;
}

// The names of the first core. ReEncode knows those of the others (textOf).
template <int slot> void opToText(double v, char* out, uint32_t size) { std::snprintf(out, size, "%s", opName(kCpu, slot, static_cast<int>(v + 0.5))); }
template <int slot> bool opFromText(const char* text, double* v)
{
    const int op = opOf(kCpu, slot, text);
    const char* rest;
    if (op >= 0)
        *v = op;
    return op >= 0 || (number(text, v, &rest) && *rest == 0);
}
void coreToText(double v, char* out, uint32_t size) { std::snprintf(out, size, "%s", coreName(static_cast<int>(v + 0.5))); }
bool coreFromText(const char* text, double* v)
{
    for (int i = 0; i < kCores; ++i)
        if (! strcasecmp(text, coreName(i)))
        {
            *v = i;
            return true;
        }
    const char* rest;
    return number(text, v, &rest) && *rest == 0;
}

void hexToText(double v, char* out, uint32_t size) { std::snprintf(out, size, "%02X", static_cast<unsigned>(v + 0.5) & 0xffu); }
bool hexFromText(const char* text, double* v)
{
    char* end = nullptr;
    const long n = std::strtol(text, &end, 16);
    if (end == text || *end != 0 || n < 0 || n > 255)
        return false;
    *v = static_cast<double>(n);
    return true;
}

void programToText(double v, char* out, uint32_t size)
{
    const int i = static_cast<int>(v + 0.5);
    std::snprintf(out, size, "%c%d", 'A' + i / 10, i % 10);
}
bool programFromText(const char* text, double* v)
{
    const int bank = (text[0] | 0x20) - 'a';
    if (bank < 0 || bank > 2 || text[1] < '0' || text[1] > '9' || text[2] != 0)
        return false;
    *v = bank * 10 + (text[1] - '0');
    return true;
}

void freqToText(double v, char* out, uint32_t size) { hertzText(out, size, "", clockHertz(v)); }
bool freqFromText(const char* text, double* v)
{
    if (! hertz(text, v) || *v < 0.0)
        return false;
    *v = clockKnob(*v);
    return true;
}

void levelToText(double v, char* out, uint32_t size)
{
    const double db = levelDecibels(v);
    std::snprintf(out, size, std::fabs(db) < 0.05 ? "0.0 dB" : "%+.1f dB", db);
}
bool levelFromText(const char* text, double* v)
{
    if (! numberOf("dB", text, v))
        return false;
    *v = levelKnob(*v);
    return true;
}

void filterToText(double v, char* out, uint32_t size)
{
    if (std::fabs(v) < static_cast<double>(kFilterDead))
        std::snprintf(out, size, "Off");
    else
        hertzText(out, size, v < 0.0 ? "LP " : "HP ", filterHertz(v));
}
bool filterFromText(const char* text, double* v)
{
    if (! strcasecmp(text, "off"))
    {
        *v = 0.0;
        return true;
    }
    const bool low = ! strncasecmp(text, "lp", 2), high = ! strncasecmp(text, "hp", 2);
    if (! (low || high) || ! hertz(text + 2, v) || *v <= 0.0)
        return false;
    const double k = std::log(*v / (low ? 40.0 : 20.0)) / std::log(600.0);
    *v = low ? std::fmin(k - 1.0, -0.005) : std::fmax(k, 0.005);
    return true;
}

void partToText(double v, char* out, uint32_t size) { std::snprintf(out, size, "%.0f %%", v * 100.0); }
bool partFromText(const char* text, double* v)
{
    if (! numberOf("%", text, v))
        return false;
    *v /= 100.0;
    return true;
}

constexpr uint32_t kSmooth = CLAP_PARAM_IS_AUTOMATABLE;
constexpr uint32_t kSteps = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_STEPPED;
constexpr uint32_t kList = kSteps | CLAP_PARAM_IS_ENUM;
#define CHOICES(p, name, count, def) {idOf(p), name, 0, (count) - 1, def, kList, choiceToText<p>, choiceFromText<p>}
#define TEXT {CLAP_INVALID_ID, "", 0, 281474976710655.0, 0, CLAP_PARAM_IS_STEPPED, nullptr, nullptr}
#define BYTE(p, name, def) {idOf(p), name, 0, 255, def, kSteps, hexToText, hexFromText}
} // namespace

// The defaults are the first program, Quarter Echo (programs.cpp).
const ParamInfo kParamTable[kValues] = {
    {idOf(pProgram), "Program", 0, kPrograms - 1, 0, kSteps, programToText, programFromText},
    {idOf(pCore), "Core", 0, kCores - 1, kCpu, kList, coreToText, coreFromText},
    {idOf(pOp1), "Operator 1", 0, kOperatorsOne - 1, kNop1, kList, opToText<0>, opFromText<0>},
    BYTE(pHigh1, "1 High", 0),
    BYTE(pLow1, "1 Low", 0),
    {idOf(pOp2), "Operator 2", 0, kOperatorsTwo - 1, kSub, kList, opToText<1>, opFromText<1>},
    BYTE(pHigh2, "2 High", 0xf0),
    BYTE(pLow2, "2 Low", 0xe8),
    {idOf(pFreq), "Freq", 0, 1, 0.5, kSmooth, freqToText, freqFromText},
    CHOICES(pSync, "Sync", kSyncs, kSyncStraight),
    CHOICES(pCycle, "Cycle", kCycles, 4),
    CHOICES(pReverse, "Reverse", 2, 0),
    CHOICES(pProtect, "Write Protect", 2, 0),
    CHOICES(pReset, "Reset", 2, 0),
    {idOf(pInput), "Input", -1, 1, 0.1, kSmooth, levelToText, levelFromText},
    CHOICES(pLimiter, "Limiter", 2, 1),
    {idOf(pFilter), "Filter", -1, 1, -0.38, kSmooth, filterToText, filterFromText},
    CHOICES(pPlace, "Filter Place", kPlaces, kPlaceFeedback),
    {idOf(pFeedback), "Feedback", 0, 1.1, 0.53, kSmooth, partToText, partFromText},
    CHOICES(pFlip, "Flip L/R", 2, 1),
    CHOICES(pInvert, "Invert", 2, 0),
    {idOf(pOutput), "Output", -1, 1, 0, kSmooth, levelToText, levelFromText},
    {idOf(pMix), "Mix", 0, 1, 0.37, kSmooth, partToText, partFromText},
    CHOICES(pNotes, "Notes", kNoteModes, kNotesOff),
    {idOf(pDuck), "Duck", 0, 1, 0.57, kSmooth, partToText, partFromText},
    TEXT, TEXT, TEXT, TEXT, TEXT, TEXT, TEXT, TEXT,
};

const uint32_t kInProgram[kProgramValues] = {pCore, pOp1,    pHigh1,    pLow1, pOp2,    pHigh2,  pLow2, pFreq,     pSync,     pCycle,
                                             pReverse, pInput, pLimiter, pFilter, pPlace, pFeedback, pFlip, pInvert, pOutput, pMix,
                                             pText, pText + 1, pText + 2, pText + 3, pText + 4, pText + 5, pText + 6, pText + 7, pDuck};

void textToValues(const char* text, double* eight)
{
    for (uint32_t w = 0; w < kTextWords; ++w)
    {
        uint64_t six = 0;
        for (int i = 0; i < 6; ++i)
        {
            const bool last = w == kTextWords - 1 && i == 5; // always a zero
            const auto c = static_cast<unsigned char>(last ? 0 : *text);
            six |= static_cast<uint64_t>(c) << (8 * i);
            text += c != 0;
        }
        eight[w] = static_cast<double>(six);
    }
}

void valuesToText(const double* eight, char* text)
{
    for (uint32_t w = 0; w < kTextWords; ++w)
    {
        const auto six = static_cast<uint64_t>(eight[w]);
        for (int i = 0; i < 6; ++i)
            *text++ = static_cast<char>(six >> (8 * i) & 0xff);
    }
    text[-1] = 0;
}

const char* choiceText(uint32_t param, int choice)
{
    const Names n = namesOf(param);
    return choice >= 0 && choice < n.count ? n.at[choice] : nullptr;
}

const RemotePage kPageTable[kPages] = {
    {"CODE", {idOf(pOp1), idOf(pHigh1), idOf(pLow1), idOf(pOp2), idOf(pHigh2), idOf(pLow2), idOf(pCore), idOf(pProtect)}},
    {"CLOCK", {idOf(pFreq), idOf(pSync), idOf(pCycle), idOf(pReverse), idOf(pProtect), idOf(pReset), idOf(pNotes), idOf(pProgram)}},
    {"SIGNAL", {idOf(pInput), idOf(pFilter), idOf(pPlace), idOf(pFeedback), idOf(pOutput), idOf(pMix), idOf(pLimiter), idOf(pFlip)}},
    {"BANK", {idOf(pProgram), idOf(pCore), idOf(pOp1), idOf(pOp2), idOf(pNotes), idOf(pMix), idOf(pInvert), idOf(pDuck)}},
};

} // namespace reencode
