// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
#include "words.h"

#include "dsp/engine.h"

#include <cmath>
#include <cstdio>
#include <strings.h>

namespace reencode
{

namespace
{
struct Op
{
    const char *name, *line;
};
struct Core
{
    const char *name, *line;
    Op op[2][5];
};
static_assert(kOperatorsOne == 5 && kOperatorsTwo == 5, "a table of five");
constexpr Op kNop = {"NOP", "does nothing"};

const Core kCore[kCores] = {
    {"CPU",
     "works on the address that is read",
     {{kNop,
       {"AND", "clears the set bits of the address: sound repeats in pieces. 2000 = eighths of the cycle"},
       {"MUL", "address times operand/0100: 0200 is double speed. 8000 added runs it backwards"},
       {"OSC", "swings the address. high byte: rate, 80 added puts the sides apart. low byte: depth"},
       {"RND", "wanders the address. high byte: rate, 80 added puts the sides apart. low byte: depth"}},
      {kNop,
       {"OR", "sets the set bits of the address: pieces are skipped, later ones repeat"},
       {"XOR", "flips the set bits of the address: pieces trade places. 1fff plays eighths backwards"},
       {"MSK", "high byte: one bit for each eighth in which instruction 1 works. low byte: delay"},
       {"SUB", "delay. high byte: left, low byte: right. from 80 up, 10 more is twice as long"}}}},
    {"BIT",
     "works on the 12 bits of each sample. digit 1 delays by sixteenths",
     {{kNop,
       {"AND", "clears the set bits of the sample. 800 is the sign, 001 the smallest step"},
       {"MUL", "sample times operand/100, and what does not fit wraps around"},
       {"ROL", "clears the set bits, which move one place to the left with every sixteenth"},
       {"RND", "flips the set bits at random"}},
      {kNop,
       {"OR", "sets the set bits of the sample. 800 turns everything negative: an octave up"},
       {"XOR", "flips the set bits of the sample. 400 and up fold it"},
       {"CRU", "digits 2 and 3: one bit for each eighth that is crushed. digit 4: bits that stay"},
       {"SUB", "takes the operand from the sample, and what does not fit wraps around"}}}},
    {"SEQ",
     "each digit is an eighth of the cycle. 0 thru 1 mute 2 back 3 half 4 double 5-7 roll 8-f play step 1-8",
     {{kNop, {"ALL", "steps 1-4 in every cycle"}, {"1:2", "steps 1-4 in every second cycle"}, {"1:4", "steps 1-4 in every fourth cycle"}, {"RND", "each of steps 1-4 half of the time"}},
      {kNop, {"ALL", "steps 5-8 in every cycle"}, {"1:2", "steps 5-8 in every second cycle"}, {"1:4", "steps 5-8 in every fourth cycle"}, {"RND", "each of steps 5-8 half of the time"}}}},
    {"TAP",
     "each bit is an echo: instruction 1 on the left, 2 on the right",
     {{kNop, {"16T", "left: a bit for each sixteenth of the cycle"}, {"32T", "left: a bit for each 32nd of the cycle"}, {"64T", "left: a bit for each 64th of the cycle"}, {"ROM", "left: sixteen reflections of a room"}},
      {kNop, {"16T", "right: a bit for each sixteenth of the cycle"}, {"32T", "right: a bit for each 32nd of the cycle"}, {"64T", "right: a bit for each 64th of the cycle"}, {"ROM", "right: sixteen reflections of a room"}}}},
    {"RNG",
     "multiplies the sound with oscillators",
     {{kNop,
       {"SIN", "sine ring. high byte: pitch in semitones, 80 added puts the sides apart. low byte: depth"},
       {"TRI", "triangle ring. high byte: pitch, 80 added puts the sides apart. low byte: depth"},
       {"SQR", "square ring. high byte: pitch, 80 added puts the sides apart. low byte: depth"},
       {"RND", "random steps. high byte: rate, 80 added puts the sides apart. low byte: depth"}},
      {kNop,
       {"RNG", "a second sine ring. high byte: pitch, low byte: depth"},
       {"FM", "bends the pitch of the first ring. high byte: pitch, low byte: how far"},
       {"TRM", "tremolo. high byte: rate, 80 added puts the sides apart. low byte: depth"},
       {"SUB", "delay. high byte: left, low byte: right"}}}},
    {"PIT",
     "shifts the pitch with two grains",
     {{kNop,
       {"BTH", "both sides. high byte: semitones, f4 is an octave down. low byte: 256ths of one"},
       {"L/R", "high byte: semitones on the left, low byte: on the right"},
       {"DUO", "two voices on both sides, high and low byte in semitones"},
       {"RND", "each grain takes the high or the low byte's semitones"}},
      {kNop,
       {"GRN", "high byte: length of a grain, low byte: delay"},
       {"REV", "grains run backwards. high byte: length, low byte: delay"},
       {"JIT", "high byte: length of a grain, low byte: how far they scatter"},
       {"SUB", "delay. high byte: left, low byte: right"}}}},
    {"VOX",
     "each digit is a mouth for an eighth of the cycle. 1 ah 2 ae 3 uh 4 aw 5 eh 6 er 7 ih 8 ee 9 oo a uu b l c m d n e s f sh",
     {{kNop, {"MAN", "a mouth, steps 1-4 in this operand"}, {"WMN", "a smaller mouth"}, {"CHD", "a child's mouth"}, {"GNT", "a giant's mouth"}},
      {kNop, {"BUZ", "a buzz at the clock's pitch speaks as loud as the sound. steps 5-8 in this operand"}, {"MIX", "the sound and the buzz speak"}, {"WHI", "a whisper as loud as the sound"}, {"OCT", "the buzz an octave down"}}}},
    {"USR",
     "a formula of t (address) n (cycle) a and b (operands). type = and the formula",
     {{kNop, {"ADR", "the formula is the address"}, {"DEL", "the formula is a delay"}, {"AMP", "the formula's low byte is the level"}, {"GEN", "the formula's low byte is the sound, as loud as what comes in"}},
      {kNop, {"OR", "sets the set bits of the address"}, {"XOR", "flips the set bits of the address"}, {"MSK", "high byte: one bit for each eighth in which the formula works. low byte: delay"}, {"SUB", "delay. high byte: left, low byte: right"}}}},
    {"CUT",
     "cuts the cycle into pieces, which repeat, trade places and turn, and echoes them",
     {{{"NOP", "cuts nothing"},
       {"ALL", "high byte: one bit for each eighth that is cut. low byte: what repeats, 80 = halves of the cycle, 04 = 64ths. its last digit's 1 2 3: loops of 3 5 7"},
       {"1:2", "the same in every second cycle"},
       {"1:4", "the same in every fourth cycle"},
       {"RND", "the same, each eighth half of the time"}},
      {{"FWD", "the pieces as they are. high byte: what trades places, 80 = halves of the cycle, 1 2 3 at its end: at 3/4 speed, at 3/2, a scratch. low byte: one bit for each eighth that is silent"},
       {"REV", "the pieces backwards. high byte: what trades places, low byte: silent eighths"},
       {"HLF", "the pieces at half speed. high byte: what trades places, low byte: silent eighths"},
       {"DBL", "the pieces twice at double speed. high byte: what trades places, low byte: silent eighths"},
       {"STP", "each piece slows down to a stop. high byte: what trades places, low byte: silent eighths"}}}},
};
const char* const kSteps[16] = {"thru", "mute", "back", "half", "dbl", "x2", "x4", "x8", "=1", "=2", "=3", "=4", "=5", "=6", "=7", "=8"};
const char* const kMouths[16] = {"-", "ah", "ae", "uh", "aw", "eh", "er", "ih", "ee", "oo", "uu", "l", "m", "n", "s", "sh"};

int whole(double v) { return static_cast<int>(v + 0.5); }

// Durations and frequencies in as few letters as they need.
struct Text
{
    char at[20];
};
struct Phrase
{
    char at[72]; // six lengths, each no longer than 32768.0s
};
Text time(double ticks, double clock)
{
    Text t;
    const double ms = clock > 1.0 ? ticks / clock * 1000.0 : 0.0;
    if (clock <= 1.0) // the song has not told its tempo yet
        std::snprintf(t.at, sizeof t.at, "%.0f ticks", ticks);
    else if (ms >= 9999.5)
        std::snprintf(t.at, sizeof t.at, "%.0fs", ms / 1000.0);
    else if (ms >= 999.5)
        std::snprintf(t.at, sizeof t.at, "%.2fs", ms / 1000.0);
    else
        std::snprintf(t.at, sizeof t.at, ms < 9.95 ? "%.1fms" : "%.0fms", ms);
    return t;
}
Text hertz(double hz)
{
    Text t;
    if (hz >= 999.5)
        std::snprintf(t.at, sizeof t.at, "%.1fkHz", hz / 1000.0);
    else
        std::snprintf(t.at, sizeof t.at, hz < 9.995 ? "%.2fHz" : hz < 99.95 ? "%.1fHz" : "%.0fHz", hz);
    return t;
}
Text often(double perTick, double clock)
{
    if (clock > 1.0)
        return hertz(perTick * clock);
    Text t;
    if (perTick > 0.0)
        std::snprintf(t.at, sizeof t.at, "1/%.0f ticks", 1.0 / perTick);
    else
        std::snprintf(t.at, sizeof t.at, "never");
    return t;
}
double delay(int byte) { return delayTicks(byte); }
// Eighths as a row: "12-4---8".
Text eighths(int bits)
{
    Text t;
    for (int i = 0; i < 8; ++i)
        t.at[i] = bits >> (7 - i) & 1 ? static_cast<char>('1' + i) : '-';
    t.at[8] = 0;
    return t;
}
int semitones(int byte)
{
    const int s = byte < 128 ? byte : byte - 256;
    return s > 36 ? 36 : s < -36 ? -36 : s;
}
// Set bits side by side, from the highest one down: a piece as long as the lowest of them says, and how many of those there
// are in a row.
struct Pieces
{
    int ticks, times;
};
Pieces pieces(int word)
{
    int high = 0;
    while (word >> (high + 1))
        ++high;
    int low = high;
    while (low > 0 && word >> (low - 1) & 1)
        --low;
    return {1 << low, 2 << (high - low)};
}
} // namespace

const char* coreName(int core) { return kCore[core].name; }
const char* coreLine(int core) { return kCore[core].line; }
const char* opName(int core, int slot, int op) { return kCore[core].op[slot][op].name; }
const char* opLine(int core, int slot, int op) { return kCore[core].op[slot][op].line; }

int opOf(int core, int slot, const char* name)
{
    for (int i = 0; i < 5; ++i)
        if (! strcasecmp(name, kCore[core].op[slot][i].name))
            return i;
    return -1;
}

const char* digitName(int core, int digit) { return core == kSeq ? kSteps[digit] : core == kVox ? kMouths[digit] : nullptr; }

// How long the cycle is after `halves` halves: a note, or a time when the clock is free.
void partOfCycle(int sync, int cycle, double clock, int halves, char* out, size_t size)
{
    const int whole = 3 - cycle - halves; // the power of two, in whole notes
    if (sync == kSyncOff)
    {
        const double ms = clock > 1.0 ? 1000.0 * kFrames / clock / (1 << halves) : 0.0;
        if (ms <= 0.0)
            std::snprintf(out, size, "-");
        else if (ms < 999.5)
            std::snprintf(out, size, "%.0fms", ms);
        else
            std::snprintf(out, size, "%.1fs", ms / 1000.0);
        return;
    }
    const char* const kind = sync == kSyncDotted ? "." : sync == kSyncTriplet ? "t" : "";
    if (whole >= 0)
        std::snprintf(out, size, "%d/1%s", 1 << whole, kind);
    else
        std::snprintf(out, size, whole <= -7 ? "%d%s" : "1/%d%s", 1 << -whole, kind); // that small, there is no room for more
}

void comment(const double* p, int slot, double clock, char* out, size_t size)
{
    const int core = whole(p[iCore]), op = whole(p[slot ? iOp2 : iOp1]);
    const int high = whole(p[slot ? iHigh2 : iHigh1]), low = whole(p[slot ? iLow2 : iLow1]), word = high << 8 | low;
    const auto say = [&](const char* format, auto... parts) {
        if constexpr (sizeof...(parts) == 0)
            std::snprintf(out, size, "%s", format);
        else
            std::snprintf(out, size, format, parts...);
    };
    if (core == kVox && whole(p[iOp1]) == 0)
    {
        static const char* const kSpeaks[] = {"off", "a buzz, no mouth", "the sound and a buzz, no mouth", "a whisper, no mouth", "a low buzz, no mouth"};
        return say("%s", slot ? kSpeaks[op] : "no mouth");
    }
    if (core == kCut)
    {
        // The bits of a byte from the top are half the cycle, a quarter and so on. The last two are something else.
        const auto parts = [&](int byte) {
            Phrase s;
            s.at[0] = 0;
            size_t n = 0;
            for (int i = 0; i < 6; ++i)
                if (byte >> (7 - i) & 1)
                {
                    char part[16];
                    partOfCycle(whole(p[iSync]), whole(p[iCycle]), clock, i + 1, part, sizeof part);
                    n += static_cast<size_t>(std::snprintf(s.at + n, sizeof s.at - n, "%s%s", n ? " " : "", part));
                }
            return s;
        };
        if (slot == 0)
        {
            static const char* const kWhen[] = {"", "", ", 1:2", ", 1:4", ", at random"};
            if (op == 0 || high == 0)
                return say("cuts nothing");
            const int odd = kOdd[low & 3], small = low & 0xfc & -(low & 0xfc);
            if (odd)
                return say("in %s%s loops of %d x %s", eighths(high).at, kWhen[op], odd, parts(small ? small : 0x20).at);
            return low ? say("in %s%s repeats %s", eighths(high).at, kWhen[op], parts(low).at) : say("in %s%s", eighths(high).at, kWhen[op]);
        }
        static const char* const kMoves[kMotions] = {"", "backwards", "half speed", "double speed", "stops", "3/4 speed", "3/2 speed", "scratches"};
        const int move = motionOf(op, static_cast<uint32_t>(high) << 8), swaps = high & 0xfc;
        Phrase trades = {{0}}, gaps = {{0}};
        if (swaps)
            std::snprintf(trades.at, sizeof trades.at, "%strades %s", move ? ", " : "", parts(swaps).at);
        if (low)
            std::snprintf(gaps.at, sizeof gaps.at, "%ssilent in %s", move || swaps ? ", " : "", eighths(low).at);
        return move || swaps || low ? say("%s%s%s", kMoves[move], trades.at, gaps.at) : say("as recorded");
    }
    if (op == 0 && core != kVox) // whose digits shape the mouth in any case
        return say("%s", core == kSeq || core == kTap ? "off" : "no operation");
    const bool second = slot == 1, address = core == kCpu || (core == kUsr && second);
    // Backwards, the place of the clock holds the oldest sound. Two cores go by the address, and what lies behind that is
    // still to come round. The others read in the direction the clock came from, and the grains never at its place.
    const auto late = [&](int byte) {
        const double by = delay(byte);
        return p[iReverse] < 0.5 || core == kPit ? by : address ? kFrames - by : byte ? by : static_cast<double>(kFrames);
    };
    if (second && op == kSub && core != kBit && core != kSeq && core != kTap && core != kVox)
        return say("delay %s | %s", time(late(high), clock).at, time(late(low), clock).at);
    if (address)
    {
        if (! second)
            switch (op)
            {
            case kAnd: return word ? say("repeats %s x%d", time(pieces(word).ticks, clock).at, pieces(word).times) : say("nothing is set");
            case kMul: return say("speed x%.3f%s", (word & 0x7fff) / 256.0, word & 0x8000 ? " backwards" : "");
            default:
            {
                const double rate = rateTicks(high & 0x7f) / 1048576.0;
                return say("%s %s, %s%s", op == kOsc ? "swings" : "wanders", often(rate, clock).at, time(delay(low), clock).at, high & 0x80 ? ", wide" : "");
            }
            }
        switch (op)
        {
        case kOr: return word ? say("holds %s x%d", time(pieces(word).ticks, clock).at, pieces(word).times) : say("nothing is set");
        case kXor:
        {
            const auto does = [&](int bits) {
                Phrase s;
                const bool lower = (bits & (bits + 1)) == 0; // all the bits below one
                std::snprintf(s.at, sizeof s.at, "%s %s", lower ? "backwards in" : "trades", time(lower ? bits + 1 : pieces(bits).ticks, clock).at);
                return s;
            };
            const int left = word & 0x7fff; // the top bit is for the right side only
            if (word == left)
                return word ? say("%s", does(word).at) : say("nothing is set");
            return left ? say("left %s, right %s", does(left).at, does(word).at) : say("right %s", does(word).at);
        }
        default: return low ? say("in %s, delay %s", eighths(high).at, time(late(low), clock).at) : say("in %s", eighths(high).at);
        }
    }
    const int apart = high >> 4;
    switch (core)
    {
    case kBit:
    {
        char late[32] = "";
        if (apart)
            std::snprintf(late, sizeof late, ", %s %s", second ? "right" : "left", time(apart * 4096, clock).at);
        const int bits = word & 0xfff;
        if (op == kMul && ! second)
            return say("level x%.2f, wraps%s", bits / 256.0, late);
        if (op == kMsk && second)
            return say("%d bits in %s%s", (bits & 15) > 11 ? 11 : bits & 15, eighths(bits >> 4).at, late);
        if (op == kSub && second)
            return say("minus %d of 2048, wraps%s", bits, late);
        static const char* const kDoes[2][5] = {{"", "clears", "", "clears, moving", "flips at random"}, {"", "sets", "flips", "", ""}};
        return say("%s %03x%s", kDoes[slot][op], static_cast<unsigned>(bits), late);
    }
    case kSeq:
    case kVox:
    {
        const char* const often = core == kVox ? "" : op == 2 ? "1:2 " : op == 3 ? "1:4 " : op == 4 ? "rnd " : "";
        return say("%s%s %s %s %s", often, digitName(core, high >> 4), digitName(core, high & 15), digitName(core, low >> 4), digitName(core, low & 15));
    }
    case kTap:
    {
        int n = 0;
        for (int w = word; w; w &= w - 1)
            ++n;
        if (op == 4)
            return say("%s: %d reflection%s", second ? "right" : "left", n, n == 1 ? "" : "s");
        return say("%s: %d echo%s, steps of %s", second ? "right" : "left", n, n == 1 ? "" : "es", time(8192 >> op, clock).at);
    }
    case kRng:
        return say("%s %s, %d%%%s", second ? (op == 1 ? "ring" : op == 2 ? "bends at" : "tremolo") : "ring", often(ringRate(high) / 4294967296.0, clock).at, whole(low / 2.55),
                   high & 0x80 && ! (second && op == 2) ? ", wide" : "");
    case kPit:
        if (second)
            return say("grains %s%s, %s %s", time(std::fmin(std::fmax(delay(high), 64.0), 8192.0), clock).at, op == 2 ? " backwards" : "", op == 3 ? "scatter" : "delay", time(delay(low), clock).at);
        if (op == 1)
            return say("%+.2f semitones", semitones(high) + low / 256.0);
        return say("%+d %s %+d semitones", semitones(high), op == 2 ? "|" : op == 3 ? "and" : "or", semitones(low));
    default: // the formula
        return say("a = %04x", static_cast<unsigned>(word));
    }
}

void codeName(const double* p, char* out, size_t size)
{
    const int core = whole(p[iCore]);
    char lower[2][4];
    unsigned word[2];
    for (int s = 0; s < 2; ++s)
    {
        std::snprintf(lower[s], sizeof lower[s], "%s", opName(core, s, whole(p[s ? iOp2 : iOp1])));
        for (char& c : lower[s])
            c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        word[s] = static_cast<unsigned>(whole(p[s ? iHigh2 : iHigh1]) << 8 | whole(p[s ? iLow2 : iLow1]));
    }
    std::snprintf(out, size, "%s:%04x %s:%04x", lower[0], word[0], lower[1], word[1]);
}

} // namespace reencode
