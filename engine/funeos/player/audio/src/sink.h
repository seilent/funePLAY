#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <functional>
#include "format.h"

namespace fa {

enum class OutFormat : uint8_t { S16, S24, S32 };

struct SinkInfo {
    OutFormat format = OutFormat::S16;
    uint32_t channels = 2;
    uint32_t period = 0;
    uint32_t buffer = 0;
};

constexpr int kWritePrepareFailed = -2;

struct SinkRequest {
    uint32_t period = 0;
    uint32_t count = 0;
    uint32_t start = 0;
    bool exact = false;
    bool start_one = false;
};

struct SinkGeometry {
    uint32_t period, count;
};

inline uint32_t pow2_near(uint32_t v)
{
    uint32_t p = 1;
    while (p * 2 <= v)
        p *= 2;
    return (v - p > p * 2 - v) ? p * 2 : p;
}

inline uint32_t within(uint32_t want, uint32_t lo, uint32_t hi)
{
    if (hi && want > hi)
        want = hi;
    return std::max(want, lo);
}

inline SinkGeometry sink_geometry(uint32_t rate, const SinkRequest& req, uint32_t pmin, uint32_t pmax, uint32_t cmin,
                                  uint32_t cmax)
{
    uint32_t least = uint32_t((uint64_t(rate) * 5 + 999) / 1000);
    uint32_t period = req.period ? (std::max(req.period, least) + 31) / 32 * 32 : pow2_near(std::max(512u, rate / 43));
    return SinkGeometry{within(period, pmin, pmax), within(req.count ? req.count : 4, cmin, cmax)};
}

constexpr uint32_t kNamedPeriod = 1024, kNamedPeriods = 4;

constexpr uint32_t kStdRates[] = {32000, 44100, 48000, 64000, 88200, 96000, 176400, 192000, 352800, 384000};

constexpr uint32_t kStdRateCount = sizeof(kStdRates) / sizeof(kStdRates[0]);

template <class Fits>
uint32_t up_rates(uint32_t rate, uint32_t lo, uint32_t hi, Fits fits, uint32_t* out)
{
    auto allowed = [&](uint32_t c) { return c > rate && c >= lo && (!hi || c <= hi) && fits(rate, c); };
    uint32_t n = 0;
    for (uint32_t c : kStdRates)
        if (c % rate == 0 && allowed(c))
            out[n++] = c;
    for (uint32_t c : kStdRates)
        if (c % rate != 0 && allowed(c))
            out[n++] = c;
    return n;
}

template <class Fits>
uint32_t pick_rate(uint32_t rate, uint32_t lo, uint32_t hi, Fits fits)
{
    uint32_t up[kStdRateCount];
    if (up_rates(rate, lo, hi, fits, up))
        return up[0];
    auto allowed = [&](uint32_t c) { return c >= lo && (!hi || c <= hi) && fits(rate, c); };
    uint32_t best = 0;
    for (uint32_t c : kStdRates)
        if (allowed(c))
            best = c;
    return best;
}

enum class Wait : uint8_t { None, Starve, Mixer, Live };

inline SinkRequest lpa_request(uint32_t rate, uint32_t block, uint32_t buffer_ms, uint32_t period_ms)
{
    uint64_t want = uint64_t(rate) * period_ms / 1000;
    uint32_t n = std::max<uint32_t>(1, uint32_t((want + block / 2) / block));
    uint32_t period = block * n;
    uint64_t frames = uint64_t(rate) * buffer_ms / 1000;
    uint32_t count = std::max<uint32_t>(2, uint32_t((frames + period / 2) / period));
    return SinkRequest{period, count, period, true};
}

struct StartCost {
    enum Step { Stop, Prepare, Dsp, Write, Start, kSteps };
    enum Phase { PhFadeout, PhStop, PhPrep, PhDrain, PhShut, PhOpen, PhMix, PhOprep, PhFill, PhFadein, kPhases };
    static constexpr size_t kLine = 384;
    uint32_t rate = 0, paces = 0, arms = 0, resume_preps = 0, open_preps = 0, flush_preps = 0, waits = 0;
    int32_t first_ms = -1;
    int64_t cpu[kSteps] = {-1, -1, -1, -1, -1}, wall[kSteps] = {-1, -1, -1, -1, -1};
    int64_t ph_cpu[kPhases] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    int64_t ph_wall[kPhases] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    int64_t paired = -1;

    static void now(int64_t& cpu_ns, int64_t& wall_ns)
    {
        timespec t;
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
        cpu_ns = int64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
        clock_gettime(CLOCK_MONOTONIC, &t);
        wall_ns = int64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
    }
    void set(Step s, int64_t cpu0, int64_t wall0)
    {
        int64_t c, w;
        now(c, w);
        cpu[s] = c - cpu0;
        wall[s] = w - wall0;
    }
    void add(Phase p, int64_t& cpu0, int64_t& wall0)
    {
        int64_t c, w;
        now(c, w);
        ph_cpu[p] = std::max<int64_t>(ph_cpu[p], 0) + c - cpu0;
        ph_wall[p] = std::max<int64_t>(ph_wall[p], 0) + w - wall0;
        cpu0 = c;
        wall0 = w;
    }
    int line(char* b, size_t n) const
    {
        static const char* const kName[kSteps] = {"stop", "prepare", "dsp", "write", "start"};
        int at = snprintf(b, n, "funeos: output start %u", rate);
        for (int s = 0; s < kSteps && at >= 0 && size_t(at) < n; s++)
            at += cpu[s] >= 0 && wall[s] >= 0
                      ? snprintf(b + at, n - size_t(at), " %s %lld/%lld", kName[s], (long long)(cpu[s] / 1000),
                                 (long long)(wall[s] / 1000))
                      : snprintf(b + at, n - size_t(at), " %s -/-", kName[s]);
        if (at >= 0 && size_t(at) < n)
            at += snprintf(b + at, n - size_t(at),
                           " us, paces %u, arms %u, resume prepares %u, open prepares %u, flush prepares %u, "
                           "waits %u, ",
                           paces, arms, resume_preps, open_preps, flush_preps, waits);
        if (at >= 0 && size_t(at) < n)
            at += first_ms >= 0 ? snprintf(b + at, n - size_t(at), "first move %d ms, ", int(first_ms))
                                : snprintf(b + at, n - size_t(at), "first move - ms, ");
        if (at >= 0 && size_t(at) < n)
            at += snprintf(b + at, n - size_t(at), "may sleep: stop prepare write start\n");
        return at;
    }
    int phases(char* b, size_t n) const
    {
        static const char* const kName[kPhases] = {"fadeout", "stop", "prep",  "drain", "shut",
                                                   "open",    "mix",  "oprep", "fill",  "fadein"};
        int at = snprintf(b, n, "funeos: output phases %u", rate);
        for (int p = 0; p < kPhases && at >= 0 && size_t(at) < n; p++)
            at += ph_cpu[p] >= 0 && ph_wall[p] >= 0
                      ? snprintf(b + at, n - size_t(at), " %s %lld/%lld", kName[p], (long long)(ph_cpu[p] / 1000),
                                 (long long)(ph_wall[p] / 1000))
                      : snprintf(b + at, n - size_t(at), " %s -/-", kName[p]);
        if (at >= 0 && size_t(at) < n)
            at += paired >= 0 ? snprintf(b + at, n - size_t(at), " paired %lld us\n", (long long)(paired / 1000000))
                              : snprintf(b + at, n - size_t(at), " paired - us\n");
        return at;
    }
};

class Sink {
public:
    virtual ~Sink() {}
    virtual bool open(const PcmFormat& in, SinkInfo& info, const SinkRequest& req = SinkRequest{}) = 0;
    virtual bool prepare() = 0;
    virtual int write(const void* data, uint32_t frames) = 0;
    virtual bool position(uint32_t& delay, timespec& ts) = 0;
    virtual bool flush() = 0;
    virtual void stop() { flush(); }
    virtual void drain() = 0;
    virtual void close() = 0;
    virtual uint32_t xruns() const = 0;
    virtual uint32_t dropped() const { return 0; }
    virtual bool stalled() const { return false; }
    virtual void waiting(Wait) {}
    virtual bool dac() const { return true; }
    virtual bool next_dac() const { return dac(); }
    virtual bool own_dac() const { return false; }
    virtual bool lpa() const { return false; }
    virtual bool codec_paths() const { return false; }
    virtual bool native_rate(const PcmFormat&) const { return true; }
    virtual uint32_t down_ratio(const PcmFormat&) { return 1; }
    virtual int poll_fd() const { return -1; }
    virtual bool broken() const { return false; }
    virtual int stream_state() const { return -1; }
    virtual int last_errno() const { return 0; }
    virtual void bind_quit(const std::atomic<bool>*) {}
    virtual void time_start(StartCost*) {}
    virtual void bind_recover(void (*)(void*, uint32_t), void*) {}
    virtual bool retune(const PcmFormat& in, SinkInfo& info)
    {
        (void)in;
        (void)info;
        return false;
    }
    virtual bool open_refused() const { return false; }
    virtual bool open_waits() const { return false; }
    virtual bool node_free() const { return true; }
    virtual int lock(bool required, const char*& what, size_t& size)
    {
        (void)required;
        (void)what;
        (void)size;
        return 0;
    }
};

class Mixer {
public:
    virtual ~Mixer() {}
    virtual bool get_volume(int& left, int& right) = 0;
    virtual bool set_volume(int value) = 0;
    virtual bool get_mute(bool& on) = 0;
    virtual bool set_mute(bool on) = 0;
    virtual bool set_port(int value) = 0;
    virtual bool set_filter(int value) = 0;
    virtual bool set_dop(bool on) = 0;
    virtual bool set_dre(bool on) = 0;
    virtual bool has_dre() const = 0;
    virtual bool set_nos(bool on) = 0;
    virtual bool has_nos() const = 0;
    virtual bool has_full_scale() const = 0;
    virtual bool set_full_scale(int value) = 0;
    virtual void set_balance(int half_db) = 0;
    virtual bool hard_mute() const { return false; }
    virtual bool has_power() const { return false; }
    virtual bool power_on() { return true; }
    virtual int port_found() const { return -1; }
    virtual bool route_kept() const { return false; }
    virtual bool paths_settled(uint32_t&) { return false; }
};

inline uint32_t out_bytes(OutFormat f)
{
    return f == OutFormat::S16 ? 2 : 4;
}

inline int out_candidates(const PcmFormat& in, OutFormat out[3])
{
    out[0] = OutFormat::S32;
    out[1] = OutFormat::S24;
    out[2] = OutFormat::S16;
    return in.pad & kDopFlag ? 2 : 3;
}

}
