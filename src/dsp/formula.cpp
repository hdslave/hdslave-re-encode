// SPDX-License-Identifier: MIT
#include "formula.h"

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
    if (*r.at == 0)
        return nullptr;
    r.inside(0);
    r.space();
    if (! r.wrong && *r.at != 0)
        r.wrong = *r.at == ')' ? "a ( is missing" : "not a formula";
    if (r.wrong)
        count_ = 0;
    return r.wrong;
}

void Formula::run(uint32_t t, uint32_t n, uint32_t a, uint32_t b, uint32_t* out) const
{
    uint32_t stack[kDeep + 1][kLanes];
    uint32_t(*top)[kLanes] = stack; // one above the last value
#define EACH(expr)                                                                                                     \
    for (int i = 0; i < kLanes; ++i)                                                                                   \
        x[i] = expr;                                                                                                   \
    break
    for (int s = 0; s < count_; ++s)
    {
        const Step step = step_[s];
        if (step.code <= kB)
        {
            uint32_t* const x = *top++;
            switch (step.code)
            {
            case kT: EACH(t + static_cast<uint32_t>(i));
            case kN: EACH(n);
            case kA: EACH(a);
            case kB: EACH(b);
            default: EACH(step.number);
            }
            continue;
        }
        if (step.code >= kMinus)
        {
            uint32_t* const x = top[-1];
            for (int i = 0; i < kLanes; ++i)
                x[i] = step.code == kMinus ? 0u - x[i] : ~x[i];
            continue;
        }
        --top;
        uint32_t* const x = top[-1];
        const uint32_t* const y = top[0];
        const auto whole = [](uint32_t v) { return static_cast<int32_t>(v); };
        switch (step.code)
        {
        case kAdd: EACH(x[i] + y[i]);
        case kTake: EACH(x[i] - y[i]);
        case kTimes: EACH(x[i] * y[i]);
        // Without a sign, and nothing by nothing is nothing.
        case kOver: EACH(y[i] ? x[i] / y[i] : 0);
        case kRest: EACH(y[i] ? x[i] % y[i] : 0);
        case kBoth: EACH(x[i] & y[i]);
        case kEither: EACH(x[i] | y[i]);
        case kOne: EACH(x[i] ^ y[i]);
        case kUp: EACH(x[i] << (y[i] & 31));
        case kDown: EACH(x[i] >> (y[i] & 31));
        case kLess: EACH(whole(x[i]) < whole(y[i]) ? 1 : 0);
        default: EACH(whole(x[i]) > whole(y[i]) ? 1 : 0);
        }
    }
#undef EACH
    if (count_ == 0)
        for (int i = 0; i < kLanes; ++i)
            out[i] = t + static_cast<uint32_t>(i);
    else
        std::memcpy(out, stack[0], sizeof stack[0]);
}

} // namespace reencode
