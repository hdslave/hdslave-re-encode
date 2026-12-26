// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// The formula of the USR core: whole numbers of 32 bits, with C's operators and their order.
//   t  the place of the clock, 0 .. 65535        n  how often it went round
//   a  the first instruction's sixteen bits      b  the second's
//   + - * / %   & | ^ ~   << >>   < >   ( )      numbers like 255 or 0xff
// It depends on nothing else, so it is worked out for sixteen ticks at a time. What does not depend on t is worked out only
// when n, a or b changes.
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
    void run(uint32_t t, uint32_t n, uint32_t a, uint32_t b, uint32_t* out);

  private:
    enum Code : uint8_t { kNumber, kT, kN, kA, kB, kAdd, kTake, kTimes, kOver, kRest, kBoth, kEither, kOne, kUp, kDown, kLess, kMore, kMinus, kNot };
    struct Step // as it was read: numbers and operators, those last that are worked out last
    {
        Code code;
        uint32_t number;
    };
    // What is worked out in `run`: a value for each lane from two operands, of which one may be the same in all lanes.
    struct Work
    {
        Code code;
        bool swapped;  // the one that is the same comes first
        uint8_t same;  // which one of same_ that is, or kNone
    };
    struct Reader;
    static constexpr int kSteps = 40, kDeep = 8, kMostWork = 48; // a division counts as eight
    static constexpr uint8_t kNone = 255;
    void plan();
    void once(uint32_t n, uint32_t a, uint32_t b);
    static uint32_t one(Code code, uint32_t x, uint32_t y);
    Step step_[kSteps];
    int count_ = 0;
    Work work_[kSteps];
    int works_ = 0;
    // The parts that are the same in all lanes, each from two before it.
    struct Same
    {
        Code code;
        uint8_t x, y;
        uint32_t number;
    };
    Same whole_[kSteps];
    uint32_t same_[kSteps] = {};
    double share_[kSteps] = {}; // for a division by it: a little over one part in it
    int wholes_ = 0;
    uint8_t answer_ = kNone;    // where the formula is the same in all lanes: which one
    uint32_t of_[3] = {};       // n, a and b that same_ is for
    bool fresh_ = false;
};

} // namespace reencode
