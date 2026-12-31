// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// The engine: a memory of 65,536 stereo frames of 12 bits, a clock that steps through it, and a core that turns two
// instructions into what the converter plays at each tick. The first core, CPU, moves the places the memory is read from;
// the others are in cores.cpp. Around it are the analog parts of analog.h.
//
//   input gain > (+ feedback) > [filter IN] > limiter > soft clip > 12 bits > memory and core > hold
//     > [filter OUT] > output gain > soft clip > mix with the input
//                    > [filter FB] > feedback amount, L/R flip, inversion > back to the sum
//
// The analog parts take one stereo frame at a time and run the soft clippers at twice the sample rate. The clock runs free
// of both, at 0 to 352.8 kHz: each tick takes the input where it is at that moment and sets the output from then on. No
// filter keeps the treble out of a slow clock, on purpose.
//
// Everything that is worked out less often than once a frame happens every 16 frames from the last reset, whatever blocks
// the host uses, so the output does not depend on them.
#pragma once

#include "analog.h"
#include "formula.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace reencode
{

// What the thirty-two bits of the instructions work on.
enum CoreKind
{
    kCpu, // the place that is read
    kBit, // the twelve bits of the sound itself
    kSeq, // each digit is what one eighth of the cycle does
    kTap, // each bit is an echo
    kRng, // two oscillators that the sound is multiplied with
    kPit, // two grains that change the pitch
    kVox, // each digit is the shape of a mouth
    kUsr, // a formula
    kCut, // pieces of the cycle in another order, with echoes of their own
    kCores
};
// The operators of the first core. The others have as many, with names and meanings of their own (words.h).
enum OperatorOne
{
    kNop1,
    kAnd,
    kMul,
    kOsc,
    kRnd,
    kOperatorsOne
};
enum OperatorTwo
{
    kNop2,
    kOr,
    kXor,
    kMsk,
    kSub,
    kOperatorsTwo
};
enum Sync
{
    kSyncOff,
    kSyncDotted,
    kSyncTriplet,
    kSyncStraight,
    kSyncs
};
enum Place
{
    kPlaceOff,
    kPlaceIn,
    kPlaceFeedback,
    kPlaceOut,
    kPlaces
};

constexpr int kFrames = 65536; // of the memory
constexpr int kBinFrames = 512, kBins = kFrames / kBinFrames;
constexpr int kTape = 1 << 19; // frames of the clear memory of CUT: 11.9 seconds at 44.1 kHz
constexpr int kTapeBin = 1024, kTapeBins = kTape / kTapeBin;
constexpr int kChunk = 16;
constexpr float kFullScale = 2047.0f;
constexpr float kSilent = 1.0e-6f; // -120 dB: an input below it does not keep the engine awake, nor wake it
constexpr double kFastestClock = 352800.0;
constexpr int kCycles = 7;
extern const float kCycleBeats[kCycles]; // 8/1 .. 1/8, in quarter notes
constexpr int kEchoes = 15;
extern const double kEchoBeats[kEchoes]; // none, 1/32 .. 1/1, in quarter notes
extern const double kEchoBeside[kEchoes]; // what part of that the other side has with FLIP, so that both are on the grid

struct Controls
{
    int core = kCpu;
    int one = kNop1, two = kNop2;
    int high1 = 0, low1 = 0, high2 = 0, low2 = 0; // 0 .. 255
    float freq = 0.5f; // the knob, 0 .. 1
    int sync = kSyncOff, cycle = 3;
    bool reverse = false, protect = false;
    float input = 0.0f, output = 0.0f; // the knobs, -1 .. 1
    bool limiter = false;
    float filter = 0.0f; // the knob: below 0 low-pass, above high-pass
    int place = kPlaceOut;
    float feedback = 0.0f; // 1 = 100 %
    bool flip = false, invert = false;
    float mix = 1.0f;
    float duck = 0.0f; // maximum reduction of the wet return, or of the echoes in CUT
    int echo = 0;        // CUT: how late its echoes are, one of kEchoBeats
    float fall = 0.0f;   // CUT: above 0 a repeated piece fades away, below it comes up
    float splice = 0.0f; // CUT: how softly one piece goes over into the next
    float bass = 0.0f;   // what is below this corner goes past all of it
    float smooth = 0.0f; // filters that follow the clock, before the memory and behind it
    float mutate = 0.0f; // CUT: how many of its steps do something else
    bool clear = false;  // CUT: with the memory of clear.cpp in place of the one of 12 bits
    int bits = 16;       // 1 .. 15: only so many, wherever the filter is. 16: all of them
    float rate = 1.0f;   // the knob: how often a second the sound is taken, likewise. 1: always
};

// The laws of the knobs, which the panel and the parameter texts share.
double clockHertz(double knob);              // 0 .. 1: up to the middle straight to 44.1 kHz, then three octaves
double clockKnob(double hertz);
double levelDecibels(double knob);           // -1 .. 1: 54 dB times the square
double levelKnob(double decibels);
double filterHertz(double knob);             // the sign of the knob says which kind
constexpr float kFilterDead = 0.004f;        // nearer to the middle than this is off
uint32_t delayTicks(int eightBits);          // the exponential scale of SUB, MSK, OSC and RND, 0 .. 65535
uint32_t rateTicks(int sevenBits);           // the same for rates, 0 .. 32768
double bassHertz(double knob);               // 0 .. 1: 40 .. 400 Hz
double spliceSeconds(double knob);           // 0 .. 1: up to 16 ms, finest at the start
double rateHertz(double knob);               // 0 .. 1: 300 Hz .. 22 kHz, and 0 at the end: the sound is taken as it comes
// What the instructions of CUT do to one piece of the cycle, for the sound and for the picture.
struct Cutting
{
    uint32_t first = 0, second = 0; // the two operands: where and what repeats, what trades places and which eighths are silent
    int every = 0, motion = 0;      // the two operators
    bool reverse = false;
    float fall = 0.0f;
    float mutate = 0.0f; // how many steps do something else, 0 .. 1
};
// How a piece is played. The operator has the first five. The others are the lowest two bits of what trades places, which
// go before the operator: 1 slow, 2 fast, 3 scratch.
enum Motion { kForwards, kBackwards, kHalf, kDouble, kStop, kSlow, kFast, kScratch, kMotions };
// The lowest two bits of what repeats: that many of its smallest parts make one loop, however long the row of steps is.
constexpr int kOdd[4] = {0, 3, 5, 7};
inline int motionOf(int op, uint32_t second) { return second >> 8 & 3 ? kSlow - 1 + static_cast<int>(second >> 8 & 3) : op; }
struct Piece
{
    uint32_t at = 0;     // the tick at which it begins, 0 .. 65535
    uint32_t ticks = 1;  // how long it is
    uint32_t place = 0;  // of the memory, where it begins, in sixteenths
    int32_t speed = 16;  // sixteenths of a place for each tick
    uint32_t stops = 0;  // it slows down to a stop within 2 to the power of this many ticks. 0: it does not
    uint32_t turns = 0;  // likewise: it slows down, turns round in the middle and comes back
    float gain = 1.0f;
    bool cut = false;
};
Piece pieceAt(const Cutting& c, uint32_t at, uint32_t cycle);
uint32_t placeIn(const Piece& p, uint32_t at); // what it reads at a tick, in sixteenths of a place
uint32_t ringRate(int high);                 // of the RNG core: 2^32 to a turn. Four turns in a cycle, and a semitone more for each step
double syncedBeats(int sync, int cycle);     // the length of the memory in quarter notes

// How late the output is behind the input, in frames, beside what the half-band filters do and with a clock too fast to
// add to it. Measured.
constexpr float kWetDelay = 0.55f;

// The memory: left in the lower half of each word, right in the upper. One frame more than it has places: the first again
// behind the last, for reading between two.
//
// The main thread makes and deletes it, and may read it at any time. The audio thread writes to the one it plays.
struct Memory
{
    uint32_t frames[kFrames + 1];
    uint16_t loud[kBins];             // the largest sample in each stretch
    std::atomic<bool> stale[kBins]{}; // stretches that RESET emptied and nobody has cleared yet
    // The clear memory (clear.cpp), at 16 bits with 16384 for full scale, and the cycle in it that is held, or would be if
    // it were held now: where it begins, how long it is (0: nothing yet) and its place in the cycle, 2^32 to a turn.
    uint32_t tape[kTape];
    uint16_t tapeLoud[kBins];
    std::atomic<bool> tapeStale[kTapeBins]{};
    std::atomic<uint32_t> loopFrom{0}, loopLong{0}, loopPhase{0};
    std::atomic<bool> tapeLeads{false}; // which of the two holds the sound
    std::atomic<uint32_t> edition{0}; // odd while the audio thread may write to it, and never the same again
    const uint32_t number = ++made;   // no two have the same
    // For the history of the main thread: which step a memory that comes back belongs to, and whether it was ever played.
    uint32_t ticket = 0;
    bool played = true;
    Memory* next = nullptr;
    void measure();                   // sets the frame behind the last one, and loud
    // [main] Copies the kFrames frames. False where the audio thread may have written meanwhile: the copy is then a mix of
    // older and newer sound.
    bool read(uint32_t* to) const;
    // [main] The same for the loop in the clear memory: loopLong frames of it. measureTape() is for one that was put there.
    bool readLoop(std::vector<uint32_t>& to, uint32_t& phase) const;
    void measureTape();

  private:
    static std::atomic<uint32_t> made;
};

class Engine
{
  public:
    // What the panel shows. Written by the audio thread, read by any.
    struct View
    {
        std::atomic<uint32_t> write{0};                                 // the last place written, 0 .. 65535
        std::atomic<uint32_t> readLeft{0}, readRight{0};                // the last ones read, in sixteenths of a place
        std::atomic<uint32_t> cycle{0};                                 // how often the clock went round
        std::atomic<uint16_t> lamps[2]{};                               // sixteen for each instruction
        std::atomic<uint32_t> bounced{0};                               // places of the memory still to record, 0: none
        std::atomic<uint8_t> bins[kBins]{}; // how loud each stretch of the memory is
        std::atomic<float> input{0}, output{0}, gain{1}; // peaks before the clippers since the last look, limiter
        std::atomic<float> clock{0};
        std::atomic<bool> heard{false}, following{false};
        std::atomic<uint32_t> chunks{0}; // of 16 frames so far
    };

    Controls controls;
    bool init(double sampleRate); // [main] false: no memory left
    void reset();                 // [audio] as after init
    void update();                // [audio] after a change of the controls
    void restart(bool empty);     // [audio] RESET: back to the start, and the memory emptied unless it is protected
    void transpose(double semitones);
    // [main] Momentary performance control, like a held note. Never written into a program. 0: the clock runs down within
    // half a second. While it is bent, CUT plays what it holds and records nothing: all of the loop bends.
    void bendClock(float rate) { bendTarget_.store(rate, std::memory_order_relaxed); }
    const char* formula(const char* text) { groupOf_ = ~0u; return formula_.compile(text); } // [audio] of the USR core
    void song(double beat, double perFrame, bool playing); // where the next frame is in the song, in quarter notes
    void showClock(); // [audio] in view(), as it will be: for controls that change while nothing plays
    // Any number of frames. Input and output may be the same buffers.
    void process(const float* inL, const float* inR, float* outL, float* outR, int n);
    // Silent until there is a sound at the input again. A recording that has begun goes on to its end, whatever it hears.
    bool resting() const { return rested_ >= 12 && (! shadow_ || shadowLeft_ == shadowAll_); }
    bool atChunk() const { return left_ == 0; }
    int untilChunk() const { return left_ ? left_ : kChunk; }
    uint32_t tail() const { return tail_.load(std::memory_order_relaxed); } // in frames, INT32_MAX without an end [any]
    View& view() { return view_; }
    const View& view() const { return view_; }

    // [audio], or [main] while nothing runs. Puts a memory, measured, in place of the one there is, and returns that for the
    // main thread to delete. The controls and update() have to follow before the next process().
    Memory* exchange(Memory* fresh);
    // [audio] Records what the converter plays into this memory, one cycle of it. bounced() says when that is done; then
    // bouncedInto() goes to exchange(). Null, or any other memory, ends one that is under way.
    void bounce(Memory* into);
    bool clear() const { return clear_; } // [audio] whether the clear memory plays
    bool bouncing() const { return shadow_ != nullptr; }
    bool bounced() const { return shadow_ && shadowLeft_ == 0; }
    Memory* bouncedInto();
    // [audio] What the main thread is to keep or to delete, and [main] all of that, as a list.
    void giveBack(Memory* m, uint32_t ticket, bool played);
    Memory* returned() { return returned_.exchange(nullptr, std::memory_order_acquire); }
    const Memory* memory() const { return shared_.load(std::memory_order_acquire); } // [any] null before init()
    Engine() = default;
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    ~Engine();

  private:
    using Ticks = void (*)(Engine&, const float*, float*, int);
    template <class Core> static void run(Engine& e, const float* line, float* out, int halves); // tick.h
    template <class Core, bool writes> static void passes(Engine& e, const float* line, float* out, int halves);
    template <class Core> static void passesOther(Engine& e, const float* line, float* out);
    template <int one, int two> struct Cpu;
    template <int one> static Ticks pick(int two);
    struct Cores;    // the others (cores.cpp)
    void setCore();  // after a change of the controls
    void startCore(); // from the beginning
    void anchorCore(uint64_t ticks);
    void newGrain(int which, uint32_t k);
    void newStep(uint32_t step);
    void newGroup(uint32_t at);
    void voice(float* f);
    void mouth();
    void record(uint32_t at, const float* now);
    void restartBounce();
    bool steady(uint32_t c, uint32_t n) const;
    void chunk();
    void clock();
    double fastest() const { return kFastestClock * (0.5 / static_cast<double>(rate2_)); }
    double synced(double& beats) const;
    double freely(float knob) const;
    void estimateTail();
    void frames(const float* inL, const float* inR, float* outL, float* outR, int n);
    struct Glide;
    void play(const float* line, float* played, int n);
    void inside(const float* in, float* wet, int n, int place);
    void around(const float* in, float* wet, int n, int place, bool looping);
    void outside(float* wet, int n);
    void enterBin(uint32_t bin, uint32_t at);
    void leaveBin();
    void clearBin(uint32_t bin);
    void newRandom(uint32_t k);
    void adopt();
    void quietLoop();
    void willWrite();
    void wroteLast();
    void holdOrWrite();
    void anchor(int32_t cycles);

    Memory* memory_ = nullptr;
    std::atomic<const Memory*> shared_{nullptr}; // the same, for the main thread
    int staleCount_ = 0, sweep_ = 0;
    int loudCount_ = 0;
    uint32_t bin_ = kBins;
    uint32_t binFrom_ = 0, last_ = 0; // where the clock entered it, and the last tick
    alignas(16) int32_t peak_[4] = {};

    // The clock: 16 bits of place and 48 below it.
    uint64_t phase_ = 0, step_ = 0;
    bool usual_ = false; // what goes on in frames(): forwards, nothing to clear and no bounce
    float perTick_ = 0.0f; // half frames
    double speed_ = -1.0;  // ticks in half a frame that step_ stands for
    double evenSpeed_ = -1.0; // the same without catch-up jitter, for tail estimates
    uint64_t lfo_ = 0;     // OSC and RND: 2^20 to a swing or to a new random place
    uint32_t cycle_ = 0;   // how often the clock went round
    uint32_t random_ = 0;
    bool randomSet_ = false;
    int32_t from_[2] = {}, way_[2] = {};
    double ratio_ = 1.0;
    std::atomic<float> bendTarget_{1.0f};
    float bend_ = 1.0f;
    // Ease out the discontinuity when the song takes the clock back.
    float lastWet_[2] = {}, joinFrom_[2] = {};
    static constexpr int kJoin = 64;
    int join_ = 0;
    double beat_ = 0.0, perFrame_ = 2.0 / 44100.0; // 120 to the minute until the host says
    bool playing_ = false, following_ = false, reversed_ = false;

    // The instructions, ready to use
    Ticks ticks_ = nullptr;
    uint32_t mask1_ = 0, rate_ = 0, depth_ = 0, multiply_ = 0;
    uint32_t mask2_ = 0, back_[2] = {}, steps_ = 0;
    bool negative_ = false, wide_ = false, half_ = false, writing_ = true;
    bool seam_ = false; // to be mended, before the next tick
    uint32_t seamAt_ = 0;

    // The other cores. Turns: 32 bits for how often and 32 for how far, of an oscillator or of a grain.
    int coreOf_ = kCpu;
    uint32_t words_[2] = {};
    uint64_t turns_[2] = {}, turnRate_[2] = {};
    uint32_t away_[2] = {};             // BIT: how far behind the clock each side is read
    uint32_t stepOf_ = ~0u, bitMask_ = 0;
    int doing_ = 0;                     // SEQ: what this eighth does
    int tapCount_[2] = {};
    uint32_t taps_[2][16] = {};
    bool room_[2] = {};
    float tapGain_[2] = {}, loopScale_ = 1.0f;
    float depthOf_[2] = {}, sampled_[2] = {}; // RNG
    // What is worked out once for a step, a grain or a group of ticks is kept with its number, which has 31 bits: none is ~0.
    static constexpr uint32_t kKnown = 0x7fffffff;
    uint32_t sampledOf_ = ~0u;
    uint32_t grainOf_[2] = {~0u, ~0u};  // PIT
    alignas(16) float grainFrom_[2][2] = {}, grainWay_[2][2] = {};
    float grainLong_ = 2048.0f, tune_[2] = {};
    float grainBack_[2] = {}, grainSpread_ = 0.0f, duo_ = 0.0f;
    Formula formula_;                   // USR
    uint32_t groupOf_ = ~0u;
    uint32_t group_[Formula::kLanes] = {};
    alignas(16) float source_[2] = {};
    bool speaks_ = false, follows_ = false; // VOX, and what else needs to know how loud it is
    float level_[2] = {}, attack_ = 0.0f, release_ = 0.0f;
    float formant_[3] = {}, narrow_[3] = {}, loud_[3] = {}; // how the mouth stands now
    alignas(16) float speak_[4][8] = {}, spoken_[2][8] = {}; // the same, ready for both sides, and what still rings
    uint32_t buzz_ = 0, buzzStep_ = 0, hiss_ = 1;
    uint64_t spokenAt_ = 0;

    // A bounce under way
    Memory* shadow_ = nullptr;
    int shadowLeft_ = 0, shadowAll_ = kFrames;
    uint32_t shadowTurn_ = 0; // clear.cpp: 2^32 to a cycle
    uint32_t shadowBin_ = kBins, shadowMost_ = 0;
    std::atomic<Memory*> returned_{nullptr};

    // CUT: the piece that plays, the one that is on its way in, and the one that is on its way out after an edit or a jump
    Cutting cutting_;
    Piece piece_, coming_, leaving_;
    bool cutStale_ = true, joined_ = false;
    uint32_t spliceTicks_ = 0, fade_ = 0, leave_ = 0, leaveOf_ = 1;
    float fadeStep_ = 0.0f;
    // Its echoes. The time goes to a new one like the head of a tape machine, 11 bits below the sixteenths.
    double beats_ = 4.0;     // in the memory, by the song's clock
    float echoTicks_ = 0.0f; // how late the echoes will be
    uint32_t echoAt_ = 0, echoTo_ = 0, besideAt_ = 0, besideTo_ = 0; // the second pair is for the right
    float echoLow_ = 0.0f, echoHigh_ = 1.0f, echoLevel_ = 0.0f, echoStep_ = 0.0f;
    alignas(16) float echo_[4] = {}; // what the two filters hold
    uint32_t opening_ = 0, openingOf_ = 1; // ticks until new sound has faded in after PROTECT
    void heal();

    // The clear memory (clear.cpp). A head is where something is read, with 32 bits below the frame, and how fast it goes.
    struct Head
    {
        int64_t x = 0, step = int64_t(1) << 32, bend = 0;
        float gain = 1.0f;
    };
    bool clear_ = false;       // it plays, and not the other one
    bool carry_ = false;       // some stretches of the one that plays are still in the other
    bool heldNow_ = false;     // it goes round, and nothing is written
    bool varied_ = false;      // the clock is bent
    bool anew_ = true;         // there is nothing to fade from
    int tapeStale_ = 0;
    uint32_t carrySize_ = 0; // how many frames of the clear memory come from the other one
    uint32_t ringBase_ = 0, ringSize_ = kTape, head_ = 0; // the ring in the memory, and the next frame of it to be written
    uint64_t ringPhase_ = 0;   // the place in the cycle of its first frame, while it goes round
    int64_t loopStep_ = int64_t(1) << 32;
    double baseSpeed_ = -1.0, cycleFrames_ = 88200.0, realFrames_ = 88200.0, perPhase_ = 0.0;
    Head now_, next_, nextStart_, old_;
    uint32_t pieceCycle_ = 0, spliceFrames_ = 0;
    int until_ = 1, fadeOf_ = 0, fadeOut_ = 0, fadeOutOf_ = 1;
    bool prepared_ = false, softly_ = false, binWhole_ = false;
    int64_t echoFar_[2] = {}, echoGoal_[2] = {};
    float echoThin_ = 0.0f;
    alignas(8) float lastEcho_[2] = {}, leapBy_[2] = {};
    static constexpr int kLeap = 64;
    int leap_ = 0;
    uint32_t tapeOpening_ = 0, tapeOpeningOf_ = 1, sinceLoud_ = 0;
    Crush crush_, crushTicks_;
    int dirtAt_ = kPlaceOff; // where they are
    bool wantsClear() const { return controls.core == kCut && controls.clear; }
    bool held() const { return controls.protect || (varied_ && controls.core == kCut); }
    void freshTape(uint32_t bin);
    void readyTape(uint32_t from, uint32_t frames);
    void emptyTape();
    int64_t inRing(int64_t x) const;
    int64_t placeInLoop(uint64_t phase) const;
    void showLoop();
    void holdTape();
    void letGoTape();
    void turnLoop();
    void leaveTapeBin(bool whole);
    void changeMemory();
    void carried();
    void carryBin(uint32_t bin);
    void adoptLoudness();
    void hear(Head& h, float* to, int n);
    Head headOf(const Piece& p, int32_t in, uint32_t head) const;
    bool goesOn(const Head& a, const Head& b) const;
    int32_t framesTo(uint32_t tick, uint32_t most) const;
    void beginPiece(Piece p, uint32_t cycle);
    void prepare(uint32_t head);
    void cuts(float* wet, int n, uint32_t head);
    int together(int n);
    void echoesTo(float* y, int n);
    void writeTape(const float* x, int n);
    void framesClear(const float* inL, const float* inR, float* outL, float* outR, int n);
    void coarse(float* x, int n);
    void recordClear(const float* wet, int n);
    void followClear();
    bool gather(const float* inL, const float* inR, float* in, float* bass, int n);
    void join(float* wet, int n);
    void giveOut(float* wet, const float* bass, float* outL, float* outR, int n);
    bool turned() const { return controls.reverse && controls.core != kCut; } // CUT turns its pieces, not the clock

    // The analog side
    float rate2_ = 44100.0f, glide_ = 1.0f;
    HalfBand up1_, down1_, up2_, down2_;
    SoftClip clip1_, clip2_;
    Lift lift1_, lift2_;
    Trim trim_;
    Limiter limiter_;
    Filter filter_, before_, behind_;
    Split split_;
    float knobBass_ = 0.0f, setBass_ = -1.0f, split1_ = 0.0f, splitStep_ = 0.0f; // the last two: how much of it is split
    float smoothAt_ = 0.0f, knobSmooth_ = 0.0f; // the corner of the last two, 0: they are out of the way
    float echoOf_[2] = {-1.0f, 0.0f}; // the clock and the knob that its filters were made for
    void follow();
    alignas(16) float back2_[2] = {}, dc_[2] = {};
    float dcStep_ = 0.0f;
    float duckAttack_ = 0.0f, duckRelease_ = 0.0f;
    float duckPeak_ = 0.0f, duckAmount_ = 0.0f, duckStep_ = 0.0f;
    alignas(16) float analog_[2] = {}, held_[2] = {};
    alignas(16) float meterIn_[4] = {}, meterOut_[4] = {};

    // What glides, with its way in each frame of this chunk
    enum Gliding { kGain, kOut, kFeed, kMix, kLate };
    alignas(16) float at_[8] = {}, pace_[8] = {};
    void aim(Gliding what, float target)
    {
        float &at = at_[what], &pace = pace_[what];
        if (jump_)
            at = target;
        pace = (target - at) * glide_ * (1.0f / kChunk);
        // Near enough, before the steps get so small that adding one changes nothing
        if (absOf(target - at) < 1.0e-6f + 1.0e-4f * absOf(target))
        {
            at = target;
            pace = 0.0f;
        }
    }
    float knobFreq_ = 0.5f, knobFilter_ = 0.0f, setFilter_ = 9.0f;
    int setPlace_ = kPlaceOff;
    bool jump_ = true;

    // The dry sound waits for the other one.
    static constexpr int kDry = 128;
    alignas(16) float dry_[2 * kDry] = {};
    uint32_t dryAt_ = 0;
    alignas(16) float delayed_[2] = {};
    SameTurn turn_;

    int left_ = 0;
    float loudest_ = 0.0f, loudIn_ = 0.0f; // of the output and the input in this chunk
    bool hush_ = false;                    // the input was silent in the last one
    int rested_ = 0;
    float rounds_ = 1.0f, roundsOf_ = 0.0f, endlessFrom_ = 0.0f; // through the memory until 70 dB are gone, with this feedback
    std::atomic<uint32_t> tail_{0};
    View view_;
};

} // namespace reencode
