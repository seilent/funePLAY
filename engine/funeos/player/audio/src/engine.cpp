#include "engine.h"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <link.h>
#include <memory>
#include <new>
#include <optional>
#include <pthread.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <utility>
#include "../../core/crashpath.h"
#include "../../lib/util.h"
#include "decoder.h"
#include "seekidx.h"
#include "thread.h"

extern "C" {
extern char __rt_start[] __attribute__((weak));
extern char __rt_end[] __attribute__((weak));
extern char __nolock_start[] __attribute__((weak));
extern char __nolock_end[] __attribute__((weak));
}

namespace fa {

namespace {

constexpr uint32_t kChunkBytes = 32 * 1024;
constexpr uint64_t kStartMarginMs = 130;
constexpr int64_t kSettlePollNs = 5000000;
constexpr long kFadeStepUs = 1000;
constexpr int kMixPriority = 5;
constexpr double kPi = 3.14159265358979323846;
constexpr uint32_t kXfadeEofMs = 5;
constexpr int64_t kSinkCushionNs = 93000000;
constexpr uint64_t kStallMarkMs = 300;
constexpr uint64_t kUnstallMs = 5000;
constexpr int64_t kPrimeHead = 64 * 1024;
constexpr int64_t kGateSlack = 64 * 1024;
constexpr bool kLiveThread = fd::board::kBtCleared || fd::board::kUsbDac;

class FnWaiter : public StreamWaiter {
public:
    FnWaiter(std::function<bool(StreamSource&, int64_t, int64_t)> fn, std::function<bool()> stop)
        : fn_(std::move(fn)), stop_(std::move(stop))
    {
    }
    bool wait(StreamSource& s, int64_t off, int64_t n) override { return fn_(s, off, n); }
    bool stop() override { return stop_(); }

private:
    std::function<bool(StreamSource&, int64_t, int64_t)> fn_;
    std::function<bool()> stop_;
};

struct LockPass {
    bool lock = true;
    size_t bytes = 0;
    int err = 0;
    const char* what = nullptr;
    size_t size = 0;
    bool null = false;
};

void lock_range(LockPass& p, const char* what, const void* lo, const void* hi)
{
    uintptr_t page = uintptr_t(sysconf(_SC_PAGESIZE));
    uintptr_t a = uintptr_t(lo) & ~(page - 1);
    uintptr_t b = (uintptr_t(hi) + page - 1) & ~(page - 1);
    if (b <= a)
        return;
    if (!p.lock) {
        munlock(reinterpret_cast<void*>(a), b - a);
    } else if (mlock(reinterpret_cast<void*>(a), b - a) == 0) {
        p.bytes += b - a;
    } else if (!p.err) {
        p.err = errno;
        p.what = what;
        p.size = b - a;
    }
}

void lock_range(LockPass& p, const char* what, const void* lo, size_t n)
{
    if (lo) {
        lock_range(p, what, lo, static_cast<const char*>(lo) + n);
    } else if (p.lock) {
        p.null = true;
        if (!p.err) {
            p.err = ENOMEM;
            p.what = what;
            p.size = n;
        }
    }
}

int lock_writable(dl_phdr_info* info, size_t, void* data)
{
    LockPass& pass = *static_cast<LockPass*>(data);
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr)& p = info->dlpi_phdr[i];
        if (p.p_type != PT_LOAD || !(p.p_flags & PF_W))
            continue;
        const char* lo = reinterpret_cast<const char*>(info->dlpi_addr + p.p_vaddr);
        const char* hi = lo + p.p_memsz;
        uintptr_t cut = uintptr_t(__nolock_start), cut_end = uintptr_t(__nolock_end);
        if (cut && cut_end > cut && cut >= uintptr_t(lo) && cut_end <= uintptr_t(hi)) {
            lock_range(pass, "data", lo, __nolock_start);
            lock_range(pass, "data", __nolock_end, hi);
            continue;
        }
        lock_range(pass, "data", lo, hi);
    }
    return 1;
}

inline double live_cost(uint32_t rate)
{
    const fd::board::EqCost& c = fd::board::kEqCost;
    constexpr uint32_t top = 96000;
    constexpr double at = 44100;
    auto taps = [](uint32_t in, uint32_t out) {
        return double(std::min(kRsMaxTaps, std::max(kRsTaps, (kRsTaps * in / out + 7) & ~7u)));
    };
    double servo = c.pipe[0] * std::min(rate, top) / at;
    double stage = rate == top ? 0 : c.pipe[1] * taps(top, rate) * rate / (taps(top, 44100) * at);
    return c.phone + (servo + stage);
}

}

void xfade_mix(uint8_t* b, const uint8_t* a, uint32_t frames, const PcmFormat& f, double theta, double step,
               int32_t gain_a, int32_t gain_b)
{
    uint32_t n = frames * f.channels;
    int shift = f.bytes == 2 ? 0 : std::max(0, 31 - std::max(16, std::min(32, int(f.bits))));
    double unit = double(int64_t(1) << shift);
    double hi = f.bytes == 2 ? 32767 : double((int64_t(1) << (31 - shift)) - 1), lo = -hi - 1;
    double c = std::cos(theta), s = std::sin(theta);
    double cd = std::cos(step), sd = std::sin(step);
    double ga = double(gain_a) / kXfadeGain, gb = double(gain_b) / kXfadeGain;
    int16_t* b16 = reinterpret_cast<int16_t*>(b);
    int32_t* b32 = reinterpret_cast<int32_t*>(b);
    const int16_t* a16 = reinterpret_cast<const int16_t*>(a);
    const int32_t* a32 = reinterpret_cast<const int32_t*>(a);
    for (uint32_t i = 0; i < n; i++) {
        if (i && i % f.channels == 0) {
            double c2 = c * cd - s * sd;
            s = s * cd + c * sd;
            c = c2;
        }
        double wa = c * ga, wb = s * gb;
        if (f.bytes == 2) {
            double v = std::floor(a16[i] * wa + b16[i] * wb + 0.5);
            b16[i] = int16_t(std::max(lo, std::min(hi, v)));
        } else {
            double v = std::floor((a32[i] * wa + b32[i] * wb) / unit + 0.5);
            b32[i] = int32_t(int64_t(std::max(lo, std::min(hi, v))) * int64_t(unit));
        }
    }
}

Engine::Engine(Sink* sink, Mixer* mixer) : sink_(sink), mixer_(mixer)
{
    work_ = new int32_t[kMaxBlock * 2];
    outbuf_ = new uint8_t[kMaxBlock * 2 * 4];
    hist_ = new uint8_t[kHistFrames * 2 * 4];
    hist_in_ = new int32_t[kHistFrames * 2];
    stats_ = new StreamStat[kMaxStreams];
    live_in_ = new int32_t[kMaxBlock * 2];
    live_buf_ = new uint8_t[kChunkBytes + 64];
    x_buf_ = new (std::nothrow) uint8_t[kChunkBytes];
    for (int p = 0; p < kXfeedPresets; p++)
        for (int r = 0; r < kEqRates; r++)
            xfeed_design(kXfeedPreset[p], kEqRateList[r], xf_table_[p][r]);
    for (int l = 0; l < kTubeLevels; l++)
        for (int r = 0; r < kEqRates; r++)
            tube_coef(l, kEqRateList[r], tb_coef_[l][r]);
    for (int o = 0; o < kEqOuts; o++)
        for (int r = 0; r < kEqRates; r++)
            for (int c = 0; c < kDsdClasses; c++)
                eq_budget_[o][r][c] = int8_t(eq_budget(EqOut(o) == EqOut::Pipe, kEqRateList[r], c, 0));
    if constexpr (fd::board::kHybrid)
        for (int r = 0; r < kEqRates; r++)
            for (int c = 0; c < kDsdClasses; c++)
                eq_live_[r][c] = int8_t(eq_budget(false, kEqRateList[r], c, live_cost(kEqRateList[r])));
    ring_.set_wakers(&out_w_, &dec_w_);
    live_ring_.set_wakers(&out_w_, &live_w_);
    ev_fd_ = fd::plat::wake_open();
    if (!out_w_.ok() || !dec_w_.ok() || !mix_w_.ok() || !prime_w_.ok() || (kLiveThread && !live_w_.ok()) ||
        !fd::plat::wake_ok(ev_fd_))
        fprintf(stderr, "funeos: engine eventfd: %s, the engine does not start\n", strerror(errno));
}

Engine::~Engine()
{
    stop();
    if (mix_held_)
        pthread_join(mix_thread_, nullptr);
    if (szc_fd_ >= 0)
        close(szc_fd_);
    EqSet* e;
    while (retired_.pop(e))
        delete e;
    for (int i = 0; i < kEqOuts; i++) {
        delete eq_next_[i].exchange(nullptr);
        delete eq_out_[i];
        eq_out_[i] = nullptr;
    }
    DecodeCmd c;
    while (dec_cmds_.pop(c)) {
        delete c.queue;
        delete c.keys;
    }
    while (Mp3Index* x = take_index())
        delete x;
    cancel_start();
    if (fd::plat::wake_ok(ev_fd_))
        fd::plat::wake_close(ev_fd_);
    delete[] work_;
    delete[] outbuf_;
    delete[] hist_;
    delete[] hist_in_;
    delete[] stats_;
    delete[] live_in_;
    delete[] live_buf_;
    delete[] x_buf_;
    delete[] mix_in_;
    delete[] mix_out_;
}

bool Engine::lock_image(bool lock)
{
    LockPass p;
    p.lock = lock;
    if (__rt_start && uintptr_t(__rt_end) > uintptr_t(__rt_start))
        lock_range(p, "rt", __rt_start, __rt_end);
    size_t rt = p.bytes;
    dl_iterate_phdr(lock_writable, &p);
    lock_range(p, "ring", ring_.data(), size_t(ring_.capacity()));
    lock_range(p, "work", work_, work_ + kMaxBlock * 2);
    lock_range(p, "out", outbuf_, outbuf_ + kMaxBlock * 2 * 4);
    lock_range(p, "hist", hist_, hist_ + kHistFrames * 2 * 4);
    lock_range(p, "hist in", hist_in_, hist_in_ + kHistFrames * 2);
    lock_range(p, "stats", stats_, stats_ + kMaxStreams);
    lock_range(p, "live in", live_in_, live_in_ + kMaxBlock * 2);
    if (live_locked_) {
        lock_range(p, "live ring", live_ring_.data(), live_ring_.capacity());
        lock_range(p, "live resampler", live_rs_.coef(), live_rs_.coef_bytes());
        lock_range(p, "live resampler", live_rs_.buf(), live_rs_.buf_bytes());
        if constexpr (fd::board::kHybrid)
            for (uint32_t i = 1; i <= 2; i++) {
                lock_range(p, "mix converter", conv(i).coef(), conv(i).coef_bytes());
                lock_range(p, "mix converter", conv(i).buf(), conv(i).buf_bytes());
            }
        if constexpr (fd::board::kHybrid) {
            lock_range(p, "mix lane", mix_in_, size_t(kMaxBlock) * 2 * sizeof(int32_t));
            lock_range(p, "mix lane", mix_out_, size_t(kMaxBlock) * 2 * sizeof(int32_t));
        }
    }
    lock_range(p, "stage resampler", stage_rs_.coef(), stage_rs_.coef_bytes());
    lock_range(p, "stage resampler", stage_rs_.buf(), stage_rs_.buf_bytes());
    if (!lock)
        return true;
    rt_bytes_ = rt;
    locked_bytes_ = p.bytes;
    if (!p.err || (!rt_required_ && !p.null))
        return true;
    fprintf(stderr, "funeos: engine lock %s %zu KiB: %s, the engine does not start\n", p.what, p.size >> 10,
            strerror(p.err));
    lock_image(false);
    return false;
}

bool Engine::start(int rt_priority)
{
    if (started_)
        return true;
    if (down_)
        return false;
    if (!ra_.ok() || !xra_.ok() || !x_buf_) {
        fprintf(stderr, "funeos: engine read ahead or crossfade buffer not allocated, the engine does not start\n");
        return false;
    }
    if (!out_w_.ok() || !dec_w_.ok() || !mix_w_.ok() || !prime_w_.ok() || (kLiveThread && !live_w_.ok()) ||
        !fd::plat::wake_ok(ev_fd_))
        return false;
    take_pre(false);
    if (!lock_image(true))
        return false;
    const char* what = "";
    size_t size = 0;
    if (int e = sink_->lock(rt_required_, what, size); e && rt_required_) {
        fprintf(stderr, "funeos: engine lock %s %zu KiB: %s, the engine does not start\n", what, size >> 10,
                strerror(e));
        lock_image(false);
        return false;
    }
    if (mix_held_) {
        pthread_join(mix_thread_, nullptr);
        mix_held_ = false;
    }
    bool dec_made = false, out_made = false;
    auto fail = [&]() {
        quit_ = true;
        rt_clk_on_[0] = rt_clk_on_[1] = false;
        if (out_made) {
            out_w_.wake_all();
            pthread_join(out_thread_, nullptr);
        }
        if (dec_made) {
            dec_w_.wake_all();
            pthread_join(dec_thread_, nullptr);
        }
        if (live_made_) {
            live_w_.wake_all();
            pthread_join(live_thread_, nullptr);
            live_made_ = false;
        }
        stop_prime();
        mix_quit_ = true;
        if (mix_started_) {
            mix_w_.wake_all();
            pthread_join(mix_thread_, nullptr);
        }
        mix_started_ = false;
        lock_image(false);
        return false;
    };
    auto first = [](std::atomic<int>& a) {
        int e;
        while ((e = a.load()) < 0)
            sleep_us(100);
        return e;
    };
    quit_ = false;
    sink_->bind_quit(&quit_);
    uint32_t pv = 0;
    settled_word_.store(mixer_ && mixer_->paths_settled(pv) ? 0x80000000u | (pv & 0x7fffffff) : 0,
                        std::memory_order_release);
    stalled_ = false;
    mix_quit_ = false;
    dop_trim_ = 0;
    dop_stream_trim_ = 0;
    eq_cap_ = 0;
    out_dre_ = mixer_dre();
    out_fs_ = mixer_full_scale();
    out_power_ = mixer_ && mixer_->has_power();
    port_found_ = mixer_ ? mixer_->port_found() : -1;
    if (mixer_) {
        if (fd::board::kDop)
            mixer_->set_dop(false);
        int l = -1, r = -1;
        orig_volume_ = fd::board::kMixerReadback && mixer_->get_volume(l, r) ? std::max(l, r) : kSafeVolume;
        int ce = pthread_create(&mix_thread_, nullptr, mixer_main, this);
        mix_started_ = ce == 0;
        if (ce && rt_required_) {
            fprintf(stderr, "funeos: engine mixer thread: %s, the engine does not start\n", strerror(ce));
            return fail();
        }
        if (mix_started_)
            fd::plat::name_thread(mix_thread_, "fd-mixer");
        if (mix_started_ && rt_priority > kMixPriority) {
            sched_param sp{};
            sp.sched_priority = kMixPriority;
            int e = pthread_setschedparam(mix_thread_, SCHED_FIFO, &sp);
            rt_clk_on_[1] = e == 0 && fd::plat::cpu_clock(mix_thread_, &rt_clk_[1]) == 0;
            if (e && rt_required_) {
                fprintf(stderr, "funeos: engine mixer thread SCHED_FIFO %d: %s, the engine does not start\n",
                        kMixPriority, strerror(e));
                return fail();
            }
        }
    }
    dec_nice_.store(kNoNice, std::memory_order_relaxed);
    dec_first_.store(-1);
    live_first_.store(-1);
    out_stack_.store(-1);
    int pe = pthread_create(&prime_thread_, nullptr, prime_main, this);
    prime_started_ = pe == 0;
    if (pe && rt_required_) {
        fprintf(stderr, "funeos: engine prime thread: %s, the engine does not start\n", strerror(pe));
        return fail();
    }
    if (prime_started_)
        fd::plat::name_thread(prime_thread_, "fd-prime");
    if (pthread_create(&dec_thread_, nullptr, decode_main, this) != 0)
        return fail();
    dec_made = true;
    fd::plat::name_thread(dec_thread_, "fd-decode");
    if (int e = rt_required_ ? first(dec_first_) : 0) {
        fprintf(stderr, "funeos: engine decode nice -5: %s, the engine does not start\n", strerror(e));
        return fail();
    }
    if constexpr (kLiveThread) {
        if (int e = pthread_create(&live_thread_, nullptr, live_main, this)) {
            fprintf(stderr, "funeos: engine live thread: %s, the engine does not start\n", strerror(e));
            return fail();
        }
        live_made_ = true;
        fd::plat::name_thread(live_thread_, "fd-live");
        if (int e = rt_required_ ? first(live_first_) : 0) {
            fprintf(stderr, "funeos: engine live nice -5: %s, the engine does not start\n", strerror(e));
            return fail();
        }
    }
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 256 * 1024);
    rt_ = false;
    bool out_started = false;
    if (rt_priority > 0) {
        sched_param sp{};
        sp.sched_priority = rt_priority;
        int e = 0;
#if defined(__ANDROID_API__) && __ANDROID_API__ < 28
        out_started = pthread_create(&out_thread_, &attr, output_main, this) == 0;
        e = out_started ? pthread_setschedparam(out_thread_, SCHED_FIFO, &sp) : 0;
        rt_ = out_started && e == 0;
#else
        pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
        pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
        pthread_attr_setschedparam(&attr, &sp);
        e = pthread_create(&out_thread_, &attr, output_main, this);
        rt_ = out_started = e == 0;
#endif
        if (e && rt_required_) {
            pthread_attr_destroy(&attr);
            out_made = out_started;
            fprintf(stderr, "funeos: engine output thread SCHED_FIFO %d: %s, the engine does not start\n",
                    rt_priority, strerror(e));
            return fail();
        }
    }
    if (!out_started) {
        pthread_attr_destroy(&attr);
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 256 * 1024);
        if (pthread_create(&out_thread_, &attr, output_main, this) != 0) {
            pthread_attr_destroy(&attr);
            return fail();
        }
    }
    out_made = true;
    pthread_attr_destroy(&attr);
    fd::plat::name_thread(out_thread_, "fd-output");
    if (int e = rt_required_ ? first(out_stack_) : 0) {
        fprintf(stderr, "funeos: engine output stack lock 64 KiB: %s, the engine does not start\n", strerror(e));
        return fail();
    }
    rt_clk_on_[0] = rt_ && fd::plat::cpu_clock(out_thread_, &rt_clk_[0]) == 0;
    if (void (*fn)() = start_fn_.load())
        fn();
    started_ = true;
    take_pre(true);
    return true;
}

void Engine::take_pre(bool wait)
{
    auto move = [wait](auto& from, auto& ring) {
        size_t n = 0;
        while (n < from.size()) {
            if (ring.push(from[n]))
                n++;
            else if (wait)
                sleep_us(1000);
            else
                break;
        }
        from.erase(from.begin(), from.begin() + long(n));
    };
    move(pre_dec_, dec_cmds_);
    move(pre_out_, ui_out_);
    if (wait) {
        dec_w_.wake(WakeCmd);
        out_w_.wake(WakeCmd);
    }
}

void Engine::cancel_start()
{
    if (started_)
        return;
    for (DecodeCmd& c : pre_dec_) {
        delete c.queue;
        delete c.keys;
    }
    pre_dec_.clear();
    pre_out_.clear();
    cmd_seq_ = 0;
    start_seq_ = 0;
    req_seq_.store(req_done_.load(std::memory_order_relaxed), std::memory_order_relaxed);
    down_ = deferred_;
}

void Engine::stop()
{
    if (!started_)
        return;
    rt_clk_on_[0] = rt_clk_on_[1] = false;
    quit_ = true;
    dec_w_.wake_all();
    out_w_.wake_all();
    live_w_.wake_all();
    pthread_join(dec_thread_, nullptr);
    pthread_join(out_thread_, nullptr);
    if (live_made_) {
        pthread_join(live_thread_, nullptr);
        live_made_ = false;
    }
    stop_prime();
    mix_quit_ = true;
    if (mix_started_) {
        mix_w_.wake_all();
        mix_held_ = mix_powering_;
        if (!mix_held_)
            pthread_join(mix_thread_, nullptr);
    }
    mix_started_ = false;
    if (mixer_ && orig_volume_ >= 0 && !mix_held_)
        mixer_->set_volume(orig_volume_ > 0 ? std::min(orig_volume_, kSafeVolume) : kSafeVolume);
    if (mixer_ && fd::board::kDop && !mix_held_)
        mixer_->set_dop(false);
    started_ = false;
}

void Engine::stop_prime()
{
    if (!prime_started_)
        return;
    {
        std::lock_guard<std::mutex> g(prime_mu_);
        prime_next_ = 0;
        prime_want_ = 0;
    }
    prime_cv_.notify_all();
    prime_w_.wake_all();
    pthread_join(prime_thread_, nullptr);
    prime_started_ = false;
    prime_dec_.reset();
    prime_src_.reset();
    prime_busy_ = prime_done_ = 0;
}

void Engine::push_cmd(DecodeCmd c, bool req, bool begin)
{
    bool start = begin || c.type == DecodeCmd::Play || c.type == DecodeCmd::Seek || c.type == DecodeCmd::Reopen;
    if (deferred_ && !started_) {
        if (down_) {
            delete c.queue;
            delete c.keys;
            return;
        }
        auto queued = [](const DecodeCmd& d) {
            return d.type == DecodeCmd::Play || d.type == DecodeCmd::Edit || d.type == DecodeCmd::Extend ||
                   d.type == DecodeCmd::Seek;
        };
        if (c.type == DecodeCmd::Play)
            for (auto it = pre_dec_.begin(); it != pre_dec_.end();) {
                if (!queued(*it)) {
                    ++it;
                    continue;
                }
                delete it->queue;
                delete it->keys;
                it = pre_dec_.erase(it);
                cmd_seq_--;
            }
        auto at = c.type == DecodeCmd::Hold ? std::find_if(pre_dec_.begin(), pre_dec_.end(), queued) : pre_dec_.end();
        if (start)
            c.start = next_start();
        if (req)
            c.req = next_req();
        pre_dec_.insert(at, c);
        cmd_seq_++;
        return;
    }
    if (start)
        c.start = next_start();
    if (req)
        c.req = next_req();
    cmd_seq_++;
    while (!dec_cmds_.push(c))
        sleep_us(1000);
    dec_w_.wake(WakeCmd);
}

uint32_t Engine::next_req()
{
    uint32_t n = req_seq_.load(std::memory_order_relaxed) + 1;
    if (!n)
        n++;
    req_seq_.store(n, std::memory_order_relaxed);
    return n;
}

uint32_t Engine::next_start()
{
    if (!++start_seq_)
        ++start_seq_;
    start_push_ms_ = uint32_t(clock_ns(CLOCK_MONOTONIC) / 1000000);
    return start_seq_;
}

bool Engine::final_end(uint32_t gen) const
{
    return cmd_done_.load(std::memory_order_acquire) == cmd_seq_ && last_end_.load() == gen;
}

bool Engine::stale(uint32_t gen) const
{
    if (!gen)
        return false;
    uint32_t done = req_done_.load(std::memory_order_acquire);
    uint32_t floor = req_floor_.load(std::memory_order_acquire);
    uint32_t seq = req_seq_.load(std::memory_order_relaxed);
    return int32_t(done - seq) < 0 || gen < floor;
}

uint32_t Engine::queued_ahead() const
{
    if (cmd_done_.load(std::memory_order_acquire) != cmd_seq_)
        return UINT32_MAX;
    return ahead_.load();
}

UiGate Engine::ui_rt_ok() const
{
    if (live_on_.load() && !(fd::board::kHybrid && live_cur_.load() == live_mix_tok_.load(std::memory_order_acquire)))
        return UiGate::Floor;
    if (paused_.load())
        return UiGate::Ok;
    uint32_t done = start_done_.load(std::memory_order_acquire);
    if (int32_t(done - start_seq_) < 0)
        return UiGate::Queued;
    uint32_t put = start_put_.load(std::memory_order_acquire);
    uint32_t floor = ui_floor_.load(std::memory_order_acquire);
    uint32_t used = ring_.used_bytes();
    bool idle = !floor && !used;
    if (!idle && int32_t(put - done) < 0)
        return UiGate::Opening;
    uint32_t took = flush_took_.load(std::memory_order_acquire);
    uint32_t sent = flush_sent_.load(std::memory_order_acquire);
    if (!idle && sent != took)
        return UiGate::Restart;
    uint32_t rs = out_rs_.load(std::memory_order_acquire);
    if (!idle && rs >> 16 != (rs & 0xffff))
        return UiGate::Restart;
    if (floor == UINT32_MAX || (floor && used <= floor))
        return UiGate::Floor;
    return UiGate::Ok;
}

uint32_t Engine::start_level(const PcmFormat& f)
{
    uint32_t fb = frame_bytes(f);
    if (!fb || !f.rate)
        return UINT32_MAX;
    uint32_t frames = kChunkBytes / fb;
    uint64_t span = uint64_t(frames) * 1000;
    uint32_t n = 1 + uint32_t((kStartMarginMs * f.rate + span - 1) / span);
    return n * PcmRing::record_size(frames * fb);
}

int32_t Engine::start_full_ms() const
{
    uint32_t at = full_ms_.load(std::memory_order_acquire);
    return at ? int32_t(at - start_push_ms_) : -1;
}

uint32_t Engine::ring_ms() const
{
    uint32_t bps = ring_bps_.load(std::memory_order_relaxed);
    return bps ? uint32_t(uint64_t(ring_.used_bytes()) * 1000 / bps) : 0;
}

int64_t Engine::rt_cpu() const
{
    int64_t sum = 0;
    for (int i = 0; i < 2; i++) {
        timespec t;
        if (!rt_clk_on_[i])
            continue;
        if (clock_gettime(rt_clk_[i], &t) != 0)
            return -int64_t(errno ? errno : EINVAL);
        sum += int64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
    }
    return sum;
}

static std::vector<uint32_t>* copy_keys(const std::vector<uint32_t>* keys)
{
    return keys ? new std::vector<uint32_t>(*keys) : nullptr;
}

void Engine::play(const std::vector<QueueEntry>& queue, uint32_t index, uint64_t frame,
                  const std::vector<uint32_t>* keys, uint32_t rate)
{
    DecodeCmd c{DecodeCmd::Play, new std::vector<QueueEntry>(queue), copy_keys(keys), index, frame, 0, false};
    c.rate = rate;
    push_cmd(c, true);
}

void Engine::edit(const std::vector<QueueEntry>& queue, uint32_t current, const std::vector<uint32_t>* keys,
                  uint64_t frame, uint32_t rate, bool start)
{
    DecodeCmd c{DecodeCmd::Edit, new std::vector<QueueEntry>(queue), copy_keys(keys), current, frame, 0, false};
    c.rate = rate;
    push_cmd(c, false, start);
}

void Engine::extend(const std::vector<QueueEntry>& more, const std::vector<uint32_t>* keys)
{
    push_cmd(DecodeCmd{DecodeCmd::Extend, new std::vector<QueueEntry>(more), copy_keys(keys), 0, 0, 0, false});
}

void Engine::seek(uint64_t frame)
{
    push_cmd(DecodeCmd{DecodeCmd::Seek, nullptr, nullptr, 0, frame, 0, false}, true);
}

void Engine::seek_key(uint64_t frame, uint32_t key, uint32_t rate)
{
    DecodeCmd c{DecodeCmd::Seek, nullptr, nullptr, 0, frame, key, true};
    c.rate = rate;
    push_cmd(c, true);
}

void Engine::hold()
{
    push_cmd(DecodeCmd{DecodeCmd::Hold, nullptr, nullptr, ++hold_req_, 0, 0, false});
}

void Engine::reopen()
{
    push_cmd(DecodeCmd{DecodeCmd::Reopen, nullptr, nullptr, 0, 0, 0, false});
}

uint32_t Engine::live(int fd, const PcmFormat& f, const LiveParams& p, bool mix)
{
    if constexpr (!kLiveThread) {
        ::close(fd);
        return 0;
    }
    mix = fd::board::kHybrid && mix && !p.paced;
    if (!++live_seq_)
        ++live_seq_;
    live_mix_tok_.store(mix ? live_seq_ : 0, std::memory_order_release);
    live_pend_ = live_seq_;
    DecodeCmd c{DecodeCmd::Live, nullptr, nullptr, uint32_t(fd), 0, live_seq_, false};
    c.fmt = f;
    c.fmt.pad = uint8_t((p.paced ? kLivePaced : 0) | (mix ? kLiveMix : 0));
    c.live = p;
    if (!mix) {
        paused_ = false;
        c.order = next_order();
    }
    push_cmd(c);
    return live_seq_;
}

void Engine::live_end(uint32_t token)
{
    push_cmd(DecodeCmd{DecodeCmd::LiveEnd, nullptr, nullptr, 0, 0, token, false});
}

uint32_t Engine::live_owner() const
{
    uint32_t p = live_pend_.load();
    if (p)
        return p;
    return live_on_.load() ? live_cur_.load() : 0;
}

uint32_t Engine::sole_owner() const
{
    uint32_t o = live_owner();
    return o && o == live_mix_tok_.load(std::memory_order_acquire) ? 0 : o;
}

void Engine::set_lane_gain(MixLaneId lane, int32_t q)
{
    (lane == MixLaneId::Live ? gain_live_ : gain_local_).store(std::clamp(q, 0, kUnityGain), std::memory_order_relaxed);
}

void Engine::reroute()
{
    push_out(OutputCmd{OutputCmd::Reroute, 0, 0, false, 0});
}

void Engine::push_out(const OutputCmd& c)
{
    if (deferred_ && !started_) {
        if (!down_) {
            pre_out_.push_back(c);
            pre_out_.back().volume = vol_want_.exchange(-1);
        }
        return;
    }
    OutputCmd q = c;
    q.volume = vol_want_.exchange(-1);
    while (!ui_out_.push(q))
        sleep_us(1000);
    out_w_.wake(WakeCmd);
}

void Engine::post_volume(int v)
{
    int at = int((ui_out_.pushed() + uint32_t(pre_out_.size())) & kVolAt) << kVolAtShift;
    int was = vol_want_.load();
    while (!vol_want_.compare_exchange_weak(was, at | v | (was >= 0 ? was & kVolNow : 0))) {
    }
    if (was < 0)
        out_w_.wake(WakeCmd);
}

void Engine::pause()
{
    paused_ = true;
    OutputCmd c{OutputCmd::Pause, 0, 0, false, 0};
    c.order = next_order();
    push_out(c);
}

void Engine::resume()
{
    paused_ = false;
    resume_seq_.fetch_add(1);
    push_out(OutputCmd{OutputCmd::Resume, 0, 0, false, 0});
}

void Engine::quiet() { push_cmd(DecodeCmd{DecodeCmd::Quiet, nullptr, nullptr, 0, 0, 0, false}); }

void Engine::hold_output(bool on, Hold who)
{
    hold_bits_ = on ? hold_bits_ | (uint8_t)who : hold_bits_ & (uint8_t)~(uint8_t)who;
    bool want = hold_bits_ != 0;
    if (out_hold_.exchange(want) == want)
        return;
    OutputCmd c{want ? OutputCmd::Pause : OutputCmd::Resume, 0, 0, false, (int)++out_req_};
    c.order = next_order();
    push_out(c);
}

void Engine::set_volume(int value, bool known)
{
    int v = std::max(0, std::min(kMaxVolume, value));
    if (!known)
        v = std::min(v, kSafeVolume);
    post_volume(v);
}

void Engine::lower_volume_now(int value)
{
    post_volume(std::max(0, std::min(kMaxVolume, value)) | kVolNow);
}

void Engine::set_dac_cap(int value) { dac_cap_ = std::max(0, std::min(kMaxVolume, value)); }

void Engine::set_filter(int value)
{
    bool nos = fd::board::kNosFilter >= 0 && value == fd::board::kNosFilter;
    if (!nos) {
        filter_want_ = value;
        mix_w_.wake(WakePrefs);
    }
    if (fd::board::kNosFilter >= 0 && nos_want_.exchange(nos ? 1 : 0) < 0)
        out_w_.wake(WakeCmd);
}

void Engine::set_full_scale(int value)
{
    push_out(OutputCmd{OutputCmd::FullScale, 0, 0, false, value});
}

void Engine::set_port(int value)
{
    push_out(OutputCmd{OutputCmd::Port, 0, 0, false, value});
}

void Engine::mute_line(bool on)
{
    if (on)
        line_mute_.store(true);
    push_out(OutputCmd{OutputCmd::LineMute, 0, 0, false, on ? 1 : 0});
}

void Engine::set_balance(int half_db)
{
    balance_want_ = half_db;
    mix_w_.wake(WakePrefs);
}

void Engine::set_jack(bool in)
{
    set_jack(in ? JackRead::In : JackRead::Out);
}

void Engine::set_jack(JackRead r)
{
    if (r == JackRead::Unknown && fd::board::kJackKind == fd::board::JackKind::None)
        r = JackRead::In;
    if (r != JackRead::Unknown) {
        jack_grace_.store(0, std::memory_order_release);
        jack_out_.store(r == JackRead::Out, std::memory_order_release);
    } else if (!jack_known_.load() || jack_out_.load()) {
        jack_out_.store(true, std::memory_order_release);
    } else if (!jack_grace_.load()) {
        if (!++grace_seq_)
            ++grace_seq_;
        jack_grace_.store(grace_seq_, std::memory_order_release);
    }
    jack_known_.store(true, std::memory_order_release);
    out_w_.wake(WakeCmd);
}

void Engine::free_retired()
{
    EqSet* e;
    bool popped = false;
    while (retired_.pop(e)) {
        delete e;
        popped = true;
    }
    if (popped)
        out_w_.wake(WakeCmd);
}

void Engine::set_refill_batch(bool screen_off)
{
    screen_off_ = screen_off;
    dec_w_.wake(WakeCmd);
    if constexpr (fd::board::kMem.prefetch > 0)
        prefetch::screen_off(screen_off);
}

void Engine::set_long_buffer(bool on)
{
    if (!fd::board::kLpaLong)
        return;
#ifdef FD_LPA_FALLS
    if (on)
        long_epoch_.fetch_add(1);
#endif
    long_want_ = on;
    out_w_.wake(WakeCmd);
}

bool Engine::lpa_sample(LpaSample& s) const
{
    uint32_t w[16];
    if (!lpa_words_.load(w))
        return false;
    auto u64 = [&](int i) { return uint64_t(w[i + 1]) << 32 | w[i]; };
    s.on = w[0] & 1;
    s.full = w[0] & 2;
    s.fresh = w[0] & 4;
    s.bound_on = w[0] & 8;
    s.rate = w[1];
    s.steps = w[2];
    s.period = w[3];
    s.boot_ns = int64_t(u64(4));
    s.off_ns = int64_t(u64(6));
    s.step_boot_ns = int64_t(u64(8));
    s.step_hw = u64(10);
    s.written = u64(12);
    s.bound = u64(14);
    return true;
}

bool Engine::lpa_ready() const
{
    LpaSample s;
    if (jack_grace_.load() || !lpa_sample(s) || !s.on || !s.full || !s.fresh)
        return false;
    int64_t off = clock_ns(CLOCK_BOOTTIME) - clock_ns(CLOCK_MONOTONIC);
    return off - s.off_ns <= kLpaWakeJumpNs;
}

#ifndef FD_LPA_FALLS
bool Engine::lpa_idle(bool& idle, bool& deep) const
{
    idle = deep = false;
    uint32_t w[16];
    if (!lpa_words_.load(w))
        return false;
    idle = w[0] & 16;
    deep = w[0] & 32;
    return true;
}

#endif
void Engine::set_eq(EqSet* set, EqOut out)
{
    free_retired();
    delete eq_next_[int(out)].exchange(set);
    if (out == EqOut::Dac)
        dac_gate_.store(false, std::memory_order_release);
    out_w_.wake(WakeCmd);
}

void Engine::gate_dac_eq(bool on)
{
    dac_gate_.store(on, std::memory_order_release);
    if (!on)
        out_w_.wake(WakeCmd);
}

bool Engine::poll(EngineEvent& ev)
{
    free_retired();
#ifdef FD_LPA_FALLS
    uint32_t rb[7];
#else
    uint32_t rb[5];
#endif
    uint32_t seq = rb_words_.load(rb);
    if (seq && seq != rb_done_) {
        rb_done_ = seq;
        DecodeCmd c{DecodeCmd::Seek, nullptr, nullptr, 0, uint64_t(rb[1]) << 32 | rb[0], rb[2], true};
        c.rate = rb[3];
#ifdef FD_LPA_FALLS
        c.gen = rb[5];
#else
        c.gen = rb[4];
#endif
        push_cmd(c);
    }
    return events_dec_.pop(ev) || events_live_.pop(ev) || events_out_.pop(ev);
}

bool output_line(const EngineEvent& ev, char* out, size_t n)
{
    if (ev.type == EngineEvent::Drained)
        snprintf(out, n, "funeos: output: drain %u ms", ev.ms);
    else if (ev.type == EngineEvent::Reopened || ev.type == EngineEvent::Retuned)
        snprintf(out, n, "funeos: output: %s %u/%u %u ms", ev.type == EngineEvent::Reopened ? "reopen" : "retune",
                 ev.fmt.rate, unsigned(ev.fmt.bits), ev.ms);
    else if (ev.type == EngineEvent::LpaDeep)
        snprintf(out, n, "funeos: output: lpa deep after %u ms, %u of %u", ev.ms, ev.token, kLpaRearms);
    else
        return false;
    return true;
}

bool lpa_trace_line(const EngineEvent& ev, char* out, size_t n)
{
    if (ev.type != EngineEvent::LpaTrace)
        return false;
    static const char* const kinds[kTraceKinds] = {"first step", "refused",      "open prepare", "no step",
                                                   "xrun deep",  "xrun shallow", "run ahead",    "poll error",
                                                   "write prepare", "no room"};
    static const char* const states[] = {"open",     "setup",  "prepared",  "running",     "xrun",
                                         "draining", "paused", "suspended", "disconnected"};
    static const char* const steps[] = {"codec or mixer", "open", "other"};
    uint32_t kind = ev.token >> 24;
    int st = int16_t(ev.speed);
    const char* state = st >= 0 && st < int(sizeof states / sizeof states[0]) ? states[st] : "none";
    char wake[40] = "no wake";
    if (ev.at_us >= 0)
        snprintf(wake, sizeof wake, "%lld ms since the wake", (long long)ev.at_us);
    char since[40] = "none";
    if (ev.gen != UINT32_MAX)
        snprintf(since, sizeof since, "%u ms ago", ev.gen);
    int at = snprintf(out, n, "funeos: lpa trace %s %u trip %u: %u Hz %u bit", kind < kTraceKinds ? kinds[kind] : "?",
                      ev.token & 0xffffff, ev.stream, ev.fmt.rate, unsigned(ev.fmt.bits));
    if (at < 0 || size_t(at) >= n)
        return true;
    char* p = out + at;
    size_t left = n - size_t(at);
    uint32_t lo = uint32_t(ev.frame), hi = uint32_t(ev.frame >> 32);
    switch (kind) {
    case TraceFirstStep:
        snprintf(p, left, ", open %u, first step %u ms after the start, %s", ev.gen, ev.ms, ev.fresh ? "cold" : "warm");
        break;
    case TraceRefused:
        snprintf(p, left, ", period %u, %u periods, at %s, errno %u", ev.gen, ev.track,
                 ev.delay < 3 ? steps[ev.delay] : "?", ev.ms);
        break;
    case TraceOpenPrepare:
    case TraceWritePrepare:
        snprintf(p, left, ", errno %u, state %s", ev.ms, state);
        break;
    case TraceNoStep:
        snprintf(p, left,
                 ", %u steps since the open, %u since the wake, last step %u ms ago, %u ms mono, %u queued, "
                 "repeat %u ms, %s, state %s",
                 ev.gen, ev.track, ev.delay, ev.ms, lo, hi, wake, state);
        break;
    case TraceXrunDeep:
    case TraceXrunShallow:
        snprintf(p, left,
                 ", last record %s, %u queued at the last step, %u frames since the open, %u ms since it, "
                 "stalled %u, %s, state %s%s%s",
                 since, ev.track, ev.delay, ev.ms, lo, wake, state, ev.fresh ? ", after a write prepare" : "",
                 ev.parks ? ", ring empty" : "");
        break;
    case TraceAhead: {
        char closed[56] = "no window closed";
        if (ev.gen != UINT32_MAX)
            snprintf(closed, sizeof closed, "window closed %u ms ago by %s", ev.gen, ev.fresh ? "hw" : "time");
        snprintf(p, left, ", trip at %u ms, over %u ms, seek %u ms back, %s, %s", ev.delay, ev.ms, lo, closed, wake);
        break;
    }
    case TracePollError:
        snprintf(p, left, ", in the %s, revents 0x%x, state %s, broken %d", ev.delay ? "write" : "wait", ev.ms, state,
                 ev.fresh ? 1 : 0);
        break;
    case TraceNoRoom:
        snprintf(p, left, ", %u ms waited, %u queued, state %s", ev.ms, lo, state);
        break;
    default:
        break;
    }
    return true;
}

uint32_t Engine::full_gen_probe(FullGenProbe& p) const
{
    for (;;) {
        uint32_t s0 = fg_seq_.load(std::memory_order_acquire);
        uint32_t v[9];
        for (int i = 0; i < 9; i++)
            v[i] = fg_w_[i].load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (s0 != fg_seq_.load(std::memory_order_relaxed) || (s0 & 1))
            continue;
        p.old_fails = v[0];
        p.cur_fails = v[1];
        p.first_ms = v[2];
        p.first_put = v[3];
        p.first_play = v[4];
        p.last_put = v[5];
        p.last_play = v[6];
        p.first_full = (v[7] & 256) != 0;
        p.first_nice = int(v[7] & 255) - 128;
        p.last_full = (v[8] & 256) != 0;
        p.last_nice = int(v[8] & 255) - 128;
        return s0;
    }
}

uint32_t Engine::fade_probe(FadeProbe& p) const
{
    uint32_t w[4];
    uint32_t seq = fade_words_.load(w);
    p.rate = w[0];
    p.written = w[1];
    p.start = w[2];
    p.started = w[3] != UINT32_MAX;
    p.ms = p.started ? w[3] : 0;
    return seq;
}

PlayPos Engine::play_pos() const
{
    for (;;) {
        uint32_t s0 = pos_seq_.load(std::memory_order_acquire);
        uint32_t lo = pos_lo_.load(std::memory_order_relaxed);
        uint32_t hi = pos_hi_.load(std::memory_order_relaxed);
        uint32_t gen = pos_gen_.load(std::memory_order_relaxed);
        uint32_t speed = pos_speed_.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        uint32_t tlo = pos_t_lo_.load(std::memory_order_relaxed);
        uint32_t thi = pos_t_hi_.load(std::memory_order_relaxed);
        uint32_t cap = pos_cap_.load(std::memory_order_relaxed);
        uint32_t rate = pos_rate_.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        uint32_t s1 = pos_seq_.load(std::memory_order_relaxed);
        if (s0 != s1 || (s0 & 1))
            continue;
        uint64_t v = uint64_t(hi) << 32 | lo;
        if (rate) {
            int64_t el = clock_ns(CLOCK_BOOTTIME) - int64_t(uint64_t(thi) << 32 | tlo);
            if (el > 0)
                v += std::min<uint64_t>(cap, uint64_t(el) * rate / 1000000000);
        }
        return PlayPos{v, gen, speed};
    }
}

WaitStats Engine::wait_stats(EngineThread t) const
{
    return t == EngineThread::Output   ? out_w_.stats()
           : t == EngineThread::Decode ? dec_w_.stats()
           : t == EngineThread::Mixer  ? mix_w_.stats()
                                       : live_w_.stats();
}

int64_t Engine::room_backstop(const PcmRing& ring, uint32_t need, uint64_t rate) const
{
    if (paused_.load() || out_hold_.load() || !rate)
        return second_backstop();
    uint32_t cap = ring.capacity();
    uint32_t free_b = cap - std::min(cap, ring.used_bytes());
    uint64_t short_b = need > free_b ? need - free_b : 0;
    uint64_t left = cap > need ? cap - need : 0;
    int64_t to_need = int64_t(short_b * 1000000000ull / rate);
    int64_t cushion = int64_t(left * 1000000000ull / rate) + kSinkCushionNs;
    return backstop(to_need + cushion / 2);
}

int64_t Engine::refill_keep(uint64_t rate, bool raised) const
{
    uint32_t ms = keep_ms_.load(std::memory_order_relaxed);
    int64_t keep = ms ? int64_t(rate) * ms / 1000 : std::min<int64_t>(int64_t(rate), int64_t(ring_.capacity()) * 3 / 4);
    uint32_t up = raised ? raise_ms_.load(std::memory_order_relaxed) : 0;
    if (!up)
        return keep;
    int64_t top = int64_t(ring_.capacity()) - 2 * int64_t(PcmRing::record_size(kChunkBytes));
    return std::max(keep, std::min(int64_t(rate) * up / 1000, top));
}

void Engine::raise_ring(uint32_t ms)
{
    raise_ms_.store(ms, std::memory_order_relaxed);
    dec_w_.wake(WakeCmd);
}

bool Engine::ring_raised() const
{
    uint32_t up = raise_ms_.load(std::memory_order_relaxed), bps = ring_bps_.load(std::memory_order_relaxed);
    if (!up || !bps)
        return true;
    uint64_t chunk = PcmRing::record_size(kChunkBytes);
    uint64_t want = std::min<uint64_t>(uint64_t(bps) * up / 1000, ring_.capacity() - 2 * chunk);
    return uint64_t(ring_.used_bytes()) + chunk >= want;
}

uint32_t Engine::refill_mark(uint64_t rate, bool raised) const
{
    if (!rate)
        return 0;
    int64_t cap = ring_.capacity();
    int64_t lo = 2 * int64_t(PcmRing::record_size(kChunkBytes));
    int64_t keep = refill_keep(rate, raised);
    if (keep > cap - lo)
        return 0;
    return uint32_t(std::clamp(cap - keep, lo, cap / 2));
}

uint32_t Engine::start_high(uint64_t rate, uint32_t speed) const
{
    uint32_t mark = refill_mark(rate, false);
    int64_t keep = refill_keep(rate, false);
    int64_t room = int64_t(ring_.capacity()) - mark - int64_t(PcmRing::record_size(kChunkBytes));
    if (!mark || keep > room)
        return 0;
    return uint32_t(std::min(keep * speed / kStretchUnity, room));
}

void Engine::hold_fill(int64_t until_ns)
{
    uint32_t ms = until_ns > 0 ? uint32_t(until_ns / 1000000) : 0;
    hold_ms_ = until_ns > 0 && !ms ? 1 : ms;
    dec_w_.wake(WakeCmd);
}

std::vector<StreamStat> Engine::streams() const
{
    return std::vector<StreamStat>(stats_, stats_ + nstats_.load());
}

void* Engine::decode_main(void* self)
{
    static_cast<Engine*>(self)->decode_loop();
    return nullptr;
}

void* Engine::prime_main(void* self)
{
    static_cast<Engine*>(self)->prime_loop();
    return nullptr;
}

void* Engine::live_main(void* self)
{
    static_cast<Engine*>(self)->live_loop();
    return nullptr;
}

void Engine::prime_loop()
{
    fd::plat::enter_thread("fd-prime", fd::plat::Role::Prime);
    prime_tid_ = thread_id();
    fd::plat::set_nice(prime_tid_.load(), 10);
    for (;;) {
        uint32_t id;
        std::shared_ptr<StreamSource> src;
        std::string path;
        uint32_t begin_ms;
        bool dop;
        {
            std::unique_lock<std::mutex> lk(prime_mu_);
            prime_cv_.wait(lk, [&]() { return quit_.load() || prime_next_; });
            if (quit_.load())
                return;
            id = prime_next_;
            prime_next_ = 0;
            prime_busy_ = id;
            src = prime_src_;
            path = std::move(prime_path_);
            begin_ms = prime_begin_ms_;
            dop = prime_dop_;
        }
        auto gone = [&]() { return quit_.load() || prime_want_.load() != id; };
        FnWaiter waiter([&](StreamSource& s, int64_t off, int64_t n) {
            for (;;) {
                if (gone())
                    return false;
                if (s.ready_at(off, n) != Ready::Wait)
                    return true;
                s.want_at(off, n, &prime_w_);
                prime_w_.wait(WakeData | WakeCmd, mono_ns() + stream_step_ns(),
                              [&]() { return gone() || s.ready_at(off, n) != Ready::Wait; });
            }
        }, gone);
        std::unique_ptr<Decoder> dec;
        std::string err;
        if (src) {
            src->set_waiter(&waiter);
            primes_.fetch_add(1);
            int64_t head = src->size() >= 0 ? std::min<int64_t>(kPrimeHead, src->size()) : kPrimeHead;
            if (waiter.wait(*src, 0, head)) {
                fd::crash::PathScope at(path.c_str());
                dec = make_decoder(src.get(), err, dop);
                if (!dec && err.empty())
                    err = "open failed";
                if (dec && begin_ms && !dec->seek(uint64_t(begin_ms) * dec->format().rate / 1000)) {
                    dec.reset();
                    err = "seek failed";
                }
                if (dec && gone())
                    dec.reset();
            }
            src->set_waiter(nullptr);
        }
        if (prime_want_.load() != id)
            dec.reset();
        bool keep = false;
        {
            std::lock_guard<std::mutex> g(prime_mu_);
            prime_busy_ = 0;
            if (dec && prime_want_.load() == id) {
                prime_dec_ = std::move(dec);
                prime_done_ = id;
                keep = true;
            } else if (prime_want_.load() == id) {
                prime_done_ = id;
                prime_err_ = std::move(err);
            }
        }
        if (keep)
            primed_.fetch_add(1);
        dec.reset();
        src.reset();
        prime_cv_.notify_all();
        dec_w_.wake(WakeData);
    }
}

void Engine::prime_post(uint32_t id, std::shared_ptr<StreamSource> src, const std::string& path, uint32_t begin_ms,
                        bool dop)
{
    std::unique_ptr<Decoder> old;
    std::string named = path;
    {
        std::lock_guard<std::mutex> g(prime_mu_);
        old = std::move(prime_dec_);
        prime_done_ = 0;
        prime_err_.clear();
        prime_next_ = id;
        prime_want_ = id;
        prime_src_ = std::move(src);
        prime_path_.swap(named);
        prime_begin_ms_ = begin_ms;
        prime_dop_ = dop;
    }
    old.reset();
    prime_cv_.notify_all();
    prime_w_.wake_all();
}

void Engine::prime_cancel()
{
    std::unique_ptr<Decoder> old;
    std::shared_ptr<StreamSource> src;
    {
        std::lock_guard<std::mutex> g(prime_mu_);
        old = std::move(prime_dec_);
        src = std::move(prime_src_);
        prime_done_ = 0;
        prime_err_.clear();
        prime_next_ = 0;
        prime_want_ = 0;
    }
    old.reset();
    prime_w_.wake_all();
}

bool Engine::prime_peek(uint32_t id, PcmFormat& fmt, uint64_t& length, bool& dsd)
{
    std::lock_guard<std::mutex> g(prime_mu_);
    if (prime_done_ != id || !prime_dec_)
        return false;
    fmt = prime_dec_->format();
    length = prime_dec_->length();
    dsd = prime_dec_->dsd();
    return true;
}

std::string Engine::prime_error(uint32_t id)
{
    std::lock_guard<std::mutex> g(prime_mu_);
    return prime_done_ == id && !prime_dec_ ? prime_err_ : std::string();
}

std::unique_ptr<Decoder> Engine::prime_take(uint32_t id)
{
    std::unique_lock<std::mutex> lk(prime_mu_);
    std::unique_ptr<Decoder> d;
    if (prime_done_ == id && prime_dec_)
        d = std::move(prime_dec_);
    prime_want_ = 0;
    prime_done_ = 0;
    prime_err_.clear();
    if (prime_next_ == id)
        prime_next_ = 0;
    prime_src_.reset();
    lk.unlock();
    prime_w_.wake_all();
    lk.lock();
    while (prime_busy_ == id)
        prime_cv_.wait_for(lk, std::chrono::milliseconds(100));
    return d;
}

void* Engine::mixer_main(void* self)
{
    static_cast<Engine*>(self)->mixer_loop();
    return nullptr;
}

void Engine::mixer_loop()
{
    fd::plat::enter_thread("fd-mixer", fd::plat::Role::Mixer);
    mix_tid_ = thread_id();
    int last = -1;
    bool gated = false;
    int filter = -1;
    int balance = 0;
    int trim = 0;
    MixCost mc;
    bool mc_on = false;
    auto w = [&](int v) { return v > 0 ? std::max(1, v - dop_trim_.load()) : 0; };
    auto prefs_moved = [&]() {
        int f = filter_want_.load();
        return (f >= 0 && f != filter) || balance_want_.load() != balance || dop_trim_.load() != trim;
    };
    auto dac_prefs = [&]() {
        int f = filter_want_.load();
        if (f >= 0 && f != filter) {
            mixer_->set_filter(f);
            filter = f;
            mix_w_.worked();
        }
        int b = balance_want_.load();
        int t = dop_trim_.load();
        if (b != balance || t != trim) {
            if (b != balance)
                mixer_->set_balance(b);
            balance = b;
            trim = t;
            if (last > 0)
                mixer_->set_volume(w(last));
            mix_w_.worked();
        }
    };
    auto backlog = [&]() { return mix_req_.load(std::memory_order_acquire) - mix_done_.load() > 1; };
    auto settled = [&]() {
        uint32_t v = 0;
        settled_word_.store(mixer_->paths_settled(v) ? 0x80000000u | (v & 0x7fffffff) : 0, std::memory_order_release);
    };
    auto closing = [&]() {
        int c = mix_last_.load(std::memory_order_relaxed);
        return backlog() && c >> 16 == MixFade && (c & 0xffff) != FadeIn;
    };
    auto fade = [&](int top, bool up) {
        timespec t0;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        for (;;) {
            timespec t;
            clock_gettime(CLOCK_MONOTONIC, &t);
            double ms = double(t.tv_sec - t0.tv_sec) * 1e3 + double(t.tv_nsec - t0.tv_nsec) * 1e-6;
            bool cut = mix_quit_ || backlog();
            if (cut)
                ms = kFadeMs;
            double g = std::min(1.0, ms / kFadeMs);
            if (!up || (cut && closing()))
                g = 1.0 - g;
            int v = g > 0 ? std::max(0, top - int(std::lround(-40.0 * std::log10(g)))) : 0;
            if (v != last) {
                mixer_->set_volume(w(v));
                last = v;
                if (mc_on)
                    ++(up ? mc.in_k : mc.out_k);
            }
            if (ms >= kFadeMs)
                return;
            if (settle_watch_.load(std::memory_order_relaxed))
                settled();
            sleep_us(kFadeStepUs);
        }
    };
    auto mix_op = [](int op, int arg) {
        if (op == MixMute)
            return arg ? MixCost::OpMute : MixCost::OpUnmute;
        if (op == MixDre)
            return MixCost::OpDre;
        if (op == MixPort)
            return MixCost::OpPort;
        if (op == MixVolume)
            return MixCost::OpVol;
        if (op != MixFade)
            return MixCost::OpOther;
        return arg == FadeOut ? MixCost::OpFadeout : arg == FadeIn ? MixCost::OpFadein : MixCost::OpHold;
    };
    auto put_mix = [&]() {
        uint32_t fw[4];
        fade_words_.load(fw);
        mc.rate = fw[0];
        char line[MixCost::kLine];
        if (mc.line(line, sizeof line) > 0)
            fprintf(stderr, "%s", line);
    };
    auto run = [&](int cmd) {
        int op = cmd >> 16;
        int arg = cmd & 0xffff;
        MixCost::Op k = mix_op(op, arg);
        mc_on = debug_.load(std::memory_order_relaxed);
        int64_t c0 = 0, w0 = 0;
        if (mc_on)
            MixCost::begin(c0, w0);
        if (op == MixMute) {
            mixer_->set_mute(arg != 0);
        } else if (op == MixDop) {
            mix_dop_ok_.store(mixer_->set_dop(arg != 0), std::memory_order_relaxed);
        } else if (op == MixDre) {
            mixer_->set_dre(arg != 0);
        } else if (op == MixFullScale) {
            mix_fs_ok_.store(mixer_->set_full_scale(arg), std::memory_order_relaxed);
        } else if (op == MixNos) {
            dac_prefs();
            mixer_->set_nos(arg != 0);
        } else if (op == MixPort) {
            if (!mixer_->set_port(arg) && fd::board::kMixerStrict)
                fprintf(stderr, "funeos: output port %d not set\n", arg);
            if (filter >= 0)
                mixer_->set_filter(filter);
        } else if (op == MixFade && arg == FadeIn) {
            int v = mix_want_.load();
            if (v < 0)
                v = orig_volume_;
            if (gated && v > 0 && !closing())
                fade(v, true);
            gated = false;
        } else if (op == MixSettled) {
            settled();
        } else if (op == MixPower) {
            mix_powering_ = true;
            mix_power_ok_.store(!mix_quit_ && mixer_->power_on(), std::memory_order_relaxed);
            mix_powering_ = false;
        } else if (op == MixSzc) {
            if (szc_fd_ < 0)
                szc_fd_ = open(szc_param_, O_RDONLY | O_CLOEXEC);
            char b[8] = {};
            ssize_t n = szc_fd_ >= 0 ? pread(szc_fd_, b, sizeof b - 1, 0) : -1;
            bool ramp = b[0] == '2' && (b[1] == '\n' || b[1] == 0);
            if (n <= 0)
                fprintf(stderr, "funeos: rate drop: %s unread: %s, the close drains\n", szc_param_,
                        n < 0 ? strerror(errno) : "empty");
            drop_wait_ms_.store(n <= 0 ? -1 : ramp ? ramp_mute_ms_ : pcm_mute_ms_, std::memory_order_relaxed);
        } else if (op == MixFade) {
            if (!gated && last > 0 && arg == FadeOut) {
                fade(last, false);
            } else if (!gated && last != 0) {
                mixer_->set_volume(0);
                last = 0;
            }
            gated = true;
        } else if (!gated) {
            mixer_->set_volume(w(arg));
            last = arg;
        }
        if (mc_on)
            mc.add(k, c0, w0);
        mix_done_.store(mix_done_.load(std::memory_order_relaxed) + 1, std::memory_order_release);
        out_w_.wake(WakeAck);
        mix_w_.worked();
        if (k != MixCost::OpFadein)
            return;
        if (mc_on)
            put_mix();
        mc = MixCost{};
    };
    int cmd = 0;
    while (!mix_quit_) {
        bool watch = settle_watch_.load(std::memory_order_relaxed);
        mix_w_.wait(WakeCmd | WakePrefs, watch ? mono_ns() + kSettlePollNs : second_backstop(), [&]() {
            int v = mix_want_.load();
            return mix_quit_.load() || !mix_q_.empty() || prefs_moved() || (!gated && v >= 0 && v != last);
        });
        mc_on = debug_.load(std::memory_order_relaxed);
        bool moved = mc_on && prefs_moved();
        int64_t c0 = 0, w0 = 0;
        if (moved)
            MixCost::begin(c0, w0);
        dac_prefs();
        if (moved)
            mc.add(MixCost::OpOther, c0, w0);
        while (mix_q_.pop(cmd))
            run(cmd);
        if (settle_watch_.load(std::memory_order_relaxed)) {
            mc_on = debug_.load(std::memory_order_relaxed);
            if (mc_on)
                MixCost::begin(c0, w0);
            settled();
            if (mc_on)
                mc.add(MixCost::OpOther, c0, w0);
        }
        int v = mix_want_.load();
        if (!gated && v >= 0 && v != last) {
            mc_on = debug_.load(std::memory_order_relaxed);
            if (mc_on)
                MixCost::begin(c0, w0);
            mixer_->set_volume(w(v));
            last = v;
            if (mc_on)
                mc.add(MixCost::OpVol, c0, w0);
            mix_w_.worked();
        }
    }
    while (mix_q_.pop(cmd))
        run(cmd);
}

void Engine::decode_loop()
{
    fd::plat::enter_thread("fd-decode", fd::plat::Role::Decode);
    dec_tid_ = thread_id();
    auto renice = [&](int n) {
        int (*fn)(int, int) = nice_fn_.load();
        int e = fn ? fn(dec_tid_.load(), n) : fd::plat::set_nice(dec_tid_.load(), n) == 0 ? 0 : errno;
        if (e == 0)
            dec_nice_.store(n, std::memory_order_relaxed);
        return e;
    };
    int nice = -5;
    int e0 = renice(-5);
    dec_first_.store(e0);
    bool slow_ok = e0 == 0;
    bool refused = false;
    auto set_nice = [&](int n) {
        if (n == -5)
            ui_floor_.store(UINT32_MAX, std::memory_order_release);
        if (!slow_ok || n == nice)
            return;
        int e = renice(n);
        if (e == 0) {
            nice = n;
            refused = false;
            return;
        }
        if (rt_required_) {
            if (!refused)
                fprintf(stderr, "funeos: decode nice %d refused: %s\n", n, strerror(e));
            refused = true;
            return;
        }
        slow_ok = false;
        if (n != -5)
            return;
        if (renice(0) == 0)
            nice = 0;
        fprintf(stderr, "funeos: decode nice -5 failed: %s, decode stays at nice %d\n", strerror(e), nice);
    };
    auto cpu_now = [&]() -> int64_t {
        if (int64_t (*fn)() = cpu_fn_.load())
            return fn();
        timespec t;
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
        return int64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
    };
    StartPace pace;
    int64_t refill_t0 = 0, fg_t0 = 0;
    uint32_t fg_v[9] = {};
    bool fg_open = false;
    uint32_t refill_n = 0;
    uint32_t hold_seen = 0;
    int64_t hold_until = 0;
    bool refill = true;
    uint32_t turn_at = 0;
    uint64_t turn_from = 0;
    std::vector<QueueEntry> queue;
    std::vector<uint32_t> keys;
    std::unique_ptr<Decoder> dec;
    std::optional<fd::crash::PathScope> dec_path;
    std::string dec_named;
    auto name_dec = [&](const std::string* p) {
        dec_path.reset();
        dec_named.clear();
        if (!p)
            return;
        dec_path.emplace(p->c_str());
        dec_named = *p;
    };
    struct FileSlot {
        FileKey key;
        SeekData data;
        uint32_t used = 0;
    } files[2];
    uint32_t file_use = 0;
    SeekData* dec_sd = nullptr;
    std::unique_ptr<Decoder> keep_dec;
    StreamSource* keep_src = nullptr;
    uint32_t keep_key = 0;
    bool prime_after = false;
    uint32_t cur = 0;
    uint32_t gen = 0, gen_stream = 0;
    bool gen_fresh = false;
    int32_t gain_q = kUnityGain;
    int32_t tube_k = kTubeUntagged;
    uint32_t next_gen = 1;
    uint32_t next_live = kLiveGen;
    uint32_t end_gen = 0;
    uint64_t frame = 0;
    Stretch stage;
    uint32_t speed = kStretchUnity;
    uint64_t stage_at = 0;
    bool stage_eof = false;
    int64_t stage_n = 0;
    std::string next_path;
    bool end_pending = false;
    uint32_t floor_gen = 1;
    uint32_t dry = 0, dry_key = 0;
    bool wrote = false;
    uint64_t reach = 0;
    uint32_t put_due = 0, put_gen = 0;
    uint32_t done = 0;
    struct Hist {
        uint32_t gen, track, key;
        uint64_t at;
        uint32_t rate, speed;
        bool dead;
    } hist[32] = {};
    uint32_t hn = 0;
    bool held = false;
    uint32_t held_track = 0;
    uint64_t held_frame = 0;
    uint32_t held_rate = 0;
    bool held_moved = false;
    uint32_t live_tok = 0;
    bool live_last = false, live_mix = false;
    uint32_t live_gen = 0, live_rate = 0;
    uint32_t conv_free = 3, conv_word = 0, conv_tok = 0;
    bool conv_redo = false;
    uint64_t ring_rate = 0;
    ReadAhead* ra = &ra_;
    bool x_used = false;
    ReadAhead* tail_ra = nullptr;
    std::unique_ptr<Decoder> tail;
    bool route_seen = dac_route();
    uint32_t tail_gen = 0;
    uint64_t tail_frame = 0;
    int32_t tail_gain = kUnityGain;
    int32_t tail_tube = kTubeUntagged;
    uint64_t x_len = 0, x_done = 0;
    double x_theta = 0, x_step = 0;
    bool x_eof = false;
    uint8_t x_last[8] = {};
    uint32_t x_skip = 0;
    uint32_t prime_seq = 0, prime_job = 0;
    uint32_t prime_index = 0, prime_begin = 0, prime_key = 0;
    std::string prime_path;
    std::shared_ptr<StreamSource> prime_src;
    bool stalled = false, stall_timeout = false, fresh = false, gap_end = false, gap_due = false, reopen_cur = false,
         parked = false, in_rec = false;
    int64_t stall_t0 = 0;
    uint32_t stall_resume = 0, stall_key = 0, stream_fails = 0;
    struct Pending {
        bool on;
        uint32_t i;
        uint64_t at;
        uint32_t rate;
        bool announce;
    } pending{false, 0, 0, 0, false};

    auto prime_drop = [&]() {
        if (!prime_job)
            return;
        prime_cancel();
        prime_job = 0;
        prime_src.reset();
        prime_path.clear();
    };
    auto free_sources = [&]() {
        keep_dec.reset();
        keep_src = nullptr;
        prime_drop();
        ra_.close_all();
        xra_.close_all();
        next_path.clear();
    };
    auto key_of = [&](uint32_t i) { return i < keys.size() ? keys[i] : i; };
    auto primed_for = [&](uint32_t i) {
        return prime_job && i < queue.size() && prime_path == queue[i].path && prime_begin == queue[i].begin_ms &&
               prime_key == key_of(i);
    };
    auto take = [&](DecodeCmd& c) {
        queue = std::move(*c.queue);
        delete c.queue;
        keys.clear();
        if (c.keys) {
            keys = std::move(*c.keys);
            delete c.keys;
        }
    };
    auto append = [&](DecodeCmd& c) {
        if (keys.empty() && c.keys)
            for (uint32_t i = 0; i < queue.size(); i++)
                keys.push_back(i);
        queue.insert(queue.end(), c.queue->begin(), c.queue->end());
        if (c.keys)
            keys.insert(keys.end(), c.keys->begin(), c.keys->end());
        delete c.queue;
        delete c.keys;
    };
    auto drop = [&](uint32_t lo, uint32_t hi, bool flush, int value = 0, bool unquiet = false) {
        OutputCmd c{OutputCmd::Drop, lo, hi, flush, value};
        c.unquiet = unquiet;
        bool lane = fd::board::kHybrid && live_tok && live_mix;
        if (lane)
            c.value |= DropLocal;
        if (flush && !lane) {
            c.live_lo = kLiveGen;
            c.live_hi = next_live;
        }
        if (flush)
            flush_sent_.store(flush_sent_.load(std::memory_order_relaxed) + 1, std::memory_order_release);
        bool pushed = false;
        while (!(pushed = dec_out_.push(c)) && !quit_)
            sleep_us(1000);
        if (flush && !pushed)
            flush_sent_.store(flush_sent_.load(std::memory_order_relaxed) - 1, std::memory_order_release);
        out_w_.wake(WakeCmd);
    };
    auto cmd_ready = [&]() { return !dec_cmds_.empty() || quit_.load(); };
    auto conv_due = [&]() {
        if constexpr (fd::board::kHybrid) {
            bool moved = conv_redo || live_tok != conv_tok || mix_word_.load(std::memory_order_acquire) != conv_word;
            return live_tok && live_mix && (!conv_retire_.empty() || ((conv_free & 3) && moved));
        }
        return false;
    };
    auto conv_pass = [&]() {
        if constexpr (fd::board::kHybrid) {
            uint32_t i = 0;
            while (conv_retire_.pop(i)) {
                uint32_t k = i & ~kConvEnded;
                if (k < 1 || k > 2)
                    continue;
                conv_free |= 1u << (k - 1);
                conv_state_[k - 1].store(0, std::memory_order_relaxed);
                if (!(i & kConvEnded) && conv_tag_[k - 1].token == conv_tok && conv_tag_[k - 1].word == conv_word)
                    conv_redo = true;
            }
            if (!live_tok || !live_mix)
                return;
            uint32_t w = mix_word_.load(std::memory_order_acquire);
            if (w == conv_word && live_tok == conv_tok && !conv_redo)
                return;
            uint32_t code = w >> 24, out = code && code <= uint32_t(kEqRates) ? kEqRateList[code - 1] : 0;
            if (out && out != live_rate && !(conv_free & 3))
                return;
            conv_word = w;
            conv_tok = live_tok;
            conv_redo = false;
            if (!out || out == live_rate)
                return;
            uint32_t k = conv_free & 1 ? 1 : 2;
            int64_t t0 = mono_ns();
            if (!conv(k).setup(live_rate, out)) {
                fprintf(stderr, "funeos: mix converter %u to %u Hz does not fit, the phone lane stays silent\n",
                        live_rate, out);
                return;
            }
            conv_tag_[k - 1] = ConvTag{live_tok, live_rate, w};
            conv_free &= ~(1u << (k - 1));
            conv_state_[k - 1].store(1, std::memory_order_relaxed);
            uint32_t old = conv_slot_.exchange(k, std::memory_order_acq_rel);
            if (old >= 1 && old <= 2) {
                conv_free |= 1u << (old - 1);
                conv_state_[old - 1].store(0, std::memory_order_relaxed);
            }
            out_w_.wake(WakeCmd);
            if (debug_.load(std::memory_order_relaxed)) {
                uint32_t n[3] = {};
                for (int j = 0; j < 2; j++)
                    n[std::min<uint32_t>(2, conv_state_[j].load(std::memory_order_relaxed))]++;
                fprintf(stderr,
                        "funeos: mix converter %u to %u Hz for live %u in %lld us, free %u published %u active %u\n",
                        live_rate, out, live_tok, (long long)((mono_ns() - t0) / 1000), n[0], n[1], n[2]);
            }
        }
    };
    auto idle_wait = [&]() {
        conv_pass();
        dec_w_.wait(WakeCmd, second_backstop(), [&]() { return cmd_ready() || conv_due(); });
    };
    auto room_wait = [&](uint32_t need, uint64_t rate, bool batch) {
        conv_pass();
        ring_.want_room(need);
        int64_t until = room_backstop(ring_, need, rate);
        if (stalled)
            until = std::min(until, mono_ns() + stream_step_ns());
        dec_w_.wait(WakeCmd | WakeRoom, until,
                    [&]() { return cmd_ready() || conv_due() || batch_on() != batch || ring_.has_room(need); });
        ring_.want_room(0);
    };
    double eqb_load = -1;
    uint32_t eqb_rate = 0;
    int eqb_cls = 0;
    int8_t eqb[kEqOuts] = {};
    int8_t eqb_mix[kEqOuts] = {};
    auto set_eqb = [&](RecHeader* r, double load) {
        int cls = dsd_class(r->fmt);
        if (load != eqb_load || r->fmt.rate != eqb_rate || cls != eqb_cls) {
            eqb_load = load;
            eqb_rate = r->fmt.rate;
            eqb_cls = cls;
            for (int o = 0; o < kEqOuts; o++)
                eqb[o] = load > 0 ? int8_t(eq_budget(EqOut(o) == EqOut::Pipe, eqb_rate, eqb_cls, load)) : -1;
            if constexpr (fd::board::kHybrid) {
                double mix = load + live_cost(eqb_rate);
                for (int o = 0; o < kEqOuts; o++)
                    eqb_mix[o] = int8_t(eq_budget(EqOut(o) == EqOut::Pipe, eqb_rate, eqb_cls, mix));
            }
        }
        memcpy(r->eqb, eqb, sizeof eqb);
        if constexpr (fd::board::kHybrid)
            memcpy(r->eqb_mix, eqb_mix, sizeof eqb_mix);
    };
    auto put = [&](RecHeader* r) {
        if (r->frames) {
            uint64_t rb = uint64_t(r->fmt.rate) * frame_bytes(r->fmt);
            if (rb != ring_rate) {
                turn_at = ring_.head();
                turn_from = ring_rate;
                ring_bps_.store(uint32_t(std::min<uint64_t>(rb, UINT32_MAX)), std::memory_order_relaxed);
            }
            ring_rate = rb;
        }
        ring_.commit(r);
        if (r->kind == REC_DATA)
            ring_put_ += r->frames * frame_bytes(r->fmt);
        if (!wrote && r->kind == REC_DATA && r->frames && !(r->fmt.pad & kLiveFlag)) {
            reach += r->frames;
            uint64_t need = uint64_t(sink_period_ns_.load(std::memory_order_relaxed)) * r->fmt.rate;
            if (reach >= (need + 999999999) / 1000000000) {
                dry = 0;
                wrote = true;
            }
        }
        if (put_due && r->kind == REC_DATA && r->frames && !(r->fmt.pad & kLiveFlag) &&
            int32_t(r->gen - put_gen) >= 0) {
            ui_floor_.store(slow_ok ? start_level(r->fmt) : UINT32_MAX, std::memory_order_release);
            start_put_.store(put_due, std::memory_order_release);
            put_due = 0;
        }
        if (void (*fn)(const RecHeader&) = record_fn_.load())
            fn(*r);
        dec_w_.worked();
    };
    auto ring_ms = [&]() -> uint64_t { return ring_rate ? uint64_t(ring_.used_bytes()) * 1000 / ring_rate : 0; };
    auto push_dec_out = [&](OutputCmd::Type t) {
        OutputCmd c{t, 0, 0, false, 0};
        while (!dec_out_.push(c) && !quit_)
            sleep_us(1000);
        out_w_.wake(WakeCmd);
    };
    bool quieted = false;
    auto event = [&](EngineEvent::Type t, uint32_t track, bool parks = false) {
        EngineEvent ev;
        ev.type = t;
        ev.track = track;
        ev.token = floor_gen;
        ev.delay = dry;
        ev.stream = dry_key;
        ev.parks = parks;
        events_dec_.push(ev);
        note_event();
    };
    auto live_ended = [&](uint32_t token, LiveEnd why, int err) {
        EngineEvent ev;
        ev.type = EngineEvent::LiveEnded;
        ev.track = kLiveTrack;
        ev.token = token;
        ev.delay = uint32_t(why);
        ev.ms = uint32_t(err);
        events_dec_.push(ev);
        note_event();
    };
    auto unstall = [&]() {
        if (!stalled)
            return;
        stalled = false;
        stalled_ = false;
        stall_timeout = false;
        push_dec_out(OutputCmd::Unstall);
        event(EngineEvent::BufferingEnd, stall_key);
    };
    auto write_gap = [&]() {
        RecHeader* r = ring_.reserve(0);
        if (!r)
            return false;
        r->kind = REC_END;
        r->gen = next_gen++;
        r->track = stall_key;
        r->fmt = PcmFormat{};
        r->frames = 0;
        memset(r->eqb, -1, sizeof r->eqb);
        if constexpr (fd::board::kHybrid)
            memset(r->eqb_mix, -1, sizeof r->eqb_mix);
        r->start_frame = 0;
        r->stream = 0;
        r->fresh = 0;
        r->speed = kStretchUnity;
        put(r);
        if (dec) {
            gen = next_gen++;
            hist[hn++ % 32] = Hist{gen, cur, key_of(cur), frame, dec->format().rate,
                                   cur < queue.size() ? queue[cur].speed : kStretchUnity, false};
        }
        return true;
    };
    auto stall_tick = [&]() {
        int64_t now = mono_ns();
        if (!stalled) {
            if (ring_.used_bytes() && ring_ms() >= kStallMarkMs)
                return;
            if (fd::board::kLpaLong && ring_ms() + lpa_ms() >= kStallMarkMs)
                return;
            if (fresh) {
                if (!gap_end && !in_rec)
                    gap_end = write_gap();
                if ((!gap_end && !in_rec) || ring_.used_bytes())
                    return;
            }
            stalled = true;
            stalled_ = true;
            stalls_.fetch_add(1);
            push_dec_out(OutputCmd::Stall);
            event(EngineEvent::Buffering, stall_key);
            stall_t0 = now;
            stall_timeout = false;
            stall_resume = resume_seq_.load();
            return;
        }
        if (stall_timeout) {
            if (resume_seq_.load() != stall_resume && !paused_.load()) {
                stall_timeout = false;
                stall_t0 = now;
                stall_resume = resume_seq_.load();
                event(EngineEvent::Buffering, stall_key);
            }
            return;
        }
        if (paused_.load()) {
            stall_t0 = now;
            return;
        }
        if (now - stall_t0 >= int64_t(stall_ms_.load()) * 1000000) {
            stall_timeout = true;
            stall_resume = resume_seq_.load();
            event(EngineEvent::StallTimeout, stall_key);
        }
    };
    auto stall_room = [&]() -> uint32_t {
        uint64_t mark = (kStallMarkMs * ring_rate + 999) / 1000;
        uint32_t used = ring_.used_bytes();
        if (stalled || !ring_rate || !used || used < mark)
            return 0;
        return ring_.capacity() - uint32_t(mark) + 1;
    };
    auto stream_wait = [&](auto ready) {
        conv_pass();
        uint32_t room = stall_room();
        ring_.want_room(room);
        dec_w_.wait(WakeCmd | WakeData | WakeRoom, mono_ns() + stream_step_ns(),
                    [&]() { return ready() || conv_due() || (room && ring_.has_room(room)); });
        ring_.want_room(0);
    };
    FnWaiter dwait([&](StreamSource& src, int64_t off, int64_t n) {
        for (;;) {
            if (cmd_ready())
                return false;
            if (src.ready_at(off, n) != Ready::Wait)
                return true;
            stall_tick();
            src.want_at(off, n, &dec_w_);
            stream_wait([&]() { return cmd_ready() || src.ready_at(off, n) != Ready::Wait; });
        }
    }, cmd_ready);
    auto fg_publish = [&]() {
        uint32_t s = fg_seq_.load(std::memory_order_relaxed);
        fg_seq_.store(s + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        for (int i = 0; i < 9; i++)
            fg_w_[i].store(fg_v[i], std::memory_order_relaxed);
        fg_seq_.store(s + 2, std::memory_order_release);
    };
    auto flush_all = [&](bool track = false, bool unquiet = false) {
        gap_end = false;
        gap_due = false;
        refill = true;
        refill_t0 = 0;
        full_ms_.store(0, std::memory_order_relaxed);
        set_nice(-5);
        pace.arm(slow_ok && start_on_.load());
        drop(0, next_gen, true, track ? DropTrack : 0, unquiet);
        unstall();
        floor_gen = next_gen;
        req_floor_.store(floor_gen, std::memory_order_release);
        if (fg_open && (fg_v[0] || fg_v[1]))
            fg_publish();
        fg_open = true;
        fg_t0 = mono_ns();
        std::fill(fg_v, fg_v + 9, 0u);
        dry = 0;
        end_pending = false;
        end_gen = 0;
        live_last = false;
        stage.reset();
        stage_eof = false;
    };
    auto written = [&]() {
        uint32_t w = written_gen_.load();
        return w >= floor_gen ? w : 0;
    };
    auto find_hist = [&](uint32_t g) -> Hist* {
        for (Hist& h : hist)
            if (h.gen == g && g)
                return &h;
        return nullptr;
    };
    auto latest_with_key = [&](uint32_t key, uint32_t upto) {
        uint32_t best = 0;
        for (const Hist& h : hist)
            if (h.gen >= floor_gen && h.gen <= upto && h.key == key && h.gen > best)
                best = h.gen;
        return best;
    };
    auto live_stop = [&](bool drain) {
        uint32_t tok = std::exchange(live_tok, 0u);
        live_mix = false;
        if (!tok)
            return 0u;
        LiveCmd e{LiveCmd::End};
        e.token = tok;
        e.drain = drain;
        while (!live_cmds_.push(e) && !quit_)
            sleep_us(1000);
        live_w_.wake(WakeCmd);
        auto acked = [&]() { return quit_.load() || live_end_ack_.load(std::memory_order_acquire) == tok; };
        while (!acked())
            dec_w_.wait(WakeAck, second_backstop(), acked);
        return live_gone_.load(std::memory_order_acquire) == tok ? 0u : tok;
    };
    auto start_live = [&](DecodeCmd& c) {
        bool mix = fd::board::kHybrid && (c.fmt.pad & kLiveMix);
        uint32_t was = live_tok, was_gen = live_gen;
        bool was_mix = was && live_mix;
        live_stop(false);
        if (!mix || (was && !was_mix)) {
            dec.reset();
            free_sources();
            pending.on = false;
            reopen_cur = false;
            flush_all(false, std::exchange(quieted, false));
            pace.arm(false);
            if (held)
                held_track = UINT32_MAX;
        }
        int fd = int(c.index);
        if (!mix)
            set_nice(-5);
        if (void (*fn)() = live_fn_.load())
            fn();
        live_drops_ = 0;
        live_splices_ = 0;
        live_in_fb_ = uint32_t(c.fmt.channels) * c.fmt.bytes;
        live_fill_ = 0;
        live_pipe_ = 0;
        if (!live_locked_) {
            int64_t t0 = mono_ns();
            live_rs_.alloc();
            live_ring_.alloc();
            LockPass p;
            lock_range(p, "live ring", live_ring_.data(), live_ring_.capacity());
            lock_range(p, "live resampler", live_rs_.coef(), live_rs_.coef_bytes());
            lock_range(p, "live resampler", live_rs_.buf(), live_rs_.buf_bytes());
            if constexpr (fd::board::kHybrid) {
                if (live_rs_.coef() && live_rs_.buf())
                    live_rs_.setup_servo(c.fmt.rate);
                if (!mix_in_)
                    mix_in_ = new (std::nothrow) int32_t[kMaxBlock * 2];
                if (!mix_out_)
                    mix_out_ = new (std::nothrow) int32_t[kMaxBlock * 2];
                for (uint32_t i = 1; i <= 2; i++) {
                    conv(i).alloc();
                    lock_range(p, "mix converter", conv(i).coef(), conv(i).coef_bytes());
                    lock_range(p, "mix converter", conv(i).buf(), conv(i).buf_bytes());
                }
                lock_range(p, "mix lane", mix_in_, size_t(kMaxBlock) * 2 * sizeof(int32_t));
                lock_range(p, "mix lane", mix_out_, size_t(kMaxBlock) * 2 * sizeof(int32_t));
            }
            live_locked_ = !p.err || (!rt_required_ && !p.null);
            if (!live_locked_) {
                fprintf(stderr, "funeos: engine lock %s %zu KiB: %s, the live stream ends\n", p.what, p.size >> 10,
                        strerror(p.err));
                ::close(fd);
                live_eof_ = true;
                out_w_.wake(WakeCmd);
                uint32_t pend = c.key;
                live_pend_.compare_exchange_strong(pend, 0);
                live_ended(c.key, LiveEnd::Lock, p.err);
                if (void (*fn)() = live_end_fn_.load())
                    fn();
                return;
            }
            if (debug_.load(std::memory_order_relaxed))
                fprintf(stderr, "funeos: live ring and resampler reserved, locked %zu KiB in %lld us\n", p.bytes >> 10,
                        (long long)((mono_ns() - t0) / 1000));
        }
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
        live_fd_ = fd;
        LiveCmd s{LiveCmd::Start};
        s.fd = fd;
        s.token = c.key;
        s.gen = next_live++;
        s.end_gen = next_live++;
        s.fmt = c.fmt;
        s.live = c.live;
        OutputCmd go{OutputCmd::Resume, s.gen, c.key, false, mix ? kResumeMix : 0};
        go.order = mix ? 0 : c.order;
        go.live = c.live;
        if (mix && was_mix) {
            go.live_lo = was_gen;
            go.live_hi = was_gen + 2;
        }
        while (!dec_out_.push(go) && !quit_)
            sleep_us(1000);
        out_w_.wake(WakeCmd);
        live_eof_ = false;
        live_cur_ = c.key;
        live_on_ = true;
        while (!live_cmds_.push(s) && !quit_)
            sleep_us(1000);
        live_w_.wake(WakeCmd);
        live_tok = c.key;
        live_mix = mix;
        live_gen = s.gen;
        live_rate = c.fmt.rate;
        if (!mix)
            live_last = true;
        uint32_t pend = c.key;
        live_pend_.compare_exchange_strong(pend, 0);
    };
    auto joins = [&](uint32_t i) {
        return i + 1 < queue.size() && queue[i].end_ms && queue[i + 1].path == queue[i].path &&
               queue[i + 1].begin_ms == queue[i].end_ms;
    };
    auto at_ms = [&](uint32_t ms) { return dec ? uint64_t(ms) * dec->format().rate / 1000 : 0; };
    auto in_dec = [&](uint64_t at, uint32_t rate) {
        uint32_t to = dec ? dec->format().rate : 0;
        return rate && to && rate != to ? at * to / rate : at;
    };
    auto in_len = [&](uint32_t i, uint64_t at) {
        if (!dec || i >= queue.size())
            return at;
        uint64_t len = dec->length(), lo = at_ms(queue[i].begin_ms);
        uint64_t hi = queue[i].end_ms ? at_ms(queue[i].end_ms) : len;
        if (len && hi > len)
            hi = len;
        return hi > lo && at >= hi - lo ? hi - 1 - lo : at;
    };
    auto dry_up = [&](uint32_t key) {
        if (!dry++)
            dry_key = key;
    };
    auto stage_open = [&](uint32_t i, uint64_t at) {
        speed = dec && stage.open(dec->format(), queue[i].speed) ? queue[i].speed : kStretchUnity;
        stage_at = at;
        stage_eof = false;
    };
    auto begin_track = [&](uint32_t i, uint64_t at, bool announced) {
        pace.end_track();
        wrote = false;
        reach = at;
        cur = i;
        gen = next_gen++;
        StreamSource* bs = ra->current_stream();
        gen_stream = bs ? bs->stream_id() : 0;
        gen_fresh = announced;
        gain_q = queue[i].gain ? db_to_q(queue[i].gain / 100.0) : kUnityGain;
        tube_k = queue[i].tube;
        hist[hn++ % 32] = Hist{gen, cur, key_of(cur), at, dec ? dec->format().rate : 0, queue[i].speed, false};
        frame = at;
        stall_key = key_of(i);
        stage_open(i, at);
    };
    auto slot_for = [&](ReadAhead* r, const QueueEntry& e) -> SeekData* {
        FileKey k;
        if (!r->current_id(k.size, k.mtime))
            return nullptr;
        k.path = e.path;
        FileSlot* hit = nullptr;
        for (FileSlot& f : files)
            if (f.key == k)
                hit = &f;
        if (!hit) {
            for (FileSlot& f : files)
                if (&f.data != dec_sd && (!hit || f.used < hit->used))
                    hit = &f;
            *hit = FileSlot{};
            hit->key = k;
            hit->data.mp3.key = k;
        }
        hit->used = ++file_use;
        if (e.index && e.index->key == k && e.index->frames > hit->data.mp3.frames) {
            hit->data.mp3 = *e.index;
            hit->data.mp3_posted = hit->data.mp3.frames;
        }
        return &hit->data;
    };
    auto post_index = [&](SeekData* sd, uint32_t i) {
        if (!sd || i >= queue.size() || !queue[i].exact || sd->mp3.frames <= sd->mp3_posted)
            return;
        Mp3Index* x = new Mp3Index(sd->mp3);
        if (!built_.push(x)) {
            delete x;
            return;
        }
        sd->mp3_posted = sd->mp3.frames;
        note_event();
    };
    auto prepare_next = [&](uint32_t i, StreamSource* replaces = nullptr) {
        next_path.clear();
        if (i + 1 >= queue.size() || joins(i)) {
            prime_drop();
            return;
        }
        const QueueEntry& e = queue[i + 1];
        if ((stream_held(e.path) && !primed_for(i + 1)) || stream_gone(e.path)) {
            prime_drop();
            return;
        }
        if (stream_claimed(e.path)) {
            if (primed_for(i + 1)) {
                prime_index = i + 1;
                return;
            }
            prime_drop();
            ra->open_next(e.path);
            std::shared_ptr<StreamSource> src = open_stream(e.path, replaces);
            if (!src)
                return;
            prime_job = ++prime_seq ? prime_seq : ++prime_seq;
            prime_path = e.path;
            prime_begin = e.begin_ms;
            prime_key = key_of(i + 1);
            prime_src = src;
            prime_index = i + 1;
            prime_post(prime_job, src, e.path, e.begin_ms, dop_.load());
            return;
        }
        prime_drop();
        if (ra->open_next(e.path))
            next_path = e.path;
    };
    auto preload_next = [&]() { prepare_next(cur); };
    auto park = [&](uint32_t i) {
        unstall();
        dec.reset();
        free_sources();
        stream_fails = 0;
        cur = i;
        gap_due = true;
        parked = true;
        event(EngineEvent::Parked, key_of(i));
    };
    auto drop_tail = [&]() {
        if (!tail)
            return;
        tail.reset();
        tail_ra->close_all();
        tail_ra = nullptr;
        fading_ = false;
        prime_after = false;
        if (StreamSource* c = ra->current_stream())
            c->set_role(StreamRole::Current);
    };
    auto range_len = [&](const Decoder& d, const QueueEntry& e) {
        uint64_t rate = d.format().rate;
        uint64_t lo = uint64_t(e.begin_ms) * rate / 1000;
        uint64_t hi = e.end_ms ? uint64_t(e.end_ms) * rate / 1000 : d.length();
        return hi > lo ? hi - lo : uint64_t(0);
    };
    auto start_fade = [&](uint64_t len) {
        const QueueEntry& e = queue[cur + 1];
        ReadAhead* o = nullptr;
        std::unique_ptr<Decoder> d;
        SeekData* fade_sd = nullptr;
        if (stream_held(e.path) || stream_gone(e.path))
            return false;
        if (stream_claimed(e.path)) {
            PcmFormat pf;
            uint64_t plen = 0;
            bool pdsd = false;
            if (!primed_for(cur + 1))
                return false;
            if (!prime_peek(prime_job, pf, plen, pdsd)) {
                std::string why = prime_error(prime_job);
                if (!why.empty())
                    fprintf(stderr, "funeos: fade %s: %s, no fade\n", e.path.c_str(), why.c_str());
                return false;
            }
            uint64_t lo = uint64_t(e.begin_ms) * pf.rate / 1000;
            uint64_t hi = e.end_ms ? uint64_t(e.end_ms) * pf.rate / 1000 : plen;
            if (pdsd || !joinable(pf, dec->format()) || hi <= lo || hi - lo < 2 * len)
                return false;
            o = ra == &ra_ ? &xra_ : &ra_;
            x_used = true;
            std::shared_ptr<StreamSource> src = std::move(prime_src);
            d = prime_take(prime_job);
            prime_job = 0;
            prime_path.clear();
            o->adopt_current(e.path, src);
            if (!d) {
                o->close_all();
                return false;
            }
            if (!d->route(!next_dac())) {
                fprintf(stderr, "funeos: fade %s: %s, no fade\n", e.path.c_str(), d->error().c_str());
                d.reset();
                o->close_all();
                return false;
            }
            src->set_waiter(&dwait);
        }
        if (!d) {
            dec->fade_out();
            fd::crash::PathScope at(e.path.c_str());
            o = ra == &ra_ ? &xra_ : &ra_;
            x_used = true;
            std::string err;
            if (o->open_current(e.path)) {
                fade_sd = slot_for(o, e);
                d = make_decoder(o->current(), err, dop_.load(), fade_sd, e.exact);
            }
            if (d && !d->route(!next_dac())) {
                err = d->error();
                d.reset();
            }
            if (!d && !err.empty())
                fprintf(stderr, "funeos: fade %s: %s, no fade\n", e.path.c_str(), err.c_str());
            if (d && e.begin_ms && !d->seek(uint64_t(e.begin_ms) * d->format().rate / 1000))
                d.reset();
        }
        if (!d || d->dsd() || !joinable(d->format(), dec->format()) || range_len(*d, e) < 2 * len) {
            d.reset();
            dec->fade_back();
            o->close_all();
            return false;
        }
        tail = std::move(dec);
        tail_ra = ra;
        tail_gen = gen;
        tail_frame = frame;
        tail_gain = gain_q;
        tail_tube = tube_k;
        dec = std::move(d);
        dec_sd = fade_sd;
        ra = o;
        name_dec(&ra->current_path());
        x_len = len;
        x_done = 0;
        x_step = kPi / 2 / double(len);
        x_theta = x_step / 2;
        x_eof = false;
        memset(x_last, 0, sizeof x_last);
        fading_ = true;
        if (StreamSource* f = tail_ra->current_stream())
            f->set_role(StreamRole::Fade);
        if (StreamSource* f = ra->current_stream())
            f->set_role(StreamRole::FadeIn);
        begin_track(cur + 1, 0, true);
        post_index(dec_sd, cur);
        event(EngineEvent::Decoding, key_of(cur));
        bool budget = false;
        for (ReadAhead* r : {tail_ra, ra})
            if (StreamSource* f = r->current_stream())
                budget = budget || f->budgeted();
        if (budget && cur + 1 < queue.size() && stream_claimed(queue[cur + 1].path))
            prime_after = true;
        else
            preload_next();
        return true;
    };
    auto end_fade = [&]() {
        bool p = prime_after;
        drop_tail();
        if (p)
            preload_next();
    };
    auto mix_tail = [&](uint8_t* p, uint32_t n, const PcmFormat& f) {
        uint32_t fb = frame_bytes(f);
        uint32_t got = 0;
        bool ended = false;
        while (!x_eof && got < n) {
            int64_t m = tail->read(x_buf_ + size_t(got) * fb, n - got);
            if (m == kReadAgain)
                continue;
            if (m <= 0) {
                if (m < 0)
                    fprintf(stderr, "funeos: fade %s: %s, fade cut\n", tail_ra->current_path().c_str(),
                            tail->error().empty() ? "read failed" : tail->error().c_str());
                x_eof = ended = true;
                break;
            }
            got += uint32_t(m);
        }
        if (got)
            memcpy(x_last, x_buf_ + size_t(got - 1) * fb, fb);
        for (uint32_t i = got; i < n; i++)
            memcpy(x_buf_ + size_t(i) * fb, x_last, fb);
        uint32_t at = 0;
        auto run = [&](uint32_t m) {
            xfade_mix(p + size_t(at) * fb, x_buf_ + size_t(at) * fb, m, f, x_theta, x_step, tail_gain, gain_q);
            x_theta += double(m) * x_step;
            at += m;
        };
        if (ended) {
            run(got);
            uint64_t e = x_done + got;
            x_len = std::min<uint64_t>(x_len, e + std::max<uint64_t>(1, uint64_t(f.rate) * kXfadeEofMs / 1000));
            x_step = (kPi / 2 - x_theta) / double(x_len - e);
        }
        run(uint32_t(std::min<uint64_t>(n - at, x_len > x_done + at ? x_len - x_done - at : 0)));
        if (at < n) {
            x_theta = kPi / 2;
            x_step = 0;
            run(n - at);
        }
        x_done += n;
        if (x_done >= x_len)
            end_fade();
    };
    auto tail_holds = [&]() {
        StreamSource* ts = tail ? tail_ra->current_stream() : nullptr;
        if (!ts || x_eof || ts->full())
            return true;
        int64_t sz = ts->size();
        uint64_t tl = tail->length();
        int64_t left_b = tl && sz > 0 ? int64_t((x_len - x_done) * uint64_t(sz) / tl) : 0;
        return ts->ready(left_b) != Ready::Wait;
    };
    auto open_track = [&](uint32_t i, uint64_t at, uint32_t at_rate, bool announce) {
        drop_tail();
        if (dec && ra->current_stream() && ra->current_stream()->timed()) {
            keep_dec = std::move(dec);
            keep_src = ra->current_stream();
            keep_key = key_of(cur);
        }
        dec.reset();
        pending.on = false;
        reopen_cur = false;
        parked = false;
        if (x_used && !xfade_ms_.load()) {
            if (keep_src && keep_src == xra_.current_stream()) {
                keep_dec.reset();
                keep_src = nullptr;
            }
            if (ra == &xra_) {
                ra = &ra_;
                next_path.clear();
            }
            xra_.trim();
            x_used = false;
        }
        auto failed = [&](bool stream) {
            if (!stream) {
                stream_fails = 0;
                return false;
            }
            if (stream_fails) {
                park(i);
                return true;
            }
            stream_fails = 1;
            return false;
        };
        while (i < queue.size()) {
            const std::string& p = queue[i].path;
            if (stream_gone(p)) {
                dry_up(key_of(i));
                event(EngineEvent::ReadFailed, key_of(i));
                stream_fails = 0;
                i++;
                announce = true;
                continue;
            }
            bool stream = stream_claimed(p);
            std::unique_ptr<Decoder> handed;
            bool ok;
            StreamSource* now_src = ra->current_stream();
            bool reuse = keep_dec && now_src && now_src == keep_src && now_src->timed() &&
                         now_src->ready(1) != Ready::Changed && ra->current_path() == p && !primed_for(i);
            if (!reuse)
                keep_dec.reset();
            if (reuse) {
                now_src->clear_abort();
                ok = true;
            } else if (stream && primed_for(i)) {
                std::shared_ptr<StreamSource> src = std::move(prime_src);
                handed = prime_take(prime_job);
                prime_job = 0;
                prime_path.clear();
                ok = src != nullptr;
                if (ok)
                    ra->adopt_current(p, std::move(src));
            } else {
                ok = (ra->has_next() && next_path == p) ? ra->rotate() : ra->open_current(p, !announce);
            }
            prepare_next(i);
            if (!ok) {
                dry_up(key_of(i));
                event(EngineEvent::ReadFailed, key_of(i), stream && stream_fails);
                if (failed(stream))
                    return;
                i++;
                announce = true;
                continue;
            }
            StreamSource* cs = ra->current_stream();
            if (cs)
                cs->set_waiter(&dwait);
            stall_key = key_of(i);
            fresh = cs != nullptr && !(reuse && keep_key == key_of(i));
            gap_end = false;
            std::string err;
            bool primed = handed != nullptr;
            SeekData* sd = primed || reuse ? nullptr : slot_for(ra, queue[i]);
            name_dec(&p);
            dec = primed  ? std::move(handed)
                  : reuse ? std::move(keep_dec)
                          : make_decoder(ra->current(), err, dop_.load(), sd, queue[i].exact);
            if (dec && !dec->route(!next_dac())) {
                err = dec->error();
                dec.reset();
            }
            dec_sd = sd;
            auto stop_here = [&]() {
                if (dec && cs && cs->timed()) {
                    keep_dec = std::move(dec);
                    keep_src = cs;
                    keep_key = key_of(i);
                }
                dec.reset();
                cur = i;
                pending = Pending{true, i, at, at_rate, announce};
            };
            if ((!dec && cs && cs->aborted()) || (reuse && cmd_ready())) {
                stop_here();
                return;
            }
            uint64_t want = in_len(i, in_dec(at, at_rate));
            uint64_t to = at_ms(queue[i].begin_ms) + want;
            if (dec && (to || reuse) && !(primed && !want) && !dec->seek(to)) {
                if (cs && cs->aborted()) {
                    stop_here();
                    return;
                }
                bool other = reuse && dec->error() == kTimedChanged;
                dec.reset();
                if (other)
                    continue;
                err = "seek failed";
            }
            if (!dec) {
                fprintf(stderr, "funeos: decode %s: %s\n", fd::bt_masked(p).c_str(), err.c_str());
                dry_up(key_of(i));
                event(EngineEvent::DecodeFailed, key_of(i), stream && stream_fails);
                if (failed(stream))
                    return;
                i++;
                at = 0;
                at_rate = 0;
                announce = true;
                continue;
            }
            begin_track(i, want, announce);
            post_index(sd, i);
            if (announce)
                event(EngineEvent::Decoding, key_of(i));
            return;
        }
        name_dec(nullptr);
        free_sources();
        cur = i;
        end_pending = true;
    };

    while (!quit_) {
        if (live_tok && live_gone_.load(std::memory_order_acquire) == live_tok) {
            live_tok = 0;
            live_mix = false;
        }
        conv_pass();
        DecodeCmd c;
        while (dec_cmds_.pop(c)) {
            dec_w_.worked();
            done++;
            last_end_ = 0;
            if (c.type == DecodeCmd::Live) {
                if (!(fd::board::kHybrid && (c.fmt.pad & kLiveMix)))
                    drop_tail();
                start_live(c);
                continue;
            }
            if (c.type == DecodeCmd::LiveEnd) {
                uint32_t t = live_tok && c.key == live_tok ? live_stop(true) : 0;
                if (t)
                    live_ended(t, LiveEnd::Command, 0);
                continue;
            }
            if (c.type == DecodeCmd::Quiet) {
                push_dec_out(OutputCmd::Quiet);
                quieted = true;
                continue;
            }
            if (c.type == DecodeCmd::Edit)
                dry = 0;
            bool sole = live_tok && !live_mix;
            if (sole && c.type == DecodeCmd::Play) {
                uint32_t t = live_stop(false);
                flush_all(false, std::exchange(quieted, false));
                if (t)
                    live_ended(t, LiveEnd::Command, 0);
            }
            if (sole && c.type == DecodeCmd::Edit) {
                take(c);
                cur = c.index;
                continue;
            }
            if (sole && c.type == DecodeCmd::Extend) {
                append(c);
                continue;
            }
            bool skipped = false;
            if (c.type == DecodeCmd::Hold) {
                if (!held) {
                    PlayPos p = play_pos();
                    Hist* h = p.gen >= floor_gen ? find_hist(p.gen) : nullptr;
                    Hist* g = find_hist(gen);
                    held_track = h ? h->track : !live_last && (dec || pending.on || parked) ? cur : UINT32_MAX;
                    held_frame = h ? p.frame : dec && g ? g->at : 0;
                    held_rate = h ? h->rate : dec && g ? g->rate : 0;
                    if (pending.on) {
                        held_track = pending.i;
                        held_frame = pending.at;
                        held_rate = pending.rate;
                    }
                    drop_tail();
                    dec.reset();
                    keep_dec.reset();
                    prime_drop();
                    pending.on = false;
                    reopen_cur = false;
                    if (!live_tok || live_mix)
                        flush_all();
                    ra_.close_all();
                    xra_.close_all();
                    next_path.clear();
                    held = true;
                    held_moved = false;
                }
                held_ = true;
                held_ack_ = c.index;
            } else if (c.type == DecodeCmd::Reopen) {
                if (held) {
                    held = false;
                    held_ = false;
                    if ((!live_tok || live_mix) && held_track < queue.size())
                        open_track(held_track, held_frame, held_rate, held_moved);
                }
            } else if (held) {
                if (c.type == DecodeCmd::Play || c.type == DecodeCmd::Edit) {
                    uint32_t was = held_track < queue.size() ? key_of(held_track) : UINT32_MAX;
                    take(c);
                    flush_all(false, c.type == DecodeCmd::Play && std::exchange(quieted, false));
                    held_track = c.index;
                    held_frame = c.frame;
                    held_rate = c.rate;
                    held_moved = held_moved || c.type == DecodeCmd::Play || key_of(c.index) != was;
                } else if (c.type == DecodeCmd::Extend) {
                    append(c);
                } else {
                    held_frame = c.frame;
                    held_rate = c.rate;
                    for (uint32_t i = 0; c.has_key && i < queue.size(); i++)
                        if (key_of(i) == c.key) {
                            held_track = i;
                            break;
                        }
                }
            } else if (c.type == DecodeCmd::Play) {
                stream_fails = 0;
                take(c);
                dec.reset();
                flush_all(c.index < queue.size(), std::exchange(quieted, false));
                if (c.req)
                    req_done_.store(c.req, std::memory_order_release);
                open_track(c.index, c.frame, c.rate, true);
            } else if (c.type == DecodeCmd::Edit && (pending.on || parked)) {
                take(c);
                pending.i = c.index;
                cur = c.index;
            } else if (c.type == DecodeCmd::Edit) {
                uint32_t played = play_pos().gen, w = written();
                std::vector<QueueEntry> was = std::move(queue);
                std::vector<uint32_t> was_keys = std::move(keys);
                take(c);
                uint32_t keep = w;
                if (w && !keys.empty() && c.index < keys.size())
                    keep = latest_with_key(keys[c.index], w);
                end_gen = 0;
                end_pending = false;
                Hist* kh = find_hist(keep);
                if (!keep) {
                    Hist* g = find_hist(gen);
                    bool same = g && g->key == key_of(c.index);
                    dec.reset();
                    flush_all(c.index < queue.size());
                    open_track(c.index, c.frame, c.rate, !same || gen_fresh);
                } else if (kh && c.index < queue.size() && queue[c.index].speed != kh->speed) {
                    uint32_t fl = floor_gen;
                    drop_tail();
                    flush_all(true);
                    while (flushes() != flush_sent() && !quit_)
                        sleep_us(1000);
                    PlayPos p = play_pos();
                    Hist* ph = p.gen >= fl ? find_hist(p.gen) : nullptr;
                    uint32_t to = c.index + 1;
                    while (ph && to < queue.size() && key_of(to) != ph->key)
                        to++;
                    if (ph && ph->key == key_of(c.index))
                        open_track(c.index, p.frame, ph->rate, false);
                    else if (p.gen <= keep)
                        open_track(c.index, kh->at, kh->rate, false);
                    else if (ph && to < queue.size())
                        open_track(to, p.frame, ph->rate, false);
                    else
                        open_track(c.index + 1, 0, 0, true);
                } else {
                    skipped = true;
                    uint32_t last = keep, at = c.index;
                    for (uint32_t j = 0; j < 32 && c.index + 1 < queue.size(); j++) {
                        Hist& h = hist[(hn + j) % 32];
                        const QueueEntry& e = queue[c.index + 1];
                        if (h.gen <= last || h.dead)
                            continue;
                        if (h.key != key_of(c.index + 1) || h.speed != e.speed)
                            break;
                        if (last == keep) {
                            uint32_t wk = h.track < was_keys.size() ? was_keys[h.track] : h.track;
                            const QueueEntry* o = h.track < was.size() && wk == h.key ? &was[h.track] : nullptr;
                            bool same = o && o->gain == e.gain && o->tube == e.tube && o->gapless == e.gapless;
                            if (h.gen > w || !(same || played >= h.gen))
                                break;
                        }
                        h.track = c.index + 1;
                        last = h.gen;
                        at = c.index + 1;
                    }
                    drop(last + 1, next_gen, false, DropKeep);
                    for (Hist& h : hist)
                        h.dead |= h.gen > last;
                    if (kh)
                        kh->track = c.index;
                    if (tail_gen && last == tail_gen) {
                        tail_gen = 0;
                        open_track(at, tail_frame, 0, false);
                    } else {
                        if (last != gen)
                            drop_tail();
                        if (dec && gen == last && at < queue.size()) {
                            cur = at;
                            preload_next();
                        } else {
                            open_track(at + 1, 0, 0, true);
                        }
                    }
                }
            } else if (c.type == DecodeCmd::Extend) {
                append(c);
                if (dec) {
                    if (next_path.empty() && !prime_job)
                        preload_next();
                } else if (!pending.on && !parked) {
                    if (end_gen)
                        drop(end_gen, end_gen + 1, false);
                    end_gen = 0;
                    end_pending = false;
                    open_track(cur, 0, 0, true);
                }
            } else if (c.type == DecodeCmd::Seek && ((live_tok && !live_mix) || (c.gen && c.gen < floor_gen))) {
                skipped = true;
            } else if (c.type == DecodeCmd::Seek) {
                stream_fails = 0;
                uint32_t w = written();
                uint32_t target = c.has_key ? latest_with_key(c.key, w ? w : UINT32_MAX) : w;
                uint32_t t = cur, rate = c.rate;
                if (Hist* h = find_hist(target)) {
                    t = h->track;
                    rate = rate ? rate : h->rate;
                } else if (c.has_key) {
                    for (uint32_t i = 0; i < queue.size(); i++)
                        if (key_of(i) == c.key) {
                            t = i;
                            break;
                        }
                }
                bool deferred = prime_after;
                drop_tail();
                flush_all(cur < queue.size());
                if (c.req)
                    req_done_.store(c.req, std::memory_order_release);
                uint64_t at = in_len(cur, in_dec(c.frame, rate));
                bool here = dec && target && gen == target && cur < queue.size();
                StreamSource* cs = ra->current_stream();
                if (here && dec->seek(at_ms(queue[cur].begin_ms) + at)) {
                    gen = next_gen++;
                    gen_fresh = false;
                    post_index(dec_sd, cur);
                    hist[hn++ % 32] = Hist{gen, cur, key_of(cur), at, dec->format().rate, queue[cur].speed, false};
                    frame = at;
                    reach = at;
                    stage_open(cur, at);
                    if (deferred)
                        preload_next();
                } else if (here && !(cs && cs->ready(1) != Ready::Failed &&
                                     (cs->aborted() || dec->error() == kTimedChanged))) {
                    fprintf(stderr, "funeos: decode %s: seek failed\n", fd::bt_masked(queue[cur].path).c_str());
                    dry_up(key_of(cur));
                    event(EngineEvent::DecodeFailed, key_of(cur));
                    stream_fails = cs ? 1 : 0;
                    open_track(cur + 1, 0, 0, true);
                } else {
                    if (here && dec->error() == kTimedChanged)
                        dec.reset();
                    open_track(t, c.frame, rate, false);
                }
            }
            if (c.req) {
                req_done_.store(c.req, std::memory_order_release);
                out_w_.wake(WakeCmd);
            }
            if (c.start) {
                if (!ui_floor_.load(std::memory_order_relaxed))
                    ui_floor_.store(UINT32_MAX, std::memory_order_release);
                start_done_.store(c.start, std::memory_order_release);
                if (skipped && !put_due) {
                    start_put_.store(c.start, std::memory_order_release);
                } else {
                    put_due = c.start;
                    put_gen = floor_gen;
                }
            }
        }
        if (uint32_t h = hold_ms_.load(); h != hold_seen) {
            int64_t now = mono_ns();
            hold_seen = h;
            hold_until = h ? now + int64_t(int32_t(h - uint32_t(now / 1000000))) * 1000000 : 0;
        }
        if (bool on = dac_route(); on != route_seen) {
            route_seen = on;
            if (dec)
                dec->route(!on);
            if (tail)
                tail->route(!on);
        }
        if (pending.on && !dec && !held && (!live_tok || live_mix)) {
            Pending pd = pending;
            open_track(pd.i, pd.at, pd.rate, pd.announce);
            continue;
        }
        if (reopen_cur) {
            reopen_cur = false;
            StreamSource* cs = ra->current_stream();
            if (dec && cs && cs->aborted()) {
                open_track(cur, speed == kStretchUnity ? frame : stage_at + stage.source(), dec->format().rate, false);
                continue;
            }
        }
        if (prime_job && (prime_index != cur + 1 || !primed_for(prime_index)))
            prime_drop();
        if (prime_job && prime_src && prime_src->ready_at(0, 1) == Ready::Changed) {
            std::shared_ptr<StreamSource> was = prime_src;
            prime_drop();
            prepare_next(cur, was.get());
        }
        if (stalled && !ra->current_stream() && tail_holds())
            unstall();
        if (stalled && !ra->current_stream())
            stall_tick();
        if (gap_due) {
            if (!write_gap()) {
                room_wait(ring_.room_need(0), ring_rate, batch_on());
                continue;
            }
            gap_due = false;
        }
        ahead_.store(cur + 1 < queue.size() ? uint32_t(queue.size() - cur - 1) : 0);
        cmd_done_.store(done, std::memory_order_release);
        read_kib_ = uint32_t((ra_.bytes_read() + xra_.bytes_read()) >> 10);
        read_calls_ = uint32_t(ra_.reads() + xra_.reads());
        if (live_tok && !live_mix) {
            name_dec(nullptr);
            dec_w_.wait(WakeCmd, second_backstop(),
                        [&]() { return cmd_ready() || live_gone_.load(std::memory_order_acquire) == live_tok; });
            continue;
        }
        if (end_pending) {
            RecHeader* r = ring_.reserve(0);
            if (!r) {
                room_wait(ring_.room_need(0), ring_rate, batch_on());
                continue;
            }
            r->kind = REC_END;
            r->gen = end_gen = next_gen++;
            last_end_ = end_gen;
            r->track = key_of(cur);
            r->fmt = PcmFormat{};
            r->frames = 0;
            memset(r->eqb, -1, sizeof r->eqb);
            if constexpr (fd::board::kHybrid)
                memset(r->eqb_mix, -1, sizeof r->eqb_mix);
            r->start_frame = 0;
            r->stream = 0;
            r->fresh = 0;
            r->speed = kStretchUnity;
            put(r);
            end_pending = false;
            continue;
        }
        if (x_used && !tail && ra != &xra_ && !xfade_ms_.load()) {
            if (keep_src && keep_src == xra_.current_stream()) {
                keep_dec.reset();
                keep_src = nullptr;
            }
            xra_.trim();
            x_used = false;
        }
        if (!dec) {
            name_dec(nullptr);
            if (ra->pump()) {
                dec_w_.worked();
            } else {
                if (held || (!pending.on && !parked && !reopen_cur && !prime_job && cur >= queue.size()))
                    ui_floor_.store(0, std::memory_order_release);
                idle_wait();
            }
            continue;
        }
        if (!dec_path || dec_named != ra->current_path())
            name_dec(&ra->current_path());
        if (!ui_floor_.load(std::memory_order_relaxed))
            ui_floor_.store(UINT32_MAX, std::memory_order_release);
        const PcmFormat& f = dec->format();
        uint32_t fb = frame_bytes(f);
        uint32_t frames = kChunkBytes / fb;
        bool st = speed != kStretchUnity, ending = st && stage_eof;
        if (queue[cur].end_ms) {
            uint64_t from = at_ms(queue[cur].begin_ms) + frame, to = at_ms(queue[cur].end_ms);
            if (from >= to && !st) {
                if (!wrote)
                    dry_up(key_of(cur));
                if (joins(cur)) {
                    begin_track(cur + 1, 0, true);
                    event(EngineEvent::Decoding, key_of(cur));
                    preload_next();
                } else {
                    open_track(cur + 1, 0, 0, true);
                }
                continue;
            }
            if (from >= to)
                ending = true;
            else
                frames = uint32_t(std::min<uint64_t>(frames, to - from));
        }
        if (tail) {
            frames = uint32_t(std::min<uint64_t>(frames, x_len - x_done));
        } else if (gen != x_skip) {
            uint64_t len = range_len(*dec, queue[cur]);
            uint64_t xl = uint64_t(xfade_ms_.load()) * f.rate / 1000;
            if (xl && !dec->dsd() && cur + 1 < queue.size() && !joins(cur) && !queue[cur + 1].gapless && !st &&
                !Stretch::fits(f, queue[cur + 1].speed) && len >= 2 * xl && frame <= len - xl) {
                if (frame < len - xl) {
                    frames = uint32_t(std::min<uint64_t>(frames, len - xl - frame));
                } else {
                    StreamSource* ts = ra->current_stream();
                    int64_t sz = ts ? ts->size() : 0;
                    int64_t tail_b = ts && dec->length() && sz > 0 ? int64_t(xl * uint64_t(sz) / dec->length()) : 0;
                    Ready held = ts ? ts->ready(tail_b) : Ready::Yes;
                    uint64_t br = ts && dec->length() && sz > 0 ? uint64_t(sz) * f.rate / dec->length() : 0;
                    bool gone = held == Ready::Failed || held == Ready::Changed || held == Ready::Moved;
                    bool keeps = !ts || (!gone && (held == Ready::End || ts->ahead() >= uint64_t(tail_b) ||
                                                   !ts->rate() || ts->rate() >= br));
                    if (!keeps || !start_fade(xl))
                        x_skip = gen;
                    continue;
                }
            }
        }
        uint32_t rec = st ? kChunkBytes * kStretchUnity / speed / fb : frames;
        StreamSource* cs = ra->current_stream();
        if (cs && !ending) {
            uint64_t len = dec->length();
            int64_t sz = cs->size();
            uint64_t want = std::max<uint64_t>(frames, uint64_t(rec) * speed / kStretchUnity);
            int64_t need_b = len && sz > 0 ? int64_t(want * uint64_t(sz) / len) + kGateSlack : kGateSlack;
            Ready rd = cs->ready(need_b);
            if (stalled && rd != Ready::Wait && rd != Ready::Moved && rd != Ready::Changed) {
                uint64_t br = sz > 0 && len && f.rate ? uint64_t(sz) * f.rate / len : 0;
                uint64_t held_ms = ring_ms() + (br ? cs->ahead() * 1000 / br : 0);
                bool end = sz >= 0 && cs->tell() + int64_t(cs->ahead()) >= sz;
                bool under = br && cs->rate() && cs->rate() < br;
                bool more = !cs->full() || ring_.has_room(ring_.room_need(rec * fb));
                if ((end || !more || (held_ms >= kUnstallMs && !under)) && tail_holds())
                    unstall();
                else
                    stall_tick();
            }
            if (rd == Ready::Wait) {
                stall_tick();
                cs->want_at(cs->tell(), need_b, &dec_w_);
                stream_wait([&]() { return cmd_ready() || cs->ready(need_b) != Ready::Wait; });
                continue;
            }
        }
        uint64_t rate = uint64_t(f.rate) * fb;
        uint32_t mark = refill_mark(rate);
        uint32_t cap = ring_.capacity();
        bool turned = rate == ring_rate && ring_.passed(turn_at);
        uint64_t nice_rate = turned ? rate : std::max(rate, rate != ring_rate ? ring_rate : turn_from);
        uint32_t nice_mark = refill_mark(nice_rate);
        uint32_t high = pace.phase == StartPace::Phase::Off ? 0 : start_high(rate, speed);
        if (!high || !slow_ok)
            pace.arm(false);
        uint32_t put_new = ring_put_ - pace.put;
        uint32_t filled =
            ring_.passed(pace.at) ? std::min(put_new, ring_put_ - ring_took_.load(std::memory_order_acquire)) : put_new;
        int64_t low_ns = int64_t(uint64_t(high / 2) * 1000000000ull / rate);
        StartPace::Step act =
            pace.step(high, filled, put_new, cap, nice, fd::board::kStartCostPct, low_ns, kSinkCushionNs);
        if (act.decided) {
            start_hz_ = f.rate;
            start_cost_ = pace.audio ? uint32_t(pace.cpu * 10000 / pace.audio) : 0;
            start_unit_us_ = uint32_t(pace.unit / 1000);
            start_up_ = pace.phase == StartPace::Phase::Upper;
            starts_.fetch_add(1, std::memory_order_release);
        }
        bool upper = pace.phase == StartPace::Phase::Upper;
        bool today =
            !act.nice && !upper && slow_ok && nice == 10 && (!nice_mark || ring_.used_bytes() <= cap - nice_mark);
        if (act.nice || today)
            set_nice(today ? -5 : act.nice);
        if (act.nice == 10)
            refill_t0 = 0;
        if (act.back || today) {
            uint32_t left = act.back ? uint32_t(uint64_t(filled) * 1000 / rate)
                                     : uint32_t(uint64_t(std::min(cap, ring_.used_bytes())) * 1000 / nice_rate);
            if (left < catchup_low_ms_.load())
                catchup_low_ms_ = left;
            catchups_.fetch_add(1, std::memory_order_release);
            refill_t0 = clock_ns(CLOCK_MONOTONIC);
        }
        int64_t now = upper && !stalled && hold_until ? mono_ns() : 0;
        if (pace.hold(high, filled, now && now < hold_until)) {
            uint32_t room = cap - high / 2 - (ring_.used_bytes() - std::min(ring_.used_bytes(), filled));
            int64_t to_low = std::max<int64_t>(int64_t(uint64_t(filled - high / 2) * 1000000000ull / rate), 2000000);
            ring_.want_room(room);
            dec_w_.wait(WakeCmd | WakeRoom, std::min(hold_until, now + to_low), [&]() {
                return cmd_ready() || conv_due() || hold_ms_.load() != hold_seen || ring_.has_room(room);
            });
            ring_.want_room(0);
            continue;
        }
        bool batch = batch_on();
        uint32_t need = std::max(batch && turned ? mark : 0u, ring_.room_need(rec * fb));
        if (!refill && !ring_.has_room(need)) {
            if (ra->pump())
                dec_w_.worked();
            else
                room_wait(need, rate, batch);
            continue;
        }
        refill = true;
        RecHeader* r = ring_.reserve(rec * fb);
        if (!r) {
            if (ra->pump()) {
                dec_w_.worked();
            } else {
                refill = false;
                bool full = pace.full(ring_.passed(pace.at));
                uint32_t pg = play_gen_.load(std::memory_order_relaxed);
                bool old = int32_t(gen - pg) > 0;
                if (full && old && full_gen_.load(std::memory_order_relaxed)) {
                    full = false;
                    refill_t0 = 0;
                    if (slow_ok && nice_mark && int32_t(pg - floor_gen) >= 0)
                        ui_floor_.store(cap - nice_mark, std::memory_order_release);
                }
                if (full && mark)
                    set_nice(10);
                if (full && slow_ok && nice == 10) {
                    int64_t t = clock_ns(CLOCK_MONOTONIC);
                    ui_floor_.store(cap - nice_mark, std::memory_order_release);
                    if (!full_ms_.load(std::memory_order_relaxed))
                        full_ms_.store(std::max<uint32_t>(1, uint32_t(t / 1000000)), std::memory_order_release);
                    if (refill_t0) {
                        refill_n = (refill_n + 1) & 0xffff;
                        uint32_t ms = uint32_t(std::min<int64_t>((t - refill_t0) / 1000000, 0xffff));
                        refill_word_.store(refill_n << 16 | ms, std::memory_order_release);
                        refill_t0 = 0;
                    }
                }
                if (fg_open) {
                    uint32_t flag = (full ? 256u : 0u) | uint32_t(nice + 128);
                    if (!fg_v[0] && !fg_v[1]) {
                        fg_v[2] = uint32_t((mono_ns() - fg_t0) / 1000000);
                        fg_v[3] = gen;
                        fg_v[4] = pg;
                        fg_v[7] = flag;
                    }
                    fg_v[5] = gen;
                    fg_v[6] = pg;
                    fg_v[8] = flag;
                    fg_v[old ? 0 : 1]++;
                    if (!old) {
                        fg_publish();
                        fg_open = false;
                    }
                }
                room_wait(need, rate, batch);
            }
            continue;
        }
        if (pace.measuring() && pace.from < 0)
            pace.from = cpu_now();
        int64_t n = 0;
        if (st) {
            uint64_t at = stage_at + stage.source();
            uint64_t span = UINT64_MAX;
            if (queue[cur].end_ms)
                span = at_ms(queue[cur].end_ms) - std::min(at_ms(queue[cur].begin_ms), at_ms(queue[cur].end_ms));
            uint8_t* out = rec_payload(r);
            uint32_t m = 0;
            bool gone = false;
            while (m < rec) {
                if (m && cmd_ready())
                    break;
                uint32_t got = 0;
                if (frame >= span)
                    ending = true;
                if (ending) {
                    got = stage.drain(out + size_t(m) * fb, rec - m);
                    if (!got)
                        break;
                } else {
                    uint32_t room = 0;
                    uint8_t* in = stage.input(room);
                    uint32_t k = uint32_t(std::min<uint64_t>(std::min(frames, room), span - frame));
                    in_rec = true;
                    n = k ? dec->read(in, k) : 0;
                    in_rec = false;
                    if (n == kReadAgain)
                        break;
                    if (k && n <= 0) {
                        if (cs && cs->aborted()) {
                            gone = true;
                            break;
                        }
                        stage_eof = true;
                        stage_n = n;
                        ending = true;
                        continue;
                    }
                    got = stage.run(uint32_t(n), out + size_t(m) * fb, rec - m);
                    frame += uint64_t(n);
                    if (!got && !k)
                        break;
                }
                m += got;
            }
            if (m) {
                r->kind = REC_DATA;
                r->gen = gen;
                r->track = key_of(cur);
                r->fmt = f;
                r->frames = m;
                r->gain_q = gain_q;
                r->tube = tube_k;
                set_eqb(r, dec->eq_load());
                r->start_frame = at;
                r->stream = gen_stream;
                r->fresh = gen_fresh;
                r->speed = uint16_t(speed);
                put(r);
                if (pace.measuring())
                    pace.committed(ring_.head() - r->size, ring_put_ - m * fb, cpu_now() - pace.from,
                                   int64_t(m) * 1000000000 / f.rate * speed / kStretchUnity);
                pace.from = -1;
                fresh = false;
                gap_end = false;
                if (wrote)
                    stream_fails = 0;
            }
            if (gone) {
                pace.from = -1;
                reopen_cur = true;
                continue;
            }
            if (m || !ending)
                continue;
            speed = kStretchUnity;
            if (!stage_eof)
                continue;
            stage_eof = false;
            n = stage_n;
        } else {
            in_rec = true;
            n = dec->read(rec_payload(r), frames);
            in_rec = false;
        }
        if (n == kReadAgain)
            continue;
        if (n <= 0)
            pace.from = -1;
        if (n <= 0 && cs && cs->aborted()) {
            reopen_cur = true;
            continue;
        }
        if (n <= 0) {
            if (!wrote)
                dry_up(key_of(cur));
            uint64_t ends = at_ms(queue[cur].begin_ms) + frame;
            if (n < 0 || (dec->length() && ends < dec->length() && dec->length() - ends > dec->end_slack())) {
                fprintf(stderr, "funeos: decode %s: %s at frame %llu\n", fd::bt_masked(queue[cur].path).c_str(),
                        dec->error().empty() ? "read failed" : dec->error().c_str(), (unsigned long long)frame);
                event(EngineEvent::DecodeFailed, key_of(cur), cs && stream_fails);
                if (cs && stream_fails) {
                    drop_tail();
                    park(cur);
                    continue;
                }
                stream_fails = cs ? 1 : 0;
            }
            if (tail) {
                uint32_t m = uint32_t(std::min<uint64_t>(
                    {uint64_t(frames), x_len - x_done, std::max<uint64_t>(1, uint64_t(f.rate) * kXfadeEofMs / 1000)}));
                memset(rec_payload(r), 0, size_t(m) * fb);
                x_len = x_done + m;
                x_step = (kPi / 2 - x_theta) / double(m);
                mix_tail(rec_payload(r), m, f);
                r->kind = REC_DATA;
                r->gen = gen;
                r->track = key_of(cur);
                r->fmt = f;
                r->frames = m;
                r->gain_q = kXfadeGain;
                r->tube = std::min(tail_tube, tube_k);
                set_eqb(r, dec->eq_load());
                r->start_frame = frame;
                r->stream = gen_stream;
                r->fresh = gen_fresh;
                r->speed = kStretchUnity;
                put(r);
                frame += m;
            }
            open_track(cur + 1, 0, 0, true);
            continue;
        }
        bool mixed = tail != nullptr;
        if (mixed)
            mix_tail(rec_payload(r), uint32_t(n), f);
        r->kind = REC_DATA;
        r->gen = gen;
        r->track = key_of(cur);
        r->fmt = f;
        r->frames = uint32_t(n);
        r->gain_q = mixed ? kXfadeGain : gain_q;
        r->tube = mixed ? std::min(tail_tube, tube_k) : tube_k;
        set_eqb(r, dec->eq_load());
        r->start_frame = frame;
        r->stream = gen_stream;
        r->fresh = gen_fresh;
        r->speed = kStretchUnity;
        put(r);
        if (pace.measuring())
            pace.committed(ring_.head() - r->size, ring_put_ - uint32_t(n) * fb, cpu_now() - pace.from,
                           n * 1000000000 / f.rate);
        pace.from = -1;
        frame += uint64_t(n);
        fresh = false;
        gap_end = false;
        if (wrote)
            stream_fails = 0;
    }
    drop_tail();
    prime_drop();
    keep_dec.reset();
    xra_.close_all();
    ra_.close_all();
}

void Engine::live_loop()
{
    fd::plat::enter_thread("fd-live", fd::plat::Role::Live);
    int tid = thread_id();
    int (*nf)(int, int) = nice_fn_.load();
    live_first_.store(nf ? nf(tid, -5) : fd::plat::set_nice(tid, -5) == 0 ? 0 : errno);
    int fd = -1;
    PcmFormat fmt{};
    uint32_t tok = 0, gen = 0, end_gen = 0, carry = 0, cap = 0, target = 0;
    uint64_t frame = 0, rate = 0;
    bool pace = false, end_due = false, post_due = false;
    LiveEnd why = LiveEnd::None;
    int err = 0;
    auto cmd_ready = [&]() { return !live_cmds_.empty() || quit_.load(); };
    auto room_wait = [&](uint32_t need, bool batch) {
        live_ring_.want_room(need);
        live_w_.wait(WakeCmd | WakeRoom, room_backstop(live_ring_, need, rate),
                     [&]() { return cmd_ready() || batch_on() != batch || live_ring_.has_room(need); });
        live_ring_.want_room(0);
    };
    auto end_live = [&](LiveEnd w, int e) {
        if (fd < 0)
            return;
        live_fd_ = -1;
        live_on_ = false;
        why = w;
        err = e;
        live_cur_ = 0;
        while (live_use_.load() == fd)
            sleep_us(100);
        ::close(fd);
        fd = -1;
        live_eof_ = true;
        out_w_.wake(WakeCmd);
    };
    auto post_end = [&]() {
        EngineEvent ev;
        ev.type = EngineEvent::LiveEnded;
        ev.track = kLiveTrack;
        ev.token = tok;
        ev.delay = uint32_t(why);
        ev.ms = uint32_t(err);
        events_live_.push(ev);
        note_event();
        post_due = false;
        live_gone_.store(tok, std::memory_order_release);
        dec_w_.wake(WakeCmd);
    };
    auto ack = [&](uint32_t t) {
        live_end_ack_.store(t, std::memory_order_release);
        dec_w_.wake(WakeAck);
    };
    auto put_end = [&]() {
        RecHeader* r = live_ring_.reserve(0);
        if (!r)
            return false;
        r->kind = REC_END;
        r->gen = end_gen;
        r->track = kLiveTrack;
        r->fmt = PcmFormat{};
        r->frames = 0;
        memset(r->eqb, -1, sizeof r->eqb);
        if constexpr (fd::board::kHybrid)
            memset(r->eqb_mix, -1, sizeof r->eqb_mix);
        r->start_frame = 0;
        r->stream = 0;
        r->fresh = 0;
        r->speed = kStretchUnity;
        live_ring_.commit(r);
        live_w_.worked();
        end_due = false;
        if (post_due)
            post_end();
        return true;
    };
    auto pump = [&]() {
        uint32_t in_fb = uint32_t(fmt.channels) * fmt.bytes;
        uint32_t ring_bytes = fmt.bytes == 2 ? 2 : 4;
        uint32_t ring_fb = uint32_t(fmt.channels) * ring_bytes;
        uint32_t room = (kChunkBytes / ring_fb) * in_fb;
        if (pace) {
            uint32_t have = live_frames(), used = live_ring_.used_bytes();
            auto freed = [&](uint32_t frames) {
                return live_ring_.capacity() - (used - std::min(used, frames * ring_fb)) + 1;
            };
            if (have >= target) {
                room_wait(freed(have - target + 1), batch_on());
                return;
            }
            room = std::min(room, (cap - have) * in_fb);
            if (room <= carry) {
                room_wait(freed(1), batch_on());
                return;
            }
        }
        auto ended = [&](LiveEnd w, int e) {
            if (e)
                fprintf(stderr, "funeos: live end, %s: %s\n", live_end_name(uint32_t(w)), strerror(e));
            end_live(w, e);
            end_due = post_due = true;
            if (void (*fn)() = live_end_fn_.load())
                fn();
        };
        WaitEnd e = live_w_.wait(WakeCmd, second_backstop(), cmd_ready, fd);
        if (e == WaitEnd::FdError) {
            short rev = live_w_.revents();
            int soerr = 0;
            socklen_t sl = sizeof soerr;
            if (!(rev & POLLNVAL) && getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl) == 0 && soerr) {
                ended(LiveEnd::ReadError, soerr);
                return;
            }
            fprintf(stderr, "funeos: live end, poll error: revents%s%s 0x%x\n", rev & POLLERR ? " POLLERR" : "",
                    rev & POLLNVAL ? " POLLNVAL" : "", unsigned(rev));
            ended(LiveEnd::PollError, 0);
            return;
        }
        if (e != WaitEnd::Fd)
            return;
        int pending = 0;
        if (ioctl(fd, FIONREAD, &pending) < 0) {
            ended(LiveEnd::Fionread, errno);
            return;
        }
        ssize_t n = ::read(fd, live_buf_ + carry, room - carry);
        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        if (n <= 0) {
            ended(n < 0 ? LiveEnd::ReadError : LiveEnd::Eof, n < 0 ? errno : 0);
            return;
        }
        live_pipe_ = pending > n ? uint32_t(pending - n) / in_fb : 0;
        uint32_t total = carry + uint32_t(n), whole = total / in_fb;
        carry = total % in_fb;
        uint32_t fill = live_frames();
        RecHeader* r = whole && (!pace || fill + whole <= cap) ? live_ring_.reserve(whole * ring_fb) : nullptr;
        if (whole && !r) {
            if (!live_drops_.fetch_add(whole) && !pace)
                fprintf(stderr, "funeos: live ring full at %u frames, dropping reads\n", fill);
            if (fill)
                live_splices_.fetch_add(1);
        } else if (r) {
            live_to_ring(live_buf_, whole * fmt.channels, fmt.bytes, fmt.bits, rec_payload(r));
            r->kind = REC_DATA;
            r->gen = gen;
            r->track = kLiveTrack;
            r->fmt = PcmFormat{fmt.rate, fmt.channels, uint8_t(ring_bytes), fmt.bits,
                               uint8_t(kLiveFlag | (pace ? kLivePaced : 0))};
            r->frames = whole;
            r->gain_q = kUnityGain;
            r->tube = kTubeUntagged;
            memset(r->eqb, -1, sizeof r->eqb);
            if constexpr (fd::board::kHybrid)
                memset(r->eqb_mix, -1, sizeof r->eqb_mix);
            r->start_frame = frame;
            r->stream = 0;
            r->fresh = 0;
            r->speed = kStretchUnity;
            live_put_.store(live_put_.load(std::memory_order_relaxed) + whole, std::memory_order_release);
            live_ring_.commit(r);
            live_w_.worked();
            frame += whole;
        }
        live_fill_ = live_frames();
        memmove(live_buf_, live_buf_ + size_t(whole) * in_fb, carry);
    };

    while (!quit_) {
        LiveCmd c;
        while (live_cmds_.pop(c)) {
            live_w_.worked();
            if (c.type == LiveCmd::Start) {
                if (post_due)
                    post_end();
                end_due = false;
                fd = c.fd;
                fmt = c.fmt;
                pace = (fmt.pad & kLivePaced) != 0;
                fmt.pad = 0;
                tok = c.token;
                gen = c.gen;
                end_gen = c.end_gen;
                carry = 0;
                frame = 0;
                LiveServo sv;
                sv.start(fmt.rate, c.live);
                cap = sv.cap();
                target = sv.prebuffer() + sv.band();
                rate = uint64_t(fmt.rate) * fmt.channels * (fmt.bytes == 2 ? 2 : 4);
                continue;
            }
            if (c.token == tok && fd >= 0) {
                end_live(LiveEnd::Command, 0);
                end_due = c.drain;
            } else if (c.token == tok && !c.drain) {
                end_due = false;
                if (post_due)
                    post_end();
            }
            if (c.drain && end_due && !put_end()) {
                post_due = true;
                live_gone_.store(c.token, std::memory_order_release);
            }
            ack(c.token);
        }
        if (end_due) {
            if (!put_end()) {
                if (post_due && live_gone_.load(std::memory_order_relaxed) != tok) {
                    live_gone_.store(tok, std::memory_order_release);
                    dec_w_.wake(WakeCmd);
                }
                room_wait(live_ring_.room_need(0), batch_on());
            }
            continue;
        }
        if (fd >= 0) {
            pump();
            continue;
        }
        live_w_.wait(WakeCmd, mono_ns() + int64_t(INT_MAX) * 1000000, cmd_ready);
    }
    end_live(LiveEnd::None, 0);
    LiveCmd c;
    while (live_cmds_.pop(c)) {
        if (c.type != LiveCmd::Start)
            continue;
        fd = c.fd;
        end_live(LiveEnd::None, 0);
    }
}

}
