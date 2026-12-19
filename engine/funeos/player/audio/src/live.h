#pragma once
#include <cstdint>
#include <cstring>
#include "resample.h"

namespace fa {

constexpr uint8_t kLiveFlag = 1;
constexpr uint8_t kLivePaced = 2;
constexpr uint8_t kLiveMix = 64;
constexpr uint32_t kLiveTrack = 0xffffffffu;
constexpr uint32_t kLiveGen = 1u << 31;
constexpr int32_t kLiveClampPpb = 1000000;
constexpr uint32_t kLiveSinkFrames = 4096;
constexpr uint32_t kLiveEmaSeconds = 3;
constexpr uint32_t kLiveSettleMs = 2500;
constexpr uint32_t kLiveRampMs = 5;

struct LivePRow {
    uint32_t period_us;
    uint32_t prebuffer_ms;
};

struct LiveParams {
    uint32_t prebuffer_ms = 200;
    uint32_t band_ms = 60;
    bool paced = false;
    uint32_t margin_ms = 120;
    uint32_t period = 0;
    uint32_t periods = 0;
    const LivePRow* rows = nullptr;
    uint32_t nrows = 0;
};

constexpr uint32_t live_period_us(uint32_t rate, uint32_t period)
{
    return rate ? uint32_t(uint64_t(period) * 1000000 / rate) : 0;
}

constexpr uint32_t live_prebuffer_ms(const LiveParams& p, uint32_t rate, uint32_t period)
{
    if (!p.nrows || !rate || !period)
        return p.prebuffer_ms;
    uint32_t t = live_period_us(rate, period);
    for (uint32_t i = 0; i < p.nrows; i++)
        if (p.rows[i].period_us >= t)
            return p.rows[i].prebuffer_ms;
    const LivePRow& last = p.rows[p.nrows - 1];
    return last.prebuffer_ms + (t - last.period_us + 999) / 1000;
}

constexpr LiveParams live_at(const LiveParams& p, uint32_t rate, uint32_t period)
{
    LiveParams q = p;
    q.prebuffer_ms = live_prebuffer_ms(p, rate, period);
    return q;
}

inline uint32_t live_sink_frames(const LiveParams& p)
{
    return p.period ? p.period * (p.periods ? p.periods : 4) : kLiveSinkFrames;
}

inline uint32_t live_plan(uint32_t rate, const LiveParams& p, uint32_t buffer)
{
    return rate * p.prebuffer_ms / 1000 + buffer + kRsServoTaps / 2;
}

class LiveDelayEma {
public:
    void start(uint32_t rate)
    {
        tau_ = int64_t(rate ? rate : 1) * kLiveEmaSeconds;
        seed_ = true;
    }

    void reseed() { seed_ = true; }
    bool seeding() const { return seed_; }

    uint32_t update(uint32_t frames, uint32_t block)
    {
        int64_t x = int64_t(frames) << 16;
        if (seed_)
            q_ = x;
        else
            q_ += (x - q_) * (int64_t(block) < tau_ ? int64_t(block) : tau_) / tau_;
        seed_ = false;
        return uint32_t((q_ + (1 << 15)) >> 16);
    }

private:
    int64_t tau_ = 44100 * kLiveEmaSeconds, q_ = 0;
    bool seed_ = true;
};

inline void live_to_ring(const uint8_t* in, uint32_t samples, uint8_t bytes, uint8_t bits, uint8_t* out)
{
    if (bytes == 2 || bits == 32) {
        memcpy(out, in, size_t(samples) * bytes);
        return;
    }
    const int32_t* s = reinterpret_cast<const int32_t*>(in);
    int32_t* d = reinterpret_cast<int32_t*>(out);
    for (uint32_t i = 0; i < samples; i++)
        d[i] = int32_t(uint32_t(s[i]) << 8);
}

class LiveServo {
public:
    static constexpr int64_t kKpPpb = 4000000;
    static constexpr int64_t kTiSeconds = 30;

    void start(uint32_t rate, const LiveParams& p)
    {
        rate_ = rate;
        p_ = rate * p.prebuffer_ms / 1000;
        b_ = rate * p.band_ms / 1000;
        if (!b_)
            b_ = 1;
        m_ = rate * p.margin_ms / 1000;
        tau_ = int64_t(rate ? rate : 1) * kLiveEmaSeconds;
        ema_ = int64_t(p_) << 8;
        integ_ = 0;
    }

    void retarget(uint32_t rate, const LiveParams& p)
    {
        uint32_t b = b_;
        int64_t integ = integ_, ema = ema_;
        start(rate, p);
        integ_ = integ * b_ / b;
        ema_ = ema;
    }

    void restart(uint32_t fill) { ema_ = int64_t(fill) << 8; }

    int32_t update(uint32_t fill, uint32_t block, bool integrate = true)
    {
        ema_ += ((int64_t(fill) << 8) - ema_) * (int64_t(block) < tau_ ? int64_t(block) : tau_) / tau_;
        int64_t err = (ema_ >> 8) - int64_t(p_);
        int64_t ti = int64_t(rate_) * kTiSeconds;
        int64_t lim = int64_t(kLiveClampPpb) * b_ * ti / kKpPpb;
        if (integrate)
            integ_ += err * block;
        integ_ = integ_ > lim ? lim : integ_ < -lim ? -lim : integ_;
        int64_t e = (err * kKpPpb + integ_ * kKpPpb / ti) / b_;
        return int32_t(e > kLiveClampPpb ? kLiveClampPpb : e < -kLiveClampPpb ? -kLiveClampPpb : e);
    }

    uint32_t prebuffer() const { return p_; }
    uint32_t fill() const { return uint32_t(ema_ >> 8); }
    uint32_t band() const { return b_; }
    uint32_t cap() const { return p_ + m_; }

private:
    uint32_t rate_ = 44100, p_ = 0, b_ = 1, m_ = 0;
    int64_t ema_ = 0, integ_ = 0, tau_ = 44100 * kLiveEmaSeconds;
};

}
