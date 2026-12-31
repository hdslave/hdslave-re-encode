// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// The plug-in as a host sees it.
//   re-encode-plugin-test re-encode.clap                  the test
//   re-encode-plugin-test re-encode.clap --only NAME      one part of it
//   re-encode-plugin-test re-encode.clap --anything N     N rounds of random steps, for longer than the test takes
//   re-encode-plugin-test re-encode.clap --shots FOLDER   pictures of the panel as PNG files
//   re-encode-plugin-test re-encode.clap --render FOLDER  the programs on a four-bar techno loop, as WAV files
//   re-encode-plugin-test re-encode.clap --keep FOLDER    what "kept programs" compares with: only for a new version's own files
#include "host.h"
#include "demo.h"
#include <array>

#include "../src/font.h"

#include <csignal>
#include <iterator>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

// A sanitizer keeps freed memory for a while. GCC and Clang say in different ways that one is on.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define REENCODE_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define REENCODE_SANITIZED 1
#endif
#endif
#ifndef REENCODE_SANITIZED
#define REENCODE_SANITIZED 0
#endif

namespace
{
// A test that hangs has failed.
constexpr unsigned kLongest = 900; // seconds for one part, under an emulator or a sanitizer
const char* volatile gRunning = "";
void hangs(int)
{
    const char* const words[] = {"FAILED: this one hangs: ", gRunning, "\n"};
    for (const char* w : words)
        (void)! write(STDOUT_FILENO, w, std::strlen(w));
    _exit(1);
}

// Where things are on the panel.
enum { kCodeTab, kClockTab, kSignalTab, kBankTab, kTtyTab, kPlayTab };
void openPage(Plugin& p, int page)
{
    static const int kAt[] = {663, 390, 234, 546, 741, 78};
    if (page == kTtyTab) // the other half of CODE, once that is open
        tap(p, kAt[kCodeTab], 268);
    tap(p, kAt[page], 268);
}
// The panel's pages as their encoders know them
int encodersOf(int page)
{
    static const int kPage[] = {4, 2, 1, 3, 4, 0};
    return kPage[page];
}
// SOUND: twelve boxes that a finger drags to the side, and the keys below them
enum { kEchoBox, kFeedbackBox, kToneBox, kBitsBox, kRateBox, kDuckBox, kDriveBox, kBassBox, kSmoothBox, kSpliceBox, kLimitBox, kOutputBox };
void dragBox(Plugin& p, int box, int by)
{
    const int x = box % 6 * 130 + 65, y = 90 + box / 6 * 53;
    p.screen->touch(p.p, SIXTEEN_TOUCH_DOWN, x, y);
    p.screen->touch(p.p, SIXTEEN_TOUCH_UP, x + by, y);
}
enum { kMemoryKey, kFlipKey, kInvertKey, kToneOffKey, kOnInputKey, kOnEchoKey, kOnOutKey };
void wayKey(Plugin& p, int key) { tap(p, key * 780 / 7 + 55, 186); }
void openPanel(Plugin& p) // on CODE, where most of the keys are that these tests press
{
    p.screen->on_open(p.p, kW, kH);
    openPage(p, kCodeTab);
}
// The rows of PLAY: what repeats, what trades places, how it moves and when. The fifth is the column beside them.
enum { kRepeatRow, kSwapRow, kMoveRow, kWhenRow };
void playKey(Plugin& p, int row, int i) { tap(p, row == kWhenRow ? 122 + i * 60 : 94 + (2 * i + 1) * 552 / (row < kMoveRow ? 14 : 16), 116 + row * 36); }
enum { kOddKey = 6, kBackwardsKey = 6 }; // behind the parts of the first row and of the second
void dragAmount(Plugin& p, int which, int by) // MUTATE and FALL, beside when
{
    const int x = 455 + which * 126, y = 116 + kWhenRow * 36;
    p.screen->touch(p.p, SIXTEEN_TOUCH_DOWN, x, y);
    p.screen->touch(p.p, SIXTEEN_TOUCH_MOVE, x + by / 2, y);
    p.screen->touch(p.p, SIXTEEN_TOUCH_UP, x + by, y);
}
enum { kHoldKey, kBendKey, kDiceKey, kBackKey };
void sideKey(Plugin& p, int key) { tap(p, 716, 116 + key * 36); }
void stepKey(Plugin& p, int step) { tap(p, 51 + step * 96, 62); }
enum { kCoreKey, kProtectKey, kReverseKey, kResetKey, kBounceKey, kUndoKey };
void barKey(Plugin& p, int key) { tap(p, key * 130 + 65, 222); } // of the first three tabs
enum { kCopyKey, kPasteKey, kRandomKey, kBitsKey, kClearKey, kUndoKeyOfBank, kRedoKey, kFilesKey };
void bankKey(Plugin& p, int key) { tap(p, key * 780 / 8 + 48, 222); } // of BANK
void bitCell(Plugin& p, int slot, int bit) { tap(p, 192 + bit * 34 + bit / 4 * 12 + 17, 64 + slot * 70 + 22); }
void letter(Plugin& p, char c)
{
    static const char* const kRows[4] = {"1234567890-=()", "qwertyuiop+*/%", "asdfghjkl&|^~:", "zxcvbnm.<> \b\t\n"};
    for (int row = 0; row < 4; ++row)
        if (const char* at = std::strchr(kRows[row], c); at && c)
            tap(p, static_cast<int>(at - kRows[row]) * 780 / 14 + 28, 98 + row * 36 + 18);
}
// What a command answers may take the place of the keys: the tab brings them back.
void typeLine(Plugin& p, const std::string& line)
{
    openPage(p, kTtyTab);
    for (const char c : line)
        letter(p, c);
    letter(p, '\n');
}

// What is written at a place of the picture, read back dot by dot: up to `most` letters of `dot` pixels, until a cell shows
// something that is no letter. A letter has one colour, and nothing else in its cell has that one.
std::string written(Picture& picture, int x, int y, int most, int dot = 2)
{
    std::string s;
    for (; most-- > 0 && x + reencode::kGlyphWide * dot <= kW; x += reencode::kGlyphWide * dot)
    {
        uint8_t rows[reencode::kGlyphTall] = {};
        const uint32_t ground = *picture.at(x, y + (reencode::kGlyphTall - 1) * dot); // nothing hangs down as far as that on the left
        uint32_t ink = ground;
        bool clean = true;
        for (int r = 0; r < reencode::kGlyphTall; ++r)
            for (int c = 0; c < reencode::kGlyphWide; ++c)
                for (int k = 0; k < dot * dot; ++k)
                {
                    const uint32_t here = *picture.at(x + c * dot + k % dot, y + r * dot + k / dot);
                    if (here == ground)
                        continue;
                    clean = clean && (ink == ground || ink == here);
                    ink = here;
                    rows[r] = static_cast<uint8_t>(rows[r] | 1u << c);
                }
        int letter = 0;
        while (letter < 95 && std::memcmp(rows, reencode::kGlyph[letter], sizeof rows))
            ++letter;
        if (! clean || letter == 95)
            break;
        s += static_cast<char>(' ' + letter);
    }
    while (! s.empty() && s.back() == ' ')
        s.pop_back();
    return s;
}
std::string commentOf(Picture& picture, int slot) { return written(picture, 29, 64 + slot * 70 + 49, 53); } // of CODE

constexpr double kRate = 44100.0;

bool near(double a, double b, double by = 1e-9) { return std::fabs(a - b) <= by; }
std::string text(double v) { return std::to_string(v); }

const char* const kInPrograms[] = {"Core", "Operator 1", "1 High", "1 Low", "Operator 2", "2 High", "2 Low", "Freq", "Sync", "Cycle", "Reverse",
                                   "Input", "Limiter", "Filter", "Filter Place", "Feedback", "Flip L/R", "Invert", "Output", "Mix", "Duck", "Fall", "Splice", "Smooth", "Keep Bass", "Echo Time",
                                   "Memory", "Bits", "Rate", "Mutate"};
// Places in that list, and in the programs of a state
constexpr size_t kOneHigh = 2, kTwoHigh = 5, kBack = 15, kShared = std::size(kInPrograms), kLater = 10, kStored = kShared - kLater + 8; // 8 for the formula. What a later version added is at the end
constexpr double kNothing[kLater] = {0, 0, 0, 0, 0, 0, 0, 16, 1, 0}; // what those are in an older program: all of the bits, all of the rate
// A track that was made with version 0.1.0 and never touched: its thirty programs have no cuts, and nothing on top of what
// their instructions do.
const std::vector<uint8_t>& oldTrack()
{
    static const std::vector<uint8_t> bytes = [] {
        std::vector<uint8_t> b;
        if (FILE* f = std::fopen(REENCODE_TEST_DATA "/0.1.0.state", "rb"))
        {
            b.resize(16384);
            b.resize(std::fread(b.data(), 1, b.size(), f));
            std::fclose(f);
        }
        return b;
    }();
    return bytes;
}
void makeOld(Plugin& p) { check(p.load(oldTrack()), "a track of version 0.1.0 loads"); }
std::vector<double> sound(const Plugin& p)
{
    std::vector<double> v;
    for (const char* name : kInPrograms)
        v.push_back(p.value(name));
    return v;
}
// The value a host last heard for a parameter in the output events, or -999.
double told(const Plugin& p, const char* name, uint32_t* flags = nullptr)
{
    double v = -999.0;
    for (const Event& e : p.out)
        if (e.header.type == CLAP_EVENT_PARAM_VALUE && e.param.param_id == p.id(name))
        {
            v = e.param.value;
            if (flags)
                *flags = e.header.flags;
        }
    return v;
}
void sine(int64_t f, float& l, float& r) { l = r = static_cast<float>(0.4 * std::sin(2.0 * kPi * 441.0 * static_cast<double>(f) / kRate)); }
// How strong one frequency is.
double partial(const std::vector<float>& x, size_t from, size_t n, double hz)
{
    double re = 0.0, im = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(n));
        const double a = 2.0 * kPi * hz * static_cast<double>(i) / kRate;
        re += w * x[from + i] * std::cos(a);
        im += w * x[from + i] * std::sin(a);
    }
    return 4.0 * std::sqrt(re * re + im * im) / static_cast<double>(n);
}

void testDescription()
{
    Plugin p;
    const uint32_t n = p.params->count(p.p);
    check(n == 34 && p.id("Notes") == 24 && p.id("Duck") == 25 && p.id("Fall") == 26 && p.id("Echo Time") == 30 && p.id("Mutate") == 34, "new parameters follow the ones of older versions");
    std::set<clap_id> ids;
    for (uint32_t i = 0; i < n; ++i)
    {
        clap_param_info_t info{};
        check(p.params->get_info(p.p, i, &info) && info.id == i + 1, "parameter info, and its id");
        ids.insert(info.id);
        const std::string name = info.name;
        check(info.min_value < info.max_value && info.default_value >= info.min_value && info.default_value <= info.max_value, name + ": range");
        const bool steps = (info.flags & CLAP_PARAM_IS_STEPPED) != 0;
        for (int k = 0; k <= 40; ++k)
        {
            double at = info.min_value + (info.max_value - info.min_value) * k / 40.0;
            if (steps)
                at = std::floor(at + 0.5);
            char s[64] = "";
            check(p.params->value_to_text(p.p, info.id, at, s, sizeof s) && s[0], name + ": text");
            double back = -999.0;
            const double range = info.max_value - info.min_value;
            check(p.params->text_to_value(p.p, info.id, s, &back) && std::fabs(back - at) < (steps ? 0.01 : range * 0.05),
                  name + ": \"" + s + "\" reads back as " + text(back) + ", not " + text(at));
        }
        for (const char* bad : {"", "hello", "nan", "1e999"})
        {
            double back = 0.25;
            check(! p.params->text_to_value(p.p, info.id, bad, &back) || std::isfinite(back), name + ": refuses \"" + bad + "\"");
        }
    }
    check(ids.size() == n, "every parameter has its own id");
    std::set<clap_id> onPages;
    for (uint32_t i = 0; i < p.pages->count(p.p); ++i)
    {
        clap_remote_controls_page_t page{};
        check(p.pages->get(p.p, i, &page), "page");
        for (int k = 0; k < 8; ++k)
            if (page.param_ids[k] != CLAP_INVALID_ID)
            {
                check(ids.count(page.param_ids[k]) == 1, std::string(page.page_name) + ": encoders");
                onPages.insert(page.param_ids[k]);
            }
    }
    check(onPages == ids, "every parameter is on a page");
    const auto* notes = static_cast<const clap_plugin_note_ports_t*>(p.p->get_extension(p.p, CLAP_EXT_NOTE_PORTS));
    check(notes && notes->count(p.p, true) == 1 && notes->count(p.p, false) == 0, "one note input");
    // Taking the plug-in out of nothing: a new one is its first program.
    Plugin q;
    const std::vector<double> before = sound(q);
    check(q.preset("quarter-echo") && sound(q) == before, "the defaults are the first program");
}

std::vector<Timed> busy(Plugin& p, int64_t frames, uint32_t seed)
{
    // Notes, programs and knob movements at any frame.
    Rng rng{seed};
    std::vector<Timed> e;
    const auto at = [&] { return static_cast<int64_t>(rng.below(static_cast<int>(frames) - 9000)); };
    const char* const knobs[] = {"Freq", "Input", "Filter", "Feedback", "Output", "Mix"};
    for (int i = 0; i < 24; ++i)
    {
        // Not 50 dB more: that would show the last bit of the memory.
        const int k = rng.below(6);
        e.push_back(setParam(at(), p.id(knobs[k]), rng.below(1000) / (k == 1 || k == 4 ? 3300.0 : 1000.0)));
    }
    const char* const bytes[] = {"1 High", "1 Low", "2 High", "2 Low"};
    for (int i = 0; i < 8; ++i)
        e.push_back(setParam(at(), p.id(bytes[rng.below(4)]), rng.below(256)));
    for (const char* name : {"Reverse", "Write Protect", "Reset", "Limiter", "Flip L/R", "Invert"})
        for (int v : {1, 0})
            e.push_back(setParam(at(), p.id(name), v));
    for (int mode : {1, 2, 3, 4})
        e.push_back(setParam(at(), p.id("Notes"), mode));
    e.push_back(setParam(at(), p.id("Program"), rng.below(30)));
    for (int i = 0; i < 12; ++i)
    {
        const int64_t t = at();
        const int key = 48 + rng.below(40);
        e.push_back(note(t, CLAP_EVENT_NOTE_ON, key, i));
        e.push_back(note(t + 200 + rng.below(8000), CLAP_EVENT_NOTE_OFF, key, i));
    }
    return e;
}

void testProgramsAndSplits(const std::vector<PresetName>& list)
{
    check(list.size() == 30, "thirty programs");
    std::set<std::string> keys, names;
    for (const PresetName& preset : list)
    {
        check(keys.insert(preset.key).second && names.insert(preset.name).second && preset.name.size() < 20, preset.key + ": its own key and name");
        if (! mine())
            continue;
        const int64_t frames = 44100 * 3;
        auto play = [&](std::vector<int> blocks, bool inPlace, bool events, bool song = true) {
            Plugin p;
            p.playing = song;
            p.inPlace = inPlace;
            check(p.preset(preset.key.c_str()) && p.host.loaded == 1 && p.host.rescans > 0, preset.key + ": loads");
            p.activate();
            return p.run(frames, music, events ? busy(p, frames, 77 + static_cast<uint32_t>(preset.key.size())) : std::vector<Timed>{}, std::move(blocks));
        };
        const Audio alone = play({64}, false, false);
        const double peak = alone.peak(22050);
        check(alone.finite() && peak > 0.03 && peak < 1.8, preset.key + ": peak " + text(peak));
        const Audio whole = play({64}, false, true), cut = play({1, 7, 64, 33, 2, 64, 15, 48}, true, true);
        check(whole.finite() && cut.finite(), preset.key + ": finite");
        const double same = difference(play({64}, false, true, false), play({3, 64, 1, 50, 64, 29}, true, true, false));
        check(same == 0.0, preset.key + ": without a song, other blocks and one shared buffer differ by " + text(same));
        // With one, the host rounds the place of each block in it.
        const double d = difference(whole, cut);
        check(d < 2e-3, preset.key + ": other blocks and one shared buffer differ by " + text(d));
    }
    Plugin p;
    check(! p.preset("nothing") && p.host.loadErrors == 1, "an unknown preset is refused");
}

// Every program keeps its own values, whoever changes to another one, and the host hears of all of them.
void testProgramChanges(const std::vector<PresetName>& list)
{
    std::vector<std::vector<double>> factory;
    for (const PresetName& preset : list)
    {
        Plugin p;
        p.preset(preset.key.c_str());
        factory.push_back(sound(p));
    }
    for (const bool active : {true, false})
    {
        const std::string name = active ? "running: " : "stopped: ";
        Plugin p;
        if (active)
            p.activate();
        for (int i = 0; i < 30; ++i)
        {
            p.set("Program", i);
            p.run(active ? 64 : 0, {});
            check(p.value("Program") == i && sound(p) == factory[static_cast<size_t>(i)], name + "program " + std::to_string(i) + " is the preset");
        }
        p.set("Program", 3);
        p.set("Feedback", 0.123);
        p.set("Mix", 0.77);
        p.out.clear();
        p.set("Program", 12);
        p.run(active ? 64 : 0, {});
        uint32_t flags = 0;
        check(near(told(p, "Mix", &flags), factory[12][19]) && (flags & CLAP_EVENT_DONT_RECORD), name + "the host hears of the new values, not to be recorded");
        check(told(p, "Program") == -999.0, name + "and not of the one it set itself");
        check(p.host.redraws > 0 || ! active, name + "a picture is asked for");
        p.set("Mix", 0.31);
        p.set("Program", 3);
        p.run(active ? 64 : 0, {});
        check(near(p.value("Feedback"), 0.123) && near(p.value("Mix"), 0.77), name + "an edited program is kept");
        p.set("Program", 12);
        p.run(active ? 64 : 0, {});
        check(near(p.value("Mix"), 0.31), name + "so is the other one");
        // A project keeps all of them.
        Plugin q;
        check(q.load(p.save()) && q.value("Program") == 12.0 && near(q.value("Mix"), 0.31), name + "loads");
        q.activate();
        q.run(64, {});
        q.set("Program", 3);
        q.run(64, {});
        check(near(q.value("Feedback"), 0.123) && near(q.value("Mix"), 0.77), name + "a project keeps the programs that do not sound");
        q.set("Program", 7);
        q.run(64, {});
        check(sound(q) == factory[7], name + "and those nobody changed");
    }
    // A preset is a program in its own place, chosen there. What the others have become stays.
    for (const bool active : {true, false})
    {
        const std::string name = active ? "running: " : "stopped: ";
        Plugin p;
        if (active)
            p.activate();
        const int64_t some = active ? 64 : 0;
        p.set("Program", 5);
        p.set("Mix", 0.11);
        p.run(some, {});
        p.set("Program", 9);
        p.set("Mix", 0.22);
        p.run(some, {});
        check(p.preset(list[5].key.c_str()) && p.value("Program") == 5.0 && sound(p) == factory[5], name + "a preset chooses its program, as it came");
        p.run(some, {});
        check(p.value("Program") == 5.0 && sound(p) == factory[5], name + "and stays there");
        p.set("Program", 9);
        p.run(some, {});
        check(near(p.value("Mix"), 0.22), name + "the program that sounded before keeps its edit");
        p.set("Program", 14);
        p.run(some, {});
        check(sound(p) == factory[14], name + "and the others are as they were");
        Plugin q;
        check(q.load(p.save()), name + "a project after a preset loads");
        q.set("Program", 9);
        q.run(0, {});
        check(near(q.value("Mix"), 0.22), name + "and has the edit");
    }
    // Program and values at one frame, in either order of the host's: PROGRAM comes first in the list.
    Plugin p;
    p.activate();
    const double firstMix = p.value("Mix");
    p.run(640, music, {setParam(100, p.id("Program"), 12), setParam(100, p.id("Mix"), 0.5)});
    check(p.value("Program") == 12.0 && near(p.value("Mix"), 0.5), "a value beside the program is the new program's");
    p.run(64, {}, {setParam(0, p.id("Program"), 0)});
    check(near(p.value("Mix"), firstMix), "not the old one's");
    // A host that takes no events now gets them later.
    p.out.clear();
    p.refuse = 5;
    p.run(64, {}, {setParam(0, p.id("Program"), 20)});
    for (int i = 0; i < 8; ++i)
        p.run(64, {});
    check(near(told(p, "Filter"), p.value("Filter")) && near(told(p, "Input"), p.value("Input")) && near(told(p, "Keep Bass"), p.value("Keep Bass")), "refused events come again");
    // The host's own value is newer than what waits to be told.
    p.out.clear();
    p.refuse = 2;
    p.run(64, {}, {setParam(0, p.id("Program"), 12)});
    p.run(64, {}, {setParam(0, p.id("Freq"), 0.9)});
    p.run(640, {});
    check(near(p.value("Freq"), 0.9) && ! near(told(p, "Freq"), 0.5), "nothing old overtakes the host");
}

void testState()
{
    Plugin a;
    a.activate();
    a.set("Program", 5);
    a.run(44100, music);
    a.set("Memory", 0);
    const std::vector<uint8_t> plain = a.save();
    check(plain.size() < 10500, "small without a recording: " + std::to_string(plain.size()));
    a.set("Write Protect", 1.0);
    a.set("Sync", 0);
    a.set("Operator 2", 0);
    a.set("Mix", 1.0);
    a.run(44100, music);
    const std::vector<uint8_t> saved = a.save();
    std::printf("    a state takes %zu bytes, with a protected memory %zu\n", plain.size(), saved.size());
    check(saved.size() > 196608 && saved.size() < 196608 + 10500, "a protected memory is saved");

    Plugin b; // loaded before it is active, as a host does
    check(b.load(saved) && b.save() == saved, "saves the same before it plays");
    b.activate();
    a.p->reset(a.p);
    a.now = b.now = 0;
    const Audio before = a.run(88200, {}), after = b.run(88200, {});
    check(after.peak() > 0.05 && difference(before, after) == 0.0, "a protected memory sounds the same: " + text(after.peak()) + ", " + text(difference(before, after)));
    check(b.save() == saved, "saves the same after it played");
    b.run(44100, music);
    check(b.save() == saved, "nothing is written to a protected memory");

    Plugin c; // loaded while it runs
    c.activate();
    c.run(44100, music);
    c.set("Program", 9);
    check(c.load(saved), "loads while running");
    check(c.save() == saved, "saves the same before the next block");
    c.out.clear();
    c.run(8192, {});
    check(c.value("Program") == 5.0 && sound(c) == sound(a), "a load changes no program");
    // The program that the host chose before has named most values, so the host hears those again: it may still have the
    // older ones on their way to its main thread.
    int untrue = 0;
    for (const Event& e : c.out)
        if (e.header.type == CLAP_EVENT_PARAM_VALUE)
        {
            double now = 0.0;
            c.params->get_value(c.p, e.param.param_id, &now);
            untrue += e.param.value != now || (e.header.flags & CLAP_EVENT_DONT_RECORD) == 0;
        }
    check(! c.out.empty() && untrue == 0, "and tells the host only what holds, not to be recorded: " + std::to_string(untrue) + " of " + std::to_string(c.out.size()));
    {
        Plugin quiet;
        quiet.activate();
        quiet.run(640, music);
        check(quiet.load(saved), "loads where no event has named a value");
        quiet.run(8192, {});
        check(quiet.out.empty() && quiet.save() == saved, "and tells the host nothing: " + std::to_string(quiet.out.size()));
    }
    check(c.run(44100, {}).peak() > 0.05, "sounds after loading while running");
    check(c.save() == saved, "saves the same after loading while running");
    check(c.load(plain) && c.save() == plain, "the first state loads again and is the same");
    c.run(6400, {});
    check(c.save() == plain, "also while it plays");
    {
        // A project with a recording, and before a block has played another one without.
        Plugin d;
        d.activate();
        check(d.load(saved) && d.load(plain) && d.load(saved) && d.load(plain), "loads in a row");
        d.run(640, {});
        check(d.save() == plain && d.value("Write Protect") == 0.0, "what was loaded last is what counts");
        for (int i = 0; i < 20; ++i)
        {
            check(d.load(i % 2 ? plain : saved), "loads");
            if (i % 3 == 0)
                d.run(64, music);
        }
        check(d.load(saved), "loads");
        d.run(640, {});
        check(d.save() == saved, "the last of many loads");
    }
    {
        // Loaded and saved without ever running, at another sample rate too
        Plugin d;
        check(d.load(saved), "loads for 48 kHz");
        d.activate(48000.0);
        check(d.run(48000, {}).peak() > 0.05 && d.save() == saved, "sounds at 48 kHz, and is saved the same");
        d.deactivate();
        d.activate();
        d.run(6400, {});
        check(d.save() == saved, "and back at 44.1 kHz");
    }
    // Values that a host set in a loaded instance, before it runs
    {
        Plugin d;
        check(d.load(plain), "loads");
        d.set("Mix", 0.2);
        d.set("Program", 6);
        d.set("Mix", 0.9);
        Plugin e;
        check(e.load(d.save()) && e.value("Program") == 6.0 && near(e.value("Mix"), 0.9), "own values on top of a state");
        e.set("Program", 5);
        check(near(e.value("Mix"), 0.2), "in their programs");
    }
    // Damaged data changes nothing.
    const std::vector<uint8_t> own = c.save();
    Rng rng{5};
    for (int i = 0; i < 200; ++i)
    {
        std::vector<uint8_t> bad(saved.begin(), saved.begin() + rng.below(static_cast<int>(i & 1 ? saved.size() : plain.size())));
        check(! c.load(bad) && c.save() == own, "a state cut short is refused");
    }
    for (int i = 0; i < 400; ++i)
    {
        std::vector<uint8_t> bad = i & 1 ? saved : plain;
        for (int k = 0; k < 4; ++k)
            bad[static_cast<size_t>(rng.below(static_cast<int>(std::min<size_t>(bad.size(), 7600))))] ^= static_cast<uint8_t>(1 + rng.below(255));
        if (c.load(bad)) // some bytes are free to change
            check(c.run(1024, music).finite(), "a changed state still runs");
    }
    check(c.load(own) && c.save() == own, "back");
}

// What a saved state holds: the program that sounds with its values, and all thirty as they are stored.
struct Saved
{
    int program = -1;
    std::vector<double> value; // of every parameter, by its number
    std::vector<double> sounding;
    std::vector<std::vector<double>> programs, formulas;
    std::vector<std::string> names;
    std::vector<uint8_t> memory;
    int kind = 0; // of that memory: 1 has 12 bits, 2 is the clear one
    uint32_t phase = 0;
};
Saved opened(const Plugin& p, const std::vector<uint8_t>& state)
{
    const auto number = [&](size_t at) {
        double v;
        std::memcpy(&v, &state[at], sizeof v);
        return v;
    };
    Saved s;
    const size_t count = state[1], bank = 3 + 12 * count + 1;
    constexpr size_t kEach = 20 + kStored * 8;
    std::map<clap_id, double> values;
    for (size_t i = 0; i < count; ++i)
        values[state[3 + 12 * i]] = number(3 + 12 * i + 4);
    for (const auto& [id, v] : values)
        s.value.push_back(v);
    s.program = static_cast<int>(values[p.id("Program")]);
    for (const char* name : kInPrograms)
        s.sounding.push_back(values[p.id(name)]);
    for (size_t i = 0; i < 30; ++i)
    {
        s.programs.emplace_back();
        s.names.emplace_back(reinterpret_cast<const char*>(&state[bank + i * kEach]));
        s.formulas.emplace_back();
        for (size_t k = 0; k < kStored; ++k)
            (k < kShared - kLater ? s.programs : s.formulas).back().push_back(number(bank + i * kEach + 20 + 8 * k));
    }
    const auto after = state.size() - 30 * kLater * 8;
    for (size_t i = 0; i < 30; ++i)
        for (size_t k = 0; k < kLater; ++k)
            s.programs[i].push_back(number(after + (i * kLater + k) * 8));
    const size_t held = bank + 30 * kEach;
    s.kind = state[held];
    uint32_t frames = 0;
    if (s.kind == 2)
    {
        std::memcpy(&frames, &state[held + 1], 4);
        std::memcpy(&s.phase, &state[held + 5], 4);
    }
    s.memory.assign(state.begin() + static_cast<long>(held + (s.kind == 2 ? 9 : 1)), state.begin() + static_cast<long>(after));
    check(s.memory.size() == (s.kind == 0 ? 0 : s.kind == 1 ? 196608 : frames * size_t(4)), "a memory in a state has its size");
    return s;
}
std::vector<std::vector<double>> factoryPrograms()
{
    Plugin p;
    return opened(p, p.save()).programs;
}
// The tile of a program on its page.
void choose(Plugin& p, int program)
{
    openPage(p, kBankTab);
    tap(p, 33, 65 + program / 10 * 46 + 22);
    tap(p, 72 + program % 5 * 142 + 69, 65 + program % 10 / 5 * 69 + 34);
}

// Everything that the two threads hand to each other arrives whole and in its order, whatever comes first.
void testHandover()
{
    const auto factory = factoryPrograms();
    // Edits on the panel, for a host that runs, one that only flushes, one that does nothing yet, and one that is stopped
    enum How
    {
        kRuns,
        kFlushes,
        kWaits,
        kStopped,
        kHows
    };
    static const char* const kNames[] = {"running: ", "flushing: ", "waiting: ", "stopped: "};
    for (int how = 0; how < kHows; ++how)
    {
        const std::string name = kNames[how];
        Plugin p;
        if (how != kStopped)
        {
            p.activate();
            p.run(640, music);
        }
        openPanel(p);
        const auto pass = [&] {
            if (how == kRuns)
                p.run(64, music);
            else if (how == kFlushes)
                p.flush();
        };
        // A hole in A0, then at once another program, and a hole in that one
        openPage(p, 0);
        bitCell(p, 1, 0);
        const double edited = p.value("2 High");
        check(edited != factory[0][kTwoHigh], name + "a hole");
        choose(p, 13);
        Saved s = opened(p, p.save());
        check(s.program == 13 && s.sounding == factory[13] && s.programs[13] == factory[13], name + "a program chosen on the panel is saved with its own values");
        check(near(s.programs[0][kTwoHigh], edited), name + "and the edit just before it stays with the program it was made in");
        // The panel shows the new program at once, and not the last one's values until the sound follows.
        const auto code = [&](Picture& pic) {
            auto surface = pic.surface();
            sixteen_screen_rect_t dirty[SIXTEEN_SCREEN_MAX_DIRTY];
            p.screen->render(p.p, &surface, true, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
        };
        openPage(p, 0);
        Picture early, late;
        code(early);
        pass();
        if (how != kWaits)
        {
            check(p.value("Program") == 13.0 && sound(p) == factory[13], name + "its values are there");
            code(late);
            int others = 0;
            for (int y = 66; y < 285; ++y)
                for (int x = 0; x < kW && (y < 106 || (y >= 136 && y < 176) || y >= 204); ++x) // both instructions, and the keys
                    others += *early.at(x, y) != *late.at(x, y);
            check(others == 0, name + "and were on the panel before: " + std::to_string(others) + " pixels differ");
        }
        // A hole goes into the new program's byte, also when its values are not there yet.
        const double hole = static_cast<double>(static_cast<int>(factory[13][kOneHigh]) ^ 0x80);
        if (how == kRuns)
        {
            choose(p, 25); // which has E0 there
            p.run(64, music);
            choose(p, 13);
            openPage(p, 0);
        }
        bitCell(p, 0, 0);
        const double after = p.value("1 High");
        check(after == hole && opened(p, p.save()).sounding[kOneHigh] == hole, name + "a hole in the new program: " + text(after));
        pass();
        if (how == kStopped)
            p.activate();
        if (how != kWaits)
        {
            p.run(640, music);
            check(p.value("1 High") == after, name + "outlasts the next block");
            s = opened(p, p.save());
            check(s.program == 13 && s.sounding[kOneHigh] == after && near(s.programs[0][kTwoHigh], edited), name + "and is saved");
        }
        else
        {
            p.run(640, music);
            check(near(opened(p, p.save()).programs[0][kTwoHigh], edited), name + "the first hole is where it was made");
        }
        // Undo goes back within a program, even when nothing has run since the edit.
        choose(p, 7);
        pass();
        openPage(p, 0);
        bitCell(p, 0, 0);
        bitCell(p, 1, 0);
        barKey(p, kUndoKey);
        barKey(p, kUndoKey);
        p.run(64, music);
        s = opened(p, p.save());
        check(s.programs[7] == factory[7] && s.sounding == factory[7], name + "two steps back");
        // CLEAR right after a program was chosen clears all of that one, also what looked clear in the last.
        for (int program = 0; program < 30; ++program)
        {
            choose(p, program);
            bankKey(p, kClearKey);
            pass();
            if (program % 4 == 3) // more would not fit into the queue
                p.run(64, music);
        }
        p.run(64, music);
        s = opened(p, p.save());
        int full = 0;
        for (int program = 1; program < 30; ++program)
            full += s.programs[static_cast<size_t>(program)] != s.programs[0];
        check(full == 0 && s.programs[0] != factory[0], name + "cleared programs that are not: " + std::to_string(full));
        p.screen->on_close(p.p);
    }

    // The host's choice of a program right after a load finds the loaded ones.
    std::vector<uint8_t> project;
    {
        Plugin a;
        a.set("Program", 12);
        a.set("Feedback", 0.91);
        a.set("Program", 0);
        project = a.save();
    }
    for (const bool amid : {false, true})
    {
        Plugin p;
        p.activate();
        p.set("Program", 12);
        p.set("Feedback", 0.11);
        p.set("Program", 3);
        p.run(640, music);
        if (amid) // the load ends while a block runs, and that block then chooses a program
        {
            p.amid = [&] { check(p.load(project), "loads amid a block"); };
            p.run(64, music, {setParam(10, p.id("Program"), 12)});
            p.run(64, music);
            p.set("Program", 12);
        }
        else
        {
            check(p.load(project), "loads");
            p.set("Program", 12);
        }
        p.run(640, music);
        check(near(p.value("Feedback"), 0.91), std::string(amid ? "amid a block: " : "before a block: ") + "the loaded program: " + text(p.value("Feedback")));
        p.set("Program", 3);
        p.run(64, music);
        check(sound(p) == factory[3], "and nothing of the old project is left");
        check(p.load(project), "loads again");
        p.run(64, music);
        check(p.save() == project, "and is all there");
    }

    // A recording is saved as it is now, not as it was loaded, however soon the protection goes.
    const auto tone = [](int64_t f, float& l, float& r) { l = r = static_cast<float>(0.5 * std::sin(0.05 * static_cast<double>(f))); };
    std::vector<uint8_t> recorded, open;
    {
        Plugin a;
        a.preset("six-kilohertz");
        a.set("Freq", 0.5);
        open = a.save();
        a.activate();
        a.run(88200, tone);
        a.set("Write Protect", 1.0);
        a.run(640, {});
        recorded = a.save();
    }
    for (int way = 0; way < 5; ++way)
    {
        const std::string name = "way " + std::to_string(way) + ": ";
        Plugin p;
        p.playing = false;
        p.activate();
        p.run(640, music);
        if (way == 2)
            p.deactivate();
        check(p.load(recorded), name + "loads");
        if (way == 0)
            check(p.load(open), name + "loads another before a block");
        if (way == 1 || way == 2)
            p.set("Write Protect", 0.0);
        if (way == 2)
            p.activate();
        if (way == 3)
        {
            p.run(64, {});
            check(p.load(open), name + "loads another after a block");
        }
        if (way == 4)
            p.run(64, {}, {setParam(0, p.id("Write Protect"), 0.0)});
        p.run(88200, music);
        p.set("Write Protect", 1.0);
        p.run(640, {});
        const auto state = p.save();
        check(opened(p, state).memory.size() == 196608 && opened(p, state).memory != opened(p, recorded).memory, name + "not the loaded recording again");
        Plugin q;
        q.playing = false;
        check(q.load(state), name + "loads what was saved");
        q.activate();
        p.p->reset(p.p);
        const Audio one = p.run(88200, {}), two = q.run(88200, {});
        check(one.peak() > 0.05 && difference(one, two) == 0.0, name + "sounds like it: " + text(difference(one, two)));
    }
    {
        // A preset straight after a project keeps the project's recording and programs.
        Plugin p;
        p.playing = false;
        p.activate();
        p.run(640, music);
        check(p.load(recorded) && p.preset("howl"), "a preset right after a project");
        check(opened(p, p.save()).memory == opened(p, recorded).memory, "saves the project's recording at once");
        p.run(6400, music);
        check(opened(p, p.save()).memory == opened(p, recorded).memory, "and later");
    }

    {
        // Triplet eighths at 120 bpm would need a clock of 393 kHz. It runs at half of that, which makes them triplet
        // quarters, and the panel says so.
        Picture pictures[3];
        for (int i = 0; i < 3; ++i)
        {
            Plugin p;
            p.activate();
            openPanel(p);
            p.set("Memory", 0); // the one whose sample rate is the clock
            p.set("Sync", 2);
            p.set("Cycle", 6 - i);
            p.run(6400, music);
            auto s = pictures[i].surface();
            sixteen_screen_rect_t dirty[SIXTEEN_SCREEN_MAX_DIRTY];
            p.screen->render(p.p, &s, true, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
            p.screen->on_close(p.p);
        }
        int others[2] = {};
        for (int y = 0; y < 204; ++y)
            for (int x = 0; x < kW && (y < 26 || y >= 183); ++x) // the clock at the top, and the times of the second instruction
                for (int i = 0; i < 2; ++i)
                    others[i] += *pictures[i].at(x, y) != *pictures[i + 1].at(x, y);
        check(others[0] == 0 && others[1] > 100, "the times on the panel are those of the halved clock: " + std::to_string(others[0]) + " pixels differ, and with another " + std::to_string(others[1]));
    }

    // The host hears of every change: refused reports come again when it asks what there is to do.
    for (const bool active : {false, true})
    {
        Plugin p;
        if (active)
            p.activate();
        p.refuse = 1;
        p.host.forget();
        p.set("Program", 20);
        check(p.host.callbacks > 0 && p.out.empty(), "a refused report asks for a callback");
        p.p->on_main_thread(p.p);
        check(p.host.flushes > 0, "which asks for another flush");
        p.flush();
        check(told(p, "Mix") == factory[20][19] || factory[20][19] == factory[0][19], "with the reports");
        check(near(told(p, "Input"), factory[20][11]), "all of them");
        p.host.forget();
        p.p->on_main_thread(p.p);
        check(p.host.flushes == 0, "and then no more");
    }
    {
        // An open page on a silent track follows the host's knobs.
        Plugin p;
        p.activate();
        openPanel(p);
        Picture pic;
        auto s = pic.surface();
        sixteen_screen_rect_t dirty[SIXTEEN_SCREEN_MAX_DIRTY];
        for (int i = 0; i < 300; ++i)
        {
            p.run(735, {});
            p.screen->render(p.p, &s, false, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
        }
        for (const bool block : {true, false})
        {
            p.host.forget();
            if (block)
                p.run(64, {}, {setParam(5, p.id("1 High"), 0xaa)});
            else
                p.set("Operator 2", 3);
            check(p.host.redraws == 1, "a turned knob asks for a picture");
            check(p.screen->render(p.p, &s, false, dirty, SIXTEEN_SCREEN_MAX_DIRTY) > 0, "which shows it");
        }
        p.screen->on_close(p.p);
    }
    {
        // A track that sleeps with a protected memory is saved without waiting for its audio.
        Plugin p;
        p.activate();
        p.run(44100, {});
        p.set("Write Protect", 1.0);
        p.run(640, {});
        double least[2] = {1.0e9, 1.0e9};
        for (int i = 0; i < 16; ++i)
        {
            if (i == 8)
                p.deactivate(); // now there is nothing to wait for
            const auto from = std::chrono::steady_clock::now();
            check(p.save().size() > 196608, "a protected memory without a sound is saved");
            least[i / 8] = std::min(least[i / 8], std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
        }
        check(least[0] < 2.0 * least[1] + 4.0, "at once: " + text(least[0]) + " ms, stopped " + text(least[1]) + " ms");
    }
    // Quiet sounds count, however long it was silent before.
    double loud[2];
    for (const bool rested : {false, true})
    {
        Plugin p;
        p.playing = false;
        p.activate();
        p.set("Sync", 0);
        p.set("Freq", 0.068);
        p.set("Operator 2", 0);
        p.set("Feedback", 0);
        p.set("Mix", 1);
        p.set("Duck", 0);
        p.set("Input", 1.0);
        p.set("Output", 1.0);
        p.set("Limiter", 0.0);
        if (rested)
            check(p.run(44100, {}).asleep, "rests");
        loud[rested] = p.run(44100, [](int64_t f, float& l, float& r) { l = r = static_cast<float>(8.0e-6 * std::sin(0.0427 * static_cast<double>(f))); }).peak();
    }
    check(loud[0] > 0.5 && loud[1] > 0.5, "a sound at -102 dB: " + text(loud[0]) + ", after a rest " + text(loud[1]));
    // Tempos that no host should send
    for (const double tempo : {static_cast<double>(INFINITY), static_cast<double>(NAN), 0.0, -120.0, 1.0e300, 1.0e-300})
    {
        Plugin p;
        p.tempo = tempo;
        p.playing = false;
        p.activate();
        check(p.run(6400, music).finite(), "tempo " + text(tempo));
    }
}

// A host that applies the events of a block, its own and then those it gets, only after it, as DriftOS does with the
// latter. After a load it reads all values again. What it records are the values without CLAP_EVENT_DONT_RECORD.
struct Mirror
{
    Plugin& p;
    std::map<clap_id, double> seen;
    std::map<clap_id, std::vector<double>> recorded;
    explicit Mirror(Plugin& plugin) : p(plugin) { read(); }
    void read()
    {
        for (uint32_t i = 0; i < p.params->count(p.p); ++i)
        {
            clap_param_info_t info{};
            p.params->get_info(p.p, i, &info);
            p.params->get_value(p.p, info.id, &seen[info.id]);
        }
    }
    void block(const std::vector<Timed>& events = {}, const Source& source = music)
    {
        p.out.clear();
        p.run(64, source, events);
        for (const Timed& t : events)
            if (t.e.header.type == CLAP_EVENT_PARAM_VALUE)
                seen[t.e.param.param_id] = t.e.param.value;
        for (const Event& e : p.out)
            if (e.header.type == CLAP_EVENT_PARAM_VALUE)
            {
                seen[e.param.param_id] = e.param.value;
                if (! (e.header.flags & CLAP_EVENT_DONT_RECORD))
                    recorded[e.param.param_id].push_back(e.param.value);
            }
    }
    int wrong() const
    {
        int n = 0;
        for (const auto& [id, v] : seen)
        {
            double now = 0.0;
            p.params->get_value(p.p, id, &now);
            n += now != v;
        }
        return n;
    }
};

// Two things within one block, where one overtakes the other.
void testCrossings()
{
    Plugin first;
    makeOld(first);
    const Saved whole = opened(first, first.save());
    const auto& factory = whole.programs;
    // The panel edits program 3 while a block runs that then takes program 9. The edit belongs to program 3.
    struct Edit
    {
        const char* name;
        std::function<void(Plugin&)> make;
        int undo; // steps back
    };
    const auto press = [](int action) {
        return [action](Plugin& p) {
            openPage(p, kBankTab);
            bankKey(p, action);
        };
    };
    const Edit edits[] = {{"CLEAR", press(kClearKey), 1},
                          {"RANDOM", press(kRandomKey), 1},
                          {"PASTE", press(kPasteKey), 1},
                          {"a hole", [](Plugin& p) { openPage(p, 0), bitCell(p, 0, 0); }, 1},
                          {"a drag",
                           [](Plugin& p) {
                               openPage(p, 0);
                               p.screen->touch(p.p, SIXTEEN_TOUCH_DOWN, 100, 80);
                               p.screen->touch(p.p, SIXTEEN_TOUCH_MOVE, 130, 80); // from here on it turns
                               p.screen->touch(p.p, SIXTEEN_TOUCH_MOVE, 150, 80);
                               p.screen->touch(p.p, SIXTEEN_TOUCH_UP, 160, 80);
                           },
                           1}};
    for (const Edit& e : edits)
        for (const bool late : {false, true}) // before the block takes the other program, or after
        {
            const std::string name = std::string(e.name) + (late ? " after a program: " : " before a program: ");
            Plugin p;
            p.activate();
            makeOld(p);
            p.run(640, music);
            openPanel(p);
            p.set("Program", 20);
            press(kCopyKey)(p); // for PASTE
            p.set("Program", 3);
            p.run(640, music);
            Mirror host(p);
            const int first = late ? 9 : 3, other = late ? 3 : 9;
            const Timed event = setParam(late ? 0 : 10, p.id("Program"), 9);
            if (late)
            {
                host.block({event});
                e.make(p);
            }
            else
            {
                p.amid = [&] { e.make(p); };
                host.block({event});
            }
            const auto early = p.save();
            for (int i = 0; i < 4; ++i)
                host.block();
            Saved s = opened(p, p.save());
            check(p.save() == early, name + "a save before the next block has it as well");
            check(s.program == 9 && s.programs[static_cast<size_t>(other)] == factory[static_cast<size_t>(other)], name + "the other program stays as it was");
            check(s.programs[static_cast<size_t>(first)] != factory[static_cast<size_t>(first)], name + "the edit is in its own");
            check(s.sounding == s.programs[9], name + "and that is what sounds");
            check(host.wrong() == 0, name + "values that the host has wrong: " + std::to_string(host.wrong()));
            check(! p.gestureFault, name + "gestures");
            for (const auto& [id, n] : p.open)
                check(n == 0, name + "a gesture without an end");
            // UNDO takes it back where it was made.
            p.set("Program", first);
            p.run(64, music);
            for (int i = 0; i < e.undo; ++i)
                press(kUndoKeyOfBank)(p);
            p.run(64, music);
            s = opened(p, p.save());
            check(s.programs == factory, name + "UNDO brings all of it back");
            check(s.names == whole.names, name + "and the name");
            p.screen->on_close(p.p);
        }
    {
        // A finger that goes on while another program comes: it turned a value of the one before, so its drag is over.
        Plugin p;
        p.activate();
        makeOld(p);
        p.run(640, music);
        openPanel(p);
        p.set("Program", 3);
        openPage(p, 0);
        p.screen->touch(p.p, SIXTEEN_TOUCH_DOWN, 100, 80);
        p.screen->touch(p.p, SIXTEEN_TOUCH_MOVE, 130, 80);
        p.screen->touch(p.p, SIXTEEN_TOUCH_MOVE, 150, 80);
        p.run(64, music, {setParam(5, p.id("Program"), 9)});
        p.screen->touch(p.p, SIXTEEN_TOUCH_MOVE, 190, 80);
        p.screen->touch(p.p, SIXTEEN_TOUCH_UP, 190, 80);
        p.run(64, music);
        Saved s = opened(p, p.save());
        check(s.programs[3] != factory[3] && s.programs[9] == factory[9] && ! p.gestureFault, "a finger edits the program that it began in");
        for (const auto& [id, n] : p.open)
            check(n == 0, "a drag that another program ended goes on for the host");
        for (const int program : {9, 3})
        {
            p.set("Program", program);
            p.run(64, music);
            press(kUndoKeyOfBank)(p);
            p.run(64, music);
        }
        check(opened(p, p.save()).programs == factory, "and UNDO goes back in both");
        p.screen->on_close(p.p);
    }
    {
        // An action comes whole or not at all, however long nobody asks for the edits.
        int half = 0, refused = 0;
        for (int program = 0; program < 30; ++program)
        {
            Plugin p;
            p.activate();
            makeOld(p);
            p.set("Program", program);
            p.run(64, music);
            openPanel(p);
            std::vector<double> cleared, last;
            for (int i = 0; i < 120; ++i)
            {
                press(i % 2 ? kUndoKeyOfBank : kClearKey)(p);
                const auto now = opened(p, p.save()).programs[static_cast<size_t>(program)];
                if (i == 0)
                    cleared = now;
                half += now != cleared && now != factory[static_cast<size_t>(program)];
                refused += now == last;
                last = now;
            }
            p.screen->on_close(p.p);
        }
        check(half == 0 && refused > 30, "actions done by halves: " + std::to_string(half) + ", not at all: " + std::to_string(refused));
    }

    std::vector<uint8_t> project;
    {
        Plugin a;
        a.set("Program", 12);
        a.set("Feedback", 0.91);
        a.set("Mix", 0.33);
        a.set("Program", 0);
        a.set("Mix", 0.21);
        project = a.save();
    }
    {
        // An edit for the program that has gone is no value to record: it would be played back into another one.
        Plugin p;
        p.activate();
        makeOld(p);
        for (const int program : {9, 3})
        {
            p.set("Program", program);
            for (const char* name : {"2 High", "2 Low", "1 High", "1 Low"})
                p.set(name, 0x35);
        }
        p.run(640, music);
        openPanel(p);
        openPage(p, 0);
        Mirror host(p);
        p.amid = [&] { bitCell(p, 1, 0), bitCell(p, 0, 0); };
        host.block({setParam(10, p.id("Program"), 9)});
        for (int i = 0; i < 4; ++i)
            host.block();
        const Saved s = opened(p, p.save());
        check(s.programs[9][kTwoHigh] == 0x35 && s.programs[3][kTwoHigh] != 0x35 && host.wrong() == 0 && host.recorded.empty(),
              "an edit for a program that has gone is not recorded: " + std::to_string(host.recorded.size()) + " are, " + std::to_string(host.wrong()) + " wrong");
        bitCell(p, 1, 0);
        host.block();
        check(host.recorded.size() == 1 && host.recorded[p.id("2 High")] == std::vector<double>{p.value("2 High")}, "one for the program that sounds is");
        p.screen->on_close(p.p);
    }
    {
        // The host's value is newer than a report that waits.
        Plugin p;
        p.activate();
        makeOld(p);
        p.run(640, music);
        Mirror host(p);
        host.block({setParam(10, p.id("Program"), 12)});
        host.block({setParam(10, p.id("Mix"), 0.77)});
        for (int i = 0; i < 4; ++i)
            host.block();
        check(near(p.value("Mix"), 0.77) && host.wrong() == 0, "a report does not undo the host's own value: " + std::to_string(host.wrong()) + " wrong");
    }
    for (int kind = 0; kind < 2; ++kind)
        for (int what = 0; what < 3; ++what)
        {
            // A load amid a block that began with reports or with edits of the panel, or whose event comes after it
            const std::string name = std::string(kind ? "a preset" : "a state") + " amid a block with " + (what == 0 ? "reports: " : what == 1 ? "edits: " : "an event: ");
            Plugin p;
            p.activate();
            makeOld(p);
            p.run(640, music);
            openPanel(p);
            Mirror host(p);
            if (what == 0)
                host.block({setParam(10, p.id("Program"), 12)});
            if (what == 1)
            {
                openPage(p, 0);
                bitCell(p, 0, 0);
                bitCell(p, 1, 0);
            }
            p.amid = [&] {
                check(kind ? p.preset("howl") : p.load(project), name + "loads");
                host.read();
            };
            host.block({what == 2 ? setParam(63, p.id("Mix"), 0.77) : setParam(63, p.id("Notes"), 0)});
            for (int i = 0; i < 4; ++i)
                host.block();
            check(host.wrong() == 0, name + "values that the host has wrong: " + std::to_string(host.wrong()));
            check(kind ? p.value("Program") != 12.0 && p.value("Program") != 0.0 : p.save() == project, name + "is there");
            p.screen->on_close(p.p);
        }
    {
        // A preset leaves alone what the block that runs still does to the other programs.
        Plugin p;
        p.activate();
        makeOld(p);
        p.run(640, music);
        p.set("Program", 3);
        p.run(64, music);
        p.amid = [&] { check(p.preset("howl"), "a preset amid a block"); };
        p.run(64, music, {setParam(5, p.id("Feedback"), 0.123), setParam(6, p.id("Program"), 9), setParam(7, p.id("Feedback"), 0.234), setParam(8, p.id("Program"), 10)});
        p.run(640, music);
        Saved s = opened(p, p.save());
        check(near(s.programs[3][kBack], 0.123), "keeps the last edit of the program that sounded");
        check(near(s.programs[9][kBack], 0.234), "and of one that came and went");
        const int howl = s.program;
        check(howl != 3 && howl != 9 && howl != 10 && s.sounding == factoryPrograms()[static_cast<size_t>(howl)], "and is what sounds");
        // One after another, and after a project, they come in their order.
        check(p.load(project) && p.preset("howl") && p.preset("worn-reel") && p.preset("howl"), "loads and presets");
        const auto early = p.save();
        p.run(64, music);
        s = opened(p, p.save());
        check(p.save() == early && s.program == howl && s.sounding == factoryPrograms()[static_cast<size_t>(howl)] && near(s.programs[12][kBack], 0.91),
              "come one after the other");
    }
    {
        // An edit older than a load is gone with what it changed, in a save before the next block as well.
        Plugin p;
        p.activate();
        makeOld(p);
        p.run(640, music);
        openPanel(p);
        openPage(p, 0);
        bitCell(p, 1, 0);
        choose(p, 7);
        check(p.load(project), "loads");
        check(p.save() == project, "an edit older than a load is not in the save");
        p.run(64, music);
        check(p.save() == project, "nor in the sound");
        // One older than the host's value gives way to it.
        openPage(p, 0);
        p.amid = [&] { bitCell(p, 1, 0); };
        p.run(64, music, {setParam(10, p.id("2 High"), 0x11)});
        check(opened(p, p.save()).sounding[kTwoHigh] == 0x11, "the host's newer value is saved: " + text(opened(p, p.save()).sounding[kTwoHigh]));
        p.run(64, music);
        check(p.value("2 High") == 0x11, "and stays: " + text(p.value("2 High")));
        p.screen->on_close(p.p);
    }
    {
        // Reports go out before the plug-in sleeps, and a host that stops it is asked to fetch them.
        Plugin p;
        p.activate();
        makeOld(p);
        check(p.run(44100, {}).asleep, "sleeps");
        const auto untold = [&](int from, int to) { // values that the other program has and nobody reported
            int n = 0;
            for (size_t k = 0; k < kShared; ++k)
                n += factory[static_cast<size_t>(from)][k] != factory[static_cast<size_t>(to)][k] && told(p, kInPrograms[k]) != factory[static_cast<size_t>(to)][k];
            return n;
        };
        p.out.clear();
        p.run(6400, {}, {setParam(10, p.id("Program"), 12)});
        check(untold(0, 12) == 0, "a silent track reports a program's values, but for " + std::to_string(untold(0, 12)));
        p.out.clear();
        p.run(64, music, {setParam(10, p.id("Program"), 20)});
        p.host.forget();
        p.deactivate();
        check(p.host.flushes > 0, "reports that wait when it is stopped ask for a flush");
        p.flush();
        check(untold(12, 20) == 0, "which brings them, but for " + std::to_string(untold(12, 20)));
        // The same for an edit that no block has taken.
        p.activate();
        makeOld(p);
        p.run(64, music);
        openPanel(p);
        openPage(p, 0);
        bitCell(p, 1, 0);
        p.host.forget();
        p.out.clear();
        p.deactivate();
        check(p.host.flushes > 0 && p.out.empty(), "an edit that waits when it is stopped asks for a flush");
        p.flush();
        check(told(p, "2 High") != -999.0 && told(p, "2 High") == p.value("2 High"), "which brings it: " + text(told(p, "2 High")));
        p.screen->on_close(p.p);
    }
    for (const bool asleep : {false, true})
    {
        // The clock in the line at the top is the one that its knob shows, to the same digit.
        Plugin p;
        p.activate();
        makeOld(p);
        openPanel(p);
        p.set("Sync", 0);
        openPage(p, 1);
        const auto top = [&](double hz) {
            p.set("Freq", hz / 88200.0);
            p.run(44100, asleep ? Source{} : Source{music});
            Picture picture;
            auto s = picture.surface();
            sixteen_screen_rect_t dirty[SIXTEEN_SCREEN_MAX_DIRTY];
            p.screen->render(p.p, &s, true, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
            std::vector<uint32_t> letters;
            for (int y = 0; y < 26; ++y)
                for (int x = 500; x < 646; ++x) // right of it is how long a cycle takes
                    letters.push_back(*picture.at(x, y));
            return letters;
        };
        for (const double k : {7.9, 12.3, 43.7})
        {
            const auto middle = top(k * 1000.0);
            check(top(k * 1000.0 - 48.0) == middle && top(k * 1000.0 + 48.0) == middle && top(k * 1000.0 + 52.0) != middle,
                  "the clock's text around " + text(k) + (asleep ? " kHz, asleep" : " kHz"));
        }
        p.screen->on_close(p.p);
    }
    // A track that sleeps shows the clock it will have. The pictures are those of one that was set before it fell asleep.
    for (int way = 0; way < 3; ++way) // an event in a block, a flush, a finger
        for (const int page : {0, 1})
        {
            Picture pictures[2];
            int wide = 0;
            for (int early = 0; early < 2; ++early)
            {
                Plugin p;
                p.activate();
                makeOld(p);
                openPanel(p);
                const std::vector<std::pair<const char*, double>> sets =
                    way == 2 ? std::vector<std::pair<const char*, double>>{{"Sync", 0}, {"Freq", 0.25}} : std::vector<std::pair<const char*, double>>{{"Sync", 2}, {"Cycle", 6}};
                const auto set = [&] {
                    for (const auto& [name, v] : sets)
                        if (way == 0)
                            p.run(64, {}, {setParam(5, p.id(name), v)});
                        else
                            p.set(name, v);
                };
                openPage(p, page);
                if (early)
                    set();
                p.run(6400, music);
                p.p->reset(p.p);
                check(p.run(44100 * 4, {}).asleep, "sleeps");
                if (! early)
                    set();
                auto s = pictures[early].surface();
                sixteen_screen_rect_t dirty[SIXTEEN_SCREEN_MAX_DIRTY];
                p.screen->render(p.p, &s, true, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
                p.screen->on_close(p.p);
            }
            for (int y = 0; y < 285; ++y)
                for (int x = 0; x < kW && (y < 26 || y >= 64) && (page != 0 || (y - 64) % 70 < 40 || (y - 64) % 70 > 47); ++x) // the heads, and the lamps under the bits, show where the memory stands
                    wide += *pictures[0].at(x, y) != *pictures[1].at(x, y);
            check(wide == 0, "a sleeping track's page " + std::to_string(page) + ", way " + std::to_string(way) + ": " + std::to_string(wide) + " pixels of the old clock");
        }

    {
        // RESET and then PROTECT: what is protected is empty, although nobody has cleared all of it yet.
        Plugin p;
        p.playing = false;
        p.activate();
        makeOld(p);
        p.run(88200, music);
        p.run(64, {}, {setParam(0, p.id("Reset"), 1), setParam(0, p.id("Write Protect"), 1)});
        const auto memory = opened(p, p.save()).memory;
        size_t loud = 0;
        for (size_t i = 0; i + 2 < memory.size(); i += 3)
            loud += memory[i] != 0 || memory[i + 1] != 0 || memory[i + 2] != 0;
        check(memory.size() == 196608 && loud < 2048, "RESET, then PROTECT: places that still hold a sound: " + std::to_string(loud));
    }
    for (const bool asleep : {false, true})
    {
        // The same from the panel, saved before the next block takes the two over, and after it.
        Plugin p;
        p.playing = false;
        p.activate();
        makeOld(p);
        p.set("Feedback", 0.0);
        p.run(88200, music);
        if (asleep)
            check(p.run(44100 * 60, {}).asleep, "sleeps");
        openPanel(p);
        openPage(p, 1);
        barKey(p, kResetKey);
        barKey(p, kProtectKey);
        const auto early = p.save();
        p.flush();
        const auto memory = opened(p, early).memory;
        check(p.save() == early && memory.size() == 196608 && std::all_of(memory.begin(), memory.end(), [](uint8_t b) { return b == 0; }),
              std::string("RESET and PROTECT on the panel are both in a save at once") + (asleep ? ", asleep" : ""));
        p.screen->on_close(p.p);
    }
    {
        // A memory protected in its sleep by an event is one that nobody writes to, so that no save has to wait.
        Plugin p;
        p.activate();
        makeOld(p);
        check(p.run(44100, {}).asleep, "sleeps");
        double least[2] = {1.0e9, 1.0e9};
        for (int i = 0; i < 12; ++i)
        {
            const bool event = i % 2 != 0;
            const Timed on = setParam(0, p.id("Write Protect"), 1);
            p.set("Write Protect", 0); // from here on the engine may write
            if (event)
                p.run(64, {}, {on});
            else
                p.set("Write Protect", 1);
            const auto from = std::chrono::steady_clock::now();
            check(p.save().size() > 196608, "saved with its memory");
            least[event] = std::min(least[event], std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
        }
        check(least[1] < least[0] + 5.0, "protected by an event it is saved as fast: " + text(least[1]) + " ms, by a flush " + text(least[0]) + " ms");
    }
#if ! REENCODE_SANITIZED
    {
        // Every load brings a memory of a quarter of a megabyte. The old ones go.
        Plugin p;
        p.activate();
        makeOld(p);
        p.set("Write Protect", 1);
        p.run(64, {});
        const auto state = p.save();
        const auto most = [] {
            rusage r{};
            getrusage(RUSAGE_SELF, &r);
#ifdef __APPLE__
            return static_cast<double>(r.ru_maxrss) / 1048576.0;
#else
            return static_cast<double>(r.ru_maxrss) / 1024.0;
#endif
        };
        openPanel(p);
        const auto loads = [&](int n, bool more = false) {
            for (int i = 0; i < n; ++i)
            {
                if (more) // one for a bounce, which the load overtakes
                    barKey(p, kBounceKey);
                check(p.load(state), "loads");
                p.run(64, {});
            }
        };
        loads(50);
        const double before = most();
        loads(600);
        check(most() - before < 50.0, "600 loads leave " + text(most() - before) + " MB behind");
        loads(600, true);
        check(most() - before < 50.0, "600 bounces that a load overtakes leave " + text(most() - before) + " MB behind");
        p.screen->on_close(p.p);
    }
#endif
}

// Everything a host and a finger can do, at random. A save has to hold what the sound will take over, and in the end the
// host's picture of the values has to be right and no gesture open.
void testAnything(int rounds, uint32_t seed = 41)
{
    std::vector<std::vector<uint8_t>> projects;
    for (int k = 0; k < 6; ++k)
    {
        Plugin a;
        a.playing = false;
        for (int program = 0; program < 30; ++program)
        {
            a.set("Program", program);
            a.set("Freq", 0.1 * (k + 1));
            a.set("Mix", 0.01 * program + 0.1 * (k + 1));
        }
        a.set("Program", k * 3);
        if (k % 2)
        {
            a.activate();
            a.run(6000, music);
            a.set("Write Protect", 1);
            a.run(640, {});
        }
        projects.push_back(a.save());
    }
    const std::vector<PresetName> list = presetList();
    Rng rng{seed};
    int early = 0, values = 0, host = 0, gestures = 0;
    std::string first;
    for (int round = 0; round < rounds; ++round)
    {
        Plugin p;
        Mirror mirror(p);
        std::string steps;
        const auto fault = [&](int& count, const char* what) {
            if (count++ == 0)
                first += std::string(" (") + what + ":" + steps + ")";
        };
        const auto random = [&] {
            clap_param_info_t info{};
            p.params->get_info(p.p, static_cast<uint32_t>(rng.below(static_cast<int>(p.params->count(p.p)))), &info);
            const double v = info.min_value + (info.max_value - info.min_value) * rng.below(1001) / 1000.0;
            return setParam(rng.below(64), info.id, info.flags & CLAP_PARAM_IS_STEPPED ? std::round(v) : v);
        };
        const auto heard = [&] { // what came out goes to the host
            for (const Event& e : p.out)
                if (e.header.type == CLAP_EVENT_PARAM_VALUE)
                    mirror.seen[e.param.param_id] = e.param.value;
            p.out.clear();
        };
        openPanel(p);
        for (int i = 0; i < 60; ++i)
        {
            const int step = rng.below(13);
            steps += " " + std::to_string(step);
            if (rng.below(6) == 0)
                p.refuse = rng.below(4); // so many events find no room at the host
            switch (step)
            {
            case 0: p.active ? p.deactivate() : p.activate(); break;
            case 1:
            case 2:
                if (p.active)
                {
                    std::vector<Timed> events;
                    for (int k = rng.below(4); k > 0; --k)
                        events.push_back(random());
                    if (rng.below(3) == 0)
                        events.push_back(note(rng.below(64), rng.below(2) ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF, 40 + rng.below(60)));
                    std::stable_sort(events.begin(), events.end(), [](const Timed& a, const Timed& b) { return a.at < b.at; });
                    heard();
                    mirror.block(events);
                    p.out.clear();
                }
                break;
            case 3:
            {
                const Timed t = random();
                clap_param_info_t info{};
                for (uint32_t k = 0; k < p.params->count(p.p) && info.id != t.e.param.param_id; ++k)
                    p.params->get_info(p.p, k, &info);
                heard();
                p.set(info.name, t.e.param.value);
                mirror.seen[info.id] = t.e.param.value;
                heard();
                break;
            }
            case 4: p.flush(); break;
            case 5:
            case 6: tap(p, rng.below(kW), rng.below(kH)); break;
            case 7:
                p.screen->touch(p.p, SIXTEEN_TOUCH_DOWN, rng.below(kW), rng.below(kH));
                p.screen->touch(p.p, SIXTEEN_TOUCH_MOVE, rng.below(kW), rng.below(kH));
                break;
            case 8: p.screen->touch(p.p, SIXTEEN_TOUCH_UP, rng.below(kW), rng.below(kH)); break;
            case 9:
                heard();
                p.load(projects[static_cast<size_t>(rng.below(6))]);
                mirror.read();
                break;
            case 10:
                heard();
                p.preset(list[static_cast<size_t>(rng.below(30))].key.c_str());
                mirror.read();
                break;
            case 11: choose(p, rng.below(30)); break;
            default: p.screen->selector_turn(p.p, rng.below(2) ? 1 : -1); break;
            }
            heard();
            if (rng.below(2))
                continue;
            const auto before = p.save();
            const int refuse = p.refuse;
            p.flush();
            heard();
            p.refuse = refuse;
            if (p.save() != before)
            {
                const auto after = p.save();
                size_t at = 0;
                while (at < std::min(after.size(), before.size()) && after[at] == before[at])
                    ++at;
                fault(early, ("a save differs after a flush, " + std::to_string(before.size()) + " and " + std::to_string(after.size()) + " bytes, from " + std::to_string(at) + " on").c_str());
            }
            const Saved s = opened(p, before);
            std::vector<double> now;
            for (const auto& [id, v] : mirror.seen)
                p.params->get_value(p.p, id, &now.emplace_back());
            if (now != s.value)
                fault(values, "a value is not the saved one");
        }
        p.screen->on_close(p.p);
        p.refuse = 0;
        for (int k = 0; k < 8; ++k)
        {
            p.p->on_main_thread(p.p);
            p.active ? static_cast<void>(p.run(64, {})) : p.flush();
            heard();
        }
        if (mirror.wrong())
            fault(host, "the host shows a wrong value");
        bool open = p.gestureFault;
        for (const auto& [id, n] : p.open)
            open |= n != 0;
        if (open)
            fault(gestures, "a gesture is open or out of order");
    }
    check(early + values + host + gestures == 0, "of " + std::to_string(rounds) + " rounds of anything: " + std::to_string(early) + " early saves, " + std::to_string(values) +
                                                      " values, " + std::to_string(host) + " pictures of the host, " + std::to_string(gestures) + " gestures" + first);
}

// Saves and presets beside an audio thread that changes the program in every block: each state is all of one moment, so
// every program in it is as it came.
void testMoments(int rounds)
{
    const auto factory = factoryPrograms();
    Plugin p;
    p.activate();
    std::atomic<bool> stop{false};
    std::atomic<int> blocks{0};
    std::thread audio([&] {
        Rng rng{11};
        const clap_id program = p.id("Program"), notes = p.id("Notes");
        p.run(64, {}, {setParam(0, notes, 3)}); // keys choose programs as well
        while (! stop.load(std::memory_order_relaxed))
        {
            if (rng.below(2))
                p.run(16, {}, {setParam(0, program, rng.below(30))});
            else
                p.run(16, {}, {note(0, CLAP_EVENT_NOTE_ON, 40 + rng.below(40)), note(8, CLAP_EVENT_NOTE_OFF, -1)});
            p.out.clear();
            if (++blocks % 8 == 0) // a host waits for its next period
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });
    const std::vector<PresetName> list = presetList();
    Rng rng{29};
    int wrong = 0, mixed = 0;
    for (int i = 0; i < rounds; ++i)
    {
        if (i % 3 == 0)
            p.preset(list[static_cast<size_t>(rng.below(30))].key.c_str());
        const Saved s = opened(p, p.save());
        wrong += s.programs != factory;
        mixed += s.sounding != factory[static_cast<size_t>(s.program)];
    }
    stop = true;
    audio.join();
    check(blocks > rounds / 50 && wrong == 0 && mixed == 0, std::to_string(wrong) + " of " + std::to_string(rounds) + " states with a changed program, " +
                                                               std::to_string(mixed) + " with the values of another, in " + std::to_string(blocks) + " blocks");
    check(opened(p, p.save()).programs == factory, "and in the end nothing was lost");

    // Loads beside it: a save straight after one is that state, taken over already or not or just now.
    std::vector<uint8_t> states[2];
    for (int i = 0; i < 2; ++i)
    {
        Plugin q;
        for (int program = 0; program < 30; ++program)
        {
            q.set("Program", program);
            q.set("Mix", i ? 0.25 : 0.75);
            q.set("Freq", i ? 0.3 : 0.6);
        }
        states[i] = q.save();
    }
    stop = false;
    std::thread silent([&] {
        while (! stop.load(std::memory_order_relaxed))
            p.run(1, {}), p.out.clear();
    });
    int other = 0;
    for (int i = 0; i < rounds * 2; ++i)
    {
        const auto& state = states[i % 2];
        const bool loaded = p.load(state);
        for (int wait = 0; wait < i % 50; ++wait)
            std::atomic_signal_fence(std::memory_order_seq_cst);
        other += ! loaded || p.save() != state;
    }
    stop = true;
    silent.join();
    check(other == 0, std::to_string(other) + " of " + std::to_string(rounds * 2) + " saves are not the state loaded just before");
}

void testNotes()
{
    auto on = [](int64_t at, int key, int id = -1) { return note(at, CLAP_EVENT_NOTE_ON, key, id); };
    auto off = [](int64_t at, int key, int id = -1) { return note(at, CLAP_EVENT_NOTE_OFF, key, id); };
    {
        Plugin p;
        p.activate();
        makeOld(p);
        p.set("Notes", 1); // BITS
        p.run(640, music, {on(10, 60, 1), off(20, 60, 1)});
        check(p.value("1 High") == 0x80, "the lowest pad flips the first bit of the first card");
        p.run(640, music, {on(10, 60, 1), on(11, 67, 2), on(12, 75, 3), off(20, 60, 1), off(21, 67, 2), off(22, 75, 3)});
        check(p.value("1 High") == 0x01 && p.value("1 Low") == 0x01, "and flips it back");
        check(p.value("2 High") == 0xf0, "not the second card's");
        p.run(640, music, {on(10, 76, 1), on(30, 91, 2)});
        check(p.value("2 High") == 0x70 && p.value("2 Low") == 0xe9, "the next sixteen are the second card's");
        uint32_t flags = 0;
        check(told(p, "2 High", &flags) == 0x70 && (flags & CLAP_EVENT_DONT_RECORD), "the host hears of it");
    }
    {
        Plugin p;
        p.activate();
        p.set("Notes", 3); // PROGRAM
        p.run(640, music, {on(10, 72, 1), off(20, 72, 1)});
        check(p.value("Program") == 12.0 && told(p, "Program") == 12.0 && sound(p) == factoryPrograms()[12], "a key takes a program");
        p.run(640, music, {on(10, 60, 1)});
        check(p.value("Program") == 0.0, "and the lowest pad the first one");
        p.run(640, music, {on(10, 59, 1)});
        check(p.value("Program") == 29.0, "the key below it the last one");
    }
    {
        // FREQ: a memory that repeats is a sampler.
        Plugin p;
        p.playing = false;
        p.activate();
        makeOld(p);
        p.set("Program", 20);
        p.set("Freq", 0.5);
        p.set("Input", 0);
        p.run(88200, sine);
        p.set("Write Protect", 1);
        p.set("Notes", 2);
        const auto pitch = [&](std::vector<Timed> e) {
            const Audio a = p.run(33000, {}, std::move(e));
            const auto strongest = [&](size_t n, double from, double to, double step) {
                double best = 0.0, at = 0.0;
                for (double hz = from; hz < to; hz += step)
                    if (const double x = partial(a.l, 4096, n, hz); x > best)
                        best = x, at = hz;
                return at;
            };
            const double about = strongest(2048, 150.0, 1200.0, 10.0); // a short look first: this also runs in QEMU
            return strongest(16384, about - 15.0, about + 15.0, 1.0);
        };
        check(near(pitch({}), 441.0, 3.0), "as recorded without a key");
        double hz = pitch({on(0, 72, 1)});
        check(near(hz, 882.0, 4.0), "an octave higher with C4: " + text(hz));
        hz = pitch({on(0, 48, 2)});
        check(near(hz, 220.5, 3.0), "the last key counts: " + text(hz));
        hz = pitch({off(0, 48, 2)});
        check(near(hz, 882.0, 4.0), "then the one before: " + text(hz));
        Timed bend{0, {}};
        bend.e.midi = {};
        bend.e.midi.header = {sizeof bend.e.midi, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0};
        bend.e.midi.data[0] = 0xe0;
        bend.e.midi.data[1] = 0;
        bend.e.midi.data[2] = 0;
        hz = pitch({bend});
        check(near(hz, 882.0 * std::exp2(-2.0 / 12.0), 4.0), "the wheel bends two semitones: " + text(hz));
        bend.e.midi.data[2] = 64;
        pitch({bend});
        p.out.clear();
        hz = pitch({note(0, CLAP_EVENT_NOTE_CHOKE, -1)});
        check(near(hz, 441.0, 3.0), "back when none is down: " + text(hz));
        int ends = 0;
        for (const Event& e : p.out)
            ends += e.header.type == CLAP_EVENT_NOTE_END;
        check(ends == 1, "the host hears of the end of a note");
        // As MIDI, and all notes off
        Timed key = bend, all = bend;
        key.e.midi.data[0] = 0x90, key.e.midi.data[1] = 72, key.e.midi.data[2] = 100;
        all.e.midi.data[0] = 0xb0, all.e.midi.data[1] = 123, all.e.midi.data[2] = 0;
        check(near(pitch({key}), 882.0, 4.0) && near(pitch({all}), 441.0, 3.0), "MIDI does the same");
        p.p->reset(p.p);
        check(near(pitch({}), 441.0, 3.0), "and a reset lets go of everything");
    }
    {
        // RESTART: a protected memory starts from its beginning with each key.
        Plugin p;
        p.playing = false;
        p.activate();
        makeOld(p);
        p.set("Program", 20);
        p.set("Freq", 0.5);
        p.set("Reset", 1);
        p.run(65536, music);
        p.set("Write Protect", 1);
        p.set("Notes", 4);
        const Audio a = p.run(60000, {}, {on(5000, 60, 1), off(5100, 60, 1), on(35000, 64, 2)});
        double most = 0.0, sum = 0.0;
        for (size_t i = 2000; i < 20000; ++i)
        {
            most = std::max(most, std::fabs(static_cast<double>(a.l[5000 + i]) - a.l[35000 + i]));
            sum = std::max(sum, std::fabs(static_cast<double>(a.l[5000 + i])));
        }
        check(sum > 0.1 && most < 0.05 * sum, "each key starts at the beginning: " + text(sum) + ", " + text(most));
    }
}

void testSleep()
{
    Plugin p;
    p.activate();
    Audio a = p.run(44100, {});
    check(a.firstSleep >= 0 && a.firstSleep < 44100 / 2 && a.peak() == 0.0, "sleeps when nothing ever sounded");
    p.run(44100 * 2, music);
    a = p.run(44100 * 40, {});
    check(a.peak(0, 40000) > 0.001 && a.firstSleep > 44100 && a.asleep, "rings out and sleeps, at " + std::to_string(a.firstSleep));
    a = p.run(44100, music);
    check(a.peak() > 0.05, "wakes with the input");
    // Woken at any frame it sounds the same.
    for (int64_t late : {int64_t(0), int64_t(1), int64_t(37), int64_t(700)})
    {
        Plugin x, y;
        x.playing = y.playing = false;
        x.activate();
        y.activate();
        x.run(20000, {});
        y.run(20000 + late, {});
        x.now = y.now = 0;
        const Audio one = x.run(44100, music, {}, {64}), two = y.run(44100, music, {}, {5, 64, 13});
        check(difference(one, two) == 0.0, "woken after " + std::to_string(late) + " more frames: " + text(difference(one, two)));
    }
    // A protected memory plays on without an input.
    p.set("Program", 10);
    p.run(44100 * 2, music);
    p.set("Write Protect", 1.0);
    p.run(8192, {});
    a = p.run(44100 * 12, {});
    check(a.sleeps == 0 && a.peak(44100 * 10) > 0.05, "a protected memory plays on");
    // A track that sleeps wakes for whatever is loaded. A host sees to that for its own loads (SPEC 11.5), but it knows nothing
    // of a bank from the panel, which goes the same way: the sound would hear of it with the next input only.
    {
        Plugin full;
        full.activate();
        full.set("Program", 10);
        full.set("Mix", 1.0);
        full.run(44100 * 2, music);
        full.set("Write Protect", 1.0);
        full.run(8192, {});
        const auto state = full.save();
        for (int way = 0; way < 2; ++way)
        {
            Plugin s;
            s.obeySleep = true;
            s.activate();
            check(s.run(44100, {}).asleep, "sleeps before a load");
            s.host.forget();
            s.host.processRequests = 0;
            check(way ? s.preset("howl") : s.load(state), "loads in a sleep");
            check(s.host.wakes > 0, std::string(way ? "a preset" : "a project") + " wakes a track that sleeps");
            const double peak = s.run(44100 * 2, {}).peak();
            check(way || peak > 0.05, "and its recording plays: " + text(peak));
        }
    }
    // The host's tail
    const auto* tail = static_cast<const clap_plugin_tail_t*>(p.p->get_extension(p.p, CLAP_EXT_TAIL));
    check(tail && tail->get(p.p) >= static_cast<uint32_t>(INT32_MAX), "without an end");
    p.set("Write Protect", 0.0);
    p.run(8192, {});
    check(tail->get(p.p) < 44100 * 60, "with one");
    // What comes late is heard with a host that goes by the tail, whatever was turned since that was read.
    for (const int program : {0, 1, 5, 12, 20, 26})
        for (const bool protect : {false, true})
        {
            Plugin x, y;
            Audio one, two;
            for (Plugin* q : {&x, &y})
            {
                q->byTail = q == &y;
                q->activate();
                q->set("Program", program);
                q->run(6400, {});
                q->set("Sync", 1);
                q->set("Cycle", protect ? 1 : 0); // 8 s, or 16
                q->run(6400, {});
                const int64_t from = q->now;
                q->run(64 * 200, [from](int64_t f, float& l, float& r) { l = r = f - from < 4000 ? 0.7f * std::sin(static_cast<float>(f) * 0.05f) : 0.0f; });
                if (protect)
                    q->set("Write Protect", 1);
                (q == &x ? one : two) = q->run(44100 * 18, {});
            }
            check(difference(one, two) == 0.0, "program " + std::to_string(program) + (protect ? ", protected" : "") + ": a host that goes by the tail loses " + text(difference(one, two)) + " of " + text(one.peak()));
        }
    {
        // And such a host does spare it in the end, hears nothing of the tail while nothing changes, and little with a turn
        Plugin q;
        q.byTail = true;
        q.obeySleep = false;
        q.activate();
        q.run(44100 * 2, music);
        q.host.tails = 0;
        q.tailsSeen = 0;
        q.run(44100 * 4, music);
        check(q.host.tails == 0, std::to_string(static_cast<int>(q.host.tails)) + " calls about the tail while a song plays");
        q.run(44100 * 40, {});
        check(q.spared > 0, "the tail has an end");
    }
    // A track that is silent costs nothing, even while the song turns its knobs.
    Plugin t;
    t.activate();
    t.run(44100, music);
    t.run(44100 * 40, {});
    std::vector<Timed> turns;
    for (int i = 0; i < 689; ++i)
        for (const char* knob : {"Freq", "Filter", "Feedback", "Mix", "2 High", "Input", "Output"})
            turns.push_back(setParam(i * 64 + 5, t.id(knob), 0.3 + 0.0005 * i));
    a = t.run(689 * 64, {}, turns);
    check(a.sleeps == 689 && a.peak() == 0.0, "turned knobs do not wake a silent track: asleep in " + std::to_string(a.sleeps) + " of 689 blocks");
    check(near(t.value("Freq"), 0.3 + 0.0005 * 688, 1e-6), "but their values arrive");
    // A host that wants pauses to be asked for: the echo of a loud sound in a long memory still comes.
    Plugin e;
    e.activate();
    makeOld(e);
    e.set("Cycle", 0); // 16 s, so the echo is 8 s late on both sides
    e.set("2 Low", 0xf0);
    e.set("Feedback", 0.9);
    e.run(44100, music);
    a = e.run(44100 * 34, {});
    check(a.peak(44100 * 22) > 0.02 && a.peak(44100 * 2, 44100 * 6) < 0.001,
          "a sound far back in the memory is not slept over: " + text(a.peak(44100 * 22)) + ", " + text(a.peak(44100 * 2, 44100 * 6)));
}

// The wet return follows the stronger side. A kick on the left should leave room
// on the right without changing a recorded loop, the dry path or block alignment.
void testDuck()
{
    const auto input = [](int64_t f, float& l, float& r) {
        l = f >= 4410 && f < 6615 ? 0.6f : 0.0f;
        r = static_cast<float>(0.025 * std::sin(2 * kPi * f / 100.0));
    };
    const auto play = [&](double duck, double mix, std::vector<int> blocks) {
        Plugin p;
        p.playing = false;
        makeOld(p);
        p.set("Sync", 0);
        p.set("Operator 2", 0);
        p.set("Limiter", 0);
        p.set("Feedback", 0);
        p.set("Mix", mix);
        p.set("Duck", duck);
        p.activate();
        const Audio a = p.run(30000, input, {}, blocks);
        p.set("Write Protect", 1);
        p.run(64, {});
        return std::make_pair(a, opened(p, p.save()).memory);
    };
    const auto plain = play(0, 1, {64}), ducked = play(0.85, 1, {64}), cut = play(0.85, 1, {1, 7, 38, 64, 3});
    check(plain.second == ducked.second && plain.second.size() == 196608, "ducking leaves the memory alone");
    check(difference(ducked.first, cut.first) == 0, "split blocks preserve the envelope exactly");
    check(difference(play(0, 0, {64}).first, play(1, 0, {64}).first) == 0, "dry is unchanged");
    const auto rms = [](const Audio& a, int start) {
        double sum = 0;
        for (int i = start; i < start + 500; ++i)
            sum += a.r[i] * a.r[i];
        return std::sqrt(sum / 500);
    };
    const double gain = rms(ducked.first, 5600) / rms(plain.first, 5600);
    check(gain < 0.20 && gain > 0.13, "a left hit ducks both sides: " + text(gain));
    check(rms(ducked.first, 27000) > 0.96 * rms(ducked.first, 3200), "the return comes back in the gap");

    Plugin p;
    p.activate();
    makeOld(p);
    openPanel(p);
    const auto settle = [&] { p.run(256, music); };
    openPage(p, kSignalTab);
    const double depth = p.value("Duck");
    dragBox(p, kDuckBox, 66);
    settle();
    check(p.value("Duck") > depth + 0.1, "signal page adjusts the return");
    barKey(p, kUndoKey);
    settle();
    check(p.value("Duck") == depth, "one undo restores the whole drag");
    typeLine(p, "duck 73");
    settle();
    check(near(p.value("Duck"), 0.73), "duck by percentage on tty");
    p.set("Program", 18);
    settle();
    openPage(p, kCodeTab);
    p.set("1 Low", 0xf5);
    settle();
    tap(p, 550, 120);
    settle();
    check(p.value("1 Low") == 5.0, "the high digit wraps to zero without changing its neighbour");
    barKey(p, kUndoKey);
    settle();
    check(p.value("1 Low") == 0xf5, "one tap is one undo");
    const double mix = p.value("Mix");
    p.screen->touch(p.p, SIXTEEN_TOUCH_DOWN, 426, 14);
    p.screen->touch(p.p, SIXTEEN_TOUCH_UP, 350, 14);
    settle();
    check(p.value("Mix") < mix - 0.1, "the mix handle works from code");
    p.screen->on_close(p.p);
    p.set("Write Protect", 1);
    settle();

    // Remove just the appended parameter record and extension to construct the 0.1.0 layout.
    const auto current = p.save();
    const auto recorded = opened(p, current).memory;
    auto old = current;
    old.resize(old.size() - 30 * kLater * 8);
    old.erase(old.begin() + 3 + 24 * 12, old.begin() + 3 + 34 * 12);
    old[1] = 24;
    old[3 + 24 * 12] = 1;
    Plugin q;
    check(q.load(old), "read a protected version-one project");
    const auto migrated = opened(q, q.save());
    check(migrated.memory == recorded && recorded.size() == 196608, "the old recording stays in place");
    check(q.value("Duck") == 0 && std::all_of(migrated.programs.begin(), migrated.programs.end(),
          [](const auto& program) { return std::equal(program.end() - kLater, program.end(), kNothing); }), "no ducking in any old program, and nothing else that is new");
    check(q.load(current) && q.save() == current, "the new bank round trips");
    q.set("Program", 0);
    check(near(q.value("Duck"), 0.73), "each program recalls its depth");
}

// A flip moves across the whole instruction, and the strip plays a clock change without editing the bank.
void testStrip()
{
    Plugin bits;
    bits.activate();
    makeOld(bits);
    openPanel(bits);
    const auto touch = [&](int phase, int x) {
        bits.screen->touch(bits.p, phase, x, 87);
        bits.run(64, music);
    };
    bits.set("1 High", 0x28);
    bits.set("1 Low", 0x89);
    bits.run(128, music);
    touch(SIXTEEN_TOUCH_DOWN, 277);
    check(bits.value("1 High") == 8, "flip a bit that was on");
    touch(SIXTEEN_TOUCH_MOVE, 311);
    check(bits.value("1 High") == 0x38, "the flip moves, restoring the original bit");
    touch(SIXTEEN_TOUCH_MOVE, 505);
    touch(SIXTEEN_TOUCH_UP, 505);
    check(bits.value("1 High") == 0x28 && bits.value("1 Low") == 9, "cross a byte, leave just one bit flipped");
    barKey(bits, kUndoKey);
    bits.run(64, music);
    check(bits.value("1 High") == 0x38 && bits.value("1 Low") == 0x89, "undo both sides of the crossing together");
    touch(SIXTEEN_TOUCH_DOWN, 311);
    bits.set("Program", 18);
    bits.run(128, music);
    touch(SIXTEEN_TOUCH_MOVE, 505);
    touch(SIXTEEN_TOUCH_UP, 505);
    check(bits.value("1 Low") == 5, "a swipe cannot follow a program change");
    bits.screen->on_close(bits.p);

    Plugin writer;
    writer.preset("say-it-twice");
    writer.activate();
    writer.run(92160, music);
    writer.set("Write Protect", 1);
    writer.run(64, music);
    const auto saved = writer.save();
    const auto take = [&](bool bend, bool close, const std::vector<int>& blocks) {
        Plugin p;
        check(p.load(saved), "load a protected rhythm");
        p.activate();
        openPanel(p);
        p.run(1003, {}, {}, blocks);
        if (bend)
            p.screen->touch(p.p, SIXTEEN_TOUCH_DOWN, 150, 40); // half
        auto first = p.run(5491, {}, {}, blocks);
        if (bend)
            p.screen->touch(p.p, SIXTEEN_TOUCH_MOVE, 622, 40); // three halves
        auto next = p.run(7101, {}, {}, blocks);
        check(p.save() == saved, "bending is momentary and leaves the protected recording intact");
        if (close)
            p.screen->on_close(p.p);
        else
            p.screen->touch(p.p, SIXTEEN_TOUCH_UP, 622, 40);
        auto last = p.run(10000, {}, {}, blocks);
        if (! close)
            p.screen->on_close(p.p);
        check(first.finite() && next.finite() && last.finite(), "finite output through changes of clock");
        return std::array<Audio, 3>{first, next, last};
    };
    const auto plain = take(false, false, {64}), played = take(true, false, {64});
    const auto closed = take(true, true, {64}), split = take(true, false, {1, 7, 11, 48, 125});
    for (int k = 0; k < 3; ++k)
    {
        check(difference(played[k], closed[k]) == 0, "closing the panel releases a held rate");
        check(difference(played[k], split[k]) == 0, "a clock gesture is independent of block boundaries " + std::to_string(k));
    }
    check(difference(plain[0], played[0]) > 0.06 && difference(plain[1], played[1]) > 0.06, "the held rates move the rhythm");
    double error = 0.0;
    for (size_t i = 6000; i < played[2].l.size(); ++i)
        error = std::max(error, std::fabs(static_cast<double>(played[2].l[i] - plain[2].l[i])));
    check(error < 0.002, "release returns to the song position: " + text(error));
}

// The panel: what is redrawn, what a finger does, and that a gesture always ends.
void testPanel()
{
    Plugin p;
    p.activate();
    Picture part, whole;
    sixteen_screen_rect_t dirty[SIXTEEN_SCREEN_MAX_DIRTY];
    auto sp = part.surface(), sw = whole.surface();
    openPanel(p);
    check(p.host.suggested >= 0, "opening shows the page's encoders");
    p.screen->render(p.p, &sp, true, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
    // Whatever changes, painting only that gives the picture that painting everything gives.
    Rng rng{99};
    size_t pixels = 0;
    int frames = 0;
    for (int i = 0; i < 1500; ++i)
    {
        const int x = rng.below(kW), y = rng.below(kH);
        switch (rng.below(8))
        {
        case 0:
        {
            clap_param_info_t info{};
            p.params->get_info(p.p, static_cast<uint32_t>(rng.below(static_cast<int>(p.params->count(p.p)))), &info);
            p.set(info.name, info.min_value + (info.max_value - info.min_value) * rng.below(1001) / 1000.0);
            break;
        }
        case 1: openPage(p, rng.below(6)); break;
        case 2:
            p.screen->touch(p.p, SIXTEEN_TOUCH_DOWN, x, y);
            for (int k = 0; k < 4; ++k)
                p.screen->touch(p.p, SIXTEEN_TOUCH_MOVE, x + rng.below(120) - 60, y + rng.below(40) - 20);
            if (rng.below(4)) // sometimes the finger never lifts
                p.screen->touch(p.p, SIXTEEN_TOUCH_UP, x, y);
            break;
        case 3: p.screen->selector_turn(p.p, rng.below(3) - 1); break;
        case 4: p.screen->selector_push(p.p); break;
        default: tap(p, x, y); break;
        }
        p.run(64 * (1 + rng.below(12)), music);
        // The meters fall with every picture, so both have to be the same one: paint, then all of it again.
        const std::vector<uint32_t> old = part.px;
        const uint32_t n = p.screen->render(p.p, &sp, false, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
        check(n <= SIXTEEN_SCREEN_MAX_DIRTY && part.guardsIntact(), "no pixel beside the picture");
        ++frames;
        std::vector<char> in(static_cast<size_t>(kW * kH), 0);
        for (uint32_t k = 0; k < n; ++k)
        {
            check(dirty[k].x >= 0 && dirty[k].y >= 0 && dirty[k].x + dirty[k].width <= kW && dirty[k].y + dirty[k].height <= kH, "a rectangle inside the picture");
            for (int yy = dirty[k].y; yy < dirty[k].y + dirty[k].height; ++yy)
                std::memset(&in[static_cast<size_t>(yy * kW + dirty[k].x)], 1, dirty[k].width);
        }
        bool honest = true;
        for (int yy = 0; yy < kH; ++yy)
            for (int xx = 0; xx < kW; ++xx)
            {
                pixels += static_cast<size_t>(in[static_cast<size_t>(yy * kW + xx)]);
                const size_t at = static_cast<size_t>((yy + Picture::kGuard) * Picture::kStride + xx);
                honest = honest && (in[static_cast<size_t>(yy * kW + xx)] || part.px[at] == old[at]);
            }
        check(honest, "nothing changes outside the reported rectangles");
        // Still and silent, so nothing moves between the two
        for (int k = 0; k < 90; ++k)
            p.screen->render(p.p, &sp, false, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
        if (i % 5 == 0)
        {
            p.screen->render(p.p, &sw, true, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
            int wx = 0, wy = 0;
            const bool same = part.same(whole, &wx, &wy);
            check(same, "painted in parts as painted whole, at " + std::to_string(wx) + ", " + std::to_string(wy) + " in step " + std::to_string(i));
        }
    }
    std::printf("    a picture repaints %zu of %d pixels on average\n", pixels / static_cast<size_t>(frames), kW * kH);
    p.screen->touch(p.p, SIXTEEN_TOUCH_UP, 0, 0);
    p.run(6400, {});
    p.screen->on_close(p.p);
    p.run(6400, {});
    bool closed = true;
    for (const auto& g : p.open)
        closed = closed && g.second == 0;
    check(closed && ! p.gestureFault, "every gesture ends, and none begins twice");

    // One of each
    Plugin q;
    q.activate();
    makeOld(q);
    openPanel(q);
    const auto settle = [&] { q.run(256, {}); };
    openPage(q, 0);
    tap(q, 40, 80);
    settle();
    check(q.value("Operator 1") == 1.0, "a tap on an operator takes the next one");
    bitCell(q, 0, 0);
    bitCell(q, 0, 15);
    settle();
    check(q.value("1 High") == 0x80 && q.value("1 Low") == 0x01, "a tap punches a hole");
    q.host.dirty = 0;
    bitCell(q, 1, 0);
    settle();
    check(q.value("2 High") == 0x70 && told(q, "2 High") == 0x70, "or closes it, and the host hears of it");
    openPage(q, 1);
    settle();
    check(q.host.suggested == encodersOf(kClockTab), "a tab brings its encoders");
    tap(q, 150, 88);
    settle();
    check(q.value("Sync") == 0.0, "a free clock");
    check(near(q.value("Freq"), 0.5 + std::log2(65536.0 / 44100.0) / 6.0, 0.002), "as fast as the song's was: " + text(q.value("Freq")));
    q.screen->touch(q.p, SIXTEEN_TOUCH_DOWN, 434, 134);
    q.screen->touch(q.p, SIXTEEN_TOUCH_UP, 434, 134);
    settle();
    check(near(q.value("Freq"), 0.5, 0.01), "a finger on the ruler: " + text(q.value("Freq")));
    barKey(q, kProtectKey);
    settle();
    check(q.value("Write Protect") == 1.0, "protected");
    openPage(q, 2);
    wayKey(q, kOnOutKey);
    settle();
    check(q.value("Filter Place") == 3.0, "the filter goes to the output");
    wayKey(q, kToneOffKey);
    settle();
    check(q.value("Filter Place") == 0.0, "and out again");
    const double duck = q.value("Duck");
    q.screen->touch(q.p, SIXTEEN_TOUCH_DOWN, 700, 96);
    q.screen->touch(q.p, SIXTEEN_TOUCH_MOVE, 730, 96);
    q.screen->touch(q.p, SIXTEEN_TOUCH_MOVE, 770, 96);
    settle();
    q.screen->on_close(q.p); // under the finger
    settle();
    check(q.value("Duck") > duck + 0.1 && q.open[q.id("Duck")] == 0, "a drag turns a knob, and ends with the page");
    // Another program comes under the finger: the drag ends, and the program keeps its own value.
    {
        Plugin d;
        d.activate();
        openPanel(d);
        openPage(d, 2);
        for (const bool moving : {false, true})
        {
            d.set("Program", 0);
            d.run(256, {});
            d.screen->touch(d.p, SIXTEEN_TOUCH_DOWN, 700, 96);
            if (moving)
                d.screen->touch(d.p, SIXTEEN_TOUCH_MOVE, 730, 96);
            d.run(256, {});
            d.set("Program", 22);
            d.run(256, {});
            const double own = d.value("Mix"), first = opened(d, d.save()).programs[0][19];
            check(! near(own, first, 0.05), "two programs with another mix");
            d.screen->touch(d.p, SIXTEEN_TOUCH_MOVE, moving ? 760 : 726, 96);
            d.screen->touch(d.p, SIXTEEN_TOUCH_UP, moving ? 760 : 727, 96);
            d.run(256, {});
            check(near(d.value("Mix"), own, 0.01), "a program that comes under the finger keeps its mix: " + text(d.value("Mix")) + " for " + text(own));
            check(d.open[d.id("Mix")] == 0 && ! d.gestureFault, "and the drag has ended");
        }
        // Side by side on CLOCK: each cell counts up to its edge.
        openPage(d, 1);
        for (int i = 0; i < 4; ++i)
            for (const int x : {96 + i * 170, 96 + i * 170 + 1, 96 + i * 170 + 165})
            {
                tap(d, x, 88);
                d.run(256, {});
                check(d.value("Sync") == i, "SYNC at " + std::to_string(x) + " is " + text(d.value("Sync")));
            }
        // The meters come down after the sound has ended, however slowly the host draws.
        openPage(d, 2);
        d.set("Feedback", 0.0);
        d.set("Input", 1.0);
        Picture still, now;
        const auto draw = [&](Picture& to, bool all) {
            auto s = to.surface();
            d.screen->render(d.p, &s, all, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
        };
        d.run(44100, {});
        for (int i = 0; i < 90; ++i)
            draw(still, i == 0);
        d.host.redraws = 0;
        draw(now, true);
        int drawn = 0;
        const auto frames = [&](int n, const Source& s) {
            for (int i = 0; i < n; ++i)
            {
                d.run(6615, s); // 150 ms
                if (d.host.redraws.exchange(0))
                    draw(now, false), ++drawn;
            }
        };
        frames(10, music);
        const auto meters = [&] { // what the page itself has, below the strip of the memory
            size_t other = 0;
            for (int y = 64; y < 200; ++y)
                for (int x = 0; x < kW; ++x)
                {
                    const size_t at = static_cast<size_t>((y + Picture::kGuard) * Picture::kStride + x);
                    other += now.px[at] != still.px[at];
                }
            return other;
        };
        check(meters() > 100, "the meters show the sound");
        drawn = 0;
        frames(120, {});
        check(meters() == 0, "the meters are down after the sound: " + std::to_string(meters()) + " pixels");
        check(drawn > 20 && drawn < 100 && d.host.redraws == 0, "and then the pictures end: " + std::to_string(drawn));
        d.screen->on_close(d.p);
    }
    // Undo, redo, copy, paste, clear and random
    openPanel(q);
    openPage(q, kBankTab);
    const auto press = [&](int action) {
        bankKey(q, action);
        settle();
    };
    const auto dragged = sound(q);
    press(kUndoKeyOfBank);
    check(near(q.value("Duck"), duck), "undo takes the drag back");
    for (int i = 0; i < 20; ++i)
        press(kUndoKeyOfBank);
    Plugin fresh;
    makeOld(fresh);
    check(sound(q) == sound(fresh), "and everything else");
    for (int i = 0; i < 20; ++i)
        press(kRedoKey);
    check(sound(q) == dragged, "redo brings it back");
    press(kCopyKey);
    choose(q, 13);
    settle();
    const auto factory = opened(fresh, fresh.save()).programs;
    check(q.value("Program") == 13.0 && sound(q) == factory[13], "a tap takes a program");
    press(kPasteKey);
    check(sound(q) == dragged && q.value("Program") == 13.0, "paste");
    press(kUndoKeyOfBank);
    check(sound(q) == factory[13], "undo of a paste");
    press(kClearKey);
    check(q.value("Mix") == 1.0 && q.value("Operator 2") == 0.0 && q.value("Freq") == 0.5, "clear");
    std::set<std::vector<double>> made;
    for (int i = 0; i < 40; ++i)
    {
        press(kRandomKey);
        made.insert(sound(q));
        check(q.value("Operator 1") + q.value("Operator 2") > 0.0 && q.run(4096, music).finite(), "random");
    }
    check(made.size() > 35, "always another one");
    // A preset over the last of them: undo has it back, and the preset before it stays undone.
    const auto random = sound(q);
    check(q.preset("six-kilohertz"), "a preset while the page is open");
    settle();
    const double there = q.value("Program");
    q.set("Mix", 0.05);
    settle();
    check(q.preset("six-kilohertz") && q.value("Program") == there && ! near(q.value("Mix"), 0.05), "a preset puts an edited program back");
    settle();
    press(kUndoKeyOfBank);
    check(near(q.value("Mix"), 0.05), "undo has the edited one again");
    q.set("Program", 13);
    settle();
    check(sound(q) == random, "the program from before is as it was");
    q.screen->on_close(q.p);
}

// What the panel says, read off the picture, and what it does for a finger and the selector.
void testWords()
{
    Plugin p;
    p.activate();
    openPanel(p);
    p.run(640, music);
    sixteen_screen_rect_t dirty[SIXTEEN_SCREEN_MAX_DIRTY];
    Picture now, whole;
    const auto draw = [&](Picture& to, bool all) {
        auto s = to.surface();
        p.screen->render(p.p, &s, all, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
    };
    const auto says = [&](int slot, const std::string& want, const char* what) {
        p.run(640, music);
        draw(now, true);
        const std::string got = commentOf(now, slot);
        check(got == want, std::string(what) + " says \"" + got + "\" and not \"" + want + "\"");
    };
    const auto program = [&](std::initializer_list<std::pair<const char*, double>> list) {
        for (const auto& [name, v] : list)
            p.set(name, v);
    };
    openPage(p, kCodeTab);
    program({{"Sync", 0}, {"Freq", 0.5 + std::log2(65536.0 / 44100.0) / 6.0}}); // a place is a second in 65,536
    p.run(44100, music);
    program({{"Core", 3}, {"Operator 1", 1}, {"1 High", 0x88}, {"1 Low", 0x88}});
    says(0, "left: 4 echoes, steps of 62ms", "four taps");
    program({{"1 High", 0x01}, {"1 Low", 0}});
    says(0, "left: 1 echo, steps of 62ms", "one tap");
    program({{"Operator 1", 4}});
    says(0, "left: 1 reflection", "one reflection");
    program({{"Core", 0}, {"Operator 1", 0}, {"Operator 2", 2}, {"2 High", 0x40}, {"2 Low", 0}});
    says(1, "trades 250ms", "XOR");
    program({{"2 High", 0xc0}});
    says(1, "left trades 250ms, right trades 250ms", "XOR with the top bit"); // which is for the right side alone
    program({{"2 High", 0xff}, {"2 Low", 0xff}});
    says(1, "left backwards in 500ms, right backwards in 1.00s", "XOR with all bits");
    program({{"2 High", 0x80}, {"2 Low", 0}});
    says(1, "right trades 500ms", "XOR with nothing but the top bit");
    // Backwards the place of the clock holds the oldest sound, a whole cycle of it.
    program({{"Reverse", 1}, {"Operator 2", 4}, {"2 High", 0x00}, {"2 Low", 0xf0}});
    says(1, "delay 1.00s | 500ms", "SUB backwards");
    program({{"Core", 4}, {"2 High", 0x00}, {"2 Low", 0xe0}});
    says(1, "delay 1.00s | 250ms", "SUB of rng backwards");
    program({{"Core", 5}});
    says(1, "delay 0.0ms | 250ms", "SUB of pit backwards");
    program({{"Reverse", 0}});
    program({{"Core", 6}, {"Operator 1", 0}, {"Operator 2", 1}, {"2 High", 0x12}, {"2 Low", 0x34}});
    says(1, "a buzz, no mouth", "a voice without its mouth"); // whose digits do nothing
    const auto status = [&] { return written(now, 8 + 722 - 14 * 12, 5, 12); };
    program({{"Freq", 0.0}, {"Core", 0}});
    p.run(6400, music);
    draw(now, true);
    check(status().find("clock") == std::string::npos && status().find("0hz") != std::string::npos, "a clock that stands says so: " + status());

    // Whatever a page shows is painted again when it changes.
    for (int page = 0; page < 5; ++page)
        for (const bool list : {false, true})
        {
            if (list && page != kCodeTab)
                continue;
            for (uint32_t i = 0; i < p.params->count(p.p); ++i)
            {
                clap_param_info_t info{};
                p.params->get_info(p.p, i, &info);
                program({{"Program", 0}, {"Core", 0}, {"Sync", 0}, {"Freq", 0.5}, {"Operator 2", 4}, {"2 High", 0xe0}, {"2 Low", 0xc8}, {"Reverse", 0}, {"Notes", 0}});
                p.run(6400, {}); // until the clock is there
                openPage(p, page);
                if (list)
                    barKey(p, kCoreKey);
                p.run(64, {});
                for (int k = 0; k < 90; ++k) // the meters come down
                    draw(now, k == 0);
                p.set(info.name, info.default_value == info.max_value ? info.min_value : info.max_value);
                p.run(64, {});
                draw(now, false);
                for (int k = 0; k < 90; ++k)
                    draw(now, false);
                draw(whole, true);
                int wx = 0, wy = 0;
                check(now.same(whole, &wx, &wy), std::string(info.name) + " changes page " + std::to_string(page) + " at " + std::to_string(wx) + ", " + std::to_string(wy));
            }
        }

    // The encoders are those of the page, however it was reached. TTY shows those of CODE, whose other half it is.
    for (const int from : {kClockTab, kSignalTab})
    {
        openPage(p, from);
        check(p.host.suggested == encodersOf(from), "the encoders of a tab");
        barKey(p, kCoreKey);
        check(p.host.suggested == encodersOf(kCodeTab), "the key for the cores shows CODE, and its encoders: " + std::to_string(p.host.suggested));
        openPage(p, from);
        openPage(p, kTtyTab);
        check(p.host.suggested == encodersOf(kCodeTab), "TTY has the encoders of CODE: " + std::to_string(p.host.suggested));
        openPage(p, from);
        p.screen->on_close(p.p);
        p.screen->on_open(p.p, kW, kH);
        check(p.host.suggested == encodersOf(from), "also when it is opened again: " + std::to_string(p.host.suggested));
    }

    // A name that is too long for its cell says so.
    typeLine(p, "go b0");
    typeLine(p, "name ab cdefghijklmnopqr");
    openPage(p, kBankTab);
    p.run(64, {});
    draw(now, true);
    const std::string upper = written(now, 78, 65 + 26, 9), lower = written(now, 78, 65 + 46, 9);
    check(upper == "ab" && lower == "cdefghi..", "a long name: " + upper + " " + lower);

    // The selector turned quickly, and a flick
    p.set("Program", 4);
    p.run(64, {});
    p.screen->selector_turn(p.p, 3);
    p.run(64, {});
    check(p.value("Program") == 7.0, "three steps of the selector: " + text(p.value("Program")));
    p.screen->selector_turn(p.p, -30);
    p.run(64, {});
    check(p.value("Program") == 0.0, "back to the first: " + text(p.value("Program")));
    openPage(p, kSignalTab);
    p.set("Duck", 0.2);
    p.screen->touch(p.p, SIXTEEN_TOUCH_DOWN, 690, 96);
    p.screen->touch(p.p, SIXTEEN_TOUCH_UP, 755, 96);
    p.run(64, {});
    check(p.value("Duck") > 0.3, "a flick turns a knob: " + text(p.value("Duck")));
    p.set("Duck", 0.2);
    p.screen->touch(p.p, SIXTEEN_TOUCH_DOWN, 690, 96);
    p.screen->touch(p.p, SIXTEEN_TOUCH_UP, 710, 96);
    p.run(64, {});
    check(p.value("Duck") == 0.2, "a finger that rests does not: " + text(p.value("Duck")));

    // From the song's clock to a free one of the same speed is one step.
    program({{"Program", 5}, {"Sync", 3}, {"Cycle", 7}, {"Freq", 0.1}});
    p.run(640, music);
    const auto before = sound(p);
    openPage(p, kClockTab);
    tap(p, 150, 88);
    p.run(64, {});
    check(p.value("Sync") == 0.0 && p.value("Freq") > 0.3, "free, at the speed it had");
    barKey(p, kUndoKey);
    p.run(64, {});
    check(sound(p) == before, "one step back from a free clock");
    p.screen->on_close(p.p);
}

// The eight cores: what their operators are called, and the instructions to begin with.
void testCores()
{
    static const char* const kCores[8] = {"CPU", "BIT", "SEQ", "TAP", "RNG", "PIT", "VOX", "USR"};
    Plugin p;
    p.activate();
    p.run(640, music);
    const auto shown = [&](const char* name, double v) {
        char s[64] = "";
        p.params->value_to_text(p.p, p.id(name), v, s, sizeof s);
        return std::string(s);
    };
    for (int core = 0; core < 8; ++core)
    {
        const std::string name = std::string(kCores[core]) + ": ";
        p.host.forget();
        p.run(64, music, {setParam(3, p.id("Core"), core)});
        check(core == 0 || p.host.callbacks > 0, name + "asks to be called on the main thread");
        p.p->on_main_thread(p.p);
        check(core == 0 || p.host.rescans > 0, name + "the host is told that the operators have other names");
        static const char* const kFirst[8] = {"AND", "AND", "ALL", "16T", "SIN", "BTH", "MAN", "ADR"};
        check(shown("Operator 1", 1) == kFirst[core], name + "its first operator is " + shown("Operator 1", 1));
        check(shown("Core", core) == kCores[core], name + "is called " + shown("Core", core));
        std::set<std::string> seen;
        for (int slot = 0; slot < 2; ++slot)
            for (int op = 0; op < 5; ++op)
            {
                const char* const which = slot ? "Operator 2" : "Operator 1";
                const std::string s = shown(which, op);
                double back = -1.0;
                check(! s.empty() && p.params->text_to_value(p.p, p.id(which), s.c_str(), &back) && back == op, name + "operator " + s + " reads back as " + text(back));
                check(op == 0 || seen.insert(std::to_string(slot) + s).second, name + s + " is there twice");
            }
    }
    // From the list on the panel: each can be heard at once, is one step for UNDO, and lasts in a project.
    for (int core = 1; core < 8; ++core)
    {
        const std::string name = std::string(kCores[core]) + " from the list: ";
        Plugin q;
        q.activate();
        q.set("Program", 10);
        q.set("Mix", 1.0);
        q.run(44100, music);
        openPanel(q);
        const auto before = opened(q, q.save());
        barKey(q, kCoreKey);
        tap(q, core % 5 * 156 + 78, 65 + core / 5 * 69 + 34);
        q.run(64, music);
        check(q.value("Core") == core && q.value("Operator 1") > 0.0, name + "is there, with instructions");
        const Audio a = q.run(132300, music);
        check(a.finite() && a.peak(66150) > 0.03 && a.peak() < 2.0, name + "peak " + text(a.peak(66150)));
        Plugin other;
        check(other.load(q.save()) && other.value("Core") == core && other.save() == q.save(), name + "a project keeps it");
        barKey(q, kUndoKey);
        q.run(64, music);
        const auto after = opened(q, q.save());
        check(after.programs == before.programs && after.formulas == before.formulas && after.names == before.names, name + "one step back");
        q.screen->on_close(q.p);
    }
}

// The console, typed on its own keys.
void testConsole()
{
    Plugin p;
    p.activate();
    p.run(640, music);
    openPanel(p);
    openPage(p, kTtyTab);
    const auto line = [&](const char* s) {
        typeLine(p, s);
        p.run(128, music);
    };
    const auto is = [&](const char* name, double v, const char* what) { check(near(p.value(name), v, 1e-3), std::string(what) + ": " + name + " is " + text(p.value(name))); };
    const auto shown = [&](const char* name) {
        char s[64] = "";
        p.params->value_to_text(p.p, p.id(name), p.value(name), s, sizeof s);
        return std::string(s);
    };
    const auto start = opened(p, p.save());
    line("core bit");
    is("Core", 1, "core bit");
    line("and 001f xor 0600");
    is("Operator 1", 1, "two instructions"), is("1 High", 0, "two instructions"), is("1 Low", 0x1f, "two instructions");
    is("Operator 2", 2, "two instructions"), is("2 High", 6, "two instructions"), is("2 Low", 0, "two instructions");
    line("1 rnd abcd");
    is("Operator 1", 4, "an instruction by its row"), is("1 High", 0xab, "an instruction by its row"), is("1 Low", 0xcd, "an instruction by its row");
    line("core cpu");
    line("sub f0e8");
    is("Operator 2", 4, "sub"), is("2 High", 0xf0, "sub"), is("2 Low", 0xe8, "sub");
    // An operator of another core does nothing here
    line("fwd 2000");
    is("Core", 0, "an operator of another core"), is("Operator 2", 4, "an operator of another core"), is("2 High", 0xf0, "an operator of another core");
    line("core cut");
    is("Core", 8, "core cut");
    line("1:4 0104 hlf 4080");
    is("Operator 1", 3, "a cut"), is("1 High", 1, "a cut"), is("1 Low", 4, "a cut");
    is("Operator 2", 2, "how it moves"), is("2 High", 0x40, "how it moves"), is("2 Low", 0x80, "how it moves");
    line("echo 1/8.");
    is("Echo Time", 8, "echo 1/8.");
    line("fall -40");
    is("Fall", -0.4, "fall -40");
    line("smooth 70");
    is("Smooth", 0.7, "smooth 70");
    line("bass 120");
    check(shown("Keep Bass") == "120 Hz", "bass 120: " + shown("Keep Bass"));
    line("splice 4");
    check(shown("Splice") == "4.0 ms", "splice 4: " + shown("Splice"));
    line("memory clear");
    is("Memory", 1, "memory clear");
    line("bits 6");
    is("Bits", 6, "bits 6");
    line("rate 8000");
    check(shown("Rate") == "8.0 kHz" || shown("Rate") == "8000 Hz", "rate 8000: " + shown("Rate"));
    line("mutate 40");
    is("Mutate", 0.4, "mutate 40");
    line("bits off");
    is("Bits", 16, "bits off");
    line("rate off");
    is("Rate", 1, "rate off");
    line("memory 12 bit");
    is("Memory", 0, "memory 12 bit");
    line("core cpu");
    line("sub f0e8");
    line("mix 40");
    is("Mix", 0.4, "mix 40");
    line("fb 25");
    is("Feedback", 0.25, "fb 25");
    line("sync free");
    is("Sync", 0, "sync free");
    line("cycle 1/4");
    is("Sync", 3, "a cycle goes with the song"), is("Cycle", 5, "cycle 1/4");
    line("freq 44100");
    is("Sync", 0, "a frequency makes the clock free"), is("Freq", 0.5, "freq 44100");
    line("protect on");
    is("Write Protect", 1, "protect on");
    line("protect off");
    is("Write Protect", 0, "protect off");
    // Every name that a page uses, and units
    line("input 6");
    check(shown("Input") == "+6.0 dB", "input: " + shown("Input"));
    line("in 0 db");
    is("Input", 0, "in 0 db");
    line("output -6db");
    check(shown("Output") == "-6.0 dB", "output: " + shown("Output"));
    line("out 0");
    line("amount 40%");
    is("Feedback", 0.4, "amount 40%");
    line("feedback 25");
    is("Feedback", 0.25, "feedback 25");
    for (const char* name : {"limiter", "invert", "reverse"})
    {
        const char* const of = name[0] == 'l' ? "Limiter" : name[0] == 'i' ? "Invert" : "Reverse";
        const double old = p.value(of);
        line((std::string(name) + (old > 0.5 ? " off" : " on")).c_str());
        is(of, 1.0 - old, name);
        line((std::string(name) + (old > 0.5 ? " 1" : " 0")).c_str());
        is(of, old, name);
    }
    line("freq 22.05 khz");
    check(shown("Freq") == "22.1 kHz" || shown("Freq") == "22.0 kHz", "freq in kHz: " + shown("Freq"));
    line("freq 44.1k");
    is("Freq", 0.5, "freq 44.1k");
    // MIX and REV are operators of a core too, and MAN is a command.
    line("core vox");
    const double mouth = p.value("1 High"), buzz = p.value("Operator 2"), steps = p.value("2 High");
    line("mix 37");
    is("Mix", 0.37, "mix 37 with the voice"), is("Operator 2", buzz, "mix 37 with the voice"), is("2 High", steps, "mix 37 with the voice");
    line("mix a514");
    is("Mix", 0.37, "mix a514 with the voice"), is("Operator 2", 2, "mix a514 with the voice"), is("2 High", 0xa5, "mix a514 with the voice");
    line("1 nop");
    line("man 2468");
    is("Operator 1", 1, "man 2468 with the voice"), is("1 High", 0x24, "man 2468 with the voice");
    check(mouth != 0x24, "another mouth");
    line("core pit");
    const double second = p.value("Operator 2");
    line("rev on");
    is("Reverse", 1, "rev on with the shifter"), is("Operator 2", second, "rev on with the shifter");
    line("rev off");
    line("rev 1a00");
    is("Operator 2", 2, "rev 1a00 with the shifter"), is("Reverse", 0, "rev 1a00 with the shifter");
    line("core cpu");
    line("sub f0e8");
    line("mix 40");
    // One operator is explained in one line, so the keys stay: what is typed next arrives.
    const auto on = [&](const char* s) {
        for (; *s; ++s)
            letter(p, *s);
        p.run(128, music);
    };
    line("man adr");
    on("mix 41\n");
    is("Mix", 0.41, "after man adr");
    // A long answer takes the keys' place until a tap has them back, and return alone leaves them there.
    line("help");
    on("mix 42\n");
    is("Mix", 0.41, "after help");
    tap(p, 300, 60);
    on("\n");
    on("mix 40\n");
    is("Mix", 0.4, "after help, a tap and return");
    line("name my sound");
    check(opened(p, p.save()).names[0] == "my sound", "name: " + opened(p, p.save()).names[0]);
    const auto made = opened(p, p.save());
    line("copy");
    line("b3");
    is("Program", 13, "b3");
    line("paste");
    check(opened(p, p.save()).programs[13] == made.programs[0], "copy and paste");
    line("undo");
    check(opened(p, p.save()).programs[13] == start.programs[13], "undo");
    line("go a0");
    is("Program", 0, "go a0");
    // What is wrong changes nothing.
    const auto before = p.save();
    for (const char* wrong : {"hello", "and 12345", "and xyz", "mix loud", "core none", "core", "go d9", "= t*(", "= q", "=", "load nothing", "1", "2 2", "man", "ls", "help", "show",
                              "man seq", "man tap", "and 12 or 34 56", "copy copy", "core 7.5", "core 3", "core -0.2", "cycle 4", "cycle 9", "sync 3", "keys 9", "keys 2", "place 7",
                              "limit 2", "mix 55x", "mix 55 db", "fb 60 bc", "freq 6000 q", "in 3 %", "man adr", "man gen", "ls 2", "ls x"})
    {
        line(wrong);
        check(p.save() == before, std::string("a line that is wrong, or only asks, changes nothing: ") + wrong);
    }
    for (int i = 0; i < 60; ++i)
        line("undo");
    check(opened(p, p.save()).programs == start.programs && opened(p, p.save()).names == start.names, "and all of it can be undone");
    // Up brings a line back, and one that is too long ends at the edge.
    line("mix 33");
    line("mix 44");
    letter(p, '\t'), letter(p, '\t'), letter(p, '\n');
    p.run(128, music);
    is("Mix", 0.33, "up, up, return");
    for (int i = 0; i < 90; ++i)
        letter(p, 'x');
    for (int i = 0; i < 90; ++i)
        letter(p, '\b');
    line("mix 55");
    is("Mix", 0.55, "after a line that was too long");
    // Any words in any order
    static const char* const kWords[] = {"and", "mul", "osc", "rnd", "or", "xor", "msk", "sub", "nop", "1", "2", "0", "ffff", "8000", "12", "core", "cpu", "bit", "seq", "tap", "rng", "pit",
                                         "vox", "usr", "all", "1:2", "mix", "40", "-6", "freq", "cycle", "1/2", "sync", "free", "go", "b3", "c9", "name", "=", "t", "*", "t>>8", "&a", "(", ")",
                                         "%0", "/0", "bounce", "wipe", "undo", "redo", "copy", "paste", "clr", "bits", "reset", "show", "man", "help", "ls", "load", "filter", "place", "in",
                                         "protect", "on", "off", "keys", "program", "fb", "110", "inv", "flip"};
    Rng rng{17};
    for (int i = 0; i < 1200; ++i)
    {
        std::string s;
        for (int k = 1 + rng.below(5); k > 0; --k)
            (s += kWords[rng.below(static_cast<int>(std::size(kWords)))]) += rng.below(4) ? " " : "";
        typeLine(p, s);
        const Audio a = p.run(64 * (1 + rng.below(20)), music);
        check(a.finite() && a.peak() < 40.0, "after \"" + s + "\"");
        p.p->on_main_thread(p.p);
        if (i % 40 == 0)
        {
            Plugin q;
            check(q.load(p.save()) && q.save() == p.save(), "a project after \"" + s + "\"");
        }
    }
    p.screen->on_close(p.p);
}

// The formula belongs to its program, as the numbers do.
void testFormulas()
{
    Plugin p;
    p.activate();
    makeOld(p);
    openPanel(p);
    p.set("Mix", 1.0);
    p.run(640, music);
    openPage(p, kTtyTab);
    const auto type = [&](const char* s) {
        typeLine(p, s);
        p.run(64, music);
    };
    const auto formula = [&](int program) { // the characters, six in a number
        const Saved saved = opened(p, p.save());
        std::string s;
        for (const double v : saved.formulas[static_cast<size_t>(program)])
            for (auto n = static_cast<uint64_t>(v); n; n /= 256)
                s += static_cast<char>(n % 256);
        return s;
    };
    type("= t*(t>>8&a)");
    check(p.value("Core") == 7.0 && p.value("Operator 1") == 4.0 && formula(0) == "t*(t>>8&a)", "a formula takes its core: " + formula(0));
    type("a1");
    check(p.value("Core") == 0.0, "the next program has none");
    type("= t^t>>5");
    check(formula(0) == "t*(t>>8&a)" && formula(1) == "t^t>>5", "each program has its own");
    const auto play = [&](const char* s) {
        type(s);
        p.p->reset(p.p);
        p.now = 0;
        return p.run(22050, music);
    };
    const Audio one = play("= t*3"), two = play("= t*5"), again = play("= t*3");
    check(difference(one, two) > 0.1 && difference(one, again) == 0.0, "and it is what sounds");
    type("undo");
    check(formula(1) == "t*5", "undo: " + formula(1));
    type("redo");
    check(formula(1) == "t*3", "redo: " + formula(1));
    const std::string longest(47, '1');
    type(("= " + longest).c_str());
    check(formula(1) == longest, "47 characters: " + formula(1));
    type(("= " + longest + "1").c_str());
    check(formula(1) == longest, "and not one more");
    const auto state = p.save();
    Plugin q;
    check(q.load(state) && q.save() == state, "a project keeps them");
    // A finger on the line with the formula takes it to the console.
    openPage(p, kCodeTab);
    tap(p, 300, 120);
    for (int i = 0; i < 46; ++i)
        letter(p, '\b');
    letter(p, '*'), letter(p, 't'), letter(p, '\n');
    p.run(64, music);
    check(formula(1) == "1*t", "a formula that is edited: " + formula(1));
    p.screen->on_close(p.p);
}

// BOUNCE: one cycle of what plays becomes the memory.
void testBounce()
{
    const auto prepared = [](Plugin& p, bool protect) { // what plays is the memory, bent, and nothing else
        p.playing = false;
        p.activate();
        makeOld(p);
        p.set("Program", 16); // backwards every now and then
        p.set("Sync", 0);
        p.set("Freq", 0.5);
        p.set("Mix", 1.0);
        p.set("Duck", 0.0); // compare the memory itself, without the live input riding its return
        p.set("Limiter", 0);
        p.set("Output", 0.0);
        if (! protect) // another core, which has to come back as well
        {
            p.set("Core", 1);
            p.set("Operator 1", 1);
            p.set("1 High", 0);
            p.set("1 Low", 0x3f);
            p.set("Operator 2", 0);
        }
        p.run(65536 + 640, music);
        if (protect)
            p.set("Write Protect", 1);
        p.run(6400, protect ? Source{} : Source{music});
        openPanel(p);
    };
    for (const bool protect : {true, false})
    {
        const std::string name = protect ? "bounce of a protected memory: " : "bounce: ";
        Plugin p;
        prepared(p, protect);
        const auto before = p.save();
        const auto source = protect ? Source{} : Source{music};
        barKey(p, kBounceKey);
        check(p.save() == before, name + "nothing to save has changed yet");
        const Audio first = p.run(65536, source);
        p.run(1024, source);
        p.p->on_main_thread(p.p);
        check(p.value("Write Protect") == 1.0 && p.value("Core") == 0.0 && p.value("Operator 1") == 0.0 && p.value("Operator 2") == 0.0, name + "it plays, as it is");
        const Audio then = p.run(65536 * 2, {});
        // One cycle later the same sound, but for the rounding to twelve bits.
        double most = 0.0, least = 1.0e9;
        for (int shift = -2048; shift <= 2048; ++shift) // where the recording began, in frames
        {
            double sum = 0.0;
            for (size_t i = 8192; i < 40000; i += 37)
                sum += std::fabs(static_cast<double>(first.l[i]) - then.l[static_cast<size_t>(static_cast<int>(i) + shift + 65536 - 1024)]);
            least = std::min(least, sum / 860.0);
            most = std::max(most, sum / 860.0);
        }
        check(least < 0.002 && most > 10.0 * least, name + "what plays is what played: " + text(least) + " beside " + text(most));
        const auto bounced = opened(p, p.save());
        check(bounced.memory.size() == 196608 && ! (bounced.memory == opened(p, before).memory), name + "and is saved");
        const auto after = p.save();
        barKey(p, kUndoKey);
        p.run(64, {});
        if (protect)
            check(p.save() == before, name + "undo has the memory, the instructions and PROTECT as they were");
        check(p.value("Write Protect") == (protect ? 1.0 : 0.0) && sound(p) == opened(p, before).sounding, name + "undo");
        p.p->on_main_thread(p.p);
        openPage(p, kBankTab);
        bankKey(p, kRedoKey);
        p.run(64, {});
        check(p.save() == after, name + "redo has the recording again");
        for (int i = 0; i < 12; ++i) // more of them than UNDO keeps
        {
            openPage(p, kCodeTab);
            barKey(p, kBounceKey);
            p.run(65536 * 2 + 640, {});
            p.p->on_main_thread(p.p);
        }
        openPage(p, kBankTab);
        for (int i = 0; i < 70; ++i)
        {
            bankKey(p, kUndoKeyOfBank);
            p.run(64, {});
            p.p->on_main_thread(p.p);
        }
        check(p.run(6400, music).finite(), name + "a long way back");
        p.screen->on_close(p.p);
    }
    // What ends it early: the key again, another program, a preset, a project.
    for (int way = 0; way < 5; ++way)
    {
        const std::string name = "a bounce that ends early, way " + std::to_string(way) + ": ";
        Plugin p, q;
        prepared(p, false);
        prepared(q, false);
        barKey(p, kBounceKey);
        const auto same = [&](int64_t n) { return difference(p.run(n, music), q.run(n, music)); };
        check(same(30000) == 0.0, name + "it cannot be heard");
        for (Plugin* one : {&p, &q})
            switch (way)
            {
            case 0:
                if (one == &p)
                    barKey(p, kBounceKey);
                break;
            case 1: one->set("Program", 4); break;
            case 2: one->preset("howl"); break;
            case 3:
            {
                Plugin other;
                other.set("Program", 9);
                one->load(other.save());
                break;
            }
            default:
                one->deactivate();
                one->activate();
            }
        if (way < 4)
            check(same(65536 * 2) == 0.0 && p.value("Write Protect") == 0.0 && p.save() == q.save(), name + "nothing is left of it");
        else
            check(p.run(65536 * 2, music).finite(), name + "goes on");
        p.p->on_main_thread(p.p);
        p.screen->on_close(p.p);
        q.screen->on_close(q.p);
    }
    {
        // The same at every size of block, and one that waits in a sleep begins with the sound.
        Plugin a, b;
        prepared(a, false);
        prepared(b, false);
        barKey(a, kBounceKey);
        barKey(b, kBounceKey);
        const double d = difference(a.run(200000, music), b.run(200000, music, {}, {1, 7, 64, 33, 2, 64, 15, 48}));
        check(d == 0.0 && a.save() == b.save() && a.value("Write Protect") == 1.0, "a bounce in other blocks differs by " + text(d));
        a.screen->on_close(a.p);
        b.screen->on_close(b.p);
        Plugin c;
        c.playing = false;
        c.activate();
        makeOld(c);
        check(c.run(44100, {}).asleep, "sleeps");
        openPanel(c);
        barKey(c, kBounceKey);
        c.run(6400, {});
        c.run(65536 * 2, music);
        c.p->on_main_thread(c.p);
        check(c.value("Write Protect") == 1.0 && c.run(65536, {}).peak() > 0.05, "one that was asked for in a sleep");
        c.screen->on_close(c.p);
    }
    {
        // The memory falls silent while it is being recorded: the recording goes on, and what sounded is in it.
        Plugin p;
        p.playing = false;
        p.activate();
        p.set("Sync", 0);
        p.set("Freq", 0.5 + std::log2(8192.0 / 44100.0) / 6.0); // it takes eight seconds
        p.set("Operator 2", 4);
        p.set("2 High", 0xf0); // half of them late
        p.set("2 Low", 0xf0);
        p.set("Feedback", 0.0);
        p.set("Mix", 1.0);
        openPanel(p);
        p.run(44100 * 2, music);
        p.run(44100 * 2, {});
        barKey(p, kBounceKey); // two seconds of sound, and from the sixth on nothing is left in the memory
        int drawn = 0;
        for (int i = 0; i < 60; ++i) // the picture shows how far it is
        {
            p.host.redraws = 0;
            Picture picture;
            auto s = picture.surface();
            sixteen_screen_rect_t dirty[SIXTEEN_SCREEN_MAX_DIRTY];
            p.screen->render(p.p, &s, false, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
            p.run(4410, {});
            drawn += p.host.redraws > 0 && p.value("Write Protect") == 0.0;
        }
        p.run(44100 * 4, {});
        p.p->on_main_thread(p.p);
        check(p.value("Write Protect") == 1.0, "a bounce goes on when the sound has ended");
        check(drawn > 50, "and shows how far it is: " + std::to_string(drawn));
        check(p.run(44100 * 8, {}).peak() > 0.05, "and what sounded is in it");
        p.screen->on_close(p.p);
    }
    {
        // A project that comes before the sound has heard of the key
        Plugin p;
        prepared(p, false);
        const auto state = p.save();
        barKey(p, kBounceKey);
        p.load(state);
        p.run(65536 * 2, music);
        p.p->on_main_thread(p.p);
        check(p.value("Write Protect") == 0.0, "a load takes the key back");
        barKey(p, kBounceKey);
        p.run(65536 + 1024, music);
        check(p.value("Write Protect") == 1.0, "and it works again afterwards");
        p.p->on_main_thread(p.p);
        p.screen->on_close(p.p);
    }
    {
        // Saved at any time it is a state of before or of after, and never one of between.
        Plugin p;
        prepared(p, false);
        p.set("Freq", 1.0); // 8,192 frames
        p.run(64, music);
        const auto want = opened(p, p.save()).sounding;
        std::atomic<bool> stop{false};
        std::thread audio([&] {
            while (! stop.load(std::memory_order_relaxed))
                p.run(64, music), p.out.clear();
        });
        int wrong = 0, seen = 0;
        for (int i = 0; i < 150; ++i)
        {
            barKey(p, kBounceKey);
            bool after = false;
            for (int k = 0; k < 200000 && ! after; ++k)
            {
                const Saved s = opened(p, p.save());
                after = ! s.memory.empty();
                wrong += after ? s.sounding[0] != 0.0 || s.sounding[1] != 0.0 || s.sounding[4] != 0.0 : s.sounding != want;
            }
            seen += after;
            barKey(p, kUndoKey);
        }
        stop = true;
        audio.join();
        check(seen == 150 && wrong == 0, std::to_string(wrong) + " saves in the middle of a bounce that ends, " + std::to_string(seen) + " bounces");
        p.screen->on_close(p.p);
    }
    {
        // WIPE on the console, and back
        Plugin p;
        prepared(p, true);
        const auto before = p.save();
        openPage(p, kTtyTab);
        typeLine(p, "wipe");
        const auto empty = [&] {
            const auto memory = opened(p, p.save()).memory;
            return memory.size() == 196608 && std::all_of(memory.begin(), memory.end(), [](uint8_t b) { return b == 0; });
        };
        check(empty(), "a save before the next block has the wiped memory");
        p.run(640, {});
        p.p->on_main_thread(p.p);
        check(empty(), "wipe empties the memory");
        typeLine(p, "undo");
        p.run(640, {});
        check(p.save() == before, "undo fills it again");
        p.screen->on_close(p.p);
        // A loop that goes on by itself ends with it.
        Plugin h;
        h.activate();
        h.set("Sync", 0);
        h.set("2 High", 0x78);
        h.set("2 Low", 0x7c);
        h.set("Feedback", 1.05);
        h.run(44100 * 3, music);
        openPanel(h);
        check(h.run(44100 * 4, {}).peak(44100 * 3) > 0.05, "howls");
        typeLine(h, "wipe");
        const Audio after = h.run(44100 * 2, {});
        check(after.peak(44100) < 1.0e-5, "wipe ends a loop: " + text(after.peak(44100)));
        h.screen->on_close(h.p);
    }
}

// Bank files, found in the player's folder beside the one with the plug-ins. These here are the test's own.
const clap_plugin_entry_t* gEntry = nullptr;
std::string gPath;
// Undo steps, banks, bounces and projects that come close together.
void testSteps()
{
    const auto settle = [](Plugin& p, const Source& source = music) {
        p.run(640, source);
        p.p->on_main_thread(p.p);
    };
    const auto empty = [](const std::vector<uint8_t>& memory) { return std::all_of(memory.begin(), memory.end(), [](uint8_t b) { return b == 0; }); };
    {
        // The factory may not call the host.
        Host h;
        const clap_plugin_t* const p = gFactory->create_plugin(gFactory, &h.host, gId);
        check(h.callbacks == 0 && h.flushes == 0 && h.wakes == 0, "create_plugin calls the host");
        p->init(p);
        p->destroy(p);
    }
    for (const bool early : {false, true})
    {
        // WIPE on a page that opens before the plug-in is active, and the steps after it
        const std::string name = early ? "wiped before it was active: " : "wiped: ";
        Plugin p;
        if (! early)
            p.activate();
        openPanel(p);
        openPage(p, kTtyTab);
        typeLine(p, "wipe");
        p.p->on_main_thread(p.p);
        if (early)
            p.activate();
        settle(p);
        openPage(p, kCodeTab);
        const double was = p.value("2 Low");
        bitCell(p, 1, 15);
        settle(p);
        const double edited = p.value("2 Low");
        barKey(p, kUndoKey);
        settle(p);
        check(edited != was && p.value("2 Low") == was, name + "undo");
        barKey(p, kUndoKey);
        settle(p);
        openPage(p, kTtyTab);
        typeLine(p, "wipe");
        settle(p);
        check(p.run(6400, music).finite(), name + "and once more");
        p.screen->on_close(p.p);
    }
    for (int way = 0; way < 2; ++way)
    {
        // What RESET, or the host's reset, has emptied stays empty after WIPE and UNDO, as it is saved.
        const std::string name = way ? "RESET with MIX at 0: " : "the host's reset: ";
        Plugin p;
        p.playing = false;
        p.activate();
        p.set("Sync", 0);
        p.set("Freq", 0.5);
        p.set("Feedback", 0.0);
        p.set("Filter Place", 0);
        p.set("Mix", way ? 0.0 : 1.0);
        p.run(65536 + 6400, music);
        if (way)
        {
            p.run(22050, {});
            p.set("Reset", 1);
        }
        else
            p.p->reset(p.p);
        p.run(6400, {});
        p.set("Write Protect", 1);
        p.set("Mix", 1.0);
        openPanel(p);
        openPage(p, kTtyTab);
        for (const char* line : {"wipe", "undo"})
        {
            typeLine(p, line);
            settle(p, {});
        }
        const double left = p.run(65536 * 2, {}).peak();
        check(empty(opened(p, p.save()).memory) && left == 0.0, name + "it comes back at " + text(left));
        p.screen->on_close(p.p);
    }
    {
        // An edit just after a bounce has ended, before the main thread has heard of that
        for (const bool late : {false, true})
        {
            Plugin p;
            p.playing = false;
            p.activate();
            p.set("Program", 16);
            p.set("Sync", 0);
            p.set("Freq", 0.5);
            p.run(65536 + 640, music);
            p.p->on_main_thread(p.p);
            openPanel(p);
            openPage(p, kCodeTab);
            const auto before = sound(p);
            barKey(p, kBounceKey);
            p.run(65536 + 1280, music);
            if (! late)
                p.p->on_main_thread(p.p);
            const auto bounced = sound(p);
            bitCell(p, 1, 15);
            p.run(64, music);
            p.p->on_main_thread(p.p);
            barKey(p, kUndoKey);
            settle(p);
            const bool one = sound(p) == bounced;
            barKey(p, kUndoKey);
            settle(p);
            check(bounced != before && one && sound(p) == before && p.value("Write Protect") == 0.0, std::string("an edit after a bounce, ") + (late ? "at once" : "later") + ": undo goes back in order");
            p.screen->on_close(p.p);
        }
    }
    {
        // UNDO and REDO take back what a step did, and nothing that was turned since.
        const std::vector<std::pair<const char*, double>> turns = {{"Mix", 1.0}, {"Freq", 0.8}, {"Feedback", 0.9}, {"Limiter", 0.0}};
        for (int way = 0; way < 5; ++way)
        {
            static const char* const kWays[] = {"a bit", "a wipe", "CLR", "a bounce", "a name"};
            const std::string name = std::string(kWays[way]) + " and UNDO: ";
            Plugin p;
            p.playing = false;
            p.activate();
            p.set("Sync", 0);
            for (const char* k : {"Mix", "Freq", "Feedback"})
                p.set(k, 0.5);
            p.set("Limiter", 1);
            p.set("Operator 2", 4);
            p.run(65536 + 640, music);
            openPanel(p);
            const double was = p.value("2 Low"), op = p.value("Operator 2");
            if (way == 0)
            {
                openPage(p, kCodeTab);
                bitCell(p, 1, 15);
            }
            else if (way == 3)
            {
                openPage(p, kCodeTab);
                barKey(p, kBounceKey);
                p.run(65536 + 1280, music);
            }
            else
                typeLine(p, way == 1 ? "wipe" : way == 2 ? "clr" : "name other");
            settle(p);
            std::map<std::string, double> done;
            for (const char* k : kInPrograms)
                done[k] = p.value(k);
            for (const auto& [k, v] : turns)
                p.set(k, v);
            settle(p);
            for (const bool back : {true, false, true})
            {
                typeLine(p, back ? "undo" : "redo");
                settle(p);
                const std::string what = name + (back ? "undo: " : "redo: ");
                check(back ? p.value("2 Low") == was && p.value("Operator 2") == op : p.value("2 Low") == done["2 Low"] && p.value("Operator 2") == done["Operator 2"], what + "the step");
                if (way != 2) // CLR has its own idea of all of these
                    for (const auto& [k, v] : turns)
                        check(near(p.value(k), v), what + k + " goes to " + text(p.value(k)));
            }
            p.screen->on_close(p.p);
        }
        // A lock of the host that was on during the edit is over by then.
        Plugin p;
        p.activate();
        p.set("Mix", 0.4);
        openPanel(p);
        openPage(p, kCodeTab);
        p.set("Mix", 1.0);
        settle(p);
        bitCell(p, 1, 15);
        settle(p);
        p.set("Mix", 0.4);
        settle(p);
        barKey(p, kUndoKey);
        settle(p);
        check(near(p.value("Mix"), 0.4), "UNDO brings a lock back: " + text(p.value("Mix")));
        p.screen->on_close(p.p);
    }
    {
        // An ordinary edit costs no recording, and of those there are four.
        Plugin p;
        p.playing = false;
        p.activate();
        p.set("Sync", 0);
        p.set("Freq", 0.5);
        p.run(65536 + 640, music);
        p.set("Write Protect", 1);
        p.run(640, {});
        const auto recorded = opened(p, p.save()).memory;
        openPanel(p);
        const auto line = [&](const char* what) {
            typeLine(p, what);
            settle(p, {});
        };
        for (int i = 0; i < 4; ++i)
            line("wipe");
        line("name one");
        line("name two");
        for (int i = 0; i < 6; ++i)
            line("undo");
        check(! empty(recorded) && opened(p, p.save()).memory == recorded, "a name after four wipes costs the recording");
        // Forward, too
        for (int program = 0; program < 6; ++program)
        {
            p.set("Program", program);
            line("wipe");
            line("undo");
            check(opened(p, p.save()).memory == recorded, "undo of a wipe in program " + std::to_string(program));
        }
        p.set("Program", 0);
        line("redo");
        check(opened(p, p.save()).memory == recorded, "a fifth recording is kept to go forward to");
        p.set("Program", 5);
        line("redo");
        check(empty(opened(p, p.save()).memory), "redo of the last wipe");
        p.screen->on_close(p.p);
    }
    {
        // What the host reads just after a load, and what a block that ran meanwhile has changed
        Plugin other;
        other.set("Program", 3);
        other.set("Freq", 0.123);
        other.set("Mix", 0.9);
        const auto project = other.save();
        Plugin p;
        p.activate();
        p.run(640, music);
        p.out.clear();
        std::map<std::string, double> host;
        const auto hear = [&] {
            for (const Event& e : p.out)
                for (const char* n : kInPrograms)
                    if (e.header.type == CLAP_EVENT_PARAM_VALUE && e.param.param_id == p.id(n))
                        host[n] = e.param.value;
            p.out.clear();
        };
        p.amid = [&] { p.load(project); };
        p.run(64, music, {setParam(10, p.id("Program"), 20)});
        for (const char* n : kInPrograms)
            host[n] = p.value(n);
        hear();
        for (int i = 0; i < 10; ++i)
        {
            settle(p);
            hear();
        }
        int wrong = 0;
        for (const char* n : kInPrograms)
            wrong += host[n] != p.value(n);
        check(wrong == 0, "after a load amid a block the host is wrong about " + std::to_string(wrong) + " parameters");
    }
    {
        // More steps than the queue holds, for a host that asks for nothing until much later
        Plugin p;
        openPanel(p);
        const auto list = presetList();
        for (int i = 0; i < 600; ++i)
            p.preset(list[static_cast<size_t>(i % 30)].key.c_str());
        p.activate();
        p.out.clear();
        settle(p);
        check(p.out.size() < 600 && p.gestureFault == 0, std::to_string(p.out.size()) + " events at once after 600 presets");
        openPage(p, kCodeTab);
        const double was = p.value("2 Low");
        bitCell(p, 1, 15);
        settle(p);
        check(p.value("2 Low") != was, "and the panel works");
        p.screen->on_close(p.p);
    }
}

void testBanks()
{
    const char* const temp = std::getenv("TMPDIR");
    std::string folderName = std::string(temp && *temp ? temp : "/tmp") + "/re-encode-test-XXXXXX";
    char* const folder = &folderName[0];
    if (! mkdtemp(folder))
    {
        check(false, "a folder for the test: " + folderName);
        return;
    }
    const std::string at = folder;
    std::vector<std::string> made;
    const auto write = [&](const std::string& name, const std::string& content) {
        const std::string path = at + "/Presets/re-encode/" + name;
        if (FILE* f = std::fopen(path.c_str(), "wb"))
        {
            std::fwrite(content.data(), 1, content.size(), f);
            std::fclose(f);
            made.push_back(path);
        }
    };
    mkdir((at + "/Presets").c_str(), 0700);
    mkdir((at + "/Presets/re-encode").c_str(), 0700);
    const std::string program = "\t\tB3: {\n\t\t\tName: \"Own Test\"\n\t\t\tModified: false\n\t\t\tInputLevel: 6.0 dB\n\t\t\tLimiter: On \n\t\t\tFilterFreq: LP 5000.0 Hz\n"
                                "\t\t\tFilterPlacement: Feedback \n\t\t\tFeedbackAmount: 25.0 %\n\t\t\tFeedbackFlip: On \n\t\t\tFeedbackInvert: Off \n\t\t\tOutputLevel: 0.0 dB\n\t\t\tMix: 75.0 %\n"
                                "\t\t\tClockFreq: 1/4T \n\t\t\tSyncMode: Triplets \n\t\t\tReverse: On \n\t\t\tOperator1: OSC \n\t\t\tOperand1.High: 0x12 \n\t\t\tOperand1.Low: 0x34 \n"
                                "\t\t\tOperator2: SUB \n\t\t\tOperand2.High: 0xab \n\t\t\tOperand2.Low: 0xCD \n\t\t}\n";
    const std::string good = "Permut8BankV2: {\n\tCurrentProgram: B3\n\tPrograms: {\n" + program + "\t}\n\tFirmware: {\n\t\tName: \"\"\n\t\tCode: {\n\t\t}\n\t}\n}\n";
    std::string code = good;
    code.replace(code.find("Code: {\n"), 8, "Code: {\n\t\t\t0x10, 0x20\n");
    write("Mine.p8bank", good);
    write("needs code.p8bank", code);
    write("Not One.p8bank", "hello");
    write("short.P8BANK", good.substr(0, good.size() / 2));
    write("notes.txt", good);
    // Wherever the plug-in is below Plugins, or beside Presets.
    for (const char* file : {"/Plugins/re-encode.clap", "/plugins/hdslave/re-encode.clap", "/re-encode.clap", "/Plugins/re-encode.clap/"})
    {
        gEntry->init((at + file).c_str());
        Plugin p;
        p.activate();
        openPanel(p);
        openPage(p, kTtyTab);
        typeLine(p, "load mine");
        p.run(64, {});
        check(opened(p, p.save()).names[13] == "Own Test", std::string("the banks beside ") + file);
        p.screen->on_close(p.p);
    }
    for (const char* file : {"", "/", "re-encode.clap", "Plugins/re-encode.clap", "/re-encode.clap"}) // no such folder, or none of ours
    {
        gEntry->init(file);
        Plugin p;
        p.activate();
        openPanel(p);
        openPage(p, kTtyTab);
        const auto before = p.save();
        typeLine(p, "ls");
        typeLine(p, "load mine");
        p.run(64, {});
        check(p.save() == before, std::string("no banks for ") + file);
        p.screen->on_close(p.p);
    }
    const std::string file = at + "/Plugins/re-encode.clap";
    gEntry->init(file.c_str());
    {
        // The steps before a bank stay when it is taken back and brought again.
        Plugin p;
        p.activate();
        openPanel(p);
        const auto step = [&](const char* line) {
            openPage(p, kTtyTab);
            typeLine(p, line);
            p.run(640, music);
            p.p->on_main_thread(p.p);
        };
        openPage(p, kCodeTab);
        const auto before = p.save();
        bitCell(p, 1, 15);
        p.run(640, music);
        const auto edited = p.save();
        step("load mine");
        const auto bank = p.save();
        step("undo");
        check(p.save() == edited, "undo of a bank");
        step("redo");
        check(p.save() == bank, "redo of a bank");
        step("undo");
        check(p.save() == edited, "undo of a bank once more");
        step("undo");
        check(p.save() == before, "and the step before it");
        step("redo");
        step("redo");
        check(p.save() == bank, "and forward again");
        p.screen->on_close(p.p);
    }
    {
        // A recording wiped after the bank comes back with the bank's UNDO, from whatever program that is done, and goes
        // again with REDO.
        Plugin p;
        p.playing = false;
        p.activate();
        p.set("Sync", 0);
        p.set("Freq", 0.5);
        p.run(65536 + 640, music);
        p.set("Write Protect", 1);
        p.run(640, {});
        openPanel(p);
        openPage(p, kTtyTab);
        const auto step = [&](const char* line) {
            typeLine(p, line);
            p.run(640, {});
            p.p->on_main_thread(p.p);
        };
        const Saved before = opened(p, p.save());
        step("load mine");
        step("wipe");
        step("name gone");
        p.set("Program", 7);
        p.run(640, {});
        const Saved wiped = opened(p, p.save());
        for (int round = 0; round < 3; ++round)
        {
            step("undo");
            const Saved back = opened(p, p.save());
            check(back.memory == before.memory && back.names == before.names, "UNDO of a bank after a wipe, round " + std::to_string(round));
            step("redo");
            const Saved again = opened(p, p.save());
            check(again.memory == wiped.memory && again.names == wiped.names, "REDO of a bank after a wipe, round " + std::to_string(round));
        }
        p.screen->on_close(p.p);
    }
    {
        // Numbers are read the same where the host writes them with a comma, and files whatever the case of their end.
        write("Loud.P8BANK", good);
        const std::string old = std::setlocale(LC_NUMERIC, nullptr);
        for (const char* place : {"C", "de_DE.UTF-8"})
        {
            if (! std::setlocale(LC_NUMERIC, place))
                continue;
            Plugin p;
            p.activate();
            openPanel(p);
            openPage(p, kTtyTab);
            typeLine(p, "load loud");
            p.run(640, music);
            check(near(p.value("Input"), std::sqrt(6.0 / 54.0), 0.01) && near(p.value("Mix"), 0.75) && near(p.value("Feedback"), 0.25), std::string("a bank in ") + place);
            for (const char* n : {"Freq", "Input", "Filter", "Feedback", "Output", "Mix"})
                for (const double v : {0.123, 0.437, 0.871})
                {
                    char t[64];
                    double back = -9.0;
                    clap_param_info_t info{};
                    for (uint32_t i = 0; i < p.params->count(p.p) && std::strcmp(info.name, n); ++i)
                        p.params->get_info(p.p, i, &info);
                    const double value = info.min_value + v * (info.max_value - info.min_value);
                    p.params->value_to_text(p.p, info.id, value, t, sizeof t);
                    check(p.params->text_to_value(p.p, info.id, t, &back) && near(back, value, 0.02 * (info.max_value - info.min_value)), std::string(n) + " as \"" + t + "\" in " + place);
                }
            std::string dot = "12.5 %";
            double v = 0.0;
            check(p.params->text_to_value(p.p, p.id("Mix"), dot.c_str(), &v) && near(v, 0.125), std::string("12.5 % in ") + place);
            p.screen->on_close(p.p);
        }
        std::setlocale(LC_NUMERIC, old.c_str());
        std::remove((at + "/Presets/re-encode/Loud.P8BANK").c_str());
    }
    {
        // A bank before the sound has taken a project's recording, or a RESET
        Plugin a;
        a.playing = false;
        a.activate();
        a.set("Sync", 0);
        a.set("Freq", 0.5);
        a.run(65536 + 640, music);
        a.set("Write Protect", 1);
        a.run(640, {});
        const auto project = a.save();
        const auto recorded = opened(a, project).memory;
        Plugin p;
        p.activate();
        p.run(640, {});
        openPanel(p);
        openPage(p, kTtyTab);
        check(p.load(project), "loads");
        typeLine(p, "load mine");
        p.run(640, {});
        p.p->on_main_thread(p.p);
        check(opened(p, p.save()).memory == recorded, "a bank just after a project loses its recording");
        typeLine(p, "load mine");
        p.run(640, {});
        const Saved s = opened(p, p.save());
        check(s.names[13] == "Own Test" && s.memory == recorded, "a moment later it is loaded, beside the recording");
        p.screen->on_close(p.p);
        for (const bool ran : {true, false})
        {
            Plugin q;
            q.playing = false;
            q.activate();
            makeOld(q); // KEEP BASS would let the last of the input ring out into the empty memory
            q.set("Sync", 0);
            q.set("Freq", 0.5);
            q.run(65536 + 640, music);
            openPanel(q);
            openPage(q, kTtyTab);
            typeLine(q, "reset");
            if (ran)
                q.run(64, {});
            typeLine(q, "load mine");
            q.set("Write Protect", 1);
            q.run(640, {});
            const auto memory = opened(q, q.save()).memory;
            check(std::all_of(memory.begin(), memory.end(), [](uint8_t b) { return b == 0; }), std::string("RESET, then a bank") + (ran ? " a block later" : " at once"));
            q.screen->on_close(q.p);
        }
    }
    {
        // As many files as there are pages for: ls finds every one, in the order of their names.
        for (int i = 0; i < 17; ++i)
            write("bank " + std::string(1, static_cast<char>('a' + i)) + ".p8bank", good);
        Plugin p;
        p.activate();
        openPanel(p);
        openPage(p, kTtyTab);
        std::set<uint64_t> pages;
        for (const char* line : {"ls", "ls 2", "ls 3", "ls 4", "ls 9", "ls 0", "ls x"})
        {
            typeLine(p, "help");
            typeLine(p, line);
            Picture pic;
            auto surface = pic.surface();
            sixteen_screen_rect_t dirty[SIXTEEN_SCREEN_MAX_DIRTY];
            p.screen->render(p.p, &surface, true, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
            uint64_t h = 1469598103934665603u;
            for (int y = 26; y < 90; ++y)
                for (int x = 0; x < kW; ++x)
                    h = (h ^ *pic.at(x, y)) * 1099511628211u;
            pages.insert(h);
        }
        check(pages.size() >= 4, "ls shows " + std::to_string(pages.size()) + " pages of 21 files");
        typeLine(p, "load bank q");
        p.run(64, music);
        check(opened(p, p.save()).names[13] == "Own Test", "the last of many banks");
        p.screen->on_close(p.p);
        for (int i = 0; i < 17; ++i)
            std::remove((at + "/Presets/re-encode/bank " + std::string(1, static_cast<char>('a' + i)) + ".p8bank").c_str());
    }
    {
        Plugin p;
        p.activate();
        p.set("Mix", 0.77);
        p.run(640, music);
        openPanel(p);
        const auto before = p.save();
        openPage(p, kBankTab);
        const auto press = [&](int i) { // the first file is at the top left, the second beside it
            bankKey(p, kFilesKey);
            tap(p, i % 2 * 390 + 195, 65 + i / 2 * 35 + 17);
            p.run(64, music);
        };
        press(0);
        Saved s = opened(p, p.save());
        const std::vector<double> want = {0, 3, 0x12, 0x34, 4, 0xab, 0xcd};
        check(s.program == 13 && s.names[13] == "Own Test" && std::equal(want.begin(), want.end(), s.programs[13].begin()), "a bank: " + s.names[13]);
        check(near(p.value("Mix"), 0.75) && near(p.value("Feedback"), 0.25) && p.value("Flip L/R") == 1.0 && p.value("Reverse") == 1.0 && p.value("Limiter") == 1.0 && p.value("Sync") == 2.0 &&
                  p.value("Cycle") == 5.0 && p.value("Filter") < -0.1 && p.value("Input") > 0.1,
              "with all its values");
        check(s.names[0] == "Blank" && s.programs[0] == s.programs[29], "and what it leaves out is blank");
        bankKey(p, kUndoKeyOfBank);
        p.run(64, music);
        check(p.save() == before, "undo has all thirty programs again");
        bankKey(p, kRedoKey);
        p.run(64, music);
        check(opened(p, p.save()).programs == s.programs, "redo has the bank");
        bankKey(p, kUndoKeyOfBank);
        p.run(64, music);
        for (int i = 1; i < 6; ++i)
        {
            openPage(p, kBankTab);
            press(i);
            check(p.save() == before, "a file that is no bank, or not whole, or needs more than there is, changes nothing: " + std::to_string(i));
        }
        openPage(p, kTtyTab);
        typeLine(p, "ls");
        typeLine(p, "load mine");
        p.run(64, music);
        check(opened(p, p.save()).programs == s.programs, "load, by how its name begins");
        typeLine(p, "undo");
        typeLine(p, "load 1");
        p.run(64, music);
        check(opened(p, p.save()).programs == s.programs, "and by its number");
        // Numbers beyond what the controls have, which no project could hold
        std::string far = good;
        for (const auto& [from, to] : {std::pair<const char*, const char*>{"InputLevel: 6.0", "InputLevel: 4000.0"}, {"Mix: 75.0", "Mix: 900.0"}, {"FeedbackAmount: 25.0", "FeedbackAmount: -80.0"}, {"OutputLevel: 0.0", "OutputLevel: -4000.0"}})
            far.replace(far.find(from), std::strlen(from), to);
        std::string elsewhere = far; // in a program that does not sound
        elsewhere.replace(elsewhere.find("CurrentProgram: B3"), 18, "CurrentProgram: A0");
        write("Mine.p8bank", elsewhere);
        typeLine(p, "load mine");
        p.run(64, music);
        const auto stored = opened(p, p.save()).programs[13];
        check(p.value("Program") == 0.0 && stored[11] == 1.0 && stored[15] == 0.0 && stored[18] == -1.0 && stored[19] == 1.0, "values too large, in a program that waits: " + text(stored[19]));
        write("Mine.p8bank", far);
        p.host.wakes = 0;
        typeLine(p, "load mine");
        check(p.host.wakes > 0, "a bank wakes a track that sleeps");
        p.run(64, music);
        check(p.value("Input") == 1.0 && p.value("Mix") == 1.0 && p.value("Feedback") == 0.0 && p.value("Output") == -1.0, "values too large end where the knobs do");
        Plugin holds;
        check(holds.load(p.save()) && holds.save() == p.save(), "and a project holds them");
        // Any damage
        Rng rng{3};
        for (int i = 0; i < 400; ++i)
        {
            std::string bad = good;
            for (int k = 1 + rng.below(6); k > 0; --k)
                bad[static_cast<size_t>(rng.below(static_cast<int>(bad.size())))] = "{}:\"\n 0xZ\\"[rng.below(10)];
            if (i % 3 == 0)
                bad.resize(static_cast<size_t>(rng.below(static_cast<int>(bad.size()))));
            write("Mine.p8bank", bad);
            typeLine(p, "load mine");
            check(p.run(128, music).finite(), "a damaged bank");
            p.p->on_main_thread(p.p);
        }
        Plugin q;
        check(q.load(p.save()) && q.save() == p.save(), "a project after them");
        p.screen->on_close(p.p);
    }
    gEntry->init(gPath.c_str());
    for (const std::string& f : made)
        std::remove(f.c_str());
    for (const char* f : {"/Presets/re-encode", "/Presets", ""})
        rmdir((at + f).c_str());
}

// A plug-in's MIDI input takes program changes.
void testMidiPrograms()
{
    Plugin p;
    p.activate();
    p.run(64, music);
    const auto factory = factoryPrograms();
    const auto change = [&](int program) {
        Timed t{5, {}};
        t.e.midi = {};
        t.e.midi.header = {sizeof t.e.midi, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0};
        t.e.midi.data[0] = 0xc3;
        t.e.midi.data[1] = static_cast<uint8_t>(program);
        p.out.clear();
        p.run(128, music, {t});
    };
    change(17);
    check(p.value("Program") == 17.0 && sound(p) == factory[17] && told(p, "Program") == 17.0, "a program change");
    change(30);
    change(127);
    check(p.value("Program") == 17.0, "but for one that is not there");
    // A host may save the state again only when it hears that there is something new in it.
    const auto unsaved = [&] {
        p.p->on_main_thread(p.p);
        return p.host.dirty.exchange(0) > 0;
    };
    check(unsaved(), "a program change is something to save");
    change(17);
    check(! unsaved(), "but not the same again");
    for (const int keys : {0, 1, 2, 3, 4})
    {
        p.set("Notes", keys);
        p.run(128, music);
        unsaved();
        const auto before = p.save();
        p.run(640, music, {note(5, CLAP_EVENT_NOTE_ON, 64), note(300, CLAP_EVENT_NOTE_OFF, 64)});
        const bool other = p.save() != before;
        check(unsaved() == other, "KEYS at " + std::to_string(keys) + (other ? " changes the state and says nothing" : " says that the state is another one"));
    }
}

// What a host may do that DriftOS does not
void testOddHosts()
{
    Plugin p;
    p.activate();
    p.run(64, music);
    const clap_plugin_params_t* const params = p.params;
    // Text of values out of range
    for (uint32_t i = 0; i < params->count(p.p); ++i)
    {
        clap_param_info_t info{};
        params->get_info(p.p, i, &info);
        char low[64], high[64], t[64];
        check(params->value_to_text(p.p, info.id, info.min_value, low, sizeof low) && params->value_to_text(p.p, info.id, info.max_value, high, sizeof high), info.name);
        for (const double v : {info.max_value + 1.0, info.max_value + 91.0, 1.0e300, HUGE_VAL, info.min_value - 1.0, -1.0e300, std::nan("")})
            check(params->value_to_text(p.p, info.id, v, t, sizeof t) && (! std::isfinite(v) || ! std::strcmp(t, v > info.max_value ? high : low)),
                  std::string(info.name) + " of " + text(v) + " is \"" + t + "\"");
    }
    // A block without an output is an error, but what the host says in it holds.
    Timed mix = setParam(0, p.id("Mix"), 0.125);
    const clap_input_events_t in = {&mix.e, [](const clap_input_events_t*) -> uint32_t { return 1; },
                                    [](const clap_input_events_t* l, uint32_t) { return &static_cast<const Event*>(l->ctx)->header; }};
    const clap_output_events_t out = {&p, Plugin::push};
    clap_process_t block{};
    block.frames_count = 64;
    block.in_events = &in;
    block.out_events = &out;
    check(p.p->process(p.p, &block) == CLAP_PROCESS_ERROR && near(p.value("Mix"), 0.125), "a block without an output loses a knob");
    // What was silent is no longer.
    std::array<float, 64> l, r;
    for (size_t i = 0; i < 64; ++i)
        l[i] = r[i] = 0.5f * std::sin(static_cast<float>(i));
    float* both[2] = {l.data(), r.data()};
    clap_audio_buffer_t buffer{};
    buffer.data32 = both;
    buffer.channel_count = 2;
    buffer.constant_mask = 0;
    clap_audio_buffer_t made = buffer;
    made.constant_mask = 3;
    block.audio_inputs = &buffer;
    block.audio_outputs = &made;
    block.audio_inputs_count = block.audio_outputs_count = 1;
    p.p->process(p.p, &block);
    check(made.constant_mask == 0, "the output is called constant");
    // Every key that went down gets its end, however many are held.
    p.out.clear();
    std::vector<Timed> keys;
    for (int i = 0; i < 40; ++i)
        keys.push_back(note(i, CLAP_EVENT_NOTE_ON, 30 + i, 1000 + i));
    for (int i = 0; i < 40; ++i)
        keys.push_back(note(100 + i, CLAP_EVENT_NOTE_OFF, 30 + i, 1000 + i));
    p.run(640, music, keys);
    std::set<int> ended;
    int ends = 0;
    for (const Event& e : p.out)
        if (e.header.type == CLAP_EVENT_NOTE_END)
        {
            ended.insert(e.note.note_id);
            ++ends;
        }
    check(ends == 40 && ended.size() == 40, std::to_string(ended.size()) + " of 40 keys have their end");
}

// What a plug-in asks of its host costs the whole host: nothing while it only plays, and pictures only while its page is open.
void testHostCalls()
{
    Plugin p;
    p.activate();
    for (int program : {0, 6, 11, 21, 29})
    {
        p.set("Program", program);
        p.run(44100, music);
        p.host.forget();
        p.out.clear();
        std::vector<Timed> turns;
        for (int i = 0; i < 200; ++i) // the host's own knob or automation
            turns.push_back(setParam(i * 400, p.id("Feedback"), 0.2 + 0.003 * i));
        p.run(44100 * 4, music, turns);
        check(p.host.calls() <= 1 && p.out.empty(), "playing with the page closed asks nothing of the host: " + std::to_string(p.host.calls()) + " calls, " +
                                                        std::to_string(p.out.size()) + " events in program " + std::to_string(program));
    }
    openPanel(p);
    Picture picture;
    auto s = picture.surface();
    sixteen_screen_rect_t dirty[SIXTEEN_SCREEN_MAX_DIRTY];
    p.host.forget();
    for (int i = 0; i < 240; ++i) // four seconds of a 60 Hz screen
    {
        p.run(735, music);
        p.screen->render(p.p, &s, false, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
    }
    check(p.host.redraws > 60 && p.host.redraws <= 125 && p.host.calls() == p.host.redraws,
          "the open page asks for pictures only: " + std::to_string(p.host.redraws) + " in four seconds, " + std::to_string(p.host.calls()) + " calls");
    p.set("Program", 0);
    p.set("Feedback", 0.8);
    p.run(44100 * 90, {});
    p.host.forget();
    for (int i = 0; i < 240; ++i)
    {
        p.run(735, {});
        p.screen->render(p.p, &s, false, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
    }
    check(p.host.calls() == 0, "silent, it asks nothing of the host: " + std::to_string(p.host.calls()) + " calls");
}

// CUT with nothing else in the way: one bar in the memory, only what comes back, no echoes, filters or levels.
void bareCuts(Plugin& p)
{
    makeOld(p);
    const std::pair<const char*, double> kBare[] = {{"Core", 8}, {"Operator 1", 1}, {"1 High", 0}, {"1 Low", 0}, {"Operator 2", 0}, {"2 High", 0}, {"2 Low", 0}, {"Sync", 3}, {"Cycle", 3},
                                                    {"Input", 0}, {"Limiter", 0}, {"Filter", 0}, {"Filter Place", 0}, {"Feedback", 0}, {"Flip L/R", 0}, {"Output", 0}, {"Mix", 1}, {"Duck", 0},
                                                    {"Fall", 0}, {"Splice", 0.5}, {"Smooth", 0}, {"Keep Bass", 0}, {"Echo Time", 0}};
    for (const auto& [name, v] : kBare)
        p.set(name, v);
}

// Which eighth of the bar is heard in each of its eighths. In 120 beats a minute one is 11,025 frames long.
void testCuts()
{
    constexpr int kEighth = 11025, kBar = 8 * kEighth;
    const auto tone = [](int step) { return 400.0 + 160.0 * step; };
    const Source steps = [&](int64_t f, float& l, float& r) {
        l = r = static_cast<float>(0.2 * std::sin(2.0 * kPi * tone(static_cast<int>(f / kEighth % 8)) * static_cast<double>(f) / kRate));
    };
    const auto heard = [&](const Audio& a, int bar) { // a letter for each eighth, '-' where there is nothing
        std::string s;
        for (int k = 0; k < 8; ++k)
        {
            const auto at = static_cast<size_t>(bar * kBar + k * kEighth + 3000);
            double most = 0.02;
            char c = '-';
            for (int t = 0; t < 8; ++t)
                if (const double x = partial(a.l, at, 4096, tone(t)); x > most)
                    most = x, c = static_cast<char>('1' + t);
            s += c;
        }
        return s;
    };
    using Values = std::vector<std::pair<const char*, double>>;
    const auto play = [&](const Values& values, int bars = 3) {
        Plugin p;
        p.activate();
        bareCuts(p);
        for (const auto& [name, v] : values)
            p.set(name, v);
        return p.run(bars * kBar + kEighth, steps);
    };
    struct Case
    {
        const char* what;
        Values values;
        const char* want;
    };
    const Case kCases[] = {
        {"no step is cut", {{"1 Low", 0x20}}, "12345678"},
        {"cutting is off", {{"Operator 1", 0}, {"1 High", 0xff}, {"1 Low", 0x20}}, "12345678"},
        {"every second eighth is the one before", {{"1 High", 0xff}, {"1 Low", 0x20}}, "11335577"},
        {"only where the steps are", {{"1 High", 0x0f}, {"1 Low", 0x20}}, "12345577"},
        {"a quarter again", {{"1 High", 0xff}, {"1 Low", 0x40}}, "12125656"},
        {"one eighth four times", {{"1 High", 0xff}, {"1 Low", 0x60}}, "11115555"},
        {"half a bar again", {{"1 High", 0xff}, {"1 Low", 0x80}}, "12341234"},
        {"neighbours trade places", {{"1 High", 0xff}, {"2 High", 0x20}}, "21436587"},
        {"quarters trade places", {{"1 High", 0xff}, {"2 High", 0x40}}, "34127856"},
        {"gaps", {{"2 Low", 0x11}}, "123-567-"},
        {"gaps beside cuts", {{"1 High", 0x02}, {"1 Low", 0x20}, {"2 Low", 0x01}}, "1234567-"},
        {"backwards, the one that has just been", {{"1 High", 0x11}, {"Operator 2", 1}}, "12335677"},
    };
    for (const Case& c : kCases)
    {
        const std::string now = heard(play(c.values), 2);
        check(now == c.want, std::string(c.what) + ": " + now + " and not " + c.want);
    }
    {
        // How often: always, one round in two, one in four, and any, which is the same ones every time.
        const auto rounds = [&](int every) {
            const Audio a = play({{"Operator 1", every}, {"1 High", 0xff}, {"1 Low", 0x20}}, 9);
            std::string s;
            for (int bar = 1; bar < 9; ++bar)
                s += heard(a, bar) == "11335577" ? 'x' : heard(a, bar) == "12345678" ? '.' : '?';
            return s;
        };
        const std::string always = rounds(1), two = rounds(2), four = rounds(3), any = rounds(4);
        check(always == "xxxxxxxx", "always: " + always);
        check(two == "x.x.x.x." || two == ".x.x.x.x", "one round in two: " + two);
        check(std::count(four.begin(), four.end(), 'x') == 2 && std::count(four.begin(), four.end(), '.') == 6, "one round in four: " + four);
        check(any == rounds(4), "any, but the same every time: " + any);
    }
    {
        // FALL: the four times get quieter, or come up.
        const auto levels = [&](double fall) {
            const Audio a = play({{"1 High", 0xff}, {"1 Low", 0x60}, {"Fall", fall}});
            std::array<double, 4> v;
            for (int k = 0; k < 4; ++k)
                v[static_cast<size_t>(k)] = partial(a.l, static_cast<size_t>(2 * kBar + k * kEighth + 3000), 4096, tone(0));
            return v;
        };
        const auto even = levels(0.0), down = levels(0.8), up = levels(-0.8);
        check(near(even[3], even[0], 0.02 * even[0]), "the same level each time");
        check(near(down[0], even[0], 0.02 * even[0]) && down[1] < 0.9 * down[0] && down[2] < 0.9 * down[1] && down[3] < 0.5 * down[0], "each time quieter: " + text(down[3] / down[0]));
        check(up[1] > 1.1 * up[0] && up[2] > 1.1 * up[1] && near(up[3], even[0], 0.25 * even[0]), "each time louder: " + text(up[0] / up[3]));
    }
    {
        // Nothing clicks where a piece begins. A tone has no step in it that is steeper than its own; a hard splice does.
        const Source steady = [](int64_t f, float& l, float& r) { l = r = static_cast<float>(0.3 * std::sin(2.0 * kPi * 331.0 * static_cast<double>(f) / kRate)); };
        const auto roughness = [&](const Values& values, bool hold) {
            Plugin p;
            p.activate();
            bareCuts(p);
            p.set("1 High", 0xff);
            for (const auto& [name, v] : values)
                p.set(name, v);
            Audio a = p.run(2 * kBar + 5000, steady);
            if (hold)
            {
                p.set("Write Protect", 1);
                a = p.run(2 * kBar, {});
            }
            double most = 0.0;
            for (size_t i = hold ? 64 : kBar + 200; i + 8 < a.l.size(); ++i) // two steps of the memory's clock apart
                most = std::max(most, std::fabs(static_cast<double>(a.l[i]) - 2.0 * a.l[i + 4] + a.l[i + 8]));
            return most;
        };
        const double plain = roughness({}, false), hard = roughness({{"1 Low", 0x24}, {"Splice", 0}}, false);
        check(hard > 3.0 * plain, "a splice of no length is heard: " + text(hard) + " beside " + text(plain));
        const std::pair<const char*, Values> kSoft[] = {{"repeats", {{"1 Low", 0x24}}}, {"trades", {{"2 High", 0x30}}}, {"gaps", {{"2 Low", 0x55}}}, {"backwards", {{"Operator 2", 1}}},
                                                        {"at half the speed", {{"Operator 2", 2}}}, {"twice as fast", {{"Operator 2", 3}}}, {"down to a stop", {{"Operator 2", 4}}}};
        for (const auto& [what, values] : kSoft)
        {
            const double soft = roughness(values, false), held = roughness(values, true);
            check(soft < 0.6 * hard, std::string(what) + " without a click: " + text(soft) + ", hard " + text(hard));
            check(held < 0.6 * hard, std::string(what) + " in a memory that is held: " + text(held));
        }
    }
    {
        // KEEP BASS: what is low goes past the cuts, also where they leave a gap.
        const Source low = [](int64_t f, float& l, float& r) { l = r = static_cast<float>(0.3 * std::sin(2.0 * kPi * 55.0 * static_cast<double>(f) / kRate)); };
        const auto inGap = [&](double keep) {
            Plugin p;
            p.activate();
            bareCuts(p);
            p.set("2 Low", 0x55);
            p.set("Keep Bass", keep);
            const Audio a = p.run(2 * kBar, low);
            return partial(a.l, static_cast<size_t>(kBar + kEighth + 1500), 8192, 55.0) / partial(a.l, static_cast<size_t>(kBar + 1500), 8192, 55.0);
        };
        const double without = inGap(0.0), with = inGap(0.8);
        check(without < 0.05 && with > 0.8, "the bass goes on in a gap: " + text(with) + ", and without: " + text(without));
    }
}

// How late the echoes of CUT are, in notes of the song, whatever its clock does.
void testEchoes()
{
    static const double kBeats[] = {0.125, 1.0 / 6, 0.25, 1.0 / 3, 0.375, 0.5, 2.0 / 3, 0.75, 1, 1.25, 1.5, 2, 3, 4};
    const Source hit = [](int64_t f, float& l, float& r) { l = r = f >= 100 && f < 400 ? static_cast<float>(0.5 * std::sin(0.2 * static_cast<double>(f - 100))) : 0.0f; };
    const auto late = [&](double tempo, bool song, const std::vector<std::pair<const char*, double>>& values, double expected) {
        Plugin p;
        p.tempo = tempo;
        p.playing = song;
        p.activate();
        bareCuts(p);
        p.set("Feedback", 0.5);
        for (const auto& [name, v] : values)
            p.set(name, v);
        const Audio a = p.run(static_cast<int64_t>(expected) + 3000, hit);
        size_t from = 1200;
        while (from < a.l.size() && std::fabs(a.l[from]) < 0.03f)
            ++from;
        size_t first = 0;
        while (first < 1200 && std::fabs(a.l[first]) < 0.06f)
            ++first;
        return static_cast<double>(from) - static_cast<double>(first);
    };
    for (int k = 0; k < 14; ++k)
        for (const double tempo : {90.0, 120.0, 174.0})
        {
            const double want = kBeats[k] * 60.0 / tempo * kRate;
            const double got = late(tempo, true, {{"Cycle", 2}, {"Echo Time", k + 1}}, want);
            check(near(got, want, 90.0), "an echo of " + text(kBeats[k]) + " beats at " + text(tempo) + ": " + text(got) + " frames and not " + text(want));
        }
    // With a clock of its own as well, and by 120 beats a minute without a song
    for (const double freq : {0.45, 0.5, 0.6})
        check(near(late(100.0, true, {{"Sync", 0}, {"Freq", freq}, {"Echo Time", 8}}, 0.75 * 26460), 0.75 * 26460, 120.0), "three sixteenths beside a free clock at " + text(freq));
    // Longer than the memory: half as long, and again, until it fits
    const double got = late(120.0, true, {{"Cycle", 5}, {"Echo Time", 14}}, 11025);
    check(near(got, 11025, 90.0), "an echo that does not fit is halved: " + text(got));
}

// The programs that cut answer on the grid of the song: after one hit in two bars, whatever begins later begins on a
// thirty-second or a triplet. What turns or bends a piece begins where it wants.
void testGrooves()
{
    const auto factory = factoryPrograms();
    const std::vector<PresetName> list = presetList();
    int answers = 0;
    for (size_t k = 0; k < 30; ++k)
    {
        if (factory[k][0] != 8.0 || factory[k][4] != 0.0 || (static_cast<int>(factory[k][5]) & 3) != 0 || factory[k][kShared - 1] > 0.5)
            continue;
        Plugin p;
        p.tempo = 120.0;
        check(p.preset(list[k].key.c_str()), list[k].key);
        p.activate();
        p.set("Duck", 0.0);
        p.set("Filter", 0.0);
        const Source hit = [](int64_t f, float& l, float& r) {
            const int64_t i = f % 176400;
            l = r = i < 300 ? static_cast<float>(0.5 * std::sin(0.25 * static_cast<double>(i))) : 0.0f;
        };
        const Audio a = p.run(176400 * 2, hit);
        int begins = 0, off = 0;
        double worst = 0.0;
        size_t quiet = 0;
        for (size_t i = 600; i < a.l.size(); ++i)
        {
            const bool sounds = std::fabs(a.l[i]) > 0.005f;
            if (sounds && quiet > 1000 && a.peak(i, i + 300) > 0.02)
            {
                const double beat = static_cast<double>(i) / 22050.0;
                const double away = std::min(std::fabs(beat * 8.0 - std::round(beat * 8.0)) / 8.0, std::fabs(beat * 6.0 - std::round(beat * 6.0)) / 6.0) * 500.0; // ms
                ++begins;
                off += away > 12.0;
                worst = std::max(worst, away);
            }
            quiet = sounds ? 0 : quiet + 1;
        }
        answers += begins > 1;
        check(off == 0, list[k].name + ": " + std::to_string(off) + " of " + std::to_string(begins) + " answers beside the grid, by " + text(worst) + " ms at most");
    }
    check(answers >= 12, "programs that answer a hit: " + std::to_string(answers));
}

// The clear memory: what comes back is what went in, it is saved and bounced as it is, and the knobs that take from it do.
void testClear()
{
    constexpr int kBar = 88200;
    const auto tone = [](double hz) { return Source([hz](int64_t f, float& l, float& r) { l = r = static_cast<float>(0.3 * std::sin(2.0 * kPi * hz * static_cast<double>(f) / kRate)); }); };
    const auto clear = [](Plugin& p, const std::vector<std::pair<const char*, double>>& values) {
        p.activate();
        bareCuts(p);
        p.set("Memory", 1);
        for (const auto& [name, v] : values)
            p.set(name, v);
    };
    // An echo of a high tone is as loud as the tone. In two bars of 12 bits there is nothing left of it.
    const auto echoed = [&](int memory, double hz, const std::vector<std::pair<const char*, double>>& values) {
        Plugin p;
        clear(p, {{"Cycle", 2}, {"Feedback", 1.0}, {"Echo Time", 9}});
        p.set("Memory", memory);
        for (const auto& [name, v] : values)
            p.set(name, v);
        const Source all = tone(hz);
        const Audio a = p.run(36000, [&](int64_t f, float& l, float& r) { all(f, l, r); l = r = f < 11025 ? l : 0.0f; });
        return partial(a.l, 24000, 8192, hz) / 0.3;
    };
    const double kept = echoed(1, 14000.0, {}), lost = echoed(0, 14000.0, {});
    check(kept > 0.97 && kept < 1.03 && lost < 0.2, "an echo at 14 kHz: " + text(kept) + ", with 12 bits " + text(lost));
    check(echoed(1, 441.0, {}) > 0.97, "and at 441 Hz");
    // Three bits leave a sound that is far from the tone; a low rate brings frequencies that were not there.
    const auto beside = [&](const std::vector<std::pair<const char*, double>>& values, double at) {
        Plugin p;
        clear(p, {{"Smooth", 0}});
        for (const auto& [name, v] : values)
            p.set(name, v);
        p.run(kBar, tone(1000.0));
        const Audio a = p.run(kBar, tone(1000.0));
        return partial(a.l, 8192, 32768, at);
    };
    check(beside({}, 3000.0) < 1.0e-4 && beside({{"Bits", 3}, {"Filter Place", 3}}, 3000.0) > 0.003, "three bits: " + text(beside({{"Bits", 3}, {"Filter Place", 3}}, 3000.0)));
    double rate = 0.0;
    {
        Plugin p;
        check(p.params->text_to_value(p.p, p.id("Rate"), "8000 Hz", &rate) && rate > 0.0 && rate < 1.0, "a rate by its name: " + text(rate));
    }
    check(beside({}, 7000.0) < 1.0e-4 && beside({{"Rate", rate}, {"Filter Place", 3}}, 7000.0) > 0.01, "8 kHz: " + text(beside({{"Rate", rate}, {"Filter Place", 3}}, 7000.0)));
    check(beside({{"Rate", rate}, {"Bits", 2}, {"Filter Place", 0}}, 7000.0) < 1.0e-4, "nowhere, they do nothing");

    // Held, it is saved and loads as it is.
    Plugin a;
    clear(a, {{"1 High", 0x33}, {"1 Low", 0x09}, {"Mutate", 0.4}});
    a.run(kBar * 2 + 5000, music);
    const auto open = a.save();
    a.set("Write Protect", 1.0);
    a.run(640, {});
    const auto saved = a.save();
    const Saved in = opened(a, saved);
    check(in.kind == 2 && in.memory.size() == size_t(kBar) * 4 && open.size() < 10500, "a loop of one bar is saved with all its frames: " + std::to_string(in.memory.size()));
    Plugin b;
    check(b.load(saved) && b.save() == saved, "saves the same before it plays");
    b.activate();
    a.p->reset(a.p);
    a.now = b.now = 0;
    const Audio one = a.run(kBar * 2, {}), two = b.run(kBar * 2, {});
    check(two.peak() > 0.05 && difference(one, two) == 0.0, "sounds the same: " + text(two.peak()) + ", " + text(difference(one, two)));
    check(b.save() == saved, "saves the same after it played");
    check(b.load(open) && b.save() == open && b.load(saved) && b.save() == saved, "in a row");
    b.run(6400, music);
    check(b.save() == saved, "and while it plays");
    Rng rng{17};
    for (int i = 0; i < 60; ++i)
    {
        std::vector<uint8_t> bad(saved.begin(), saved.begin() + rng.below(static_cast<int>(saved.size())));
        check(! b.load(bad), "a state cut short is refused");
        bad = saved;
        bad[bad.size() - in.memory.size() - 30 * kLater * 8 - 9 + static_cast<size_t>(rng.below(5))] ^= static_cast<uint8_t>(1 + rng.below(255));
        if (b.load(bad))
            check(b.run(1024, music).finite(), "a changed state still runs");
        check(b.load(saved), "back");
    }
    check(b.save() == saved, "and nothing is lost");

    // BOUNCE: what is cut becomes the recording, and nothing cuts it again. One step back has everything as it was.
    for (const bool held : {false, true})
    {
        const std::string name = held ? "a held loop, bounced: " : "bounced: ";
        Plugin p;
        clear(p, {{"1 High", 0xff}, {"1 Low", 0x10}, {"2 High", 0x22}, {"2 Low", 0x40}, {"Mutate", 0.3}});
        p.run(kBar * 2, music);
        if (held)
            p.set("Write Protect", 1.0);
        p.run(640, held ? Source{} : Source{music});
        openPanel(p);
        const auto before = p.save();
        barKey(p, kBounceKey);
        const Audio first = p.run(kBar, held ? Source{} : Source{music});
        p.run(1024, {});
        p.p->on_main_thread(p.p);
        check(p.value("Core") == 8.0 && p.value("Operator 1") == 0.0 && p.value("2 High") == 0.0 && p.value("2 Low") == 0.0 && p.value("Mutate") == 0.0 && p.value("Write Protect") == 1.0, name + "it plays, as it is");
        const Audio then = p.run(kBar * 2, {});
        double off = 0.0;
        for (size_t i = 8192; i < 80000; ++i)
            off = std::max(off, std::fabs(static_cast<double>(first.l[i]) - then.l[i - 1024 + kBar]));
        check(first.peak() > 0.05 && off < 2.0e-4, name + "what plays is what played: " + text(off));
        const auto bounced = p.save();
        check(opened(p, bounced).kind == 2 && opened(p, bounced).memory.size() == size_t(kBar) * 4, name + "and is saved");
        Plugin q;
        check(q.load(bounced) && q.save() == bounced, name + "and loads");
        barKey(p, kUndoKey);
        p.run(640, {});
        check(sound(p) == opened(p, before).sounding && p.value("Write Protect") == held, name + "undo");
        if (held)
            check(p.save() == before, name + "undo has the loop as well");
        p.screen->on_close(p.p);
    }

    // The clock's pads bend all of the loop, in either memory, and what comes after them is in time again.
    for (const int memory : {0, 1})
        for (const auto& [pad, share] : {std::pair<int, double>{2, 0.5}, {6, 1.5}, {0, 0.0}})
        {
            const std::string name = std::string(memory ? "clear" : "12 bits") + ", pad " + std::to_string(pad) + ": ";
            Plugin p, plain;
            for (Plugin* q : {&p, &plain})
            {
                clear(*q, {{"Memory", memory}});
                q->run(kBar * 2, tone(441.0));
            }
            p.screen->on_open(p.p, kW, kH);
            openPage(p, kPlayTab);
            sideKey(p, kBendKey);
            p.screen->touch(p.p, SIXTEEN_TOUCH_DOWN, 51 + pad * 96, 62);
            p.run(22050, tone(441.0));
            const Audio bent = p.run(22016, tone(441.0));
            plain.run(22050 + 22016, tone(441.0));
            if (pad == 0)
                check(bent.peak(8000) < 0.001, name + "it stands, silent: " + text(bent.peak(8000)));
            else
                check(partial(bent.l, 2048, 16384, 441.0 * share) > 0.25 && partial(bent.l, 2048, 16384, 441.0) < 0.02, name + "all of it at that speed: " + text(partial(bent.l, 2048, 16384, 441.0 * share)));
            p.screen->touch(p.p, SIXTEEN_TOUCH_UP, 51 + pad * 96, 62);
            p.run(kBar * 2, tone(441.0));
            plain.run(kBar * 2, tone(441.0));
            const Audio x = p.run(kBar, tone(441.0)), y = plain.run(kBar, tone(441.0));
            check(difference(x, y) < 0.002, name + "in time again: " + text(difference(x, y)));
            p.screen->on_close(p.p);
        }
}

// PLAY, the page the panel opens on: steps, rows of keys, and the column beside them.
void testPlay()
{
    Plugin p;
    p.activate();
    p.set("Program", 1); // echoes, and no cuts
    p.run(64, music);
    p.screen->on_open(p.p, kW, kH);
    check(p.host.suggested == encodersOf(kPlayTab), "it opens on PLAY, with its encoders");
    const auto settle = [&] { p.run(256, music); };
    const auto code = [&] {
        char s[64];
        std::snprintf(s, sizeof s, "%d %02x %02x %d %02x %02x", static_cast<int>(p.value("Operator 1")), static_cast<int>(p.value("1 High")), static_cast<int>(p.value("1 Low")),
                      static_cast<int>(p.value("Operator 2")), static_cast<int>(p.value("2 High")), static_cast<int>(p.value("2 Low")));
        return std::string(s);
    };
    const auto after = [&](const std::string& want, const char* what) {
        settle();
        check(code() == want, std::string(what) + ": " + code() + " and not " + want);
    };
    const auto start = sound(p);
    check(code() == "0 00 00 0 00 00", "a program without cuts: " + code());
    // The first key is heard: all steps, always. One step back undoes both.
    playKey(p, kRepeatRow, 2);
    after("1 ff 20 0 00 00", "a length to repeat");
    sideKey(p, kBackKey);
    after("0 00 00 0 00 00", "one step back");
    check(sound(p) == start, "to where it was");
    openPage(p, kBankTab);
    bankKey(p, kRedoKey);
    openPage(p, kPlayTab);
    after("1 ff 20 0 00 00", "and again");
    playKey(p, kRepeatRow, 0);
    after("1 ff a0 0 00 00", "two lengths");
    playKey(p, kRepeatRow, 2);
    after("1 ff 80 0 00 00", "the same key takes it away");
    playKey(p, kSwapRow, 1);
    after("1 ff 80 0 40 00", "what trades places");
    playKey(p, kMoveRow, 1);
    after("1 ff 80 1 40 00", "backwards");
    playKey(p, kMoveRow, 0);
    after("1 ff 80 0 40 00", "and forwards");
    playKey(p, kWhenRow, 3);
    after("3 ff 80 0 40 00", "one round in four");
    // Three more ways to move, which are the lowest two bits beside what trades places, and loops of an odd length
    playKey(p, kMoveRow, 5);
    after("3 ff 80 0 41 00", "three quarters of the speed");
    playKey(p, kMoveRow, 6);
    after("3 ff 80 0 42 00", "one and a half times");
    playKey(p, kMoveRow, 7);
    after("3 ff 80 0 43 00", "a scratch");
    playKey(p, kSwapRow, 1);
    after("3 ff 80 0 03 00", "and it stays one without what trades places");
    playKey(p, kSwapRow, 1);
    playKey(p, kMoveRow, 2);
    after("3 ff 80 2 40 00", "half the speed takes it away");
    playKey(p, kMoveRow, 0);
    for (const char* const want : {"3 ff 81 0 40 00", "3 ff 82 0 40 00", "3 ff 83 0 40 00", "3 ff 80 0 40 00"})
    {
        playKey(p, kRepeatRow, kOddKey);
        after(want, "a loop of three, five, seven, and none");
    }
    playKey(p, kSwapRow, kBackwardsKey);
    settle();
    check(p.value("Reverse") == 1.0, "all of it backwards");
    playKey(p, kSwapRow, kBackwardsKey);
    settle();
    check(p.value("Reverse") == 0.0, "and forwards again");
    // The two amounts, by a finger to the side. FALL goes both ways.
    for (int which = 0; which < 2; ++which)
    {
        const char* const name = which ? "Fall" : "Mutate";
        const auto before = sound(p);
        dragAmount(p, which, 70);
        settle();
        check(p.value(name) > 0.15, std::string(name) + " by a finger: " + text(p.value(name)));
        dragAmount(p, which, -105);
        settle();
        check(which ? p.value(name) < -0.05 : p.value(name) == 0.0, std::string(name) + " and back: " + text(p.value(name)));
        for (int i = 0; i < 2; ++i)
            sideKey(p, kBackKey);
        settle();
        check(sound(p) == before, std::string(name) + ": two steps back");
    }
    // The steps turn into the clock's speeds: held like a note, and no part of the program.
    {
        const auto before = sound(p);
        sideKey(p, kBendKey);
        for (int pad = 0; pad < 8; ++pad)
        {
            p.screen->touch(p.p, SIXTEEN_TOUCH_DOWN, 51 + pad * 96, 62);
            settle();
            p.screen->touch(p.p, SIXTEEN_TOUCH_UP, 51 + pad * 96, 62);
            settle();
        }
        check(sound(p) == before && code() == "3 ff 80 0 40 00", "speeds change no program: " + code());
        sideKey(p, kBendKey);
    }
    // A step goes from cut to silent, to as recorded, to cut.
    stepKey(p, 2);
    after("3 df 80 0 40 20", "a gap");
    stepKey(p, 2);
    after("3 df 80 0 40 00", "as recorded");
    stepKey(p, 2);
    after("3 ff 80 0 40 00", "cut again");
    // Hold, and what the dice bring: always something that cuts, that lasts in a project, and that one step takes back
    sideKey(p, kHoldKey);
    settle();
    check(p.value("Write Protect") == 1.0, "hold");
    sideKey(p, kHoldKey);
    settle();
    check(p.value("Write Protect") == 0.0, "and on");
    const auto mine = code();
    std::set<std::string> thrown;
    for (int i = 0; i < 40; ++i)
    {
        sideKey(p, kDiceKey);
        settle();
        const int cuts = static_cast<int>(p.value("1 High")), gaps = static_cast<int>(p.value("2 Low"));
        const bool does = p.value("Operator 1") > 0.0 && ((cuts != 0 && (p.value("1 Low") > 0.0 || p.value("2 High") > 0.0 || p.value("Operator 2") > 0.0)) || gaps != 0);
        check(p.value("Core") == 8.0 && does && gaps != 0xff, "the dice cut something: " + code());
        thrown.insert(code());
        sideKey(p, kBackKey);
        after(mine, "one step takes it back");
    }
    check(thrown.size() > 25, "the dice fall in " + std::to_string(thrown.size()) + " ways of 40");
    // On a program of another core the page offers to go to the cuts.
    p.set("Program", 25);
    settle();
    const auto other = sound(p);
    check(p.value("Core") != 8.0, "a program of another core");
    playKey(p, kRepeatRow, 2);
    stepKey(p, 3);
    settle();
    check(sound(p) == other, "its instructions are not touched from here");
    tap(p, 130, 188);
    settle();
    check(p.value("Core") == 8.0 && p.value("Operator 1") == 1.0 && p.value("1 High") > 0.0, "cut steps here: " + code());
    check(! p.gestureFault, "gestures");
    for (const auto& [id, n] : p.open)
        check(n == 0, "a gesture without an end");
    p.screen->on_close(p.p);
}

// SOUND: every box turns its own parameter and nothing else, and the keys below them.
void testSoundPage()
{
    static const std::pair<int, const char*> kBoxes[] = {{kEchoBox, "Echo Time"}, {kFeedbackBox, "Feedback"}, {kToneBox, "Filter"}, {kBitsBox, "Bits"}, {kRateBox, "Rate"}, {kDuckBox, "Duck"},
                                                         {kDriveBox, "Input"}, {kBassBox, "Keep Bass"}, {kSmoothBox, "Smooth"}, {kSpliceBox, "Splice"}, {kLimitBox, "Limiter"}, {kOutputBox, "Output"}};
    Plugin p;
    p.activate();
    p.run(640, music);
    p.screen->on_open(p.p, kW, kH);
    openPage(p, kSignalTab);
    check(p.host.suggested == encodersOf(kSignalTab), "its encoders");
    const auto settle = [&] { p.run(256, music); };
    for (const auto& [box, name] : kBoxes)
    {
        const auto before = sound(p);
        const double was = p.value(name);
        if (box == kLimitBox)
            tap(p, box % 6 * 130 + 65, 90 + box / 6 * 53);
        else
            dragBox(p, box, was > 0.5 ? -90 : 90);
        settle();
        const auto now = sound(p);
        int changed = 0;
        for (size_t i = 0; i < now.size(); ++i)
            changed += now[i] != before[i];
        check(changed == 1 && p.value(name) != was, std::string(name) + " and nothing else: " + text(was) + " to " + text(p.value(name)) + ", " + std::to_string(changed) + " changed");
        check(near(told(p, name), p.value(name)), std::string(name) + ": the host hears of it");
        barKey(p, kUndoKey);
        settle();
        check(sound(p) == before, std::string(name) + ": one step back");
    }
    const auto key = [&](int which, const char* name, double want) {
        wayKey(p, which);
        settle();
        check(p.value(name) == want, std::string(name) + " is " + text(p.value(name)) + " and not " + text(want));
    };
    const double flip = p.value("Flip L/R");
    key(kMemoryKey, "Memory", 0.0);
    key(kMemoryKey, "Memory", 1.0);
    key(kFlipKey, "Flip L/R", 1.0 - flip);
    key(kInvertKey, "Invert", 1.0);
    key(kInvertKey, "Invert", 0.0);
    key(kOnInputKey, "Filter Place", 1.0);
    key(kOnOutKey, "Filter Place", 3.0);
    key(kOnEchoKey, "Filter Place", 2.0);
    key(kToneOffKey, "Filter Place", 0.0);
    check(! p.gestureFault, "gestures");
    p.screen->on_close(p.p);
}

// The song's clock: the same place in the bar plays the same place in the memory.
void testSong()
{
    Plugin p;
    p.activate();
    makeOld(p);
    // Test a half-bar repeat independently of the factory bank.
    p.set("Cycle", 3);
    p.set("Operator 1", 1);
    p.set("1 High", 0x80);
    p.set("Operator 2", 0);
    p.set("Feedback", 0);
    p.set("Mix", 1);
    p.set("Duck", 0);
    // One bar of a click on each quarter, of another height
    const Source clicks = [](int64_t f, float& l, float& r) {
        const int64_t at = f % 22050;
        l = r = at < 200 ? 0.1f * static_cast<float>(1 + f / 22050 % 4) * static_cast<float>(std::sin(at * 0.2)) : 0.0f;
    };
    const Audio a = p.run(88200 * 3, clicks);
    double high[4];
    for (int i = 0; i < 4; ++i)
        high[i] = a.peak(static_cast<size_t>(88200 * 2 + i * 22050), static_cast<size_t>(88200 * 2 + i * 22050 + 2000));
    check(near(high[0], high[2], 0.01) && near(high[1], high[3], 0.01) && high[1] > 1.6 * high[0],
          "the second half of a bar is its first: " + text(high[0]) + " " + text(high[1]) + " " + text(high[2]) + " " + text(high[3]));
    // Another tempo while it plays, a jump and a stop
    for (double tempo : {174.0, 60.0, 20.0, 300.0})
    {
        p.tempo = tempo;
        check(p.run(44100, music).finite(), "another tempo");
        p.now += 12345;
    }
    p.playing = false;
    check(p.run(44100, music).peak() > 0.02, "without a running song too");
}

// The main thread does everything at once while the audio thread plays. For the thread sanitizer.
void testThreads(int rounds)
{
    Plugin p;
    p.activate();
    openPanel(p);
    std::vector<uint8_t> kept;
    {
        Plugin q;
        q.activate();
        q.run(44100, music);
        q.set("Write Protect", 1);
        q.run(640, music);
        kept = q.save();
    }
    std::atomic<bool> stop{false};
    std::thread audio([&] {
        Rng rng{3};
        while (! stop.load(std::memory_order_relaxed))
        {
            std::vector<Timed> e;
            if (rng.below(4) == 0)
                e.push_back(setParam(rng.below(64), p.id("Program"), rng.below(30)));
            if (rng.below(8) == 0)
                e.push_back(setParam(rng.below(64), p.id("Notes"), rng.below(5)));
            if (rng.below(8) == 0)
                e.push_back(setParam(rng.below(64), p.id("Write Protect"), rng.below(2)));
            if (rng.below(8) == 0)
                e.push_back(note(rng.below(64), CLAP_EVENT_NOTE_ON, 50 + rng.below(40)));
            p.run(64, music, e);
            p.out.clear();
        }
    });
    Rng rng{17};
    Picture pic;
    auto s = pic.surface();
    sixteen_screen_rect_t dirty[SIXTEEN_SCREEN_MAX_DIRTY];
    for (int i = 0; i < rounds; ++i)
    {
        switch (rng.below(5))
        {
        case 0: tap(p, rng.below(kW), rng.below(kH)); break;
        case 1: p.screen->render(p.p, &s, rng.below(4) == 0, dirty, SIXTEEN_SCREEN_MAX_DIRTY); break;
        case 2: check(p.load(kept), "loads beside the audio"); break;
        case 3: check(! p.save().empty(), "saves beside the audio"); break;
        default: p.preset("howl"); break;
        }
    }
    stop = true;
    audio.join();
    check(p.load(kept), "loads after it");
    p.run(640, {});
    check(p.save() == kept, "and is what it was");
}

// The program changes between two looks of the panel at it: no value may end in the wrong one, and UNDO has to find what it
// was promised.
void testBetween(int rounds)
{
    Plugin p;
    p.activate();
    makeOld(p);
    const auto initial = opened(p, p.save());
    const double mix[2] = {0.25, 0.75}; // which none of the keys below changes
    for (int k = 0; k < 2; ++k)
    {
        p.set("Program", k);
        p.set("Mix", mix[k]);
    }
    p.run(64, {});
    openPanel(p);
    openPage(p, kBankTab);
    std::atomic<bool> stop{false};
    std::atomic<int> blocks{0};
    const auto audio = [&](bool changes) {
        const clap_id program = p.id("Program");
        while (! stop.load(std::memory_order_relaxed))
        {
            if (changes)
                p.run(8, {}, {setParam(0, program, blocks % 2)});
            else
                p.run(1, {});
            p.out.clear();
            ++blocks;
            // A host rests between blocks. Without that, a slow build of the other thread never gets to read all values of one
            // moment, and after two seconds takes them as they are.
            if (blocks % 4 == 0)
                std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    };
    std::thread first(audio, true);
    Rng rng{5};
    static const int kKeys[] = {kRandomKey, kBitsKey, kUndoKeyOfBank, kUndoKeyOfBank, kRedoKey};
    int levels = 0, names = 0;
    std::string example;
    const auto look = [&] {
        const Saved s = opened(p, p.save());
        static const char* const kOps[2][5] = {{"nop", "and", "mul", "osc", "rnd"}, {"nop", "or", "xor", "msk", "sub"}};
        for (size_t k = 0; k < 2; ++k)
        {
            const auto& v = s.programs[k];
            char code[24];
            const auto whole = [&](size_t i) { return static_cast<unsigned>(v[i]); };
            std::snprintf(code, sizeof code, "%s:%04x %s:%04x", kOps[0][whole(1)], whole(2) << 8 | whole(3), kOps[1][whole(4)], whole(5) << 8 | whole(6));
            levels += v[19] != mix[k];
            if (s.names[k] != code && s.names[k] != initial.names[k] && names++ == 0)
                example = "program " + std::to_string(k) + " is called " + s.names[k] + ", and is " + code;
        }
    };
    for (int i = 0; i < rounds; ++i)
    {
        bankKey(p, kKeys[rng.below(5)]);
        if (i % 16 == 0) // seldom, since the keys are what has to meet the program changes
            look();
    }
    // With something to undo in one of the two only: a second look would find nothing, and read before the start of the list.
    const auto fresh = p.save();
    for (int i = 0; i < rounds / 6; ++i)
    {
        p.load(fresh); // which empties the lists
        bankKey(p, kBitsKey);
        for (int k = 0; k < 6; ++k)
            bankKey(p, k % 2 ? kRedoKey : kUndoKeyOfBank);
    }
    look();
    stop = true;
    first.join();
    p.run(64, {});
    look();
    check(levels == 0, std::to_string(levels) + " times a program has the level of the other");
    check(names == 0, std::to_string(names) + " times a name is that of another: " + example);

    // And what is edited straight after a load stays, whenever the sound takes the two.
    p.set("Write Protect", 0);
    p.run(64, {});
    const auto state = p.save();
    openPage(p, kCodeTab);
    stop = false;
    std::thread second(audio, false);
    int lost = 0;
    for (int i = 0; i < rounds; ++i)
    {
        p.load(state);
        for (int wait = 0; wait < i % 60; ++wait)
            std::atomic_signal_fence(std::memory_order_seq_cst);
        barKey(p, kProtectKey);
        for (const int now = blocks; blocks < now + 2;)
            std::this_thread::yield();
        lost += p.value("Write Protect") != 1.0;
    }
    stop = true;
    second.join();
    check(lost == 0, std::to_string(lost) + " of " + std::to_string(rounds) + " edits after a load are lost");
    p.screen->on_close(p.p);
}

// The programs side by side, for setting their levels.
void levels(const std::vector<PresetName>& list)
{
    std::printf("%-20s %7s %7s %7s\n", "", "rms dB", "peak", "dry dB");
    const auto rms = [](const Audio& a, size_t from) {
        double e = 0.0;
        for (size_t i = from; i < a.l.size(); ++i)
            e += (static_cast<double>(a.l[i]) * a.l[i] + static_cast<double>(a.r[i]) * a.r[i]) * 0.5;
        return 10.0 * std::log10(e / static_cast<double>(a.l.size() - from) + 1e-12);
    };
    for (const PresetName& preset : list)
    {
        Plugin p;
        p.preset(preset.key.c_str());
        p.activate();
        const Audio a = p.run(44100 * 8, music);
        Plugin d;
        d.activate();
        d.set("Mix", 0.0);
        const Audio b = d.run(44100 * 8, music);
        std::printf("%-20s %7.1f %7.2f %7.1f\n", preset.name.c_str(), rms(a, 88200), a.peak(88200), rms(b, 88200));
    }
}

void shots(const std::string& folder)
{
    Plugin p;
    p.activate();
    p.screen->on_open(p.p, kW, kH); // on PLAY
    auto shot = [&](const std::string& name) {
        Picture pic;
        const auto s = pic.surface();
        sixteen_screen_rect_t dirty[16];
        p.screen->render(p.p, &s, true, dirty, 16);
        writePng(folder + "/" + name + ".png", pic);
    };
    for (const char* key : {"quarter-echo", "dotted-echo", "jet-stream", "drum-roll", "back-eighths", "half-speed", "step-edit", "bit-rot", "fold-line"})
    {
        p.preset(key);
        p.run(166150, music);
        shot(std::string("play-") + key);
    }
    p.preset("traded-quarters");
    p.run(166150, music);
    stepKey(p, 5);
    stepKey(p, 7);
    stepKey(p, 7);
    p.run(6400, music);
    shot("play-gap");
    sideKey(p, kBendKey);
    p.screen->touch(p.p, SIXTEEN_TOUCH_DOWN, 51 + 4 * 96, 62);
    p.run(6400, music);
    shot("play-bend");
    p.screen->touch(p.p, SIXTEEN_TOUCH_UP, 51 + 4 * 96, 62);
    sideKey(p, kBendKey);
    p.set("Sync", 0);
    p.run(6400, music);
    shot("play-free");
    openPage(p, kCodeTab);
    for (const char* key : {"quarter-echo", "crossed-echo", "turnaround", "fold-line", "step-edit", "tap-room", "bell-jar", "under-twin", "talking-loop", "small-print"})
    {
        p.preset(key);
        p.run(66150, music);
        shot(std::string("code-") + key);
    }
    p.preset("quarter-echo");
    p.set("Core", 2);
    p.set("Operator 1", 1), p.set("1 High", 0x05), p.set("1 Low", 0x02);
    p.set("Operator 2", 2), p.set("2 High", 0x03), p.set("2 Low", 0x6a);
    p.run(66150, music);
    shot("code-seq");
    barKey(p, kCoreKey);
    shot("cores");
    p.preset("six-kilohertz");
    p.run(44100, music);
    openPage(p, kClockTab);
    shot("clock-free");
    p.preset("crossed-echo");
    p.run(44100, music);
    shot("clock-song");
    openPage(p, kSignalTab);
    p.run(6400, music);
    shot("signal-echo");
    p.preset("red-line");
    p.set("Reverse", 1);
    p.set("Write Protect", 1);
    p.run(22050, music);
    shot("signal-loud");
    openPage(p, kBankTab);
    p.run(6400, music);
    shot("bank");
    bankKey(p, kFilesKey);
    shot("files");
    openPage(p, kTtyTab);
    p.preset("quarter-echo");
    typeLine(p, "core bit");
    typeLine(p, "and 001f xor 0600");
    for (const char c : std::string("= t*(t>>9&a|t>>11&b"))
        letter(p, c);
    shot("tty");
    typeLine(p, ")");
    typeLine(p, "man seq");
    shot("tty-man");
    tap(p, 300, 60);
    typeLine(p, "show");
    shot("tty-show");
    p.screen->on_close(p.p);
}
} // namespace

// What each of the thirty programs of a track from 0.1.0 sounds like: two bars of a beat, then one that is protected. The
// mean level of each side in every sixteenth, which the last bits of another processor's arithmetic do not change.
constexpr int kOldBars = 3, kOldParts = kOldBars * 16;
std::vector<float> oldSound()
{
    const Demo beat;
    const Source input = std::cref(beat);
    const int bar = Demo::frames / 4;
    std::vector<float> levels;
    for (int program = 0; program < 30; ++program)
    {
        Plugin p;
        p.activate();
        makeOld(p);
        p.tempo = Demo::bpm;
        p.set("Program", program);
        const Audio open = p.run(2 * bar, input);
        p.set("Write Protect", 1);
        const Audio held = p.run(bar, input);
        for (int part = 0; part < kOldParts; ++part)
        {
            const Audio& a = part < 32 ? open : held;
            const int from = part % 32 * (bar / 16);
            for (const auto& side : {std::cref(a.l), std::cref(a.r)})
            {
                double sum = 0.0;
                for (int i = 0; i < bar / 16; ++i)
                    sum += std::fabs(side.get()[static_cast<size_t>(from + i)]);
                levels.push_back(static_cast<float>(sum / (bar / 16)));
            }
        }
    }
    return levels;
}
// tests/data/0.1.0.sound was written by the released 0.1.0 itself (--old-sound).
void testOldSound()
{
    const std::vector<float> now = oldSound();
    std::vector<float> then(now.size() + 1);
    FILE* f = std::fopen(REENCODE_TEST_DATA "/0.1.0.sound", "rb");
    check(f != nullptr, "what version 0.1.0 sounded like is there");
    if (! f)
        return;
    then.resize(std::fread(then.data(), sizeof(float), then.size(), f));
    std::fclose(f);
    check(then.size() == now.size(), "it has " + text(static_cast<double>(then.size())) + " levels");
    for (size_t i = 0; i < std::min(now.size(), then.size()); ++i)
        check(near(now[i], then[i], 1e-4 + 0.004 * static_cast<double>(then[i])),
              "program " + std::to_string(i / (2 * kOldParts)) + " of a track from 0.1.0 sounds as it did, sixteenth " + std::to_string(i / 2 % kOldParts) + ": " +
                  text(static_cast<double>(now[i])) + " for " + text(static_cast<double>(then[i])));
}

// The thirty programs as version 0.2.0 has them. The owner of the plug-in chose them by ear, so they stay as they are:
// tests/data/0.2.0.state has all of their values, and tests/data/0.2.0.sound what they make of eight bars of the beat, the
// longest phrase of any of them. In every sixteenth that is the mean level of each side, and then that of its steps from
// frame to frame, which tells a dull sound from a bright one. Version 0.2.0 wrote both (--keep).
constexpr int kKeptBars = 8, kKeptParts = kKeptBars * 16;
std::vector<float> programSound(const std::vector<PresetName>& list)
{
    const Demo beat;
    const int part = Demo::frames / 64;
    std::vector<float> levels;
    for (const PresetName& preset : list)
    {
        Plugin p;
        p.preset(preset.key.c_str());
        p.activate();
        p.tempo = Demo::bpm;
        const Audio a = p.run(kKeptBars * (Demo::frames / 4), std::cref(beat));
        for (int k = 0; k < kKeptParts; ++k)
            for (const std::vector<float>* side : {&a.l, &a.r})
            {
                double level = 0.0, steps = 0.0;
                for (int i = k * part; i < (k + 1) * part; ++i)
                {
                    const double x = (*side)[static_cast<size_t>(i)];
                    level += std::fabs(x);
                    steps += i ? std::fabs(x - (*side)[static_cast<size_t>(i - 1)]) : 0.0;
                }
                levels.push_back(static_cast<float>(level / part));
                levels.push_back(static_cast<float>(steps / part));
            }
    }
    return levels;
}
std::vector<uint8_t> keptFile(const char* name)
{
    std::vector<uint8_t> bytes;
    if (FILE* f = std::fopen((std::string(REENCODE_TEST_DATA "/") + name).c_str(), "rb"))
    {
        uint8_t some[4096];
        for (size_t n; (n = std::fread(some, 1, sizeof some, f)) > 0;)
            bytes.insert(bytes.end(), some, some + n);
        std::fclose(f);
    }
    return bytes;
}
void testKeptPrograms(const std::vector<PresetName>& list)
{
    const std::vector<uint8_t> state = keptFile("0.2.0.state"), sounds = keptFile("0.2.0.sound");
    Plugin kept;
    kept.activate();
    check(kept.load(state), "a track of version 0.2.0 loads");
    for (size_t i = 0; i < list.size(); ++i)
    {
        Plugin fresh;
        fresh.activate();
        fresh.preset(list[i].key.c_str());
        kept.set("Program", static_cast<double>(i));
        kept.run(64, music);
        fresh.run(64, music);
        const std::vector<double> then = sound(kept), now = sound(fresh);
        for (size_t k = 0; k < then.size(); ++k)
            check(then[k] == now[k], list[i].name + " has " + kInPrograms[k] + " at " + text(now[k]) + ", and had " + text(then[k]));
    }
    const std::vector<float> now = programSound(list);
    check(sounds.size() == now.size() * sizeof(float), "it has " + text(static_cast<double>(sounds.size())) + " bytes of levels");
    std::vector<float> then(sounds.size() / sizeof(float));
    std::memcpy(then.data(), sounds.data(), then.size() * sizeof(float));
    for (size_t i = 0; i < std::min(now.size(), then.size()); ++i)
        check(near(now[i], then[i], 1e-4 + 0.004 * static_cast<double>(then[i])),
              list[i / (4 * kKeptParts)].name + " sounds as in 0.2.0, sixteenth " + std::to_string(i / 4 % kKeptParts) + (i % 2 ? ", how bright: " : ", how loud: ") +
                  text(static_cast<double>(now[i])) + " for " + text(static_cast<double>(then[i])));
}
int main(int argc, char** argv)
{
    if (argc < 2)
        return 2;
    std::setvbuf(stdout, nullptr, _IOLBF, 0); // so that a test that hangs or crashes still tells how far it came
    std::string path = argv[1];
#ifdef __APPLE__
    if (path.size() > 5 && path.find("/Contents/") == std::string::npos)
        if (std::string bundled = path + "/Contents/MacOS/re-encode"; FILE* f = std::fopen(bundled.c_str(), "rb"))
        {
            std::fclose(f);
            path = bundled;
        }
#endif
    void* lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    const auto* entry = lib ? static_cast<const clap_plugin_entry_t*>(dlsym(lib, "clap_entry")) : nullptr;
    if (! entry || ! entry->init(argv[1]))
    {
        std::printf("cannot load %s: %s\n", path.c_str(), lib ? "no clap_entry" : dlerror());
        return 1;
    }
    gEntry = entry;
    gPath = argv[1];
    gFactory = static_cast<const clap_plugin_factory_t*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
    gPresets = static_cast<const clap_preset_discovery_factory_t*>(entry->get_factory(CLAP_PRESET_DISCOVERY_FACTORY_ID));
    gId = gFactory->get_plugin_descriptor(gFactory, 0)->id;
    if (argc > 3 && ! std::strcmp(argv[2], "--shots"))
    {
        shots(argv[3]);
        return 0;
    }
    std::signal(SIGALRM, hangs);
    const char* const seconds = std::getenv("REENCODE_TEST_SECONDS");
    const unsigned longest = seconds ? static_cast<unsigned>(std::atoi(seconds)) : kLongest;
    const std::vector<PresetName> list = presetList();
    if (argc > 2 && ! std::strcmp(argv[2], "--levels"))
    {
        levels(list);
        return 0;
    }
    if (argc > 3 && ! std::strcmp(argv[2], "--render"))
    {
        const Demo beat;
        const Source input = std::cref(beat);
        writeWav(std::string(argv[3]) + "/Dry.wav", beat.loop);
        int i = 0;
        for (const PresetName& preset : list)
        {
            Plugin p;
            p.preset(preset.key.c_str());
            p.activate();
            p.tempo = Demo::bpm;
            p.run(Demo::frames, input); // fill the delay and give the conditional steps a complete phrase
            char name[8];
            std::snprintf(name, sizeof name, "%c%d ", 'A' + i / 10, i % 10);
            const Audio take = p.run(Demo::frames, input);
            if (! take.finite() || take.peak() >= 1.0 || take.peak() < 0.01)
            {
                std::fprintf(stderr, "%s: bad demo level %.3f\n", preset.name.c_str(), take.peak());
                return 1;
            }
            writeWav(std::string(argv[3]) + "/" + name + preset.name + ".wav", take);
            ++i;
        }
        return 0;
    }
    if (argc > 3 && ! std::strcmp(argv[2], "--old-sound"))
    {
        const std::vector<float> levels = oldSound();
        FILE* f = std::fopen(argv[3], "wb");
        const bool written = f && std::fwrite(levels.data(), sizeof(float), levels.size(), f) == levels.size();
        return f && std::fclose(f) == 0 && written && ! gFailed ? 0 : 1;
    }
    if (argc > 3 && ! std::strcmp(argv[2], "--keep"))
    {
        Plugin p;
        p.activate();
        const std::vector<uint8_t> state = p.save();
        const std::vector<float> levels = programSound(list);
        const auto put = [&](const char* kind, const void* from, size_t bytes) {
            FILE* f = std::fopen((std::string(argv[3]) + "/" REENCODE_VERSION + kind).c_str(), "wb");
            const bool written = f && std::fwrite(from, 1, bytes, f) == bytes;
            return f && std::fclose(f) == 0 && written;
        };
        return put(".state", state.data(), state.size()) && put(".sound", levels.data(), levels.size() * sizeof(float)) && ! gFailed ? 0 : 1;
    }
    if (argc > 3 && ! std::strcmp(argv[2], "--anything"))
    {
        testAnything(std::atoi(argv[3]), argc > 4 ? static_cast<uint32_t>(std::atoi(argv[4])) : 41); // several at once, each with a seed of its own
        std::printf("anything: %d checks, %d failed\n", gChecks.load(), gFailed.load());
        return gFailed ? 1 : 0;
    }
    if (argc > 3 && ! std::strcmp(argv[2], "--threads"))
    {
        testThreads(std::atoi(argv[3]));
        testMoments(std::atoi(argv[3]));
        testBetween(std::atoi(argv[3]));
        std::printf("threads: %d checks, %d failed\n", gChecks.load(), gFailed.load());
        return gFailed ? 1 : 0;
    }
    if (argc > 4 && ! std::strcmp(argv[2], "--part"))
        choosePart(argv[3], argv[4]);
    const std::pair<const char*, std::function<void()>> all[] = {{"description", testDescription},
                                                                 {"programs", [&] { testProgramsAndSplits(list); }},
                                                                 {"program changes", [&] { testProgramChanges(list); }},
                                                                 {"state", testState},
                                                                 {"handover", testHandover},
                                                                 {"crossings", testCrossings},
                                                                 {"anything", [] { testAnything(150); }},
                                                                 {"moments", [] { testMoments(6000); }},
                                                                 {"notes", testNotes},
                                                                 {"sleep", testSleep},
                                                                 {"panel", testPanel},
                                                                 {"duck", testDuck},
                                                                 {"strip", testStrip},
                                                                 {"words", testWords},
                                                                 {"cores", testCores},
                                                                 {"console", testConsole},
                                                                 {"formulas", testFormulas},
                                                                 {"bounce", testBounce},
                                                                 {"banks", testBanks},
                                                                 {"steps", testSteps},
                                                                 {"midi programs", testMidiPrograms},
                                                                 {"host calls", testHostCalls},
                                                                 {"odd hosts", testOddHosts},
                                                                 {"old sound", testOldSound},
                                                                 {"kept programs", [&] { testKeptPrograms(list); }},
                                                                 {"cuts", testCuts},
                                                                 {"echoes", testEchoes},
                                                                 {"clear", testClear},
                                                                 {"play", testPlay},
                                                                 {"sound page", testSoundPage},
                                                                 {"grooves", testGrooves},
                                                                 {"song", testSong},
                                                                 {"threads", [] { testThreads(300); }},
                                                                 {"between", [] { testBetween(3000); }}};
    for (const auto& t : all)
    {
        if (argc > 3 && ! std::strcmp(argv[2], "--only"))
        {
            if (std::strcmp(t.first, argv[3]) != 0)
                continue;
        }
        else if (std::strcmp(t.first, "programs") != 0 && ! mine())
            continue;
        const int before = gFailed;
        const auto from = std::chrono::steady_clock::now();
        gRunning = t.first;
        alarm(longest);
        t.second();
        alarm(0);
        std::printf("%-16s %s  %.1f s\n", t.first, gFailed == before ? "passed" : "FAILED",
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count());
        std::fflush(stdout);
    }
    std::printf("%d checks, %d failed\n", gChecks.load(), gFailed.load());
    return gFailed ? 1 : 0;
}
