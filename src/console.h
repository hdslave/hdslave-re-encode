// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// The console of the panel: a line that is typed, what it answered, and the commands. [main]
#pragma once

#include "params.h"

#include <cstdint>
#include <string>
#include <vector>

namespace reencode
{

class ReEncode;

class Console
{
  public:
    static constexpr int kColumns = 55;
    enum Tone : uint8_t
    {
        kAnswer,
        kTyped,
        kWrong
    };
    struct Line
    {
        char text[kColumns + 1];
        Tone tone;
    };

    explicit Console(ReEncode& plugin);
    void type(char c);
    void erase();
    void enter();
    void before(); // the last line that was entered, and then the ones ahead of it
    void start(const char* text); // in place of what is typed
    const char* typed() const { return typed_; }

    void run(const char* line);
    void say(Tone tone, const char* text); // over as many lines as it takes
    int count() const { return count_; }
    const Line& line(int fromEnd) const { return lines_[(next_ + kLines - 1 - fromEnd) % kLines]; }
    int answered() const { return answered_; } // how many lines the last command said
    uint32_t revision() const { return revision_; } // another with every change

  private:
    void add(Tone tone, const char* text, int size);
    void show();
    void manual(const char* about);
    const char* instruction(int slot, int op, const char* operand, double* program);
    bool parameter(const char* name, const char* value);

    ReEncode& plugin_;
    static constexpr int kLines = 64;
    Line lines_[kLines];
    int next_ = 0, count_ = 0, answered_ = 0;
    uint32_t revision_ = 1;
    char typed_[kColumns - 1] = {}; // two columns for the prompt
    std::vector<std::string> history_;
    size_t recall_ = 0;
    std::vector<std::string> banks_; // as `ls` listed them
};

} // namespace reencode
