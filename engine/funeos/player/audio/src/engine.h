#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <string>
#include <unistd.h>
#include <vector>
#include "../../board/board.h"
#include "eq.h"
#include "format.h"
#include "jack.h"
#include "live.h"
#include "prefetch.h"
#include "ratestage.h"
#include "resample.h"
#include "ring.h"
#include "sink.h"
#include "stretch.h"
#include "source.h"
#include "startpace.h"
#include "waker.h"
#include "width.h"
#include "tube.h"
#include "xfeed.h"

namespace fa {

constexpr int kSafeVolume = 120;
constexpr int kMaxVolume = 255;
constexpr int kFullScaleHigh = 3;
constexpr int kOutputPort = fd::board::kOutputPortPcm;
constexpr double kFadeMs = 30;

inline void balance_raw(int raw, int half_db, int& left, int& right)
{
    left = std::min(kMaxVolume, raw + std::max(0, half_db));
    right = std::min(kMaxVolume, raw + std::max(0, -half_db));
}

inline int volume_index(int value)
{
    int db2 = std::max(0, std::min(kMaxVolume, value)) - kMaxVolume;
    int i = int(sizeof fd::board::kVolumeIndexDb2 / sizeof fd::board::kVolumeIndexDb2[0]) - 1;
    while (i > 0 && fd::board::kVolumeIndexDb2[i] > db2)
        i--;
    return i;
}

enum class LiveEnd : uint32_t { None, Eof, ReadError, PollError, Fionread, Command, Lock };

inline const char* live_end_name(uint32_t why)
{
    static const char* const names[] = {"none", "end of file", "read error", "poll error", "FIONREAD", "command",
                                        "lock"};
    return why <= uint32_t(LiveEnd::Lock) ? names[why] : "?";
}

struct EngineEvent {
    enum Type : uint8_t {
        Opened, OpenFailed, Started, Ended, Decoding, DecodeFailed, ReadFailed, LiveEnded, SinkLost,
        LiveDelay, Buffering, BufferingEnd, StallTimeout, Parked, Drained, Reopened, Retuned, LpaFallback, LpaWake,
        LpaGuard, LpaDeep, LpaTrace, LaneEnded
    } type;
    uint32_t gen = 0;
    uint32_t track = 0;
    uint32_t token = 0;
    uint32_t delay = 0;
    uint32_t ms = 0;
    uint32_t stream = 0;
    bool fresh = false;
    bool parks = false;
    uint16_t speed = kStretchUnity;
    uint64_t frame = 0;
    int64_t at_us = 0;
    PcmFormat fmt;
    SinkInfo sink;
};

bool output_line(const EngineEvent& ev, char* out, size_t n);

enum TraceKind : uint32_t {
    TraceFirstStep, TraceRefused, TraceOpenPrepare, TraceNoStep, TraceXrunDeep, TraceXrunShallow, TraceAhead,
    TracePollError, TraceWritePrepare, TraceNoRoom, kTraceKinds
};

#ifdef FD_LPA_FALLS
constexpr uint32_t kTraceErrors = 0;
#else
constexpr uint32_t kTraceErrors = 1u << TraceRefused | 1u << TraceOpenPrepare | 1u << TraceNoStep |
                                  1u << TraceXrunDeep | 1u << TraceAhead | 1u << TracePollError |
                                  1u << TraceWritePrepare;
#endif

inline bool lpa_trace_error(const EngineEvent& ev)
{
    uint32_t kind = ev.token >> 24;
    return kind < kTraceKinds && ((kTraceErrors >> kind) & 1);
}

bool lpa_trace_line(const EngineEvent& ev, char* out, size_t n);

enum LpaWhy : uint32_t { LpaPause, LpaEdit, LpaDsp, LpaNoStep, LpaXrun, LpaRefused, LpaAhead };

inline const char* lpa_why_name(uint32_t why)
{
    static const char* const names[] = {"pause", "edit", "dsp", "no step", "xrun", "open refused", "ahead"};
    return why <= LpaAhead ? names[why] : "?";
}

enum LostWhy : uint32_t { LostPipe, LostJackOut, LostJackUnknown, LostAhead, LostStuck, LostOpen, LostWait };

inline const char* lost_why_name(uint32_t why)
{
    static const char* const names[] = {"pipe", "jack out", "jack unknown", "run ahead", "stuck", "open", "wait"};
    return why <= LostWait ? names[why] : "?";
}

bool seq_after(uint32_t a, uint32_t b);

struct LpaSample {
    bool on = false, full = false, fresh = false, bound_on = false;
    uint32_t rate = 0, steps = 0, period = 0;
    int64_t boot_ns = 0, off_ns = 0, step_boot_ns = 0;
    uint64_t step_hw = 0, written = 0, bound = 0;
};

inline int64_t lpa_remaining_ms(const LpaSample& s, int64_t boot_ns)
{
    if (!s.rate)
        return 0;
    uint64_t ahead = s.written > s.step_hw ? s.written - s.step_hw : 0;
    int64_t left = int64_t(ahead * 1000 / s.rate) - (boot_ns - s.step_boot_ns) / 1000000;
    return std::max<int64_t>(0, left);
}

inline int64_t lpa_bound_ms(const LpaSample& s, int64_t boot_ns)
{
    if (!s.bound_on || !s.rate)
        return -1;
    uint64_t ahead = s.bound > s.step_hw ? s.bound - s.step_hw : 0;
    int64_t left = int64_t(ahead * 1000 / s.rate) - (boot_ns - s.step_boot_ns) / 1000000;
    return std::max<int64_t>(0, left);
}

constexpr int64_t kLpaWakeJumpNs = 10000000, kLpaPollNs = 1000000;
constexpr uint32_t kLpaCoolMs = 60000, kLpaRearms = 3;
constexpr uint32_t kLpaBlock = 1024, kLpaFrameBytes = 8;
constexpr uint32_t kLpaPeriodTop = fd::board::kLpaPeriodBytes / kLpaFrameBytes / kLpaBlock * kLpaBlock;

inline SinkRequest lpa_geometry(uint32_t rate)
{
#ifdef FD_LPA_FALLS
    return lpa_request(rate, kLpaBlock, fd::board::kLpaBufferMs, fd::board::kLpaPeriodMs);
#else
    SinkRequest r = lpa_request(rate, kLpaBlock, fd::board::kLpaBufferMs, fd::board::kLpaPeriodMs);
    if constexpr (kLpaPeriodTop > 0) {
        if (r.period > kLpaPeriodTop) {
            uint64_t frames = uint64_t(rate) * fd::board::kLpaBufferMs / 1000;
            r.period = r.start = kLpaPeriodTop;
            r.count = std::max<uint32_t>(2, uint32_t((frames + kLpaPeriodTop / 2) / kLpaPeriodTop));
        }
    }
    if constexpr (fd::board::kLpaRingBytes > 0)
        r.count = std::min(r.count, fd::board::kLpaRingBytes / (r.period * kLpaFrameBytes));
    return r;
#endif
}

inline uint32_t lpa_shallow(uint32_t rate, uint32_t period, uint32_t buffer, const SinkRequest& plain)
{
    SinkGeometry g = sink_geometry(rate, plain, 0, 0, 0, 0);
#ifdef FD_LPA_FALLS
    return std::min(buffer, std::max(3 * period, g.period * g.count));
#else
    constexpr uint32_t floor_frames = fd::board::kLpaShallowBytes / kLpaFrameBytes;
    return std::min(buffer, std::max({3 * period, g.period * g.count, floor_frames}));
#endif
}

inline int64_t lpa_refill_wait_ns(int64_t now, int64_t step_at, int64_t period)
{
    return std::clamp(step_at + period - kLpaPollNs - now, kLpaPollNs, std::max(period, kLpaPollNs));
}

template <int N>
struct SeqWords {
    std::atomic<uint32_t> seq{0};
    std::atomic<uint32_t> w[N]{};
    void store(const uint32_t* v)
    {
        uint32_t s = seq.load(std::memory_order_relaxed);
        seq.store(s + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        for (int i = 0; i < N; i++)
            w[i].store(v[i], std::memory_order_relaxed);
        seq.store(s + 2, std::memory_order_release);
    }
    uint32_t load(uint32_t* v) const
    {
        for (;;) {
            uint32_t s0 = seq.load(std::memory_order_acquire);
            for (int i = 0; i < N; i++)
                v[i] = w[i].load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            if (!(s0 & 1) && seq.load(std::memory_order_relaxed) == s0)
                return s0;
        }
    }
};

struct StreamStat {
    PcmFormat fmt;
    SinkInfo sink;
    uint64_t frames = 0;
    double seconds = 0;
    double ppm = 0;
    double wall_ppm = 0;
    double tstamp_lag_ms = 0;
    uint32_t hw_step_min = 0;
    uint32_t hw_step_max = 0;
    bool measured = false;
    uint32_t peak = 0;
    uint64_t clips = 0;
    uint64_t sat = 0;
    uint64_t dsp_frames = 0;
    uint32_t xruns = 0;
    uint64_t fade_in_at = 0;
    uint8_t tap[16] = {};
    bool tapped = false;
    uint32_t empty_ms = 0;
    uint32_t waits[4] = {};
    uint32_t timeouts[4] = {};
};

struct FullGenProbe {
    uint32_t old_fails = 0, cur_fails = 0, first_ms = 0;
    uint32_t first_put = 0, first_play = 0, last_put = 0, last_play = 0;
    bool first_full = false, last_full = false;
    int first_nice = 0, last_nice = 0;
};

struct FadeProbe {
    uint32_t rate = 0, written = 0, start = 0, ms = 0;
    bool started = false;
};

struct StartStat {
    uint32_t count = 0;
    uint32_t rate = 0;
    uint32_t cost = 0;
    uint32_t unit_us = 0;
    bool up = false;
};

struct MixCost {
    enum Op { OpFadeout, OpMute, OpDre, OpPort, OpHold, OpUnmute, OpFadein, OpVol, OpOther, kOps };
    static constexpr size_t kLine = 400;
    uint32_t rate = 0, n[kOps] = {}, out_k = 0, in_k = 0;
    int64_t cpu[kOps] = {}, wall[kOps] = {};

    static void begin(int64_t& cpu_ns, int64_t& wall_ns)
    {
        timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        wall_ns = int64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
        cpu_ns = int64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
    }
    void add(Op op, int64_t cpu0, int64_t wall0)
    {
        int64_t c, w;
        StartCost::now(c, w);
        n[op]++;
        cpu[op] += c - cpu0;
        wall[op] += w - wall0;
    }
    int line(char* b, size_t len) const
    {
        static const char* const kName[kOps] = {"fadeout", "mute",   "dre", "port", "hold",
                                                "unmute",  "fadein", "vol", "other"};
        int at = snprintf(b, len, "funeos: mixer start %u", rate);
        for (int i = 0; i < kOps && at >= 0 && size_t(at) < len; i++)
            at += snprintf(b + at, len - size_t(at), " %s %u %lld/%lld", kName[i], n[i], (long long)(cpu[i] / 1000),
                           (long long)(wall[i] / 1000));
        if (at >= 0 && size_t(at) < len)
            at += snprintf(b + at, len - size_t(at), " us, fade writes out %u in %u\n", out_k, in_k);
        return at;
    }
};

struct PlayPos {
    uint64_t frame = 0;
    uint32_t gen = 0;
    uint32_t speed = kStretchUnity;
};

struct LiveGap {
    uint32_t token = 0;
    uint32_t frames = 0;
    uint32_t fill = 0;
    uint32_t pipe = 0;
    uint32_t rate = 0;
};

struct StartWait {
    EngineEvent ev{}, kept{};
    bool on = false, held = false;
    template <class Q>
    bool retry(Q& q)
    {
        if (held && q.push(kept))
            held = false;
        if (!held && on && q.push(ev))
            on = false;
        return !held && !on;
    }
    template <class Q>
    bool started(Q& q, const EngineEvent& e)
    {
        if (retry(q) && q.push(e))
            return true;
        ev = e;
        on = true;
        return false;
    }
    template <class Q>
    bool post(Q& q, const EngineEvent& e)
    {
        bool was = on;
        if (!retry(q))
            return false;
        if (q.push(e))
            return true;
        if (!was)
            return false;
        kept = e;
        held = true;
        return true;
    }
};

struct Mp3Index;

struct QueueEntry {
    std::string path;
    uint32_t begin_ms = 0, end_ms = 0;
    int32_t gain = 0;
    int8_t tube = kTubeUntagged;
    bool gapless = false;
    bool exact = false;
    uint32_t speed = kStretchUnity;
    std::shared_ptr<const Mp3Index> index;

    QueueEntry() = default;
    QueueEntry(std::string p, int32_t g = 0) : path(std::move(p)), gain(g) {}
};

struct DecodeCmd {
    enum Type : uint8_t { Play, Edit, Seek, Extend, Hold, Reopen, Live, LiveEnd, Quiet } type;
    std::vector<QueueEntry>* queue;
    std::vector<uint32_t>* keys;
    uint32_t index;
    uint64_t frame;
    uint32_t key;
    bool has_key;
    PcmFormat fmt{};
    uint32_t rate = 0;
    uint32_t order = 0;
    LiveParams live{};
    uint32_t gen = 0;
    uint32_t start = 0;
    uint32_t req = 0;
};

enum class Hold : uint8_t { Link = 1, Sleep = 2 };

enum class EngineThread : uint8_t { Output, Decode, Mixer, Live };

enum class UiGate : uint8_t { Ok, Floor, Queued, Opening, Restart };

struct OutputCmd {
    enum Type : uint8_t {
        Drop, Volume, Pause, Resume, Reroute, FullScale, Nos, Stall, Unstall, Quiet, Port, LineMute
    } type;
    uint32_t lo;
    uint32_t hi;
    bool flush;
    int value;
    uint32_t order = 0;
    LiveParams live{};
    bool unquiet = false;
    int volume = -1;
    uint32_t live_lo = 0, live_hi = 0;
};

struct LiveCmd {
    enum Type : uint8_t { Start, End } type;
    int fd = -1;
    uint32_t token = 0;
    uint32_t gen = 0, end_gen = 0;
    PcmFormat fmt{};
    LiveParams live{};
    bool drain = false;
};

enum DropValue : int { DropTrack = 1, DropKeep = 2, DropLocal = 4 };

constexpr int kResumeMix = 1;

enum class MixLaneId : uint8_t { Local, Live };

enum LaneWhy : uint32_t { LaneOpen, LaneRoute };

class Decoder;
class RouteSink;

class Engine {
public:
    Engine(Sink* sink, Mixer* mixer);
    ~Engine();

    void set_silent(bool on) { silent_ = on; }
    void set_tap(bool on) { tap_ = on; }
    void set_dop(bool on) { dop_ = on && fd::board::kDop; }
    void set_crossfade(uint32_t ms) { xfade_ms_ = ms; }
    void set_sink_request(const SinkRequest& req)
    {
        req_period_ = req.period;
        req_count_ = req.count;
    }
    void set_crossfeed(int preset) { xfeed_want_ = preset >= 0 && preset <= kXfeedPresets ? preset : 0; }
    void set_width(int percent) { width_want_ = percent >= 0 && percent <= kWidthMax ? percent : kWidthOff; }
    void set_tube(int drive) { tube_want_ = drive >= 0 && drive <= kTubeDrives ? drive : 0; }
    bool start(int rt_priority);
    void stop();
    void defer_start()
    {
        if (!started_)
            deferred_ = true;
    }
    void set_mixer(Mixer* m)
    {
        if (!started_)
            mixer_ = m;
    }
    void cancel_start();
    bool waits() const { return deferred_ && !started_ && !down_; }
    bool up() const { return started_; }
    bool down() const { return down_; }

    void play(const std::vector<QueueEntry>& queue, uint32_t index, uint64_t frame = 0,
              const std::vector<uint32_t>* keys = nullptr, uint32_t rate = 0);
    void edit(const std::vector<QueueEntry>& queue, uint32_t current, const std::vector<uint32_t>* keys = nullptr,
              uint64_t frame = 0, uint32_t rate = 0, bool start = false);
    void extend(const std::vector<QueueEntry>& more, const std::vector<uint32_t>* keys = nullptr);
    void seek(uint64_t frame);
    void seek_key(uint64_t frame, uint32_t key, uint32_t rate = 0);
    void pause();
    void resume();
    uint32_t loss_word() const { return loss_word_.load(std::memory_order_acquire); }
    uint32_t loss_token() const { return loss_tok_.load(std::memory_order_acquire); }
    uint32_t first_word() const { return first_word_.load(std::memory_order_acquire); }
    uint32_t reopen_word() const { return reopen_word_.load(std::memory_order_acquire); }
    uint32_t stuck_lines() const { return stuck_lines_.load(std::memory_order_relaxed); }
    void hold_output(bool on, Hold who);
    void quiet();
    void set_volume(int value, bool known);
    void set_dac_cap(int value);
    void set_filter(int value);
    void set_full_scale(int value);
    void set_port(int value);
    void mute_line(bool on);
    void set_coax_route(RouteSink* r) { coax_route_ = r; }
    bool has_full_scale() const { return waits() ? fd::board::kHasFullScale : mixer_full_scale(); }
    bool has_dre() const { return waits() ? fd::board::kHasDre : mixer_dre(); }
    bool has_nos() const { return fd::board::kNosFilter >= 0 && (waits() || (mixer_ && mixer_->has_nos())); }
    void set_balance(int half_db);
    void set_jack(bool in);
    void set_jack(JackRead r);
    bool jack_in() const
    {
        return !jack_out_.load(std::memory_order_acquire) && !jack_grace_.load(std::memory_order_acquire);
    }
    void set_run_ahead_ms(uint32_t ms) { run_ahead_ms_ = ms; }
    void set_eq(EqSet* set, EqOut out = EqOut::Dac);
    void gate_dac_eq(bool on);
    bool dac_eq_gated() const { return dac_gate_.load(); }
    uint32_t eq_capped() const { return eq_cap_.load(std::memory_order_relaxed); }
    int dop_stream_trim() const { return dop_stream_trim_.load(std::memory_order_relaxed); }
    bool next_dac() const { return sink_->next_dac(); }
    void lower_volume_now(int value);
    void set_refill_batch(bool screen_off);
    void set_long_buffer(bool on);
    void raise_ring(uint32_t ms);
    bool ring_raised() const;
    bool long_buffer() const { return lpa_on_.load(); }
    bool lpa_sample(LpaSample& s) const;
    bool lpa_ready() const;
#ifndef FD_LPA_FALLS
    bool lpa_idle(bool& idle, bool& deep) const;
#endif
    static void set_boot_clock(int64_t (*fn)(clockid_t)) { clock_fn_ = fn; }
    static int64_t clock_ns(clockid_t id);
    void hold();
    void reopen();
    uint32_t live(int fd, const PcmFormat& f, const LiveParams& p, bool mix = false);
    void live_end(uint32_t token);
    uint32_t live_owner() const;
    uint32_t sole_owner() const;
    bool live_mixed(uint32_t token) const { return token && live_mix_tok_.load(std::memory_order_acquire) == token; }
    void set_lane_gain(MixLaneId lane, int32_t q);
    void reroute();
    bool poll(EngineEvent& ev);
    int event_fd() const { return fd::plat::wake_fd(ev_fd_); }
    WaitStats wait_stats(EngineThread t) const;
    static void set_wait_backstop_ms(uint32_t ms) { backstop_ms_ = ms; }
    static void set_refill_keep_ms(uint32_t ms) { keep_ms_ = ms; }
    static void set_nice_hook(int (*fn)(int tid, int nice)) { nice_fn_ = fn; }
    static void set_record_hook(void (*fn)(const RecHeader& r)) { record_fn_ = fn; }
    static void set_borrow_hook(void (*fn)()) { borrow_fn_ = fn; }
    static void set_cpu_hook(int64_t (*fn)()) { cpu_fn_ = fn; }
    static void set_drain_hook(void (*fn)()) { drain_fn_ = fn; }
    static void set_live_hook(void (*fn)()) { live_fn_ = fn; }
    static void set_start_hook(void (*fn)()) { start_fn_ = fn; }
    static void set_bound_hook(void (*fn)()) { bound_fn_ = fn; }
    static void set_live_end_hook(void (*fn)()) { live_end_fn_ = fn; }
    static void set_stall_ms(uint32_t ms) { stall_ms_ = ms; }
    static constexpr uint32_t kStuckStartMs = 5000, kStuckMoveMs = 2000;
    static void set_stuck_ms(uint32_t start_ms, uint32_t move_ms)
    {
        stuck_start_ms_ = start_ms;
        stuck_move_ms_ = move_ms;
    }
    static constexpr uint32_t kRefuseMs = 10000;
    static void set_refuse_ms(uint32_t ms) { refuse_ms_ = ms; }
    static void set_lpa_cool_ms(uint32_t ms) { lpa_cool_ms_ = ms; }
    static uint32_t lpa_cool_ms() { return lpa_cool_ms_.load(std::memory_order_relaxed); }
    static void set_debug(bool on) { debug_ = on; }
    static bool debug() { return debug_.load(std::memory_order_relaxed); }
    static constexpr uint32_t kStreamStepMs = 100;
    static void set_stream_step_ms(uint32_t ms) { stream_step_ms_ = std::max(1u, ms); }
    bool stalled() const { return stalled_.load(); }
    uint32_t stalls() const { return stalls_.load(); }
    uint32_t primes() const { return primes_.load(); }
    uint32_t primed() const { return primed_.load(); }
    int prime_tid() const { return prime_tid_.load(); }
    uint32_t ring_used() const { return ring_.used_bytes(); }
    uint32_t room_wanted() const { return ring_.wanted(); }
    uint32_t catchups() const { return catchups_.load(); }
    uint32_t resumes() const { return resume_seq_.load(); }
    uint32_t take_catchup_low_ms() { return catchup_low_ms_.exchange(UINT32_MAX); }
    uint32_t refills() const { return refill_word_.load(std::memory_order_acquire); }
    UiGate ui_rt_ok() const;
    uint32_t ui_floor() const { return ui_floor_.load(std::memory_order_acquire); }
    uint32_t restart_pair() const { return out_rs_.load(std::memory_order_acquire); }
    static uint32_t start_level(const PcmFormat& f);
    uint32_t starts_pushed() const { return start_seq_; }
    int32_t start_full_ms() const;
    uint32_t ring_ms() const;
    int64_t rt_cpu() const;
    void set_start_pace(bool on) { start_on_ = on; }
    void set_rate_drop(bool on) { rate_drop_.store(on, std::memory_order_relaxed); }
    void set_full_gen(bool on) { full_gen_.store(on, std::memory_order_relaxed); }
    void set_prep_cut(bool on) { prep_cut_.store(on, std::memory_order_relaxed); }
    void set_codec_ramp(const char* szc_param, int pcm_ms, int ramp_ms)
    {
        szc_param_ = szc_param;
        pcm_mute_ms_ = pcm_ms;
        ramp_mute_ms_ = ramp_ms;
        drop_wait_ms_.store(ramp_ms, std::memory_order_relaxed);
    }
    void set_out_pace(bool on) { out_pace_ = on; }
    void set_rt_required(bool on) { rt_required_ = on; }
    uint32_t out_paces() const { return out_paces_.load(std::memory_order_relaxed); }
    uint32_t out_pace_arms() const { return out_arms_.load(std::memory_order_relaxed); }
    bool start_pace() const { return start_on_.load(); }
    void hold_fill(int64_t until_ns);
    bool start_cost(StartCost& c) const
    {
        std::lock_guard<std::mutex> g(cost_mu_);
        c = last_cost_;
        return c.rate != 0;
    }
    StartStat start_stat() const
    {
        return StartStat{starts_.load(), start_hz_.load(), start_cost_.load(), start_unit_us_.load(), start_up_.load()};
    }

    bool rt() const { return rt_; }
    bool paused() const { return paused_.load(); }
    bool output_held() const { return out_hold_.load(); }
    bool sink_open() const { return out_ack_.load() != out_req_ || sink_open_.load(); }
    bool dac_route() const { return dac_route_.load(); }
    bool port_up() const { return port_up_.load(std::memory_order_relaxed); }
    bool route_kept() const { return mixer_ && mixer_->route_kept(); }
    uint32_t rerenders() const { return rerenders_.load(); }
    uint32_t flushes() const { return flushes_.load(std::memory_order_acquire); }
    uint32_t flush_sent() const { return flush_sent_.load(std::memory_order_acquire); }
    uint32_t flush_took() const { return flush_took_.load(std::memory_order_acquire); }
    uint32_t prep_waits() const { return prep_waits_.load(std::memory_order_relaxed); }
    uint32_t rerendered() const { return rerendered_.load(); }
    bool held() const
    {
        bool ok = (deferred_ && !started_) || (held_ack_.load() == hold_req_ && held_.load());
        if constexpr (fd::board::kMem.prefetch > 0)
            return ok && prefetch::open_fds() == 0;
        return ok;
    }
    int output_tid() const { return out_tid_.load(); }
    int decode_tid() const { return dec_tid_.load(); }
    int mixer_tid() const { return mix_tid_.load(); }
    enum CpuThread { CpuDecode, CpuOutput, CpuMixer };
    bool cpu_clock(CpuThread t, clockid_t& id) const
    {
        if (!started_ || (t == CpuMixer && !mix_started_))
            return false;
        pthread_t th = t == CpuDecode ? dec_thread_ : t == CpuOutput ? out_thread_ : mix_thread_;
        return fd::plat::cpu_clock(th, &id) == 0;
    }
    bool decode_nice(int& n) const
    {
        n = dec_nice_.load(std::memory_order_relaxed);
        return started_ && n != kNoNice;
    }
    uint32_t xruns() const { return xruns_.load(); }
    uint32_t playing_gen() const { return play_gen_.load(); }
    uint32_t playing_track() const { return play_track_.load(); }
    uint64_t position() const { return play_pos().frame; }
    PlayPos play_pos() const;
    uint32_t full_gen_probe(FullGenProbe& p) const;
    uint32_t fade_probe(FadeProbe& p) const;
    uint32_t written_gen() const { return written_gen_.load(); }
    std::vector<StreamStat> streams() const;
    uint32_t read_kib() const { return read_kib_.load(); }
    uint32_t read_calls() const { return read_calls_.load(); }
    uint32_t queued_ahead() const;
    bool final_end(uint32_t gen) const;
    bool stale(uint32_t gen) const;
    uint32_t last_end() const { return last_end_.load(); }
    bool live_active() const { return live_on_.load(); }
    bool fading() const { return fading_.load(); }
    uint32_t live_drops() const { return live_drops_.load(); }
    uint32_t live_underruns() const { return live_under_.load(); }
    uint32_t live_trim() const { return live_trim_.load(); }
    uint32_t live_cap_trim() const { return live_cap_trim_.load(); }
    int32_t live_drift() const { return live_drift_.load(); }
    uint32_t live_fill() const { return live_fill_.load(); }
    uint32_t live_target() const { return live_target_.load(); }
    uint32_t live_cap_frames() const { return live_cap_frames_.load(); }
    uint32_t live_delay() const { return live_delay_.load(); }
    uint32_t live_delay(uint32_t token) const
    {
        uint32_t t = live_dtok_.load();
        uint32_t d = live_delay_.load();
        return token && t == token && live_dtok_.load() == t ? d : UINT32_MAX;
    }
    uint32_t live_pipe() const { return live_pipe_.load(); }
    bool take_live_gap(LiveGap& g) { return live_gaps_.pop(g); }
    Mp3Index* take_index()
    {
        Mp3Index* x = nullptr;
        return built_.pop(x) ? x : nullptr;
    }
    size_t rt_bytes() const { return rt_bytes_; }
    size_t locked_bytes() const { return locked_bytes_; }

private:
    enum MixOp : int {
        MixMute,
        MixPort,
        MixVolume,
        MixFade,
        MixDop,
        MixDre,
        MixFullScale,
        MixNos,
        MixSettled,
        MixSzc,
        MixPower
    };
    enum FadeArg : int { FadeOut, FadeIn, FadeHold };

    static void* decode_main(void* self);
    static void* output_main(void* self);
    static void* mixer_main(void* self);
    static void* prime_main(void* self);
    static void* live_main(void* self);
    void decode_loop();
    void live_loop();
    void prime_loop();
    void stop_prime();
    void prime_post(uint32_t id, std::shared_ptr<StreamSource> src, const std::string& path, uint32_t begin_ms,
                    bool dop);
    void prime_cancel();
    bool prime_peek(uint32_t id, PcmFormat& fmt, uint64_t& length, bool& dsd);
    std::string prime_error(uint32_t id);
    std::unique_ptr<Decoder> prime_take(uint32_t id);
    void output_loop();
    void mixer_loop();
    uint32_t mix_post(MixOp op, int arg);
    bool mix_sync(MixOp op, int arg, uint32_t* queued = nullptr);
    bool mix_wait(uint32_t seq);
    void want_volume(int v);
    void post_volume(int v);
    void push_out(const OutputCmd& c);
    void push_cmd(DecodeCmd c, bool req = false, bool begin = false);
    uint32_t next_start();
    uint32_t next_req();
    void take_pre(bool wait);
    bool mixer_full_scale() const { return fd::board::kHasFullScale && mixer_ && mixer_->has_full_scale(); }
    bool mixer_dre() const { return fd::board::kHasDre && mixer_ && mixer_->has_dre(); }
    static int64_t backstop(int64_t ns);
    static int64_t second_backstop();
    int64_t room_backstop(const PcmRing& ring, uint32_t need, uint64_t rate) const;
    int64_t refill_keep(uint64_t rate, bool raised = true) const;
    uint32_t refill_mark(uint64_t rate, bool raised = true) const;
    uint32_t start_high(uint64_t rate, uint32_t speed = kStretchUnity) const;
    bool batch_on() const { return screen_off_.load() && dac_route_.load(); }
    uint64_t lpa_ms() const
    {
        LpaSample s;
        return lpa_sample(s) && s.on ? uint64_t(lpa_remaining_ms(s, clock_ns(CLOCK_BOOTTIME))) : 0;
    }

    void post(const EngineEvent& ev);
    void note_event()
    {
        if (!fd::plat::wake_ok(ev_fd_))
            return;
        fd::plat::wake_signal(ev_fd_);
    }
    void free_retired();
    bool lock_image(bool lock);

    Sink* sink_;
    Mixer* mixer_;
    Waker out_w_;
    Waker dec_w_;
    Waker mix_w_;
    Waker live_w_;
    fd::plat::WakeFd ev_fd_ = fd::plat::kNoWake;
    inline static std::atomic<uint32_t> backstop_ms_{0};
    inline static std::atomic<uint32_t> keep_ms_{0};
    inline static std::atomic<int (*)(int, int)> nice_fn_{nullptr};
    inline static std::atomic<void (*)(const RecHeader&)> record_fn_{nullptr};
    inline static std::atomic<void (*)()> borrow_fn_{nullptr};
    inline static std::atomic<int64_t (*)()> cpu_fn_{nullptr};
    inline static std::atomic<void (*)()> drain_fn_{nullptr};
    inline static std::atomic<void (*)()> live_fn_{nullptr};
    inline static std::atomic<void (*)()> start_fn_{nullptr};
    inline static std::atomic<void (*)()> bound_fn_{nullptr};
    inline static std::atomic<void (*)()> live_end_fn_{nullptr};
    inline static std::atomic<uint32_t> stall_ms_{60000};
    inline static std::atomic<uint32_t> stuck_start_ms_{kStuckStartMs};
    inline static std::atomic<uint32_t> stuck_move_ms_{kStuckMoveMs};
    inline static std::atomic<uint32_t> refuse_ms_{kRefuseMs};
    inline static std::atomic<uint32_t> lpa_cool_ms_{kLpaCoolMs};
    inline static std::atomic<bool> debug_{false};
    inline static std::atomic<uint32_t> stream_step_ms_{kStreamStepMs};
    static int64_t stream_step_ns() { return int64_t(stream_step_ms_.load(std::memory_order_relaxed)) * 1000000; }
    inline static std::atomic<int64_t (*)(clockid_t)> clock_fn_{nullptr};
    std::atomic<bool> long_want_{false};
    std::atomic<uint32_t> long_epoch_{0};
    std::atomic<bool> lpa_on_{false};
    SeqWords<16> lpa_words_;
#ifndef FD_LPA_FALLS
    bool lpa_idle_ = false;
    void lpa_idle_set(bool on);
#endif
#ifdef FD_LPA_FALLS
    SeqWords<7> rb_words_;
#else
    SeqWords<5> rb_words_;
#endif
    SeqWords<4> fade_words_;
    uint32_t rb_done_ = 0;
    std::atomic<uint32_t> pos_t_lo_{0}, pos_t_hi_{0}, pos_cap_{0}, pos_rate_{0};
    std::atomic<bool> screen_off_{false};
    std::atomic<bool> dac_route_{false};
    std::atomic<bool> port_up_{false};
    std::atomic<uint32_t> rerenders_{0}, rerendered_{0}, flushes_{0}, prep_waits_{0};
    std::atomic<bool> dac_gate_{false};
    std::atomic<int> dac_cap_{kMaxVolume};
    std::atomic<bool> jack_out_{false};
    std::atomic<bool> jack_known_{false};
    std::atomic<uint32_t> jack_grace_{0};
    uint32_t grace_seq_ = 0;
    std::atomic<uint32_t> run_ahead_ms_{0};
    std::atomic<uint32_t> catchups_{0};
    std::atomic<uint32_t> catchup_low_ms_{UINT32_MAX};
    std::atomic<uint32_t> refill_word_{0};
    std::atomic<uint32_t> ui_floor_{0};
    std::atomic<uint32_t> start_done_{0};
    std::atomic<uint32_t> req_seq_{0}, req_done_{0}, req_floor_{0};
    std::atomic<uint32_t> start_put_{0};
    std::atomic<uint32_t> out_rs_{0};
    std::atomic<uint32_t> flush_sent_{0}, flush_took_{0};
    std::atomic<uint32_t> full_ms_{0};
    std::atomic<uint32_t> ring_bps_{0};
    std::atomic<uint32_t> raise_ms_{0};
    uint32_t start_seq_ = 0;
    uint32_t start_push_ms_ = 0;
    clockid_t rt_clk_[2] = {};
    bool rt_clk_on_[2] = {};
    std::atomic<uint32_t> ring_took_{0};
    uint32_t ring_put_ = 0;
    std::atomic<bool> start_on_{fd::board::kStartPace};
    std::atomic<bool> rate_drop_{false};
    std::atomic<bool> full_gen_{true};
    std::atomic<bool> prep_cut_{true};
    std::atomic<int> drop_wait_ms_{0};
    const char* szc_param_ = "";
    int szc_fd_ = -1, pcm_mute_ms_ = 0, ramp_mute_ms_ = 0;
    std::atomic<bool> out_pace_{false};
    std::atomic<uint32_t> out_paces_{0};
    std::atomic<uint32_t> out_arms_{0};
    std::atomic<uint32_t> hold_ms_{0};
    std::atomic<uint32_t> starts_{0};
    std::atomic<uint32_t> start_hz_{0};
    std::atomic<uint32_t> start_cost_{0};
    std::atomic<uint32_t> start_unit_us_{0};
    std::atomic<bool> start_up_{false};
    PcmRing ring_;
    PcmRing live_ring_{1u << 20, false};
    ReadAhead ra_;
    ReadAhead xra_;
    SpscQueue<DecodeCmd, 32> dec_cmds_;
    SpscQueue<OutputCmd, 32> ui_out_;
    SpscQueue<OutputCmd, 64> dec_out_;
    SpscQueue<EngineEvent, 256> events_out_;
    StartWait start_wait_;
    mutable std::mutex cost_mu_;
    StartCost last_cost_;
    SpscQueue<EngineEvent, 64> events_dec_;
    SpscQueue<EngineEvent, 64> events_live_;
    SpscQueue<LiveCmd, 8> live_cmds_;
    SpscQueue<LiveGap, 64> live_gaps_;
    SpscQueue<Mp3Index*, 16> built_;
    SpscQueue<EqSet*, 16> retired_;
    std::atomic<EqSet*> eq_next_[kEqOuts] = {};
    EqSet* eq_out_[kEqOuts] = {};

    int32_t* work_ = nullptr;
    uint8_t* outbuf_ = nullptr;
    uint8_t* hist_ = nullptr;
    int32_t* hist_in_ = nullptr;
    StreamStat* stats_ = nullptr;
    std::atomic<uint32_t> nstats_{0};

    pthread_t dec_thread_{};
    pthread_t out_thread_{};
    pthread_t mix_thread_{};
    pthread_t live_thread_{};
    bool mix_started_ = false;
    bool live_made_ = false;
    std::atomic<int> mix_want_{-1};
    std::atomic<int> filter_want_{-1};
    std::atomic<int> balance_want_{0};
    std::atomic<int> dop_trim_{0};
    std::atomic<int> dop_stream_trim_{0};
    SpscQueue<int, 32> mix_q_;
    std::atomic<int> mix_last_{0};
    std::atomic<uint32_t> mix_req_{0};
    std::atomic<uint32_t> mix_done_{0};
    std::atomic<uint32_t> settled_word_{0};
    std::atomic<bool> settle_watch_{false};
    std::atomic<bool> mix_dop_ok_{false};
    std::atomic<bool> mix_fs_ok_{false};
    std::atomic<bool> mix_power_ok_{false};
    std::atomic<bool> mix_powering_{false};
    std::atomic<bool> mix_quit_{false};
    int orig_volume_ = -1;
    bool started_ = false, deferred_ = false, down_ = false;
    bool out_dre_ = false, out_fs_ = false, out_power_ = false;
    int port_found_ = -1;
    RouteSink* coax_route_ = nullptr;
    bool mix_held_ = false;
    std::vector<DecodeCmd> pre_dec_;
    std::vector<OutputCmd> pre_out_;
    static constexpr int kVolNow = 1 << 8, kVolAtShift = 9;
    static constexpr uint32_t kVolAt = 0x3fffff;
    static_assert(kMaxVolume < kVolNow && kVolNow < (1 << kVolAtShift), "volume and at once bit below the stamp");
    static_assert((int64_t(kVolAt) << kVolAtShift | ((int64_t(1) << kVolAtShift) - 1)) <= INT32_MAX,
                  "a stamped volume fits a positive int");
    std::atomic<int> vol_want_{-1};
    std::atomic<int> nos_want_{-1};
    int vol_held_ = -1;
    bool rt_ = false;
    bool rt_required_ = false;
    bool silent_ = false;
    std::atomic<uint32_t> req_period_{0};
    std::atomic<uint32_t> req_count_{0};
    std::atomic<uint32_t> sink_period_ns_{0};
    std::atomic<bool> tap_{false};
    std::atomic<bool> dop_{false};
    size_t rt_bytes_ = 0;
    size_t locked_bytes_ = 0;
    std::atomic<bool> quit_{false};
    std::atomic<bool> paused_{false};
    std::atomic<uint32_t> loss_word_{0};
    std::atomic<uint32_t> loss_tok_{0};
    std::atomic<uint32_t> first_word_{0};
    std::atomic<uint32_t> reopen_word_{0};
    std::atomic<uint32_t> stuck_lines_{0};
    std::atomic<uint32_t> resume_seq_{0};
    std::atomic<bool> stalled_{false};
    std::atomic<uint32_t> stalls_{0};
    Waker prime_w_;
    pthread_t prime_thread_{};
    bool prime_started_ = false;
    std::atomic<int> prime_tid_{0};
    std::mutex prime_mu_;
    std::condition_variable prime_cv_;
    std::atomic<uint32_t> prime_want_{0};
    uint32_t prime_next_ = 0;
    uint32_t prime_busy_ = 0;
    uint32_t prime_done_ = 0;
    std::shared_ptr<StreamSource> prime_src_;
    std::string prime_path_;
    uint32_t prime_begin_ms_ = 0;
    bool prime_dop_ = false;
    std::unique_ptr<Decoder> prime_dec_;
    std::string prime_err_;
    std::atomic<uint32_t> primes_{0};
    std::atomic<uint32_t> primed_{0};
    std::atomic<bool> out_hold_{false};
    std::atomic<bool> line_mute_{false};
    std::atomic<bool> sink_open_{false};
    std::atomic<uint32_t> out_ack_{0};
    uint32_t out_req_ = 0;
    uint8_t hold_bits_ = 0;
    std::atomic<bool> held_{false};
    std::atomic<uint32_t> held_ack_{0};
    uint32_t hold_req_ = 0;
    std::atomic<int> out_tid_{0};
    std::atomic<int> dec_tid_{0};
    std::atomic<int> mix_tid_{0};
    static constexpr int kNoNice = INT32_MIN;
    std::atomic<int> dec_nice_{kNoNice};
    std::atomic<int> dec_first_{-1};
    std::atomic<int> live_first_{-1};
    std::atomic<int> out_stack_{-1};
    std::atomic<uint32_t> xruns_{0};
    std::atomic<uint32_t> play_gen_{0};
    std::atomic<uint32_t> fg_seq_{0};
    std::atomic<uint32_t> fg_w_[9]{};
    std::atomic<uint32_t> play_track_{0};
    std::atomic<uint32_t> pos_lo_{0};
    std::atomic<uint32_t> pos_hi_{0};
    std::atomic<uint32_t> pos_seq_{0};
    std::atomic<uint32_t> pos_gen_{0};
    std::atomic<uint32_t> pos_speed_{kStretchUnity};
    std::atomic<uint32_t> written_gen_{0};
    std::atomic<uint32_t> read_kib_{0};
    std::atomic<uint32_t> read_calls_{0};
    std::atomic<uint32_t> ahead_{0};
    std::atomic<uint32_t> last_end_{0};
    std::atomic<uint32_t> cmd_done_{0};
    std::atomic<uint32_t> xfade_ms_{0};
    std::atomic<bool> fading_{false};
    std::atomic<int> xfeed_want_{0};
    std::atomic<int> width_want_{kWidthOff};
    XfeedCoef xf_table_[kXfeedPresets][kEqRates];
    std::atomic<int> tube_want_{0};
    TubeCoef tb_coef_[kTubeLevels][kEqRates] = {};
    int8_t eq_budget_[kEqOuts][kEqRates][kDsdClasses] = {};
    std::atomic<uint32_t> eq_cap_{0};
    uint32_t cmd_seq_ = 0;
    Resampler live_rs_{(kRsServoPhases + 1) * kRsServoTaps, false, false, true};
    bool live_locked_ = false;
    Resampler stage_rs_{kStageCoefCap, true, true};
    LiveServo servo_;
    int32_t* live_in_ = nullptr;
    uint8_t* live_buf_ = nullptr;
    uint8_t* x_buf_ = nullptr;
    std::atomic<bool> live_on_{false};
    std::atomic<uint32_t> live_pend_{0}, live_cur_{0};
    uint32_t live_seq_ = 0;
    std::atomic<uint32_t> order_{0};
    uint32_t next_order()
    {
        uint32_t n = ++order_;
        return n ? n : ++order_;
    }
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    std::atomic<bool> live_eof_{false};
    std::atomic<uint32_t> live_drops_{0};
    std::atomic<uint32_t> live_under_{0};
    std::atomic<uint32_t> live_trim_{0};
    std::atomic<uint32_t> live_cap_trim_{0};
    std::atomic<int32_t> live_drift_{0};
    std::atomic<uint32_t> live_fill_{0};
    std::atomic<uint32_t> live_target_{0};
    std::atomic<uint32_t> live_cap_frames_{0};
    std::atomic<uint32_t> live_delay_{0};
    std::atomic<uint32_t> live_dtok_{0};
    std::atomic<uint32_t> live_pipe_{0};
    std::atomic<uint32_t> live_put_{0};
    std::atomic<uint32_t> live_took_{0};
    std::atomic<int> live_fd_{-1};
    std::atomic<int> live_use_{-1};
    std::atomic<uint32_t> live_splices_{0};
    std::atomic<uint32_t> live_end_ack_{0};
    std::atomic<uint32_t> live_gone_{0};
    std::atomic<uint32_t> live_in_fb_{4};
    static_assert(std::atomic<int>::is_always_lock_free);
    uint32_t live_frames() const
    {
        return live_put_.load(std::memory_order_acquire) - live_took_.load(std::memory_order_acquire);
    }

    static constexpr uint32_t kMixCoefCap = 20480, kMixSpans = 16, kMixReleaseMs = 100, kConvEnded = 4;
    struct MixSpan {
        uint64_t from, to;
    };
    struct MixLane {
        bool on = false, joined = false, wait = false, start = false, ramp_in = false, ended = false, lost = false;
        bool pcm_live = false, hist = false, first = false, dly_post = false, cap_logged = false, tied = false;
        bool l_paused = false, l_ramp_in = false, l_silent = false, end_due = false, l_head = false, l_late = false;
        uint32_t tok = 0, gen = 0, rate = 0, consumed = 0, have = 0, conv = 0, t = 0, cap = 0, planned = 0;
        uint32_t orate = 0, epoch = 0, pub = 0, splices = 0, end_gen = 0, end_why = 0, pre_ms = 0;
        uint32_t nspan = 0, peak_l = 0, peak_v = 0, quiet_len = 0;
        uint64_t settle_to = 0, prime_to = 0, end_at = 0, span_from = 0, clean_at = 0, gap_from = 0;
        int32_t gain_l = kUnityGain, gain_v = kUnityGain, lim = kUnityGain;
        int8_t eqb[kEqOuts] = {};
        LiveParams lp{};
        LiveServo servo;
        LiveDelayEma dly;
        MixSpan span[kMixSpans];
    };
    struct ConvTag {
        uint32_t token = 0, rate = 0, word = 0;
    };
    Resampler& conv(uint32_t i) { return i == 1 ? conv_a_ : conv_b_; }
    inline void mix_block(int32_t* w, uint32_t frames, uint32_t ch);

    std::atomic<uint32_t> live_mix_tok_{0};
    std::atomic<int32_t> gain_local_{kUnityGain};
    std::atomic<int32_t> gain_live_{kUnityGain};
    std::atomic<uint32_t> mix_word_{0};
    std::atomic<uint32_t> conv_slot_{0};
    std::atomic<uint32_t> conv_state_[2]{};
    ConvTag conv_tag_[2];
    Resampler conv_a_{kMixCoefCap, false, false, true};
    Resampler conv_b_{kMixCoefCap, false, false, true};
    SpscQueue<uint32_t, 2> conv_retire_;
    int32_t* mix_in_ = nullptr;
    int32_t* mix_out_ = nullptr;
    int8_t eq_live_[kEqRates][kDsdClasses] = {};
    MixLane mx_;
};

constexpr int32_t kXfadeGain = 2 * kUnityGain;

void xfade_mix(uint8_t* b, const uint8_t* a, uint32_t frames, const PcmFormat& f, double theta, double step,
               int32_t gain_a, int32_t gain_b);

inline std::unique_ptr<Engine> board_engine(Sink* sink, Mixer* mixer)
{
    if (!fd::board::kPcmCleared || (fd::board::kMixerStrict && !mixer))
        return nullptr;
    return std::make_unique<Engine>(sink, mixer);
}

}
