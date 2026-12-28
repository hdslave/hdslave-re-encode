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
constexpr double kOff = kSyncOff, kStd = kSyncStraight;
constexpr double kFb = kPlaceFeedback, kEnd = kPlaceOut;
enum Cycle { c8, c4, c2, c1, cHalf, cQuarter, cEighth };
// Operators of the other cores (words.cpp).
enum { kClear = 1, kAll = 1, kAlternate = 2, kAny = 4, kSixteen = 1, kRoom = 4, kSine = 1, kDuo = 3, kGrains = 1, kMan = 1, kMouthMix = 2, kGen = 4 };
} // namespace

const Program kBlank = {"blank", "Blank", kCpu, {kNop1, 0, 0, kNop2, 0, 0, 0.5, kOff, c1, 0, 0, 0, 0, kEnd, 0, 0, 0, 0, 1}, ""};

// clang-format off
const Program kFactory[kPrograms] = {
    // key, name                                  core  instruction 1     instruction 2     freq   sync  cycle    rev  in     lim filter place  fb   flip inv out    mix   formula, duck
    // A: echoes and time
    {"quarter-echo",      "Quarter Echo",      kCpu, {kNop1, 0,    0,    kSub,  0xf0, 0xf0, 0.5,    kStd, cHalf,   0, 0,    1, -0.34, kFb,  0.49, 0, 0, 0,     0.40}, "", 0.52},
    {"crossed-echo",      "Crossed Echo",      kCpu, {kOsc,  0x86, 0x38, kSub,  0xe0, 0xe8, 0.5,    kStd, cHalf,   0, 0,    1, -0.35, kFb,  0.53, 1, 0, 0.18,  0.36}, "", 0.68},
    {"dotted-echo",       "Dotted Echo",       kCpu, {kRnd,  0x89, 0x46, kSub,  0xe8, 0xe8, 0.5,    kStd, cHalf,   0, 0,    1, -0.41, kFb,  0.62, 0, 0, 0.16,  0.34}, "", 0.58},
    {"worn-reel",         "Worn Reel",         kCpu, {kRnd,  0x9c, 0x74, kSub,  0xde, 0xde, 0.5,    kOff, cHalf,   0, 0.24, 1, -0.38, kFb,  0.55, 0, 0, -0.12, 0.38}, "", 0.48},
    {"tin-bath",          "Tin Bath",          kCpu, {kNop1, 0,    0,    kSub,  0x84, 0x8b, 0.5,    kOff, cHalf,   0, 0,    1, -0.31, kFb,  0.75, 1, 0, 0,     0.32}, "", 0.55},
    {"wide-chorus",       "Wide Chorus",       kCpu, {kOsc,  0x8e, 0x77, kSub,  0x90, 0x92, 0.5,    kOff, cHalf,   0, 0,    0, 0,     kEnd, 0,    0, 0, 0,     0.40}, "", 0.2},
    {"jet-stream",        "Jet Stream",        kCpu, {kOsc,  0x83, 0x70, kSub,  0x08, 0x08, 0.6667, kOff, cHalf,   0, 0,    1, 0,     kEnd, 0.63, 0, 1, 0,     0.36}, "", 0.33},
    {"long-shadow",       "Long Shadow",       kCpu, {kNop1, 0,    0,    kSub,  0xe0, 0xe8, 0.5,    kStd, c2,      0, 0.24, 1, -0.40, kFb,  0.59, 1, 0, 0,     0.34}, "", 0.73},
    {"tap-room",          "Tap Room",          kTap, {kRoom, 0xb5, 0x6d, kRoom, 0x6e, 0xdb, 0.5,    kOff, cHalf,   0, 0,    1, -0.32, kFb,  0.62, 1, 0, 0,     0.33}, "", 0.58},
    {"sixteenth-rain",    "Sixteenth Rain",    kTap, {kSixteen, 0x10, 0x24, kSixteen, 0x08, 0x49, 0.5,    kStd, c1,      0, 0,    1, -0.32, kFb,  0.45, 0, 0, 0.16,  0.38}, "", 0.64},
    // B: with the beat, the whole sound
    {"say-it-twice",      "Say It Twice",      kCpu, {kAnd,  0x80, 0x00, kNop2, 0,    0,    0.5,    kStd, c1,      0, 0,    1, 0,     kEnd, 0,    0, 0, 0,     1.00}, "", 0},
    {"eighth-stutter",    "Eighth Stutter",    kCpu, {kAnd,  0x20, 0x00, kMsk,  0x11, 0,    0.5,    kStd, c1,      0, 0,    1, 0,     kEnd, 0,    0, 0, 0,     0.81}, "", 0.28},
    {"drum-roll",         "Drum Roll",         kCpu, {kAnd,  0x18, 0x00, kMsk,  0x05, 0,    0.5,    kStd, c1,      0, 0,    1, -0.19, kEnd, 0,    0, 0, 0,     0.74}, "", 0.42},
    {"traded-quarters",   "Traded Quarters",   kCpu, {kNop1, 0,    0,    kXor,  0x40, 0x00, 0.5,    kStd, c1,      0, 0,    1, 0,     kEnd, 0,    0, 0, 0,     0.76}, "", 0.3},
    {"back-eighths",      "Backward Eighths",  kCpu, {kNop1, 0,    0,    kXor,  0x1f, 0xff, 0.5,    kStd, c1,      0, 0,    1, -0.23, kEnd, 0,    0, 0, 0.26,  0.65}, "", 0.25},
    {"half-speed",        "Half Speed",        kCpu, {kMul,  0x00, 0x80, kNop2, 0,    0,    0.5,    kStd, c1,      0, 0,    1, -0.22, kEnd, 0,    0, 0, 0.28,  0.55}, "", 0.19},
    {"turnaround",        "Turnaround",        kCpu, {kMul,  0x81, 0x00, kMsk,  0x24, 0x00, 0.5,    kStd, c1,      0, 0,    1, 0,     kEnd, 0,    0, 0, 0,     0.80}, "", 0.24},
    {"quarter-scratch",   "Quarter Scratch",   kCpu, {kOsc,  0x40, 0xd8, kMsk,  0x53, 0,    0.5,    kStd, c1,      0, 0,    1, -0.18, kEnd, 0,    0, 0, 0,     0.61}, "", 0.44},
    {"step-edit",         "Step Edit",         kSeq, {kAll,  0x00, 0x05, kAlternate, 0x03, 0x26, 0.5,    kStd, c1,      0, 0,    1, 0,     kEnd, 0,    0, 0, 0.12,  0.78}, "", 0.38},
    {"loose-tape",        "Loose Tape",        kSeq, {kAny,  0x02, 0x05, kAny,  0x03, 0x96, 0.5,    kStd, c1,      0, 0,    1, 0,     kEnd, 0,    0, 0, 0,     0.72}, "", 0.32},
    // C: ruin, and other machines
    {"six-kilohertz",     "Six Kilohertz",     kCpu, {kNop1, 0,    0,    kNop2, 0,    0,    0.068,  kOff, c1,      0, 0.24, 1, 0,     kEnd, 0,    0, 0, -0.19, 1.00}, "", 0},
    {"bit-rot",           "Bit Rot",           kCpu, {kNop1, 0,    0,    kXor,  0x01, 0x55, 0.25,   kOff, c1,      0, 0,    1, -0.22, kEnd, 0,    0, 0, 0.22,  0.40}, "", 0.34},
    {"red-line",          "Red Line",          kCpu, {kNop1, 0,    0,    kNop2, 0,    0,    0.5,    kOff, c1,      0, 0.51, 0, -0.27, kEnd, 0,    0, 0, -0.46, 0.62}, "", 0.19},
    {"howl",              "Howl",              kCpu, {kNop1, 0,    0,    kSub,  0x78, 0x7c, 0.5,    kOff, c1,      0, -0.33, 1, -0.41, kFb,  1.05, 1, 0, -0.30, 0.37}, "", 0.62},
    {"octave-ghost",      "Octave Ghost",      kCpu, {kMul,  0x02, 0x00, kSub,  0xc0, 0xb8, 0.5,    kStd, cQuarter, 0, 0,    1, -0.34, kFb,  0.55, 1, 0, 0,     0.35}, "", 0.50},
    {"fold-line",         "Fold Line",         kBit, {kClear, 0x00, 0x1f, kXor,  0x02, 0x00, 0.5,    kOff, c1,      0, 0.20, 1, -0.35, kEnd, 0,    0, 0, -0.38, 0.38}, "", 0.53},
    {"bell-jar",          "Bell Jar",          kRng, {kSine, 0xb0, 0xcd, kSub,  0xda, 0xd0, 0.5,    kOff, c1,      0, 0,    1, -0.31, kFb,  0.34, 1, 0, 0,     0.35}, "", 0.57},
    {"under-twin",        "Under Twin",        kPit, {kDuo,  0xf4, 0x07, kGrains, 0xc0, 0x98, 0.5,    kOff, c1,      0, 0,    1, -0.31, kEnd, 0.24, 0, 0, 0.24,  0.40}, "", 0.39},
    {"talking-loop",      "Talking Loop",      kVox, {kMan,  0x10, 0x39, kMouthMix, 0x05, 0x14, 0.5,    kStd, c1,      0, 0.17, 1, -0.27, kEnd, 0,    0, 0, 0.22,  0.40}, "", 0.46},
    {"small-print",       "Small Print",       kUsr, {kGen,  0x05, 0x03, kNop2, 0x00, 0x2a, 0.25,   kOff, c1,      0, 0.24, 1, -0.39, kEnd, 0,    0, 0, 0,     0.29}, "t*(t>>9&a|t>>11&b)", 0.61},
};
// clang-format on

void valuesOf(const Program& program, double* values)
{
    values[iCore] = program.core;
    for (int k = iOp1; k < iText; ++k)
        values[k] = program.value[k - iOp1];
    textToValues(program.formula, values + iText);
    values[iDuck] = program.duck;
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
