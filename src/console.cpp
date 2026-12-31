// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
#include "console.h"

#include "banks.h"
#include "dsp/engine.h"
#include "reencode.h"
#include "words.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <strings.h>

namespace reencode
{

namespace
{
int choice(double v) { return static_cast<int>(v + 0.5); }
void lower(char* s)
{
    for (; *s; ++s)
        if (*s >= 'A' && *s <= 'Z')
            *s = static_cast<char>(*s + 32);
}
int inProgram(uint32_t p)
{
    for (int k = 0; k < kProgramValues; ++k)
        if (kInProgram[k] == p)
            return k;
    return -1;
}
bool hex(const char* s, int* word)
{
    char* end = nullptr;
    const long n = std::strtol(s, &end, 16);
    *word = static_cast<int>(n);
    return end != s && *end == 0 && s[0] != '-' && s[0] != '+' && n >= 0 && n <= 0xffff;
}

struct Name
{
    const char* name;
    Param param;
};
constexpr Name kNames[] = {{"freq", pFreq},     {"sync", pSync},     {"cycle", pCycle},   {"rev", pReverse},  {"protect", pProtect},
                           {"in", pInput},      {"limit", pLimiter}, {"filter", pFilter}, {"place", pPlace},  {"fb", pFeedback},
                           {"flip", pFlip},     {"inv", pInvert},    {"out", pOutput},    {"mix", pMix},      {"keys", pNotes},
                           // as other pages have them
                           {"input", pInput},   {"output", pOutput}, {"amount", pFeedback}, {"feedback", pFeedback}, {"invert", pInvert},
                           {"reverse", pReverse}, {"limiter", pLimiter}, {"duck", pDuck},
                           {"fall", pFall},     {"splice", pSplice}, {"smooth", pSmooth}, {"bass", pBass},
                           {"echo", pEcho},     {"memory", pMemory}, {"bits", pBits},    {"rate", pRate},    {"mutate", pMutate}};
struct Key
{
    const char* name;
    ReEncode::Action action;
};
constexpr Key kKeys[] = {{"copy", ReEncode::kCopy},   {"paste", ReEncode::kPaste}, {"rnd", ReEncode::kRandom},   {"bits", ReEncode::kRandomBits},
                         {"clr", ReEncode::kClear},   {"undo", ReEncode::kUndo},   {"redo", ReEncode::kRedo},    {"bounce", ReEncode::kBounce},
                         {"wipe", ReEncode::kWipe}};
// What is typed for a control. In a list only a name counts: "cycle 4" could be 4/1, 1/4 or the fourth.
bool valueOf(uint32_t p, const char* text, double* v)
{
    if (! choiceText(p, 0))
        return kParamTable[p].fromText(text, v);
    if (p == pSync && ! strcasecmp(text, "free")) // as the panel has it
        text = choiceText(p, kSyncOff);
    if (p == pMemory && (! strcasecmp(text, "12bit") || ! strcasecmp(text, "12"))) // as "show" writes it
        text = choiceText(p, 0);
    const bool onOff = ! choiceText(p, 2);
    for (int i = 0; const char* name = choiceText(p, i); ++i)
        if (! strcasecmp(text, name) || (onOff && text[0] == '0' + i && ! text[1]))
        {
            *v = i;
            return true;
        }
    return false;
}
constexpr char kWho[] = "no such command. type help";
} // namespace

Console::Console(ReEncode& plugin) : plugin_(plugin)
{
    say(kAnswer, "re:encode " REENCODE_VERSION ". type help");
}

// ---- The line that is typed, and the lines above it -----------------------------------------------------------------

void Console::type(char c)
{
    const size_t n = std::strlen(typed_);
    if (n + 1 >= sizeof typed_)
        return;
    typed_[n] = c;
    typed_[n + 1] = 0;
    ++revision_;
}

void Console::erase()
{
    if (const size_t n = std::strlen(typed_))
        typed_[n - 1] = 0;
    ++revision_;
}

void Console::start(const char* text)
{
    std::snprintf(typed_, sizeof typed_, "%s", text);
    ++revision_;
}

void Console::enter()
{
    const std::string line = typed_;
    typed_[0] = 0;
    ++revision_;
    answered_ = 0;
    if (line.empty())
        return;
    if (history_.empty() || history_.back() != line)
        history_.push_back(line);
    if (history_.size() > 32)
        history_.erase(history_.begin());
    recall_ = history_.size();
    run(line.c_str());
}

void Console::before()
{
    if (history_.empty())
        return;
    recall_ = recall_ == 0 ? history_.size() - 1 : recall_ - 1;
    start(history_[recall_].c_str());
}

void Console::add(Tone tone, const char* text, int size)
{
    Line& l = lines_[next_];
    std::snprintf(l.text, sizeof l.text, "%.*s", size, text);
    l.tone = tone;
    next_ = (next_ + 1) % kLines;
    count_ = std::min(count_ + 1, kLines);
    ++answered_;
    ++revision_;
}

void Console::say(Tone tone, const char* text)
{
    while (*text)
    {
        int n = static_cast<int>(std::strlen(text));
        if (n > kColumns) // at the last space that fits
        {
            n = kColumns;
            while (n > 0 && text[n] != ' ')
                --n;
            if (n == 0)
                n = kColumns;
        }
        add(tone, text, n);
        text += n;
        while (*text == ' ')
            ++text;
    }
}

// ---- The commands ---------------------------------------------------------------------------------------------------

void Console::show()
{
    const ReEncode::Moment m = plugin_.now();
    const double* const p = m.value;
    const int core = choice(p[iCore]);
    const auto put = [&](std::string line) {
        lower(&line[0]);
        say(kAnswer, line.c_str());
    };
    const auto text = [&](InProgram k) {
        char t[24];
        kParamTable[kInProgram[k]].toText(p[k], t, sizeof t);
        std::string word = t;
        word.erase(std::remove(word.begin(), word.end(), ' '), word.end());
        return word;
    };
    const auto one = [&](int slot) {
        char word[8];
        std::snprintf(word, sizeof word, " %04x", static_cast<unsigned>(choice(p[slot ? iHigh2 : iHigh1]) << 8 | choice(p[slot ? iLow2 : iLow1])) & 0xffffu);
        return std::string("  ") + opName(core, slot, choice(p[slot ? iOp2 : iOp1])) + word;
    };
    put(std::string("core ") + coreName(core) + one(0) + one(1));
    if (p[iText] != 0.0)
    {
        char formula[kFormulaSize];
        valuesToText(p + iText, formula);
        say(kAnswer, (std::string("= ") + formula).c_str());
    }
    put((choice(p[iSync]) == kSyncOff ? "freq " + text(iFreq) : "sync " + text(iSync) + " cycle " + text(iCycle)) + " rev " + text(iReverse));
    put("in " + text(iInput) + " limit " + text(iLimiter) + " filter " + text(iFilter) + " place " + text(iPlace));
    put("fb " + text(iFeedback) + " flip " + text(iFlip) + " inv " + text(iInvert));
    put("out " + text(iOutput) + " mix " + text(iMix) + " duck " + text(iDuck));
    const std::string more = "bass " + text(iBass) + " smooth " + text(iSmooth);
    put(core == kCut ? "echo " + text(iEcho) + " fall " + text(iFall) + " splice " + text(iSplice) + " " + more : more);
    const std::string dirt = "bits " + text(iBits) + " rate " + text(iRate);
    put(core == kCut ? "memory " + text(iMemory) + " mutate " + text(iMutate) + " " + dirt : dirt);
}

void Console::manual(const char* about)
{
    char s[200];
    for (int core = 0; core < kCores; ++core)
        if (! strcasecmp(about, coreName(core)))
        {
            std::snprintf(s, sizeof s, "%s %s", coreName(core), coreLine(core));
            lower(s);
            say(kAnswer, s);
            for (int slot = 0; slot < 2; ++slot)
            {
                std::snprintf(s, sizeof s, "%d: %s %s %s %s %s", slot + 1, opName(core, slot, 0), opName(core, slot, 1), opName(core, slot, 2),
                              opName(core, slot, 3), opName(core, slot, 4));
                lower(s);
                say(kAnswer, s);
            }
            return;
        }
    // An operator: of the core that is chosen, or of the first that has it.
    bool found = false;
    for (int i = 0; i <= kCores && ! found; ++i)
    {
        const int core = i == 0 ? plugin_.core() : i - 1;
        for (int slot = 0; slot < 2; ++slot)
            if (const int op = opOf(core, slot, about); op >= 0)
            {
                std::snprintf(s, sizeof s, "%s %s %s", coreName(core), opName(core, slot, op), opLine(core, slot, op));
                lower(s);
                say(kAnswer, s);
                found = true;
            }
    }
    if (! found)
    {
        say(kAnswer, "man cpu bit seq tap rng pit vox usr cut: a core, its operators");
        say(kAnswer, "man and an operator: what it does");
    }
}

// Null, or what is wrong.
const char* Console::instruction(int slot, int op, const char* operand, double* p)
{
    int word;
    if (! hex(operand, &word))
        return "the operand is four digits, 0 to f";
    p[slot ? iOp2 : iOp1] = op;
    p[slot ? iHigh2 : iHigh1] = word >> 8;
    p[slot ? iLow2 : iLow1] = word & 255;
    return nullptr;
}

bool Console::parameter(const char* name, const char* value)
{
    for (const Name& n : kNames)
    {
        if (strcasecmp(name, n.name) != 0)
            continue;
        const ParamInfo& d = kParamTable[n.param];
        double v;
        if (! *value) // tells what it is
        {
            char s[64], t[32];
            d.toText(plugin_.value(n.param), t, sizeof t);
            std::snprintf(s, sizeof s, "%s %s", n.name, t);
            lower(s);
            say(kAnswer, s);
            return true;
        }
        if (! valueOf(n.param, value, &v))
        {
            std::string s = "not a value for ";
            s += n.name;
            if (choiceText(n.param, 0))
            {
                s += ". try";
                for (int i = 0; choiceText(n.param, i); ++i)
                    (s += ' ') += choiceText(n.param, i);
                lower(&s[0]);
            }
            say(kWrong, s.c_str());
            return true;
        }
        v = std::min(std::max(v, d.min), d.max);
        const int k = inProgram(n.param);
        if (k < 0)
        {
            double shown[kValues];
            plugin_.shown(shown);
            plugin_.edit(shown, n.param, v, PluginBase::Gesture::Single);
            return true;
        }
        const ReEncode::Moment here = plugin_.now();
        ReEncode::Moment m = here;
        m.value[k] = v;
        if (n.param == pFreq) // which only a free clock goes by, as the cycle does with the song
            m.value[iSync] = kSyncOff;
        else if (n.param == pCycle && choice(m.value[iSync]) == kSyncOff)
            m.value[iSync] = kSyncStraight;
        if (! plugin_.change(here, m))
            say(kWrong, "busy, try again");
        return true;
    }
    return false;
}

void Console::run(const char* line)
{
    {
        char echo[kColumns + 1];
        std::snprintf(echo, sizeof echo, "> %s", line);
        add(kTyped, echo, kColumns);
    }
    answered_ = 0;
    while (*line == ' ')
        ++line;
    if (*line == '=')
    {
        do
            ++line;
        while (*line == ' ');
        if (! *line) // tells what it is
        {
            char text[kFormulaSize], s[kFormulaSize + 2];
            valuesToText(plugin_.now().value + iText, text);
            std::snprintf(s, sizeof s, "= %s", text);
            return say(kAnswer, text[0] ? s : "no formula yet");
        }
        if (const char* wrong = plugin_.takeFormula(line))
            say(kWrong, wrong);
        return;
    }
    char copy[kColumns + 1];
    std::snprintf(copy, sizeof copy, "%s", line);
    char* word[8] = {};
    int words = 0;
    for (char* at = copy; *at && words < 8;)
    {
        while (*at == ' ')
            *at++ = 0;
        if (*at)
            word[words++] = at;
        while (*at && *at != ' ')
            ++at;
    }
    if (words == 0)
        return;
    const char* const rest = words > 1 ? line + (word[1] - copy) : "";
    const auto is = [&](const char* name) { return ! strcasecmp(word[0], name); };
    const auto shown = [&] {
        double v[kValues];
        plugin_.shown(v);
        return choice(v[pProgram]);
    };
    const auto go = [&](double program) {
        double v[kValues];
        plugin_.shown(v);
        plugin_.edit(v, pProgram, program, PluginBase::Gesture::Single);
        std::string s = plugin_.nameOf(static_cast<int>(program));
        lower(&s[0]);
        say(kAnswer, s.c_str());
    };

    if (is("help"))
    {
        say(kAnswer, "all 2208        an operator of the core and its operand");
        say(kAnswer, "2 fwd 2000      the same in the second row");
        say(kAnswer, "core bit        cut cpu bit seq tap rng pit vox usr");
        say(kAnswer, "= t*(t>>8&a)    a formula for usr, of t n a b");
        say(kAnswer, "mix 40          in out duck fb echo fall bass filter mutate ..");
        say(kAnswer, "memory clear    or 12bit. bits 8 and rate 9k take away from it");
        say(kAnswer, "man seq         man and a core or an operator");
        say(kAnswer, "go b3  name my sound  show  ls  load NAME");
        say(kAnswer, "rnd bits copy paste clr undo redo bounce wipe reset");
        return;
    }
    if (is("show"))
        return show();
    // MAN, MIX and REV are operators too. Four digits belong to an operator, and anything else to the word's other meaning.
    int digits;
    const bool instructs = words > 1 && std::strlen(word[1]) == 4 && hex(word[1], &digits) &&
                           (opOf(plugin_.core(), 0, word[0]) >= 0 || opOf(plugin_.core(), 1, word[0]) >= 0);
    if (is("man") && ! instructs)
        return manual(words > 1 ? word[1] : "");
    if (is("name"))
    {
        char name[kNameSize];
        std::snprintf(name, sizeof name, "%s", rest);
        if (! name[0]) // after what it does
            codeName(plugin_.now().value, name, sizeof name);
        plugin_.rename(name);
        return;
    }
    if (is("core"))
    {
        for (int core = 0; words == 2 && core < kCores; ++core)
            if (! strcasecmp(word[1], coreName(core)))
                return plugin_.takeCore(core);
        return say(kWrong, "core and one of cut cpu bit seq tap rng pit vox usr");
    }
    if (is("reset"))
    {
        double v[kValues];
        plugin_.shown(v);
        return plugin_.edit(v, pReset, v[pReset] > 0.5 ? 0.0 : 1.0, PluginBase::Gesture::Single);
    }
    if (is("ls"))
    {
        banks_ = bankNames();
        if (banks_.empty())
            return say(kAnswer, "no banks. they are .p8bank files in the folder Presets/re-encode of the stick");
        // The page has eight lines, of which one is this command. With more names than fit another says so.
        const size_t each = banks_.size() <= 7 ? 7 : 6;
        const size_t pages = (banks_.size() + each - 1) / each;
        size_t page = 1;
        if (words > 1)
        {
            char* end = nullptr;
            const long number = std::strtol(word[1], &end, 10);
            if (*end || number < 1 || number > static_cast<long>(pages))
                return say(kWrong, "there is no such page");
            page = static_cast<size_t>(number);
        }
        for (size_t i = (page - 1) * each; i < std::min(banks_.size(), page * each); ++i)
        {
            char s[kColumns + 1];
            std::snprintf(s, sizeof s, "%zu %s", i + 1, banks_[i].c_str());
            say(kAnswer, s);
        }
        if (pages > 1)
        {
            char s[kColumns + 1];
            std::snprintf(s, sizeof s, "page %zu of %zu. ls %zu for the %s", page, pages, page < pages ? page + 1 : size_t{1}, page < pages ? "next" : "first");
            say(kAnswer, s);
        }
        return;
    }
    if (is("load"))
    {
        // By its number in the list, or by how its name begins.
        if (banks_.empty())
            banks_ = bankNames();
        const std::string* bank = nullptr;
        char* end = nullptr;
        const long number = std::strtol(rest, &end, 10);
        if (end != rest && *end == 0 && number >= 1 && number <= static_cast<long>(banks_.size()))
            bank = &banks_[static_cast<size_t>(number) - 1];
        for (size_t i = 0; *rest && i < banks_.size() && ! bank; ++i)
            if (! strncasecmp(banks_[i].c_str(), rest, std::strlen(rest)))
                bank = &banks_[i];
        if (! bank)
            return say(kWrong, "no such bank. ls lists them");
        if (const char* wrong = plugin_.takeBank(*bank))
            return say(kWrong, wrong);
        std::string s = "30 programs of ";
        s += *bank;
        return say(kAnswer, s.c_str());
    }
    double program;
    if (is("go") && words == 2 && kParamTable[pProgram].fromText(word[1], &program))
        return go(program);
    if (words == 1 && kParamTable[pProgram].fromText(word[0], &program))
        return go(program);
    for (const Key& k : kKeys)
        if (words == 1 && is(k.name))
        {
            if (! plugin_.can(k.action, shown()))
                return say(kWrong, "there is nothing to do that with");
            return plugin_.press(k.action);
        }

    if (! instructs && parameter(word[0], rest))
        return;

    // Instructions: [1|2] operator operand, up to twice
    const int core = plugin_.core();
    const ReEncode::Moment here = plugin_.now();
    ReEncode::Moment m = here;
    for (int i = 0; i < words;)
    {
        int slot = -1;
        if ((! std::strcmp(word[i], "1") || ! std::strcmp(word[i], "2")) && i + 1 < words)
            slot = word[i++][0] - '1';
        if (slot < 0)
            slot = opOf(core, 0, word[i]) > 0 ? 0 : opOf(core, 1, word[i]) >= 0 ? 1 : 0;
        const int op = opOf(core, slot, word[i]);
        if (op < 0)
        {
            for (int other = 0; other < kCores; ++other)
                if (opOf(other, 0, word[i]) > 0 || opOf(other, 1, word[i]) > 0)
                {
                    char s[80];
                    std::snprintf(s, sizeof s, "%s is of the core %s. type core %s first", word[i], coreName(other), coreName(other));
                    lower(s);
                    return say(kWrong, s);
                }
            return say(kWrong, kWho);
        }
        ++i;
        if (i < words && opOf(core, 0, word[i]) < 0 && opOf(core, 1, word[i]) < 0)
        {
            if (const char* wrong = instruction(slot, op, word[i++], m.value))
                return say(kWrong, wrong);
        }
        else
            m.value[slot ? iOp2 : iOp1] = op;
    }
    if (! plugin_.change(here, m))
        return say(kWrong, "busy, try again");
    char s[96], c[72];
    for (int slot = 0; slot < 2; ++slot)
        if (choice(m.value[slot ? iOp2 : iOp1]) != 0)
        {
            comment(m.value, slot, static_cast<double>(plugin_.view().clock.load(std::memory_order_relaxed)), c, sizeof c);
            std::snprintf(s, sizeof s, "%d: %s", slot + 1, c);
            say(kAnswer, s);
        }
}

} // namespace reencode
