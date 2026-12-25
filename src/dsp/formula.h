// SPDX-License-Identifier: MIT
//
// The formula of the USR core: whole numbers of 32 bits, with C's operators and their order.
//   t  the place of the clock, 0 .. 65535        n  how often it went round
//   a  the first instruction's sixteen bits      b  the second's
//   + - * / %   & | ^ ~   << >>   < >   ( )      numbers like 255 or 0xff
// It depends on nothing else, so it is worked out for sixteen ticks at a time.
#pragma once

#include <cstdint>

namespace reencode
{

class Formula
{
  public:
    static constexpr int kText = 48;  // with the zero at its end
    static constexpr int kLanes = 16; // ticks at a time

    // Null, or what is wrong with the text; then the formula is empty. Never allocates. An empty text is an empty formula.
    const char* compile(const char* text);
    bool empty() const { return count_ == 0; }
    // For the kLanes places that begin at `t`, a multiple of kLanes.
    void run(uint32_t t, uint32_t n, uint32_t a, uint32_t b, uint32_t* out) const;

  private:
    enum Code : uint8_t { kNumber, kT, kN, kA, kB, kAdd, kTake, kTimes, kOver, kRest, kBoth, kEither, kOne, kUp, kDown, kLess, kMore, kMinus, kNot };
    struct Step
    {
        Code code;
        uint32_t number;
    };
    struct Reader;
    static constexpr int kSteps = 40, kDeep = 8, kMostWork = 48; // a division counts as eight
    Step step_[kSteps];
    int count_ = 0;
};

} // namespace reencode
