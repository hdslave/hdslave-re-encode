// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
#include "banks.h"

#include "dsp/engine.h"
#include "programs.h"
#include "words.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <memory>
#include <strings.h>

namespace reencode
{

namespace
{
constexpr char kEnd[] = ".p8bank";
constexpr size_t kLargest = 1 << 20;
std::string folder;

// The text is `Key: value` with { } around groups. A value is a word in quotes or the rest of its line.
struct Reader
{
    const char* at;
    const char* const end;

    void space()
    {
        while (at < end && std::strchr(" \t\r\n,", *at) && *at != 0)
            ++at;
    }
    bool take(char c)
    {
        space();
        if (at == end || *at != c)
            return false;
        ++at;
        return true;
    }
    static std::string trimmed(const char* from, const char* to)
    {
        while (from < to && std::strchr(" \t\r", *from))
            ++from;
        while (to > from && std::strchr(" \t\r", to[-1]))
            --to;
        return {from, to};
    }
    // False where the group ends, or the text.
    bool key(std::string& name)
    {
        space();
        if (at == end || *at == '}')
            return false;
        const char* const from = at;
        while (at < end && *at != ':' && *at != '\n' && *at != '{' && *at != '}')
            ++at;
        if (at == end || *at != ':')
            return false;
        name = trimmed(from, at++);
        return true;
    }
    bool group()
    {
        const char* const from = at;
        if (take('{'))
            return true;
        at = from;
        return false;
    }
    std::string value()
    {
        while (at < end && (*at == ' ' || *at == '\t'))
            ++at;
        if (at < end && *at == '"')
        {
            std::string s;
            for (++at; at < end && *at != '"'; ++at)
            {
                if (*at == '\\' && at + 1 < end)
                    ++at;
                s += *at;
            }
            at += at < end;
            return s;
        }
        const char* const from = at;
        while (at < end && *at != '\n' && *at != '}')
            ++at;
        return trimmed(from, at);
    }
    // Over a value of any kind: a word, or a group with everything in it.
    bool skip(int deep = 0)
    {
        if (deep > 20)
            return false;
        if (! group())
        {
            value();
            return true;
        }
        std::string k;
        for (;;)
        {
            if (take('}'))
                return true;
            space();
            if (at == end)
                return false;
            const char* const from = at;
            if (*at == '"')
                value();
            else if (key(k))
            {
                if (! skip(deep + 1))
                    return false;
            }
            else if (at < end && *at == '{')
            {
                if (! skip(deep + 1))
                    return false;
            }
            else if (at == from) // a stray sign
                ++at;
        }
    }
};

bool numberIn(const std::string& s, double* v)
{
    const char* e = nullptr;
    return readNumber(s.c_str(), v, &e) && e != s.c_str();
}

struct Choice
{
    const char* name;
    int value;
};
template <size_t N> bool oneOf(const std::string& s, const Choice (&list)[N], double* v)
{
    for (const Choice& c : list)
        if (! strcasecmp(s.c_str(), c.name))
        {
            *v = c.value;
            return true;
        }
    return false;
}

// One value of a program. An unknown key is fine: it is of a version to come.
bool take(const std::string& key, const std::string& text, double* p, std::string& clock)
{
    static constexpr Choice kSwitch[] = {{"Off", 0}, {"On", 1}, {"false", 0}, {"true", 1}};
    static constexpr Choice kWhere[] = {{"Off", kPlaceOff}, {"Input", kPlaceIn}, {"Feedback", kPlaceFeedback}, {"Output", kPlaceOut}};
    static constexpr Choice kMode[] = {{"Off", kSyncOff}, {"Standard", kSyncStraight}, {"Dotted", kSyncDotted}, {"Triplets", kSyncTriplet}, {"Triplet", kSyncTriplet}};
    static constexpr Choice kOne[] = {{"NOP", kNop1}, {"AND", kAnd}, {"MUL", kMul}, {"OSC", kOsc}, {"RND", kRnd}, {"0", 0}, {"1", 1}, {"2", 2}, {"3", 3}, {"4", 4}};
    static constexpr Choice kTwo[] = {{"NOP", kNop2}, {"OR", kOr}, {"XOR", kXor}, {"MSK", kMsk}, {"SUB", kSub}, {"0", 0}, {"1", 1}, {"2", 2}, {"3", 3}, {"4", 4}};
    double v = 0.0;
    const auto byte = [&](int i) {
        char* e = nullptr;
        const long n = std::strtol(text.c_str(), &e, 0);
        if (e == text.c_str() || n < 0 || n > 255)
            return false;
        p[i] = static_cast<double>(n);
        return true;
    };
    if (key == "InputLevel" || key == "OutputLevel")
    {
        if (! numberIn(text, &v))
            return false;
        p[key == "InputLevel" ? iInput : iOutput] = levelKnob(v);
        return true;
    }
    if (key == "FeedbackAmount" || key == "Mix")
    {
        if (! numberIn(text, &v))
            return false;
        p[key == "Mix" ? iMix : iFeedback] = v / 100.0;
        return true;
    }
    if (key == "FilterFreq")
    {
        if (! std::strncmp(text.c_str(), "---", 3))
        {
            p[iFilter] = 0.0;
            return true;
        }
        return kParamTable[pFilter].fromText(text.c_str(), p + iFilter);
    }
    if (key == "ClockFreq")
    {
        clock = text;
        return true;
    }
    if (key == "SyncMode")
        return oneOf(text, kMode, p + iSync);
    if (key == "FilterPlacement")
        return oneOf(text, kWhere, p + iPlace);
    if (key == "Limiter")
        return oneOf(text, kSwitch, p + iLimiter);
    if (key == "FeedbackFlip")
        return oneOf(text, kSwitch, p + iFlip);
    if (key == "FeedbackInvert")
        return oneOf(text, kSwitch, p + iInvert);
    if (key == "Reverse")
        return oneOf(text, kSwitch, p + iReverse);
    if (key == "Operator1")
        return oneOf(text, kOne, p + iOp1);
    if (key == "Operator2")
        return oneOf(text, kTwo, p + iOp2);
    if (key == "Operand1.High" || key == "Operand1High")
        return byte(iHigh1);
    if (key == "Operand1.Low" || key == "Operand1Low")
        return byte(iLow1);
    if (key == "Operand2.High" || key == "Operand2High")
        return byte(iHigh2);
    if (key == "Operand2.Low" || key == "Operand2Low")
        return byte(iLow2);
    return true;
}

// With a sync mode it is the length of a cycle, 4/1 or 1/4D, else a frequency.
bool setClock(const std::string& text, double* p)
{
    if (text.empty())
        return true;
    if (static_cast<int>(p[iSync]) == kSyncOff)
        return text.find('/') != std::string::npos || kParamTable[pFreq].fromText(text.c_str(), p + iFreq);
    static const char* const kLengths[kCycles] = {"8/1", "4/1", "2/1", "1/1", "1/2", "1/4", "1/8"};
    std::string plain = text;
    while (! plain.empty() && (plain.back() < '0' || plain.back() > '9'))
        plain.pop_back();
    for (int i = 0; i < kCycles; ++i)
        if (plain == kLengths[i])
        {
            p[iCycle] = i;
            return true;
        }
    return false;
}

int programOf(const std::string& s)
{
    double v;
    return kParamTable[pProgram].fromText(s.c_str(), &v) ? static_cast<int>(v) : -1;
}
} // namespace

const char* parseBank(const std::string& text, BankFile& bank)
{
    for (int i = 0; i < kPrograms; ++i)
    {
        valuesOf(kBlank, bank.program[i]);
        std::snprintf(bank.name[i], kNameSize, "%s", kBlank.name);
    }
    bank.current = 0;
    Reader r{text.data(), text.data() + text.size()};
    std::string key;
    if (! r.key(key) || (key != "Permut8BankV1" && key != "Permut8BankV2") || ! r.take('{'))
        return "not a bank file";
    int found = 0;
    while (r.key(key))
    {
        if (key == "Current Program" || key == "CurrentProgram")
            bank.current = std::max(programOf(r.value()), 0);
        else if (key == "Firmware")
        {
            // A bank for the instructions of the original has an empty one, or none.
            if (! r.take('{'))
                return "the file is damaged";
            while (r.key(key))
            {
                Reader inside = r;
                if (key == "Code" && ! (inside.take('{') ? inside.take('}') : inside.value().empty()))
                    return "it needs its own firmware";
                if (! r.skip())
                    return "the file is damaged";
            }
            if (! r.take('}'))
                return "the file is damaged";
        }
        else if (key != "Programs")
        {
            if (! r.skip())
                return "the file is damaged";
        }
        else
        {
            if (! r.take('{'))
                return "the file is damaged";
            while (r.key(key))
            {
                const int i = programOf(key);
                if (i < 0 || ! r.take('{'))
                    return "the file is damaged";
                double* const p = bank.program[i];
                bank.name[i][0] = 0;
                std::string clock;
                while (r.key(key))
                {
                    if (r.group())
                        return "the file is damaged";
                    const std::string value = r.value();
                    if (key == "Name")
                    {
                        int n = 0;
                        for (const char c : value)
                            if (c >= 0x20 && c < 0x7f && n < kNameSize - 1)
                                bank.name[i][n++] = c;
                        bank.name[i][n] = 0;
                    }
                    else if (! take(key, value, p, clock))
                        return "a value is damaged";
                }
                if (! r.take('}'))
                    return "the file is damaged";
                if (! setClock(clock, p))
                    return "a value is damaged";
                for (int k = 0; k < kProgramValues; ++k)
                {
                    const ParamInfo& info = kParamTable[kInProgram[k]];
                    p[k] = std::min(std::max(p[k], info.min), info.max);
                }
                if (bank.name[i][0] == 0)
                    codeName(p, bank.name[i], kNameSize);
                ++found;
            }
            if (! r.take('}'))
                return "the file is damaged";
        }
    }
    if (! r.take('}'))
        return "the file is damaged";
    return found ? nullptr : "there are no programs in it";
}

void bankFolderBeside(const char* path)
{
    folder.clear();
    if (! path || path[std::strspn(path, "/")] == 0)
        return;
    std::string p = std::string("/") + path; // so that a relative path has a sign before its first name, too
    while (p.back() == '/')
        p.pop_back();
    size_t from = p.rfind('/');
    for (size_t i = 0; i < p.size(); ++i) // in any case: a stick knows no difference
        if (! strncasecmp(p.c_str() + i, "/Plugins/", 9))
            from = i;
    folder = p.substr(1, from) + "Presets/re-encode/";
}

const std::string& bankFolder() { return folder; }

std::vector<std::string> bankNames()
{
    std::vector<std::string> names;
    if (folder.empty())
        return names;
    DIR* const d = opendir(folder.c_str());
    if (! d)
        return names;
    while (const dirent* e = readdir(d))
    {
        std::string n = e->d_name;
        const size_t end = sizeof kEnd - 1;
        if (n.size() > end && n[0] != '.' && ! strcasecmp(n.c_str() + n.size() - end, kEnd) && names.size() < 500)
            names.push_back(n.substr(0, n.size() - end));
    }
    closedir(d);
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
        const int c = strcasecmp(a.c_str(), b.c_str());
        return c != 0 ? c < 0 : a < b;
    });
    return names;
}

const char* loadBank(const std::string& name, BankFile& bank)
{
    if (name.empty() || name.find('/') != std::string::npos)
        return "no such bank";
    std::unique_ptr<std::FILE, int (*)(std::FILE*)> f(std::fopen((folder + name + kEnd).c_str(), "rb"), std::fclose);
    if (! f)
    {
        std::string match;
        if (DIR* const d = opendir(folder.c_str()))
        {
            const size_t end = sizeof kEnd - 1;
            const size_t want = name.size() + end;
            while (const dirent* e = readdir(d))
            {
                const std::string n = e->d_name;
                if (n.size() != want || strcasecmp(n.c_str() + name.size(), kEnd) != 0)
                    continue;
                if (std::strncmp(n.c_str(), name.c_str(), name.size()) == 0)
                {
                    match = n;
                    break;
                }
                if (match.empty() && strncasecmp(n.c_str(), name.c_str(), name.size()) == 0)
                    match = n;
            }
            closedir(d);
        }
        if (! match.empty())
            f.reset(std::fopen((folder + match).c_str(), "rb"));
    }
    if (! f)
        return "no such bank";
    std::string text(kLargest + 1, '\0');
    text.resize(std::fread(&text[0], 1, text.size(), f.get()));
    if (std::ferror(f.get()))
        return "the file cannot be read";
    if (text.size() > kLargest)
        return "the file is too large";
    return parseBank(text, bank);
}

} // namespace reencode
