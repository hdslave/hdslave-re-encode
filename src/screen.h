// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// The plug-in's page, in letters and blocks of one size. PLAY has the eight steps of the cycle as they will sound and four
// rows of keys for what happens to them. SOUND is the way of the sound, CLOCK the clock and BANK the thirty programs. CODE has
// the two instructions bit by bit, and beside it is TTY, a console with keys of its own.
#pragma once

#include "canvas.h"
#include "console.h"
#include "params.h"

#include <sixteen/screen-v1.h>
#include <sixteen/screen.h>

#include <string>
#include <vector>

namespace reencode
{

class ReEncode;

class ReEncodeScreen
{
  public:
    explicit ReEncodeScreen(ReEncode& plugin) : plugin_(plugin), console_(plugin) {}
    void open(int width, int height);
    void close();
    uint32_t paint(Canvas& c, bool full, sixteen_screen_rect_t* dirty, uint32_t most);
    bool touch(int32_t phase, int32_t x, int32_t y);
    bool selectorTurn(int32_t delta);
    bool selectorPush();
    int page() const { return page_; } // of the encoders
    void bounced(); // a recording took the memory's place

    static const sixteen_plugin_screen_t kVersion2;
    static const sixteen_plugin_screen_v1_t kVersion1;

  private:
    enum Tab
    {
        kPlay = kPagePlay,
        kSignal = kPageSound,
        kClock = kPageClock,
        kBank = kPageBank,
        kCode = kPageCode,
        kTty // half of the key of CODE
    };
    enum Over // what lies over the page of a tab
    {
        kNothing,
        kCoreList, // over CODE
        kFiles     // over BANK
    };
    enum Panel
    {
        kStatus,
        kStrip,
        kMiddle,
        kLive1, // what moves on it: drawn over kMiddle, whose ground it paints itself
        kLive2,
        kLive3,
        kBar,
        kTabBar,
        kPanels
    };
    static constexpr int kStripBins = 128;
    // Everything the picture depends on. What a panel shows is compared with what it showed.
    struct Look
    {
        double v[kValues];
        uint8_t tab, over, bank, file, keys, bends, clipIn, clipOut;
        uint16_t actions;
        int16_t write, left, right; // columns of the strip
        int16_t in, out, gain;      // meters, in pixels
        int16_t bend;               // held clock pad, -1 for none
        int16_t bounce;             // per cent, -1: none
        uint16_t lamps[2];
        float hertz;
        uint32_t names, console, cycle;
        uint8_t bins[kStripBins];
    };
    struct Target
    {
        enum Kind : uint8_t
        {
            kNone,
            kKnob,   // one parameter, by how far the finger moves
            kSlide,  // one parameter, by place
            kBend,   // the strip bends the clock while held
            kBit,    // flips the bit `value` of the byte `param`
            kDigit, // cycle one four-bit step without touching its neighbour
            kNext,   // the next choice
            kStep,   // of PLAY: as it is, cut, silent
            kPart,   // of PLAY: flips the bit `value` of the byte `param`
            kOdd,    // of PLAY: the next odd number of those
            kMove,   // of PLAY: how the pieces are played
            kBends,  // of PLAY: the steps are the clock's speeds, or steps again
            kChoose, // sets `param` to `value`
            kAct,
            kTab,
            kOpen, // or closes: what lies over the page
            kCore,
            kShowBank,
            kFile,
            kPaper, // another page of files
            kFormula,
            kKey, // of the console
            kKeys // shows or hides them
        } kind = kNone;
        int param = -1, value = 0;
        Rect area;
    };

    Look look();
    bool differs(int panel, const Look& a, const Look& b) const;
    Rect area(int panel) const; // empty when it is not there
    void draw(Canvas& c, int panel, const Look& v);
    void drawStatus(Canvas& c, const Look& v);
    void drawStrip(Canvas& c, const Look& v);
    void drawSteps(Canvas& c, const Look& v);
    void drawPlay(Canvas& c, const Look& v);
    void drawInstruction(Canvas& c, int slot, const Look& v);
    void drawLamps(Canvas& c, int slot, const Look& v);
    void drawCores(Canvas& c, const Look& v);
    void drawClock(Canvas& c, const Look& v);
    void drawSignal(Canvas& c, const Look& v);
    void drawBank(Canvas& c, const Look& v);
    void drawFiles(Canvas& c, const Look& v);
    void drawLines(Canvas& c);
    void drawKeys(Canvas& c);
    void drawBar(Canvas& c, const Look& v);
    void drawTabs(Canvas& c, const Look& v);
    Target hit(int x, int y) const;
    Target hitBar(int x) const;
    Target hitPlay(int x, int y) const;
    void cut(const Target& t);
    void act(const Target& t);
    void bend(int pad);
    void moveBit(int x);
    void startFrom(int x); // a knob that is dragged
    void slide(const Target& t, int x, int phase);
    void edit(const double* shown, int param, double value); // one step for undo
    void endDrag();
    void turnTo(int tab, int over = kNothing);

    // The picture is laid out for 780 x 285 and stretched to whatever the host gives.
    Rect at(int x, int y, int w, int h) const;

    ReEncode& plugin_;
    Console console_;
    int width_ = 780, height_ = 285;
    static_assert(kPanels <= SIXTEEN_SCREEN_MAX_DIRTY, "each panel is a rectangle of its own");
    bool valid_ = false;
    Look shown_ = {};
    int tab_ = kPlay, over_ = kNothing;
    int page_ = kPagePlay; // of the encoders: that of the tab, or of the one before when it has none
    int bank_ = 0, bankOf_ = -1; // the ten that are shown, and the program they were chosen for
    int file_ = 0;               // the first of the files that are shown
    std::vector<std::string> files_;
    std::string note_; // why a file was refused
    uint32_t notes_ = 0;
    bool keys_ = true;
    float in_ = 0.0f, out_ = 0.0f; // the meters fall slowly
    int clipIn_ = 0, clipOut_ = 0; // pictures left for which the clip lamps stay on
    bool falling_ = false;           // meters or lamps are lit

    // The finger
    Target target_;
    bool down_ = false, dragging_ = false;
    int startX_ = 0;
    int held_ = -1;
    bool bends_ = false; // PLAY shows the clock's speeds where the steps are
    int bitRow_ = 0, bitMask_ = 0, bitWord_ = 0, bitCore_ = 0, bitOp_ = 0;
    double startValue_ = 0.0;
    int startProgram_ = 0;
};

} // namespace reencode
