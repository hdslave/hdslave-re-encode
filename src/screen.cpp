// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
#include "screen.h"

#include "banks.h"
#include "font.h"
#include "reencode.h"
#include "words.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace reencode
{

namespace
{
// Light letters on a dark ground, and one colour for what is set. Amber is what holds on to something, red what is too loud
// or recording.
constexpr uint32_t kGround = 0xff0b0e0d, kLine = 0xff27302c, kEdge = 0xff57645e;
constexpr uint32_t kText = 0xffdfe6e0, kSoft = 0xff9fada5, kFaint = 0xff7e9187;
constexpr uint32_t kKey = 0xff17211c, kActive = 0xff1c402e, kWave = 0xff48946e;
constexpr uint32_t kSet = 0xff62f2a4, kHold = 0xffffb42e, kHot = 0xffff5d4f;

// The rows of the page
constexpr float kRates[] = {0.0f, 0.25f, 0.5f, 2.0f / 3, 0.75f, 4.0f / 3, 1.5f, 2.0f};
const char* const kRateNames[] = {"stop", "1/4", "1/2", "2/3", "3/4", "4/3", "3/2", "2x"};
int ratePad(int x) { return std::clamp((x - 6) / 96, 0, 7); }

constexpr int kStripTop = 26, kMiddleTop = 64, kBarTop = 204, kTabTop = 243, kFoot = 285;
constexpr int kRow = 70;                      // of an instruction
constexpr int kBitsFrom = 192, kBitWide = 34; // sixteen, with a gap after every fourth
constexpr int kKeysTop = 98, kKeysHigh = 36;  // of the console
constexpr int kKeysWide = 14;
constexpr int kLineHigh = 24;

const char* const kTabNames[] = {"play", "sound", "clock", "bank", "code", "tty"};
constexpr int kPlaces5 = 5; // of tabs. The last one has two halves while it is open
const char* const kActionNames[] = {"copy", "paste", "rnd", "bits", "clr", "undo", "redo"};
constexpr ReEncode::Action kActionOf[] = {ReEncode::kCopy,  ReEncode::kPaste, ReEncode::kRandom, ReEncode::kRandomBits,
                                          ReEncode::kClear, ReEncode::kUndo,  ReEncode::kRedo};
const char* const kCoreIs[kCores] = {"addresses", "lost bits", "step words", "32 echoes", "modulation", "two grains", "a mouth", "a formula", "cut & echo"};

const char* const kKeyRows[4] = {"1234567890-=()", "qwertyuiop+*/%", "asdfghjkl&|^~:", "zxcvbnm.<>\1\2\3\4"};
const char* const kKeyWords[] = {"", "sp", "del", "up", "ret"}; // \1 to \4

float F(double v) { return static_cast<float>(v); }
int choice(double v) { return static_cast<int>(v + 0.5); }

void lowered(char* to, size_t size, const char* from)
{
    std::snprintf(to, size, "%s", from);
    for (; *to; ++to)
        if (*to >= 'A' && *to <= 'Z')
            *to = static_cast<char>(*to + 32);
}
// In the middle of an area, as capitals stand.
void middle(Canvas& c, const Rect& r, const char* s, int dot, uint32_t ink)
{
    c.text(r.x + (r.w - Canvas::textWidth(s, dot)) / 2, r.y + (r.h - kCapital * dot) / 2, s, dot, ink);
}
void frame(Canvas& c, const Rect& r, uint32_t ink)
{
    c.fill({r.x, r.y, r.w, 2}, ink);
    c.fill({r.x, r.y + r.h - 2, r.w, 2}, ink);
    c.fill({r.x, r.y, 2, r.h}, ink);
    c.fill({r.x + r.w - 2, r.y, 2, r.h}, ink);
}
// Filled touch targets stay distinct from labels in the reduced rack view.
void key(Canvas& c, const Rect& r, const char* s, bool on, uint32_t block, uint32_t ink = kText)
{
    c.fill(r, on ? block : kKey);
    middle(c, r, s, 2, on ? kGround : ink);
}

int bitAt(int bit) { return kBitsFrom + bit * kBitWide + bit / 4 * 12; }

// SOUND: twelve boxes, each with a name, a value and a bar, and a row of keys below them
constexpr int kBoxesWide = 6, kBoxes = 12;
constexpr uint32_t kBoxOf[kBoxes] = {pEcho, pFeedback, pFilter, pBits, pRate, pDuck, pInput, pBass, pSmooth, pSplice, pLimiter, pOutput};
const char* const kBoxNames[kBoxes] = {"echo", "feedback", "tone", "bits", "rate", "duck", "drive", "bass", "smooth", "splice", "limit", "output"};
enum { kDriveBox = 6, kLimitBox = 10, kOutputBox = 11 };
Rect boxOf(int i) { return {i % kBoxesWide * 130 + 2, kMiddleTop + 1 + i / kBoxesWide * 53, 126, 50}; }
constexpr int kWays = 7; // which memory, two for the echoes, and where the tone, the bits and the rate are
Rect wayKey(int i) { return {i * 780 / kWays + 2, kMiddleTop + 107, 780 / kWays - 4, 31}; }
const char* const kWayNames[kWays] = {"clear", "flip", "invert", "bypass", "on in", "on echo", "on out"};
constexpr int kMeter = 108;
Rect meterOf(int box) { return {boxOf(box).x + 9, boxOf(box).y + 42, kMeter, 4}; }
// What only the cuts have
bool ofCut(uint32_t p) { return p == pEcho || p == pSplice; }
bool ofPlace(uint32_t p) { return p == pFilter || p == pBits || p == pRate; }
Rect optionOf(int row, int i, int n) { return {96 + i * 680 / n, kMiddleTop + 4 + row * 46, 680 / n - 4, 40}; }
Rect cellOf(int i) { return {72 + i % 5 * 142, kMiddleTop + 1 + i / 5 * 69, 138, 68}; }
Rect bankKey(int i) { return {4, kMiddleTop + 1 + i * 46, 58, 45}; }
// PLAY: four rows of keys, and a column beside them
constexpr int kPlayTop = 98, kPlayRow = 36;
enum PlayRow { kRepeatRow, kSwapRow, kMoveRow, kWhenRow };
constexpr int kParts = 6; // halves of the cycle to its sixty-fourths. The key behind them: a loop of 3, 5 or 7, and backwards
constexpr int kWhenWide = 300;
Rect playKey(int row, int i, int n) { return {94 + i * 552 / n, kPlayTop + 2 + row * kPlayRow, 552 / n - 4, kPlayRow - 3}; }
Rect whenKey(int i) { return {94 + i * kWhenWide / kOperatorsOne, kPlayTop + 2 + kWhenRow * kPlayRow, kWhenWide / kOperatorsOne - 4, kPlayRow - 3}; }
Rect amount(int i) { return {94 + kWhenWide + i * 126, kPlayTop + 2 + kWhenRow * kPlayRow, 122, kPlayRow - 3}; } // MUTATE and FALL
Rect sideKey(int row) { return {656, kPlayTop + 2 + row * kPlayRow, 122, kPlayRow - 3}; }
Rect otherKey(int i) { return {8 + i * 260, kPlayTop + 2 + 2 * kPlayRow, 250, kPlayRow - 3}; }
const char* const kRowNames[] = {"repeat", "swap", "move", "when"};
const char* const kMoveNames[kMotions] = {"fwd", "back", "half", "dbl", "stop", "3/4", "3/2", "scr"};
const char* const kOddNames[] = {"odd", "x3", "x5", "x7"};
const char* const kWhenNames[] = {"off", "all", "1:2", "1:4", "rnd"};
enum { kHoldKey, kBendKey, kDiceKey, kUndoKey };
const char* const kSideNames[] = {"hold", "bend", "dice", "undo"};
Rect coreOf(int i) { return {i % 5 * 156 + 1, kMiddleTop + 1 + i / 5 * 69, 154, 68}; }
Rect fileOf(int i) { return {i % 2 * 390 + 2, kMiddleTop + 1 + i / 2 * 35, 386, 34}; }
constexpr int kFilesShown = 6;
Rect fileKey(int i) { return {i * 260 + 2, kMiddleTop + 106, 256, 34}; } // back, before, next
} // namespace

// ---- Where everything is ----------------------------------------------------------------------------------------

Rect ReEncodeScreen::at(int x, int y, int w, int h) const
{
    if (width_ == 780 && height_ == 285)
        return {x, y, w, h};
    const int x0 = x * width_ / 780, y0 = y * height_ / 285;
    return {x0, y0, (x + w) * width_ / 780 - x0, (y + h) * height_ / 285 - y0};
}

Rect ReEncodeScreen::area(int panel) const
{
    const bool tty = tab_ == kTty;
    switch (panel)
    {
    case kStatus: return at(0, 0, 780, kStripTop);
    case kStrip: return tty ? Rect{} : at(0, kStripTop, 780, (tab_ == kPlay ? kPlayTop : kMiddleTop) - kStripTop);
    case kMiddle: return tab_ == kPlay ? at(0, kPlayTop, 780, kTabTop - kPlayTop) : ! tty ? at(0, kMiddleTop, 780, kBarTop - kMiddleTop) : keys_ ? at(0, kKeysTop, 780, kTabTop - kKeysTop) : Rect{};
    case kBar: return tty || tab_ == kPlay ? Rect{} : at(0, kBarTop, 780, kTabTop - kBarTop);
    case kTabBar: return at(0, kTabTop, 780, kFoot - kTabTop);
    default: break;
    }
    const int which = panel - kLive1;
    if (over_ != kNothing)
        return {};
    switch (tab_)
    {
    case kCode: return which < 2 ? at(bitAt(0), kMiddleTop + which * kRow + 42, bitAt(15) + kBitWide - bitAt(0), 4) : Rect{};
    case kSignal:
    {
        const Rect r = meterOf(which == 0 ? kDriveBox : which == 1 ? kOutputBox : kLimitBox);
        return at(r.x, r.y, r.w, r.h);
    }
    case kTty: return which == 0 ? at(0, kStripTop, 780, (keys_ ? kKeysTop : kTabTop) - kStripTop) : Rect{};
    default: return {};
    }
}

void ReEncodeScreen::open(int width, int height)
{
    width_ = std::max(1, width);
    height_ = std::max(1, height);
    valid_ = false;
    endDrag(); // a new canvas: everything is somewhere else now
    plugin_.screenOpen(true);
    plugin_.suggestPage(static_cast<uint32_t>(page()));
}

void ReEncodeScreen::close()
{
    endDrag();
    plugin_.screenOpen(false);
}

void ReEncodeScreen::turnTo(int tab, int over)
{
    tab_ = tab;
    if (tab < kPages)
        page_ = tab;
    over_ = over;
    valid_ = false;
    plugin_.screenChanged();
}

void ReEncodeScreen::bounced() { console_.say(Console::kAnswer, "bounced: the recording plays now, protected"); }

// ---- What there is to see ---------------------------------------------------------------------------------------

ReEncodeScreen::Look ReEncodeScreen::look()
{
    plugin_.collect();
    Look l;
    std::memset(static_cast<void*>(&l), 0, sizeof l);
    plugin_.shown(l.v);
    const int program = choice(l.v[pProgram]);
    if (program != bankOf_)
    {
        bankOf_ = program;
        bank_ = program / 10;
    }
    l.tab = static_cast<uint8_t>(tab_);
    l.over = static_cast<uint8_t>(over_);
    l.bank = static_cast<uint8_t>(bank_);
    l.file = static_cast<uint8_t>(file_);
    l.keys = keys_;
    l.bend = static_cast<int16_t>(held_);
    Engine::View& e = plugin_.view();
    auto column = [&](uint32_t place) { return static_cast<int16_t>(6 + ((place & 0xffff) * 768u >> 16)); };
    if (tab_ != kTty)
    {
        l.write = column(e.write.load(std::memory_order_relaxed));
        l.left = column(e.readLeft.load(std::memory_order_relaxed) >> 4);
        l.right = column(e.readRight.load(std::memory_order_relaxed) >> 4);
        for (int i = 0; i < kStripBins; ++i)
            l.bins[i] = static_cast<uint8_t>(13.0f * std::sqrt(F(e.bins[i].load(std::memory_order_relaxed)) / 255.0f) + 0.5f);
    }
    if (tab_ == kPlay)
        l.cycle = e.cycle.load(std::memory_order_relaxed) & (choice(l.v[pOp1]) > 1 ? ~0u : l.v[pMutate] > 0.0 ? 3u : 0u);
    l.bends = bends_;
    if (tab_ == kCode)
        for (int i = 0; i < 2; ++i)
            l.lamps[i] = e.lamps[i].load(std::memory_order_relaxed);
    // The meters: peaks since the last picture, which fall by a tenth each time.
    in_ = std::max(e.input.exchange(0.0f, std::memory_order_relaxed), in_ * 0.88f);
    out_ = std::max(e.output.exchange(0.0f, std::memory_order_relaxed), out_ * 0.88f);
    clipIn_ = in_ > 1.0f ? 12 : std::max(0, clipIn_ - 1);
    clipOut_ = out_ > 1.0f ? 12 : std::max(0, clipOut_ - 1);
    if (tab_ == kSignal)
    {
        auto pixels = [](float peak) { // 48 dB, in blocks of six
            const float part = peak <= 0.004f ? 0.0f : std::min(1.0f, 1.0f + 20.0f * std::log10(peak) / 48.0f);
            return static_cast<int16_t>(static_cast<int>(part * (kMeter / 6) + 0.5f) * 6);
        };
        l.in = pixels(in_);
        l.out = pixels(out_);
        l.clipIn = clipIn_ > 0;
        l.clipOut = clipOut_ > 0;
        l.gain = static_cast<int16_t>(static_cast<int>((1.0f - std::min(1.0f, e.gain.load(std::memory_order_relaxed))) * (kMeter / 6) + 0.5f) * 6);
    }
    falling_ = l.in > 0 || l.out > 0 || l.clipIn || l.clipOut;
    l.hertz = e.clock.load(std::memory_order_relaxed);
    if (l.hertz <= 0.0f && choice(l.v[pSync]) == kSyncOff)
        l.hertz = static_cast<float>(clockHertz(l.v[pFreq]));
    const uint32_t left = e.bounced.load(std::memory_order_relaxed);
    l.bounce = static_cast<int16_t>(! plugin_.bouncing() ? -1 : left == 0 ? 0 : (kFrames - static_cast<int>(left)) * 100 / kFrames);
    for (int i = 0; i < static_cast<int>(std::size(kActionOf)); ++i)
        l.actions = static_cast<uint16_t>(l.actions | plugin_.can(kActionOf[i], program) << i);
    l.names = notes_;
    for (int i = 0; i < kPrograms; ++i)
        if (i == program || (tab_ == kBank && i / 10 == bank_))
            for (const char* s = plugin_.nameOf(i); *s; ++s)
                l.names = l.names * 31 + static_cast<uint8_t>(*s);
    if (tab_ == kTty)
        l.console = console_.revision();
    return l;
}

bool ReEncodeScreen::differs(int panel, const Look& a, const Look& b) const
{
    auto changed = [&](std::initializer_list<uint32_t> list) {
        return std::any_of(list.begin(), list.end(), [&](uint32_t p) { return a.v[p] != b.v[p]; });
    };
    const bool clock = a.hertz != b.hertz || changed({pSync, pCycle});
    const bool bends = a.bends != b.bends;
    const bool code = changed({pCore, pOp1, pHigh1, pLow1, pOp2, pHigh2, pLow2, pReverse, pText, pText + 1, pText + 2, pText + 3, pText + 4, pText + 5, pText + 6, pText + 7});
    switch (panel)
    {
    case kStatus: return clock || a.names != b.names || changed({pProgram, pMix, pCore, pMemory});
    case kStrip:
        return bends || a.bend != b.bend || a.write != b.write || a.left != b.left || a.right != b.right || std::memcmp(a.bins, b.bins, sizeof a.bins) != 0 || changed({pProtect}) ||
               (tab_ == kPlay && (a.cycle != b.cycle || changed({pCore, pOp1, pHigh1, pLow1, pOp2, pHigh2, pLow2, pReverse, pFall, pMutate})));
    case kBar: return a.actions != b.actions || a.bounce != b.bounce || a.over != b.over || changed({pCore, pProtect, pReverse, pReset});
    case kTabBar: return false; // a turn to another tab paints everything
    case kLive1:
    case kLive2:
        if (tab_ == kCode)
            return a.lamps[panel - kLive1] != b.lamps[panel - kLive1];
        if (tab_ == kTty)
            return a.console != b.console;
        return panel == kLive1 ? a.in != b.in || a.clipIn != b.clipIn : a.out != b.out || a.clipOut != b.clipOut;
    case kLive3: return a.gain != b.gain;
    default:
        switch (tab_)
        {
        case kPlay: return clock || bends || a.actions != b.actions || changed({pCore, pOp1, pLow1, pOp2, pHigh2, pProtect, pReverse, pMutate, pFall});
        case kCode: return over_ == kCoreList ? changed({pCore}) : code || clock;
        case kClock: return changed({pFreq, pSync, pCycle, pNotes});
        case kSignal: return changed({pCore, pLimiter, pFilter, pPlace, pFeedback, pFlip, pInvert, pDuck, pInput, pOutput, pEcho, pBass, pSmooth, pSplice, pMemory, pBits, pRate});
        case kBank: return a.bank != b.bank || a.file != b.file || a.names != b.names || changed({pProgram});
        default: return false;
        }
    }
}

uint32_t ReEncodeScreen::paint(Canvas& c, bool full, sixteen_screen_rect_t* dirty, uint32_t most)
{
    plugin_.screenRendered(); // from here on, a change asks for a new render
    if (most == 0)
    {
        // No room to report a rectangle: paint nothing, so that no pixel changes unreported.
        if (full)
            valid_ = false;
        return 0;
    }
    if (c.width() != width_ || c.height() != height_)
        open(c.width(), c.height());
    const Look now = look();
    full = full || ! valid_;
    const Rect whole = {0, 0, c.width(), c.height()};
    Rect painted[kPanels];
    uint32_t count = 0;
    if (full)
    {
        c.setClip(whole);
        c.fill(whole, kGround);
    }
    bool under = false; // the middle was painted: what moves on it has to come back
    for (int p = 0; p < kPanels; ++p)
    {
        const bool moving = p >= kLive1 && p <= kLive3, on = moving && tab_ != kTty;
        if (! full && ! (on && under) && ! differs(p, now, shown_))
            continue;
        const Rect r = area(p).intersect(whole);
        if (r.empty())
            continue;
        c.setClip(r); // a panel cannot paint outside its own rectangle
        if (! full)
            c.fill(r, kGround);
        draw(c, p, now);
        if (p == kMiddle)
            under = true;
        if (! (on && under))
            painted[count++] = r;
    }
    shown_ = now;
    valid_ = true;
    if (falling_ && ! plugin_.view().heard.load(std::memory_order_relaxed))
        plugin_.screenChanged(); // the sound stops asking for pictures some time after its end

    auto out = [](const Rect& r) {
        return sixteen_screen_rect_t{static_cast<int16_t>(r.x), static_cast<int16_t>(r.y), static_cast<uint16_t>(r.w),
                                     static_cast<uint16_t>(r.h)};
    };
    if (full)
    {
        dirty[0] = out(whole);
        return 1;
    }
    if (count > most)
    {
        Rect all;
        for (uint32_t i = 0; i < count; ++i)
            all = all.unite(painted[i]);
        dirty[0] = out(all);
        return 1;
    }
    for (uint32_t i = 0; i < count; ++i)
        dirty[i] = out(painted[i]);
    return count;
}

// ---- Drawing ----------------------------------------------------------------------------------------------------

void ReEncodeScreen::draw(Canvas& c, int panel, const Look& v)
{
    switch (panel)
    {
    case kStatus: drawStatus(c, v); return;
    case kStrip: tab_ == kPlay ? drawSteps(c, v) : drawStrip(c, v); return;
    case kBar: drawBar(c, v); return;
    case kTabBar: drawTabs(c, v); return;
    case kMiddle:
        switch (tab_)
        {
        case kPlay: drawPlay(c, v); return;
        case kCode:
            if (over_ == kCoreList)
                return drawCores(c, v);
            drawInstruction(c, 0, v);
            drawInstruction(c, 1, v);
            return;
        case kClock: drawClock(c, v); return;
        case kSignal: drawSignal(c, v); return;
        case kBank: over_ == kFiles ? drawFiles(c, v) : drawBank(c, v); return;
        default: drawKeys(c); return;
        }
    default: break;
    }
    if (tab_ == kCode)
        return drawLamps(c, panel - kLive1, v);
    if (tab_ == kTty)
        return drawLines(c);
    // Meters in blocks
    const Rect r = area(panel);
    c.fill(r, kKey); // gaps between meter bars also need their background on a partial repaint
    const int full = panel == kLive1 ? v.in : panel == kLive2 ? v.out : v.gain;
    const uint32_t ink = panel == kLive3 ? kHold : (panel == kLive1 ? v.clipIn : v.clipOut) ? kHot : kSet;
    for (int x = 0; x < kMeter; x += 6)
    {
        const bool lit = panel == kLive3 ? x >= kMeter - full : x < full;
        const Rect block = at(meterOf(panel == kLive1 ? kDriveBox : panel == kLive2 ? kOutputBox : kLimitBox).x + x, 0, 4, 1);
        c.fill({block.x, r.y, block.w, r.h}, lit ? ink : kLine);
    }
}

// The program, and how long the memory is at the clock's speed. The host's own key lies over the right corner.
void ReEncodeScreen::drawStatus(Canvas& c, const Look& v)
{
    const Rect r = at(8, 5, 722, 16);
    const int program = choice(v.v[pProgram]);
    char s[64], name[kNameSize];
    lowered(name, sizeof name, plugin_.nameOf(program));
    std::snprintf(s, sizeof s, "%c%d", 'A' + program / 10, program % 10);
    key(c, at(6, 0, 46, 26), s, true, kSet);
    c.text(at(64, 0, 1, 1).x, r.y, name, 2, kText);
    std::snprintf(s, sizeof s, "mix %.0f%%", 100 * v.v[pMix]);
    key(c, at(350, 0, 136, 26), s, false, kSet, kSet);
    const double hz = static_cast<double>(v.hertz);
    if (hz <= 1.0) // a free one that stands, or the song has not told its tempo
        std::snprintf(s, sizeof s, choice(v.v[pSync]) == kSyncOff ? "0hz" : "no clock yet");
    else
    {
        const double seconds = kFrames / hz;
        char speed[24];
        kParamTable[pFreq].toText(clockKnob(hz), speed, sizeof speed);
        for (char *from = speed, *to = speed;; ++from)
            if (*from != ' ' && (*to++ = *from) == 0)
                break;
        if (choice(v.v[pCore]) == kCut && v.v[pMemory] > 0.5) // which has the sample rate of the host, however slow the clock is
            std::snprintf(speed, sizeof speed, "clear");
        std::snprintf(s, sizeof s, seconds < 1.0 ? "%s %.0fms" : seconds < 10.0 ? "%s %.2fs" : "%s %.1fs", speed, seconds < 1.0 ? seconds * 1000.0 : seconds);
        lowered(s, sizeof s, std::string(s).c_str());
    }
    c.text(r.x + r.w - Canvas::textWidth(s, 2), r.y, s, 2, kSoft);
}

// How loud the memory is from its first place to its last, where the clock is, and where each side is read.
void ReEncodeScreen::drawStrip(Canvas& c, const Look& v)
{
    constexpr int kFootOf = kStripTop + 29; // of the bars
    if (v.bend >= 0 || tab_ == kClock)
    {
        for (int i = 0; i < 8; ++i)
        {
            const int x = 6 + i * 96;
            key(c, at(x, kStripTop + 1, 92, 29), kRateNames[i], v.bend == i, kHold);
            c.fill(at(x, kFootOf + 4, 92, 4), (v.write - 6) / 96 == i ? kSet : kLine);
        }
        return;
    }
    for (int i = 0; i < kStripBins; ++i)
    {
        const int high = std::max<int>(1, v.bins[i]) * 2;
        const int x = 6 + i * 6;
        c.fill(at(x, kFootOf - high, 4, high), ! v.bins[i] ? kLine : x <= v.write ? kWave : kEdge);
    }
    for (int i = 0; i < 8; ++i)
    {
        const bool here = (v.write - 6) / 96 == i;
        c.fill(at(6 + i * 96, kFootOf + 4, 92, 4), here ? (v.v[pProtect] > 0.5 ? kHold : kSet) : kLine);
    }
    const uint32_t ink = v.v[pProtect] > 0.5 ? kHold : kSet;
    c.fill(at(v.write - 1, kStripTop, 4, 30), ink);
    // The left side is read where the upper mark is, the right side at the lower one.
    c.fill(at(v.left - 1, kStripTop, 2, 16), kText);
    c.fill(at(v.left - 4, kStripTop, 8, 4), kText);
    c.fill(at(v.right - 1, kStripTop + 16, 2, 14), kText);
    c.fill(at(v.right - 4, kStripTop + 30, 8, 4), kText);
}

// The eight steps of the cycle, each with the sound that it will play: the number is that of the step it comes from.
void ReEncodeScreen::drawSteps(Canvas& c, const Look& v)
{
    constexpr int kTop = kStripTop + 2, kHigh = 68, kFootOf = kTop + 60; // of the bars
    if (v.bends) // the clock's speeds, to hold down
    {
        for (int i = 0; i < 8; ++i)
        {
            const Rect tile = at(4 + i * 96, kTop, 94, kHigh);
            c.fill(tile, v.bend == i ? kHold : kActive);
            middle(c, tile, kRateNames[i], 3, v.bend == i ? kGround : kText);
            c.fill(at(4 + i * 96, kTop + kHigh - 4, 94, 4), (v.write - 6) / 96 == i ? kHold : kLine);
        }
        return;
    }
    const bool cuts = choice(v.v[pCore]) == kCut;
    const auto byte = [&](int p) { return static_cast<uint32_t>(choice(v.v[p])); };
    Cutting now;
    if (cuts)
        now = {byte(pHigh1) << 8 | byte(pLow1), byte(pHigh2) << 8 | byte(pLow2), choice(v.v[pOp1]), choice(v.v[pOp2]), v.v[pReverse] > 0.5, F(v.v[pFall]), F(v.v[pMutate])};
    Cutting shown = now; // also in a cycle that it lets pass
    shown.every = std::min(shown.every, 1);
    for (int step = 0; step < 8; ++step)
    {
        const uint32_t from = static_cast<uint32_t>(step) << 13;
        const Piece first = pieceAt(shown, from, v.cycle);
        const bool gap = first.gain == 0.0f && first.cut && first.ticks == 0x2000, waits = first.cut && ! pieceAt(now, from, v.cycle).cut;
        const Rect tile = at(4 + step * 96, kTop, 94, kHigh);
        c.fill(tile, gap ? kGround : first.cut ? kActive : kKey);
        if (gap)
            frame(c, tile, kEdge);
        const bool here = (v.write - 6) / 96 == step;
        c.fill(at(4 + step * 96, kTop + kHigh - 4, 94, 4), here ? (v.v[pProtect] > 0.5 ? kHold : kSet) : kLine);
        char s[16];
        if (gap)
            std::snprintf(s, sizeof s, "gap");
        else
        {
            const uint32_t low = (first.place >> 4) - (first.speed < 0 ? first.ticks - 1 : 0);
            int same = 0;
            for (uint32_t t = from; t < from + 0x2000;)
            {
                const Piece p = pieceAt(shown, t, v.cycle);
                same += p.place == first.place;
                t += p.ticks;
            }
            const int n = std::snprintf(s, sizeof s, "%u%s", static_cast<unsigned>(((low & 0xffff) >> 13) + 1), first.speed < 0 ? "<" : "");
            const int speed = first.speed < 0 ? -first.speed : first.speed;
            const char* const way = first.stops ? " stop" : first.turns ? " scr" : speed == 8 ? " 1/2" : speed == 12 ? " 3/4" : speed == 24 ? " 3/2" : "";
            if (same > 1)
                std::snprintf(s + n, sizeof s - static_cast<size_t>(n), " x%d", same);
            else if (*way)
                std::snprintf(s + n, sizeof s - static_cast<size_t>(n), "%s", way);
        }
        c.text(tile.x + 6, at(0, kTop + 5, 1, 1).y, s, 2, waits ? kSoft : gap ? kSoft : first.cut ? kSet : kFaint);
        if (! gap)
            for (int i = step * 16; i < step * 16 + 15; ++i)
            {
                const uint32_t tick = static_cast<uint32_t>(i) * 512 + 256;
                const Piece p = pieceAt(shown, tick, v.cycle);
                const int high = static_cast<int>(static_cast<float>(v.bins[(placeIn(p, tick) >> 4) / kBinFrames]) * p.gain * 2.6f);
                c.fill(at(7 + i * 6, kFootOf - std::max(2, high), 4, std::max(2, high)), high < 2 ? kEdge : waits ? kEdge : p.cut ? kSet : kWave);
            }
    }
    c.fill(at(v.write - 1, kTop + 22, 3, kHigh - 26), v.v[pProtect] > 0.5 ? kHold : kText);
}

// What happens to the steps that are cut.
void ReEncodeScreen::drawPlay(Canvas& c, const Look& v)
{
    const auto place = [&](const Rect& r) { return at(r.x, r.y, r.w, r.h); };
    const int core = choice(v.v[pCore]);
    char s[64];
    if (core != kCut)
    {
        lowered(s, sizeof s, coreName(core));
        char line[128];
        std::snprintf(line, sizeof line, "this program runs on the core %s: %s.", s, kCoreIs[core]);
        c.text(at(8, 0, 1, 1).x, at(0, kPlayTop + 14, 1, 1).y, line, 2, kText);
        c.text(at(8, 0, 1, 1).x, at(0, kPlayTop + 42, 1, 1).y, "its page is code. steps belong to the core cut.", 2, kSoft);
        key(c, place(otherKey(0)), "cut steps here", false, kSet, kSet);
        key(c, place(otherKey(1)), "open code", false, kSet);
        return;
    }
    const int op1 = choice(v.v[pOp1]), op2 = choice(v.v[pOp2]);
    for (int row = 0; row < 4; ++row)
    {
        c.text(at(6, 0, 1, 1).x, at(0, kPlayTop + 11 + row * kPlayRow, 1, 1).y, kRowNames[row], 2, op1 || row == kWhenRow ? kSoft : kFaint);
        const bool lit = row == kHoldKey ? v.v[pProtect] > 0.5 : row == kBendKey && v.bends;
        key(c, place(sideKey(row)), kSideNames[row], lit, kHold, row != kUndoKey || (v.actions >> 5 & 1) ? kText : kFaint);
    }
    const uint32_t set = op1 ? kSet : kFaint;
    for (const int row : {static_cast<int>(kRepeatRow), static_cast<int>(kSwapRow)})
        for (int i = 0; i < kParts; ++i)
        {
            partOfCycle(choice(v.v[pSync]), choice(v.v[pCycle]), static_cast<double>(v.hertz), i + 1, s, sizeof s);
            key(c, place(playKey(row, i, kParts + 1)), s, (choice(v.v[row == kRepeatRow ? pLow1 : pHigh2]) >> (7 - i) & 1) != 0, set);
        }
    const int odd = choice(v.v[pLow1]) & 3;
    key(c, place(playKey(kRepeatRow, kParts, kParts + 1)), kOddNames[odd], odd != 0, set);
    key(c, place(playKey(kSwapRow, kParts, kParts + 1)), "rev", v.v[pReverse] > 0.5, set);
    const int move = motionOf(op2, static_cast<uint32_t>(choice(v.v[pHigh2])) << 8);
    for (int i = 0; i < kMotions; ++i)
        key(c, place(playKey(kMoveRow, i, kMotions)), kMoveNames[i], i == move, set);
    for (int i = 0; i < kOperatorsOne; ++i)
        key(c, place(whenKey(i)), kWhenNames[i], i == op1, kSet);
    for (int i = 0; i < 2; ++i)
    {
        // A name, or how much of it there is, over a bar
        const double much = v.v[i ? pFall : pMutate];
        const Rect r = place(amount(i));
        const int per = static_cast<int>(std::fabs(much) * 100.0 + 0.5);
        c.fill(r, kKey);
        c.fill({r.x, r.y, r.w * std::min(per, 100) / 100, r.h}, kActive);
        if (per == 0)
            std::snprintf(s, sizeof s, "%s", i ? "fall" : "mutate");
        else
            std::snprintf(s, sizeof s, "%s%s%d%%", i == 0 ? "mut" : much > 0.0 ? "fade" : "rise", per < 100 ? " " : "", per);
        middle(c, r, s, 2, per ? kSet : kText);
    }
}

// An operator and its operand, the operand bit by bit, and in words what they do.
void ReEncodeScreen::drawInstruction(Canvas& c, int slot, const Look& v)
{
    double program[kProgramValues];
    for (int k = 0; k < kProgramValues; ++k)
        program[k] = v.v[kInProgram[k]];
    const int core = choice(program[iCore]), op = choice(program[slot ? iOp2 : iOp1]);
    const int word = choice(program[slot ? iHigh2 : iHigh1]) << 8 | choice(program[slot ? iLow2 : iLow1]);
    const int top = kMiddleTop + slot * kRow;
    char s[96];
    lowered(s, sizeof s, opName(core, slot, op));
    const Rect opKey = at(4, top + 4, 74, 36);
    c.fill(opKey, op ? kActive : kKey);
    middle(c, opKey, s, 3, op ? kSet : kFaint);
    std::snprintf(s, sizeof s, "%04x", static_cast<unsigned>(word));
    c.text(at(86, top, 1, 1).x, at(0, top + 10, 1, 1).y, s, 3, op ? kText : kFaint);
    for (int i = 0; i < 16; ++i)
    {
        const bool set = word >> (15 - i) & 1;
        const Rect cell = at(bitAt(i) + 1, top + 4, kBitWide - 2, 36);
        c.fill(cell, set ? (op ? kSet : kFaint) : kKey);
        if (set)
            middle(c, cell, "1", 3, kGround);
        else
            c.fill({cell.x + cell.w / 2 - 3, cell.y + cell.h / 2 - 3, 6, 6}, op ? kSoft : kEdge);
    }
    // Cores that go by digits have a word for each. For the others it is one sentence.
    const int below = at(0, top + 49, 1, 1).y;
    c.text(at(8, 0, 1, 1).x, below, ";", 2, kFaint);
    const int from = at(29, 0, 1, 1).x;
    if (op && digitName(core, 0) && ! (core == kVox && choice(program[iOp1]) == 0)) // a voice without a mouth has no use for them
    {
        lowered(s, sizeof s, core == kSeq ? op == 2 ? "every 2nd" : op == 3 ? "every 4th" : op == 4 ? "at random" : "always" : opName(core, slot, op));
        c.text(from, below, s, 2, kSoft);
        for (int d = 0; d < 4; ++d)
        {
            const Rect four = at(bitAt(d * 4), top + 49, 4 * kBitWide, 16);
            const int digit = word >> (12 - 4 * d) & 15;
            c.fill({four.x, four.y - 2, four.w, four.h + 4}, digit ? kActive : kKey);
            middle(c, four, digitName(core, digit), 2, digit ? kSet : kSoft);
        }
        return;
    }
    if (core == kUsr && slot == 0)
    {
        char text[kFormulaSize];
        valuesToText(program + iText, text);
        std::snprintf(s, sizeof s, "= %s", text[0] ? text : "...");
        c.text(from, below, s, 2, op ? kSet : kFaint);
        return;
    }
    comment(program, slot, static_cast<double>(v.hertz), s, sizeof s);
    c.text(from, below, s, 2, op ? kSoft : kFaint);
}

// What the address, the sample or the step is at this moment, after each instruction.
void ReEncodeScreen::drawLamps(Canvas& c, int slot, const Look& v)
{
    const Rect r = area(kLive1 + slot);
    for (int i = 0; i < 16; ++i)
    {
        const Rect lamp = at(bitAt(i) + 1, 0, kBitWide - 2, 1);
        c.fill({lamp.x, r.y, lamp.w, r.h}, v.lamps[slot] >> (15 - i) & 1 ? kText : kLine);
    }
}

void ReEncodeScreen::drawCores(Canvas& c, const Look& v)
{
    for (int i = 0; i < kCores; ++i)
    {
        const Rect r = coreOf(i);
        const bool on = i == choice(v.v[pCore]);
        const Rect a = at(r.x, r.y, r.w, r.h);
        c.fill(a, on ? kSet : kKey);
        char s[8];
        lowered(s, sizeof s, coreName(i));
        c.text(a.x + 6, a.y + 12, s, 3, on ? kGround : kText);
        c.text(a.x + 6, a.y + 44, kCoreIs[i], 2, on ? kGround : kSoft);
    }
}

void ReEncodeScreen::drawClock(Canvas& c, const Look& v)
{
    static const char* const kSyncWords[kSyncs] = {"free", "dotted", "triplet", "straight"};
    const int sync = choice(v.v[pSync]);
    const auto label = [&](int row, const char* s) { c.text(at(8, 0, 1, 1).x, at(0, kMiddleTop + 16 + row * 46, 1, 1).y, s, 2, kSoft); };
    const auto place = [&](const Rect& r) { return at(r.x, r.y, r.w, r.h); };
    label(0, "sync");
    for (int i = 0; i < kSyncs; ++i)
        key(c, place(optionOf(0, i, kSyncs)), kSyncWords[i], i == sync, kSet);
    if (sync != kSyncOff)
    {
        label(1, "cycle");
        for (int i = 0; i < kCycles; ++i)
            key(c, place(optionOf(1, i, kCycles)), choiceText(pCycle, i), i == choice(v.v[pCycle]), kSet);
    }
    else
    {
        label(1, "freq");
        const Rect r = place(optionOf(1, 0, 1));
        const int x = r.x + static_cast<int>(v.v[pFreq] * (r.w - 8));
        for (int i = 0; i <= 32; ++i) // 44.1 kHz is in the middle
            c.fill({r.x + 3 + i * (r.w - 8) / 32, r.y + (i % 8 == 0 ? 12 : 16), 2, i % 8 == 0 ? 16 : 8}, kEdge);
        c.fill({r.x, r.y + r.h / 2 - 1, x - r.x, 2}, kSet);
        c.fill({x, r.y + 4, 8, r.h - 8}, kSet);
    }
    label(2, "keys");
    for (int i = 0; i < kNoteModes; ++i)
    {
        char s[16];
        lowered(s, sizeof s, choiceText(pNotes, i));
        key(c, place(optionOf(2, i, kNoteModes)), s, i == choice(v.v[pNotes]), kSet);
    }
}

// What the sound is made of. What the core has no use for is grey.
void ReEncodeScreen::drawSignal(Canvas& c, const Look& v)
{
    const bool cuts = choice(v.v[pCore]) == kCut;
    const int place = choice(v.v[pPlace]);
    const bool clear = cuts && v.v[pMemory] > 0.5;
    for (int i = 0; i < kBoxes; ++i)
    {
        const uint32_t p = kBoxOf[i];
        const ParamInfo& d = kParamTable[p];
        const Rect r = boxOf(i), a = at(r.x, r.y, r.w, r.h);
        const bool on = (cuts || ! ofCut(p)) && ! (ofPlace(p) && place == kPlaceOff) && ! (p == pSmooth && clear && (place == kPlaceOff || rateHertz(v.v[pRate]) <= 0.0));
        const double value = v.v[p];
        c.fill(a, kKey);
        c.text(at(r.x + 8, 0, 1, 1).x, at(0, r.y + 4, 1, 1).y, kBoxNames[i], 2, on ? kText : kFaint);
        char s[24];
        switch (p)
        {
        case pInput:
        case pOutput: std::snprintf(s, sizeof s, "%+.1f", levelDecibels(value)); break;
        case pFeedback:
        case pDuck:
        case pSmooth: std::snprintf(s, sizeof s, "%.0f%%", value * 100.0); break;
        default:
        {
            // As the host writes it, in fewer letters
            char text[24];
            d.toText(value, text, sizeof text);
            lowered(text, sizeof text, std::string(text).c_str());
            size_t n = 0;
            for (const char* from = text; *from && n + 1 < sizeof s; ++from)
                if (*from != ' ' || (from[1] >= '0' && from[1] <= '9'))
                    s[n++] = *from;
            s[n] = 0;
            if (n > 8)
                if (char* k = std::strstr(s, "khz"))
                    k[1] = 0;
        }
        }
        c.text(at(r.x + 8, 0, 1, 1).x, at(0, r.y + 23, 1, 1).y, s, 2, on ? kSet : kFaint);
        if (i == kDriveBox || i == kOutputBox || i == kLimitBox)
            continue; // a meter is there
        // From the middle, for what has two directions
        const auto x = [&](double to) { return static_cast<int>((to - d.min) / (d.max - d.min) * kMeter); };
        const int zero = x(0.0), here = x(value);
        c.fill(at(r.x + 9, r.y + 42, kMeter, 4), kLine);
        c.fill(at(r.x + 9 + std::min(zero, here), r.y + 42, std::max(2, std::abs(here - zero)), 4), on ? kSet : kFaint);
    }
    for (int i = 0; i < kWays; ++i)
    {
        const Rect r = wayKey(i);
        key(c, at(r.x, r.y, r.w, r.h), i == 0 && ! clear ? "12 bit" : kWayNames[i], i == 0 ? clear : i == 1 ? v.v[pFlip] > 0.5 : i == 2 ? v.v[pInvert] > 0.5 : i - 3 == place, kSet,
            i > 0 || cuts ? kText : kFaint);
    }
}

void ReEncodeScreen::drawBank(Canvas& c, const Look& v)
{
    const int now = choice(v.v[pProgram]);
    for (int i = 0; i < 3; ++i)
    {
        const Rect r = bankKey(i), a = at(r.x, r.y, r.w, r.h);
        const char s[2] = {static_cast<char>('A' + i), 0};
        if (i == bank_)
            c.fill({a.x, a.y, 4, a.h}, kSet);
        middle(c, a, s, 3, i == bank_ ? kText : kFaint);
    }
    for (int i = 0; i < 10; ++i)
    {
        const Rect r = cellOf(i), a = at(r.x, r.y, r.w, r.h);
        const int program = bank_ * 10 + i;
        const bool on = program == now;
        c.fill({a.x, a.y, a.w, a.h - 2}, on ? kSet : kKey);
        char s[kNameSize], id[4];
        std::snprintf(id, sizeof id, "%c%d", 'A' + bank_, i);
        c.text(a.x + 6, a.y + 6, id, 2, on ? kGround : kSet);
        // The name on two lines, parted at a space
        lowered(s, sizeof s, plugin_.nameOf(program));
        constexpr int kLetters = 9;
        int n = static_cast<int>(std::strlen(s)), cut = std::min(n, kLetters);
        if (n <= kLetters)
        {
            if (const char* gap = std::strchr(s, ' '))
                cut = static_cast<int>(gap - s);
        }
        else
            for (int k = kLetters; k > 0; --k)
                if (s[k] == ' ')
                {
                    cut = k;
                    break;
                }
        char line[kLetters + 1];
        std::snprintf(line, sizeof line, "%.*s", cut, s);
        c.text(a.x + 6, a.y + 26, line, 2, on ? kGround : kText);
        const char* rest = s + cut;
        while (*rest == ' ')
            ++rest;
        if (std::strlen(rest) > kLetters)
            std::snprintf(line, sizeof line, "%.*s..", kLetters - 2, rest);
        else
            std::snprintf(line, sizeof line, "%s", rest);
        c.text(a.x + 6, a.y + 46, line, 2, on ? kGround : kText);
    }
}

void ReEncodeScreen::drawFiles(Canvas& c, const Look&)
{
    const auto line = [&](int row, const char* s, uint32_t ink) { c.text(at(8, 0, 1, 1).x, at(0, kMiddleTop + 10 + row * 28, 1, 1).y, s, 2, ink); };
    if (files_.empty())
    {
        line(0, "no banks here", kText);
        line(1, "put .p8bank files on the stick, in the folder", kSoft);
        line(2, "Presets/re-encode", kSet);
    }
    for (int i = 0; i < kFilesShown && file_ + i < static_cast<int>(files_.size()); ++i)
    {
        const Rect r = fileOf(i), a = at(r.x, r.y, r.w, r.h);
        c.fill(at(r.x, r.y, r.w, 2), kLine);
        char s[27];
        std::snprintf(s, sizeof s, "%s", files_[static_cast<size_t>(file_ + i)].c_str());
        for (char* at = s; *at; ++at)
            if (*at < ' ' || *at > '~')
                *at = '?';
        c.text(a.x + 6, a.y + 11, s, 2, kText);
    }
    char s[64];
    const auto foot = [&](int i) { const Rect r = fileKey(i); return at(r.x, r.y, r.w, r.h); };
    middle(c, foot(0), "back", 2, kText);
    if (! note_.empty())
    {
        std::snprintf(s, sizeof s, "%s", note_.c_str());
        c.text(foot(1).x, foot(1).y + 9, s, 2, kHold);
    }
    else if (static_cast<int>(files_.size()) > kFilesShown)
    {
        middle(c, foot(1), "<", 2, file_ > 0 ? kText : kFaint);
        middle(c, foot(2), ">", 2, file_ + kFilesShown < static_cast<int>(files_.size()) ? kText : kFaint);
    }
}

void ReEncodeScreen::drawLines(Canvas& c)
{
    const Rect r = area(kLive1);
    const int rows = r.h / kLineHigh - 1;
    int y = r.y + 4;
    const int x = at(6, 0, 1, 1).x;
    static constexpr uint32_t kInk[] = {kSoft, kText, kHold};
    for (int i = rows - 1; i >= 0; --i, y += kLineHigh)
        if (i < console_.count())
            c.text(x, y, console_.line(i).text, 2, kInk[console_.line(i).tone]);
    c.text(x, y, ">", 2, kSet);
    c.text(x + 2 * 14, y, console_.typed(), 2, kText);
    c.fill({x + 2 * 14 + Canvas::textWidth(console_.typed(), 2), y - 2, 12, 20}, kSet);
}

void ReEncodeScreen::drawKeys(Canvas& c)
{
    for (int row = 0; row < 4; ++row)
        for (int i = 0; i < kKeysWide; ++i)
        {
            const char k = kKeyRows[row][i];
            const char one[2] = {k, 0};
            const bool word = k < ' ', letter = k >= 'a' && k <= 'z', digit = k >= '0' && k <= '9';
            middle(c, at(i * 780 / kKeysWide, kKeysTop + row * kKeysHigh, 780 / kKeysWide, kKeysHigh), word ? kKeyWords[static_cast<int>(k)] : one, 2,
                   word ? kSet : letter || digit ? kText : kSoft);
        }
    for (int row = 0; row < 4; ++row)
        c.fill(at(0, kKeysTop + row * kKeysHigh, 780, 2), kLine);
}

void ReEncodeScreen::drawBar(Canvas& c, const Look& v)
{
    c.fill(at(0, kBarTop, 780, 2), kLine);
    char s[24];
    if (tab_ == kBank)
    {
        constexpr int n = static_cast<int>(std::size(kActionNames)) + 1;
        for (int i = 0; i < n; ++i)
        {
            const Rect r = at(i * 780 / n + 2, kBarTop + 4, 780 / n - 4, kTabTop - kBarTop - 6);
            if (i == n - 1)
                key(c, r, "files", over_ == kFiles, kSet);
            else
                key(c, r, kActionNames[i], false, kSet, v.actions >> i & 1 ? kText : kFaint);
        }
        return;
    }
    const auto part = [&](int i) { return at(i * 130 + 2, kBarTop + 4, 126, kTabTop - kBarTop - 6); };
    std::snprintf(s, sizeof s, "core %s", coreName(choice(v.v[pCore])));
    lowered(s, sizeof s, std::string(s).c_str());
    key(c, part(0), s, over_ == kCoreList, kText);
    key(c, part(1), "hold", v.v[pProtect] > 0.5, kHold);
    key(c, part(2), "reverse", v.v[pReverse] > 0.5, kSet);
    key(c, part(3), "reset", false, kSet);
    if (v.bounce >= 0)
        std::snprintf(s, sizeof s, "rec %d%%", v.bounce);
    else
        std::snprintf(s, sizeof s, "bounce");
    key(c, part(4), s, v.bounce >= 0, kHot);
    key(c, part(5), "undo", false, kSet, v.actions >> 5 & 1 ? kText : kFaint);
}

void ReEncodeScreen::drawTabs(Canvas& c, const Look&)
{
    c.fill(at(0, kTabTop, 780, 2), kLine);
    const bool halves = tab_ >= kCode;
    for (int i = 0; i < kPlaces5 + halves; ++i)
    {
        const Rect r = i < kCode || ! halves ? at(i * 156, kTabTop, 156, kFoot - kTabTop) : at(624 + (i - kCode) * 78, kTabTop, 78, kFoot - kTabTop);
        key(c, {r.x + 2, r.y + 2, r.w - 4, r.h - 2}, kTabNames[i], i == tab_, kSet, kText);
    }
}

// ---- Touch ------------------------------------------------------------------------------------------------------

ReEncodeScreen::Target ReEncodeScreen::hitBar(int x) const
{
    using T = Target;
    if (tab_ == kBank)
    {
        constexpr int n = static_cast<int>(std::size(kActionNames)) + 1;
        const int i = std::min(x * n / 780, n - 1);
        return i == n - 1 ? T{T::kOpen, -1, kFiles, {}} : T{T::kAct, -1, kActionOf[i], {}};
    }
    switch (std::min(x / 130, 5))
    {
    case 0: return {T::kOpen, -1, kCoreList, {}};
    case 1: return {T::kNext, pProtect, 0, {}};
    case 2: return {T::kNext, pReverse, 0, {}};
    case 3: return {T::kNext, pReset, 0, {}};
    case 4: return {T::kAct, -1, ReEncode::kBounce, {}};
    default: return {T::kAct, -1, ReEncode::kUndo, {}};
    }
}

ReEncodeScreen::Target ReEncodeScreen::hitPlay(int x, int y) const
{
    using T = Target;
    if (y < kPlayTop && bends_)
        return {T::kBend, -1, ratePad(x), {}};
    if (y < kPlayTop)
        return {T::kStep, -1, std::clamp((x - 4) / 96, 0, 7), {}};
    const int row = std::min((y - kPlayTop) / kPlayRow, 3);
    if (choice(plugin_.value(pCore)) != kCut)
        return row < 2 ? T{} : x < 263 ? T{T::kCore, -1, kCut, {}} : x < 523 ? T{T::kTab, -1, kCode, {}} : T{};
    if (x >= 651)
    {
        return row == kHoldKey   ? T{T::kNext, pProtect, 0, {}}
               : row == kBendKey ? T{T::kBends, -1, 0, {}}
                                 : T{T::kAct, -1, row == kDiceKey ? ReEncode::kRandom : ReEncode::kUndo, {}};
    }
    if (x < 88)
        return {};
    const auto of = [&](int n) { return std::clamp((x - 92) * n / 552, 0, n - 1); };
    switch (row)
    {
    case kRepeatRow: return of(kParts + 1) < kParts ? T{T::kPart, pLow1, 0x80 >> of(kParts + 1), {}} : T{T::kOdd, pLow1, 0, {}};
    case kSwapRow: return of(kParts + 1) < kParts ? T{T::kPart, pHigh2, 0x80 >> of(kParts + 1), {}} : T{T::kNext, pReverse, 0, {}};
    case kMoveRow: return {T::kMove, pOp2, of(kMotions), {}};
    default: break;
    }
    if (x >= 92 + kWhenWide)
        return {T::kKnob, static_cast<int>(x < 92 + kWhenWide + 126 ? pMutate : pFall), 0, at(0, 0, 130, 1)};
    return {T::kChoose, pOp1, std::clamp((x - 92) * kOperatorsOne / kWhenWide, 0, kOperatorsOne - 1), {}};
}

// A key of PLAY. Whatever is asked for can be heard at once: with no step chosen it goes for all of them, and cutting that
// is off goes on.
void ReEncodeScreen::cut(const Target& t)
{
    const ReEncode::Moment here = plugin_.now();
    ReEncode::Moment to = here;
    if (choice(here.value[iCore]) != kCut)
        return;
    const auto get = [&](int i) { return choice(here.value[i]); };
    bool more = false;
    if (t.kind == Target::kStep)
    {
        const int bit = 0x80 >> t.value, cuts = get(iHigh1), gaps = get(iLow2);
        more = (gaps & bit) == 0;
        to.value[iHigh1] = gaps & bit ? cuts & ~bit : cuts ^ bit;
        to.value[iLow2] = gaps & bit ? gaps & ~bit : cuts & bit ? gaps | bit : gaps;
    }
    else
    {
        if (t.kind == Target::kMove) // one of the second operator's, or of the lowest two bits beside what trades places
        {
            to.value[iOp2] = t.value < kSlow ? t.value : 0;
            to.value[iHigh2] = (get(iHigh2) & ~3) | (t.value < kSlow ? 0 : t.value - kSlow + 1);
            more = t.value != kForwards;
        }
        else if (t.kind == Target::kOdd)
        {
            const int odd = (get(iLow1) + 1) & 3;
            to.value[iLow1] = (get(iLow1) & ~3) | odd;
            more = odd != 0;
        }
        else
        {
            const int which = t.param == pLow1 ? iLow1 : iHigh2;
            to.value[which] = get(which) ^ t.value;
            more = (get(which) & t.value) == 0;
        }
        if (more && get(iHigh1) == 0)
            to.value[iHigh1] = 0xff & ~get(iLow2);
    }
    if (more && get(iOp1) == 0)
        to.value[iOp1] = 1;
    plugin_.change(here, to);
}

ReEncodeScreen::Target ReEncodeScreen::hit(int x, int y) const
{
    using T = Target;
    // Back to the picture's own measure
    x = std::clamp(x * 780 / width_, 0, 779);
    y = std::clamp(y * 285 / height_, 0, 284);
    if (y >= kTabTop)
        return {T::kTab, -1, x < 624 ? x / 156 : tab_ >= kCode && x >= 702 ? static_cast<int>(kTty) : static_cast<int>(kCode), {}};
    if (y < kStripTop && x >= 350 && x < 486)
        return {T::kKnob, pMix, 0, at(0, 0, 130, 1)};
    if (y < kStripTop)
        return x < 520 ? T{T::kTab, -1, kBank, {}} : T{T::kTab, -1, kClock, {}};
    if (tab_ == kTty)
    {
        if (! keys_ || y < kKeysTop)
            return {T::kKeys, -1, 0, {}};
        return {T::kKey, -1, kKeyRows[std::min((y - kKeysTop) / kKeysHigh, 3)][x * kKeysWide / 780], {}};
    }
    if (tab_ == kPlay)
        return hitPlay(x, y);
    if (y >= kBarTop)
        return hitBar(x);
    if (y < kMiddleTop)
        return {T::kBend, -1, ratePad(x), {}};
    // Where nothing is, the nearest thing counts: the gaps are narrow.
    auto near = [&](const Rect& r) { return Rect{r.x - 7, r.y - 4, r.w + 14, r.h + 8}.contains(x, y); };
    switch (tab_)
    {
    case kCode:
    {
        if (over_ == kCoreList)
        {
            const int i = std::min((y - kMiddleTop) / kRow, 1) * 5 + x / 156;
            return i < kCores ? T{T::kCore, -1, i, {}} : T{};
        }
        const int slot = y >= kMiddleTop + kRow;
        const bool below = y >= kMiddleTop + slot * kRow + 47;
        if (below && slot == 0 && choice(plugin_.value(pCore)) == kUsr)
            return {T::kFormula, -1, 0, {}};
        const int core = choice(plugin_.value(pCore));
        if (below && x >= kBitsFrom && digitName(core, 0) && plugin_.value(slot ? pOp2 : pOp1) > 0.5 &&
            (core != kVox || plugin_.value(pOp1) > 0.5))
        {
            const int digit = std::min(3, (x - kBitsFrom + 6) / (4 * kBitWide + 12));
            return {T::kDigit, static_cast<int>((slot ? pHigh2 : pHigh1) + digit / 2), digit % 2 ? 0 : 4, {}};
        }
        if (x < 78)
            return {T::kNext, static_cast<int>(slot ? pOp2 : pOp1), 0, {}};
        if (x < kBitsFrom - 8) // the digits, two at a time
            return {T::kKnob, static_cast<int>((slot ? pHigh2 : pHigh1) + (x >= 128)), 0, at(0, 0, 130, 1)};
        for (int i = 15; i >= 0; --i)
            if (x >= bitAt(i) - (i % 4 == 0 ? 6 : 0))
                return {T::kBit, static_cast<int>((slot ? pHigh2 : pHigh1) + (i >= 8)), 0x80 >> (i & 7), {}};
        return {};
    }
    case kClock:
    {
        const auto row = [&](int r, int n) {
            for (int i = 0; i < n; ++i)
            {
                const Rect o = optionOf(r, i, n); // side by side, 4 px apart
                if (Rect{o.x - 2, o.y - 4, o.w + 4, o.h + 8}.contains(x, y))
                    return i;
            }
            return -1;
        };
        if (const int i = row(0, kSyncs); i >= 0)
            return {T::kChoose, pSync, i, {}};
        if (choice(plugin_.value(pSync)) == kSyncOff)
        {
            const Rect r = optionOf(1, 0, 1);
            if (near(r))
                return {T::kSlide, pFreq, 0, at(r.x + 4, r.y, r.w - 8, r.h)};
        }
        else if (const int i = row(1, kCycles); i >= 0)
            return {T::kChoose, pCycle, i, {}};
        if (const int i = row(2, kNoteModes); i >= 0)
            return {T::kChoose, pNotes, i, {}};
        return {};
    }
    case kSignal:
    {
        const int column = std::min(x / 130, 5);
        if (y >= kMiddleTop + 105)
        {
            const int way = std::min(x * kWays / 780, kWays - 1);
            return way == 0 ? (choice(plugin_.value(pCore)) == kCut ? T{T::kNext, pMemory, 0, {}} : T{}) : way == 1 ? T{T::kNext, pFlip, 0, {}} : way == 2 ? T{T::kNext, pInvert, 0, {}} : T{T::kChoose, pPlace, way - 3, {}};
        }
        const uint32_t p = kBoxOf[(y >= kMiddleTop + 53) * kBoxesWide + column];
        return {p == pLimiter ? T::kNext : T::kKnob, static_cast<int>(p), 0, at(0, 0, 130, 1)};
    }
    default:
        if (over_ == kFiles)
        {
            for (int i = 0; i < 3; ++i)
                if (near(fileKey(i)) && y >= fileKey(i).y)
                    return i == 0 ? T{T::kOpen, -1, kFiles, {}} : T{T::kPaper, -1, i == 1 ? -kFilesShown : kFilesShown, {}};
            const int i = std::min((y - kMiddleTop) / 35, 2) * 2 + x / 390;
            return file_ + i < static_cast<int>(files_.size()) ? T{T::kFile, -1, file_ + i, {}} : T{};
        }
        if (x < 66)
            return {T::kShowBank, -1, std::min((y - kMiddleTop) / 46, 2), {}};
        return {T::kChoose, pProgram, bank_ * 10 + std::min((y - kMiddleTop) / 69, 1) * 5 + std::min(std::max(x - 70, 0) / 142, 4), {}};
    }
}

void ReEncodeScreen::edit(const double* shown, int p, double value)
{
    if (value != shown[p])
        plugin_.edit(shown, static_cast<uint32_t>(p), value, PluginBase::Gesture::Single);
}

void ReEncodeScreen::act(const Target& t)
{
    double v[kValues];
    plugin_.shown(v); // the value and the program that it is in, of one moment
    const double now = t.param >= 0 ? v[t.param] : 0.0;
    switch (t.kind)
    {
    case Target::kDigit:
    {
        const int old = choice(now), mask = 15 << t.value;
        edit(v, t.param, (old & ~mask) | ((old + (1 << t.value)) & mask));
        break;
    }
    case Target::kBit:
    {
        bitRow_ = t.param < static_cast<int>(pOp2) ? 0 : 1;
        const int high = bitRow_ ? pHigh2 : pHigh1;
        bitMask_ = t.value << (t.param == high ? 8 : 0);
        bitWord_ = ((choice(v[high]) << 8) | choice(v[high + 1])) ^ bitMask_;
        bitCore_ = choice(v[pCore]);
        bitOp_ = choice(v[high - 1]);
        startProgram_ = choice(v[pProgram]);
        edit(v, t.param, choice(now) ^ t.value);
        break;
    }
    case Target::kBends:
        bends_ = ! bends_;
        plugin_.screenChanged();
        break;
    case Target::kStep:
    case Target::kPart:
    case Target::kOdd:
    case Target::kMove: cut(t); break;
    case Target::kNext: edit(v, t.param, now >= kParamTable[t.param].max ? 0.0 : now + 1.0); break;
    case Target::kChoose:
        // From the song's clock to a free one at the speed it had, to go on from there.
        if (const float hz = plugin_.view().clock.load(std::memory_order_relaxed); t.param == pSync && t.value == kSyncOff && now > 0.5 && hz > 1.0f)
        {
            const ReEncode::Moment here = plugin_.now();
            ReEncode::Moment to = here;
            to.value[iFreq] = clockKnob(static_cast<double>(hz));
            to.value[iSync] = kSyncOff;
            plugin_.change(here, to); // one step for undo
            break;
        }
        edit(v, t.param, t.value);
        break;
    case Target::kAct: plugin_.press(static_cast<ReEncode::Action>(t.value)); break;
    case Target::kTab:
        keys_ = keys_ || t.value == kTty;
        turnTo(t.value);
        plugin_.suggestPage(static_cast<uint32_t>(page())); // also for the open one: the host may show another
        break;
    case Target::kOpen:
        if (over_ == kNothing && t.value == kFiles)
        {
            files_ = bankNames();
            file_ = 0;
            note_.clear();
        }
        // The list of cores is on CODE, wherever its key was pressed.
        turnTo(t.value == kCoreList ? static_cast<int>(kCode) : tab_, over_ == t.value ? kNothing : t.value);
        if (t.value == kCoreList)
            plugin_.suggestPage(static_cast<uint32_t>(page()));
        break;
    case Target::kCore:
        plugin_.takeCore(t.value);
        turnTo(tab_ == kPlay ? static_cast<int>(kPlay) : static_cast<int>(kCode));
        break;
    case Target::kShowBank: bank_ = t.value; plugin_.screenChanged(); break;
    case Target::kFile:
        if (const char* wrong = plugin_.takeBank(files_[static_cast<size_t>(t.value)]))
        {
            note_ = wrong;
            ++notes_;
            plugin_.screenChanged();
        }
        else
            turnTo(kBank);
        break;
    case Target::kPaper:
        if (file_ + t.value >= 0 && file_ + t.value < static_cast<int>(files_.size()))
            file_ += t.value;
        note_.clear();
        ++notes_;
        plugin_.screenChanged();
        break;
    case Target::kFormula:
    {
        char text[kFormulaSize], line[kFormulaSize + 2];
        valuesToText(v + pText, text);
        std::snprintf(line, sizeof line, "= %s", text);
        console_.start(line);
        keys_ = true;
        turnTo(kTty);
        break;
    }
    case Target::kKey:
        switch (t.value)
        {
        case 1: console_.type(' '); break;
        case 2: console_.erase(); break;
        case 3: console_.before(); break;
        case 4:
            console_.enter();
            if (console_.answered() > 2) // there is more to read than fits above the keys
            {
                keys_ = false;
                valid_ = false;
            }
            break;
        default: console_.type(static_cast<char>(t.value)); break;
        }
        plugin_.screenChanged();
        break;
    case Target::kKeys:
        keys_ = ! keys_;
        turnTo(kTty);
        break;
    default: break;
    }
}

void ReEncodeScreen::slide(const Target& t, int x, int phase)
{
    using G = PluginBase::Gesture;
    const G g = phase == SIXTEEN_TOUCH_DOWN ? G::Begin : phase == SIXTEEN_TOUCH_UP ? G::End : G::None;
    const ParamInfo& d = kParamTable[t.param];
    const double range = d.max - d.min;
    double to;
    if (t.kind == Target::kSlide)
        to = d.min + range * std::clamp(static_cast<double>(x - t.area.x) / std::max(1, t.area.w - 1), 0.0, 1.0);
    else
    {
        // A little more than the width of a stage is half the range. A byte goes half as fast.
        const double each = range * (d.flags & CLAP_PARAM_IS_STEPPED ? 0.25 : 0.5) / t.area.w;
        to = std::clamp(startValue_ + (x - startX_) * each, d.min, d.max);
    }
    if (d.min < 0.0 && std::fabs(to) < 0.02)
        to = 0.0; // the middle is easy to find
    double v[kValues];
    plugin_.shown(v);
    if (choice(v[pProgram]) != startProgram_) // another one came under the finger, and has its own value
        return endDrag();
    plugin_.edit(v, static_cast<uint32_t>(t.param), to, g);
}

void ReEncodeScreen::bend(int pad)
{
    if (pad == held_)
        return;
    held_ = pad;
    plugin_.bendClock(pad < 0 ? 1.0f : kRates[pad]);
}

// A sideways stroke moves the flipped bit. Keep all the other bits as they were, including ones that were on.
// Crossing from high to low is one program edit. Stop if another edit or another program got there first.
void ReEncodeScreen::moveBit(int x)
{
    if (std::abs(x - startX_) * 780 < 23 * width_)
        return;
    const Target next = hit(x, (kMiddleTop + bitRow_ * kRow + 20) * height_ / 285);
    if (next.kind != Target::kBit)
        return;
    const int high = bitRow_ ? iHigh2 : iHigh1;
    const int mask = next.value << (next.param == static_cast<int>(bitRow_ ? pHigh2 : pHigh1) ? 8 : 0);
    if (mask == bitMask_)
        return;
    const ReEncode::Moment here = plugin_.now();
    if (here.program != startProgram_ || choice(here.value[iCore]) != bitCore_ || choice(here.value[high - 1]) != bitOp_ ||
        ((choice(here.value[high]) << 8) | choice(here.value[high + 1])) != bitWord_)
        return endDrag();
    const int word = bitWord_ ^ bitMask_ ^ mask;
    ReEncode::Moment to = here;
    to.value[high] = word >> 8;
    to.value[high + 1] = word & 255;
    if (plugin_.change(here, to))
    {
        bitWord_ = word;
        bitMask_ = mask;
        startX_ = x;
    }
}

void ReEncodeScreen::endDrag()
{
    bend(-1);
    // Also when the page closes under the finger: no UP comes after that.
    if (dragging_)
        plugin_.endScreenGesture(static_cast<uint32_t>(target_.param));
    dragging_ = down_ = false;
    target_ = {};
}

void ReEncodeScreen::startFrom(int x)
{
    double v[kValues];
    plugin_.shown(v);
    startX_ = x;
    startValue_ = v[target_.param];
    startProgram_ = choice(v[pProgram]);
}

bool ReEncodeScreen::touch(int32_t phase, int32_t x, int32_t y)
{
    using T = Target;
    if (phase == SIXTEEN_TOUCH_DOWN)
    {
        endDrag();
        target_ = hit(x, y);
        if (target_.kind == T::kNone)
            return false;
        if (target_.kind == T::kBend || target_.kind == T::kBit)
        {
            down_ = true;
            startX_ = x;
            if (target_.kind == T::kBend)
                bend(target_.value);
            else
                act(target_);
            return true;
        }
        if (target_.kind != T::kKnob && target_.kind != T::kSlide)
        {
            // Where the finger comes down counts, and when: PROTECT and RESET are played.
            const Target t = target_;
            target_ = {};
            act(t);
            return true;
        }
        down_ = true;
        startFrom(x);
        if (target_.kind == T::kSlide)
        {
            dragging_ = true;
            slide(target_, x, phase);
        }
        return true;
    }
    if (! down_)
        return false;
    if (target_.kind == T::kBend || target_.kind == T::kBit)
    {
        if (phase == SIXTEEN_TOUCH_UP)
            endDrag();
        else if (target_.kind == T::kBend)
            bend(ratePad(x * 780 / width_));
        else
            moveBit(x);
        return true;
    }
    constexpr int kRests = 24; // a finger that only rests drifts by a few pixels, and sometimes by twenty
    if (! dragging_ && std::abs(x - startX_) > kRests)
    {
        // Even a finger that has not crossed the drag threshold belongs to the old program.
        dragging_ = true;
        startX_ += x > startX_ ? kRests : -kRests; // a quick one may come as a single move
        slide(target_, x, SIXTEEN_TOUCH_DOWN); // slide checks the program before it begins the gesture
    }
    if (dragging_)
        slide(target_, x, phase);
    if (phase == SIXTEEN_TOUCH_UP)
    {
        dragging_ = down_ = false;
        target_ = {};
    }
    return true;
}

// The big knob goes through the programs.
bool ReEncodeScreen::selectorTurn(int32_t delta)
{
    double v[kValues];
    plugin_.shown(v);
    const double next = std::clamp(v[pProgram] + delta, 0.0, kPrograms - 1.0);
    const bool turned = next != v[pProgram];
    edit(v, pProgram, next);
    return turned;
}

bool ReEncodeScreen::selectorPush()
{
    act({Target::kNext, pReset, 0, {}});
    return true;
}

// ---- The two versions of the extension --------------------------------------------------------------------------

namespace
{
ReEncodeScreen& screenOf(const void* plugin) { return static_cast<ReEncode*>(PluginBase::from(plugin))->screen(); }

bool preferredSize(const void*, uint16_t* w, uint16_t* h)
{
    *w = SIXTEEN_SCREEN_DEFAULT_WIDTH;
    *h = SIXTEEN_SCREEN_DEFAULT_HEIGHT;
    return true;
}
void open2(const void* p, uint16_t w, uint16_t h) { screenOf(p).open(w, h); }
void close2(const void* p) { screenOf(p).close(); }
uint32_t render2(const void* p, const sixteen_screen_surface_t* s, bool full, sixteen_screen_rect_t* dirty, uint32_t most)
{
    if (! p || ! s || ! s->pixels || (most != 0 && ! dirty))
        return 0;
    Canvas c(s->pixels, s->width, s->height, s->stride);
    return screenOf(p).paint(c, full, dirty, most);
}
bool touch2(const void* p, int32_t phase, int32_t x, int32_t y) { return screenOf(p).touch(phase, x, y); }
bool turn2(const void* p, int32_t delta) { return screenOf(p).selectorTurn(delta); }
bool push2(const void* p) { return screenOf(p).selectorPush(); }

void open1(const void* p) { screenOf(p).open(SIXTEEN_SCREEN_V1_WIDTH, SIXTEEN_SCREEN_V1_HEIGHT); }
bool render1(const void* p, const sixteen_screen_surface_v1_t* s, bool full)
{
    if (! p || ! s || ! s->pixels)
        return false;
    Canvas c(s->pixels, s->width, s->height, s->stride);
    sixteen_screen_rect_t dirty[SIXTEEN_SCREEN_MAX_DIRTY];
    return screenOf(p).paint(c, full, dirty, SIXTEEN_SCREEN_MAX_DIRTY) > 0;
}
// The encoders follow the open tab.
bool knobs1(const void* p, uint32_t ids[SIXTEEN_SCREEN_V1_KNOB_COUNT], char tab[SIXTEEN_SCREEN_V1_TAB_NAME_SIZE])
{
    const RemotePage& page = kPageTable[screenOf(p).page()];
    std::copy_n(page.params, SIXTEEN_SCREEN_V1_KNOB_COUNT, ids);
    std::snprintf(tab, SIXTEEN_SCREEN_V1_TAB_NAME_SIZE, "%s", page.name);
    return true;
}
} // namespace

const sixteen_plugin_screen_t ReEncodeScreen::kVersion2 = {
    sizeof(sixteen_plugin_screen_t), SIXTEEN_SCREEN_VERSION, preferredSize, open2, close2, render2, touch2, turn2, push2};
const sixteen_plugin_screen_v1_t ReEncodeScreen::kVersion1 = {open1, close2, render1, touch2, turn2, push2, knobs1};

} // namespace reencode
