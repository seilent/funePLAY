#pragma once
#include <cstdint>
#include <time.h>
#include <unistd.h>
#include "../../board/board.h"
#include "../../core/plat.h"

namespace fa {

inline int thread_id()
{
    return int(fd::plat::self_tid());
}

inline void sleep_us(long us)
{
    timespec ts{us / 1000000, (us % 1000000) * 1000};
    nanosleep(&ts, nullptr);
}

constexpr uint32_t kMaxBlock = 8192;
constexpr uint32_t kHistFrames = fd::board::kHistFrames;
constexpr uint32_t kMaxStreams = 256;

}
