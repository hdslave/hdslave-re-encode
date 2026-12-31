// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// The plug-in: hands the host's audio, notes, tempo and parameters to the engine, keeps the thirty programs, and saves
// them and a protected memory with the project.
//
// The audio thread owns the programs: it stores the one it leaves and takes the values of the next, so that a program can
// change at any frame, from the host or from a key. The main thread copies them, and hands over whole banks.
//
// It owns the memory that plays, too. A bounce, or a step back over one, puts another in its place; the old one then goes
// to the main thread, which keeps it for UNDO.
#pragma once

#include "banks.h"
#include "dsp/engine.h"
#include "params.h"
#include "plugin_base.h"
#include "programs.h"
#include "screen.h"

#include <sixteen/audio-input.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace reencode
{

class ReEncode final : public PluginBase
{
  public:
    explicit ReEncode(const clap_host_t* host);

    // --- [main] for the panel ---
    Engine::View& view() { return engine_.view(); }
    ReEncodeScreen& screen() { return screen_; }
    // The values with every edit in place that the sound has not taken over yet, a change of the program included.
    void shown(double* values) const;
    // An edit of these values. It goes to their program, wherever the sound is by then, and UNDO will find it.
    void edit(const double* shown, uint32_t index, double value, Gesture gesture);
    const char* nameOf(int program) const { return names_[program]; }
    void screenOpen(bool open);
    void bendClock(float rate)
    {
        engine_.bendClock(rate);
        wake();
        screenChanged();
    }
    void collect(); // the memories that came back
    // What the operators are called now.
    int core() const { return static_cast<int>(value(pCore) + 0.5); }

    struct Moment // of a program, for undo and copy
    {
        int program = -1;
        double value[kProgramValues];
        char name[kNameSize];
    };
    Moment now() const;
    // The program that sounds becomes this one. UNDO will find what it was.
    // From what now() gave: the program may be another one by the time this is called, and must not get these values.
    bool change(const Moment& here, const Moment& to);
    void rename(const char* name);
    void takeCore(int core);                // with two instructions to begin with
    const char* takeFormula(const char* text); // null, or what is wrong
    const char* takeBank(const std::string& name); // likewise

    enum Action
    {
        kCopy,
        kPaste,
        kRandom,     // two other instructions
        kRandomBits, // other operands for the same ones
        kClear,
        kUndo,
        kRedo,
        kBounce, // records what plays as the new memory, and protects it. Again: no longer
        kWipe,   // empties the memory
        kActions
    };
    bool can(Action a, int program) const;
    void press(Action a);
    bool bouncing() const { return bounceTicket_ != 0; }
    bool loadPreset(const char* key);

    static const clap_plugin_note_ports_t kNotePorts;
    static const clap_plugin_tail_t kTail;
    static const clap_plugin_preset_load_t kPresetLoad;
    static const sixteen_plugin_audio_input_t kAudioInput;

  protected:
    bool onActivate(double sampleRate) override;
    void onReset() override;
    clap_process_status onProcess(const clap_process_t* p) override;
    const void* onExtension(const char* id) override;
    void onParamChanged(uint32_t index, double value) override
    {
        apply(index, value);
        screenChanged(); // the block that follows may be silent, and then nothing else asks for a picture
    }
    void onFlushed() override;
    void onBrought(Load& load) override;
    void onLoaded(Load& load) override;
    bool keptElsewhere(int place, uint32_t index, double value) override;
    void onAct(uint32_t what, void* with) override;
    void onActLost(uint32_t what, void* with) override;
    void onMain() override;
    bool textOf(uint32_t index, double value, char* out, uint32_t size) const override;
    bool valueOf(uint32_t index, const char* text, double* value) const override;
    void valuesNow(double* values) const override;
    bool writeMore(const clap_ostream_t* stream) override;
    std::unique_ptr<Load> readMore(const uint8_t* data, size_t size, double* values) override;

  private:
    struct Bank final : Load
    {
        Bank() = default;
        ~Bank() override { delete (taken ? old : memory); }
        double program[kPrograms][kProgramValues];
        Memory* memory = nullptr; // null: the one there is stays
        Memory* old = nullptr;    // what it replaced, once it is
        bool taken = false;
        // [main]
        char name[kPrograms][kNameSize];
        std::vector<uint8_t> packed; // the memory as the state holds it
        bool step = false;           // one of the history: that goes on
    };
    struct State // everything of one moment [main]
    {
        double value[kValues];
        double program[kPrograms][kProgramValues]; // the one that sounds as well
        const Memory* memory;
        bool emptied; // a RESET waits that the memory does not show yet
        void choose(int to);
        void keep();
        void preset(int which);
    };
    // What the screen has the sound do beside its values. Below kPrograms: that preset.
    enum Act : uint32_t
    {
        kActMemory = 100, // with a Memory: play it
        kActBounce,       // with a Memory: record into it
        kActNoBounce
    };
    struct Step : Moment // of the history
    {
        static_assert(kProgramValues < 63, "mask");
        static constexpr uint64_t kNameBit = uint64_t(1) << kProgramValues;
        static constexpr uint64_t kAllMask = (uint64_t(1) << (kProgramValues + 1)) - 1;
        uint64_t mask = 0;              // which values of the program (and its name) this step owns
        double protect = -1.0;          // below 0: it did not change
        uint32_t ticket = 0;            // of the memory that belongs to it, 0: none does
        std::unique_ptr<Memory> memory; // once the sound has given it back
        std::unique_ptr<BankFile> all;  // every program
    };

    void apply(uint32_t index, double value);
    void changeProgram(int to);
    void read(State& s) const;
    static void copyProgram(const State& s, const char (*names)[kNameSize], int program, Moment& m);
    static uint64_t diffMask(const Moment& a, const Moment& b);
    static void trimSteps(std::vector<Step>& list, bool withMemory);
    void put(const Moment& here, const Moment& m, uint64_t mask);
    Step& remember(const Moment& before, bool withMemory = false); // for UNDO, ahead of an edit
    static int latest(const std::vector<Step>& list, int program);
    void goBack(bool undo, const Moment& now);
    void bringAll(const BankFile& bank);
    std::unique_ptr<BankFile> everything() const;
    void playMemory(std::unique_ptr<Memory> memory, Step& before, bool protect);
    bool made_ = false; // the constructor is done
    bool waiting() const; // for a memory to come back
    void tellNames();
    void noted();
    void cancelBounce();
    void finishBounce();
    void compile();
    void takeControls();
    void event(const clap_event_header_t* e, const clap_output_events_t* out);
    struct Held
    {
        int32_t id;
        int16_t port, channel, key;
        float tuning;
    };
    static void sendNoteEnd(const Held& h, uint32_t time, const clap_output_events_t* out);
    void noteOn(int port, int channel, int key, int id, uint32_t time, const clap_output_events_t* out);
    void noteOff(int port, int channel, int key, int id, uint32_t time, const clap_output_events_t* out);
    void tune();
    void settle();
    void packMemory(const Memory& m);

    Engine engine_;
    ReEncodeScreen screen_{*this};
    bool ready_ = false; // [main] the engine has its memory
    double readyRate_ = 0.0;

    // [audio], or [main] while not active or within moment()
    std::atomic<double> bank_[kPrograms][kProgramValues]; // the place of the one that sounds is out of date
    int current_ = 0;
    int resetSeen_ = 0;
    bool changed_ = true; // the engine has to look at its controls
    bool written_ = false; // and at the formula
    // The program that became a bounce, what that changes of it, and WRITE PROTECT, all before
    static constexpr int kBecome = 6, kBecomes[kBecome] = {iCore, iOp1, iOp2, iHigh2, iLow2, iMutate};
    std::atomic<double> bounced_[kBecome + 2]{};

    // [main]
    char names_[kPrograms][kNameSize];
    std::vector<Step> undo_, redo_;
    uint32_t tickets_ = 0, bounceTicket_ = 0;
    int coreTold_ = 0; // the core that the host has the operators' names of
    Moment copied_;
    int turned_ = -1; // the program that a finger's edit was remembered for
    mutable State saving_;             // between valuesNow and writeMore
    std::vector<uint8_t> packed_;      // a memory as the state holds it
    uint32_t packedOf_ = 0, packedAt_ = 0; // its number and edition

    std::atomic<bool> screenOpen_{false};
    std::atomic<bool> noted_{false};

    // [audio]
    const clap_host_tail_t* hostTail_ = nullptr;
    uint32_t tailTold_ = 0;
    static constexpr int kMostHeld = 32;
    Held held_[kMostHeld];
    int heldCount_ = 0;
    float bend_[16] = {};
    bool standing_ = false; // the engine is at rest: it starts afresh at the first frame with a sound
    uint32_t quietBlocks_ = 0, sinceDrawn_ = 0, stillFor_ = 0;
};

} // namespace reencode
