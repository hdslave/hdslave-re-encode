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
constexpr double kOff = kSyncOff, kStd = kSyncStraight, kDot = kSyncDotted, kTri = kSyncTriplet;
constexpr double kFb = kPlaceFeedback, kEnd = kPlaceOut;
enum Cycle { c8, c4, c2, c1, cHalf, cQuarter, cEighth };
// Operators of the other cores (words.cpp).
enum
{
    kAll = 1, kAlternate = 2, kFourth = 3, kSixteen = 1, kThirtyTwo = 2, kRoll = 3, kCrush = 3,
    kSine = 1, kDuo = 3, kMan = 1, kMouthMix = 2, kDelay = 2
};
} // namespace

const Program kBlank = {"blank", "Blank", kCpu, {kNop1, 0, 0, kNop2, 0, 0, 0.5, kOff, c1, 0, 0, 0, 0, kEnd, 0, 0, 0, 0, 1}, ""};

// clang-format off
const Program kFactory[kPrograms] = {
    // key                name                core   instruction 1           instruction 2           freq   sync  cycle     rev in   lim filter place fb   flip inv out  mix    formula, duck
    // A: dub and cross-rhythms
    {"quarter-echo",     "Afterglow",        kCpu, {kNop1,      0x00, 0x00, kSub,       0xf0, 0xe8, 0.50,  kStd, cHalf,    0, 0.10, 1, -0.38, kFb,  0.53, 1, 0, 0,     0.37}, "", 0.57},
    {"crossed-echo",     "Low Orbit",        kCpu, {kOsc,       0x86, 0x4a, kSub,       0xd8, 0xd0, 0.50,  kStd, c1,       0, 0.15, 1, -0.31, kFb,  0.45, 1, 0, 0.26,  0.40}, "", 0.63},
    {"dotted-echo",      "Three Corners",    kTap, {kSixteen,   0x10, 0x82, kSixteen,   0x04, 0x20, 0.50,  kStd, c1,       0, 0.12, 1, -0.37, kFb,  0.49, 1, 0, 0.14,  0.43}, "", 0.52},
    {"worn-reel",        "Late Train",       kCpu, {kRnd,       0x97, 0x68, kSub,       0xd1, 0xd9, 0.50,  kStd, c1,       0, 0.18, 1, -0.4,  kFb,  0.47, 1, 0, 0.235, 0.35}, "", 0.64},
    {"tin-bath",         "Triplet Well",     kCpu, {kNop1,      0x00, 0x00, kSub,       0xd0, 0xe0, 0.50,  kTri, c1,       0, 0.15, 1, -0.47, kFb,  0.55, 1, 0, 0.20,  0.40}, "", 0.64},
    {"wide-chorus",      "Needle Drop",      kTap, {kThirtyTwo, 0x04, 0x04, kSixteen,   0x12, 0x00, 0.50,  kStd, cHalf,    0, 0.10, 1, -0.31, kFb,  0.36, 0, 0, 0.23,  0.36}, "", 0.48},
    {"jet-stream",       "Blind Alley",      kCpu, {kAnd,       0x20, 0x00, kMsk,       0x11, 0xc0, 0.50,  kStd, c1,       0, 0.08, 1, -0.33, kFb,  0.33, 0, 0, 0.225, 0.46}, "", 0.5},
    {"long-shadow",      "Night Ferry",      kCpu, {kOsc,       0x84, 0x3f, kSub,       0xd8, 0xe4, 0.50,  kStd, c2,       0, 0.16, 1, -0.46, kFb,  0.58, 1, 0, 0.22,  0.34}, "", 0.61},
    {"tap-room",         "Empty Platform",   kTap, {kSixteen,   0x20, 0x40, kSixteen,   0x08, 0x10, 0.50,  kDot, c1,       0, 0.12, 1, -0.35, kFb,  0.40, 1, 0, 0.22,  0.41}, "", 0.55},
    {"sixteenth-rain",   "Fourth Floor",     kSeq, {kAll,       0x0a, 0x01, kFourth,    0x0c, 0x56, 0.50,  kStd, c1,       0, 0.12, 1, -0.26, kFb,  0.13, 0, 0, -0.045,0.69}, "", 0.24},
    // B: bit cuts and step edits
    {"say-it-twice",     "Side Step",        kCpu, {kAnd,       0x20, 0x00, kXor,       0x10, 0x00, 0.50,  kStd, c1,       0, 0.10, 1, -0.31, kFb,  0.30, 1, 0, -0.09, 0.67}, "", 0.26},
    {"eighth-stutter",   "Off Centre",       kCpu, {kAnd,       0x10, 0x00, kMsk,       0x49, 0xd0, 0.50,  kStd, c1,       0, 0.09, 1, -0.29, kFb,  0.24, 1, 0, 0.205, 0.56}, "", 0.38},
    {"drum-roll",        "Broken Ladder",    kCpu, {kAnd,       0x28, 0x00, kMsk,       0x15, 0x00, 0.50,  kStd, c1,       0, 0.07, 1, -0.32, kFb,  0.08, 0, 0, -0.08, 0.65}, "", 0.35},
    {"traded-quarters",  "Knot Theory",      kCpu, {kAnd,       0x40, 0x00, kXor,       0x30, 0x00, 0.50,  kStd, c1,       0, 0.08, 1, -0.33, kFb,  0.28, 1, 0, 0.19,  0.62}, "", 0.33},
    {"back-eighths",     "Intake",           kCpu, {kAnd,       0x20, 0x00, kXor,       0x0f, 0xff, 0.50,  kStd, c1,       0, 0.14, 1, -0.29, kEnd, 0.19, 0, 0, 0.225, 0.58}, "", 0.37},
    {"half-speed",       "Half Light",       kCpu, {kMul,       0x00, 0x80, kMsk,       0x52, 0xc0, 0.50,  kStd, c1,       0, 0.16, 1, -0.34, kFb,  0.36, 1, 0, 0.265, 0.47}, "", 0.46},
    {"turnaround",       "Back Channel",     kCpu, {kMul,       0x81, 0x00, kMsk,       0x25, 0xd8, 0.50,  kStd, c1,       0, 0.12, 1, -0.37, kFb,  0.22, 1, 0, 0.295, 0.56}, "", 0.45},
    {"quarter-scratch",  "Rubber Band",      kCpu, {kAnd,       0x10, 0x00, kXor,       0x20, 0x00, 0.50,  kTri, c1,       0, 0.10, 1, -0.29, kFb,  0.21, 0, 0, 0.185, 0.57}, "", 0.32},
    {"step-edit",        "Borrowed Time",    kSeq, {kAll,       0x08, 0x05, kAlternate, 0x0b, 0x26, 0.50,  kStd, c1,       0, 0.08, 1, -0.34, kFb,  0.16, 0, 0, 0.01,  0.73}, "", 0.26},
    {"loose-tape",       "False Start",      kSeq, {kAlternate, 0x03, 0xb0, kAll,       0x91, 0x05, 0.50,  kStd, c1,       0, 0.13, 1, -0.22, kFb,  0.12, 0, 0, 0.185, 0.78}, "", 0.25},
    // C: pitch, grain and clock colour
    {"six-kilohertz",    "Cinder",           kCpu, {kRnd,       0x88, 0x45, kSub,       0xa6, 0xb1, 0.068, kOff, c1,       0, 0.18, 1, -0.28, kFb,  0.48, 1, 0, 0.22,  0.39}, "", 0.5},
    {"bit-rot",          "Split Current",    kTap, {kThirtyTwo, 0x04, 0x90, kSixteen,   0x20, 0x82, 0.50,  kTri, c1,       0, 0.12, 1, -0.28, kFb,  0.42, 1, 0, 0.185, 0.44}, "", 0.58},
    {"red-line",         "Magnetic Pull",    kCpu, {kMul,       0x01, 0x80, kMsk,       0x15, 0xd0, 0.50,  kStd, c1,       0, 0.14, 1, -0.39, kFb,  0.32, 1, 0, 0.265, 0.47}, "", 0.52},
    {"howl",             "Wire Dub",         kCpu, {kOsc,       0x92, 0x58, kSub,       0xa3, 0xe8, 0.50,  kStd, cQuarter, 0, 0.13, 1, -0.28, kFb,  0.78, 1, 0, 0.16,  0.29}, "", 0.56},
    {"octave-ghost",     "High Tide",        kCpu, {kMul,       0x02, 0x00, kSub,       0xd8, 0xe4, 0.50,  kStd, c1,       0, 0.14, 1, -0.43, kFb,  0.37, 1, 0, 0.205, 0.37}, "", 0.43},
    {"fold-line",        "Charcoal",         kBit, {kRoll,      0x30, 0x07, kCrush,     0x44, 0x94, 0.50,  kStd, c1,       0, 0.16, 1, -0.29, kEnd, 0.06, 0, 0, 0.21,  0.56}, "", 0.25},
    {"bell-jar",         "Cold Iron",        kRng, {kSine,      0xa8, 0xb0, kSub,       0xd8, 0xcc, 0.50,  kStd, c1,       0, 0.13, 1, -0.34, kFb,  0.48, 1, 0, 0.325, 0.40}, "", 0.37},
    {"under-twin",       "Sub Choir",        kPit, {kDuo,       0xf4, 0x00, kSub,       0xd0, 0xd8, 0.50,  kStd, c1,       0, 0.12, 1, -0.4,  kFb,  0.44, 1, 0, 0.29,  0.42}, "", 0.5},
    {"talking-loop",     "Night Call",       kVox, {kMan,       0x90, 0x10, kMouthMix,  0x05, 0xa0, 0.50,  kStd, c1,       0, 0.18, 1, -0.26, kEnd, 0.19, 0, 0, 0.20,  0.37}, "", 0.28},
    {"small-print",      "Pendulum",         kUsr, {kDelay,     0x10, 0x00, kNop2,      0x20, 0x00, 0.50,  kStd, c1,       0, 0.10, 1, -0.35, kFb,  0.32, 1, 0, 0.25,  0.51}, "a+((t>>13)&1)*b+((n&1)<<11)", 0.52},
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
