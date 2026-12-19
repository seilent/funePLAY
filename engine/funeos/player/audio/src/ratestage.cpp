#include "ratestage.h"
#include <cerrno>
#include <sys/mman.h>

namespace fa {

namespace {

int32_t sat(int64_t v, int64_t lo, int64_t hi)
{
    return int32_t(v < lo ? lo : v > hi ? hi : v);
}

}

void q27_in(const void* data, uint32_t frames, OutFormat f, int32_t* q27)
{
    uint32_t n = frames * 2;
    if (f == OutFormat::S16) {
        const int16_t* s = static_cast<const int16_t*>(data);
        for (uint32_t i = 0; i < n; i++)
            q27[i] = int32_t(s[i]) * 4096;
        return;
    }
    const int32_t* s = static_cast<const int32_t*>(data);
    for (uint32_t i = 0; i < n; i++)
        q27[i] = f == OutFormat::S24 ? s[i] * 16 : s[i] >> 4;
}

uint32_t q27_out(const int32_t* q27, uint32_t frames, OutFormat f, int32_t gain, uint8_t* out, Tpdf* dither)
{
    uint32_t n = frames * 2;
    bool unity = gain == (1 << 29);
    if (f == OutFormat::S16) {
        int16_t* o = reinterpret_cast<int16_t*>(out);
        for (uint32_t i = 0; i < n; i++) {
            int64_t v = unity ? q27[i] : (int64_t(q27[i]) * gain) >> 29;
            if (dither)
                v += dither->next() >> 4;
            o[i] = int16_t(sat((v + (1 << 11)) >> 12, -32768, 32767));
        }
        return n * 2;
    }
    int32_t* o = reinterpret_cast<int32_t*>(out);
    for (uint32_t i = 0; i < n; i++) {
        int64_t v = unity ? q27[i] : (int64_t(q27[i]) * gain) >> 29;
        if (f == OutFormat::S24)
            o[i] = sat((v + 8) >> 4, -(1 << 23), (1 << 23) - 1);
        else
            o[i] = int32_t(uint32_t(sat(v, -(1 << 27), (1 << 27) - 1)) << 4);
    }
    return n * 4;
}

RateStage::RateStage(uint32_t coef_cap) : rs_(coef_cap, true)
{
    q27_ = new int32_t[kStageChunk * 2];
    res_ = new int32_t[kStageOut * 2];
    bytes_ = new uint8_t[kStageOut * 8];
}

RateStage::~RateStage()
{
    delete[] q27_;
    delete[] res_;
    delete[] bytes_;
}

bool RateStage::setup(uint32_t in_rate, uint32_t out_rate)
{
    lock_err_ = 0;
    if (!Resampler::fits(in_rate, out_rate, rs_.cap()))
        return false;
    if (!rs_.coef() || !rs_.buf()) {
        lock_err_ = ENOMEM;
        lock_size_ = rs_.coef() ? rs_.buf_bytes() : rs_.coef_bytes();
        return false;
    }
    if (!rs_.setup(in_rate, out_rate))
        return false;
    if (rs_.active() && !locked_) {
        const void* p[] = {rs_.coef(), rs_.buf(), q27_, res_, bytes_};
        size_t n[] = {rs_.coef_bytes(), rs_.buf_bytes(), kStageChunk * 2 * sizeof(int32_t),
                      kStageOut * 2 * sizeof(int32_t), kStageOut * 8};
        for (int i = 0; i < 5; i++)
            if (mlock(p[i], n[i]) != 0 && !lock_err_) {
                lock_err_ = errno;
                lock_size_ = n[i];
            }
        locked_ = !required_ || !lock_err_;
        if (!locked_)
            return false;
    }
    tpdf_.s = kStageSeed;
    return true;
}

void RateStage::off()
{
    rs_.setup(0, 0);
}

void RateStage::reset()
{
    rs_.reset();
}

bool RateStage::run(const void* data, uint32_t frames, OutFormat f, StagePut put, void* ctx, uint32_t* used)
{
    uint32_t fb = out_bytes(f) * 2, done = 0, have = 0;
    Tpdf* dither = f == OutFormat::S16 ? &tpdf_ : nullptr;
    while (done < frames) {
        uint32_t n = frames - done < kStageChunk ? frames - done : kStageChunk;
        q27_in(static_cast<const uint8_t*>(data) + size_t(done) * fb, n, f, q27_);
        uint32_t at = 0;
        while (at < n || have == kStageOut) {
            if (have == kStageOut) {
                if (!put(ctx, bytes_, have)) {
                    if (used)
                        *used = done + at;
                    return false;
                }
                have = 0;
            }
            uint32_t took = 0;
            uint32_t m = rs_.run(q27_ + size_t(at) * 2, n - at, res_, kStageOut - have, &took);
            q27_out(res_, m, f, 1 << 29, bytes_ + size_t(have) * fb, dither);
            at += took;
            have += m;
            if (!took && !m)
                break;
        }
        done += n;
    }
    if (used)
        *used = frames;
    return !have || put(ctx, bytes_, have);
}

bool RateStage::flush(OutFormat f, StagePut put, void* ctx)
{
    uint32_t m = rs_.flush(res_, kStageOut);
    if (!m)
        return true;
    q27_out(res_, m, f, 1 << 29, bytes_, f == OutFormat::S16 ? &tpdf_ : nullptr);
    return put(ctx, bytes_, m);
}

}
