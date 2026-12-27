// SPDX-License-Identifier: MIT
//
// The CLAP plumbing, from the sp16plugins template: the clap_plugin_t itself, parameters (clap.params), the six encoders
// (clap.remote-controls), the audio ports (clap.audio-ports) and the saved state (clap.state). The plug-in derives from
// PluginBase, describes its parameters in a table and writes its sound in onProcess(). Added here: data of any size
// after the parameters in the saved state, the host's sides of clap.state and clap.remote-controls, parameters that the
// sound itself changes (another program, a bit that a key flips), loads that reach the audio thread as one piece, and a
// saved state that is all of one moment.
//
// Threads, as CLAP and SPEC 10 (Threads and lifecycle) have them: [main] is the host's main thread, [audio] its
// audio thread. Code marked [audio] never allocates, locks, waits or touches files.
//
// The audio thread owns the values that the sound goes by (heard()), and everything that depends on them. The main thread
// owns them while the plug-in is not active. Changes get there in three ways:
//   - the host's edits arrive there anyway, as PARAM_VALUE events or by flush;
//   - the screen's edits wait in a queue, in their order, for the next block or flush. The same queue then reports them to
//     the host as output events, so it can record them. Each one knows the place it was made for: the sound may have gone
//     on to another program by then. What a plug-in does beside its parameters (act()) takes its turn in there as well;
//   - a state or a preset is one Load, which the audio thread takes whole.
// value() is what the host and the screen show: the last value that anybody set, which may be a block ahead.
//
// The audio thread makes turn_ odd around every change. That lets the main thread copy all of one moment (moment()), and
// add the edits of its own that are still waiting.
#pragma once

#include <clap/clap.h>
#include <sixteen/screen.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <thread>

namespace reencode
{

// Locale-independent ASCII floating-point parser (accepts '.' or ',' as decimal separator).
bool readNumber(const char* text, double* out, const char** end);

// One parameter, as the host sees it. Projects and presets store the id: never change or reuse one.
struct ParamInfo
{
    clap_id id;
    const char* name;
    double min, max, def;
    uint32_t flags;                                         // CLAP_PARAM_IS_AUTOMATABLE, CLAP_PARAM_IS_STEPPED, ...
    void (*toText)(double value, char* out, uint32_t size); // how the host shows a value; null: a plain number
    bool (*fromText)(const char* text, double* value);      // what the user typed; null: a plain number
};

// One remote-controls page: up to eight parameter ids (CLAP_INVALID_ID for an empty slot). Slots 1 to 6 are the six
// encoders of the unit; hosts MAY put 7 and 8 under SHIFT (SPEC 6, Parameters and the encoders).
struct RemotePage
{
    const char* name;
    clap_id params[CLAP_REMOTE_CONTROLS_COUNT];
};

struct PluginDef
{
    const clap_plugin_descriptor_t* descriptor;
    const ParamInfo* params;
    uint32_t paramCount;
    uint32_t valueCount; // the table goes on after paramCount with values that travel like parameters and no host sees
    const RemotePage* pages;
    uint32_t pageCount;
    bool effect;          // true: a main stereo input as well as the main stereo output (SPEC 3, Audio)
    uint8_t stateVersion; // the first byte of the saved state; raise it when the meaning of a saved value changes
};

constexpr uint32_t kMaxParams = 48; // 64 at most: reports_
constexpr uint32_t kMaxFrames = 64; // the largest block: hosts call activate(rate, 1, 64) (SPEC 3, Audio)

// The number of parameters in a table, for PluginDef::paramCount; a table larger than kMaxParams does not compile.
template <uint32_t N> constexpr uint32_t paramCountOf(const ParamInfo (&)[N])
{
    static_assert(N <= kMaxParams, "raise kMaxParams in plugin_base.h");
    return N;
}

// Lock-free on the unit (ARMv7-A has 64-bit exclusive loads and stores) and on desktop CPUs. If this ever fails,
// store floats instead: a lock here would make the audio thread wait for the main thread.
static_assert(std::atomic<double>::is_always_lock_free, "parameter values must be lock-free atomics");

class PluginBase
{
  public:
    PluginBase(const clap_host_t* host, const PluginDef& def);
    virtual ~PluginBase();
    const clap_plugin_t* clapPlugin() const { return &plugin_; }
    static PluginBase* from(const void* p)
    {
        return static_cast<PluginBase*>(static_cast<const clap_plugin_t*>(p)->plugin_data);
    }

    // Parameters by index into the table, as the host and the screen show them. Any thread.
    double value(uint32_t index) const { return values_[index].load(std::memory_order_relaxed); }
    const ParamInfo& param(uint32_t index) const { return def_.params[index]; }
    int indexOf(clap_id id) const;

    // An edit made on the plug-in's own screen [main]. Wrap a drag in begin ... end so the host records one gesture.
    enum class Gesture
    {
        None,   // update an open drag
        Begin,
        End,
        Single // begin, value and end at once: a button press or a turn of the selector
    };
    // Place: which program the edit is for, in a plug-in that has them.
    void editFromScreen(uint32_t index, double value, Gesture gesture, int place = 0);
    // While one of these lives, edits and acts wait. Then the sound takes all of them in the same block. [main]
    struct Together
    {
        explicit Together(PluginBase& p) : p_(p) { ++p_.together_; }
        ~Together()
        {
            if (--p_.together_ == 0)
                p_.publish();
        }
        Together(const Together&) = delete;
        Together& operator=(const Together&) = delete;
        PluginBase& p_;
    };
    // Whether so many button presses would all find room now. Only a host that no longer asks for them makes that false.
    bool roomFor(uint32_t edits) const;
    void endScreenGesture(uint32_t index); // close without changing the value, e.g. when the screen closes

    // Ask the host to call the screen's render soon (any thread). Coalesced: one request until the next render.
    void screenChanged();
    // render calls this before it reads what it shows [main].
    void screenRendered();
    // Shows a page of encoders on the host's controls [main].
    void suggestPage(uint32_t page);
    // Something that the state holds beside the parameters changed [main].
    void markDirty();
    // Processing must go on, or start again [any].
    void wake();

  protected:
    // ---- What a plug-in fills in ----
    virtual bool onActivate(double sampleRate) { return true; }      // [main]
    virtual void onReset() {}                                        // [audio]
    virtual clap_process_status onProcess(const clap_process_t* p) = 0; // [audio]
    virtual const void* onExtension(const char* id) { return nullptr; }
    // A parameter's value changed (from the host or the main thread). [audio], or [main] while not active.
    virtual void onParamChanged(uint32_t index, double value) {}
    // Changes came outside of any block. The same thread as onParamChanged.
    virtual void onFlushed() {}
    // clap_plugin.on_main_thread, after request_callback(). [main]
    virtual void onMain() {}
    // A text that depends on more than the value. False: the table's functions know it. [main]
    virtual bool textOf(uint32_t index, double value, char* out, uint32_t size) const { return false; }
    virtual bool valueOf(uint32_t index, const char* text, double* value) const { return false; }

    // Everything that a state or a preset brings. A plug-in with more than parameters derives its own from this.
    struct Load
    {
        virtual ~Load() = default;
        double value[kMaxParams] = {}; // of each parameter, by index

      private:
        friend class PluginBase;
        uint32_t generation = 0;
        Load* next = nullptr;
    };
    // Hands a load over, in place of one that the audio thread has not taken yet. [main]
    void bring(std::unique_ptr<Load> load);
    // It is about to be handed over. [main]
    virtual void onBrought(Load& load) {}
    // It is taken. onParamChanged follows for every value that differs. The main thread deletes it later, and may still read
    // what was in it. The same thread as onParamChanged.
    virtual void onLoaded(Load& load) {}

    // An edit of the screen on its way to the sound.
    static constexpr uint16_t kAct = 0xffff; // beside the types of CLAP events
    struct ScreenEdit
    {
        double value;
        uint32_t index; // of the parameter, or what act() was given
        uint16_t type;  // CLAP_EVENT_PARAM_VALUE, ..._GESTURE_BEGIN, ..._GESTURE_END or kAct
        int16_t place;
        uint32_t loadGeneration;
        uint32_t hostRevision;
        bool holds; // [audio] the sound took this value over
        void* with; // what act() was given beside it
    };
    // An edit arrives. When it is for another place than the one that sounds, keep it there and return true: the parameter
    // then stays as it is. [audio], or [main] while not active
    virtual bool keptElsewhere(int place, uint32_t index, double value) { return false; }
    // Something of the plug-in's own, in its turn among the edits: onAct(what) follows where they are taken over. First
    // roomFor(1) while active, then show() for each value that it changes; the host has to read them after it. [main]
    void act(uint32_t what, void* with = nullptr);
    void show(uint32_t index, double value) { values_[index].store(clamp(index, value), std::memory_order_relaxed); }
    virtual void onAct(uint32_t what, void* with) {} // with takeOver() for the same values, the thread of onParamChanged
    virtual void onActLost(uint32_t what, void* with) {} // a load came first, the same thread
    void takeOver(uint32_t index, double value);

    // A saved state. First valuesNow() gives the parameters of one moment, then writeMore() what belongs to them. readMore()
    // makes a load of what writeMore() wrote and leaves everything else alone; it returns null for damaged data. [main]
    virtual void valuesNow(double* values) const;
    virtual bool writeMore(const clap_ostream_t* stream) { return true; }
    virtual std::unique_ptr<Load> readMore(const uint8_t* data, size_t size, const double* values)
    {
        return size == 0 ? std::make_unique<Load>() : nullptr;
    }
    // Calls read(load) until nothing has changed while it ran. load is what the audio thread has not taken yet, or null when
    // heard() and what the plug-in keeps for itself hold. Then calls edit(e, current) for each value and each act() of the
    // screen that still waits, in their order. Not current: the host has set that parameter since, wherever it sounds. [main]
    template <class Read, class Edit> void moment(Read&& read, Edit&& edit) const;

    static constexpr size_t kLargestState = 24u << 20;
    static bool writeAll(const clap_ostream_t* stream, const void* data, size_t size);

    // ---- Helpers for onProcess ----
    // Handles a CLAP_EVENT_PARAM_VALUE (returns true); any other event returns false. [audio]
    bool paramEvent(const clap_event_header_t* e);
    // Runs render(from, to) for each stretch of frames between events and handle(event) for each event at its frame,
    // in time order. This is how a plug-in times everything by frames rather than by blocks. [audio]
    template <class Render, class Handle> static void slices(const clap_process_t* p, Render&& render, Handle&& handle);

    // A value that the sound itself changes: the host gets it as an output event that it does not record. [audio], or
    // [main] while not active.
    void setFromSound(uint32_t index, double value);
    // The value that the sound goes by. [audio], or [main] within moment() or while not active.
    double heard(uint32_t index) const { return heard_[index].load(std::memory_order_relaxed); }

    const clap_host_t* host_;
    const clap_host_params_t* hostParams_ = nullptr;
    const clap_host_preset_load_t* hostPresetLoad_ = nullptr;
    const sixteen_host_screen_t* hostScreen_ = nullptr;
    const clap_host_state_t* hostState_ = nullptr;
    const clap_host_remote_controls_t* hostPages_ = nullptr;
    double sampleRate_ = 44100;
    bool active_ = false; // between activate and deactivate [main]

  private:
    void syncParams();                                    // [audio] takes what the main thread brought and edited
    void takeLoad();
    void set(uint32_t index, double value);
    uint64_t named(const clap_input_events_t* in) const; // a bit for each parameter that these events set
    bool sendScreenEdits(uint64_t named, const clap_output_events_t* out);
    bool sendReports(uint64_t named, const clap_output_events_t* out); // what setFromSound changed
    bool untold() const; // something waits for the host
    void requestScreenFlush(); // [main]
    uint32_t freeSlots() const; // [main] of the queue
    void publish();             // [main]
    void setFromHost(uint32_t index, double value);
    double clamp(uint32_t index, double value) const;
    bool saveState(const clap_ostream_t* stream);
    bool loadState(const clap_istream_t* stream);

  protected:
    // Around every change of what the audio thread owns.
    struct Turn
    {
        explicit Turn(PluginBase& p) : p_(p)
        {
            if (p_.changing_++ != 0)
                return;
            p_.turn_.store(p_.turn_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_release);
        }
        ~Turn()
        {
            if (--p_.changing_ == 0)
                p_.turn_.store(p_.turn_.load(std::memory_order_relaxed) + 1, std::memory_order_release);
        }
        Turn(const Turn&) = delete;
        Turn& operator=(const Turn&) = delete;
        PluginBase& p_;
    };

    // [main] What bring() brought, until the sound has it.
    const Load* untaken() const { return brought_.load(std::memory_order_acquire); }

  private:
    std::atomic<uint32_t> turn_{0};
    int changing_ = 0; // [audio] turns within turns

    // The screen's edits on their way to the sound and to the host: a ring with one producer (main), whose two readers are
    // both on the audio thread. There is one slot per output event, so a drain that stops part-way resumes exactly where
    // the host stopped accepting events.
    static constexpr uint32_t kQueueSize = 512;
    ScreenEdit queue_[kQueueSize];
    std::atomic<uint32_t> queueWrite_{0}, queueRead_{0}; // read: reported to the host
    std::atomic<uint32_t> queueHeard_{0};                // and taken over by the sound
    std::atomic<Load*> brought_{nullptr}, taken_{nullptr}; // to the audio thread, and back to be deleted
    std::atomic<uint32_t> loadGeneration_{0};              // of the last load
    uint32_t loadSeen_ = 0;                                // [audio] of the last one taken
    uint64_t reports_ = 0;                                 // [audio] a bit for each parameter that setFromSound changed
    uint64_t mentioned_ = 0; // [audio] and for each that an event has named since the last load, from here or from the host
    std::atomic<bool> refused_{false};                     // the host took not all reports from a flush
    std::atomic<uint32_t> hostRevision_[kMaxParams]{};
    bool screenGestureOpen_[kMaxParams]{}; // [main] each open drag reserves two slots for its final value and END
    uint32_t reservedSlots_ = 0;         // [main]
    uint32_t written_ = 0;               // [main] queueWrite_, ahead of it while edits wait for each other
    int together_ = 0;                   // [main]
    bool sentBegin_[kMaxParams]{};        // [consumer] gestures for which the host accepted BEGIN

    const PluginDef& def_;
    std::atomic<double> values_[kMaxParams];
    std::atomic<double> heard_[kMaxParams];
    std::atomic<bool> redrawAsked_{false};
    clap_plugin_t plugin_;

    friend struct Glue;
};

template <class Read, class Edit> void PluginBase::moment(Read&& read, Edit&& edit) const
{
    using Clock = std::chrono::steady_clock;
    uint32_t at = 0, revision[kMaxParams]{};
    Clock::time_point start{};
    bool last = false;
    for (int tries = 0;; ++tries)
    {
        // The sound changes something a few times in a block at most, and then only for some microseconds. But its thread
        // may be waiting for a processor, halfway through.
        if (tries == 1)
            start = Clock::now();
        if (tries > 64)
        {
            last = Clock::now() - start > std::chrono::seconds(2); // then it is better than nothing
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        else if (tries > 0)
            std::this_thread::yield();
        const uint32_t turn = turn_.load(std::memory_order_acquire);
        if (turn % 2 != 0 && ! last)
            continue;
        const Load* load = brought_.load(std::memory_order_acquire);
        at = queueHeard_.load(std::memory_order_relaxed);
        for (uint32_t i = 0; i < def_.valueCount; ++i)
            revision[i] = hostRevision_[i].load(std::memory_order_relaxed);
        read(load);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (last || turn_.load(std::memory_order_relaxed) == turn)
            break;
    }
    // The same that syncParams() will do.
    const uint32_t end = queueWrite_.load(std::memory_order_relaxed), generation = loadGeneration_.load(std::memory_order_relaxed);
    for (; at != end; ++at)
    {
        const ScreenEdit& e = queue_[at % kQueueSize];
        if (e.loadGeneration == generation && (e.type == kAct || e.type == CLAP_EVENT_PARAM_VALUE))
            edit(e, e.type == kAct || e.hostRevision == revision[e.index]);
    }
}

template <class Render, class Handle> void PluginBase::slices(const clap_process_t* p, Render&& render, Handle&& handle)
{
    const uint32_t frames = p->frames_count;
    const uint32_t count = p->in_events ? p->in_events->size(p->in_events) : 0;
    uint32_t frame = 0, next = 0;
    for (;;)
    {
        // Every event due at this frame (or, at the end of the block, any left over).
        while (next < count)
        {
            const clap_event_header_t* e = p->in_events->get(p->in_events, next);
            if (e->time > frame && frame < frames)
                break;
            handle(e);
            ++next;
        }
        if (frame >= frames)
            return;
        uint32_t end = frames;
        if (next < count)
            end = std::min(end, p->in_events->get(p->in_events, next)->time);
        render(frame, end);
        frame = end;
    }
}

} // namespace reencode
