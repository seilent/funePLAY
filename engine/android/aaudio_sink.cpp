#include "aaudio_sink.h"

#include <pthread.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <numeric>

#include "../funeos/player/audio/src/thread.h"
#include "../funeos/player/core/log.h"
#include "sinkramp.h"
#include "usb/usb_dac.h"

namespace fp {

namespace {

constexpr uint32_t kChunk = 1024;
constexpr uint32_t kProbeAbove = 48000;
constexpr int64_t kStopSlackNs = 100000000;
constexpr int64_t kDrainSlackNs = 200000000;
constexpr int64_t kSettleNs = 500000000;
constexpr int64_t kStallFloorNs = 2000000000;
constexpr int64_t kArmNs = 2000000000;
constexpr int64_t kBoundNs = 4000000000;
constexpr int64_t kSecNs = 1000000000;

int64_t frames_ns(int64_t frames, uint32_t rate)
{
    return rate ? frames * kSecNs / rate : 0;
}

class MonoClock : public StreamClock {
public:
    int64_t now_ns() const override
    {
        timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        return int64_t(t.tv_sec) * kSecNs + t.tv_nsec;
    }

    void wait(int64_t ns) override
    {
        timespec t{time_t(ns / kSecNs), long(ns % kSecNs)};
        nanosleep(&t, nullptr);
    }

    void wait_on(std::condition_variable& cv, std::unique_lock<std::mutex>& l, int64_t ns) override
    {
        cv.wait_for(l, std::chrono::nanoseconds(ns));
    }
};

}

std::shared_ptr<StreamClock> mono_clock()
{
    return std::make_shared<MonoClock>();
}

struct AAudioSink::Job {
    enum Step : uint8_t { Idle, Running, Out, Done };

    explicit Job(std::function<void(OutStream&, Job&)> f, bool shut = false) : run(std::move(f)), close(shut) {}

    std::function<void(OutStream&, Job&)> run;
    Step step = Idle;
    bool close = false, opens = false, ok = false;
    uint32_t rate = 0, burst = 0, cap = 0;
    int32_t dev = -1;
    std::shared_ptr<std::atomic<bool>> gone;
};

struct AAudioSink::Keeper {
    std::mutex mu;
    std::condition_variable cv;
    std::deque<std::shared_ptr<Job>> q;
    std::unique_ptr<OutStream> stream;
    std::atomic<bool> abort{false};
    bool unanswered = false, alone = false;
};

AAudioSink::AAudioSink(std::unique_ptr<OutStream> stream)
    : stream_(std::move(stream)), fixed_(stream_->fixed_rate()), clock_(stream_->clock()),
      keep_(std::make_shared<Keeper>())
{
    keeper_ = std::thread(keep, keep_);
    pthread_setname_np(keeper_.native_handle(), "fp-aaudio");
}

AAudioSink::~AAudioSink()
{
    if (open_)
        halt();
    std::unique_lock<std::mutex> l(keep_->mu);
    post(std::make_shared<Job>([](OutStream& s, Job&) { s.close(); }, true));
    int64_t until = clock_->now_ns() + kBoundNs;
    while (!keep_->q.empty() && !keep_->unanswered) {
        int64_t left = until - clock_->now_ns();
        if (left <= 0)
            break;
        clock_->wait_on(keep_->cv, l, left);
    }
    keep_->alone = true;
    bool drained = keep_->q.empty();
    keep_->cv.notify_all();
    l.unlock();
    if (drained)
        keeper_.join();
    else
        keeper_.detach();
}

void AAudioSink::keep(std::shared_ptr<Keeper> k)
{
    std::unique_lock<std::mutex> l(k->mu);
    for (;;) {
        k->cv.wait(l, [&]() { return !k->q.empty() || k->alone; });
        if (k->q.empty())
            break;
        std::shared_ptr<Job> j = k->q.front();
        if (j->step != Job::Out) {
            j->step = Job::Running;
            std::unique_ptr<OutStream> s = std::move(k->stream);
            l.unlock();
            j->run(*s, *j);
            l.lock();
            bool out = j->step == Job::Out;
            if (out && j->opens) {
                l.unlock();
                s->close();
                l.lock();
            }
            k->stream = std::move(s);
            if (!out)
                j->step = Job::Done;
        }
        k->q.pop_front();
        if (k->q.empty())
            k->unanswered = false;
        k->cv.notify_all();
    }
    std::unique_ptr<OutStream> s = std::move(k->stream);
    l.unlock();
    s.reset();
}

void AAudioSink::post(const std::shared_ptr<Job>& j)
{
    if (stream_)
        keep_->stream = std::move(stream_);
    keep_->q.push_back(j);
    keep_->cv.notify_all();
}

bool AAudioSink::call(const std::shared_ptr<Job>& j, int64_t bound)
{
    std::unique_lock<std::mutex> l(keep_->mu);
    if (keep_->unanswered) {
        if (j->close)
            post(j);
        return false;
    }
    post(j);
    int64_t until = clock_->now_ns() + bound;
    while (j->step != Job::Done && !keep_->abort) {
        int64_t left = until - clock_->now_ns();
        if (left <= 0)
            break;
        clock_->wait_on(keep_->cv, l, left);
    }
    if (j->step == Job::Done) {
        if (keep_->q.empty())
            stream_ = std::move(keep_->stream);
        return true;
    }
    if (keep_->abort)
        return false;
    keep_->unanswered = true;
    if (j->close)
        return false;
    j->step = Job::Out;
    l.unlock();
    lose();
    return false;
}

bool AAudioSink::home()
{
    if (stream_)
        return true;
    std::lock_guard<std::mutex> l(keep_->mu);
    if (keep_->q.empty())
        stream_ = std::move(keep_->stream);
    return stream_ != nullptr;
}

bool AAudioSink::launch(const StreamConfig& c, bool& up)
{
    auto j = std::make_shared<Job>([c](OutStream& s, Job& j) {
        j.gone = std::make_shared<std::atomic<bool>>(false);
        j.ok = s.open(c, j.gone);
        j.rate = s.rate();
        j.dev = s.device();
        j.burst = s.burst();
        j.cap = s.capacity();
    });
    j->opens = true;
    if (!call(j, kBoundNs))
        return false;
    up = j->ok;
    flag_ = j->gone;
    rate_ = j->rate;
    dev_ = j->dev;
    burst_ = j->burst;
    cap_ = j->cap;
    return true;
}

bool AAudioSink::control(bool (OutStream::*f)(int64_t, const std::atomic<bool>*))
{
    int64_t b = bound_ns();
    const std::atomic<bool>* q = &keep_->abort;
    return call(std::make_shared<Job>([f, b, q](OutStream& s, Job& j) { j.ok = (s.*f)(b, q); }), kBoundNs + b);
}

void AAudioSink::drop(bool wait)
{
    auto j = std::make_shared<Job>([](OutStream& s, Job&) { s.close(); }, true);
    if (wait) {
        call(j, kBoundNs);
        return;
    }
    std::lock_guard<std::mutex> l(keep_->mu);
    post(j);
}

void AAudioSink::set_balance(int left, int right, bool shown)
{
    bool moved = left != bal_left_.exchange(left);
    moved = right != bal_right_.exchange(right) || moved;
    if (!moved || !shown || !live_.load())
        return;
    int app = kUnityIndex - gain_index_.load();
    log_balance(left, right, -1, -1, app + left, app + right);
}

void AAudioSink::set_device(int32_t id)
{
    std::lock_guard<std::mutex> l(bt_mu_);
    device_ = id;
    if (!pinned_)
        unpinned_l();
}

void AAudioSink::set_bt_outs(std::vector<int32_t> ids)
{
    std::lock_guard<std::mutex> l(bt_mu_);
    bt_ids_ = std::move(ids);
    if (!pinned_)
        unpinned_l();
}

bool AAudioSink::dac_l(int32_t id) const
{
    return std::find(bt_ids_.begin(), bt_ids_.end(), id) == bt_ids_.end();
}

void AAudioSink::unpinned_l()
{
    int32_t named = device_.load();
    dac_ = dac_l(named > 0 ? named : open_id_.load());
}

void AAudioSink::abort()
{
    {
        std::lock_guard<std::mutex> l(wait_mu_);
        keep_->abort = true;
        wait_cv_.notify_all();
    }
    std::lock_guard<std::mutex> l(keep_->mu);
    keep_->cv.notify_all();
}

void AAudioSink::signal()
{
    {
        std::lock_guard<std::mutex> l(wait_mu_);
    }
    wait_cv_.notify_all();
}

bool AAudioSink::wait_for(const std::function<bool()>& done, int64_t timeout_ns)
{
    std::unique_lock<std::mutex> l(wait_mu_);
    wait_cv_.wait_for(l, std::chrono::nanoseconds(timeout_ns), [&]() { return keep_->abort.load() || done(); });
    return !keep_->abort.load() && done();
}

Enc AAudioSink::choose(const fa::PcmFormat& in) const
{
    int e = route_enc_;
    if (copy_ramp_ && e >= 0)
        return Enc(e);
    if (in.bits <= 16 && !dsp_)
        return Enc::I16;
    return i32_ ? Enc::I32 : Enc::Float;
}

bool AAudioSink::ceiling(uint32_t& found)
{
    StreamConfig c;
    c.device = device_.load();
    int32_t dev = -1;
    found = 0;
    for (uint32_t i = fa::kStdRateCount; i-- > 0;) {
        c.rate = fa::kStdRates[i];
        auto j = std::make_shared<Job>([c](OutStream& s, Job& j) {
            j.ok = s.open(c, nullptr);
            if (!j.ok)
                return;
            j.rate = s.rate();
            j.dev = s.device();
            s.close();
        });
        if (!call(j, kBoundNs))
            return false;
        if (!j->ok)
            continue;
        if (dev < 0) {
            dev = j->dev;
            auto it = ceilings_.find(dev);
            if (it != ceilings_.end()) {
                found = it->second;
                return true;
            }
        }
        if (j->rate == c.rate) {
            found = c.rate;
            break;
        }
    }
    if (dev >= 0)
        ceilings_[dev] = found;
    return true;
}

uint32_t AAudioSink::down_rate(const fa::PcmFormat& in, uint32_t channels, uint32_t ceil) const
{
    if (!ceil || in.rate <= ceil || (in.pad & fa::kDopFlag) || channels != 2)
        return 0;
    for (uint32_t s = 1; s <= 2; s++) {
        uint32_t t = in.rate >> s;
        if (t << s != in.rate || t > ceil)
            continue;
        bool std_rate = false;
        for (uint32_t c : fa::kStdRates)
            std_rate = std_rate || c == t;
        return std_rate && fa::RateStage::fits(in.rate, t) ? t : 0;
    }
    return 0;
}

uint32_t AAudioSink::budget(uint32_t latency) const
{
    uint32_t least = kBursts * burst_;
    if (copy_)
        return least;
    int64_t room = (int64_t(fa::kHistFrames) - int64_t(block_)) * den_ / num_ - int64_t(latency) - int64_t(hold_);
    int64_t b = std::min<int64_t>(room, cap_);
    if (b < int64_t(least)) {
        fd::log_info("funeplayer: sink history short: device %d rate %u latency %u buffer %u under %u\n", dev_,
                     cfg_.rate, latency, uint32_t(std::max<int64_t>(0, b)), least);
        return least;
    }
    return uint32_t(b);
}

void AAudioSink::restart()
{
    zero_ = stream_->read();
    sent_ = 0;
    played_ = 0;
    handed_ = 0;
    lo_out_ = lo_in_ = hi_out_ = hi_in_ = 0;
    lo_num_ = num_;
    lo_den_ = den_;
    bound_ = false;
    if (pending_)
        buffer_ = stream_->set_buffer(pending_);
    pending_ = 0;
    gain_.duck(duck_ && !copy_);
    gain_.restart();
}

bool AAudioSink::begin()
{
    auto j = std::make_shared<Job>([](OutStream& s, Job& j) {
        j.ok = s.start();
        j.dev = s.device();
    });
    started_ = call(j, kBoundNs) && j->ok;
    start_ns_ = clock_->now_ns();
    start_read_ = started_ ? stream_->read() : 0;
    armed_ = false;
    win_ = 0;
    if (started_ && j->dev > 0) {
        start_id_ = j->dev;
        if (j->dev == dev_)
            moved_ = false;
        std::lock_guard<std::mutex> l(bt_mu_);
        if (cfg_.device <= 0 && j->dev != open_id_.load() && dac_l(j->dev) != dac_.load()) {
            open_id_ = j->dev;
            moved_ = true;
            rerouted_ = true;
            gone_ = true;
        }
    }
    return started_;
}

bool AAudioSink::gone() const
{
    if (flag_ && flag_->load())
        gone_ = true;
    return gone_.load();
}

bool AAudioSink::stalled() const
{
    bool g = gone();
    return lost_.load() || g;
}

void AAudioSink::lose()
{
    gone();
    if (reroute_.load())
        rerouted_ = true;
    lost_ = true;
}

bool AAudioSink::open(const fa::PcmFormat& in, fa::SinkInfo& info, const fa::SinkRequest& req)
{
    close();
    error_ = "";
    refused_ = false;
    lost_ = false;
    gone_ = false;
    flag_.reset();
    rerouted_ = false;
    bool up = false;
    auto refuse = [&](const char* why, bool track) {
        error_ = why;
        refused_ = track;
        if (up)
            drop(true);
        stage_.off();
        publish();
        return false;
    };
    auto no_answer = [&]() { return refuse(keep_->abort ? "aborted" : kNoAnswer, false); };
    if (keep_->abort)
        return refuse("aborted", false);
    if ((in.pad & fa::kDopFlag) || !in.rate || !in.channels)
        return refuse("format not for an Android route", true);
    if (home())
        i32_ = stream_->has_i32();
    copy_ = copy_ramp_ && route_enc_ >= 0;
    uint32_t channels = copy_ || in.channels >= 2 ? in.channels : 2;
    StreamConfig c;
    c.channels = channels;
    c.rate = in.rate;
    c.enc = choose(in);
    c.device = device_.load();
    if (!launch(c, up))
        return no_answer();
    if (fixed_ && !copy_) {
        if (!up)
            return refuse("stream open failed", false);
        c.rate = rate_;
        if (c.rate != in.rate && channels != 2)
            return refuse("rate stage refused", true);
    } else {
        uint32_t ceil = 0;
        if (!copy_ && in.rate > kProbeAbove) {
            auto known = up ? ceilings_.find(dev_) : ceilings_.end();
            if (known != ceilings_.end()) {
                ceil = known->second;
            } else {
                if (up)
                    drop(true);
                up = false;
                if (!ceiling(ceil))
                    return no_answer();
            }
        }
        uint32_t down = down_rate(in, channels, ceil);
        if (ceil && in.rate > ceil && !down)
            return refuse("rate above the ceiling", true);
        c.rate = down ? down : in.rate;
        if (up && c.rate != in.rate) {
            drop(true);
            up = false;
        }
        if (!up && !launch(c, up))
            return no_answer();
        if (!up)
            return refuse("stream open failed", false);
        if (rate_ != c.rate)
            return refuse("rate refined away", true);
    }
    if (c.rate == in.rate)
        stage_.off();
    else if (!stage_.setup(in.rate, c.rate))
        return refuse("rate stage refused", true);
    if (c.rate != in.rate)
        fd::log_info("funeplayer: sink rate %u to %u\n", in.rate, c.rate);
    cfg_ = c;
    fmt_ = enc_source(c.enc);
    in_rate_ = in.rate;
    uint32_t g = std::gcd(in.rate, c.rate);
    num_ = in.rate / g;
    den_ = c.rate / g;
    frame_bytes_ = channels * fa::out_bytes(fmt_);
    block_ = fa::sink_geometry(in.rate, req, 0, 0, 0, 0).period;
    hold_ = copy_ ? uint32_t(uint64_t(c.rate) * kSinkRampMs / 1000) : 0;
    held_ = 0;
    hold_buf_.assign(size_t(hold_ + kChunk) * frame_bytes_, 0);
    work_.assign(size_t(kChunk) * frame_bytes_, 0);
    conv_.assign(size_t(kChunk) * channels * 4, 0);
    auto l = latency_.find(LatencyKey(copy_, dev_, c.rate));
    measured_ = l != latency_.end();
    latency_now_ = measured_ ? l->second : 0;
    buffer_ = stream_->set_buffer(measured_ ? budget(latency_now_) : kBursts * burst_);
    gain_.setup(c.rate, gain_index_, duck_ && !copy_);
    int app = kUnityIndex - gain_index_.load();
    log_balance(bal_left_, bal_right_, -1, -1, app + bal_left_, app + bal_right_);
    restart();
    started_ = false;
    start_ns_ = 0;
    win_ = 0;
    drained_ = false;
    int32_t id = c.device <= 0 && (dev_ == 0 || moved_) ? start_id_ : dev_;
    std::unique_lock<std::mutex> pin(bt_mu_);
    pinned_ = true;
    open_id_ = id;
    bool answer = dac_l(id);
    dac_ = answer;
    pin.unlock();
    fd::log_info("funeplayer: sink open routed %d named %d dac %d\n", int(id), int(c.device), answer ? 1 : 0);
    open_ = true;
    live_ = true;
    publish();
    info.format = fmt_;
    info.channels = channels;
    info.period = block_;
    info.buffer = uint32_t(std::min<uint64_t>((uint64_t(buffer_ + hold_) * num_ + den_ - 1) / den_, UINT32_MAX));
    return true;
}

bool AAudioSink::retune(const fa::PcmFormat& in, fa::SinkInfo& info)
{
    if (!open_ || copy_ramp_ || stalled() || keep_->abort || (in.pad & fa::kDopFlag))
        return false;
    uint32_t delay = 0;
    timespec ts{};
    position(delay, ts);
    if (bound_)
        return false;
    uint32_t channels = in.channels < 2 ? 2 : in.channels;
    auto known = ceilings_.find(dev_);
    uint32_t ceil = in.rate > kProbeAbove && known != ceilings_.end() ? known->second : 0;
    uint32_t target = ceil && in.rate > ceil ? down_rate(in, channels, ceil) : in.rate;
    if (fixed_ && (keep_rate_ || in.rate == in_rate_))
        target = cfg_.rate;
    if (channels != cfg_.channels || choose(in) != cfg_.enc || target != cfg_.rate ||
        (!stage_.active() && in.rate == cfg_.rate) || (in.rate != cfg_.rate && channels != 2))
        return false;
    if (stage_.active() && !stage_.flush(fmt_, put, this))
        return false;
    if (in.rate == cfg_.rate)
        stage_.off();
    else if (!stage_.setup(in.rate, cfg_.rate)) {
        publish();
        return false;
    }
    publish();
    lo_out_ = hi_out_;
    lo_in_ = hi_in_;
    lo_num_ = num_;
    lo_den_ = den_;
    hi_out_ = sent_;
    hi_in_ = handed_;
    bound_ = true;
    in_rate_ = in.rate;
    uint32_t g = std::gcd(in.rate, cfg_.rate);
    num_ = in.rate / g;
    den_ = cfg_.rate / g;
    block_ = fa::sink_geometry(in.rate, fa::SinkRequest{}, 0, 0, 0, 0).period;
    if (measured_)
        resize(budget(latency_now_));
    info.format = fmt_;
    info.channels = channels;
    info.period = block_;
    info.buffer = uint32_t(std::min<uint64_t>((uint64_t(buffer_ + hold_) * num_ + den_ - 1) / den_, UINT32_MAX));
    return true;
}

int64_t AAudioSink::played(int64_t now)
{
    if (!stream_)
        return played_;
    int64_t p = stream_->read() - zero_;
    int64_t f = 0, ns = 0;
    if (started_ && stream_->timestamp(f, ns))
        p = f - zero_ + (now > ns ? (now - ns) * cfg_.rate / kSecNs : 0);
    played_ = std::max<int64_t>(0, std::min({p, sent_, stream_->read() - zero_}));
    return played_;
}

void AAudioSink::measure()
{
    if (!started_ || !stream_)
        return;
    int64_t f = 0, ns = 0;
    if (!stream_->timestamp(f, ns))
        return;
    int64_t now = clock_->now_ns();
    int64_t presented = f + (now > ns ? (now - ns) * cfg_.rate / kSecNs : 0);
    int64_t l = std::max<int64_t>(0, stream_->read() - presented);
    if (now - start_ns_ < kSettleNs) {
        win_ = std::max(win_, l);
        return;
    }
    int64_t top = std::max(win_, l);
    win_ = 0;
    if (measured_ && top <= int64_t(latency_now_))
        return;
    measured_ = true;
    latency_now_ = uint32_t(top);
    latency_[LatencyKey(copy_, dev_, cfg_.rate)] = latency_now_;
    if (!copy_)
        resize(budget(latency_now_));
}

void AAudioSink::resize(uint32_t frames)
{
    if (bound_ && frames > buffer_) {
        pending_ = frames;
        return;
    }
    pending_ = 0;
    buffer_ = stream_->set_buffer(frames);
}

bool AAudioSink::push(const uint8_t* p, uint32_t frames)
{
    uint32_t fb = cfg_.channels * enc_bytes(cfg_.enc);
    int64_t moved = clock_->now_ns();
    left_ = frames;
    while (left_) {
        if (keep_->abort)
            return false;
        int32_t r = stream_->write(p, left_, 0);
        if (r > 0) {
            sent_ += r;
            p += size_t(r) * fb;
            left_ -= uint32_t(r);
        }
        if (r < 0 || gone()) {
            lose();
            return false;
        }
        int64_t now = clock_->now_ns();
        if (r > 0) {
            moved = now;
        } else if (started_) {
            armed_ = armed_ || stream_->read() != start_read_ || now - start_ns_ > kArmNs;
            if (armed_ && now - moved > stall_ns()) {
                lose();
                return false;
            }
        }
        if (left_ && !started_) {
            if (!begin()) {
                if (!keep_->abort)
                    lose();
                return false;
            }
            moved = clock_->now_ns();
        }
        if (left_ && started_)
            clock_->wait(frames_ns(burst_, cfg_.rate));
    }
    return true;
}

bool AAudioSink::emit(const uint8_t* p, uint32_t frames, uint32_t fade)
{
    for (uint32_t done = 0; done < frames;) {
        if (stalled()) {
            left_ = frames - done;
            return false;
        }
        uint32_t m = std::min(kChunk, frames - done);
        const uint8_t* src = p + size_t(done) * frame_bytes_;
        const uint8_t* out = src;
        gain_.aim(gain_index_);
        gain_.duck(duck_ && !copy_);
        gain_.offsets(bal_left_, bal_right_);
        if (fade || !gain_.unity() || !enc_copies(cfg_.enc)) {
            memcpy(work_.data(), src, size_t(m) * frame_bytes_);
            gain_.run(work_.data(), fmt_, m, cfg_.channels, fade, done);
            to_enc(work_.data(), fmt_, m * cfg_.channels, cfg_.enc, conv_.data());
            out = conv_.data();
        }
        if (out_tap_)
            out_tap_->add(out, size_t(m) * cfg_.channels * enc_bytes(cfg_.enc));
        if (!push(out, m)) {
            left_ += frames - done - m;
            return false;
        }
        done += m;
    }
    return true;
}

bool AAudioSink::take(const uint8_t* p, uint32_t frames)
{
    if (!copy_)
        return emit(p, frames);
    for (uint32_t done = 0; done < frames;) {
        uint32_t m = std::min(kChunk, frames - done);
        memcpy(hold_buf_.data() + size_t(held_) * frame_bytes_, p + size_t(done) * frame_bytes_,
               size_t(m) * frame_bytes_);
        held_ += m;
        done += m;
        if (held_ <= hold_)
            continue;
        uint32_t over = held_ - hold_;
        if (!emit(hold_buf_.data(), over)) {
            left_ = frames - done;
            return false;
        }
        memmove(hold_buf_.data(), hold_buf_.data() + size_t(over) * frame_bytes_, size_t(hold_) * frame_bytes_);
        held_ = hold_;
    }
    return true;
}

bool AAudioSink::put(void* ctx, const uint8_t* bytes, uint32_t frames)
{
    return static_cast<AAudioSink*>(ctx)->take(bytes, frames);
}

int AAudioSink::write(const void* data, uint32_t frames)
{
    if (!open_ || keep_->abort)
        return -1;
    if (stalled()) {
        if (!lost_)
            lose();
        fa::sleep_us(long(uint64_t(frames) * 1000000 / in_rate_));
        return -1;
    }
    if (in_tap_)
        in_tap_->add(data, size_t(frames) * frame_bytes_);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint32_t used = frames;
    left_ = 0;
    bool ok = stage_.active() ? stage_.run(p, frames, fmt_, put, this, &used) : take(p, frames);
    uint32_t back = stage_.active() ? uint32_t((uint64_t(left_) * num_ + den_ - 1) / den_) : left_;
    uint32_t took = ok ? frames : used > back && stalled() ? used - back : 0;
    handed_ += took;
    measure();
    if (stream_) {
        int64_t queued = std::max<int64_t>(0, stream_->written() - stream_->read());
        ahead_ms_ = uint32_t(frames_ns(queued, cfg_.rate) * 1000 / kSecNs);
    }
    if (ok)
        return int(frames);
    return took ? int(took) : -1;
}

bool AAudioSink::position(uint32_t& delay, timespec& ts)
{
    if (!open_)
        return false;
    if (gone() && !lost_)
        lose();
    home();
    measure();
    int64_t now = clock_->now_ns();
    int64_t p = played(now);
    if (bound_ && p >= hi_out_ && stream_) {
        bound_ = false;
        if (pending_)
            resize(pending_);
    }
    int64_t d = std::max<int64_t>(0, handed_ - presented_in(p));
    delay = uint32_t(std::min<int64_t>(d, UINT32_MAX));
    ts = timespec{time_t(now / kSecNs), long(now % kSecNs)};
    return true;
}

int64_t AAudioSink::presented_in(int64_t out) const
{
    if (out < hi_out_)
        return std::min(hi_in_, lo_in_ + (out - lo_out_) * lo_num_ / lo_den_);
    return hi_in_ + (out - hi_out_) * num_ / den_;
}

int64_t AAudioSink::stall_ns() const
{
    return std::max(bound_ns(), kStallFloorNs);
}

int64_t AAudioSink::bound_ns() const
{
    if (!measured_)
        return 2 * frames_ns(buffer_ + hold_, cfg_.rate) + kDrainSlackNs;
    int64_t queued = std::max<int64_t>(0, stream_->written() - stream_->read());
    return frames_ns(queued + latency_now_, cfg_.rate) + kStopSlackNs;
}

bool AAudioSink::out_held(bool fade)
{
    uint32_t n = held_;
    held_ = 0;
    return !n || emit(hold_buf_.data(), n, fade ? n : 0);
}

bool AAudioSink::flush()
{
    if (!open_ || stalled() || !home())
        return true;
    if (copy_) {
        out_held(true);
        if (stalled() || !control(&OutStream::stop))
            return true;
    } else if (!control(&OutStream::pause) || !control(&OutStream::flush)) {
        return true;
    }
    stage_.reset();
    held_ = 0;
    restart();
    started_ = false;
    if (copy_)
        begin();
    drained_ = false;
    return true;
}

void AAudioSink::drain()
{
    if (!open_ || stalled() || keep_->abort)
        return;
    if (stage_.active())
        stage_.flush(fmt_, put, this);
    out_held(false);
    if (!started_ && sent_ && !stalled())
        begin();
    if (started_ && !stalled())
        control(&OutStream::stop);
    drained_ = true;
    ahead_ms_ = 0;
}

void AAudioSink::publish()
{
    shown_rate_ = cfg_.rate;
    shown_resampled_ = stage_.active();
}

void AAudioSink::shut()
{
    if (stream_)
        xruns_ = stream_->xruns();
    xruns_base_ += xruns_;
    xruns_ = 0;
    drop(!stalled());
    stage_.reset();
    stage_.off();
    publish();
    held_ = 0;
    bound_ = false;
    pending_ = 0;
    open_ = false;
    live_ = false;
    started_ = false;
    ahead_ms_ = 0;
    std::lock_guard<std::mutex> l(bt_mu_);
    pinned_ = false;
    unpinned_l();
}

void AAudioSink::halt()
{
    home();
    fd::log_info("funeplayer: sink close presented %lld of %lld\n",
                 static_cast<long long>(presented_in(played(clock_->now_ns()))),
                 static_cast<long long>(handed_));
    if (drained_ || stalled() || keep_->abort || !stream_)
        return;
    if (copy_) {
        out_held(true);
        if (!stalled())
            control(&OutStream::stop);
    } else if (control(&OutStream::pause)) {
        control(&OutStream::flush);
    }
}

void AAudioSink::close()
{
    if (!open_)
        return;
    halt();
    shut();
}

uint32_t AAudioSink::xruns() const
{
    if (open_ && stream_)
        xruns_ = stream_->xruns();
    return xruns_base_ + (open_ ? xruns_ : 0);
}

}
