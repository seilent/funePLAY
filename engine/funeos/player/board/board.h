#pragma once

#ifdef FD_BOARD_HEADER
#include FD_BOARD_HEADER
#elif defined(FD_BOARD_R1)
#include "r1.h"
#define FD_PIX16 1
#elif defined(FD_BOARD_V1)
#include "v1.h"
#define FD_PIX16 1
#elif defined(FD_BOARD_A105)
#include "a105.h"
#define FD_PREFETCH 1
#define FD_DRM 1
#define FD_GL 1
#elif defined(FD_BOARD_PB)
#include "pb.h"
#define FD_DRM 1
#elif defined(FD_BOARD_PBREC)
#include "pbrec.h"
#define FD_DRM 1
#elif defined(FD_BOARD_DX160)
#include "dx160.h"
#define FD_DRM 1
#define FD_GL 1
#elif defined(FD_BOARD_A30) || defined(FD_BOARD_A40) || defined(FD_BOARD_A50)
#include "a30.h"
#define FD_GL 1
#else
#include "ap80.h"
#define FD_FB_ROTATED 1
#endif

static_assert(fd::board::kMem.glyphs_scaled <= fd::board::kMem.glyphs, "scaled glyphs fit the glyph cap");
static_assert(fd::board::kMem.read_chunk <= fd::board::kMem.read_ahead, "a read chunk fits the read ahead ring");
static_assert(fd::board::kMem.gate != fd::board::GateMode::Net ||
                  (fd::board::kMem.ledger && fd::board::kMem.gate_net_kb > 0),
              "a net gate needs the ledger and a net value");
static_assert(!fd::board::kMem.ledger || fd::board::kMem.ram_kb > 0, "a ledger board names its ram");

#ifndef FD_BOARD_HEADER
namespace fd::board {
constexpr bool kSwapKeys = kKeyPrev >= 0 && kKeyNext >= 0 && kKeyMap == KeyMap::Icons;
constexpr bool kFourthKey = kKeyPrev < 0 && kKeyPlay >= 0 && kKeyNext >= 0 && kKeyMap == KeyMap::Icons;
constexpr bool kHasHold = *kHoldSwitch || kHoldKey >= 0;
namespace dflt {
constexpr int kGlUpSpans = 0;
constexpr long kGlBufKb = 0;
constexpr SetupForm kSetupForm = SetupForm::None;
constexpr const Kernel& kernel() { return kKernels[0]; }
constexpr const char* kBlockDir = "/dev";
constexpr bool kCardNodesMdev = false;
constexpr std::array<const char*, 1> kRecNames{""};
constexpr const char* kNvpModel = "";
}
using namespace dflt;
}

#ifdef FD_PREFETCH
static_assert(fd::board::kMem.prefetch > 0, "a prefetch board has a prefetch window");
#else
static_assert(fd::board::kMem.prefetch == 0, "a prefetch window needs FD_PREFETCH");
#endif
static_assert((fd::board::kJackKind == fd::board::JackKind::Switch) == (*fd::board::kJackSwitch != '\0'),
              "a switch jack names its path");
static_assert((fd::board::kJackKind == fd::board::JackKind::Extcon) == (*fd::board::kJackExtcon != '\0'),
              "an extcon jack names its class dir and device");
static_assert(!fd::board::kJackDetectMs || (fd::board::kPcmNeedsJack && fd::board::kOutputPortOff >= 0),
              "a codec jack detect wait needs the jack gate and a route off value");
static_assert(!fd::board::kPcmRateMax || fd::board::kPcmRateMax >= 192000, "a PCM ceiling keeps 192 kHz");
static_assert(!fd::board::kLpaSleep || fd::board::kLpaLong, "a play sleep board plays the long buffer");
static_assert(!fd::board::kLpaIdleWake || fd::board::kLpaLong, "an idle wake board plays the long buffer");
static_assert(!fd::board::kLpaShallowBytes || fd::board::kLpaLong, "a shallow floor board plays the long buffer");
#ifdef FD_LPA_FALLS
static_assert(!fd::board::kPcmDrainState, "the long buffer falls take no drain state");
static_assert(!fd::board::kLpaIdleWake, "the long buffer falls take no idle wake");
static_assert(!fd::board::kLpaShallowBytes, "the long buffer falls take no shallow floor");
#endif
static_assert(fd::board::kPlayerPkg == (*fd::board::kPlayerFile != '\0'), "a package board names its package file");
static_assert(!fd::board::kQpPanelScroll || fd::board::kBackend == fd::board::BackendKind::Gl,
              "the quickplay panel scroll is a GL board's form");
static_assert(!fd::board::kScreenOffIdle || (fd::board::kLpaLong && fd::board::kLpaIdleWake),
              "the screen off idle plays the long buffer with its idle wake");
static_assert(!fd::board::kScreenOffIdle || fd::board::kLpaRingBytes > 0,
              "the screen off idle bounds a ring its byte cap sizes");
static_assert(!fd::board::kScreenOffIdle || (*fd::board::kIdleNodes.dpidle && *fd::board::kIdleNodes.cpulimit),
              "the screen off idle names its dpidle and cpu limit nodes");
static_assert(!fd::board::kScreenOffIdle || !fd::board::kCpuBoost ||
                  (fd::board::kBoostMotionOnly && !fd::board::kBoostMovesOnly),
              "the screen off idle holds a boost that only motion raises");
#ifdef FD_SCREEN_OFF_IDLE
static_assert(fd::board::kScreenOffIdle, "FD_SCREEN_OFF_IDLE goes with kScreenOffIdle");
#ifdef FD_LPA_FALLS
#error "the screen off idle plays the long buffer with no falls"
#endif
#else
static_assert(!fd::board::kScreenOffIdle, "kScreenOffIdle goes with FD_SCREEN_OFF_IDLE");
#endif
#if defined(FD_GL) && !defined(FD_BOARD_A30)
static_assert(!fd::board::kPlayerPkg || fd::board::kGlLoss == fd::board::GlLoss::Cpu,
              "a GL board takes player packages only with the CPU GL loss");
#endif
#endif
