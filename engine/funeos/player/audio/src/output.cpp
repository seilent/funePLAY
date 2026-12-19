#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include "dither.h"
#include "dsdrate.h"
#include "engine.h"
#include "pipesink.h"
#include "thread.h"

namespace fa {

namespace {

constexpr uint32_t kMaxDrops = 32;
constexpr uint32_t kMaxBounds = 32;
constexpr int kRampMs = 300;
constexpr int kMixWaitUs = 200000;
constexpr int kPowerWaitMs = 3000;
constexpr int kPortHoldMs = 1000;
constexpr uint32_t kKeepStepMs = 100, kKeepStepMaxMs = 1000;
constexpr uint32_t kNosMaxRate = 352800;
constexpr int kVolTickMs = 20;

__attribute__((noinline)) int thread_setup(std::atomic<int>& tid)
{
    tid = thread_id();
    volatile uint8_t touch[64 * 1024];
    for (size_t i = 0; i < sizeof touch; i += 1024)
        touch[i] = 0;
    return mlock(const_cast<uint8_t*>(touch), sizeof touch) == 0 ? 0 : errno;
}

double ts_sec(const timespec& t)
{
    return double(t.tv_sec) + double(t.tv_nsec) * 1e-9;
}

struct Fit {
    double n = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
    void add(double x, double y)
    {
        n++;
        sx += x;
        sy += y;
        sxx += x * x;
        sxy += x * y;
    }
    double slope() const
    {
        double d = n * sxx - sx * sx;
        return d > 0 ? (n * sxy - sx * sy) / d : 0;
    }
};

const uint32_t kMd5K[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
};

const uint8_t kMd5R[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9,  14, 20, 5, 9,
                           14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                           4,  11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};

struct Md5 {
    uint32_t h[4];
    uint8_t buf[64];
    uint64_t len;

    void reset()
    {
        h[0] = 0x67452301;
        h[1] = 0xefcdab89;
        h[2] = 0x98badcfe;
        h[3] = 0x10325476;
        len = 0;
    }
    void block(const uint8_t* p)
    {
        uint32_t w[16];
        for (int i = 0; i < 16; i++)
            w[i] = uint32_t(p[4 * i]) | uint32_t(p[4 * i + 1]) << 8 | uint32_t(p[4 * i + 2]) << 16 |
                   uint32_t(p[4 * i + 3]) << 24;
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        for (int i = 0; i < 64; i++) {
            uint32_t f;
            int g;
            if (i < 16) {
                f = (b & c) | (~b & d);
                g = i;
            } else if (i < 32) {
                f = (d & b) | (~d & c);
                g = (5 * i + 1) % 16;
            } else if (i < 48) {
                f = b ^ c ^ d;
                g = (3 * i + 5) % 16;
            } else {
                f = c ^ (b | ~d);
                g = (7 * i) % 16;
            }
            uint32_t x = a + f + kMd5K[i] + w[g];
            a = d;
            d = c;
            c = b;
            b += x << kMd5R[i] | x >> (32 - kMd5R[i]);
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
    }
    void add(const uint8_t* p, size_t n)
    {
        uint32_t have = uint32_t(len % 64);
        len += n;
        if (have) {
            size_t m = std::min<size_t>(n, 64 - have);
            memcpy(buf + have, p, m);
            p += m;
            n -= m;
            if (have + m < 64)
                return;
            block(buf);
        }
        for (; n >= 64; p += 64, n -= 64)
            block(p);
        memcpy(buf, p, n);
    }
    void finish(uint8_t out[16])
    {
        uint64_t bits = len * 8;
        uint8_t pad[72] = {0x80};
        uint32_t have = uint32_t(len % 64);
        uint32_t n = have < 56 ? 56 - have : 120 - have;
        for (int i = 0; i < 8; i++)
            pad[n + i] = uint8_t(bits >> (8 * i));
        add(pad, n + 8);
        for (int i = 0; i < 16; i++)
            out[i] = uint8_t(h[i / 4] >> (8 * (i % 4)));
    }
};

int32_t sat(int64_t v, int64_t lo, int64_t hi)
{
    return int32_t(v < lo ? lo : v > hi ? hi : v);
}

void copy_work(const uint8_t* src, const PcmFormat& f, uint32_t n, int32_t* w, uint32_t ch)
{
    if (f.bytes == 2) {
        const int16_t* s = reinterpret_cast<const int16_t*>(src);
        if (f.channels == ch) {
            for (uint32_t i = 0; i < n * ch; i++)
                w[i] = int32_t(s[i]) * (1 << 12);
        } else {
            for (uint32_t i = 0; i < n; i++)
                w[2 * i] = w[2 * i + 1] = int32_t(s[i]) * (1 << 12);
        }
    } else {
        const int32_t* s = reinterpret_cast<const int32_t*>(src);
        if (f.channels == ch) {
            for (uint32_t i = 0; i < n * ch; i++)
                w[i] = s[i] >> 4;
        } else {
            for (uint32_t i = 0; i < n; i++)
                w[2 * i] = w[2 * i + 1] = s[i] >> 4;
        }
    }
}

template <typename O, typename F>
void copy_map(const uint8_t* src, const PcmFormat& f, uint32_t n, O* o, uint32_t ch, F map)
{
    if (f.bytes == 2) {
        const int16_t* s = reinterpret_cast<const int16_t*>(src);
        if (f.channels == ch) {
            for (uint32_t i = 0; i < n * ch; i++)
                o[i] = map(int32_t(s[i]) * 65536);
        } else {
            for (uint32_t i = 0; i < n; i++)
                o[2 * i] = o[2 * i + 1] = map(int32_t(s[i]) * 65536);
        }
    } else {
        const int32_t* s = reinterpret_cast<const int32_t*>(src);
        if (f.channels == ch) {
            for (uint32_t i = 0; i < n * ch; i++)
                o[i] = map(s[i]);
        } else {
            for (uint32_t i = 0; i < n; i++)
                o[2 * i] = o[2 * i + 1] = map(s[i]);
        }
    }
}

void dop_mark(uint8_t* p, uint32_t frames, OutFormat of, uint32_t ch, uint64_t at)
{
    int32_t* s = reinterpret_cast<int32_t*>(p);
    uint32_t shift = of == OutFormat::S24 ? 16 : 24;
    uint32_t keep = (1u << shift) - 1;
    for (uint32_t i = 0; i < frames; i++) {
        uint32_t m = uint32_t(dop_marker(at + i)) << shift;
        for (uint32_t c = 0; c < ch; c++, s++)
            *s = int32_t((uint32_t(*s) & keep) | m);
    }
}

void copy_out(const uint8_t* src, const PcmFormat& f, uint32_t n, uint8_t* out, OutFormat of, uint32_t ch)
{
    if (of == OutFormat::S16) {
        if (f.bytes == 2 && f.channels == ch) {
            memcpy(out, src, size_t(n) * ch * 2);
            return;
        }
        copy_map(src, f, n, reinterpret_cast<int16_t*>(out), ch,
                 [](int32_t v) { return int16_t(sat((int64_t(v) + 0x8000) >> 16, -32768, 32767)); });
    } else if (of == OutFormat::S24) {
        copy_map(src, f, n, reinterpret_cast<int32_t*>(out), ch, [](int32_t v) { return v >> 8; });
    } else {
        copy_map(src, f, n, reinterpret_cast<int32_t*>(out), ch, [](int32_t v) { return v; });
    }
}

constexpr uint32_t kMixMarginLocal = 21846, kMixMarginLive = 27146;

inline void lane_ramp(int32_t* w, uint32_t frames, uint32_t ch, uint32_t len, bool up)
{
    len = std::min(len, frames);
    int32_t* p = w + size_t(up ? 0 : frames - len) * ch;
    for (uint32_t i = 0; i < len; i++) {
        int64_t g = up ? i : len - 1 - i;
        for (uint32_t c = 0; c < ch; c++)
            p[size_t(i) * ch + c] = int32_t(int64_t(p[size_t(i) * ch + c]) * g / len);
    }
}

inline uint32_t lane_peak(uint32_t peak, int32_t gain, uint32_t margin)
{
    uint64_t p = (uint64_t(peak) * uint32_t(gain)) >> kCoefFrac;
    p += (p * margin) >> 16;
    return uint32_t(std::min<uint64_t>(p, UINT32_MAX / 2));
}

}

inline void Engine::mix_block(int32_t* w, uint32_t frames, uint32_t ch)
{
    MixLane& m = mx_;
    uint32_t len = std::max(1u, m.orate * kLiveRampMs / 1000);
    if (m.l_ramp_in || m.l_late)
        lane_ramp(w, frames, ch, len, true);
    m.l_ramp_in = false;
    m.l_late = m.l_head;
    m.l_head = false;
    int32_t gl = gain_local_.load(std::memory_order_relaxed);
    if (gl != kUnityGain || m.gain_l != kUnityGain)
        gain_ramp(m.gain_l, gl, w, frames, ch);
    m.gain_l = gl;
    uint32_t n = std::min(frames, m.have), samples = frames * ch, peak = 0, lo = 0, lv = 0;
    for (uint32_t i = 0; i < n * ch; i++) {
        lo |= uint32_t(w[i]);
        lv |= uint32_t(mix_out_[i]);
        w[i] += mix_out_[i];
    }
    for (uint32_t i = 0; i < samples; i++)
        peak = std::max(peak, uint32_t(w[i] < 0 ? -int64_t(w[i]) : int64_t(w[i])));
    if (m.have > n)
        memmove(mix_out_, mix_out_ + size_t(n) * ch, size_t(m.have - n) * ch * sizeof(int32_t));
    m.have -= n;
    auto over = [](uint32_t p) {
        return p <= (1u << kSigFrac) ? kUnityGain : int32_t((int64_t(1) << (kSigFrac + kCoefFrac)) / p);
    };
    int64_t rel = int64_t(kUnityGain) * frames / std::max<int64_t>(1, int64_t(m.orate) * kMixReleaseMs / 1000);
    int32_t g = int32_t(std::min<int64_t>(kUnityGain, int64_t(m.lim) + rel));
    if (lo && lv)
        g = std::min(g, over(peak));
    g = std::min(g, over(m.peak_l + m.peak_v));
    if (g != kUnityGain || m.lim != kUnityGain)
        gain_ramp(m.lim, g, w, frames, ch);
    m.lim = g;
    m.hist = true;
}

void* Engine::output_main(void* self)
{
    static_cast<Engine*>(self)->output_loop();
    return nullptr;
}

void Engine::post(const EngineEvent& ev)
{
    start_wait_.post(events_out_, ev);
    note_event();
}

void Engine::want_volume(int v)
{
    mix_want_ = v;
    mix_w_.wake(WakePrefs);
}

bool seq_after(uint32_t a, uint32_t b)
{
    uint32_t d = (a - b) & 0xffffff;
    return a && d && d < 0x800000;
}

int64_t Engine::clock_ns(clockid_t id)
{
    if (int64_t (*fn)(clockid_t) = clock_fn_.load(std::memory_order_relaxed))
        return fn(id);
    timespec ts;
    clock_gettime(id, &ts);
    return int64_t(ts.tv_sec) * 1000000000 + ts.tv_nsec;
}

int64_t Engine::backstop(int64_t ns)
{
    uint32_t o = backstop_ms_.load(std::memory_order_relaxed);
    return mono_ns() + (o ? int64_t(o) * 1000000 : ns);
}

int64_t Engine::second_backstop()
{
    uint32_t o = backstop_ms_.load(std::memory_order_relaxed);
    int64_t now = mono_ns();
    return o ? now + int64_t(o) * 1000000 : (now / 1000000000 + 1) * 1000000000;
}

uint32_t Engine::mix_post(MixOp op, int arg)
{
    if (!mix_started_)
        return 0;
    if (op == MixVolume)
        mix_want_ = arg;
    uint32_t seq = mix_req_.load(std::memory_order_relaxed) + 1;
    mix_last_.store(int(op) << 16 | (arg & 0xffff), std::memory_order_relaxed);
    mix_req_.store(seq, std::memory_order_release);
    if (!mix_q_.push(int(op) << 16 | (arg & 0xffff))) {
        mix_req_.store(seq - 1, std::memory_order_release);
        return 0;
    }
    mix_w_.wake(WakeCmd);
    return seq;
}

bool Engine::mix_sync(MixOp op, int arg, uint32_t* queued)
{
    uint32_t seq = mix_post(op, arg);
    if (queued)
        *queued = seq;
    return seq && mix_wait(seq);
}

bool Engine::mix_wait(uint32_t seq)
{
    auto acked = [&]() { return int32_t(mix_done_.load(std::memory_order_acquire) - seq) >= 0; };
    int64_t until = mono_ns() + int64_t(kMixWaitUs) * 1000;
    if (acked())
        return true;
#ifndef FD_LPA_FALLS
    lpa_idle_set(false);
#endif
    sink_->waiting(Wait::Mixer);
    bool ok = true;
    while (!acked())
        if (out_w_.wait_deadline(WakeAck | WakeCmd, until, acked) == WaitEnd::TimedOut) {
            ok = acked();
            break;
        }
    sink_->waiting(Wait::None);
    return ok;
}

#ifndef FD_LPA_FALLS
void Engine::lpa_idle_set(bool on)
{
    if constexpr (fd::board::kLpaIdleWake) {
        if (lpa_idle_ == on)
            return;
        lpa_idle_ = on;
        uint32_t w[16];
        if (lpa_words_.load(w)) {
            w[0] = (w[0] & ~16u) | uint32_t(on && (w[0] & 1)) << 4;
            lpa_words_.store(w);
        }
        note_event();
    }
}

#endif
void Engine::output_loop()
{
    fd::plat::enter_thread("fd-output", fd::plat::Role::Output);
    out_stack_.store(thread_setup(out_tid_));
    if (out_power_)
        mix_post(MixPower, 0);

    struct Range {
        uint32_t lo, hi;
    } drops[kMaxDrops], live_drops[kMaxDrops];
    uint32_t ndrops = 0, nlive = 0;
    auto dead_in = [](const Range* d, uint32_t n, uint32_t g) {
        for (uint32_t i = 0; i < n; i++)
            if (g >= d[i].lo && g < d[i].hi)
                return true;
        return false;
    };
    auto dead = [&](uint32_t g) { return dead_in(drops, ndrops, g); };
    auto live_dead = [&](uint32_t g) { return dead_in(live_drops, nlive, g); };
    auto unserved = [&]() -> uint32_t {
        uint32_t done = req_done_.load(std::memory_order_acquire);
        uint32_t seq = req_seq_.load(std::memory_order_relaxed);
        return int32_t(done - seq) < 0 ? seq : 0;
    };
    auto add_range = [](Range* d, uint32_t& n, uint32_t lo, uint32_t hi) {
        if (lo >= hi)
            return;
        for (bool merged = true; merged;) {
            merged = false;
            uint32_t j = 0;
            for (uint32_t i = 0; i < n; i++) {
                if (d[i].lo <= hi && lo <= d[i].hi) {
                    lo = std::min(lo, d[i].lo);
                    hi = std::max(hi, d[i].hi);
                    merged = true;
                } else {
                    d[j++] = d[i];
                }
            }
            n = j;
        }
        if (n == kMaxDrops) {
            d[0].lo = std::min(d[0].lo, d[1].lo);
            d[0].hi = std::max(d[0].hi, d[1].hi);
            memmove(&d[1], &d[2], sizeof(Range) * (kMaxDrops - 2));
            n--;
        }
        d[n++] = Range{lo, hi};
    };
    auto add_drop = [&](uint32_t lo, uint32_t hi) {
        if (lo < kLiveGen)
            add_range(drops, ndrops, lo, hi);
    };
    auto live_drop = [&](uint32_t lo, uint32_t hi) { add_range(live_drops, nlive, lo, hi); };
    auto prune_range = [](Range* d, uint32_t& n, uint32_t g) {
        uint32_t j = 0;
        for (uint32_t i = 0; i < n; i++)
            if (d[i].hi > g)
                d[j++] = d[i];
        n = j;
    };

    struct Bound {
        uint64_t pos;
        uint64_t start_frame;
        uint32_t gen, track;
        PcmFormat fmt;
        uint32_t stream;
        uint16_t speed = kStretchUnity;
        bool fresh;
        uint32_t ratio = 1, lead = 0;
    } bounds[kMaxBounds];
    uint32_t nb = 0;
    Bound playing{};
    bool have_playing = false;
    auto source_at = [](const Bound& b, uint64_t hw) {
        return b.start_frame + ((hw - b.pos) * b.ratio + b.lead) * b.speed / kStretchUnity;
    };

    bool open = false, user_flush = false, at_start = false;
    bool dop_warm = false, warm_due = false, warm_log = false;
    uint64_t warm_at = 0;
    int64_t warm_t = 0, warm_r = 0;
    bool port_on = false;
    const bool kept = route_kept();
    int64_t jack_wait_until = 0;
    int64_t t_due = 0, t_kept = 0, t_from = 0;
    bool t_mix = false, t_wait = false;
    uint32_t t_step = 0, perm_fails = 0, perm_key = 0;
    bool refused = false, mix_refused = false, node_held = false;
    auto end_keep = [&]() {
        t_due = t_kept = t_from = 0;
        t_step = 0;
        t_mix = t_wait = false;
    };
    auto keep_step = [&]() {
        uint32_t step = t_step ? std::min(t_step * 2, kKeepStepMaxMs) : kKeepStepMs;
        bool moved = step != t_step;
        t_step = step;
        t_due = mono_ns() + int64_t(step) * 1000000;
        return moved;
    };
    auto stop_keep_clock = [&]() {
        if (!t_from)
            return;
        t_kept += mono_ns() - t_from;
        t_from = 0;
    };
    bool resume_jack = false, resume_owed = false, resume_wait = false;
    uint32_t waited_req = 0;
    auto held_for = [&](uint32_t q) {
        if (q && q != waited_req) {
            prep_waits_.fetch_add(1, std::memory_order_relaxed);
            waited_req = q;
        }
        return q != 0;
    };
    bool paused = false;
    bool stalled = false;
    bool quiet = false;
    uint32_t quiet_left = 0, quiet_len = 0;
    bool have_resume = false, replay_dac = false;
    uint32_t replay = 0;
    PcmFormat fmt{};
    uint32_t ratio = 1, orate = 0;
    SinkInfo info{};
    uint32_t block = 0;
    uint32_t fill = 0;
    uint64_t written = 0;
    uint32_t last_gen = 0;
    uint32_t consumed = 0;
    bool one_start = false, start_two = false;
    uint32_t xr_base = 0;
    WaitStats wait_base[4];
    int64_t empty_ns = 0;
    int64_t drain_end = 0, reopen_from = 0;
    StartCost cost;
    struct CostOff {
        Sink* s;
        ~CostOff() { s->time_start(nullptr); }
    } cost_off{sink_};
    bool cost_on = false;
    int64_t cost_cpu0 = 0, cost_wall0 = 0;
    uint32_t cost_paces0 = 0, cost_arms0 = 0, cost_waits0 = 0;
    uint32_t prep_resume = 0, prep_open = 0, prep_flush = 0;
    bool late_prep = false;
    bool cost_due = false;
#ifdef FD_LPA_FALLS
    enum : uint32_t { StuckNone, StuckStart, StuckMove, StuckShort, StuckError, StuckPrepare };
    static const char* const kStuckWhy[] = {"", "the start window", "the move window", "a short take", "an error",
                                           "a failed prepare"};
#else
    enum : uint32_t {
        StuckNone, StuckStart, StuckMove, StuckShort, StuckError, StuckPrepare, StuckNoStep, StuckXrun, StuckPoll
    };
    static const char* const kStuckWhy[] = {"", "the start window", "the move window", "a short take", "an error",
                                           "a failed prepare", "no step on the long buffer",
                                           "an xrun on the long buffer", "a poll error"};
#endif
    bool stuck = false, dl_own = false, dl_moved = false, dl_base = false, dl_pend = false;
    uint32_t stuck_why = StuckNone, owed = 0, dl_fill = 0, dl_skip = 0, dl_drop0 = 0, loss_seq = 0;
    bool first_due = false, first_based = false, open_parked = false;
    uint64_t first_base = 0;
    for (uint32_t s : {loss_word_.load(std::memory_order_relaxed) >> 8, first_word_.load(std::memory_order_relaxed),
                       reopen_word_.load(std::memory_order_relaxed)})
        if (s && (!loss_seq || seq_after(s, loss_seq)))
            loss_seq = s;
    uint64_t dl_hw = 0;
    int64_t dl_set = 0, dl_move = 0, dl_open = 0, dl_first = -1;
    auto next_seq = [&]() {
        loss_seq = (loss_seq + 1) & 0xffffff;
        if (!loss_seq)
            loss_seq = 1;
        return loss_seq;
    };
    auto loss_post = [&](uint32_t why, bool pause = true, uint32_t tok = 0) {
        if constexpr (fd::board::kHybrid) {
            if (mx_.on && mx_.tied) {
                tok = mx_.tok;
                if (pause)
                    mx_.lost = true;
                else if (why == LostWait)
                    mx_.end_why = LaneOpen + 1;
            }
        }
        loss_tok_.store(tok, std::memory_order_relaxed);
        loss_word_.store(next_seq() << 8 | why, std::memory_order_release);
        open_parked = true;
        if (pause)
            paused_ = true;
        EngineEvent ev;
        ev.type = EngineEvent::SinkLost;
        ev.token = why;
        ev.delay = loss_seq << 8 | why;
        post(ev);
    };
    bool ph_on = false, ph_due = false;
    int64_t ph_from = 0, prep_end_cpu = 0, prep_end_wall = 0;
    auto ph_pre = [&]() { return ph_on && !ph_due; };
    auto put_cost = [&]() {
        cost_due = false;
        cost.paces = out_paces_.load(std::memory_order_relaxed) - cost_paces0;
        cost.arms = out_arms_.load(std::memory_order_relaxed) - cost_arms0;
        cost.resume_preps = prep_resume;
        cost.open_preps = prep_open;
        cost.flush_preps = prep_flush;
        prep_resume = prep_open = prep_flush = 0;
        uint32_t waits = prep_waits_.load(std::memory_order_relaxed);
        cost.waits = waits - cost_waits0;
        cost.first_ms = dl_first < 0 ? -1 : int32_t(dl_first / 1000000);
        cost_waits0 = waits;
        char line[StartCost::kLine];
        if (cost.line(line, sizeof line) > 0)
            fprintf(stderr, "%s", line);
        if (cost_mu_.try_lock()) {
            last_cost_ = cost;
            cost_mu_.unlock();
        }
    };
    auto put_phases = [&]() {
        ph_on = ph_due = false;
        char line[StartCost::kLine];
        if (cost.phases(line, sizeof line) > 0)
            fprintf(stderr, "%s", line);
    };
    auto arm_cost = [&]() {
        if (cost_due)
            put_cost();
        if (ph_due)
            put_phases();
        cost_on = debug_.load(std::memory_order_relaxed);
        ph_on = cost_on;
        ph_from = prep_end_wall = 0;
        cost = StartCost{};
        cost_paces0 = out_paces_.load(std::memory_order_relaxed);
        cost_arms0 = out_arms_.load(std::memory_order_relaxed);
        sink_->time_start(cost_on ? &cost : nullptr);
    };
    auto dl_now = [&]() { return Engine::clock_ns(CLOCK_MONOTONIC); };
    auto dl_arm = [&]() {
        dl_set = dl_now();
        dl_moved = dl_pend = false;
        dl_base = true;
        dl_fill = dl_skip = 0;
        dl_drop0 = sink_->dropped();
        first_based = false;
    };
    auto unheard = [&]() { return uint64_t(dl_skip) + uint32_t(sink_->dropped() - dl_drop0); };
    auto flush_sink = [&]() {
        arm_cost();
        prep_flush++;
        stage_rs_.reset();
        dop_warm = warm_due = warm_log = false;
        bool ok = sink_->flush();
        start_two = one_start;
        dl_arm();
        late_prep = false;
        if (ph_on) {
            cost.ph_cpu[StartCost::PhStop] = cost.cpu[StartCost::Stop];
            cost.ph_wall[StartCost::PhStop] = cost.wall[StartCost::Stop];
            cost.ph_cpu[StartCost::PhPrep] = cost.cpu[StartCost::Prepare];
            cost.ph_wall[StartCost::PhPrep] = cost.wall[StartCost::Prepare];
            StartCost::now(prep_end_cpu, prep_end_wall);
        }
        return ok || !sink_->own_dac();
    };
    auto stop_sink = [&]() {
        arm_cost();
        stage_rs_.reset();
        sink_->stop();
        start_two = one_start;
        dl_arm();
        late_prep = true;
        if (ph_on) {
            cost.ph_cpu[StartCost::PhStop] = cost.cpu[StartCost::Stop];
            cost.ph_wall[StartCost::PhStop] = cost.wall[StartCost::Stop];
            StartCost::now(prep_end_cpu, prep_end_wall);
        }
    };
    bool blk_bypass = true;
    int32_t blk_tube = kTubeUntagged;
    uint32_t hist_head = 0;
    uint32_t hist_count = 0;
    uint64_t stat_frames = 0;
    uint32_t rs_req = 0, rs_done = 0, rs_xr = 0;
    uint32_t took_owed = 0;
    uint64_t rs_hw = UINT64_MAX, pace_base = 0;
    int64_t pace_t0 = 0;
    bool rs_wait = false, rs_due = false, pcm_run = false, pace_on = false, rs_psv = false;
    uint32_t rs_ps = 0;

    bool live = false, live_wait = false, live_paced = false, cap_logged = false, live_start = false, ramp_in = false;
    uint32_t live_tok = 0, tok_gen = 0, tok_val = 0, live_planned = 0;
    uint32_t live_gen = 0, live_rate = 0, live_t = 0, live_cap = 0, splices_seen = 0, lane_gen = 0;
    bool on_live = false;
    auto lane = [&]() -> PcmRing& { return on_live ? live_ring_ : ring_; };
    uint64_t prime_to = 0, settle_to = 0, gap_from = 0;
    LiveGap gap{};
    LiveParams tok_lp{}, live_lp{};
    LiveDelayEma dly;
    bool dly_post = false;
    auto live_publish = [&](uint32_t frames, bool event) {
        live_delay_ = frames;
        live_dtok_ = live_tok;
        if (!event || live_paced)
            return;
        EngineEvent ev;
        ev.type = EngineEvent::LiveDelay;
        ev.token = live_tok;
        ev.delay = frames;
        post(ev);
    };
    auto timed = [&](EngineEvent::Type t, int64_t from, int64_t to) {
        EngineEvent ev;
        ev.type = t;
        ev.ms = uint32_t((to - from) / 1000000);
        ev.fmt = fmt;
        post(ev);
    };
    bool dop = false;
    int fs_cur = kFullScaleHigh;
    int port_cur = kOutputPort, port_held = port_found_ >= 0 ? port_found_ : kOutputPort;
    auto line_level = [&]() {
        return (fd::board::kOutputPortLine >= 0 && port_cur == fd::board::kOutputPortLine) ||
               (fd::board::kOutputPortCoax >= 0 && port_cur == fd::board::kOutputPortCoax);
    };
    int nos_cur = 0, nos_set = -1;
    bool nos_moved = false;
    uint64_t sent = 0;

    int vol_target = -1, vol_set = -1;
    int vol_cur = -1;
    int vol_step = 1;
    uint64_t fade_at = 0, fade_sent = 0;
    uint32_t start_frames = 0;
    int64_t started_ns = 0;

    EqSet* eqs[kEqOuts] = {};
    EqSet* eq = nullptr;
    const EqRateRow* row = nullptr;
    int8_t rec_eqb[kEqOuts];
    memset(rec_eqb, -1, sizeof rec_eqb);
    EqState eqst;
    eq_reset(eqst);
    uint32_t eq_slots = 0;
    int32_t pre_cur = -1;
    Tpdf tpdf{kEngineSeed};
    EqSet* retire_pending = nullptr;
    XfeedState xfst;
    xfeed_reset(xfst);
    int xf_cur = 0;
    int32_t xf_mix = 0;
    TubeState tbst;
    tube_reset(tbst);
    int tb_cur = 0;
    int32_t tb_mix = 0;
    bool tb_fresh = false;
    WidthCoef wd_from = width_coef(kWidthOff), wd_to = wd_from;
    int wd_cur = kWidthOff;
    int32_t wd_mix = kWidthUnity;

    bool anchored = false;
    uint64_t a_pos = 0, l_hw = 0;
    double a_sec = 0, l_sec = 0, lag_sum = 0;
    Fit fit_ts, fit_wall;
    uint32_t step_min = 0, step_max = 0;
    StreamStat cur_stat;
    Md5 tap;
    bool tapping = false;

    bool lng = false, rb_hold = false, lp_woke = false, lp_end = false, dsp_moved = false, lp_started = false;
#ifdef FD_LPA_FALLS
    bool lp_ramp = false, lp_err = false, lp_wlog = false, lp_cool = false;
    int64_t vol_t = 0;
    uint32_t lp_steps = 0, lp_wake_steps = 0, lp_xr = 0, fail_epoch = UINT32_MAX, short_epoch = UINT32_MAX;
    uint32_t lp_shallow = 0, lp_cool_ep = UINT32_MAX, lp_rearms = 0, lp_rearm_ep = UINT32_MAX;
    int64_t lp_step_boot = 0, lp_ref_mono = 0, lp_wake_mono = 0, lp_off = 0, lp_wlog_off = 0, lp_wlog_mono = 0;
    uint64_t lp_step_hw = 0, lp_last_hw = 0, lp_wlog_hw = 0, lp_cool_us = 0;
    int xf_seen = 0, wd_seen = kWidthOff, tb_seen = 0;
    uint32_t tr_n[kTraceKinds] = {}, tr_trip = 0, tr_seen = 0, tr_opens = 0, tr_fam = 0, lp_step_q = 0, tr_xq = 0;
    uint64_t tr_xhw = 0;
#else
    bool lp_ramp = false, lp_err = false, lp_wlog = false, lp_deep = false, lp_deep_pub = false, lp_gap_long = false;
    int64_t vol_t = 0, lp_slept = 0, lp_start_boot = 0;
    uint32_t lp_steps = 0, lp_wake_steps = 0, lp_xr = 0, lp_shallow = 0;
    int64_t lp_step_boot = 0, lp_ref_mono = 0, lp_wake_mono = 0, lp_off = 0, lp_wlog_off = 0, lp_wlog_mono = 0;
    int64_t lp_step_gap = 0;
    uint64_t lp_step_hw = 0, lp_last_hw = 0, lp_wlog_hw = 0;
    int xf_seen = 0, wd_seen = kWidthOff, tb_seen = 0;
    uint32_t tr_n[kTraceKinds] = {}, tr_trip = 0, tr_seen = 0, tr_opens = 0, tr_fam = 0, lp_step_q = 0, tr_xq = 0;
    uint64_t tr_xhw = 0, tr_cut = UINT64_MAX;
#endif
    int64_t tr_from = 0, tr_start = 0, tr_rec = 0;
    bool tr_cold = false, pcm_refused = false;
    uint64_t tr_base = 0;

    auto rs_store = [&]() { out_rs_.store(rs_req << 16 | rs_done, std::memory_order_release); };
    auto pay_owed = [&]() {
        if (!took_owed)
            return;
        flush_took_.store(flush_took_.load(std::memory_order_relaxed) + took_owed, std::memory_order_release);
        took_owed = 0;
    };
    auto rs_begin = [&](bool due) {
        rs_req = (rs_req + 1) & 0xffff;
        rs_wait = true;
        rs_due = due;
        settle_watch_.store(rs_psv, std::memory_order_relaxed);
        rs_hw = UINT64_MAX;
        pcm_run = false;
        rs_store();
        pay_owed();
    };
    auto rs_settle = [&]() {
        rs_wait = false;
        rs_due = false;
        settle_watch_.store(false, std::memory_order_relaxed);
        if (rs_done != rs_req) {
            rs_done = rs_req;
            rs_store();
        }
    };
    auto rs_stop = [&]() {
        pcm_run = false;
        rs_settle();
    };
    auto rs_seen = [&](uint64_t hw) {
        if (!rs_wait)
            return;
        if (rs_hw == UINT64_MAX) {
            rs_hw = hw;
        } else if (hw > rs_hw) {
            pcm_run = true;
            uint32_t w = rs_psv ? settled_word_.load(std::memory_order_acquire) : 0;
            if (w >> 31 && (w & 0x7fffffff) == rs_ps)
                return;
            rs_settle();
            if (!ph_on || !ph_from || cost.paired >= 0)
                return;
            cost.paired = mono_ns() - ph_from;
            if (ph_due && !cost_due)
                put_phases();
        }
    };
    auto rs_mark = [&]() {
        rs_psv = false;
        if (!sink_->codec_paths() || !mixer_ || !(settled_word_.load(std::memory_order_acquire) >> 31))
            return;
        settle_watch_.store(rs_wait, std::memory_order_relaxed);
        uint32_t w = mix_sync(MixSettled, 0) ? settled_word_.load(std::memory_order_acquire) : 0;
        rs_psv = w >> 31;
        rs_ps = w & 0x7fffffff;
        if (!rs_psv)
            settle_watch_.store(false, std::memory_order_relaxed);
    };
    auto rs_recover = [&](uint32_t lost) {
        rs_xr = sink_->xruns();
        rs_begin(false);
        rs_mark();
        pace_on = false;
        if (!lng)
            owed += lost;
        dl_fill = 0;
        dl_pend = false;
    };
    sink_->bind_recover([](void* p, uint32_t lost) { (*static_cast<decltype(rs_recover)*>(p))(lost); }, &rs_recover);

    auto pace_arm = [&]() {
        pace_on = out_pace_.load(std::memory_order_relaxed) && open && !lng && !live;
        if (pace_on)
            out_arms_.fetch_add(1, std::memory_order_relaxed);
        pace_base = written;
        pace_t0 = 0;
    };

    auto publish_pos = [&](uint64_t v, int64_t t = 0, uint32_t cap = 0, uint32_t rate = 0) {
        uint32_t s = pos_seq_.load(std::memory_order_relaxed);
        pos_seq_.store(s + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        pos_lo_.store(uint32_t(v), std::memory_order_relaxed);
        pos_hi_.store(uint32_t(v >> 32), std::memory_order_relaxed);
        pos_gen_.store(playing.gen, std::memory_order_relaxed);
        pos_speed_.store(playing.speed, std::memory_order_relaxed);
        pos_t_lo_.store(uint32_t(uint64_t(t)), std::memory_order_relaxed);
        pos_t_hi_.store(uint32_t(uint64_t(t) >> 32), std::memory_order_relaxed);
        pos_cap_.store(cap, std::memory_order_relaxed);
        pos_rate_.store(rate, std::memory_order_relaxed);
        pos_seq_.store(s + 2, std::memory_order_release);
    };

    auto pcm_row = [&](const EqSet* set, int out, uint32_t rate, uint32_t in_rate, int cls, int eqb,
                       uint32_t& cap) -> const EqRateRow* {
        const EqRateRow* r = set && set->active ? eq_row(set, rate) : nullptr;
        cap = 0;
        if (!r)
            return nullptr;
        int i = 0;
        while (i < kEqRates && kEqRateList[i] != in_rate)
            i++;
        int budget = i < kEqRates ? eq_budget_[out][i][cls] : 0;
        if constexpr (fd::board::kHybrid)
            if (mx_.on && out == int(EqOut::Dac) && i < kEqRates)
                eqb = mx_.eqb[out];
        if (eqb >= 0)
            budget = std::min(budget, eqb);
        if (int(r->count) <= budget)
            return r;
        r = eq_row(set, rate, true);
        int level = 1;
        if (!r || int(r->count) > budget) {
            r = nullptr;
            level = 2;
        }
        cap = eq_cap(level, in_rate, cls);
        return r;
    };
    auto dop_trim = [&](const PcmFormat& f) {
        uint32_t k = f.rate / 176400, cap = 0;
        const EqSet* set = eqs[int(EqOut::Dac)];
        const EqRateRow* r = pcm_row(set, int(EqOut::Dac), 352800, 352800, k == 4 ? 3 : int(k), -1, cap);
        return r ? std::max(0, int((cap & 3) == 1 ? set->correction_loud_n : set->loud_n)) : 0;
    };
    auto store_trim = [&](const PcmFormat& f) {
        int t = 0;
        if (fd::board::kDop && (f.pad & kDopFlag) && sink_->dac()) {
            t = dop_trim(f);
            dop_stream_trim_.store(t, std::memory_order_relaxed);
        }
        if (dop_trim_.exchange(t) != t)
            mix_w_.wake(WakePrefs);
    };
    auto select_row = [&]() {
        int out = int(open && !sink_->dac() ? EqOut::Pipe : EqOut::Dac);
        eq = eqs[out];
        uint32_t cap = 0;
        row = open && !dop ? pcm_row(eq, out, orate, fmt.rate, dsd_class(fmt), rec_eqb[out], cap) : nullptr;
        if (open)
            store_trim(fmt);
        if (open && !dop)
            eq_cap_.store(cap, std::memory_order_relaxed);
        if (row && row->count == 0 && row->preamp_q == (1 << kCoefFrac))
            row = nullptr;
        uint32_t slots = 0;
        for (uint32_t b = 0; row && b < row->count; b++)
            slots |= 1u << row->bq[b].slot;
        for (int b = 0; b < kEqSetBands; b++)
            if ((slots & ~eq_slots) >> b & 1)
                memset(eqst.s[b], 0, sizeof eqst.s[b]);
        eq_slots = slots;
    };

    auto xf_slot = [&]() {
        if (!open || dop || fmt.channels != 2 || info.channels != 2 || !sink_->dac())
            return -1;
        for (int i = 0; i < kEqRates; i++)
            if (kEqRateList[i] == orate)
                return i;
        return -1;
    };

    auto xf_restart = [&]() {
        xfeed_reset(xfst);
        xf_cur = xf_slot() < 0 ? 0 : xfeed_want_.load(std::memory_order_relaxed);
        xf_mix = xf_cur ? kXfeedUnity : 0;
    };

    auto xf_needed = [&]() {
        if (xf_slot() < 0) {
            xf_cur = 0;
            xf_mix = 0;
            return false;
        }
        return xf_cur != 0 || xfeed_want_.load(std::memory_order_relaxed) != 0;
    };

    auto xf_block = [&](int32_t* w, uint32_t frames) {
        int slot = xf_slot();
        if (slot < 0) {
            xf_cur = 0;
            xf_mix = 0;
            return;
        }
        int want = xfeed_want_.load(std::memory_order_relaxed);
        if (!xf_cur) {
            if (!want)
                return;
            xfeed_reset(xfst);
            xf_cur = want;
            xf_mix = 0;
        }
        int32_t step = want != xf_cur ? -xfeed_step(orate) : xf_mix == kXfeedUnity ? 0 : xfeed_step(orate);
        xf_mix = xfeed_run(xf_table_[xf_cur - 1][slot], xfst, w, frames, xf_mix, step);
        if (want != xf_cur && xf_mix == 0)
            xf_cur = 0;
    };

    auto tb_slot = [&]() {
        if (!open || dop || info.channels != 2 || !sink_->dac())
            return -1;
        for (int i = 0; i < kEqRates; i++)
            if (kEqRateList[i] == orate)
                return i;
        return -1;
    };

    auto tb_want = [&](int32_t k) { return tube_rung(tube_want_.load(std::memory_order_relaxed), k) + 1; };

    auto tb_restart = [&]() {
        tube_reset(tbst);
        tb_cur = tb_slot() < 0 ? 0 : tb_want(blk_tube);
        tb_mix = tb_cur ? kTubeUnity : 0;
        tb_fresh = tb_cur != 0;
    };

    auto tb_needed = [&]() {
        if (tb_slot() < 0) {
            tb_cur = 0;
            tb_mix = 0;
            tb_fresh = false;
            return false;
        }
        return tb_cur != 0 || tube_want_.load(std::memory_order_relaxed) != 0;
    };

    auto tb_block = [&](int32_t* w, uint32_t frames) {
        int slot = tb_slot();
        if (slot < 0) {
            tb_cur = 0;
            tb_mix = 0;
            tb_fresh = false;
            return;
        }
        int want = tb_want(blk_tube);
        if (tb_fresh) {
            tb_fresh = false;
            if (want != tb_cur) {
                tube_reset(tbst);
                tb_cur = want;
                tb_mix = want ? kTubeUnity : 0;
            }
        }
        if (!tb_cur) {
            if (!want)
                return;
            tube_reset(tbst);
            tb_cur = want;
            tb_mix = 0;
        }
        int32_t step = want != tb_cur ? -tube_step(orate) : tb_mix == kTubeUnity ? 0 : tube_step(orate);
        tb_mix = tube_run(tb_coef_[tb_cur - 1][slot], tbst, w, frames, tb_mix, step);
        if (want != tb_cur && tb_mix == 0)
            tb_cur = 0;
    };

    auto wd_ok = [&]() { return open && !dop && fmt.channels == 2 && info.channels == 2 && sink_->dac(); };

    auto wd_restart = [&]() {
        wd_cur = wd_ok() ? width_want_.load(std::memory_order_relaxed) : kWidthOff;
        wd_from = wd_to = width_coef(wd_cur);
        wd_mix = kWidthUnity;
    };

    auto wd_needed = [&]() {
        if (!wd_ok()) {
            wd_restart();
            return false;
        }
        return wd_cur != kWidthOff || wd_mix != kWidthUnity || width_want_.load(std::memory_order_relaxed) != kWidthOff;
    };

    auto wd_block = [&](int32_t* w, uint32_t frames) {
        if (!wd_ok()) {
            wd_restart();
            return;
        }
        int want = width_want_.load(std::memory_order_relaxed);
        if (want != wd_cur) {
            wd_from = width_between(wd_from, wd_to, wd_mix);
            wd_to = width_coef(want);
            wd_cur = want;
            wd_mix = 0;
        }
        if (wd_mix == kWidthUnity && wd_cur == kWidthOff)
            return;
        wd_mix = width_run(wd_from, wd_to, w, frames, wd_mix, wd_mix == kWidthUnity ? 0 : width_step(orate));
        if (wd_mix == kWidthUnity)
            wd_from = wd_to;
    };

    auto close_stat = [&]() {
        if (!open)
            return;
        cur_stat.frames = stat_frames;
        cur_stat.xruns = sink_->xruns() - xr_base;
        const Waker* ws[4] = {&out_w_, &dec_w_, &mix_w_, &live_w_};
        for (int i = 0; i < 4; i++) {
            WaitStats w = ws[i]->stats();
            cur_stat.waits[i] = w.waits - wait_base[i].waits;
            cur_stat.timeouts[i] = w.timeouts - wait_base[i].timeouts;
        }
        cur_stat.empty_ms = uint32_t(empty_ns / 1000000);
        if (anchored && l_sec > 1.0 && fit_ts.n > 16) {
            cur_stat.seconds = l_sec;
            cur_stat.ppm = (fit_ts.slope() / double(orate) - 1.0) * 1e6;
            cur_stat.wall_ppm = (fit_wall.slope() / double(orate) - 1.0) * 1e6;
            cur_stat.tstamp_lag_ms = lag_sum / fit_ts.n * 1e3;
            cur_stat.hw_step_min = step_min;
            cur_stat.hw_step_max = step_max;
            cur_stat.measured = true;
        }
        if (tapping) {
            tap.finish(cur_stat.tap);
            cur_stat.tapped = true;
        }
        uint32_t n = nstats_.load(std::memory_order_relaxed);
        if (n < kMaxStreams) {
            stats_[n] = cur_stat;
            nstats_.store(n + 1, std::memory_order_release);
        }
    };

    auto ramp_step = [&]() {
        double block_ms = open ? (lng ? double(kVolTickMs) : 1000.0 * block / orate) : 20.0;
        int steps = std::max(1, int(kRampMs / std::max(1.0, block_ms)));
        int span = std::abs(vol_target - std::max(0, vol_cur));
        vol_step = std::max(1, (span + steps - 1) / steps);
    };

    auto apply_volume = [&]() {
        if (!mixer_ || vol_target < 0 || vol_cur == vol_target)
            return;
        if (vol_cur < 0)
            vol_cur = 0;
        if (vol_cur < vol_target)
            vol_cur = std::min(vol_target, vol_cur + vol_step);
        else
            vol_cur = std::max(vol_target, vol_cur - vol_step);
        want_volume(vol_cur);
    };

    auto lp_volume = [&]() {
        if (fade_at || !mixer_ || vol_target < 0 || vol_cur == vol_target) {
            vol_t = 0;
            return false;
        }
        int64_t now = Engine::clock_ns(CLOCK_MONOTONIC);
        int64_t ticks = vol_t ? (now - vol_t) / (int64_t(kVolTickMs) * 1000000) : 1;
        if (ticks > 0) {
            vol_t = now;
            for (int64_t i = 0; i < std::min<int64_t>(ticks, 64) && vol_cur != vol_target; i++)
                apply_volume();
        }
        return vol_cur != vol_target;
    };

    auto hw_frames = [&]() -> uint64_t {
        uint32_t delay = 0;
        timespec ts{};
        if (!open || !sink_->position(delay, ts))
            return written;
        uint64_t q = uint64_t(delay) + owed;
        return written > q ? written - q : 0;
    };

    uint32_t grace_id = 0;
    int64_t grace_end = 0;
    auto jack_gone = [&]() {
        if (jack_out_.load(std::memory_order_acquire))
            return true;
        uint32_t g = jack_grace_.load(std::memory_order_acquire);
        if (!g)
            return false;
        int64_t now = Engine::clock_ns(CLOCK_MONOTONIC);
        if (g != grace_id) {
            grace_id = g;
            grace_end = now + int64_t(fd::board::kJackDetectMs) * 1000000;
        }
        return !(open && sink_->dac()) || now >= grace_end;
    };

    auto jack_why = [&]() { return jack_out_.load(std::memory_order_acquire) ? LostJackOut : LostJackUnknown; };

    auto route_due = [&]() {
        return fd::board::kJackDetectMs && !port_on && !open && jack_known_.load(std::memory_order_acquire) &&
               !jack_gone() && sink_->next_dac();
    };

    auto jack_waiting = [&]() { return jack_wait_until && mono_ns() < jack_wait_until; };

    auto cmd_ready = [&]() {
        bool eq_due = !retire_pending && (eq_next_[0].load() || eq_next_[1].load());
        bool jack_out = jack_gone();
        return !ui_out_.empty() || vol_want_.load() >= 0 || nos_want_.load() >= 0 || !dec_out_.empty() || eq_due ||
               (retire_pending && !retired_.full()) || quit_.load() ||
               (!kept && port_on && !(open && sink_->dac()) && jack_out && !jack_waiting()) || route_due();
    };

    auto jack_ready = [&]() { return cmd_ready() || !jack_gone(); };

    int64_t ra_t = 0, ra_over = 0, ra_off = 0;
    uint64_t ra_hw = 0;
    bool ra_win = false;
    uint64_t ra_wake_hw = 0;
    int64_t ra_wake_boot = 0, ra_wake_mono = 0, ra_win_at = 0, ra_shadow = 0, ra_main = 0;
    uint32_t ra_rebases = 0;
    int64_t ra_shut = 0;
    bool ra_by_hw = false;
    auto ran_ahead = [&]() {
        uint32_t ms = run_ahead_ms_.load(std::memory_order_relaxed);
        uint32_t delay = 0;
        timespec ts{};
        if (!ms || !open || !sink_->dac() || !sink_->position(delay, ts))
            return false;
        uint64_t q = uint64_t(delay) + owed;
        uint64_t hw = written > q ? written - q : 0;
        int64_t t = Engine::clock_ns(CLOCK_BOOTTIME), mono = Engine::clock_ns(CLOCK_MONOTONIC);
        int64_t moved = 0;
        if (ra_t && hw >= ra_hw) {
            int64_t us = std::min<int64_t>(t - ra_t, 1000000000000) / 1000;
            moved = int64_t(hw - ra_hw) - us * orate * 101 / 100000000;
        }
        bool rebase = ra_t && t - mono - ra_off > kLpaWakeJumpNs;
        if (ra_win) {
            ra_shadow = std::max<int64_t>(0, ra_shadow + moved);
            ra_main = std::max(ra_main, ra_shadow);
            uint64_t est = ra_wake_hw + uint64_t(std::max<int64_t>(0, t - ra_wake_boot)) * orate / 1000000000;
            bool by_hw = hw + lp_shallow >= est;
            bool cap = !by_hw && mono - ra_wake_mono >= int64_t(fd::board::kLpaNoStepMs) * 1000000;
            rebase = rebase || !cap || hw + orate >= est;
            ra_rebases += rebase;
            if (by_hw || cap) {
                ra_win = false;
                ra_shut = t;
                ra_by_hw = by_hw;
                if (debug_.load(std::memory_order_relaxed)) {
                    EngineEvent ge;
                    ge.type = EngineEvent::LpaGuard;
                    ge.token = ra_rebases;
                    ge.frame = uint64_t((int64_t(hw) - int64_t(est)) * 1000 / int64_t(orate));
                    ge.delay = uint32_t(ra_main * 1000 / orate);
                    ge.ms = uint32_t((t - ra_win_at) / 1000000);
                    ge.fresh = by_hw;
                    post(ge);
                }
            }
        }
        ra_over = rebase ? 0 : std::max<int64_t>(0, ra_over + moved);
        ra_t = t;
        ra_hw = hw;
        ra_off = t - mono;
        return ra_over > int64_t(orate) * ms / 1000 + (lng ? std::max(info.period, lp_shallow) : info.buffer);
    };

    auto advance_to = [&](uint64_t hw, bool arm = true) {
        if constexpr (fd::board::kHybrid) {
            MixLane& m = mx_;
            while (m.nspan && hw >= m.span[0].to) {
                uint64_t from = m.span[0].from, len = m.span[0].to - from;
                for (uint32_t i = 0; i < nb; i++)
                    if (bounds[i].pos <= from)
                        bounds[i].pos += len;
                if (playing.pos <= from && have_playing)
                    playing.pos += len;
                memmove(&m.span[0], &m.span[1], sizeof(MixSpan) * (m.nspan - 1));
                m.nspan--;
            }
            if (m.nspan && hw >= m.span[0].from)
                hw = m.span[0].from;
            else if (!m.nspan && m.l_silent && hw >= m.span_from)
                hw = m.span_from;
        }
        bool had = start_wait_.on;
        if (had || start_wait_.held)
            start_wait_.retry(events_out_);
        bool started = had && !start_wait_.on, posted = false;
        while (nb && hw >= bounds[0].pos) {
            playing = bounds[0];
            have_playing = true;
            memmove(&bounds[0], &bounds[1], sizeof(Bound) * (nb - 1));
            nb--;
            play_gen_ = playing.gen;
            play_track_ = playing.track;
            EngineEvent ev;
            ev.type = EngineEvent::Started;
            ev.at_us = Engine::clock_ns(CLOCK_MONOTONIC) / 1000;
            ev.gen = playing.gen;
            ev.track = playing.track;
            ev.fmt = playing.fmt;
            ev.sink = info;
            ev.stream = playing.stream;
            ev.fresh = playing.fresh;
            ev.speed = playing.speed;
            ev.frame = playing.start_frame;
            if (arm) {
                first_due = true;
                first_based = true;
                uint64_t skip = unheard();
                first_base = lng ? hw : hw > skip ? hw - skip : 0;
            }
            if (playing.track == kLiveTrack)
                continue;
            if (start_wait_.started(events_out_, ev))
                started = posted = true;
            else
                fprintf(stderr, "funeos: output: started %u waits, event queue full\n", playing.track);
        }
        if (posted && cost_on && cost.wall[StartCost::Dsp] >= 0) {
            cost.rate = playing.fmt.rate;
            cost.set(StartCost::Start, cost_cpu0, cost_wall0);
            if (ph_pre() && prep_end_wall)
                cost.add(StartCost::PhFill, prep_end_cpu, prep_end_wall);
            ph_due = ph_on;
            cost_on = false;
            cost_due = true;
            sink_->time_start(nullptr);
        }
        if (cost_due && !pace_on)
            put_cost();
        if (ph_due && !cost_due && cost.paired >= 0)
            put_phases();
        if (started)
            if (void (*fn)() = bound_fn_.load(std::memory_order_relaxed))
                fn();
        if (have_playing && hw >= playing.pos && lng && open && lp_steps) {
            uint64_t lim = std::min(written, nb ? bounds[0].pos : written);
            uint64_t cap = (lim > hw ? lim - hw : 0) * playing.speed / kStretchUnity;
            publish_pos(source_at(playing, hw), Engine::clock_ns(CLOCK_BOOTTIME),
                        uint32_t(std::min<uint64_t>(cap, UINT32_MAX)),
                        uint32_t(uint64_t(fmt.rate) * playing.speed / kStretchUnity));
        } else if (have_playing && hw >= playing.pos) {
            publish_pos(source_at(playing, hw));
        }
        if (started)
            note_event();
    };

    auto tr_next = [&]() {
        tr_trip++;
        tr_seen = 0;
        tr_from = Engine::clock_ns(CLOCK_MONOTONIC);
        tr_cold = false;
    };
    auto trace = [&](uint32_t kind, EngineEvent& ev, const PcmFormat& f) {
        uint32_t n = ++tr_n[kind];
        if (tr_seen & 1u << kind)
            return;
        tr_seen |= 1u << kind;
        ev.type = EngineEvent::LpaTrace;
        ev.token = kind << 24 | (n & 0xffffff);
        ev.stream = tr_trip;
        ev.fmt = f;
        post(ev);
    };
    auto tr_wake = [&](int64_t mono) { return lp_woke ? (mono - lp_wake_mono) / 1000000 : int64_t(-1); };
    auto xrun_trace = [&](uint32_t kind, int64_t mono) {
        EngineEvent te;
        te.gen = tr_rec ? uint32_t((mono - tr_rec) / 1000000) : UINT32_MAX;
        te.track = tr_xq;
        te.delay = uint32_t(tr_xhw > tr_base ? tr_xhw - tr_base : 0);
        te.ms = uint32_t((mono - tr_from) / 1000000);
        te.frame = stalled_.load(std::memory_order_relaxed);
        te.at_us = tr_wake(mono);
        te.speed = uint16_t(sink_->stream_state());
        te.fresh = (tr_seen & 1u << TraceWritePrepare) != 0;
        te.parks = !ring_.has_data();
        trace(kind, te, fmt);
    };
    auto poll_trace = [&](uint32_t site) {
        EngineEvent te;
        te.delay = site;
        te.ms = uint16_t(out_w_.revents());
        te.speed = uint16_t(sink_->stream_state());
        te.fresh = sink_->broken();
        trace(TracePollError, te, fmt);
    };

#ifdef FD_LPA_FALLS
    auto want_long = [&]() {
        return fd::board::kLpaLong && long_want_.load(std::memory_order_relaxed) &&
               long_epoch_.load(std::memory_order_relaxed) != fail_epoch;
    };
#else
    auto want_long = [&]() { return fd::board::kLpaLong && long_want_.load(std::memory_order_relaxed); };
#endif
    auto can_long = [&](const PcmFormat& f) {
        return fd::board::kLpaLong && !(f.pad & (kLiveFlag | kDopFlag)) && sink_->lpa() && sink_->native_rate(f);
    };
#ifdef FD_LPA_FALLS
    auto lp_allowed = [&](const PcmFormat& f) {
        return can_long(f) && short_epoch != long_epoch_.load(std::memory_order_relaxed);
    };
    auto lp_cooling = [&]() {
        return lp_cool && lp_cool_ep == long_epoch_.load(std::memory_order_relaxed) &&
               long_want_.load(std::memory_order_relaxed);
    };
#endif
    auto lp_period_ns = [&]() { return int64_t(info.period) * 1000000000 / std::max(1u, orate); };
    const int64_t lp_nostep_ns = int64_t(fd::board::kLpaNoStepMs) * 1000000;

    auto lp_reset = [&](bool opened = false) {
        int64_t boot = Engine::clock_ns(CLOCK_BOOTTIME), mono = Engine::clock_ns(CLOCK_MONOTONIC);
        if (!opened)
            tr_next();
        lp_steps = lp_wake_steps = lp_step_q = tr_xq = 0;
        tr_start = 0;
#ifndef FD_LPA_FALLS
        tr_cut = UINT64_MAX;
        lp_deep = want_long();
        lpa_idle_set(false);
        lp_step_gap = 0;
#endif
        lp_woke = lp_end = dsp_moved = lp_started = lp_err = lp_wlog = false;
        lp_step_hw = lp_last_hw = tr_base = tr_xhw = 0;
        lp_step_boot = boot;
#ifdef FD_LPA_FALLS
        lp_ref_mono = mono;
#else
        lp_ref_mono = mono - lp_slept;
#endif
        lp_off = boot - mono;
        ra_win = false;
        lp_xr = sink_->xruns();
        xf_seen = xfeed_want_.load(std::memory_order_relaxed);
        wd_seen = width_want_.load(std::memory_order_relaxed);
        tb_seen = tube_want_.load(std::memory_order_relaxed);
    };

    auto lp_track = [&](uint64_t hw) {
        int64_t boot = Engine::clock_ns(CLOCK_BOOTTIME), mono = Engine::clock_ns(CLOCK_MONOTONIC);
        int64_t off = boot - mono;
        if (off - lp_off > kLpaWakeJumpNs) {
            if (!lp_wlog) {
                lp_wlog_off = lp_off;
                lp_wlog_mono = mono;
                lp_wlog_hw = lp_last_hw;
            }
            if (!ra_win) {
                ra_win = true;
                ra_wake_hw = lp_step_hw;
                ra_wake_boot = lp_step_boot;
                ra_win_at = boot;
                ra_rebases = 0;
                ra_shadow = ra_main = ra_over;
            }
            ra_wake_mono = mono;
            lp_woke = lp_wlog = true;
            lp_wake_steps = lp_steps;
#ifdef FD_LPA_FALLS
            lp_wake_mono = lp_ref_mono = mono;
#else
            lp_wake_mono = mono;
            lp_ref_mono = mono - lp_slept;
#endif
            lp_last_hw = std::max(lp_last_hw, hw);
        }
        lp_off = off;
        if (lp_wlog && hw > lp_wlog_hw) {
            lp_wlog = false;
            EngineEvent we;
            we.type = EngineEvent::LpaWake;
            we.token = uint32_t((off - lp_wlog_off) / 1000000);
            we.delay = uint32_t((mono - lp_wlog_mono) / 1000000);
            we.frame = hw - lp_wlog_hw;
            we.track = uint32_t(written - hw);
            post(we);
            note_event();
        }
        if (hw > lp_last_hw) {
            if (!lp_steps && debug_.load(std::memory_order_relaxed)) {
                EngineEvent te;
                te.gen = tr_opens;
#ifdef FD_LPA_FALLS
                te.ms = tr_start ? uint32_t((mono - tr_start) / 1000000) : 0;
#else
                te.ms = tr_start ? uint32_t((mono - lp_slept - tr_start) / 1000000) : 0;
#endif
                te.fresh = tr_cold;
                trace(TraceFirstStep, te, fmt);
            }
#ifdef FD_LPA_FALLS
            if (lp_cooling())
                lp_cool_us += (hw - lp_last_hw) * 1000000 / std::max(1u, orate);
#else
            lp_step_gap = lp_steps && hw - lp_step_hw <= lp_shallow / 3
                              ? int64_t((hw - lp_step_hw) * 1000000000 / std::max(1u, orate))
                              : 0;
#endif
            lp_steps++;
            lp_step_hw = lp_last_hw = hw;
            lp_step_q = uint32_t(written - hw);
            lp_step_boot = boot;
#ifdef FD_LPA_FALLS
            lp_ref_mono = mono;
#else
            lp_ref_mono = mono - lp_slept;
#endif
        }
    };

    auto lp_est = [&]() -> uint64_t {
        if (!lp_steps)
            return lp_last_hw;
        int64_t el = Engine::clock_ns(CLOCK_BOOTTIME) - lp_step_boot;
        uint64_t e = lp_step_hw + (el > 0 ? uint64_t(el) * orate / 1000000000 : 0);
        return std::max(lp_last_hw, std::min(e, written));
    };

#ifndef FD_LPA_FALLS
    auto lp_from = [&]() -> uint64_t {
        if (tr_cut == UINT64_MAX)
            return lp_est();
        uint64_t at = lp_last_hw > tr_cut ? lp_last_hw - tr_cut : 0;
        return have_playing ? std::max(at, playing.pos) : at;
    };

#endif
    auto lp_rebase = [&](bool opened = false) {
        lp_reset(opened);
        lp_step_hw = lp_last_hw = tr_base = written;
    };

    auto lp_target = [&]() { return want_long() ? info.buffer : lp_shallow; };

    auto lp_space = [&](uint32_t top) -> uint32_t {
        uint32_t delay = 0;
        timespec ts{};
        if (!sink_->position(delay, ts))
            return 0;
        return delay < top ? top - delay : 0;
    };
    auto lp_room = [&]() { return lp_space(lp_target()); };

    auto lp_publish = [&]() {
        if constexpr (!fd::board::kLpaLong)
            return;
        bool on = open && lng;
        bool ramp = mixer_ && vol_target >= 0 && vol_cur != vol_target;
        bool full = on && want_long() && !lp_end && !ramp && !lp_room();
        bool fresh = lp_steps > (lp_woke ? lp_wake_steps : 0);
        int64_t boot = Engine::clock_ns(CLOCK_BOOTTIME);
        uint64_t next = 0;
        for (uint32_t i = 0; i < nb && !next; i++)
            if (bounds[i].pos > lp_step_hw && bounds[i].track != kLiveTrack)
                next = bounds[i].pos;
        uint32_t w[16] = {uint32_t(on) | uint32_t(full) << 1 | uint32_t(fresh) << 2 | uint32_t(next != 0) << 3,
                          orate,
                          lp_steps,
                          info.period,
                          uint32_t(uint64_t(boot)),
                          uint32_t(uint64_t(boot) >> 32),
                          uint32_t(uint64_t(lp_off)),
                          uint32_t(uint64_t(lp_off) >> 32),
                          uint32_t(uint64_t(lp_step_boot)),
                          uint32_t(uint64_t(lp_step_boot) >> 32),
                          uint32_t(lp_step_hw),
                          uint32_t(lp_step_hw >> 32),
                          uint32_t(written),
                          uint32_t(written >> 32),
                          uint32_t(next),
                          uint32_t(next >> 32)};
#ifdef FD_LPA_FALLS
        lpa_words_.store(w);
#else
        bool deep = fd::board::kLpaIdleWake && on && want_long();
        if constexpr (fd::board::kLpaIdleWake)
            w[0] |= uint32_t(lpa_idle_ && on) << 4 | uint32_t(deep) << 5;
        lpa_words_.store(w);
        if (deep != lp_deep_pub) {
            lp_deep_pub = deep;
            note_event();
        }
#endif
    };

    auto stuck_log = [&](int64_t now) {
        uint32_t delay = 0;
        timespec ts{};
        bool pos = open && sink_->position(delay, ts);
        char to[24] = "";
        if (orate != fmt.rate)
            snprintf(to, sizeof to, " to %u Hz", orate);
#ifndef FD_LPA_FALLS
        if (lng) {
            unsigned bits = info.format == OutFormat::S16 ? 16u : info.format == OutFormat::S24 ? 24u : 32u;
            uint32_t kind = stuck_why == StuckNoStep    ? TraceNoStep
                            : stuck_why == StuckXrun    ? TraceXrunDeep
                            : stuck_why == StuckPrepare ? TraceWritePrepare
                                                        : TracePollError;
            int64_t step = Engine::clock_ns(CLOCK_BOOTTIME) - lp_step_boot;
            fprintf(stderr,
                    "funeos: output stuck at %s: %u Hz%s %u bit, %lld ms since the open, %lld ms since the last step, "
                    "%u steps since the wake, count %u, trip %u, written %llu, queued %d, xruns %u, broken %d\n",
                    kStuckWhy[stuck_why], fmt.rate, to, bits, (long long)((now - dl_open) / 1000000),
                    (long long)(step / 1000000), lp_steps - (lp_woke ? lp_wake_steps : 0), tr_n[kind], tr_trip,
                    (unsigned long long)written, pos ? int(delay) : -1, sink_->xruns(), sink_->broken() ? 1 : 0);
            stuck_lines_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
#endif
        fprintf(stderr,
                "funeos: output stuck at %s: %u Hz%s%s %u bit, %lld ms since the open, %lld ms since the last move, "
                "first move %lld ms, written %llu, owed %u, queued %d, xruns %u, broken %d\n",
                kStuckWhy[stuck_why], fmt.rate, to, dop ? " dop" : "",
                info.format == OutFormat::S16 ? 16u : info.format == OutFormat::S24 ? 24u : 32u,
                (long long)((now - dl_open) / 1000000), (long long)((now - (dl_moved ? dl_move : dl_set)) / 1000000),
                (long long)(dl_first < 0 ? -1 : dl_first / 1000000), (unsigned long long)written, owed,
                pos ? int(delay) : -1, sink_->xruns(), sink_->broken() ? 1 : 0);
        stuck_lines_.fetch_add(1, std::memory_order_relaxed);
    };
    auto stuck_mark = [&](uint32_t why) {
        if (stuck)
            return;
        stuck = true;
        stuck_why = why;
    };
    auto dl_check = [&]() {
        if (!dl_own || !open || lng || stuck)
            return;
        int64_t now = dl_now();
        int64_t lim = int64_t(dl_moved ? stuck_move_ms_.load(std::memory_order_relaxed)
                                       : stuck_start_ms_.load(std::memory_order_relaxed)) *
                      1000000;
        if (now - (dl_moved ? dl_move : dl_set) <= lim)
            return;
        stuck_mark(dl_moved ? StuckMove : StuckStart);
    };
    auto dl_seen = [&](uint64_t hw) {
        if (dl_base) {
            dl_base = false;
            dl_hw = hw;
            return;
        }
        if (hw > dl_hw) {
            int64_t now = dl_now();
            dl_moved = true;
            dl_move = now;
            dl_pend = false;
            if (dl_first < 0)
                dl_first = now - dl_open;
        }
        dl_hw = hw;
    };
    auto dl_hold = [&](int64_t t0) {
        if (!dl_own || dl_pend)
            return;
        int64_t w = dl_now() - t0;
        dl_set += w;
        dl_move += w;
    };
    auto update_position = [&]() {
        uint32_t delay = 0;
        timespec ts{};
        if (!sink_->position(delay, ts))
            return;
        uint64_t q = uint64_t(delay) + owed;
        uint64_t hw = written > q ? written - q : 0;
        if (lng)
            lp_track(hw);
        uint64_t at = lng ? lp_est() : hw;
        advance_to(at);
        uint64_t skip = unheard();
        uint64_t heard = lng ? at : hw > skip ? hw - skip : 0;
        if (first_due && first_based && heard > first_base) {
            first_due = false;
            first_word_.store(next_seq(), std::memory_order_release);
        } else if (first_due && !first_based) {
            first_based = true;
            first_base = heard;
        }
        rs_seen(hw);
        if (dl_own && !lng) {
            dl_seen(hw > dl_skip ? hw - dl_skip : 0);
            dl_check();
        }
        if (ts.tv_sec || ts.tv_nsec) {
            int64_t wn = Engine::clock_ns(fd::board::kLpaLong ? CLOCK_BOOTTIME : CLOCK_MONOTONIC);
            timespec wall{time_t(wn / 1000000000), long(wn % 1000000000)};
            if (!anchored && written >= uint64_t(lng ? lp_shallow : info.buffer) * 4 && hw > 0) {
                anchored = true;
                a_pos = l_hw = hw;
                a_sec = ts_sec(wall);
                fit_ts = Fit{};
                fit_wall = Fit{};
                lag_sum = 0;
                step_min = step_max = 0;
            }
            if (anchored && hw != l_hw) {
                uint32_t step = uint32_t(hw - l_hw);
                step_min = step_min ? std::min(step_min, step) : step;
                step_max = std::max(step_max, step);
                l_hw = hw;
                double y = double(hw - a_pos);
                l_sec = ts_sec(wall) - a_sec;
                fit_wall.add(l_sec, y);
                fit_ts.add(ts_sec(ts) - a_sec, y);
                lag_sum += ts_sec(wall) - ts_sec(ts);
            }
        }
        xruns_ = sink_->xruns();
    };

    auto lp_replay = [&]() {
        update_position();
#ifdef FD_LPA_FALLS
        return !want_long() && written - lp_est() <= hist_count;
#else
        return !want_long() && written - lp_from() <= hist_count;
#endif
    };

#ifndef FD_LPA_FALLS
    auto lp_overslept = [&](int64_t until) -> int64_t {
        int64_t over = fd::board::kLpaIdleWake ? mono_ns() - until - kLpaWakeJumpNs : 0;
        if (over <= 0)
            return 0;
        lp_slept += over;
        return over;
    };

#endif
#ifdef FD_LPA_FALLS
    auto lp_wait = [&](bool on_fd, bool on_change) {
#else
    auto lp_wait = [&](bool on_fd, bool on_change, bool full = false) {
#endif
        sink_open_ = open;
        if constexpr (fd::board::kLpaLong)
            lpa_on_.store(open && lng, std::memory_order_relaxed);
        lp_publish();
        bool deep = want_long();
#ifndef FD_LPA_FALLS
        if (deep != lp_gap_long) {
            lp_gap_long = deep;
            lp_step_gap = 0;
        }
#endif
        bool use_fd = on_fd && lp_target() >= info.buffer;
        int64_t ns = lp_period_ns();
        if (lp_ramp)
            ns = int64_t(kVolTickMs) * 1000000;
#ifdef FD_LPA_FALLS
        else if (on_fd && !use_fd && lp_steps)
            ns = lpa_refill_wait_ns(Engine::clock_ns(CLOCK_BOOTTIME), lp_step_boot, ns);
#else
        else if (on_fd && !use_fd && lp_steps) {
            ns = lpa_refill_wait_ns(Engine::clock_ns(CLOCK_BOOTTIME), lp_step_boot, std::max(ns, lp_step_gap));
            uint64_t est = lp_est();
            if (nb && bounds[0].pos > est) {
                int64_t to = int64_t((bounds[0].pos - est) * 1000000000 / std::max(1u, orate));
                ns = std::min(ns, std::max(kLpaPollNs, to));
            } else if (nb) {
                ns = kLpaPollNs;
            }
        }
#endif
        int64_t until = backstop(ns);
#ifdef FD_LPA_FALLS
        auto ready = [&]() { return cmd_ready() || (on_change && want_long() != deep); };
        if (out_w_.wait(WakeCmd, until, ready, use_fd ? sink_->poll_fd() : -1, POLLOUT) == WaitEnd::FdError) {
            poll_trace(0);
            if (sink_->broken())
                lp_err = true;
            else
                out_w_.wait(WakeCmd, until, ready);
        }
#else
        auto ready = [&]() {
            bool jack = jack_out_.load(std::memory_order_acquire) ||
                        (!fd::board::kJackDetectMs && jack_grace_.load(std::memory_order_acquire));
            return cmd_ready() || (on_change && want_long() != deep) || (jack && open && sink_->dac());
        };
        lpa_idle_set(full && use_fd && deep && !lp_ramp && !lp_end && !jack_grace_.load(std::memory_order_acquire) &&
                     !ready());
        bool err = out_w_.wait(WakeCmd, until, ready, use_fd ? sink_->poll_fd() : -1, POLLOUT) == WaitEnd::FdError;
        if (err || ready())
            lpa_idle_set(false);
        if (err) {
            poll_trace(0);
            lp_err = true;
        }
        int64_t over = lp_overslept(until);
#endif
        update_position();
#ifndef FD_LPA_FALLS
        if (over && open && lng && debug_.load(std::memory_order_relaxed)) {
            EngineEvent we;
            we.type = EngineEvent::LpaWake;
            we.token = uint32_t(over / 1000000);
            we.track = uint32_t(written - lp_last_hw);
            we.fresh = true;
            post(we);
        }
#endif
        lp_publish();
    };

    auto keep_history = [&](const uint8_t* p, uint32_t frames) {
        uint32_t fbytes = info.channels * out_bytes(info.format);
        if (frames >= kHistFrames) {
            p += size_t(frames - kHistFrames) * fbytes;
            frames = kHistFrames;
        }
        uint32_t first = std::min(frames, kHistFrames - hist_head);
        memcpy(hist_ + size_t(hist_head) * fbytes, p, size_t(first) * fbytes);
        memcpy(hist_, p + size_t(first) * fbytes, size_t(frames - first) * fbytes);
        hist_head = (hist_head + frames) % kHistFrames;
        hist_count = std::min(kHistFrames, hist_count + frames);
    };

    auto out_work = [&](const uint8_t* o, uint32_t samples, int32_t* w) {
        if (info.format == OutFormat::S16) {
            const int16_t* s = reinterpret_cast<const int16_t*>(o);
            for (uint32_t i = 0; i < samples; i++)
                w[i] = int32_t(s[i]) * 4096;
        } else {
            const int32_t* s = reinterpret_cast<const int32_t*>(o);
            bool s24 = info.format == OutFormat::S24;
            for (uint32_t i = 0; i < samples; i++)
                w[i] = s24 ? s[i] * 16 : s[i] >> 4;
        }
    };

    auto keep_input = [&](const int32_t* w, uint32_t frames) {
        uint32_t ch = info.channels;
        uint32_t skip = frames > kHistFrames ? frames - kHistFrames : 0;
        frames -= skip;
        uint32_t at = hist_head;
        for (uint32_t done = 0; done < frames;) {
            uint32_t m = std::min(frames - done, kHistFrames - at);
            size_t from = size_t(skip + done) * ch;
            if (w)
                memcpy(hist_in_ + size_t(at) * ch, w + from, size_t(m) * ch * sizeof(int32_t));
            else
                out_work(outbuf_ + from * out_bytes(info.format), m * ch, hist_in_ + size_t(at) * ch);
            done += m;
            at = (at + m) % kHistFrames;
        }
    };

    auto arm_fade = [&]() {
        fade_at = sink_->dac() ? written + (lng ? lp_shallow : std::max(1u, info.buffer)) : 0;
        fade_sent = sent;
        started_ns = 0;
    };

    auto fade_publish = [&]() {
        if (!mixer_)
            return;
        uint32_t w[4] = {orate, uint32_t(sent - fade_sent), start_frames,
                         started_ns ? uint32_t((mono_ns() - started_ns) / 1000000) : UINT32_MAX};
        fade_words_.store(w);
    };

    auto fade_in = [&]() {
        if (fade_at && written >= fade_at) {
            fade_at = 0;
            if (!cur_stat.fade_in_at)
                cur_stat.fade_in_at = written;
            fade_publish();
            bool ph = ph_on;
            int64_t c0 = 0, w0 = 0;
            if (ph)
                StartCost::now(c0, w0);
            mix_sync(MixFade, FadeIn);
            if (ph)
                cost.add(StartCost::PhFadein, c0, w0);
        }
    };

    auto fade_out = [&]() {
        fade_at = 0;
        return !sink_->dac() || mix_sync(MixFade, FadeOut);
    };

    auto note_start = [&]() {
        if (!started_ns && sent - fade_sent >= start_frames)
            started_ns = mono_ns();
    };

    auto pay_prep = [&]() {
        late_prep = false;
        prep_flush++;
        bool cost_prep = cost_on && cost.wall[StartCost::Prepare] < 0;
        if (ph_on)
            cost.add(StartCost::PhFill, prep_end_cpu, prep_end_wall);
        int64_t c0 = 0, w0 = 0, p0 = pace_t0 ? mono_ns() : 0;
        if (cost_prep || ph_on)
            StartCost::now(c0, w0);
        bool ok = sink_->prepare();
        if (p0)
            pace_t0 += mono_ns() - p0;
        if (cost_prep)
            cost.set(StartCost::Prepare, c0, w0);
        if (ph_on) {
            cost.add(StartCost::PhPrep, c0, w0);
            prep_end_cpu = c0;
            prep_end_wall = w0;
        }
        if (ok)
            rs_mark();
        return ok;
    };

    auto send = [&](uint8_t* p, uint32_t frames) -> uint32_t {
        if (stuck)
            return 0;
        start_two = false;
        if (!pcm_run && !rs_wait)
            rs_begin(false);
        if (dop)
            dop_mark(p, frames, info.format, info.channels, sent);
        if (tapping)
            tap.add(p, size_t(frames) * info.channels * out_bytes(info.format));
        if (!lng || !open) {
            int r = open && late_prep && !pay_prep() ? kWritePrepareFailed : sink_->write(p, frames);
            uint32_t took = frames;
            if (open && live && sink_->dac())
                dl_skip += frames - (r > 0 ? std::min(uint32_t(r), frames) : 0);
            if (open && !live && sink_->dac()) {
                took = r > 0 ? std::min(uint32_t(r), frames) : 0;
                if (took < frames && !sink_->stalled())
                    stuck_mark(r == kWritePrepareFailed ? StuckPrepare : r < 0 ? StuckError : StuckShort);
            }
            if (dl_own && dl_fill < start_frames && dl_fill + took >= start_frames)
                dl_pend = true;
            dl_fill += took;
            sent += frames;
            note_start();
            return took;
        }
        size_t fb = size_t(info.channels) * out_bytes(info.format);
#ifdef FD_LPA_FALLS
        int64_t t0 = Engine::clock_ns(CLOCK_MONOTONIC);
#else
        int64_t t0 = Engine::clock_ns(CLOCK_MONOTONIC) - lp_slept;
#endif
        uint32_t done = 0;
        while (done < frames) {
            uint32_t room = lp_space(info.buffer);
            if (!room) {
#ifdef FD_LPA_FALLS
                int64_t waited = Engine::clock_ns(CLOCK_MONOTONIC) - t0;
#else
                int64_t waited = Engine::clock_ns(CLOCK_MONOTONIC) - lp_slept - t0;
#endif
                if (quit_.load())
                    break;
                if (waited > lp_nostep_ns) {
                    uint32_t delay = 0;
                    timespec ts{};
                    EngineEvent te;
                    te.ms = uint32_t(waited / 1000000);
                    te.frame = sink_->position(delay, ts) ? delay : 0;
                    te.speed = uint16_t(sink_->stream_state());
                    trace(TraceNoRoom, te, fmt);
                    break;
                }
#ifdef FD_LPA_FALLS
                if (out_w_.wait(0, backstop(lp_period_ns()), [&]() { return quit_.load(); }, sink_->poll_fd(),
                                POLLOUT) == WaitEnd::FdError) {
                    poll_trace(1);
                    break;
                }
#else
                lpa_idle_set(false);
                int64_t until = backstop(lp_period_ns());
                bool err = out_w_.wait(0, until, [&]() { return quit_.load(); }, sink_->poll_fd(), POLLOUT) ==
                           WaitEnd::FdError;
                lp_overslept(until);
                if (err) {
                    poll_trace(1);
                    lp_err = true;
                    break;
                }
#endif
                continue;
            }
            uint32_t xr = sink_->xruns();
            int r = sink_->write(p, std::min(room, frames - done));
            if (sink_->xruns() != xr) {
                tr_xq = lp_step_q;
                tr_xhw = lp_last_hw;
            }
            if (r == kWritePrepareFailed) {
                EngineEvent te;
                te.ms = uint32_t(sink_->last_errno());
                te.speed = uint16_t(sink_->stream_state());
                trace(TraceWritePrepare, te, fmt);
#ifndef FD_LPA_FALLS
                stuck_mark(StuckPrepare);
#endif
            }
            if (r <= 0)
                break;
            p += size_t(r) * fb;
            done += uint32_t(r);
        }
        sent += done;
        note_start();
        return done;
    };

    auto idle_word = [&]() {
        return int32_t((uint32_t(kDsdIdle) << 8 | kDsdIdle) << (info.format == OutFormat::S24 ? 0 : 8));
    };

    auto dop_idle = [&](uint32_t frames) {
        while (frames) {
            uint32_t m = std::min(frames, block);
            std::fill(work_, work_ + size_t(m) * info.channels, idle_word());
            if (send(reinterpret_cast<uint8_t*>(work_), m) < m)
                return;
            frames -= m;
        }
    };

    auto warm_line = [&](bool joined) {
        warm_log = false;
        uint32_t delay = 0, rate = std::max(1u, fmt.rate);
        timespec ts{};
        if (!sink_->position(delay, ts))
            delay = 0;
        fprintf(stderr,
                "funeos: output: dop keep, %u ms queued, first record %lld ms after, %u ms queued at its write, %s\n",
                uint32_t(warm_at * 1000 / rate), (long long)(warm_r / 1000000), uint32_t(uint64_t(delay) * 1000 / rate),
                joined ? "joined" : "closed");
    };

    auto write_block = [&](uint32_t frames, bool bypass) -> uint32_t {
        if (!frames || stuck)
            return 0;
        bool counted = !quiet || quiet_left;
        bool cost_dsp = cost_on && cost.wall[StartCost::Dsp] < 0;
        if (cost_dsp)
            StartCost::now(cost_cpu0, cost_wall0);
        uint32_t ch = info.channels;
        uint32_t samples = frames * ch;
        int32_t* w = work_;
        if (!dop)
            keep_input(bypass ? nullptr : w, frames);
        uint32_t mixed = 0;
        if constexpr (fd::board::kHybrid) {
            mixed = (mx_.joined || mx_.have || mx_.lim != kUnityGain || mx_.l_ramp_in) && !bypass && !dop ? frames : 0;
            if (mixed && quiet && quiet_left) {
                for (uint32_t i = 0; i < frames; i++) {
                    int64_t g = quiet_left > i ? int64_t(quiet_left - i) * 32768 / mx_.quiet_len : 0;
                    for (uint32_t c = 0; c < ch; c++)
                        w[size_t(i) * ch + c] = int32_t(int64_t(w[size_t(i) * ch + c]) * g >> 15);
                }
                quiet_left -= std::min(quiet_left, frames);
            }
            if (mixed)
                mix_block(w, frames, ch);
        }
        if (!bypass) {
            tb_block(w, frames);
            if (row) {
                int32_t pre = row->preamp_q;
                bool ramp = pre_cur >= 0 && pre_cur < pre;
                if (ramp)
                    gain_ramp(pre_cur, pre, w, frames, ch);
                pre_cur = pre;
                eq_run(*row, eqst, w, frames, ch, ramp ? kUnityGain : pre);
            } else if (pre_cur >= 0 && !dop) {
                if (pre_cur < kUnityGain)
                    gain_ramp(pre_cur, kUnityGain, w, frames, ch);
                pre_cur = -1;
            }
            wd_block(w, frames);
            xf_block(w, frames);
            if (tapping) {
                for (uint32_t i = 0; i < samples; i++) {
                    int32_t v = w[i];
                    cur_stat.peak = std::max(cur_stat.peak, v < 0 ? uint32_t(-int64_t(v)) : uint32_t(v));
                    cur_stat.clips += v < -(1 << 27) || v > (1 << 27) - 1;
                    cur_stat.sat += v == kSigMax || v == -kSigMax;
                }
                cur_stat.dsp_frames += frames;
            }
            if (info.format == OutFormat::S16) {
                int16_t* o = reinterpret_cast<int16_t*>(outbuf_);
                for (uint32_t i = 0; i < samples; i++)
                    o[i] = int16_t(sat((int64_t(w[i]) + (tpdf.next() >> 4) + (1 << 11)) >> 12, -32768, 32767));
            } else if (info.format == OutFormat::S24) {
                int32_t* o = reinterpret_cast<int32_t*>(outbuf_);
                for (uint32_t i = 0; i < samples; i++)
                    o[i] = std::clamp((w[i] >> 4) + ((w[i] >> 3) & 1), -(1 << 23), (1 << 23) - 1);
            } else {
                int32_t* o = reinterpret_cast<int32_t*>(outbuf_);
                for (uint32_t i = 0; i < samples; i++)
                    o[i] = int32_t(uint32_t(sat(w[i], -(1 << 27), (1 << 27) - 1)) << 4);
            }
        }
        if (quiet && quiet_left && !mixed) {
            for (uint32_t i = 0; i < frames; i++) {
                int64_t g = quiet_left > i ? int64_t(quiet_left - i) * 32768 / quiet_len : 0;
                size_t k = size_t(i) * ch;
                if (info.format == OutFormat::S16) {
                    int16_t* o = reinterpret_cast<int16_t*>(outbuf_) + k;
                    for (uint32_t c = 0; c < ch; c++)
                        o[c] = int16_t(o[c] * g >> 15);
                } else {
                    int32_t* o = reinterpret_cast<int32_t*>(outbuf_) + k;
                    for (uint32_t c = 0; c < ch; c++)
                        o[c] = int32_t(int64_t(o[c]) * g >> 15);
                }
            }
            quiet_left -= std::min(quiet_left, frames);
        }
        if (silent_ && dop)
            std::fill(reinterpret_cast<int32_t*>(outbuf_), reinterpret_cast<int32_t*>(outbuf_) + samples, idle_word());
        else if (silent_)
            memset(outbuf_, 0, size_t(samples) * out_bytes(info.format));
        if (!fade_at && !lng)
            apply_volume();
        if (cost_dsp)
            cost.set(StartCost::Dsp, cost_cpu0, cost_wall0);
        if (warm_log)
            warm_line(true);
        uint32_t took = send(outbuf_, frames);
        if (lng)
            frames = took;
        else if (took < frames)
            owed += frames - took;
        if (uint32_t xr = sink_->xruns(); xr != rs_xr) {
            rs_xr = xr;
            rs_begin(false);
            pace_on = false;
        }
        if (reopen_from) {
            timed(EngineEvent::Reopened, reopen_from, mono_ns());
            reopen_from = 0;
        }
        keep_history(outbuf_, frames);
        if constexpr (fd::board::kHybrid)
            if (mixed)
                mx_.clean_at = written + mixed + kHistFrames;
        written += frames;
        if (counted)
            stat_frames += frames;
        fade_in();
        update_position();
        return frames;
    };

    auto stage_end = [&]() {
        if (!stage_rs_.active())
            return;
        int32_t held = stage_rs_.held();
        uint32_t left = held > 0 ? (uint32_t(held) + ratio - 1) / ratio : 0;
        if (block - fill < left && write_block(fill, blk_bypass))
            fill = 0;
        if (block - fill >= left)
            fill += stage_rs_.flush(work_ + size_t(fill) * info.channels, block - fill);
    };

    auto rewrite = [&](uint32_t n) {
        uint32_t fbytes = info.channels * out_bytes(info.format);
        uint32_t at = (hist_head + kHistFrames - n) % kHistFrames;
        while (n) {
            uint32_t m = std::min(std::min(n, block), kHistFrames - at);
            uint32_t took = send(hist_ + size_t(at) * fbytes, m);
            written += m;
            stat_frames += m;
            n -= m;
            at = (at + m) % kHistFrames;
            if (took < m && !lng) {
                owed += m - took + n;
                written += n;
                stat_frames += n;
                break;
            }
            fade_in();
        }
        update_position();
    };

    auto cut_history = [&](uint32_t n) {
        n = std::min(n, hist_count);
        hist_head = (hist_head + kHistFrames - n) % kHistFrames;
        hist_count -= n;
    };

    auto rerender = [&](uint32_t n) {
        rerendered_.store(n, std::memory_order_relaxed);
        rerenders_.fetch_add(1, std::memory_order_release);
        uint32_t ch = info.channels, keep = fill;
        if (keep && blk_bypass)
            out_work(outbuf_, keep * ch, live_in_);
        else if (keep)
            memcpy(live_in_, work_, size_t(keep) * ch * sizeof(int32_t));
        cut_history(n);
        eq_reset(eqst);
        pre_cur = -1;
        xf_restart();
        tb_restart();
        wd_restart();
        uint32_t at = hist_head;
        bool ramp = false, late = false;
        if constexpr (fd::board::kHybrid) {
            ramp = mx_.l_ramp_in;
            late = mx_.l_late;
            mx_.l_ramp_in = mx_.l_late = false;
        }
        while (n) {
            uint32_t m = std::min(std::min(n, block), kHistFrames - at);
            memcpy(work_, hist_in_ + size_t(at) * ch, size_t(m) * ch * sizeof(int32_t));
            if (!write_block(m, false))
                break;
            n -= m;
            at = (at + m) % kHistFrames;
        }
        if constexpr (fd::board::kHybrid) {
            mx_.l_ramp_in = ramp;
            mx_.l_late = late;
        }
        memcpy(work_, live_in_, size_t(keep) * ch * sizeof(int32_t));
        blk_bypass = false;
    };

    auto fit_fill = [&]() {
        size_t fb = size_t(info.channels) * (blk_bypass ? out_bytes(info.format) : sizeof(int32_t));
        uint8_t* p = blk_bypass ? outbuf_ : reinterpret_cast<uint8_t*>(work_);
        while (fill >= block) {
            if (!write_block(block, blk_bypass))
                break;
            fill -= block;
            memmove(p, p + block * fb, fill * fb);
        }
    };

    uint32_t ctl_seq[2] = {};
    int ctl_arg[2] = {};
    auto ctl_sync = [&](MixOp op, int arg) {
        int k = op == MixDop ? 1 : 0;
        if (ctl_seq[k] && ctl_arg[k] == arg) {
            bool ok = mix_wait(ctl_seq[k]);
            if (ok)
                ctl_seq[k] = 0;
            return ok;
        }
        uint32_t q = 0;
        bool ok = mix_sync(op, arg, &q);
        ctl_seq[k] = ok ? 0 : q;
        ctl_arg[k] = arg;
        return ok;
    };

    auto codec_power = [&]() {
        int64_t until = mono_ns() + int64_t(kPowerWaitMs) * 1000000;
        uint32_t q = mix_post(MixPower, 0);
        bool acked = false;
        while (q && !acked && !quit_ && mono_ns() < until)
            acked = mix_wait(q);
        if (!q)
            fprintf(stderr, "funeos: output: codec power on not queued\n");
        else if (!acked && !quit_)
            fprintf(stderr, "funeos: output: codec power on not acked in %d ms\n", kPowerWaitMs);
        return acked && mix_power_ok_.load(std::memory_order_relaxed);
    };

#ifdef FD_LPA_FALLS
    auto dac_open = [&](const PcmFormat& f, SinkInfo& si, const SinkRequest& req = SinkRequest{},
                        bool geometry = false) {
#else
    auto dac_open = [&](const PcmFormat& f, SinkInfo& si, const SinkRequest& req = SinkRequest{}) {
#endif
        bool ph = ph_pre();
        int64_t pc = 0, pw = 0;
        if (ph) {
            StartCost::now(pc, pw);
            if (!ph_from)
                ph_from = pw;
        }
        refused = mix_refused = node_held = false;
        rs_begin(true);
        pcm_refused = false;
        if (port_cur != port_held && mixer_ && sink_->next_dac()) {
            mix_sync(MixMute, 1);
            mix_sync(MixPort, port_cur);
            port_held = port_cur;
#ifndef FD_LPA_FALLS
            lpa_idle_set(false);
#endif
            sleep_us(long(kPortHoldMs) * 1000);
        }
        bool coax = fd::board::kOutputPortCoax >= 0 && port_cur == fd::board::kOutputPortCoax;
        if (out_power_ && sink_->next_dac() && !coax && !codec_power()) {
            mix_refused = true;
            return false;
        }
        mix_sync(MixMute, 1);
        dop = (f.pad & kDopFlag) != 0;
        if (dop && !sink_->next_dac()) {
            refused = true;
            return false;
        }
        sent = 0;
        dop_warm = warm_due = warm_log = false;
        if (out_dre_)
            mix_sync(MixDre, 1);
        if (out_fs_ && (!ctl_sync(MixFullScale, fs_cur) || !mix_fs_ok_.load(std::memory_order_relaxed))) {
            mix_refused = true;
            return false;
        }
        if (fd::board::kDop && mixer_ && (!ctl_sync(MixDop, dop) || !mix_dop_ok_.load(std::memory_order_relaxed))) {
            mix_refused = true;
            return false;
        }
        if (ph)
            cost.add(StartCost::PhMix, pc, pw);
        ratio = sink_->down_ratio(f);
        PcmFormat o = f;
        o.rate = f.rate / ratio;
        if (!sink_->open(o, si, req)) {
            pcm_refused = true;
            refused = sink_->open_refused();
            node_held = sink_->open_waits();
            return false;
        }
        if (ph)
            cost.add(StartCost::PhOpen, pc, pw);
        start_frames = req.start_one ? si.period : req.start ? req.start : si.buffer / 2;
        rs_xr = sink_->xruns();
        bool on_dac = sink_->dac();
        one_start = start_two = req.start_one && on_dac;
        if (dac_route_.exchange(on_dac) != on_dac)
            dec_w_.wake(WakeCmd);
        if (fd::board::kNosFilter >= 0 && nos_cur != nos_set && mixer_ && !dop && f.rate < kNosMaxRate && sink_->dac() &&
            mix_sync(MixNos, nos_cur))
            nos_set = nos_cur;
        tpdf.s = kEngineSeed;
        if (dop && (!sink_->dac() || si.format == OutFormat::S16)) {
            sink_->close();
            refused = true;
            return false;
        }
        if (on_dac || !fd::board::kPcmNeedsJack)
            mix_sync(MixPort, dop && port_cur == kOutputPort ? fd::board::kOutputPortDop : port_cur);
        store_trim(f);
        if (on_dac) {
            port_on = fd::board::kOutputPortOff >= 0;
            port_up_.store(port_on, std::memory_order_relaxed);
        }
        mix_sync(MixFade, FadeHold);
        if (!silent_ && !line_mute_.load())
            mix_sync(MixMute, 0);
        if (on_dac) {
            vol_set = std::min(vol_set, dac_cap_.load());
            vol_cur = std::min(vol_cur, dac_cap_.load());
        }
        bool fixed = on_dac && vol_set >= 0 && line_level();
        vol_target = fixed ? kMaxVolume : vol_set;
        if (fixed)
            vol_cur = kMaxVolume;
        else if (vol_target >= 0)
            vol_cur = std::min(vol_cur, vol_target);
        if (vol_cur < 0 && vol_target >= 0)
            vol_cur = 0;
        if (vol_cur >= 0)
            want_volume(vol_cur);
        if (ph)
            cost.add(StartCost::PhMix, pc, pw);
        bool cost_prep = cost_on && cost.wall[StartCost::Prepare] < 0;
        int64_t prep_cpu0 = 0, prep_wall0 = 0;
        if (cost_prep)
            StartCost::now(prep_cpu0, prep_wall0);
        bool prepped = sink_->prepare();
        if (cost_prep)
            cost.set(StartCost::Prepare, prep_cpu0, prep_wall0);
        if (ph) {
            cost.add(StartCost::PhOprep, pc, pw);
            prep_end_cpu = pc;
            prep_end_wall = pw;
        }
        if (!prepped && req.exact) {
            EngineEvent te;
            te.ms = uint32_t(sink_->last_errno());
            te.speed = uint16_t(sink_->stream_state());
            trace(TraceOpenPrepare, te, f);
        }
#ifdef FD_LPA_FALLS
        if (!prepped && !geometry) {
#else
        if (!prepped) {
#endif
            mix_sync(MixMute, 1);
            sink_->close();
            return false;
        }
        stuck = false;
        stuck_why = StuckNone;
        owed = 0;
        late_prep = false;
        dl_own = on_dac && sink_->own_dac();
        dl_open = dl_now();
        dl_first = -1;
        dl_arm();
        rs_mark();
        if (on_dac && *szc_param_ && rate_drop_.load(std::memory_order_relaxed))
            mix_sync(MixSzc, 0);
        if constexpr (fd::board::kHybrid)
            mx_.lim = kUnityGain;
        return true;
    };

#ifdef FD_LPA_FALLS
    auto lp_open = [&](const PcmFormat& f, SinkInfo& si, bool& lw) {
        SinkRequest plain{req_period_, req_count_};
        plain.start_one = out_pace_.load(std::memory_order_relaxed) && !(f.pad & kDopFlag);
        SinkRequest deep = lpa_geometry(f.rate);
        if (lw)
            tr_next();
        bool ok = lw && dac_open(f, si, deep, true);
        if (!ok && lw && node_held)
            return false;
        if (!ok && lw) {
            EngineEvent te;
            te.gen = deep.period;
            te.track = deep.count;
            te.delay = mix_refused ? 0 : pcm_refused ? 1 : 2;
            te.ms = mix_refused ? 0 : uint32_t(sink_->last_errno());
            trace(TraceRefused, te, f);
            fail_epoch = short_epoch = long_epoch_.load();
            lp_cool = false;
            EngineEvent fe;
            fe.type = EngineEvent::LpaFallback;
            fe.token = LpaRefused;
            fe.fmt = f;
            post(fe);
            lw = false;
        }
        if (!ok)
            ok = dac_open(f, si, plain);
#else
    auto lp_open = [&](const PcmFormat& f, SinkInfo& si, bool lw) {
        SinkRequest plain{req_period_, req_count_};
        plain.start_one = out_pace_.load(std::memory_order_relaxed) && !(f.pad & kDopFlag);
        SinkRequest deep = lpa_geometry(f.rate);
        if (lw)
            tr_next();
        bool ok = dac_open(f, si, lw ? deep : plain);
        if (!ok && lw && node_held)
            return false;
        if (!ok && lw) {
            EngineEvent te;
            te.gen = deep.period;
            te.track = deep.count;
            te.delay = mix_refused ? 0 : pcm_refused ? 1 : 2;
            te.ms = mix_refused ? 0 : uint32_t(sink_->last_errno());
            trace(TraceRefused, te, f);
            refused = false;
        }
#endif
        if (ok && lw) {
            uint32_t fam = f.rate % 11025 ? 1 : 2;
            tr_opens++;
            tr_cold = tr_opens == 1 || fam != tr_fam;
            tr_fam = fam;
        }
        if (ok)
            lp_shallow = lw ? lpa_shallow(f.rate, si.period, si.buffer, plain) : si.buffer;
        return ok;
    };

    auto dac_shut = [&]() {
        if (cost_due)
            put_cost();
        if (ph_due)
            put_phases();
        bool ph = ph_pre();
        int64_t sc = 0, sw = 0;
        if (ph)
            StartCost::now(sc, sw);
        mix_sync(MixMute, 1);
        close_stat();
        sink_->close();
        if constexpr (fd::board::kHybrid) {
            mx_.joined = false;
            mx_.have = 0;
        }
        rs_stop();
        pace_on = false;
        dop_warm = warm_due = warm_log = false;
        stuck = dl_own = false;
        owed = dl_skip = 0;
        open = false;
        lng = false;
        if constexpr (fd::board::kLpaLong)
            lpa_on_.store(false, std::memory_order_relaxed);
        lp_publish();
        if (ph)
            cost.add(StartCost::PhShut, sc, sw);
    };

    auto dac_close = [&](bool drain) {
        if (drain) {
            bool ph = ph_pre();
            int64_t dc = 0, dw = 0;
            if (ph)
                StartCost::now(dc, dw);
            if (fade_at && written) {
                fade_at = 0;
                fade_publish();
                mix_sync(MixFade, FadeIn);
            }
            if (dop)
                dop_idle(block);
            if (stuck)
                return false;
#ifndef FD_LPA_FALLS
            lpa_idle_set(false);
#endif
            int64_t t0 = debug_.load(std::memory_order_relaxed) ? mono_ns() : 0;
            sink_->drain();
            drain_end = t0 ? mono_ns() : 0;
            if (t0)
                timed(EngineEvent::Drained, t0, drain_end);
            update_position();
            mix_sync(MixFade, FadeHold);
            if (ph && ph_pre())
                cost.add(StartCost::PhDrain, dc, dw);
            if (sink_->stalled())
                return false;
        } else {
            fade_out();
        }
        dac_shut();
        return true;
    };

    auto begin_stat = [&]() {
        anchored = false;
        stat_frames = 0;
        xr_base = sink_->xruns();
        wait_base[0] = out_w_.stats();
        wait_base[1] = dec_w_.stats();
        wait_base[2] = mix_w_.stats();
        wait_base[3] = live_w_.stats();
        empty_ns = 0;
        cur_stat = StreamStat{};
        cur_stat.fmt = fmt;
        cur_stat.sink = info;
        tapping = tap_.load(std::memory_order_relaxed);
        tap.reset();
    };

    auto drain_close = [&](bool drop = false) {
        if (!open)
            return true;
        stage_end();
        if (fill && write_block(fill, blk_bypass))
            fill = 0;
        if (stuck || sink_->stalled())
            return false;
        int wait = drop ? drop_wait_ms_.load(std::memory_order_relaxed) : 0;
        drop = drop && wait >= 0;
        bool asked = drop;
        bool dbg = drop && debug_.load(std::memory_order_relaxed);
        int64_t t0 = drop ? mono_ns() : 0, faded = 0;
        bool ph = drop && ph_pre();
        int64_t dc = 0, dw = 0;
        if (ph)
            StartCost::now(dc, dw);
        if (drop) {
            fade_out();
            faded = mono_ns();
            drop = mix_sync(MixMute, 1);
        }
        if (drop) {
            int64_t acked = mono_ns();
#ifndef FD_LPA_FALLS
            lpa_idle_set(false);
#endif
            sleep_us(long(wait) * 1000);
            int64_t ramped = mono_ns();
            if (ph)
                cost.add(StartCost::PhDrain, dc, dw);
            dac_shut();
            drain_end = dbg ? mono_ns() : 0;
            if (dbg)
                fprintf(stderr,
                        "funeos: output: rate drop, fade ack %lld us, mute ack %lld us, ramp wait %lld us (%d ms), stop "
                        "%lld us\n",
                        (long long)((faded - t0) / 1000), (long long)((acked - t0) / 1000),
                        (long long)((ramped - t0) / 1000), wait, (long long)((drain_end - t0) / 1000));
        } else {
            if (asked)
                fprintf(stderr, "funeos: output: rate drop, mute ack refused at %lld us, drain\n",
                        (long long)((mono_ns() - t0) / 1000));
            if (ph)
                cost.add(StartCost::PhDrain, dc, dw);
            if (!dac_close(true))
                return false;
        }
        nb = 0;
        last_gen = 0;
        row = nullptr;
        live = false;
        return true;
    };

    auto live_open = [&](const PcmFormat& f, SinkInfo& si, uint32_t gen, uint64_t at) {
        uint32_t tok = gen == tok_gen ? tok_val : 0;
        bool fresh = !tok || tok != live_tok || f.rate != live_rate;
        LiveParams lp = fresh ? (gen == tok_gen ? tok_lp : LiveParams{}) : live_lp;
        bool paced = (f.pad & kLivePaced) != 0;
        if (!dac_open(f, si, paced ? SinkRequest{} : SinkRequest{lp.period, lp.periods}))
            return false;
        live_paced = paced;
        LiveParams pick = live_at(lp, f.rate, si.period);
        if (fresh) {
            live_tok = tok;
            live_rate = f.rate;
            live_lp = pick;
            servo_.start(f.rate, live_lp);
            live_t = servo_.prebuffer();
            live_cap = servo_.cap();
            cap_logged = false;
            live_start = true;
            settle_to = 0;
        } else {
            if (pick.prebuffer_ms != live_lp.prebuffer_ms) {
                live_lp = pick;
                servo_.retarget(f.rate, live_lp);
                live_t = servo_.prebuffer();
                live_cap = servo_.cap();
            }
            if (!live_start)
                settle_to = 0;
        }
        live_target_ = live_t;
        live_cap_frames_ = live_cap;
        live_gen = gen;
        ramp_in = false;
        live_rs_.setup_servo(f.rate);
        live_wait = true;
        gap.rate = 0;
        prime_to = at + si.buffer;
        live_planned = live_plan(f.rate, live_lp, si.buffer);
        dly.start(f.rate);
        dly_post = false;
        live_publish(live_planned, true);
        return true;
    };

    auto took = [&](const RecHeader* h, uint32_t n) {
        if (h->kind != REC_DATA)
            return;
        if (h->fmt.pad & kLiveFlag)
            live_took_.store(live_took_.load(std::memory_order_relaxed) + n, std::memory_order_release);
        else
            ring_took_.store(ring_took_.load(std::memory_order_relaxed) + n * frame_bytes(h->fmt),
                             std::memory_order_release);
    };

    auto live_pipe_now = [&]() {
        int fd = live_fd_.load(), n = 0;
        if (fd < 0)
            return live_pipe_.load();
        live_use_.store(fd);
        if (void (*fn)() = borrow_fn_.load(std::memory_order_relaxed))
            fn();
        bool got = live_fd_.load() == fd && ioctl(fd, FIONREAD, &n) == 0 && n >= 0;
        live_use_.store(-1);
        uint32_t fb = std::max(1u, live_in_fb_.load());
        return got ? uint32_t(n) / fb : live_pipe_.load();
    };

    auto live_skip = [&](uint32_t keep) {
        uint32_t cut = 0, short_by = 0, delay = 0, pipe = live_pipe_now();
        timespec ts{};
        if (keep && sink_->position(delay, ts) && delay < info.buffer)
            short_by = info.buffer - delay;
        if (keep) {
            keep += block + short_by;
            keep = keep > pipe + block + kRsServoTaps ? keep - pipe : block + kRsServoTaps;
        }
        while (const RecHeader* h = live_ring_.peek()) {
            if (h->kind != REC_DATA || h->gen != live_gen)
                break;
            uint32_t have = live_frames();
            if (have <= keep)
                break;
            uint32_t left = h->frames - consumed, over = have - keep;
            if (over < left) {
                consumed += over;
                took(h, over);
                cut += over;
                break;
            }
            cut += left;
            took(h, left);
            live_ring_.release();
            consumed = 0;
        }
        live_rs_.reset();
        uint32_t fill_now = live_frames();
        live_fill_ = fill_now;
        fill_now = fill_now + pipe > short_by + block ? fill_now + pipe - short_by - block : 0;
        servo_.restart(fill_now);
        return cut;
    };

    auto ramp = [&](bool up) {
        uint32_t ch = info.channels, len = std::min(block, std::max(1u, fmt.rate * kLiveRampMs / 1000));
        int32_t* w = work_ + size_t(up ? 0 : block - len) * ch;
        for (uint32_t i = 0; i < len; i++) {
            int64_t g = up ? i : len - 1 - i;
            for (uint32_t c = 0; c < ch; c++)
                w[size_t(i) * ch + c] = int32_t(int64_t(w[size_t(i) * ch + c]) * g / len);
        }
    };

    auto open_stream = [&](const RecHeader* r) {
        SinkInfo si;
        bool lv = (r->fmt.pad & kLiveFlag) != 0;
#ifdef FD_LPA_FALLS
        bool lw = !lv && lp_allowed(r->fmt);
#else
        bool lw = !lv && can_long(r->fmt);
#endif
        bool ok = lv ? live_open(r->fmt, si, r->gen, 0) : lp_open(r->fmt, si, lw);
        if (!ok) {
            if (rs_wait)
                fprintf(stderr, "funeos: output: open failed, pcm restart %u settled\n", rs_req);
            rs_stop();
            reopen_from = 0;
            bool keep = !lv && !refused;
            bool held = keep && sink_->own_dac() && node_held;
            bool park = keep && sink_->own_dac() && !held;
            bool first = !t_wait;
            bool note = true;
            if (park) {
                end_keep();
            } else if (keep && mix_refused) {
                int64_t now = mono_ns();
                if (!t_mix)
                    t_kept = 0;
                else if (t_from)
                    t_kept += now - t_from;
                t_mix = true;
                t_from = now;
                if (t_step && t_kept >= int64_t(refuse_ms_.load(std::memory_order_relaxed)) * 1000000) {
                    keep = false;
                    refused = true;
                }
            } else if (keep) {
                t_mix = false;
                t_kept = t_from = 0;
            }
            if (keep && !park) {
                note = keep_step();
                t_wait = held;
            } else if (!keep && !lv && !perm_fails++) {
                perm_key = r->track;
            }
            if (!keep)
                end_keep();
            EngineEvent ev;
            ev.type = EngineEvent::OpenFailed;
            ev.gen = r->gen;
            ev.track = r->track;
            ev.fmt = r->fmt;
            ev.token = !lv && refused ? 1 : 0;
            ev.delay = perm_fails;
            ev.stream = perm_key;
            if (note)
                post(ev);
            if (!keep && lv)
                live_drop(r->gen, r->gen + 1);
            else if (!keep)
                add_drop(r->gen, r->gen + 1);
            if (park) {
                paused = true;
                loss_post(LostOpen);
            } else if (held && first) {
                loss_post(LostWait, false);
            } else if (lv && !refused && sink_->own_dac()) {
                loss_post(LostOpen, false, r->gen == tok_gen ? tok_val : 0);
            }
            return false;
        }
        prep_open++;
        if (open_parked) {
            open_parked = false;
            reopen_word_.store(next_seq(), std::memory_order_release);
        }
        perm_fails = 0;
        end_keep();
        info = si;
        fmt = r->fmt;
        memcpy(rec_eqb, r->eqb, sizeof rec_eqb);
        if constexpr (fd::board::kHybrid)
            memcpy(mx_.eqb, r->eqb_mix, sizeof mx_.eqb);
        orate = fmt.rate / ratio;
        stage_rs_.setup(fmt.rate, orate);
        if (ratio > 1 && debug_.load(std::memory_order_relaxed))
            fprintf(stderr, "funeos: sink rate %u to %u, fold %s\n", fmt.rate, orate,
                    stage_rs_.halved() ? "half" : stage_rs_.folded() ? "on" : "off");
        sink_period_ns_.store(uint32_t(lp_period_ns()), std::memory_order_relaxed);
        block = std::max(1u, std::min(info.period ? info.period : 1024u, kMaxBlock));
        fill = 0;
        blk_tube = r->tube;
        written = 0;
        ra_t = ra_over = 0;
        nb = 0;
        last_gen = 0;
        hist_head = hist_count = 0;
        lng = lw;
        lp_reset(true);
        arm_fade();
        begin_stat();
        eq_reset(eqst);
        pre_cur = -1;
        open = at_start = true;
        if constexpr (fd::board::kHybrid) {
            mx_.hist = mx_.l_silent = mx_.tied = mx_.pcm_live = false;
            mx_.nspan = 0;
            mx_.orate = orate;
        }
        xf_restart();
        tb_restart();
        wd_restart();
        if (dop)
            dop_idle(block);
        live = lv;
        live_paced = (r->fmt.pad & kLivePaced) != 0;
        if (live) {
            first_due = true;
            first_based = false;
        }
        pace_arm();
        select_row();
        if (live && mixer_ && vol_target > 0) {
            mix_sync(MixVolume, 0);
            vol_cur = 0;
        }
        ramp_step();
        EngineEvent ev;
        ev.type = EngineEvent::Opened;
        ev.at_us = Engine::clock_ns(CLOCK_MONOTONIC) / 1000;
        ev.gen = r->gen;
        ev.track = r->track;
        ev.fmt = fmt;
        ev.sink = info;
        if (!live)
            post(ev);
        return true;
    };

    auto flush_lost = [&]() {
        mix_sync(MixMute, 1);
        dac_shut();
        paused = true;
        loss_post(LostOpen);
    };

    auto forget_stream = [&]() {
        live = false;
        at_start = true;
        first_due = false;
        written = 0;
        owed = 0;
        fill = 0;
        replay = 0;
        nb = 0;
        last_gen = 0;
        have_playing = false;
        anchored = false;
        have_resume = false;
        hist_head = hist_count = 0;
        fade_at = 0;
        stage_rs_.reset();
        eq_reset(eqst);
        pre_cur = -1;
        xf_restart();
        tb_restart();
        wd_restart();
        if constexpr (fd::board::kHybrid) {
            mx_.hist = mx_.l_silent = false;
            mx_.nspan = 0;
        }
    };

    auto dop_keep = [&]() {
        uint32_t q = 0;
        timespec ts{};
        if (!(fd::board::kDop && fd::board::kCodecDsdMuteMs > 0 && open && dop && !lng && !live && !stuck && !paused &&
              sink_->codec_paths() && !sink_->broken() && sink_->position(q, ts)))
            return false;
        rs_psv = false;
        rs_begin(true);
        if (!fade_out())
            fprintf(stderr, "funeos: output: dop keep, fade out not acked\n");
        arm_cost();
        forget_stream();
        warm_t = mono_ns();
        written = warm_at = q;
        rs_hw = written;
        pace_on = false;
        dop_warm = warm_due = true;
        warm_log = false;
        return true;
    };

    auto warm_feed = [&]() {
        if (!open || !dop_warm)
            return false;
        uint32_t delay = 0;
        timespec ts{};
        if (written > warm_at) {
            dop_warm = false;
            return false;
        }
        if (fill) {
            if (write_block(fill, blk_bypass))
                fill = 0;
            return true;
        }
        if (!sink_->position(delay, ts) || delay >= 2 * info.period)
            return false;
        dop_idle(block);
        update_position();
        return true;
    };

#ifdef FD_LPA_FALLS
    auto rebuffer = [&](uint32_t why, bool keep_open = false) {
        fade_out();
        if (lng)
            update_position();
        uint64_t est = lng ? lp_est() : hw_frames();
        advance_to(est, false);
        bool have = have_playing && est >= playing.pos && playing.track != kLiveTrack;
        uint64_t frame = have ? source_at(playing, est) : 0;
        uint32_t w[7] = {uint32_t(frame), uint32_t(frame >> 32), playing.track, playing.fmt.rate, why, playing.gen,
                         sink_->xruns() - lp_xr};
#else
    auto rebuffer = [&](bool keep_open = false) {
        fade_out();
        if (lng)
            update_position();
        uint64_t est = lng ? lp_from() : hw_frames();
        advance_to(est, false);
        bool have = have_playing && est >= playing.pos && playing.track != kLiveTrack;
        uint64_t frame = have ? source_at(playing, est) : 0;
        uint32_t w[5] = {uint32_t(frame), uint32_t(frame >> 32), playing.track, playing.fmt.rate, playing.gen};
#endif
        if (have)
            publish_pos(frame);
        fill = 0;
        bool lost = false;
        if (keep_open) {
            rs_begin(true);
            lost = !flush_sink();
            rs_mark();
        } else {
            dac_shut();
        }
        forget_stream();
        if (lost)
            flush_lost();
        if (keep_open && !lost) {
            arm_fade();
            pace_arm();
        }
        lp_reset();
        lp_publish();
        if (!have)
            return;
        rb_words_.store(w);
        rb_hold = true;
#ifdef FD_LPA_FALLS
        if (why >= LpaNoStep) {
            EngineEvent fe;
            fe.type = EngineEvent::LpaFallback;
            fe.token = why;
            fe.delay = w[6];
            fe.frame = frame;
            fe.track = w[2];
            post(fe);
        }
#endif
        note_event();
    };

#ifdef FD_LPA_FALLS
    auto recover = [&](uint32_t why) {
        uint32_t ep = long_epoch_.load();
        if (fail_epoch == ep)
            short_epoch = ep;
        fail_epoch = ep;
        rebuffer(why);
        lp_cool = short_epoch != ep && (lp_rearm_ep != ep || lp_rearms < kLpaRearms);
        lp_cool_ep = ep;
        lp_cool_us = 0;
    };
#endif

    auto do_pause = [&](bool post_lost = true) {
        if (cost_due)
            put_cost();
        if (ph_due)
            put_phases();
        paused = true;
        reopen_from = 0;
        if (!open)
            return;
        bool lost = post_lost && sink_->stalled();
        uint32_t why = sink_->dac() ? LostStuck : LostPipe, tok = live ? live_tok : 0;
        if (lng && !lp_replay()) {
#ifdef FD_LPA_FALLS
            rebuffer(LpaPause);
#else
            rebuffer();
#endif
            if (lost)
                loss_post(why, true, tok);
            return;
        }
        uint32_t delay = 0;
        timespec ts{};
        if (!lng && (owed || (!live && hist_count == kHistFrames)) && sink_->position(delay, ts) &&
            uint64_t(delay) + owed > hist_count) {
#ifdef FD_LPA_FALLS
            rebuffer(LpaPause);
#else
            rebuffer();
#endif
            if (lost)
                loss_post(why, true, tok);
            return;
        }
        fade_out();
        if (lng) {
            update_position();
#ifdef FD_LPA_FALLS
            delay = uint32_t(written - lp_est());
#else
            delay = uint32_t(written - lp_from());
            tr_cut = UINT64_MAX;
#endif
        } else if (!sink_->position(delay, ts)) {
            delay = 0;
        }
        replay = uint32_t(std::min<uint64_t>(std::min<uint64_t>(uint64_t(delay) + owed, hist_count), written));
        if (live && !live_paced) {
            replay = 0;
            fill = 0;
            hist_head = hist_count = 0;
        }
        replay_dac = sink_->dac();
        mix_sync(MixMute, 1);
        written -= replay;
        owed = 0;
        stat_frames -= std::min<uint64_t>(stat_frames, replay);
        close_stat();
        sink_->close();
        if constexpr (fd::board::kHybrid) {
            mx_.joined = false;
            mx_.have = 0;
        }
        rs_stop();
        open = false;
        lp_publish();
        advance_to(written);
        have_resume = true;
        if (lost)
            loss_post(why, true, tok);
    };

    auto sink_lost = [&](uint32_t why, const RecHeader* at = nullptr) {
        uint32_t tok = at ? ((at->fmt.pad & kLiveFlag) && at->gen == tok_gen ? tok_val : 0) : live ? live_tok : 0;
        do_pause(false);
        loss_post(why, true, tok);
    };
    auto stuck_lost = [&]() {
        stuck_log(dl_now());
        if (live) {
            loss_post(LostStuck, false, live_tok);
            live_drop(live_gen, live_gen + 1);
            fill = 0;
            dac_close(false);
            forget_stream();
            return;
        }
        loss_post(LostStuck);
        do_pause(false);
    };
    auto check_lost = [&]() {
        if (sink_->stalled()) {
            sink_lost(sink_->dac() ? LostStuck : LostPipe);
            return true;
        }
        if (ran_ahead()) {
#ifdef FD_LPA_FALLS
            if (lng) {
                int64_t boot = Engine::clock_ns(CLOCK_BOOTTIME);
                uint32_t rate = std::max(1u, orate);
                EngineEvent te;
                te.gen = ra_shut ? uint32_t((boot - ra_shut) / 1000000) : UINT32_MAX;
                te.delay = run_ahead_ms_.load(std::memory_order_relaxed) +
                           uint32_t(uint64_t(std::max(info.period, lp_shallow)) * 1000 / rate);
                te.ms = uint32_t(ra_over * 1000 / rate);
                te.at_us = tr_wake(Engine::clock_ns(CLOCK_MONOTONIC));
                te.fresh = ra_by_hw;
                trace(TraceAhead, te, fmt);
                recover(LpaAhead);
            } else {
                sink_lost(LostAhead);
            }
#else
            if (lng) {
                int64_t boot = Engine::clock_ns(CLOCK_BOOTTIME);
                uint32_t rate = std::max(1u, orate);
                tr_cut = uint64_t(ra_over);
                uint64_t est = lp_est(), from = lp_from();
                EngineEvent te;
                te.gen = ra_shut ? uint32_t((boot - ra_shut) / 1000000) : UINT32_MAX;
                te.delay = run_ahead_ms_.load(std::memory_order_relaxed) +
                           uint32_t(uint64_t(std::max(info.period, lp_shallow)) * 1000 / rate);
                te.ms = uint32_t(ra_over * 1000 / rate);
                te.frame = (est > from ? est - from : 0) * 1000 / rate;
                te.at_us = tr_wake(Engine::clock_ns(CLOCK_MONOTONIC));
                te.fresh = ra_by_hw;
                trace(TraceAhead, te, fmt);
            }
            sink_lost(LostAhead);
#endif
            return true;
        }
        if (!(jack_gone() && sink_->dac()))
            return false;
        sink_lost(jack_why());
        return true;
    };

    auto jack_wait = [&]() {
        if (!fd::board::kJackDetectMs)
            return false;
        int64_t now = mono_ns();
        if (!jack_wait_until) {
            jack_wait_until = now + int64_t(fd::board::kJackDetectMs) * 1000000;
            mix_sync(MixMute, 1);
            if (!kept) {
                mix_sync(MixPort, port_cur);
                port_on = fd::board::kOutputPortOff >= 0;
                port_up_.store(port_on, std::memory_order_relaxed);
            }
        }
        if (now < jack_wait_until)
            return true;
        jack_wait_until = 0;
        return false;
    };

    auto resume_held = [&](bool count) {
        if (!have_resume || !prep_cut_.load(std::memory_order_relaxed))
            return false;
        uint32_t q = unserved();
        return (count ? held_for(q) : q != 0) || !dec_out_.empty();
    };
    auto do_resume = [&]() {
        if (resume_held(true)) {
            resume_owed = true;
            return;
        }
        paused = false;
        if (!have_resume)
            return;
        if (jack_gone() && sink_->next_dac()) {
            if (jack_wait()) {
                paused = true;
                resume_jack = true;
                return;
            }
            sink_lost(jack_why());
            return;
        }
        have_resume = resume_wait = false;
        uint32_t step = t_step;
        end_keep();
        if (sink_->down_ratio(fmt) != ratio) {
#ifdef FD_LPA_FALLS
            rebuffer(LpaPause);
#else
            rebuffer();
#endif
            return;
        }
        SinkInfo si;
        bool lv = live && !live_paced;
#ifdef FD_LPA_FALLS
        bool lw = !lv && lp_allowed(fmt);
#else
        bool lw = !lv && can_long(fmt);
#endif
        bool ok = lv ? live_open(fmt, si, live_gen, written) : lp_open(fmt, si, lw);
        if (ok)
            prep_resume++;
        if (ok && (si.format != info.format || si.channels != info.channels)) {
            mix_sync(MixMute, 1);
            sink_->close();
            if constexpr (fd::board::kHybrid) {
                mx_.joined = false;
                mx_.have = 0;
            }
            rs_stop();
            forget_stream();
            return;
        }
        if (!ok) {
            if (rs_wait)
                fprintf(stderr, "funeos: output: open failed, pcm restart %u settled\n", rs_req);
            rs_stop();
            bool lf = lv || (live && node_held);
            EngineEvent ev;
            ev.type = EngineEvent::OpenFailed;
            ev.fmt = fmt;
            if (lf)
                ev.track = kLiveTrack;
            post(ev);
            if (!lf && !refused && sink_->own_dac() && node_held) {
                have_resume = paused = resume_wait = true;
                t_step = step;
                keep_step();
                if (!step)
                    loss_post(LostWait, false);
                return;
            }
            if (!lf && !refused && sink_->own_dac()) {
                have_resume = true;
                paused = true;
                loss_post(LostOpen);
                return;
            }
            if (lf && !refused && sink_->own_dac())
                loss_post(LostOpen, false, live_tok);
            if (lf)
                live_drop(live_gen, live_gen + 1);
            forget_stream();
            return;
        }
        info = si;
        sink_period_ns_.store(uint32_t(lp_period_ns()), std::memory_order_relaxed);
        lng = lw;
        if (lng)
            lp_rebase(true);
        block = std::max(1u, std::min(info.period ? info.period : 1024u, kMaxBlock));
        open = true;
        reopen_word_.store(next_seq(), std::memory_order_release);
        open_parked = false;
        first_due = first_due || !live;
        first_based = !lng;
        first_base = written;
        ra_t = ra_over = 0;
        begin_stat();
        select_row();
        uint32_t n = replay;
        replay = 0;
        if (quiet) {
            quiet_left = 0;
        } else {
            arm_fade();
            if (dop)
                dop_idle(block);
            bool mixed = false;
            if constexpr (fd::board::kHybrid)
                mixed = mx_.hist;
            if (!dop && (sink_->dac() != replay_dac || mixed))
                rerender(n);
            else
                rewrite(n);
        }
        fit_fill();
        pace_arm();
        if (live && live_paced) {
            dly.reseed();
            dly_post = true;
        }
    };

    auto handle_drop = [&](const OutputCmd& c) {
        add_drop(c.lo, c.hi);
        live_drop(c.live_lo, c.live_hi);
        if (on_live && lane_gen >= c.live_lo && lane_gen < c.live_hi) {
            while (const RecHeader* h = live_ring_.peek()) {
                if (!live_dead(h->gen))
                    break;
                took(h, h->frames > consumed ? h->frames - consumed : 0);
                live_ring_.release();
                consumed = 0;
            }
            on_live = false;
        }
        if (c.flush || c.value == DropKeep)
            perm_fails = 0;
        if (c.flush) {
            bool lost = false;
            if (c.unquiet) {
                quiet = false;
                quiet_left = 0;
            }
            took_owed++;
            user_flush = true;
            end_keep();
            reopen_from = 0;
            rb_hold = false;
#ifdef FD_LPA_FALLS
            if (open && (lng != lp_allowed(fmt) || (lng && long_want_.load(std::memory_order_relaxed)))) {
#else
            if (open && lng != can_long(fmt)) {
#endif
                fill = 0;
                dac_close(false);
                forget_stream();
                flushes_.fetch_add(1, std::memory_order_release);
                return;
            }
            if (c.value == DropTrack && dop_keep()) {
                flushes_.fetch_add(1, std::memory_order_release);
                return;
            }
            if (open) {
                bool late = fd::board::kPrepareAtWrite && c.value == DropTrack && sink_->codec_paths() && !lng && !dop;
                if (late)
                    rs_psv = false;
                if (c.value == DropTrack)
                    rs_begin(true);
                else
                    rs_stop();
                bool ph = debug_.load(std::memory_order_relaxed);
                int64_t c0 = 0, w0 = 0, c1 = 0, w1 = 0;
                if (ph)
                    StartCost::now(c0, w0);
                fade_out();
                if (ph)
                    StartCost::now(c1, w1);
                if (late)
                    stop_sink();
                else
                    lost = !flush_sink();
                if (ph && ph_on) {
                    cost.ph_cpu[StartCost::PhFadeout] = c1 - c0;
                    cost.ph_wall[StartCost::PhFadeout] = w1 - w0;
                    ph_from = w0;
                }
                if (!late)
                    rs_mark();
            } else if (c.value == DropTrack) {
                arm_cost();
            }
            if (open || have_resume)
                forget_stream();
            if (lost)
                flush_lost();
            if (open)
                arm_fade();
            if (open)
                pace_arm();
            if (open && dop)
                dop_idle(block);
            flushes_.fetch_add(1, std::memory_order_release);
            if (open && lng) {
                lp_reset();
                lp_publish();
            }
            return;
        }
        if (!open && !have_resume)
            return;
        auto drop_started = [&]() {
            user_flush = true;
            end_keep();
            reopen_from = 0;
#ifdef FD_LPA_FALLS
            if (lng != lp_allowed(fmt) || (lng && long_want_.load(std::memory_order_relaxed))) {
#else
            if (lng != can_long(fmt)) {
#endif
                dac_close(false);
                forget_stream();
                return;
            }
            if (dop_keep())
                return;
            rs_begin(true);
            fade_out();
            bool lost = !flush_sink();
            rs_mark();
            forget_stream();
            if (lost)
                flush_lost();
            if (open)
                arm_fade();
            if (open)
                pace_arm();
            if (open && dop)
                dop_idle(block);
            if (open && lng)
                lp_reset();
        };
        if (open && !have_resume && have_playing && dead(playing.gen)) {
            drop_started();
            return;
        }
        for (uint32_t i = 0; i < nb; i++) {
            if (!dead(bounds[i].gen))
                continue;
            uint64_t ahead = written + replay;
            uint64_t pos = bounds[i].pos;
            if (pos >= ahead + fill) {
                int64_t cut = int64_t(stage_rs_.held()) - int64_t(bounds[i].ratio) * int64_t(pos - ahead - fill) +
                              bounds[i].lead;
                if (stage_rs_.active() && cut > 0)
                    stage_rs_.cut(uint32_t(cut));
            } else if (pos >= ahead) {
                fill = uint32_t(pos - ahead);
                stage_rs_.reset();
            } else {
                fill = 0;
                stage_rs_.reset();
                if (have_resume) {
                    uint32_t keep = pos > written ? uint32_t(pos - written) : 0;
                    cut_history(replay - keep);
                    replay = keep;
                } else {
                    uint32_t gen = bounds[i].gen;
                    bool deep = lng && !lp_replay();
                    if (lng) {
                        i = 0;
                        while (i < nb && bounds[i].gen != gen)
                            i++;
                        if (i == nb) {
                            drop_started();
                            return;
                        }
                    }
                    if (deep) {
                        if (pos > lp_est()) {
#ifdef FD_LPA_FALLS
                            rebuffer(LpaEdit, !long_want_.load(std::memory_order_relaxed));
#else
                            rebuffer(true);
#endif
                            return;
                        }
                        drop_started();
                        return;
                    }
                    uint64_t hw = lng ? lp_est() : hw_frames();
                    bool mixed_bytes = false;
                    if constexpr (fd::board::kHybrid)
                        mixed_bytes = mx_.hist;
                    if (pos > hw && written - hw <= hist_count && !mixed_bytes) {
                        if (dop)
                            fade_out();
                        rs_begin(true);
                        bool lost = !flush_sink();
                        rs_mark();
                        cut_history(uint32_t(written - pos));
                        written = hw;
                        owed = 0;
                        anchored = false;
                        if (lng)
                            lp_rebase();
                        if (lost) {
                            flush_lost();
                        } else {
                            if (fade_at || dop)
                                arm_fade();
                            pace_arm();
                            if (dop)
                                dop_idle(block);
                            rewrite(uint32_t(pos - hw));
                        }
                    } else if (pos > hw) {
                        fade_out();
                        rs_begin(true);
                        bool lost = !flush_sink();
                        rs_mark();
                        for (uint32_t j = 0; j < i; j++)
                            bounds[j].pos = bounds[j].pos > written ? bounds[j].pos - written : 0;
                        written = 0;
                        owed = 0;
                        anchored = false;
                        if (lng)
                            lp_rebase();
                        hist_head = hist_count = 0;
                        if (!i)
                            at_start = true;
                        if (lost) {
                            flush_lost();
                        } else {
                            arm_fade();
                            pace_arm();
                            if (dop)
                                dop_idle(block);
                        }
                    } else {
                        drop_started();
                        return;
                    }
                }
            }
            nb = i;
            lp_publish();
            if (last_gen && dead(last_gen))
                last_gen = nb ? bounds[nb - 1].gen : (have_playing ? playing.gen : 0);
            break;
        }
    };

    auto silence = [&]() {
        uint32_t b = block - fill;
        memset(work_ + size_t(fill) * info.channels, 0, size_t(b) * info.channels * sizeof(int32_t));
        if (write_block(block, false))
            fill = 0;
    };

    auto take_eq = [&]() {
        for (int i = 0; i < kEqOuts; i++) {
            if (retire_pending && retired_.push(retire_pending)) {
                retire_pending = nullptr;
                out_w_.worked();
            }
            if (retire_pending)
                break;
            EqSet* n = eq_next_[i].exchange(nullptr);
            if (!n)
                continue;
            out_w_.worked();
            if (eqs[i] && !retired_.push(eqs[i]))
                retire_pending = eqs[i];
            eqs[i] = n;
            eq_out_[i] = n;
            select_row();
            if (open && lng && i == int(EqOut::Dac))
                dsp_moved = true;
        }
    };
    auto dac_gated = [&]() { return dac_gate_.load(std::memory_order_acquire) && sink_->next_dac(); };
    bool resume_gated = false;
    uint32_t live_from = 0, pause_at = 0;
    auto stale = [&](const OutputCmd& c) { return live_from && int32_t(c.order - live_from) < 0 && !out_hold_.load(); };
    auto try_resume = [&]() {
        if (!paused || stalled || stalled_.load() || out_hold_.load() || paused_.load())
            return;
        if (dac_gated()) {
            resume_gated = true;
        } else {
            take_eq();
            do_resume();
        }
    };

    auto reroute = [&]() {
        if (open && !live) {
            if (fill && (!lng || lp_replay()) && write_block(fill, blk_bypass))
                fill = 0;
            if (stuck)
                return;
            fill = 0;
            do_pause(false);
            if (stalled || stalled_.load()) {
                resume_gated = false;
            } else if (dac_gated()) {
                resume_gated = true;
            } else {
                take_eq();
                do_resume();
            }
        } else if (open) {
            if (fill)
                write_block(fill, blk_bypass);
            fill = 0;
            dac_close(false);
            nb = 0;
            last_gen = 0;
            live = false;
            have_playing = false;
            anchored = false;
        }
    };

    auto period_ns = [&]() { return int64_t(block) * 1000000000 / std::max(1u, orate); };

    auto pace_due = [&](uint32_t b) {
        if (!pace_on)
            return false;
        uint64_t sent_now = written - pace_base, two = 2 * uint64_t(block);
        if (sent_now + two >= 2 * uint64_t(info.buffer)) {
            pace_on = false;
            return false;
        }
        int64_t now = mono_ns(), per = std::max<int64_t>(1, period_ns());
        if (!pace_t0)
            pace_t0 = now;
        uint64_t k = uint64_t((now - pace_t0) / per);
        if (sent_now + b <= two * (k + 1))
            return false;
        out_paces_.fetch_add(1, std::memory_order_relaxed);
        int64_t held = dl_now();
#ifndef FD_LPA_FALLS
        lpa_idle_set(false);
#endif
        out_w_.wait(WakeCmd, pace_t0 + int64_t(k + 1) * per, cmd_ready);
        dl_hold(held);
        return true;
    };

    auto start_due = [&](uint32_t b) {
        if (!start_two)
            return false;
        bool end = false;
        uint32_t want = consumed + ratio * (2 * std::max(info.period, b) - b);
        auto two = [&]() { return ring_.frames_held(want, end) >= want || end; };
        if (two()) {
            start_two = false;
            return false;
        }
        dl_pend = dl_own;
        int64_t held = dl_now();
#ifndef FD_LPA_FALLS
        lpa_idle_set(false);
#endif
        out_w_.wait(WakeCmd | WakeData, backstop(period_ns()), [&]() { return cmd_ready() || two(); });
        dl_hold(held);
        dl_check();
        return true;
    };

    auto write_part = [&](uint32_t b) {
        bool bp = blk_bypass;
        if (!write_block(b, bp))
            return;
        fill -= b;
        if (fill) {
            size_t fb = size_t(info.channels) * (bp ? out_bytes(info.format) : sizeof(int32_t));
            uint8_t* p = bp ? outbuf_ : reinterpret_cast<uint8_t*>(work_);
            memmove(p, p + size_t(b) * fb, size_t(fill) * fb);
        }
    };

#ifdef FD_LPA_FALLS
    auto lp_gate = [&]() {
        update_position();
        lp_ramp = lp_volume();
        int64_t mono = Engine::clock_ns(CLOCK_MONOTONIC);
        if (sink_->xruns() != lp_xr && !want_long()) {
            xrun_trace(TraceXrunShallow, mono);
            lp_xr = sink_->xruns();
            lp_started = false;
            lp_cool_us = 0;
        } else if (sink_->xruns() != lp_xr || (lp_err && lp_last_hw < written)) {
            if (sink_->xruns() != lp_xr)
                xrun_trace(TraceXrunDeep, mono);
            recover(LpaXrun);
            return true;
        }
        lp_err = false;
        if (!lp_started && written >= info.period) {
            lp_started = true;
            lp_ref_mono = tr_start = mono;
        }
        if (lp_started && lp_last_hw < written && mono - lp_ref_mono > lp_nostep_ns) {
            EngineEvent te;
            te.gen = lp_steps;
            te.track = lp_steps - (lp_woke ? lp_wake_steps : 0);
            te.delay = uint32_t((Engine::clock_ns(CLOCK_BOOTTIME) - lp_step_boot) / 1000000);
            te.ms = uint32_t((mono - lp_ref_mono) / 1000000);
            te.frame = uint32_t(written - lp_last_hw);
            te.at_us = tr_wake(mono);
            te.speed = uint16_t(sink_->stream_state());
            trace(TraceNoStep, te, fmt);
            recover(LpaNoStep);
            return true;
        }
        if (lp_cooling() && lp_cool_us >= uint64_t(lpa_cool_ms()) * 1000) {
            fail_epoch = UINT32_MAX;
            lp_cool = false;
            lp_rearms = lp_rearm_ep == lp_cool_ep ? lp_rearms + 1 : 1;
            lp_rearm_ep = lp_cool_ep;
            EngineEvent de;
            de.type = EngineEvent::LpaDeep;
            de.token = lp_rearms;
            de.ms = uint32_t(lp_cool_us / 1000);
            post(de);
            lp_cool_us = 0;
        }
        bool stale = lp_woke && lp_steps == lp_wake_steps && mono - lp_wake_mono < lp_nostep_ns;
        int xf = xfeed_want_.load(std::memory_order_relaxed), wd = width_want_.load(std::memory_order_relaxed),
            tb = tube_want_.load(std::memory_order_relaxed);
        if (dsp_moved || xf != xf_seen || wd != wd_seen || tb != tb_seen) {
            dsp_moved = false;
            xf_seen = xf;
            wd_seen = wd;
            tb_seen = tb;
            if (written > lp_est() + lp_shallow + block) {
                rebuffer(LpaDsp, !long_want_.load(std::memory_order_relaxed));
                return true;
            }
        }
        if (fill == block && !lp_room()) {
            lp_wait(true, !stale);
            return true;
        }
        return false;
    };
#else
    auto lp_gate = [&]() {
        if (stuck)
            return true;
        update_position();
        lp_ramp = lp_volume();
        int64_t mono = Engine::clock_ns(CLOCK_MONOTONIC);
        bool xr = sink_->xruns() != lp_xr;
        if (xr && !lp_deep) {
            xrun_trace(TraceXrunShallow, mono);
            lp_xr = sink_->xruns();
            lp_started = false;
            lp_step_gap = 0;
        } else if (xr || (lp_err && lp_last_hw < written)) {
            if (xr)
                xrun_trace(TraceXrunDeep, mono);
            stuck_mark(xr ? StuckXrun : StuckPoll);
            return true;
        }
        lp_err = false;
        lp_deep = want_long() && (lp_deep || written - lp_last_hw > lp_shallow);
        int64_t awake = mono - lp_slept;
        if (!lp_started && written >= info.period) {
            lp_started = true;
            lp_ref_mono = tr_start = awake;
            lp_start_boot = Engine::clock_ns(CLOCK_BOOTTIME);
        }
        bool span = false;
        if constexpr (fd::board::kLpaIdleWake)
            span = Engine::clock_ns(CLOCK_BOOTTIME) - std::max(lp_start_boot, lp_step_boot) >
                   int64_t(info.buffer) * 1000000000 / std::max(1u, orate) + lp_nostep_ns;
        if (lp_started && lp_last_hw < written && (awake - lp_ref_mono > lp_nostep_ns || span)) {
            tr_cut = 0;
            uint64_t est = lp_est(), from = lp_from();
            uint64_t back = (est > from ? est - from : 0) * 1000 / std::max(1u, orate);
            EngineEvent te;
            te.gen = lp_steps;
            te.track = lp_steps - (lp_woke ? lp_wake_steps : 0);
            te.delay = uint32_t((Engine::clock_ns(CLOCK_BOOTTIME) - lp_step_boot) / 1000000);
            te.ms = uint32_t((awake - lp_ref_mono) / 1000000);
            te.frame = uint32_t(written - lp_last_hw) | back << 32;
            te.at_us = tr_wake(mono);
            te.speed = uint16_t(sink_->stream_state());
            trace(TraceNoStep, te, fmt);
            stuck_mark(StuckNoStep);
            return true;
        }
        bool stale = lp_woke && lp_steps == lp_wake_steps && mono - lp_wake_mono < lp_nostep_ns;
        int xf = xfeed_want_.load(std::memory_order_relaxed), wd = width_want_.load(std::memory_order_relaxed),
            tb = tube_want_.load(std::memory_order_relaxed);
        if (dsp_moved || xf != xf_seen || wd != wd_seen || tb != tb_seen) {
            dsp_moved = false;
            xf_seen = xf;
            wd_seen = wd;
            tb_seen = tb;
            if (written > lp_est() + lp_shallow + block) {
                rebuffer(true);
                return true;
            }
        }
        if (fill == block && !lp_room()) {
            lp_wait(true, !stale, true);
            return true;
        }
        return false;
    };
#endif

    auto lp_drain = [&]() {
        lp_end = true;
        uint32_t room = lp_room();
        uint32_t pad = uint32_t((info.period - written % info.period) % info.period);
        if (fill || pad) {
            if (!room) {
                lp_wait(true, false);
                return true;
            }
            if (fill) {
                write_part(std::min(fill, room));
            } else {
                uint32_t m = std::min(std::min(pad, room), block);
                memset(outbuf_, 0, size_t(m) * info.channels * out_bytes(info.format));
                write_block(m, true);
            }
            lp_publish();
            return true;
        }
#ifndef FD_LPA_FALLS
        if constexpr (fd::board::kPcmDrainState) {
            lpa_idle_set(false);
            sink_->drain();
            return false;
        }
#endif
        update_position();
        if (lp_last_hw < written) {
            lp_wait(false, false);
            return true;
        }
        return false;
    };

    auto mx_frames = [&](uint64_t pcm) { return uint32_t(mx_.rate && orate ? pcm * mx_.rate / orate : pcm); };
    auto mx_ramp_len = [&]() { return std::max(1u, orate * kLiveRampMs / 1000); };
    auto mx_publish = [&](uint32_t frames, bool event) {
        live_delay_ = frames;
        live_dtok_ = mx_.tok;
        if (!event)
            return;
        EngineEvent ev;
        ev.type = EngineEvent::LiveDelay;
        ev.token = mx_.tok;
        ev.delay = frames;
        post(ev);
    };
    auto mx_word = [&]() {
        MixLane& m = mx_;
        if (!open || (orate == m.pub && m.epoch))
            return;
        uint32_t code = 0xff;
        for (int i = 0; i < kEqRates; i++)
            if (kEqRateList[i] == orate)
                code = uint32_t(i + 1);
        m.pub = m.orate = orate;
        m.epoch = (m.epoch + 1) & 0xffffff;
        if (!m.epoch)
            m.epoch = 1;
        mix_word_.store(code << 24 | m.epoch, std::memory_order_release);
        dec_w_.wake(WakeCmd);
    };
    auto mx_conv_ok = [&]() {
        const MixLane& m = mx_;
        if (!m.rate || !orate)
            return false;
        if (m.rate == orate)
            return true;
        if (!m.conv)
            return false;
        const ConvTag& t = conv_tag_[m.conv - 1];
        return t.token == m.tok && t.rate == m.rate && t.word == mix_word_.load(std::memory_order_relaxed);
    };
    auto mx_take = [&]() {
        MixLane& m = mx_;
        if (!m.rate || m.rate == orate)
            return;
        uint32_t v = conv_slot_.exchange(0, std::memory_order_acq_rel);
        if (v < 1 || v > 2)
            return;
        const ConvTag& t = conv_tag_[v - 1];
        if (t.token == m.tok && t.rate == m.rate && t.word == mix_word_.load(std::memory_order_relaxed)) {
            if (m.conv)
                conv_retire_.push(m.conv);
            m.conv = v;
            conv_state_[v - 1].store(2, std::memory_order_relaxed);
            conv(v).reset();
            m.ramp_in = true;
        } else {
            conv_retire_.push(v);
        }
        dec_w_.wake(WakeCmd);
    };
    auto mx_skip = [&, mx_frames](uint32_t keep) {
        MixLane& m = mx_;
        uint32_t cut = 0, short_by = 0, delay = 0, pipe = live_pipe_now(), blk = mx_frames(block);
        timespec ts{};
        if (keep && sink_->position(delay, ts) && delay < info.buffer)
            short_by = mx_frames(info.buffer - delay);
        if (keep) {
            keep += blk + short_by;
            keep = keep > pipe + blk + kRsServoTaps ? keep - pipe : blk + kRsServoTaps;
        }
        while (const RecHeader* h = live_ring_.peek()) {
            if (h->kind != REC_DATA || h->gen != m.gen)
                break;
            uint32_t have = live_frames();
            if (have <= keep)
                break;
            uint32_t left = h->frames - m.consumed, over = have - keep;
            if (over < left) {
                m.consumed += over;
                took(h, over);
                cut += over;
                break;
            }
            cut += left;
            took(h, left);
            live_ring_.release();
            m.consumed = 0;
        }
        live_rs_.reset();
        if (m.conv)
            conv(m.conv).reset();
        uint32_t fill_now = live_frames();
        live_fill_ = fill_now;
        fill_now = fill_now + pipe > short_by + blk ? fill_now + pipe - short_by - blk : 0;
        m.servo.restart(fill_now);
        return cut;
    };
    auto mx_join = [&, mx_frames, mx_publish]() {
        MixLane& m = mx_;
        if (fill && blk_bypass && write_block(fill, true))
            fill = 0;
        if (!fill)
            blk_bypass = false;
        m.joined = m.tied = m.wait = m.ramp_in = m.first = true;
        LiveParams pick = live_at(m.lp, m.rate, mx_frames(info.period));
        if (!m.pre_ms) {
            m.servo.start(m.rate, pick);
            m.settle_to = 0;
            m.start = true;
            m.cap_logged = false;
        } else if (pick.prebuffer_ms != m.pre_ms) {
            m.servo.retarget(m.rate, pick);
        }
        m.pre_ms = pick.prebuffer_ms;
        m.t = m.servo.prebuffer();
        m.cap = m.servo.cap();
        live_target_ = m.t;
        live_cap_frames_ = m.cap;
        live_rs_.servo_at(std::min(m.rate, orate));
        if (m.conv)
            conv(m.conv).reset();
        m.planned = live_plan(m.rate, pick, mx_frames(info.buffer));
        m.dly.start(m.rate);
        m.dly_post = false;
        mx_publish(m.planned, true);
    };
    auto mx_need = [](const Resampler& r, uint32_t out) {
        if (!out)
            return 0u;
        int64_t n = int64_t((uint64_t(out) * r.in_rate() + r.out_rate() - 1) / std::max(1u, r.out_rate()));
        return uint32_t(std::max<int64_t>(0, n + r.taps() / 2 + 1 - r.held()));
    };
    auto mx_fill = [&, mx_take, mx_conv_ok, mx_frames, mx_skip, mx_need, mx_ramp_len, mx_publish](uint32_t frames) {
        MixLane& m = mx_;
        uint32_t ch = info.channels;
        frames = std::min(frames, kMaxBlock);
        if (m.have >= frames)
            return;
        mx_take();
        uint32_t from = m.have;
        auto silent = [&]() {
            memset(mix_out_ + size_t(m.have) * ch, 0, size_t(frames - m.have) * ch * sizeof(int32_t));
            m.have = frames;
        };
        if (!m.joined || ch != 2 || !mx_conv_ok()) {
            m.wait = m.wait || m.joined;
            silent();
            return;
        }
        uint32_t blk = mx_frames(frames - from);
        if (m.wait) {
            if (live_frames() < m.t + blk && !live_eof_.load()) {
                silent();
                return;
            }
            if (uint32_t d = live_splices_.load(); d != m.splices) {
                m.splices = d;
                live_trim_.fetch_add(mx_skip(0));
                silent();
                return;
            }
            m.wait = false;
            if (gap.rate) {
                gap.frames = uint32_t(written + from - m.gap_from);
                if (live_gaps_.push(gap))
                    note_event();
                gap.rate = 0;
            }
            live_trim_.fetch_add(mx_skip(m.start ? m.cap : m.t));
            if (m.start)
                m.settle_to = written + uint64_t(orate) * kLiveSettleMs / 1000;
            m.start = false;
            m.ramp_in = true;
            if (m.first) {
                m.first = false;
                first_due = first_based = true;
                first_base = written + from;
            }
        }
        uint32_t ring_frames = live_frames();
        bool down = m.rate > orate, under = false;
        while (m.have < frames) {
            const RecHeader* h = live_ring_.peek();
            if (h && int32_t(h->gen - m.gen) < 0) {
                took(h, h->frames);
                live_ring_.release();
                continue;
            }
            if (h && h->kind == REC_END && h->gen == m.gen + 1) {
                m.ended = true;
                live_ring_.release();
                m.consumed = 0;
                break;
            }
            if (h && (h->kind != REC_DATA || h->gen != m.gen))
                break;
            uint32_t left = h ? h->frames - m.consumed : 0, want = frames - m.have, n = 0, used = 0, made = 0;
            int32_t* out = mix_out_ + size_t(m.have) * ch;
            if (m.rate == orate) {
                n = std::min(std::min(left, mx_need(live_rs_, want)), kMaxBlock);
                if (n)
                    copy_work(rec_payload(h) + size_t(m.consumed) * frame_bytes(h->fmt), h->fmt, n, mix_in_, ch);
                made = live_rs_.run(mix_in_, n, out, want, &used);
            } else {
                Resampler& a = down ? conv(m.conv) : live_rs_;
                Resampler& b = down ? live_rs_ : conv(m.conv);
                uint32_t room = 0;
                int32_t* win = b.window(room);
                uint32_t cap = std::min(room, mx_need(b, want));
                n = std::min(std::min(left, mx_need(a, cap)), kMaxBlock);
                if (n)
                    copy_work(rec_payload(h) + size_t(m.consumed) * frame_bytes(h->fmt), h->fmt, n, mix_in_, ch);
                made = b.commit(a.run(mix_in_, n, win, cap, &used), out, want);
            }
            m.have += made;
            if (!h) {
                if (made)
                    continue;
                under = !live_eof_.load();
                break;
            }
            m.consumed += used;
            took(h, used);
            if (m.consumed >= h->frames) {
                live_ring_.release();
                m.consumed = 0;
            }
            if (!used && !made)
                break;
        }
        uint32_t got = m.have - from, len = mx_ramp_len();
        int32_t* p = mix_out_ + size_t(from) * ch;
        if (under) {
            live_under_.fetch_add(1);
            m.wait = true;
            m.dly.reseed();
            m.dly_post = false;
            mx_publish(m.planned, true);
            if (debug_.load(std::memory_order_relaxed)) {
                gap = LiveGap{m.tok, 0, m.servo.fill(), live_pipe_now(), orate};
                m.gap_from = written + m.have;
            }
        }
        bool settled = m.settle_to && written >= m.settle_to;
        uint32_t over_by = live_frames() + live_pipe_.load();
        bool capped = got && !m.settle_to && over_by > m.cap;
        bool trim = capped || (got && settled && over_by > m.t + blk);
        if (got && m.ramp_in) {
            lane_ramp(p, got, ch, len, true);
            m.ramp_in = false;
        }
        if (got && (trim || under || m.ended))
            lane_ramp(p, got, ch, len, false);
        int32_t gv = gain_live_.load(std::memory_order_relaxed);
        if (got && (gv != kUnityGain || m.gain_v != kUnityGain))
            gain_ramp(m.gain_v, gv, p, got, ch);
        m.gain_v = gv;
        if (settled)
            m.settle_to = 0;
        m.splices = live_splices_.load();
        if (trim) {
            uint32_t cut = mx_skip(m.t);
            m.ramp_in = true;
            m.dly.reseed();
            if (!capped) {
                live_trim_.fetch_add(cut);
            } else {
                live_cap_trim_.fetch_add(1);
                if (!m.cap_logged)
                    fprintf(stderr, "funeos: mix lane past %u frames, trimmed %u to %u\n", m.cap, cut, m.t);
                m.cap_logged = true;
            }
        } else if (got && !m.wait) {
            int32_t e = m.servo.update(ring_frames, mx_frames(got), !m.settle_to);
            live_rs_.set_drift(e);
            live_drift_ = e;
            live_fill_ = ring_frames;
            uint32_t delay = 0;
            timespec ts{};
            sink_->position(delay, ts);
            uint32_t held = live_rs_.buffered();
            if (m.rate != orate)
                held = (down ? mx_frames(held) : held) + conv(m.conv).buffered();
            bool seed = m.dly.seeding();
            mx_publish(m.dly.update(ring_frames + mx_frames(delay) + held + live_pipe_.load(), mx_frames(got)),
                       seed && m.dly_post);
            if (seed)
                m.dly_post = false;
        }
        silent();
    };
    auto mx_peaks = [&, mx_frames]() {
        MixLane& m = mx_;
        uint32_t seen = 0, pl = 0, pv = 0;
        bool dl = false, dv = false;
        if (!m.l_paused && !m.l_silent && !stalled && (!quiet || quiet_left)) {
            pl = ring_.peak_ahead(consumed, block * ratio + stage_rs_.taps(), dead, seen, dl);
            pl = std::max(pl, stage_rs_.held_peak());
        }
        if (m.joined && !m.wait) {
            uint32_t want = mx_frames(block) + kRsServoTaps + (m.conv ? conv(m.conv).taps() : 0);
            pv = live_ring_.peak_ahead(
                m.consumed, want, [&](uint32_t g) { return g != m.gen && g != m.gen + 1; }, seen, dv);
            pv = std::max(pv, live_rs_.held_peak());
            if (m.conv)
                pv = std::max(pv, conv(m.conv).held_peak());
        }
        uint32_t lp = lane_peak(pl, gain_local_.load(std::memory_order_relaxed), ratio > 1 ? kMixMarginLocal : 0);
        uint32_t lv = lane_peak(pv, gain_live_.load(std::memory_order_relaxed), kMixMarginLive);
        m.l_head = dl && lp && lv;
        m.ramp_in = m.ramp_in || (dv && lp && lv);
        m.peak_l = lp && lv ? lp : 0;
        m.peak_v = lp && lv ? lv : 0;
    };
    auto mx_close = [&](uint64_t at) {
        MixLane& m = mx_;
        if (at > m.span_from) {
            if (m.nspan == kMixSpans)
                m.span[kMixSpans - 1].to = at;
            else
                m.span[m.nspan++] = MixSpan{m.span_from, at};
        }
        m.l_silent = false;
        m.l_ramp_in = true;
    };
    auto mx_prep = [&, mx_close, mx_fill, mx_peaks]() {
        if (mx_.l_silent)
            mx_close(written);
        mx_fill(block);
        mx_peaks();
    };
    auto mx_end = [&, mx_fill, mx_ramp_len, mx_close](bool fade) {
        MixLane& m = mx_;
        if (fade && m.joined && !m.wait && open)
            mx_fill(mx_ramp_len());
        if (m.conv) {
            conv_retire_.push(m.conv | kConvEnded);
            m.conv = 0;
            dec_w_.wake(WakeCmd);
        }
        if (fade && m.have)
            lane_ramp(mix_out_, m.have, info.channels, mx_ramp_len(), false);
        else
            m.have = 0;
        if (m.l_silent)
            mx_close(written + replay);
        m.on = m.joined = m.tied = m.wait = m.ended = m.lost = m.pcm_live = m.l_head = m.l_late = false;
        m.end_why = 0;
        m.peak_l = m.peak_v = 0;
    };
    auto mx_local = [&]() {
        uint32_t seen = 0;
        bool dry = false;
        ring_.peak_ahead(consumed, 1, dead, seen, dry);
        return seen > 0;
    };
    auto mx_lead = [&](int32_t* out, uint32_t len, bool cut) {
        const RecHeader* h = ring_.peek();
        if (!h || h->kind != REC_DATA || dead(h->gen) != cut || !joinable(fmt, h->fmt) || consumed >= h->frames)
            return 0u;
        uint32_t ch = info.channels, left = h->frames - consumed;
        const uint8_t* src = rec_payload(h) + size_t(consumed) * frame_bytes(h->fmt);
        if (ratio == 1) {
            uint32_t n = std::min(len, left);
            copy_work(src, h->fmt, n, out, ch);
            if (h->gain_q != kUnityGain)
                gain_run(h->gain_q, out, n * ch);
            return n;
        }
        uint32_t room = 0;
        int32_t* w = stage_rs_.window(room);
        int64_t need = int64_t(ratio) * len + stage_rs_.taps() / 2 + 1 - stage_rs_.held();
        uint32_t n = uint32_t(std::min<int64_t>(std::max<int64_t>(need, 0), std::min(room, left)));
        copy_work(src, h->fmt, n, w, ch);
        if (h->gain_q != kUnityGain)
            gain_run(h->gain_q, w, n * ch);
        return stage_rs_.preview(n, out, len);
    };
    auto mx_silence = [&, mx_ramp_len, mx_lead, mx_fill, mx_peaks](bool lead) {
        MixLane& m = mx_;
        uint32_t ch = info.channels, k = 0;
        if (blk_bypass) {
            if (fill)
                write_block(fill, true);
            fill = 0;
            blk_bypass = false;
        }
        if (!m.l_silent) {
            m.l_silent = true;
            m.span_from = written + fill;
            uint32_t len = mx_ramp_len();
            if (lead && !m.l_ramp_in)
                k = mx_lead(work_ + size_t(fill) * ch, std::min(len, block - fill), false);
            if (fill + k)
                lane_ramp(work_, fill + k, ch, len, false);
        }
        memset(work_ + size_t(fill + k) * ch, 0, size_t(block - fill - k) * ch * sizeof(int32_t));
        mx_fill(block);
        mx_peaks();
        if (write_block(block, false))
            fill = 0;
        check_lost();
    };
    auto mx_hold = [&, mx_close, mx_silence](bool keep) {
        MixLane& m = mx_;
        if (!m.l_paused)
            return false;
        if (!paused_.load()) {
            m.l_paused = false;
            if (m.l_silent && !m.joined)
                mx_close(written + fill);
            return false;
        }
        if (keep && open && !lng && !dop && info.channels == 2) {
            mx_silence(false);
            return true;
        }
        m.l_paused = m.tied = false;
        if (!paused)
            do_pause();
        return false;
    };
    auto mx_open = [&, mx_end, mx_word, mx_join](const RecHeader* h) {
        MixLane& m = mx_;
        PcmFormat f = h->fmt;
        f.pad = kLiveFlag;
        SinkInfo si;
        bool ok = dac_open(f, si, SinkRequest{m.lp.period, m.lp.periods});
        if (ok && si.channels != 2) {
            mix_sync(MixMute, 1);
            sink_->close();
            ok = false;
        }
        if (!ok) {
            rs_stop();
            EngineEvent ev;
            ev.type = EngineEvent::LaneEnded;
            ev.track = kLiveTrack;
            ev.token = m.tok;
            ev.delay = LaneOpen;
            post(ev);
            if (!refused && sink_->own_dac())
                loss_post(LostOpen, false, m.tok);
            live_drop(m.gen, m.gen + 2);
            mx_end(false);
            return;
        }
        prep_open++;
        if (open_parked) {
            open_parked = false;
            reopen_word_.store(next_seq(), std::memory_order_release);
        }
        perm_fails = 0;
        end_keep();
        info = si;
        fmt = f;
        memset(m.eqb, -1, sizeof m.eqb);
        for (int i = 0; i < kEqRates; i++)
            if (kEqRateList[i] == fmt.rate)
                m.eqb[int(EqOut::Dac)] = eq_live_[i][dsd_class(fmt)];
        orate = fmt.rate / ratio;
        stage_rs_.setup(fmt.rate, orate);
        sink_period_ns_.store(uint32_t(lp_period_ns()), std::memory_order_relaxed);
        block = std::max(1u, std::min(info.period ? info.period : 1024u, kMaxBlock));
        fill = 0;
        blk_tube = kTubeUntagged;
        blk_bypass = false;
        written = 0;
        ra_t = ra_over = 0;
        nb = 0;
        last_gen = 0;
        hist_head = hist_count = 0;
        lng = false;
        lp_reset(true);
        arm_fade();
        begin_stat();
        eq_reset(eqst);
        pre_cur = -1;
        open = at_start = true;
        xf_restart();
        tb_restart();
        wd_restart();
        live = live_paced = pace_on = false;
        select_row();
        if (mixer_ && vol_target > 0) {
            mix_sync(MixVolume, 0);
            vol_cur = 0;
        }
        ramp_step();
        if (paused) {
            paused = have_resume = false;
            replay = 0;
            m.l_paused = paused_.load();
        }
        m.hist = m.l_silent = false;
        m.nspan = 0;
        m.pcm_live = true;
        m.prime_to = si.buffer;
        mx_word();
        mx_join();
    };
    auto mx_start = [&, mx_end](const OutputCmd& c) {
        MixLane& m = mx_;
        if (c.live_hi > c.live_lo)
            live_drop(c.live_lo, c.live_hi);
        if (m.on)
            mx_end(true);
        if (open && live) {
            fill = 0;
            dac_close(false);
            forget_stream();
        }
        m.on = m.wait = m.start = m.ramp_in = m.first = true;
        m.joined = m.tied = m.ended = m.lost = m.pcm_live = false;
        m.end_why = 0;
        gap.rate = 0;
        m.tok = c.hi;
        m.gen = c.lo;
        m.lp = c.live;
        m.rate = m.consumed = m.pre_ms = m.splices = 0;
        m.settle_to = 0;
        live_dtok_ = 0;
        live_delay_ = 0;
        live_under_ = 0;
        live_trim_ = 0;
        live_cap_trim_ = 0;
    };
    auto mx_cut = [&, mx_ramp_len, mx_lead, mx_prep]() {
        uint32_t ch = info.channels, len = mx_ramp_len(), k = 0;
        if (!mx_.l_silent && !mx_.l_ramp_in)
            k = mx_lead(work_ + size_t(fill) * ch, std::min(len, block - fill), true);
        if (fill + k) {
            lane_ramp(work_, fill + k, ch, len, false);
            memset(work_ + size_t(fill + k) * ch, 0, size_t(block - fill - k) * ch * sizeof(int32_t));
            mx_prep();
            write_block(block, false);
        }
        fill = 0;
        stage_rs_.reset();
        mx_.l_ramp_in = true;
    };
    auto mx_route = [&, mx_prep]() {
        if (open && !live && mx_.joined && fill)
            mx_prep();
    };
    auto mx_drop = [&, mx_end, mx_cut](const OutputCmd& c) {
        MixLane& m = mx_;
        if (!(c.value & DropLocal)) {
            if (m.on && c.live_hi > c.live_lo && m.gen >= c.live_lo && m.gen < c.live_hi)
                mx_end(true);
            return false;
        }
        OutputCmd d = c;
        d.value &= ~DropLocal;
        if (!m.joined || !open) {
            handle_drop(d);
            return true;
        }
        add_drop(d.lo, d.hi);
        if (d.flush || d.value == DropKeep)
            perm_fails = 0;
        if (d.flush) {
            if (d.unquiet) {
                quiet = false;
                quiet_left = 0;
            }
            took_owed++;
            pay_owed();
            user_flush = true;
            end_keep();
            reopen_from = 0;
            rb_hold = false;
            mx_cut();
            nb = 0;
            last_gen = 0;
            at_start = true;
            replay = 0;
            have_resume = false;
            hist_head = hist_count = 0;
            m.l_silent = false;
            m.nspan = 0;
            pace_on = false;
            flushes_.fetch_add(1, std::memory_order_release);
            return true;
        }
        for (uint32_t i = 0; i < nb; i++)
            if (dead(bounds[i].gen)) {
                nb = i;
                break;
            }
        if (last_gen && dead(last_gen)) {
            mx_cut();
            last_gen = nb ? bounds[nb - 1].gen : (have_playing ? playing.gen : 0);
        }
        lp_publish();
        return true;
    };
    auto mx_step = [&, mx_word, mx_hold, mx_end, mx_local, mx_open, mx_join, mx_frames, mx_silence]() {
        MixLane& m = mx_;
        mx_word();
        if (m.hist && written >= m.clean_at)
            m.hist = false;
        if (m.end_due && (!open || hw_frames() >= m.end_at)) {
            EngineEvent ev;
            ev.type = EngineEvent::Ended;
            ev.gen = m.end_gen;
            post(ev);
            m.end_due = false;
        }
        if (!m.on)
            return mx_hold(false);
        uint32_t why = m.end_why;
        if (open && m.joined && !sink_->dac())
            why = LaneRoute + 1;
        if (m.lost || why) {
            if (why) {
                EngineEvent ev;
                ev.type = EngineEvent::LaneEnded;
                ev.track = kLiveTrack;
                ev.token = m.tok;
                ev.delay = why - 1;
                post(ev);
            }
            live_drop(m.gen, m.gen + 2);
            bool hold = m.l_paused || stalled;
            mx_end(true);
            m.l_paused = false;
            if (hold && !paused)
                do_pause();
            return false;
        }
        while (const RecHeader* h = live_ring_.peek()) {
            if (int32_t(h->gen - m.gen) >= 0)
                break;
            took(h, h->frames);
            live_ring_.release();
        }
        const RecHeader* h = live_ring_.peek();
        if (h && h->kind == REC_DATA && h->gen == m.gen && !m.rate)
            m.rate = h->fmt.rate;
        if (h && h->kind == REC_END && h->gen == m.gen + 1 && !m.joined) {
            live_ring_.release();
            m.consumed = 0;
            m.ended = true;
        }
        if (m.ended) {
            bool hold = m.l_paused, local = !hold && !stalled && (fill || mx_local());
            mx_end(false);
            if (open && !local) {
                if (!drain_close())
                    check_lost();
                if (hold || stalled)
                    paused = true;
                m.l_paused = false;
            }
            return true;
        }
        if (!open) {
            const RecHeader* l = ring_.peek();
            if (!paused)
                mx_hold(false);
            if ((l && !paused) || out_hold_.load() || rb_hold || stuck || dac_gated())
                return false;
            if (jack_gone() && sink_->next_dac()) {
                if (jack_wait()) {
                    sink_open_ = open;
#ifndef FD_LPA_FALLS
                    lpa_idle_set(false);
#endif
                    out_w_.wait_deadline(WakeCmd, jack_wait_until, jack_ready);
                    return true;
                }
                loss_post(jack_why(), false, m.tok);
                live_drop(m.gen, m.gen + 2);
                mx_end(false);
                return false;
            }
            if (!m.rate || !h || h->kind != REC_DATA || h->gen != m.gen) {
                sink_open_ = open;
#ifndef FD_LPA_FALLS
                lpa_idle_set(false);
#endif
                out_w_.wait(WakeCmd | WakeData, second_backstop(), [&]() {
                    return cmd_ready() || live_ring_.has_data() || (!paused && ring_.has_data());
                });
                return true;
            }
            mx_open(h);
            return true;
        }
        if (!m.joined) {
            if (lng || dop || info.channels != 2 || !m.rate) {
                m.tied = false;
                if (m.rate && live_eof_.load()) {
                    live_drop(m.gen, m.gen + 2);
                    bool hold = m.l_paused;
                    mx_end(false);
                    m.l_paused = false;
                    if (hold && !paused)
                        do_pause();
                }
                return mx_hold(!m.rate);
            }
            mx_join();
        }
        uint32_t want = m.t + mx_frames(block);
        if (m.pcm_live && m.wait && !written && !live_eof_.load() && live_frames() < want &&
            (m.l_paused || stalled || !mx_local())) {
            sink_open_ = open;
            sink_->waiting(Wait::Live);
#ifndef FD_LPA_FALLS
            lpa_idle_set(false);
#endif
            out_w_.wait(WakeCmd | WakeData, backstop(period_ns()), [&]() {
                return cmd_ready() || live_eof_.load() || live_frames() >= want ||
                       (!m.l_paused && !stalled && mx_local());
            });
            sink_->waiting(Wait::None);
            return true;
        }
        if (m.pcm_live && written < m.prime_to) {
            memset(work_ + size_t(fill) * info.channels, 0, size_t(block - fill) * info.channels * sizeof(int32_t));
            if (write_block(block, false))
                fill = 0;
            return true;
        }
        if (m.l_paused || stalled) {
            mx_silence(true);
            return true;
        }
        return false;
    };
    if (kept) {
        mix_sync(MixMute, 1);
        mix_sync(MixFade, FadeHold);
        mix_sync(MixPort, port_cur);
        port_on = fd::board::kOutputPortOff >= 0;
        port_up_.store(port_on, std::memory_order_relaxed);
    }
    while (!quit_) {
        sink_open_ = open;
        if constexpr (fd::board::kLpaLong)
            lpa_on_.store(open && lng, std::memory_order_relaxed);
        if (stuck && open) {
            bool gone = jack_gone();
            if (jack_out_.load(std::memory_order_acquire) || (gone && sink_->dac())) {
                sink_lost(jack_why());
                continue;
            }
            if (jack_grace_.load(std::memory_order_acquire) && Engine::clock_ns(CLOCK_MONOTONIC) < grace_end) {
#ifndef FD_LPA_FALLS
                lpa_idle_set(false);
#endif
                out_w_.wait_deadline(WakeCmd, grace_end, [&]() { return quit_.load(); });
                continue;
            }
            stuck_lost();
            continue;
        }
        take_eq();
        if (resume_gated && !dac_gated()) {
            resume_gated = false;
            take_eq();
            if (paused && !stalled && !stalled_.load() && !out_hold_.load() && !paused_.load())
                do_resume();
        }
        if (resume_jack && (!jack_gone() || mono_ns() >= jack_wait_until)) {
            resume_jack = false;
            if (!jack_gone())
                jack_wait_until = 0;
            if (paused && !stalled && !out_hold_.load() && !paused_.load())
                do_resume();
        }
        if (resume_wait) {
            bool probe = have_resume && !(jack_gone() && sink_->next_dac());
            bool due = !probe || mono_ns() >= t_due;
            if (due && probe && !sink_->node_free()) {
                keep_step();
            } else if (due) {
                resume_wait = false;
                if (paused && !stalled && !out_hold_.load() && !paused_.load())
                    do_resume();
            }
        }
        auto vol_cmd = [](int w) { return OutputCmd{OutputCmd::Volume, 0, 0, (w & kVolNow) != 0, w & (kVolNow - 1)}; };
        OutputCmd oc, next;
        bool owed = false;
        for (;;) {
            if (vol_held_ < 0 && vol_want_.load() >= 0)
                vol_held_ = vol_want_.exchange(-1);
            if (owed) {
                oc = next;
                owed = false;
            } else if (vol_held_ >= 0 && uint32_t(vol_held_ >> kVolAtShift) == (ui_out_.popped() & kVolAt)) {
                oc = vol_cmd(vol_held_);
                vol_held_ = -1;
            } else if (nos_want_.load() >= 0) {
                oc = OutputCmd{OutputCmd::Nos, 0, 0, false, nos_want_.exchange(-1)};
            } else if (!ui_out_.pop(oc)) {
                break;
            } else if (oc.volume >= 0) {
                next = oc;
                owed = true;
                oc = vol_cmd(next.volume);
            }
            out_w_.worked();
            if (oc.type == OutputCmd::Reroute) {
                perm_fails = 0;
                end_keep();
                if constexpr (fd::board::kHybrid)
                    mx_route();
                reroute();
                continue;
            }
            if (oc.type == OutputCmd::Nos) {
                nos_moved = nos_moved || oc.value != nos_cur;
                nos_cur = oc.value;
                continue;
            }
            if (oc.type == OutputCmd::FullScale) {
                if (oc.value != fs_cur) {
                    fs_cur = oc.value;
                    if constexpr (fd::board::kHybrid)
                        mx_route();
                    if (open && sink_->dac())
                        reroute();
                }
                continue;
            }
            if (oc.type == OutputCmd::Port) {
                if (oc.value != port_cur) {
                    port_cur = oc.value;
                    if (coax_route_)
                        coax_route_->use_alt(fd::board::kOutputPortCoax >= 0 && port_cur == fd::board::kOutputPortCoax);
                    if constexpr (fd::board::kHybrid)
                        mx_route();
                    if (open && sink_->dac())
                        reroute();
                }
                continue;
            }
            if (oc.type == OutputCmd::LineMute) {
                line_mute_.store(oc.value != 0);
                if (open && sink_->dac() && oc.value) {
                    mix_sync(MixMute, 1);
                } else if (open && sink_->dac() && !silent_ && !line_mute_.load()) {
                    mix_sync(MixFade, FadeHold);
                    mix_sync(MixMute, 0);
                    arm_fade();
                }
                continue;
            }
            if (oc.type == OutputCmd::Volume) {
                vol_set = oc.value;
                if (open && sink_->dac())
                    vol_set = std::min(vol_set, dac_cap_.load());
                vol_target = open && sink_->dac() && line_level() ? kMaxVolume : vol_set;
                if (vol_cur >= 0 && (fade_at || warm_due || !open) && !(live && open) &&
                    !(fd::board::kHybrid && mx_.pcm_live && open)) {
                    vol_cur = vol_target;
                    if (fade_at || warm_due)
                        want_volume(vol_cur);
                } else if (oc.flush && vol_cur > vol_target) {
                    vol_cur = vol_target;
                    want_volume(vol_cur);
                }
                ramp_step();
            } else if (oc.type == OutputCmd::Pause && !stale(oc)) {
                if (!oc.value)
                    quiet = false;
                pause_at = oc.order;
                resume_gated = false;
                resume_jack = resume_wait = false;
                jack_wait_until = 0;
                if constexpr (fd::board::kHybrid) {
                    bool in_lane = !oc.value && mx_.joined && open;
                    mx_.l_paused = mx_.l_paused || in_lane;
                    if (!paused && !in_lane)
                        do_pause();
                } else if (!paused) {
                    do_pause();
                }
            } else if (oc.type == OutputCmd::Resume) {
                if constexpr (fd::board::kHybrid) {
                    bool in_lane = false;
                    if (!oc.value && mx_.l_paused && !paused_.load()) {
                        mx_.l_paused = false;
                        in_lane = mx_.joined && open;
                        if (!in_lane && mx_.l_silent)
                            mx_close(written + fill);
                    }
                    if (!in_lane)
                        try_resume();
                } else {
                    try_resume();
                }
            }
            if (oc.type == OutputCmd::Resume && oc.value)
                end_keep();
            if ((oc.type == OutputCmd::Pause || oc.type == OutputCmd::Resume) && oc.value) {
                sink_open_ = open;
                out_ack_ = (uint32_t)oc.value;
            }
        }
        if (nos_moved) {
            nos_moved = false;
            if constexpr (fd::board::kHybrid)
                mx_route();
            if (nos_cur != nos_set && mixer_ && open && sink_->dac() && !dop && fmt.rate < kNosMaxRate)
                reroute();
        }
        if (void (*fn)() = drain_fn_.load(std::memory_order_relaxed))
            fn();
        const RecHeader* r = lane().peek();
        bool got_cmd = false;
        while (dec_out_.pop(oc)) {
            out_w_.worked();
            if constexpr (fd::board::kHybrid) {
                if (oc.type == OutputCmd::Resume && oc.hi && (oc.value & kResumeMix)) {
                    mx_start(oc);
                    got_cmd = true;
                    continue;
                }
                if (oc.type == OutputCmd::Stall && mx_.joined && open) {
                    stalled = true;
                    resume_gated = false;
                    continue;
                }
                if (oc.type == OutputCmd::Drop && mx_drop(oc)) {
                    got_cmd = true;
                    continue;
                }
            }
            if (oc.type == OutputCmd::Resume) {
                live_from = oc.order;
                stalled = false;
                if (!out_hold_.load() && int32_t(oc.order - pause_at) > 0)
                    paused = false;
                if (oc.hi) {
                    tok_gen = oc.lo;
                    tok_val = oc.hi;
                    tok_lp = oc.live;
                    live_dtok_ = 0;
                    live_delay_ = 0;
                    live_under_ = 0;
                    live_trim_ = 0;
                    live_cap_trim_ = 0;
                    splices_seen = 0;
                    while (const RecHeader* h = ring_.peek()) {
                        prune_range(drops, ndrops, h->gen);
                        if (!dead(h->gen))
                            break;
                        took(h, h->frames > consumed ? h->frames - consumed : 0);
                        ring_.release();
                        consumed = 0;
                    }
                    on_live = true;
                    lane_gen = oc.lo;
                    got_cmd = true;
                }
                continue;
            }
            if (oc.type == OutputCmd::Stall) {
                stalled = true;
                resume_gated = false;
                if (!paused)
                    do_pause();
                continue;
            }
            if (oc.type == OutputCmd::Unstall) {
                stalled = false;
                if (paused && !stalled_.load() && !out_hold_.load() && !paused_.load()) {
                    if (dac_gated()) {
                        resume_gated = true;
                    } else {
                        take_eq();
                        do_resume();
                    }
                }
                continue;
            }
            if (oc.type == OutputCmd::Quiet) {
                if (!live && !quiet) {
                    quiet = true;
                    quiet_len = quiet_left = open && sink_->dac() && !dop && !paused
                                                 ? std::max(1u, uint32_t(orate * kFadeMs / 1000))
                                                 : 0;
                    if constexpr (fd::board::kHybrid)
                        mx_.quiet_len = quiet_len;
                }
                continue;
            }
            handle_drop(oc);
            got_cmd = true;
        }
        if (resume_owed && !resume_held(true)) {
            resume_owed = false;
            try_resume();
        }
        if (got_cmd)
            r = lane().peek();
        if (jack_gone()) {
            if (open && sink_->dac())
                sink_lost(jack_why());
            if (!kept && port_on && !(open && sink_->dac()) && !jack_waiting()) {
                mix_sync(MixPort, fd::board::kOutputPortOff);
                port_on = false;
                port_up_.store(port_on, std::memory_order_relaxed);
            }
        } else if (route_due()) {
            mix_sync(MixPort, port_cur);
            port_on = fd::board::kOutputPortOff >= 0;
            port_up_.store(port_on, std::memory_order_relaxed);
        }
        if constexpr (fd::board::kHybrid) {
            if (mx_step())
                continue;
        }
        if (paused) {
            stop_keep_clock();
            sink_open_ = open;
#ifndef FD_LPA_FALLS
            lpa_idle_set(false);
#endif
            if (resume_jack)
                out_w_.wait_deadline(WakeCmd, jack_wait_until, jack_ready);
            else if (resume_wait)
                out_w_.wait_deadline(WakeCmd, t_due, cmd_ready);
            else
                out_w_.wait(WakeCmd, second_backstop(),
                            [&]() { return cmd_ready() || (resume_owed && !resume_held(false)); });
            continue;
        }
        if (rb_hold) {
            stop_keep_clock();
            sink_open_ = open;
#ifndef FD_LPA_FALLS
            lpa_idle_set(false);
#endif
            out_w_.wait(WakeCmd, second_backstop(), cmd_ready);
            continue;
        }
        if (open && lng && lp_gate())
            continue;
        if (quiet && !open)
            pay_owed();
        auto gone = [&]() { return on_live ? live_dead(r->gen) : dead(r->gen); };
        if (quiet && !open && !(r && gone())) {
            sink_open_ = open;
#ifndef FD_LPA_FALLS
            lpa_idle_set(false);
#endif
            out_w_.wait(WakeCmd, second_backstop(), cmd_ready);
            continue;
        }
        if (quiet && (!r || !quiet_left) && (!r || !gone())) {
            quiet_left = 0;
            if constexpr (fd::board::kHybrid) {
                if (mx_.joined && open) {
                    fill = 0;
                    stage_rs_.reset();
                    mx_silence(false);
                    continue;
                }
            }
            fill = 0;
            stage_rs_.reset();
            uint32_t b = lng ? std::min(block, lp_room()) : block;
            if (!b) {
                lp_wait(true, false);
                continue;
            }
            if (pace_due(b))
                continue;
            if (dop)
                std::fill(reinterpret_cast<int32_t*>(outbuf_),
                          reinterpret_cast<int32_t*>(outbuf_) + size_t(b) * info.channels, idle_word());
            else
                memset(outbuf_, 0, size_t(b) * info.channels * out_bytes(info.format));
            write_block(b, true);
            if (lng)
                lp_publish();
            continue;
        }
        if (!r) {
            jack_wait_until = 0;
            if constexpr (fd::board::kHybrid) {
                if (mx_.joined && open) {
                    mx_silence(false);
                    continue;
                }
            }
            if (open && live && !live_eof_.load()) {
                if (!live_wait) {
                    live_under_.fetch_add(1);
                    dly.reseed();
                    dly_post = false;
                    live_publish(live_planned, true);
                    if (debug_.load(std::memory_order_relaxed)) {
                        gap = LiveGap{live_tok, 0, servo_.fill(), live_pipe_now(), fmt.rate};
                        gap_from = written + fill;
                        if constexpr (fd::board::kHybrid)
                            mx_.gap_from = gap_from;
                    }
                }
                live_wait = true;
                silence();
                continue;
            }
            if (warm_feed())
                continue;
            int64_t t0 = open ? mono_ns() : 0;
            sink_open_ = open;
            if (rs_wait && !rs_due)
                rs_settle();
            if (open)
                sink_->waiting(Wait::Starve);
            int64_t held = dl_now();
#ifndef FD_LPA_FALLS
            lpa_idle_set(false);
#endif
            out_w_.wait(WakeCmd | WakeData, open ? backstop(period_ns()) : second_backstop(),
                        [&]() { return cmd_ready() || lane().has_data(); });
            if (open) {
                sink_->waiting(Wait::None);
                empty_ns += mono_ns() - t0;
                dl_hold(held);
                dl_check();
            }
            continue;
        }
        if (on_live)
            prune_range(live_drops, nlive, r->gen);
        else
            prune_range(drops, ndrops, r->gen);
        if (gone()) {
            out_w_.worked();
            took(r, r->frames > consumed ? r->frames - consumed : 0);
            lane().release();
            consumed = 0;
            continue;
        }
        if (!open || at_start) {
            if (warm_feed())
                continue;
            if (held_for(unserved())) {
                if constexpr (fd::board::kHybrid) {
                    if (mx_.joined && open) {
                        mx_silence(false);
                        continue;
                    }
                }
                stop_keep_clock();
                sink_open_ = open;
                int64_t held = dl_now();
#ifndef FD_LPA_FALLS
                lpa_idle_set(false);
#endif
                out_w_.wait(WakeCmd, open && dop_warm ? backstop(period_ns()) : second_backstop(),
                            [&]() { return cmd_ready() || !unserved(); });
                dl_hold(held);
                continue;
            }
            if (!dec_out_.empty())
                continue;
        }
        if constexpr (fd::board::kHybrid) {
            if (r->kind == REC_END && mx_.joined && open) {
                out_w_.worked();
                mx_prep();
                stage_end();
                uint64_t end_at = written + fill;
                if (fill) {
                    mx_prep();
                    memset(work_ + size_t(fill) * info.channels, 0,
                           size_t(block - fill) * info.channels * sizeof(int32_t));
                    if (write_block(block, false))
                        fill = 0;
                    check_lost();
                }
                if (mx_.end_due) {
                    EngineEvent ev;
                    ev.type = EngineEvent::Ended;
                    ev.gen = mx_.end_gen;
                    post(ev);
                }
                mx_.end_due = true;
                mx_.end_at = end_at;
                mx_.end_gen = r->gen;
                user_flush = false;
                ring_.release();
                consumed = 0;
                continue;
            }
        }
        if (r->kind == REC_END) {
            out_w_.worked();
            if (open && lng && lp_drain())
                continue;
            EngineEvent ev;
            ev.type = EngineEvent::Ended;
            ev.gen = r->gen;
            if (!drain_close()) {
                check_lost();
                continue;
            }
            user_flush = false;
            bool live_end = r->track == kLiveTrack;
            lane().release();
            consumed = 0;
            if (!live_end) {
                post(ev);
            } else {
                live_from = 0;
                on_live = false;
            }
            continue;
        }
        bool want_live = (r->fmt.pad & kLiveFlag) != 0;
        if (warm_due) {
            warm_due = false;
            bool join = open && want_live == live && joinable(fmt, r->fmt);
            if (join)
                arm_fade();
            if (open && debug_.load(std::memory_order_relaxed)) {
                warm_r = mono_ns() - warm_t;
                warm_log = join;
                if (!join)
                    warm_line(false);
            }
        }
        if (open && lng && !joinable(fmt, r->fmt) && lp_drain())
            continue;
        if (open && want_live == live && !live && !joinable(fmt, r->fmt)) {
            SinkInfo si = info;
            if constexpr (fd::board::kHybrid)
                if (mx_.joined)
                    mx_prep();
            stage_end();
            if (fill && !write_block(fill, blk_bypass))
                continue;
            fill = 0;
            if (stuck)
                continue;
            int64_t t0 = debug_.load(std::memory_order_relaxed) ? mono_ns() : 0;
            uint32_t next = sink_->down_ratio(r->fmt);
            PcmFormat o = r->fmt;
            o.rate = r->fmt.rate / next;
            bool kept_rate = !lng && (ratio > 1 || next > 1) && o.rate == orate &&
                             std::max<uint32_t>(2, r->fmt.channels) == info.channels;
            if (!dop && !(r->fmt.pad & kDopFlag) && (kept_rate || sink_->retune(o, si))) {
                fmt = r->fmt;
                memcpy(rec_eqb, r->eqb, sizeof rec_eqb);
                if constexpr (fd::board::kHybrid)
                    memcpy(mx_.eqb, r->eqb_mix, sizeof mx_.eqb);
                ratio = next;
                orate = o.rate;
                stage_rs_.setup(fmt.rate, orate);
                if (t0)
                    timed(EngineEvent::Retuned, t0, mono_ns());
                info = si;
                sink_period_ns_.store(uint32_t(lp_period_ns()), std::memory_order_relaxed);
                anchored = false;
                block = std::max(1u, std::min(info.period ? info.period : 1024u, kMaxBlock));
                ra_t = ra_over = 0;
                hist_head = hist_count = 0;
                eq_reset(eqst);
                pre_cur = -1;
                blk_tube = r->tube;
                xf_restart();
                tb_restart();
                wd_restart();
                select_row();
                ramp_step();
                user_flush = false;
                if (!dec_out_.empty() || (at_start && unserved()))
                    continue;
            } else {
                if (!drain_close(user_flush && !dop && rate_drop_.load(std::memory_order_relaxed))) {
                    check_lost();
                    continue;
                }
                reopen_from = drain_end;
                continue;
            }
        } else if (open && (want_live != live || !joinable(fmt, r->fmt))) {
            if constexpr (fd::board::kHybrid)
                if (mx_.joined)
                    mx_prep();
            if (!drain_close()) {
                check_lost();
                continue;
            }
            reopen_from = drain_end;
            continue;
        }
        if constexpr (fd::board::kHybrid) {
            if (mx_.pcm_live && open && !want_live) {
                EngineEvent ev;
                ev.type = EngineEvent::Opened;
                ev.at_us = Engine::clock_ns(CLOCK_MONOTONIC) / 1000;
                ev.gen = r->gen;
                ev.track = r->track;
                ev.fmt = r->fmt;
                ev.sink = info;
                post(ev);
                mx_.pcm_live = false;
            }
        }
        user_flush = false;
        if (!open && dac_gated()) {
            stop_keep_clock();
            sink_open_ = open;
#ifndef FD_LPA_FALLS
            lpa_idle_set(false);
#endif
            out_w_.wait(WakeCmd, second_backstop(), cmd_ready);
            continue;
        }
        if (!open)
            take_eq();
        if (!open && jack_gone() && sink_->next_dac()) {
            if (jack_wait()) {
                stop_keep_clock();
                sink_open_ = open;
#ifndef FD_LPA_FALLS
                lpa_idle_set(false);
#endif
                out_w_.wait_deadline(WakeCmd, jack_wait_until, jack_ready);
                continue;
            }
            sink_lost(jack_why(), r);
            continue;
        }
        jack_wait_until = 0;
        if (t_mix && !t_from)
            t_from = mono_ns();
        if (!open && t_due && !(r->fmt.pad & kLiveFlag) && mono_ns() < t_due) {
            sink_open_ = open;
#ifndef FD_LPA_FALLS
            lpa_idle_set(false);
#endif
            out_w_.wait_deadline(WakeCmd, t_due, cmd_ready);
            continue;
        }
        if (!open && t_wait && !(r->fmt.pad & kLiveFlag) && !sink_->node_free()) {
            keep_step();
            continue;
        }
        if (!open) {
            if (!open_stream(r))
                continue;
            if (!dec_out_.empty() || unserved())
                continue;
        }
        bool eqb_moved = false;
        for (int o = 0; o < kEqOuts; o++)
            eqb_moved |= rec_eqb[o] != r->eqb[o];
        if constexpr (fd::board::kHybrid)
            for (int o = 0; o < kEqOuts; o++)
                eqb_moved |= mx_.eqb[o] != r->eqb_mix[o];
        if (eqb_moved) {
            memcpy(rec_eqb, r->eqb, sizeof rec_eqb);
            if constexpr (fd::board::kHybrid)
                memcpy(mx_.eqb, r->eqb_mix, sizeof mx_.eqb);
            select_row();
        }
        if (r->gen != last_gen && lng && nb == kMaxBounds) {
            advance_to(lp_est());
            if (nb == kMaxBounds) {
                uint64_t e = lp_est();
                uint64_t ahead = bounds[0].pos > e ? bounds[0].pos - e : 0;
                sink_open_ = open;
                lp_publish();
                int64_t until = backstop(int64_t(ahead * 1000000000 / std::max(1u, orate)) + 1000000);
                if (jack_grace_.load(std::memory_order_acquire)) {
                    int64_t left = grace_end - Engine::clock_ns(CLOCK_MONOTONIC);
                    if (left > 0)
                        until = std::min(until, mono_ns() + left);
                }
#ifndef FD_LPA_FALLS
                lpa_idle_set(false);
#endif
                out_w_.wait(WakeCmd, until, cmd_ready);
                continue;
            }
        }
        if (want_live) {
            at_start = false;
        } else if (r->gen != last_gen) {
            if (nb == kMaxBounds) {
                memmove(&bounds[0], &bounds[1], sizeof(Bound) * (kMaxBounds - 1));
                nb--;
            }
            int32_t held = stage_rs_.held();
            uint32_t made = held > 0 ? (uint32_t(held) + ratio - 1) / ratio : 0;
            bounds[nb++] = Bound{written + fill + made, r->start_frame + uint64_t(consumed) * r->speed / kStretchUnity,
                                 r->gen, r->track, r->fmt, r->stream, r->speed, r->fresh != 0, ratio,
                                 uint32_t(int64_t(made) * ratio - held)};
            last_gen = r->gen;
            written_gen_ = r->gen;
            at_start = false;
        }
        uint32_t n = std::min(block - fill, r->frames - consumed);
        uint32_t ch = info.channels;
        const uint8_t* src = rec_payload(r) + size_t(consumed) * frame_bytes(r->fmt);
        if (live) {
            uint32_t ring_frames = live_frames();
            if (live_wait) {
                uint32_t want = live_paced ? live_t : live_t + block;
                if (ring_frames < want && !live_eof_.load()) {
                    if (written) {
                        silence();
                        continue;
                    }
                    sink_open_ = open;
                    sink_->waiting(Wait::Live);
                    int64_t held = dl_now();
#ifndef FD_LPA_FALLS
                    lpa_idle_set(false);
#endif
                    out_w_.wait(WakeCmd | WakeData, backstop(period_ns()), [&]() {
                        return cmd_ready() || live_eof_.load() || live_frames() >= want;
                    });
                    sink_->waiting(Wait::None);
                    dl_hold(held);
                    continue;
                }
                if (!live_paced) {
                    uint32_t d = live_splices_.load();
                    if (d != splices_seen) {
                        splices_seen = d;
                        live_trim_.fetch_add(live_skip(0));
                        continue;
                    }
                }
                live_wait = false;
                if (gap.rate) {
                    gap.frames = uint32_t(written - gap_from);
                    if (live_gaps_.push(gap))
                        note_event();
                    gap.rate = 0;
                }
                while (written < prime_to && !stuck)
                    silence();
                if (!live_paced) {
                    live_trim_.fetch_add(live_skip(live_start ? live_cap : live_t));
                    if (live_start)
                        settle_to = written + uint64_t(fmt.rate) * kLiveSettleMs / 1000;
                    live_start = false;
                    continue;
                }
            }
            out_w_.worked();
            copy_work(src, r->fmt, n, live_in_, ch);
            uint32_t used = 0;
            fill += live_rs_.run(live_in_, n, work_ + size_t(fill) * ch, block - fill, &used);
            consumed += used;
            took(r, used);
            if (consumed >= r->frames) {
                live_ring_.release();
                consumed = 0;
            }
            if (fill == block) {
                fill = 0;
                bool settled = settle_to && written >= settle_to;
                uint32_t over = live_frames() + live_pipe_.load();
                bool cap = !live_paced && !settle_to && over > live_cap;
                bool trim = cap || (!live_paced && settled && over > live_t + block);
                if (ramp_in)
                    ramp(true);
                ramp_in = false;
                if (trim)
                    ramp(false);
                write_block(block, false);
                if (stuck)
                    continue;
                if (check_lost())
                    continue;
                if (settled)
                    settle_to = 0;
                if (!live_paced)
                    splices_seen = live_splices_.load();
                if (trim) {
                    uint32_t cut = live_skip(live_t);
                    ramp_in = true;
                    dly.reseed();
                    if (!cap) {
                        live_trim_.fetch_add(cut);
                        continue;
                    }
                    live_cap_trim_.fetch_add(1);
                    if (!cap_logged)
                        fprintf(stderr, "funeos: live ring past %u frames, trimmed %u to %u\n", live_cap, cut, live_t);
                    cap_logged = true;
                    continue;
                }
                int32_t e = live_paced ? 0 : servo_.update(ring_frames, block, !settle_to);
                live_rs_.set_drift(e);
                live_drift_ = e;
                live_fill_ = ring_frames;
                uint32_t delay = 0;
                timespec ts{};
                sink_->position(delay, ts);
                bool seed = dly.seeding();
                live_publish(dly.update(ring_frames + delay + live_rs_.buffered() + live_pipe_.load(), block),
                             seed && dly_post);
                if (seed)
                    dly_post = false;
            }
            continue;
        }
        out_w_.worked();
        bool want_bypass = dop || (ratio == 1 && row == nullptr && pre_cur < 0 && r->gain_q == kUnityGain &&
                                   !xf_needed() && !wd_needed() && !tb_needed());
        if constexpr (fd::board::kHybrid)
            if (!dop && (mx_.joined || mx_.have || mx_.lim != kUnityGain || mx_.l_ramp_in))
                want_bypass = false;
        int tb_drive = tube_want_.load(std::memory_order_relaxed);
        bool tb_split = !want_bypass && !blk_bypass && tb_slot() >= 0 &&
                        tube_rung(tb_drive, r->tube) != tube_rung(tb_drive, blk_tube);
        if (fill && (want_bypass != blk_bypass || tb_split)) {
            if (lng) {
                uint32_t b = std::min(fill, lp_room());
                if (b)
                    write_part(b);
                if (fill) {
                    lp_wait(true, false);
                    continue;
                }
            } else {
                if constexpr (fd::board::kHybrid)
                    if (mx_.joined)
                        mx_prep();
                if (!write_block(fill, blk_bypass))
                    continue;
                fill = 0;
            }
            n = std::min(block, r->frames - consumed);
        }
        if (fill == 0) {
            blk_bypass = want_bypass;
            blk_tube = r->tube;
        }
        if (ratio > 1) {
            uint32_t h = stage_rs_.taps() / 2;
            n = 0;
            while (fill < block && consumed + n < r->frames) {
                int64_t need = int64_t(ratio) * (block - fill - 1) + h + 1 - stage_rs_.held();
                uint32_t room = 0;
                int32_t* w = stage_rs_.window(room);
                uint32_t left = std::min(std::min(room, kStageChunk), r->frames - consumed - n);
                uint32_t m = uint32_t(std::min<int64_t>(std::max<int64_t>(need, 0), left));
                copy_work(src + size_t(n) * frame_bytes(r->fmt), r->fmt, m, w, ch);
                if (r->gain_q != kUnityGain)
                    gain_run(r->gain_q, w, m * ch);
                uint32_t made = stage_rs_.commit(m, work_ + size_t(fill) * ch, block - fill);
                fill += made;
                n += m;
                if (!m && !made)
                    break;
            }
        } else if (blk_bypass) {
            copy_out(src, r->fmt, n, outbuf_ + size_t(fill) * ch * out_bytes(info.format), info.format, ch);
            fill += n;
        } else {
            copy_work(src, r->fmt, n, work_ + size_t(fill) * ch, ch);
            if (r->gain_q != kUnityGain)
                gain_run(r->gain_q, work_ + size_t(fill) * ch, n * ch);
            fill += n;
        }
        consumed += n;
        took(r, n);
        if (lng)
            tr_rec = Engine::clock_ns(CLOCK_MONOTONIC);
        if (consumed >= r->frames) {
            ring_.release();
            consumed = 0;
        }
        if (fill == block) {
            uint32_t b = lng ? std::min(fill, lp_room()) : fill;
            if constexpr (fd::board::kHybrid) {
                bool mixed = mx_.joined;
                if (!b || (!mixed && (start_due(b) || pace_due(b))))
                    continue;
                if (mixed)
                    mx_prep();
            } else if (!b || start_due(b) || pace_due(b)) {
                continue;
            }
            write_part(b);
            if (lng)
                lp_publish();
            check_lost();
        }
    }

    pay_owed();
    if (open)
        dac_close(false);
    if (retire_pending)
        retired_.push(retire_pending);
    sink_->bind_recover(nullptr, nullptr);
}

}
