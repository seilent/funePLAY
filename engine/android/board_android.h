#pragma once

#include "../funeos/player/board/kinds.h"

namespace fd::board {

constexpr MemBudget mem_budget()
{
    MemBudget m{};
    m.gate = GateMode::Total;
    m.gate_total_kb = 4194304;
    m.gate_net_kb = 0;
    m.ledger = false;
    m.tiles = 1572864;
    m.glyphs = 1048576;
    m.glyphs_scaled = 262144;
    m.search = 4;
    m.search_bytes = 0;
    m.read_ahead = 1048576;
    m.read_chunk = 262144;
    m.prefetch = 0;
    m.art_source = 3937428;
    m.bt_art_source = 791700;
    m.ram_kb = 56972;
    return m;
}

constexpr bool kBtCleared = false;
constexpr long kCmaKb = 0;
constexpr int kCodecDsdMuteMs = 0;
constexpr int kDataMode = 0644;
constexpr bool kDop = true;
constexpr unsigned kDopMaxRate = 352800;
constexpr EqCost kEqCost{0.0096, 0.0317, {21.93, 28.62, 42.46, 60.83}, {2.6, 4.3, 7.4, 9.7, 10.6}, {2.76, 4.82, 10.00, 15.69, 19.96},
                          10.4, 60, 6.4};
constexpr bool kHasDre = false;
constexpr bool kHasFullScale = false;
constexpr uint32_t kHistFrames = 32768;
constexpr bool kHosted = true;
constexpr bool kHybrid = false;
constexpr int kJackDetectMs = 0;
constexpr JackKind kJackKind = JackKind::None;
constexpr uint32_t kLpaBufferMs = 0, kLpaPeriodMs = 0, kLpaNoStepMs = 0;
constexpr uint32_t kLpaRingBytes = 0, kLpaPeriodBytes = 0, kLpaRingMinBytes = 0;
constexpr uint32_t kLpaShallowBytes = 0;
constexpr bool kPcmDrainState = false;
constexpr bool kLpaSleep = false;
constexpr bool kLpaLong = false;
constexpr bool kLpaIdleWake = false;
constexpr MemBudget kMem = mem_budget();
constexpr MemPlay kMemPlay{10784, 2800};
constexpr bool kMixerReadback = false;
constexpr bool kMixerStrict = false;
constexpr int kNosFilter = -1;
constexpr int kOutputPortCoax = -1;
constexpr int kOutputPortDop = 0;
constexpr int kOutputPortLine = -1;
constexpr int kOutputPortOff = -1;
constexpr int kOutputPortPcm = 0;
constexpr bool kPcmCleared = true;
constexpr const char* kPcmName = "";
constexpr bool kPcmNeedsJack = false;
constexpr uint32_t kPcmRateMax = 0;
constexpr bool kPrepareAtWrite = false;
constexpr int kStartCostPct = 0;
constexpr bool kStartPace = false;
constexpr bool kOutPace = false;
constexpr uint32_t kStreamMoovKb = 2048;
constexpr bool kUsbDac = false;
constexpr int kVolumeIndexDb2[] = {-255};
constexpr WvCost kWvCost{-0.0014, 0.0047, {1.49, 7.85, 29.40}, 3.19, 0};

}
