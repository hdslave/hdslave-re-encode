// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
#include "formula.h"

#include "simd.h"

#include <cstring>

namespace reencode
{

struct Formula::Reader
{
    Formula& f;
    const char* at;
    const char* wrong = nullptr;
    int deep = 0, work = 0, nested = 0;

    void space()
    {
        while (*at == ' ')
            ++at;
    }
    void add(Code code, uint32_t number = 0)
    {
        deep += code <= kB ? 1 : code >= kMinus ? 0 : -1; // a value more, one from one, or one from two
        work += code == kOver || code == kRest ? 8 : 1;
        if (deep > kDeep || work > kMostWork || f.count_ == kSteps)
            wrong = "too long";
        if (! wrong)
            f.step_[f.count_++] = {code, number};
    }
    void value()
    {
        space();
        const char c = *at;
        if (c >= '0' && c <= '9')
        {
            uint32_t n = 0;
            const bool hex = c == '0' && (at[1] | 0x20) == 'x';
            const char* const from = at += hex ? 2 : 0;
            for (;; ++at)
            {
                const char d = *at, low = static_cast<char>(d | 0x20);
                const int digit = d >= '0' && d <= '9' ? d - '0' : hex && low >= 'a' && low <= 'f' ? low - 'a' + 10 : -1;
                if (digit < 0)
                    break;
                n = n * (hex ? 16 : 10) + static_cast<uint32_t>(digit);
            }
            if (at == from)
                wrong = "0x and no digits";
            add(kNumber, n);
            return;
        }
        ++at;
        switch (c)
        {
        case 't': case 'T': add(kT); return;
        case 'n': case 'N': add(kN); return;
        case 'a': case 'A': add(kA); return;
        case 'b': case 'B': add(kB); return;
        case '-': inside(6); add(kMinus); return;
        case '~': inside(6); add(kNot); return;
        case '+': inside(6); return;
        case '(':
            inside(0);
            space();
            if (wrong)
                return;
            if (*at != ')')
                wrong = "a ) is missing";
            else
                ++at;
            return;
        case 0: --at; wrong = "it ends too early"; return;
        default: --at; wrong = "not a formula"; return;
        }
    }
    // An operator with its rank, 0 for none. | ^ & < << + *
    static int rank(const char* s, Code& code, int& length)
    {
        length = 1;
        switch (*s)
        {
        case '|': code = kEither; return 1;
        case '^': code = kOne; return 2;
        case '&': code = kBoth; return 3;
        case '<':
            if (s[1] == '<')
            {
                length = 2;
                code = kUp;
                return 5;
            }
            code = kLess;
            return 4;
        case '>':
            if (s[1] == '>')
            {
                length = 2;
                code = kDown;
                return 5;
            }
            code = kMore;
            return 4;
        case '+': code = kAdd; return 6;
        case '-': code = kTake; return 6;
        case '*': code = kTimes; return 7;
        case '/': code = kOver; return 7;
        case '%': code = kRest; return 7;
        default: return 0;
        }
    }
    void inside(int above)
    {
        if (++nested > 24)
            wrong = "too long";
        if (above == 6)
            value(); // of a sign: the value behind it and no more
        else
        {
            value();
            for (;;)
            {
                space();
                Code code = kNumber;
                int length = 1;
                const int here = wrong ? 0 : rank(at, code, length);
                if (here == 0 || here <= above)
                    break;
                at += length;
                binary(here);
                add(code);
            }
        }
        --nested;
    }
    // What stands on the right of an operator of this rank: everything that binds more tightly.
    void binary(int rankHere)
    {
        if (++nested > 24)
            wrong = "too long";
        if (! wrong)
            value();
        for (;;)
        {
            space();
            Code code = kNumber;
            int length = 1;
            const int here = wrong ? 0 : rank(at, code, length);
            if (here <= rankHere)
                break;
            at += length;
            binary(here);
            add(code);
        }
        --nested;
    }
};

const char* Formula::compile(const char* text)
{
    count_ = 0;
    Reader r{*this, text};
    r.space();
    if (*r.at != 0)
    {
        r.inside(0);
        r.space();
        if (! r.wrong && *r.at != 0)
            r.wrong = *r.at == ')' ? "a ( is missing" : "not a formula";
        if (r.wrong)
            count_ = 0;
    }
    plan();
    return r.wrong;
}

// Sorts out what is the same in all lanes.
void Formula::plan()
{
    works_ = wholes_ = 0;
    fresh_ = false;
    uint8_t stack[kDeep + 1]; // which one of same_, or kNone for a value of its own in each lane
    int deep = 0;
    const auto whole = [&](Code code, uint8_t x, uint8_t y, uint32_t number) {
        whole_[wholes_] = {code, x, y, number};
        return static_cast<uint8_t>(wholes_++);
    };
    for (int s = 0; s < count_; ++s)
    {
        const Step step = step_[s];
        if (step.code == kT)
        {
            work_[works_++] = {kT, false, kNone};
            stack[deep++] = kNone;
        }
        else if (step.code <= kB)
            stack[deep++] = whole(step.code, 0, 0, step.number);
        else if (step.code >= kMinus)
        {
            if (stack[deep - 1] != kNone)
                stack[deep - 1] = whole(step.code, stack[deep - 1], 0, 0);
            else
                work_[works_++] = {step.code, false, kNone};
        }
        else
        {
            --deep;
            const uint8_t x = stack[deep - 1], y = stack[deep];
            if (x != kNone && y != kNone)
                stack[deep - 1] = whole(step.code, x, y, 0);
            else
            {
                work_[works_++] = {step.code, x != kNone, x != kNone ? x : y};
                stack[deep - 1] = kNone;
            }
        }
    }
    answer_ = count_ ? stack[0] : kNone;
}

uint32_t Formula::one(Code code, uint32_t x, uint32_t y)
{
    switch (code)
    {
    case kAdd: return x + y;
    case kTake: return x - y;
    case kTimes: return x * y;
    // Without a sign, and nothing by nothing is nothing.
    case kOver: return y ? x / y : 0;
    case kRest: return y ? x % y : 0;
    case kBoth: return x & y;
    case kEither: return x | y;
    case kOne: return x ^ y;
    case kUp: return x << (y & 31);
    case kDown: return x >> (y & 31);
    case kLess: return static_cast<int32_t>(x) < static_cast<int32_t>(y) ? 1 : 0;
    case kMore: return static_cast<int32_t>(x) > static_cast<int32_t>(y) ? 1 : 0;
    case kMinus: return 0u - x;
    default: return ~x;
    }
}

REENCODE_NOINLINE void Formula::once(uint32_t n, uint32_t a, uint32_t b)
{
    of_[0] = n;
    of_[1] = a;
    of_[2] = b;
    fresh_ = true;
    for (int i = 0; i < wholes_; ++i)
    {
        const Same& w = whole_[i];
        uint32_t v = 0;
        switch (w.code)
        {
        case kNumber: v = w.number; break;
        case kN: v = n; break;
        case kA: v = a; break;
        case kB: v = b; break;
        default: v = one(w.code, same_[w.x], same_[w.y]); break;
        }
        same_[i] = v;
        // With 53 bits, x times this is never below x / v and never up to the next whole number, whatever 32 bits x has.
        share_[i] = v ? (1.0 / static_cast<double>(v)) * (1.0 + 1.0 / 4503599627370496.0) : 0.0;
    }
}

namespace
{
constexpr int kLanes = Formula::kLanes;
template <class F> REENCODE_INLINE void each(uint32_t* to, const uint32_t* x, const uint32_t* y, F f)
{
    for (int i = 0; i < kLanes; i += 4)
        put(to + i, f(fourAt(x + i), fourAt(y + i)));
}
template <class F> REENCODE_INLINE void eachSame(uint32_t* x, uint32_t y, F f)
{
    const U4 same = fourOf(y);
    for (int i = 0; i < kLanes; i += 4)
        put(x + i, f(fourAt(x + i), same));
}
// The SP-16's processor cannot divide whole numbers. Its 53 bits are enough for the whole part of any x / y of 32 bits: that
// is at least 1 / y away from the next whole number.
REENCODE_INLINE uint32_t quotient(uint32_t x, uint32_t y) { return y ? static_cast<uint32_t>(static_cast<double>(x) / static_cast<double>(y)) : 0; }
} // namespace

REENCODE_NOINLINE void Formula::run(uint32_t t, uint32_t n, uint32_t a, uint32_t b, uint32_t* out)
{
    alignas(16) static constexpr uint32_t kCount[kLanes] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    if (! fresh_ || of_[0] != n || of_[1] != a || of_[2] != b)
        once(n, a, b);
    if (works_ == 0)
    {
        for (int i = 0; i < kLanes; i += 4)
            put(out + i, count_ ? fourOf(same_[answer_]) : fourAt(kCount + i) + fourOf(t));
        return;
    }
    alignas(16) uint32_t stack[kDeep + 1][kLanes];
    uint32_t(*top)[kLanes] = stack; // one above the last value
    for (int s = 0; s < works_; ++s)
    {
        const Work work = work_[s];
        if (work.code == kT)
        {
            uint32_t* const x = *top++;
            for (int i = 0; i < kLanes; i += 4)
                put(x + i, fourAt(kCount + i) + fourOf(t));
            continue;
        }
        if (work.same != kNone && ! work.swapped)
        {
            uint32_t* const x = top[-1];
            const uint32_t y = same_[work.same];
            switch (work.code)
            {
            case kAdd: eachSame(x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v + w; }); break;
            case kTake: eachSame(x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v - w; }); break;
            case kTimes: eachSame(x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v * w; }); break;
            case kBoth: eachSame(x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v & w; }); break;
            case kEither: eachSame(x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v | w; }); break;
            case kOne: eachSame(x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v ^ w; }); break;
            case kUp: eachSame(x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v << w; }); break;
            case kDown: eachSame(x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v >> w; }); break;
            case kLess: eachSame(x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return less(v, w); }); break;
            case kMore: eachSame(x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return less(w, v); }); break;
            default: // a division
            {
                const double share = share_[work.same]; // 0 for a division by nothing, which gives nothing
                const uint32_t rest = work.code == kRest ? y : 0;
                for (int i = 0; i < kLanes; ++i)
                {
                    const auto q = static_cast<uint32_t>(static_cast<double>(x[i]) * share);
                    x[i] = rest ? x[i] - q * rest : q;
                }
            }
            }
            continue;
        }
        uint32_t* to = top[-1];
        const uint32_t *x = top[-1], *y = top[-1];
        alignas(16) uint32_t spread[kLanes];
        if (work.swapped)
        {
            for (int i = 0; i < kLanes; i += 4)
                put(spread + i, fourOf(same_[work.same]));
            x = spread;
        }
        else if (work.code < kMinus)
        {
            --top;
            to = top[-1];
            x = top[-1];
            y = top[0];
        }
        switch (work.code)
        {
        case kAdd: each(to, x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v + w; }); break;
        case kTake: each(to, x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v - w; }); break;
        case kTimes: each(to, x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v * w; }); break;
        case kBoth: each(to, x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v & w; }); break;
        case kEither: each(to, x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v | w; }); break;
        case kOne: each(to, x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v ^ w; }); break;
        case kUp: each(to, x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v << w; }); break;
        case kDown: each(to, x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return v >> w; }); break;
        case kLess: each(to, x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return less(v, w); }); break;
        case kMore: each(to, x, y, [](U4 v, U4 w) REENCODE_LAMBDA { return less(w, v); }); break;
        case kMinus: each(to, x, x, [](U4 v, U4) REENCODE_LAMBDA { return fourOf(0) - v; }); break;
        case kNot: each(to, x, x, [](U4 v, U4) REENCODE_LAMBDA { return v ^ fourOf(~0u); }); break;
        default:
            for (int i = 0; i < kLanes; ++i)
            {
                const uint32_t q = quotient(x[i], y[i]);
                to[i] = work.code == kOver ? q : y[i] ? x[i] - q * y[i] : 0;
            }
        }
    }
    std::memcpy(out, stack[0], sizeof stack[0]);
}

} // namespace reencode
