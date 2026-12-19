#include "resample.h"
#include "eq.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace fa {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kCut = 0.92;
constexpr uint32_t kHalfMinOut = 352800;

uint32_t gcd(uint32_t a, uint32_t b)
{
    while (b) {
        uint32_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

int32_t clamp32(int64_t v)
{
    return int32_t(v < INT32_MIN ? INT32_MIN : v > INT32_MAX ? INT32_MAX : v);
}

int32_t dot(const int32_t* c, const int32_t* x, uint32_t n)
{
    int64_t a = int64_t(1) << 29;
    for (uint32_t k = 0; k < n; k += 4) {
        a += int64_t(c[k]) * x[2 * k];
        a += int64_t(c[k + 1]) * x[2 * k + 2];
        a += int64_t(c[k + 2]) * x[2 * k + 4];
        a += int64_t(c[k + 3]) * x[2 * k + 6];
    }
    return clamp32(a >> 30);
}

template <uint32_t S>
int32_t fold(const int32_t* c, const int32_t* x, uint32_t h)
{
    int64_t a = int64_t(1) << 29;
    uint32_t k = 0, j = 4 * h;
    for (; k + 4 * S <= h; k += 4 * S, j -= 8 * S) {
        a += int64_t(c[k]) * (x[2 * k] + x[j]);
        a += int64_t(c[k + S]) * (x[2 * k + 2 * S] + x[j - 2 * S]);
        a += int64_t(c[k + 2 * S]) * (x[2 * k + 4 * S] + x[j - 4 * S]);
        a += int64_t(c[k + 3 * S]) * (x[2 * k + 6 * S] + x[j - 6 * S]);
    }
    for (; k < h; k += S, j -= 2 * S)
        a += int64_t(c[k]) * (x[2 * k] + x[j]);
    a += int64_t(c[h]) * x[2 * h];
    return clamp32(a >> 30);
}

int32_t half_row(const int32_t* c, const int32_t* x)
{
    int64_t a = int64_t(1) << 29;
    a += int64_t(c[0]) * (x[0] + x[124]);
    a += int64_t(c[2]) * (x[4] + x[120]);
    a += int64_t(c[4]) * (x[8] + x[116]);
    a += int64_t(c[6]) * (x[12] + x[112]);
    a += int64_t(c[8]) * (x[16] + x[108]);
    a += int64_t(c[10]) * (x[20] + x[104]);
    a += int64_t(c[12]) * (x[24] + x[100]);
    a += int64_t(c[14]) * (x[28] + x[96]);
    a += int64_t(c[16]) * (x[32] + x[92]);
    a += int64_t(c[18]) * (x[36] + x[88]);
    a += int64_t(c[20]) * (x[40] + x[84]);
    a += int64_t(c[22]) * (x[44] + x[80]);
    a += int64_t(c[24]) * (x[48] + x[76]);
    a += int64_t(c[26]) * (x[52] + x[72]);
    a += int64_t(c[28]) * (x[56] + x[68]);
    a += int64_t(c[30]) * (x[60] + x[64]);
    a += int64_t(c[31]) * x[62];
    return clamp32(a >> 30);
}

void plan(uint32_t in_rate, uint32_t out_rate, uint32_t& l, uint32_t& m, uint32_t& taps)
{
    uint32_t g = gcd(in_rate, out_rate);
    l = out_rate / g;
    m = in_rate / g;
    if (l > kRsMaxPhases) {
        uint64_t best_err = UINT32_MAX, best_l = 1;
        for (uint32_t cl = 1; cl <= kRsMaxPhases; cl++) {
            uint32_t cm = uint32_t((uint64_t(cl) * in_rate + out_rate / 2) / out_rate);
            if (!cm)
                continue;
            uint64_t err = uint64_t(std::llabs(int64_t(cl) * in_rate - int64_t(cm) * out_rate));
            if (err * best_l < best_err * cl) {
                best_err = err;
                best_l = cl;
                l = cl;
                m = cm;
            }
        }
        uint32_t r = gcd(l, m);
        l /= r;
        m /= r;
    }
    taps = std::min(kRsMaxTaps, std::max(kRsTaps, (kRsTaps * in_rate / out_rate + 7) & ~7u));
}

}

Resampler::Resampler(uint32_t coef_cap, bool half, bool sig, bool later) : cap_(coef_cap), half_rows_(half), sig_(sig)
{
    if (!later)
        alloc();
}

void Resampler::alloc()
{
    if (!coef_)
        coef_ = static_cast<int32_t*>(calloc(cap_, sizeof(int32_t)));
    if (!buf_)
        buf_ = static_cast<int32_t*>(calloc(size_t(kRsBufFrames) * 2, sizeof(int32_t)));
}

Resampler::~Resampler()
{
    free(coef_);
    free(buf_);
}

void Resampler::design(uint32_t phases, uint32_t taps, uint32_t rows, double fc)
{
    const double a1 = 0.48829, a2 = 0.14128, a3 = 0.01168, a0 = 1.0 - a1 - a2 - a3;
    double half = double(taps / 2 - 1);
    double s_p = sin(kPi * fc * half), c_p = cos(kPi * fc * half);
    double ws_p = sin(2 * kPi * half / taps), wc_p = cos(2 * kPi * half / taps);
    double ds_s = sin(kPi * fc / phases), dc_s = cos(kPi * fc / phases);
    double dw_s = sin(2 * kPi / (double(taps) * phases)), dw_c = cos(2 * kPi / (double(taps) * phases));
    double ks_s = sin(-kPi * fc), kc_s = cos(-kPi * fc);
    double kw_s = sin(-2 * kPi / taps), kw_c = cos(-2 * kPi / taps);
    double row[kRsMaxTaps];
    for (uint32_t p = 0; p < rows; p++) {
        double s = s_p, c = c_p, ws = ws_p, wc = wc_p;
        double sum = 0;
        for (uint32_t k = 0; k < taps; k++) {
            double u = double(p) / phases + half - double(k);
            double sinc = std::fabs(u) < 1e-9 ? 1.0 : s / (kPi * fc * u);
            double w = a0 + a1 * wc + a2 * (2 * wc * wc - 1) + a3 * (4 * wc * wc * wc - 3 * wc);
            if (std::fabs(u) >= taps / 2.0)
                w = 0;
            row[k] = fc * sinc * w;
            sum += row[k];
            double ns = s * kc_s + c * ks_s, nc = c * kc_s - s * ks_s;
            s = ns;
            c = nc;
            double nws = ws * kw_c + wc * kw_s, nwc = wc * kw_c - ws * kw_s;
            ws = nws;
            wc = nwc;
        }
        int32_t* out = coef_ + size_t(p) * taps;
        int64_t total = 0;
        uint32_t peak = 0;
        for (uint32_t k = 0; k < taps; k++) {
            out[k] = int32_t(std::lround(row[k] / sum * double(1 << 30)));
            total += out[k];
            if (std::abs(out[k]) > std::abs(out[peak]))
                peak = k;
        }
        out[peak] += int32_t((int64_t(1) << 30) - total);
        double ns = s_p * dc_s + c_p * ds_s, nc = c_p * dc_s - s_p * ds_s;
        s_p = ns;
        c_p = nc;
        double nws = ws_p * dw_c + wc_p * dw_s, nwc = wc_p * dw_c - ws_p * dw_s;
        ws_p = nws;
        wc_p = nwc;
    }
}

bool Resampler::fits(uint32_t in_rate, uint32_t out_rate, uint32_t coef_cap)
{
    if (!in_rate || !out_rate)
        return false;
    if (in_rate == out_rate)
        return true;
    uint32_t l = 0, m = 0, taps = 0;
    plan(in_rate, out_rate, l, m, taps);
    return l <= kRsMaxPhases && size_t(l) * taps <= coef_cap;
}

bool Resampler::setup(uint32_t in_rate, uint32_t out_rate)
{
    if (active_ && !servo_ && in_rate == in_rate_ && out_rate == out_rate_) {
        reset();
        return true;
    }
    servo_ = false;
    drift_ = 0;
    in_rate_ = in_rate;
    out_rate_ = out_rate;
    if (!in_rate || !out_rate || in_rate == out_rate) {
        active_ = false;
        reset();
        return in_rate && out_rate;
    }
    uint32_t l = 0, m = 0, taps = 0;
    plan(in_rate, out_rate, l, m, taps);
    if (l > kRsMaxPhases || size_t(l) * taps > cap_) {
        active_ = false;
        return false;
    }
    phases_ = l;
    taps_ = taps;
    den_ = l;
    step_q_ = m / l;
    step_r_ = m % l;
    bool hb = half_rows_ && in_rate == 2 * out_rate && out_rate >= kHalfMinOut;
    design(l, taps_, l, (hb ? 1.0 : kCut) * double(std::min(in_rate, out_rate)) / double(in_rate));
    fold_ = l == 1 && !coef_[taps_ - 1];
    for (uint32_t k = 0; fold_ && k < taps_ / 2 - 1; k++)
        fold_ = coef_[k] == coef_[taps_ - 2 - k];
    half_ = fold_ && hb;
    for (uint32_t k = 1; half_ && k < taps_ / 2 - 1; k += 2)
        half_ = !coef_[k];
    active_ = true;
    reset();
    return true;
}

bool Resampler::steps(uint32_t& out, uint32_t& in) const
{
    if (!active_ || servo_)
        return false;
    out = den_;
    in = step_q_ * den_ + step_r_;
    return true;
}

bool Resampler::setup_servo(uint32_t rate)
{
    if ((kRsServoPhases + 1) * kRsServoTaps > cap_)
        return false;
    bool same = active_ && servo_ && rate == in_rate_;
    in_rate_ = out_rate_ = rate;
    servo_ = true;
    fold_ = half_ = false;
    phases_ = kRsServoPhases;
    taps_ = kRsServoTaps;
    den_ = kRsServoScale;
    if (!same)
        design(kRsServoPhases, taps_, kRsServoPhases + 1, kCut);
    active_ = true;
    set_drift(0);
    reset();
    return true;
}

void Resampler::set_drift(int32_t ppb)
{
    drift_ = ppb;
    int64_t step = int64_t(den_) + (int64_t(den_) * ppb + (ppb >= 0 ? 500000000 : -500000000)) / 1000000000;
    step_q_ = uint32_t(step / den_);
    step_r_ = uint32_t(step % den_);
}

void Resampler::reset()
{
    frac_ = 0;
    uint32_t pre = taps_ ? taps_ / 2 - 1 : 0;
    memset(buf_, 0, size_t(pre) * 2 * sizeof(int32_t));
    pos_ = have_ = pre;
}

void Resampler::compact()
{
    uint32_t s = std::min(pos_ - (taps_ / 2 - 1), have_);
    if (!s)
        return;
    memmove(buf_, buf_ + size_t(s) * 2, size_t(have_ - s) * 2 * sizeof(int32_t));
    have_ -= s;
    pos_ -= s;
}

uint32_t Resampler::flush(int32_t* out, uint32_t cap)
{
    if (!active_)
        return 0;
    uint32_t pad = taps_ / 2;
    if (have_ + pad > kRsBufFrames)
        compact();
    uint32_t end = have_;
    memset(buf_ + size_t(have_) * 2, 0, size_t(pad) * 2 * sizeof(int32_t));
    have_ += pad;
    uint32_t made = produce(out, cap, end);
    reset();
    return made;
}

void Resampler::cut(uint32_t frames)
{
    have_ -= std::min(frames, have_);
}

int32_t* Resampler::window(uint32_t& room)
{
    room = kRsBufFrames - have_;
    return buf_ + size_t(have_) * 2;
}

uint32_t Resampler::commit(uint32_t frames, int32_t* out, uint32_t cap)
{
    have_ += frames;
    uint32_t made = produce(out, cap, UINT32_MAX);
    compact();
    return made;
}

uint32_t Resampler::preview(uint32_t frames, int32_t* out, uint32_t cap)
{
    if (!active_)
        return 0;
    uint32_t have = have_, pos = pos_, frac = frac_;
    have_ += frames;
    uint32_t made = produce(out, cap, UINT32_MAX);
    have_ = have;
    pos_ = pos;
    frac_ = frac;
    return made;
}

uint32_t Resampler::held_peak() const
{
    if (!active_)
        return 0;
    uint32_t top = 0;
    for (uint32_t i = (pos_ - (taps_ / 2 - 1)) * 2; i < have_ * 2; i++)
        top = std::max(top, uint32_t(buf_[i] < 0 ? -int64_t(buf_[i]) : int64_t(buf_[i])));
    return top;
}

uint32_t Resampler::produce_half(int32_t* out, uint32_t cap, uint32_t end)
{
    const int32_t* c = coef_;
    const int32_t* b = buf_;
    const uint32_t have = have_, step = step_q_;
    const bool sig = sig_;
    uint32_t pos = pos_, made = 0;
    while (pos + 32 < have && pos < end && made < cap) {
        const int32_t* x = b + size_t(pos - 31) * 2;
        int32_t l = half_row(c, x);
        int32_t r = half_row(c, x + 1);
        out[2 * made] = sig ? clamp_sig(l) : l;
        out[2 * made + 1] = sig ? clamp_sig(r) : r;
        made++;
        pos += step;
    }
    pos_ = pos;
    return made;
}

uint32_t Resampler::produce(int32_t* out, uint32_t cap, uint32_t end)
{
    if (half_ && taps_ == 64)
        return produce_half(out, cap, end);
    uint32_t made = 0;
    const uint32_t t = taps_, back = t / 2 - 1;
    while (pos_ + t / 2 < have_ && pos_ < end && made < cap) {
        const int32_t* x = buf_ + size_t(pos_ - back) * 2;
        const int32_t* c = mix_;
        if (!servo_) {
            c = coef_ + size_t(frac_) * t;
        } else {
            uint32_t idx = frac_ >> kRsServoShift, mu = frac_ & ((1u << kRsServoShift) - 1);
            const int32_t* c0 = coef_ + size_t(idx) * t;
            const int32_t* c1 = c0 + t;
            for (uint32_t k = 0; k < t; k++)
                mix_[k] = c0[k] + int32_t((int64_t(c1[k] - c0[k]) * mu) >> kRsServoShift);
        }
        int32_t l = fold_ ? (half_ ? fold<2>(c, x, back) : fold<1>(c, x, back)) : dot(c, x, t);
        int32_t r = fold_ ? (half_ ? fold<2>(c, x + 1, back) : fold<1>(c, x + 1, back)) : dot(c, x + 1, t);
        out[2 * made] = sig_ ? clamp_sig(l) : l;
        out[2 * made + 1] = sig_ ? clamp_sig(r) : r;
        made++;
        frac_ += step_r_;
        pos_ += step_q_;
        if (frac_ >= den_) {
            frac_ -= den_;
            pos_++;
        }
    }
    return made;
}

uint32_t Resampler::run(const int32_t* in, uint32_t frames, int32_t* out, uint32_t cap, uint32_t* used)
{
    if (!active_) {
        uint32_t n = std::min(frames, cap);
        memcpy(out, in, size_t(n) * 2 * sizeof(int32_t));
        if (used)
            *used = n;
        return n;
    }
    uint32_t made = 0, took = 0;
    while (took < frames && made < cap) {
        uint32_t n = std::min(frames - took, kRsBufFrames - have_);
        memcpy(buf_ + size_t(have_) * 2, in + size_t(took) * 2, size_t(n) * 2 * sizeof(int32_t));
        have_ += n;
        took += n;
        made += produce(out + size_t(made) * 2, cap - made, UINT32_MAX);
        compact();
        if (!n)
            break;
    }
    made += produce(out + size_t(made) * 2, cap - made, UINT32_MAX);
    compact();
    if (used)
        *used = took;
    return made;
}

}
