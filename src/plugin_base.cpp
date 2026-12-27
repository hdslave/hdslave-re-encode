// SPDX-License-Identifier: MIT
#include "plugin_base.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace reencode
{

bool readNumber(const char* text, double* out, const char** end)
{
    if (! text || ! out)
        return false;
    const char* p = text;
    while (*p == ' ' || *p == '\t')
        ++p;
    bool neg = false;
    if (*p == '-' || *p == '+')
        neg = *p++ == '-';
    double v = 0.0;
    int digits = 0, sig = 0, exp = 0;
    bool sawDot = false;
    while (*p)
    {
        if (*p >= '0' && *p <= '9')
        {
            const int d = *p - '0';
            ++digits;
            if (sig < 18)
            {
                if (sig > 0 || d != 0)
                    ++sig;
                v = v * 10.0 + d;
                if (sawDot)
                    --exp;
            }
            else if (! sawDot)
                ++exp;
            ++p;
        }
        else if (! sawDot && (*p == '.' || *p == ','))
        {
            sawDot = true;
            ++p;
        }
        else
            break;
    }
    if (digits == 0)
        return false;
    if (*p == 'e' || *p == 'E')
    {
        const char* ep = p + 1;
        bool eneg = false;
        if (*ep == '-' || *ep == '+')
            eneg = *ep++ == '-';
        int edigits = 0, eval = 0;
        while (*ep >= '0' && *ep <= '9')
        {
            ++edigits;
            if (eval < 10000)
                eval = eval * 10 + (*ep - '0');
            ++ep;
        }
        if (edigits > 0)
        {
            exp += eneg ? -eval : eval;
            p = ep;
        }
    }
    if (v != 0.0)
    {
        if (exp > 320)
            return false;
        if (exp < -350)
            v = 0.0;
        else if (exp != 0)
            v *= std::pow(10.0, exp);
    }
    if (! std::isfinite(v))
        return false;
    *out = neg ? -v : v;
    if (end)
        *end = p;
    return true;
}

void installGlue(clap_plugin_t& p); // the CLAP entry points, at the end of this file

PluginBase::PluginBase(const clap_host_t* host, const PluginDef& def) : host_(host), def_(def)
{
    for (uint32_t i = 0; i < def_.valueCount; ++i)
    {
        values_[i].store(def_.params[i].def);
        heard_[i].store(def_.params[i].def);
    }
    plugin_ = {};
    plugin_.desc = def_.descriptor;
    plugin_.plugin_data = this;
    installGlue(plugin_);
}

PluginBase::~PluginBase()
{
    delete brought_.load(std::memory_order_acquire);
    for (Load* l = taken_.load(std::memory_order_acquire); l;)
        delete std::exchange(l, l->next);
}

int PluginBase::indexOf(clap_id id) const
{
    for (uint32_t i = 0; i < def_.paramCount; ++i)
        if (def_.params[i].id == id)
            return static_cast<int>(i);
    return -1;
}

double PluginBase::clamp(uint32_t index, double v) const
{
    const ParamInfo& p = def_.params[index];
    if (! std::isfinite(v))
        return p.def;
    v = std::min(p.max, std::max(p.min, v));
    return (p.flags & CLAP_PARAM_IS_STEPPED) ? std::round(v) : v;
}

// Everything that changes a value ends here, within a Turn. value() may differ from heard() without this: the main thread
// has set it for an edit that something newer has overtaken.
void PluginBase::set(uint32_t index, double v)
{
    if (values_[index].load(std::memory_order_relaxed) != v)
        values_[index].store(v, std::memory_order_relaxed);
    if (heard(index) == v)
        return;
    heard_[index].store(v, std::memory_order_relaxed);
    onParamChanged(index, v);
}

void PluginBase::setFromHost(uint32_t index, double v)
{
    const Turn turn(*this);
    hostRevision_[index].fetch_add(1, std::memory_order_relaxed);
    reports_ &= ~(uint64_t(1) << index); // the host knows better now
    mentioned_ |= uint64_t(1) << index;
    set(index, clamp(index, v));
}

void PluginBase::setFromSound(uint32_t index, double v)
{
    v = clamp(index, v);
    if (heard(index) == v && values_[index].load(std::memory_order_relaxed) == v)
        return;
    const Turn turn(*this);
    reports_ |= uint64_t(1) << index;
    mentioned_ |= uint64_t(1) << index; // the host may read it now, and a load come before the report
    set(index, v);
}

// A value that a load, or an act() of the plug-in, brings. The host reads all values after that. But it may still apply an
// event of the block that ran meanwhile, or of one before it, so it hears again of each parameter that one has named.
void PluginBase::takeOver(uint32_t index, double v)
{
    const uint64_t bit = uint64_t(1) << index;
    reports_ = (reports_ & ~bit) | (mentioned_ & bit);
    set(index, v);
}

uint64_t PluginBase::named(const clap_input_events_t* in) const
{
    uint64_t bits = 0;
    const uint32_t count = in ? in->size(in) : 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        const auto* e = in->get(in, i);
        if (e->space_id != CLAP_CORE_EVENT_SPACE_ID || e->type != CLAP_EVENT_PARAM_VALUE)
            continue;
        const int index = indexOf(reinterpret_cast<const clap_event_param_value_t*>(e)->param_id);
        if (index >= 0)
            bits |= uint64_t(1) << index;
    }
    return bits;
}

// The host may already have applied the values that it sends for this block. What is older than that has to wait: the
// event itself, later in the block, settles it.
bool PluginBase::sendReports(uint64_t named, const clap_output_events_t* out)
{
    reports_ &= (uint64_t(1) << def_.paramCount) - 1; // nobody asks for the others
    if (reports_ == 0)
        return true;
    if (! out || ! out->try_push)
        return false;
    for (uint32_t i = 0; i < def_.paramCount; ++i)
    {
        if (! ((reports_ & ~named) >> i & 1))
            continue;
        clap_event_param_value_t v{};
        v.header = {sizeof v, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, CLAP_EVENT_DONT_RECORD};
        v.param_id = def_.params[i].id;
        v.note_id = -1;
        v.port_index = -1;
        v.channel = -1;
        v.key = -1;
        v.value = heard(i);
        if (! out->try_push(out, &v.header))
            return false;
        reports_ &= ~(uint64_t(1) << i);
        mentioned_ |= uint64_t(1) << i;
    }
    return true;
}

bool PluginBase::untold() const
{
    return reports_ != 0 || queueRead_.load(std::memory_order_relaxed) != queueHeard_.load(std::memory_order_relaxed);
}

void PluginBase::syncParams()
{
    // First how many edits there are, then the load: whatever was edited after a load finds it in place.
    const uint32_t end = queueWrite_.load(std::memory_order_acquire);
    uint32_t at = queueHeard_.load(std::memory_order_relaxed);
    if (at == end && ! brought_.load(std::memory_order_relaxed))
        return;
    const Turn turn(*this);
    takeLoad();
    for (; at != end; ++at)
    {
        ScreenEdit& e = queue_[at % kQueueSize];
        // Older than the load, or than the last value from the host, or for another place: then what is there stays.
        const bool ofThisLoad = e.loadGeneration == loadSeen_;
        e.holds = false;
        if (e.type == kAct && ofThisLoad)
            onAct(e.index, e.with);
        else if (e.type == kAct)
            onActLost(e.index, e.with);
        if (e.type != CLAP_EVENT_PARAM_VALUE)
            continue;
        if (ofThisLoad && ! keptElsewhere(e.place, e.index, e.value))
            e.holds = e.hostRevision == hostRevision_[e.index].load(std::memory_order_relaxed);
        if (e.holds)
            mentioned_ |= uint64_t(1) << e.index; // the host will hear of it, after an act() that follows here too
        set(e.index, e.holds ? e.value : heard(e.index));
    }
    queueHeard_.store(end, std::memory_order_release);
}

void PluginBase::takeLoad()
{
    Load* const load = brought_.exchange(nullptr, std::memory_order_acq_rel);
    if (! load)
        return;
    loadSeen_ = load->generation;
    onLoaded(*load);
    for (uint32_t i = 0; i < def_.valueCount; ++i)
        takeOver(i, load->value[i]);
    mentioned_ = 0;
    load->next = taken_.load(std::memory_order_relaxed);
    while (! taken_.compare_exchange_weak(load->next, load, std::memory_order_release, std::memory_order_relaxed)) {}
}

bool PluginBase::paramEvent(const clap_event_header_t* e)
{
    if (e->space_id != CLAP_CORE_EVENT_SPACE_ID || e->type != CLAP_EVENT_PARAM_VALUE)
        return false;
    const auto* ev = reinterpret_cast<const clap_event_param_value_t*>(e);
    // A value with a note id, key or channel would be per-note automation; these parameters have none (no
    // CLAP_PARAM_IS_AUTOMATABLE_PER_* flag), so every value applies to the whole plug-in.
    const int i = indexOf(ev->param_id);
    if (i >= 0)
        setFromHost(static_cast<uint32_t>(i), ev->value);
    return true;
}

void PluginBase::bring(std::unique_ptr<Load> load)
{
    for (Load* l = taken_.exchange(nullptr, std::memory_order_acquire); l;)
        delete std::exchange(l, l->next);

    // It supersedes the edits that still wait, and ends any drag on the screen. Only gestures the host saw need an END.
    load->generation = loadGeneration_.load(std::memory_order_relaxed) + 1;
    loadGeneration_.store(load->generation, std::memory_order_release);
    for (uint32_t i = 0; i < def_.valueCount; ++i)
    {
        load->value[i] = clamp(i, load->value[i]);
        values_[i].store(load->value[i], std::memory_order_relaxed);
    }
    onBrought(*load);
    delete brought_.exchange(load.release(), std::memory_order_acq_rel);
    if (! active_)
    {
        syncParams();
        onFlushed();
    }
    for (uint32_t i = 0; i < def_.valueCount; ++i)
        endScreenGesture(i);
    if (active_) // a sleeping processor would find it with the next sound at the input
        wake();
    screenChanged();
}

void PluginBase::act(uint32_t what, void* with)
{
    const Together all(*this);
    for (uint32_t i = 0; i < def_.valueCount; ++i)
        endScreenGesture(i);
    queue_[written_++ % kQueueSize] = {0.0, what, kAct, 0, loadGeneration_.load(std::memory_order_relaxed), 0, false, with};
}

// The sound may have everything that was written so far.
void PluginBase::publish()
{
    if (together_ != 0 || written_ == queueWrite_.load(std::memory_order_relaxed))
        return;
    queueWrite_.store(written_, std::memory_order_release);
    if (! active_)
    {
        syncParams();
        onFlushed();
    }
    // A flush alone does not wake a sleeping processor to apply this value to the sound (SPEC 11.6).
    if (hostParams_ && hostParams_->request_flush)
        hostParams_->request_flush(host_);
    if (active_)
        wake();
    screenChanged();
}

uint32_t PluginBase::freeSlots() const
{
    const uint32_t w = written_;
    const uint32_t used = std::max(w - queueRead_.load(std::memory_order_acquire), w - queueHeard_.load(std::memory_order_acquire));
    return used < kQueueSize ? kQueueSize - used : 0; // presets may go on while the host asks for nothing
}

bool PluginBase::roomFor(uint32_t edits) const { return freeSlots() >= 3 * edits + reservedSlots_; }

void PluginBase::valuesNow(double* values) const
{
    moment(
        [&](const Load* load) {
            for (uint32_t i = 0; i < def_.valueCount; ++i)
                values[i] = load ? load->value[i] : heard(i);
        },
        [&](const ScreenEdit& e, bool current) {
            if (e.type == CLAP_EVENT_PARAM_VALUE && current)
                values[e.index] = e.value;
        });
}

void PluginBase::requestScreenFlush()
{
    if (hostParams_ && hostParams_->request_flush)
        hostParams_->request_flush(host_);
    else if (active_ && host_->request_process)
        host_->request_process(host_);
}

void PluginBase::editFromScreen(uint32_t index, double v, Gesture gesture, int place)
{
    const bool open = screenGestureOpen_[index];
    const bool begins = gesture == Gesture::Begin || gesture == Gesture::Single;
    const bool ends = gesture == Gesture::End || gesture == Gesture::Single;
    if (begins == open)
        return; // a new gesture needs a closed parameter; an update or END needs an open one

    const uint32_t needed = 1u + begins + ends;
    // Admit the whole edit or leave the current value in place. An admitted drag always has room to finish.
    const uint32_t reserved = reservedSlots_ + (gesture == Gesture::Begin ? 2u : 0u)
                                             - (gesture == Gesture::End ? 2u : 0u);
    if (freeSlots() < needed + reserved)
        return;

    screenGestureOpen_[index] = ! ends;
    reservedSlots_ = reserved;

    v = clamp(index, v);
    const uint32_t generation = loadGeneration_.load(std::memory_order_relaxed);
    const uint32_t revision = hostRevision_[index].load(std::memory_order_relaxed);
    const auto where = static_cast<int16_t>(place);
    if (begins)
        queue_[written_++ % kQueueSize] = {0.0, index, CLAP_EVENT_PARAM_GESTURE_BEGIN, where, generation, revision, false, nullptr};
    queue_[written_++ % kQueueSize] = {v, index, CLAP_EVENT_PARAM_VALUE, where, generation, revision, false, nullptr};
    if (ends)
        queue_[written_++ % kQueueSize] = {0.0, index, CLAP_EVENT_PARAM_GESTURE_END, where, generation, revision, false, nullptr};
    values_[index].store(v, std::memory_order_relaxed);
    publish();
    // A host may save the state again and again while something changes: tell it once, when the finger lifts.
    if (ends)
        markDirty();
}

void PluginBase::endScreenGesture(uint32_t index)
{
    if (! screenGestureOpen_[index])
        return;
    screenGestureOpen_[index] = false;
    reservedSlots_ -= 2;

    const uint32_t generation = loadGeneration_.load(std::memory_order_relaxed);
    queue_[written_++ % kQueueSize] = {0.0, index, CLAP_EVENT_PARAM_GESTURE_END, 0, generation, 0, false, nullptr};
    publish();
    markDirty();
}

// What the sound has taken over, as the host is to record it.
bool PluginBase::sendScreenEdits(uint64_t named, const clap_output_events_t* out)
{
    uint32_t r = queueRead_.load(std::memory_order_relaxed);
    const uint32_t w = queueHeard_.load(std::memory_order_relaxed);
    if (r == w || ! out || ! out->try_push)
        return r == w;
    if (w - r > kQueueSize) // written over since: the host was told to read all values
        r = w - kQueueSize;

    while (r != w)
    {
        const ScreenEdit& edit = queue_[r % kQueueSize];
        const uint32_t index = edit.type == kAct ? 0 : edit.index;
        const bool fromOldLoad = edit.loadGeneration != loadGeneration_.load(std::memory_order_acquire);
        const clap_id id = def_.params[index].id;
        if (index >= def_.paramCount)
        {
            // nothing for the host
        }
        else if (edit.type == CLAP_EVENT_PARAM_VALUE)
        {
            const bool superseded =
                (named >> index & 1) != 0 || edit.hostRevision != hostRevision_[index].load(std::memory_order_relaxed);
            if (edit.holds && ! fromOldLoad && ! superseded)
            {
                clap_event_param_value_t v{};
                v.header = {sizeof v, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
                v.param_id = id;
                v.note_id = -1;
                v.port_index = -1;
                v.channel = -1;
                v.key = -1;
                v.value = edit.value;
                if (! out->try_push(out, &v.header))
                    break;
            }
        }
        else if (edit.type != kAct)
        {
            const bool begin = edit.type == CLAP_EVENT_PARAM_GESTURE_BEGIN;
            if (begin ? ! fromOldLoad : sentBegin_[index])
            {
                clap_event_param_gesture_t g{};
                g.header = {sizeof g, 0, CLAP_CORE_EVENT_SPACE_ID, edit.type, 0};
                g.param_id = id;
                if (! out->try_push(out, &g.header))
                    break;
                sentBegin_[index] = begin;
            }
        }
        ++r;
    }
    queueRead_.store(r, std::memory_order_release);
    return r == w;
}

// The flag and the values it is about are different atomics. The two fences make sure that either render reads the
// new value, or the change finds the flag cleared and asks again; without them, an ARM processor may let both miss,
// and the page keeps showing the old value.
void PluginBase::screenChanged()
{
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (hostScreen_ && ! redrawAsked_.exchange(true, std::memory_order_relaxed))
        hostScreen_->request_redraw(host_);
}

void PluginBase::screenRendered()
{
    redrawAsked_.store(false, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_seq_cst);
}

void PluginBase::suggestPage(uint32_t page)
{
    if (hostPages_ && hostPages_->suggest_page && page < def_.pageCount)
        hostPages_->suggest_page(host_, page);
}

void PluginBase::markDirty()
{
    if (hostState_ && hostState_->mark_dirty)
        hostState_->mark_dirty(host_);
}

void PluginBase::wake()
{
    if (host_->request_process)
        host_->request_process(host_);
}

// ---- The saved state (clap.state) ------------------------------------------------------------------------------
//
// [version: 1 byte] [count: 2 bytes] then count records of [parameter id: 4 bytes] [value: 8 bytes, IEEE double],
// little-endian. Each value is stored with its id, so a later version that adds parameters still reads old states:
// the new parameters keep their defaults and unknown ids are skipped. What follows is the plug-in's own (writeMore).

namespace
{
void put(uint8_t*& p, uint64_t v, int bytes)
{
    for (int i = 0; i < bytes; ++i)
        *p++ = static_cast<uint8_t>(v >> (8 * i));
}
uint64_t get(const uint8_t*& p, int bytes)
{
    uint64_t v = 0;
    for (int i = 0; i < bytes; ++i)
        v |= static_cast<uint64_t>(*p++) << (8 * i);
    return v;
}
constexpr uint32_t kMaxRecords = 256;
} // namespace

bool PluginBase::writeAll(const clap_ostream_t* stream, const void* data, size_t size)
{
    // A stream may take fewer bytes than offered (CLAP stream.h): write until everything is taken.
    const auto* at = static_cast<const uint8_t*>(data);
    while (size > 0)
    {
        const int64_t n = stream->write(stream, at, size);
        if (n <= 0 || static_cast<uint64_t>(n) > size)
            return false;
        at += n;
        size -= static_cast<size_t>(n);
    }
    return true;
}

bool PluginBase::saveState(const clap_ostream_t* stream)
{
    uint8_t bytes[3 + kMaxParams * 12];
    uint8_t* p = bytes;
    put(p, def_.stateVersion, 1);
    put(p, def_.paramCount, 2);
    double values[kMaxParams] = {};
    valuesNow(values);
    for (uint32_t i = 0; i < def_.paramCount; ++i)
    {
        const double v = values[i];
        uint64_t bits;
        std::memcpy(&bits, &v, sizeof bits);
        put(p, def_.params[i].id, 4);
        put(p, bits, 8);
    }
    return writeAll(stream, bytes, static_cast<size_t>(p - bytes)) && writeMore(stream);
}

bool PluginBase::loadState(const clap_istream_t* stream)
{
    std::vector<uint8_t> bytes(4096);
    size_t size = 0;
    for (;;) // a stream may also return fewer bytes than asked: read until it reports the end (0)
    {
        if (size == bytes.size())
        {
            if (size >= kLargestState)
                return false; // larger than any state this plug-in writes
            bytes.resize(size * 2);
        }
        const int64_t n = stream->read(stream, bytes.data() + size, bytes.size() - size);
        if (n < 0 || static_cast<uint64_t>(n) > bytes.size() - size)
            return false;
        if (n == 0)
            break;
        size += static_cast<size_t>(n);
    }
    const uint8_t* p = bytes.data();
    if (size < 3)
        return false;
    const auto version = static_cast<uint8_t>(get(p, 1));
    const auto count = static_cast<uint32_t>(get(p, 2));
    if (version == 0 || version > def_.stateVersion || count > kMaxRecords || size < 3 + count * 12ull)
        return false; // written by a newer version of the plug-in, or damaged: refuse it rather than guess
    double values[kMaxParams];
    for (uint32_t i = 0; i < def_.paramCount; ++i)
        values[i] = def_.params[i].def;
    for (uint32_t r = 0; r < count; ++r)
    {
        const auto id = static_cast<clap_id>(get(p, 4));
        const uint64_t bits = get(p, 8);
        double v;
        std::memcpy(&v, &bits, sizeof v);
        const int i = indexOf(id);
        if (i >= 0 && std::isfinite(v))
            values[i] = v;
    }
    auto load = readMore(p, size - 3 - count * 12, values);
    if (! load)
        return false; // all or nothing: nothing was applied before this point
    std::copy(values, values + def_.paramCount, load->value);
    bring(std::move(load));
    return true;
}

// ---- The CLAP entry points: static functions that forward to the object ----------------------------------------

struct Glue
{
    static PluginBase& self(const clap_plugin_t* p) { return *PluginBase::from(p); }

    // clap_plugin_t
    static bool init(const clap_plugin_t* p)
    {
        auto& s = self(p);
        // Host extensions are asked for here, on the main thread. A plug-in may rely on clap.log and clap.params at
        // most; this one also works when any of these is missing (SPEC 14.2).
        const clap_host_t* h = s.host_;
        s.hostParams_ = static_cast<const clap_host_params_t*>(h->get_extension(h, CLAP_EXT_PARAMS));
        s.hostPresetLoad_ = static_cast<const clap_host_preset_load_t*>(h->get_extension(h, CLAP_EXT_PRESET_LOAD));
        if (! s.hostPresetLoad_)
            s.hostPresetLoad_ =
                static_cast<const clap_host_preset_load_t*>(h->get_extension(h, CLAP_EXT_PRESET_LOAD_COMPAT));
        s.hostState_ = static_cast<const clap_host_state_t*>(h->get_extension(h, CLAP_EXT_STATE));
        s.hostPages_ = static_cast<const clap_host_remote_controls_t*>(h->get_extension(h, CLAP_EXT_REMOTE_CONTROLS));
        if (! s.hostPages_)
            s.hostPages_ =
                static_cast<const clap_host_remote_controls_t*>(h->get_extension(h, CLAP_EXT_REMOTE_CONTROLS_COMPAT));
        const auto* screen = static_cast<const sixteen_host_screen_t*>(h->get_extension(h, SIXTEEN_EXT_SCREEN_HOST));
        if (screen && screen->struct_size >= sizeof(sixteen_host_screen_t) && screen->request_redraw)
            s.hostScreen_ = screen;
        return true;
    }
    static void destroy(const clap_plugin_t* p) { delete &self(p); }
    static bool activate(const clap_plugin_t* p, double rate, uint32_t minFrames, uint32_t maxFrames)
    {
        auto& s = self(p);
        s.sampleRate_ = rate;
        s.active_ = s.onActivate(rate);
        return s.active_;
    }
    static void deactivate(const clap_plugin_t* p)
    {
        auto& s = self(p);
        s.active_ = false;
        s.syncParams(); // from here on this thread does it
        if (s.untold())
            s.requestScreenFlush();
    }
    static bool startProcessing(const clap_plugin_t*) { return true; }
    static void stopProcessing(const clap_plugin_t*) {}
    static void reset(const clap_plugin_t* p) { self(p).onReset(); }
    static clap_process_status process(const clap_plugin_t* p, const clap_process_t* pr)
    {
        auto& s = self(p);
        if (! pr)
            return CLAP_PROCESS_ERROR;
        s.syncParams();
        if (s.untold())
        {
            const uint64_t named = s.named(pr->in_events);
            if (s.sendScreenEdits(named, pr->out_events)) // in the order that things happened
                s.sendReports(named, pr->out_events);
        }
        const clap_process_status status = s.onProcess(pr);
        // Keep processing until the plug-in delivers its pending reports.
        return status == CLAP_PROCESS_SLEEP && s.untold() ? CLAP_PROCESS_CONTINUE : status;
    }
    static const void* getExtension(const clap_plugin_t* p, const char* id);
    static void onMainThread(const clap_plugin_t* p)
    {
        auto& s = self(p);
        if (s.refused_.exchange(false, std::memory_order_acquire) ||
            s.queueRead_.load(std::memory_order_acquire) != s.queueWrite_.load(std::memory_order_acquire))
            s.requestScreenFlush();
        s.onMain();
    }

    // clap.params
    static uint32_t paramCount(const clap_plugin_t* p) { return self(p).def_.paramCount; }
    static bool paramInfo(const clap_plugin_t* p, uint32_t index, clap_param_info_t* info)
    {
        const auto& s = self(p);
        if (index >= s.def_.paramCount || ! info)
            return false;
        const ParamInfo& d = s.def_.params[index];
        *info = {};
        info->id = d.id;
        info->flags = d.flags;
        std::snprintf(info->name, sizeof info->name, "%s", d.name);
        info->min_value = d.min;
        info->max_value = d.max;
        info->default_value = d.def;
        return true;
    }
    static bool paramValue(const clap_plugin_t* p, clap_id id, double* out)
    {
        const int i = self(p).indexOf(id);
        if (i < 0 || ! out)
            return false;
        *out = self(p).value(static_cast<uint32_t>(i));
        return true;
    }
    static bool valueToText(const clap_plugin_t* p, clap_id id, double v, char* out, uint32_t size)
    {
        const int i = self(p).indexOf(id);
        if (i < 0 || size == 0 || ! out)
            return false;
        v = self(p).clamp(static_cast<uint32_t>(i), v);
        const ParamInfo& d = self(p).def_.params[i];
        if (self(p).textOf(static_cast<uint32_t>(i), v, out, size))
            return true;
        if (d.toText)
            d.toText(v, out, size);
        else
            std::snprintf(out, size, "%g", v);
        return true;
    }
    static bool textToValue(const clap_plugin_t* p, clap_id id, const char* text, double* out)
    {
        const int i = self(p).indexOf(id);
        if (i < 0 || ! text || ! out)
            return false;
        const ParamInfo& d = self(p).def_.params[i];
        double v = 0;
        if (self(p).valueOf(static_cast<uint32_t>(i), text, &v))
        {
            // the plug-in knows it
        }
        else if (d.fromText)
        {
            if (! d.fromText(text, &v))
                return false;
        }
        else
        {
            const char* end = nullptr;
            if (! readNumber(text, &v, &end) || end == text)
                return false;
        }
        *out = self(p).clamp(static_cast<uint32_t>(i), v);
        return true;
    }
    // [audio] while active, [main] while not (SPEC 10, Threads and lifecycle): parameter edits outside process.
    static void flush(const clap_plugin_t* p, const clap_input_events_t* in, const clap_output_events_t* out)
    {
        auto& s = self(p);
        s.syncParams();
        const bool sent = s.sendScreenEdits(s.named(in), out);
        const uint32_t n = in ? in->size(in) : 0;
        for (uint32_t i = 0; i < n; ++i)
            s.paramEvent(in->get(in, i));
        s.onFlushed();
        if (sent && s.sendReports(0, out))
            return;
        s.refused_.store(true, std::memory_order_release);
        if (s.host_->request_callback)
            s.host_->request_callback(s.host_); // request_flush must run outside the audio thread
    }

    // clap.state
    static bool stateSave(const clap_plugin_t* p, const clap_ostream_t* st) { return self(p).saveState(st); }
    static bool stateLoad(const clap_plugin_t* p, const clap_istream_t* st) { return self(p).loadState(st); }

    // clap.remote-controls
    static uint32_t pageCount(const clap_plugin_t* p) { return self(p).def_.pageCount; }
    static bool page(const clap_plugin_t* p, uint32_t index, clap_remote_controls_page_t* out)
    {
        const auto& s = self(p);
        if (index >= s.def_.pageCount || ! out)
            return false;
        const RemotePage& page = s.def_.pages[index];
        *out = {};
        out->page_id = index;
        std::snprintf(out->page_name, sizeof out->page_name, "%s", page.name);
        for (uint32_t k = 0; k < CLAP_REMOTE_CONTROLS_COUNT; ++k)
            out->param_ids[k] = page.params[k];
        return true;
    }

    // clap.audio-ports: an instrument has one main stereo output; an effect also one main stereo input, which the
    // host may give as the same buffer as the output ("in place").
    static uint32_t portCount(const clap_plugin_t* p, bool input) { return input ? (self(p).def_.effect ? 1 : 0) : 1; }
    static bool port(const clap_plugin_t* p, uint32_t index, bool input, clap_audio_port_info_t* info)
    {
        if (index != 0 || (input && ! self(p).def_.effect) || ! info)
            return false;
        *info = {};
        info->id = 0;
        std::snprintf(info->name, sizeof info->name, "%s", input ? "Input" : "Output");
        info->flags = CLAP_AUDIO_PORT_IS_MAIN;
        info->channel_count = 2;
        info->port_type = CLAP_PORT_STEREO;
        info->in_place_pair = self(p).def_.effect ? 0 : CLAP_INVALID_ID;
        return true;
    }
};

namespace
{
const clap_plugin_params_t kParams = {Glue::paramCount, Glue::paramInfo, Glue::paramValue,
                                      Glue::valueToText, Glue::textToValue, Glue::flush};
const clap_plugin_state_t kState = {Glue::stateSave, Glue::stateLoad};
const clap_plugin_remote_controls_t kRemoteControls = {Glue::pageCount, Glue::page};
const clap_plugin_audio_ports_t kAudioPorts = {Glue::portCount, Glue::port};
} // namespace

const void* Glue::getExtension(const clap_plugin_t* p, const char* id)
{
    if (! std::strcmp(id, CLAP_EXT_PARAMS))
        return &kParams;
    if (! std::strcmp(id, CLAP_EXT_STATE))
        return &kState;
    if (! std::strcmp(id, CLAP_EXT_REMOTE_CONTROLS) || ! std::strcmp(id, CLAP_EXT_REMOTE_CONTROLS_COMPAT))
        return &kRemoteControls;
    if (! std::strcmp(id, CLAP_EXT_AUDIO_PORTS))
        return &kAudioPorts;
    return self(p).onExtension(id);
}

void installGlue(clap_plugin_t& p)
{
    p.init = Glue::init;
    p.destroy = Glue::destroy;
    p.activate = Glue::activate;
    p.deactivate = Glue::deactivate;
    p.start_processing = Glue::startProcessing;
    p.stop_processing = Glue::stopProcessing;
    p.reset = Glue::reset;
    p.process = Glue::process;
    p.get_extension = Glue::getExtension;
    p.on_main_thread = Glue::onMainThread;
}

} // namespace reencode
