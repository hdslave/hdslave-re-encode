// SPDX-License-Identifier: MIT
//
// A small host for the tests and tools: one instance of the plug-in, blocks of any size, events at any frame, and pictures
// of its page.
#pragma once

#include <clap/clap.h>
#include <sixteen/audio-input.h>
#include <sixteen/screen-v1.h>
#include <sixteen/screen.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{
std::atomic<int> gChecks{0}, gFailed{0};
// --part I N runs every Nth piece of the tests, from piece I on (1 .. N), so that parts can run side by side.
int gPart = 0, gParts = 1, gPiece = 0;
bool mine()
{
    return gPiece++ % gParts == gPart;
}
void choosePart(const char* part, const char* parts)
{
    gParts = std::max(std::atoi(parts), 1);
    gPart = std::atoi(part) - 1;
}

void check(bool ok, const std::string& what)
{
    ++gChecks;
    if (! ok)
    {
        ++gFailed;
        std::printf("FAILED: %s\n", what.c_str());
    }
}

constexpr int kW = SIXTEEN_SCREEN_DEFAULT_WIDTH, kH = SIXTEEN_SCREEN_DEFAULT_HEIGHT;
constexpr double kPi = 3.14159265358979323846;

struct Rng
{
    uint32_t s = 1;
    uint32_t next()
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    int below(int n) { return static_cast<int>(next() % static_cast<uint32_t>(n)); }
    float bipolar() { return static_cast<float>(static_cast<int32_t>(next())) / 2147483648.0f; }
};

const clap_plugin_factory_t* gFactory = nullptr;
const clap_preset_discovery_factory_t* gPresets = nullptr;
const char* gId = nullptr;

// ---- The host -----------------------------------------------------------------------------------------------------

struct Host
{
    clap_host_t host;
    std::atomic<int> redraws{0}, dirty{0}, processRequests{0}, wakes{0}, callbacks{0}, flushes{0}, rescans{0}, loaded{0}, loadErrors{0}, tails{0};
    // Everything that makes a host do work of its own.
    int calls() const { return redraws + dirty + wakes + callbacks + flushes + rescans; }
    void forget() { redraws = dirty = wakes = callbacks = flushes = rescans = 0; }
    std::atomic<int> suggested{-1};

    Host()
    {
        host = {CLAP_VERSION_INIT, this, "re-encode-test", "hdslave", "", "1", extension,
                [](const clap_host_t*) {}, [](const clap_host_t* h) { ++of(h).processRequests; ++of(h).wakes; }, [](const clap_host_t* h) { ++of(h).callbacks; }};
    }
    static Host& of(const clap_host_t* h) { return *static_cast<Host*>(h->host_data); }
    static const void* extension(const clap_host_t*, const char* id)
    {
        static const sixteen_host_screen_t screen = {
            sizeof(sixteen_host_screen_t), SIXTEEN_SCREEN_VERSION,
            [](const void* h) { ++of(static_cast<const clap_host_t*>(h)).redraws; }};
        static const clap_host_state_t state = {[](const clap_host_t* h) { ++of(h).dirty; }};
        static const clap_host_tail_t tail = {[](const clap_host_t* h) { ++of(h).tails; }};
        static const clap_host_params_t params = {[](const clap_host_t* h, clap_param_rescan_flags) { ++of(h).rescans; },
                                                  [](const clap_host_t*, clap_id, clap_param_clear_flags) {}, [](const clap_host_t* h) { ++of(h).flushes; }};
        static const clap_host_remote_controls_t pages = {[](const clap_host_t*) {},
                                                          [](const clap_host_t* h, clap_id page) { of(h).suggested = static_cast<int>(page); }};
        static const clap_host_preset_load_t presets = {
            [](const clap_host_t* h, uint32_t, const char*, const char*, int32_t, const char*) { ++of(h).loadErrors; },
            [](const clap_host_t* h, uint32_t, const char*, const char*) { ++of(h).loaded; }};
        if (! std::strcmp(id, SIXTEEN_EXT_SCREEN_HOST))
            return &screen;
        if (! std::strcmp(id, CLAP_EXT_STATE))
            return &state;
        if (! std::strcmp(id, CLAP_EXT_TAIL))
            return &tail;
        if (! std::strcmp(id, CLAP_EXT_PARAMS))
            return &params;
        if (! std::strcmp(id, CLAP_EXT_REMOTE_CONTROLS))
            return &pages;
        if (! std::strcmp(id, CLAP_EXT_PRESET_LOAD))
            return &presets;
        return nullptr;
    }
};

union Event
{
    clap_event_header_t header;
    clap_event_param_value_t param;
    clap_event_note_t note;
    clap_event_midi_t midi;
};
struct Timed
{
    int64_t at;
    Event e;
};

Timed setParam(int64_t at, clap_id id, double v)
{
    Timed t{at, {}};
    t.e.param = {};
    t.e.param.header = {sizeof t.e.param, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
    t.e.param.param_id = id;
    t.e.param.note_id = t.e.param.port_index = t.e.param.channel = t.e.param.key = -1;
    t.e.param.value = v;
    return t;
}
Timed note(int64_t at, uint16_t type, int key, int id = -1, double velocity = 0.8, int channel = 0)
{
    Timed t{at, {}};
    t.e.note = {};
    t.e.note.header = {sizeof t.e.note, 0, CLAP_CORE_EVENT_SPACE_ID, type, 0};
    t.e.note.note_id = id;
    t.e.note.port_index = static_cast<int16_t>(key < 0 ? -1 : 0);
    t.e.note.channel = static_cast<int16_t>(channel);
    t.e.note.key = static_cast<int16_t>(key);
    t.e.note.velocity = velocity;
    return t;
}

struct Audio
{
    std::vector<float> l, r;
    int sleeps = 0;
    int64_t firstSleep = -1;
    bool asleep = false; // at the end
    double peak(size_t from = 0, size_t to = SIZE_MAX) const
    {
        double p = 0.0;
        const size_t end = std::min({to, l.size(), r.size()});
        for (size_t i = from; i < end; ++i)
            p = std::max({p, std::fabs(static_cast<double>(l[i])), std::fabs(static_cast<double>(r[i]))});
        return p;
    }
    bool finite() const
    {
        for (size_t i = 0; i < l.size(); ++i)
            if (! std::isfinite(l[i]) || ! std::isfinite(r[i]))
                return false;
        return true;
    }
};
double difference(const Audio& a, const Audio& b)
{
    double d = 0.0;
    for (size_t i = 0; i < std::min(a.l.size(), b.l.size()); ++i)
        d = std::max({d, std::fabs(static_cast<double>(a.l[i]) - b.l[i]), std::fabs(static_cast<double>(a.r[i]) - b.r[i])});
    return d;
}

using Source = std::function<void(int64_t frame, float& l, float& r)>;

struct Plugin
{
    Host host;
    const clap_plugin_t* p = nullptr;
    const clap_plugin_params_t* params = nullptr;
    const clap_plugin_state_t* state = nullptr;
    const clap_plugin_preset_load_t* presets = nullptr;
    const clap_plugin_remote_controls_t* pages = nullptr;
    const sixteen_plugin_screen_t* screen = nullptr;
    const sixteen_plugin_audio_input_t* input = nullptr;
    bool active = false, processing = false;
    int64_t now = 0; // frames
    double tempo = 120.0;
    bool playing = true, inPlace = false, obeySleep = true;
    std::vector<Event> out;
    std::map<clap_id, int> open; // gestures
    bool gestureFault = false;
    int refuse = 0; // output events that the host does not take
    // A host that spares silent effects: half a second and the tail after the last sound it calls no more, until there is an
    // input or an event. It reads the tail again only when it is told to.
    bool byTail = false;
    int tailsSeen = -1, spared = 0;
    int64_t tail = 0, still = 0;
    std::function<void()> amid; // runs once inside the next block with events, before the plug-in gets the first of them

    // The host says whether this is an effect or an instrument. DriftOS always does, others may not.
    explicit Plugin(int route = SIXTEEN_INPUT_TRACK)
    {
        p = gFactory->create_plugin(gFactory, &host.host, gId);
        if (! p || ! p->init(p))
        {
            std::printf("FAILED: the plug-in does not start\n");
            std::exit(1);
        }
        params = static_cast<const clap_plugin_params_t*>(p->get_extension(p, CLAP_EXT_PARAMS));
        state = static_cast<const clap_plugin_state_t*>(p->get_extension(p, CLAP_EXT_STATE));
        presets = static_cast<const clap_plugin_preset_load_t*>(p->get_extension(p, CLAP_EXT_PRESET_LOAD));
        pages = static_cast<const clap_plugin_remote_controls_t*>(p->get_extension(p, CLAP_EXT_REMOTE_CONTROLS));
        screen = static_cast<const sixteen_plugin_screen_t*>(p->get_extension(p, SIXTEEN_EXT_SCREEN));
        input = static_cast<const sixteen_plugin_audio_input_t*>(p->get_extension(p, SIXTEEN_EXT_AUDIO_INPUT));
        if (! params || ! state || ! presets || ! pages || ! screen || ! input)
        {
            std::printf("FAILED: an extension is missing\n");
            std::exit(1);
        }
        if (route >= 0)
            input->set_source(p, static_cast<uint32_t>(route));
    }
    Plugin(const Plugin&) = delete;
    ~Plugin()
    {
        deactivate();
        p->destroy(p);
    }
    void activate(double rate = 44100.0)
    {
        active = p->activate(p, rate, 1, 64);
        check(active, "activate");
    }
    void deactivate()
    {
        if (processing)
            p->stop_processing(p);
        processing = false;
        if (active)
            p->deactivate(p);
        active = false;
    }
    clap_id id(const char* name) const
    {
        for (uint32_t i = 0; i < params->count(p); ++i)
        {
            clap_param_info_t info{};
            params->get_info(p, i, &info);
            if (! std::strcmp(info.name, name))
                return info.id;
        }
        std::printf("FAILED: no parameter %s\n", name);
        std::exit(1);
    }
    double value(const char* name) const
    {
        double v = 0.0;
        params->get_value(p, id(name), &v);
        return v;
    }
    static bool push(const clap_output_events_t* l, const clap_event_header_t* e)
    {
        auto& self = *static_cast<Plugin*>(l->ctx);
        if (self.refuse > 0)
        {
            --self.refuse;
            return false;
        }
        Event copy{};
        std::memcpy(&copy, e, std::min<size_t>(e->size, sizeof copy));
        self.out.push_back(copy);
        if (e->type == CLAP_EVENT_PARAM_GESTURE_BEGIN || e->type == CLAP_EVENT_PARAM_GESTURE_END)
        {
            const clap_id which = reinterpret_cast<const clap_event_param_gesture_t*>(e)->param_id;
            int& n = self.open[which];
            n += e->type == CLAP_EVENT_PARAM_GESTURE_BEGIN ? 1 : -1;
            self.gestureFault = self.gestureFault || n < 0 || n > 1;
        }
        return true;
    }
    void flush() // without anything from the host
    {
        const clap_input_events_t in = {nullptr, [](const clap_input_events_t*) -> uint32_t { return 0; },
                                        [](const clap_input_events_t*, uint32_t) -> const clap_event_header_t* { return nullptr; }};
        const clap_output_events_t o = {this, push};
        params->flush(p, &in, &o);
    }
    void set(const char* name, double v)
    {
        const Timed t = setParam(0, id(name), v);
        const clap_input_events_t in = {const_cast<Event*>(&t.e), [](const clap_input_events_t*) -> uint32_t { return 1; },
                                        [](const clap_input_events_t* l, uint32_t) { return &static_cast<const Event*>(l->ctx)->header; }};
        const clap_output_events_t o = {this, push};
        params->flush(p, &in, &o);
    }
    bool preset(const char* key) { return presets->from_location(p, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, key); }

    // Runs for n frames. Event times count from the start of this run.
    Audio run(int64_t n, const Source& source, std::vector<Timed> events = {}, std::vector<int> blocks = {64})
    {
        std::stable_sort(events.begin(), events.end(), [](const Timed& a, const Timed& b) { return a.at < b.at; });
        Audio a;
        a.l.reserve(static_cast<size_t>(n));
        a.r.reserve(static_cast<size_t>(n));
        size_t next = 0, turn = 0;
        bool asleep = false;
        for (int64_t at = 0; at < n;)
        {
            const auto frames = static_cast<uint32_t>(std::min<int64_t>(blocks[turn++ % blocks.size()], n - at));
            alignas(16) float in[2][1024], outs[2][1024];
            bool silent = true;
            for (uint32_t i = 0; i < frames; ++i)
            {
                in[0][i] = in[1][i] = 0.0f;
                if (source)
                    source(now + i, in[0][i], in[1][i]);
                silent = silent && in[0][i] == 0.0f && in[1][i] == 0.0f;
                outs[0][i] = outs[1][i] = 7.0f; // must be written
            }
            std::vector<Event> list;
            while (next < events.size() && events[next].at < at + frames)
            {
                list.push_back(events[next].e);
                list.back().header.time = static_cast<uint32_t>(events[next].at - at);
                ++next;
            }
            if (byTail && tailsSeen != host.tails)
            {
                tailsSeen = host.tails;
                tail = static_cast<const clap_plugin_tail_t*>(p->get_extension(p, CLAP_EXT_TAIL))->get(p);
            }
            const bool spare = byTail && silent && list.empty() && tail < INT32_MAX && still > 22050 + tail;
            spared += spare;
            if (spare || (asleep && obeySleep && silent && list.empty() && host.processRequests == 0))
            {
                a.l.insert(a.l.end(), frames, 0.0f);
                a.r.insert(a.r.end(), frames, 0.0f);
                at += frames;
                now += frames;
                continue;
            }
            host.processRequests = 0;
            if (! processing)
                processing = p->start_processing(p);
            float* inP[2] = {in[0], in[1]};
            float* outP[2] = {outs[0], outs[1]};
            clap_audio_buffer_t ib{}, ob{};
            ib.data32 = inP;
            ob.data32 = inPlace ? inP : outP;
            ib.channel_count = ob.channel_count = 2;
            struct List
            {
                Plugin& plugin;
                std::vector<Event>& events;
            } given{*this, list};
            const clap_input_events_t ie = {&given, [](const clap_input_events_t* l) { return static_cast<uint32_t>(static_cast<List*>(l->ctx)->events.size()); },
                                            [](const clap_input_events_t* l, uint32_t i) -> const clap_event_header_t* {
                                                auto& all = *static_cast<List*>(l->ctx);
                                                if (all.plugin.amid)
                                                    std::exchange(all.plugin.amid, nullptr)();
                                                return &all.events[i].header;
                                            }};
            const clap_output_events_t oe = {this, push};
            clap_event_transport_t t{};
            t.header = {sizeof t, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0};
            t.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_HAS_TIME_SIGNATURE |
                      (playing ? static_cast<uint32_t>(CLAP_TRANSPORT_IS_PLAYING) : 0u);
            t.tempo = tempo;
            t.tsig_num = t.tsig_denom = 4;
            t.song_pos_beats = playing ? static_cast<clap_beattime>(static_cast<double>(now) / 44100.0 * tempo / 60.0 * CLAP_BEATTIME_FACTOR) : 0;
            clap_process_t pr{};
            pr.steady_time = now;
            pr.frames_count = frames;
            pr.transport = &t;
            pr.audio_inputs = &ib;
            pr.audio_outputs = &ob;
            pr.audio_inputs_count = pr.audio_outputs_count = 1;
            pr.in_events = &ie;
            pr.out_events = &oe;
            const clap_process_status s = p->process(p, &pr);
            check(s != CLAP_PROCESS_ERROR, "process");
            asleep = s == CLAP_PROCESS_SLEEP;
            if (asleep)
            {
                ++a.sleeps;
                if (a.firstSleep < 0)
                    a.firstSleep = at;
            }
            for (uint32_t i = 0; i < frames; ++i)
                silent = silent && std::fabs(ob.data32[0][i]) < 1.0e-6f && std::fabs(ob.data32[1][i]) < 1.0e-6f;
            still = silent ? still + frames : 0;
            a.l.insert(a.l.end(), ob.data32[0], ob.data32[0] + frames);
            a.r.insert(a.r.end(), ob.data32[1], ob.data32[1] + frames);
            at += frames;
            now += frames;
        }
        a.asleep = asleep;
        return a;
    }

    std::vector<uint8_t> save() const
    {
        std::vector<uint8_t> bytes;
        const clap_ostream_t s = {&bytes, [](const clap_ostream_t* st, const void* data, uint64_t n) -> int64_t {
                                      // As a host may: only part of a large write at a time.
                                      n = std::min<uint64_t>(n, 100000);
                                      auto& v = *static_cast<std::vector<uint8_t>*>(st->ctx);
                                      v.insert(v.end(), static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + n);
                                      return static_cast<int64_t>(n);
                                  }};
        check(state->save(p, &s), "save the state");
        return bytes;
    }
    bool load(const std::vector<uint8_t>& bytes)
    {
        std::pair<const std::vector<uint8_t>*, size_t> at{&bytes, 0};
        const clap_istream_t s = {&at, [](const clap_istream_t* st, void* data, uint64_t n) -> int64_t {
                                      auto& a = *static_cast<std::pair<const std::vector<uint8_t>*, size_t>*>(st->ctx);
                                      n = std::min<uint64_t>({n, a.first->size() - a.second, 70001});
                                      if (n > 0)
                                          std::memcpy(data, a.first->data() + a.second, n);
                                      a.second += n;
                                      return static_cast<int64_t>(n);
                                  }};
        return state->load(p, &s);
    }
};

// ---- Sounds to feed it --------------------------------------------------------------------------------------------

// A drum pattern in 120 bpm with a chord under it.
void music(int64_t f, float& l, float& r)
{
    const double t = static_cast<double>(f) / 44100.0;
    const double inBeat = std::fmod(t, 0.5), inHat = std::fmod(t + 0.125, 0.25);
    const auto beat = static_cast<int64_t>(t * 2.0) % 4;
    double x = 0.55 * std::exp(-inBeat * 14.0) * std::sin(2.0 * kPi * (50.0 * inBeat + 3.0 * (1.0 - std::exp(-inBeat * 40.0))));
    const uint32_t n = static_cast<uint32_t>(f) * 2654435761u;
    const double noise = static_cast<double>(static_cast<int32_t>(n ^ (n >> 13) ^ (n << 7))) / 2147483648.0;
    if (beat & 1)
        x += 0.3 * std::exp(-inBeat * 25.0) * noise;
    x += 0.08 * std::exp(-inHat * 90.0) * noise;
    const double bar = std::fmod(t, 2.0);
    const double root = static_cast<int64_t>(t / 2.0) % 2 ? 174.61 : 220.0;
    double chord = 0.0;
    for (double ratio : {1.0, 1.189207, 1.498307, 2.0})
        chord += std::sin(2.0 * kPi * root * ratio * t) + 0.3 * std::sin(4.0 * kPi * root * ratio * t);
    chord *= 0.05 * std::exp(-bar * 1.2);
    l = static_cast<float>(x + chord);
    r = static_cast<float>(x + chord * 0.8 + 0.02 * std::sin(2.0 * kPi * root * 3.0 * t) * std::exp(-bar));
}

struct PresetName
{
    std::string name, key;
};
std::vector<PresetName> presetList()
{
    static std::vector<PresetName> list;
    list.clear();
    const auto* d = gPresets->get_descriptor(gPresets, 0);
    clap_preset_discovery_indexer_t indexer{};
    indexer.clap_version = CLAP_VERSION_INIT;
    indexer.name = "test";
    indexer.declare_filetype = [](const clap_preset_discovery_indexer_t*, const clap_preset_discovery_filetype_t*) { return true; };
    indexer.declare_location = [](const clap_preset_discovery_indexer_t*, const clap_preset_discovery_location_t* l) {
        return l->kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN && ! l->location;
    };
    indexer.declare_soundpack = [](const clap_preset_discovery_indexer_t*, const clap_preset_discovery_soundpack_t*) { return true; };
    indexer.get_extension = [](const clap_preset_discovery_indexer_t*, const char*) -> const void* { return nullptr; };
    const auto* provider = gPresets->create(gPresets, &indexer, d->id);
    check(provider && provider->init(provider), "the preset provider starts");
    clap_preset_discovery_metadata_receiver_t get{};
    get.on_error = [](const clap_preset_discovery_metadata_receiver_t*, int32_t, const char*) {};
    get.begin_preset = [](const clap_preset_discovery_metadata_receiver_t*, const char* name, const char* key) {
        list.push_back({name, key});
        return true;
    };
    get.add_plugin_id = [](const clap_preset_discovery_metadata_receiver_t*, const clap_universal_plugin_id_t* i) {
        check(! std::strcmp(i->abi, "clap") && ! std::strcmp(i->id, gId), "a preset names the plug-in");
    };
    get.set_soundpack_id = [](const clap_preset_discovery_metadata_receiver_t*, const char*) {};
    get.set_flags = [](const clap_preset_discovery_metadata_receiver_t*, uint32_t) {};
    check(provider->get_metadata(provider, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, &get), "the presets are listed");
    provider->destroy(provider);
    return list;
}

// ---- Pictures -----------------------------------------------------------------------------------------------------

struct Picture
{
    static constexpr int kStride = kW + 12, kGuard = 4;
    std::vector<uint32_t> px = std::vector<uint32_t>(static_cast<size_t>(kStride) * (kH + 2 * kGuard), 0x12345678u);
    uint32_t* at(int x, int y) { return &px[static_cast<size_t>((y + kGuard) * kStride + x)]; }
    sixteen_screen_surface_t surface()
    {
        sixteen_screen_surface_t s{};
        s.pixels = at(0, 0);
        s.width = kW;
        s.height = kH;
        s.stride = kStride;
        return s;
    }
    bool guardsIntact()
    {
        for (int y = -kGuard; y < kH + kGuard; ++y)
            for (int x = 0; x < kStride; ++x)
                if ((y < 0 || y >= kH || x >= kW) && *at(x, y) != 0x12345678u)
                    return false;
        return true;
    }
    bool same(Picture& b, int* wx = nullptr, int* wy = nullptr)
    {
        for (int y = 0; y < kH; ++y)
            for (int x = 0; x < kW; ++x)
                if (*at(x, y) != *b.at(x, y))
                {
                    if (wx)
                        *wx = x, *wy = y;
                    return false;
                }
        return true;
    }
};

uint32_t crc32(const uint8_t* p, size_t n, uint32_t c = 0)
{
    c = ~c;
    for (size_t i = 0; i < n; ++i)
    {
        c ^= p[i];
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1)));
    }
    return ~c;
}
void writePng(const std::string& path, Picture& pic)
{
    auto big = [](std::vector<uint8_t>& v, uint32_t x) {
        for (int s = 24; s >= 0; s -= 8)
            v.push_back(static_cast<uint8_t>(x >> s));
    };
    std::vector<uint8_t> raw;
    for (int y = 0; y < kH; ++y)
    {
        raw.push_back(0);
        for (int x = 0; x < kW; ++x)
            for (int s : {16, 8, 0})
                raw.push_back(static_cast<uint8_t>(*pic.at(x, y) >> s));
    }
    std::vector<uint8_t> z = {0x78, 0x01}; // stored, not compressed
    for (size_t i = 0; i < raw.size(); i += 65535)
    {
        const size_t n = std::min<size_t>(65535, raw.size() - i);
        z.push_back(i + n == raw.size());
        for (size_t v : {n & 255, n >> 8, ~n & 255, (~n >> 8) & 255})
            z.push_back(static_cast<uint8_t>(v));
        z.insert(z.end(), raw.begin() + static_cast<long>(i), raw.begin() + static_cast<long>(i + n));
    }
    uint32_t a = 1, b = 0;
    for (uint8_t v : raw)
    {
        a = (a + v) % 65521;
        b = (b + a) % 65521;
    }
    big(z, b << 16 | a);
    std::vector<uint8_t> file = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    auto chunk = [&](const char* type, const std::vector<uint8_t>& data) {
        big(file, static_cast<uint32_t>(data.size()));
        std::vector<uint8_t> body(type, type + 4);
        body.insert(body.end(), data.begin(), data.end());
        file.insert(file.end(), body.begin(), body.end());
        big(file, crc32(body.data(), body.size()));
    };
    std::vector<uint8_t> head;
    big(head, kW);
    big(head, kH);
    for (uint8_t v : {8, 2, 0, 0, 0})
        head.push_back(v);
    chunk("IHDR", head);
    chunk("IDAT", z);
    chunk("IEND", {});
    if (FILE* f = std::fopen(path.c_str(), "wb"))
    {
        std::fwrite(file.data(), 1, file.size(), f);
        std::fclose(f);
    }
}
void writeWav(const std::string& path, const Audio& a)
{
    std::vector<uint8_t> f;
    auto put = [&](uint32_t v, int n) {
        for (int i = 0; i < n; ++i)
            f.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };
    auto tag = [&](const char* s) { f.insert(f.end(), s, s + 4); };
    const auto bytes = static_cast<uint32_t>(a.l.size() * 4);
    tag("RIFF"), put(36 + bytes, 4), tag("WAVE"), tag("fmt "), put(16, 4), put(1, 2), put(2, 2), put(44100, 4), put(176400, 4), put(4, 2), put(16, 2);
    tag("data"), put(bytes, 4);
    for (size_t i = 0; i < a.l.size(); ++i)
        for (float x : {a.l[i], a.r[i]})
            put(static_cast<uint32_t>(std::lrint(std::min(std::max(x, -1.0f), 1.0f) * 32767.0f)) & 0xffff, 2);
    if (FILE* o = std::fopen(path.c_str(), "wb"))
    {
        std::fwrite(f.data(), 1, f.size(), o);
        std::fclose(o);
    }
}

void tap(Plugin& p, int x, int y)
{
    p.screen->touch(p.p, SIXTEEN_TOUCH_DOWN, x, y);
    p.screen->touch(p.p, SIXTEEN_TOUCH_UP, x, y);
}
} // namespace
