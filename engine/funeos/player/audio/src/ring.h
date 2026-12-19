#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include "eq.h"
#include "format.h"
#include "waker.h"

namespace fa {

template <typename T, uint32_t N>
class SpscQueue {
public:
    bool push(const T& v)
    {
        uint32_t h = head_.load(std::memory_order_relaxed);
        if (h - tail_.load(std::memory_order_acquire) == N)
            return false;
        items_[h % N] = v;
        head_.store(h + 1, std::memory_order_release);
        return true;
    }
    bool pop(T& v)
    {
        uint32_t t = tail_.load(std::memory_order_relaxed);
        if (t == head_.load(std::memory_order_acquire))
            return false;
        v = items_[t % N];
        tail_.store(t + 1, std::memory_order_release);
        return true;
    }
    bool empty() const { return head_.load(std::memory_order_acquire) == tail_.load(std::memory_order_relaxed); }
    bool full() const { return head_.load(std::memory_order_relaxed) - tail_.load(std::memory_order_acquire) == N; }
    uint32_t pushed() const { return head_.load(std::memory_order_relaxed); }
    uint32_t popped() const { return tail_.load(std::memory_order_relaxed); }

private:
    T items_[N];
    std::atomic<uint32_t> head_{0};
    std::atomic<uint32_t> tail_{0};
};

enum RecKind : uint32_t { REC_DATA = 1, REC_END = 2, REC_PAD = 3 };

struct RecHeader {
    uint32_t kind;
    uint32_t size;
    uint32_t gen;
    uint32_t track;
    PcmFormat fmt;
    uint32_t frames;
    int32_t gain_q;
    int32_t tube;
    int8_t eqb[kEqOuts];
    int8_t eqb_mix[kEqOuts];
    uint64_t start_frame;
    uint32_t stream;
    uint8_t fresh;
    uint16_t speed;
};

static_assert(sizeof(RecHeader) <= 64, "record header fits the record alignment");
static_assert(sizeof(RecHeader) == 56, "eqb sits in the record header padding");

template <typename W>
class PcmRingT {
public:
    explicit PcmRingT(uint32_t capacity = 1u << 20, bool now = true) : cap_(capacity)
    {
        if (now)
            alloc();
    }
    void alloc()
    {
        if (buf_)
            return;
        void* p = nullptr;
        buf_ = posix_memalign(&p, 64, cap_) == 0 ? static_cast<uint8_t*>(p) : nullptr;
        if (buf_)
            memset(buf_, 0, cap_);
    }
    ~PcmRingT() { free(buf_); }
    PcmRingT(const PcmRingT&) = delete;
    PcmRingT& operator=(const PcmRingT&) = delete;

    void set_wakers(W* data, W* room)
    {
        data_w_ = data;
        room_w_ = room;
    }

    uint8_t* data() { return buf_; }
    uint32_t capacity() const { return cap_; }

    static uint32_t record_size(uint32_t payload) { return (sizeof(RecHeader) + payload + 63u) & ~63u; }

    RecHeader* reserve(uint32_t payload)
    {
        uint32_t need = record_size(payload);
        if (need + sizeof(RecHeader) > cap_ / 2)
            return nullptr;
        uint32_t h = head_.load(std::memory_order_relaxed);
        uint32_t t = tail_.load(std::memory_order_acquire);
        uint32_t used = h - t;
        uint32_t off = h % cap_;
        uint32_t contig = cap_ - off;
        if (contig < need) {
            if (cap_ - used < contig + need)
                return nullptr;
            RecHeader* pad = reinterpret_cast<RecHeader*>(buf_ + off);
            pad->kind = REC_PAD;
            pad->size = contig;
            head_.store(h + contig, std::memory_order_release);
            h += contig;
            off = 0;
            used += contig;
        }
        if (cap_ - used < need)
            return nullptr;
        RecHeader* r = reinterpret_cast<RecHeader*>(buf_ + off);
        r->size = need;
        return r;
    }

    void commit(RecHeader* r)
    {
        uint32_t h = head_.load(std::memory_order_relaxed);
        head_.store(h + r->size, std::memory_order_release);
        if (data_w_)
            data_w_->wake(WakeData);
    }

    uint32_t room_need(uint32_t payload) const
    {
        uint32_t need = record_size(payload);
        uint32_t contig = cap_ - head_.load(std::memory_order_relaxed) % cap_;
        return contig < need ? contig + need : need;
    }

    bool has_room(uint32_t n) const
    {
        return cap_ - (head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_acquire)) >= n;
    }

    bool has_data() const { return head_.load(std::memory_order_acquire) != tail_.load(std::memory_order_relaxed); }

    void want_room(uint32_t n) { need_.store(n, std::memory_order_release); }
    uint32_t wanted() const { return need_.load(std::memory_order_relaxed); }
    uint32_t head() const { return head_.load(std::memory_order_relaxed); }
    bool passed(uint32_t at) const { return int32_t(tail_.load(std::memory_order_acquire) - at) >= 0; }

    uint32_t used_bytes() const
    {
        return head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_relaxed);
    }

    uint32_t frames_held(uint32_t want, bool& end) const
    {
        uint32_t t = tail_.load(std::memory_order_relaxed);
        uint32_t h = head_.load(std::memory_order_acquire);
        uint32_t n = 0;
        end = false;
        while (t != h && n < want) {
            const RecHeader* r = reinterpret_cast<const RecHeader*>(buf_ + t % cap_);
            if (r->kind != REC_DATA && r->kind != REC_PAD) {
                end = true;
                break;
            }
            if (r->kind == REC_DATA)
                n += r->frames;
            t += r->size;
        }
        return n;
    }

    template <typename Dead>
    uint32_t peak_ahead(uint32_t skip, uint32_t want, Dead dead, uint32_t& seen, bool& dry) const
    {
        uint32_t t = tail_.load(std::memory_order_relaxed);
        uint32_t h = head_.load(std::memory_order_acquire);
        uint32_t peak = 0;
        bool head = true;
        PcmFormat f{};
        seen = 0;
        dry = false;
        while (seen < want) {
            if (t == h) {
                dry = true;
                break;
            }
            const RecHeader* r = reinterpret_cast<const RecHeader*>(buf_ + t % cap_);
            t += r->size;
            if (r->kind == REC_PAD)
                continue;
            uint32_t from = head ? std::min(skip, r->frames) : 0;
            head = false;
            if (dead(r->gen))
                continue;
            if (r->kind != REC_DATA || (seen && !joinable(f, r->fmt)))
                break;
            f = r->fmt;
            uint32_t m = std::min(r->frames - from, want - seen);
            const uint8_t* p = reinterpret_cast<const uint8_t*>(r) + sizeof(RecHeader);
            p += size_t(from) * frame_bytes(r->fmt);
            uint32_t n = m * r->fmt.channels, top = 0;
            if (r->fmt.bytes == 2) {
                const int16_t* s = reinterpret_cast<const int16_t*>(p);
                for (uint32_t i = 0; i < n; i++)
                    top = std::max(top, uint32_t(s[i] < 0 ? -int32_t(s[i]) : s[i]) << 12);
            } else {
                const int32_t* s = reinterpret_cast<const int32_t*>(p);
                for (uint32_t i = 0; i < n; i++)
                    top = std::max(top, uint32_t((s[i] < 0 ? -int64_t(s[i]) : int64_t(s[i])) >> 4));
            }
            uint64_t g = (uint64_t(top) * uint32_t(r->gain_q < 0 ? 0 : r->gain_q)) >> 29;
            peak = std::max(peak, uint32_t(g > UINT32_MAX ? UINT32_MAX : g));
            seen += m;
        }
        return peak;
    }

    const RecHeader* peek()
    {
        for (;;) {
            uint32_t t = tail_.load(std::memory_order_relaxed);
            if (t == head_.load(std::memory_order_acquire))
                return nullptr;
            const RecHeader* r = reinterpret_cast<const RecHeader*>(buf_ + t % cap_);
            if (r->kind != REC_PAD)
                return r;
            tail_.store(t + r->size, std::memory_order_release);
            note_room();
        }
    }

    void release()
    {
        uint32_t t = tail_.load(std::memory_order_relaxed);
        const RecHeader* r = reinterpret_cast<const RecHeader*>(buf_ + t % cap_);
        tail_.store(t + r->size, std::memory_order_release);
        note_room();
    }

private:
    void note_room()
    {
        if (!room_w_)
            return;
        std::atomic_thread_fence(std::memory_order_seq_cst);
        uint32_t n = need_.load(std::memory_order_acquire);
        while (n && has_room(n)) {
            if (need_.compare_exchange_strong(n, 0, std::memory_order_acq_rel, std::memory_order_acquire)) {
                room_w_->wake(WakeRoom);
                return;
            }
        }
    }

    uint8_t* buf_ = nullptr;
    uint32_t cap_;
    W* data_w_ = nullptr;
    W* room_w_ = nullptr;
    std::atomic<uint32_t> need_{0};
    alignas(64) std::atomic<uint32_t> head_{0};
    alignas(64) std::atomic<uint32_t> tail_{0};
};

using PcmRing = PcmRingT<Waker>;

inline const uint8_t* rec_payload(const RecHeader* r)
{
    return reinterpret_cast<const uint8_t*>(r) + sizeof(RecHeader);
}

inline uint8_t* rec_payload(RecHeader* r)
{
    return reinterpret_cast<uint8_t*>(r) + sizeof(RecHeader);
}

}
