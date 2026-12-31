// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// The thirty programs, and how a host finds them as presets. They live inside the .clap, so the preset-discovery provider
// declares one location of kind PLUGIN (no path), lists each one with its key, and names the plug-in it belongs to.
// Projects store the keys: keep them, even when a program gets another name.
//
// Written for this plug-in. What the numbers mean: README.md, "The cores".
#include "programs.h"

#include "dsp/engine.h"
#include "plugins.h"

#include <cstring>
#include <new>

namespace reencode
{

namespace
{
constexpr double kOff = kSyncOff, kStd = kSyncStraight, kTri = kSyncTriplet;
constexpr double kFb = kPlaceFeedback, kEnd = kPlaceOut;
enum Cycle { c8, c4, c2, c1, cHalf, cQuarter, cEighth };
enum Echo { eOff, e32, e16t, e16, e8t, e16d, e8, e4t, e8d, e4, e5of16, e4d, e2, e2d, e1 };
// The first operator of CUT: when it cuts
enum { kNone, kAll, kAlternate, kFourth, kRandom };
constexpr int kClear = 1;
} // namespace

const Program kBlank = {"blank", "Blank", kCpu, {kNop1, 0, 0, kNop2, 0, 0, 0.5, kOff, c1, 0, 0, 0, 0, kEnd, 0, 0, 0, 0, 1}, ""};

// clang-format off
const Program kFactory[kPrograms] = {
    // key, name, core, {instruction 1, instruction 2, freq, sync, cycle, rev, in, limiter, filter, place, fb, flip, inv, out, mix},
    // formula, duck, fall, splice, smooth, bass, echo, memory (or the one of 12 bits), bits, rate, mutate
    // A: grooves and echoes
    {"quarter-echo",    "Dotted Groove",    kCut, {kAll,       0x33, 0x09, kForwards,  0x00, 0x00, 0.5, kStd, c2, 0, 0,     0, 0,      kFb,  0.48, 1, 0, 0,      1},    "", 0.55, 0,     0.433, 0.9, 0.574, e8d,  kClear, 16, 1,    0.2},
    {"crossed-echo",    "Dotted Echo",      kCut, {kNone,      0x00, 0x00, kForwards,  0x00, 0x00, 0.5, kStd, c2, 0, 0,     0, 0,      kFb,  0.72, 1, 0, 0,      1},    "", 0.35, 0,     0.5,   0.9, 0.574, e8d,  kClear},
    {"dotted-echo",     "Glass Rolls",      kCut, {kAll,       0x15, 0x0c, kForwards,  0x00, 0x00, 0.5, kStd, c2, 0, 0,     0, 0.2,    kFb,  0.45, 1, 0, 0,      1},    "", 0.55, 0.7,   0.354, 0.9, 0.574, e4d,  kClear, 16, 1,    0.2},
    {"worn-reel",       "Two Five Five",    kCut, {kAll,       0x7f, 0x12, kForwards,  0x00, 0x00, 0.5, kStd, c1, 0, 0,     0, 0,      kFb,  0.3,  1, 0, 0,      1},    "", 0.5,  0,     0.354, 0.9, 0.574, e8d,  kClear},
    {"tin-bath",        "Scratch Pass",     kCut, {kAll,       0x25, 0x00, kForwards,  0x03, 0x00, 0.5, kStd, c2, 0, 0,     0, 0,      kFb,  0.3,  1, 0, 0,      1},    "", 0.5,  0,     0.433, 0.9, 0.477, e8,   kClear, 16, 1,    0.25},
    {"wide-chorus",     "Three On Four",    kCut, {kAll,       0xff, 0x11, kForwards,  0x00, 0x00, 0.5, kStd, c1, 0, 0,     0, 0,      kFb,  0.3,  1, 0, 0,      0.65}, "", 0.45, 0.5,   0.354, 0.9, 0.699, e8d,  kClear},
    {"jet-stream",      "Shuffled Deck",    kCut, {kRandom,    0x7f, 0x10, kForwards,  0x20, 0x00, 0.5, kStd, c2, 0, 0,     0, 0,      kFb,  0.35, 1, 0, 0,      1},    "", 0.5,  0,     0.354, 0.9, 0.574, e8d,  kClear, 16, 1,    0.5},
    {"long-shadow",     "Down A Fourth",    kCut, {kAll,       0x36, 0x20, kForwards,  0x01, 0x00, 0.5, kStd, c2, 0, 0,     0, -0.12,  kFb,  0.5,  1, 0, 0,      1},    "", 0.5,  0,     0.612, 0.9, 0.574, e4d,  kClear},
    {"tap-room",        "Dub Triplets",     kCut, {kNone,      0x00, 0x00, kForwards,  0x00, 0x00, 0.5, kStd, c2, 0, 0,     0, -0.36,  kFb,  0.84, 1, 0, 0,      1},    "", 0.45, 0,     0.5,   0.9, 0.574, e4t,  kClear},
    {"sixteenth-rain",  "Thin Air",         kCut, {kAll,       0x01, 0x08, kForwards,  0x00, 0x00, 0.5, kStd, c2, 0, 0,     0, 0.45,   kFb,  0.86, 1, 0, 0,      1},    "", 0.45, 0,     0.433, 0.9, 0.653, e16d, kClear},
    // B: fills, and pieces that turn
    {"say-it-twice",    "Skipping Disc",    kCut, {kAll,       0x07, 0x07, kForwards,  0x00, 0x00, 0.5, kStd, c2, 0, 0,     0, 0,      kFb,  0.25, 1, 0, 0,      1},    "", 0.5,  0.5,   0.25,  0.9, 0,     e8d,  kClear},
    {"eighth-stutter",  "Last Beat",        kCut, {kAll,       0x01, 0x18, kForwards,  0x00, 0x00, 0.5, kStd, c2, 0, 0.304, 1, -0.325, kFb,  0.42, 1, 0, -0.215, 1},    "", 0.5,  0.6,   0.433, 0.9, 0.574, e8d},
    {"drum-roll",       "Rising Roll",      kCut, {kAll,       0x03, 0x3c, kForwards,  0x02, 0x00, 0.5, kStd, c2, 0, 0,     0, 0,      kFb,  0.35, 1, 0, 0,      1},    "", 0.5,  -0.85, 0.25,  0.9, 0.574, e8d,  kClear},
    {"traded-quarters", "Wrong Order",      kCut, {kAll,       0x7e, 0x00, kForwards,  0x50, 0x00, 0.5, kStd, c2, 0, 0,     0, 0,      kFb,  0.3,  1, 0, 0,      1},    "", 0.5,  0,     0.433, 0.9, 0,     e8,   kClear, 16, 1,    0.35},
    {"back-eighths",    "Backwards Answer", kCut, {kAll,       0x11, 0x00, kBackwards, 0x00, 0x00, 0.5, kStd, c2, 0, 0.304, 1, -0.336, kFb,  0.5,  1, 0, -0.215, 1},    "", 0.5,  0,     0.75,  0.9, 0.574, e8d},
    {"half-speed",      "Half Speed",       kCut, {kAll,       0x11, 0x00, kHalf,      0x00, 0x00, 0.5, kStd, c2, 0, 0.304, 1, -0.354, kFb,  0.48, 1, 0, -0.215, 1},    "", 0.5,  0,     0.661, 0.9, 0.574, e4d},
    {"turnaround",      "Rewind",           kCut, {kAll,       0x5a, 0x10, kBackwards, 0x00, 0x00, 0.5, kStd, c2, 0, 0,     0, 0,      kFb,  0.4,  1, 0, 0,      1},    "", 0.5,  0,     0.5,   0.9, 0.574, e8d,  kClear},
    {"quarter-scratch", "Double Take",      kCut, {kAll,       0x12, 0x10, kDouble,    0x00, 0x00, 0.5, kStd, c2, 0, 0.304, 1, -0.336, kFb,  0.45, 1, 0, -0.215, 0.9},  "", 0.5,  0,     0.5,   0.9, 0.574, e8d},
    {"step-edit",       "Tape Stop",        kCut, {kAlternate, 0x01, 0x00, kStop,      0x00, 0x00, 0.5, kStd, c2, 0, 0.304, 1, -0.374, kFb,  0.55, 1, 0, -0.215, 1},    "", 0.5,  0,     0.661, 0.9, 0.574, e4},
    {"loose-tape",      "Everything Moves", kCut, {kNone,      0x00, 0x00, kForwards,  0x00, 0x00, 0.5, kStd, c2, 0, 0,     0, 0,      kFb,  0.35, 1, 0, 0,      1},    "", 0.5,  0,     0.433, 0.9, 0.477, e8d,  kClear, 16, 1,    0.9},
    // C: colour, and the other cores
    {"six-kilohertz",   "Buried",           kCut, {kAll,       0x33, 0x04, kForwards,  0x10, 0x00, 0.5, kStd, c8, 0, 0.43,  1, -0.433, kFb,  0.6,  1, 0, -0.333, 0.7},  "", 0.5,  0,     0.612, 1,   0.477, e8d},
    {"bit-rot",         "Split Current",    kCut, {kAll,       0x5a, 0x20, kForwards,  0x00, 0x00, 0.5, kTri, c2, 0, 0.333, 1, -0.36,  kFb,  0.5,  1, 0, -0.236, 0.6},  "", 0.5,  0.5,   0.5,   0.9, 0.699, e4t},
    {"red-line",        "Red Line",         kCut, {kAll,       0x22, 0x08, kForwards,  0x20, 0x00, 0.5, kStd, c2, 0, 0.544, 0, -0.347, kFb,  0.45, 1, 0, -0.408, 0.75}, "", 0.55, 0,     0.5,   0.8, 0.574, e8},
    {"howl",            "Wire Dub",         kCut, {kFourth,    0x01, 0x08, kForwards,  0x00, 0x00, 0.5, kStd, c2, 0, 0.304, 1, -0.444, kFb,  0.88, 1, 0, -0.236, 0.55}, "", 0.72, 0,     0.5,   0.9, 0.699, e8d},
    {"octave-ghost",    "Falling Bits",     kCut, {kAll,       0x11, 0x09, kForwards,  0x00, 0x00, 0.5, kStd, c2, 0, 0,     0, 0,      kFb,  0.8,  1, 0, 0,      1},    "", 0.35, 0,     0.433, 0,   0.574, e8d,  kClear, 5,  0.66},
    {"fold-line",       "Charcoal",         kBit, {3,          0x30, 0x07, 3,          0x44, 0x94, 0.5, kStd, c1, 0, 0.16,  1, -0.29,  kEnd, 0.06, 0, 0, 0.21,   0.56}, "", 0.25, 0,     0,     0.8, 0.574},
    {"bell-jar",        "Cold Iron",        kRng, {1,          0xa8, 0xb0, 4,          0xd8, 0xcc, 0.5, kStd, c1, 0, 0.13,  1, -0.34,  kFb,  0.48, 1, 0, 0.325,  0.4},  "", 0.37, 0,     0,     0.8, 0.574},
    {"under-twin",      "Sub Choir",        kPit, {3,          0xf4, 0x00, 4,          0xd0, 0xd8, 0.5, kStd, c1, 0, 0.12,  1, -0.4,   kFb,  0.44, 1, 0, 0.29,   0.42}, "", 0.5,  0,     0,     0.8, 0.574},
    {"talking-loop",    "Night Call",       kVox, {1,          0x90, 0x10, 2,          0x05, 0xa0, 0.5, kStd, c1, 0, 0.18,  1, -0.26,  kEnd, 0.19, 0, 0, 0.2,    0.37}, "", 0.28, 0,     0,     0.8, 0.574},
    {"small-print",     "Pump",             kUsr, {3,          0x10, 0x00, 0,          0x20, 0x00, 0.5, kStd, c2, 0, 0.1,   1, -0.35,  kFb,  0.32, 1, 0, 0.25,   0.8},  "64+((t&8191)*3>>7)", 0.52, 0,     0,     0.9, 0.574},
};
// clang-format on

void valuesOf(const Program& program, double* values)
{
    values[iCore] = program.core;
    for (int k = iOp1; k < iText; ++k)
        values[k] = program.value[k - iOp1];
    textToValues(program.formula, values + iText);
    values[iDuck] = program.duck;
    values[iFall] = program.fall;
    values[iSplice] = program.splice;
    values[iSmooth] = program.smooth;
    values[iBass] = program.bass;
    values[iEcho] = program.echo;
    values[iMemory] = program.memory;
    values[iBits] = program.bits;
    values[iRate] = program.rate;
    values[iMutate] = program.mutate;
}

namespace
{
const clap_preset_discovery_provider_descriptor_t kProvider = {CLAP_VERSION_INIT, "com.hdslave.re-encode-presets", "re:encode", "hdslave"};

struct Provider
{
    clap_preset_discovery_provider_t clap;
    const clap_preset_discovery_indexer_t* indexer;
};

bool providerInit(const clap_preset_discovery_provider_t* p)
{
    const auto* indexer = static_cast<Provider*>(p->provider_data)->indexer;
    const clap_preset_discovery_location_t location = {CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT, "re:encode",
                                                       CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr};
    return indexer->declare_location(indexer, &location);
}

void providerDestroy(const clap_preset_discovery_provider_t* p) { delete static_cast<Provider*>(p->provider_data); }

bool providerMetadata(const clap_preset_discovery_provider_t*, uint32_t kind, const char* location,
                      const clap_preset_discovery_metadata_receiver_t* receiver)
{
    if (kind != CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN || location != nullptr)
        return false;
    const clap_universal_plugin_id_t plugin = {"clap", kDescriptor.id};
    for (const Program& program : kFactory)
    {
        if (! receiver->begin_preset(receiver, program.name, program.key))
            break; // the host wants no more
        receiver->add_plugin_id(receiver, &plugin);
        receiver->set_flags(receiver, CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT);
    }
    return true;
}

const void* providerExtension(const clap_preset_discovery_provider_t*, const char*) { return nullptr; }

uint32_t factoryCount(const clap_preset_discovery_factory_t*) { return 1; }

const clap_preset_discovery_provider_descriptor_t* factoryDescriptor(const clap_preset_discovery_factory_t*, uint32_t index)
{
    return index == 0 ? &kProvider : nullptr;
}

const clap_preset_discovery_provider_t* factoryCreate(const clap_preset_discovery_factory_t*,
                                                      const clap_preset_discovery_indexer_t* indexer, const char* id)
{
    if (! indexer || ! id || std::strcmp(id, kProvider.id) != 0)
        return nullptr;
    auto* p = new (std::nothrow) Provider;
    if (! p)
        return nullptr;
    p->clap = {&kProvider, p, providerInit, providerDestroy, providerMetadata, providerExtension};
    p->indexer = indexer;
    return &p->clap;
}
} // namespace

const clap_preset_discovery_factory_t kPresetDiscoveryFactory = {factoryCount, factoryDescriptor, factoryCreate};

} // namespace reencode
