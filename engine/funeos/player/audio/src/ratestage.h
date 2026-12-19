#pragma once
#include <cstdint>
#include "dither.h"
#include "resample.h"
#include "sink.h"

namespace fa {

constexpr uint32_t kStageCoefCap = 4096;
constexpr uint32_t kStageChunk = 512;
constexpr uint32_t kStageOut = kStageChunk * 8 + 64;

void q27_in(const void* data, uint32_t frames, OutFormat f, int32_t* q27);
uint32_t q27_out(const int32_t* q27, uint32_t frames, OutFormat f, int32_t gain, uint8_t* out, Tpdf* dither);

using StagePut = bool (*)(void* ctx, const uint8_t* bytes, uint32_t frames);

class RateStage {
public:
    explicit RateStage(uint32_t coef_cap = kStageCoefCap);
    ~RateStage();
    RateStage(const RateStage&) = delete;
    RateStage& operator=(const RateStage&) = delete;

    static bool fits(uint32_t in_rate, uint32_t out_rate) { return Resampler::fits(in_rate, out_rate, kStageCoefCap); }
    bool setup(uint32_t in_rate, uint32_t out_rate);
    void off();
    void reset();
    bool active() const { return rs_.active(); }
    bool folded() const { return rs_.folded(); }
    bool halved() const { return rs_.halved(); }
    uint32_t buffered() const { return rs_.buffered(); }
    uint32_t delay() const { return rs_.active() ? rs_.buffered() : 0; }
    bool steps(uint32_t& out, uint32_t& in) const { return rs_.steps(out, in); }
    bool run(const void* data, uint32_t frames, OutFormat f, StagePut put, void* ctx, uint32_t* used = nullptr);
    bool flush(OutFormat f, StagePut put, void* ctx);
    void require(bool on) { required_ = on; }
    int lock_err() const { return lock_err_; }
    size_t lock_size() const { return lock_size_; }

private:
    Resampler rs_;
    int32_t* q27_ = nullptr;
    int32_t* res_ = nullptr;
    uint8_t* bytes_ = nullptr;
    Tpdf tpdf_{kStageSeed};
    bool locked_ = false;
    bool required_ = false;
    int lock_err_ = 0;
    size_t lock_size_ = 0;
};

}
