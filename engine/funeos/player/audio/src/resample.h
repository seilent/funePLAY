#pragma once
#include <cstddef>
#include <cstdint>

namespace fa {

constexpr uint32_t kRsTaps = 32;
constexpr uint32_t kRsMaxTaps = 288;
constexpr uint32_t kRsServoTaps = 16;
constexpr uint32_t kRsMaxPhases = 1024;
constexpr uint32_t kRsServoPhases = 1024;
constexpr uint32_t kRsServoShift = 14;
constexpr uint32_t kRsCoefCap = 48 * 1024;
constexpr uint32_t kRsServoScale = 1u << 24;
constexpr uint32_t kRsChunk = 8192;
constexpr uint32_t kRsBufFrames = kRsChunk + 2 * kRsMaxTaps;

class Resampler {
public:
    explicit Resampler(uint32_t coef_cap = kRsCoefCap, bool half = false, bool sig = false, bool later = false);
    ~Resampler();
    Resampler(const Resampler&) = delete;
    Resampler& operator=(const Resampler&) = delete;
    void alloc();

    static bool fits(uint32_t in_rate, uint32_t out_rate, uint32_t coef_cap);
    bool setup(uint32_t in_rate, uint32_t out_rate);
    bool setup_servo(uint32_t rate);
    bool servo_at(uint32_t rate)
    {
        if (!active_ || !servo_)
            return false;
        in_rate_ = out_rate_ = rate;
        set_drift(0);
        reset();
        return true;
    }
    bool steps(uint32_t& out, uint32_t& in) const;
    void set_drift(int32_t ppb);
    void reset();
    uint32_t run(const int32_t* in, uint32_t frames, int32_t* out, uint32_t cap, uint32_t* used = nullptr);
    uint32_t flush(int32_t* out, uint32_t cap);
    void cut(uint32_t frames);
    int32_t* window(uint32_t& room);
    uint32_t commit(uint32_t frames, int32_t* out, uint32_t cap);
    uint32_t preview(uint32_t frames, int32_t* out, uint32_t cap);
    uint32_t held_peak() const;

    bool active() const { return active_; }
    bool servo() const { return servo_; }
    bool folded() const { return fold_; }
    bool halved() const { return half_; }
    uint32_t in_rate() const { return in_rate_; }
    uint32_t out_rate() const { return out_rate_; }
    uint32_t taps() const { return taps_; }
    uint32_t buffered() const { return have_ > pos_ ? have_ - pos_ : 0; }
    int32_t held() const { return int32_t(have_ - pos_); }
    int32_t drift() const { return drift_; }
    const int32_t* coef() const { return coef_; }
    size_t coef_bytes() const { return size_t(cap_) * sizeof(int32_t); }
    uint32_t cap() const { return cap_; }
    const int32_t* buf() const { return buf_; }
    size_t buf_bytes() const { return size_t(kRsBufFrames) * 2 * sizeof(int32_t); }

private:
    void design(uint32_t phases, uint32_t taps, uint32_t rows, double fc);
    void compact();
    uint32_t produce(int32_t* out, uint32_t cap, uint32_t end);
    uint32_t produce_half(int32_t* out, uint32_t cap, uint32_t end);

    int32_t* coef_ = nullptr;
    int32_t* buf_ = nullptr;
    int32_t mix_[kRsMaxTaps];
    uint32_t phases_ = 0, taps_ = 0;
    uint32_t in_rate_ = 0, out_rate_ = 0;
    uint32_t step_q_ = 0, step_r_ = 0, den_ = 1;
    uint32_t frac_ = 0, pos_ = 0, have_ = 0;
    int32_t drift_ = 0;
    uint32_t cap_ = 0;
    bool half_rows_ = false, sig_ = false;
    bool active_ = false, servo_ = false, fold_ = false, half_ = false;
};

}
