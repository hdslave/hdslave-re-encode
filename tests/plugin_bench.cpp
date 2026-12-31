// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// The whole plug-in under tools/cost.sh, which counts the instructions between bench_begin and bench_end: each program for
// 64 frames, what costs more than usual in one block, a silent track, and the panel.
//   plugin-bench          names the scenes
//   plugin-bench SCENE    runs one
#include "canvas.h"
#include "reencode.h"
#include "plugins.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" __attribute__((used, noinline)) void bench_begin() { __asm__ volatile("" : : : "memory"); }
extern "C" __attribute__((used, noinline)) void bench_end() { __asm__ volatile("" : : : "memory"); }

namespace
{
using namespace reencode;

const char* const kOther[] = {"worst",        "worst-bit",    "worst-seq",  "worst-tap",    "worst-rng",     "worst-pit",    "worst-vox",     "worst-usr",    "worst-cut",
                              "worst-clear",
                              "bounce",       "worst-turned", "programs",   "program-keys", "resets",        "wake",         "asleep",        "asleep-turned",
                              "paint-full-0", "paint-full-1", "paint-full-2", "paint-full-3", "paint-full-4", "paint-moving-0", "paint-moving-1", "paint-moving-2",
                              "paint-moving-3", "paint-moving-4"};

const void* noExtension(const clap_host_t*, const char*) { return nullptr; }
void nothing(const clap_host_t*) {}
const clap_host_t kHost = {CLAP_VERSION_INIT, nullptr, "bench", "", "", "1", noExtension, nothing, nothing, nothing};

const clap_plugin_t* plugin = nullptr;
int64_t now = 0;
uint32_t noise = 1, hash = 2166136261u;
union Event
{
    clap_event_header_t header;
    clap_event_note_t note;
    clap_event_param_value_t value;
};
std::vector<Event> events; // for the next block

void set(Param p, double v, uint32_t at = 0)
{
    Event e{};
    e.value.header = {sizeof(clap_event_param_value_t), at, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
    e.value.param_id = idOf(p);
    e.value.note_id = -1;
    e.value.port_index = e.value.channel = e.value.key = -1;
    e.value.value = v;
    events.push_back(e);
}
void key(int k, uint32_t at)
{
    Event e{};
    e.note = {{sizeof(clap_event_note_t), at, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_ON, 0}, -1, 0, 0, static_cast<int16_t>(k), 0.8};
    events.push_back(e);
}

void block(bool measured, bool silent = false)
{
    alignas(16) float in[2][64], out[2][64];
    for (int i = 0; i < 64; ++i)
    {
        noise ^= noise << 13;
        noise ^= noise >> 17;
        noise ^= noise << 5;
        const double t = static_cast<double>(now + i) / 44100.0, beat = std::fmod(t, 0.5);
        const double x = 0.4 * std::exp(-beat * 9.0) * std::sin(2.0 * 3.14159265 * 90.0 * beat) + 0.1 * std::sin(2.0 * 3.14159265 * 330.0 * t) +
                         0.05 * static_cast<double>(static_cast<int32_t>(noise)) / 2147483648.0;
        in[0][i] = silent ? 0.0f : static_cast<float>(x);
        in[1][i] = silent ? 0.0f : static_cast<float>(x * 0.8);
    }
    float *ip[2] = {in[0], in[1]}, *op[2] = {out[0], out[1]};
    clap_audio_buffer_t ib{}, ob{};
    ib.data32 = ip;
    ob.data32 = op;
    ib.channel_count = ob.channel_count = 2;
    clap_event_transport_t t{};
    t.header = {sizeof t, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0};
    t.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_IS_PLAYING;
    t.tempo = 120.0;
    t.song_pos_beats = static_cast<clap_beattime>(static_cast<double>(now) / 22050.0 * CLAP_BEATTIME_FACTOR);
    const clap_input_events_t ie = {nullptr, [](const clap_input_events_t*) { return static_cast<uint32_t>(events.size()); },
                                    [](const clap_input_events_t*, uint32_t i) -> const clap_event_header_t* { return &events[i].header; }};
    const clap_output_events_t oe = {nullptr, [](const clap_output_events_t*, const clap_event_header_t*) { return true; }};
    clap_process_t p{};
    p.steady_time = now;
    p.frames_count = 64;
    p.transport = &t;
    p.audio_inputs = &ib;
    p.audio_outputs = &ob;
    p.audio_inputs_count = p.audio_outputs_count = 1;
    p.in_events = &ie;
    p.out_events = &oe;
    if (measured)
        bench_begin();
    plugin->process(plugin, &p);
    if (measured)
        bench_end();
    now += 64;
    events.clear();
    for (const auto& channel : out)
        for (float v : channel)
        {
            uint32_t w;
            std::memcpy(&w, &v, sizeof w);
            hash = (hash ^ w) * 16777619u;
        }
}

// The most the panel can ask for: both instructions busy, the fastest clock, everything on. Whichever program is there.
void worst(int core = kCpu)
{
    const std::pair<Param, double> all[] = {{pCore, kCpu}, {pMemory, 0}, {pBits, 5}, {pRate, 0.4}, {pMutate, 0}, {pEcho, 0}, {pReverse, 0}, {pDuck, 0.5}, {pSmooth, 0.9}, {pBass, 0.6}, {pFall, 0.5}, {pSplice, 0.5},
                                            {pOp1, kOsc}, {pHigh1, 0x90}, {pLow1, 0xa0}, {pOp2, kSub}, {pHigh2, 0xb4}, {pLow2, 0xa8}, {pFreq, 1.0}, {pSync, 0},
                                            {pLimiter, 1}, {pFilter, -0.3}, {pPlace, kPlaceFeedback}, {pFeedback, 0.9}, {pInput, 0.3}, {pMix, 0.5}};
    for (const auto& a : all)
        set(a.first, a.second);
    static constexpr struct
    {
        int one, two, word;
    } kMost[kCores] = {{kOsc, kSub, 0}, {3, 3, 0x4567}, {4, 4, 0x5724}, {4, 4, 0xffff}, {4, 2, 0x90a0}, {3, 3, 0x0cf4}, {3, 4, 0x1839}, {4, 4, 0x90a0}, {4, 3, 0xff0c}};
    if (core != kCpu)
    {
        const auto& m = kMost[core];
        for (const auto& [p, v] : {std::pair<Param, int>{pCore, core}, {pOp1, m.one}, {pOp2, m.two}, {pHigh1, m.word >> 8}, {pHigh2, m.word >> 8}, {pLow1, m.word & 255}, {pLow2, m.word & 255}})
            set(p, v);
    }
    block(false);
}
} // namespace

int main(int argc, char** argv)
{
    events.reserve(256); // the events are handed over by address
    if (argc < 2)
    {
        for (const Program& p : kFactory)
            std::puts(p.key);
        for (const char* s : kOther)
            std::puts(s);
        return 0;
    }
#if defined(__arm__)
    uint32_t mode; // as DriftOS's audio thread: tiny numbers are nought
    __asm__ volatile("vmrs %0, fpscr" : "=r"(mode));
    __asm__ volatile("vmsr fpscr, %0" : : "r"(mode | (1u << 24)));
#endif
    const std::string scene = argv[1];
    plugin = createPlugin(&kHost);
    plugin->init(plugin);
    ReEncode& m = *static_cast<ReEncode*>(PluginBase::from(plugin));
    const bool preset = m.loadPreset(scene.c_str());
    static_cast<const sixteen_plugin_audio_input_t*>(plugin->get_extension(plugin, SIXTEEN_EXT_AUDIO_INPUT))->set_source(plugin, SIXTEEN_INPUT_TRACK);
    plugin->activate(plugin, 44100.0, 1, 64);
    plugin->start_processing(plugin);
    if (scene == "bounce")
    {
        // From the first frame to the one after the last, at the fastest clock
        worst();
        m.press(ReEncode::kBounce);
        for (int i = 0; i < 800; ++i)
            block(true);
    }
    else if (preset || (scene.rfind("worst", 0) == 0 && scene != "worst-turned"))
    {
        if (scene == "worst-clear") // CUT again, with the clear memory and all that takes from it
        {
            worst(kCut);
            set(pMemory, 1);
            set(pMutate, 0.5);
        }
        static const char* const kOf[kCores] = {"worst", "worst-bit", "worst-seq", "worst-tap", "worst-rng", "worst-pit", "worst-vox", "worst-usr", "worst-cut"};
        for (int core = 0; core < kCores; ++core)
            if (scene == kOf[core])
            {
                if (core == kUsr)
                    m.takeFormula("t*(t>>9&a|t>>11&b)^n*(t>>5%7)+(n<<2)-(a*b>>3)");
                worst(core);
            }
        for (int i = 0; i < 1600; ++i)
            block(i >= 600);
    }
    else if (scene == "worst-turned")
    {
        // Every knob turned by the song in every block, at another frame each
        worst();
        for (int i = 0; i < 1000; ++i)
        {
            const double t = 0.0005 * (i % 500);
            set(pInput, 0.2 + t, 3);
            set(pFilter, -0.5 + t, 9);
            set(pFeedback, 0.5 + t, 17);
            set(pOutput, 0.0 + t, 29);
            set(pMix, 0.5 + t, 41);
            set(pLow2, i % 256, 55);
            block(i >= 200);
        }
    }
    else if (scene == "programs" || scene == "program-keys")
    {
        const bool keys = scene == "program-keys";
        if (keys)
            set(pNotes, 3);
        for (int i = 0; i < 900; ++i)
        {
            if (keys)
                key(60 + i % 30, 13);
            else
                set(pProgram, i % 30, 13);
            block(i >= 300);
        }
    }
    else if (scene == "resets")
    {
        worst();
        for (int i = 0; i < 1200; ++i)
        {
            if (i % 40 == 0)
                set(pReset, 1, 5);
            if (i % 40 == 2)
                set(pReset, 0, 5);
            block(i >= 400);
        }
    }
    else if (scene == "wake")
    {
        set(pFeedback, 0.0);
        for (int n = 0; n < 12; ++n)
        {
            for (int i = 0; i < 100; ++i)
                block(i == 0);
            for (int i = 0; i < 4000; ++i)
                block(false, true);
        }
    }
    else if (scene == "asleep" || scene == "asleep-turned")
    {
        // A silent track, and the same while the song turns six of its knobs
        for (int i = 0; i < 2200; ++i)
        {
            if (scene == "asleep-turned" && i >= 1000)
                for (const Param p : {pFreq, pInput, pFilter, pFeedback, pOutput, pMix})
                    set(p, 0.2 + 0.0005 * (i - 1000));
            block(i >= 1200, true);
        }
    }
    else if (scene.rfind("paint-", 0) == 0)
    {
        std::vector<uint32_t> pixels(780 * 285);
        Canvas c(pixels.data(), 780, 285, 780);
        m.screen().open(780, 285);
        m.screenOpen(true);
        const int x = (scene.back() - '0') * 156 + 78;
        m.screen().touch(SIXTEEN_TOUCH_DOWN, x, 268);
        m.screen().touch(SIXTEEN_TOUCH_UP, x, 268);
        sixteen_screen_rect_t dirty[SIXTEEN_SCREEN_MAX_DIRTY];
        m.screen().paint(c, true, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
        for (int i = 0; i < 800; ++i)
            block(false);
        for (int n = 0; n < 40; ++n)
        {
            for (int i = 0; i < 23; ++i)
                block(false);
            bench_begin();
            m.screen().paint(c, scene.rfind("paint-full", 0) == 0, dirty, SIXTEEN_SCREEN_MAX_DIRTY);
            bench_end();
        }
        for (uint32_t p : pixels)
            hash = (hash ^ p) * 16777619u;
    }
    else
        return 2;
    std::printf("%s %08x\n", scene.c_str(), hash);
    plugin->stop_processing(plugin);
    plugin->deactivate(plugin);
    plugin->destroy(plugin);
    return 0;
}
