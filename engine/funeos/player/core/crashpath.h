#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include "../lib/util.h"

namespace fd::crash {

constexpr size_t kPathCap = 256;
constexpr size_t kSlotPathCap = 4096;
constexpr int kPathSlots = 8;

static_assert(std::atomic<int>::is_always_lock_free);
static_assert(std::atomic<pid_t>::is_always_lock_free);

struct PathSlot {
    std::atomic<int> used{0};
    std::atomic<pid_t> tid{0};
    uint32_t len = 0;
    uint32_t depth = 0;
    char path[kSlotPathCap] = {};
};

inline thread_local char tl_path[kPathCap] = {};
inline PathSlot g_paths[kPathSlots];
inline std::atomic<int> g_paths_full{0};

inline const char* find_path(pid_t tid, size_t& len)
{
    const PathSlot* top = nullptr;
    for (const PathSlot& s : g_paths)
        if (s.tid.load(std::memory_order_acquire) == tid && (!top || s.depth > top->depth))
            top = &s;
    len = top ? top->len : 0;
    return top ? top->path : nullptr;
}

inline void put_tl_path(const char* p)
{
    tl_path[0] = 0;
    std::atomic_signal_fence(std::memory_order_seq_cst);
    size_t n = 0;
    if (p && p[0])
        for (n = 1; p[n] && n + 1 < kPathCap; n++)
            tl_path[n] = p[n];
    tl_path[n] = 0;
    std::atomic_signal_fence(std::memory_order_seq_cst);
    if (p && p[0])
        tl_path[0] = p[0];
}

struct PathScope {
    explicit PathScope(const char* p)
    {
        size_t k = 0;
        for (; tl_path[k] && k + 1 < kPathCap; k++)
            prev_[k] = tl_path[k];
        prev_[k] = 0;
        put_tl_path(p);
        for (PathSlot& s : g_paths)
            if (!s.used.exchange(1, std::memory_order_acquire)) {
                slot_ = &s;
                break;
            }
        if (!slot_) {
            if (!g_paths_full.exchange(1))
                fprintf(stderr, "funeos: crash path: all %d slots taken, a path is not published\n", kPathSlots);
            return;
        }
        pid_t self = self_tid();
        uint32_t depth = 0;
        for (const PathSlot& s : g_paths)
            if (s.tid.load(std::memory_order_acquire) == self && s.depth + 1 > depth)
                depth = s.depth + 1;
        size_t m = 0;
        for (; p && p[m] && m + 1 < kSlotPathCap; m++)
            slot_->path[m] = p[m];
        slot_->path[m] = 0;
        slot_->len = uint32_t(m);
        slot_->depth = depth;
        slot_->tid.store(self, std::memory_order_release);
    }
    ~PathScope()
    {
        put_tl_path(prev_);
        if (!slot_)
            return;
        slot_->tid.store(0, std::memory_order_release);
        slot_->used.store(0, std::memory_order_release);
    }
    PathScope(const PathScope&) = delete;
    PathScope& operator=(const PathScope&) = delete;

private:
    PathSlot* slot_ = nullptr;
    char prev_[kPathCap];
};

}
