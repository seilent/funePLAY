#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>
#include "decoder.h"
#include "dsd512fir.h"

namespace fa {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr uint32_t kChunk = 4096;
constexpr uint8_t kSilence = kDsdIdle;
constexpr uint32_t kBlock = 256;
constexpr uint32_t kIdleRun = 4;
constexpr int32_t kCeil = (1 << 23) - 1;
constexpr int32_t kUnity = 1 << 30;
constexpr uint32_t kAhead = kBlock;
constexpr uint32_t kQueue = 8192;
const int32_t kQuiet[kAhead] = {};

uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint64_t le64(const uint8_t* p) { return uint64_t(le32(p)) | uint64_t(le32(p + 4)) << 32; }
uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
uint64_t be64(const uint8_t* p) { return uint64_t(be32(p)) << 32 | be32(p + 4); }
uint16_t be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }

uint8_t reverse(uint8_t b)
{
    b = uint8_t((b & 0xf0) >> 4 | (b & 0x0f) << 4);
    b = uint8_t((b & 0xcc) >> 2 | (b & 0x33) << 2);
    return uint8_t((b & 0xaa) >> 1 | (b & 0x55) << 1);
}

constexpr uint32_t kFirTaps = sizeof kDsd512Fir / sizeof kDsd512Fir[0];
static_assert(kFirTaps % 32 == 0, "each half of the taps fills whole table pairs");

bool fir512(uint32_t k, uint32_t d)
{
    return d < 2 && k >= 8;
}

uint32_t table_bytes(uint32_t k, uint32_t d)
{
    if (fir512(k, d))
        return kFirTaps / 8;
    if (d >= 2)
        return k >= 8 ? 160 : k >= 4 ? 80 : k >= 2 ? 40 : 24;
    return k >= 4 ? 48 : k >= 2 ? 32 : 24;
}

std::vector<double> dsd_coefs(uint32_t rate, uint32_t k, uint32_t d)
{
    const uint32_t n = table_bytes(k, d) * 8;
    std::vector<double> h(n);
    double sum = 0;
    if (fir512(k, d)) {
        for (uint32_t t = 0; t < n; t++) {
            h[t] = kDsd512Fir[t];
            sum += h[t];
        }
    } else {
        double fs = double(rate);
        double fc = (20000.0 + 3.0 * fs / n) / fs;
        double c = (n - 1) / 2.0;
        for (uint32_t t = 0; t < n; t++) {
            double x = t - c;
            double s = x == 0 ? 2 * fc : sin(2 * kPi * fc * x) / (kPi * x);
            double a = 2 * kPi * (t + 0.5) / n;
            double w = 0.35875 - 0.48829 * cos(a) + 0.14128 * cos(2 * a) - 0.01168 * cos(3 * a);
            h[t] = s * w;
            sum += h[t];
        }
    }
    for (double& v : h)
        v /= sum;
    return h;
}

#ifdef __aarch64__
constexpr bool kOffsets = false;
#else
constexpr bool kOffsets = true;
#endif
constexpr int kGroup = 4;

constexpr bool offsets(uint32_t step, bool dop)
{
    return kOffsets && !dop && step <= 4;
}

template <typename Ix>
constexpr int kShift = sizeof(Ix) == 2 ? 2 : 0;

template <typename Ix>
constexpr Ix ix(uint8_t b)
{
    return Ix(b << kShift<Ix>);
}

template <typename Ix>
constexpr uint8_t ix_byte(Ix v)
{
    return uint8_t(v >> kShift<Ix>);
}

template <typename Ix>
inline int32_t tab(const int32_t* t, Ix v)
{
    if constexpr (kShift<Ix> == 2)
        return *reinterpret_cast<const int32_t*>(reinterpret_cast<const char*>(t) + v);
    else
        return t[v];
}

template <int M>
inline int32_t put(int32_t* a, int32_t s)
{
    if constexpr (M == 0)
        return a[0] += s;
    else if constexpr (M == 1)
        return a[0] = s;
    else
        return a[0] = ((M == 2 ? a[0] + s : s) + 16) >> 5;
}

template <int M>
inline void over(int32_t* k, uint32_t i, int32_t& peak, int32_t l, int32_t r)
{
    if constexpr (M >= 2) {
        int32_t p = std::max(std::abs(l), std::abs(r));
        peak = std::max(peak, p);
        if (p > kCeil)
            k[i] = p;
    }
}

template <int S, int C, int M, typename Ix, int... g>
inline void two(const Ix* q0, const Ix* p0, const Ix* q1, const Ix* p1, const int32_t* t, int32_t* a0, int32_t* a1,
                int32_t* k, uint32_t i, int32_t& peak, std::integer_sequence<int, g...>)
{
    int32_t l0 = put<M>(a0, ((tab(t + 256 * g, q0[-g]) + tab(t + 256 * g, p0[g])) + ...));
    int32_t l1 = put<M>(a0 + 1, ((tab(t + 256 * g, q0[S - g]) + tab(t + 256 * g, p0[S + g])) + ...));
    int32_t r0 = 0, r1 = 0;
    if constexpr (C == 2) {
        r0 = put<M>(a1, ((tab(t + 256 * g, q1[-g]) + tab(t + 256 * g, p1[g])) + ...));
        r1 = put<M>(a1 + 1, ((tab(t + 256 * g, q1[S - g]) + tab(t + 256 * g, p1[S + g])) + ...));
    }
    over<M>(k, i, peak, l0, r0);
    over<M>(k, i + 1, peak, l1, r1);
}

template <int C, int M, typename Ix, int... g>
inline void one(const Ix* q0, const Ix* p0, const Ix* q1, const Ix* p1, const int32_t* t, int32_t* a0, int32_t* a1,
                int32_t* k, uint32_t i, int32_t& peak, std::integer_sequence<int, g...>)
{
    int32_t l = put<M>(a0, ((tab(t + 256 * g, q0[-g]) + tab(t + 256 * g, p0[g])) + ...));
    int32_t r = 0;
    if constexpr (C == 2)
        r = put<M>(a1, ((tab(t + 256 * g, q1[-g]) + tab(t + 256 * g, p1[g])) + ...));
    over<M>(k, i, peak, l, r);
}

template <int S, int G, int C, int M, typename Ix>
int32_t pass(const Ix* q0, const Ix* p0, const Ix* q1, const Ix* p1, const int32_t* t, uint32_t n, int32_t* a0,
             int32_t* a1, int32_t* k)
{
    constexpr auto seq = std::make_integer_sequence<int, 2 * G>();
    int32_t peak = 0;
    uint32_t i = 0;
    for (; i + 2 <= n; i += 2, q0 += 2 * S, p0 += 2 * S, q1 += 2 * S, p1 += 2 * S)
        two<S, C, M>(q0, p0, q1, p1, t, a0 + i, a1 + i, k, i, peak, seq);
    if (i < n)
        one<C, M>(q0, p0, q1, p1, t, a0 + i, a1 + i, k, i, peak, seq);
    return peak;
}

template <int S, int G, int C, typename Ix>
int32_t pass_at(bool first, bool last, const Ix* q0, const Ix* p0, const Ix* q1, const Ix* p1, const int32_t* t,
                uint32_t n, int32_t* a0, int32_t* a1, int32_t* k)
{
    if (first)
        return last ? pass<S, G, C, 3>(q0, p0, q1, p1, t, n, a0, a1, k)
                    : pass<S, G, C, 1>(q0, p0, q1, p1, t, n, a0, a1, k);
    return last ? pass<S, G, C, 2>(q0, p0, q1, p1, t, n, a0, a1, k)
                : pass<S, G, C, 0>(q0, p0, q1, p1, t, n, a0, a1, k);
}

template <int S, int G, int C, typename Ix>
int32_t sums(const Ix* q0, const Ix* p0, const Ix* q1, const Ix* p1, const int32_t* t, uint32_t half, uint32_t n,
             int32_t* a0, int32_t* a1, int32_t* k)
{
    int32_t peak = 0;
    uint32_t j = 0;
    for (; j + 2 * G <= half; j += 2 * G)
        peak = std::max(peak, pass_at<S, G, C>(j == 0, j + 2 * G == half, q0 - j, p0 + j, q1 - j, p1 + j,
                                               t + 256 * size_t(j), n, a0, a1, k));
    for (; j + 4 <= half; j += 4)
        peak = std::max(peak, pass_at<S, 2, C>(j == 0, j + 4 == half, q0 - j, p0 + j, q1 - j, p1 + j,
                                               t + 256 * size_t(j), n, a0, a1, k));
    for (; j < half; j += 2)
        peak = std::max(peak, pass_at<S, 1, C>(j == 0, j + 2 == half, q0 - j, p0 + j, q1 - j, p1 + j,
                                               t + 256 * size_t(j), n, a0, a1, k));
    return peak;
}

template <typename Ix>
using Sums = int32_t (*)(const Ix*, const Ix*, const Ix*, const Ix*, const int32_t*, uint32_t, uint32_t, int32_t*,
                         int32_t*, int32_t*);

template <int C, typename Ix>
Sums<Ix> pick_sums(uint32_t step)
{
    switch (step) {
    case 1:
        return sums<1, kGroup, C, Ix>;
    case 2:
        return sums<2, kGroup, C, Ix>;
    case 4:
        return sums<4, kGroup, C, Ix>;
    case 8:
        return sums<8, kGroup, C, Ix>;
    case 16:
        return sums<16, kGroup, C, Ix>;
    }
    return nullptr;
}

struct DsdHead {
    Source* src = nullptr;
    bool dsf = false, lsb = false;
    uint32_t channels = 0, dsd_rate = 0, block = 0;
    uint64_t data = 0, bytes = 0;
};

bool fail(std::string& err, const char* why)
{
    err = why;
    return false;
}

bool open_dsf(DsdHead& h, std::string& err)
{
    uint8_t d[28 + 52 + 12];
    if (h.src->pread(d, sizeof d, 0) != int64_t(sizeof d) || le64(d + 4) != 28 || memcmp(d + 28, "fmt ", 4) ||
        le64(d + 32) != 52)
        return fail(err, "dsf header");
    const uint8_t* f = d + 40;
    if (le32(f) != 1 || le32(f + 4) != 0)
        return fail(err, "dsf format");
    uint32_t bits = le32(f + 20);
    if (bits != 1 && bits != 8)
        return fail(err, "dsf bits");
    h.lsb = bits == 1;
    h.channels = le32(f + 12);
    h.dsd_rate = le32(f + 16);
    uint64_t samples = le64(f + 24);
    h.block = le32(f + 32);
    if (memcmp(d + 80, "data", 4) || !h.block || h.block > 1u << 20)
        return fail(err, "dsf data");
    h.data = 92;
    uint64_t data_len = le64(d + 84) - 12;
    h.bytes = samples / 8;
    if (h.channels && h.bytes > data_len / h.channels)
        h.bytes = data_len / h.channels;
    h.dsf = true;
    return true;
}

bool prop(DsdHead& h, int64_t pos, int64_t end, bool& cmpr)
{
    uint8_t s[4];
    if (h.src->pread(s, 4, pos) != 4 || memcmp(s, "SND ", 4))
        return false;
    pos += 4;
    while (pos + 12 <= end) {
        uint8_t c[12 + 6] = {};
        if (h.src->pread(c, sizeof c, pos) < 12)
            return false;
        uint64_t len = be64(c + 4);
        if (len > uint64_t(end - pos - 12))
            return false;
        if (!memcmp(c, "FS  ", 4))
            h.dsd_rate = be32(c + 12);
        else if (!memcmp(c, "CHNL", 4))
            h.channels = be16(c + 12);
        else if (!memcmp(c, "CMPR", 4))
            cmpr = !memcmp(c + 12, "DSD ", 4);
        pos += 12 + int64_t(len + (len & 1));
    }
    return true;
}

bool open_dff(DsdHead& h, std::string& err)
{
    uint8_t b[16];
    if (h.src->pread(b, 16, 0) != 16 || memcmp(b + 12, "DSD ", 4))
        return fail(err, "dff header");
    int64_t end = std::min<int64_t>(int64_t(12 + be64(b + 4)), h.src->size());
    int64_t pos = 16;
    bool cmpr = false;
    while (pos + 12 <= end) {
        uint8_t c[12];
        if (h.src->pread(c, 12, pos) != 12)
            break;
        uint64_t len = be64(c + 4);
        int64_t body = pos + 12;
        if (len > uint64_t(end - body))
            return fail(err, "dff chunk length");
        if (!memcmp(c, "PROP", 4)) {
            if (!prop(h, body, body + int64_t(len), cmpr))
                return fail(err, "dff prop");
        } else if (!memcmp(c, "DSD ", 4)) {
            h.data = uint64_t(body);
            if (h.channels)
                h.bytes = len / h.channels;
            break;
        } else if (!memcmp(c, "DST ", 4)) {
            return fail(err, "dff dst");
        }
        pos = body + int64_t(len + (len & 1));
    }
    if (!cmpr || !h.data)
        return fail(err, "dff data");
    return true;
}

template <typename Ix>
class DsdCore : public Decoder {
public:
    DsdCore(bool dop, DsdProbe* probe, const DsdHead& h)
        : probe_(probe), dsf_(h.dsf), lsb_(h.lsb), want_dop_(dop), channels_(h.channels), dsd_rate_(h.dsd_rate),
          block_(h.block), data_(h.data), bytes_(h.bytes)
    {
    }
    bool open(Source* src, std::string& err) override
    {
        src_ = src;
        k_ = dsd_rate_ratio(dsd_rate_);
        if (!k_ || !channels_ || channels_ > 2)
            return fail(err, "dsd rate or channels");
        dop_ = want_dop_ && dop_rate(dsd_rate_);
        uint32_t d = dop_ ? 1 : dsd_decim(dsd_rate_);
        step_ = dop_ ? 2 : k_ * d;
        fmt_.rate = dop_ ? dop_rate(dsd_rate_) : dsd_pcm_rate(dsd_rate_);
        fmt_.channels = uint8_t(channels_);
        fmt_.bytes = 4;
        fmt_.bits = 24;
        fmt_.pad = dop_ ? kDopFlag : uint8_t((k_ == 1 ? 1 : k_ == 2 ? 2 : k_ == 4 ? 3 : 4) << kDsdShift);
        dsd_ = true;
        length_ = bytes_ / step_;
        taps_ = dop_ ? 1 : table_bytes(k_, d);
        if (!dop_) {
            sums_ = channels_ == 1 ? pick_sums<1, Ix>(step_) : pick_sums<2, Ix>(step_);
            if (!sums_)
                return fail(err, "dsd rate or channels");
            design();
            limit_setup();
        }
        for (uint32_t c = 0; c < 2; c++) {
            w_[c].assign(taps_ - 1 + kChunk, ix<Ix>(kSilence));
            r_[c].assign(taps_ - 1 + kChunk, ix<Ix>(rev_[kSilence]));
        }
        if (!start(0))
            return fail(err, "dsd seek");
        return true;
    }
    int64_t read(void* dst, uint32_t frames) override
    {
        int32_t* o = static_cast<int32_t*>(dst);
        if (dop_)
            return read_dop(o, frames);
        uint32_t done = 0;
        while (done < frames) {
            if (oat_ < on_) {
                uint32_t n = std::min(frames - done, on_ - oat_);
                memcpy(o + size_t(done) * channels_, ob_ + size_t(oat_) * channels_,
                       size_t(n) * channels_ * sizeof(int32_t));
                oat_ += n;
                done += n;
                out_ += n;
                continue;
            }
            if (!ready())
                break;
            uint32_t s = uint32_t(eb_) & 1, n = pn_[s];
            eb_++;
            if (!drop_ && frames - done >= n) {
                emit(s, o + size_t(done) * channels_);
                done += n;
                out_ += n;
                continue;
            }
            emit(s, ob_);
            on_ = n;
            oat_ = uint32_t(std::min<uint64_t>(drop_, n));
            drop_ -= oat_;
        }
        return int64_t(done);
    }
    bool seek(uint64_t frame) override
    {
        if (frame > length_)
            return false;
        uint64_t f0 = dop_ ? frame : frame > roll_ ? frame - roll_ : 0;
        uint64_t p = f0 * step_;
        uint64_t from = p > taps_ - 1 ? p - (taps_ - 1) : 0;
        for (uint32_t c = 0; c < 2; c++) {
            std::fill(w_[c].begin(), w_[c].end(), ix<Ix>(kSilence));
            std::fill(r_[c].begin(), r_[c].end(), ix<Ix>(rev_[kSilence]));
        }
        if (!start(from))
            return false;
        skip_ = uint32_t(p - from);
        out_ = frame;
        prod_ = f0;
        drop_ = frame - f0;
        return true;
    }

private:
    void design()
    {
        std::vector<double> h = dsd_coefs(dsd_rate_, k_, step_ / k_);
        table_.resize(size_t(taps_ / 2) * 256);
        for (uint32_t j = 0; j < taps_ / 2; j++)
            for (uint32_t b = 0; b < 256; b++) {
                double v = 0;
                for (uint32_t i = 0; i < 8; i++)
                    v += b >> i & 1 ? h[8 * j + i] : -h[8 * j + i];
                table_[size_t(j) * 256 + b] = int32_t(lrint(v * double(1 << 29)));
            }
    }
    int32_t filter(uint32_t n, int32_t* d0, int32_t* d1, int32_t* pk)
    {
        const uint32_t step = step_;
        return sums_(w_[0].data() + at_ + step - 1, r_[0].data() + at_ + step - taps_, w_[1].data() + at_ + step - 1,
                     r_[1].data() + at_ + step - taps_, table_.data(), taps_ / 2, n, d0, d1, pk);
    }
    int64_t read_dop(int32_t* o, uint32_t frames)
    {
        uint32_t done = 0;
        while (done < frames && out_ < length_) {
            if (skip_ && at_ < fill_) {
                uint32_t s = std::min(skip_, fill_ - at_);
                at_ += s;
                skip_ -= s;
                continue;
            }
            if (skip_ || at_ + step_ > fill_) {
                if (!refill())
                    break;
                continue;
            }
            uint32_t n = uint32_t(std::min<uint64_t>(std::min<uint64_t>(frames - done, kBlock),
                                                     std::min<uint64_t>((fill_ - at_) / step_, length_ - out_)));
            for (uint32_t c = 0; c < channels_; c++)
                pack(w_[c].data() + at_, n, o + size_t(done) * channels_ + c);
            at_ += n * step_;
            done += n;
            out_ += n;
        }
        return int64_t(done);
    }
    void limit_setup()
    {
        uint32_t rate = fmt_.rate;
        hold_ = rate / 50;
        rise_ = int32_t(kUnity / (rate / 5));
        uint64_t k = (uint64_t(kUnity) + uint64_t(rise_) - 1) / uint64_t(rise_);
        roll_ = hold_ + 2 * kAhead + k;
        qi_.assign(kQueue, 0);
        qv_.assign(kQueue, 0);
    }
    void limit_reset()
    {
        qh_ = qn_ = 0;
        std::fill(m_, m_ + kAhead, kUnity);
        msum_ = int64_t(kAhead) * kUnity;
        tg_ = kUnity;
        g_ = kUnity;
        fed_ = 0;
        kb_ = eb_ = 0;
        pf_ = 0;
        on_ = oat_ = 0;
        end_ = false;
        lim_[0] = lim_[1] = 0;
        bpeak_[0] = bpeak_[1] = 0;
        std::fill(&pk_[0][0], &pk_[0][0] + 2 * kBlock, 0);
        mp_ = 0;
        mg_ = kUnity;
        lastev_ = 0;
        run(kQuiet, kAhead - 1);
    }
    bool clean() const { return g_ == kUnity && msum_ == int64_t(kAhead) * kUnity && (!qn_ || !qv_[qh_]); }
    void run(const int32_t* pk, uint32_t n)
    {
        const uint32_t warm = 2 * kAhead - 2, hold = hold_;
        uint32_t i = uint32_t(fed_), qh = qh_, qn = qn_;
        uint32_t seen = fed_ < warm ? uint32_t(fed_) : warm;
        int32_t g = g_, mp = mp_, mg = mg_, tg = tg_;
        uint32_t lastev = lastev_;
        const int32_t rise = rise_;
        int64_t msum = msum_;
        uint32_t* qi = qi_.data();
        int32_t* qv = qv_.data();
        int32_t* m = m_;
        auto push = [&](uint32_t t) {
            int32_t p = pk[t];
            if (!p)
                return;
            while (qn && qv[(qh + qn - 1) & (kQueue - 1)] <= p)
                qn--;
            uint32_t at = (qh + qn) & (kQueue - 1);
            qi[at] = i;
            qv[at] = p;
            qn++;
        };
        auto gain = [&] {
            uint32_t j = i - (kAhead - 1);
            while (qn && int32_t(j - qi[qh]) > int32_t(hold)) {
                qh = (qh + 1) & (kQueue - 1);
                qn--;
            }
            int32_t f = qn ? qv[qh] : 0;
            if (f != mp) {
                mp = f;
                mg = mp ? int32_t((int64_t(kCeil) << 30) / mp) : kUnity;
                lastev = j;
            }
            int32_t& slot = m[j & (kAhead - 1)];
            if (slot != mg) {
                msum += mg - slot;
                slot = mg;
                tg = int32_t(msum >> 8);
            }
            g = std::min(tg, g + rise);
        };
        uint32_t t = 0;
        for (; t < n && seen < warm; t++, i++) {
            push(t);
            if (++seen < kAhead)
                continue;
            gain();
        }
        while (t < n) {
            uint32_t f = i - warm, b = (f / kBlock) & 1, k = f % kBlock;
            uint32_t e = std::min(n - t, kBlock - k), c = 0;
            int32_t* pg = pg_[b] + k;
            const uint32_t t0 = t, i0 = i;
            int32_t pm = 0, dv = qn ? qv[qh] : 0;
            uint32_t qe = qn ? qi[qh] + hold : 0;
            uint32_t rec[kBlock], nr = 0;
            int32_t top = 0;
            for (uint32_t x = t0 + e; x-- > t0;)
                if (pk[x] > top) {
                    top = pk[x];
                    rec[nr++] = x;
                }
            const uint32_t jf = i0 - (kAhead - 1), jl = jf + e - 1;
            if (top <= mp && dv == mp && (!qn || int32_t(jl - qe) <= 0) && int32_t(jf - lastev) >= int32_t(kAhead)) {
                for (uint32_t u = 0; u < e; u++) {
                    g = std::min(tg, g + rise);
                    pg[u] = g;
                    c += g != kUnity;
                }
                t += e;
                i += e;
                lastev = jl + 1 - kAhead;
            }
            for (uint32_t u = 0; t < t0 + e; u++, t++, i++) {
                pm = std::max(pm, pk[t]);
                uint32_t j = i - (kAhead - 1);
                while (qn && int32_t(j - qe) > 0) {
                    qh = (qh + 1) & (kQueue - 1);
                    qn--;
                    dv = qn ? qv[qh] : 0;
                    qe = qn ? qi[qh] + hold : 0;
                }
                int32_t fv = std::max(dv, pm);
                if (fv != mp) {
                    mp = fv;
                    mg = mp ? int32_t((int64_t(kCeil) << 30) / mp) : kUnity;
                    lastev = j;
                }
                int32_t& slot = m[j & (kAhead - 1)];
                if (slot != mg) {
                    msum += mg - slot;
                    slot = mg;
                    tg = int32_t(msum >> 8);
                }
                g = std::min(tg, g + rise);
                pg[u] = g;
                c += g != kUnity;
            }
            lim_[b] += c;
            while (nr) {
                uint32_t x = rec[--nr];
                int32_t p = pk[x];
                while (qn && qv[(qh + qn - 1) & (kQueue - 1)] <= p)
                    qn--;
                uint32_t at = (qh + qn) & (kQueue - 1);
                qi[at] = i0 + (x - t0);
                qv[at] = p;
                qn++;
            }
        }
        fed_ += n;
        qh_ = qh;
        qn_ = qn;
        g_ = g;
        mp_ = mp;
        mg_ = mg;
        tg_ = tg;
        lastev_ = lastev;
        msum_ = msum;
    }
    void feed(uint32_t s, uint32_t n)
    {
        if (bpeak_[s] <= kCeil && clean()) {
            uint64_t from = std::max<uint64_t>(fed_, 2 * kAhead - 2) - (2 * kAhead - 2);
            fed_ += n;
            for (uint64_t j = from, end = std::max<uint64_t>(fed_, 2 * kAhead - 2) - (2 * kAhead - 2); j < end;) {
                uint64_t stop = std::min<uint64_t>(end, (j / kBlock + 1) * kBlock);
                std::fill(pg_[(j / kBlock) & 1] + j % kBlock, pg_[(j / kBlock) & 1] + (stop - 1) % kBlock + 1, kUnity);
                j = stop;
            }
            qn_ = 0;
            return;
        }
        run(pk_[s], n);
        std::fill(pk_[s], pk_[s] + n, 0);
    }
    void produce()
    {
        uint32_t s = uint32_t(kb_) & 1;
        if (!pf_)
            lim_[s] = bpeak_[s] = 0;
        bool more = true;
        while (pf_ < kBlock) {
            if (prod_ >= length_) {
                more = false;
                break;
            }
            if (skip_ && at_ < fill_) {
                uint32_t k = std::min(skip_, fill_ - at_);
                at_ += k;
                skip_ -= k;
                continue;
            }
            if (skip_ || at_ + step_ > fill_) {
                if (!refill()) {
                    more = false;
                    break;
                }
                continue;
            }
            uint32_t n = uint32_t(std::min<uint64_t>(std::min<uint64_t>(kBlock - pf_, (fill_ - at_) / step_),
                                                     length_ - prod_));
            bpeak_[s] = std::max(bpeak_[s], filter(n, px_[s][0] + pf_, px_[s][1] + pf_, pk_[s] + pf_));
            if (probe_)
                probe_->frames(px_[s][0] + pf_, px_[s][channels_ > 1] + pf_, n);
            at_ += n * step_;
            pf_ += n;
            prod_ += n;
        }
        if (pf_ == kBlock || (!more && pf_)) {
            feed(s, pf_);
            pn_[s] = pf_;
            kb_++;
            pf_ = 0;
        }
        if (!more) {
            run(kQuiet, kAhead - 1);
            end_ = true;
        }
    }
    bool ready()
    {
        for (;;) {
            if (eb_ + 1 < kb_ || (end_ && eb_ < kb_))
                return true;
            if (end_)
                return false;
            produce();
        }
    }
    void emit(uint32_t s, int32_t* d)
    {
        uint32_t n = pn_[s], ch = channels_;
        if (!lim_[s]) {
            for (uint32_t c = 0; c < ch; c++) {
                const int32_t* x = px_[s][c];
                for (uint32_t i = 0; i < n; i++)
                    d[size_t(i) * ch + c] = int32_t(uint32_t(x[i]) << 8);
            }
            return;
        }
        const int32_t* g = pg_[s];
        if (ch == 2) {
            const int32_t* x0 = px_[s][0];
            const int32_t* x1 = px_[s][1];
            for (uint32_t i = 0; i < n; i++, d += 2) {
                int64_t gi = g[i];
                d[0] = int32_t(uint32_t(int32_t((x0[i] * gi) >> 30)) << 8);
                d[1] = int32_t(uint32_t(int32_t((x1[i] * gi) >> 30)) << 8);
            }
            return;
        }
        for (uint32_t c = 0; c < ch; c++) {
            const int32_t* x = px_[s][c];
            for (uint32_t i = 0; i < n; i++) {
                d[size_t(i) * ch + c] = int32_t(uint32_t(int32_t((int64_t(x[i]) * g[i]) >> 30)) << 8);
            }
        }
    }
    void pack(const Ix* q, uint32_t n, int32_t* d)
    {
        for (uint32_t i = 0; i < n; i++, q += 2, d += channels_)
            *d = int32_t(uint32_t(ix_byte<Ix>(q[0])) << 16 | uint32_t(ix_byte<Ix>(q[1])) << 8);
    }
    bool start(uint64_t byte)
    {
        pos_ = byte;
        fill_ = at_ = taps_ - 1;
        skip_ = 0;
        out_ = 0;
        prod_ = 0;
        drop_ = 0;
        if (!dop_)
            limit_reset();
        blk_ok_ = false;
        run_[0] = run_[1] = 0;
        runv_[0] = runv_[1] = kSilence;
        if (dsf_) {
            uint64_t set = byte / block_;
            within_ = uint32_t(byte % block_);
            keep_block();
            return src_->seek(int64_t(data_ + set * block_ * channels_));
        }
        return src_->seek(int64_t(data_ + byte * channels_));
    }
    bool refill()
    {
        uint32_t keep = taps_ - 1;
        uint32_t used = at_ - keep;
        for (uint32_t c = 0; c < channels_; c++) {
            memmove(w_[c].data(), w_[c].data() + used, (keep + (fill_ - at_)) * sizeof(Ix));
            if (!dop_)
                memmove(r_[c].data(), r_[c].data() + used, (keep + (fill_ - at_)) * sizeof(Ix));
        }
        fill_ -= used;
        at_ = keep;
        uint64_t left = bytes_ > pos_ ? bytes_ - pos_ : 0;
        if (!left)
            return false;
        uint32_t room = uint32_t(w_[0].size()) - fill_;
        uint32_t m = 0;
        if (dsf_) {
            if (blk_.size() != size_t(block_) * channels_)
                blk_.resize(size_t(block_) * channels_);
            if (blk_at_ >= block_ || !blk_ok_) {
                int64_t want = int64_t(blk_.size()), got = 0;
                if (const uint8_t* b = src_->borrow(want)) {
                    lent_ = b;
                    got = want;
                } else {
                    keep_block();
                    while (got < want) {
                        int64_t r = src_->read(blk_.data() + got, want - got);
                        if (r <= 0)
                            break;
                        got += r;
                    }
                }
                if (got < int64_t(block_) * (channels_ - 1) + 1)
                    return false;
                blk_at_ = within_;
                within_ = 0;
                blk_ok_ = true;
            }
            m = uint32_t(std::min<uint64_t>(std::min<uint64_t>(room, block_ - blk_at_), left));
        } else {
            m = uint32_t(std::min<uint64_t>(room, left));
            raw_.resize(size_t(m) * channels_);
            int64_t got = 0, want = int64_t(raw_.size());
            while (got < want) {
                int64_t r = src_->read(raw_.data() + got, want - got);
                if (r <= 0)
                    break;
                got += r;
            }
            m = uint32_t(got / channels_);
            if (!m)
                return false;
        }
        const uint8_t* g = lent_ ? lent_ : blk_.data();
        for (uint32_t c = 0; c < channels_; c++) {
            const uint8_t* s = dsf_ ? g + size_t(c) * block_ + blk_at_ : raw_.data() + c;
            uint32_t stride = dsf_ ? 1 : channels_;
            if (lsb_ && dop_)
                take<true, true>(c, s, stride, m);
            else if (lsb_)
                take<true, false>(c, s, stride, m);
            else if (dop_)
                take<false, true>(c, s, stride, m);
            else
                take<false, false>(c, s, stride, m);
        }
        if (dsf_)
            blk_at_ += m;
        fill_ += m;
        pos_ += m;
        return true;
    }
    void keep_block()
    {
        if (lent_)
            memcpy(blk_.data(), lent_, blk_.size());
        lent_ = nullptr;
    }
    template <bool Lsb, bool Dop>
    void take(uint32_t c, const uint8_t* s, uint32_t stride, uint32_t m)
    {
        Ix* w = w_[c].data() + fill_;
        Ix* r = r_[c].data() + fill_;
        uint32_t run = run_[c], i = 0;
        uint8_t last = runv_[c];
        auto put_idle = [&](uint32_t at, uint8_t b) {
            uint8_t v = Lsb ? rev_[b] : b;
            bool flat = b == 0x00 || b == 0xff;
            run = flat && v == last ? run + 1 : flat;
            last = v;
            bool quiet = run >= kIdleRun;
            w[at] = ix<Ix>(quiet ? kSilence : v);
            if constexpr (!Dop)
                r[at] = ix<Ix>(quiet ? rev_[kSilence] : Lsb ? b : rev_[b]);
        };
        auto copy = [&](uint32_t at) {
            uint8_t b = s[at];
            w[at] = ix<Ix>(Lsb ? rev_[b] : b);
            if constexpr (!Dop)
                r[at] = ix<Ix>(Lsb ? b : rev_[b]);
        };
        if (stride == 1)
            for (; i + 4 <= m; i += 4) {
                uint32_t x;
                memcpy(&x, s + i, 4);
                if ((((x - 0x01010101u) & ~x) | ((~x - 0x01010101u) & x)) & 0x80808080u) {
                    put_idle(i, s[i]);
                    put_idle(i + 1, s[i + 1]);
                    put_idle(i + 2, s[i + 2]);
                    put_idle(i + 3, s[i + 3]);
                    continue;
                }
                copy(i);
                copy(i + 1);
                copy(i + 2);
                copy(i + 3);
                run = 0;
                last = Lsb ? rev_[s[i + 3]] : s[i + 3];
            }
        for (; i < m; i++)
            put_idle(i, s[size_t(i) * stride]);
        run_[c] = run;
        runv_[c] = last;
    }

    Source* src_ = nullptr;
    DsdProbe* probe_ = nullptr;
    bool dsf_ = false, lsb_ = false, blk_ok_ = false, want_dop_ = false, dop_ = false;
    uint32_t channels_ = 0, dsd_rate_ = 0, block_ = 0, k_ = 0, step_ = 0, taps_ = 0;
    uint64_t data_ = 0, bytes_ = 0, pos_ = 0, out_ = 0;
    uint32_t fill_ = 0, at_ = 0, skip_ = 0, within_ = 0, blk_at_ = 0, run_[2] = {0, 0};
    uint8_t runv_[2] = {kSilence, kSilence};
    std::vector<int32_t> table_;
    Sums<Ix> sums_ = nullptr;
    int32_t px_[2][2][kBlock], pg_[2][kBlock], m_[kAhead], ob_[2 * kBlock];
    uint32_t pn_[2] = {0, 0}, lim_[2] = {0, 0}, pf_ = 0, on_ = 0, oat_ = 0, hold_ = 0, qh_ = 0, qn_ = 0;
    uint32_t lastev_ = 0;
    int32_t pk_[2][kBlock] = {};
    int32_t tg_ = kUnity;
    int32_t rise_ = 0, g_ = kUnity, bpeak_[2] = {0, 0}, mp_ = 0, mg_ = kUnity;
    int64_t msum_ = 0;
    uint64_t prod_ = 0, drop_ = 0, roll_ = 0, fed_ = 0, kb_ = 0, eb_ = 0;
    bool end_ = false;
    std::vector<uint32_t> qi_;
    std::vector<int32_t> qv_;
    std::vector<Ix> w_[2], r_[2];
    std::vector<uint8_t> blk_, raw_;
    const uint8_t* lent_ = nullptr;
    struct Rev {
        uint8_t v[256];
        Rev()
        {
            for (int i = 0; i < 256; i++)
                v[i] = reverse(uint8_t(i));
        }
        uint8_t operator[](uint8_t i) const { return v[i]; }
    } rev_;
};


std::unique_ptr<Decoder> dsd_core(bool dop, DsdProbe* probe, const DsdHead& h)
{
    bool use = dop && dop_rate(h.dsd_rate);
    bool wide = offsets(use ? 2 : dsd_rate_ratio(h.dsd_rate) * dsd_decim(h.dsd_rate), use);
    if constexpr (kOffsets)
        if (wide)
            return std::unique_ptr<Decoder>(new DsdCore<uint16_t>(dop, probe, h));
    return std::unique_ptr<Decoder>(new DsdCore<uint8_t>(dop, probe, h));
}

class DsdDecoder : public Decoder {
public:
    DsdDecoder(bool dop, DsdProbe* probe) : probe_(probe), want_dop_(dop) {}
    bool open(Source* src, std::string& err) override
    {
        DsdHead h;
        h.src = src;
        uint8_t m[4] = {};
        if (src->pread(m, 4, 0) != 4)
            return fail(err, "dsd header");
        bool ok = !memcmp(m, "DSD ", 4)   ? open_dsf(h, err)
                  : !memcmp(m, "FRM8", 4) ? open_dff(h, err)
                                          : fail(err, "dsd header");
        if (!ok)
            return false;
        core_ = dsd_core(want_dop_, probe_, h);
        if (!core_->open(src, err))
            return false;
        fmt_ = core_->format();
        length_ = core_->length();
        dsd_ = true;
        return true;
    }
    int64_t read(void* dst, uint32_t frames) override { return core_->read(dst, frames); }
    bool seek(uint64_t frame) override { return core_->seek(frame); }

private:
    DsdProbe* probe_ = nullptr;
    bool want_dop_ = false;
    std::unique_ptr<Decoder> core_;
};

}

std::unique_ptr<Decoder> make_dsd(bool dop, DsdProbe* probe)
{
    return std::unique_ptr<Decoder>(new DsdDecoder(dop, probe));
}

std::unique_ptr<Decoder> make_dsd_stream(bool dop, uint32_t channels, uint32_t dsd_rate, uint64_t bytes)
{
    DsdHead h;
    h.channels = channels;
    h.dsd_rate = dsd_rate;
    h.bytes = bytes;
    return dsd_core(dop, nullptr, h);
}

}
