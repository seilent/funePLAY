#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <tuple>
#include <vector>

#include "../funeos/player/audio/src/ratestage.h"
#include "../funeos/player/audio/src/sink.h"
#include "aaudio_convert.h"
#include "sinkgain.h"
#include "taps.h"

namespace fp {

constexpr uint32_t kBursts = 2;

struct StreamConfig {
    uint32_t rate = 0;
    uint32_t channels = 2;
    Enc enc = Enc::I16;
    int32_t device = 0;
};

class StreamClock {
public:
    virtual ~StreamClock() {}
    virtual int64_t now_ns() const = 0;
    virtual void wait(int64_t ns) = 0;
    virtual void wait_on(std::condition_variable& cv, std::unique_lock<std::mutex>& l, int64_t ns) = 0;
};

std::shared_ptr<StreamClock> mono_clock();

class OutStream {
public:
    virtual ~OutStream() {}
    virtual bool open(const StreamConfig& c, std::shared_ptr<std::atomic<bool>> gone) = 0;
    virtual void close() = 0;
    virtual uint32_t rate() const = 0;
    virtual int32_t device() const = 0;
    virtual uint32_t burst() const = 0;
    virtual uint32_t capacity() const = 0;
    virtual uint32_t set_buffer(uint32_t frames) = 0;
    virtual int32_t write(const void* data, uint32_t frames, int64_t timeout_ns) = 0;
    virtual bool start() = 0;
    virtual bool pause(int64_t timeout_ns, const std::atomic<bool>* quit) = 0;
    virtual bool flush(int64_t timeout_ns, const std::atomic<bool>* quit) = 0;
    virtual bool stop(int64_t timeout_ns, const std::atomic<bool>* quit) = 0;
    virtual int64_t written() const = 0;
    virtual int64_t read() const = 0;
    virtual bool timestamp(int64_t& frame, int64_t& ns) const = 0;
    virtual uint32_t xruns() const = 0;
    virtual bool has_i32() const = 0;
    virtual std::shared_ptr<StreamClock> clock() const = 0;
    virtual bool fixed_rate() const { return false; }
};

std::unique_ptr<OutStream> make_aaudio_stream();

constexpr int32_t kTrackRefused = -1;

struct SlesHost {
    std::function<void*()> attach;
    std::function<int32_t(void*, int32_t)> route;
    std::function<int32_t(void*, int64_t, int32_t)> arm;
    std::function<void(void*, int64_t)> disarm;
};

std::unique_ptr<OutStream> make_opensl_stream(SlesHost host);
void opensl_routed(int64_t handle, int32_t gen, int32_t id);

class AAudioSink : public fa::Sink {
public:
    explicit AAudioSink(std::unique_ptr<OutStream> stream);
    ~AAudioSink() override;
    AAudioSink(const AAudioSink&) = delete;
    AAudioSink& operator=(const AAudioSink&) = delete;

    bool open(const fa::PcmFormat& in, fa::SinkInfo& info, const fa::SinkRequest& req = fa::SinkRequest{}) override;
    bool prepare() override { return open_; }
    int write(const void* data, uint32_t frames) override;
    bool position(uint32_t& delay, timespec& ts) override;
    bool flush() override;
    void drain() override;
    void close() override;
    uint32_t xruns() const override;
    bool stalled() const override;
    bool retune(const fa::PcmFormat& in, fa::SinkInfo& info) override;
    bool open_refused() const override { return refused_; }
    bool dac() const override { return dac_.load(); }

    bool rerouted() const { return rerouted_.load() || (gone_.load() && reroute_.load()); }
    bool disconnected() const { return gone_.load(); }
    void abort();
    void signal();
    bool wait_for(const std::function<bool()>& done, int64_t timeout_ns);
    void set_copy_ramp(bool on) { copy_ramp_ = on; }
    void set_route_enc(bool on, Enc e = Enc::I16) { route_enc_ = on ? int(e) : -1; }
    void set_dsp(bool on) { dsp_ = on; }
    void set_reroute(bool on) { reroute_ = on; }
    void set_keep_rate(bool on) { keep_rate_ = on; }
    void set_gain(int index) { gain_index_ = index; }
    void set_duck(bool on) { duck_ = on; }
    void set_device(int32_t id);
    void set_bt_outs(std::vector<int32_t> ids);
    int32_t open_id() const { return open_id_.load(); }
    void set_balance(int left, int right, bool shown);
    bool named() const { return device_.load() > 0; }
    void set_taps(Tap* in, Tap* out)
    {
        in_tap_ = in;
        out_tap_ = out;
    }

    bool resampled() const { return shown_resampled_.load(); }
    uint32_t out_rate() const { return shown_rate_.load(); }
    uint32_t channels() const { return cfg_.channels; }
    int32_t device() const { return open_ ? dev_ : -1; }
    Enc encoding() const { return cfg_.enc; }
    uint32_t buffer_frames() const { return buffer_; }
    uint32_t held_frames() const { return held_; }
    uint32_t latency_frames() const { return latency_now_; }
    uint32_t ahead_ms() const { return ahead_ms_.load(); }
    const char* error() const { return error_.load(); }

private:
    using LatencyKey = std::tuple<bool, int32_t, uint32_t>;
    struct Job;
    struct Keeper;

    static void keep(std::shared_ptr<Keeper> k);
    void post(const std::shared_ptr<Job>& j);
    bool call(const std::shared_ptr<Job>& j, int64_t bound);
    bool home();
    bool gone() const;
    bool launch(const StreamConfig& c, bool& up);
    bool control(bool (OutStream::*f)(int64_t, const std::atomic<bool>*));
    void drop(bool wait);
    void halt();
    Enc choose(const fa::PcmFormat& in) const;
    bool ceiling(uint32_t& found);
    uint32_t down_rate(const fa::PcmFormat& in, uint32_t channels, uint32_t ceil) const;
    uint32_t budget(uint32_t latency) const;
    int64_t played(int64_t now);
    int64_t presented_in(int64_t out) const;
    int64_t stall_ns() const;
    void measure();
    void resize(uint32_t frames);
    void restart();
    bool begin();
    void lose();
    bool push(const uint8_t* p, uint32_t frames);
    bool emit(const uint8_t* p, uint32_t frames, uint32_t fade = 0);
    bool take(const uint8_t* p, uint32_t frames);
    bool out_held(bool fade);
    int64_t bound_ns() const;
    void shut();
    void publish();
    bool dac_l(int32_t id) const;
    void unpinned_l();
    static bool put(void* ctx, const uint8_t* bytes, uint32_t frames);

    std::unique_ptr<OutStream> stream_;
    bool fixed_ = false;
    std::shared_ptr<StreamClock> clock_;
    std::shared_ptr<Keeper> keep_;
    std::thread keeper_;
    std::shared_ptr<std::atomic<bool>> flag_;
    fa::RateStage stage_;
    Gain gain_;
    StreamConfig cfg_;
    fa::OutFormat fmt_ = fa::OutFormat::S16;
    uint32_t in_rate_ = 0, num_ = 1, den_ = 1, frame_bytes_ = 4, block_ = 0;
    uint32_t buffer_ = 0, hold_ = 0, held_ = 0, pending_ = 0, left_ = 0;
    std::vector<uint8_t> hold_buf_, work_, conv_;
    int64_t zero_ = 0, sent_ = 0, played_ = 0;
    int64_t start_ns_ = 0, win_ = 0, start_read_ = 0;
    int64_t handed_ = 0;
    int64_t lo_out_ = 0, lo_in_ = 0, hi_out_ = 0, hi_in_ = 0;
    uint32_t lo_num_ = 1, lo_den_ = 1;
    bool armed_ = false, keep_rate_ = false;
    uint32_t latency_now_ = 0;
    bool open_ = false, started_ = false, drained_ = false, measured_ = false, copy_ = false, bound_ = false;
    bool refused_ = false, i32_ = false;
    uint32_t rate_ = 0, burst_ = 0, cap_ = 0;
    int32_t dev_ = -1;
    uint32_t xruns_base_ = 0;
    mutable uint32_t xruns_ = 0;
    std::map<int32_t, uint32_t> ceilings_;
    std::map<LatencyKey, uint32_t> latency_;
    std::atomic<bool> lost_{false}, rerouted_{false};
    mutable std::atomic<bool> gone_{false};
    std::atomic<bool> copy_ramp_{false}, dsp_{false}, reroute_{false};
    std::atomic<int> route_enc_{-1};
    std::atomic<int> gain_index_{kUnityIndex};
    std::atomic<bool> duck_{false};
    std::atomic<uint32_t> ahead_ms_{0};
    std::atomic<int32_t> device_{0};
    std::atomic<int> bal_left_{0}, bal_right_{0};
    std::atomic<bool> live_{false};
    std::atomic<uint32_t> shown_rate_{0};
    std::atomic<bool> shown_resampled_{false};
    std::atomic<const char*> error_{""};
    std::mutex bt_mu_;
    std::vector<int32_t> bt_ids_;
    bool pinned_ = false;
    int32_t start_id_ = 0;
    bool moved_ = false;
    std::atomic<int32_t> open_id_{0};
    std::atomic<bool> dac_{true};
    std::mutex wait_mu_;
    std::condition_variable wait_cv_;
    Tap* in_tap_ = nullptr;
    Tap* out_tap_ = nullptr;
};

}
