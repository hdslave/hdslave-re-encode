// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
#include "reencode.h"

#include "plugins.h"
#include "words.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <thread>
#include <utility>

namespace reencode
{

namespace
{
const char* const kFeatures[] = {CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_STEREO,
                                 "hdslave:memory", nullptr};
constexpr int kRootKey = 60; // C3 on the SP-16: the lowest of its sixteen pads
} // namespace

const clap_plugin_descriptor_t kDescriptor = {
    CLAP_VERSION_INIT,
    "com.hdslave.re-encode",
    "re:encode",
    "hdslave",
    "https://github.com/hdslave",
    "",
    "",
    REENCODE_VERSION,
    "A 12-bit memory whose read address two instructions bend: echoes, stutters, scratches, pitch and ruin",
    kFeatures};

namespace
{
const PluginDef kDef = {&kDescriptor, kParamTable, kParams, kValues, kPageTable, kPages, true, 1};

ReEncode& self(const clap_plugin_t* p) { return *static_cast<ReEncode*>(PluginBase::from(p)); }
int choiceOf(double v) { return static_cast<int>(v + 0.5); }
void copyName(char* to, const char* from) { std::snprintf(to, kNameSize, "%s", from); }
// Where in a program a parameter is, or -1 for one that belongs to none.
int inProgram(uint32_t index)
{
    for (int k = 0; k < kProgramValues; ++k)
        if (kInProgram[k] == index)
            return k;
    return -1;
}
} // namespace

const clap_plugin_t* createPlugin(const clap_host_t* host)
{
    auto* p = new (std::nothrow) ReEncode(host);
    return p ? p->clapPlugin() : nullptr;
}

ReEncode::ReEncode(const clap_host_t* host) : PluginBase(host, kDef)
{
    for (int i = 0; i < kPrograms; ++i)
    {
        copyName(names_[i], kFactory[i].name);
        double v[kProgramValues];
        valuesOf(kFactory[i], v);
        for (int k = 0; k < kProgramValues; ++k)
            bank_[i][k].store(v[k], std::memory_order_relaxed);
    }
    for (uint32_t i = 0; i < kValues; ++i)
        apply(i, value(i));
    coreTold_ = core();
    made_ = true;
}

// ---- Parameters and programs ------------------------------------------------------------------------------------

void ReEncode::apply(uint32_t index, double value)
{
    if (index >= pText)
    {
        written_ = changed_ = true;
        return;
    }
    Controls& c = engine_.controls;
    const auto v = static_cast<float>(value);
    const int choice = choiceOf(value);
    switch (index)
    {
    case pProgram: changeProgram(choice); return;
    case pCore:
        c.core = choice;
        if (made_ && host_->request_callback) // not before the host has its plug-in
            host_->request_callback(host_); // onMain: the operators have other names
        break;
    case pOp1: c.one = choice; break;
    case pHigh1: c.high1 = choice; break;
    case pLow1: c.low1 = choice; break;
    case pOp2: c.two = choice; break;
    case pHigh2: c.high2 = choice; break;
    case pLow2: c.low2 = choice; break;
    case pFreq: c.freq = v; break;
    case pSync: c.sync = choice; break;
    case pCycle: c.cycle = choice; break;
    case pReverse: c.reverse = choice != 0; break;
    case pProtect: c.protect = choice != 0; break;
    case pReset:
        if (choice == resetSeen_)
            return;
        resetSeen_ = choice;
        if (ready_)
            engine_.restart(true);
        return;
    case pInput: c.input = v; break;
    case pLimiter: c.limiter = choice != 0; break;
    case pFilter: c.filter = v; break;
    case pPlace: c.place = choice; break;
    case pFeedback: c.feedback = v; break;
    case pFlip: c.flip = choice != 0; break;
    case pInvert: c.invert = choice != 0; break;
    case pOutput: c.output = v; break;
    case pMix: c.mix = v; break;
    case pDuck: c.duck = v; break;
    case pFall: c.fall = absOf(v) < 0.005f ? 0.0f : v; break;
    case pSplice: c.splice = v; break;
    case pSmooth: c.smooth = v; break;
    case pBass: c.bass = v < 0.005f ? 0.0f : v; break;
    case pEcho: c.echo = choice; break;
    case pMemory: c.clear = choice != 0; break;
    case pBits: c.bits = choice; break;
    case pRate: c.rate = v; break;
    case pMutate: c.mutate = v < 0.005f ? 0.0f : v; break;
    case pNotes: tune(); return;
    default: return;
    }
    changed_ = true;
}

// [audio] Once all that came together is there.
void ReEncode::compile()
{
    if (! written_)
        return;
    double words[kTextWords];
    char text[kFormulaSize];
    for (uint32_t w = 0; w < kTextWords; ++w)
        words[w] = heard(pText + w);
    valuesToText(words, text);
    engine_.formula(text);
    written_ = false;
}

void ReEncode::takeControls()
{
    compile();
    engine_.update();
    changed_ = false;
}

void ReEncode::changeProgram(int to)
{
    if (to == current_)
        return;
    cancelBounce();
    for (int k = 0; k < kProgramValues; ++k)
        bank_[current_][k].store(heard(kInProgram[k]), std::memory_order_relaxed);
    current_ = to;
    for (int k = 0; k < kProgramValues; ++k)
        setFromSound(kInProgram[k], bank_[to][k].load(std::memory_order_relaxed));
}

// The panel edited a program that no longer sounds.
bool ReEncode::keptElsewhere(int place, uint32_t index, double value)
{
    const int k = inProgram(index);
    if (k < 0 || place == current_)
        return false;
    bank_[place][k].store(value, std::memory_order_relaxed);
    return true;
}

void ReEncode::onAct(uint32_t what, void* with)
{
    switch (what)
    {
    case kActMemory:
    {
        auto* const fresh = static_cast<Memory*>(with);
        const uint32_t ticket = fresh->ticket;
        cancelBounce();
        Memory* old = engine_.exchange(fresh);
        if (! old) // never activated, so this is the main thread. The undo step waits for a memory: an empty one.
            old = new (std::nothrow) Memory();
        if (old)
            engine_.giveBack(old, ticket, true);
        changed_ = true;
        standing_ = false;
        host_->request_callback(host_);
        return;
    }
    case kActBounce: engine_.bounce(static_cast<Memory*>(with)); return;
    case kActNoBounce: cancelBounce(); return;
    default: break;
    }
    // A preset is one of the programs that come with the plug-in, back in its own place and chosen there. The others stay,
    // and the one that sounded so far keeps what it had become.
    cancelBounce();
    for (int k = 0; k < kProgramValues; ++k)
        bank_[current_][k].store(heard(kInProgram[k]), std::memory_order_relaxed);
    current_ = static_cast<int>(what);
    double v[kProgramValues];
    valuesOf(kFactory[what], v);
    takeOver(pProgram, what);
    for (int k = 0; k < kProgramValues; ++k)
    {
        bank_[what][k].store(v[k], std::memory_order_relaxed);
        takeOver(kInProgram[k], v[k]);
    }
}

void ReEncode::onActLost(uint32_t, void* with)
{
    if (auto* const m = static_cast<Memory*>(with))
        engine_.giveBack(m, m->ticket, false);
}

void ReEncode::cancelBounce()
{
    if (! engine_.bouncing())
        return;
    engine_.bounce(nullptr);
    host_->request_callback(host_);
}

// [audio] What was recorded plays from here on, as it is: that is one moment for whoever saves it.
void ReEncode::finishBounce()
{
    const Turn turn(*this);
    bounced_[0].store(current_, std::memory_order_relaxed);
    for (int i = 0; i < kBecome; ++i)
        bounced_[i + 1].store(heard(kInProgram[kBecomes[i]]), std::memory_order_relaxed);
    bounced_[kBecome + 1].store(heard(pProtect), std::memory_order_relaxed);
    Memory* const fresh = engine_.bouncedInto();
    const bool clear = engine_.clear(); // that memory belongs to CUT, which then has nothing to cut
    const uint32_t ticket = fresh->ticket;
    Memory* const old = engine_.exchange(fresh);
    setFromSound(pCore, clear ? kCut : kCpu);
    setFromSound(pOp1, kNop1);
    setFromSound(pOp2, kNop2);
    if (clear)
        for (const uint32_t p : {pHigh2, pLow2, pMutate}) // what trades places needs no cut to be silent or to change
            setFromSound(p, 0);
    setFromSound(pProtect, 1);
    changed_ = true;
    engine_.giveBack(old, ticket, true);
    screenChanged();
    host_->request_callback(host_);
}

void ReEncode::State::preset(int which)
{
    keep();
    value[pProgram] = which;
    valuesOf(kFactory[which], program[which]);
    for (int k = 0; k < kProgramValues; ++k)
        value[kInProgram[k]] = program[which][k];
}

// A state: its program is the one that sounds, with the values that came along, and nothing is stored.
void ReEncode::onLoaded(Load& load)
{
    auto& bank = static_cast<Bank&>(load);
    cancelBounce();
    for (int i = 0; i < kPrograms; ++i)
        for (int k = 0; k < kProgramValues; ++k)
            bank_[i][k].store(bank.program[i][k], std::memory_order_relaxed);
    current_ = choiceOf(bank.value[pProgram]);
    if (! bank.step) // or a RESET just before a bank would get lost
        resetSeen_ = choiceOf(bank.value[pReset]);
    if (bank.memory)
    {
        bank.old = engine_.exchange(bank.memory);
        bank.taken = true;
    }
    noted_.store(false, std::memory_order_release);
    changed_ = true;
    standing_ = false;
}

void ReEncode::State::keep()
{
    double* const p = program[choiceOf(value[pProgram])];
    for (int k = 0; k < kProgramValues; ++k)
        p[k] = value[kInProgram[k]];
}

void ReEncode::State::choose(int to)
{
    if (to == choiceOf(value[pProgram]))
        return;
    keep();
    value[pProgram] = to;
    for (int k = 0; k < kProgramValues; ++k)
        value[kInProgram[k]] = program[to][k];
}

void ReEncode::read(State& s) const
{
    moment(
        [&](const Load* load) {
            const auto* bank = static_cast<const Bank*>(load);
            for (uint32_t i = 0; i < kValues; ++i)
                s.value[i] = bank ? bank->value[i] : heard(i);
            for (int i = 0; i < kPrograms; ++i)
                for (int k = 0; k < kProgramValues; ++k)
                    s.program[i][k] = bank ? bank->program[i][k] : bank_[i][k].load(std::memory_order_relaxed);
            s.memory = bank && bank->memory ? bank->memory : engine_.memory();
            s.emptied = false;
        },
        [&](const ScreenEdit& e, bool current) { // the same that keptElsewhere() and onAct() will do
            const int k = e.type == kAct ? -1 : inProgram(e.index);
            if (e.type == kAct)
            {
                if (e.index < kPrograms)
                    s.preset(static_cast<int>(e.index));
                else if (e.index == kActMemory)
                {
                    s.memory = static_cast<const Memory*>(e.with);
                    s.emptied = false;
                }
            }
            else if (k >= 0 && e.place != choiceOf(s.value[pProgram]))
                s.program[e.place][k] = e.value;
            else if (current && e.index == pProgram)
                s.choose(choiceOf(e.value));
            else if (current)
            {
                s.emptied |= e.index == pReset && e.value != s.value[pReset] && s.value[pProtect] < 0.5;
                s.value[e.index] = e.value;
            }
        });
    s.keep();
}

// ---- The panel's actions ----------------------------------------------------------------------------------------

void ReEncode::copyProgram(const State& s, const char (*names)[kNameSize], int program, Moment& m)
{
    m.program = program;
    std::memcpy(m.value, s.program[program], sizeof m.value);
    copyName(m.name, names[program]);
}

ReEncode::Moment ReEncode::now() const
{
    State s;
    read(s);
    Moment m;
    copyProgram(s, names_, choiceOf(s.value[pProgram]), m);
    return m;
}

uint64_t ReEncode::diffMask(const Moment& a, const Moment& b)
{
    uint64_t mask = 0;
    for (int k = 0; k < kProgramValues; ++k)
        if (a.value[k] != b.value[k])
            mask |= uint64_t(1) << k;
    if (std::strcmp(a.name, b.name) != 0)
        mask |= Step::kNameBit;
    return mask;
}

void ReEncode::put(const Moment& here, const Moment& m, uint64_t mask)
{
    {
        const Together all(*this);
        for (int k = 0; k < kProgramValues; ++k)
            if ((mask >> k & 1) && here.value[k] != m.value[k])
                editFromScreen(kInProgram[k], m.value[k], Gesture::Single, here.program);
    }
    if ((mask & Step::kNameBit) != 0)
        copyName(names_[here.program], m.name);
    tellNames();
    markDirty();
    wake();
    screenChanged();
}

bool ReEncode::change(const Moment& here, const Moment& to)
{
    if (! roomFor(kProgramValues)) // all of it, or nothing
        return false;
    collect(); // the step of a bounce that has just ended comes first
    const uint64_t mask = diffMask(here, to);
    remember(here).mask = mask;
    put(here, to, mask);
    return true;
}

void ReEncode::rename(const char* name)
{
    collect();
    const Moment here = now();
    remember(here).mask = Step::kNameBit;
    copyName(names_[here.program], name);
    markDirty();
    screenChanged();
}

void ReEncode::edit(const double* shown, uint32_t index, double value, Gesture gesture)
{
    const int program = choiceOf(shown[pProgram]);
    const int k = inProgram(index);
    const bool begins = gesture == Gesture::Begin || gesture == Gesture::Single;
    if (k >= 0 && (begins || program != turned_)) // another program may have come under the finger
    {
        collect(); // as in change()
        Moment before;
        before.program = turned_ = program;
        for (int j = 0; j < kProgramValues; ++j)
            before.value[j] = shown[kInProgram[j]];
        copyName(before.name, names_[program]);
        remember(before).mask = uint64_t(1) << k;
    }
    editFromScreen(index, value, gesture, program);
    if (index == pCore || index == pProgram)
        tellNames();
}

int ReEncode::latest(const std::vector<Step>& list, int program)
{
    for (size_t i = list.size(); i-- > 0;)
        if (list[i].program == program || list[i].all)
            return static_cast<int>(i);
    return -1;
}

void ReEncode::trimSteps(std::vector<Step>& list, bool withMemory)
{
    constexpr size_t kMost = 64, kMostMemories = 4;
    if (withMemory)
    {
        size_t memories = 0;
        for (const Step& s : list)
            memories += s.ticket != 0;
        while (memories >= kMostMemories)
        {
            const auto it = std::find_if(list.begin(), list.end(), [](const Step& s) { return s.ticket != 0; });
            if (it == list.end())
                break;
            list.erase(it);
            --memories;
        }
    }
    while (list.size() >= kMost)
        list.erase(list.begin());
}

ReEncode::Step& ReEncode::remember(const Moment& before, bool withMemory)
{
    trimSteps(undo_, withMemory);
    const int here = before.program;
    redo_.erase(std::remove_if(redo_.begin(), redo_.end(), [here](const Step& s) { return s.program == here || s.all; }), redo_.end());
    undo_.emplace_back();
    static_cast<Moment&>(undo_.back()) = before;
    return undo_.back();
}

bool ReEncode::waiting() const
{
    const auto open = [](const Step& s) { return s.ticket != 0 && ! s.memory; };
    // Or for a project's memory to be taken, which another load would take the place of
    if (const auto* bank = static_cast<const Bank*>(untaken()); bank && bank->memory)
        return true;
    return std::any_of(undo_.begin(), undo_.end(), open) || std::any_of(redo_.begin(), redo_.end(), open);
}

bool ReEncode::can(Action a, int program) const
{
    switch (a)
    {
    case kPaste: return copied_.program >= 0;
    case kUndo: return latest(undo_, program) >= 0 && ! waiting();
    case kRedo: return latest(redo_, program) >= 0 && ! waiting();
    case kWipe: return ! waiting();
    default: return true;
    }
}

// `before` is the step that brings back the memory that plays now.
void ReEncode::playMemory(std::unique_ptr<Memory> memory, Step& before, bool protect)
{
    before.protect = value(pProtect);
    before.ticket = memory->ticket = ++tickets_;
    const Together all(*this);
    act(kActMemory, memory.release());
    if (protect != (before.protect > 0.5))
        editFromScreen(pProtect, protect ? 1 : 0, Gesture::Single);
}

std::unique_ptr<BankFile> ReEncode::everything() const
{
    auto bank = std::make_unique<BankFile>();
    State s;
    read(s);
    std::memcpy(bank->program, s.program, sizeof bank->program);
    std::memcpy(bank->name, names_, sizeof bank->name);
    bank->current = choiceOf(s.value[pProgram]);
    return bank;
}

// Every program at once. All else stays as it is.
void ReEncode::bringAll(const BankFile& file)
{
    State s;
    read(s);
    auto bank = std::make_unique<Bank>();
    bank->step = true;
    std::memcpy(bank->program, file.program, sizeof bank->program);
    std::memcpy(bank->name, file.name, sizeof bank->name);
    std::copy(std::begin(s.value), std::end(s.value), bank->value);
    bank->value[pProgram] = file.current;
    for (int k = 0; k < kProgramValues; ++k)
        bank->value[kInProgram[k]] = file.program[file.current][k];
    bring(std::move(bank));
    if (hostParams_)
        hostParams_->rescan(host_, CLAP_PARAM_RESCAN_VALUES);
    tellNames();
    markDirty();
    screenChanged();
}

const char* ReEncode::takeBank(const std::string& name)
{
    collect();
    auto file = std::make_unique<BankFile>();
    if (const char* wrong = loadBank(name, *file))
        return wrong;
    if (waiting())
        return "busy, try again";
    auto before = everything();
    Moment here = now();
    here.program = -1;
    remember(here).all = std::move(before);
    redo_.clear();
    bringAll(*file);
    return nullptr;
}

void ReEncode::goBack(bool undo, const Moment& now)
{
    std::vector<Step>&from = undo ? undo_ : redo_, &to = undo ? redo_ : undo_;
    Step here;
    static_cast<Moment&>(here) = now;
    const int i = latest(from, here.program);
    Step s = std::move(from[static_cast<size_t>(i)]);
    from.erase(from.begin() + i);
    if (s.all)
    {
        // What came after it belongs to programs that are gone now, except a recording that a wipe took.
        std::unique_ptr<Memory> restoreMem = std::move(s.memory);
        double restoreProtect = s.protect;
        if (! restoreMem)
            for (size_t j = static_cast<size_t>(i); j < from.size(); ++j)
                if (from[j].memory)
                {
                    restoreMem = std::move(from[j].memory);
                    restoreProtect = from[j].protect;
                    break;
                }
        from.erase(from.begin() + i, from.end());
        if (undo) // the steps before the bank stay
            to.clear();
        here.program = -1;
        here.all = everything();
        bringAll(*s.all);
        if (restoreMem)
            playMemory(std::move(restoreMem), here, restoreProtect > 0.5);
        trimSteps(to, here.ticket != 0);
        to.push_back(std::move(here));
        return;
    }
    here.mask = s.mask;
    const Together all(*this);
    if (s.memory)
        playMemory(std::move(s.memory), here, s.protect > 0.5);
    put(here, s, s.mask);
    trimSteps(to, here.ticket != 0);
    to.push_back(std::move(here));
}

// Instructions that let a core be heard at once.
namespace
{
struct Start
{
    int one, word1, two, word2;
};
constexpr Start kStart[kCores] = {
    {kAnd, 0x2000, kNop2, 0x0000}, // eighths twice
    {1, 0x001f, 2, 0x0200},        // a few bits less, and a fold
    {1, 0x0205, 1, 0x3096},        // a step of each kind
    {1, 0x1224, 1, 0x0949},        // echoes across
    {1, 0xb0c0, 0, 0x0000},        // a ring
    {1, 0xf400, 1, 0xb400},        // an octave down
    {1, 0x1839, 1, 0xa514},        // ah ee uh oo, uu eh ah aw
    {4, 0x0503, 0, 0x002a},        // the sound of a formula
    {1, 0x2220, 0, 0x0000},        // two eighths twice
};
constexpr char kStartFormula[] = "t*(t>>9&a|t>>11&b)";
} // namespace

void ReEncode::takeCore(int core)
{
    const Moment here = now();
    if (choiceOf(here.value[iCore]) == core)
        return;
    Moment m = here;
    const Start& s = kStart[core];
    m.value[iCore] = core;
    m.value[iOp1] = s.one;
    m.value[iHigh1] = s.word1 >> 8;
    m.value[iLow1] = s.word1 & 255;
    m.value[iOp2] = s.two;
    m.value[iHigh2] = s.word2 >> 8;
    m.value[iLow2] = s.word2 & 255;
    if (core == kUsr && m.value[iText] == 0.0)
        textToValues(kStartFormula, m.value + iText);
    change(here, m);
}

const char* ReEncode::takeFormula(const char* text)
{
    if (std::strlen(text) >= kFormulaSize)
        return "too long";
    Formula f;
    if (const char* wrong = f.compile(text))
        return wrong;
    const Moment here = now();
    Moment m = here;
    if (choiceOf(m.value[iCore]) != kUsr)
    {
        m.value[iCore] = kUsr;
        m.value[iOp1] = 4;
        m.value[iOp2] = kNop2;
    }
    textToValues(text, m.value + iText);
    return change(here, m) ? nullptr : "busy, try again";
}

void ReEncode::press(Action a)
{
    collect();
    const Moment here = now();
    if (! can(a, here.program) || ! roomFor(kProgramValues + 2)) // all of it, or nothing
        return;
    switch (a)
    {
    case kCopy: copied_ = here; screenChanged(); return;
    case kPaste: change(here, copied_); return;
    case kUndo:
    case kRedo: goBack(a == kUndo, here); return;
    case kBounce:
    {
        if (bounceTicket_ != 0)
        {
            act(kActNoBounce);
            return;
        }
        std::unique_ptr<Memory> into(new (std::nothrow) Memory());
        if (! into)
            return;
        bounceTicket_ = into->ticket = ++tickets_;
        act(kActBounce, into.release());
        return;
    }
    case kWipe:
    {
        std::unique_ptr<Memory> empty(new (std::nothrow) Memory());
        if (! empty)
            return;
        empty->measure();
        playMemory(std::move(empty), remember(here, true), value(pProtect) > 0.5);
        markDirty();
        return;
    }
    case kClear:
    {
        Moment m = here;
        valuesOf(kBlank, m.value);
        copyName(m.name, kBlank.name);
        change(here, m);
        return;
    }
    case kRandom:
    case kRandomBits:
    {
        // Any instructions of the same core, though not two that do nothing, with the levels, the filter and the clock as
        // they are.
        const auto seed = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
        uint64_t x = seed | 1;
        auto next = [&x](uint32_t n) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            return static_cast<double>((x >> 32) % n);
        };
        next(2);
        Moment m = here;
        const int core = choiceOf(m.value[iCore]);
        const auto pick = [&](std::initializer_list<int> list) { return static_cast<double>(list.begin()[static_cast<int>(next(static_cast<uint32_t>(list.size())))]); };
        if (core == kCut) // out of what sits well in a bar, and what comes more often than once is likelier
        {
            double* const v = m.value;
            do
            {
                v[iHigh1] = pick({0x11, 0x11, 0x01, 0x01, 0x22, 0x33, 0x0f, 0x03, 0x12, 0x2a, 0x55, 0x48, 0x7f, 0xff});
                v[iLow1] = pick({0x00, 0x20, 0x20, 0x10, 0x10, 0x18, 0x08, 0x0c, 0x30, 0x40, 0x60, 0x11, 0x11, 0x12, 0x09, 0x0a, 0x0b, 0x21});
                v[iHigh2] = pick({0x00, 0x00, 0x00, 0x20, 0x20, 0x10, 0x40, 0x60});
                v[iLow2] = pick({0x00, 0x00, 0x00, 0x00, 0x08, 0x02, 0x44});
                v[iLow2] = choiceOf(v[iLow2]) & ~choiceOf(v[iHigh1]);
                if (a == kRandom)
                {
                    v[iOp1] = pick({1, 1, 1, 1, 2, 3, 4});
                    const int move = static_cast<int>(pick({kForwards, kForwards, kForwards, kForwards, kBackwards, kBackwards, kHalf, kDouble, kStop, kSlow, kFast, kScratch}));
                    v[iOp2] = move < kSlow ? move : kForwards;
                    v[iHigh2] += move < kSlow ? 0 : move - kSlow + 1;
                    v[iMutate] = pick({0, 0, 25, 40, 60}) / 100.0;
                }
                else
                    v[iHigh2] += choiceOf(here.value[iHigh2]) & 3;
            } while (v[iLow1] == 0.0 && v[iHigh2] == 0.0 && v[iOp2] == kForwards);
            if (v[iOp1] == 0.0)
                v[iOp1] = 1;
            codeName(m.value, m.name, sizeof m.name);
            change(here, m);
            return;
        }
        if (a == kRandom)
            do
            {
                m.value[iOp1] = next(kOperatorsOne);
                m.value[iOp2] = next(kOperatorsTwo);
            } while (m.value[iOp1] == kNop1 && (m.value[iOp2] == kNop2 || (core == kCpu && m.value[iOp2] == kMsk) || core == kUsr || core == kPit || core == kVox));
        // Bits for masks: a few. Bytes for the others: any, the longer half more often.
        auto bits = [&] { return static_cast<double>((1 << static_cast<int>(next(8))) | (next(2) > 0 ? 1 << static_cast<int>(next(8)) : 0)); };
        auto byte = [&] { return next(3) > 0 ? 128 + next(128) : next(256); };
        const int one = choiceOf(m.value[iOp1]), two = choiceOf(m.value[iOp2]);
        double* const v = m.value;
        if (core == kCpu)
        {
            v[iHigh1] = one == kAnd ? bits() : one == kMul ? next(4) + (next(4) > 0 ? 0 : 128) : one == kNop1 ? 0 : next(256);
            v[iLow1] = one == kAnd ? (next(2) > 0 ? 0 : bits()) : one == kNop1 ? 0 : byte();
            v[iHigh2] = two == kOr || two == kXor || two == kMsk ? bits() : two == kNop2 ? 0 : byte();
            v[iLow2] = two == kOr || two == kXor ? (next(2) > 0 ? 0 : bits()) : two == kNop2 ? 0 : next(2) > 0 ? v[iHigh2] : byte();
        }
        else if (core == kPit) // an octave and a half each way
        {
            const auto semitones = [&] { return static_cast<double>((static_cast<int>(next(37)) - 18) & 255); };
            v[iHigh1] = semitones();
            v[iLow1] = one == 1 ? 0 : semitones();
            v[iHigh2] = 160 + next(48);
            v[iLow2] = next(2) > 0 ? 0 : byte();
        }
        else if (core == kBit)
        {
            v[iHigh1] = next(16) + (next(3) > 0 ? 0 : 16 * next(16));
            v[iLow1] = next(256);
            v[iHigh2] = two == 3 ? next(16) : next(8);
            v[iLow2] = next(256);
        }
        else
            for (const int i : {iHigh1, iLow1, iHigh2, iLow2})
                v[i] = next(256);
        codeName(m.value, m.name, sizeof m.name);
        change(here, m);
        return;
    }
    default: return;
    }
}

void ReEncode::collect()
{
    for (Memory* m = engine_.returned(); m;)
    {
        std::unique_ptr<Memory> back(std::exchange(m, m->next));
        if (back->ticket == bounceTicket_)
        {
            bounceTicket_ = 0;
            screenChanged();
            if (! back->played)
                continue;
            // The recording took its place. UNDO knows the way back.
            State s;
            read(s);
            Moment before;
            copyProgram(s, names_, bounced_[0].load(std::memory_order_relaxed), before);
            for (int i = 0; i < kBecome; ++i)
                before.value[kBecomes[i]] = bounced_[i + 1].load(std::memory_order_relaxed);
            Step& step = remember(before, true);
            for (const int k : kBecomes)
                step.mask |= uint64_t(1) << k;
            step.protect = bounced_[kBecome + 1].load(std::memory_order_relaxed);
            step.ticket = back->ticket;
            step.memory = std::move(back);
            markDirty();
            screen_.bounced();
            continue;
        }
        for (std::vector<Step>* list : {&undo_, &redo_})
            for (Step& s : *list)
                if (back && s.ticket == back->ticket && back->played)
                    s.memory = std::move(back);
    }
}

void ReEncode::onMain()
{
    collect();
    if (noted_.exchange(false, std::memory_order_acquire))
        markDirty();
    tellNames();
}

// The host shows other names for the operators from here on.
void ReEncode::tellNames()
{
    const int now = core();
    if (now == coreTold_)
        return;
    coreTold_ = now;
    if (hostParams_)
        hostParams_->rescan(host_, CLAP_PARAM_RESCAN_TEXT);
    screenChanged();
}

bool ReEncode::textOf(uint32_t index, double v, char* out, uint32_t size) const
{
    if (index != pOp1 && index != pOp2)
        return false;
    std::snprintf(out, size, "%s", opName(core(), index == pOp2, std::min(std::max(choiceOf(v), 0), 4)));
    return true;
}

bool ReEncode::valueOf(uint32_t index, const char* text, double* v) const
{
    if (index != pOp1 && index != pOp2)
        return false;
    const int op = opOf(core(), index == pOp2, text);
    if (op < 0)
        return false;
    *v = op;
    return true;
}

void ReEncode::screenOpen(bool open)
{
    screenOpen_.store(open, std::memory_order_relaxed);
    screenRendered(); // a request made while the page was closed must not block the next one
}

// ---- Processing -------------------------------------------------------------------------------------------------

bool ReEncode::onActivate(double sampleRate)
{
    hostTail_ = static_cast<const clap_host_tail_t*>(host_->get_extension(host_, CLAP_EXT_TAIL));
    for (uint32_t i = 0; i < kValues; ++i)
        apply(i, heard(i));
    compile();
    if (! ready_ || readyRate_ != sampleRate)
    {
        ready_ = engine_.init(sampleRate);
        readyRate_ = sampleRate;
    }
    else
        engine_.reset();
    tailTold_ = engine_.tail();
    changed_ = false;
    heldCount_ = 0;
    std::memset(bend_, 0, sizeof bend_);
    tune();
    quietBlocks_ = 0;
    standing_ = false;
    return ready_;
}

void ReEncode::onReset()
{
    engine_.reset();
    heldCount_ = 0;
    std::memset(bend_, 0, sizeof bend_);
    tune();
    standing_ = false;
}

clap_process_status ReEncode::onProcess(const clap_process_t* p)
{
    if (p->audio_outputs_count < 1 || ! p->audio_outputs[0].data32 || p->audio_outputs[0].channel_count < 1 ||
        ! p->audio_outputs[0].data32[0])
    {
        if (const clap_input_events_t* in = p->in_events)
            for (uint32_t i = 0, n = in->size(in); i < n; ++i)
                event(in->get(in, i), p->out_events);
        return CLAP_PROCESS_ERROR;
    }
    p->audio_outputs[0].constant_mask = 0;
    const uint32_t frames = p->frames_count;

    // An input that is missing is silent; one channel feeds both sides.
    static constexpr float kSilence[kChunk] = {};
    const float *inL = nullptr, *inR = nullptr;
    if (p->audio_inputs_count > 0 && p->audio_inputs[0].data32 && p->audio_inputs[0].channel_count > 0 && p->audio_inputs[0].data32[0])
    {
        inL = inR = p->audio_inputs[0].data32[0];
        if (p->audio_inputs[0].channel_count > 1 && p->audio_inputs[0].data32[1])
            inR = p->audio_inputs[0].data32[1];
    }
    float spare[kChunk];
    float* const outL = p->audio_outputs[0].data32[0];
    const bool stereo = p->audio_outputs[0].channel_count > 1 && p->audio_outputs[0].data32[1];
    float* const outR = stereo ? p->audio_outputs[0].data32[1] : nullptr;

    double beat = 0.0, perFrame = 2.0 / sampleRate_;
    bool playing = false;
    if (const clap_event_transport_t* t = p->transport)
    {
        if ((t->flags & CLAP_TRANSPORT_HAS_TEMPO) && t->tempo > 0.0 && t->tempo < 1.0e5)
            perFrame = t->tempo / (60.0 * sampleRate_);
        if (t->flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE)
        {
            beat = static_cast<double>(t->song_pos_beats) / static_cast<double>(CLAP_BEATTIME_FACTOR);
            playing = (t->flags & CLAP_TRANSPORT_IS_PLAYING) != 0;
        }
    }
    slices(
        p,
        [&](uint32_t from, uint32_t to) {
            while (from < to)
            {
                while (standing_ && from < to)
                {
                    if (inL && (std::fabs(inL[from]) > kSilent || std::fabs(inR[from]) > kSilent))
                    {
                        compile();
                        engine_.reset(); // the same start, however the host cut the silence before it
                        changed_ = false;
                        standing_ = false;
                    }
                    else
                    {
                        outL[from] = 0.0f;
                        if (outR)
                            outR[from] = 0.0f;
                        ++from;
                    }
                }
                if (from == to)
                    return;
                if (changed_)
                    takeControls();
                const uint32_t n = std::min(to - from, static_cast<uint32_t>(engine_.untilChunk()));
                if (engine_.atChunk())
                    engine_.song(beat + from * perFrame, perFrame, playing);
                engine_.process(inL ? inL + from : kSilence, inL ? inR + from : kSilence, outL + from, outR ? outR + from : spare,
                                static_cast<int>(n));
                from += n;
                if (engine_.atChunk() && engine_.bounced())
                    finishBounce();
                standing_ = engine_.atChunk() && engine_.resting();
            }
        },
        [&](const clap_event_header_t* e) { event(e, p->out_events); });
    if (standing_)
    {
        engine_.song(beat + frames * perFrame, perFrame, playing);
        settle(); // a memory protected in its sleep is one that nobody writes to
        const float shown = engine_.view().clock.load(std::memory_order_relaxed);
        engine_.showClock();
        if (engine_.view().clock.load(std::memory_order_relaxed) != shown)
            screenChanged();
    }

    const uint32_t tail = engine_.tail();
    const bool endlessNow = tail >= static_cast<uint32_t>(INT32_MAX);
    const bool endlessWas = tailTold_ >= static_cast<uint32_t>(INT32_MAX);
    if (endlessNow != endlessWas || (! endlessNow && (tail > tailTold_ + 4096 || tail + tailTold_ / 4 < tailTold_)))
    {
        tailTold_ = tail;
        if (hostTail_ && hostTail_->changed)
            hostTail_->changed(host_);
    }

    const bool heard = engine_.view().heard.load(std::memory_order_relaxed) && ! standing_;
    constexpr uint32_t kSettled = 60; // pictures after the last sound: the meters are down
    const bool open = screenOpen_.load(std::memory_order_relaxed);
    if (open)
    {
        // The picture moves about thirty times a second, while there is something to see.
        sinceDrawn_ += frames;
        if (sinceDrawn_ >= static_cast<uint32_t>(sampleRate_) / 30)
        {
            sinceDrawn_ = 0;
            stillFor_ = heard || (engine_.bouncing() && ! standing_) ? 0 : std::min(stillFor_ + 1, 1000u);
            if (stillFor_ < kSettled)
                screenChanged();
        }
    }
    if (standing_ && (! open || stillFor_ >= kSettled))
        return CLAP_PROCESS_SLEEP; // silent until something wakes it
    // A host may stop calling after some seconds of silence, but the memory may still hold sound that is to come back.
    quietBlocks_ = heard ? 0 : quietBlocks_ + 1;
    if (quietBlocks_ >= 1024)
    {
        quietBlocks_ = 0;
        wake();
    }
    return CLAP_PROCESS_CONTINUE;
}

// The engine takes new controls over. Otherwise it does so when it plays next.
void ReEncode::settle()
{
    if (! ready_ || ! changed_)
        return;
    takeControls();
    if (standing_ || ! active_)
        engine_.showClock();
}

void ReEncode::onFlushed() { settle(); }

void ReEncode::event(const clap_event_header_t* e, const clap_output_events_t* out)
{
    if (e->space_id != CLAP_CORE_EVENT_SPACE_ID || paramEvent(e))
        return;
    switch (e->type)
    {
    case CLAP_EVENT_NOTE_ON:
    {
        const auto* n = reinterpret_cast<const clap_event_note_t*>(e);
        if (n->key >= 0 && n->key < 128)
            noteOn(n->port_index, n->channel, n->key, n->note_id, e->time, out);
        break;
    }
    case CLAP_EVENT_NOTE_OFF:
    case CLAP_EVENT_NOTE_CHOKE:
    {
        const auto* n = reinterpret_cast<const clap_event_note_t*>(e);
        noteOff(n->port_index, n->channel, n->key, n->note_id, e->time, out);
        break;
    }
    case CLAP_EVENT_NOTE_EXPRESSION:
    {
        const auto* x = reinterpret_cast<const clap_event_note_expression_t*>(e);
        if (x->expression_id != CLAP_NOTE_EXPRESSION_TUNING || ! std::isfinite(x->value))
            break;
        auto match = [](int a, int b) { return a < 0 || b < 0 || a == b; };
        for (int i = 0; i < heldCount_; ++i)
            if (match(x->port_index, held_[i].port) && match(x->channel, held_[i].channel) && match(x->key, held_[i].key) &&
                match(x->note_id, held_[i].id))
                held_[i].tuning = static_cast<float>(std::min(std::max(x->value, -120.0), 120.0));
        tune();
        break;
    }
    case CLAP_EVENT_MIDI:
    {
        const auto* m = reinterpret_cast<const clap_event_midi_t*>(e);
        const int kind = m->data[0] & 0xf0, channel = m->data[0] & 0x0f;
        if (kind == 0x90 && m->data[2] > 0)
            noteOn(m->port_index, channel, m->data[1] & 0x7f, -1, e->time, out);
        else if (kind == 0x80 || kind == 0x90)
            noteOff(m->port_index, channel, m->data[1] & 0x7f, -1, e->time, out);
        else if (kind == 0xb0 && (m->data[1] == 120 || m->data[1] == 123))
            noteOff(-1, -1, -1, -1, e->time, out);
        else if (kind == 0xe0)
        {
            const int bend = ((m->data[2] & 0x7f) << 7 | (m->data[1] & 0x7f)) - 8192;
            bend_[channel] = static_cast<float>(bend) * (2.0f / 8192.0f);
            tune();
        }
        else if (kind == 0xc0 && m->data[1] < kPrograms && m->data[1] != current_)
        {
            setFromSound(pProgram, m->data[1]);
            noted();
        }
        break;
    }
    default: break;
    }
}

void ReEncode::noted()
{
    if (! noted_.exchange(true, std::memory_order_release) && host_->request_callback)
        host_->request_callback(host_);
}

void ReEncode::sendNoteEnd(const Held& h, uint32_t time, const clap_output_events_t* out)
{
    if (! out || ! out->try_push)
        return;
    clap_event_note_t end{};
    end.header = {sizeof end, time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_END, 0};
    end.note_id = h.id;
    end.port_index = h.port;
    end.channel = h.channel;
    end.key = h.key;
    out->try_push(out, &end.header);
}

void ReEncode::noteOn(int port, int channel, int key, int id, uint32_t time, const clap_output_events_t* out)
{
    if (heldCount_ == kMostHeld) // forget the oldest
    {
        sendNoteEnd(held_[0], time, out);
        std::memmove(held_, held_ + 1, sizeof(Held) * (kMostHeld - 1));
        --heldCount_;
    }
    held_[heldCount_++] = {id, static_cast<int16_t>(port), static_cast<int16_t>(channel), static_cast<int16_t>(key), 0.0f};
    const int up = key - kRootKey;
    switch (choiceOf(heard(pNotes)))
    {
    case kNotesBits:
    {
        // From the left: the first instruction's sixteen, then the second's.
        static constexpr Param kBytes[4] = {pHigh1, pLow1, pHigh2, pLow2};
        const int bit = up & 31;
        const Param byte = kBytes[bit / 8];
        setFromSound(byte, choiceOf(heard(byte)) ^ (0x80 >> (bit % 8)));
        noted();
        screenChanged();
        break;
    }
    case kNotesProgram:
    {
        const int to = (up % kPrograms + kPrograms) % kPrograms;
        if (to != current_)
        {
            setFromSound(pProgram, to);
            noted();
        }
        break;
    }
    case kNotesRestart:
        if (ready_ && ! standing_)
            engine_.restart(false);
        break;
    default: break;
    }
    tune();
}

void ReEncode::noteOff(int port, int channel, int key, int id, uint32_t time, const clap_output_events_t* out)
{
    // -1 stands for any, in the event and in what is held.
    auto match = [](int a, int b) { return a < 0 || b < 0 || a == b; };
    int kept = 0;
    for (int i = 0; i < heldCount_; ++i)
    {
        const Held h = held_[i];
        if (! (match(port, h.port) && match(channel, h.channel) && match(key, h.key) && match(id, h.id)))
        {
            held_[kept++] = h;
            continue;
        }
        sendNoteEnd(h, time, out);
    }
    heldCount_ = kept;
    tune();
}

// The clock follows the last key that is down, and goes back when none is.
void ReEncode::tune()
{
    double semitones = 0.0;
    if (heldCount_ > 0 && choiceOf(heard(pNotes)) == kNotesFreq)
    {
        const Held& h = held_[heldCount_ - 1];
        semitones = h.key - kRootKey + static_cast<double>(h.tuning) + static_cast<double>(bend_[h.channel & 15]);
    }
    engine_.transpose(semitones);
}

// ---- The saved state --------------------------------------------------------------------------------------------
//
// After the parameters: 1 (a byte), then for each of the thirty programs its name (20 bytes) and its 28 values (IEEE
// doubles), then 1 when a protected memory follows, 0 without one. The memory is 65,536 times three bytes, the 12 bits of
// the left side in the lower half. Then what later versions have added, for each of the thirty programs: the ducking, and
// from 3 on a cut's fall, its splices, the smoothing, the bass that is kept, the echo time, which memory CUT has, the bits
// and the rate that stay, and MUTATE. All little-endian.
//
// From 3 on, 2 in place of that 1 stands for the clear memory: how many frames the loop has and its place in the cycle
// (2^32 to a turn), four bytes each, then the frames, 16 bits for each side.
//
// A host saves this again within seconds of any change, on the thread that draws its screen, so the memory stays packed
// for as long as it is protected.

namespace
{
// Keep the original formula and protected recording at their original positions within the bank.
constexpr size_t kProgramBytes = kNameSize + iDuck * 8, kBankBytes = kPrograms * kProgramBytes, kMemoryBytes = size_t(kFrames) * 3;
constexpr size_t kLoopHead = 8;
constexpr uint32_t kShortest = 1024; // frames of a loop. The fastest clock comes to more at any sample rate
constexpr uint8_t kMoreVersion = 3;
// How many values of a program are after the recording
constexpr int laterIn(int version) { return version == 1 ? 0 : version == 2 ? 1 : kProgramValues - iDuck; }
void putNumber(std::vector<uint8_t>& bytes, double v)
{
    uint64_t bits;
    std::memcpy(&bits, &v, sizeof bits);
    for (int b = 0; b < 8; ++b)
        bytes.push_back(static_cast<uint8_t>(bits >> (8 * b)));
}
double readProgramValue(const uint8_t*& p, int k)
{
    uint64_t bits = 0;
    for (int b = 0; b < 8; ++b)
        bits |= static_cast<uint64_t>(*p++) << (8 * b);
    double v;
    std::memcpy(&v, &bits, sizeof v);
    const ParamInfo& info = kParamTable[kInProgram[k]];
    return std::isfinite(v) ? std::min(std::max(v, info.min), info.max) : info.def;
}
} // namespace

void ReEncode::packMemory(const Memory& m)
{
    std::vector<uint32_t> frames(kFrames);
    uint32_t phase = 0;
    bool clear = false;
    // The audio thread stops writing at most two blocks after PROTECT was switched on.
    for (int tries = 0; tries < 10; ++tries)
    {
        if (tries > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        const uint32_t at = m.edition.load(std::memory_order_acquire);
        if (at % 2 == 0 && ! packed_.empty() && packedOf_ == m.number && packedAt_ == at)
            return;
        clear = m.tapeLeads.load(std::memory_order_relaxed);
        frames.resize(kFrames);
        const bool still = clear ? m.readLoop(frames, phase) : m.read(frames.data());
        packedOf_ = m.number;
        packedAt_ = at; // which never comes again once somebody has written, so a copy that was disturbed serves only once
        if (still || ! active_)
            break;
    }
    const auto four = [](uint8_t* p, uint32_t v) {
        for (int b = 0; b < 4; ++b)
            *p++ = static_cast<uint8_t>(v >> (8 * b));
        return p;
    };
    packed_.resize(1 + (clear ? kLoopHead + frames.size() * 4 : kMemoryBytes));
    uint8_t* p = packed_.data();
    *p++ = clear ? 2 : 1;
    if (clear)
    {
        p = four(four(p, static_cast<uint32_t>(frames.size())), phase);
        for (const uint32_t f : frames)
            p = four(p, f);
        return;
    }
    for (const uint32_t f : frames)
    {
        const uint32_t both = (f & 0xfff) | (f >> 16 & 0xfff) << 12;
        *p++ = static_cast<uint8_t>(both);
        *p++ = static_cast<uint8_t>(both >> 8);
        *p++ = static_cast<uint8_t>(both >> 16);
    }
}

void ReEncode::shown(double* values) const
{
    State s;
    read(s);
    std::copy(std::begin(s.value), std::end(s.value), values);
}

void ReEncode::valuesNow(double* values) const
{
    read(saving_);
    std::copy(std::begin(saving_.value), std::end(saving_.value), values);
}

bool ReEncode::writeMore(const clap_ostream_t* stream)
{
    std::vector<uint8_t> bytes;
    bytes.reserve(2 + kBankBytes);
    bytes.push_back(kMoreVersion);
    for (int i = 0; i < kPrograms; ++i)
    {
        char name[kNameSize] = {};
        copyName(name, names_[i]);
        bytes.insert(bytes.end(), name, name + kNameSize);
        for (int k = 0; k < iDuck; ++k)
            putNumber(bytes, saving_.program[i][k]);
    }
    const bool memory = saving_.value[pProtect] > 0.5 && saving_.memory;
    if (memory && saving_.emptied)
    {
        packed_.assign(1 + kMemoryBytes, 0);
        packed_[0] = 1;
        packedOf_ = 0;
    }
    else if (memory)
        packMemory(*saving_.memory);
    else
        bytes.push_back(0);
    if (! writeAll(stream, bytes.data(), bytes.size()) || (memory && ! writeAll(stream, packed_.data(), packed_.size())))
        return false;
    bytes.clear();
    for (const auto& program : saving_.program)
        for (int k = iDuck; k < kProgramValues; ++k)
            putNumber(bytes, program[k]);
    return writeAll(stream, bytes.data(), bytes.size());
}

std::unique_ptr<PluginBase::Load> ReEncode::readMore(const uint8_t* data, size_t size, double* values)
{
    auto bank = std::make_unique<Bank>();
    std::memset(bank->name, 0, sizeof bank->name);
    if (size == 0) // written by something that knows only parameters: the programs that come with the plug-in
    {
        for (int i = 0; i < kPrograms; ++i)
        {
            copyName(bank->name[i], kFactory[i].name);
            valuesOf(kFactory[i], bank->program[i]);
        }
    }
    else
    {
        const int version = data[0], later = iDuck + laterIn(version);
        if (size < 2 + kBankBytes || version < 1 || version > kMoreVersion)
            return nullptr;
        const uint8_t* p = data + 1 + kBankBytes;
        const auto four = [](const uint8_t* q) { return static_cast<uint32_t>(q[0]) | static_cast<uint32_t>(q[1]) << 8 | static_cast<uint32_t>(q[2]) << 16 | static_cast<uint32_t>(q[3]) << 24; };
        const int kind = *p;
        size_t held = kind == 1 ? kMemoryBytes : 0;
        if (kind > (version > 2 ? 2 : 1))
            return nullptr;
        if (kind == 2)
        {
            if (size < 2 + kBankBytes + kLoopHead || four(p + 1) > static_cast<uint32_t>(kTape) || (four(p + 1) != 0 && four(p + 1) < kShortest))
                return nullptr;
            held = kLoopHead + size_t(four(p + 1)) * 4;
        }
        if (size != 2 + kBankBytes + held + static_cast<size_t>(kPrograms * (later - iDuck)) * 8)
            return nullptr;
        p = data + 1;
        for (int i = 0; i < kPrograms; ++i)
        {
            for (int c = 0; c < kNameSize - 1; ++c)
                bank->name[i][c] = p[c] >= 0x20 && p[c] < 0x7f ? static_cast<char>(p[c]) : '\0';
            p += kNameSize;
            for (int k = 0; k < iDuck; ++k)
                bank->program[i][k] = readProgramValue(p, k);
        }
        if (kind != 0)
        {
            bank->packed.assign(p, p + 1 + held);
            bank->memory = new (std::nothrow) Memory();
            if (! bank->memory)
                return nullptr;
        }
        ++p;
        if (kind == 2)
        {
            Memory& m = *bank->memory;
            const uint32_t frames = four(p);
            m.loopLong.store(frames, std::memory_order_relaxed);
            m.loopPhase.store(four(p + 4), std::memory_order_relaxed);
            m.tapeLeads.store(true, std::memory_order_relaxed);
            p += kLoopHead;
            for (uint32_t i = 0; i < frames; ++i, p += 4)
                m.tape[i] = four(p);
            m.measureTape();
        }
        else if (kind == 1)
        {
            for (int i = 0; i < kFrames; ++i, p += 3)
            {
                // 12 bits with a sign to 16
                const uint32_t l = (p[0] | (p[1] & 0x0fu) << 8) ^ 0x800u, r = (p[1] >> 4 | static_cast<uint32_t>(p[2]) << 4) ^ 0x800u;
                bank->memory->frames[i] = ((l - 0x800u) & 0xffffu) | (r - 0x800u) << 16;
            }
        }
        // What an older version did not have is off, so that it sounds as it did.
        for (int k = later; k < kProgramValues; ++k)
            values[kInProgram[k]] = before(k);
        for (auto& program : bank->program)
            for (int k = iDuck; k < kProgramValues; ++k)
                program[k] = k < later ? readProgramValue(p, k) : before(k);
    }
    // The values that are no parameters
    const double* const now = bank->program[choiceOf(std::min(std::max(values[pProgram], 0.0), kPrograms - 1.0))];
    std::copy_n(now + iText, kTextWords, bank->value + pText);
    // Protected without a memory is an empty one, not whatever was there before.
    if (! bank->memory && values[pProtect] > 0.5)
        bank->memory = new (std::nothrow) Memory();
    if (bank->memory)
        bank->memory->measure();
    return bank;
}

void ReEncode::onBrought(Load& load)
{
    auto& bank = static_cast<Bank&>(load);
    std::memcpy(names_, bank.name, sizeof names_);
    if (! bank.step)
    {
        undo_.clear();
        redo_.clear();
        bounceTicket_ = 0;
    }
    if (bank.memory && bank.memory->number != packedOf_)
    {
        packed_ = std::move(bank.packed);
        packedOf_ = bank.memory->number;
        packedAt_ = 0;
    }
}

bool ReEncode::loadPreset(const char* key)
{
    const auto fail = [&](const char* why) {
        if (hostPresetLoad_)
            hostPresetLoad_->on_error(host_, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, key, 0, why);
        return false;
    };
    int i = 0;
    while (i < kPrograms && std::strcmp(kFactory[i].key, key) != 0)
        ++i;
    if (i == kPrograms)
        return fail("no such preset");
    if (active_ && ! roomFor(1))
        return fail("the plug-in is busy");
    collect();
    State s;
    read(s);
    Moment before;
    copyProgram(s, names_, i, before);
    remember(before).mask = Step::kAllMask;
    copyName(names_[i], kFactory[i].name);
    double v[kProgramValues];
    valuesOf(kFactory[i], v);
    show(pProgram, i);
    for (int k = 0; k < kProgramValues; ++k)
        show(kInProgram[k], v[k]);
    act(static_cast<uint32_t>(i));
    tellNames();
    if (hostParams_)
        hostParams_->rescan(host_, CLAP_PARAM_RESCAN_VALUES);
    if (hostPresetLoad_)
        hostPresetLoad_->loaded(host_, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, key);
    return true;
}

// ---- Extensions -------------------------------------------------------------------------------------------------

namespace
{
const clap_plugin_note_ports_t notePorts = {
    [](const clap_plugin_t*, bool input) -> uint32_t { return input ? 1 : 0; },
    [](const clap_plugin_t*, uint32_t index, bool input, clap_note_port_info_t* info) {
        if (! input || index != 0 || ! info)
            return false;
        *info = {0, CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI, CLAP_NOTE_DIALECT_CLAP, "Notes"};
        return true;
    }};
} // namespace
const clap_plugin_note_ports_t ReEncode::kNotePorts = notePorts;
const clap_plugin_tail_t ReEncode::kTail = {[](const clap_plugin_t* p) -> uint32_t {
    const ReEncode& m = self(p);
    return m.ready_ ? m.engine_.tail() : 0;
}};
const clap_plugin_preset_load_t ReEncode::kPresetLoad = {
    [](const clap_plugin_t* p, uint32_t kind, const char* location, const char* key) {
        return kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN && ! location && key && self(p).loadPreset(key);
    }};
// On a track of its own it works on the live input, and the track's notes play it. The sound is the same either way.
const sixteen_plugin_audio_input_t ReEncode::kAudioInput = {sizeof(sixteen_plugin_audio_input_t), SIXTEEN_AUDIO_INPUT_VERSION,
                                                           [](const clap_plugin_t*, uint32_t) {}};

const void* ReEncode::onExtension(const char* id)
{
    if (! std::strcmp(id, CLAP_EXT_NOTE_PORTS))
        return &kNotePorts;
    if (! std::strcmp(id, CLAP_EXT_TAIL))
        return &kTail;
    if (! std::strcmp(id, CLAP_EXT_PRESET_LOAD) || ! std::strcmp(id, CLAP_EXT_PRESET_LOAD_COMPAT))
        return &kPresetLoad;
    if (! std::strcmp(id, SIXTEEN_EXT_AUDIO_INPUT))
        return &kAudioInput;
    if (! std::strcmp(id, SIXTEEN_EXT_SCREEN))
        return &ReEncodeScreen::kVersion2;
    if (! std::strcmp(id, SIXTEEN_EXT_SCREEN_V1))
        return &ReEncodeScreen::kVersion1;
    return nullptr;
}

} // namespace reencode
